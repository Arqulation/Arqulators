/* Copyright (c) 2021 Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ymfm (BSD-3-Clause); see LICENSES/BSD-3-Clause-ymfm.txt. */
#ifndef ARQULATORS_OPM_H
#define ARQULATORS_OPM_H

#include <stdint.h>

// Yamaha's OPM, the YM2151, with the YM3012 DAC it plays through: its state. Its steps are in opm.inc,
// which each machine includes with its prefix defined (opm.inc lists the macros and the functions, how
// time passes, and where the behaviour comes from).

struct OpmOperator {
	uint32_t phase;        // 10.10 bits fixed point; 0 while the operator can't be heard before its next attack
	uint16_t attenuation;  // the envelope: 0 loudest to 0x3ff, 96 dB
	uint8_t state;         // enum OpmState (opm.inc)
	uint8_t tremolo;       // 1 if the LFO moves its level
	// Worked out from the registers (Refresh in opm.inc)
	uint32_t step;      // what the phase moves by a sample, without the LFO
	uint16_t level;     // the total level, as the envelope's steps
	uint16_t sustain;   // the sustain level, the same
	uint8_t rates[4];   // each state's rate with the key's scaling, 0 to 63
	int8_t detune;      // DT1, as the step's units
	uint8_t multiple;   // MUL doubled, 1 for a half
	uint16_t coarse;    // DT2, in 64ths of a semitone
};

struct OpmChannel {
	// M1, C1, M2, C2: the order they are made in (the registers have them M1, M2, C1, C2)
	struct OpmOperator operators[4];
	int16_t prior, last;  // the first operator's last two samples, for its feedback
};

struct Opm {
	uint8_t address;
	uint8_t status;         // bit 0 timer A's flag, bit 1 timer B's
	uint8_t part;           // the clocks since the last sample, 0 to 63
	uint8_t busy;           // the clocks the busy flag has left, 0 to 64
	uint8_t running[2];     // timers A and B
	uint8_t samples;        // the samples made, modulo 16: the divider ahead of timer B
	uint8_t csm;            // timer A keys every operator on for the next sample
	uint32_t left[2];       // the clocks each timer has left, 1 or more, or 0 when it's stopped
	uint32_t lines;         // the keys as register 0x08 has them, bit 4n + m for channel n's operator m
	uint32_t keys;          // the keys as the operators last took them
	uint8_t changed;        // a register was written since the last sample
	uint8_t active;         // the channels to be heard, as last looked at
	uint16_t looked;        // the samples since then, 0 to 4096
	uint16_t envelope;      // the envelopes' counter, 14 bits
	uint8_t envelopePart;   // the samples since it moved, 0 to 2
	uint8_t noiseCount;     // 0 to 31
	uint32_t noise;         // the noise's 17-bit register, and the 8 bits that left it last
	uint32_t lfo;           // 8.22 bits fixed point
	uint8_t noiseOut;       // the noise as channel 8 hears it
	uint8_t spare[3];
	uint8_t lfoNoise[256];  // the LFO's noise waveform, written a step ahead of where it's read
	uint8_t regs[0x100];    // (0x1a, which the chip hasn't, holds the PMD written to 0x19)
	struct OpmChannel channels[8];
};

#endif
