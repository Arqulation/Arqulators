/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// tms9918test SEED FRAMES: runs two VDPs over random screens, written to as they're drawn, one by Step alone and one
// by Dots as well, and stops at the first difference in their pictures or states.

#include "tms9918.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Machine {
	struct Tms9918 vdp;
	uint8_t picture[193 * TMS9918_DOTS];
	int irq;
};

#define TMS9918_NAME(x) vdp##x
#define TMS9918_BUS struct Machine
#define TMS9918_STATE(m) ((m)->vdp)
#define TMS9918_DOT uint8_t
#define TMS9918_PICTURE(m) ((m)->picture)
#define TMS9918_ROW(m, y) (((y) < 192 ? (y) : 192) * TMS9918_DOTS)
#define TMS9918_IRQ(m, level) ((m)->irq = (level))
#define TMS9918_FRAME(m) ((void) (m))
#include "tms9918.inc"

static uint32_t seed;

static uint32_t next(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static void setRegister(struct Machine* m, unsigned n, uint8_t value) {
	vdpControl(m, value);
	vdpControl(m, (uint8_t) (0x80 | n));
}

// The mixed modes: against the mode each is like, with the pattern tables it should pick, for every value of register 4
static int mixedModes(void) {
	static struct Machine m, like;
	static uint8_t shot[193 * TMS9918_DOTS];
	int bad = 0;
	for (unsigned r4 = 0; r4 < 8; r4++) {
		for (int text = 0; text < 2; text++) {
			memset(shot, 0, sizeof(shot));
			for (int third = 0; third < 3; third++) {
				// The plain mode, with register 4 naming this third's table
				memset(&like, 0, sizeof(like));
				like.vdp.lines = TMS9918_LINES_NTSC;
				vdpPower(&like);
				unsigned const table = (r4 & 4) | ((unsigned) third & r4 & 3);
				uint8_t const regs[8] = { 0, text ? 0x50 : 0x48, 0xF, 0, (uint8_t) table, 0x36, 7, 0x5C };
				for (unsigned n = 0; n < 8; n++) {
					setRegister(&like, n, regs[n]);
				}
				seed = 77;
				for (int i = 0; i < 16384; i++) {
					like.vdp.vram[i] = (uint8_t) (next() >> 8);
				}
				m = like;
				do {
					vdpStep(&like);
				} while (like.vdp.io.vcounter != 192);
				memcpy(shot + third * 64 * TMS9918_DOTS, like.picture + third * 64 * TMS9918_DOTS, 64 * TMS9918_DOTS);
			}
			setRegister(&m, 0, 2);
			setRegister(&m, 4, (uint8_t) (r4 | 0xF8));
			do {
				vdpStep(&m);
			} while (m.vdp.io.vcounter != 192);
			if (memcmp(shot, m.picture, 192 * TMS9918_DOTS)) {
				printf("mixed mode, text %d, register 4 %u: not like the plain one in thirds\n", text, r4);
				bad = 1;
			}
		}
	}
	// Text and multicolor: 40 stripes, whatever's in the video RAM, and no sprites
	for (int bitmap = 0; bitmap < 2; bitmap++) {
		setRegister(&m, 0, bitmap ? 2 : 0);
		setRegister(&m, 1, 0x58);
		do {
			vdpStep(&m);
		} while (m.vdp.io.vcounter != 0);
		do {
			vdpStep(&m);
		} while (m.vdp.io.vcounter != 192);
		for (int y = 0; y < 192; y++) {
			int stripes = 0, lit = 0;
			for (int x = 0; x < TMS9918_DOTS; x++) {
				uint8_t const dot = m.picture[y * TMS9918_DOTS + x];
				lit += dot == 5;
				stripes += dot == 5 && (!x || m.picture[y * TMS9918_DOTS + x - 1] != 5);
				bad |= dot != 5 && dot != 0xC;
			}
			bad |= stripes != 40 || lit != 160;
		}
	}
	printf("mixed modes: %s\n", bad ? "wrong" : "right");
	return bad;
}

int main(int argc, char** argv) {
	if (mixedModes()) {
		return 1;
	}
	seed = argc > 1 ? (uint32_t) strtoul(argv[1], NULL, 0) | 1 : 1;
	int const frames = argc > 2 ? atoi(argv[2]) : 400;
	static struct Machine a, b;
	static uint8_t const modes[][2] = { { 0, 0 }, { 0, 0x10 }, { 0, 8 }, { 2, 0 }, { 2, 0x10 }, { 2, 8 }, { 0, 0x18 }, { 2, 0x18 } };
	a.vdp.lines = b.vdp.lines = TMS9918_LINES_NTSC;
	vdpPower(&a);
	vdpPower(&b);
	long long together = 0, dots = 0;
	for (int frame = 0; frame < frames; ++frame) {
		// A screen: its mode, mostly shown, its sprites anywhere, some near the edges and on the same lines
		uint8_t const* const mode = modes[next() % (sizeof(modes) / sizeof(*modes))];
		uint8_t regs[8] = { mode[0], (uint8_t) (mode[1] | (next() % 8 ? 0x40 : 0) | 0x20 | (next() & 3)) };
		for (int n = 2; n < 8; ++n) {
			regs[n] = (uint8_t) next();
		}
		for (int n = 0; n < 8; ++n) {
			setRegister(&a, (unsigned) n, regs[n]);
			setRegister(&b, (unsigned) n, regs[n]);
		}
		for (int i = 0; i < 16384; ++i) {
			a.vdp.vram[i] = (uint8_t) (next() >> 8 & (next() % 3 ? 0xff : 0));
		}
		for (int i = 0; i < 32; ++i) {
			uint8_t* const s = a.vdp.vram + (((regs[5] & 0x7f) << 7) + i * 4);
			s[0] = (uint8_t) (next() % 40 ? next() % 210 / (frame % 4 + 1) : 0xd0);
			if (s[0] == 0xd0 && i < 8) {
				s[0] = 0xf0;
			}
		}
		memcpy(b.vdp.vram, a.vdp.vram, sizeof(a.vdp.vram));
		// The two run alike, in pieces of any length, with writes between
		int32_t aheadA = 0, aheadB = 0;
		for (int32_t left = 684 * TMS9918_LINES_NTSC; left > 0;) {
			int32_t const piece = (int32_t) (next() % 3 ? next() % 40 + 1 : next() % 2000 + 1);
			left -= piece;
			aheadA -= piece;
			aheadB -= piece;
			while (aheadA < 0) {
				aheadA += (int32_t) vdpStep(&a);
			}
			while (aheadB < 0) {
				if (b.vdp.stage == 1) {
					int32_t const ran = (int32_t) vdpDots(&b, (uint32_t) -aheadB);
					aheadB += ran;
					together += ran / 2 > 1 ? ran / 2 : 0;
					dots += ran / 2;
				} else {
					aheadB += (int32_t) vdpStep(&b);
				}
			}
			if (aheadA != aheadB || a.irq != b.irq || memcmp(&a.vdp, &b.vdp, sizeof(a.vdp))) {
				printf("frame %d, line %u, dot %u: the states differ\n", frame, a.vdp.io.vcounter, a.vdp.x);
				return 1;
			}
			uint32_t const what = next() % 64;
			if (what < 8) {
				uint32_t const at = next() & 0x3fff;
				a.vdp.vram[at] = b.vdp.vram[at] = (uint8_t) next();
			} else if (what == 8) {
				unsigned const n = 2 + next() % 6;
				uint8_t const value = (uint8_t) next();
				setRegister(&a, n, value);
				setRegister(&b, n, value);
			} else if (what == 9) {
				uint8_t const value = (uint8_t) next();
				vdpDataWrite(&a, value);
				vdpDataWrite(&b, value);
			} else if (what == 10 && vdpStatus(&a) != vdpStatus(&b)) {
				printf("frame %d: the status registers differ\n", frame);
				return 1;
			}
		}
		if (memcmp(a.picture, b.picture, sizeof(a.picture))) {
			printf("frame %d: the pictures differ\n", frame);
			return 1;
		}
	}
	printf("%d frames the same, %lld of %lld dots drawn together\n", frames, together, dots);
	return 0;
}
