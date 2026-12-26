/* Copyright (c) R. Belmont, superctr
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 * After MAME 0.289's src/devices/sound/c352.cpp (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */
#ifndef ARQULATORS_C352_H
#define ARQULATORS_C352_H

#include <stdint.h>

// Namco's C352: 32 voices out of a ROM, of eight bits, plain or compressed, or noise, on four outputs. From arqCADE,
// for its Namco boards and arqPSX's. Its steps are in c352.inc, which each emulator includes in one file of its own.

enum { C352_VOICES = 32, C352_OUTPUTS = 4 };  // front left and right, rear left and right

struct C352 {                    // part of a board's state
	int64_t at;                  // how far it has run, in samples from the frame's start
	struct C352Voice {
		uint32_t place, part;
		int16_t last, before;
		uint16_t registers[8];   // the front's loudness, the rear's, the pace, the mode; bank, start, end and loop
		uint8_t loud[C352_OUTPUTS];  // where the loudness is on its way
	} voice[C352_VOICES];
	uint16_t noise, control;
	uint8_t spare[4];
};

#endif
