/* Copyright (c) R. Belmont, Karl Stenerud
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 * After MAME 0.289's src/devices/cpu/m37710 (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// Mitsubishi's M37702: a 65816 that never leaves its native mode, with a second accumulator, multiplication,
// division, bit instructions and eight levels of interrupts; with 512 bytes of RAM, nine ports, eight timers and
// a converter for eight levels inside. Namco has it on its boards as the C69, C70, C75 and C76, which look after
// the switches and the sound. Its serial ports pass their bytes to the board, which says when each has gone and
// hands it what comes in (the timing is the board's); of its timers' ways to count there are the clock and a pin.
//
// From arqCADE, for its Namco boards and arqPSX's. Its steps are in m37702.inc, which each emulator includes in one
// file of its own, after it defines:
//   M37702_NAME(x)       a prefix for the functions below (e.g. arc37702##x), before it includes this file too
//   M37702_LIKE_MAME     optional: an expression, true to keep MAME's timing of the timers and its signs of a
//                        product, for comparing with it. It is looked at when the chip starts and when a state is loaded
//   M37702_EVERY_ROUND   optional: defined, loops that wait are gone round each time, for tests. Else such rounds are done at once, to the same effect

#ifndef ARQULATORS_M37702_H
#define ARQULATORS_M37702_H

#include <stdbool.h>
#include <stdint.h>

enum M37702Ask {       // what interrupts it; of two with the same level the last of these goes first
	M37702_CONVERTED, M37702_SENT1, M37702_GOT1, M37702_SENT0, M37702_GOT0,
	M37702_B2, M37702_B1, M37702_B0, M37702_A4, M37702_A3, M37702_A2, M37702_A1, M37702_A0,
	M37702_INT2, M37702_INT1, M37702_INT0
};
struct M37702 {        // part of a board's state
	int64_t clock;       // in its own cycles, each two of its crystal's, from the frame's start; while an instruction runs: where it ends
	int64_t due[9];      // when its timers A0 to A4 and B0 to B2 and its converter are done, INT64_MAX: not at all
	int64_t next;        // the first of these
	uint32_t period[8];  // of the timers
	uint16_t count[8];   // their registers
	uint16_t levels[8];  // what the converter found
	uint16_t a, b, x, y, s, pc, dp;
	uint16_t asks;       // a bit for each of the above, until it is served
	uint8_t pg, dt, flags, level;
	uint8_t lets[16];    // their registers: the level, and bit 3 while it asks
	uint8_t latch[9], driven[9];     // its ports
	uint8_t modes[8];
	uint8_t runs, up, pins;          // a bit for each timer
	uint8_t converter, sweep;
	uint8_t serial[2][3];            // its serial ports' registers: the mode and the two for control
	uint8_t mode, dog;
	uint8_t looks;       // something has changed that an interrupt may be due to
	uint8_t waits;       // 1 for an interrupt, 2 for ever
	uint8_t held;        // in reset, or halted
	uint8_t likeMame;    // M37702_LIKE_MAME: its timers end a hair early and go on when they are stopped, and a product is never negative
	uint8_t got[2];      // what each serial port last received
	uint8_t ram[0x200];  // from 80 on
};
struct M37702Bus {
	const uint8_t* read[256];        // memory in the first 64 KB, in pages of 256 bytes, the low byte of a word first; where there is none, the calls below
	uint8_t* write[256];
	const uint8_t* bank[256];        // the same for each 64 KB behind them, to be read only
	uint16_t (*readOther)(uint32_t address, uint16_t mask);  // an even address and the half that is wanted
	void (*writeOther)(uint32_t address, uint16_t data, uint16_t mask);
	uint8_t (*in)(unsigned port);
	void (*out)(unsigned port, uint8_t data, uint8_t driven);
	uint16_t (*level)(unsigned input);
	void (*send)(unsigned serial, uint8_t data);  // a byte to send; the board calls Sent when it has gone. None: it goes at once
};

#ifdef M37702_NAME
void M37702_NAME(Map)(struct M37702Bus* b, uint32_t start, uint32_t end, const uint8_t* read, uint8_t* write);  // end: the last byte. Whole pages, whole banks from 10000 on
void M37702_NAME(Power)(struct M37702* p, const struct M37702Bus* b);
void M37702_NAME(Reset)(struct M37702* p, const struct M37702Bus* b);
void M37702_NAME(Run)(struct M37702* p, const struct M37702Bus* b, int64_t until);
void M37702_NAME(Stop)(void);             // ends Run behind this instruction
static inline void M37702_NAME(Ask)(struct M37702* p, enum M37702Ask what) {
	p->asks |= (uint16_t) (1u << what);
	p->lets[what] |= 8;
	p->looks = 1;
}
void M37702_NAME(Tick)(struct M37702* p, unsigned timer);  // its pin rises
void M37702_NAME(Sent)(struct M37702* p, unsigned serial);  // the byte that port sent has gone
void M37702_NAME(Got)(struct M37702* p, unsigned serial, uint8_t data);  // a byte that port has received
void M37702_NAME(Frame)(struct M37702* p, int64_t cycles);
void M37702_NAME(Loaded)(struct M37702* p);
#endif

#endif
