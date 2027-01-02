/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The TED's workings (ted.h has its state), after Commodore's data sheet for the 7360. Included by each machine after it defines:
//   TED_NAME(x)         a prefix for the functions made here (e.g. ted##x)
//   TED_BUS             the type passed through to the bus (the machine)
//   TED_RD(m, a, rom)   what the chip reads at a, from ROM or from RAM (below 8000 no ROM answers)
//   TED_ROW(m, row)     the picture's row (0 the first that shows) of TED_DOTS bytes, or NULL if it isn't wanted
//   TED_KEYS(m, v)      the keyboard's lines when v is written to the latch
//   TED_SOUND(m, v)     a sample, one each TED_SAMPLE_CYCLES of its cycles
// and gets TED_NAME(Half)(m, t), which runs four dots, TED_NAME(Single)(t) and TED_NAME(Holds)(t), which say whose those were,
// TED_NAME(Read)(t, r), TED_NAME(Write)(m, t, r, value), TED_NAME(Power)(t) and TED_NAME(Loaded)(t), after a save state is put back.
//
// The chip makes the processor's clock. That's one of the chip's own cycles (eight dots) while it reads the text's dots and refreshes the RAM in
// each one's first half, and half a one otherwise. For two lines of each row it takes the bus altogether: the line before for the colors, and the
// row's first for the characters.

#include <string.h>

enum { TED_RASTER = 2, TED_TIMER1 = 8, TED_TIMER2 = 0x10, TED_TIMER3 = 0x40, TED_SOURCES = 0x5E };
enum { TED_ON = 0x10, TED_BITMAP = 0x20, TED_EXTENDED = 0x40, TED_TALL = 8, TED_WIDE = 8, TED_MULTICOLOR = 0x10, TED_FREEZE = 0x20, TED_ALL_CODES = 0x80 };
// Lines: the last that a row may begin after, and where the text's window ends
enum { TED_LAST_FETCH = 203, TED_WINDOW_ENDS = 204 };
// Dots of the line
enum { TED_HOLDS = 400, TED_FETCHES = 432, TED_FETCHED = 296, TED_REFRESHED = 336, TED_NEXT_LINE = 376 };

static inline void TED_NAME(Irq)(struct Ted* t) { t->irq = (t->flags & t->reg[10] & TED_SOURCES) != 0; }

static inline void TED_NAME(Flag)(struct Ted* t, uint8_t flag) {
	t->flags |= flag;
	TED_NAME(Irq)(t);
}

static inline unsigned TED_NAME(Raster)(const struct Ted* t) { return (t->reg[10] & 1u) << 8 | t->reg[11]; }

// Whether the processor has one of the chip's cycles to itself rather than half a one
static inline bool TED_NAME(Single)(const struct Ted* t) {
	unsigned const d = t->dot;
	return t->reg[19] & 2 || t->reg[7] & TED_FREEZE || (d >= TED_FETCHED && d < TED_REFRESHED)
		|| (t->window && t->reg[6] & TED_ON && (d < TED_REFRESHED || d >= TED_HOLDS));
}

// Whether the chip has the bus to itself. (The processor ends its writes first, and has three cycles for that)
static inline bool TED_NAME(Holds)(const struct Ted* t) { return t->dma && (t->dot >= TED_HOLDS || t->dot < TED_FETCHED); }

static void TED_NAME(Timers)(struct Ted* t) {
	static const uint8_t flags[3] = { TED_TIMER1, TED_TIMER2, TED_TIMER3 };
	for (unsigned n = 0; n < 3; n++) {
		if (!(t->timerStops >> n & 1) && !--t->timer[n]) {
			t->timer[n] = n ? 0 : t->reload;
			TED_NAME(Flag)(t, flags[n]);
		}
	}
}

// Each voice turns over every four times 1024 less its number. The noise moves on as the second one does; the data sheet has no more of it than
// that it starts from ones, so this is the longest that eight bits make
static void TED_NAME(Voices)(TED_BUS* m, struct Ted* t) {
	uint8_t const r = t->reg[17];
	if (!(++t->part & 3)) {
		unsigned const from[2] = { (t->reg[18] & 3u) << 8 | t->reg[14], (t->reg[16] & 3u) << 8 | t->reg[15] };
		for (unsigned n = 0; n < 2; n++) {
			if (r & 0x80) {
				t->count[n] = (uint16_t) from[n], t->high[n] = 1, t->noise = 0xFF;
			} else if (++t->count[n] >= 1024) {
				t->count[n] = (uint16_t) from[n], t->high[n] ^= 1;
				if (n) {
					t->noise = (uint8_t) (t->noise << 1 | ((t->noise >> 7 ^ t->noise >> 5 ^ t->noise >> 4 ^ t->noise >> 3) & 1));
				}
			}
		}
	}
	unsigned const volume = (r & 15) > 8 ? 8 : r & 15;
	unsigned const first = r & 0x10 ? t->high[0] : 0, second = r & 0x20 ? t->high[1] : r & 0x40 ? t->noise & 1 : 0;
	t->sum = (uint16_t) (t->sum + (first + second) * volume);
	if (++t->sampleAt >= TED_SAMPLE_CYCLES) {
		// (Behind the chip: a low-pass, and a capacitor that takes the steady part away)
		int32_t const in = (int32_t) t->sum * (20480 * 16 / (2 * 8 * TED_SAMPLE_CYCLES));
		t->sampleAt = 0, t->sum = 0;
		t->low += (in - t->low) / 2;
		t->mean += (t->low - t->mean) / 1024;
		int32_t const out = (t->low - t->mean) / 16;
		TED_SOUND(m, (int16_t) (out > 32767 ? 32767 : out < -32768 ? -32768 : out));
	}
}

static void TED_NAME(NextLine)(struct Ted* t) {
	bool const ntsc = tedNtsc(t);
	t->dma = 0;
	t->across = 0;
	if (t->rows) {
		t->sub = (t->sub + 1) & 7;
	}
	if (t->line == tedLines(ntsc) - 1 || t->line >= 511) {
		t->line = 0;
		t->from = t->matrix = 0, t->sub = 7, t->rows = 0, t->wanted = 0;
		t->window = (t->reg[6] & TED_ON) != 0;
	} else {
		t->line++;
	}
	if (t->line == TED_WINDOW_ENDS) {
		t->window = t->rows = 0;
	}
	if (t->line == TED_WINDOW_ENDS + 1) {
		t->reg[31] = (uint8_t) ((t->reg[31] + 8) & 0x78);
		t->blink ^= !t->reg[31];
	}
	bool const tall = t->reg[6] & TED_TALL;
	if (t->line == (tall ? 4 : 8)) {
		t->upright = t->window && t->reg[6] & TED_ON;
	} else if (t->line == (tall ? 204 : 200)) {
		t->upright = 0;
	}
	if (t->line == tedFirstLine(ntsc) - 18) {
		t->frame = 1;
	}
	if (t->line == TED_NAME(Raster)(t)) {
		TED_NAME(Flag)(t, TED_RASTER);
	}
}

// Whether this line has the bus taken. It's looked at all along, as programs move the text to have that on a line they choose
static inline void TED_NAME(Wants)(struct Ted* t) {
	if (!t->window || !(t->reg[6] & TED_ON) || t->line > TED_LAST_FETCH + 1) {
		return;
	}
	if (t->line <= TED_LAST_FETCH && (t->line & 7) == (t->reg[6] & 7)) {
		t->dma = 1;
	} else if (t->wanted) {
		t->dma = 2;
	}
}

// A character's place: its dots are read and made into colors
static void TED_NAME(Cell)(TED_BUS* m, struct Ted* t, unsigned n) {
	uint8_t const mode = t->reg[6], more = t->reg[7], color = t->colors[n], code = t->codes[n];
	bool const multi = more & TED_MULTICOLOR;
	unsigned a;
	if (mode & TED_BITMAP) {
		a = (t->reg[18] & 0x38u) << 10 | (t->at & 1023u) << 3 | t->sub;
	} else {
		unsigned const all = more & TED_ALL_CODES, base = all ? t->reg[19] & 0xF8 : t->reg[19] & 0xFC;
		a = base << 8 | (mode & TED_EXTENDED ? code & 63u : all ? code : code & 127u) << 3 | t->sub;
	}
	uint8_t dots = t->bus = TED_RD(m, a & 0xFFFF, t->reg[18] & 4);
	uint8_t is[4] = { 128 + 21, 128 + 22, 128 + 23, color & 0x7F };
	bool pairs = false;
	if (mode & TED_EXTENDED) {
		is[0] = (uint8_t) (128 + 21 + (code >> 6));
		if (multi || mode & TED_BITMAP) {
			is[0] = is[1] = is[2] = is[3] = 0;  // (no mode there: black)
		}
	} else if (mode & TED_BITMAP) {
		pairs = multi;
		is[1] = (uint8_t) ((color & 7) << 4 | code >> 4);
		is[2] = (uint8_t) ((color & 0x70) | (code & 15));
		is[3] = multi ? 128 + 22 : is[1];
		is[0] = multi ? is[0] : is[2];
	} else if (multi) {
		pairs = color & 8;
		is[3] = color & 0x77;
	} else {
		if (color & 0x80 && t->blink) {
			dots = 0;
		}
		bool const cursor = t->at == ((t->reg[12] & 3u) << 8 | t->reg[13]) && t->blink;
		dots ^= (code & 0x80 && !(more & TED_ALL_CODES)) != cursor ? 0xFF : 0;
	}
	uint8_t* const out = t->line8 + (TED_TEXT - TED_FIRST_DOT) + 8 * n + (more & 7);
	if (pairs) {
		for (unsigned i = 0; i < 4; i++) {
			out[2 * i] = out[2 * i + 1] = is[dots >> (6 - 2 * i) & 3];
		}
	} else {
		for (unsigned i = 0; i < 8; i++) {
			out[i] = is[dots << i & 0x80 ? 3 : 0];
		}
	}
}

static inline void TED_NAME(Fetch)(TED_BUS* m, struct Ted* t, unsigned n, bool second) {
	if (second) {
		unsigned const a = (t->reg[20] & 0xF8u) << 8 | ((t->matrix + n) & 1023u);
		bool const rom = t->rom && a >= 0x8000;  // (as the processor has it)
		if (t->dma == 1) {
			t->nextColors[n] = t->bus = TED_RD(m, a, rom);
		} else if (t->dma == 2) {
			t->codes[n] = t->bus = TED_RD(m, a | 0x400, rom);
			t->colors[n] = t->nextColors[n];
			TED_NAME(Cell)(m, t, n);
			t->at++;
		}
	} else if (t->rows && t->dma != 2) {
		TED_NAME(Cell)(m, t, n);
		t->at++;
	}
}

// What the four dots before t->dot were
static inline void TED_NAME(Show)(TED_BUS* m, struct Ted* t) {
	unsigned const x = (t->dot >= TED_FIRST_DOT ? t->dot : t->dot + TED_LINE_DOTS) - TED_FIRST_DOT;
	if (x >= TED_DOTS) {
		return;
	}
	bool const ntsc = tedNtsc(t);
	unsigned const lines = tedLines(ntsc), y = (t->line + lines - tedFirstLine(ntsc)) % lines;
	uint8_t* const row = y < TED_ROWS_MOST ? TED_ROW(m, y) : NULL;
	// (The border opens and closes at dots that are all the last of a four)
	bool const wide = t->reg[7] & TED_WIDE, was = t->across;
	enum { OPENS = TED_TEXT - TED_FIRST_DOT - 3, CLOSES = OPENS + 320 };
	if (x == (wide ? OPENS : OPENS + 8)) {
		t->across = 1;
	} else if (x == (wide ? CLOSES : CLOSES - 8)) {
		t->across = 0;
	}
	if (row) {
		uint8_t const border = t->reg[25] & 0x7F;
		for (unsigned i = 0; i < 4; i++) {
			uint8_t const c = t->line8[x + i];
			row[x + i] = t->upright && (i == 3 ? t->across : was) ? c & 0x80 ? t->reg[c & 31] & 0x7F : c : border;
		}
	}
	memset(t->line8 + x, 128 + 21, 4);
}

static inline void TED_NAME(Half)(TED_BUS* m, struct Ted* t) {
	TED_NAME(Show)(m, t);
	bool const second = t->dot & 4;
	if (!(t->reg[7] & TED_FREEZE)) {
		t->dot = (uint16_t) (t->dot + 4 < TED_LINE_DOTS ? t->dot + 4 : 0);
		if (second) {
			TED_NAME(Timers)(t);
		}
	}
	if (second) {
		TED_NAME(Voices)(m, t);
	}
	unsigned const d = t->dot;
	if (d >= TED_HOLDS || d < TED_FETCHED) {
		if (d <= TED_FETCHES && d >= TED_HOLDS && !t->dma) {
			TED_NAME(Wants)(t);
		}
		if (d == TED_HOLDS) {
			t->at = t->from;
			if (t->dma == 2 && !t->rows) {
				t->rows = 1, t->sub = 0;
			}
		}
		if (d >= TED_FETCHES || d < TED_FETCHED) {
			TED_NAME(Fetch)(m, t, (d >= TED_FETCHES ? d - TED_FETCHES : d + TED_LINE_DOTS - TED_FETCHES) >> 3, d & 4);
		}
	} else if (d == TED_FETCHED) {
		if (t->dma) {
			t->wanted = t->dma == 1;
		}
		if (t->rows && t->sub == 6) {
			t->matrix = (t->matrix + 40) & 1023;
		}
		if (t->rows && t->sub == 7) {
			t->from = t->at & 1023;
		}
	} else if (d == TED_NEXT_LINE) {
		TED_NAME(NextLine)(t);
	}
}

static uint8_t TED_NAME(Read)(const struct Ted* t, unsigned r) {
	r &= TED_REGS - 1;
	if (r < 6) {
		return (uint8_t) (t->timer[r >> 1] >> (r & 1 ? 8 : 0));
	}
	switch (r) {
	case 8: return t->keys;
	case 9: return (uint8_t) (t->flags | 0x21 | (t->irq ? 0x80 : 0));
	case 10: return t->reg[10] | 0xA0;
	case 12: case 16: return t->reg[r] | 0xFC;
	case 18: return t->reg[18] | 0xC0;
	case 19: return (uint8_t) ((t->reg[19] & 0xFE) | (t->rom != 0));
	case 20: return t->reg[20] | 7;
	case 21: case 22: case 23: case 24: case 25: return t->reg[r] | 0x80;
	case 26: return (uint8_t) (0xFC | t->from >> 8);
	case 27: return (uint8_t) t->from;
	case 28: return (uint8_t) (0xFE | t->line >> 8);
	case 29: return (uint8_t) t->line;
	case 30: return (uint8_t) (t->dot >> 1);
	case 31: return (uint8_t) (0x80 | t->reg[31] | t->sub);
	default: return t->reg[r];
	}
}

static void TED_NAME(Write)(TED_BUS* m, struct Ted* t, unsigned r, uint8_t v) {
	r &= TED_REGS - 1;
	if (r < 6) {
		unsigned const n = r >> 1;
		uint16_t* const to = n ? &t->timer[n] : &t->reload;
		*to = (uint16_t) (r & 1 ? (*to & 0xFF) | v << 8 : (*to & 0xFF00) | v);
		t->timer[0] = n ? t->timer[0] : t->reload;
		t->timerStops = (uint8_t) (r & 1 ? t->timerStops & ~(1u << n) : t->timerStops | 1u << n);
		return;
	}
	unsigned const raster = TED_NAME(Raster)(t);
	switch (r) {
	case 8: t->keys = TED_KEYS(m, v); return;
	case 9: t->flags &= (uint8_t) ~v; TED_NAME(Irq)(t); return;
	case 26: t->from = (uint16_t) ((t->from & 0xFF) | (v & 3) << 8); return;
	case 27: t->from = (uint16_t) ((t->from & 0x300) | v); return;
	case 28: t->line = (uint16_t) ((t->line & 0xFF) | (v & 1) << 8); return;
	case 29: t->line = (uint16_t) ((t->line & 0x100) | v); return;
	case 30: {
		// (Written turned over, and only to a whole cycle)
		unsigned const to = ((uint8_t) ~v * 2u & ~7u) | (t->dot & 4u);
		t->dot = (uint16_t) (to < TED_LINE_DOTS ? to : to - TED_LINE_DOTS);
		return;
	}
	case 31: t->reg[31] = v & 0x78, t->sub = v & 7; return;
	default: t->reg[r] = v;
	}
	if (r == 10 || r == 11) {
		if (TED_NAME(Raster)(t) != raster && t->line == TED_NAME(Raster)(t)) {
			t->flags |= TED_RASTER;
		}
		TED_NAME(Irq)(t);
	}
}

static __attribute__((cold)) void TED_NAME(Power)(struct Ted* t) {
	memset(t, 0, sizeof(*t));
	t->keys = 0xFF, t->rom = 1, t->sub = 7, t->noise = 0xFF;
	t->timerStops = 7;
	memset(t->line8, 128 + 21, sizeof(t->line8));
}

static __attribute__((cold)) void TED_NAME(Loaded)(struct Ted* t) {
	t->dot = t->dot < TED_LINE_DOTS ? t->dot & ~3 : 0;
	t->line &= 511;
	t->sub &= 7, t->from &= 1023, t->matrix &= 1023, t->dma = t->dma <= 2 ? t->dma : 0;
	t->reg[31] &= 0x78;
	t->across = t->across != 0, t->upright = t->upright != 0, t->rom = t->rom != 0;
	t->high[0] &= 1, t->high[1] &= 1, t->count[0] &= 1023, t->count[1] &= 1023, t->timerStops &= 7;
	t->sampleAt = t->sampleAt < TED_SAMPLE_CYCLES ? t->sampleAt : 0;
	enum { SUM = 16 * TED_SAMPLE_CYCLES, LOUD = 1 << 20 };
	t->sum = t->sum <= SUM ? t->sum : 0;
	t->low = t->low > LOUD || t->low < -LOUD ? 0 : t->low;
	t->mean = t->mean > LOUD || t->mean < -LOUD ? 0 : t->mean;
	TED_NAME(Irq)(t);
}
