/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "sst1.h"

#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <string.h>

enum {   // the registers, by address
	STATUS = 0x000, VERTICES = 0x008, PARAMETERS = 0x020, TRIANGLE = 0x080, FLOATS = 0x088, F_TRIANGLE = 0x100, COLOR_PATH = 0x104, FOG_MODE = 0x108,
	ALPHA_MODE = 0x10c, FBZ_MODE = 0x110, LFB_MODE = 0x114, CLIP_X = 0x118, CLIP_Y = 0x11c, NOP = 0x120, FASTFILL = 0x124, SWAP = 0x128,
	FOG_COLOR = 0x12c, ZA_COLOR = 0x130, CHROMA_KEY = 0x134, STIPPLE = 0x140, COLOR0 = 0x144, COLOR1 = 0x148, COUNTERS = 0x14c, FOG_TABLE = 0x160,
	INIT4 = 0x200, V_RETRACE = 0x204, BACK_PORCH = 0x208, DIMENSIONS = 0x20c, INIT0 = 0x210, INIT1 = 0x214, INIT2 = 0x218, INIT3 = 0x21c,
	H_SYNC = 0x220, V_SYNC = 0x224, CLUT = 0x228, DAC = 0x22c, TEXTURE_MODE = 0x300, T_LOD = 0x304, T_DETAIL = 0x308, TEX_BASE = 0x30c,
	TREX_INIT1 = 0x320, NCC = 0x324,
};
#define REG(name) s->regs[(name) / 4]
#define TREX(name) s->texture[((name) - TEXTURE_MODE) / 4]
enum { PIXELS_IN, CHROMA_FAIL, Z_FAIL, A_FAIL, PIXELS_OUT };

// How many go through the pipeline together
enum { N = 8 };
enum { FIVE_UP = 15, FIVE_BY = 63737, SIX_UP = 14, SIX_BY = 64765 };
#define EACH for (int i = 0; i < N; i++)
typedef int32_t Lane[N] __attribute__((aligned(32)));

static inline int32_t clamp(int32_t v, int32_t least, int32_t most) { return v < least ? least : v > most ? most : v; }
static inline void touch(const struct Sst1Memory* m, uint32_t at) { m->touched[at >> SST1_PAGE] = 0xff; }

// --- Tables: what a colour becomes in five and six bits at each place of the dither, and logarithms

static uint8_t five[16][256], six[16][256];
static uint8_t const order4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 }, order2[4] = { 2, 10, 14, 6 };
static uint8_t logs[257];                // of 1 to 2, in 256ths

// The logarithm of a number to the base of two, in 256ths
static int32_t logOf(uint64_t v) {
	if (!v) {
		return -(64 << 8);
	}
	int const top = 63 - __builtin_clzll(v);
	uint32_t const next = (uint32_t) (top >= 8 ? v >> (top - 8) : v << (8 - top)) & 0xff;
	return top * 256 + logs[next];
}
static void makeTables(void) {
	if (six[0][255]) {
		return;
	}
	for (unsigned n = 0; n < 256; n++) {
		uint64_t x = (uint64_t) (256 + n) << 23;   // 1.31
		unsigned bits = 0;
		for (int b = 0; b < 8; b++) {
			x = (x * x) >> 31;
			bits <<= 1;
			if (x >> 32) {
				x >>= 1;
				bits |= 1;
			}
		}
		logs[n] = (uint8_t) bits;
	}
	for (unsigned d = 0; d < 16; d++) {
		for (unsigned c = 0; c < 256; c++) {
			five[d][c] = (uint8_t) ((c * 31 * 16 / 255 + d) >> 4);
			six[d][c] = (uint8_t) ((c * 63 * 16 / 255 + d) >> 4);
		}
	}
}
static inline unsigned ditherAt(uint32_t mode, unsigned x, unsigned y) { return mode & 1 << 11 ? order2[(y & 1) * 2 + (x & 1)] : order4[(y & 3) * 4 + (x & 3)]; }

// --- The frame buffer: rows one after another in each buffer, the third being the depth's or the alpha's

// (A row has that many tiles of 64, counted in halves of two)
static inline uint32_t rowOf(const struct Sst1* s) { return ((REG(INIT1) >> 4 & 15) ? (REG(INIT1) >> 4 & 15) * 64 : 1024) * 2; }
static inline uint32_t bufferAt(const struct Sst1* s, unsigned n) { return n * (REG(INIT2) >> 11 & 0x1ff) * 4096; }
static inline uint32_t flipped(const struct Sst1* s, uint32_t y) { return ((REG(INIT3) >> 22) - y) & 1023; }
// (Within the memory, two bytes at a time)
static inline uint32_t wrapped(uint32_t at) { return at & (SST1_FRAME_SIZE - 2); }
static inline uint16_t load(const struct Sst1Memory* m, uint32_t at) {
	uint16_t v;
	memcpy(&v, m->bytes + wrapped(at), 2);
	return v;
}
static inline void store(const struct Sst1Memory* m, uint32_t at, uint32_t v) {
	uint16_t const data = (uint16_t) v;
	memcpy(m->bytes + wrapped(at), &data, 2);
	touch(m, wrapped(at));
}

// --- The pixel pipeline, from the chroma key on: `N` pixels of a row

struct Pixels {
	Lane alive;                      // all ones, or none
	Lane r, g, b, a;                 // from the combine units
	Lane keyR, keyG, keyB;           // the colours the chroma key looks at
	Lane keyA;                       // and the alpha the mask does
	Lane z;                          // the iterated depth, 0-FFFF
	Lane w;                          // the depth from 1/W, 0-FFFF
	Lane iteratedA;
};
struct Target {                      // where a row is
	uint32_t color, depth;
	unsigned y;
};

static inline int32_t sum(const int32_t* v) {
	int32_t n = 0;
	EACH n -= v[i];
	return n;
}
static inline void compare(Lane to, const int32_t* a, const int32_t* b, unsigned how) {
	int32_t const less = -(int32_t) (how & 1), same = -(int32_t) (how >> 1 & 1), more = -(int32_t) (how >> 2 & 1);
	EACH to[i] = (-(a[i] < b[i]) & less) | (-(a[i] == b[i]) & same) | (-(a[i] > b[i]) & more);
}
static inline void factor(Lane to, unsigned how, bool source, const int32_t* own, const int32_t* sourceA, const int32_t* other, const int32_t* otherA, const int32_t* unfogged) {
	switch (how) {
	case 1: EACH to[i] = sourceA[i] + 1; break;
	case 2: EACH to[i] = (source ? other[i] : own[i]) + 1; break;
	case 3: EACH to[i] = otherA[i] + 1; break;
	case 4: EACH to[i] = 256; break;
	case 5: EACH to[i] = 256 - sourceA[i]; break;
	case 6: EACH to[i] = 256 - (source ? other[i] : own[i]); break;
	case 7: EACH to[i] = 256 - otherA[i]; break;
	case 15:
		if (source) {
			EACH to[i] = (sourceA[i] < 255 - otherA[i] ? sourceA[i] : 255 - otherA[i]) + 1;
		} else {
			EACH to[i] = unfogged[i] + 1;
		}
		break;
	default: EACH to[i] = 0; break;
	}
}

static inline void loads(Lane to, const struct Sst1Memory* m, uint32_t at) {
	if (wrapped(at) <= SST1_FRAME_SIZE - N * 2) {
		uint16_t v[N];
		memcpy(v, m->bytes + wrapped(at), sizeof(v));
		EACH to[i] = v[i];
	} else {
		EACH to[i] = load(m, at + (uint32_t) i * 2);
	}
}
// Colours of eight bits in five and six, `by` being the place's of the dither. (The multipliers are 31 and 63 times 16/255, right for each of the 256)
static inline int32_t fiveOf(int32_t c, int32_t by) { return ((c * FIVE_BY >> FIVE_UP) + by) >> 4; }
static inline int32_t sixOf(int32_t c, int32_t by) { return ((c * SIX_BY >> SIX_UP) + by) >> 4; }

static void finish(struct Sst1* s, const struct Sst1Memory* m, struct Pixels* p, const struct Target* t, int x) {
	uint32_t const mode = REG(FBZ_MODE), alphaMode = REG(ALPHA_MODE), fogMode = REG(FOG_MODE);
	int32_t* const alive = p->alive;
	int32_t before = sum(alive), after;
	if (mode & 4) {
		if (mode & 1 << 12) {
			uint32_t const row = REG(STIPPLE) >> (t->y & 3) * 8;
			EACH alive[i] &= -(int32_t) (row >> (7 - ((x + i) & 7)) & 1);
		} else {
			uint32_t pattern = REG(STIPPLE);
			EACH {
				if (alive[i]) {
					alive[i] = -(int32_t) (pattern >> 31);
					pattern = pattern << 1 | pattern >> 31;
				}
			}
			REG(STIPPLE) = pattern;
		}
		before = sum(alive);
	} else if (!(mode & 1 << 12) && before) {
		unsigned const by = (unsigned) before & 31;
		REG(STIPPLE) = by ? REG(STIPPLE) << by | REG(STIPPLE) >> (32 - by) : REG(STIPPLE);
	}
	if (mode & 2) {
		int32_t const r = REG(CHROMA_KEY) >> 16 & 0xff, g = REG(CHROMA_KEY) >> 8 & 0xff, b = REG(CHROMA_KEY) & 0xff;
		EACH alive[i] &= -((p->keyR[i] != r) | (p->keyG[i] != g) | (p->keyB[i] != b));
		after = sum(alive);
		s->counted[CHROMA_FAIL] += (uint32_t) (before - after);
		before = after;
	}
	if (mode & 1 << 13 || alphaMode & 1) {
		if (mode & 1 << 13) {
			EACH alive[i] &= -(p->keyA[i] & 1);
		}
		if (alphaMode & 1) {
			Lane reference, passes;
			EACH reference[i] = (int32_t) (alphaMode >> 24);
			compare(passes, p->a, reference, alphaMode >> 1 & 7);
			EACH alive[i] &= passes[i];
		}
		after = sum(alive);
		s->counted[A_FAIL] += (uint32_t) (before - after);
		before = after;
	}
	if (!before) {
		return;
	}

	Lane depth, old;
	{
		int32_t const bias = mode & 1 << 16 ? (int16_t) REG(ZA_COLOR) : 0;
		int32_t const* const from = mode & 8 ? p->w : p->z;
		EACH depth[i] = clamp(from[i] + bias, 0, 0xffff);
	}
	if (mode & (1 << 4 | 1 << 18)) {
		loads(old, m, t->depth + (uint32_t) x * 2);
	}
	if (mode & 1 << 4) {
		Lane passes;
		if (mode & 1 << 20) {
			Lane constant;
			EACH constant[i] = REG(ZA_COLOR) & 0xffff;
			compare(passes, constant, old, mode >> 5 & 7);
		} else {
			compare(passes, depth, old, mode >> 5 & 7);
		}
		EACH alive[i] &= passes[i];
		after = sum(alive);
		s->counted[Z_FAIL] += (uint32_t) (before - after);
		if (!after) {
			return;
		}
		before = after;
	}
	s->counted[PIXELS_OUT] += (uint32_t) before;

	Lane plain[3];
	int32_t* const color[3] = { p->r, p->g, p->b };
	if ((alphaMode >> 12 & 15) == 15) {
		memcpy(plain[0], p->r, sizeof(Lane));
		memcpy(plain[1], p->g, sizeof(Lane));
		memcpy(plain[2], p->b, sizeof(Lane));
	}
	if (fogMode & 1) {
		Lane by;
		if (!(fogMode & 0x20)) {
			if (fogMode & 0x10) {
				EACH by[i] = (p->z[i] >> 8) + 1;
			} else if (fogMode & 8) {
				EACH by[i] = p->iteratedA[i] + 1;
			} else {
				EACH {
					uint32_t const pair = REG(FOG_TABLE + (p->w[i] >> 11) * 4) >> (p->w[i] >> 10 & 1) * 16;
					by[i] = (int32_t) (((pair >> 8 & 0xff) + ((pair & 0xff) * ((uint32_t) p->w[i] >> 2 & 0xff) >> 10)) & 0xff) + 1;
				}
			}
		}
		for (int c = 0; c < 3; c++) {
			int32_t const fog = REG(FOG_COLOR) >> (16 - 8 * c) & 0xff, add = fogMode & 2 ? 0 : fog, keep = fogMode & 4 ? 0 : -1;
			int32_t* const v = color[c];
			if (fogMode & 0x20) {
				EACH v[i] = clamp((v[i] & keep) + fog, 0, 255);
			} else {
				EACH v[i] = clamp((v[i] & keep) + ((add - (v[i] & keep)) * by[i] >> 8), 0, 255);
			}
		}
	}

	Lane under;
	bool const colors = mode & 1 << 9;
	Lane newA;
	memcpy(newA, p->a, sizeof(Lane));
	if (alphaMode & 1 << 4) {
		Lane d[3], dA, f, h;
		loads(under, m, t->color + (uint32_t) x * 2);
		EACH d[0][i] = (under[i] >> 8 & 0xf8) | (under[i] >> 13 & 7);
		EACH d[1][i] = (under[i] >> 3 & 0xfc) | (under[i] >> 9 & 3);
		EACH d[2][i] = (under[i] << 3 & 0xf8) | (under[i] >> 2 & 7);
		if ((mode & (1 << 19 | 1 << 8)) == (1 << 19 | 1 << 8)) {
			EACH {
				int32_t const by = (int32_t) ditherAt(mode, (unsigned) (x + i), t->y);
				d[0][i] = clamp(d[0][i] + 4 - (by >> 1), 0, 255);
				d[1][i] = clamp(d[1][i] + 2 - (by >> 2), 0, 255);
				d[2][i] = clamp(d[2][i] + 4 - (by >> 1), 0, 255);
			}
		}
		if (mode & 1 << 18) {
			EACH dA[i] = old[i] & 0xff;
		} else {
			EACH dA[i] = 255;
		}
		for (int c = 0; c < 3; c++) {
			int32_t* const v = color[c];
			factor(f, alphaMode >> 8 & 15, true, v, p->a, d[c], dA, plain[c]);
			factor(h, alphaMode >> 12 & 15, false, v, p->a, d[c], dA, plain[c]);
			EACH v[i] = clamp((v[i] * f[i] >> 8) + (d[c][i] * h[i] >> 8), 0, 255);
		}
		if (mode & 1 << 18) {
			int32_t const own = (alphaMode >> 16 & 15) == 4 ? 256 : 0, his = (alphaMode >> 20 & 15) == 4 ? 256 : 0;
			EACH newA[i] = clamp((p->a[i] * own >> 8) + (dA[i] * his >> 8), 0, 255);
		}
	}

	if (colors) {
		uint8_t line[N * 2] = { 0 };
		uint32_t const at = wrapped(t->color + (uint32_t) x * 2);
		Lane out;
		if (mode & 1 << 8) {
			int32_t four[4];
			Lane by;
			for (unsigned i = 0; i < 4; i++) {
				four[i] = (int32_t) ditherAt(mode, (unsigned) x + i, t->y);
			}
			EACH by[i] = four[i & 3];
			EACH out[i] = fiveOf(p->r[i], by[i]) << 11 | sixOf(p->g[i], by[i]) << 5 | fiveOf(p->b[i], by[i]);
		} else {
			EACH out[i] = (p->r[i] & 0xf8) << 8 | (p->g[i] & 0xfc) << 3 | p->b[i] >> 3;
		}
		if (at <= SST1_FRAME_SIZE - sizeof(line)) {
			uint16_t* const pixels = (uint16_t*) (void*) (m->bytes + at);
			EACH pixels[i] = (uint16_t) ((out[i] & alive[i]) | (pixels[i] & ~alive[i]));
			touch(m, at);
			touch(m, at + sizeof(line) - 1);
		} else {
			EACH if (alive[i]) {
				store(m, at + (uint32_t) i * 2, (uint32_t) out[i]);
			}
		}
	}
	if (mode & 1 << 10) {
		int32_t const* const out = mode & 1 << 18 ? newA : depth;
		uint32_t const at = wrapped(t->depth + (uint32_t) x * 2);
		if (at <= SST1_FRAME_SIZE - N * 2) {
			uint16_t* const pixels = (uint16_t*) (void*) (m->bytes + at);
			EACH pixels[i] = (uint16_t) ((out[i] & alive[i]) | (pixels[i] & ~alive[i]));
			touch(m, at);
			touch(m, at + N * 2 - 1);
		} else {
			EACH if (alive[i]) {
				store(m, at + (uint32_t) i * 2, (uint32_t) out[i]);
			}
		}
	}
}

// --- The TREX

struct Level {
	uint32_t at;                     // in bytes
	uint32_t row;                    // texels to a row
	int32_t across, down;            // one less than the size
};
struct Texture {
	struct Level levels[9];
	uint32_t colors[256];            // what the bytes of the formats of eight bits, or the low ones of a pair, are
	uint32_t mode;
	unsigned format;
	bool wide;                       // two bytes to a texel
	int32_t lodBase;                 // the level of detail in 256ths, before 1/W
	int32_t least, most, bias;
	bool direct;                     // one that has no colours of its own: its configuration
};
static void levelsOf(const struct Sst1* s, struct Texture* t) {
	uint32_t const lod = TREX(T_LOD);
	unsigned const narrow = lod >> 21 & 3;
	bool const wider = lod >> 20 & 1, split = lod >> 19 & 1;
	uint32_t at = TREX(TEX_BASE) << 3;
	t->wide = (TREX(TEXTURE_MODE) >> 8 & 15) >= 8;
	for (unsigned n = 0; n < 9; n++) {
		if (lod >> 24 & 1 && n && n <= 3) {
			at = TREX(TEX_BASE + n * 4) << 3;
		}
		uint32_t const big = 256u >> n, small = 256u >> narrow >> n, w = wider ? big : small, h = wider ? small : big;
		t->levels[n] = (struct Level) { at, w > 2 ? w : 2, (int32_t) (w ? w : 1) - 1, (int32_t) (h ? h : 1) - 1 };
		if (!split || (n & 1) == (lod >> 18 & 1)) {
			at += (t->levels[n].row * (h > 2 ? h : 2)) << t->wide;
		}
	}
}
static uint32_t yiqColor(const uint32_t* table, unsigned n) {
	int const y = table[n >> 6] >> (n >> 4 & 3) * 8 & 0xff;
	uint32_t const i = table[4 + (n >> 2 & 3)], q = table[8 + (n & 3)];
	uint32_t color = 0xff;
	for (int c = 18; c >= 0; c -= 9) {
		int const of = (int) (i >> c & 0x1ff), more = (int) (q >> c & 0x1ff);
		color = color << 8 | (uint32_t) clamp(y + ((of ^ 0x100) - 0x100) + ((more ^ 0x100) - 0x100), 0, 255);
	}
	return color;
}
static uint32_t rgb332(unsigned n) {
	unsigned const r = n >> 5, g = n >> 2 & 7, b = n & 3;
	return 0xff000000 | (r << 5 | r << 2 | r >> 1) << 16 | (g << 5 | g << 2 | g >> 1) << 8 | b * 0x55;
}
static void colorsOf(const struct Sst1* s, struct Texture* t) {
	uint32_t const* const ncc = &TREX(NCC) + (t->mode & 0x20 ? 12 : 0);
	for (unsigned n = 0; n < 256; n++) {
		uint32_t c = 0;
		switch (t->format) {
		case 0: case 8: c = rgb332(n); break;
		case 1: case 9: c = yiqColor(ncc, n); break;
		case 2: c = n * 0x01010101; break;
		case 3: case 13: c = 0xff000000 | n * 0x010101; break;
		case 4: c = (n >> 4) * 0x11000000 | (n & 15) * 0x111111; break;
		case 5: case 14: c = 0xff000000 | s->palette[n]; break;
		default: return;
		}
		t->colors[n] = c;
	}
}
// Four texels in proportion, all their colours at once: two in each word
static inline uint32_t between(uint32_t a, uint32_t b, uint32_t by) {
	uint32_t const low = 0xff00ff, x = a & low, y = a >> 8 & low, u = b & low, v = b >> 8 & low;
	return ((x * (256 - by) + u * by) >> 8 & low) | ((y * (256 - by) + v * by) & 0xff00ff00);
}

// Each color channel or alpha of a combine unit, here and in the FBI: `bits` are zero_other, sub_clocal, the three of mselect, reverse_blend,
// add_clocal, add_alocal and invert_output
static inline void combine(int32_t* to, unsigned bits, const int32_t* other, const int32_t* local, const int32_t* localA, const int32_t* by) {
	int32_t const has = bits & 1 ? 0 : -1, less = bits & 2 ? -1 : 0, turn = bits & 0x20 ? 0 : 0xff, invert = bits & 0x100 ? 0xff : 0;
	int32_t const own = bits & 0x40 ? -1 : 0, ownA = (bits & 0xc0) == 0x80 ? -1 : 0;
	EACH to[i] = clamp((((other[i] & has) - (local[i] & less)) * ((by[i] ^ turn) + 1) >> 8) + (local[i] & own) + (localA[i] & ownA), 0, 255) ^ invert;
}
// Those that leave one of the two as it is
static inline bool isOther(unsigned bits) { return !(bits & 0x1e3) && ((bits >> 2 & 7) == 0 || (bits >> 2 & 7) > 4); }
static inline bool isLocal(unsigned bits) { return (bits & 0x143) == 0x41; }
static inline bool usesLocal(unsigned bits) { return bits & 0x42 || (bits >> 2 & 7) == 1; }
static Lane const none;

// Which way a texel is looked up: the ways differ in no more than this, so each has its own loop
enum Kind { BYTES, RGB565, ARGB1555, ARGB4444, PAIRS };
static inline enum Kind kindOf(const struct Texture* t) { return !t->wide ? BYTES : t->format == 10 ? RGB565 : t->format == 11 ? ARGB1555 : t->format == 12 ? ARGB4444 : PAIRS; }
// (The texels' numbers from the texture's start to what is there, and that to colours)
static inline void look(uint32_t* to, const uint32_t* at, const struct Texture* t, uint32_t base, const uint8_t* memory, enum Kind kind, int count) {
	if (kind == BYTES) {
		for (int i = 0; i < count; i++) {
			to[i] = t->colors[memory[(base + at[i]) & (SST1_TEXTURE_SIZE - 1)]];
		}
		return;
	}
	for (int i = 0; i < count; i++) {
		uint16_t v;
		memcpy(&v, memory + ((base + at[i] * 2) & (SST1_TEXTURE_SIZE - 2)), 2);
		to[i] = kind == PAIRS ? (t->colors[v & 0xff] & 0xffffff) | (uint32_t) (v >> 8) << 24 : v;
	}
	if (kind == RGB565) {
		EACH to[i] = 0xff000000 | (to[i] & 0xf800) << 8 | (to[i] & 0xe000) << 3 | (to[i] & 0x7e0) << 5 | (to[i] & 0x600) >> 1 | (to[i] & 31) << 3 | (to[i] & 31) >> 2;
	} else if (kind == ARGB1555) {
		EACH to[i] = (to[i] >> 15) * 0xff000000 | (to[i] & 0x7c00) << 9 | (to[i] & 0x7000) << 4 | (to[i] & 0x3e0) << 6 | (to[i] & 0x380) << 1 | (to[i] & 31) << 3 | (to[i] & 31) >> 2;
	} else if (kind == ARGB4444) {
		EACH to[i] = ((to[i] & 0xf000) << 12 | (to[i] & 0xf00) << 8 | (to[i] & 0xf0) << 4 | (to[i] & 15)) * 0x11;
	}
}
typedef uint32_t Words[N] __attribute__((aligned(32)));
// All from one level
static inline __attribute__((always_inline)) void filter(uint32_t* to, const struct Texture* t, const struct Level* v, unsigned n, const int32_t* s8, const int32_t* t8, bool four, const uint8_t* memory, enum Kind kind, int count) {
	int32_t const across = v->across, down = v->down, row = (int32_t) v->row, half = four ? 128 : 0;
	int32_t const mostS = t->mode & 0x40 ? across : INT32_MAX, leastS = t->mode & 0x40 ? 0 : INT32_MIN;
	int32_t const mostT = t->mode & 0x80 ? down : INT32_MAX, leastT = t->mode & 0x80 ? 0 : INT32_MIN;
	Lane sn, tn;
	Words at, a;
	EACH sn[i] = (s8[i] >> n) - half;
	EACH tn[i] = (t8[i] >> n) - half;
	EACH at[i] = (uint32_t) ((clamp(tn[i] >> 8, leastT, mostT) & down) * row + (clamp(sn[i] >> 8, leastS, mostS) & across));
	look(a, at, t, v->at, memory, kind, count);
	if (!four) {
		memcpy(to, a, sizeof(a));
		return;
	}
	Words b, c, d;
	EACH at[i] = (uint32_t) ((clamp(tn[i] >> 8, leastT, mostT) & down) * row + (clamp((sn[i] >> 8) + 1, leastS, mostS) & across));
	look(b, at, t, v->at, memory, kind, count);
	EACH at[i] = (uint32_t) ((clamp((tn[i] >> 8) + 1, leastT, mostT) & down) * row + (clamp(sn[i] >> 8, leastS, mostS) & across));
	look(c, at, t, v->at, memory, kind, count);
	EACH at[i] = (uint32_t) ((clamp((tn[i] >> 8) + 1, leastT, mostT) & down) * row + (clamp((sn[i] >> 8) + 1, leastS, mostS) & across));
	look(d, at, t, v->at, memory, kind, count);
	EACH a[i] = between(a[i], b[i], (uint32_t) sn[i] & 0xff);
	EACH c[i] = between(c[i], d[i], (uint32_t) sn[i] & 0xff);
	EACH to[i] = between(a[i], c[i], (uint32_t) tn[i] & 0xff);
}
static void sampleLevel(uint32_t* to, const struct Texture* t, unsigned n, const int32_t* s8, const int32_t* t8, bool four, const uint8_t* memory, int count) {
	struct Level const* const v = &t->levels[n];
	switch (kindOf(t)) {
	case BYTES: filter(to, t, v, n, s8, t8, four, memory, BYTES, count); break;
	case RGB565: filter(to, t, v, n, s8, t8, four, memory, RGB565, count); break;
	case ARGB1555: filter(to, t, v, n, s8, t8, four, memory, ARGB1555, count); break;
	case ARGB4444: filter(to, t, v, n, s8, t8, four, memory, ARGB4444, count); break;
	default: filter(to, t, v, n, s8, t8, four, memory, PAIRS, count); break;
	}
}

// `count` of them are wanted
static void sample(const struct Sst1* s, const struct Sst1Memory* m, const struct Texture* t, int count, const int32_t* su, const int32_t* tu, const int64_t* w, int x, unsigned y, Lane out[4]) {
	uint8_t const* const memory = m->bytes + SST1_TEXTURES;
	uint32_t const mode = t->mode, tlod = TREX(T_LOD);
	Lane s8, t8, lod;
	Words texels;
	bool const same = !((mode >> 1 ^ mode >> 2) & 1), flat = t->least == t->most, needs = !flat || !same;
	if (mode & 1) {
		float const most = 1e9f;
		float a[N] __attribute__((aligned(32))), b[N] __attribute__((aligned(32)));
		Lane near;
		if (w[0] > 0 && w[0] <= INT32_MAX && w[N - 1] > 0 && w[N - 1] <= INT32_MAX) {
			EACH near[i] = (int32_t) w[i];
		} else {
			EACH near[i] = w[i] > INT32_MAX ? INT32_MAX : w[i] < INT32_MIN ? INT32_MIN : w[i] ? (int32_t) w[i] : 1;
		}
		EACH a[i] = b[i] = (float) (1 << 20) / (float) near[i];
		EACH a[i] = (float) su[i] * a[i];
		EACH b[i] = (float) tu[i] * b[i];
		EACH a[i] = a[i] < -most ? -most : a[i] > most ? most : a[i];
		EACH b[i] = b[i] < -most ? -most : b[i] > most ? most : b[i];
		EACH s8[i] = (int32_t) a[i];
		EACH t8[i] = (int32_t) b[i];
		// (Rounded down, as the chip's are, and not to nought)
		EACH s8[i] -= (float) s8[i] > a[i];
		EACH t8[i] -= (float) t8[i] > b[i];
		if (needs) {
			for (int i = 0; i < count; i++) {
				lod[i] = t->lodBase - (logOf((uint64_t) (w[i] > 0 ? w[i] : 1)) - 30 * 256);
			}
		}
		if (mode & 8) {
			EACH s8[i] = w[i] < 0 ? 0 : s8[i];
			EACH t8[i] = w[i] < 0 ? 0 : t8[i];
		}
	} else {
		EACH s8[i] = su[i] >> 10;
		EACH t8[i] = tu[i] >> 10;
		EACH lod[i] = t->lodBase;
	}
	if (needs) {
		if (mode & 0x10) {
			for (int i = 0; i < count; i++) {
				lod[i] += (int32_t) order4[(y & 3) * 4 + ((unsigned) (x + i) & 3)] * 16;
			}
		}
		// Most groups are of one level: those that aren't take each part of it with its own
		int i = 0;
		while (i < count) {
			int const first = i;
			unsigned level = 0;
			bool four = false;
			for (; i < count; i++) {
				int32_t const own = lod[i] + t->bias, l = clamp(own, t->least, t->most);
				bool const how = own > t->least ? mode & 2 : mode & 4;
				unsigned n = (unsigned) l >> 8;
				if (tlod >> 19 & 1 && (n & 1) != (tlod >> 18 & 1)) {
					n = n < 8 ? n + 1 : 8;
				}
				if (i == first) {
					level = n;
					four = how;
				} else if (n != level || how != four) {
					break;
				}
				lod[i] = l;
			}
			Words part;
			sampleLevel(first || i < count ? part : texels, t, level, s8, t8, four, memory, i);
			if (first || i < count) {
				memcpy(texels + first, part + first, (size_t) (i - first) * 4);
			}
		}
	} else {
		unsigned n = (unsigned) t->least >> 8;
		if (tlod >> 19 & 1 && (n & 1) != (tlod >> 18 & 1)) {
			n = n < 8 ? n + 1 : 8;
		}
		EACH lod[i] = t->least;
		sampleLevel(texels, t, n, s8, t8, mode & 2, memory, count);
	}
	for (int i = count; i < N; i++) {
		texels[i] = 0;
		lod[i] = 0;
	}
	Lane local[4];
	EACH local[0][i] = texels[i] >> 16 & 0xff;
	EACH local[1][i] = texels[i] >> 8 & 0xff;
	EACH local[2][i] = texels[i] & 0xff;
	EACH local[3][i] = texels[i] >> 24 & 0xff;
	// Nothing comes in from another TREX
	for (int c = 0; c < 4; c++) {
		unsigned const bits = mode >> (c == 3 ? 21 : 12) & 0x1ff;
		if ((bits & 0x142) == 0x40) {        // (what is there as it is, whatever nothing is multiplied by)
			memcpy(out[c], local[c], sizeof(Lane));
			continue;
		}
		Lane by;
		switch (bits >> 2 & 7) {
		case 1: EACH by[i] = local[c][i]; break;
		case 3: EACH by[i] = local[3][i]; break;
		case 4: {
			uint32_t const d = TREX(T_DETAIL);
			int32_t const bias = (int32_t) (d >> 8 & 63), most = (int32_t) (d & 0xff);
			unsigned const up = d >> 14 & 7;
			EACH by[i] = clamp((((((bias ^ 32) - 32) * 256 - lod[i]) * (1 << up)) >> 8), 0, most);
			break;
		}
		case 5: EACH by[i] = tlod >> 23 & 1 ? 0 : lod[i] & 0xff; break;
		default: EACH by[i] = 0; break;
		}
		if (mode >> 30 & 1) {
			// (Between two levels, the odd and the even ones are blended the opposite ways)
			int32_t const odd = tlod >> 19 & 1 ? (int32_t) (tlod >> 18 & 1) : -1;
			EACH if (odd >= 0 ? (lod[i] >> 8 & 1) == odd : lod[i] >> 8 & 1) {
				by[i] ^= 0xff;
			}
		}
		combine(out[c], bits, none, local[c], local[3], by);
	}
	if (t->direct) {
		EACH out[0][i] = out[1][i] = 0;
		EACH out[2][i] = 0x11;       // (this TREX is of revision 1 and has two banks of 1 MB)
		EACH out[3][i] = 0;
	}
}

// --- Triangles

// The first pixel whose middle is at or past a place in sixteenths
static inline int32_t firstAt(int32_t v) { return (v + 7) >> 4; }
// An edge's first pixel at or right of it, in the middle of each row in turn
struct Edge { int64_t over, step, by; int32_t x, whole; };   // x is that pixel, and `over` how far past it the edge is, 0 to by - 1
static inline int64_t floorOf(int64_t a, int64_t b) { return a / b - (a % b < 0); }
static struct Edge edgeOf(const int32_t* from, const int32_t* to, int32_t y) {
	int64_t const dx = to[0] - from[0], dy = to[1] - from[1];
	if (dy <= 0) {
		return (struct Edge) { 0, 0, 1, firstAt(from[0]), 0 };
	}
	// x = from.x + (16y + 8 - from.y) dx/dy, and the pixel is the first with 16p + 8 >= x
	int64_t const by = dy * 16, last = -((int64_t) (from[0] - 8) * dy + ((int64_t) y * 16 + 8 - from[1]) * dx);
	int64_t const x = floorOf(last, by), whole = floorOf(-dx * 16, by);
	return (struct Edge) { last - x * by, -dx * 16 - whole * by, by, (int32_t) -x, (int32_t) -whole };
}
static inline void nextRow(struct Edge* e) {
	e->x += e->whole;
	e->over += e->step;
	if (e->over >= e->by) {
		e->over -= e->by;
		e->x--;
	}
}

static int32_t detailOf(const struct Sst1* s) {
	// How far a step goes in the texture, the longer of the two ways, in units of 2^-18 texels
	uint64_t longest = 0;
	for (int n = 0; n < 2; n++) {
		int32_t const* const d = n ? s->dy : s->dx;
		int64_t const a = d[SST1_S], b = d[SST1_T];
		uint64_t const length = (uint64_t) (a * a) + (uint64_t) (b * b);
		longest = length > longest ? length : longest;
	}
	return logOf(longest) / 2 - 18 * 256;
}

// What the TREX's registers say, kept until they change
static struct { const struct Sst1* of; struct Texture texture; } kept;
static struct Texture* textureOf(const struct Sst1* s) {
	struct Texture* const t = &kept.texture;
	if (kept.of == s) {
		return t;
	}
	uint32_t const lod = TREX(T_LOD);
	kept.of = s;
	t->mode = TREX(TEXTURE_MODE);
	t->format = t->mode >> 8 & 15;
	levelsOf(s, t);
	colorsOf(s, t);
	int32_t const most = (int32_t) (lod >> 6 & 63) << 6;
	t->least = (int32_t) (lod & 63) << 6;
	t->most = most < 8 << 8 ? most : 8 << 8;
	t->least = t->least < t->most ? t->least : t->most;
	t->bias = (int32_t) (((lod >> 12 & 63) ^ 32) - 32) * 64;
	t->direct = TREX(TREX_INIT1) >> 18 & 1;
	return t;
}

static uint64_t triangle(struct Sst1* s, const struct Sst1Memory* m, bool draws) {
	int32_t const* const a = s->vertex[0];
	int32_t const* const b = s->vertex[1];
	int32_t const* const c = s->vertex[2];
	uint32_t const mode = REG(FBZ_MODE), path = REG(COLOR_PATH);
	bool const adjust = path >> 26 & 1, textured = draws && path >> 27 & 1 && !(REG(INIT3) & 0x40);
	bool const right = s->regs[TRIANGLE / 4] >> 31;   // the longest edge, from A to C, is at the right of a triangle of negative area
	if (adjust) {
		// (In place: a triangle whose start isn't written again is moved again)
		int64_t const dx = 8 - (a[0] & 15), dy = 8 - (a[1] & 15);
		for (int n = 0; n < SST1_PARAMETERS; n++) {
			s->start[n] = (int32_t) (s->start[n] + ((dx * s->dx[n] + dy * s->dy[n]) >> 4));
		}
	}
	struct Texture* const texture = textured ? textureOf(s) : NULL;
	if (textured) {
		texture->lodBase = detailOf(s);
	}
	int32_t top = firstAt(a[1]), end = firstAt(c[1]), left = 0, over = 1024, low = 0, high = 1024;
	if (mode & 1) {
		left = (int32_t) (REG(CLIP_X) >> 16 & 1023);
		over = (int32_t) (REG(CLIP_X) & 1023);
		low = (int32_t) (REG(CLIP_Y) >> 16 & 1023);
		high = (int32_t) (REG(CLIP_Y) & 1023);
	}
	int32_t const x0 = a[0] >> 4, y0 = a[1] >> 4;
	uint32_t const row = rowOf(s), into = bufferAt(s, (mode >> 14 & 1) ^ s->front), depths = bufferAt(s, 2);
	uint32_t const color0 = REG(COLOR0), color1 = REG(COLOR1);
	uint64_t pixels = 0, rows = 0;
	unsigned const bits = path >> 8 & 0x1ff, bitsA = path >> 17 & 0x1ff;
	bool const hasLocal = usesLocal(bits), iterates = !(path & 3) || (hasLocal && (path & 0x90) != 0x10);
	top = top > -1024 ? top : -1024;
	end = end < 2048 ? end : 2048;
	struct Edge longest = edgeOf(a, c, top), other = edgeOf(a, b, top);
	bool below = false;
	for (int32_t y = top; y < end; y++, nextRow(&longest), nextRow(&other)) {
		if (!below && y * 16 + 8 >= b[1]) {
			below = true;
			other = edgeOf(b, c, y);
		}
		int32_t const line = mode & 1 << 17 ? (int32_t) (REG(INIT3) >> 22) - y : y;
		int32_t from = right ? other.x : longest.x, to = right ? longest.x : other.x;
		if (from >= to) {            // (a triangle that lies about its area would never end)
			continue;
		}
		rows++;
		pixels += (uint64_t) (to - from);
		if (!draws || line < low || line >= high) {
			continue;
		}
		from = from > left ? from : left;
		to = to < over ? to : over;
		if (from >= to) {
			continue;
		}
		s->counted[PIXELS_IN] += (uint32_t) (to - from);
		struct Target const target = { into + (uint32_t) line * row, depths + (uint32_t) line * row, (unsigned) line };
		for (int32_t x = from; x < to; x += N) {
			struct Pixels p;
			Lane texels[4];
			int64_t const across = x - x0, down = y - y0;
			int64_t w[N];
#define FROM(n) (s->start[n] + across * s->dx[n] + down * s->dy[n])
			EACH p.alive[i] = -(i < to - x);
			{
				Lane* const into[4] = { &p.r, &p.g, &p.b, &p.iteratedA };
				static uint8_t const which[4] = { SST1_R, SST1_G, SST1_B, SST1_A };
				for (int n = iterates ? 0 : 3; n < 4; n++) {
					uint32_t const v = (uint32_t) FROM(which[n]) << 8, d = (uint32_t) s->dx[which[n]] << 8;
					EACH (*into[n])[i] = clamp((int32_t) (v + (uint32_t) i * d) >> 20, 0, 255);
				}
				uint32_t const v = (uint32_t) FROM(SST1_Z), d = (uint32_t) s->dx[SST1_Z];
				EACH p.z[i] = clamp((int32_t) (v + (uint32_t) i * d) >> 12, 0, 0xffff);
			}
			if (mode & 8 || (REG(FOG_MODE) & 0x39) == 1) {
				int64_t const v = FROM(SST1_W), d = s->dx[SST1_W];
				int64_t const last = v + (N - 1) * d;
				if (v >= 0 && last >= 0 && v < 1 << 30 && last < 1 << 30) {
					Words of;
					EACH of[i] = ((uint32_t) v + (uint32_t) i * (uint32_t) d) * 4 >> 16;
					EACH {
						int32_t const e = __builtin_clz(of[i] | 1) - 16;
						int32_t const f = (e << 12 | (int32_t) (~(of[i] << e >> 3) & 0xfff)) + 1;
						p.w[i] = of[i] ? f < 0xffff ? f : 0xffff : 0xffff;
					}
				} else EACH {
					int64_t const of = (v + i * d) * 4;   // 16.32
					if (of >> 32) {
						p.w[i] = 0;
					} else if (!(of >> 16)) {
						p.w[i] = 0xffff;
					} else {
						uint32_t const top16 = (uint32_t) of >> 16;
						int const e = __builtin_clz(top16) - 16;
						p.w[i] = clamp((int32_t) ((uint32_t) e << 12 | (~(top16 << e >> 3) & 0xfff)) + 1, 0, 0xffff);
					}
				}
			} else {
				EACH p.w[i] = 0;
			}
			if (textured) {
				Lane su, tu;
				uint32_t const vs = (uint32_t) FROM(SST1_S), vt = (uint32_t) FROM(SST1_T), ds = (uint32_t) s->dx[SST1_S], dt = (uint32_t) s->dx[SST1_T];
				int64_t const v = FROM(SST1_TW), d = s->dx[SST1_TW];
				EACH su[i] = (int32_t) (vs + (uint32_t) i * ds);
				EACH tu[i] = (int32_t) (vt + (uint32_t) i * dt);
				EACH w[i] = v + i * d;
				sample(s, m, texture, to - x < N ? to - x : N, su, tu, w, x, (unsigned) line, texels);
			} else {
				memset(texels, 0, sizeof(texels));
			}
#undef FROM
			// The combine units
			Lane otherA, localA, by, ownColor;
			switch (path >> 2 & 3) {
			case 0: EACH otherA[i] = p.iteratedA[i]; break;
			case 1: EACH otherA[i] = texels[3][i]; break;
			case 2: EACH otherA[i] = (int32_t) (color1 >> 24); break;
			default: EACH otherA[i] = 0; break;
			}
			switch (path >> 5 & 3) {
			case 0: EACH localA[i] = p.iteratedA[i]; break;
			case 1: EACH localA[i] = (int32_t) (color0 >> 24); break;
			case 2: EACH localA[i] = p.z[i] >> 8; break;
			default: EACH localA[i] = 0; break;
			}
			if (path >> 7 & 1) {
				EACH ownColor[i] = -(texels[3][i] >> 7);
			} else {
				EACH ownColor[i] = -(int32_t) (path >> 4 & 1);
			}
			Lane* const iterated[3] = { &p.r, &p.g, &p.b };
			Lane* const keys[3] = { &p.keyR, &p.keyG, &p.keyB };
			for (int n = 0; n < 3; n++) {
				int32_t const zero = (int32_t) (color0 >> (16 - 8 * n) & 0xff), one = (int32_t) (color1 >> (16 - 8 * n) & 0xff);
				int32_t* const other = *keys[n];
				int32_t* const v = *iterated[n];
				Lane local;
				switch (path & 3) {
				case 0: EACH other[i] = v[i]; break;
				case 1: EACH other[i] = texels[n][i]; break;
				case 2: EACH other[i] = one; break;
				default: EACH other[i] = 0; break;
				}
				if (isOther(bits)) {
					memcpy(v, other, sizeof(Lane));
					continue;
				}
				if (!hasLocal) {
					memset(local, 0, sizeof(local));
				} else if (!iterates) {
					EACH local[i] = zero;
				} else {
					EACH local[i] = (v[i] & ~ownColor[i]) | (zero & ownColor[i]);
				}
				if (isLocal(bits)) {
					memcpy(v, local, sizeof(Lane));
					continue;
				}
				switch (path >> 10 & 7) {
				case 1: EACH by[i] = local[i]; break;
				case 2: EACH by[i] = otherA[i]; break;
				case 3: EACH by[i] = localA[i]; break;
				case 4: EACH by[i] = texels[3][i]; break;
				default: EACH by[i] = 0; break;
				}
				combine(v, bits, other, local, localA, by);
			}
			if (isOther(bitsA)) {
				memcpy(p.a, otherA, sizeof(Lane));
			} else if (isLocal(bitsA)) {
				memcpy(p.a, localA, sizeof(Lane));
			} else {
				switch (path >> 19 & 7) {
				case 1: case 3: EACH by[i] = localA[i]; break;
				case 2: EACH by[i] = otherA[i]; break;
				case 4: EACH by[i] = texels[3][i]; break;
				default: EACH by[i] = 0; break;
				}
				combine(p.a, bitsA, otherA, localA, localA, by);
			}
			memcpy(p.keyA, otherA, sizeof(Lane));
			finish(s, m, &p, &target, x);
		}
	}
	uint64_t const setup = adjust ? 16 : 7;
	return setup > pixels + rows ? setup : pixels + rows;
}

// --- The other commands

static uint64_t fastfill(struct Sst1* s, const struct Sst1Memory* m, bool draws) {
	uint32_t const mode = REG(FBZ_MODE), color = REG(COLOR1), row = rowOf(s), to = bufferAt(s, (mode >> 14 & 1) ^ s->front), depths = bufferAt(s, 2);
	uint32_t const left = REG(CLIP_X) >> 16 & 1023, right = REG(CLIP_X) & 1023, low = REG(CLIP_Y) >> 16 & 1023, high = REG(CLIP_Y) & 1023;
	if (left >= right || low >= high) {
		return 1;
	}
	for (uint32_t y = low; draws && y < high; y++) {
		uint32_t const line = mode & 1 << 17 ? flipped(s, y) : y;
		if (mode & 1 << 9) {
			uint16_t four[4];
			for (unsigned x = 0; x < 4; x++) {
				unsigned const by = ditherAt(mode, x, line), r = color >> 16 & 0xff, g = color >> 8 & 0xff, b = color & 0xff;
				four[x] = (uint16_t) (mode & 1 << 8 ? (unsigned) five[by][r] << 11 | (unsigned) six[by][g] << 5 | five[by][b] : (r & 0xf8) << 8 | (g & 0xfc) << 3 | b >> 3);
			}
			for (uint32_t x = left; x < right; x++) {
				store(m, to + line * row + x * 2, four[x & 3]);
			}
		}
		if (mode & 1 << 10) {
			for (uint32_t x = left; x < right; x++) {
				store(m, depths + line * row + x * 2, REG(ZA_COLOR));
			}
		}
	}
	s->counted[PIXELS_OUT] += (right - left) * (high - low);
	return (uint64_t) (right - left) * (high - low) / 2 + 1;
}

// A pixel written to the frame buffer
static uint32_t channels(uint32_t v, unsigned bits, unsigned lanes, bool hasAlpha) {
	// To ARGB of eight bits each
	uint32_t a = 0xff, r, g, b;
	if (bits == 16) {
		r = v >> 11 & 31;
		g = v >> 5 & 63;
		b = v & 31;
		r = r << 3 | r >> 2;
		g = g << 2 | g >> 4;
		b = b << 3 | b >> 2;
	} else if (bits == 15) {
		if (lanes & 2) {
			a = v & 1;
			v >>= 1;
		} else {
			a = v >> 15 & 1;
		}
		a *= 0xff;
		r = v >> 10 & 31;
		g = v >> 5 & 31;
		b = v & 31;
		r = r << 3 | r >> 2;
		g = g << 3 | g >> 2;
		b = b << 3 | b >> 2;
	} else {
		if (lanes & 2) {
			a = v & 0xff;
			v >>= 8;
		} else {
			a = v >> 24;
		}
		r = v >> 16 & 0xff;
		g = v >> 8 & 0xff;
		b = v & 0xff;
	}
	if (lanes & 1) {
		uint32_t const swap = r;
		r = b;
		b = swap;
	}
	return (hasAlpha ? a : 0xff) << 24 | r << 16 | g << 8 | b;
}
static uint64_t frameWrite(struct Sst1* s, const struct Sst1Memory* m, uint32_t at, unsigned halves, uint32_t data) {
	uint32_t const lfb = REG(LFB_MODE), mode = REG(FBZ_MODE), za = REG(ZA_COLOR);
	unsigned const format = lfb & 15, lanes = lfb >> 9 & 3;
	if (lfb & 1 << 12) {
		data = __builtin_bswap32(data);
	}
	if (lfb & 1 << 11 && format != 4 && format != 5) {
		data = data << 16 | data >> 16;
	}
	bool const two = format < 4 || format == 15;
	uint32_t const y = two ? at >> 11 & 1023 : at >> 12 & 1023;
	uint32_t x = two ? (at & ~3u) >> 1 & 1023 : at >> 2 & 1023;
	uint32_t const buffer = bufferAt(s, (lfb >> 4 & 1) ^ s->front), row = rowOf(s), depths = bufferAt(s, 2);
	bool const pipeline = lfb & 1 << 8;
	uint32_t const line = (pipeline ? mode >> 17 & 1 : lfb >> 13 & 1) ? flipped(s, y) : y;
	for (unsigned n = 0; n < (two ? 2u : 1u); n++, x++) {
		if (two && !(halves >> n & 1)) {
			continue;
		}
		uint32_t const own = two ? data >> 16 * n & 0xffff : data;
		uint32_t color = REG(COLOR1) | 0xff000000, depth = za & 0xffff;
		bool hasColor = true, hasDepth = false, hasAlpha = false;
		switch (format) {
		case 0: color = channels(own, 16, lanes, false); break;
		case 1: color = channels(own, 15, lanes, false); break;
		case 2: color = channels(own, 15, lanes, hasAlpha = true); break;
		case 4: color = channels(own, 32, lanes, false); break;
		case 5: color = channels(own, 32, lanes, hasAlpha = true); break;
		case 12: color = channels(own & 0xffff, 16, lanes, false); depth = own >> 16; hasDepth = true; break;
		case 13: color = channels(own & 0xffff, 15, lanes, false); depth = own >> 16; hasDepth = true; break;
		case 14: color = channels(own & 0xffff, 15, lanes, hasAlpha = true); depth = own >> 16; hasDepth = true; break;
		case 15: depth = own; hasColor = false; hasDepth = true; break;
		default: return 1;
		}
		if (!hasAlpha) {
			color = (color & 0xffffff) | (za & 0xff000000);
		}
		if (pipeline) {
			if (mode & 1 && (x < (REG(CLIP_X) >> 16 & 1023) || x >= (REG(CLIP_X) & 1023) || line < (REG(CLIP_Y) >> 16 & 1023) || line >= (REG(CLIP_Y) & 1023))) {
				continue;
			}
			struct Pixels p;
			memset(&p, 0, sizeof(p));
			p.alive[0] = -1;
			p.r[0] = p.keyR[0] = color >> 16 & 0xff;
			p.g[0] = p.keyG[0] = color >> 8 & 0xff;
			p.b[0] = p.keyB[0] = color & 0xff;
			p.a[0] = p.keyA[0] = p.iteratedA[0] = (int32_t) (color >> 24);
			p.z[0] = (int32_t) depth;
			// (1/W is these 16 bits as its fraction's first)
			uint32_t const w = lfb & 1 << 14 ? za & 0xffff : depth;
			if (w) {
				int const e = __builtin_clz(w) - 16;
				p.w[0] = clamp((int32_t) ((uint32_t) e << 12 | (~(w << e >> 3) & 0xfff)) + 1, 0, 0xffff);
			} else {
				p.w[0] = 0xffff;
			}
			struct Target const target = { buffer + line * row, depths + line * row, line };
			finish(s, m, &p, &target, (int) x);
			continue;
		}
		if (hasColor) {
			unsigned const by = ditherAt(mode, x, line), r = color >> 16 & 0xff, g = color >> 8 & 0xff, b = color & 0xff;
			store(m, buffer + line * row + x * 2, (mode & 1 << 8 ? (uint32_t) five[by][r] << 11 | (uint32_t) six[by][g] << 5 | five[by][b] : (r & 0xf8) << 8 | (g & 0xfc) << 3 | b >> 3));
		}
		if (mode & 1 << 18 ? hasAlpha : hasDepth) {
			store(m, depths + line * row + x * 2, mode & 1 << 18 ? color >> 24 : depth);
		}
	}
	return two && halves == 3 ? 2 : 1;
}
static uint32_t frameRead(const struct Sst1* s, const struct Sst1Memory* m, uint32_t at) {
	uint32_t const lfb = REG(LFB_MODE), y = at >> 11 & 1023, x = (at & ~3u) >> 1 & 1023, line = lfb >> 13 & 1 ? flipped(s, y) : y;
	unsigned const which = lfb >> 6 & 3;
	uint32_t const from = bufferAt(s, which == 2 ? 2 : (which & 1) ^ s->front) + line * rowOf(s) + x * 2;
	uint32_t data = 0;
	for (unsigned n = 0; n < 2; n++) {
		uint32_t v = load(m, from + n * 2);
		if (which < 2 && lfb >> 9 & 1) {
			v = (v & 0x7e0) | v >> 11 | (v & 31) << 11;
		}
		data |= v << 16 * n;
	}
	if (lfb & 1 << 15) {
		data = data << 16 | data >> 16;
	}
	return lfb & 1 << 16 ? __builtin_bswap32(data) : data;
}

static uint64_t textureWrite(struct Sst1* s, const struct Sst1Memory* m, uint32_t at, uint32_t data) {
	if (at >> 21 & 3) {              // (another TREX's)
		return 1;
	}
	uint32_t const lod = TREX(T_LOD), mode = TREX(TEXTURE_MODE);
	if (lod >> 25 & 1) {
		data = __builtin_bswap32(data);
	}
	if (lod >> 26 & 1) {
		data = data << 16 | data >> 16;
	}
	uint8_t* const memory = m->bytes + SST1_TEXTURES;
	uint32_t to;
	unsigned bytes = 4;
	if (lod >> 27 & 1) {
		to = (at & 0x1ffffc) + (TREX(TEX_BASE) << 3);
	} else {
		unsigned const n = at >> 17 & 15;
		if (n > 8) {
			return 1;
		}
		struct Texture t;
		levelsOf(s, &t);
		struct Level const* const v = &t.levels[n];
		uint32_t const down = (at >> 9 & 0xff) & (uint32_t) v->down;
		uint32_t across = t.wide ? at >> 1 & 0xfe : mode >> 31 ? at & 0xfc : at >> 1 & 0xfc;
		across &= (uint32_t) v->across;
		unsigned const texels = (unsigned) v->across + 1;
		bytes = texels << t.wide < 4 ? texels << t.wide : 4;
		to = v->at + ((down * v->row + across) << t.wide);
	}
	for (unsigned n = 0; n < bytes; n++) {
		uint32_t const place = (to + n) & (SST1_TEXTURE_SIZE - 1);
		memory[place] = (uint8_t) (data >> 8 * n);
		touch(m, SST1_TEXTURES + place);
	}
	return 1;
}

// --- Registers

static int32_t fixed(uint32_t bits, int scale) {
	// A float to a whole number of 2^-scale, cut off and kept to 32 bits
	int const e = (int) (bits >> 23 & 0xff) - 127 + scale - 23;
	int64_t const mantissa = (int64_t) ((bits & 0x7fffff) | 0x800000);
	if (!(bits >> 23 & 0xff) || e <= -24) {
		return 0;
	}
	int64_t const v = e >= 8 ? INT32_MAX : e >= 0 ? mantissa << e : mantissa >> -e;
	int64_t const all = bits >> 31 ? -v : v;
	return (int32_t) (all > INT32_MAX ? INT32_MAX : all < INT32_MIN ? INT32_MIN : all);
}
static int32_t signed24(uint32_t v) { return (int32_t) (v << 8) >> 8; }

static uint64_t registerWrite(struct Sst1* s, const struct Sst1Memory* m, uint32_t at, uint32_t data, bool draws) {
	unsigned const reg = at & 0x3fc, chip = at >> 10 & 15;
	bool const fbi = !chip || chip & 1, trex = !chip || chip & 2;
	if (reg >= VERTICES && reg < F_TRIANGLE && reg != TRIANGLE && reg != TRIANGLE + 4) {
		static int8_t const points[SST1_W + 1] = { 12, 12, 12, 12, 12, 18, 18, 30 };
		bool const real = reg >= FLOATS;
		unsigned const n = (reg - (real ? FLOATS : VERTICES)) / 4;
		if (n < 6) {
			s->vertex[n / 2][n & 1] = (int16_t) (real ? fixed(data, 4) : (int32_t) data);
			return 1;
		}
		bool const other = REG(INIT3) & 1 && at >> 21 & 1;
		unsigned const which = other ? (n - 6) / 3 : (n - 6) & 7, group = other ? (n - 6) % 3 : (n - 6) >> 3;
		int32_t* const set = group == 0 ? s->start : group == 1 ? s->dx : s->dy;
		bool const small = which < SST1_Z || which == SST1_A;
		int32_t const v = real ? fixed(data, points[which]) : (int32_t) data;
		if (which == SST1_W) {
			if (fbi) {
				set[SST1_W] = v;
			}
			if (trex) {
				set[SST1_TW] = v;
			}
		} else if (which >= SST1_S ? trex : fbi) {
			set[which] = small ? signed24((uint32_t) v) : v;
		}
		return 1;
	}
	if (reg >= TEXTURE_MODE) {
		if (!trex || reg > NCC + 23 * 4) {
			return 1;
		}
		if (reg >= NCC + 16 && reg < NCC + 48 && data >> 31) {
			s->palette[(data >> 23 & 0xfe) | ((reg - NCC) >> 2 & 1)] = data & 0xffffff;
			if (draws) {
				kept.of = NULL;
			}
			return 1;
		}
		if (s->texture[(reg - TEXTURE_MODE) / 4] != data) {
			s->texture[(reg - TEXTURE_MODE) / 4] = data;
			if (draws) {
				kept.of = NULL;
			}
		}
		return 1;
	}
	if (!fbi && reg != TRIANGLE && reg != F_TRIANGLE && reg != COLOR_PATH) {
		return 1;
	}
	if ((reg >= COUNTERS && reg < FOG_TABLE) || reg == STATUS) {
		return 1;
	}
	s->regs[reg / 4] = data;
	switch (reg) {
	case F_TRIANGLE: REG(TRIANGLE) = data; return triangle(s, m, draws);
	case TRIANGLE: return triangle(s, m, draws);
	case NOP:
		if (data & 1) {
			memset(s->counted, 0, sizeof(s->counted));
		}
		return 1;
	case FASTFILL: return fastfill(s, m, draws);
	case SWAP: s->waiting = 1; return 0;
	default: return 1;
	}
}

// --- The video

unsigned sst1Width(const struct Sst1* s) {
	unsigned const w = (REG(DIMENSIONS) & 1023) + 1;
	return w < 64 ? 640 : w > SST1_WIDTH ? SST1_WIDTH : w & ~1u;
}
unsigned sst1Height(const struct Sst1* s) {
	unsigned const h = REG(DIMENSIONS) >> 16 & 1023;
	return h < 64 ? 480 : h > SST1_HEIGHT ? SST1_HEIGHT : h;
}
static void timing(struct Sst1* s) {
	uint64_t const across = (REG(H_SYNC) & 0xff) + (REG(H_SYNC) >> 16 & 0x3ff) + 2, down = (REG(V_SYNC) & 0xfff) + (REG(V_SYNC) >> 16 & 0xfff);
	// The DAC's first clock: 14.31818 MHz by M + 2 over N + 2 and a power of two
	uint64_t const m = (s->pll[0][0] & 0x7f) + 2, n = (uint64_t) ((s->pll[0][1] & 31) + 2) << (s->pll[0][1] >> 5 & 3);
	// (It gives two of them for each dot, if they are divided here)
	uint64_t const dots = across * down * ((REG(INIT1) >> 20 & 3) == 1 ? 2 : 1), period = dots * n * 220 / (63 * m);
	bool const right = period > SST1_CLOCK / 150 && period < SST1_CLOCK / 40;
	s->period = right ? (uint32_t) period : SST1_CLOCK / 60;
	s->active = right && down ? (uint32_t) (period * (REG(V_SYNC) & 0xfff) / down) : s->period / 260;
}
static void show(const struct Sst1* s, const struct Sst1Memory* m) {
	if (!m->picture || !sst1Shows(s)) {
		return;
	}
	unsigned const width = sst1Width(s), height = sst1Height(s);
	if (REG(INIT1) & (1 << 12 | 1 << 8)) {
		for (unsigned y = 0; y < height; y++) {
			memset(m->picture + (size_t) y * SST1_WIDTH, 0, width * sizeof(uint32_t));
		}
		return;
	}
	uint32_t red[32], green[64], blue[32];
	for (unsigned n = 0; n < 64; n++) {
		unsigned const g = n << 2 | n >> 4, r = (n & 31) << 3 | (n & 31) >> 2;
#define THROUGH(v, by) ((((s->clut[(v) >> 3] >> (by) & 0xff) * (8 - ((v) & 7)) + (s->clut[((v) >> 3) + 1] >> (by) & 0xff) * ((v) & 7)) >> 3) << (by))
		green[n] = THROUGH(g, 8);
		red[n & 31] = THROUGH(r, 16);
		blue[n & 31] = THROUGH(r, 0);
#undef THROUGH
	}
	uint32_t const from = bufferAt(s, s->front), row = rowOf(s);
	for (unsigned y = 0; y < height; y++) {
		uint32_t* const to = m->picture + (size_t) y * SST1_WIDTH;
		for (unsigned x = 0; x < width; x++) {
			uint16_t const v = load(m, from + y * row + x * 2);
			to[x] = red[v >> 11] | green[v >> 5 & 63] | blue[v & 31];
		}
	}
}

// --- The engine and its FIFO

struct Entry { uint32_t at, data; };     // (the address's top bits say how much of it was written)
static uint64_t perform(struct Sst1* s, const struct Sst1Memory* m, struct Entry e, bool draws) {
	uint32_t const at = e.at & 0xffffff, halves = e.at >> 24 & 3;
	switch (at >> 22) {
	case 0: return registerWrite(s, m, at, e.data, draws);
	case 1: return draws ? frameWrite(s, m, at & 0x3fffff, halves, e.data) : (uint64_t) (1 + (halves == 3 && (REG(LFB_MODE) & 15) % 15 < 3));
	default: return draws ? textureWrite(s, m, at & 0x7fffff, e.data) : 1;
	}
}

// --- The drawing on a thread of its own. Everything that is done goes there too in its order, to a second card that does no more than draw:
// this one has only its registers and the time it takes. They are the same again when the thread has done all it was given

enum { ROOM = 1 << 16, FRONT = 1 << 28, SHOW = 2 << 28, IMMEDIATE = 3 << 28, KINDS = 3 << 28 };
static struct {
	struct Sst1 card;
	struct Sst1Memory memory;
	const struct Sst1* of;           // the one it draws for, or NULL
	struct Entry entries[ROOM];
	atomic_uint given, done;
	unsigned next, shows;            // written but not given yet; and where the last picture is
	pthread_t thread;
	pthread_mutex_t mutex;
	pthread_cond_t wake;
	atomic_bool asleep, stops;
	bool runs;
} far = { .mutex = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER };

static inline void relax(void) {
#if defined(__x86_64__) || defined(__i386__)
	__builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
	__asm__ volatile("yield");
#endif
}
static void drawOne(struct Entry e) {
	struct Sst1* const s = &far.card;
	switch (e.at & KINDS) {
	case FRONT: s->front = (uint8_t) e.data; break;
	case SHOW: show(s, &far.memory); break;
	case IMMEDIATE:
		if ((e.at & 0x3fc) == CLUT) {
			s->clut[e.data >> 24 & 63] = e.data & 0xffffff;
		} else {
			s->regs[(e.at & 0x3fc) / 4] = e.data;
		}
		break;
	default: perform(s, &far.memory, e, true); break;
	}
}
static void* drawer(void* unused) {
	(void) unused;
	unsigned at = atomic_load(&far.done), idle = 0;
	while (!atomic_load(&far.stops)) {
		unsigned const to = atomic_load_explicit(&far.given, memory_order_acquire);
		if (at == to) {
			if (++idle < 3000) {
				relax();
			} else if (idle < 3100) {
				sched_yield();
			} else {
				pthread_mutex_lock(&far.mutex);
				atomic_store(&far.asleep, true);
				while (atomic_load(&far.given) == at && !atomic_load(&far.stops)) {
					pthread_cond_wait(&far.wake, &far.mutex);
				}
				atomic_store(&far.asleep, false);
				pthread_mutex_unlock(&far.mutex);
				idle = 0;
			}
			continue;
		}
		idle = 0;
		// (Told often enough that one who waits for it needn't long)
		for (unsigned n = 0; n < 64 && at != to; n++) {
			drawOne(far.entries[at++ & (ROOM - 1)]);
		}
		atomic_store_explicit(&far.done, at, memory_order_release);
	}
	return NULL;
}
static void give(void) {
	atomic_store(&far.given, far.next);
	if (atomic_load(&far.asleep)) {
		pthread_mutex_lock(&far.mutex);
		pthread_cond_signal(&far.wake);
		pthread_mutex_unlock(&far.mutex);
	}
}
static void waitFor(unsigned place) {
	if (atomic_load(&far.given) != far.next) {
		give();
	}
	for (unsigned n = 0; (int) (atomic_load_explicit(&far.done, memory_order_acquire) - place) < 0; n++) {
		if (n < 3000) {
			relax();
		} else {
			sched_yield();
		}
	}
}
static void pass(uint32_t at, uint32_t data) {
	if (far.next - atomic_load_explicit(&far.done, memory_order_acquire) >= ROOM) {
		waitFor(far.next - ROOM / 2);
	}
	far.entries[far.next++ & (ROOM - 1)] = (struct Entry) { at, data };
	if (far.next - atomic_load_explicit(&far.given, memory_order_relaxed) >= 128) {
		give();
	}
}
static inline bool isFar(const struct Sst1* s) { return far.of == s; }
void sst1Settle(struct Sst1* s) {
	if (isFar(s)) {
		waitFor(far.next);
		memcpy(s->counted, far.card.counted, sizeof(s->counted));
		REG(STIPPLE) = far.card.regs[STIPPLE / 4];
	}
}
void sst1Shown(struct Sst1* s) {
	if (isFar(s)) {
		waitFor(far.shows);
	}
}
// From a state that is whole, to a thread that has nothing to do
static void bind(const struct Sst1* s, const struct Sst1Memory* m) {
	kept.of = NULL;
	if (far.of) {
		waitFor(far.next);
	}
	far.of = far.runs ? s : NULL;
	far.card = *s;
	far.memory = *m;
	far.shows = far.next;
}
void sst1Thread(bool wanted) {
	if (wanted == far.runs) {
		return;
	}
	if (!wanted) {
		waitFor(far.next);
		pthread_mutex_lock(&far.mutex);
		atomic_store(&far.stops, true);
		pthread_cond_signal(&far.wake);
		pthread_mutex_unlock(&far.mutex);
		pthread_join(far.thread, NULL);
		far.runs = false;
		far.of = NULL;
		return;
	}
	atomic_store(&far.stops, false);
	atomic_store(&far.asleep, false);
	far.of = NULL;
	far.runs = !pthread_create(&far.thread, NULL, drawer, NULL);
}

static uint64_t execute(struct Sst1* s, const struct Sst1Memory* m, struct Entry e) {
	bool const elsewhere = isFar(s);
	uint64_t const takes = perform(s, m, e, !elsewhere);
	if (elsewhere) {
		pass(e.at, e.data);
	}
	return takes;
}
static void swap(struct Sst1* s, uint64_t when) {
	s->front = !s->front;
	if (isFar(s)) {
		pass(FRONT, s->front);
	}
	s->waiting = 0;
	s->retraces = 0;
	s->pending = (uint8_t) (s->pending - (s->pending != 0));
	s->free = when + 1;
}
// Up to `now`; or, `all`, until there is nothing left to do
static void run(struct Sst1* s, const struct Sst1Memory* m, uint64_t now, bool all) {
	for (;;) {
		uint64_t next = UINT64_MAX;
		if (s->waiting) {
			uint32_t const how = REG(SWAP);
			if (!(how & 1)) {
				next = s->free;
			} else if (s->retraces > (how >> 1 & 0xff) && s->free < s->synced + s->active) {
				next = s->free > s->synced ? s->free : s->synced;
			}
		} else if (s->count) {
			next = s->free;
		}
		if (s->retrace <= next && (s->retrace <= now || (all && (s->waiting || s->count)))) {
			s->shown++;
			if (!isFar(s)) {
				show(s, m);
			} else if (m->picture && sst1Shows(s)) {
				pass(SHOW, 0);
				far.shows = far.next;
			}
			s->synced = s->retrace;
			s->retrace += s->period;
			s->retraces = (uint8_t) (s->retraces + (s->retraces != 0xff));
			continue;
		}
		if (next == UINT64_MAX || (next > now && !all)) {
			break;
		}
		if (s->waiting) {
			swap(s, next);
			continue;
		}
		struct Entry e;
		memcpy(&e, m->bytes + SST1_FIFO + s->first * 8, 8);
		s->first = (s->first + 1) & (SST1_ENTRIES - 1);
		s->count--;
		s->free = next + execute(s, m, e);
	}
	uint64_t const at = all && s->free > now ? s->free : now;
	s->now = at > s->now ? at : s->now;
}
void sst1Run(struct Sst1* s, const struct Sst1Memory* m, uint64_t now) { run(s, m, now, false); }

static uint32_t room(const struct Sst1* s) {
	// The memory's part of the FIFO has the rows the program gives it
	uint32_t const from = REG(INIT4) >> 8 & 0x3ff, to = REG(INIT4) >> 18 & 0x3ff;
	uint32_t const more = REG(INIT0) >> 13 & 1 && to > from ? (to - from) * 512 : 0;
	return 64 + (more < SST1_ENTRIES - 128 ? more : SST1_ENTRIES - 128);
}
static void push(struct Sst1* s, const struct Sst1Memory* m, uint32_t at, uint32_t data, uint64_t* now) {
	struct Entry const e = { at, data };
	run(s, m, *now, false);
	uint32_t const most = room(s);
	while (s->count >= most) {
		// Until there is a place: the next thing the engine does, or the picture's end if it waits for that
		uint64_t const next = s->waiting && REG(SWAP) & 1 ? s->retrace : s->free;
		*now = next > *now ? next : *now + 1;
		run(s, m, *now, false);
	}
	if (at >> 22 == 0 && (at & 0x3fc) == SWAP) {
		s->pending = (uint8_t) (s->pending + (s->pending < 7));
	}
	if (!s->count && !s->waiting && s->free <= *now) {
		s->free = *now + execute(s, m, e);
		return;
	}
	uint32_t const to = SST1_FIFO + ((s->first + s->count) & (SST1_ENTRIES - 1)) * 8;
	memcpy(m->bytes + to, &e, 8);
	touch(m, to);
	s->count++;
}

static void dacWrite(struct Sst1* s, uint32_t data) {
	unsigned const reg = data >> 8 & 7;
	uint8_t const v = (uint8_t) data;
	uint8_t* const at = &s->dac[data & 1 << 11 ? 7 : 4];
	if (data & 1 << 11) {
		if (reg == 5) {
			s->dacRead = s->pll[*at & 15][s->half];
			*at = (uint8_t) (*at + s->half);
			s->half = !s->half;
		} else {
			s->dacRead = s->dac[reg];
		}
		return;
	}
	if (reg == 5) {
		s->pll[*at & 15][s->half] = v;
		*at = (uint8_t) (*at + s->half);
		s->half = !s->half;
		timing(s);
		return;
	}
	s->dac[reg] = v;
	if (reg == 4 || reg == 7) {
		s->half = 0;
	}
}

void sst1Write(struct Sst1* s, const struct Sst1Memory* m, uint32_t at, unsigned bytes, uint32_t data, uint64_t* now) {
	at &= 0xffffff;
	unsigned const reg = at & 0x3fc;
	if (at >> 22) {
		if (s->init & 2) {
			unsigned const halves = bytes == 4 ? 3 : at & 2 ? 2 : 1;
			if (bytes < 4) {
				data = (data & 0xffff) << (at & 2) * 8;
			}
			push(s, m, (at & 0xfffffc) | halves << 24, data, now);
		}
		return;
	}
	if (bytes != 4 || at & 3) {
		return;
	}
	if (REG(INIT0) & 8 && at >> 21 & 1) {
		data = __builtin_bswap32(data);
	}
	if (reg < INIT4 || reg >= TEXTURE_MODE) {
		if (s->init & 2) {
			push(s, m, at, data, now);
		}
		return;
	}
	run(s, m, *now, false);
	switch (reg) {
	case INIT0: case INIT1: case INIT2: case INIT3: case INIT4:
		if (!(s->init & 1)) {
			return;
		}
		if (reg == INIT1) {
			data = (data & ~5u);
		} else if (reg == INIT3) {
			data &= ~0x1f00u;
		}
		s->regs[reg / 4] = data;
		if (isFar(s)) {
			pass(IMMEDIATE | reg, data);
		}
		if (reg == INIT1) {
			timing(s);
		}
		if (reg == INIT0 && data & 6) {
			s->count = s->pending = s->waiting = 0;
			s->free = *now;
		}
		return;
	case CLUT:
		if (!(REG(INIT1) & 1 << 8) && (data >> 24 & 63) <= 32) {
			s->clut[data >> 24 & 63] = data & 0xffffff;
			if (isFar(s)) {
				pass(IMMEDIATE | CLUT, data);
			}
		}
		return;
	case DAC: dacWrite(s, data); return;
	case H_SYNC: case V_SYNC: case BACK_PORCH: case DIMENSIONS:
		s->regs[reg / 4] = data;
		if (isFar(s)) {
			pass(IMMEDIATE | reg, data);
		}
		timing(s);
		return;
	default: return;
	}
}

static uint32_t statusOf(const struct Sst1* s, uint64_t now) {
	bool const busy = s->count || s->waiting || s->free > now;
	uint32_t const memory = room(s) - 64, few = memory ? 0 : s->count;
	uint32_t const left = memory ? 0xffff - (s->count < 0xffff ? s->count : 0xffff) : 0xffff;
	return (63 - (few < 63 ? few : 63)) | (now < s->synced + s->active ? 0u : 1u << 6) | (busy ? 7u << 7 : 0) | (uint32_t) s->front << 10 | left << 12 | (uint32_t) s->pending << 28;
}
uint32_t sst1Read(struct Sst1* s, const struct Sst1Memory* m, uint32_t at, unsigned bytes, uint64_t* now) {
	at &= 0xffffff;
	unsigned const reg = at & 0x3fc;
	uint32_t data = 0xffffffff;
	run(s, m, *now, false);
	if (at >> 22 == 1) {
		if (REG(INIT1) & 8) {
			run(s, m, *now, true);
			*now = s->free > *now ? s->free : *now;
			sst1Settle(s);
			data = frameRead(s, m, at & 0x3fffff);
		}
	} else if (at >> 22 == 0) {
		switch (reg) {
		case STATUS: data = statusOf(s, *now); break;
		case V_RETRACE: {
			uint64_t const off = REG(V_SYNC) >> 16 & 0xfff, since = *now - s->synced;
			data = since < s->active || s->period <= s->active ? 0 : (uint32_t) (off - (since - s->active) * off / (s->period - s->active));
			break;
		}
		case INIT2: data = s->init & 4 ? s->dacRead : REG(INIT2); break;
		case INIT3: data = s->init & 4 ? 0 : REG(INIT3); break;
		default:
			if ((reg >= COUNTERS && reg < FOG_TABLE) || reg == STIPPLE) {
				sst1Settle(s);
			}
			if (reg >= COUNTERS && reg < FOG_TABLE) {
				data = s->counted[(reg - COUNTERS) / 4] & 0xffffff;
			} else {
				data = reg < TEXTURE_MODE ? s->regs[reg / 4] : 0;
			}
			break;
		}
	}
	data >>= (at & 3) * 8;
	return bytes == 4 ? data : data & ((1u << bytes * 8) - 1);
}

// --- The configuration, and the rest

uint32_t sst1Config(struct Sst1* s, uint64_t now, unsigned at) {
	switch (at & 0xfc) {
	case 0x00: return 0x0001121a;
	case 0x04: return s->command;
	case 0x08: return 0x00000002;    // (of revision 2; what it is, is nothing)
	case 0x10: return s->base;
	case 0x3c: return 0x0100u | s->line;
	case 0x40: return s->init;
	case 0x4c: return statusOf(s, now);
	default: return 0;
	}
}
void sst1SetConfig(struct Sst1* s, unsigned at, unsigned bytes, uint32_t data) {
	uint32_t* to = NULL;
	uint32_t small = 0, writable = 0xffffffff;
	switch (at & 0xfc) {
	case 0x04: small = s->command; to = &small; writable = 2; break;
	case 0x10: to = &s->base; writable = 0xff000000; break;
	case 0x3c: small = s->line; to = &small; writable = 0xff; break;
	case 0x40: to = &s->init; writable = 0xfff; break;
	default: return;
	}
	uint32_t const mask = (bytes == 4 ? 0xffffffff : ((1u << bytes * 8) - 1) << (at & 3) * 8) & writable;
	*to = (*to & ~mask) | (data << (at & 3) * 8 & mask);
	if ((at & 0xfc) == 0x04) {
		s->command = (uint8_t) small;
	} else if ((at & 0xfc) == 0x3c) {
		s->line = (uint8_t) small;
	}
}

void sst1Power(struct Sst1* s, const struct Sst1Memory* m) {
	makeTables();
	sst1Settle(s);
	memset(s, 0, sizeof(*s));
	memset(m->bytes, 0, SST1_MEMORY);
	memset(m->touched, 0xff, SST1_MEMORY >> SST1_PAGE);
	s->base = 0xff000000;
	s->line = 5;
	REG(INIT0) = 0x410;
	REG(INIT1) = 0x201102;
	REG(INIT2) = 0x80000040;
	REG(INIT3) = 0x1e4000;
	REG(INIT4) = 1;
	// What the DAC's clocks are when it is switched on, which programs know it by
	s->pll[1][0] = 0x55;
	s->pll[7][0] = 0x71;
	s->pll[11][0] = 0x79;
	for (unsigned n = 0; n < 33; n++) {
		s->clut[n] = (n < 32 ? n * 8 : 255) * 0x010101;
	}
	timing(s);
	s->retrace = s->period;
	bind(s, m);
}
void sst1Loaded(struct Sst1* s, const struct Sst1Memory* m) {
	makeTables();
	s->first &= SST1_ENTRIES - 1;
	s->count = s->count < SST1_ENTRIES ? s->count : 0;
	s->front &= 1;
	s->pending &= 7;
	s->waiting = s->waiting != 0;
	s->half &= 1;
	s->base &= 0xff000000;
	s->command &= 2;
	s->init &= 0xfff;
	for (int n = 0; n < 3; n++) {
		s->vertex[n][0] = (int16_t) s->vertex[n][0];
		s->vertex[n][1] = (int16_t) s->vertex[n][1];
	}
	timing(s);
	if (s->retrace < s->now || s->retrace - s->now > SST1_CLOCK) {
		s->retrace = s->now + s->period;
	}
	s->synced = s->synced <= s->retrace ? s->synced : s->retrace;
	if (s->free > s->now + SST1_CLOCK) {
		s->free = s->now;
	}
	memset(s->reserved, 0, sizeof(s->reserved));
	bind(s, m);
}
