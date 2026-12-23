/* Copyright (c) 2021 Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ymfm (BSD-3-Clause); see LICENSES/BSD-3-Clause-ymfm.txt. */

// The OPM's steps (opm.h has its state). Included by each machine after it defines:
//   OPM_NAME(x)                     a prefix for the functions made here (e.g. cpsOpm##x)
//   OPM_IRQ(y, level)               (optional) told when the IRQ line changes: 1 asserted, 0 not
//   OPM_CT(y, pins)                 (optional) told of the CT1 (bit 0) and CT2 (bit 1) output pins with each
//                                   write to them and at Reset. They can also be read, by OPM_NAME(Pins).
//   OPM_WRITTEN(y, address, data)   (optional) told of each data byte written, before the chip takes it
// and gets:
//   OPM_NAME(Power)(y)              the state at power-on. It calls no hook.
//   OPM_NAME(Reset)(y)              the chip's IC pin: the registers, the keys and the timers. The LFO, the
//                                   noise and the envelopes' counter go on.
//   OPM_NAME(Run)(y, clocks, out)   takes the chip on by some clocks and returns how many samples that made,
//                                   each left then right in out (OPM_NAME(Due)(y, clocks) of them)
//   OPM_NAME(Samples)(y, n, out)    the same for n samples' clocks
//   OPM_NAME(Address)(y, address) and OPM_NAME(Write)(y, data)   the two ports written, now
//   OPM_NAME(Status)(y, ahead)      the status port as it will read some clocks from now if nothing is
//                                   written: bit 7 busy, bit 1 timer B's flag, bit 0 timer A's
//   OPM_NAME(Irq)(y, ahead)         the IRQ line the same way, 1 asserted
//   OPM_NAME(NextIrq)(y)            the clocks until the IRQ line is asserted if nothing is written: 0 if it is
//                                   already, UINT32_MAX for never
//   OPM_NAME(NextTimer)(y)          the clocks until either timer runs out, UINT32_MAX for never
//   OPM_NAME(Pins)(y)               CT1 (bit 0) and CT2 (bit 1)
//   OPM_NAME(Loaded)(y)             after a save state is put back into y, to bring what it says into range
// It can be included more than once: the settings are undefined at its end.
//
// Time. A clock is one of the chip's input clock (3.579545 MHz as Yamaha has it), and a sample is 64 of
// them. The chip is where its last Run left it, and nothing in it counts from anywhere else, so a machine
// keeps the time it has run the chip to. It can leave the chip behind: Status, Irq, NextIrq and NextTimer
// look ahead without running it, and only a write needs it brought up to its own time first. A write acts on
// the sample being made, and one Run of many samples does as many Runs of a few clocks would, to the bit.
// The OPM_IRQ hook is told within Run, not at its clock: a machine that must know when asks NextIrq.
//
// The timers run from the write that starts them, to the clock, and not from the sample's start: timer A
// (1024 - TA) * 64 clocks, timer B (256 - TB) * 1024, less at its start what the divider ahead of it, which
// goes on by itself, has counted already (0 to 15 samples). ymfm gives them so, as whole samples from the
// write (its engine asks for a callback after that many clocks). A timer running out at the clock a sample
// is done at comes after it, and at the clock of a write before it. A new period counts from the next
// reload. Busy lasts 64 clocks from a data write.
//
// Where the behaviour comes from. A port of ymfm's YM2151 by Aaron Giles, with ymfm_opm.cpp, ymfm_opm.h,
// ymfm_fm.h, ymfm_fm.ipp and ymfm.h as of commit 7c14828549bcfc0fde5347aa32518eb25386d68b, checked against
// it sample by sample (tests/opmlockstep.c). The phase steps are David Viens' analysis of the chip, which
// ymfm has with his permission. What ymfm does that isn't known of the chip, and is kept here:
//   - The CSM mode's key on lasts until the operators next look at their keys, which is at the first sample
//     after a register is written, after timer A runs out again, or 4097 samples later. Open: when the chip
//     lets it go.
//   - A channel whose four operators are all released and past 84 dB is off from the next such look, and
//     its feedback keeps the samples it had.
//   - The noise goes on to the tremolo and the envelope of channel 8's C2 without the sine and the power
//     table, at a quarter of an operator's level.
//   - The LFO's noise waveform keeps 256 steps, so that one restarted by the test register plays old ones.
//   - Resetting the chip leaves the LFO, the noise and the envelopes' counter as they are.
//   - A key let go and pressed again within one sample goes unseen.

#ifndef OPM_IRQ
#define OPM_IRQ(y, level) ((void) 0)
#endif
#ifndef OPM_CT
#define OPM_CT(y, pins) ((void) 0)
#endif
#ifndef OPM_WRITTEN
#define OPM_WRITTEN(y, address, data) ((void) 0)
#endif

#include <stdbool.h>
#include <string.h>

#ifndef ARQULATORS_OPM_TABLES
#define ARQULATORS_OPM_TABLES
enum OpmState { OPM_ATTACK, OPM_DECAY, OPM_SUSTAIN, OPM_RELEASE };

enum {
	OPM_BLOCK = 64,       // the most samples made at once
	OPM_SILENT = 0x380,   // an envelope past this gives no sound
	OPM_NOTHING = 0x340,  // an attenuation from here on leaves nothing of a sine
	OPM_LEAST = 0x3ff,
};

// A quarter of a sine as attenuation, 256 steps for 6 dB, as the chip's ROM has it.
static const uint16_t opmQuarter[256] = {
	0x859, 0x6c3, 0x607, 0x58b, 0x52e, 0x4e4, 0x4a6, 0x471, 0x443, 0x41a, 0x3f5, 0x3d3, 0x3b5, 0x398, 0x37e, 0x365,
	0x34e, 0x339, 0x324, 0x311, 0x2ff, 0x2ed, 0x2dc, 0x2cd, 0x2bd, 0x2af, 0x2a0, 0x293, 0x286, 0x279, 0x26d, 0x261,
	0x256, 0x24b, 0x240, 0x236, 0x22c, 0x222, 0x218, 0x20f, 0x206, 0x1fd, 0x1f5, 0x1ec, 0x1e4, 0x1dc, 0x1d4, 0x1cd,
	0x1c5, 0x1be, 0x1b7, 0x1b0, 0x1a9, 0x1a2, 0x19b, 0x195, 0x18f, 0x188, 0x182, 0x17c, 0x177, 0x171, 0x16b, 0x166,
	0x160, 0x15b, 0x155, 0x150, 0x14b, 0x146, 0x141, 0x13c, 0x137, 0x133, 0x12e, 0x129, 0x125, 0x121, 0x11c, 0x118,
	0x114, 0x10f, 0x10b, 0x107, 0x103, 0x0ff, 0x0fb, 0x0f8, 0x0f4, 0x0f0, 0x0ec, 0x0e9, 0x0e5, 0x0e2, 0x0de, 0x0db,
	0x0d7, 0x0d4, 0x0d1, 0x0cd, 0x0ca, 0x0c7, 0x0c4, 0x0c1, 0x0be, 0x0bb, 0x0b8, 0x0b5, 0x0b2, 0x0af, 0x0ac, 0x0a9,
	0x0a7, 0x0a4, 0x0a1, 0x09f, 0x09c, 0x099, 0x097, 0x094, 0x092, 0x08f, 0x08d, 0x08a, 0x088, 0x086, 0x083, 0x081,
	0x07f, 0x07d, 0x07a, 0x078, 0x076, 0x074, 0x072, 0x070, 0x06e, 0x06c, 0x06a, 0x068, 0x066, 0x064, 0x062, 0x060,
	0x05e, 0x05c, 0x05b, 0x059, 0x057, 0x055, 0x053, 0x052, 0x050, 0x04e, 0x04d, 0x04b, 0x04a, 0x048, 0x046, 0x045,
	0x043, 0x042, 0x040, 0x03f, 0x03e, 0x03c, 0x03b, 0x039, 0x038, 0x037, 0x035, 0x034, 0x033, 0x031, 0x030, 0x02f,
	0x02e, 0x02d, 0x02b, 0x02a, 0x029, 0x028, 0x027, 0x026, 0x025, 0x024, 0x023, 0x022, 0x021, 0x020, 0x01f, 0x01e,
	0x01d, 0x01c, 0x01b, 0x01a, 0x019, 0x018, 0x017, 0x017, 0x016, 0x015, 0x014, 0x014, 0x013, 0x012, 0x011, 0x011,
	0x010, 0x00f, 0x00f, 0x00e, 0x00d, 0x00d, 0x00c, 0x00c, 0x00b, 0x00a, 0x00a, 0x009, 0x009, 0x008, 0x008, 0x007,
	0x007, 0x007, 0x006, 0x006, 0x005, 0x005, 0x005, 0x004, 0x004, 0x004, 0x003, 0x003, 0x003, 0x002, 0x002, 0x002,
	0x002, 0x001, 0x001, 0x001, 0x001, 0x001, 0x001, 0x001, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000,
};

// 2 to the power of -n/256, times 8192.
static const uint16_t opmPower[256] = {
	0x1fe8, 0x1fd4, 0x1fbc, 0x1fa8, 0x1f90, 0x1f7c, 0x1f68, 0x1f50, 0x1f3c, 0x1f24, 0x1f10, 0x1efc,
	0x1ee4, 0x1ed0, 0x1eb8, 0x1ea4, 0x1e90, 0x1e7c, 0x1e64, 0x1e50, 0x1e3c, 0x1e28, 0x1e10, 0x1dfc,
	0x1de8, 0x1dd4, 0x1dc0, 0x1da8, 0x1d94, 0x1d80, 0x1d6c, 0x1d58, 0x1d44, 0x1d30, 0x1d1c, 0x1d08,
	0x1cf4, 0x1ce0, 0x1ccc, 0x1cb8, 0x1ca4, 0x1c90, 0x1c7c, 0x1c68, 0x1c54, 0x1c40, 0x1c2c, 0x1c18,
	0x1c08, 0x1bf4, 0x1be0, 0x1bcc, 0x1bb8, 0x1ba4, 0x1b94, 0x1b80, 0x1b6c, 0x1b58, 0x1b48, 0x1b34,
	0x1b20, 0x1b10, 0x1afc, 0x1ae8, 0x1ad4, 0x1ac4, 0x1ab0, 0x1aa0, 0x1a8c, 0x1a78, 0x1a68, 0x1a54,
	0x1a44, 0x1a30, 0x1a20, 0x1a0c, 0x19fc, 0x19e8, 0x19d8, 0x19c4, 0x19b4, 0x19a0, 0x1990, 0x197c,
	0x196c, 0x195c, 0x1948, 0x1938, 0x1924, 0x1914, 0x1904, 0x18f0, 0x18e0, 0x18d0, 0x18c0, 0x18ac,
	0x189c, 0x188c, 0x1878, 0x1868, 0x1858, 0x1848, 0x1838, 0x1824, 0x1814, 0x1804, 0x17f4, 0x17e4,
	0x17d4, 0x17c0, 0x17b0, 0x17a0, 0x1790, 0x1780, 0x1770, 0x1760, 0x1750, 0x1740, 0x1730, 0x1720,
	0x1710, 0x1700, 0x16f0, 0x16e0, 0x16d0, 0x16c0, 0x16b0, 0x16a0, 0x1690, 0x1680, 0x1670, 0x1664,
	0x1654, 0x1644, 0x1634, 0x1624, 0x1614, 0x1604, 0x15f8, 0x15e8, 0x15d8, 0x15c8, 0x15bc, 0x15ac,
	0x159c, 0x158c, 0x1580, 0x1570, 0x1560, 0x1550, 0x1544, 0x1534, 0x1524, 0x1518, 0x1508, 0x14f8,
	0x14ec, 0x14dc, 0x14d0, 0x14c0, 0x14b0, 0x14a4, 0x1494, 0x1488, 0x1478, 0x146c, 0x145c, 0x1450,
	0x1440, 0x1430, 0x1424, 0x1418, 0x1408, 0x13fc, 0x13ec, 0x13e0, 0x13d0, 0x13c4, 0x13b4, 0x13a8,
	0x139c, 0x138c, 0x1380, 0x1370, 0x1364, 0x1358, 0x1348, 0x133c, 0x1330, 0x1320, 0x1314, 0x1308,
	0x12f8, 0x12ec, 0x12e0, 0x12d4, 0x12c4, 0x12b8, 0x12ac, 0x12a0, 0x1290, 0x1284, 0x1278, 0x126c,
	0x1260, 0x1250, 0x1244, 0x1238, 0x122c, 0x1220, 0x1214, 0x1208, 0x11f8, 0x11ec, 0x11e0, 0x11d4,
	0x11c8, 0x11bc, 0x11b0, 0x11a4, 0x1198, 0x118c, 0x1180, 0x1174, 0x1168, 0x115c, 0x1150, 0x1144,
	0x1138, 0x112c, 0x1120, 0x1114, 0x1108, 0x10fc, 0x10f0, 0x10e4, 0x10d8, 0x10cc, 0x10c0, 0x10b4,
	0x10a8, 0x10a0, 0x1094, 0x1088, 0x107c, 0x1070, 0x1064, 0x1058, 0x1050, 0x1044, 0x1038, 0x102c,
	0x1020, 0x1018, 0x100c, 0x1000,
};

// How far an envelope moves at each rate, in each of 8 turns: a digit for each, the lowest first.
static const uint32_t opmMoves[64] = {
	0x00000000, 0x00000000, 0x10101010, 0x10101010, 0x10101010, 0x10101010, 0x11101110, 0x11101110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x11111111, 0x21112111, 0x21212121, 0x22212221, 0x22222222, 0x42224222, 0x42424242, 0x44424442,
	0x44444444, 0x84448444, 0x84848484, 0x88848884, 0x88888888, 0x88888888, 0x88888888, 0x88888888,
};

// DT1, by the key code's top five bits.
static const uint8_t opmDetunes[32][4] = {
	{0, 0, 1, 2}, {0, 0, 1, 2}, {0, 0, 1, 2}, {0, 0, 1, 2},
	{0, 1, 2, 2}, {0, 1, 2, 3}, {0, 1, 2, 3}, {0, 1, 2, 3},
	{0, 1, 2, 4}, {0, 1, 3, 4}, {0, 1, 3, 4}, {0, 1, 3, 5},
	{0, 2, 4, 5}, {0, 2, 4, 6}, {0, 2, 4, 6}, {0, 2, 5, 7},
	{0, 2, 5, 8}, {0, 3, 6, 8}, {0, 3, 6, 9}, {0, 3, 7, 10},
	{0, 4, 8, 11}, {0, 4, 8, 12}, {0, 4, 9, 13}, {0, 5, 10, 14},
	{0, 5, 11, 16}, {0, 6, 12, 17}, {0, 6, 13, 19}, {0, 7, 14, 20},
	{0, 8, 16, 22}, {0, 8, 16, 22}, {0, 8, 16, 22}, {0, 8, 16, 22},
};

// DT2: 0, 600, 781 and 950 cents in 64ths of a semitone.
static const uint16_t opmCoarse[4] = {0, 384, 500, 608};

// The phase's step for each 64th of a semitone in the top octave, in units of 32.
static const uint16_t opmSteps[768] = {
	1299, 1300, 1301, 1302, 1303, 1304, 1305, 1306, 1308, 1309, 1310, 1311, 1313, 1314, 1315, 1316,
	1318, 1319, 1320, 1321, 1322, 1323, 1324, 1325, 1327, 1328, 1329, 1330, 1332, 1333, 1334, 1335,
	1337, 1338, 1339, 1340, 1341, 1342, 1343, 1344, 1346, 1347, 1348, 1349, 1351, 1352, 1353, 1354,
	1356, 1357, 1358, 1359, 1361, 1362, 1363, 1364, 1366, 1367, 1368, 1369, 1371, 1372, 1373, 1374,
	1376, 1377, 1378, 1379, 1381, 1382, 1383, 1384, 1386, 1387, 1388, 1389, 1391, 1392, 1393, 1394,
	1396, 1397, 1398, 1399, 1401, 1402, 1403, 1404, 1406, 1407, 1408, 1409, 1411, 1412, 1413, 1414,
	1416, 1417, 1418, 1419, 1421, 1422, 1423, 1424, 1426, 1427, 1429, 1430, 1431, 1432, 1434, 1435,
	1437, 1438, 1439, 1440, 1442, 1443, 1444, 1445, 1447, 1448, 1449, 1450, 1452, 1453, 1454, 1455,
	1458, 1459, 1460, 1461, 1463, 1464, 1465, 1466, 1468, 1469, 1471, 1472, 1473, 1474, 1476, 1477,
	1479, 1480, 1481, 1482, 1484, 1485, 1486, 1487, 1489, 1490, 1492, 1493, 1494, 1495, 1497, 1498,
	1501, 1502, 1503, 1504, 1506, 1507, 1509, 1510, 1512, 1513, 1514, 1515, 1517, 1518, 1520, 1521,
	1523, 1524, 1525, 1526, 1528, 1529, 1531, 1532, 1534, 1535, 1536, 1537, 1539, 1540, 1542, 1543,
	1545, 1546, 1547, 1548, 1550, 1551, 1553, 1554, 1556, 1557, 1558, 1559, 1561, 1562, 1564, 1565,
	1567, 1568, 1569, 1570, 1572, 1573, 1575, 1576, 1578, 1579, 1580, 1581, 1583, 1584, 1586, 1587,
	1590, 1591, 1592, 1593, 1595, 1596, 1598, 1599, 1601, 1602, 1604, 1605, 1607, 1608, 1609, 1610,
	1613, 1614, 1615, 1616, 1618, 1619, 1621, 1622, 1624, 1625, 1627, 1628, 1630, 1631, 1632, 1633,
	1637, 1638, 1639, 1640, 1642, 1643, 1645, 1646, 1648, 1649, 1651, 1652, 1654, 1655, 1656, 1657,
	1660, 1661, 1663, 1664, 1666, 1667, 1669, 1670, 1672, 1673, 1675, 1676, 1678, 1679, 1681, 1682,
	1685, 1686, 1688, 1689, 1691, 1692, 1694, 1695, 1697, 1698, 1700, 1701, 1703, 1704, 1706, 1707,
	1709, 1710, 1712, 1713, 1715, 1716, 1718, 1719, 1721, 1722, 1724, 1725, 1727, 1728, 1730, 1731,
	1734, 1735, 1737, 1738, 1740, 1741, 1743, 1744, 1746, 1748, 1749, 1751, 1752, 1754, 1755, 1757,
	1759, 1760, 1762, 1763, 1765, 1766, 1768, 1769, 1771, 1773, 1774, 1776, 1777, 1779, 1780, 1782,
	1785, 1786, 1788, 1789, 1791, 1793, 1794, 1796, 1798, 1799, 1801, 1802, 1804, 1806, 1807, 1809,
	1811, 1812, 1814, 1815, 1817, 1819, 1820, 1822, 1824, 1825, 1827, 1828, 1830, 1832, 1833, 1835,
	1837, 1838, 1840, 1841, 1843, 1845, 1846, 1848, 1850, 1851, 1853, 1854, 1856, 1858, 1859, 1861,
	1864, 1865, 1867, 1868, 1870, 1872, 1873, 1875, 1877, 1879, 1880, 1882, 1884, 1885, 1887, 1888,
	1891, 1892, 1894, 1895, 1897, 1899, 1900, 1902, 1904, 1906, 1907, 1909, 1911, 1912, 1914, 1915,
	1918, 1919, 1921, 1923, 1925, 1926, 1928, 1930, 1932, 1933, 1935, 1937, 1939, 1940, 1942, 1944,
	1946, 1947, 1949, 1951, 1953, 1954, 1956, 1958, 1960, 1961, 1963, 1965, 1967, 1968, 1970, 1972,
	1975, 1976, 1978, 1980, 1982, 1983, 1985, 1987, 1989, 1990, 1992, 1994, 1996, 1997, 1999, 2001,
	2003, 2004, 2006, 2008, 2010, 2011, 2013, 2015, 2017, 2019, 2021, 2022, 2024, 2026, 2028, 2029,
	2032, 2033, 2035, 2037, 2039, 2041, 2043, 2044, 2047, 2048, 2050, 2052, 2054, 2056, 2058, 2059,
	2062, 2063, 2065, 2067, 2069, 2071, 2073, 2074, 2077, 2078, 2080, 2082, 2084, 2086, 2088, 2089,
	2092, 2093, 2095, 2097, 2099, 2101, 2103, 2104, 2107, 2108, 2110, 2112, 2114, 2116, 2118, 2119,
	2122, 2123, 2125, 2127, 2129, 2131, 2133, 2134, 2137, 2139, 2141, 2142, 2145, 2146, 2148, 2150,
	2153, 2154, 2156, 2158, 2160, 2162, 2164, 2165, 2168, 2170, 2172, 2173, 2176, 2177, 2179, 2181,
	2185, 2186, 2188, 2190, 2192, 2194, 2196, 2197, 2200, 2202, 2204, 2205, 2208, 2209, 2211, 2213,
	2216, 2218, 2220, 2222, 2223, 2226, 2227, 2230, 2232, 2234, 2236, 2238, 2239, 2242, 2243, 2246,
	2249, 2251, 2253, 2255, 2256, 2259, 2260, 2263, 2265, 2267, 2269, 2271, 2272, 2275, 2276, 2279,
	2281, 2283, 2285, 2287, 2288, 2291, 2292, 2295, 2297, 2299, 2301, 2303, 2304, 2307, 2308, 2311,
	2315, 2317, 2319, 2321, 2322, 2325, 2326, 2329, 2331, 2333, 2335, 2337, 2338, 2341, 2342, 2345,
	2348, 2350, 2352, 2354, 2355, 2358, 2359, 2362, 2364, 2366, 2368, 2370, 2371, 2374, 2375, 2378,
	2382, 2384, 2386, 2388, 2389, 2392, 2393, 2396, 2398, 2400, 2402, 2404, 2407, 2410, 2411, 2414,
	2417, 2419, 2421, 2423, 2424, 2427, 2428, 2431, 2433, 2435, 2437, 2439, 2442, 2445, 2446, 2449,
	2452, 2454, 2456, 2458, 2459, 2462, 2463, 2466, 2468, 2470, 2472, 2474, 2477, 2480, 2481, 2484,
	2488, 2490, 2492, 2494, 2495, 2498, 2499, 2502, 2504, 2506, 2508, 2510, 2513, 2516, 2517, 2520,
	2524, 2526, 2528, 2530, 2531, 2534, 2535, 2538, 2540, 2542, 2544, 2546, 2549, 2552, 2553, 2556,
	2561, 2563, 2565, 2567, 2568, 2571, 2572, 2575, 2577, 2579, 2581, 2583, 2586, 2589, 2590, 2593,
};

// The registers' operators (M1, M2, C1, C2) as OpmChannel has them.
static const uint8_t opmOrder[4] = {0, 2, 1, 3};

// A whole sine as attenuation, with bit 15 for the sign.
static uint16_t opmSine[1024];

static inline void opmTables(void) {
	if (opmSine[0]) {
		return;
	}
	for (unsigned n = 1024; n--;) {
		opmSine[n] = (uint16_t) (opmQuarter[(n & 0x100 ? ~n : n) & 0xff] | (n & 0x200) << 6);
	}
}

// An operator's sample, 14 bits, at a place in its sine and an attenuation in the sine's steps.
static inline int32_t opmWave(uint32_t index, uint32_t attenuation) {
	uint32_t const sum = opmSine[index & 1023] + attenuation;
	int32_t const sign = -(int32_t) (sum >> 15), level = opmPower[sum & 255] >> (sum >> 8 & 31);
	return (level ^ sign) - sign;
}

// The YM3012's 10 bits of mantissa and 3 of exponent: what is below the mantissa is lost.
static inline int16_t opmDac(int32_t sum) {
	if (sum < -32768) {
		return -32768;
	}
	if (sum > 32767) {
		return 32767;
	}
	uint32_t const size = (uint32_t) (sum ^ sum >> 31) >> 9;
	return (int16_t) (size ? sum & -(1 << (32 - __builtin_clz(size))) : sum);
}

// What the LFO gives over a run of samples
struct OpmSweep {
	uint32_t end;  // the first sample past the run
	int32_t vibrato;
	uint32_t tremolo;
};
#endif

#define OPM_Y struct Opm* y
#define OPM_INLINE static inline __attribute__((always_inline))

// A key code and fraction moved by some 64ths of a semitone, as the phase's step.
static inline uint32_t OPM_NAME(Step)(const struct Opm* y, unsigned channel, const struct OpmOperator* o, int32_t vibrato) {
	unsigned const code = y->regs[0x28 + channel] & 0x7f, sensitivity = y->regs[0x38 + channel] >> 4 & 7;
	// Three of every four notes are there. (The one past an octave's last runs into the next.)
	int32_t place = (int32_t) (((code & 15) - (code >> 2 & 3)) << 6 | y->regs[0x30 + channel] >> 2);
	unsigned octave = code >> 4;
	uint32_t step = 0;
	place += o->coarse;
	if (sensitivity) {
		place += sensitivity < 6 ? vibrato >> (6 - sensitivity) : vibrato * (1 << (sensitivity - 5));
	}
	if (place < 0) {
		place += 768;
		if (!octave--) {
			step = opmSteps[0] * 32u >> 7;
		}
	} else if (place >= 768) {
		place -= 768;
		if (place >= 768) {
			place -= 768;
			++octave;
		}
		if (++octave > 7) {
			step = opmSteps[767] * 32u;
		}
	}
	if (!step) {
		step = opmSteps[place] * 32u >> (7 - octave);
	}
	return (step + (uint32_t) (int32_t) o->detune) * o->multiple >> 1;
}

static inline uint8_t OPM_NAME(Rate)(unsigned rate, unsigned scaling) {
	return (uint8_t) (!rate ? 0 : rate + scaling < 63 ? rate + scaling : 63);
}

// What an operator takes from the registers.
static void OPM_NAME(Refresh)(OPM_Y, unsigned channel, unsigned slot) {
	struct OpmOperator* const o = &y->channels[channel].operators[opmOrder[slot]];
	const uint8_t* const r = &y->regs[0x40 + 8 * slot + channel];
	unsigned const key = y->regs[0x28 + channel] >> 2 & 31, scaling = key >> (3 - (r[0x40] >> 6));
	unsigned const detune = opmDetunes[key][r[0] >> 4 & 3], sustain = r[0xa0] >> 4;
	o->detune = (int8_t) (r[0] & 0x40 ? -(int) detune : (int) detune);
	o->multiple = r[0] & 15 ? (uint8_t) ((r[0] & 15) << 1) : 1;
	o->coarse = opmCoarse[r[0x80] >> 6];
	o->level = (uint16_t) ((r[0x20] & 0x7fu) << 3);
	o->sustain = (uint16_t) ((sustain == 15 ? 31u : sustain) << 5);
	o->tremolo = r[0x60] >> 7;
	o->rates[OPM_ATTACK] = OPM_NAME(Rate)((r[0x40] & 31u) << 1, scaling);
	o->rates[OPM_DECAY] = OPM_NAME(Rate)((r[0x60] & 31u) << 1, scaling);
	o->rates[OPM_SUSTAIN] = OPM_NAME(Rate)((r[0x80] & 31u) << 1, scaling);
	o->rates[OPM_RELEASE] = OPM_NAME(Rate)((r[0xa0] & 15u) << 2 | 2, scaling);
	o->step = OPM_NAME(Step)(y, channel, o, 0);
}

static inline unsigned OPM_NAME(Pins)(const struct Opm* y) {
	return y->regs[0x1b] >> 6;
}

static inline uint32_t OPM_NAME(Period)(const struct Opm* y, unsigned timer) {
	return timer ? (256u - y->regs[0x12]) << 10 : (1024u - (y->regs[0x10] << 2 | (y->regs[0x11] & 3u))) << 6;
}

static inline void OPM_NAME(Flags)(OPM_Y, unsigned status) {
	bool const before = y->status, after = status;
	y->status = (uint8_t) status;
	if (before != after) {
		OPM_IRQ(y, after);
	}
}

// Register 0x14: the flags' resets, then the timers' starts and stops.
static inline void OPM_NAME(Mode)(OPM_Y, uint8_t data) {
	y->regs[0x14] = data;
	OPM_NAME(Flags)(y, y->status & ~(data >> 4 & 3u));
	for (unsigned timer = 0; timer < 2; ++timer) {
		bool const run = data >> timer & 1;
		if (!run) {
			y->left[timer] = 0;
		} else if (!y->running[timer]) {
			y->left[timer] = OPM_NAME(Period)(y, timer) - (timer ? y->samples * 64u : 0);
		}
		y->running[timer] = run;
	}
}

static inline void OPM_NAME(Address)(OPM_Y, uint8_t address) {
	y->address = address;
}

static inline void OPM_NAME(Write)(OPM_Y, uint8_t data) {
	unsigned const address = y->address, channel = address & 7;
	OPM_WRITTEN(y, address, data);
	y->busy = 64;
	y->changed = 1;
	if (address == 0x14) {
		OPM_NAME(Mode)(y, data);
	} else if (address == 0x19) {
		y->regs[data & 0x80 ? 0x1a : 0x19] = data;
	} else if (address != 0x1a) {
		y->regs[address] = data;
	}
	if (address >= 0x40) {
		OPM_NAME(Refresh)(y, channel, address >> 3 & 3);
	} else if (address >= 0x28 && address < 0x38) {
		for (unsigned slot = 0; slot < 4; ++slot) {
			OPM_NAME(Refresh)(y, channel, slot);
		}
	} else if (address == 0x08) {
		unsigned const at = 4 * (data & 7);
		y->lines = (y->lines & ~(15u << at)) | (data >> 3 & 15u) << at;
	} else if (address == 0x1b) {
		OPM_CT(y, data >> 6);
	}
}

// The operators look at their keys, and it is seen which channels there is anything of.
static void OPM_NAME(Look)(OPM_Y) {
	uint32_t const keys = y->csm ? 0xffffffffu : y->lines;
	for (uint32_t moved = keys ^ y->keys; moved; moved &= moved - 1) {
		unsigned const n = (unsigned) __builtin_ctz(moved);
		struct OpmOperator* const o = &y->channels[n >> 2].operators[n & 3];
		if (!(keys >> n & 1)) {
			o->state = OPM_RELEASE;
		} else if (o->state != OPM_ATTACK) {
			o->state = OPM_ATTACK;
			o->phase = 0;
			if (o->rates[OPM_ATTACK] >= 62) {
				o->attenuation = 0;
			}
		}
	}
	y->keys = keys;
	y->csm = y->changed = 0;
	y->looked = 0;
	y->active = 0;
	for (unsigned n = 0; n < 32; ++n) {
		const struct OpmOperator* const o = &y->channels[n >> 2].operators[n & 3];
		y->active |= (uint8_t) ((o->state != OPM_RELEASE || o->attenuation < OPM_SILENT) << (n >> 2));
	}
}

// Some samples' noise, two steps each: a 17-bit register fed its bits 16 and 13, exclusive or'd and inverted, and
// the bit channel 8 hears, taken from it at the noise's own pace. The latter for each sample, if there's
// somewhere to put it.
static inline void OPM_NAME(Noise)(OPM_Y, unsigned samples, uint8_t* heard) {
	unsigned const pace = ~y->regs[0x0f] & 31u;
	uint32_t noise = y->noise;
	unsigned count = y->noiseCount;
	uint8_t out = y->noiseOut;
	for (unsigned left = 2 * samples; left;) {
		// Up to 14 steps come from bits that are there already.
		unsigned const steps = heard ? 2 : left < 14 ? left : 14;
		noise = noise << steps | (~(noise >> (17 - steps) ^ noise >> (14 - steps)) & ((1u << steps) - 1));
		left -= steps;
		count += steps;
		if (count > pace) {
			// Taken once count was past the pace, and every pace + 1 steps since: the last of those
			unsigned const first = pace + 1 > count - steps + 1 ? pace + 1 : count - steps + 1;
			count = (count - first) % (pace + 1);
			out = noise >> (17 + count) & 1;
		}
		if (heard) {
			*heard++ = out;
		}
	}
	y->noise = noise & 0x1ffffff;
	y->noiseCount = (uint8_t) count;
	y->noiseOut = out;
}

// The noise and the LFO over some samples. Returns how many runs of one LFO level it wrote.
static unsigned OPM_NAME(Sweep)(OPM_Y, unsigned samples, struct OpmSweep* sweep, uint8_t* heard) {
	unsigned const rate = y->regs[0x18], waveform = y->regs[0x1b] & 3;
	int32_t const depth = y->regs[0x1a] & 0x7f;
	uint32_t const step = (16u | (rate & 15)) << (rate >> 4);
	unsigned runs = 0;
	for (unsigned done = 0; done < samples;) {
		unsigned length = samples - done;
		if (y->regs[0x01] & 2) {
			y->lfo = 0;
		} else {
			y->lfo = (y->lfo + step) & 0x3fffffff;
			uint32_t const room = ~y->lfo & 0x3fffff;
			length = (length - 1) * step > room ? room / step + 1 : length;
			y->lfo += (length - 1) * step;
		}
		uint8_t const place = (uint8_t) (y->lfo >> 22);
		uint8_t up, bend;
		switch (waveform) {
		case 0:
			up = place ^ 0xff;
			bend = place;
			break;
		case 1:
			up = place & 0x80 ? 0 : 0xff;
			bend = up ^ 0x80;
			break;
		case 2:
			up = (uint8_t) ((place & 0x80 ? place : place ^ 0xff) << 1);
			bend = place & 0x40 ? up : up ^ 0xff;
			break;
		default:
			up = bend = y->lfoNoise[place];
			break;
		}
		OPM_NAME(Noise)(y, length, heard ? heard + done : NULL);
		y->lfoNoise[(place + 1) & 0xff] = (uint8_t) (y->noise >> 17);
		done += length;
		uint32_t const tremolo = up * (y->regs[0x19] & 0x7fu) >> 7;
		int32_t const vibrato = (int8_t) bend * depth >> 7;
		if (!runs || sweep[runs - 1].tremolo != tremolo || sweep[runs - 1].vibrato != vibrato) {
			sweep[runs].tremolo = tremolo;
			sweep[runs++].vibrato = vibrato;
		}
		sweep[runs - 1].end = done;
	}
	return runs;
}

// A step of an operator's envelope. Returns how many steps on the next one is that can move it.
static inline unsigned OPM_NAME(Envelope)(struct OpmOperator* o, uint32_t counter) {
	unsigned attenuation = o->attenuation;
	if (o->state == OPM_ATTACK && !attenuation) {
		o->state = OPM_DECAY;
	}
	if (o->state == OPM_DECAY && attenuation >= o->sustain) {
		o->state = OPM_SUSTAIN;
	}
	unsigned const rate = o->rates[o->state], shift = rate >> 2;
	uint32_t const wait = 0x7ffu >> shift;
	if (rate < 2 || (o->state == OPM_ATTACK ? rate >= 62 : attenuation == OPM_LEAST)) {
		return OPM_BLOCK;
	}
	if (!(counter & wait)) {
		unsigned const move = opmMoves[rate] >> 4 * (counter >> (shift < 11 ? 11 - shift : 0) & 7) & 15;
		if (o->state == OPM_ATTACK) {
			attenuation -= ((attenuation + 1) * move + 15) >> 4;
		} else {
			attenuation = attenuation + move < OPM_LEAST ? attenuation + move : OPM_LEAST;
		}
		o->attenuation = (uint16_t) attenuation;
		if (o->state == OPM_ATTACK ? !attenuation : o->state == OPM_DECAY && attenuation >= o->sustain) {
			return 1;
		}
	}
	return (counter | wait) + 1 - counter;
}

// Some samples of a channel with its envelopes and the LFO still, added to the sum. It is made once for
// each algorithm (8 for the first operator alone, heard only in its own feedback).
OPM_INLINE void OPM_NAME(Voice)(struct OpmChannel* c, unsigned algorithm, unsigned feedback, const uint32_t* steps,
		const uint32_t* levels, const uint8_t* heard, int32_t* sum, unsigned samples) {
	uint32_t p0 = c->operators[0].phase, p1 = c->operators[1].phase, p2 = c->operators[2].phase, p3 = c->operators[3].phase;
	uint32_t const s0 = steps[0], s1 = steps[1], s2 = steps[2], s3 = steps[3];
	uint32_t const l0 = levels[0], l1 = levels[1], l2 = levels[2], l3 = levels[3];
	int32_t prior = c->prior, last = c->last;
	int32_t const fed = feedback ? -1 : 0;
	unsigned const shift = 10 - feedback;
	for (unsigned n = 0; n < samples; ++n) {
		p0 += s0;
		int32_t const o1 = opmWave((p0 >> 10) + (uint32_t) ((prior + last) >> shift & fed), l0);
		prior = last;
		last = o1;
		if (algorithm == 8) {
			continue;
		}
		p1 += s1;
		p2 += s2;
		p3 += s3;
		bool const second = algorithm == 0 || (algorithm >= 3 && algorithm <= 6);
		int32_t const o2 = opmWave((p1 >> 10) + (uint32_t) (second ? o1 >> 1 : 0), l1);
		int32_t const m3 = algorithm == 0 || algorithm == 2 ? o2 : algorithm == 1 ? o1 + o2 : algorithm == 5 ? o1 : 0;
		int32_t const o3 = opmWave((p2 >> 10) + (uint32_t) (m3 >> 1), l2);
		int32_t o4;
		if (heard) {
			o4 = heard[n] ? -(int32_t) l3 : (int32_t) l3;
		} else {
			int32_t const m4 = algorithm == 2 ? o1 + o3 : algorithm == 3 ? o2 + o3 : algorithm == 5 ? o1 : algorithm < 5 ? o3 : 0;
			o4 = opmWave((p3 >> 10) + (uint32_t) (m4 >> 1), l3);
		}
		sum[n] += o4 + (algorithm >= 4 ? o2 : 0) + (algorithm >= 5 ? o3 : 0) + (algorithm == 7 ? o1 : 0);
	}
	if (algorithm == 8) {
		p1 += s1 * samples;
		p2 += s2 * samples;
		p3 += s3 * samples;
	}
	c->operators[0].phase = p0;
	c->operators[1].phase = p1;
	c->operators[2].phase = p2;
	c->operators[3].phase = p3;
	c->prior = (int16_t) prior;
	c->last = (int16_t) last;
}

static void OPM_NAME(Play)(struct OpmChannel* c, unsigned algorithm, unsigned feedback, const uint32_t* steps,
		const uint32_t* levels, const uint8_t* heard, int32_t* sum, unsigned samples) {
	if (heard) {
		// (Only channel 8 has it, so it needs no loops of its own.)
		OPM_NAME(Voice)(c, algorithm, feedback, steps, levels, heard, sum, samples);
		return;
	}
	switch (algorithm) {
#define OPM_CASE(a) \
	case a: \
		OPM_NAME(Voice)(c, a, feedback, steps, levels, NULL, sum, samples); \
		break;
	OPM_CASE(0)
	OPM_CASE(1)
	OPM_CASE(2)
	OPM_CASE(3)
	OPM_CASE(4)
	OPM_CASE(5)
	OPM_CASE(6)
	OPM_CASE(7)
	OPM_CASE(8)
#undef OPM_CASE
	default:
		break;
	}
}

// A block of a channel's samples, added to the sum. False if there were none to add.
static bool OPM_NAME(Channel)(OPM_Y, unsigned channel, const struct OpmSweep* sweep, unsigned runs, const uint8_t* heard,
		int32_t* sum, unsigned samples) {
	struct OpmChannel* const c = &y->channels[channel];
	struct OpmOperator* const o = c->operators;
	bool const active = y->active >> channel & 1;
	unsigned const control = y->regs[0x20 + channel], sensitivity = y->regs[0x38 + channel];
	unsigned const algorithm = control & 7, feedback = control >> 3 & 7;
	unsigned awake = 0;
	for (unsigned n = 0; n < 4; ++n) {
		awake |= o[n].state < OPM_SUSTAIN || o[n].attenuation < OPM_LEAST;
	}
	if (!awake) {
		// Nothing moves until a key: the last sound goes through the feedback.
		for (unsigned n = samples < 3 ? samples : 3; n--;) {
			c->prior = c->last;
			c->last = active ? 0 : c->last;
		}
		return false;
	}
	bool const tremolo = (sensitivity & 3) && (o[0].tremolo | o[1].tremolo | o[2].tremolo | o[3].tremolo);
	bool const vibrato = sensitivity >> 4 & 7;
	// Which operators go to the output, and those the output needs nothing of but the feedback
	unsigned const carriers = algorithm < 4 ? 8 : algorithm == 4 ? 10 : algorithm < 7 ? 14 : 15;
	uint32_t steps[4] = {o[0].step, o[1].step, o[2].step, o[3].step}, levels[4];
	uint32_t counter = y->envelope;
	unsigned tick = 2u - y->envelopePart, run = 0;
	bool given = false, moved = true, turned = true;
	if (!tremolo && !vibrato) {
		runs = 1;
	}
	for (unsigned done = 0; done < samples;) {
		if (done == tick) {
			unsigned next = OPM_BLOCK;
			++counter;
			for (unsigned n = 0; n < 4; ++n) {
				unsigned const wait = OPM_NAME(Envelope)(&o[n], counter);
				next = wait < next ? wait : next;
			}
			counter += next - 1;
			tick += 3 * next;
			moved = true;
		}
		if (runs > 1 && done == sweep[run].end) {
			++run;
			moved = turned = true;
		}
		unsigned end = runs > 1 ? sweep[run].end : samples;
		end = tick < end ? tick : end;
		if (vibrato && turned) {
			turned = false;
			for (unsigned n = 0; n < 4; ++n) {
				steps[n] = OPM_NAME(Step)(y, channel, &o[n], sweep[run].vibrato);
			}
		}
		if (!active) {
			for (unsigned n = 0; n < 4; ++n) {
				o[n].phase += steps[n] * (end - done);
			}
			c->prior = c->last;
			done = end;
			continue;
		}
		if (moved) {
			unsigned sounding = 0;
			moved = false;
			for (unsigned n = 0; n < 4; ++n) {
				unsigned level = o[n].attenuation + o[n].level;
				if (tremolo && o[n].tremolo) {
					level += sweep[run].tremolo << ((sensitivity & 3) - 1);
				}
				if (n == 3 && heard) {
					// (An envelope in the last 12 dB is heard here.)
					level = level < OPM_LEAST ? level : OPM_LEAST;
					levels[n] = (level ^ OPM_LEAST) << 1;
					sounding |= (unsigned) (level < OPM_LEAST) << n;
				} else if (o[n].attenuation > OPM_SILENT || level >= OPM_NOTHING) {
					levels[n] = OPM_LEAST << 2;
				} else {
					levels[n] = level << 2;
					sounding |= 1u << n;
				}
			}
			given = (sounding & carriers) && control & 0xc0;
		}
		if (given) {
			OPM_NAME(Play)(c, algorithm, feedback, steps, levels, heard ? heard + done : NULL, sum + done, end - done);
		} else {
			OPM_NAME(Play)(c, 8, feedback, steps, levels, NULL, sum + done, end - done);
		}
		done = end;
	}
	for (unsigned n = 0; n < 4; ++n) {
		// Past hearing, only an attack brings it back, from the sine's start.
		o[n].phase = o[n].state != OPM_ATTACK && o[n].attenuation > OPM_SILENT ? 0 : o[n].phase & 0xfffff;
	}
	return active && control & 0xc0;
}

// Samples with nothing written and no key from the CSM mode among them.
static void OPM_NAME(Make)(OPM_Y, uint32_t samples, int16_t* out) {
	while (samples) {
		struct OpmSweep sweep[OPM_BLOCK];
		int32_t sums[2][OPM_BLOCK], sum[OPM_BLOCK];
		uint8_t heard[OPM_BLOCK];
		if (y->changed || y->looked == 4096) {
			OPM_NAME(Look)(y);
		} else {
			++y->looked;
		}
		unsigned length = 4097u - y->looked;
		length = length < OPM_BLOCK ? length : OPM_BLOCK;
		length = samples < length ? samples : length;
		y->looked = (uint16_t) (y->looked + length - 1);
		bool const noise = y->regs[0x0f] & 0x80;
		unsigned const runs = OPM_NAME(Sweep)(y, length, sweep, noise ? heard : NULL);
		memset(sums[0], 0, length * sizeof(int32_t));
		memset(sums[1], 0, length * sizeof(int32_t));
		for (unsigned channel = 0; channel < 8; ++channel) {
			unsigned const sides = y->regs[0x20 + channel] >> 6;
			if (sides == 1 || sides == 2) {
				OPM_NAME(Channel)(y, channel, sweep, runs, noise && channel == 7 ? heard : NULL, sums[sides - 1], length);
				continue;
			}
			memset(sum, 0, length * sizeof(int32_t));
			if (OPM_NAME(Channel)(y, channel, sweep, runs, noise && channel == 7 ? heard : NULL, sum, length)) {
				for (unsigned n = 0; n < length; ++n) {
					sums[0][n] += sum[n];
					sums[1][n] += sum[n];
				}
			}
		}
		for (unsigned n = 0; n < length; ++n) {
			*out++ = opmDac(sums[0][n]);
			*out++ = opmDac(sums[1][n]);
		}
		unsigned const part = y->envelopePart + length;
		y->envelope = (y->envelope + part / 3) & 0x3fff;
		y->envelopePart = part % 3;
		y->samples = (y->samples + length) & 15;
		samples -= length;
	}
}

static inline uint32_t OPM_NAME(Due)(const struct Opm* y, uint32_t clocks) {
	return (clocks >> 6) + ((y->part + (clocks & 63)) >> 6);
}

// The timers after some clocks. True if A ran out.
static inline bool OPM_NAME(Pass)(OPM_Y, uint32_t clocks) {
	unsigned status = y->status;
	bool ran = false;
	for (unsigned timer = 0; timer < 2; ++timer) {
		if (!y->running[timer]) {
			continue;
		}
		if (clocks < y->left[timer]) {
			y->left[timer] -= clocks;
			continue;
		}
		uint32_t const period = OPM_NAME(Period)(y, timer);
		y->left[timer] = period - (clocks - y->left[timer]) % period;
		status |= y->regs[0x14] >> 2 & 1u << timer;
		ran = ran || !timer;
	}
	OPM_NAME(Flags)(y, status);
	return ran;
}

static uint32_t OPM_NAME(Run)(OPM_Y, uint32_t clocks, int16_t* out) {
	uint32_t made = 0;
	y->busy = (uint8_t) (clocks < y->busy ? y->busy - clocks : 0);
	while (clocks) {
		bool const csm = y->regs[0x14] & 0x80 && y->running[0];
		uint32_t const length = csm && y->left[0] < clocks ? y->left[0] : clocks;
		uint32_t const samples = OPM_NAME(Due)(y, length);
		OPM_NAME(Make)(y, samples, out + 2 * made);
		y->part = (y->part + length) & 63;
		made += samples;
		clocks -= length;
		if (OPM_NAME(Pass)(y, length) && csm) {
			y->csm = y->changed = 1;
		}
	}
	return made;
}

static inline void OPM_NAME(Samples)(OPM_Y, uint32_t samples, int16_t* out) {
	OPM_NAME(Run)(y, samples * 64, out);
}

static inline uint8_t OPM_NAME(Status)(const struct Opm* y, uint32_t ahead) {
	unsigned status = y->status;
	for (unsigned timer = 0; timer < 2; ++timer) {
		if (y->running[timer] && y->left[timer] <= ahead) {
			status |= y->regs[0x14] >> 2 & 1u << timer;
		}
	}
	return (uint8_t) (status | (ahead < y->busy ? 0x80 : 0));
}

static inline unsigned OPM_NAME(Irq)(const struct Opm* y, uint32_t ahead) {
	return (OPM_NAME(Status)(y, ahead) & 3) != 0;
}

static inline uint32_t OPM_NAME(NextTimer)(const struct Opm* y) {
	uint32_t const a = y->running[0] ? y->left[0] : UINT32_MAX, b = y->running[1] ? y->left[1] : UINT32_MAX;
	return a < b ? a : b;
}

static inline uint32_t OPM_NAME(NextIrq)(const struct Opm* y) {
	uint32_t const a = y->running[0] && y->regs[0x14] & 4 ? y->left[0] : UINT32_MAX;
	uint32_t const b = y->running[1] && y->regs[0x14] & 8 ? y->left[1] : UINT32_MAX;
	return y->status ? 0 : a < b ? a : b;
}

// After a save state is put back: what picks from a table, sets a shift or counts to a value it waits
// for, to the range the chip gives it, and what the registers say worked out again, so that a state from
// elsewhere can't read past a table. (No-ops for any state the chip saved itself.)
static inline void OPM_NAME(Loaded)(OPM_Y) {
	opmTables();
	y->status &= 3;
	y->part &= 63;
	y->busy = y->busy <= 64 ? y->busy : 64;
	y->samples &= 15;
	y->csm = y->csm != 0;
	y->changed = y->changed != 0;
	y->looked = y->looked <= 4096 ? y->looked : 4096;
	y->envelope &= 0x3fff;
	y->envelopePart %= 3;
	y->noiseCount &= 31;
	y->noiseOut &= 1;
	y->noise &= 0x1ffffff;
	if ((y->noise & 0x1ffff) == 0x1ffff) {
		y->noise = 1;  // it would stay so
	}
	y->lfo &= 0x3fffffff;
	for (unsigned timer = 0; timer < 2; ++timer) {
		y->running[timer] = y->regs[0x14] >> timer & 1;
		y->left[timer] = y->running[timer] ? (y->left[timer] - 1) % (timer ? 0x40000 : 0x10000) + 1 : 0;
	}
	for (unsigned channel = 0; channel < 8; ++channel) {
		struct OpmChannel* const c = &y->channels[channel];
		c->prior = c->prior < -8191 ? -8191 : c->prior > 8191 ? 8191 : c->prior;
		c->last = c->last < -8191 ? -8191 : c->last > 8191 ? 8191 : c->last;
		for (unsigned slot = 0; slot < 4; ++slot) {
			c->operators[slot].phase &= 0xfffff;
			c->operators[slot].attenuation &= 0x3ff;
			c->operators[slot].state &= 3;
			OPM_NAME(Refresh)(y, channel, slot);
		}
	}
}

static inline void OPM_NAME(Clear)(OPM_Y) {
	memset(y->regs, 0, sizeof(y->regs));
	memset(&y->regs[0x20], 0xc0, 8);
	y->running[0] = y->running[1] = 0;
	y->left[0] = y->left[1] = 0;
	y->lines = y->keys = 0;
	y->csm = 0;
	y->changed = 1;
	memset(y->channels, 0, sizeof(y->channels));
	for (unsigned n = 0; n < 32; ++n) {
		y->channels[n >> 2].operators[n & 3].state = OPM_RELEASE;
		y->channels[n >> 2].operators[n & 3].attenuation = OPM_LEAST;
		OPM_NAME(Refresh)(y, n >> 2, n & 3);
	}
}

static inline void OPM_NAME(Reset)(OPM_Y) {
	OPM_NAME(Clear)(y);
	OPM_NAME(Flags)(y, 0);
	OPM_CT(y, 0);
}

static inline void OPM_NAME(Power)(OPM_Y) {
	opmTables();
	memset(y, 0, sizeof(*y));
	y->noise = 1;
	OPM_NAME(Clear)(y);
}

#undef OPM_Y
#undef OPM_INLINE
#undef OPM_NAME
#undef OPM_IRQ
#undef OPM_CT
#undef OPM_WRITTEN
