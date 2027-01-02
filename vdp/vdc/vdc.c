/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "vdc.h"

#include <string.h>

enum {
	ACROSS = 0, SHOWN_ACROSS = 1, SYNC_ACROSS = 2, DOWN = 4, ADJUST = 5, SHOWN_DOWN = 6, SYNC_DOWN = 7, HEIGHT = 9, CURSOR_TOP = 10, CURSOR_END = 11,
	TEXT = 12, CURSOR = 14, UPDATE = 18, COLORS = 20, WIDTH = 22, SHOWN_HEIGHT = 23, MODE = 24, MODE_ACROSS = 25, PLAIN = 26, SKIPS = 27, MEMORY = 28, UNDERLINE = 29,
	COUNT = 30, DATA = 31, FROM = 32, BLANK_BEGIN = 34, BLANK_END = 35,
};
enum { STATUS_READY = 0x80, STATUS_BLANK = 0x20, STATUS_VERSION = 1 };
enum { MODE_COPIES = 0x80, MODE_REVERSE = 0x40, MODE_SLOW_BLINK = 0x20 };
enum { ACROSS_BITMAP = 0x80, ACROSS_COLORS = 0x40, ACROSS_REPEATS = 0x20, ACROSS_DOUBLE = 0x10 };
enum { COLORS_SET = 0x80, COLORS_REVERSE = 0x40, COLORS_UNDERLINE = 0x20, COLORS_BLINK = 0x10 };

static unsigned pair(const struct Vdc* v, unsigned high) { return (unsigned) v->reg[high] << 8 | v->reg[high + 1]; }
static void setPair(struct Vdc* v, unsigned high, unsigned a) { v->reg[high] = (uint8_t) (a >> 8), v->reg[high + 1] = (uint8_t) a; }

// Where a byte is. For 16 KB it leaves address lines out and has one twice, which larger chips see as other places than the same address for 64 KB
static inline unsigned place(const struct Vdc* v, unsigned a) {
	if (!v->big) {
		return a & 0x3FFF;
	}
	return v->reg[MEMORY] & 0x10 ? a & 0xFFFF : (a & 0x80FF) | (a & 0x3F00) << 1 | (a & 0x100);
}

static inline unsigned linesARow(const struct Vdc* v) { return (v->reg[HEIGHT] & 31u) + 1; }

// The dots of a character with the space after it, and how many of the clock's each is
static inline unsigned dotsEach(const struct Vdc* v) { return v->reg[MODE_ACROSS] & ACROSS_DOUBLE ? 2 : 1; }
static inline unsigned width(const struct Vdc* v) {
	unsigned const w = (v->reg[WIDTH] >> 4) + (dotsEach(v) == 1 ? 1u : 0u);
	return w ? w : 1;
}

static void newFrame(struct Vdc* v) {
	v->row = v->line = 0;
	v->extra = 0;
	v->left = (uint16_t) (v->reg[SHOWN_DOWN] * linesARow(v));
	v->text = (uint16_t) pair(v, TEXT);
	v->colors = (uint16_t) pair(v, COLORS);
	v->scan = v->reg[MODE] & 31;
	if (v->reg[MODE_ACROSS] & ACROSS_BITMAP) {
		v->text = (uint16_t) (v->text + v->scan * (v->reg[SHOWN_ACROSS] + v->reg[SKIPS]));
	}
	v->frame++;
}

void vdcPower(struct Vdc* v, bool big) {
	memset(v, 0, sizeof(*v));
	v->big = big;
	// (What the registers have at first isn't known. With these it makes a picture, which the KERNAL then sets)
	static const uint8_t first[] = { 126, 80, 102, 0x49, 38, 0, 25, 32, 0, 7 };
	memcpy(v->reg, first, sizeof(first));
	v->reg[WIDTH] = 0x78, v->reg[SHOWN_HEIGHT] = 7, v->reg[MODE_ACROSS] = 0x47;
	newFrame(v);
}

// A line of the display. to has its dots from the first character's on, and the border's color in all of it
static void draw(const struct Vdc* v, uint8_t* to, unsigned room) {
	const uint8_t* const r = v->reg;
	unsigned const across = r[MODE_ACROSS], each = dotsEach(v), all = width(v);
	bool const bitmap = across & ACROSS_BITMAP, colored = across & ACROSS_COLORS;
	// (The last dot that's shown of each. A number past the character's own dots, or 0 with all shown, leaves no space)
	unsigned const shownTo = r[WIDTH] & 15;
	unsigned const shown = each == 2 ? (shownTo ? shownTo - 1 : 0) : shownTo;
	unsigned const visible = shown >= all ? all : shown + (each == 2 ? 1u : 1u);
	// Scrolled to the left by how far this is from a whole character
	unsigned const most = all - 1, soft = across & 15, gone = soft < most ? most - soft : 0;
	unsigned const size = linesARow(v) > 16 ? 32 : 16;
	unsigned const sets = (r[MEMORY] & (size == 32 ? 0xC0u : 0xE0u)) << 8;
	unsigned const cursor = pair(v, CURSOR), blinks = r[CURSOR_TOP] >> 5 & 3;
	bool const lit = blinks == 0 || (blinks == 2 && !(v->frame & 8)) || (blinks == 3 && !(v->frame & 16));
	bool const onCursor = lit && v->scan >= (r[CURSOR_TOP] & 31) && v->scan < (r[CURSOR_END] & 31);
	bool const off = v->frame & (r[MODE] & MODE_SLOW_BLINK ? 16 : 8);
	bool const inside = v->scan <= (r[SHOWN_HEIGHT] & 31);
	unsigned const columns = r[SHOWN_ACROSS] + (gone ? 1u : 0u);
	unsigned const end = r[SHOWN_ACROSS] * all * each < room ? r[SHOWN_ACROSS] * all * each : room;
	unsigned x = 0, skip = gone;
	for (unsigned n = 0; n < columns && x < end; n++) {
		unsigned const what = v->ram[place(v, v->text + n)];
		unsigned const color = colored ? v->ram[place(v, v->colors + n)] : r[PLAIN] >> 4;
		unsigned front = color & 15, back = r[PLAIN] & 15, dots = what;
		bool reverse = r[MODE] & MODE_REVERSE;
		if (bitmap) {
			back = colored ? color >> 4 : back;
		} else {
			unsigned const set = colored && color & COLORS_SET ? 256 * size : 0;
			dots = inside ? v->ram[place(v, sets + set + what * size + v->scan)] : 0;
			if (colored) {
				dots = color & COLORS_BLINK && off ? 0 : dots;
				dots = color & COLORS_UNDERLINE && v->scan == (r[UNDERLINE] & 31) ? 0xFF : dots;
				reverse ^= (color & COLORS_REVERSE) != 0;
			}
			reverse ^= onCursor && ((v->text + n) & 0xFFFF) == cursor;
		}
		if (reverse) {
			dots ^= 0xFF;
		}
		for (unsigned d = skip; d < all && x < end; d++) {
			// (Past its eight it has the last one again, or the background)
			bool const on = d < visible && d < 8 ? dots >> (7 - d) & 1 : across & ACROSS_REPEATS ? dots >> (visible < 8 ? 8 - visible : 0) & 1 : reverse;
			for (unsigned e = 0; e < each && x < end; e++) {
				to[x++] = (uint8_t) (on ? front : back);
			}
		}
		skip = 0;
	}
}

static void lineOver(struct Vdc* v, uint8_t* picture) {
	const uint8_t* const r = v->reg;
	unsigned const each = dotsEach(v) * width(v), all = r[ACROSS] + 1u;
	if (picture && v->sync < VDC_LINES) {
		uint8_t* const line = picture + (size_t) v->sync * VDC_DOTS;
		// The display starts as long after the pulse as is left of the line from there
		unsigned const pulse = r[SYNC_ACROSS] < all ? r[SYNC_ACROSS] : all - 1, from = (all - pulse) * each;
		memset(line, r[MODE] & MODE_REVERSE ? r[PLAIN] >> 4 : r[PLAIN] & 15, VDC_DOTS);
		if (v->left && from < VDC_DOTS) {
			draw(v, line + from, VDC_DOTS - from);
		}
	}
	v->sync += v->sync < 0xFFFF;
	if (v->left) {
		v->left--;
		bool const over = v->scan >= (r[HEIGHT] & 31);
		unsigned const step = r[SHOWN_ACROSS] + r[SKIPS];
		v->text = (uint16_t) (v->text + (over || r[MODE_ACROSS] & ACROSS_BITMAP ? step : 0));
		v->colors = (uint16_t) (v->colors + (over ? step : 0));
		v->scan = (uint8_t) (over ? 0 : v->scan + 1);
	}
	v->line++;
	if (v->extra ? v->line >= (r[ADJUST] & 31) : v->line >= linesARow(v)) {
		bool const last = v->extra || v->row >= r[DOWN];
		v->line = 0;
		if (last && !v->extra && r[ADJUST] & 31) {
			v->extra = 1;
			v->row++;
		} else if (last) {
			newFrame(v);
		} else {
			v->row++;
		}
		// (The register counts from 1)
		if (!v->extra && v->row + 1u == r[SYNC_DOWN]) {
			v->sync = 0;
		}
	}
}

void vdcRun(struct Vdc* v, uint32_t cycles, uint32_t hz, uint8_t* picture) {
	uint64_t const all = (uint64_t) cycles * VDC_HZ + v->part;
	v->dots += (uint32_t) (all / hz);
	v->part = all % hz;
	for (;;) {
		uint32_t const line = (v->reg[ACROSS] + 1u) * width(v) * dotsEach(v);
		if (v->dots < line) {
			return;
		}
		v->dots -= line;
		lineOver(v, picture);
	}
}

struct VdcShown vdcShown(const struct Vdc* v) {
	const uint8_t* const r = v->reg;
	unsigned const each = dotsEach(v) * width(v), all = r[ACROSS] + 1u, pulse = r[SYNC_ACROSS] < all ? r[SYNC_ACROSS] : all - 1;
	unsigned const rows = r[DOWN] + 1u, sync = r[SYNC_DOWN] && r[SYNC_DOWN] <= rows ? r[SYNC_DOWN] - 1u : rows - 1;
	return (struct VdcShown) { .x = (all - pulse) * each, .y = (rows - sync) * linesARow(v) + (r[ADJUST] & 31), .width = r[SHOWN_ACROSS] * each,
		.height = r[SHOWN_DOWN] * linesARow(v), .lines = rows * linesARow(v) + (r[ADJUST] & 31) };
}

uint8_t vdcRead(struct Vdc* v, unsigned a) {
	if (!(a & 1)) {
		// (It's always ready: how long the memory takes isn't kept)
		return (uint8_t) (STATUS_READY | (v->left ? 0 : STATUS_BLANK) | STATUS_VERSION);
	}
	if (v->at == DATA) {
		unsigned const at = pair(v, UPDATE);
		setPair(v, UPDATE, at + 1);
		return v->ram[place(v, at)];
	}
	// (The bits that aren't there read as 1)
	static const uint8_t none[VDC_REGS] = { [ADJUST] = 0xE0, [8] = 0xFC, [HEIGHT] = 0xE0, [CURSOR_TOP] = 0x80, [CURSOR_END] = 0xE0, [SHOWN_HEIGHT] = 0xE0, [MEMORY] = 0x0F,
		[UNDERLINE] = 0xE0, [36] = 0xF0 };
	return v->at < VDC_REGS ? v->reg[v->at] | none[v->at] : 0xFF;
}

void vdcWrite(struct Vdc* v, unsigned a, uint8_t value) {
	if (!(a & 1)) {
		v->at = value & 63;
		return;
	}
	if (v->at >= VDC_REGS) {
		return;
	}
	v->reg[v->at] = value;
	if (v->at == DATA) {
		unsigned const at = pair(v, UPDATE);
		v->ram[place(v, at)] = value;
		setPair(v, UPDATE, at + 1);
	} else if (v->at == COUNT) {
		// As many bytes more, copied from elsewhere in its memory or all the one that was written last
		bool const copies = v->reg[MODE] & MODE_COPIES;
		unsigned to = pair(v, UPDATE), from = pair(v, FROM);
		for (unsigned n = value ? value : 256; n; n--) {
			v->reg[DATA] = copies ? v->ram[place(v, from++)] : v->reg[DATA];
			v->ram[place(v, to++)] = v->reg[DATA];
		}
		setPair(v, UPDATE, to);
		if (copies) {
			setPair(v, FROM, from);
		}
	}
}

void vdcLoaded(struct Vdc* v) {
	v->at &= 63, v->big = v->big != 0, v->extra = v->extra != 0, v->scan &= 31;
	v->row &= 0x1FF, v->line &= 31;
	v->dots = v->dots < 0x2000 * 2 ? v->dots : 0;
	v->part = v->part < 100000000 ? v->part : 0;
	v->left = v->left < 0x2000 ? v->left : 0;
}
