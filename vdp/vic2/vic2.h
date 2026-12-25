/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_VIC2_H
#define ARQULATORS_VIC2_H

// MOS's Video Interface Chip II (the C64's and C128's): its registers and what it keeps between cycles. The chip's
// workings are in vic2.inc, which a machine includes after defining its bus (vic2.inc lists what).

#include <stdbool.h>
#include <stdint.h>

// The chips, by the lines and cycles they count: the 6569 (PAL), the 6567R8 (NTSC) and the 6567R56A (the first NTSC
// C64s'), the 6572 (PAL-N). The later 8565 and 8562 count as the 6569 and 6567R8 do.
enum Vic2Model { VIC2_6569, VIC2_6567R8, VIC2_6567R56A, VIC2_6572, VIC2_MODELS };

// A line of the picture: 52 cycles' dots from the first that shows, so that the 320 of a full display start at
// VIC2_LEFT. A row is VIC2_DOTS bytes, a color of 0 to 15 each.
enum { VIC2_DOTS = 416, VIC2_LEFT = 48, VIC2_FIRST_CYCLE = 11, VIC2_CYCLES_MOST = 65 };
// The registers a C64 has; the rest read as FF.
enum { VIC2_REGS = 0x2F };
// How many rows each chip shows, the display's first of 200 among them, and its lines and cycles a line
enum { VIC2_ROWS_MOST = 284 };

enum { VIC2_IRQ_RASTER = 1, VIC2_IRQ_BACKGROUND = 2, VIC2_IRQ_SPRITES = 4, VIC2_IRQ_PEN = 8 };

// A character's place in a line: the byte of dots, and the video matrix's and color RAM's for it
struct Vic2Column {
	uint8_t dots, matrix, color;
};

struct Vic2Sprite {
	uint32_t data;       // the 24 dots read for the line, going up and out as they're shown
	uint32_t next;       // those being read
	uint8_t half;        // the first half of a wide dot has been
	uint8_t paired, code;  // the first of a pair has, which holds for the second; and what's shown, 0 for nothing
	uint8_t pointer;
	uint8_t mc, mcBase;  // where its next byte is, and this line's first
};

struct Vic2 {
	uint8_t model;
	uint8_t cycle;                 // of the line, from 1
	uint8_t reg[VIC2_REGS], old[VIC2_REGS];
	uint8_t written;               // a register was written in the last cycle, and old is as they were before
	uint16_t raster, row;          // the line, and which of the picture's it is
	uint8_t wraps;                 // the last line is over, which the counter shows a cycle late
	uint8_t matched;               // the raster is at the line that interrupts
	uint8_t flags, mask, irq;      // the interrupts that have come and those let through; and the IRQ pin, 1 when it's asking
	uint8_t ba;                    // the BA pin, 1 when it holds the CPU; and for how many cycles it has
	uint8_t held;
	uint8_t badLines, badLine;     // whether this frame has any, and this line is one now
	uint8_t display;               // the display state (not idle)
	uint16_t vc, vcBase;
	uint8_t rc, vmli;
	uint8_t refresh;
	uint8_t bus;                   // the byte its last access in the first half of a cycle read
	uint8_t matrix[40], color[40];
	struct Vic2Column column, shown, last;  // the one read this cycle, the one being shown, and the one before that
	uint8_t at;                    // how many of the last one's dots have been, 8 for all
	uint8_t borderV, borderSoon, border;  // the vertical one, one that waits, and whether a border is shown
	struct Vic2Sprite sprite[8];
	// A bit for each sprite: its data's being read; it shows on this line; its dots are being shown; its lines go on
	// (the expansion flip-flop)
	uint8_t dma, shows, running, advance;
	uint8_t hitSprites, hitBackground;
	uint8_t sees[2];               // at which of the next eight dots each of those can happen
	uint8_t penX, penY, penDone;
	uint8_t frame;                 // set when the picture is whole, for the machine to clear
	// From here on, the model's: which sprites hold BA in each cycle, what's read in it, and the dot it starts at
	uint8_t holds[VIC2_CYCLES_MOST + 1], reads[VIC2_CYCLES_MOST + 1];
	uint16_t dot[VIC2_CYCLES_MOST + 1];
};

static inline unsigned vic2Cycles(enum Vic2Model model) {
	return model == VIC2_6569 ? 63 : model == VIC2_6567R56A ? 64 : 65;
}

// The cycle in which sprite 0's pointer is read
static inline unsigned vic2SpriteCycle(enum Vic2Model model) { return model == VIC2_6569 ? 58 : 59; }

static inline unsigned vic2Lines(enum Vic2Model model) {
	return model == VIC2_6569 || model == VIC2_6572 ? 312 : model == VIC2_6567R56A ? 262 : 263;
}

// The first line that shows, how many do, and the row of the picture that line 51 is, where the display's 200 start
static inline unsigned vic2FirstLine(enum Vic2Model model) { return model == VIC2_6569 || model == VIC2_6572 ? 16 : 41; }
static inline unsigned vic2Rows(enum Vic2Model model) { return model == VIC2_6569 || model == VIC2_6572 ? 284 : model == VIC2_6567R8 ? 235 : 234; }
static inline unsigned vic2Top(enum Vic2Model model) { return 51 - vic2FirstLine(model); }

#endif
