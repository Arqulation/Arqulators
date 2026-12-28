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
	                         // Bit 2: a horizontal sync is on the pin from the next character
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
	uint8_t const adjust = c->regs[5] + mc6845Field(c), step = 1 + mc6845Halves(c);
	if (c->adjusting) {
		c->line = (c->line + step) & 31;
		// (Five bits: with R5 made 0 meanwhile they end by coming round)
		c->adjust = (c->adjust + 1) & 31;
		if (c->adjust == (adjust & 31)) {
			mc6845NewFrame(c);
		}
	} else if (!mc6845Last(c)) {
		c->line = (c->line + step) & 31;
	} else if (c->row != c->regs[4]) {
		c->line = mc6845First(c);
		c->row = (c->row + 1) & 127;
		c->matched &= (uint8_t) ~1u;
	} else if (adjust) {
		c->line = mc6845First(c);
		c->adjust = 0;
		c->row = (c->row + 1) & 127;
		c->matched &= (uint8_t) ~1u;
		c->adjusting = 1;
	} else {
		mc6845NewFrame(c);
	}
	// The UM6845R takes a new start address all through the first row
	if (c->type == MC6845_UM6845R && !c->row && !c->adjusting) {
		c->next = (uint16_t) (c->regs[12] << 8 | c->regs[13]);
	}
	c->start = c->next;
}

static inline void mc6845Step(struct Mc6845* c) {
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
		if (mc6845Last(c)) {
			c->next = (c->start + c->column) & 0x3FFF;
		}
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
		if (!c->vsync && !(c->matched & 2)) {
			// Motorola's counts one that begins inside a horizontal one, and lets no other begin, but never gives it
			c->vsync = !(c->type == MC6845_MC6845 && c->hsync);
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
