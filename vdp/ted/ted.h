/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_TED_H
#define ARQULATORS_TED_H

// Commodore's 7360 and 8360, the TED: the C16's and Plus/4's picture, sound, timers, keyboard latch and clock. This is its registers and what it
// keeps between cycles; the workings are in ted.inc, which a machine includes after defining its bus (ted.inc lists what).

#include <stdbool.h>
#include <stdint.h>

// A line is 456 dots, and the chip is run four at a time: half of one of its own cycles, and a whole one of the processor's while that runs at
// double speed. Dots are numbered as in the data sheet, where the text starts at 451.
enum { TED_LINE_DOTS = 456, TED_TEXT = 451, TED_REGS = 32 };
// What shows of the line: from 416 on, 384 dots. A row of the picture is that many bytes, a color in bits 0 to 3 and a brightness in 4 to 6
enum { TED_FIRST_DOT = 416, TED_DOTS = 384, TED_ROWS_MOST = 294 };
// A sample is this many of the chip's cycles
enum { TED_SAMPLE_CYCLES = 16 };

struct Ted {
	uint8_t reg[TED_REGS];
	uint16_t dot, line;
	uint8_t frame;          // set when the picture is whole, for the machine to clear
	uint8_t rom;            // the processor has ROM from 8000 on (FF3E), not RAM (FF3F)
	uint8_t irq;            // the line to the processor
	uint8_t flags;
	uint8_t keys;
	uint16_t timer[3], reload;
	uint8_t timerStops;     // a bit for each that waits for its high byte
	// The text
	uint8_t window;         // the screen was on at line 0, so there's a text on this frame
	uint8_t rows;           // its first row has begun, and the line in the row counts
	uint8_t sub;            // that line
	uint8_t upright;        // the border is open from top to bottom, and from side to side
	uint8_t across;
	uint8_t dma;            // this line the chip takes the bus: 1 for the colors, 2 for the characters
	uint8_t wanted;         // the colors have been read, and the next line reads the characters
	uint16_t from, at;      // the row's first character, and the one being shown
	uint16_t matrix;        // the row's first as they're read from memory
	uint8_t nextColors[40], colors[40], codes[40];
	uint8_t blink;          // what's flashing is off
	uint8_t bus;            // the last byte read on the bus
	uint8_t line8[TED_DOTS + 16];  // the line's dots before the border: a color, or 128 and a register's number
	// The sound
	uint16_t count[2];
	uint8_t high[2];
	uint8_t noise;
	uint8_t part, sampleAt;
	uint16_t sum;
	int32_t low, mean;
};

static inline bool tedNtsc(const struct Ted* t) { return t->reg[7] & 0x40; }
static inline unsigned tedLines(bool ntsc) { return ntsc ? 262 : 312; }
// The first line after the vertical blank, which is the picture's first row, and how many there are
static inline unsigned tedFirstLine(bool ntsc) { return ntsc ? 244 : 269; }
static inline unsigned tedRows(bool ntsc) { return ntsc ? 244 : 294; }

#endif
