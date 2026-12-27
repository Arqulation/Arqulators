/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The SST-1 (vdp/sst1) against its specification: its pipeline against another written a pixel at a time, with random settings, and its
// registers, frame buffer, textures, FIFO and swaps by hand.
#include "sst1.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Sst1 s;
static struct Sst1Memory m;
static uint64_t now;
static unsigned failed;
static uint32_t seed = 1;

static uint32_t any(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}
static void put(uint32_t at, uint32_t data) { sst1Write(&s, &m, at, 4, data, &now); }
static uint32_t get(uint32_t at) { return sst1Read(&s, &m, at, 4, &now); }
static void check(const char* what, uint32_t is, uint32_t wanted) {
	if (is != wanted) {
		if (failed++ < 20) {
			printf("%s: %x, not %x\n", what, is, wanted);
		}
	}
}
static void settle(void) {
	while (get(0) & 0x380) {
		now += 100;
	}
}
static void start(void) {
	now = 0;
	sst1Power(&s, &m);
	check("vendor", sst1Config(&s, now, 0), 0x0001121a);
	sst1SetConfig(&s, 0x10, 4, 0xffffffff);
	check("size", sst1Config(&s, now, 0x10), 0xff000000);
	sst1SetConfig(&s, 0x40, 4, 3);
	put(0x210, 1);
	put(0x214, 10 << 4 | 8 | 1 << 20);              // 640 across
	put(0x218, 150 << 11 | 0x40);
	put(0x21c, 479u << 22);
	put(0x20c, 480 << 16 | 639);
	put(0x220, 704 << 16 | 95);          // 800 by 525
	put(0x224, 523 << 16 | 2);
	sst1Write(&s, &m, 0x22c, 4, 0x400, &now);   // the first clock: 25.2 MHz
	sst1Write(&s, &m, 0x22c, 4, 0x500 | (102 - 2), &now);
	sst1Write(&s, &m, 0x22c, 4, 0x500 | (29 - 2), &now);
}

// The pipeline by hand
static int clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static int unit(unsigned bits, int other, int local, int localA, int by) {
	int v = bits & 1 ? 0 : other;
	v -= bits & 2 ? local : 0;
	v = (v * ((bits & 0x20 ? by : 255 - by) + 1)) >> 8;
	if ((bits >> 6 & 3) == 1) {
		v += local;
	} else if ((bits >> 6 & 3) == 2) {
		v += localA;
	}
	v = clamp(v);
	return bits & 0x100 ? 255 - v : v;
}
static bool passes(unsigned how, int a, int b) { return (how & 1 && a < b) || (how & 2 && a == b) || (how & 4 && a > b); }
static int part(unsigned how, bool source, int own, int a, int his, int hisA, int plain) {
	switch (how) {
	case 1: return a + 1;
	case 2: return (source ? his : own) + 1;
	case 3: return hisA + 1;
	case 4: return 256;
	case 5: return 256 - a;
	case 6: return 256 - (source ? his : own);
	case 7: return 256 - hisA;
	case 15: return (source ? (a < 255 - hisA ? a : 255 - hisA) : plain) + 1;
	default: return 0;
	}
}
static int const bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } }, small[2][2] = { { 2, 10 }, { 14, 6 } };

static void pipeline(void) {
	uint32_t const area = 37;
	for (int round = 0; round < 20000; round++) {
		// (Not with both of a unit's things to add, which it has no place for)
		uint32_t path = any() & 0x3fffff0;
		path &= ~((path >> 1 & 1u << 14) | (path >> 1 & 1u << 23));
		uint32_t const color0 = any(), color1 = any(), iterated = any(), za = any(), fogColor = any(), key = any() & 3 ? any() : color1;
		unsigned const rgb = any() % 3 == 0 ? 0 : 2, alpha = any() % 3 == 0 ? 0 : 2;
		uint32_t const all = path | rgb | alpha << 2;
		uint32_t fbz = (any() & 0x1f0ffb) | 0x4000 | (any() & 3 ? 0x600 : 0);
		if (fbz & 1 << 18) {
			fbz &= ~(1u << 4);
		}
		fbz = (fbz & ~(1u << 17)) | 1;
		uint32_t fog = any() & 0x3f, blend = any();
		blend = (blend & ~0xff0000u) | (any() & 1 ? 4u : 0u) << 16 | (any() & 1 ? 4u : 0u) << 20;
		int32_t const z = (int32_t) (any() % 0x12000) - 0x1000;
		int32_t const w = (int32_t) (any() >> (any() % 32));
		uint32_t const under = any() & 0xffff, depth = any() & 1 ? any() & 0xffff : (uint32_t) (z < 0 ? 0 : z > 0xffff ? 0xffff : z);
		uint32_t table[32];
		settle();
		for (int n = 0; n < 32; n++) {
			uint32_t const a = any() % 192, b = any() % 192;
			table[n] = (any() & 0xff) | a << 8 | (any() & 0xff) << 16 | b << 24;
			put(0x160 + n * 4, table[n]);
		}
		unsigned const x0 = 20 + any() % 40, y0 = 8 + any() % 8;
		// What is there
		put(0x114, 0x1c | 1 << 4);       // depth and colour to the back
		put(0x110, 0);
		for (unsigned x = 0; x < 8; x++) {
			put(0x400000 + y0 * 4096 + (x0 + x) * 4, depth << 16 | under);
		}
		put(0x114, 1 << 4 | 1 << 6);
		put(0x104, all);
		put(0x108, fog);
		put(0x10c, blend);
		put(0x110, fbz);
		put(0x12c, fogColor);
		put(0x130, za);
		put(0x134, key);
		put(0x144, color0);
		put(0x148, color1);
		put(0x120, 1);
		// Eight pixels of a triangle's first row
		put(0x118, x0 << 16 | (x0 + 8));
		put(0x11c, y0 << 16 | (y0 + 1));
		put(0x008, (x0 * 16) & 0xffff);
		put(0x00c, y0 * 16);
		put(0x010, ((x0 + 200) * 16) & 0xffff);
		put(0x014, y0 * 16);
		put(0x018, x0 * 16 - 16);
		put(0x01c, y0 * 16 + 32);
		int const own[3] = { (int) (iterated >> 16 & 255), (int) (iterated >> 8 & 255), (int) (iterated & 255) }, ownA = (int) (iterated >> 24);
		for (int n = 0; n < 24; n++) {
			put(0x020 + n * 4, 0);
		}
		for (int n = 0; n < 3; n++) {
			put(0x020 + n * 4, (uint32_t) own[n] << 12 | (any() & 0xfff));
		}
		put(0x02c, (uint32_t) z << 12);
		put(0x030, (uint32_t) ownA << 12);
		put(0x03c, (uint32_t) w);
		put(0x080, area);
		settle();

		// By hand
		int const zz = z < 0 ? 0 : z > 0xffff ? 0xffff : z;
		int64_t const w48 = (int64_t) w * 4;
		int wf;
		if (w48 >> 32) {
			wf = 0;
		} else if (!(w48 >> 16)) {
			wf = 0xffff;
		} else {
			int e = 0;
			while (!(w48 >> (31 - e) & 1)) {
				e++;
			}
			int const mantissa = (int) ((((w48 >> 16) << e) & 0x7fff) >> 3);
			wf = (e << 12 | (4095 - mantissa)) + 1;
			wf = wf > 0xffff ? 0xffff : wf;
		}
		int const otherA = alpha ? (int) (color1 >> 24) : ownA;
		int const localAs[4] = { ownA, (int) (color0 >> 24), zz >> 8, 0 }, localA = localAs[path >> 5 & 3];
		bool const zeroColor = path >> 7 & 1 ? false : path >> 4 & 1;
		int color[3], plain[3];
		bool keyed = true;
		for (int n = 0; n < 3; n++) {
			int const up = 16 - 8 * n, other = rgb ? (int) (color1 >> up & 255) : own[n], local = zeroColor ? (int) (color0 >> up & 255) : own[n];
			int const bys[8] = { 0, local, otherA, localA, 0, 0, 0, 0 };
			color[n] = unit(path >> 8 & 0x1ff, other, local, localA, bys[path >> 10 & 7]);
			keyed = keyed && other == (int) (key >> up & 255);
		}
		int const byA[8] = { 0, localA, otherA, localA, 0, 0, 0, 0 };
		int const a = unit(path >> 17 & 0x1ff, otherA, localA, localA, byA[path >> 19 & 7]);
		int const bias = fbz & 1 << 16 ? (int16_t) za : 0, source = (fbz & 8 ? wf : zz) + bias, d = source < 0 ? 0 : source > 0xffff ? 0xffff : source;
		for (unsigned x = 0; x < 8; x++) {
			uint32_t wanted = under, deep = depth;
			unsigned const px = x0 + x;
			int const by = fbz & 1 << 11 ? small[y0 & 1][px & 1] : bayer[y0 & 3][px & 3];
			bool alive = !(fbz & 2 && keyed) && !(fbz & 1 << 13 && !(otherA & 1)) && !(blend & 1 && !passes(blend >> 1 & 7, a, (int) (blend >> 24)));
			alive = alive && !(fbz & 1 << 4 && !passes(fbz >> 5 & 7, fbz & 1 << 20 ? (int) (za & 0xffff) : d, (int) depth));
			if (alive) {
				int const hisA = fbz & 1 << 18 ? (int) (depth & 255) : 255;
				uint32_t out = 0;
				for (int n = 0; n < 3; n++) {
					int const f = (int) (fogColor >> (16 - 8 * n) & 255);
					int v = color[n];
					plain[n] = v;
					if (fog & 1) {
						uint32_t const pair = table[wf >> 11] >> (wf >> 10 & 1) * 16;
						int const level = fog & 0x10 ? zz >> 8 : fog & 8 ? ownA : (int) ((pair >> 8 & 255) + (((pair & 255) * (unsigned) (wf >> 2 & 255)) >> 10)) & 255;
						int const in = fog & 4 ? 0 : v;
						v = clamp(in + (fog & 0x20 ? f : (((fog & 2 ? 0 : f) - in) * (level + 1)) >> 8));
					}
					color[n] = v;
				}
				int const raw[3] = { (int) (under >> 11), (int) (under >> 5 & 63), (int) (under & 31) };
				int result[3];
				for (int n = 0; n < 3; n++) {
					int v = color[n];
					if (blend & 16) {
						int his = n == 1 ? raw[1] << 2 | raw[1] >> 4 : raw[n] << 3 | raw[n] >> 2;
						if (fbz & 1 << 19 && fbz & 1 << 8) {
							his = clamp(n == 1 ? his + 2 - (by >> 2) : his + 4 - (by >> 1));
						}
						v = clamp((v * part(blend >> 8 & 15, true, v, a, his, hisA, plain[n]) >> 8) + (his * part(blend >> 12 & 15, false, v, a, his, hisA, plain[n]) >> 8));
					}
					int const most = n == 1 ? 63 : 31;
					result[n] = fbz & 1 << 8 ? (v * most * 16 / 255 + by) >> 4 : v >> (n == 1 ? 2 : 3);
				}
				// (The colours are used again for the next pixel)
				for (int n = 0; n < 3; n++) {
					color[n] = plain[n];
				}
				out = (uint32_t) (result[0] << 11 | result[1] << 5 | result[2]);
				wanted = fbz & 1 << 9 ? out : under;
				int newA = a;
				if (blend & 16) {
					newA = clamp((blend >> 16 & 15 ? a : 0) + (blend >> 20 & 15 ? hisA : 0));
				}
				deep = fbz & 1 << 10 ? (uint32_t) (fbz & 1 << 18 ? newA : d) : depth;
			}
			put(0x114, 1 << 6);
			uint32_t const at = 0x400000 + y0 * 2048 + px * 2;
			uint32_t const is = sst1Read(&s, &m, at, 2, &now);
			put(0x114, 2 << 6);
			uint32_t const isDeep = sst1Read(&s, &m, at, 2, &now);
			if ((is != wanted || isDeep != deep) && failed++ < 8) {
				printf("round %d pixel %u: %04x %04x, not %04x %04x (path %x fbz %x alpha %x fog %x)\n", round, x, is, isDeep, wanted, deep, all, fbz, blend, fog);
			}
		}
	}
}

// Two triangles that share an edge draw every pixel between them once
static void edges(void) {
	put(0x104, 2);
	put(0x108, 0);
	put(0x148, 0x080808);
	put(0x10c, 1 << 4 | 4 << 8 | 4 << 12);   // each adds to what is there
	for (int round = 0; round < 3000; round++) {
		put(0x110, 0x4200);
		put(0x118, 0 << 16 | 64);
		put(0x11c, 0 << 16 | 64);
		put(0x148, 0);
		put(0x124, 0);
		put(0x148, 0x080808);
		int v[4][2];
		for (int n = 0; n < 4; n++) {
			v[n][0] = (int) (any() % 960);
			v[n][1] = (int) (any() % 960);
		}
		// A fan about the first edge: the third and fourth points on either side of it
		int64_t side[2];
		for (int n = 0; n < 2; n++) {
			side[n] = (int64_t) (v[1][0] - v[0][0]) * (v[2 + n][1] - v[0][1]) - (int64_t) (v[1][1] - v[0][1]) * (v[2 + n][0] - v[0][0]);
		}
		if ((side[0] > 0) == (side[1] > 0) || !side[0] || !side[1]) {
			continue;
		}
		put(0x120, 1);
		for (int n = 0; n < 2; n++) {
			int const* p[3] = { v[0], v[1], v[2 + n] };
			for (int i = 0; i < 3; i++) {
				for (int j = i + 1; j < 3; j++) {
					if (p[j][1] < p[i][1]) {
						int const* const t = p[i];
						p[i] = p[j];
						p[j] = t;
					}
				}
			}
			for (int i = 0; i < 3; i++) {
				put(0x008 + i * 8, (uint32_t) p[i][0]);
				put(0x00c + i * 8, (uint32_t) p[i][1]);
			}
			int64_t const area = (int64_t) (p[0][0] - p[1][0]) * (p[1][1] - p[2][1]) - (int64_t) (p[1][0] - p[2][0]) * (p[0][1] - p[1][1]);
			put(0x080, area < 0 ? 0x80000000 : 0);
		}
		settle();
		put(0x114, 1 << 6);
		uint32_t twice = 0, drawn = 0;
		for (unsigned y = 0; y < 60; y++) {
			for (unsigned x = 0; x < 60; x += 2) {
				uint32_t const d = get(0x400000 + y * 2048 + x * 2);
				for (int n = 0; n < 2; n++) {
					uint32_t const pixel = d >> 16 * n & 31;
					twice += pixel > 1;
					drawn += pixel == 1;
				}
			}
		}
		check("pixels drawn twice", twice, 0);
		check("pixels counted", get(0x15c), drawn);
		int64_t const twiceArea = llabs(side[0]) + llabs(side[1]);
		int64_t const off = (int64_t) drawn * 512 - twiceArea;
		check("area", (uint32_t) (llabs(off) > 512 * 150), 0);
	}
	put(0x10c, 0);
}

static float number(uint32_t bits) {
	float f;
	memcpy(&f, &bits, 4);
	return f;
}
static uint32_t bitsOf(float f) {
	uint32_t bits;
	memcpy(&bits, &f, 4);
	return bits;
}
static void textures(void) {
	(void) number;
	// Every size and shape in 5-6-5: a texel for each pixel, drawn as they are
	for (unsigned narrow = 0; narrow < 4; narrow++) {
		for (unsigned wider = 0; wider < 2; wider++) {
			for (unsigned level = 0; level < 9; level++) {
				for (unsigned wide = 0; wide < 2; wide++) {
					unsigned const big = 256 >> level, little = 256 >> narrow >> level ? 256 >> narrow >> level : 1, w = wider ? big : little, h = wider ? little : big;
					uint32_t const mode = (wide ? 10u : 3u) << 8 | 0x41000u >> 0;
					put(0x300, (wide ? 10u : 3u) << 8 | 1 << 12 | 1 << 18 | 1 << 21 | 1 << 27);
					(void) mode;
					put(0x304, level << 2 | level << 8 | narrow << 21 | wider << 20);
					put(0x30c, 0x1000);
					uint32_t const salt = any();
#define TEXEL(x, y) (((x) * 40503u + (y) * 60493u + salt) >> 5 & (wide ? 0xffff : 0xff))
					for (unsigned y = 0; y < h; y++) {
						for (unsigned x = 0; x < w; x += wide ? 2 : 4) {
							uint32_t d = 0;
							for (unsigned n = 0; n < (wide ? 2u : 4u); n++) {
								d |= TEXEL(x + n, y) << n * (wide ? 16 : 8);
							}
							put(0x800000 + (level << 17 | y << 9 | (wide ? x >> 1 : x >> 1 & ~1u) << 2), d);
						}
					}
					put(0x104, 1u << 27 | 1);
					put(0x110, 0x4200);
					put(0x10c, 0);
					put(0x108, 0);
					for (int n = 0; n < 24; n++) {
						put(0x020 + n * 4, 0);
					}
					put(0x034, 1u << (18 + level) >> 1);
					put(0x038, 1u << (18 + level) >> 1);
					put(0x054, 1u << (18 + level));
					put(0x078, 1u << (18 + level));
					// (A triangle that has all of it)
					put(0x008, 0);
					put(0x00c, 0);
					put(0x010, (2 * w + 2) * 16);
					put(0x014, 0);
					put(0x018, 0);
					put(0x01c, (2 * h + 2) * 16);
					put(0x080, 0);
					put(0x114, 1 << 6);
					for (unsigned y = 0; y < h; y++) {
						for (unsigned x = 0; x < w; x++) {
							uint32_t const c = TEXEL(x, y);
							check("texel", sst1Read(&s, &m, 0x400000 + y * 2048 + x * 2, 2, &now), wide ? c : (c >> 3) << 11 | (c >> 2) << 5 | c >> 3);
						}
					}
#undef TEXEL
				}
			}
		}
	}
	// In perspective, through floats: S/W is twice as fast where W is half
	put(0x300, 3u << 8 | 1 << 12 | 1 << 18 | 1 << 21 | 1 << 27 | 1);
	put(0x304, 0);
	put(0x30c, 0);
	for (unsigned y = 0; y < 256; y++) {
		for (unsigned x = 0; x < 256; x += 4) {
			put(0x800000 + (y << 9 | (x >> 1 & ~1u) << 2), (x + 0) | (x + 1) << 8 | (x + 2) << 16 | (x + 3) << 24);
		}
	}
	for (int n = 0; n < 24; n++) {
		put(0x0a0 + n * 4, 0);
	}
	put(0x0b4, bitsOf(0.5f));            // S/W from 0.5, by 0.5 a pixel
	put(0x0d4, bitsOf(0.5f));
	put(0x0bc, bitsOf(1.f));             // 1/W from 1, by -1/256
	put(0x0dc, bitsOf(-1.f / 256));
	put(0x088, bitsOf(0));
	put(0x08c, bitsOf(0));
	put(0x090, bitsOf(200));
	put(0x094, bitsOf(0));
	put(0x098, bitsOf(0));
	put(0x09c, bitsOf(4));
	put(0x100, 0);
	for (unsigned x = 0; x < 100; x++) {
		unsigned const s0 = (unsigned) ((0.5 + 0.5 * x) / (1 - x / 256.));
		check("perspective", sst1Read(&s, &m, 0x400000 + x * 2, 2, &now) & 31, s0 >> 3);
	}
	// The palette, and the four between
	put(0x300, 5u << 8 | 1 << 12 | 1 << 18 | 1 << 21 | 1 << 27 | 6);
	for (unsigned n = 0; n < 256; n++) {
		put(0x334 + (n & 7) * 4, 0x80000000 | (n >> 1) << 24 | n * 0x010101);
	}
	for (int n = 0; n < 24; n++) {
		put(0x020 + n * 4, 0);
	}
	put(0x034, 10 << 18);                // the edge of texels 9 and 10: the middle of them
	put(0x038, 10 << 18);
	put(0x080, 0);
	uint32_t const c = sst1Read(&s, &m, 0x400000, 2, &now);
	check("between", c >> 5 & 63, 9 >> 2);
}

static void frames(void) {
	// Formats and lanes, there and back
	put(0x110, 0x4000);
	put(0x114, 0 | 1 << 4 | 1 << 6);
	put(0x400000, 0x1234abcd);
	check("5-6-5", get(0x400000), 0x1234abcd);
	put(0x114, 0 | 1 << 4 | 1 << 6 | 1 << 11);
	put(0x400000, 0x1234abcd);
	put(0x114, 1 << 6);
	check("swapped", get(0x400000), 0xabcd1234);
	put(0x114, 1 | 1 << 4 | 1 << 6);
	sst1Write(&s, &m, 0x400002, 2, 0x7c1f, &now);
	check("half of it", get(0x400000), 0xf81f1234);
	put(0x114, 4 | 1 << 4 | 1 << 6);
	put(0x400000 + 5 * 4096 + 3 * 4, 0xff8040);
	put(0x114, 4 | 1 << 4 | 1 << 6);
	check("8-8-8", get(0x400000 + 5 * 2048 + 2 * 2) >> 16, 0xfc08);
	put(0x114, 4 | 1 << 4 | 1 << 6 | 1 << 13);
	check("from the bottom", get(0x400000 + (479 - 5) * 2048 + 2 * 2) >> 16, 0xfc08);

	// Swaps: nothing is drawn before one is done, and one takes a picture at least
	settle();
	uint64_t const period = s.period;
	check("sixty a second", (uint32_t) (period > 830000 && period < 836000), 1);
	check("front", get(0) >> 10 & 3, s.front);
	put(0x110, 0x4200);
	put(0x118, 640);
	put(0x11c, 480);
	put(0x148, 0xffffff);
	put(0x124, 0);
	put(0x128, 1);
	put(0x148, 0);
	put(0x124, 0);
	put(0x128, 1);
	check("pending", get(0) >> 28 & 7, 2);
	uint8_t const front = s.front;
	uint64_t const asked = now;
	while (s.front == front) {
		now += 1000;
		get(0);
	}
	check("a wait", (uint32_t) (now - asked <= period + 2000), 1);
	sst1Settle(&s);
	check("white", m.bytes[(uint32_t) s.front * 150 * 4096], 0xff);
	uint64_t const first = s.synced;
	while (s.front != front) {
		now += 1000;
		get(0);
	}
	check("another picture", (uint32_t) (s.synced - first), (uint32_t) period);
	sst1Settle(&s);
	check("black", m.bytes[(uint32_t) s.front * 150 * 4096], 0);
	check("none pending", get(0) >> 28 & 7, 0);
	put(0x128, 1 | 2 << 1);
	uint64_t const second = s.synced;
	while (s.front == front) {
		now += 1000;
		get(0);
	}
	check("three pictures", (uint32_t) (s.synced - second), (uint32_t) period * 3);
	// The bus waits when the FIFO is full
	settle();
	put(0x128, 1);
	put(0x128, 1);
	uint64_t const before = now;
	for (int n = 0; n < 63; n++) {
		put(0x148, 0);
	}
	check("room", (uint32_t) (now - before), 0);
	check("no more", get(0) & 63, 0);
	put(0x148, 0);
	put(0x148, 0);
	check("a wait for room", (uint32_t) (now - before > 1000), 1);
	settle();
	// A state in the middle of it goes on as it would have
	put(0x128, 1);
	put(0x148, 0x123456);
	sst1Settle(&s);
	struct Sst1 const kept = s;
	uint8_t* const memory = malloc(SST1_MEMORY);
	memcpy(memory, m.bytes, SST1_MEMORY);
	uint64_t const at = now;
	settle();
	uint64_t const ended = now;
	sst1Settle(&s);
	s = kept;
	sst1Loaded(&s, &m);
	memcpy(m.bytes, memory, SST1_MEMORY);
	now = at;
	settle();
	check("a state", (uint32_t) (now - ended), 0);
	check("and its colour", get(0x148), 0x123456);
	free(memory);
}

int main(void) {
	m.bytes = malloc(SST1_MEMORY);
	m.touched = malloc(SST1_MEMORY >> SST1_PAGE);
	m.picture = calloc(SST1_WIDTH * SST1_HEIGHT, 4);
	uint32_t sums[2] = { 0 };
	for (int thread = 0; thread < 2; thread++) {
		sst1Thread(thread);
		seed = 1;
		start();
		frames();
		pipeline();
		edges();
		textures();
		sst1Settle(&s);
		for (uint32_t n = 0; n < SST1_MEMORY; n++) {
			sums[thread] = (sums[thread] ^ m.bytes[n]) * 16777619;
		}
		for (unsigned n = 0; n < sizeof(s); n++) {
			sums[thread] = (sums[thread] ^ ((uint8_t*) &s)[n]) * 16777619;
		}
	}
	sst1Thread(false);
	check("the same on a thread", sums[1], sums[0]);
	printf(failed ? "%u wrong\n" : "the SST-1 is as specified\n", failed);
	free(m.bytes);
	free(m.touched);
	free(m.picture);
	return failed != 0;
}
