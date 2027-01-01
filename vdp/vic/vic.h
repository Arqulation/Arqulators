/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_VIC_H
#define ARQULATORS_VIC_H

// MOS's Video Interface Chip, the VIC-20's picture and sound: its registers and what it keeps between cycles. The chip's workings are in
// vic.inc, which a machine includes after defining its bus (vic.inc lists what).

#include <stdbool.h>
#include <stdint.h>

// The 6560 (NTSC) and the 6561 (PAL)
enum VicModel { VIC_6561, VIC_6560 };

// A row of the picture is VIC_DOTS_MOST bytes, a color of 0 to 15 each, of which vicDots show; the first is where the text starts with the
// origin's X at the least that shows whole (5 on the 6561, 1 on the 6560)
enum { VIC_DOTS_MOST = 232, VIC_ROWS_MOST = 284, VIC_REGS = 16 };
// The first line that shows; the ones before are the vertical blank
enum { VIC_FIRST_LINE = 28 };
enum { VIC_SAMPLE_CYCLES = 24 };

struct VicVoice {
	uint8_t count;        // until its register shifts
	uint8_t shift;        // eight bits that go round, the last of them turned over: its wave is bit 0
};

struct Vic {
	uint8_t model;
	uint8_t reg[VIC_REGS];
	uint8_t cycle;        // of the line, from 0
	uint16_t line;
	uint8_t field;        // interlaced, which of the two
	uint8_t frame;        // set when the picture is whole, for the machine to clear
	// The text: whether its rows have begun on this frame and ended; the row, its line, and where the row's first character is
	uint8_t rows, ended, row, rowLine;
	uint16_t from;
	uint8_t reading;      // this line's characters are being read: the next access is 1 the character, 2 its dots
	uint8_t lineDone;     // they have been
	uint8_t column;
	uint8_t code, color;  // the character read
	uint8_t dots, dotsColor, left;  // what's being shown, and how many of its two halves are left
	uint8_t bus;          // the byte its last access read
	uint8_t penX, penY, penDone;
	uint8_t potX, potY;   // the paddles, as last measured
	struct VicVoice voice[4];
	uint16_t noise;       // the noise's own register, which lets that voice's shift or not
	uint8_t prescale;
	uint8_t sampleAt;
	uint16_t sum;
	int32_t low, high;    // the filters behind it
};

static inline unsigned vicCycles(enum VicModel model) { return model == VIC_6560 ? 65 : 71; }
static inline unsigned vicLines(enum VicModel model) { return model == VIC_6560 ? 261 : 312; }
static inline unsigned vicDots(enum VicModel model) { return model == VIC_6560 ? 204 : 232; }
static inline unsigned vicRows(enum VicModel model) { return vicLines(model) - VIC_FIRST_LINE; }

#endif
