/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// v9990test [seed]: the V9990 through its ports, against what its manuals say worked out here a dot at a time: each kind of
// bitmap, the two pattern modes with their sprites, the cursors, each command, the interrupts, and states of random bytes.
#include "v9990.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct V9990 chip;
static uint16_t picture[V9990_WIDTH * V9990_HEIGHT + 0x100000];  // (and what mustn't be drawn)
static uint8_t flat[0x80000];  // the memory by the CPU's addresses
static uint16_t colors[64];
static uint32_t seed = 1;
static int failures;
#define CHECK(x) do { if (!(x)) { if (failures++ < 40) printf("line %d: %s\n", __LINE__, #x); } } while (0)

static uint32_t rnd(void) {
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed;
}
static void set(int r, unsigned data) {
	v9990Write(&chip, 4, (uint8_t) r), v9990Write(&chip, 3, (uint8_t) data);
}
static void set2(int r, unsigned data) {
	set(r, data & 0xFF), set(r + 1, data >> 8);
}
static void run(int32_t clocks) {
	v9990Run(&chip, picture, clocks);
}
static void frames(int n) {
	for (int i = 0; i < n * 320; i++) {
		run(1368);
	}
}
static void fill(void) {
	set(0, 0), set(1, 0), set(2, 0);
	for (unsigned i = 0; i < sizeof(flat); i++) {
		flat[i] = (uint8_t) rnd();
		v9990Write(&chip, 0, flat[i]);
	}
}
static void poke(unsigned at, uint8_t data) {
	flat[at] = data;
	set(0, at & 0xFF), set(1, at >> 8 & 0xFF), set(2, at >> 16), v9990Write(&chip, 0, data);
}
static void power(unsigned system, unsigned r6, unsigned r7) {
	v9990Power(&chip);
	v9990Write(&chip, 7, system);
	set(6, r6), set(7, r7), set(8, 0xC2);
	set(14, 0);
	for (int i = 0; i < 64; i++) {
		unsigned const c = rnd() & 0x7FFF;
		colors[i] = (uint16_t) c;
		v9990Write(&chip, 1, (uint8_t) (c >> 10)), v9990Write(&chip, 1, c >> 5 & 31), v9990Write(&chip, 1, c & 31);
	}
}
// A dot of the image space, of so many bits
static unsigned dot(unsigned width, unsigned bits, unsigned x, unsigned y) {
	unsigned const at = (y * width + (x & (width - 1))) * bits % (0x80000 * 8), shift = 8 - bits % 8 - at % 8;
	return bits == 16 ? flat[at / 8] | (unsigned) flat[at / 8 + 1] << 8 : bits == 8 ? flat[at / 8] : flat[at / 8] >> shift & ((1u << bits) - 1);
}
static unsigned clip(int v) {
	return v < 0 ? 0 : v > 31 ? 31 : (unsigned) v;
}
static int six(unsigned v) {
	return (int) (v & 31) - (int) (v & 32);
}

static void bitmaps(void) {
	for (int n = 0; n < 60; n++) {
		unsigned const depth = n % 4, bits = 2u << depth, wide = rnd() & 3, width = 256u << wide, height = 0x80000 * 8 / bits / width;
		unsigned const clock = rnd() % 3, system = rnd() & 1, scan = n % 5 == 4 ? 1 + (rnd() & 1) : 0, twice = !scan && n % 7 == 3;
		power(system, 0x80 | clock << 4 | wide << 2 | depth, scan ? 1 | (scan - 1) << 6 : twice ? 6 : (rnd() & 1) << 3);
		fill();
		unsigned const pal = rnd() & 0x2F, kind = depth == 2 ? rnd() & 3 : 0, r13 = kind << 6 | pal, x0 = rnd() & 0x7FF, y0 = rnd() & 0x1FFF, roll = rnd() % 3;
		set(13, r13), set(17, y0 & 0xFF), set(18, y0 >> 8 | roll << 6), set(19, x0 & 7), set(20, x0 >> 3);
		frames(3 + twice);
		unsigned const w = chip.shownWidth, h = chip.shownHeight;
		CHECK(w == (scan ? 640 : (system ? 192u : 256u) << clock));
		CHECK(h == (scan == 1 ? 400 : scan == 2 ? 480 : (unsigned) (system ? chip.reg[7] & 8 ? 290 : 240 : 212) << twice) && chip.shown);
		int wrong = 0;
		for (unsigned y = 0; y < h; y++) {
			unsigned const page = roll == 2 ? 512 : roll == 1 ? 256 : height, row = (y0 / page * page + (y0 + y) % page) % height;
			for (unsigned x = 0; x < w; x++) {
				unsigned const c = dot(width, bits, x0 + x, row), four = (x0 + x) & ~3u;
				unsigned want;
				if (depth == 0) {
					want = colors[(pal & 15) * 4 + c];
				} else if (depth == 1) {
					want = colors[(pal >> 2 & 3) * 16 + c];
				} else if (depth == 3) {
					want = (c >> 5 & 31) << 10 | (c >> 10 & 31) << 5 | (c & 31);
				} else if (kind == 0) {
					want = colors[c & 63];
				} else if (kind == 1) {
					static const uint8_t threes[8] = { 0, 4, 9, 13, 18, 22, 27, 31 }, twos[4] = { 0, 11, 21, 31 };
					want = (unsigned) threes[c >> 2 & 7] << 10 | (unsigned) threes[c >> 5] << 5 | twos[c & 3];
				} else if (pal & 0x20 && c & 8) {
					want = colors[(pal >> 2 & 3) * 16 + (c >> 4)];
				} else {
					int const k = six((dot(width, 8, four, row) & 7) + (dot(width, 8, four + 1, row) & 7) * 8);
					int const j = six((dot(width, 8, four + 2, row) & 7) + (dot(width, 8, four + 3, row) & 7) * 8);
					int const l = (int) (pal & 0x20 ? c / 16 * 2 : c / 8), rest = 5 * l - 2 * j - k + 2;
					unsigned const other = clip(rest < 0 ? -1 : rest / 4);
					want = clip(l + j) << 10 | (kind == 2 ? clip(l + k) << 5 | other : other << 5 | clip(l + k));
				}
				wrong += picture[y * V9990_WIDTH + x] != want;
			}
		}
		CHECK(!wrong);
	}
}

static void patterns(void) {
	for (int n = 0; n < 24; n++) {
		bool const two = n & 1;
		power(0, two ? 0x59 : 5, 0);
		fill();
		unsigned const list = two ? 0x7BE00 : 0x3FE00;
		for (unsigned i = 0; i < 125; i++) {  // (few enough on a line, but for some)
			poke(list + 4 * i, (uint8_t) (n < 20 ? i * 11 + rnd() % 5 : rnd() % 60)), poke(list + 4 * i + 2, (uint8_t) rnd());
			poke(list + 4 * i + 3, (uint8_t) ((rnd() & 0xE0) | (rnd() & 7 ? 0 : 0x10) | (rnd() & 7 ? rnd() & two : 3)));
		}
		for (unsigned i = 0; i < 0x4000; i += rnd() & 63) {  // and some clear places in the patterns
			poke(rnd() % 0x78000, 0);
		}
		unsigned const ax = rnd() & 0x3FF, ay = rnd() & 0x1FF, bx = rnd() & 0x1FF, by = rnd() & 0x1FF, r13 = rnd() & 15, r15 = rnd() & 63, r27 = rnd() & 15, r25 = rnd() & 15;
		set(17, ay & 0xFF), set(18, ay >> 8), set(19, ax & 7), set(20, ax >> 3), set(21, by & 0xFF), set(22, by >> 8), set(23, bx & 7), set(24, bx >> 3);
		set(13, r13), set(15, r15), set(27, r27), set(25, r25);
		bool const hidden = n % 6 == 5;
		set(8, hidden ? 0xC2 : 0x82);
		frames(3);
		int wrong = 0;
		for (unsigned y = 0; y < 212; y++) {
			unsigned on[16], count = 0;
			for (unsigned i = 0; i < 125 && count < 16; i++) {
				const uint8_t* const s = flat + list + 4 * i;
				if (!(s[3] & 0x10) && ((y - s[0] - 1) & 255) < 16) {
					on[count++] = i;
				}
			}
			for (unsigned x = 0; x < (two ? 512u : 256u); x++) {
				unsigned layer[2] = { 0, 0 };
				for (unsigned l = 0; l < (two ? 1u : 2u); l++) {
					unsigned const px = (x + (l ? bx : ax)) % (two ? 1024 : 512), py = (y + (l ? by : ay)) % 512;
					unsigned const name = (two || !l ? 0x7C000 : 0x7E000) + 2 * (py / 8 * (two ? 128 : 64) + px / 8);
					unsigned const number = (flat[name] + flat[name + 1] * 256u) & (two ? 0x3FFF : 0x1FFF);
					unsigned const row = two ? 64 : 32, gx = number % row * 8 + px % 8, gy = number / row * 8 + py % 8;
					unsigned const at = (l ? 0x40000 : 0) + gy * row * 4 + gx / 2;
					unsigned const color = two && at >= 0x78000 ? 0 : gx & 1 ? flat[at] & 15 : flat[at] >> 4;
					if (two && at >= 0x78000) {
						layer[l] = 999;  // (the tables as patterns: the CPU's addresses are others there)
						continue;
					}
					unsigned const which = two ? px / 2 % 2 : l;
					layer[l] = color ? 64 + (which ? r13 >> 2 : r13 & 3) * 16 + color : 0;
				}
				unsigned sprite = 0, behind = 0;
				bool odd = layer[0] == 999;
				for (unsigned k = 0; k < count && !hidden && !sprite; k++) {
					const uint8_t* const s = flat + list + 4 * on[k];
					unsigned const sx = (x - (s[2] | (s[3] & 3u) << 8)) & 1023, sy = (y - s[0] - 1) & 255, across = two ? 32 : 16;
					if (sx < 16) {
						unsigned const base = two ? r25 * 0x8000 : (r25 & 14) * 0x4000, at = base + (s[1] / across * 16 + sy) * across * 8 + s[1] % across * 8 + sx / 2;
						odd |= two && at >= 0x78000;
						unsigned const color = sx & 1 ? flat[at] & 15 : flat[at] >> 4;
						sprite = color ? 64 + (s[3] >> 6) * 16u + color : 0, behind = s[3] & 0x20;
					}
				}
				bool const swap = !two && ((r27 & 3 && x >= (r27 & 3) * 64) || (r27 >> 2 && y >= (r27 >> 2) * 64));
				unsigned const front = layer[swap], rear = layer[!swap], c = sprite && !behind ? sprite : front ? front : sprite ? sprite : rear;
				wrong += !odd && picture[y * V9990_WIDTH + x] != colors[c ? c - 64 : r15];
			}
		}
		CHECK(!wrong);
	}
}

static void cursors(void) {
	power(0, 0x96, 0);
	fill();
	for (int n = 0; n < 2; n++) {
		poke(0x7FE00 + 8 * (unsigned) n, (uint8_t) (20 + 10 * n)), poke(0x7FE02 + 8 * (unsigned) n, 0), poke(0x7FE04 + 8 * (unsigned) n, (uint8_t) (n ? 60 : 40));
		poke(0x7FE06 + 8 * (unsigned) n, n ? 0x20 : 0x80);
	}
	set(8, 0x82), set(28, 5);
	frames(3);
	int wrong = 0;
	for (unsigned y = 0; y < 100; y++) {
		for (unsigned x = 0; x < 120; x++) {
			unsigned want = colors[dot(512, 8, x, y) & 63];
			for (unsigned n = 2; n--;) {
				unsigned const cx = x - (n ? 60 : 40), cy = y - 21 - 10 * n;
				if (cx < 32 && cy < 32 && flat[0x7FF00 + 128 * n + cy * 4 + cx / 8] >> (7 - cx % 8) & 1) {
					want = n ? want ^ 0x7FFF : colors[5 * 4 + 2];
				}
			}
			wrong += picture[y * V9990_WIDTH + x] != want;
		}
	}
	CHECK(!wrong);
}

// --- The commands

static unsigned space, bitsNow;  // the image space, 0 for P1, whose bit 9 of X is the layer
static unsigned bitAt(unsigned x, unsigned y) {
	return space ? (unsigned) (((uint64_t) (y & 4095) * space + (x & (space - 1))) * bitsNow % (0x80000 * 8)) :
		((x >> 9 & 1) * 0x40000 + (y & 2047) * 128) * 8 + (x & 255) * 4;
}
// Which byte of the mask and of the font's color a bitmap's byte goes with
static unsigned halfAt(unsigned at) {
	return space ? at & 1 : at >> 18;
}
static unsigned get(unsigned x, unsigned y) {
	unsigned const at = bitAt(x, y);
	return bitsNow == 16 ? flat[at / 8] | (unsigned) flat[at / 8 + 1] << 8 : flat[at / 8] >> (8 - bitsNow - at % 8) & ((1u << bitsNow) - 1);
}
static unsigned op, maskNow, fore, back;
static unsigned logic(unsigned s, unsigned d, unsigned mask) {
	unsigned out = 0;
	for (unsigned b = 0; b < 16; b++) {
		out |= (mask >> b & 1 ? op >> (2 * (s >> b & 1) + (d >> b & 1)) & 1 : d >> b & 1) << b;
	}
	return out;
}
static void plot(unsigned x, unsigned y, unsigned color) {
	unsigned const at = bitAt(x, y) / 8, shift = bitsNow == 16 ? 0 : 8 - bitsNow - bitAt(x, y) % 8, all = (1u << bitsNow) - 1;
	if (op & 16 && !color) {
		return;
	}
	unsigned const mask = (bitsNow == 16 ? maskNow : (maskNow >> 8 * halfAt(at) & 0xFF) >> shift) & all, out = logic(color, get(x, y), mask) & all;
	if (bitsNow == 16) {
		flat[at] = (uint8_t) out, flat[at + 1] = (uint8_t) (out >> 8);
	} else {
		flat[at] = (uint8_t) ((flat[at] & ~(all << shift)) | out << shift);
	}
}
static unsigned font(unsigned color, unsigned x, unsigned y) {
	unsigned const at = bitAt(x, y);
	return bitsNow == 16 ? color : (color >> 8 * halfAt(at / 8) & 0xFF) >> (8 - bitsNow - at % 8) & ((1u << bitsNow) - 1);
}
static void plotByte(unsigned at, uint8_t data) {
	at &= 0x7FFFF;
	if (!(op & 16) || data) {
		flat[at] = (uint8_t) logic(data, flat[at], maskNow >> 8 * (at & 1) & 0xFF);
	}
}
static bool wait(void) {  // for the command's end, or a byte: which
	for (int i = 0; i < 2000000; i++) {
		uint8_t const s = v9990Read(&chip, 5);
		if (!(s & 1) || s & 0x80) {
			return s & 0x80;
		}
		run(500);
	}
	CHECK(!"it ends");
	return false;
}
static void command(unsigned code) {
	v9990Write(&chip, 6, 7);
	set(52, code);
}

static void commands(void) {
	for (int n = 0; n < 400; n++) {
		unsigned const depth = n % 8 == 7 ? 1 : n & 3, wide = rnd() & 3, code = 1 + (unsigned) n / 4 % 15;
		bool const p1 = n % 8 == 7;
		if (n % 40 == 0 || p1 || !(n % 8)) {
			power(0, p1 ? 5 : 0x80 | wide << 2 | depth, 0);
			fill();
		}
		set(6, p1 ? 5 : 0x80 | wide << 2 | depth);
		bitsNow = 2u << depth, space = p1 ? 0 : 256u << wide;
		if ((p1 && (code >= 7 && code <= 10)) || code == 6) {
			continue;  // (addresses there are the bitmaps')
		}
		unsigned const sx = rnd() & 0x7FF, sy = rnd() & 0xFFF, dx = rnd() & 0x7FF, dy = rnd() & 0xFFF, nx = 1 + rnd() % 70, ny = 1 + rnd() % 30, arg = rnd() & 15;
		unsigned const from = rnd() & 0x7FFFF, to = rnd() & 0x7FFFF, bytes = 1 + rnd() % 3000;
		op = rnd() & 31, maskNow = rnd() & 3 ? 0xFFFF : rnd() & 0xFFFF, fore = rnd() & 0xFFFF, back = rnd() & 0xFFFF;
		bool const linearFrom = code == 7 || code == 8 || code == 10, linearTo = code == 9 || code == 10;
		set2(32, linearFrom ? from & 0xFF : sx), set2(34, linearFrom ? from >> 8 : sy), set2(36, linearTo ? to & 0xFF : dx), set2(38, linearTo ? to >> 8 : dy);
		set2(40, code == 10 ? bytes & 0xFF : code == 11 ? nx + ny : nx), set2(42, code == 10 ? bytes >> 8 : ny);
		set(44, arg), set(45, op), set2(46, maskNow), set2(48, fore), set2(50, back);
		int const ix = arg & 4 ? -1 : 1, iy = arg & 8 ? -1 : 1;
		command(code << 4);
		if (code < 14) {
			CHECK(v9990Read(&chip, 5) & 1);
		}
		unsigned const each = bitsNow == 16 ? 2 : 1, dots = bitsNow == 16 ? 1 : 8 / bitsNow, total = nx * ny;
		unsigned at = 0;
#define X(base) ((unsigned) ((int) (base) + ix * (int) (at % nx)) & 0xFFFF)
#define Y(base) ((unsigned) ((int) (base) + iy * (int) (at / nx)) & 0xFFFF)
		switch (code) {
		case 1: case 5:
			while (at < total) {
				CHECK(wait());
				unsigned data = rnd() & 0xFF;
				v9990Write(&chip, 2, (uint8_t) data);
				if (code == 1 && each == 2) {
					unsigned const high = rnd() & 0xFF;
					CHECK(wait()); v9990Write(&chip, 2, (uint8_t) high);
					data |= high << 8;
				}
				for (unsigned i = 0; i < (code == 5 ? 8 : dots) && at < total; i++, at++) {
					plot(X(dx), Y(dy), code == 5 ? font(data >> (7 - i) & 1 ? fore : back, X(dx), Y(dy)) : each == 2 ? data : data >> (8 - bitsNow * (i + 1)) & ((1u << bitsNow) - 1));
				}
			}
			break;
		case 2:
			for (; at < total; at++) {
				plot(X(dx), Y(dy), font(fore, X(dx), Y(dy)));
			}
			break;
		case 3:
			while (at < total) {
				CHECK(wait());
				unsigned data = v9990Read(&chip, 2);
				if (each == 2) {
					CHECK(wait()); data |= (unsigned) v9990Read(&chip, 2) << 8;
				}
				for (unsigned i = 0; i < dots && at < total; i++, at++) {
					CHECK((each == 2 ? data : data >> (8 - bitsNow * (i + 1)) & ((1u << bitsNow) - 1)) == get(X(sx), Y(sy)));
				}
			}
			break;
		case 4:
			for (; at < total; at++) {
				plot(X(dx), Y(dy), get(X(sx), Y(sy)));
			}
			break;
		case 7: case 8:
			for (unsigned k = from; at < total;) {
				unsigned data = flat[k++ & 0x7FFFF];
				data |= code == 8 && each == 2 ? (unsigned) flat[k++ & 0x7FFFF] << 8 : 0;
				for (unsigned i = 0; i < (code == 7 ? 8 : dots) && at < total; i++, at++) {
					plot(X(dx), Y(dy), code == 7 ? font(data >> (7 - i) & 1 ? fore : back, X(dx), Y(dy)) : each == 2 ? data : data >> (8 - bitsNow * (i + 1)) & ((1u << bitsNow) - 1));
				}
			}
			break;
		case 9:
			for (unsigned k = to; at < total;) {
				unsigned data = 0;
				for (unsigned i = 0; i < dots && at < total; i++, at++) {
					data |= each == 2 ? get(X(sx), Y(sy)) : get(X(sx), Y(sy)) << (8 - bitsNow * (i + 1));
				}
				plotByte(k++, (uint8_t) data);
				if (each == 2) {  // (of what's there by now)
					at--, data = get(X(sx), Y(sy)), at++;
					plotByte(k++, (uint8_t) (data >> 8));
				}
			}
			break;
		case 10:
			for (unsigned i = 0; i < bytes; i++) {
				plotByte(to + (unsigned) ix * i, flat[(from + (unsigned) ix * i) & 0x7FFFF]);
			}
			break;
		case 11:
			for (int i = 0, x = (int) dx, y = (int) dy, longer = (int) (nx + ny), e = (longer - 1) / 2; i <= longer; i++) {
				plot((unsigned) x & 0xFFFF, (unsigned) y & 0xFFFF, font(fore, (unsigned) x & 0xFFFF, (unsigned) y & 0xFFFF));
				e -= (int) ny;
				bool const aside = e < 0;
				e += aside ? longer : 0;
				x += arg & 1 ? (aside ? ix : 0) : ix, y += arg & 1 ? iy : aside ? iy : 0;
			}
			break;
		case 12: {
			wait();
			unsigned const w = space ? space : 256;
			unsigned x = sx;
			bool found = false;
			for (;;) {
				found = (get(x, sy) == font(fore, x, sy)) != !!(arg & 2);
				unsigned const next = (unsigned) ((int) x + ix) & 0xFFFF;
				if (found || next / w != x / w) {
					break;
				}
				x = next;
			}
			CHECK(!!(v9990Read(&chip, 5) & 0x10) == found);
			v9990Write(&chip, 4, 53);
			unsigned const low = v9990Read(&chip, 3);
			CHECK((low | (unsigned) v9990Read(&chip, 3) << 8) == (x & 0x7FF));
			break;
		}
		case 13: {
			CHECK(wait());
			unsigned data = v9990Read(&chip, 2);
			if (each == 2) {
				CHECK(wait()); data |= (unsigned) v9990Read(&chip, 2) << 8;
			}
			CHECK((each == 2 ? data : data >> (8 - bitsNow)) == get(sx, sy));
			break;
		}
		case 14: {  // a point there, one below it to the right, and one to the left of where that ends
			wait();
			command(0xF5), wait(), command(0xE3), wait(), command(0xE2), wait();
			plot(dx, dy, font(fore, dx, dy)), plot(dx + 1, dy + 1, font(fore, dx + 1, dy + 1)), plot(dx, dy + 1, font(fore, dx, dy + 1));
			break;
		}
		default:
			break;
		}
		CHECK(!wait() && v9990Read(&chip, 6) & 4);
		// All the memory is as it should be, by the CPU
		set(3, 0), set(4, 0), set(5, 0);
		int wrong = 0;
		for (unsigned i = 0; i < sizeof(flat); i++) {
			wrong += v9990Read(&chip, 0) != flat[i];
		}
		CHECK(!wrong);
		if (wrong) {
			printf("command %u, %u bits, width %u: %d\n", code, bitsNow, space, wrong);
			fill();
		}
	}
}

static void interrupts(void) {
	power(0, 0x80, 0);
	CHECK(!v9990Irq(&chip));
	set(9, 1), v9990Write(&chip, 6, 7);
	for (int i = 0; i < 6; i++) {  // from edge to edge
		bool const in = chip.line < 212;
		run(v9990ToEdge(&chip) - 1);
		CHECK((chip.line < 212) == in);
		run(1);
		CHECK(chip.line == (in ? 212 : 0) && !chip.clock);
	}
	v9990Write(&chip, 6, 7);
	for (int kind = 0; kind < 3; kind++) {  // the display's end, line 100 at 5 times 64 clocks in, and each line
		set(9, kind ? 2 : 1), set(10, 100), set(11, kind == 2 ? 0x80 : 0), set(12, 5);
		int came = 0;
		for (int i = 0; i < 262 * 1368 * 3;) {
			int32_t const quiet = v9990Quiet(&chip);
			int32_t const go = quiet > 1 ? quiet - 1 : 1;
			run(go), i += go;
			CHECK(go == 1 || !v9990Irq(&chip));
			if (quiet > 1) {
				run(1), i++;
				CHECK(v9990Irq(&chip));
			}
			if (v9990Irq(&chip)) {
				CHECK(kind == 0 ? v9990Read(&chip, 5) & 0x40 && chip.line == 212 : chip.clock == 256 + 320 && (kind == 2 || chip.line == 100));
				came++, v9990Write(&chip, 6, 7);
				CHECK(!v9990Irq(&chip));
			}
		}
		CHECK(kind == 2 ? came >= 262 * 3 - 1 && came <= 262 * 3 + 1 : came == 4);  // (the last one is after them)
	}
	// Its reset, held until it's let go
	set(8, 0x82), v9990Write(&chip, 7, 2), set(8, 0x82);
	v9990Write(&chip, 4, 8);
	CHECK(chip.reg[8] == 0);
	v9990Write(&chip, 7, 0), set(8, 0x82), v9990Write(&chip, 4, 8);
	CHECK(v9990Read(&chip, 3) == 0x82);
}

static void states(void) {
	for (int n = 0; n < 40; n++) {  // one made as it goes is loaded as it is
		static struct V9990 was;
		if (n % 10 == 0) {
			power(0, 0x80 | (rnd() & 3), 0);
		}
		for (int i = 0; i < 300; i++) {
			unsigned const port = rnd() % 7;
			v9990Write(&chip, port, (uint8_t) rnd()), run((int32_t) (rnd() % 900));
		}
		was = chip;
		v9990Loaded(&chip);
		for (size_t i = 0; i < sizeof(was) && memcmp(&was, &chip, sizeof(was)); i++) {
			if (((uint8_t*) &was)[i] != ((uint8_t*) &chip)[i]) {
				printf("byte %d past the memory\n", (int) i - 0x80000);
			}
		}
		CHECK(!memcmp(&was, &chip, sizeof(was)));
	}
	for (int n = 0; n < 150; n++) {
		for (size_t i = 0; i < sizeof(chip); i++) {
			((uint8_t*) &chip)[i] = (uint8_t) rnd();
		}
		v9990Loaded(&chip);
		for (int i = 0; i < 400; i++) {
			run((int32_t) (rnd() % 3000));
			v9990Write(&chip, rnd() & 15, (uint8_t) rnd()), (void) v9990Read(&chip, rnd() & 15);
			CHECK(v9990Quiet(&chip) > 0);
		}
	}
}

int main(int argc, char** argv) {
	seed = argc > 1 ? (uint32_t) strtoul(argv[1], NULL, 0) | 1 : 1;
	bitmaps();
	patterns();
	cursors();
	commands();
	interrupts();
	states();
	for (size_t i = V9990_WIDTH * V9990_HEIGHT; i < sizeof(picture) / sizeof(*picture); i++) {
		CHECK(!picture[i]);
	}
	printf(failures ? "v9990test: %d failures\n" : "v9990test: all passed\n", failures);
	return failures != 0;
}
