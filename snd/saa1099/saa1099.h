/* Copyright (c) Juergen Buchmueller, Manuel Abadia
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's sound/saa1099.cpp (BSD-3-Clause), by way of arqCADE's. */
#ifndef ARQULATORS_SAA1099_H
#define ARQULATORS_SAA1099_H

#include <stdbool.h>
#include <stdint.h>

// Philips' SAA1099: six square waves, two noises and two envelopes, with a volume of its own for each channel on either side.

enum { SAA1099_SAMPLE = 256, SAA1099_CHANNELS = 6 };  // (its clocks a sample)

struct Saa1099 {                  // part of a save state
	struct {
		int32_t left;             // clocks to the end of this half of the wave
		uint8_t high, spare[3];
	} tone[SAA1099_CHANNELS];
	struct {
		int32_t left;
		uint32_t bits;
	} noise[2];
	uint8_t regs[32], select;
	uint8_t step[2], volume[2][2];  // of the envelopes, one for three channels each: left and right, 16 for as loud as the channel is
	uint8_t muted;                  // a bit a channel: the player's choice, not the chip's
};

void saa1099Power(struct Saa1099* s);
// The next sample. All six channels at their loudest come to 184,290 on a side.
void saa1099Step(struct Saa1099* s, int32_t* left, int32_t* right);
void saa1099Write(struct Saa1099* s, unsigned port, uint8_t data);  // 1: which register; 0: what goes into it
void saa1099Loaded(struct Saa1099* s);

#endif
