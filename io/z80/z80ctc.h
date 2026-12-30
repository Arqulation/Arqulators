/* Copyright (c) Wilbert Pol
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/machine/z80ctc.cpp (BSD-3-Clause) and Zilog's data sheet. */

// Zilog's Z80 CTC: four counters that count its clock, 16 or 256 of it at a time, or pulses from outside, and that ask a Z80 for an interrupt when
// they come to nothing, the first of them before the others. One that is being served holds back those after it until the Z80 returns with RETI.

#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { Z80CTC_CHANNELS = 4 };
struct Z80Ctc {                // part of a board's state; times are in its clocks, from the frame's start
	struct Z80CtcChannel {
		int64_t due;           // when it next comes to nothing by itself, or INT64_MAX
		int64_t falls;         // when its output goes low again
		uint32_t period;       // from one time to the next
		uint16_t constant, count;
		uint8_t mode;          // its control word, whose bit 2 stays while a constant is to follow
		uint8_t waits;         // for a pulse, to begin with
		uint8_t line;          // the level of the pulses' line
		uint8_t asks, served;  // for an interrupt
		uint8_t spare[7];
	} channels[Z80CTC_CHANNELS];
	uint8_t vector, spare[7];
};
typedef void Z80CtcOut(unsigned channel, bool high, int64_t now);  // where the outputs of the first three go; or NULL

void z80CtcPower(struct Z80Ctc* c);
void z80CtcReset(struct Z80Ctc* c);
void z80CtcTo(struct Z80Ctc* c, int64_t now, Z80CtcOut* out);  // does all that is due by now: before a read or a write too
int64_t z80CtcNext(const struct Z80Ctc* c);                    // when something is
uint8_t z80CtcRead(const struct Z80Ctc* c, unsigned channel, int64_t now);
void z80CtcWrite(struct Z80Ctc* c, unsigned channel, uint8_t data, int64_t now);
void z80CtcLine(struct Z80Ctc* c, unsigned channel, bool high, int64_t now, Z80CtcOut* out);  // the pulses' line
// Unlike MAME's: a channel that comes to nothing while its own last interrupt is being served doesn't ask again after it. That's inferred
// from one program (see z80ctc.c), so a machine that takes this over from code after MAME's should have its programs tried
int z80CtcAsks(const struct Z80Ctc* c);  // the vector for the Z80 while it asks for an interrupt, or -1
void z80CtcTaken(struct Z80Ctc* c);      // it is taken
void z80CtcReturned(struct Z80Ctc* c);   // RETI
void z80CtcFrame(struct Z80Ctc* c, int64_t clocks);
void z80CtcLoaded(struct Z80Ctc* c);
