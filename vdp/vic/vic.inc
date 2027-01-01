/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The VIC's workings (vic.h has its state), from Commodore's VIC-20 Programmer's Reference Guide and Marko Makela's measurements of a 6560-101
// and a 6561-101 ("MOS 6560/6561 VIC-I Video Interface Circuit documentation", revision 1.2). Included by each machine after it defines:
//   VIC_NAME(x)        a prefix for the functions made here (e.g. vic##x)
//   VIC_BUS            the type passed through to the bus (the machine)
//   VIC_RD(m, a)       what's at address a of the chip's 16 KB
//   VIC_COLOR(m, a)    the color RAM's four bits at a (0 to 3FF)
//   VIC_ROW(m, row)    the picture's row (0 the first that shows) of VIC_DOTS_MOST bytes, or NULL if it isn't wanted
//   VIC_SOUND(m, v)    a sample, one each VIC_SAMPLE_CYCLES cycles
// and gets VIC_NAME(Cycle)(m, v), VIC_NAME(Read)(v, r), VIC_NAME(Write)(v, r, value), VIC_NAME(Pen)(v), VIC_NAME(Power)(v, model) and
// VIC_NAME(Loaded)(v, model), after a save state is put back.
//
// A line has 65 or 71 cycles of four dots. The chip has the bus in the first half of each, so it never holds the processor: from the cycle the
// origin's X says, it reads a character and its color, then its dots, for each column, on every line of the text.

#include <string.h>

enum { VIC_IDLE, VIC_CHARACTER, VIC_PATTERN };

static inline unsigned VIC_NAME(Matrix)(const struct Vic* v) {
	return (unsigned) (v->reg[5] & 0xF0) << 6 | (unsigned) (v->reg[2] & 0x80) << 2;
}

static inline unsigned VIC_NAME(ColumnsMost)(const struct Vic* v) { return v->model == VIC_6560 ? 31 : 32; }

static void VIC_NAME(NewLine)(struct Vic* v) {
	bool const tall = v->reg[3] & 1;
	if (v->rows && ++v->rowLine >= (tall ? 16 : 8)) {
		v->rowLine = 0;
		v->from = (uint16_t) (v->from + v->column);
		if (++v->row >= (v->reg[3] >> 1 & 63)) {
			v->rows = 0, v->ended = 1;
		}
	}
	v->reading = VIC_IDLE, v->lineDone = 0, v->column = 0;
	// (Interlaced, the 6560's two fields have 525 lines between them)
	unsigned const lines = vicLines((enum VicModel) v->model) + (v->model == VIC_6560 && v->reg[0] & 0x80 ? 1u + v->field : 0);
	if (++v->line >= lines) {
		v->line = 0, v->frame = 1, v->field ^= 1;
		v->rows = v->ended = v->row = v->rowLine = 0;
		v->from = 0;
		v->penDone = 0;
	}
	if (!v->rows && !v->ended && v->line >> 1 == v->reg[1]) {
		v->rows = (v->reg[3] >> 1 & 63) != 0;
	}
}

static inline void VIC_NAME(Dots)(VIC_BUS* m, struct Vic* v) {
	unsigned const first = v->model == VIC_6560 ? 3 : 7, all = vicDots((enum VicModel) v->model) / 4;
	unsigned const at = v->cycle - first;
	uint8_t const screen = v->reg[15] >> 4, border = v->reg[15] & 7;
	if (at < all && v->line >= VIC_FIRST_LINE && v->line < VIC_FIRST_LINE + VIC_ROWS_MOST) {
		uint8_t* const row = VIC_ROW(m, v->line - VIC_FIRST_LINE);
		if (row) {
			uint8_t* const out = row + 4 * at;
			if (!v->left) {
				out[0] = out[1] = out[2] = out[3] = border;
			} else if (v->dotsColor & 8) {
				uint8_t const colors[4] = { screen, border, v->dotsColor & 7, v->reg[14] >> 4 };
				out[0] = out[1] = colors[v->dots >> 6];
				out[2] = out[3] = colors[v->dots >> 4 & 3];
			} else {
				bool const turned = !(v->reg[15] & 8);
				uint8_t const on = turned ? screen : v->dotsColor, off = turned ? v->dotsColor : screen;
				for (unsigned n = 0; n < 4; n++) {
					out[n] = v->dots << n & 0x80 ? on : off;
				}
			}
		}
	}
	if (v->left) {
		v->left--;
		v->dots = (uint8_t) (v->dots << 4);
	}
}

static void VIC_NAME(Sample)(VIC_BUS* m, struct Vic* v) {
	// What's behind the chip: a low-pass of some 5 kHz, and a capacitor that takes the steady part away
	int32_t const in = (int32_t) v->sum * (24576 / (4 * 15 * VIC_SAMPLE_CYCLES) * 16);
	v->sum = 0;
	v->low += (in - v->low) / 2;
	v->high += (v->low - v->high) / 512;
	int32_t const out = (v->low - v->high) / 16;
	VIC_SOUND(m, (int16_t) (out > 32767 ? 32767 : out < -32768 ? -32768 : out));
}

// A voice's register goes round at the clock by 16, 8, 4 or 2, by 128 less its frequency's value; 127 is as 128 would be, the longest
static inline void VIC_NAME(Voices)(VIC_BUS* m, struct Vic* v) {
	v->prescale++;
	for (unsigned n = 0; n < 4; n++) {
		struct VicVoice* const s = &v->voice[n];
		if (v->prescale & ((16u >> n) - 1) || s->count--) {
			continue;
		}
		uint8_t const r = v->reg[10 + n];
		s->count = (uint8_t) (127 - ((r + 1) & 127));
		bool const on = r & 0x80;
		if (n == 3) {
			unsigned const bit = (v->noise >> 3 ^ v->noise >> 12 ^ v->noise >> 14 ^ v->noise >> 15) & 1;
			bool const was = v->noise & 1;
			v->noise = (uint16_t) (v->noise << 1 | !(bit && on));
			if (was || !(v->noise & 1)) {
				continue;
			}
		}
		s->shift = (uint8_t) (s->shift << 1 | (!(s->shift & 0x80) && on));
	}
	v->sum = (uint16_t) (v->sum + ((v->voice[0].shift & 1) + (v->voice[1].shift & 1) + (v->voice[2].shift & 1) + (v->voice[3].shift & 1)) * (v->reg[14] & 15));
	if (++v->sampleAt >= VIC_SAMPLE_CYCLES) {
		v->sampleAt = 0;
		VIC_NAME(Sample)(m, v);
	}
}

static inline void VIC_NAME(Cycle)(VIC_BUS* m, struct Vic* v) {
	if (++v->cycle >= vicCycles((enum VicModel) v->model)) {
		v->cycle = 0;
		VIC_NAME(NewLine)(v);
	}
	VIC_NAME(Dots)(m, v);
	unsigned address = 0x1C;
	unsigned columns = v->reg[2] & 0x7F;
	columns = columns > VIC_NAME(ColumnsMost)(v) ? VIC_NAME(ColumnsMost)(v) : columns;
	if (v->rows && !v->reading && !v->lineDone && v->cycle == (v->reg[0] & 0x7F) && columns) {
		v->reading = VIC_CHARACTER;
	}
	if (v->reading == VIC_CHARACTER) {
		address = (VIC_NAME(Matrix)(v) + v->from + v->column) & 0x3FFF;
		v->bus = v->code = VIC_RD(m, address);
		v->color = VIC_COLOR(m, address & 0x3FF) & 15;
		v->reading = VIC_PATTERN;
	} else if (v->reading == VIC_PATTERN) {
		address = ((v->reg[5] & 15u) << 10) + v->code * (v->reg[3] & 1 ? 16u : 8u) + v->rowLine;
		v->bus = v->dots = VIC_RD(m, address & 0x3FFF);
		v->dotsColor = v->color, v->left = 2;
		v->reading = VIC_CHARACTER;
		if (++v->column >= columns) {
			v->reading = VIC_IDLE, v->lineDone = 1;
		}
	} else {
		v->bus = VIC_RD(m, address);
	}
	VIC_NAME(Voices)(m, v);
}

static uint8_t VIC_NAME(Read)(const struct Vic* v, unsigned r) {
	// (The 6560's counter goes on with the last line's number for the first half of line 0)
	enum { LATE = 33 };
	unsigned const line = v->model == VIC_6560 && !v->line && v->cycle < LATE ? vicLines(VIC_6560) - 1 : v->line;
	switch (r & 15) {
	case 3: return (uint8_t) ((v->reg[3] & 0x7F) | (line & 1) << 7);
	case 4: return (uint8_t) (line >> 1);
	case 6: return v->penX;
	case 7: return v->penY;
	case 8: return v->potX;
	case 9: return v->potY;
	default: return v->reg[r & 15];
	}
}

static void VIC_NAME(Write)(struct Vic* v, unsigned r, uint8_t value) { v->reg[r & 15] = value; }

// The light pen's line goes low: once a frame, where the beam is
static __attribute__((unused)) void VIC_NAME(Pen)(struct Vic* v) {
	if (!v->penDone) {
		v->penDone = 1;
		v->penX = (uint8_t) (v->cycle * 2);
		v->penY = (uint8_t) (v->line >> 1);
	}
}

static __attribute__((cold)) void VIC_NAME(Power)(struct Vic* v, enum VicModel model) {
	memset(v, 0, sizeof(*v));
	v->model = (uint8_t) model;
	v->potX = v->potY = 0xFF;
}

static __attribute__((cold)) void VIC_NAME(Loaded)(struct Vic* v, enum VicModel model) {
	v->model = (uint8_t) model;
	v->cycle = v->cycle < vicCycles(model) ? v->cycle : 0;
	v->line = v->line < vicLines(model) + 2 ? v->line : 0;
	v->field &= 1, v->frame = v->frame != 0, v->rows = v->rows != 0, v->ended = v->ended != 0;
	v->rowLine &= 15, v->row &= 63, v->column &= 63, v->color &= 15, v->dotsColor &= 15;
	v->reading = v->reading <= VIC_PATTERN ? v->reading : VIC_IDLE;
	v->lineDone = v->lineDone != 0, v->penDone = v->penDone != 0;
	v->left = v->left <= 2 ? v->left : 0;
	for (unsigned n = 0; n < 4; n++) {
		v->voice[n].count &= 127;
	}
	v->sampleAt = v->sampleAt < VIC_SAMPLE_CYCLES ? v->sampleAt : 0;
	enum { SUM = 60 * VIC_SAMPLE_CYCLES, LOUD = 1 << 20 };
	v->sum = v->sum <= SUM ? v->sum : 0;
	v->low = v->low > LOUD || v->low < -LOUD ? 0 : v->low;
	v->high = v->high > LOUD || v->high < -LOUD ? 0 : v->high;
}
