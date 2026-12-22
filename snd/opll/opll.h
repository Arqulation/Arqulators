/* Copyright (c) 2001-2026 Mitsutaka Okazaki
 * Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * After emu2413 (MIT) and ares (ISC); see LICENSES/MIT-emu2413.txt and LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_OPLL_H
#define ARQULATORS_OPLL_H

#include <stdint.h>

// Yamaha's OPLL: the YM2413, and the six-voice one in Konami's VRC7. For arqGEN's Master System and
// arqNES's VRC7 and karaoke boards: its state. Its steps are in opll.inc, which each machine includes
// with its prefix and the chip's variant defined (opll.inc lists them, and where the behaviour comes
// from).

struct OpllSlot {
	uint32_t phase;         // 10.9 bits fixed point
	int16_t output, prior;  // the last two samples, 12 bits, one's complement
	uint8_t envelope;       // 0 loudest to 127, 0.375 dB each
	uint8_t state;          // enum OpllState (opll.inc)
	uint8_t key;
	// Worked out from the registers, the state and the vibrato (Refresh in opll.inc)
	uint8_t level;                // total level or volume, and key scale level, as the envelope's steps
	uint32_t step;                // what the phase moves by a sample
	uint8_t rates[5];             // each state's rate, 0 to 15
	uint8_t scaling;              // what the key adds to four times the rate
	uint8_t high, low, divider;   // the state's rate with that: its upper four bits, its lower two, its shift
	uint8_t sustain;              // the sustain level, 0 to 15
	uint8_t tremolo;              // 0, or 255 for a mask
	uint8_t vibrato, waveform, feedback;
	uint8_t single;               // a drum of its own: keyed off as a carrier is
	uint8_t spare;
};

struct Opll {
	uint8_t gain[9];  // each voice's volume in percent (100 at power-on, as the chip is); in rhythm mode 6-8 its drums
	uint8_t address;
	uint8_t regs[0x40];
	uint16_t clock;         // the envelopes' counter, a step a sample
	uint16_t tremoloClock;  // 0 to 13439
	uint16_t vibratoClock;  // 0 to 8191
	uint32_t noise;         // 23 bits
	int16_t levels[9];      // each voice's last sample, as Clock added it up
	uint16_t spare;
	// Voice n's modulator is slot 2n and its carrier slot 2n + 1
	struct OpllSlot slots[18];
};

#endif
