/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Begun from ares's (ISC); see LICENSES/ISC-ares.txt. */

// The V9938's functions (v9938.h has its state and where it's from). Included by a machine after it defines:
//   V9938_NAME(x)         a prefix for the functions made here
//   V9938_BUS             the machine's type, passed through to the hooks
//   V9938_STATE(m)        the machine's struct V9938
//   V9938_PICTURE(m)      the picture drawn on, an array of uint16_t
//   V9938_ROW(m, y)       where line y (0 the top border's first) is drawn, an offset into the picture
//                         V9938_DOTS long, or -1 for a line not shown
//   V9938_IRQ(m, level)   the interrupt output now (1 asserted)
//   V9938_FRAME(m)        the frame's last line ended
//   V9938_ALL_SPRITES(m)  (optional) whether a line's sprites past its fourth or eighth are drawn too, which the
//                         chip doesn't do. Its status and collisions stay the chip's
// A V9958 is the same with v9958 set in its state, after Power and before Loaded. It adds what its Technical
// Data Book lists: scrolling across, YJK colours, commands in every mode and a wait for the CPU.
// and gets:
//   V9938_NAME(Run)(m, clocks)     runs it on; a machine calls it before using a port, and by Quiet's end
//   V9938_NAME(Quiet)(m)           the clocks until it might next change the interrupt output
//   V9938_NAME(Status)(m), V9938_NAME(DataRead)(m), V9938_NAME(DataWrite)(m, v), V9938_NAME(Control)(m, v),
//   V9938_NAME(Palette)(m, v), V9938_NAME(Indirect)(m, v)   its ports 0 to 3
//   V9938_NAME(Wait)(m)            for a V9958, before a port is used: runs it on until the CPU's last access is
//                                  done, if R#25 asks, and gives the clocks the CPU is held for
//   V9938_NAME(Power)(m), which keeps the video RAM, and V9938_NAME(Loaded)(m), after a save state

#include <string.h>

#ifndef V9938_ALL_SPRITES
#define V9938_ALL_SPRITES(m) 0
#endif

enum { V9938_NOT_SHOWN = 0xFFFF };
// The modes, M1 to M5 from bit 0
enum { V9938_G1 = 0, V9938_T1 = 1, V9938_MC = 2, V9938_G2 = 4, V9938_G3 = 8, V9938_T2 = 9, V9938_G4 = 12, V9938_G5 = 16,
	V9938_G6 = 20, V9938_G7 = 28 };
// What commands work as outside Graphics 4 to 7 when a V9958's R#25 lets them: as in Graphics 7, by its
// coordinates. (Its bytes are taken to be in the order the CPU has them in the mode, not in Graphics 7's.)
enum { V9938_ANY = 32 };
// The line's moments: the borders' and the display's ends (Data Book, appendix 7-1), and where its lines are
// counted and its sprites found (the left border's start) and its line interrupt comes (the right border's)
enum { V9938_BORDER = 202, V9938_DISPLAY = 258, V9938_DISPLAY_END = 1282, V9938_BLANK = 1341 };

// The clocks an access by the CPU or a command can start at: with the screen off, with sprites off, a bitmap
// with sprites, characters with sprites, and text (measured; a character mode with sprites off wasn't, and
// uses the bitmap's)
enum { V9938_SLOTS_BLANK, V9938_SLOTS_PLAIN, V9938_SLOTS_SPRITES, V9938_SLOTS_CHARACTERS, V9938_SLOTS_TEXT, V9938_SLOTS };
static const uint16_t V9938_NAME(SlotTimes)[] = {
	0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104, 112, 120, 164, 172, 180, 188, 196, 204, 212, 220, 228, 236, 244, 252, 260,
	268, 276, 292, 300, 308, 316, 324, 332, 340, 348, 356, 364, 372, 380, 388, 396, 404, 420, 428, 436, 444, 452, 460, 468, 476,
	484, 492, 500, 508, 516, 524, 532, 548, 556, 564, 572, 580, 588, 596, 604, 612, 620, 628, 636, 644, 652, 660, 676, 684, 692,
	700, 708, 716, 724, 732, 740, 748, 756, 764, 772, 780, 788, 804, 812, 820, 828, 836, 844, 852, 860, 868, 876, 884, 892, 900,
	908, 916, 932, 940, 948, 956, 964, 972, 980, 988, 996, 1004, 1012, 1020, 1028, 1036, 1044, 1060, 1068, 1076, 1084, 1092, 1100,
	1108, 1116, 1124, 1132, 1140, 1148, 1156, 1164, 1172, 1188, 1196, 1204, 1212, 1220, 1228, 1268, 1276, 1284, 1292, 1300, 1308,
	1316, 1324, 1334, 1344, 1352, 1360, 0xFFFF,
	6, 14, 22, 30, 38, 46, 54, 62, 70, 78, 86, 94, 102, 110, 118, 162, 170, 182, 188, 214, 220, 246, 252, 278, 310, 316, 342, 348, 374,
	380, 406, 438, 444, 470, 476, 502, 508, 534, 566, 572, 598, 604, 630, 636, 662, 694, 700, 726, 732, 758, 764, 790, 822, 828,
	854, 860, 886, 892, 918, 950, 956, 982, 988, 1014, 1020, 1046, 1078, 1084, 1110, 1116, 1142, 1148, 1174, 1206, 1212, 1266,
	1274, 1282, 1290, 1298, 1306, 1314, 1322, 1332, 1342, 1350, 1358, 1366, 0xFFFF,
	28, 92, 162, 170, 188, 220, 252, 316, 348, 380, 444, 476, 508, 572, 604, 636, 700, 732, 764, 828, 860, 892, 956, 988, 1020, 1084,
	1116, 1148, 1212, 1264, 1330, 0xFFFF,
	32, 96, 166, 174, 188, 220, 252, 316, 348, 380, 444, 476, 508, 572, 604, 636, 700, 732, 764, 828, 860, 892, 956, 988, 1020, 1084,
	1116, 1148, 1212, 1268, 1334, 0xFFFF,
	2, 10, 18, 26, 34, 42, 50, 58, 66, 166, 174, 182, 190, 198, 206, 214, 222, 312, 408, 504, 600, 696, 792, 888, 984, 1080, 1176, 1206,
	1214, 1222, 1230, 1238, 1246, 1254, 1262, 1270, 1278, 1286, 1294, 1302, 1310, 1318, 1326, 1336, 1346, 1354, 1362, 0xFFFF,
};
// The first slot at or after each even clock (the next line's first past the last), made from the above
static uint16_t V9938_NAME(NextSlot)[V9938_SLOTS][V9938_CLOCKS / 2];

static void V9938_NAME(MakeSlots)(void) {
	const uint16_t* times = V9938_NAME(SlotTimes);
	for (int kind = 0; kind < V9938_SLOTS; kind++) {
		uint16_t const first = times[0];
		for (int i = 0; i < V9938_CLOCKS / 2; i++) {
			while (*times < i * 2) {
				times++;
			}
			V9938_NAME(NextSlot)[kind][i] = *times == 0xFFFF ? (uint16_t) (V9938_CLOCKS + first) : *times;
		}
		while (*times != 0xFFFF) {
			times++;
		}
		times++;
	}
}

static inline int V9938_NAME(Mode)(const struct V9938* v) {
	return (v->reg[1] >> 4 & 1) | (v->reg[1] >> 2 & 2) | (v->reg[0] << 1 & 0x1C);
}
static inline bool V9938_NAME(IsBitmap)(int mode) {
	return mode == V9938_G4 || mode == V9938_G5 || mode == V9938_G6 || mode == V9938_G7;
}
static inline bool V9938_NAME(IsText)(int mode) {
	return mode == V9938_T1 || mode == V9938_T2;
}
static inline bool V9938_NAME(Interleaved)(int mode) {
	return (mode & 0x14) == 0x14;
}

static inline int V9938_NAME(CommandMode)(const struct V9938* v) {
	int const mode = V9938_NAME(Mode)(v);
	return !V9938_NAME(IsBitmap)(mode) && v->reg[25] & 0x40 ? V9938_ANY : mode;
}

// An address as the chips see it: in Graphics 6 and 7 its lowest bit chooses the half
static inline uint32_t V9938_NAME(Physical)(int mode, uint32_t address) {
	address &= 0x1FFFF;
	return V9938_NAME(Interleaved)(mode) ? address >> 1 | (address & 1) << 16 : address;
}

static inline int V9938_NAME(LineClocks)(const struct V9938* v) {
	return v->reg[9] & 0x30 ? 1365 : V9938_CLOCKS;
}
static inline int V9938_NAME(Lines)(const struct V9938* v) {
	return v->reg[9] & 2 ? V9938_LINES_PAL : V9938_LINES_NTSC;
}
static inline int V9938_NAME(Height)(const struct V9938* v) {
	return v->reg[9] & 0x80 ? 212 : 192;
}
// The line the display begins at: after the sync, the erased lines and the border, moved by R#18
static inline int V9938_NAME(FirstLine)(const struct V9938* v) {
	int const up = (int8_t) v->reg[18] >> 4;
	return V9938_TOP + (v->reg[9] & 2 ? 53 : 26) - (v->reg[9] & 0x80 ? 10 : 0) - up;
}

// The line of the next field in which the count of displayed lines ends. It goes on until then, through the sync, and a line
// interrupt can be set for those lines too (measured: openMSX's doc/internal/vdp-status-race/nt-field.md)
static inline int V9938_NAME(ResetLine)(const struct V9938* v) {
	return 15 - ((int8_t) v->reg[18] >> 4);
}

static inline void V9938_NAME(Poll)(V9938_BUS* m) {
	const struct V9938* const v = &V9938_STATE(m);
	V9938_IRQ(m, (v->frameFlag && v->reg[1] & 0x20) || (v->lineFlag && v->reg[0] & 0x10));
}

static inline uint16_t V9938_NAME(Dot)(unsigned r, unsigned g, unsigned b) {
	return (uint16_t) ((r << 2 | r >> 1) << 10 | (g << 2 | g >> 1) << 5 | (b << 2 | b >> 1));
}
static inline void V9938_NAME(SetColor)(struct V9938* v, int i) {
	v->color[i] = V9938_NAME(Dot)(v->palette[i] >> 4 & 7, v->palette[i] >> 8 & 7, v->palette[i] & 7);
}
// Graphics 7's: three bits of green, three of red and two of blue
static inline uint16_t V9938_NAME(Direct)(uint8_t c) {
	unsigned const b = c & 3;
	return V9938_NAME(Dot)(c >> 2 & 7, c >> 5, b << 1 | b >> 1);
}

// A V9958's YJK: a brightness for each dot, and the colour for the four together in their low three bits; with
// attributes (R#25's YAE), a dot with bit 3 set is one of the palette's
static uint16_t V9938_NAME(Yjk)(const struct V9938* v, const uint8_t* dots, unsigned dot) {
	unsigned const at = dot & ~3u;
	#define V9938_LOW(i) (dots[(at + (i)) * 2] & 7)
	uint8_t const own = dots[dot * 2];
	if (v->reg[25] & 0x10 && own & 8) {
		return v->color[own >> 4];
	}
	int const y = own >> 3, k = ((V9938_LOW(0) | V9938_LOW(1) << 3) ^ 32) - 32, j = ((V9938_LOW(2) | V9938_LOW(3) << 3) ^ 32) - 32;
	#undef V9938_LOW
	int const mixed[3] = { y + j, y + k, (5 * y - 2 * j - k) >> 2 };
	uint16_t out = 0;
	for (int i = 0; i < 3; i++) {
		out = (uint16_t) (out << 5 | (mixed[i] < 0 ? 0 : mixed[i] > 31 ? 31 : mixed[i]));
	}
	return out;
}

// --- The background

// Whether the even page shows in place of the odd one R#2 chose: by the field (R#9's EO) or by time (R#13)
static inline bool V9938_NAME(EvenPage)(const struct V9938* v) {
	return (v->reg[9] & 4 && !v->field) || (v->reg[13] && v->blinkOn);
}

// The next of the line's groups: a character's or as much of a bitmap (16 half-dots), or in text 24 half-dots.
// The tables' registers hold their addresses' high bits, and the bits below what a mode uses are ANDed with
// what it counts, which is why programs set them all.
static void V9938_NAME(Fetch)(struct V9938* v, int mode, unsigned g) {
	unsigned const y = (v->y + v->reg[23]) & 0xFF;
	uint32_t names = (uint32_t) (v->reg[2] & 0x7F) << 10 | 0x3FF;
	uint32_t const patterns = (uint32_t) (v->reg[4] & 0x3F) << 11 | 0x7FF;
	uint32_t const colors = (uint32_t) (v->reg[10] & 7) << 14 | (uint32_t) v->reg[3] << 6 | 0x3F;
	const uint8_t* const vram = v->vram;
	uint8_t* out = v->dots + g * 16;
	uint8_t bits, color;
	// A V9958's scroll by whole groups, round one page or the two that R#2's highest bit chooses between.
	// (Text isn't: the Data Book doesn't say what it does.)
	bool even = false;
	if (!V9938_NAME(IsText)(mode)) {
		g += v->reg[26];
		if (v->reg[25] & 1) {
			even = !(g & 32);
			names &= even ? 0x17FFF : 0x1FFFF;
		}
		g &= 31;
	}
	switch (mode) {
	case V9938_G1:
	case V9938_G2:
	case V9938_G3: {
		unsigned const name = vram[names & (0x1FC00 | (y >> 3) << 5 | g)];
		if (mode == V9938_G1) {
			bits = vram[patterns & (0x1F800 | name << 3 | (y & 7))];
			color = vram[colors & (0x1FFC0 | name >> 3)];
		} else {
			unsigned const at = (y >> 6) << 11 | name << 3 | (y & 7);
			bits = vram[patterns & (0x1E000 | at)];
			color = vram[colors & (0x1E000 | at)];
		}
		for (int i = 0; i < 8; i++, bits = (uint8_t) (bits << 1), out += 2) {
			out[0] = out[1] = bits & 0x80 ? color >> 4 : color & 15;
		}
		return;
	}
	case V9938_MC: {
		unsigned const name = vram[names & (0x1FC00 | (y >> 3) << 5 | g)];
		color = vram[patterns & (0x1F800 | name << 3 | (y >> 2 & 7))];
		memset(out, color >> 4, 8);
		memset(out + 8, color & 15, 8);
		return;
	}
	case V9938_T1:
	case V9938_T2: {
		out = v->dots + g * 24;
		int const wide = mode == V9938_T1 ? 2 : 1;
		for (unsigned i = 0; i < (mode == V9938_T1 ? 2u : 4u); i++) {
			unsigned at, ink = v->reg[7];
			if (mode == V9938_T1) {
				at = names & (0x1FC00 | ((y >> 3) * 40 + g * 2 + i));
			} else {
				unsigned const place = (y >> 3) * 80 + g * 4 + i;
				at = names & (0x1F000 | place);
				if (v->blinkOn && vram[colors & (0x1FE00 | place >> 3)] >> (~place & 7) & 1) {
					ink = v->reg[12];
				}
			}
			bits = vram[patterns & (0x1F800 | (unsigned) vram[at] << 3 | (y & 7))];
			for (int x = 0; x < 6; x++, bits = (uint8_t) (bits << 1)) {
				for (int n = 0; n < wide; n++) {
					*out++ = bits & 0x80 ? ink >> 4 & 15 : ink & 15;
				}
			}
		}
		return;
	}
	case V9938_G4:
	case V9938_G5: {
		uint32_t const page = names & (V9938_NAME(EvenPage)(v) ? 0x17FFF : 0x1FFFF);
		const uint8_t* const in = vram + (page & (0x18000 | y << 7)) + g * 4;
		for (int i = 0; i < 4; i++, out += 4) {
			if (mode == V9938_G4) {
				out[0] = out[1] = in[i] >> 4;
				out[2] = out[3] = in[i] & 15;
			} else {
				out[0] = in[i] >> 6, out[1] = in[i] >> 4 & 3, out[2] = in[i] >> 2 & 3, out[3] = in[i] & 3;
			}
		}
		return;
	}
	case V9938_G6:
	case V9938_G7: {
		// (Its address is a bit higher than R#2 has it, and the chips' halves take turns: v->vram's order)
		uint32_t const page = v->reg[2] & 0x20 && !even && !V9938_NAME(EvenPage)(v) ? 0x8000 : 0;
		const uint8_t* const in = vram + (page | y << 7) + g * 4;
		for (int i = 0; i < 8; i++, out += 2) {
			color = in[(i >> 1) | (i & 1) << 16];
			if (mode == V9938_G6) {
				out[0] = color >> 4, out[1] = color & 15;
			} else {
				out[0] = out[1] = color;
			}
		}
		return;
	}
	default:
		memset(out, 0, 16);
		return;
	}
}

// --- The sprites

static void V9938_NAME(Collide)(struct V9938* v, int x) {
	if (!v->collision) {
		v->collision = 1;
		// (Data Book, 2.8: counted from 12 dots left of the display and 8 lines above it)
		v->collisionX = (uint16_t) (x + 12);
		v->collisionY = (uint16_t) (v->y + 8);
	}
}

// The line's sprites into v->sprites. All at once as its left border begins: the chip finds them through the
// line before, and reads them in the border between.
static void V9938_NAME(FindSprites)(struct V9938* v, int mode, bool all) {
	v->spritesShown = 0;
	if (!v->display || !(v->reg[1] & 0x40) || v->reg[8] & 2 || V9938_NAME(IsText)(mode)) {
		return;
	}
	bool const second = mode >= V9938_G3;
	int const most = second ? 8 : 4, last = second ? 216 : 208;
	int const big = v->reg[1] >> 1 & 1, zoom = v->reg[1] & 1;
	int const size = 8 << big;
	uint32_t const attributes = (uint32_t) (v->reg[11] & 3) << 15 | (uint32_t) v->reg[5] << 7 | 0x7F;
	uint32_t const patterns = (uint32_t) (v->reg[6] & 0x3F) << 11 | 0x7FF;
	unsigned const y = (v->y + v->reg[23]) & 0xFF;
	#define V9938_SPRITE_BYTE(a) v->vram[V9938_NAME(Physical)(mode, a)]
	struct {
		int16_t x;
		uint16_t bits;
		uint8_t color;
	} found[32];
	int count = 0, n;
	for (n = 0; n < 32; n++) {
		uint32_t const place = attributes & ((second ? 0x1FE00u : 0x1FF80u) | (unsigned) n << 2);
		unsigned const top = V9938_SPRITE_BYTE(place);
		if (top == (unsigned) last) {
			break;
		}
		unsigned const row = (y - top - 1) & 0xFF;
		if (row >= (unsigned) size << zoom) {
			continue;
		}
		if (count == most) {
			if (!v->overflow) {
				v->overflow = 1;
				v->lastSprite = (uint8_t) n;
			}
			if (!all) {
				break;
			}
		}
		unsigned const inside = row >> zoom;
		unsigned const pattern = V9938_SPRITE_BYTE(place + 2) & (big ? 0xFC : 0xFF);
		uint32_t const shape = patterns & (0x1F800 | pattern << 3 | inside);
		found[count].bits = (uint16_t) (V9938_SPRITE_BYTE(shape) << 8 | (big ? V9938_SPRITE_BYTE(shape | 16) : 0));
		found[count].color = second ? V9938_SPRITE_BYTE(attributes & (0x1FC00 | (unsigned) n << 4 | inside))
			: V9938_SPRITE_BYTE(place + 3) & 0x8F;
		found[count].x = (int16_t) (V9938_SPRITE_BYTE(place + 1) - (found[count].color & 0x80 ? 32 : 0));
		count++;
	}
	#undef V9938_SPRITE_BYTE
	if (!v->overflow) {
		v->lastSprite = (uint8_t) (n < 32 ? n : 31);
	}
	if (!count) {
		return;
	}
	memset(v->sprites, 0, sizeof(v->sprites));
	uint8_t solid[256] = { 0 };  // where a sprite that can collide is
	uint8_t group[256] = { 0 };  // the sprite without CC (from 1) that the shown dot belongs to
	bool const zero = v->reg[8] & 0x20;
	int head = 0;
	for (int i = 0; i < count; i++) {
		bool const joins = second && found[i].color & 0x40;
		if (!joins) {
			head = i + 1;
		} else if (!head) {
			continue;  // (CC: shown only beside a lower numbered sprite)
		}
		uint8_t const color = found[i].color & 15;
		if (second && !color && !zero) {
			continue;
		}
		bool const collides = i < most && (!second || !(found[i].color & 0x60));
		unsigned bits = found[i].bits;
		for (int x = found[i].x; bits & 0xFFFF; bits <<= 1) {
			for (int times = 0; times <= zoom; times++, x++) {
				if (!(bits & 0x8000) || x < 0 || x > 255) {
					continue;
				}
				if (collides) {
					if (solid[x]) {
						V9938_NAME(Collide)(v, x);
					}
					solid[x] = 1;
				}
				if (!color && !zero) {
					continue;
				}
				if (!v->sprites[x]) {
					v->sprites[x] = (uint8_t) (0x80 | color);
					group[x] = (uint8_t) head;
				} else if (joins && group[x] == head) {
					v->sprites[x] |= color;
				}
			}
		}
	}
	v->spritesShown = 1;
}

// --- Drawing

// Draws up to a clock of the line, with what the registers and the video RAM hold now
static void V9938_NAME(DrawTo)(V9938_BUS* m, int clock) {
	struct V9938* const v = &V9938_STATE(m);
	int const mode = V9938_NAME(Mode)(v);
	bool const shown = v->display && v->reg[1] & 0x40, text = V9938_NAME(IsText)(mode);
	int const shift = v->adjust * 4;
	if (shown) {
		// Each group is read some 30 clocks before it's drawn
		int const first = (text ? 270 : 232) - shift, each = text ? 48 : 32, count = text ? 20 : 32;
		while (v->groups < count && first + v->groups * each <= clock) {
			V9938_NAME(Fetch)(v, mode, v->groups++);
		}
	}
	if (v->row < 0) {
		return;
	}
	int end = (clock - V9938_BORDER) >> 1;
	end = end > V9938_DOTS ? V9938_DOTS : end;
	int x = v->drawn;
	if (x >= end) {
		return;
	}
	v->drawn = (uint16_t) end;
	uint16_t* const out = V9938_PICTURE(m) + v->row;
	bool const direct = mode == V9938_G7;
	// The backdrop, by even and odd half-dots
	uint16_t back[2];
	back[0] = back[1] = direct ? V9938_NAME(Direct)(v->reg[7]) : v->color[v->reg[7] & 15];
	if (mode == V9938_G5) {
		back[0] = v->color[v->reg[7] >> 2 & 3];
		back[1] = v->color[v->reg[7] & 3];
	}
	int const left = V9938_LEFT + (text ? 18 : 0) - shift / 2;
	int const right = shown ? left + (text ? 480 : 512) : left;
	// A V9958's scroll by dots, to the right, and the eight it can hide at the left. (Those it uncovers hold
	// nothing certain; here they're the border.)
	int const fine = shown && !text ? v->reg[27] * 2 : 0;
	int const from = left + (shown && !text && v->reg[25] & 2 ? 16 : fine);
	bool const yjk = direct && v->reg[25] & 8;
	for (; x < end && x < from; x++) {
		out[x] = back[x & 1];
	}
	bool const zero = v->reg[8] & 0x20;
	if (x < end && x < right) {
		int const stop = end < right ? end : right;
		uint16_t colors[2][16];
		for (int i = 0; i < 2; i++) {
			memcpy(colors[i], v->color, sizeof(colors[i]));
			colors[i][0] = zero ? v->color[0] : back[i];
		}
		if (!v->spritesShown) {
			if (yjk) {
				for (; x < stop; x++) {
					out[x] = V9938_NAME(Yjk)(v, v->dots, (unsigned) (x - left - fine) >> 1);
				}
			} else if (direct) {
				for (; x < stop; x++) {
					out[x] = V9938_NAME(Direct)(v->dots[x - left - fine]);
				}
			} else {
				for (; x < stop; x++) {
					out[x] = colors[x & 1][v->dots[x - left - fine] & 15];
				}
			}
		} else {
			// Graphics 7's sprites have colours of their own (Data Book, section 3)
			static const uint16_t fixed[16] = { 0x000, 0x002, 0x030, 0x032, 0x300, 0x302, 0x330, 0x332, 0x472, 0x007, 0x070, 0x077,
				0x700, 0x707, 0x770, 0x777 };
			for (; x < stop; x++) {
				uint8_t const sprite = v->sprites[(x - left) >> 1];
				if (!sprite) {
					uint8_t const dot = v->dots[x - left - fine];
					out[x] = yjk ? V9938_NAME(Yjk)(v, v->dots, (unsigned) (x - left - fine) >> 1) : direct ? V9938_NAME(Direct)(dot) : colors[x & 1][dot & 15];
				} else if (direct && !yjk) {
					uint16_t const c = fixed[sprite & 15];
					out[x] = V9938_NAME(Dot)(c >> 4 & 7, c >> 8, c & 7);
				} else {
					out[x] = v->color[mode == V9938_G5 ? sprite >> ((x - left) & 1 ? 0 : 2) & 3 : sprite & 15];
				}
			}
		}
	}
	for (; x < end; x++) {
		out[x] = back[x & 1];
	}
}

// --- The command engine

// The clocks between a command's accesses, measured: before the first, second and third of each step, and more
// for each new line (for LINE, each step across). Not measured: SRCH's, PSET's and POINT's, taken as LINE's,
// and the two that wait for the CPU, taken as the same work done by LMMV and HMMV.
static const uint8_t V9938_NAME(CommandTimes)[16][4] = {
	[4] = { 88, 0, 0, 0 },    // POINT: read
	[5] = { 88, 24, 0, 0 },   // PSET: read, write
	[6] = { 88, 0, 0, 0 },    // SRCH: read
	[7] = { 88, 24, 0, 32 },  // LINE: read, write
	[8] = { 72, 24, 0, 64 },  // LMMV: read, write
	[9] = { 64, 32, 24, 64 }, // LMMM: read, read, write
	[10] = { 72, 0, 0, 64 },  // LMCM: read
	[11] = { 72, 24, 0, 64 }, // LMMC: read, write
	[12] = { 48, 0, 0, 56 },  // HMMV: write
	[13] = { 64, 24, 0, 64 }, // HMMM: read, write
	[14] = { 40, 24, 0, 0 },  // YMMM: read, write
	[15] = { 48, 0, 0, 56 },  // HMMC: write
};

static inline unsigned V9938_NAME(ScreenWidth)(int mode) {
	return mode == V9938_G5 || mode == V9938_G6 ? 512 : 256;
}
static inline unsigned V9938_NAME(DotsInByte)(int mode) {
	return mode == V9938_G5 ? 4 : mode == V9938_G7 || mode == V9938_ANY ? 1 : 2;
}
static inline uint32_t V9938_NAME(DotAddress)(int mode, unsigned x, unsigned y) {
	x &= V9938_NAME(ScreenWidth)(mode) - 1;
	uint32_t const a = mode == V9938_G4 ? y << 7 | x >> 1 : mode == V9938_G5 ? y << 7 | x >> 2 : mode == V9938_G6 ? y << 8 | x >> 1 : y << 8 | x;
	return V9938_NAME(Physical)(mode, a);
}
static inline int V9938_NAME(DotShift)(int mode, unsigned x) {
	return mode == V9938_G7 || mode == V9938_ANY ? 0 : mode == V9938_G5 ? (int) (~x & 3) * 2 : (int) (~x & 1) * 4;
}

static uint8_t V9938_NAME(Logic)(int code, uint8_t source, uint8_t target) {
	if (code & 8 && !source) {
		return target;
	}
	switch (code & 7) {
	case 0: return source;
	case 1: return source & target;
	case 2: return source | target;
	case 3: return source ^ target;
	case 4: return (uint8_t) ~source;
	default: return target;
	}
}

// The steps in a line: NX's, or as many as reach the screen's edge
static void V9938_NAME(CommandLine)(struct V9938* v, int mode) {
	struct V9938Command* const c = &v->command;
	int const kind = c->code >> 4;
	bool const bytes = kind >= 12, back = c->argument & 4;
	unsigned const each = bytes ? V9938_NAME(DotsInByte)(mode) : 1, screen = V9938_NAME(ScreenWidth)(mode);
	c->ax = c->sx & (screen - 1) & ~(each - 1);
	c->bx = c->dx & (screen - 1) & ~(each - 1);
	unsigned steps = (c->nx ? c->nx : 512u) / each;
	steps = steps ? steps : 1;
	unsigned const target = back ? c->bx / each + 1 : (screen - c->bx) / each, source = back ? c->ax / each + 1 : (screen - c->ax) / each;
	if (kind == 14) {
		steps = target;  // (YMMM: from DX to the edge)
		c->ax = c->bx;
	}
	if (kind != 10 && steps > target) {
		steps = target;
	}
	if ((kind == 9 || kind == 10 || kind == 13) && steps > source) {
		steps = source;
	}
	c->left = (uint16_t) steps;
}

static void V9938_NAME(CommandStart)(struct V9938* v, uint8_t code) {
	struct V9938Command* const c = &v->command;
	int const mode = V9938_NAME(CommandMode)(v), kind = code >> 4;
	c->code = code;
	c->running = 0;
	c->phase = 0;
	if (kind < 4 || (!V9938_NAME(IsBitmap)(mode) && mode != V9938_ANY)) {
		return;
	}
	c->running = 1;
	c->found = kind == 6 ? 0 : c->found;
	c->at = v->clock + V9938_NAME(CommandTimes)[kind][3];
	c->data = 1;  // (R#44 has the first byte already)
	c->transfer = 0;
	V9938_NAME(CommandLine)(v, mode);
	if (kind <= 7) {
		c->ax = c->sx, c->bx = c->dx;
		c->left = 0;
		c->error = (uint16_t) ((c->nx - 1) >> 1) & 0x3FF;
	}
}

// A step done: on to the next dot or byte, and the next line at a line's end
static void V9938_NAME(CommandNext)(struct V9938* v, int mode, int32_t now) {
	struct V9938Command* const c = &v->command;
	int const kind = c->code >> 4;
	int const each = (kind >= 12 ? (int) V9938_NAME(DotsInByte)(mode) : 1) * (c->argument & 4 ? -1 : 1);
	c->phase = 0;
	c->at = now + V9938_NAME(CommandTimes)[kind][0];
	c->ax = (uint16_t) (c->ax + each);
	c->bx = (uint16_t) (c->bx + each);
	if (--c->left) {
		return;
	}
	int const down = c->argument & 8 ? -1 : 1;
	bool const reads = kind == 9 || kind == 10 || kind == 13 || kind == 14, writes = kind != 10;
	bool top = false;
	if (reads) {
		top |= down < 0 && !c->sy;
		c->sy = (c->sy + down) & 0x3FF;
	}
	if (writes) {
		top |= down < 0 && !c->dy;
		c->dy = (c->dy + down) & 0x3FF;
	}
	c->ny = (c->ny - 1) & 0x3FF;
	if (!c->ny || top) {
		c->running = 0;
		return;
	}
	c->at += V9938_NAME(CommandTimes)[kind][3];
	V9938_NAME(CommandLine)(v, mode);
}

// Whether it has an access to make: the two that take bytes from the CPU, and the one that gives them, wait
static inline bool V9938_NAME(CommandWants)(const struct V9938* v) {
	const struct V9938Command* const c = &v->command;
	int const kind = c->code >> 4;
	return c->running && ((kind != 11 && kind != 15) || c->data || c->phase) && (kind != 10 || !c->transfer);
}

// Its next access, in the slot at a clock
static void V9938_NAME(CommandAccess)(V9938_BUS* m, int32_t now) {
	struct V9938* const v = &V9938_STATE(m);
	struct V9938Command* const c = &v->command;
	int const mode = V9938_NAME(CommandMode)(v), kind = c->code >> 4;
	if (!V9938_NAME(IsBitmap)(mode) && mode != V9938_ANY) {
		c->running = 0;
		return;
	}
	const uint8_t* const times = V9938_NAME(CommandTimes)[kind];
	uint8_t const mask = mode == V9938_G7 || mode == V9938_ANY ? 0xFF : mode == V9938_G5 ? 3 : 15;
	// (R#45's MXS and MXD choose expansion RAM, which no MSX has: it reads as ones)
	bool const noSource = c->argument & 0x10, noTarget = c->argument & 0x20;
	#define V9938_READ(none, x, y) ((none) ? 0xFF : v->vram[V9938_NAME(DotAddress)(mode, x, y)])
	#define V9938_WRITE(value) do { \
		if (!noTarget) { \
			V9938_NAME(DrawTo)(m, now); \
			v->vram[V9938_NAME(DotAddress)(mode, c->bx, c->dy)] = (value); \
		} \
	} while (0)
	int const shift = V9938_NAME(DotShift)(mode, c->bx);
	switch (kind) {
	case 4:  // POINT
		c->color = V9938_READ(noSource, c->ax, c->sy) >> V9938_NAME(DotShift)(mode, c->ax) & mask;
		c->running = 0;
		return;
	case 6: {  // SRCH: until the colour (or with EQ, until another), or the edge
		// (EQ is ASCII's handbook's way round; Yamaha's data book has it the other)
		uint8_t const dot = V9938_READ(c->argument & 0x20, c->ax, c->sy) >> V9938_NAME(DotShift)(mode, c->ax) & mask;
		if ((dot == (c->color & mask)) != (c->argument >> 1 & 1)) {
			c->found = 1;
			c->border = c->ax & 0x1FF;
			c->running = 0;
			return;
		}
		c->ax = (uint16_t) (c->ax + (c->argument & 4 ? -1 : 1));
		c->running = c->ax < V9938_NAME(ScreenWidth)(mode);
		c->at = now + times[0];
		return;
	}
	case 12:  // HMMV
	case 15:  // HMMC
		V9938_WRITE(c->color);
		if (kind == 15) {
			c->data = 0;
			c->transfer = 1;
		}
		V9938_NAME(CommandNext)(v, mode, now);
		return;
	case 10:  // LMCM
		c->color = V9938_READ(noSource, c->ax, c->sy) >> V9938_NAME(DotShift)(mode, c->ax) & mask;
		c->transfer = 1;
		V9938_NAME(CommandNext)(v, mode, now);
		return;
	case 13:  // HMMM
	case 14:  // YMMM
		if (!c->phase) {
			c->source = V9938_READ(kind == 14 ? noTarget : noSource, c->ax, c->sy);
			c->phase = 1;
			c->at = now + times[1];
			return;
		}
		V9938_WRITE(c->source);
		V9938_NAME(CommandNext)(v, mode, now);
		return;
	case 9:  // LMMM
		if (!c->phase) {
			c->source = V9938_READ(noSource, c->ax, c->sy) >> V9938_NAME(DotShift)(mode, c->ax) & mask;
			c->phase = 1;
			c->at = now + times[1];
			return;
		}
		if (c->phase == 1) {
			c->target = V9938_READ(noTarget, c->bx, c->dy);
			c->phase = 2;
			c->at = now + times[2];
			return;
		}
		break;
	default:  // PSET, LINE, LMMV and LMMC
		if (!c->phase) {
			c->target = V9938_READ(noTarget, c->bx, c->dy);
			c->source = c->color & mask;
			c->phase = 1;
			c->at = now + times[1];
			if (kind == 11) {
				// (LMMC has its byte now: the CPU's next one can come before this dot is written)
				c->data = 0;
				c->transfer = 1;
			}
			return;
		}
		if (kind != 11) {
			c->source = c->color & mask;
		}
		break;
	}
	uint8_t const dot = V9938_NAME(Logic)(c->code & 15, c->source, c->target >> shift & mask) & mask;
	V9938_WRITE((uint8_t) ((c->target & ~(mask << shift)) | dot << shift));
	#undef V9938_READ
	#undef V9938_WRITE
	if (kind == 5) {
		c->running = 0;
		return;
	}
	if (kind == 7) {
		// LINE: a step along the longer side, and across when the shorter's sum says
		int const right = c->argument & 4 ? -1 : 1, down = c->argument & 8 ? -1 : 1;
		bool const tall = c->argument & 1;
		c->phase = 0;
		c->at = now + times[0];
		int const y = c->dy;
		bool across = false;
		if (c->error < c->ny) {
			c->error = (uint16_t) (c->error + c->nx);
			across = true;
			c->at += times[3];
		}
		c->error = (uint16_t) (c->error - c->ny) & 0x3FF;
		int nextY = y;
		if (tall || across) {
			nextY = y + down;
		}
		if (!tall || across) {
			c->bx = (uint16_t) (c->bx + right);
		}
		bool const done = c->left++ == c->nx || c->bx >= V9938_NAME(ScreenWidth)(mode) || nextY < 0;
		c->dy = (uint16_t) nextY & 0x3FF;
		c->running = !done;
		return;
	}
	V9938_NAME(CommandNext)(v, mode, now);
}

// --- Time

// The accesses up to a clock of this line: the CPU's before a command's. The chip chooses 16 clocks before a
// slot, so the CPU's request has to have come by then.
static void V9938_NAME(RunSlots)(V9938_BUS* m, int32_t to) {
	struct V9938* const v = &V9938_STATE(m);
	while (v->request || V9938_NAME(CommandWants)(v)) {
		int const mode = V9938_NAME(Mode)(v);
		int const kind = !v->display || !(v->reg[1] & 0x40) ? V9938_SLOTS_BLANK : V9938_NAME(IsText)(mode) ? V9938_SLOTS_TEXT :
			v->reg[8] & 2 ? V9938_SLOTS_PLAIN : V9938_NAME(IsBitmap)(mode) ? V9938_SLOTS_SPRITES : V9938_SLOTS_CHARACTERS;
		bool const command = V9938_NAME(CommandWants)(v);
		int32_t from = v->request ? v->requestAt + 16 : v->command.at;
		if (command && v->command.at < from) {
			from = v->command.at;
		}
		from = from < v->slotFree ? v->slotFree : from;
		from = from < 0 ? 0 : from;
		if (from >= to || from >= V9938_CLOCKS) {
			return;
		}
		int32_t const slot = V9938_NAME(NextSlot)[kind][(from + 1) >> 1 < V9938_CLOCKS / 2 ? (from + 1) >> 1 : V9938_CLOCKS / 2 - 1];
		if (slot >= to) {
			return;
		}
		v->slotFree = slot + 2;
		if (!v->request || v->requestAt + 16 > slot) {
			V9938_NAME(CommandAccess)(m, slot);
			continue;
		}
		uint32_t const address = V9938_NAME(Physical)(mode, (uint32_t) (v->reg[14] & 7) << 14 | v->pointer);
		if (v->request == 2) {
			V9938_NAME(DrawTo)(m, slot);
			v->vram[address] = v->requestData;
		} else {
			v->ahead = v->vram[address];
		}
		v->request = 0;
		v->pointer = (v->pointer + 1) & 0x3FFF;
		// (The carry reaches R#14 in the modes the TMS9918 doesn't have)
		if (!v->pointer && mode & 0x18) {
			v->reg[14] = (v->reg[14] + 1) & 7;
		}
	}
}

// The left border's start: which line this is, whether it's displayed, and its sprites
static void V9938_NAME(BeginLine)(V9938_BUS* m) {
	struct V9938* const v = &V9938_STATE(m);
	int const mode = V9938_NAME(Mode)(v);
	if (v->line == V9938_NAME(FirstLine)(v)) {
		v->y = 0;
		v->display = 1;
	} else if (v->line == V9938_NAME(ResetLine)(v)) {
		v->y = V9938_NOT_SHOWN;
	} else if (v->y != V9938_NOT_SHOWN) {
		v->y++;
	}
	if (v->display && v->y == V9938_NAME(Height)(v)) {
		v->display = 0;
		v->frameFlag = v->frameUntil < V9938_BORDER;
		V9938_NAME(Poll)(m);
	}
	v->adjust = (int8_t) ((int8_t) (v->reg[18] << 4) >> 4);
	v->drawn = 0;
	v->groups = 0;
	int const row = (int) v->line - V9938_TOP, rows = v->reg[9] & 2 ? V9938_SHOWN_PAL : V9938_SHOWN_NTSC;
	v->row = row < 0 || row >= rows ? -1 : V9938_ROW(m, row);
	V9938_NAME(FindSprites)(v, mode, V9938_ALL_SPRITES(m));
}

static void V9938_NAME(EndLine)(V9938_BUS* m) {
	struct V9938* const v = &V9938_STATE(m);
	int const clocks = V9938_NAME(LineClocks)(v);
	V9938_NAME(DrawTo)(m, clocks);
	v->drawn = V9938_DOTS;
	v->clock -= clocks;
	// (What's long past stays a line back, so that neither ever wraps)
	v->requestAt = v->requestAt < 0 ? -V9938_CLOCKS : v->requestAt - clocks;
	v->command.at = v->command.at < 0 ? -V9938_CLOCKS : v->command.at - clocks;
	v->slotFree -= clocks;
	v->slotFree = v->slotFree < 0 ? 0 : v->slotFree;
	v->stage = 0;
	v->row = -1;
	if (++v->line < V9938_NAME(Lines)(v)) {
		return;
	}
	v->line = 0;
	v->display = 0;
	v->field ^= 1;
	if (v->reg[13] && v->blinkLeft && !--v->blinkLeft) {
		// Each time is tens of frames; one of none leaves the other always
		int const on = v->reg[13] >> 4, off = v->reg[13] & 15;
		v->blinkOn = v->blinkOn ? !off : on != 0;
		v->blinkLeft = (uint8_t) ((v->blinkOn ? on : off) * 10);
	}
	V9938_FRAME(m);
}

static void V9938_NAME(Run)(V9938_BUS* m, int32_t clocks) {
	struct V9938* const v = &V9938_STATE(m);
	int32_t target = v->clock + clocks;
	for (;;) {
		int const line = V9938_NAME(LineClocks)(v);
		int const event = v->stage == 0 ? V9938_BORDER : v->stage == 1 ? V9938_DISPLAY_END : line;
		int32_t const to = target < event ? target : event;
		V9938_NAME(RunSlots)(m, to);
		v->clock = to;
		if (target < event) {
			return;
		}
		if (v->stage == 0) {
			v->stage = 1;
			if (!(v->reg[0] & 0x10)) {
				// Without its interrupt the flag isn't kept: it's up from its line's right border to about here, 8 or 9
				// CPU clocks before the next line's display (measured on a V9958: openMSX's doc/internal/vdp-status-race)
				v->lineFlag = 0;
			}
			V9938_NAME(BeginLine)(m);
		} else if (v->stage == 1) {
			v->stage = 2;
			if (v->y != V9938_NOT_SHOWN && v->y < 256 && ((v->y + v->reg[23]) & 0xFF) == v->reg[19]) {
				v->lineFlag = v->lineUntil < V9938_DISPLAY_END;
				V9938_NAME(Poll)(m);
			}
		} else {
			target -= line;
			v->frameUntil = v->lineUntil = 0;
			V9938_NAME(EndLine)(m);
		}
	}
}

static int32_t V9938_NAME(Quiet)(V9938_BUS* m) {
	const struct V9938* const v = &V9938_STATE(m);
	// The next line's start or end that can raise a flag: every line for the line interrupt, and otherwise
	// the one after the display
	int const line = V9938_NAME(LineClocks)(v);
	int32_t const next = v->stage == 0 ? V9938_BORDER : v->stage == 1 ? V9938_DISPLAY_END : line + V9938_BORDER;
	if (v->reg[0] & 0x10 || v->stage != 1) {
		return next - v->clock;
	}
	int lines = v->display && v->y != V9938_NOT_SHOWN ? V9938_NAME(Height)(v) - v->y : 1;
	lines = lines < 1 ? 1 : lines;
	return line - v->clock + (lines - 1) * line + V9938_BORDER;
}

// --- The ports

static void V9938_NAME(SetRegister)(V9938_BUS* m, unsigned r, uint8_t data) {
	struct V9938* const v = &V9938_STATE(m);
	struct V9938Command* const c = &v->command;
	static const uint8_t masks[24] = { 0x7E, 0x7B, 0x7F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF, 0xFB, 0xBF, 0x07, 0x03, 0xFF, 0xFF, 0x07, 0x0F, 0x0F,
		0xBF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	if (v->v9958 && r >= 25 && r <= 27) {
		V9938_NAME(DrawTo)(m, v->clock);
		v->reg[r] = data & (r == 25 ? 0x7F : r == 26 ? 0x3F : 7);
		return;
	}
	if (r < 24) {
		V9938_NAME(DrawTo)(m, v->clock);
		if (r == 0 && data & 0x10 && !(v->reg[0] & 0x10)) {
			v->lineFlag = 0;  // (a line that matched before its interrupt was on doesn't cause one)
		}
		v->reg[r] = data & masks[r];
		if (r < 2) {
			V9938_NAME(Poll)(m);
		} else if (r == 13) {
			v->blinkOn = v->reg[13] >> 4 != 0;
			v->blinkLeft = (uint8_t) ((v->blinkOn ? v->reg[13] >> 4 : v->reg[13] & 15) * 10);
		} else if (r == 16) {
			v->paletteLatched = 0;
		}
		return;
	}
	switch (r) {
	case 32: c->sx = (c->sx & 0x100) | data; return;
	case 33: c->sx = (uint16_t) ((c->sx & 0xFF) | (data & 1) << 8); return;
	case 34: c->sy = (c->sy & 0x300) | data; return;
	case 35: c->sy = (uint16_t) ((c->sy & 0xFF) | (data & 3) << 8); return;
	case 36: c->dx = (c->dx & 0x100) | data; return;
	case 37: c->dx = (uint16_t) ((c->dx & 0xFF) | (data & 1) << 8); return;
	case 38: c->dy = (c->dy & 0x300) | data; return;
	case 39: c->dy = (uint16_t) ((c->dy & 0xFF) | (data & 3) << 8); return;
	case 40: c->nx = (c->nx & 0x300) | data; return;
	case 41: c->nx = (uint16_t) ((c->nx & 0xFF) | (data & 3) << 8); return;
	case 42: c->ny = (c->ny & 0x300) | data; return;
	case 43: c->ny = (uint16_t) ((c->ny & 0xFF) | (data & 3) << 8); return;
	case 44:
		c->color = data;
		c->transfer = 0;
		if (!c->data) {
			c->data = 1;
			c->at = c->at < v->clock ? v->clock : c->at;
		}
		return;
	case 45: c->argument = data; return;
	case 46: V9938_NAME(CommandStart)(v, data); return;
	}
}

static inline int32_t V9938_NAME(Wait)(V9938_BUS* m) {
	const struct V9938* const v = &V9938_STATE(m);
	int32_t held = 0;
	while (v->reg[25] & 4 && v->request && held < V9938_CLOCKS) {
		V9938_NAME(Run)(m, 4);
		held += 4;
	}
	return held;
}

static uint8_t V9938_NAME(Status)(V9938_BUS* m) {
	struct V9938* const v = &V9938_STATE(m);
	struct V9938Command* const c = &v->command;
	v->latched = 0;
	uint8_t data = 0xFF;
	switch (v->reg[15]) {
	case 0:
		data = (uint8_t) (v->frameFlag << 7 | v->overflow << 6 | v->collision << 5 | v->lastSprite);
		v->frameFlag = v->overflow = v->collision = 0;
		// (The flags are cleared a little after they're read, and one that is set between is never seen, nor its
		// interrupt: these times and the line's were measured on two V9958s and a V9938, by openMSX's people, in
		// their doc/internal/vdp-status-race)
		v->frameUntil = (uint16_t) (v->clock + (v->v9958 ? 20 : 28));
		V9938_NAME(Poll)(m);
		return data;
	case 1:
		data = (uint8_t) (v->lineFlag | (v->v9958 ? 2 << 1 : 0));  // (its identification number is 0, a V9958's 2)
		if (v->reg[0] & 0x10) {  // (reading it clears only one that's kept for the interrupt)
			v->lineFlag = 0;
			v->lineUntil = (uint16_t) (v->clock + (v->v9958 ? 25 : 28));
			V9938_NAME(Poll)(m);
		}
		return data;
	case 2: {
		int const shift = v->adjust * 4;
		bool const side = v->clock < V9938_DISPLAY - shift || v->clock >= V9938_DISPLAY_END - shift;
		return (uint8_t) (c->transfer << 7 | !v->display << 6 | side << 5 | c->found << 4 | 0x0C | v->field << 1 | c->running);
	}
	case 3: return (uint8_t) v->collisionX;
	case 4: return (uint8_t) (0xFE | v->collisionX >> 8);
	case 5:
		data = (uint8_t) v->collisionY;
		v->collisionX = v->collisionY = 0;
		return data;
	case 6: return (uint8_t) (0xFC | v->collisionY >> 8);
	case 7:
		if (c->transfer && c->code >> 4 == 10) {
			c->at = c->at < v->clock ? v->clock : c->at;
		}
		c->transfer = 0;
		return c->color;
	case 8: return (uint8_t) c->border;
	case 9: return (uint8_t) (0xFE | c->border >> 8);
	}
	return data;
}

// A CPU access waits for a slot. One still waiting is lost to it, and it takes that one's slot.
static inline void V9938_NAME(Request)(struct V9938* v, uint8_t kind, uint8_t data) {
	if (!v->request) {
		v->requestAt = v->clock;
	}
	v->request = kind;
	v->requestData = data;
}

static uint8_t V9938_NAME(DataRead)(V9938_BUS* m) {
	struct V9938* const v = &V9938_STATE(m);
	v->latched = 0;
	V9938_NAME(Request)(v, 1, 0);
	return v->ahead;
}

static void V9938_NAME(DataWrite)(V9938_BUS* m, uint8_t data) {
	struct V9938* const v = &V9938_STATE(m);
	v->latched = 0;
	v->ahead = data;
	V9938_NAME(Request)(v, 2, data);
}

static void V9938_NAME(Control)(V9938_BUS* m, uint8_t data) {
	struct V9938* const v = &V9938_STATE(m);
	if (!v->latched) {
		v->latch = data;
		v->latched = 1;
		return;
	}
	v->latched = 0;
	if (data & 0x80) {
		V9938_NAME(SetRegister)(m, data & 0x3F, v->latch);
		return;
	}
	v->pointer = (uint16_t) ((data & 0x3F) << 8 | v->latch);
	if (!(data & 0x40)) {
		V9938_NAME(Request)(v, 1, 0);
	}
}

static void V9938_NAME(Palette)(V9938_BUS* m, uint8_t data) {
	struct V9938* const v = &V9938_STATE(m);
	if (!v->paletteLatched) {
		v->paletteLatch = data;
		v->paletteLatched = 1;
		return;
	}
	v->paletteLatched = 0;
	V9938_NAME(DrawTo)(m, v->clock);
	int const i = v->reg[16] & 15;
	v->palette[i] = (uint16_t) ((data & 7) << 8 | (v->paletteLatch & 0x77));
	V9938_NAME(SetColor)(v, i);
	v->reg[16] = (uint8_t) ((i + 1) & 15);
}

static void V9938_NAME(Indirect)(V9938_BUS* m, uint8_t data) {
	struct V9938* const v = &V9938_STATE(m);
	unsigned const r = v->reg[17] & 0x3F;
	if (r != 17) {
		V9938_NAME(SetRegister)(m, r, data);
	}
	if (!(v->reg[17] & 0x80)) {
		v->reg[17] = (uint8_t) ((r + 1) & 0x3F);
	}
}

static void V9938_NAME(Power)(V9938_BUS* m) {
	struct V9938* const v = &V9938_STATE(m);
	// The colours at reset, as 0GRB (Data Book, appendix 8)
	static const uint16_t colors[16] = { 0x000, 0x000, 0x611, 0x733, 0x117, 0x327, 0x151, 0x627, 0x171, 0x373, 0x661, 0x664, 0x411, 0x265,
		0x555, 0x777 };
	V9938_NAME(MakeSlots)();
	memset((uint8_t*) v + sizeof(v->vram), 0, sizeof(*v) - sizeof(v->vram));
	for (int i = 0; i < 16; i++) {
		v->palette[i] = colors[i];
		V9938_NAME(SetColor)(v, i);
	}
	v->reg[21] = 0x3B;
	v->reg[22] = 0x05;
	v->y = V9938_NOT_SHOWN;
	v->row = -1;
	V9938_NAME(Poll)(m);
}

static void V9938_NAME(Loaded)(V9938_BUS* m) {
	struct V9938* const v = &V9938_STATE(m);
	struct V9938Command* const c = &v->command;
	#define V9938_BOOL(x) ((x) = (x) ? 1 : 0)
	#define V9938_WITHIN(x, least, most) ((x) = (x) < (least) ? (least) : (x) > (most) ? (most) : (x))
	V9938_NAME(MakeSlots)();
	v->reg[14] &= 7, v->reg[15] &= 15, v->reg[16] &= 15;
	v->v9958 = v->v9958 != 0;
	v->reg[25] &= v->v9958 ? 0x7F : 0, v->reg[26] &= v->v9958 ? 0x3F : 0, v->reg[27] &= v->v9958 ? 7 : 0;
	for (int i = 0; i < 16; i++) {
		v->palette[i] &= 0x777;
		V9938_NAME(SetColor)(v, i);
	}
	v->pointer &= 0x3FFF;
	v->request = v->request > 2 ? 0 : v->request;
	V9938_BOOL(v->latched), V9938_BOOL(v->paletteLatched), V9938_BOOL(v->display), V9938_BOOL(v->field), V9938_BOOL(v->frameFlag);
	V9938_BOOL(v->lineFlag), V9938_BOOL(v->overflow), V9938_BOOL(v->collision), V9938_BOOL(v->blinkOn), V9938_BOOL(v->spritesShown);
	v->lastSprite &= 31;
	v->stage = v->stage > 2 ? 0 : v->stage;
	V9938_WITHIN(v->clock, 0, (v->stage == 0 ? V9938_BORDER : v->stage == 1 ? V9938_DISPLAY_END : V9938_NAME(LineClocks)(v)) - 1);
	V9938_WITHIN(v->requestAt, -4 * V9938_CLOCKS, 2 * V9938_CLOCKS);
	V9938_WITHIN(v->slotFree, 0, 2 * V9938_CLOCKS);
	V9938_WITHIN(v->line, 0, V9938_NAME(Lines)(v) - 1);
	v->y = v->y > 511 ? V9938_NOT_SHOWN : v->y;
	V9938_WITHIN(v->adjust, -8, 7);
	v->drawn = v->drawn > V9938_DOTS ? V9938_DOTS : v->drawn;
	v->groups = v->groups > 32 ? 32 : v->groups;
	int const row = (int) v->line - V9938_TOP, rows = v->reg[9] & 2 ? V9938_SHOWN_PAL : V9938_SHOWN_NTSC;
	v->row = !v->stage || row < 0 || row >= rows ? -1 : V9938_ROW(m, row);
	c->sx &= 0x1FF, c->dx &= 0x1FF, c->sy &= 0x3FF, c->dy &= 0x3FF, c->nx &= 0x3FF, c->ny &= 0x3FF;
	V9938_BOOL(c->running), V9938_BOOL(c->transfer), V9938_BOOL(c->found), V9938_BOOL(c->data);
	c->running = c->running && c->code >> 4 >= 4;
	c->phase = c->phase > 2 ? 0 : c->phase;
	c->border &= 0x1FF;
	V9938_WITHIN(c->at, -4 * V9938_CLOCKS, 2 * V9938_CLOCKS);
	c->error &= 0x3FF;
	if (c->running) {
		c->left = c->left || c->code >> 4 < 8 ? c->left : 1;
	}
	#undef V9938_BOOL
	#undef V9938_WITHIN
	V9938_NAME(Poll)(m);
}
