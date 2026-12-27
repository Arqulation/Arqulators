/* Copyright (c) 2021 Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After ymfm's ymfm_opl.cpp and ymfm_fm.ipp (BSD-3-Clause). */

// Yamaha's YMF262 (OPL3): 18 voices of two slots, or up to six of four and the rest of two, with eight waves to choose from, five drums in place of
// three voices, four outputs, and two timers. The YMF278B has one inside. Times are in its clocks from any moment that the machine
// chooses, and moves with ymf262Frame.

#ifndef ARQULATORS_YMF262_H
#define ARQULATORS_YMF262_H

#include <stdbool.h>
#include <stdint.h>

enum { YMF262_SAMPLE = 288, YMF262_VOICES = 18, YMF262_SLOTS = 2 * YMF262_VOICES };  // clocks to a sample
enum Ymf262State { YMF262_ATTACK, YMF262_DECAY, YMF262_SUSTAIN, YMF262_RELEASE };
struct Ymf262Slot {
	uint32_t phase, step;     // 10.10 bits fixed point, and what it moves by a sample
	int16_t output, prior;    // the first slot of a voice: its last two samples, for its feedback
	uint16_t envelope;        // 0 loudest to 1023, 3/32 dB each
	uint16_t level;           // total level and key scale level, in the same steps
	uint16_t sustain;
	uint8_t state;            // enum Ymf262State
	uint8_t key;              // held: bit 0 by its voice, bit 1 by its drum
	uint8_t rates[4];         // each state's, 0 to 63
};
struct Ymf262 {               // part of a machine's state
	struct Ymf262Slot slot[YMF262_SLOTS];  // voice n's are 2n and 2n + 1
	int64_t due[2];           // when each timer overflows, INT64_MAX for one that stands still
	uint32_t each;            // clocks to a sample
	uint32_t clock;           // the envelopes' counter, a step a sample
	uint32_t noise;           // 23 bits
	uint16_t tremoloClock;    // 0 to 13439
	uint16_t vibratoClock;    // 0 to 8191
	uint16_t address;
	uint8_t tremolo, status;
	uint8_t regs[0x200];
	uint8_t spare[4];
};

void ymf262Power(struct Ymf262* y, uint32_t each);  // each: YMF262_SAMPLE for a chip of its own
void ymf262Address(struct Ymf262* y, unsigned address);  // 100 and above: the second half of its registers
void ymf262Write(struct Ymf262* y, uint8_t data, int64_t now);
void ymf262Timers(struct Ymf262* y, int64_t now);  // brings the timers up to now
uint8_t ymf262Status(const struct Ymf262* y);
static inline bool ymf262Irq(const struct Ymf262* y) {
	return y->status & 0x60;
}
static inline int64_t ymf262Next(const struct Ymf262* y) {  // when a timer overflows next
	return y->due[0] < y->due[1] ? y->due[0] : y->due[1];
}
void ymf262Clock(struct Ymf262* y);  // a sample on
void ymf262Output(struct Ymf262* y, int32_t out[4]);  // that sample, by output: left, right, and the two that few machines connect
void ymf262Frame(struct Ymf262* y, int64_t cycles);
void ymf262Loaded(struct Ymf262* y);

// How far an envelope moves now, by its rate and the count of its steps: the same in the YMF278B's other half
unsigned ymf262Turn(unsigned rate, uint32_t clock);
// What an attenuation, 256 steps for 6 dB, leaves of 8191
int32_t ymf262Volume(unsigned attenuation);

#endif
