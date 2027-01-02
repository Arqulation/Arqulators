/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_VDC_H
#define ARQULATORS_VDC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// MOS's 8563 video display controller, the C128's 80-column chip: characters or a bitmap of 640 dots and more a line in 16 colors, from memory of its
// own that the CPU reaches through two addresses. After Commodore's C128 Programmer's Reference Guide, chapter 10.
//
// It has a clock of its own, 16 million dots a second, and draws a line of its picture when that's over.

enum { VDC_HZ = 16000000 };
enum { VDC_REGS = 37 };
// What's kept of a picture: the lines and dots from the start of the sync pulses on
enum { VDC_LINES = 400, VDC_DOTS = 1100 };

struct Vdc {
	uint8_t reg[VDC_REGS], at;     // and the one that's picked
	uint8_t big;                   // it has 64 KB, not 16
	uint8_t ram[0x10000];
	uint32_t dots;                 // of this line that have been
	uint64_t part;                 // and what's left over of the machine's cycles, in dots times its clock
	uint16_t row, line;            // of the frame: the row of characters, and the line in it
	uint8_t extra;                 // it's in the lines after the last row
	uint16_t left;                 // the displayed lines that are still to come in this frame
	uint16_t text, colors;         // where this row's characters are, or this line's dots, and its attributes
	uint8_t scan;                  // the line of the characters that's next
	uint16_t sync;                 // lines since the vertical pulse began
	uint16_t frame;
};

void vdcPower(struct Vdc* v, bool big);
// The machine's cycles, of hz a second. Lines go to picture (VDC_LINES of VDC_DOTS bytes, a color of 0 to 15 each: red 8, green 4, blue 2, bright 1), if it isn't NULL
void vdcRun(struct Vdc* v, uint32_t cycles, uint32_t hz, uint8_t* picture);
// Where in the picture the display is with the registers as they are, and the lines a frame has
struct VdcShown {
	unsigned x, y, width, height, lines;
};
struct VdcShown vdcShown(const struct Vdc* v);
// The two addresses: 0 is the one that picks a register and has the status
uint8_t vdcRead(struct Vdc* v, unsigned a);
void vdcWrite(struct Vdc* v, unsigned a, uint8_t value);
// Call after a save state is put back
void vdcLoaded(struct Vdc* v);

#endif
