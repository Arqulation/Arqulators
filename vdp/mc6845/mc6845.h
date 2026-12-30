/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_MC6845_H
#define ARQULATORS_MC6845_H

// Motorola's MC6845 CRT controller and the chips made to replace it, for the Amstrad CPC and any other machine
// with one. It counts characters, rows and lines, and says what to fetch and when to blank and sync; the machine
// fetches and draws. Its counts are checked for the Amstrad CPC's settings (tests/mc6845test.c). Where the makes part ways
// follows what CPC programmers have written down of them, not checked against hardware here.
//
// mc6845Step runs one character's clock, inlined into the machine, and leaves the pins as they are during it.
// struct Mc6845 is a save state's: nothing in it points outside.
//
// Interlace is only for a machine that defines MC6845_INTERLACE as 1 before including this. With R8's bit 0 set,
// every other frame is a line longer, for the half line each has on the chip; with bit 1 too, a frame takes every other
// line of a row, the even ones and then the odd. mc6845Field says which. Without it, R8's low bits do nothing.
//
// How they count is after the "Amstrad CPC CRTC Compendium" by Longshot (CC BY-NC-ND), https://shaker.logonsystem.eu: technical
// information sourced from it.
//
// Not here yet: the skews in R8, and the light pen.

#include <stdbool.h>
#include <stdint.h>

#ifndef MC6845_INTERLACE
#define MC6845_INTERLACE 0
#endif

// The makes, numbered as CPC programmers do
enum Mc6845Type {
	MC6845_HD6845S,     // 0: Hitachi's HD6845S and UMC's UM6845
	MC6845_UM6845R,     // 1: UMC's UM6845R, with a status register
	MC6845_MC6845,      // 2: Motorola's own
	MC6845_AMS40489,    // 3: in the CPC Plus's ASIC
	MC6845_AMS40226,    // 4: in the later CPCs' combined gate array
	MC6845_TYPES,
};

struct Mc6845 {
	uint8_t type, address;
	uint8_t regs[18];
	// The counters
	uint8_t column;          // characters along the line, to R0
	uint8_t line;            // lines down the row, to R9: the RA pins
	uint8_t row;             // rows down the frame, to R4
	uint8_t adjusting, adjust;   // the lines after the last row, to R5
	uint8_t hsyncCount, vsyncCount;
	uint8_t frames;          // for the cursor's blinking
	uint8_t across, down;    // inside the displayed part, each way
	uint8_t matched;         // bit 0: the row is R7's, so its sync has been. Bit 1: a sync is counted, but not on the pin.
	                         // Bit 2: a horizontal sync is on the pin from the next character. Bits 3 to 7: enum Mc6845Hitachi, Mc6845Umc or Mc6845Motorola
	uint16_t start;          // the address this row starts from
	uint16_t next;           // and the one after it
	// The pins, during this character
	uint16_t ma;
	uint8_t de, hsync, vsync, cursor;
};

void mc6845Power(struct Mc6845* c, unsigned type);
// The address register, the register it chose written and read, and the status register, where there is one.
static inline void mc6845Address(struct Mc6845* c, uint8_t value) {
	c->address = value & 31;
}
void mc6845Write(struct Mc6845* c, uint8_t value);
uint8_t mc6845Read(const struct Mc6845* c);
uint8_t mc6845Status(const struct Mc6845* c);
// After a save state is put back: what it says brought into range.
void mc6845Loaded(struct Mc6845* c);

// 1 in the second of an interlaced picture's two frames
static inline unsigned mc6845Field(const struct Mc6845* c) {
	return MC6845_INTERLACE && c->regs[8] & 1 ? c->frames & 1 : 0;
}
// 1 while a frame takes every other line
static inline unsigned mc6845Halves(const struct Mc6845* c) {
	return MC6845_INTERLACE && (c->regs[8] & 3) == 3;
}
// The row's first line, and whether this one is its last
static inline uint8_t mc6845First(const struct Mc6845* c) {
	return mc6845Halves(c) ? mc6845Field(c) : 0;
}
static inline bool mc6845Last(const struct Mc6845* c) {
	return mc6845Halves(c) ? (c->line | 1) == (c->regs[9] | 1) : c->line == c->regs[9];
}

// A horizontal sync being counted. It's the pin's, but for Amstrad's, which hold the pin back a character.
static inline bool mc6845InSync(const struct Mc6845* c) {
	return c->type < MC6845_AMS40489 ? c->hsync : c->matched & 4 || (c->hsync && ((c->hsyncCount + 1) & 15) != (c->regs[3] & 15));
}

static inline void mc6845NewFrame(struct Mc6845* c) {
	c->frames++;
	c->line = mc6845First(c);
	c->row = c->adjusting = c->adjust = 0;
	c->down = 1;
	c->matched &= (uint8_t) ~1u;
	c->next = (uint16_t) (c->regs[12] << 8 | c->regs[13]);
}

// Hitachi's decides early in a line how it ends, in its first three characters, and has no counter of its own for the lines after the
// last row: its count of lines goes on to R5 instead. What it has decided, in matched:
enum Mc6845Hitachi {
	MC6845_LAST = 8,        // the frame ends with this line
	MC6845_UNSETTLED = 16,  // that, or lines are added: the third character settles which
	MC6845_COUNTS = 32,     // the second character came: the count of lines may move
	MC6845_MAY_SYNC = 64,   // the third did: a vertical sync may start with the next line
	MC6845_ONE_LINE = 128,  // lines are added, but not by R5: only one
};

static inline void mc6845HitachiSettles(struct Mc6845* c) {
	// Leaving the first, second or third character
	bool const ends = c->row == c->regs[4] && mc6845Last(c);
	if (c->column == 0) {
		c->matched &= (uint8_t) ~(MC6845_LAST | MC6845_UNSETTLED | MC6845_COUNTS | MC6845_MAY_SYNC);
		c->matched |= !c->adjusting && ends ? MC6845_UNSETTLED : 0;
	} else if (c->column == 1) {
		c->matched |= MC6845_COUNTS;
		c->adjust = 0;
		if (c->matched & MC6845_UNSETTLED && !ends) {
			// Changed at the last moment: this line is an added one already, and with none asked for they go on until the count comes round
			c->matched &= (uint8_t) ~MC6845_UNSETTLED;
			c->adjusting = 1;
		} else if (!c->adjusting && ends) {
			c->matched |= MC6845_UNSETTLED;
		}
	} else {
		c->matched |= MC6845_MAY_SYNC;
		if (c->matched & MC6845_UNSETTLED) {
			c->matched &= (uint8_t) ~MC6845_UNSETTLED;
			if ((c->regs[5] + mc6845Field(c)) & 31) {
				c->adjusting = 1;
			} else {
				c->matched |= MC6845_LAST;
			}
		}
	}
}

static inline void mc6845HitachiLine(struct Mc6845* c) {
	uint8_t const step = 1 + mc6845Halves(c), adjust = (c->regs[5] + mc6845Field(c)) & 31;
	if (!(c->matched & MC6845_COUNTS)) {
		// After a line of one character only the row still moves, once (adjust: it has)
		if (!c->adjust && !c->adjusting && mc6845Last(c)) {
			c->row = (c->row + 1) & 127;
			c->matched &= (uint8_t) ~1u;
		}
		c->adjust = 1;
		return;
	}
	if (c->matched & MC6845_UNSETTLED) {
		// It never came to the third character, so a line is added
		c->matched &= (uint8_t) ~MC6845_UNSETTLED;
		c->matched |= adjust ? 0 : MC6845_ONE_LINE;
		c->adjusting = 1;
	}
	if (c->matched & MC6845_LAST) {
		c->matched &= (uint8_t) ~MC6845_LAST;
		mc6845NewFrame(c);
	} else if (c->adjusting && c->row != c->regs[4]) {
		c->line = (c->line + step) & 31;
		// (R5 is in lines of the frame, and with every other line taken the count moves two for each)
		uint8_t const end = mc6845Halves(c) ? (adjust * 2 + mc6845First(c)) & 31 : adjust;
		if (c->matched & MC6845_ONE_LINE || c->line == end) {
			c->matched &= (uint8_t) ~MC6845_ONE_LINE;
			mc6845NewFrame(c);
		}
	} else if (mc6845Last(c)) {
		c->line = mc6845First(c);
		c->row = (c->row + 1) & 127;
		c->matched &= (uint8_t) ~1u;
		if (c->adjusting && !adjust && !(c->matched & MC6845_ONE_LINE)) {
			mc6845NewFrame(c);
		}
	} else {
		c->line = (c->line + step) & 31;
	}
}

// The UM6845R's own, in matched
enum Mc6845Umc {
	MC6845_ENDING = 8,      // the last character found this line the frame's last: lines asked for by R5 then follow, whatever's written during it
	MC6845_FROM_TOP = 16,   // they follow a frame of one row, so the row after it takes a new start address too
	MC6845_FRESH = 32,      // each line takes a new start address, until a row's last is seen to end
	MC6845_PARITY = 64,     // which isn't seen in every other frame
	MC6845_ENDLESS = 128,   // added lines without an end went on into a new frame
};

// Every other frame while R9 is odd, and the same one again after R8 has been 3
static inline bool mc6845RowEndMissed(const struct Mc6845* c) {
	return c->type == MC6845_UM6845R && c->matched & MC6845_PARITY && !(c->frames & 1);
}

static inline void mc6845UmcLine(struct Mc6845* c) {
	uint8_t const adjust = (c->regs[5] + mc6845Field(c)) & 31;
	bool const last = mc6845Last(c), ending = c->matched & MC6845_ENDING;
	c->matched &= (uint8_t) ~MC6845_ENDING;
	if (last && c->regs[1] > c->regs[0]) {
		c->matched &= (uint8_t) ~MC6845_FRESH;
	}
	if (ending && adjust && (!c->adjusting || c->matched & MC6845_ENDLESS)) {
		c->matched &= (uint8_t) ~MC6845_ENDLESS;
		c->adjusting = 1;
		c->adjust = 0;
		c->matched |= !c->row && !c->regs[4] ? MC6845_FROM_TOP : 0;
	} else if (c->adjusting) {
		c->adjust = (c->adjust + 1) & 31;
		if (adjust && c->adjust == adjust) {
			mc6845NewFrame(c);
			c->matched &= (uint8_t) ~(MC6845_FROM_TOP | MC6845_PARITY | MC6845_ENDLESS);
			return;
		}
	} else if (last && c->row == c->regs[4]) {
		mc6845NewFrame(c);
		c->matched &= (uint8_t) ~MC6845_PARITY;
		return;
	}
	if (!last) {
		c->line = (c->line + 1 + mc6845Halves(c)) & 31;
		return;
	}
	c->line = mc6845First(c);
	if (c->adjusting && !adjust && c->row == c->regs[4]) {
		// With R5 made 0 meanwhile the added lines have no end, and rows are counted as in a frame
		uint8_t const count = c->adjust;
		mc6845NewFrame(c);
		c->adjusting = 1;
		c->adjust = count;
		c->matched |= MC6845_ENDLESS;
		return;
	}
	c->row = (c->row + 1) & 127;
	c->matched &= (uint8_t) ~1u;
	if (c->row != 1) {
		c->matched &= (uint8_t) ~MC6845_FROM_TOP;
	}
	if (!c->row) {
		// Come round from 127, they're over
		c->down = 1;
		c->adjusting = 0;
		c->matched &= (uint8_t) ~MC6845_ENDLESS;
	}
}

// Motorola's decides that a line is the frame's last as it begins, or when R4 or R9 is written, and never takes it back. In matched:
enum Mc6845Motorola {
	MC6845_DECIDED = 8,     // this line is the last
	MC6845_CLOSED = 16,     // a write can't make it so: the frame's first line, until a horizontal sync ends in it
	MC6845_AGAIN = 32,      // the last horizontal sync ended in a last line, so the next line can't begin as one
	MC6845_FULL = 64,       // the line began as its row's last
};

static inline bool mc6845MotorolaEnds(const struct Mc6845* c) {
	uint8_t const adjust = (c->regs[5] + mc6845Field(c)) & 31;
	return c->adjusting ? ((c->adjust + 1) & 31) == adjust : c->matched & MC6845_DECIDED && !adjust;
}

// The next row's address is taken where the display ends: a new one in the frame's last line
static inline void mc6845MotorolaNext(struct Mc6845* c) {
	if (c->column && mc6845MotorolaEnds(c)) {
		c->next = (uint16_t) (c->regs[12] << 8 | c->regs[13]);
	} else if (mc6845Last(c)) {
		c->next = (c->start + c->regs[1]) & 0x3FFF;
	}
}

static inline void mc6845MotorolaLine(struct Mc6845* c) {
	if (mc6845MotorolaEnds(c)) {
		// With nothing displayed the address is taken only now, and of a new one only the bits that are 0
		uint16_t const next = c->regs[1] ? c->next : c->next & (uint16_t) (c->regs[12] << 8 | c->regs[13]);
		mc6845NewFrame(c);
		c->next = next;
	} else {
		if (c->adjusting) {
			c->adjust = (c->adjust + 1) & 31;
		} else if (c->matched & MC6845_DECIDED) {
			c->adjusting = 1;
			c->adjust = 0;
		}
		if (mc6845Last(c)) {
			c->line = mc6845First(c);
			c->row = (c->row + 1) & 127;
			c->matched &= (uint8_t) ~1u;
		} else {
			c->line = (c->line + 1 + mc6845Halves(c)) & 31;
		}
	}
	c->matched &= (uint8_t) ~(MC6845_DECIDED | MC6845_CLOSED | MC6845_FULL);
	c->matched |= (!c->row && c->line == mc6845First(c) ? MC6845_CLOSED : 0) | (mc6845Last(c) ? MC6845_FULL : 0);
}

// Amstrad's never count past R9 or R5: a line beyond them is the last too. Lines added are counted by the count of lines, in
// the row they follow, and take no address for a row after them.
static inline bool mc6845AmstradLast(const struct Mc6845* c) {
	return mc6845Halves(c) ? (c->line | 1) >= (c->regs[9] | 1) : c->line >= c->regs[9];
}

static inline void mc6845AmstradLine(struct Mc6845* c) {
	uint8_t const adjust = (c->regs[5] + mc6845Field(c)) & 31, step = 1 + mc6845Halves(c);
	bool const last = mc6845AmstradLast(c), end = c->row == c->regs[4];
	if (c->adjusting) {
		c->line = (c->line + step) & 31;
		if (++c->adjust >= adjust) {
			mc6845NewFrame(c);
		}
	} else if (!last) {
		c->line = (c->line + step) & 31;
	} else if (!end) {
		c->line = mc6845First(c);
		c->row = (c->row + 1) & 127;
		c->matched &= (uint8_t) ~1u;
	} else if (adjust) {
		c->line = mc6845First(c);
		c->adjust = 0;
		c->adjusting = 1;
		c->matched &= (uint8_t) ~1u;
	} else {
		mc6845NewFrame(c);
	}
}

static inline void mc6845NewLine(struct Mc6845* c) {
	if (c->vsync || c->matched & 2) {
		// Only some makes have a length for it in R3
		bool const has = c->type == MC6845_HD6845S || c->type >= MC6845_AMS40489;
		unsigned const length = has && c->regs[3] >> 4 ? c->regs[3] >> 4 : 16;
		if (++c->vsyncCount >= length) {
			c->vsync = 0;
			c->matched &= (uint8_t) ~2u;
		}
	}
	switch (c->type) {
	case MC6845_HD6845S: mc6845HitachiLine(c); break;
	case MC6845_UM6845R: mc6845UmcLine(c); break;
	case MC6845_MC6845: mc6845MotorolaLine(c); break;
	default: mc6845AmstradLine(c); break;
	}
	// The UM6845R takes a new start address all through the first row
	if (c->type == MC6845_UM6845R && (!c->row || c->matched & (MC6845_FROM_TOP | MC6845_FRESH))) {
		c->next = (uint16_t) (c->regs[12] << 8 | c->regs[13]);
	}
	c->start = c->next;
}

static inline void mc6845Step(struct Mc6845* c) {
	if (c->type == MC6845_HD6845S && c->column < 3) {
		mc6845HitachiSettles(c);
	}
	bool const motorola = c->type == MC6845_MC6845, held = c->hsync, shown = c->across;
	if (motorola && !c->column && !held && !c->adjusting && c->row == c->regs[4] && (c->matched & (MC6845_FULL | MC6845_AGAIN)) == MC6845_FULL) {
		// Leaving the line's first character: R4 as it is now, and R9 as it was
		c->matched |= MC6845_DECIDED;
	}
	// Past its end already, by a register changed meanwhile, a line is over at once on Amstrad's, and goes round on the others
	if (c->column == c->regs[0] || (c->type >= MC6845_AMS40489 && c->column > c->regs[0])) {
		c->column = 0;
		c->across = 1;
		mc6845NewLine(c);
	} else {
		c->column++;
	}
	if (c->column == c->regs[1]) {
		c->across = 0;
		if (motorola) {
			mc6845MotorolaNext(c);
		} else if (c->type >= MC6845_AMS40489) {
			c->next = mc6845AmstradLast(c) && !c->adjusting ? (c->start + c->column) & 0x3FFF : c->next;
		} else if (mc6845Last(c) && !mc6845RowEndMissed(c)) {
			c->next = (c->start + c->column) & 0x3FFF;
			c->matched &= c->type == MC6845_UM6845R ? (uint8_t) ~MC6845_FRESH : 0xFF;
		}
	}
	if (c->type == MC6845_UM6845R && c->column == c->regs[0] && c->row == c->regs[4] && mc6845Last(c)) {
		c->matched |= MC6845_ENDING;
	}
	if (c->row == c->regs[6]) {
		c->down = 0;
	}
	if (c->hsync) {
		c->hsyncCount = (c->hsyncCount + 1) & 15;
		c->hsync = c->hsyncCount != (c->regs[3] & 15);
	}
	// A length of 0 is 16 on Motorola's and Amstrad's, and none on the others
	bool const reached = c->column == c->regs[2] && (c->regs[3] & 15 || c->type >= MC6845_MC6845);
	if (c->type < MC6845_AMS40489 ? reached && !c->hsync : c->matched & 4) {
		c->hsync = 1;
		c->hsyncCount = 0;
	}
	if (motorola && c->hsync) {
		if (!c->column) {
			// It doesn't see a line begin during one, so what the last ended with goes on
			c->across = c->across && shown;
		}
		if (c->column >= c->regs[2] && (((c->hsyncCount + 1) & 15) == (c->regs[3] & 15) || c->column == c->regs[0])) {
			c->matched &= (uint8_t) ~MC6845_AGAIN;
			if (c->row == c->regs[4] && mc6845Last(c)) {
				c->matched |= MC6845_AGAIN;
			} else {
				c->matched &= (uint8_t) ~MC6845_CLOSED;
			}
		}
	}
	if (c->type >= MC6845_AMS40489) {
		// Amstrad's give it a character later, start and end
		c->matched &= 3;
		c->matched |= reached && !mc6845InSync(c) ? 4 : 0;
	}
	if (c->row != c->regs[7]) {
		c->matched &= (uint8_t) ~1u;
	} else if (!(c->matched & 1) && (c->type < MC6845_AMS40489 || (!c->column && c->line == mc6845First(c)))) {
		// Anywhere in the row, but for Amstrad's: only where it starts
		c->matched |= 1;
		// (On Hitachi's not in the line's first characters, but for where the row starts after a line of three or more)
		bool const may = c->type != MC6845_HD6845S || (c->column ? c->column > 2 : c->matched & MC6845_MAY_SYNC);
		if (may && !c->vsync && !(c->matched & 2)) {
			// Motorola's counts one that begins inside a horizontal one, or right after it, and lets no other begin, but never gives it
			c->vsync = !(motorola && (held || (c->hsync && c->column)));
			c->matched |= c->vsync ? 0 : 2;
			c->vsyncCount = 0;
		}
	}
	c->ma = (c->start + c->column) & 0x3FFF;
	c->de = c->across && c->down;
	uint8_t const blink = c->regs[10] >> 5 & 3;
	c->cursor = c->de && c->ma == (c->regs[14] << 8 | c->regs[15]) && c->line >= (c->regs[10] & 31) && c->line <= c->regs[11] &&
		blink != 1 && (!blink || !(c->frames & (blink == 2 ? 8 : 16)));
}

#endif
