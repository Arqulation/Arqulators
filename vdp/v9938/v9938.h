/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Begun from ares's (ISC); see LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_V9938_H
#define ARQULATORS_V9938_H

#include <stdbool.h>
#include <stdint.h>

// Yamaha's V9938, the MSX2's video display processor: its state. Its functions are in v9938.inc, which a
// machine includes with its hooks defined (v9938.inc lists them).
//
// Begun from ares's (component/video/v9938), for its registers and sprites; the modes ares doesn't have,
// the access slots and the command engine are from Yamaha's V9938 Technical Data Book, ASCII's MSX2
// Technical Handbook and the openMSX team's measurements of the chip (openmsx.org/vdp-vram-timing).
//
// Time is in the chip's own clocks, 21.47727 MHz: 1368 a line, 4 a dot of the 256 across. The picture is
// drawn as the beam reaches it, V9938_DOTS half-dots a line (the 512 of the widest modes, and borders),
// each 15 bits of red, green and blue (red the highest).

enum {
	V9938_DOTS = 568, V9938_LEFT = 28,          // the 512 begin here, with the picture not adjusted
	V9938_CLOCKS = 1368,
	V9938_LINES_NTSC = 262, V9938_LINES_PAL = 313,
	V9938_TOP = 16,                             // the first line that isn't blanked, the top border's
	V9938_SHOWN_NTSC = 243, V9938_SHOWN_PAL = 294,
};

struct V9938Command {
	uint16_t sx, sy, dx, dy, nx, ny;            // R#32 to R#43
	uint8_t color, argument, code;              // R#44 to R#46
	uint8_t running, transfer, found;           // S#2's CE, TR and BD
	uint8_t data;                               // a byte from the CPU is waiting in R#44
	uint8_t phase, source, target;              // which of a step's accesses is next, and the bytes read
	uint16_t border;                            // S#8 and S#9
	uint16_t ax, bx, left;                      // the line's place in the source and target, and its steps left
	uint16_t error;                             // LINE's sum, which says when to step across
	int32_t at;                                 // the first clock of the line its next access can be at
};

struct V9938 {
	uint8_t vram[0x20000];                      // as the chips hold it: Graphics 6 and 7 interleave the two halves
	uint8_t v9958;                              // the machine's, not the chip's: which of the two it is
	uint8_t reg[32];
	uint16_t palette[16];                       // as written: 0GGG 0RRR 0BBB in its nibbles
	uint16_t color[16];                         // and as dots
	uint16_t pointer;                           // the VRAM address's low 14 bits
	uint8_t latch, latched, paletteLatch, paletteLatched;
	uint8_t ahead;                              // the byte read ahead for the CPU
	uint8_t request, requestData;               // the CPU's access waiting for a slot: 0, 1 read or 2 write
	int32_t requestAt;
	int32_t slotFree;                           // the first clock no access has taken

	int32_t clock;                              // in the line
	uint16_t line;                              // from the vertical sync
	uint16_t y;                                 // from the first displayed line, on into the next field, or V9938_NOT_SHOWN before it
	uint8_t display, field, stage;
	uint8_t frameFlag, lineFlag, overflow, collision, lastSprite;
	uint16_t frameUntil, lineUntil;             // the clocks of the line until which a read of its register clears each flag
	uint16_t collisionX, collisionY;
	uint8_t blinkOn, blinkLeft;

	int32_t row;                                // the picture's row being drawn (-1: none)
	uint16_t drawn;                             // its half-dots drawn
	uint8_t groups;                             // the groups of characters or bytes fetched for it
	int8_t adjust;
	uint8_t spritesShown;
	uint8_t dots[512];                          // what was fetched, colours by half-dot
	uint8_t sprites[256];                       // the line's sprites: 0x80 and the colour, or 0

	struct V9938Command command;
};

#endif
