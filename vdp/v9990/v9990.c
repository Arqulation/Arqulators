/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "v9990.h"

#include <string.h>

enum Mode { P1, P2, BITMAP, STANDBY };
enum { FLAG_VI = 1, FLAG_HI = 2, FLAG_CE = 4 };
enum { ALL = 0x7FFFF, HALF = 0x40000 };
enum { STOP, LMMC, LMMV, LMCM, LMMM, CMMC, CMMK, CMMM, BMXL, BMLX, BMLL, LINE, SEARCH, POINT, PSET, ADVANCE };

static inline enum Mode modeOf(const struct V9990* v) {
	return (enum Mode) (v->reg[6] >> 6);
}

// --- The memory ---

// The two halves take turns at the bytes of a bitmap
static inline uint32_t interleaved(uint32_t at) {
	return (at & 1) << 18 | (at & ALL) >> 1;
}

// Where an address the CPU gives is
static uint32_t physical(const struct V9990* v, uint32_t at) {
	at &= ALL;
	switch (modeOf(v)) {
	case P1: return at;
	case P2: return at < 0x78000 ? interleaved(at) : at < 0x7C000 ? at - HALF + 0x4000 : at;
	default: return interleaved(at);
	}
}

static uint32_t address(const struct V9990* v, unsigned r) {
	return (v->reg[r + 2] & 7u) << 16 | (uint32_t) v->reg[r + 1] << 8 | v->reg[r];
}

// --- A line of the picture ---

static unsigned lineClocks(const struct V9990* v) {
	return v->reg[7] & 1 ? (v->reg[7] & 0x40 ? 682 : 849) : v->reg[7] & 0x20 ? 1365 : 1368;
}
// The clocks of a line that show it
static void lineShows(const struct V9990* v, unsigned* from, unsigned* to) {
	if (v->reg[7] & 1) {
		*from = v->reg[7] & 0x40 ? 123 : 190, *to = *from + (v->reg[7] & 0x40 ? 546 : 640);
	} else if (v->system & 1) {
		*from = 186, *to = *from + 1152;
	} else {
		*from = 256, *to = *from + 1024;
	}
}
static bool doubled(const struct V9990* v) {
	return (v->reg[7] & 7) == 6 && modeOf(v) >= BITMAP;
}
static unsigned dotsOf(const struct V9990* v) {
	unsigned const by = v->reg[6] >> 4 & 3;
	if (modeOf(v) < BITMAP) {
		return modeOf(v) == P1 ? 256 : 512;
	} else if (v->reg[7] & 1) {
		return 640;
	}
	return (v->system & 1 ? 192u : 256u) << (by < 2 ? by : 2);
}
static void setFrame(struct V9990* v) {
	bool const pal = v->reg[7] & 8;
	if (v->reg[7] & 1) {
		v->total = v->reg[7] & 0x40 ? 525 : 440, v->high = v->reg[7] & 0x40 ? 480 : 400;
	} else {
		v->total = pal ? 313 - (v->reg[7] & 2 ? v->field : 0) : 262 + (v->reg[7] & 2 ? v->field : v->reg[7] >> 6 & 1);
		v->high = v->system & 1 ? (pal ? 290 : 240) : 212;
	}
}

// The line of the image space that a layer has here: it rolls over by its size, or by 512 or 256 lines
static unsigned rowOf(const struct V9990* v, unsigned line, unsigned height) {
	unsigned const at = v->reg[17] | (v->reg[18] & 0x1Fu) << 8, roll = v->reg[18] & 0x80 ? 511 : v->reg[18] & 0x40 ? 255 : height - 1;
	return ((at & ~roll) | ((at + line) & roll)) & (height - 1);
}

static inline uint16_t mixed(int r, int g, int b) {
	r = r < 0 ? 0 : r > 31 ? 31 : r, g = g < 0 ? 0 : g > 31 ? 31 : g, b = b < 0 ? 0 : b > 31 ? 31 : b;
	return (uint16_t) (r << 10 | g << 5 | b);
}

static void bitmapLine(const struct V9990* v, uint16_t* out, unsigned dots, unsigned line) {
	static const uint8_t threes[8] = { 0, 4, 9, 13, 18, 22, 27, 31 }, twos[4] = { 0, 11, 21, 31 };
	unsigned const depth = v->reg[6] & 3, width = 256u << (v->reg[6] >> 2 & 3), kind = v->reg[13] >> 6, offset = v->reg[13] & 15u;
	unsigned const bytes = width * 2 << depth >> 3, height = 0x80000 / bytes;
	unsigned const row = rowOf(v, line, height) * bytes, x0 = (v->reg[19] & 7u) | (unsigned) v->reg[20] << 3;
	const uint8_t* const m = v->vram;
	for (unsigned i = 0; i < dots; i++) {
		unsigned const x = (x0 + i) & (width - 1);
		unsigned const byte = m[interleaved(row + (x * 2 << depth >> 3))];
		switch (depth) {
		case 0:
			out[i] = v->palette[offset << 2 | (byte >> (6 - 2 * (x & 3)) & 3)];
			break;
		case 1:
			out[i] = v->palette[(offset & 12) << 2 | (x & 1 ? byte & 15 : byte >> 4)];
			break;
		case 2:
			if (!kind) {
				out[i] = v->palette[byte & 63];
			} else if (kind == 1) {
				out[i] = mixed(threes[byte >> 2 & 7], threes[byte >> 5], twos[byte & 3]);
			} else if (v->reg[13] & 0x20 && byte & 8) {
				out[i] = v->palette[(offset & 12) << 2 | byte >> 4];
			} else {
				// Four dots have their color in common, two parts of 6 bits with a sign
				unsigned const four = row + (x & ~3u);
				int const low = (m[interleaved(four)] & 7) | (m[interleaved(four + 1)] & 7) << 3;
				int const high = (m[interleaved(four + 2)] & 7) | (m[interleaved(four + 3)] & 7) << 3;
				int const k = low - (low << 1 & 64), j = high - (high << 1 & 64), y = (int) (byte >> 3) & (v->reg[13] & 0x20 ? 0x1E : 0x1F);
				int const rest = (5 * y - 2 * j - k + 2) >> 2;
				out[i] = kind == 2 ? mixed(y + j, y + k, rest) : mixed(y + j, rest, y + k);
			}
			break;
		default:
			// Green, red and blue from the top, below YS
			{
				unsigned const word = byte | (unsigned) m[interleaved(row + x * 2 + 1)] << 8;
				out[i] = (uint16_t) ((word & 0x3E0) << 5 | (word >> 5 & 0x3E0) | (word & 0x1F));
			}
			break;
		}
	}
}

// The two cursors of 32 dots by 32, the first over the second
static void cursors(const struct V9990* v, uint16_t* out, unsigned dots, unsigned line) {
	for (unsigned n = 2; n--;) {
		unsigned const at = 0x7FE00 + 8 * n;
		unsigned const y = v->vram[interleaved(at)] | (v->vram[interleaved(at + 2)] & 1u) << 8, more = v->vram[interleaved(at + 6)];
		unsigned const x = v->vram[interleaved(at + 4)] | (more & 3) << 8, row = (line - y - (doubled(v) ? 2 : 1)) & 511;
		if (more & 0x10 || row >= 32 || !(more & 0xE0)) {
			continue;
		}
		for (unsigned i = 0; i < 32; i++) {
			unsigned const to = (x + i) & 1023;
			if (to < dots && v->vram[interleaved(0x7FF00 + 0x80 * n + 4 * row + (i >> 3))] << (i & 7) & 0x80) {
				out[to] = more >> 6 ? v->palette[(v->reg[28] & 15) << 2 | more >> 6] : out[to] ^ 0x7FFF;
			}
		}
	}
}

// A line of the sprites: each dot's color, and 0x80 with it for one behind the front layer; 0 where there's none
static void spriteLine(const struct V9990* v, uint8_t* out, unsigned dots, unsigned line) {
	bool const two = modeOf(v) == P2;
	uint32_t const list = two ? 0x3BE00 : 0x3FE00, base = two ? (v->reg[25] & 15u) << 15 : (v->reg[25] & 14u) << 14;
	unsigned const lineBytes = two ? 0x100 : 0x80, across = two ? 32 : 16;
	memset(out, 0, dots);
	for (unsigned n = 0, found = 0; n < 125 && found < 16; n++) {
		uint8_t s[4];
		for (unsigned i = 0; i < 4; i++) {
			s[i] = v->vram[two ? physical(v, 0x7BE00 + 4 * n + i) : list + 4 * n + i];
		}
		unsigned const row = (line - s[0] - 1) & 0xFF, x = s[2] | (s[3] & 3u) << 8;
		if (row >= 16 || s[3] & 0x10) {
			continue;
		}
		found++;
		uint32_t const from = base + (s[1] / across * 16 + row) * lineBytes + s[1] % across * 8;
		for (unsigned i = 0; i < 16; i++) {
			unsigned const to = (x + i) & 1023;
			if (to >= dots || out[to]) {
				continue;
			}
			uint32_t const at = from + (i >> 1);
			unsigned const byte = v->vram[two ? interleaved(at) : at & (HALF - 1)], color = i & 1 ? byte & 15 : byte >> 4;
			if (color) {
				out[to] = (uint8_t) ((s[3] & 0x20) << 2 | (s[3] & 0xC0) >> 2 | color);
			}
		}
	}
}

// A line of a layer of patterns: each dot's color, 0 where it's clear
static void patternLine(const struct V9990* v, uint8_t* out, unsigned dots, unsigned line, bool b) {
	bool const two = modeOf(v) == P2;
	unsigned const x0 = b ? (v->reg[23] & 7u) | (v->reg[24] & 63u) << 3 : (v->reg[19] & 7u) | (unsigned) v->reg[20] << 3;
	unsigned const y = b ? (line + v->reg[21] + ((v->reg[22] & 1u) << 8)) & 511 : rowOf(v, line, 512), columns = two ? 128 : 64;
	unsigned const lineBytes = two ? 0x100 : 0x80, across = two ? 128 : 64;
	uint32_t const names = b ? 0x7E000 : 0x7C000;
	unsigned const offsets[2] = { (v->reg[13] & 3u) << 4, (v->reg[13] & 12u) << 2 };
	for (unsigned i = 0; i < dots; i++) {
		unsigned const x = (x0 + i) & (columns * 8 - 1);
		uint32_t const name = names + 2 * ((y >> 3) * columns + (x >> 3));
		unsigned const pattern = (v->vram[name] | (unsigned) v->vram[name + 1] << 8) & (two ? 0x3FFF : 0x1FFF), each = across / 2;
		uint32_t const at = (pattern / each * 8 + (y & 7)) * lineBytes + pattern % each * 4 + ((x & 7) >> 1);
		unsigned const byte = v->vram[two ? interleaved(at) : (at & (HALF - 1)) | (b ? HALF : 0)], color = x & 1 ? byte & 15 : byte >> 4;
		out[i] = (uint8_t) (color ? offsets[two ? x >> 1 & 1 : b] | color | 0x40 : 0);
	}
}

static void patternsLine(const struct V9990* v, uint16_t* out, unsigned dots, unsigned line, unsigned rolled) {
	uint8_t a[512] = { 0 }, b[512] = { 0 }, sprites[512] = { 0 };
	bool const one = modeOf(v) == P1, noA = v->reg[22] & 0x80, noB = v->reg[22] & 0x40;
	if (!noA) {
		patternLine(v, a, dots, rolled, false);
	}
	if (one && !noB) {
		patternLine(v, b, dots, line, true);
	}
	if (!(v->reg[8] & 0x40) && !noA && !noB) {
		spriteLine(v, sprites, dots, line);
	}
	uint16_t const drop = v->palette[v->reg[15] & 63];
	unsigned const right = v->reg[27] & 3 ? (v->reg[27] & 3u) * 64 : 1024, below = v->reg[27] >> 2 & 3 ? (v->reg[27] >> 2 & 3u) * 64 : 1024;
	for (unsigned i = 0; i < dots; i++) {
		bool const swapped = one && (i >= right || line >= below);
		unsigned const front = swapped ? b[i] : a[i], rear = swapped ? a[i] : b[i], s = sprites[i];
		unsigned const color = s && !(s & 0x80) ? s | 0x40 : front ? front : s ? s | 0x40 : rear;
		out[i] = color ? v->palette[color & 63] : drop;
	}
}

static void drawLine(struct V9990* v, uint16_t* picture) {
	unsigned const dots = dotsOf(v);
	bool const twice = doubled(v);
	unsigned const row = twice ? v->line * 2 + v->field : v->line;
	if (row >= V9990_HEIGHT) {
		return;  // (the frame began with more lines, before a mode that has two for each)
	}
	uint16_t* const out = picture + row * V9990_WIDTH;
	uint16_t const drop = v->palette[v->reg[15] & 63] & 0x7FFF;
	v->shownWidth = (uint16_t) dots, v->shownHeight = (uint16_t) (v->high << twice <= V9990_HEIGHT ? v->high << twice : V9990_HEIGHT);
	v->drawn |= v->reg[8] >> 7;
	// R#16 moves the picture: up and to the left by 1 to 7, down and right by 1 to 8, of the dots that each kind has
	int const up = (int8_t) v->reg[16] >> 4, left = ((int8_t) (v->reg[16] << 4) >> 4) * (dots < 512 ? 1 : dots < 640 ? 2 : 4);
	int const line = (int) v->line + up;
	if (!(v->reg[8] & 0x80) || modeOf(v) == STANDBY || line < 0 || line >= v->high) {
		for (unsigned i = 0; i < dots; i++) {
			out[i] = drop;
		}
		return;
	}
	uint16_t dot[V9990_WIDTH];
	unsigned const rolled = ((unsigned) line - (v->from <= v->line ? v->from : 0)) << twice | (twice ? v->field : 0);
	unsigned const at = (unsigned) line << twice | (twice ? v->field : 0);
	if (modeOf(v) == BITMAP) {
		bitmapLine(v, dot, dots, rolled);
		if (!(v->reg[8] & 0x40)) {
			cursors(v, dot, dots, at);
		}
	} else {
		patternsLine(v, dot, dots, at, rolled);
	}
	for (int i = 0; i < (int) dots; i++) {
		int const from = i + left;
		out[i] = from < 0 || from >= (int) dots ? drop : dot[from] & 0x7FFF;
	}
}

// --- The commands ---

struct Place {
	uint32_t at;     // in the memory
	unsigned shift;  // and in the byte there
};

// Where a dot is. In P1 bit 9 of X is the layer
static struct Place placeOf(const struct V9990* v, unsigned x, unsigned y, unsigned depth) {
	enum Mode const mode = modeOf(v);
	if (mode == P1) {
		return (struct Place) { (x & 0x200) << 9 | ((y & 0x7FF) << 7 | (x & 0xFF) >> 1), x & 1 ? 0 : 4 };
	}
	unsigned const width = mode == P2 ? 512 : 256u << (v->reg[6] >> 2 & 3);
	uint32_t const at = (y * (width * 2 << depth >> 3) + ((x & (width - 1)) * 2 << depth >> 3)) & ALL;
	return (struct Place) { interleaved(at), depth == 0 ? 6 - 2 * (x & 3) : depth == 1 ? (x & 1 ? 0 : 4) : 0 };
}
static unsigned depthOf(const struct V9990* v) {
	return modeOf(v) < BITMAP ? 1 : v->reg[6] & 3;
}

static unsigned dotAt(const struct V9990* v, unsigned x, unsigned y) {
	unsigned const depth = depthOf(v);
	struct Place const p = placeOf(v, x, y, depth);
	return depth == 3 ? v->vram[p.at & (HALF - 1)] | (unsigned) v->vram[p.at | HALF] << 8 : v->vram[p.at] >> p.shift & ((1u << (2 << depth)) - 1);
}

// The four operations on each pair of bits that the register chooses from, where its mask lets them be written
static uint8_t operated(const struct V9990* v, unsigned s, unsigned d, unsigned mask) {
	unsigned const op = v->reg[45];
	unsigned const to = (op & 1 ? ~s & ~d : 0) | (op & 2 ? ~s & d : 0) | (op & 4 ? s & ~d : 0) | (op & 8 ? s & d : 0);
	return (uint8_t) ((d & ~mask) | (to & mask));
}

static void setDot(struct V9990* v, unsigned x, unsigned y, unsigned color) {
	unsigned const depth = depthOf(v);
	struct Place const p = placeOf(v, x, y, depth);
	if (v->reg[45] & 0x10 && !color) {
		return;
	}
	if (depth == 3) {
		uint8_t* const low = &v->vram[p.at & (HALF - 1)], *const high = &v->vram[p.at | HALF];
		*low = operated(v, color & 0xFF, *low, v->reg[46]), *high = operated(v, color >> 8, *high, v->reg[47]);
		return;
	}
	uint8_t* const byte = &v->vram[p.at];
	*byte = operated(v, color << p.shift, *byte, v->reg[p.at & HALF ? 47 : 46] & ((1u << (2 << depth)) - 1) << p.shift);
}

static void setByte(struct V9990* v, uint32_t at, uint8_t data) {
	if (!(v->reg[45] & 0x10) || data) {
		uint8_t* const byte = &v->vram[interleaved(at)];
		*byte = operated(v, data, *byte, v->reg[at & 1 ? 47 : 46]);
	}
}

// A dot's color out of the font's, which has a byte for each half of the memory
static unsigned fontColor(const struct V9990* v, unsigned r, unsigned x, unsigned y) {
	unsigned const depth = depthOf(v);
	struct Place const p = placeOf(v, x, y, depth);
	return depth == 3 ? v->reg[r] | (unsigned) v->reg[r + 1] << 8 : v->reg[p.at & HALF ? r + 1 : r] >> p.shift & ((1u << (2 << depth)) - 1);
}

static void finish(struct V9990* v) {
	v->op = STOP, v->transfer = 0;
	v->flags |= FLAG_CE;
}

static inline uint16_t stepped(unsigned x, bool back) {
	return (uint16_t) (back ? x - 1 : x + 1);
}

// The next dot of the rectangle: false when that was the last
static bool nextDot(struct V9990* v) {
	bool const left = v->reg[44] & 4, up = v->reg[44] & 8;
	v->x = stepped(v->x, left), v->sourceX = stepped(v->sourceX, left);
	if (--v->across) {
		return true;
	}
	v->across = v->wide;
	v->x = (uint16_t) (v->reg[36] | (v->reg[37] & 7) << 8), v->sourceX = (uint16_t) (v->reg[32] | (v->reg[33] & 7) << 8);
	v->y = stepped(v->y, up), v->sourceY = stepped(v->sourceY, up);
	if (!--v->down) {
		finish(v);
		return false;
	}
	return true;
}

// The dots that a byte from the CPU or a linear address has: colors, or a font's bits
static void dotsFrom(struct V9990* v, uint8_t data) {
	unsigned const depth = depthOf(v), size = 2u << depth;
	if (v->op == CMMC || v->op == CMMM) {
		for (unsigned i = 0; i < 8; i++) {
			setDot(v, v->x, v->y, fontColor(v, data << i & 0x80 ? 48 : 50, v->x, v->y));
			if (!nextDot(v)) {
				return;
			}
		}
	} else if (depth == 3) {
		if (!v->bits) {
			v->data = data, v->bits = 8;
			return;
		}
		v->bits = 0;
		setDot(v, v->x, v->y, v->data | (unsigned) data << 8);
		nextDot(v);
	} else {
		for (unsigned at = 8; at; at -= size) {
			setDot(v, v->x, v->y, data >> (at - size) & ((1u << size) - 1));
			if (!nextDot(v)) {
				return;
			}
		}
	}
}

// The byte that so many dots make: for the CPU, or a linear address. The last can be short
static uint8_t dotsTo(struct V9990* v) {
	unsigned const depth = depthOf(v), size = 2u << depth;
	if (depth == 3) {
		unsigned const color = dotAt(v, v->sourceX, v->sourceY);
		if (!v->bits) {
			v->bits = 8;
			return (uint8_t) color;
		}
		v->bits = 0;
		nextDot(v);
		return (uint8_t) (color >> 8);
	}
	unsigned data = 0;
	for (unsigned at = 8; at; at -= size) {
		data |= dotAt(v, v->sourceX, v->sourceY) << (at - size);
		if (!nextDot(v)) {
			break;
		}
	}
	return (uint8_t) data;
}

static uint32_t moved(const struct V9990* v, uint32_t at) {
	return (v->reg[44] & 4 && v->op == BMLL ? at - 1 : at + 1) & ALL;
}

static void start(struct V9990* v) {
	unsigned const code = v->reg[52] >> 4;
	uint16_t const dx = (uint16_t) (v->reg[36] | (v->reg[37] & 7) << 8), dy = (uint16_t) (v->reg[38] | (v->reg[39] & 15) << 8);
	v->transfer = 0, v->bits = 0, v->budget = 0;
	if (code == STOP) {
		finish(v);
		return;
	}
	v->op = (uint8_t) code;
	if (code < PSET) {
		v->x = dx, v->y = dy;
	}
	v->sourceX = (uint16_t) (v->reg[32] | (v->reg[33] & 7) << 8), v->sourceY = (uint16_t) (v->reg[34] | (v->reg[35] & 15) << 8);
	v->wide = (uint16_t) (v->reg[40] | (v->reg[41] & 7) << 8), v->wide = v->wide ? v->wide : 2048;
	v->across = v->wide;
	v->down = (uint16_t) (v->reg[42] | (v->reg[43] & 15) << 8), v->down = v->down ? v->down : 4096;
	v->source = (v->reg[35] & 7u) << 16 | (uint32_t) v->reg[34] << 8 | v->reg[32];
	v->target = (v->reg[39] & 7u) << 16 | (uint32_t) v->reg[38] << 8 | v->reg[36];
	v->count = (v->reg[43] & 7u) << 16 | (uint32_t) v->reg[42] << 8 | v->reg[40], v->count = v->count ? v->count : ALL + 1;
	switch (code) {
	case LMMC: case CMMC:
		v->transfer = 1;
		break;
	case CMMK:  // (there's no Kanji ROM on the cartridge)
		finish(v);
		break;
	case LINE:  // the longer side and the shorter
		v->across = (uint16_t) (v->reg[40] | (v->reg[41] & 15) << 8), v->down = (uint16_t) (v->reg[42] | (v->reg[43] & 15) << 8);
		v->error = ((int32_t) v->across - 1) / 2;
		break;
	case SEARCH:
		v->border = 0;
		break;
	case PSET: case ADVANCE:
		if (!(v->reg[52] & 3)) {
			v->x = dx, v->y = dy;
		}
		break;
	default:
		break;
	}
}

// What a step of the command takes, in sixteenths of a clock: 8 clocks for each time it goes to the memory for 16 bits
static int32_t costOf(const struct V9990* v) {
	static const uint8_t times[16] = { [LMMV] = 2, [LMMM] = 3, [LMCM] = 1, [CMMM] = 3, [BMXL] = 3, [BMLX] = 3, [LINE] = 2, [SEARCH] = 1 };
	int32_t const word = 8 * 16;
	unsigned const depth = depthOf(v);
	switch (v->op) {
	case LMMV: case LMMM: case SEARCH:
		return times[v->op] * word >> (3 - depth);
	case BMLL: return 3 * word / 2;
	case BMXL: case BMLX: case LMCM: return times[v->op] * word / 2;
	case CMMM: return word / 2 + (2 * word * 8 >> (3 - depth));
	default: return 2 * word;
	}
}

static void step(struct V9990* v) {
	switch (v->op) {
	case LMMV:
		setDot(v, v->x, v->y, fontColor(v, 48, v->x, v->y));
		nextDot(v);
		break;
	case LMCM: {
		uint8_t const flags = v->flags;
		v->data = dotsTo(v), v->transfer = 1;
		if (!v->op) {  // (the last byte is still to be taken)
			v->op = LMCM, v->down = 0, v->flags = flags;
		}
		break;
	}
	case LMMM:
		setDot(v, v->x, v->y, dotAt(v, v->sourceX, v->sourceY));
		nextDot(v);
		break;
	case CMMM: case BMXL: {
		uint8_t const data = v->vram[interleaved(v->source)];
		v->source = moved(v, v->source);
		dotsFrom(v, data);
		break;
	}
	case BMLX:
		setByte(v, v->target, dotsTo(v));
		v->target = moved(v, v->target);
		break;
	case BMLL:
		setByte(v, v->target, v->vram[interleaved(v->source)]);
		v->source = moved(v, v->source), v->target = moved(v, v->target);
		if (!--v->count) {
			finish(v);
		}
		break;
	case LINE: {
		bool const left = v->reg[44] & 4, up = v->reg[44] & 8, steep = v->reg[44] & 1;
		uint16_t const longer = (uint16_t) (v->reg[40] | (v->reg[41] & 15) << 8);
		setDot(v, v->x, v->y, fontColor(v, 48, v->x, v->y));
		v->error -= v->down;
		bool const both = v->error < 0;
		v->error += both ? longer : 0;
		v->x = !steep || both ? stepped(v->x, left) : v->x, v->y = steep || both ? stepped(v->y, up) : v->y;
		if (!v->across--) {
			finish(v);
		}
		break;
	}
	case SEARCH: {
		unsigned const width = modeOf(v) == P1 ? 256 : modeOf(v) == P2 ? 512 : 256u << (v->reg[6] >> 2 & 3);
		bool const same = dotAt(v, v->sourceX, v->sourceY) == fontColor(v, 48, v->sourceX, v->sourceY);
		v->border = same != !!(v->reg[44] & 2);
		v->borderX = v->sourceX & 0x7FF;
		unsigned const next = stepped(v->sourceX, v->reg[44] & 4);
		if (v->border || (next ^ v->sourceX) & width) {
			finish(v);
		}
		v->sourceX = (uint16_t) next;
		break;
	}
	case POINT:
		if (v->bits) {
			v->data = (uint8_t) (dotAt(v, v->sourceX, v->sourceY) >> 8), v->bits = 0, v->down = 0;
		} else {
			unsigned const depth = depthOf(v), color = dotAt(v, v->sourceX, v->sourceY);
			v->data = (uint8_t) (depth == 3 ? color : color << (8 - (2 << depth)));
			v->bits = depth == 3 ? 8 : 0, v->down = depth == 3;
		}
		v->transfer = 1;
		break;
	default: {  // PSET and ADVANCE
		unsigned const by = v->reg[52];
		if (v->op == PSET) {
			setDot(v, v->x, v->y, fontColor(v, 48, v->x, v->y));
		}
		v->x = by & 1 ? stepped(v->x, by & 2) : v->x, v->y = by & 4 ? stepped(v->y, by & 8) : v->y;
		finish(v);
		break;
	}
	}
}

static void commandRun(struct V9990* v, int32_t clocks) {
	v->budget += clocks * 16;
	while (v->op && !v->transfer) {
		int32_t const cost = costOf(v);
		if (v->budget < cost) {
			return;
		}
		v->budget -= cost;
		step(v);
	}
	v->budget = 0;
}

// --- Its time ---

// The clock of its line at which the line's interrupt comes
static int32_t lineEvent(const struct V9990* v) {
	unsigned from, to;
	lineShows(v, &from, &to);
	int32_t const at = (int32_t) (from + (v->reg[12] & 15u) * 64), last = (int32_t) lineClocks(v) - 1;
	return at < last ? at : last;
}
static bool lineAsked(const struct V9990* v) {
	return v->reg[11] & 0x80 || v->line == (v->reg[10] | (v->reg[11] & 3u) << 8);
}

void v9990Run(struct V9990* v, uint16_t* picture, int32_t clocks) {
	while (clocks > 0) {
		int32_t const all = (int32_t) lineClocks(v), event = lineEvent(v);
		unsigned from, to;
		lineShows(v, &from, &to);
		int32_t until = all;
		until = v->clock < event && event < until ? event : until;
		until = v->clock < (int32_t) from && (int32_t) from < until ? (int32_t) from : until;
		int32_t const left = until > v->clock ? until - v->clock : 0, run = clocks < left ? clocks : left;
		if (v->op && !v->transfer) {
			commandRun(v, run);
		}
		clocks -= run, v->clock += run;
		if (run < left) {
			return;
		}
		if (v->clock == (int32_t) from && !v->lineDrawn) {
			v->lineDrawn = 1;
			if (v->line < v->high) {
				drawLine(v, picture);
			}
		}
		if (v->clock == event && lineAsked(v)) {
			v->flags |= FLAG_HI;
		}
		if (v->clock >= all) {
			v->clock = 0, v->lineDrawn = 0;
			if (++v->line == v->high) {
				v->flags |= FLAG_VI;
				v->shown = v->drawn, v->drawn = 0;
			} else if (v->line >= v->total) {
				v->line = 0, v->from = 0;
				v->field = v->reg[7] & 2 ? !v->field : 0;
				setFrame(v);
			}
		}
	}
}

int32_t v9990ToEdge(const struct V9990* v) {
	return ((v->line < v->high ? v->high : v->total) - v->line) * (int32_t) lineClocks(v) - v->clock;
}

int32_t v9990Quiet(const struct V9990* v) {
	if (v->reg[9] & 4 && v->op && !v->transfer) {
		return 256;  // (a command's end is found that much late, at most)
	}
	int32_t quiet = INT32_MAX;
	int32_t const all = (int32_t) lineClocks(v);
	if (v->reg[9] & 1) {
		int32_t const lines = v->line < v->high ? v->high - v->line : v->total - v->line + v->high;
		quiet = lines * all - v->clock;
	}
	if (v->reg[9] & 2) {
		int32_t const at = v->reg[10] | (v->reg[11] & 3) << 8, event = lineEvent(v);
		bool const gone = v->clock >= event;
		int32_t lines = v->reg[11] & 0x80 ? gone : at - v->line;
		lines += lines < 0 || (!lines && gone) ? v->total : 0;
		int32_t const next = lines * all + event - v->clock;
		quiet = (v->reg[11] & 0x80 || at < v->total) && next < quiet ? next : quiet;
	}
	return quiet > 0 ? quiet : 1;
}

// --- The ports ---

static void reset(struct V9990* v) {
	memset(v->reg, 0, sizeof(v->reg));
	v->select = v->flags = v->op = v->transfer = 0;
	v->writeAt = v->readAt = 0;
	setFrame(v);
}

static void readAhead(struct V9990* v) {
	v->ahead = v->vram[physical(v, v->readAt)];
}

static void registerWrite(struct V9990* v, unsigned r, uint8_t data) {
	static const uint8_t kept[64] = { 0xFF, 0xFF, 0x87, 0xFF, 0xFF, 0x87, 0xFF, 0x7F, 0xFB, 0x07, 0xFF, 0x83, 0x0F, 0xFF, 0xFF, 0x3F, 0xFF, 0xFF, 0xDF, 0x07,
		0xFF, 0xFF, 0xC1, 0x07, 0x3F, 0x0F, 0xFF, 0x0F, 0x0F, 0, 0, 0, 0xFF, 0x07, 0xFF, 0x0F, 0xFF, 0x07, 0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x0F, 0x1F,
		0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	v->reg[r] = data & kept[r];
	if (r < 3) {
		v->writeAt = address(v, 0);
	} else if (r == 5) {
		v->readAt = address(v, 3);
		readAhead(v);
	} else if (r == 17 && modeOf(v) != P1 && v->line < v->high) {
		// The layer begins again on the next line, with its first (as found on the chip, but not in P1)
		v->from = v->line + v->lineDrawn;
	} else if (r == 52) {
		start(v);
	}
	if (r == 7 && v->line >= v->high) {
		setFrame(v);
		v->total = v->total > v->line ? v->total : (uint16_t) (v->line + 1);
	}
}

uint8_t v9990Read(struct V9990* v, unsigned port) {
	switch (port & 15) {
	case 0: {
		uint8_t const data = v->ahead;
		v->readAt = v->reg[5] & 0x80 ? v->readAt : (v->readAt + 1) & ALL;
		readAhead(v);
		return data;
	}
	case 1: {
		unsigned const at = v->reg[14] >> 2, part = v->reg[14] & 3;
		uint16_t const color = v->palette[at];
		uint8_t const data = (uint8_t) (part == 0 ? (color >> 8 & 0x80) | (color >> 10 & 31) : part == 1 ? color >> 5 & 31 : part == 2 ? color & 31 : 0);
		if (!(v->reg[13] & 0x10)) {
			v->reg[14] = (uint8_t) (part < 2 ? v->reg[14] + 1u : part == 2 ? (at + 1) << 2 : at << 2);
		}
		return data;
	}
	case 2: {
		uint8_t const data = v->data;
		if (v->transfer && (v->op == LMCM || v->op == POINT)) {
			v->transfer = 0;
			if (!v->down) {
				finish(v);
			}
		}
		return data;
	}
	case 3: {
		unsigned const r = v->select & 63;
		uint8_t const data = r == 53 ? (uint8_t) v->borderX : r == 54 ? (uint8_t) (v->borderX >> 8) : (r >= 6 && r < 13) || (r >= 15 && r < 28) ? v->reg[r] : 0xFF;
		v->select = v->select & 0x40 ? v->select : (v->select & 0xC0) | ((v->select + 1) & 63);
		return data;
	}
	case 5: {
		unsigned from, to;
		lineShows(v, &from, &to);
		return (uint8_t) ((v->transfer ? 0x80 : 0) | (v->line >= v->high ? 0x40 : 0) | (v->clock < (int32_t) from || v->clock >= (int32_t) to ? 0x20 : 0) |
			(v->border ? 0x10 : 0) | (v->system & 1) << 2 | (v->field ? 2 : 0) | (v->op ? 1 : 0));
	}
	case 6: return v->flags;
	default: return 0xFF;
	}
}

void v9990Write(struct V9990* v, unsigned port, uint8_t data) {
	port &= 15;
	if (v->system & 2 && port != 7) {
		return;  // (held in its reset)
	}
	switch (port) {
	case 0:
		v->vram[physical(v, v->writeAt)] = data;
		v->writeAt = v->reg[2] & 0x80 ? v->writeAt : (v->writeAt + 1) & ALL;
		break;
	case 1: {
		unsigned const at = v->reg[14] >> 2, part = v->reg[14] & 3;
		uint16_t* const color = &v->palette[at];
		*color = (uint16_t) (part == 0 ? (*color & 0x3FF) | (data & 31) << 10 | (data & 0x80) << 8 : part == 1 ? (*color & 0xFC1F) | (data & 31) << 5 :
			part == 2 ? (*color & 0xFFE0) | (data & 31) : *color);
		v->reg[14] = (uint8_t) (part < 2 ? v->reg[14] + 1u : part == 2 ? (at + 1) << 2 : at << 2);
		break;
	}
	case 2:
		if (v->transfer && (v->op == LMMC || v->op == CMMC)) {
			dotsFrom(v, data);
		}
		break;
	case 3: {
		unsigned const r = v->select & 63;
		v->select = v->select & 0x80 ? v->select : (v->select & 0xC0) | ((v->select + 1) & 63);
		if (r < 29 || (r >= 32 && r < 53)) {
			registerWrite(v, r, data);
		}
		break;
	}
	case 4:
		v->select = data;
		break;
	case 6:
		v->flags &= (uint8_t) ~data;
		break;
	case 7:
		v->system = data & 3;
		if (data & 2) {
			reset(v);
		}
		break;
	default:
		break;
	}
}

void v9990Power(struct V9990* v) {
	memset(v, 0, sizeof(*v));
	setFrame(v);
}

void v9990Loaded(struct V9990* v) {
	v->system &= 3, v->flags &= 7, v->field &= 1, v->lineDrawn &= 1, v->shown &= 1, v->drawn &= 1;
	v->writeAt &= ALL, v->readAt &= ALL, v->source &= ALL, v->target &= ALL;
	if (v->total < 262 || v->total > 525 || v->high < 212 || v->high > 480 || v->high >= v->total) {
		setFrame(v);
	}
	v->line %= v->total;
	v->clock = v->clock < 0 || v->clock >= 1368 ? 0 : v->clock;
	v->from = v->from <= v->high ? v->from : 0;
	v->shownWidth = v->shownWidth <= V9990_WIDTH ? v->shownWidth : 0, v->shownHeight = v->shownHeight <= V9990_HEIGHT ? v->shownHeight : 0;
	v->op &= 15, v->transfer &= 1, v->bits &= 8, v->border &= 1;
	if (v->op && v->op < LINE) {  // (with none, they're as they were left)
		v->wide = v->wide && v->wide <= 2048 ? v->wide : 1;
		v->across = v->across && v->across <= v->wide ? v->across : 1;
		v->down = v->down <= 4096 ? v->down : 1;
		v->down = v->down || v->op == LMCM ? v->down : 1;
		v->count = v->count && v->count <= ALL + 1 ? v->count : 1;
	}
	v->error = v->error < -65536 || v->error > 65536 ? 0 : v->error;
	v->budget = v->budget < 0 || v->budget > 1 << 20 ? 0 : v->budget;
}
