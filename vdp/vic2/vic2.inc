/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The VIC-II, a cycle at a time, after MOS's 6567 data sheet and Christian Bauer's measurements of the chip ("The MOS
// 6567/6569 video controller (VIC-II) and its application in the Commodore 64", 1996). Included by a machine after it
// defines:
//   VIC2_NAME(x)          a prefix for the functions made here (e.g. c64Vic##x)
//   VIC2_BUS              the type passed through to the bus (the machine)
//   VIC2_RD(m, a)         the byte the chip reads at a 14-bit address
//   VIC2_COLOR(m, a)      the color RAM's at a 10-bit one
//   VIC2_CPU(m)           what's on the CPU's bus, for the three cycles in which it still has it
//   VIC2_ROW(m, row)      where a row of the picture goes (VIC2_DOTS bytes), or NULL when it isn't wanted
//   VIC2_TEST(m)          for the C128's 8564 and 8566 only: whether the test bit of D030 is set
// and gets VIC2_NAME(Power), VIC2_NAME(Reset), VIC2_NAME(Cycle), which runs one cycle up to just before the CPU's
// access in it, VIC2_NAME(Read) and VIC2_NAME(Write) for that access, VIC2_NAME(Pen) for the LP pin going low, and
// VIC2_NAME(Loaded) to call after a save state is put back.
//
// A cycle's eight dots are drawn when the next one starts, for they begin where the CPU's half of it does: a register
// written in it counts from the first of them, or the second for a color. What the chip reads in a cycle is shown in the
// next.

#include <string.h>

// The dots into a cycle at which the sprites see a register written in it, and at which one stopped by its own data ends
#ifndef VIC2_SPRITE_LATE
#define VIC2_SPRITE_LATE 6
#endif
#ifndef VIC2_SPRITE_ENDS
#define VIC2_SPRITE_ENDS 2
#endif
enum { VIC2_READ_IDLE, VIC2_READ_REFRESH, VIC2_READ_POINTER = 8, VIC2_READ_SPRITE = 16 };

static void VIC2_NAME(Timing)(struct Vic2* v) {
	unsigned const cycles = vic2Cycles((enum Vic2Model) v->model);
	unsigned const first = vic2SpriteCycle((enum Vic2Model) v->model);
	memset(v->holds, 0, sizeof(v->holds));
	memset(v->reads, VIC2_READ_IDLE, sizeof(v->reads));
	for (unsigned n = 0; n < 8; n++) {
		unsigned const at = first + 2 * n - 1;
		v->reads[at % cycles + 1] = (uint8_t) (VIC2_READ_POINTER + n);
		v->reads[(at + 1) % cycles + 1] = (uint8_t) (VIC2_READ_SPRITE + n);
		// (BA falls three cycles before the chip needs the CPU's half of one)
		for (unsigned i = 0; i < 5; i++) {
			v->holds[(at - 3 + i) % cycles + 1] |= (uint8_t) (1 << n);
		}
	}
	for (unsigned c = 11; c < 16; c++) {
		v->reads[c] = VIC2_READ_REFRESH;
	}
	// The dots drawn for cycle 14 are 0 to 7. A line of 65 cycles has eight more than the counter's 512, which stands
	// still for them; one of 63 starts over after 503.
	for (unsigned c = 1; c <= cycles; c++) {
		unsigned const whole = cycles == 63 ? 504 : 512;
		v->dot[c] = (uint16_t) (c >= 14 ? 8 * (c - 14) - (cycles == 65 && c >= 64 ? 8 : 0) : whole - 8 * (14 - c));
	}
}

static void VIC2_NAME(Reset)(struct Vic2* v) {
	uint8_t const model = v->model;
	memset(v, 0, sizeof(*v));
	v->model = model;
	v->cycle = 1;
	v->borderV = v->borderSoon = v->border = 1;
	v->row = (uint16_t) (vic2Lines((enum Vic2Model) model) - vic2FirstLine((enum Vic2Model) model));
	v->advance = 0xFF;
	v->refresh = 0xFF;
	v->sees[0] = v->sees[1] = 0xFF;
	VIC2_NAME(Timing)(v);
}

static void VIC2_NAME(Power)(struct Vic2* v, enum Vic2Model model) {
	v->model = (uint8_t) model;
	VIC2_NAME(Reset)(v);
}

static inline void VIC2_NAME(Ask)(struct Vic2* v, unsigned which) {
	v->flags |= (uint8_t) which;
	v->irq = (v->flags & v->mask) != 0;
}

// --- Drawing. A cycle's dots are the bytes of a 64-bit word, the first the lowest.

#define VIC2_ALL(color) ((color) * UINT64_C(0x0101010101010101))

// FF for each 1 of a byte, the first dot its top bit
static inline uint64_t VIC2_NAME(Spread)(unsigned bits) {
	uint64_t const each = VIC2_ALL((uint64_t) bits) & UINT64_C(0x0102040810204080);
	return ((each + VIC2_ALL(UINT64_C(0x7F))) >> 7 & VIC2_ALL(UINT64_C(1))) * 0xFF;
}

// The mode the registers ask for: 1 for a bitmap, 2 for extended color, 4 for multicolor
static inline unsigned VIC2_NAME(Mode)(const uint8_t* r) { return (r[0x11] >> 5 & 3u) | (r[0x16] >> 2 & 4u); }

// How many dots into a cycle a mode bit that's written in it counts, when it's cleared and when it's set
#ifndef VIC2_MODE_LATE
static const uint8_t VIC2_NAME(ModeLate)[2][3] = { { 5, 6, 4 }, { 4, 4, 6 } };
#define VIC2_MODE_LATE VIC2_NAME(ModeLate)
#endif
#ifndef VIC2_SCROLL_LATE
#define VIC2_SCROLL_LATE 8  // (the scroll, not until the next)
#endif

// A column's dots with the colors of the registers r, and which of them are foreground
static inline uint64_t VIC2_NAME(Column)(const uint8_t* r, unsigned mode, const struct Vic2Column* c, uint64_t* front) {
	unsigned const high = c->matrix >> 4, low = c->matrix & 15, color = c->color & 15;
	if (!(mode & 4) || (mode == 4 && !(color & 8))) {
		uint64_t const ones = VIC2_NAME(Spread)(c->dots);
		*front = ones;
		uint64_t back, on;
		switch (mode) {
		case 0: back = r[0x21], on = color; break;
		case 4: back = r[0x21], on = color & 7; break;
		case 1: back = low, on = high; break;
		case 2: back = r[0x21 + (c->matrix >> 6)], on = color; break;
		default: back = on = 0; break;  // (two modes at once are black)
		}
		return (VIC2_ALL(back) & ~ones) | (VIC2_ALL(on) & ones);
	}
	unsigned const dots = c->dots;
	uint64_t const upper = VIC2_NAME(Spread)((dots & 0xAA) | (dots & 0xAA) >> 1), lower = VIC2_NAME(Spread)((dots & 0x55) | (dots & 0x55) << 1);
	*front = upper;
	uint64_t color0 = r[0x21], color1, color2, color3;
	if (mode == 4) {
		color1 = r[0x22], color2 = r[0x23], color3 = color & 7;
	} else if (mode == 5) {
		color1 = high, color2 = low, color3 = color;
	} else {
		color0 = color1 = color2 = color3 = 0;
	}
	return (VIC2_ALL(color0) & ~upper & ~lower) | (VIC2_ALL(color1) & ~upper & lower) | (VIC2_ALL(color2) & upper & ~lower) |
		(VIC2_ALL(color3) & upper & lower);
}

// A cycle's dots: a column begins at the one the scroll says, and until then the one before goes on from where it was
static inline uint64_t VIC2_NAME(Graphics)(struct Vic2* v, const uint8_t* r, uint64_t* front) {
	unsigned const mode = VIC2_NAME(Mode)(r), scroll = r[0x16] & 7;
	uint64_t const now = VIC2_NAME(Column)(r, mode, &v->shown, front);
	if (scroll) {
		uint64_t lastFront;
		uint64_t const last = VIC2_NAME(Column)(r, mode, &v->last, &lastFront);
		// (With its background when it's over)
		uint64_t const keep = UINT64_MAX >> (64 - 8 * scroll);
		if (__builtin_expect(v->at + scroll <= 8, 1)) {
			*front = *front << (8 * scroll) | (lastFront >> (8 * v->at) & keep);
			uint64_t const dots = now << (8 * scroll) | (last >> (8 * v->at) & keep);
			v->last = v->shown;
			v->at = (uint8_t) (8 - scroll);
			return dots;
		}
		struct Vic2Column const none = { 0, v->last.matrix, v->last.color };
		uint64_t const end = v->at < 8 ? UINT64_MAX >> (8 * v->at) : 0;
		uint64_t noFront;
		uint64_t const after = VIC2_NAME(Column)(r, mode, &none, &noFront);
		uint64_t const goes = v->at < 8 ? last >> (8 * v->at) : 0;
		*front = *front << (8 * scroll) | ((v->at < 8 ? lastFront >> (8 * v->at) : 0) & keep);
		uint64_t const dots = now << (8 * scroll) | (((goes & end) | (after & ~end)) & keep);
		v->last = v->shown;
		v->at = (uint8_t) (8 - scroll);
		return dots;
	}
	v->last = v->shown;
	v->at = 8;
	return now;
}

// The same in a cycle that has written a register, dot by dot
static __attribute__((noinline)) uint64_t VIC2_NAME(Change)(struct Vic2* v, uint64_t* front) {
	unsigned const old = VIC2_NAME(Mode)(v->old), mode = VIC2_NAME(Mode)(v->reg);
	uint64_t dots = 0;
	*front = 0;
	for (unsigned i = 0; i < 8; i++) {
		if (i == ((i >= VIC2_SCROLL_LATE ? v->reg : v->old)[0x16] & 7u)) {
			v->last = v->shown;
			v->at = 0;
		}
		unsigned now = 0;
		for (unsigned b = 0; b < 3; b++) {
			now |= (i >= VIC2_MODE_LATE[mode >> b & 1][b] ? mode : old) & 1u << b;
		}
		struct Vic2Column c = v->last;
		c.dots = v->at < 8 ? c.dots : 0;
		uint64_t ahead;
		// (A color counts from the second dot)
		uint64_t const word = VIC2_NAME(Column)(i ? v->reg : v->old, now, &c, &ahead);
		unsigned const from = 8 * (v->at & 7);
		dots |= (word >> from & 0xFF) << (8 * i);
		*front |= (ahead >> from & 0xFF) << (8 * i);
		v->at += v->at < 8;
	}
	return dots;
}

// A cycle whose graphics nobody sees: where the columns begin goes on just the same
static inline void VIC2_NAME(Skip)(struct Vic2* v) {
	unsigned const scroll = v->reg[0x16] & 7;
	if (v->written && (v->old[0x16] & 7) != scroll) {
		uint64_t front;
		VIC2_NAME(Change)(v, &front);
		return;
	}
	v->last = v->shown;
	v->at = (uint8_t) (8 - scroll);
}

// Eight bytes of FF or 0 as eight bits, the first dot the lowest
static inline unsigned VIC2_NAME(Gather)(uint64_t bytes) {
	return (unsigned) ((bytes & UINT64_C(0x8040201008040201)) * UINT64_C(0x0101010101010101) >> 56);
}

// What the sprites show at a cycle's dots, before it's known what is in front of what
struct VIC2_NAME(Shown) {
	uint8_t color[8], from[8];  // the sprite nearest the front at each dot
	uint8_t covers[8];          // each one's dots, the first the lowest bit
};

// One sprite's dots from first up to end, with the registers r
static void VIC2_NAME(Sprite)(struct Vic2* v, unsigned n, unsigned first, unsigned end, const uint8_t* r, struct VIC2_NAME(Shown)* to) {
	struct Vic2Sprite* const s = &v->sprite[n];
	uint8_t const bit = (uint8_t) (1 << n);
	unsigned i = first;
	// Its own data's cycles: it stands still from the first one's middle until just into the second, and is over
	unsigned const own = v->reads[v->cycle] == VIC2_READ_POINTER + n ? 1 : v->reads[v->cycle] == VIC2_READ_SPRITE + n ? 2 : 0;
	if (!(v->running & bit)) {
		if (!(v->shows & bit)) {
			return;
		}
		i = (r[2 * n] | (r[0x10] >> n & 1u) << 8) - v->dot[v->cycle];
		if (i < first || i >= end || (own == 1 && i >= 4) || (own == 2 && i < 7)) {
			return;
		}
		if (own == 2) {
			s->data = s->next;  // (what has just been read can start with the second one's last dot)
		}
		v->running |= bit;
		s->half = s->paired = s->code = 0;
	}
	unsigned const wide = r[0x1D] >> n & 1, multi = r[0x1C] >> n & 1;
	for (; i < end; i++) {
		if (own == 1 ? i >= 3 : own == 2 && i < 7) {
			if (own == 2 && i >= VIC2_SPRITE_ENDS) {
				v->running &= (uint8_t) ~bit;
				break;
			}
		} else if (!s->half) {
			// The next bit: a pair is looked at as its first one comes, and holds for its second
			if (!s->paired) {
				if (!s->data) {
					v->running &= (uint8_t) ~bit;
					break;
				}
				s->code = (uint8_t) (multi ? s->data >> 22 & 3 : s->data >> 22 & 2);
			}
		}
		if (!own || (own == 1 && i < 4)) {
			s->half = !s->half && wide;
			if (!s->half) {
				s->data = s->data << 1 & 0xFFFFFF;
				// (Which turns a dot sooner after a write than the next pair is looked at)
				s->paired = ((v->written && i < VIC2_SPRITE_LATE ? v->old : v->reg)[0x1C] >> n & 1) && !s->paired;
			}
		}
		if (s->code) {
			// (A color written in the cycle counts from the second dot)
			const uint8_t* const look = v->written && !i ? v->old : v->reg;
			to->covers[n] |= (uint8_t) (1u << i);
			to->color[i] = s->code == 1 ? look[0x25] : s->code == 2 ? look[0x27 + n] : look[0x26];
			to->from[i] = (uint8_t) n;
		}
	}
}

static uint64_t VIC2_NAME(Sprites)(struct Vic2* v, uint64_t dots, uint64_t front) {
	const uint8_t* const r = v->reg;
	struct VIC2_NAME(Shown) shown = { { 0 }, { 0 }, { 0 } };
	const uint8_t* const color = shown.color;
	const uint8_t* const from = shown.from;
	const uint8_t* const covers = shown.covers;
	unsigned any = 0, several = 0;
	for (unsigned n = 8; n--;) {
		if (!((v->shows | v->running) >> n & 1)) {
			continue;
		}
		if (v->written) {
			// (The pairs take a dot longer, and the X coordinate until the next cycle)
			uint8_t between[VIC2_REGS];
			memcpy(between, r, sizeof(between));
			between[2 * n] = v->old[2 * n], between[0x10] = v->old[0x10], between[0x1C] = v->old[0x1C];
			VIC2_NAME(Sprite)(v, n, 0, VIC2_SPRITE_LATE, v->old, &shown);
			VIC2_NAME(Sprite)(v, n, VIC2_SPRITE_LATE, 7, between, &shown);
			between[0x1C] = r[0x1C];
			VIC2_NAME(Sprite)(v, n, 7, 8, between, &shown);
		} else if (v->reads[v->cycle] == VIC2_READ_SPRITE + n) {
			VIC2_NAME(Sprite)(v, n, 0, 7, r, &shown);
			VIC2_NAME(Sprite)(v, n, 7, 8, r, &shown);
		} else {
			VIC2_NAME(Sprite)(v, n, 0, 8, r, &shown);
		}
		several |= any & covers[n];
		any |= covers[n];
	}
	if (!any) {
		return dots;
	}
	unsigned const behind = VIC2_NAME(Gather)(front);
	// (A collision register that has just been read stays clear for a cycle and a half)
	unsigned const ofSprites = several & v->sees[0], ofBackground = any & behind & v->sees[1];
	if (ofSprites) {
		uint8_t hit = 0;
		for (unsigned n = 0; n < 8; n++) {
			hit |= (uint8_t) ((covers[n] & ofSprites ? 1 : 0) << n);
		}
		if (!v->hitSprites) {
			VIC2_NAME(Ask)(v, VIC2_IRQ_SPRITES);
		}
		v->hitSprites |= hit;
	}
	if (ofBackground) {
		uint8_t hit = 0;
		for (unsigned n = 0; n < 8; n++) {
			hit |= (uint8_t) ((covers[n] & ofBackground ? 1 : 0) << n);
		}
		if (!v->hitBackground) {
			VIC2_NAME(Ask)(v, VIC2_IRQ_BACKGROUND);
		}
		v->hitBackground |= hit;
	}
	for (unsigned i = 0; i < 8; i++) {
		if (any >> i & 1 && !(behind >> i & 1 && (v->written && i < VIC2_SPRITE_LATE ? v->old : r)[0x1B] >> from[i] & 1)) {
			dots = (dots & ~(UINT64_C(0xFF) << (8 * i))) | (uint64_t) color[i] << (8 * i);
		}
	}
	return dots;
}

// The lines at which the vertical border begins and ends, which the chip compares in every cycle. It ends at once, and
// begins with the next line or at the picture's left edge.
static inline void VIC2_NAME(Vertical)(struct Vic2* v) {
	unsigned const tall = v->reg[0x11] >> 3 & 1;
	if (v->raster == (tall ? 251 : 247)) {
		v->borderSoon = 1;
	} else if (v->raster == (tall ? 51 : 55) && v->reg[0x11] & 0x10) {
		v->borderV = v->borderSoon = 0;
	}
}

static void VIC2_NAME(Draw)(VIC2_BUS* m, struct Vic2* v) {
	unsigned const cycle = v->cycle;
	const uint8_t* const r = v->reg;
	const uint8_t* const was = v->written ? v->old : r;
	// The border: from a dot of these eight on, it's as it is at the end of them
	unsigned const before = v->border;
	unsigned change = 0;
	if (cycle == 17) {
		// (The wide edge comes with the cycle's first dot, before a register written in it counts; the narrow one with its last)
		bool const wide = was[0x16] & 8;
		if (wide || !(r[0x16] & 8)) {
			v->borderV |= v->borderSoon;
			v->border = v->borderV ? v->border : 0;
			change = wide ? 0 : 7;
		}
	} else if (cycle == 55 && !(r[0x16] & 8)) {
		v->border = 1;
		change = 7;
	} else if (cycle == 57 && was[0x16] & 8) {
		v->border = 1;
	}
	uint8_t* const row = cycle - VIC2_FIRST_CYCLE < VIC2_DOTS / 8 && v->row < vic2Rows((enum Vic2Model) v->model) ? VIC2_ROW(m, v->row) : NULL;
	bool const seen = row != NULL, covered = before && v->border && !change;
	bool const sprites = v->shows | v->running;
	uint64_t const edge = VIC2_ALL((uint64_t) r[0x20]) ^ (uint64_t) (r[0x20] ^ was[0x20]);  // (the first dot in the old color)
	if (v->borderV) {
		// (No more columns begin: it's the last one's background)
		v->shown = (struct Vic2Column) { 0, v->last.matrix, v->last.color };
	}
	if ((seen && !covered) || sprites) {
		uint64_t dots, front = 0;
		dots = v->written ? VIC2_NAME(Change)(v, &front) : VIC2_NAME(Graphics)(v, r, &front);
		if (sprites) {
			dots = VIC2_NAME(Sprites)(v, dots, front);
		}
		if (seen) {
			if (before | v->border) {
				uint64_t const first = change ? UINT64_MAX >> (64 - 8 * change) : 0;
				uint64_t const under = (before ? first : 0) | (v->border ? ~first : 0);
				dots = (dots & ~under) | (edge & under);
			}
			memcpy(row + 8 * (cycle - VIC2_FIRST_CYCLE), &dots, 8);
		}
	} else {
		VIC2_NAME(Skip)(v);
		if (seen) {
			memcpy(row + 8 * (cycle - VIC2_FIRST_CYCLE), &edge, 8);
		}
	}
	if (v->reads[cycle] >= VIC2_READ_SPRITE) {
		struct Vic2Sprite* const s = &v->sprite[v->reads[cycle] & 7];
		if (!(v->running >> (v->reads[cycle] & 7) & 1)) {
			s->data = s->next;
		}
	}
	v->shown = v->column;
	v->sees[0] = v->sees[0] ? 0xFF : 0xF0, v->sees[1] = v->sees[1] ? 0xFF : 0xF0;
	v->written = 0;
}

// --- The cycles

static inline uint8_t VIC2_NAME(Fetch)(VIC2_BUS* m, struct Vic2* v, unsigned address) {
	return v->bus = VIC2_RD(m, address);
}

static void VIC2_NAME(Cycle)(VIC2_BUS* m, struct Vic2* v) {
	enum Vic2Model const model = (enum Vic2Model) v->model;
	bool const wrote = v->written;
#ifdef VIC2_TEST
	unsigned const was = v->raster;
#endif
	VIC2_NAME(Draw)(m, v);
	const uint8_t* const r = v->reg;
	unsigned c = v->cycle + 1u;
	if (c > vic2Cycles(model)) {
		c = 1;
		if (v->raster + 1u == vic2Lines(model)) {
			v->wraps = 1;
		} else {
			v->raster++;
		}
		if (++v->row == vic2Rows(model)) {
			v->frame = 1;
		} else if (v->row == vic2Lines(model)) {
			v->row = 0;
		}
	} else if (v->wraps) {
		v->wraps = 0;
		v->raster = 0;
		v->vcBase = 0;
		v->badLines = 0;
		v->refresh = 0xFF;
		v->penDone = 0;
#ifdef VIC2_TEST
	} else if (VIC2_TEST(m)) {
		// (The line counter counts cycles, and nothing else knows)
		if (v->raster + 1u == vic2Lines(model)) {
			v->wraps = 1;
		} else {
			v->raster++;
		}
#endif
	}
	v->cycle = (uint8_t) c;
#ifdef VIC2_TEST
	// (Lines left out or gone over again make a frame that's too short or too long, and the picture begins anew where the first line to show does)
	if (v->raster == vic2FirstLine(model) && was != v->raster) {
		v->frame |= v->row && v->row < vic2Rows(model);
		v->row = 0;
	}
#endif

	unsigned const raster = v->raster;
	// (Only a new line or a register can change what's compared)
	if (c <= 2 || wrote) {
		v->borderV |= c == 1 && v->borderSoon;
		VIC2_NAME(Vertical)(v);
	}
	bool const matched = raster == (r[0x12] | (r[0x11] & 0x80u) << 1);
	if (matched && !v->matched) {
		VIC2_NAME(Ask)(v, VIC2_IRQ_RASTER);
	}
	v->matched = matched;

	if (raster == 0x30 && r[0x11] & 0x10) {
		v->badLines = 1;
	}
	v->badLine = v->badLines && raster - 0x30 < 0xC8 && !((raster ^ r[0x11]) & 7);
	bool const showing = v->display;  // (what the first half of the cycle goes by)
	v->display |= v->badLine;

	switch (c) {
	case 14:
		v->vc = v->vcBase;
		v->vmli = 0;
		if (v->badLine) {
			v->rc = 0;
		}
		break;
	case 16:
		for (int n = 0; n < 8; n++) {
			struct Vic2Sprite* const s = &v->sprite[n];
			if (v->advance >> n & 1) {
				s->mcBase = s->mc;
				if (s->mcBase == 63) {
					v->dma &= (uint8_t) ~(1 << n);
				}
			}
		}
		break;
	default: break;
	}
	// The sprites whose lines begin or go on, looked for in two cycles just before the first's are read
	unsigned const sprites = vic2SpriteCycle(model);
	if (c + 3 == sprites || c + 2 == sprites) {
		for (int n = 0; n < 8; n++) {
			uint8_t const bit = (uint8_t) (1 << n);
			if (r[0x15] & bit && !(v->dma & bit) && r[2 * n + 1] == (raster & 0xFF)) {
				v->dma |= bit;
				v->sprite[n].mcBase = 0;
				v->advance |= bit;
			}
		}
		if (c + 2 == sprites) {
			v->advance ^= r[0x17];
		}
	} else if (c == sprites) {
		for (int n = 0; n < 8; n++) {
			uint8_t const bit = (uint8_t) (1 << n);
			v->sprite[n].mc = v->sprite[n].mcBase;
			if (!(v->dma & bit)) {
				v->shows &= (uint8_t) ~bit;
			} else if (r[0x15] & bit && r[2 * n + 1] == (raster & 0xFF)) {
				v->shows |= bit;
			}
		}
	}
	if (c == 58) {
		if (v->rc == 7) {
			v->vcBase = v->vc;
			v->display = v->badLine;
		}
		if (v->display) {
			v->rc = (v->rc + 1) & 7;
		}
	}

	bool const reading = v->badLine && c - 12 < 43;
	v->ba = reading || v->dma & v->holds[c];
	v->held = v->ba ? v->held + (v->held < 4) : 0;
	bool const owns = v->held > 3;  // (the CPU's half of the cycle is the chip's)

	// The first half of the cycle
	if (c - 16 < 40) {
		unsigned const extended = r[0x11] & 0x40 ? 0x39FF : 0x3FFF;
		if (showing) {
			struct Vic2Column const now = { 0, v->matrix[v->vmli], v->color[v->vmli] };
			unsigned const address = r[0x11] & 0x20 ? (r[0x18] & 8u) << 10 | (unsigned) v->vc << 3 | v->rc :
				(r[0x18] & 0x0Eu) << 10 | (unsigned) now.matrix << 3 | v->rc;
			v->column = now;
			v->column.dots = VIC2_NAME(Fetch)(m, v, address & extended);
			v->vc = (v->vc + 1) & 0x3FF;
			v->vmli = (uint8_t) (v->vmli + 1);
		} else {
			v->column = (struct Vic2Column) { VIC2_NAME(Fetch)(m, v, extended), 0, 0 };
		}
	} else {
		v->column.dots = 0;  // (its colors stay)
		unsigned const what = v->reads[c];
		if (what >= VIC2_READ_POINTER) {
			unsigned const n = what & 7;
			struct Vic2Sprite* const s = &v->sprite[n];
			bool const on = v->dma >> n & 1;
			if (what < VIC2_READ_SPRITE) {
				s->pointer = VIC2_NAME(Fetch)(m, v, (r[0x18] & 0xF0u) << 6 | 0x3F8 | n);
			} else if (on) {
				s->next = (s->next & 0xFF00FF) | (uint32_t) VIC2_NAME(Fetch)(m, v, (unsigned) s->pointer << 6 | s->mc) << 8;
				s->mc = (s->mc + 1) & 63;
			} else {
				// (It gets what's on the bus all the same: nothing, for the CPU's halves)
				s->next = 0xFF00FF | (uint32_t) VIC2_NAME(Fetch)(m, v, 0x3FFF) << 8;
			}
			// And the second
			if (on) {
				unsigned const byte = owns ? VIC2_RD(m, (unsigned) s->pointer << 6 | s->mc) : 0xFF;
				unsigned const shift = what < VIC2_READ_SPRITE ? 16 : 0;
				s->next = (s->next & ~((uint32_t) 0xFF << shift)) | (uint32_t) byte << shift;
				s->mc = (s->mc + 1) & 63;
			}
			return;
		}
		VIC2_NAME(Fetch)(m, v, what == VIC2_READ_REFRESH ? 0x3F00u | v->refresh-- : 0x3FFF);
	}
	// The second half: a bad line's characters, a cycle before each is shown
	if (v->badLine && c - 15 < 40 && v->vmli < 40) {
		v->matrix[v->vmli] = owns ? VIC2_RD(m, (r[0x18] & 0xF0u) << 6 | v->vc) : 0xFF;
		v->color[v->vmli] = owns ? VIC2_COLOR(m, v->vc) : VIC2_CPU(m) & 15;
	}
}

// --- The registers

static uint8_t VIC2_NAME(Read)(struct Vic2* v, unsigned address) {
	unsigned const a = address & 0x3F;
	switch (a) {
	case 0x11: return (uint8_t) ((v->reg[0x11] & 0x7F) | (v->raster >> 1 & 0x80));
	case 0x12: return (uint8_t) v->raster;
	case 0x13: return v->penX;
	case 0x14: return v->penY;
	case 0x16: return v->reg[0x16] | 0xC0;
	case 0x18: return v->reg[0x18] | 1;
	case 0x19: return (uint8_t) (v->flags | 0x70 | v->irq << 7);
	case 0x1A: return v->mask | 0xF0;
	case 0x1E: {
		uint8_t const hit = v->hitSprites;
		v->hitSprites = v->sees[0] = 0;
		return hit;
	}
	case 0x1F: {
		uint8_t const hit = v->hitBackground;
		v->hitBackground = v->sees[1] = 0;
		return hit;
	}
	default: return a >= VIC2_REGS ? 0xFF : a >= 0x20 ? v->reg[a] | 0xF0 : v->reg[a];
	}
}

static void VIC2_NAME(Write)(struct Vic2* v, unsigned address, uint8_t data) {
	unsigned const a = address & 0x3F;
	switch (a) {
	case 0x13: case 0x14: case 0x1E: case 0x1F: return;
	case 0x19:
		v->flags &= (uint8_t) (~data | 0xF0);
		VIC2_NAME(Ask)(v, 0);
		return;
	case 0x1A:
		v->mask = data & 15;
		VIC2_NAME(Ask)(v, 0);
		return;
	default:
		if (a >= VIC2_REGS) {
			return;
		}
		data &= a >= 0x20 ? 0x0F : 0xFF;
	}
	if (a == 0x17) {
		// A sprite no longer stretched goes on to its next line. When that's just as the chip works out where its line
		// starts, the two run into each other
		uint8_t const freed = (uint8_t) (~data & ~v->advance);
		if (v->cycle == 15) {
			for (int n = 0; n < 8; n++) {
				struct Vic2Sprite* const s = &v->sprite[n];
				if (freed >> n & 1) {
					s->mc = (uint8_t) ((0x2A & s->mcBase & s->mc) | (0x15 & (s->mcBase | s->mc)));
				}
			}
		}
		v->advance |= freed;
	}
	if (a == 0x11 && v->raster == 0x30 && data & 0x10) {
		v->badLines = 1;
	}
	if (v->reg[a] == data) {
		return;
	}
	memcpy(v->old, v->reg, sizeof(v->old));
	v->written = 1;
	v->reg[a] = data;
}

// The LP pin goes low: where the beam is, once a frame
static void VIC2_NAME(Pen)(struct Vic2* v) {
	if (!v->penDone) {
		v->penDone = 1;
		v->penX = (uint8_t) ((v->dot[v->cycle] + 12u) % (v->model == VIC2_6569 ? 504 : 512) >> 1);
		v->penY = (uint8_t) v->raster;
		VIC2_NAME(Ask)(v, VIC2_IRQ_PEN);
	}
}

// After a save state is put back: a crafted one is brought to what the chip can be, one it saved stays as it was
static void VIC2_NAME(Loaded)(struct Vic2* v, enum Vic2Model model) {
	v->model = (uint8_t) model;
	VIC2_NAME(Timing)(v);
	v->cycle = v->cycle < 1 || v->cycle > vic2Cycles(model) ? 1 : v->cycle;
	v->raster = v->raster >= vic2Lines(model) ? 0 : v->raster;
	v->row = v->row >= vic2Lines(model) ? 0 : v->row;
	v->vc &= 0x3FF, v->vcBase &= 0x3FF;
	v->rc &= 7;
	v->vmli = v->vmli > 40 ? 40 : v->vmli;
	v->flags &= 15, v->mask &= 15;
	v->held = v->held > 4 ? 4 : v->held;
	v->at = v->at > 8 ? 8 : v->at;
	for (int a = 0x20; a < VIC2_REGS; a++) {
		v->reg[a] &= 15, v->old[a] &= 15;
	}
	for (int n = 0; n < 8; n++) {
		v->sprite[n].mc &= 63, v->sprite[n].mcBase &= 63;
		v->sprite[n].data &= 0xFFFFFF, v->sprite[n].next &= 0xFFFFFF;
		v->sprite[n].half &= 1, v->sprite[n].paired &= 1, v->sprite[n].code &= 3;
	}
	for (int n = 0; n < 40; n++) {
		v->color[n] &= 15;
	}
	uint8_t* const flags[] = { &v->written, &v->wraps, &v->matched, &v->irq, &v->ba, &v->badLines, &v->badLine, &v->display, &v->borderV, &v->borderSoon,
		&v->border, &v->penDone, &v->frame };
	for (unsigned n = 0; n < sizeof(flags) / sizeof(*flags); n++) {
		*flags[n] = *flags[n] != 0;
	}
}

#undef VIC2_ALL
