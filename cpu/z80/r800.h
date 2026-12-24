/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_R800_H
#define ARQULATORS_R800_H

#include "z80.h"

// ASCII's R800, the MSX turbo R's processor: the Z80's instructions, two that multiply, and a clock of its own
// (7.16 MHz there) in which most take one cycle for each byte. z80.inc makes it with Z80_R800 defined. Beside
// what z80.inc lists, whose Z80_STEP is then in these cycles, the includer defines
//   r800                          its struct R800 (an lvalue)
//   R800_ACCESS(address, fresh)   the cycles a memory access takes: in the DRAM beside it 1, or 2 when it's fresh
//   R800_IO(address)              the cycles a port takes (6 on the turbo R, once its slower bus is ready)
//   R800_REFRESHES(pc)            (optional) the cycles a refresh takes, 26 if it isn't there
//
// The timing is what others measured on a turbo R GT: openMSX's notes (doc/internal/r800test.txt,
// r800-refresh.txt, r800-call.txt and r800-djnz.txt, by Wouter Vermaelen) and Laurens Holst's table
// (map.grauw.nl/resources/z80instr.php). In those:
// - An access is fresh, a cycle longer, in another 256 bytes than the last or when it turns between fetching,
//   reading and writing. JP always makes the next fetch fresh, and JR and DJNZ do as the last bytes of 256.
// - Every 210 cycles the DRAM is refreshed for 26, before an instruction, and R counts one more. It waits for
//   the instruction after EI. (On the turbo R that's 25 once its slower bus is ready, and 28 with the program in a
//   cartridge: doc/internal/r800-timing.)
// - A CALL or RST costs the next instruction a cycle, unless that's RET or a POP of one byte.
// By the same programs this R800 comes within half a hundredth of the real one (tests/r800test.c), but for ports in
// a row, a hundredth slower here: the refresh perhaps goes on beside them.
// - An interrupt takes what's measured in doc/internal/r800-irq, but for mode 0's, which is taken to be mode 1's.
// Bits 3 and 5 of the flags haven't been measured, and are as on a Z80.
struct R800 {
	u16 page;     // the last access: which 256 bytes, and what it did in the upper byte (r800.inc)
	i16 refresh;  // cycles until the next refresh
	u8 late;      // after a CALL or RST
};

enum { R800_REFRESH = 210, R800_REFRESHING = 26 };

#endif
