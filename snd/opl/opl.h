/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_OPL_H
#define ARQULATORS_OPL_H

#include <stdint.h>

// Yamaha's OPL: the YM3526; the Y8950 of the MSX-AUDIO cartridges, which is one with ADPCM; and the YM3812, the OPL2,
// which is one with four waves to choose from. Its state; its steps are in opl.inc, which each machine includes with its
// prefix and the chip chosen.

struct OplSlot {
	uint32_t phase;         // 10.9 bits fixed point
	uint32_t step;          // what it moves by a sample
	int16_t output, prior;  // the last two samples, 13 bits, one's complement
	uint16_t envelope;      // 0 loudest to 511, 0.1875 dB each
	uint16_t level;         // total level and key scale level, in the same steps
	uint8_t state;          // enum OplState (opl.inc)
	uint8_t key;
	// Worked out from the registers and the state (Refresh in opl.inc)
	uint8_t rates[4];             // each state's rate, 0 to 15
	uint8_t scaling;              // what the key adds to four times the rate
	uint8_t high, low;            // the state's rate with that: its upper four bits and its lower two
	uint8_t sustain;              // the sustain level, 0 to 31, 3 dB each
	uint8_t tremolo, vibrato, feedback;
	uint8_t wave;                 // the YM3812's: 0 to 3
};

struct Opl {
	uint8_t regs[256];
	uint32_t clock;         // the envelopes' counter, a step a sample
	uint32_t noise;         // 23 bits
	uint16_t tremoloClock;  // 0 to 13439
	uint16_t vibratoClock;  // 0 to 8191
	uint16_t timers[2];     // samples until each overflows
	uint8_t address;
	uint8_t status;         // the flags, bits 3 to 6
	uint8_t csm;            // timer 1 has every slot keyed for this sample
	uint8_t spare;
	struct OplSlot slots[18];  // voice n's modulator is slot 2n and its carrier slot 2n + 1
	// The Y8950's ADPCM
	struct {
		uint32_t at;            // where in its memory
		uint32_t position;      // between two of its samples, in 1/65536; recording, the clocks since the last
		int32_t value, prior;   // the last two samples
		uint16_t step;          // the quantization width, 127 to 24576
		uint8_t busy;           // playing or recording
		uint8_t low;            // the lower half of the byte is next
		uint8_t byte;           // what is being played
		uint8_t latch, full;    // the data register, and whether the CPU has put something there that isn't played yet
		uint8_t unread;         // the reads still to come that give nothing yet
		uint8_t due, wait;      // the flags the CPU's last access to the memory gives, and the samples until they come
	} adpcm;
};

#endif
