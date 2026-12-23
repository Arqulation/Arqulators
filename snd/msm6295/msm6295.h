/* Copyright (c) Mirko Buffoni, Aaron Giles, Andrew Gardner
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * After MAME 0.289 (BSD-3-Clause), commit f34f02505e32c1993c6a782b6814232cbfc74e36:
 * src/devices/sound/okim6295.h (Mirko Buffoni, Aaron Giles) and okiadpcm.h (Andrew Gardner, Aaron Giles);
 * see LICENSES/BSD-3-Clause-MAME.txt. */
#ifndef ARQULATORS_MSM6295_H
#define ARQULATORS_MSM6295_H

#include <stdint.h>

// Oki's MSM6295: four voices of 4-bit ADPCM from a sample ROM of up to 256 KiB, each played from start to
// end by its number in the table at the ROM's start. A port of MAME's, for arcade boards: its state. Its
// steps are in msm6295.inc, which each machine includes with its prefix and its sample ROM defined
// (msm6295.inc lists the macros, and what the output's levels are).

struct Msm6295Voice {
	uint32_t base;    // where its sample starts in the ROM, 18 bits
	uint32_t sample;  // the next nibble to play, from 0
	uint32_t count;   // the nibbles there are
	int16_t signal;   // the ADPCM decoder's level, -2048 to 2047
	uint8_t step;     // the ADPCM decoder's step size, 0 to 48
	uint8_t volume;   // the command's 4 bits: 0 loudest to 8, silent from 9
	uint8_t playing;
	uint8_t spare[3];
};

struct Msm6295 {
	struct Msm6295Voice voices[4];
	uint8_t command;  // a command's first byte, $80 and a sample's number, while its second is awaited; or 0
	uint8_t pin7;     // the SS pin: 1 high, a sample every 132 clocks; 0 low, every 165
	uint8_t spare[2];
};

#endif
