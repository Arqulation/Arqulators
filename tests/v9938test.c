/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// v9938test [seed]: the V9938. Each mode's picture against one worked out here a dot at a time from the
// tables' layouts in the data book; sprites and their flags; each command's result against a plain loop,
// and its time with the screen off against the measured clocks; the CPU's accesses, the flags and
// interrupts; and save states filled with random bytes, run on.
#include "v9938.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Machine {
	struct V9938 vdp;
	uint16_t picture[V9938_SHOWN_PAL * V9938_DOTS];
	int irq, frames;
};
#define V9938_NAME(x) t##x
#define V9938_BUS struct Machine
#define V9938_STATE(m) ((m)->vdp)
#define V9938_PICTURE(m) ((m)->picture)
#define V9938_ROW(m, y) ((y) * V9938_DOTS)
#define V9938_IRQ(m, level) ((m)->irq = (level))
#define V9938_FRAME(m) ((m)->frames++)
#include "v9938.inc"

static struct Machine o;
static struct V9938* const v = &o.vdp;
static uint8_t flat[0x20000];  // the video RAM by the addresses programs use
static uint32_t seed = 1;
static int failures;
#define CHECK(x) do { if (!(x)) { if (failures++ < 40) printf("line %d: %s\n", __LINE__, #x); } } while (0)

static uint32_t rnd(void) {
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed;
}
static void set(int r, int data) {
	tControl(&o, (uint8_t) data);
	tControl(&o, (uint8_t) (0x80 | r));
}
static void setMode(int mode) {
	set(0, mode >> 1 & 0x0E);
	set(1, 0x40 | (mode & 1) << 4 | (mode & 2) << 2);
}
static void frame(void) {
	int const now = o.frames;
	while (o.frames == now) {
		tRun(&o, 500);
	}
}
static void fill(int mode) {
	for (uint32_t a = 0; a < sizeof(flat); a++) {
		flat[a] = (uint8_t) rnd();
		v->vram[tPhysical(mode, a)] = flat[a];
	}
}
static void power(int mode) {
	tPower(&o);
	o.frames = 0;
	setMode(mode);
	set(8, 2);
	for (int i = 0; i < 16; i++) {
		tPalette(&o, (uint8_t) (rnd() & 0x77));
		tPalette(&o, (uint8_t) (rnd() & 7));
	}
}
static uint16_t shown(int x, int y) {
	int const first = (v->reg[9] & 2 ? 53 : 26) - (v->reg[9] & 0x80 ? 10 : 0);
	return o.picture[(first + y) * V9938_DOTS + V9938_LEFT + x];
}

// A dot of a mode, by the data book, from tables on whole boundaries
static int dotOf(int mode, int x, int y) {
	uint32_t const names = (uint32_t) v->reg[2] << 10, patterns = (uint32_t) v->reg[4] << 11;
	uint32_t const colors = (uint32_t) v->reg[10] << 14 | (uint32_t) v->reg[3] << 6;
	int const cx = x / 16, cy = y / 8;
	int name, c, bit;
	switch (mode) {
	case V9938_G1:
		name = flat[names + (uint32_t) (cy * 32 + cx)];
		c = flat[colors + (uint32_t) name / 8];
		bit = flat[patterns + (uint32_t) (name * 8 + y % 8)] >> (7 - x / 2 % 8) & 1;
		return bit ? c >> 4 : c & 15;
	case V9938_G2:
	case V9938_G3:
		name = flat[names + (uint32_t) (cy * 32 + cx)];
		c = flat[(colors & 0x1E000) + (uint32_t) (y / 64 * 2048 + name * 8 + y % 8)];
		bit = flat[(patterns & 0x1E000) + (uint32_t) (y / 64 * 2048 + name * 8 + y % 8)] >> (7 - x / 2 % 8) & 1;
		return bit ? c >> 4 : c & 15;
	case V9938_MC:
		name = flat[names + (uint32_t) (cy * 32 + cx)];
		c = flat[patterns + (uint32_t) (name * 8 + y / 4 % 8)];
		return x / 8 % 2 ? c & 15 : c >> 4;
	case V9938_T1:
	case V9938_T2: {
		int const across = mode == V9938_T1 ? 40 : 80, wide = mode == V9938_T1 ? 12 : 6;
		x -= 18;
		if (x < 0 || x >= 480) {
			return v->reg[7] & 15;
		}
		int const place = cy * across + x / wide;
		name = flat[(mode == V9938_T1 ? names : names & 0x1F000) + (uint32_t) place];
		bit = flat[patterns + (uint32_t) (name * 8 + y % 8)] >> (7 - x % wide / (wide / 6)) & 1;
		c = v->reg[7];
		if (mode == V9938_T2 && v->blinkOn && flat[(colors & 0x1FE00) + (uint32_t) place / 8] >> (7 - place % 8) & 1) {
			c = v->reg[12];
		}
		return bit ? c >> 4 : c & 15;
	}
	case V9938_G4:
		c = flat[(names & 0x18000) + (uint32_t) (y * 128 + x / 4)];
		return x / 2 % 2 ? c & 15 : c >> 4;
	case V9938_G5:
		c = flat[(names & 0x18000) + (uint32_t) (y * 128 + x / 4)];
		return c >> (3 - x % 4) * 2 & 3;
	case V9938_G6:
		c = flat[(uint32_t) (v->reg[2] >> 5 & 1) << 16 | (uint32_t) (y * 256 + x / 2)];
		return x % 2 ? c & 15 : c >> 4;
	default:
		return flat[(uint32_t) (v->reg[2] >> 5 & 1) << 16 | (uint32_t) (y * 256 + x / 2)];
	}
}

static void pictures(void) {
	static const int modes[] = { V9938_G1, V9938_T1, V9938_MC, V9938_G2, V9938_G3, V9938_T2, V9938_G4, V9938_G5, V9938_G6, V9938_G7 };
	for (int i = 0; i < 80; i++) {
		int const mode = modes[i % 10];
		power(mode);
		fill(mode);
		int const page = (int) (rnd() & 3);
		set(9, (rnd() & 1 ? 0x80 : 0) | (rnd() & 1 ? 2 : 0));
		set(2, mode == V9938_G4 || mode == V9938_G5 ? page << 5 | 0x1F : mode >= V9938_G6 ? (page & 1) << 5 | 0x1F
			: mode == V9938_T2 ? page << 2 | 3 : page);
		set(4, mode == V9938_G2 || mode == V9938_G3 ? page << 2 | 3 : page + 4);
		set(3, mode == V9938_G2 || mode == V9938_G3 || mode == V9938_T2 ? 0xFF : (int) (rnd() & 0xFF));
		set(10, page);
		set(7, (int) rnd() & 0xFF);
		set(12, (int) rnd() & 0xFF);
		if (mode == V9938_T2 && i & 32) {
			set(13, 0x10);
		}
		int const scroll = i >= 40 ? (int) (rnd() & 0xFF) : 0;
		set(23, scroll);
		frame();
		frame();
		int const height = v->reg[9] & 0x80 ? 212 : 192;
		int wrong = 0;
		for (int y = 0; y < height; y++) {
			int const line = (y + scroll) & 0xFF;
			if (line >= 192 && mode < V9938_G4 && mode != V9938_T1 && mode != V9938_T2) {
				continue;  // (the tables' ends: rows a program doesn't fill)
			}
			for (int x = 0; x < 512; x++) {
				if (mode == V9938_T1 && line >= 200) {
					continue;
				}
				int const dot = dotOf(mode, x, line);
				uint16_t const back = mode == V9938_G5 ? v->color[v->reg[7] >> (x & 1 ? 0 : 2) & 3] : v->color[v->reg[7] & 15];
				wrong += shown(x, y) != (mode == V9938_G7 ? tDirect((uint8_t) dot) : dot ? v->color[dot] : back);
			}
		}
		if (wrong) {
			failures++;
			printf("mode %d, picture %d: %d dots wrong\n", mode, i, wrong);
		}
	}
	// The picture moved by R#18
	power(V9938_G4);
	fill(V9938_G4);
	set(2, 0x1F), set(7, 5);
	frame(), frame();
	uint16_t const corner = shown(0, 0), other = shown(200, 100);
	set(18, 0x13);
	frame(), frame();
	CHECK(shown(-6, -1) == corner && shown(194, 99) == other);
}

static void sprites(void) {
	power(V9938_G4);
	memset(v->vram, 0, sizeof(v->vram));
	set(8, 0), set(2, 0x1F);
	set(5, 0xEF), set(11, 0), set(6, 0x0F);  // attributes at 7600, colours at 7400, patterns at 7800
	memset(v->vram + 0x7800, 0xFF, 8);
	#define SPRITE(n, y, x, c) (v->vram[0x7600 + (n) * 4] = (y), v->vram[0x7601 + (n) * 4] = (x), v->vram[0x7602 + (n) * 4] = 0, \
		memset(v->vram + 0x7400 + (n) * 16, (c), 16))
	SPRITE(0, 9, 100, 1);
	SPRITE(1, 9, 104, 0x44);  // CC: joins sprite 0
	SPRITE(2, 9, 200, 8);
	SPRITE(3, 9, 40, 0x86);   // EC: 32 dots left
	SPRITE(4, 216, 0, 15);
	SPRITE(5, 9, 150, 15);    // hidden by the one before
	frame(), frame();
	CHECK(shown(200, 10) == v->color[1] && shown(207, 10) == v->color[1]);
	CHECK(shown(208, 10) == v->color[5] && shown(215, 17) == v->color[5]);
	CHECK(shown(216, 10) == v->color[4] && shown(224, 10) == v->color[0]);
	CHECK(shown(400, 10) == v->color[8] && shown(400, 9) == v->color[0] && shown(400, 18) == v->color[0]);
	CHECK(shown(16, 10) == v->color[6] && shown(300, 10) == v->color[0]);
	uint8_t s = tStatus(&o);
	CHECK(!(s & 0x60) && (s & 31) == 4);
	SPRITE(1, 9, 104, 4);     // two that collide
	frame(), frame();
	s = tStatus(&o);
	CHECK((s & 0x20) && shown(208, 10) == v->color[1]);
	set(15, 3);
	CHECK(tStatus(&o) == 104 + 12);
	set(15, 5);
	CHECK(tStatus(&o) == 10 + 8);
	set(15, 0);
	for (int i = 0; i < 10; i++) {
		SPRITE(i, 50, i * 20, 7);
	}
	SPRITE(10, 216, 0, 0);
	frame(), frame();
	s = tStatus(&o);
	CHECK((s & 0x40) && (s & 31) == 8);
	CHECK(shown(7 * 40, 51) == v->color[7] && shown(8 * 40, 51) == v->color[0]);
	// Twice the size, and 16 dots
	set(1, 0x43);
	memset(v->vram + 0x7800, 0xFF, 32);
	SPRITE(0, 99, 10, 3);
	SPRITE(1, 216, 0, 0);
	frame(), frame();
	CHECK(shown(20, 100) == v->color[3] && shown(20 + 63, 131) == v->color[3]);
	CHECK(shown(20 + 64, 100) == v->color[0] && shown(20, 132) == v->color[0]);
}

// A command to its end; its clocks
static int command(int code) {
	set(46, code);
	int clocks = 0;
	while (v->command.running && clocks < 100000000) {
		tRun(&o, 8);
		clocks += 8;
	}
	CHECK(!v->command.running);
	return clocks;
}
static void area(int sx, int sy, int dx, int dy, int nx, int ny, int color, int argument) {
	int const values[12] = { sx, sx >> 8, sy, sy >> 8, dx, dx >> 8, dy, dy >> 8, nx, nx >> 8, ny, ny >> 8 };
	set(17, 32);
	for (int i = 0; i < 12; i++) {
		tIndirect(&o, (uint8_t) values[i]);
	}
	tIndirect(&o, (uint8_t) color);
	tIndirect(&o, (uint8_t) argument);
}
static int get(const uint8_t* ram, int mode, int x, int y) {
	uint8_t const b = ram[tDotAddress(mode, (unsigned) x, (unsigned) y)];
	return mode == V9938_G7 ? b : mode == V9938_G5 ? b >> (3 - (x & 3)) * 2 & 3 : b >> (x & 1 ? 0 : 4) & 15;
}
static void put(uint8_t* ram, int mode, int x, int y, int c) {
	uint8_t* const b = &ram[tDotAddress(mode, (unsigned) x, (unsigned) y)];
	int const s = mode == V9938_G7 ? 0 : mode == V9938_G5 ? (3 - (x & 3)) * 2 : x & 1 ? 0 : 4, k = mode == V9938_G7 ? 255 : mode == V9938_G5 ? 3 : 15;
	*b = (uint8_t) ((*b & ~(k << s)) | (c & k) << s);
}
static int combine(int op, int s, int d) {
	if (op & 8 && !s) {
		return d;
	}
	op &= 7;
	return op == 0 ? s : op == 1 ? s & d : op == 2 ? s | d : op == 3 ? s ^ d : op == 4 ? ~s : d;
}

static uint8_t want[0x20000];
static void commands(void) {
	static const int modes[] = { V9938_G4, V9938_G5, V9938_G6, V9938_G7 };
	for (int i = 0; i < 400; i++) {
		int const mode = modes[i & 3], wide = mode == V9938_G5 || mode == V9938_G6 ? 512 : 256;
		int const each = mode == V9938_G5 ? 4 : mode == V9938_G7 ? 1 : 2, mask = mode == V9938_G7 ? 255 : mode == V9938_G5 ? 3 : 15;
		power(mode);
		fill(mode);
		if (i & 4) {
			set(1, v->reg[1] & ~0x40);
		}
		memcpy(want, v->vram, sizeof(want));
		int const nx = (int) (rnd() % 60) + 4, ny = (int) (rnd() % 12) + 1, color = (int) (rnd() & 0xFF), op = (int) (rnd() % 13);
		bool const left = rnd() & 1, up = rnd() & 1;
		int const tx = left ? -1 : 1, ty = up ? -1 : 1;
		int sx = (int) (rnd() % (unsigned) (wide - 160)) + 80, dx = (int) (rnd() % (unsigned) (wide - 160)) + 80;
		int const sy = (int) (rnd() % 200) + 20, dy = (int) (rnd() % 200) + 20, argument = left << 2 | up << 3;
		area(sx, sy, dx, dy, nx, ny, color, argument);
		int const kind = i / 8 % 6;
		int const bytes = nx / each > 0 ? nx / each : 1, bsx = sx & -each, bdx = dx & -each;
		switch (kind) {
		case 0:
			for (int y = 0; y < ny; y++) {
				for (int x = 0; x < bytes; x++) {
					want[tDotAddress(mode, (unsigned) (bdx + x * each * tx), (unsigned) (dy + y * ty))] = (uint8_t) color;
				}
			}
			command(0xC0);
			break;
		case 1:
			for (int y = 0; y < ny; y++) {
				for (int x = 0; x < bytes; x++) {
					want[tDotAddress(mode, (unsigned) (bdx + x * each * tx), (unsigned) (dy + y * ty))] =
						want[tDotAddress(mode, (unsigned) (bsx + x * each * tx), (unsigned) (sy + y * ty))];
				}
			}
			command(0xD0);
			break;
		case 2:
			for (int y = 0; y < ny; y++) {
				for (int x = bdx; x >= 0 && x < wide; x += each * tx) {
					want[tDotAddress(mode, (unsigned) x, (unsigned) (dy + y * ty))] = want[tDotAddress(mode, (unsigned) x, (unsigned) (sy + y * ty))];
				}
			}
			command(0xE0);
			break;
		case 3:
			for (int y = 0; y < ny; y++) {
				for (int x = 0; x < nx; x++) {
					int const tox = dx + x * tx, toy = dy + y * ty;
					put(want, mode, tox, toy, combine(op, color & mask, get(want, mode, tox, toy)));
				}
			}
			command(0x80 | op);
			break;
		case 4:
			for (int y = 0; y < ny; y++) {
				for (int x = 0; x < nx; x++) {
					int const tox = dx + x * tx, toy = dy + y * ty;
					put(want, mode, tox, toy, combine(op, get(want, mode, sx + x * tx, sy + y * ty), get(want, mode, tox, toy)));
				}
			}
			command(0x90 | op);
			break;
		case 5: {
			// The CPU sends every dot, the first through R#44 before the command, then watching TR
			uint8_t sent[64 * 16];
			for (int k = 0; k < nx * ny; k++) {
				sent[k] = (uint8_t) rnd();
				put(want, mode, dx + k % nx * tx, dy + k / nx * ty, combine(op, sent[k] & mask, get(want, mode, dx + k % nx * tx, dy + k / nx * ty)));
			}
			set(44, sent[0]);
			set(46, 0xB0 | op);
			set(15, 2);
			int waits = 0;
			for (int k = 1; k < nx * ny && waits < 1000000; waits++) {
				tRun(&o, 60);
				if (tStatus(&o) & 0x80) {
					set(44, sent[k++]);
				}
			}
			tRun(&o, 4000);
			CHECK(!v->command.running);
			break;
		}
		}
		if (memcmp(want, v->vram, sizeof(want))) {
			failures++;
			printf("command %d, mode %d, %d: wrong\n", kind, mode, i);
		}
	}
	// LMMC has its byte when it reads the dot: one that comes before that dot is written is the next one's
	for (int i = 0; i < 40; i++) {
		power(V9938_G4);
		fill(V9938_G4);
		area(0, 0, 10, 20, 30, 10, (int) rnd() & 15, 0);
		uint8_t sent[300];
		for (int k = 0; k < 300; k++) {
			sent[k] = (uint8_t) (rnd() & 15);
		}
		set(44, sent[0]);
		set(46, 0xB0);
		for (int k = 1; k < 300; k++) {
			for (int w = 0; w < 1000 && v->command.phase; w++) {
				tRun(&o, 8);
			}
			for (int w = 0; w < 1000 && v->command.data && !v->command.phase; w++) {
				tRun(&o, 8);
			}
			set(44, sent[k]);
		}
		tRun(&o, 4000);
		CHECK(!v->command.running);
		int wrong = 0;
		for (int k = 0; k < 300; k++) {
			wrong += get(v->vram, V9938_G4, 10 + k % 30, 20 + k / 30) != sent[k];
		}
		CHECK(!wrong);
	}
	// Reading dots back
	power(V9938_G4);
	fill(V9938_G4);
	area(10, 20, 0, 0, 7, 3, 0, 0);
	set(46, 0xA0);
	for (int k = 0; k < 21; k++) {
		set(15, 2);
		for (int w = 0; w < 1000 && !(tStatus(&o) & 0x80); w++) {
			tRun(&o, 60);
		}
		set(15, 7);
		CHECK(tStatus(&o) == get(v->vram, V9938_G4, 10 + k % 7, 20 + k / 7));
	}
	CHECK(!v->command.running);
	// POINT, PSET and SRCH
	area(33, 44, 55, 66, 0, 0, 0, 0);
	command(0x40);
	set(15, 7);
	CHECK(tStatus(&o) == get(v->vram, V9938_G4, 33, 44));
	set(44, 9);
	command(0x50);
	CHECK(get(v->vram, V9938_G4, 55, 66) == 9);
	area(0, 70, 0, 70, 256, 1, 0x33, 0);
	command(0xC0);
	put(v->vram, V9938_G4, 77, 70, 5);
	area(3, 70, 0, 0, 0, 0, 5, 0);
	command(0x60);
	set(15, 2);
	CHECK(tStatus(&o) & 0x10);
	set(15, 8);
	CHECK(tStatus(&o) == 77);
	// LINE: both its ends, and as many dots as its longer side and one
	for (int i = 0; i < 64; i++) {
		int const nx = (int) (rnd() % 90) + 1, ny = (int) (rnd() % (unsigned) (nx + 1)), argument = i & 1 ? 1 : 0, dirs = (i >> 1 & 3) << 2;
		memset(v->vram, 0, sizeof(v->vram));
		area(0, 0, 100, 100, nx, ny, 7, argument | dirs);
		command(0x70);
		int dots = 0;
		for (int y = 0; y < 256; y++) {
			for (int x = 0; x < 256; x++) {
				dots += get(v->vram, V9938_G4, x, y) == 7;
			}
		}
		int const w = argument ? ny : nx, h = argument ? nx : ny;
		CHECK(dots == nx + 1);
		CHECK(get(v->vram, V9938_G4, 100, 100) == 7);
		CHECK(get(v->vram, V9938_G4, 100 + (dirs & 4 ? -w : w), 100 + (dirs & 8 ? -h : h)) == 7);
	}
}

// With the screen off a slot is never far, so a command's time is close to the measured clocks a step, and
// never less
static void times(void) {
	static const struct {
		int code, step, line, steps;
	} t[] = {
		{ 0xC0, 48, 56, 32 }, { 0xD0, 88, 64, 32 }, { 0xE0, 64, 0, 128 }, { 0x80, 96, 64, 64 }, { 0x90, 120, 64, 64 },
	};
	for (size_t i = 0; i < sizeof(t) / sizeof(*t); i++) {
		power(V9938_G4);
		set(1, 0);
		area(0, 0, 0, 100, 64, 40, 0, 0);
		int const clocks = command(t[i].code), least = (t[i].step * t[i].steps + t[i].line) * 40;
		printf("%02X: %d clocks, at least %d (%+.1f%%)\n", t[i].code, clocks, least, 100.0 * (clocks - least) / least);
		CHECK(clocks >= least - 8 && clocks < least * 1.15);
	}
	// And slower with the screen on, slower again with sprites
	int last = 0;
	for (int k = 0; k < 3; k++) {
		power(V9938_G4);
		set(1, k ? 0x40 : 0);
		set(8, k == 2 ? 0 : 2);
		area(0, 0, 0, 0, 256, 200, 0, 0);
		int const clocks = command(0xC0);
		printf("HMMV, %s: %.2f frames\n", k == 0 ? "screen off" : k == 1 ? "sprites off" : "sprites on", clocks / (1368.0 * 262));
		CHECK(clocks > last);
		last = clocks;
	}
}

static void ports(void) {
	power(V9938_G4);
	set(1, 0);
	// Writes, with the carry into R#14, and reads back
	set(14, 1);
	tControl(&o, 0xFE), tControl(&o, 0x7F);
	for (int i = 0; i < 4; i++) {
		tDataWrite(&o, (uint8_t) (i + 1));
		tRun(&o, 100);
	}
	CHECK(v->vram[0x7FFE] == 1 && v->vram[0x7FFF] == 2 && v->vram[0x8000] == 3 && v->vram[0x8001] == 4 && v->reg[14] == 2);
	set(14, 1);
	tControl(&o, 0xFE), tControl(&o, 0x3F);
	for (int i = 0; i < 4; i++) {
		tRun(&o, 100);
		CHECK(tDataRead(&o) == i + 1);
	}
	// With sprites on, bytes 72 clocks apart are sometimes lost, and 200 apart never (as measured)
	for (int gap = 72; gap <= 200; gap += 128) {
		power(V9938_G4);
		set(8, 0);
		memset(v->vram, 0, sizeof(v->vram));
		while (!v->display) {
			tRun(&o, 100);
		}
		tControl(&o, 0), tControl(&o, 0x40);
		for (int i = 0; i < 500; i++) {
			tDataWrite(&o, 1);
			tRun(&o, gap);
		}
		tRun(&o, 200);
		int got = 0;
		for (int i = 0; i < 600; i++) {
			got += v->vram[i];
		}
		CHECK(gap == 72 ? got < 500 && got > 400 : got == 500);
	}
	// The interrupts: the frame's once each, the line's on its line, both cleared by their status registers
	power(V9938_G4);
	tStatus(&o);
	set(1, 0x60);
	frame();
	CHECK(o.irq && (tStatus(&o) & 0x80) && !o.irq);
	set(1, 0x40), set(0, 0x16), set(19, 100), set(15, 1);
	frame();
	tStatus(&o);
	while (!o.irq) {
		int const quiet = tQuiet(&o);
		CHECK(quiet > 0);
		tRun(&o, quiet);
	}
	CHECK(v->y == 100 && v->clock == V9938_DISPLAY_END && (tStatus(&o) & 1) && !o.irq);
	// A flag set just after its register is read is lost with its interrupt: by a V9938 for 28 clocks, and by a V9958
	// for 20 (the frame's) and 25 (the line's)
	for (int kind = 0; kind < 4; kind++) {
		for (int before = 1; before < 40; before++) {
			bool const line = kind & 1;
			power(V9938_G4);
			v->v9958 = kind >> 1;
			set(1, line ? 0x40 : 0x60), set(0, line ? 0x16 : 6), set(19, 100), set(15, line);
			frame();
			tStatus(&o);
			for (int quiet = tQuiet(&o); quiet > before || (line && v->y != 100) || (!line && v->y != 191 && v->y != 211); quiet = tQuiet(&o)) {
				tRun(&o, quiet > before ? quiet - before : quiet);
				if (quiet <= before) {
					tStatus(&o);
				}
			}
			tStatus(&o);
			tRun(&o, before);
			CHECK(o.irq == (before > (!v->v9958 ? 28 : line ? 25 : 20)));
		}
	}
	// The lines after the display have their interrupt too, into the next field: 235 of 192 lines' and 245 of 212's at 60 Hz
	// wherever R#18 puts them, and all 256 at 50 Hz
	for (int k = 0; k < 24; k++) {
		int const last = k & 1 ? 244 : 234, up = (int) (rnd() & 0xF0);
		power(V9938_G4);
		set(9, k & 1 ? 0x80 : 0), set(18, up), set(23, k * 40), set(0, 0x16), set(15, 1);
		for (int n = 0; n < 3; n++) {
			bool const pal = n == 2;
			set(9, (k & 1 ? 0x80 : 0) | (pal ? 2 : 0)), set(19, (pal ? 255 : last + n) + k * 40);
			frame(), frame(), frame();
			(void) tStatus(&o);
			int came = 0;
			for (int const now = o.frames; o.frames < now + 3;) {
				tRun(&o, 100);
				if (o.irq) {
					came++;
					(void) tStatus(&o);
				}
			}
			CHECK(came == (n == 1 ? 0 : 3));
		}
	}
	// Without its interrupt the line's flag is up from its line's right border to the next one's left, however often
	// it's read, and turning the interrupt on after it doesn't cause one
	power(V9938_G4);
	set(0, 6), set(19, 100), set(15, 1);
	frame();
	for (int i = 0; i < 262 * V9938_CLOCKS / 6; i++) {
		tRun(&o, 6);
		bool const up = v->y == 100 && v->stage != 1;  // (its line is counted up to the next one's left border)
		CHECK((tStatus(&o) & 1) == up);
		CHECK(!o.irq);
		if (v->y == 100 && v->clock >= V9938_DISPLAY_END && v->clock < V9938_DISPLAY_END + 6) {
			set(0, 0x16);
			CHECK(!o.irq);
			set(0, 6);
			v->lineFlag = 1;  // (as it was)
		}
	}
	v->v9958 = 0;
	// Quiet never lets an interrupt past
	for (int i = 0; i < 2000; i++) {
		set(0, 6 | (rnd() & 1) << 4), set(1, 0x40 | (rnd() & 1) << 5), set(19, (int) rnd() & 0xFF), set(9, (int) rnd() & 0x82);
		set(15, 0), tStatus(&o), set(15, 1), tStatus(&o);
		int const quiet = tQuiet(&o);
		tRun(&o, quiet - 1);
		CHECK(!o.irq);
		tRun(&o, (int) (rnd() % 3000) + 1);
	}
}

// The V9958's: scrolling across in each mode against the picture unscrolled, YJK against the data book's
// sums, a command in a character mode, the CPU's wait, and none of it on a V9938
static uint16_t yjkDot(int x, int y, bool attributes) {
	const uint8_t* const four = flat + (v->reg[2] >> 5 & 1) * 0x10000 + y * 256 + (x & ~3);
	int const own = flat[(v->reg[2] >> 5 & 1) * 0x10000 + y * 256 + x], bright = own >> 3;
	if (attributes && own & 8) {
		return v->color[own >> 4];
	}
	int k = (four[0] & 7) + (four[1] & 7) * 8, j = (four[2] & 7) + (four[3] & 7) * 8;
	k -= k > 31 ? 64 : 0, j -= j > 31 ? 64 : 0;
	int c[3] = { bright + j, bright + k, 0 };
	int const blue = 5 * bright - 2 * j - k;
	c[2] = blue < 0 ? 0 : blue / 4;
	for (int i = 0; i < 3; i++) {
		c[i] = c[i] < 0 ? 0 : c[i] > 31 ? 31 : c[i];
	}
	return (uint16_t) (c[0] << 10 | c[1] << 5 | c[2]);
}

static void later(void) {
	static const int modes[] = { V9938_G1, V9938_MC, V9938_G2, V9938_G3, V9938_G4, V9938_G5, V9938_G6, V9938_G7 };
	static uint16_t pages[2][212][512];
	for (int n = 0; n < 8; n++) {
		int const mode = modes[n];
		power(mode);
		v->v9958 = 1;
		fill(mode);
		set(9, 0x80), set(4, 0x3C), set(3, 0xFF), set(10, 3), set(7, 0x53);
		int const whole = tIsBitmap(mode) ? 0x1F : 0;
		for (int page = 0; page < 2; page++) {
			set(2, whole | page << 5);
			frame();
			frame();
			for (int y = 0; y < 212; y++) {
				for (int x = 0; x < 512; x++) {
					pages[page][y][x] = shown(x, y);
				}
			}
		}
		for (int round = 0; round < 12; round++) {
			int const coarse = (int) (rnd() & 63), fine = (int) (rnd() & 7), two = round & 1, mask = round >> 1 & 1;
			set(25, two | mask << 1), set(26, coarse), set(27, fine);
			frame();
			frame();
			int const hidden = mask ? 16 : fine * 2;
			int bad = 0;
			for (int y = 0; y < 212; y++) {
				for (int x = hidden; x < 512; x++) {
					int const from = coarse * 16 + x - fine * 2;
					bad += shown(x, y) != pages[two ? from >> 9 & 1 : 1][y][from & 511];
				}
			}
			CHECK(!bad);
			CHECK(!hidden || shown(0, 9) == shown(-2, 9));
		}
	}
	for (int round = 0; round < 4; round++) {
		power(V9938_G7);
		v->v9958 = 1;
		fill(V9938_G7);
		set(2, 0x1F | (round & 1) << 5);
		set(25, 8 | (round & 2) << 3);
		frame();
		frame();
		int bad = 0;
		for (int y = 0; y < 192; y++) {
			for (int x = 0; x < 256; x++) {
				bad += shown(x * 2, y) != yjkDot(x, y, round & 2);
			}
		}
		CHECK(!bad);
	}
	// A command in Graphics 2, only when it's let
	for (int let = 0; let < 2; let++) {
		power(V9938_G2);
		v->v9958 = 1;
		fill(V9938_G2);
		set(25, let << 6);
		area(0, 0, 10, 20, 5, 3, 0xA7, 0);
		set(46, 0xC0);
		for (int i = 0; i < 20; i++) {
			tRun(&o, 1000);
		}
		for (int y = 20; let && y < 23; y++) {
			memset(flat + y * 256 + 10, 0xA7, 5);
		}
		CHECK(!memcmp(v->vram, flat, sizeof(flat)));
	}
	set(25, 4);
	tDataWrite(&o, 1);
	CHECK(v->request && tWait(&o) > 0 && !v->request && !tWait(&o));
	set(15, 1);
	CHECK((tStatus(&o) & 0x3E) == 4);
	power(V9938_G7);
	set(25, 0xFF), set(26, 0xFF), set(27, 0xFF);
	CHECK(!v->reg[25] && !v->reg[26] && !v->reg[27]);
	set(15, 1);
	CHECK(!(tStatus(&o) & 0x3E));
}

static void states(void) {
	static struct V9938 saved;
	for (int i = 0; i < 3000; i++) {
		if (!(i & 7)) {
			power((int) rnd() & 31);
			v->v9958 = rnd() & 1;
			fill(0);
		}
		for (int k = 0; k < 60; k++) {
			set((int) rnd() % 47, (int) rnd());
			tDataWrite(&o, (uint8_t) rnd());
			tRun(&o, (int) (rnd() % 5000));
		}
		saved = *v;
		tLoaded(&o);
		CHECK(!memcmp(&saved, v, sizeof(saved)));
		uint8_t* const p = (uint8_t*) v + sizeof(v->vram);
		for (size_t k = 0; k < sizeof(*v) - sizeof(v->vram); k++) {
			p[k] = (uint8_t) rnd();
		}
		tLoaded(&o);
		saved = *v;
		tLoaded(&o);
		CHECK(!memcmp(&saved, v, sizeof(saved)));
		for (int k = 0; k < 40; k++) {
			tRun(&o, (int) (rnd() % 20000));
			tDataRead(&o), tStatus(&o);
		}
	}
}

int main(int argc, char** argv) {
	seed = argc > 1 ? (uint32_t) strtoul(argv[1], NULL, 0) | 1 : 1;
	pictures();
	sprites();
	commands();
	times();
	ports();
	later();
	states();
	printf(failures ? "v9938test: %d failures\n" : "v9938test: all passed\n", failures);
	return failures != 0;
}
