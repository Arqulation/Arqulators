/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_SID_H
#define ARQULATORS_SID_H

// MOS's Sound Interface Device: the 6581 and the 8580 that came after it. Three voices with their envelopes, the
// filter and the volume, a cycle at a time, to a sample every SID_SAMPLE_CYCLES cycles (about 49,000 a second).
//
// struct Sid is a save state's: nothing in it points outside. Call sidLoaded after one is put back.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum SidModel { SID_6581, SID_8580 };
enum { SID_SAMPLE_CYCLES = 20, SID_TAPS = 80 };
enum { SID_POT_X = 0x19, SID_POT_Y = 0x1A, SID_OSC3 = 0x1B, SID_ENV3 = 0x1C };

struct SidVoice {
	uint32_t phase, noise;    // the oscillator's 24 bits, and the noise's shift register of 23
	uint16_t frequency, pulse;
	uint16_t rate;            // the envelope's counters: to its next step, and of steps while it falls exponentially
	uint8_t slow, slowness;
	uint8_t control, attack, sustain;
	uint8_t level;            // the envelope's
	uint8_t stage, idle;      // attack, decay or release; and stopped at 0 until the next attack
	uint8_t times, up;        // whose times the rate counter goes by, and which way a step goes: both follow the stage
	uint8_t busy;             // cycles left of what's on its way through the envelope:
	uint8_t gated, step, move, fall;  // since the gate changed; to a rate step's effect; to the level's; to the decay's times
	uint8_t rose;             // the oscillator's top bit rose in this cycle
	uint8_t shift;            // cycles until the noise register moves on
	uint16_t wave;            // what the waveforms last gave
	uint16_t late;            // and the 8580's triangle and saw, a cycle behind
	uint8_t high;             // the pulse, compared the cycle before
	uint32_t still;           // how long the test bit has been set, or no waveform chosen
};

struct Sid {
	uint8_t model;
	uint8_t reg[0x19];
	uint8_t bus;              // the last byte on its data pins, which its registers that can only be written read as
	uint8_t potX, potY;       // the paddles, set by the machine
	uint8_t muted;            // a bit for each voice left out, set by the machine
	uint32_t busAge;
	struct SidVoice voice[3];
	int32_t low, band, high;  // the filter's outputs, with 8 bits below the point
	int32_t cutoff, damping;  // and what the registers make of it
	// The sound on its way to the samples: four cycles' sum, and the last SID_TAPS of those
	int32_t sum;
	uint8_t cycles, taps;     // cycles in the sum; and sums since the last sample
	uint8_t next;             // the oldest of
	int32_t past[SID_TAPS];
	int64_t steady;           // the level taken out of the output, as its capacitor does
};

void sidPower(struct Sid* s, enum SidModel model);
void sidReset(struct Sid* s);
void sidSetModel(struct Sid* s, enum SidModel model);
uint8_t sidRead(struct Sid* s, unsigned reg);
void sidWrite(struct Sid* s, unsigned reg, uint8_t data);
// Runs it for so many cycles, and adds the samples that come out to out (at most most of them); how many did.
size_t sidRun(struct Sid* s, uint32_t cycles, int16_t* out, size_t most);
void sidLoaded(struct Sid* s);

#endif
