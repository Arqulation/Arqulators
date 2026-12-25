/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Yamaha's V9990 (E-VDP-III), the video chip of the MSX's Graphics9000 cartridge, by its Application Manual and Patriek
// Lesparre's Programmers Manual: two modes of patterns with 125 sprites, and bitmaps of 192 to 1024 dots a line and 2 to 16
// bits a dot with two cursors, all with 512 KB. Its state is the machine's and has no pointers. Times are in clocks of
// 21.477 MHz, whichever of its two clocks it uses. What isn't documented, and estimated here, is how long commands take.

#ifndef ARQULATORS_V9990_H
#define ARQULATORS_V9990_H

#include <stdbool.h>
#include <stdint.h>

enum { V9990_WIDTH = 1024, V9990_HEIGHT = 580, V9990_CLOCK = 21477270 };

struct V9990 {
	uint8_t vram[0x80000];        // the first half is the chips on one half of its bus (VRAM0), the second the other's
	uint8_t reg[64];
	uint16_t palette[64];         // red, green and blue, 5 bits each from the top; bit 15 is YS
	uint8_t select, system;       // ports 4 and 7
	uint8_t flags;                // port 6
	uint8_t ahead;                // the byte read for the CPU
	uint32_t writeAt, readAt;
	// The picture: the line, from the first one shown, and the clock in it
	int32_t clock;
	uint16_t line, total, high;   // how many lines there are, and are shown
	uint16_t from;                // the line that layer A's scroll counts from
	uint8_t field, lineDrawn;
	uint16_t shownWidth, shownHeight;  // of the last whole picture; 0 for none yet
	uint8_t shown;                // and whether its display was on
	uint8_t drawn;                // a line of this one has been
	// The command
	uint8_t op;                   // 0 for none
	uint8_t transfer;             // TR: the CPU's to give or take a byte
	uint8_t data, bits;           // that byte, or the one at the linear address, and how many of its bits are left
	uint8_t border;               // BD
	uint8_t spare;
	uint16_t x, y;                // where it is drawing, and PSET's pointer
	uint16_t sourceX, sourceY;
	uint16_t across, down;        // dots left
	uint16_t wide;
	uint16_t borderX;
	int32_t error;
	uint32_t source, target, count;  // the linear addresses, and BMLL's bytes
	int32_t budget;               // clocks it has, in sixteenths
};

void v9990Power(struct V9990*);
void v9990Loaded(struct V9990*);  // a state's fields into their ranges
// So many clocks on. Each line is drawn as it's reached, into rows of V9990_WIDTH
void v9990Run(struct V9990*, uint16_t* picture, int32_t clocks);
uint8_t v9990Read(struct V9990*, unsigned port);
void v9990Write(struct V9990*, unsigned port, uint8_t data);
int32_t v9990Quiet(const struct V9990*);  // the clocks for which it can't begin to interrupt, by itself: 1 at least
// The clocks to the end of the lines shown, or once they're over to the next picture's first
int32_t v9990ToEdge(const struct V9990*);
static inline bool v9990Irq(const struct V9990* v) {
	return v->reg[9] & v->flags & 7;
}

#endif
