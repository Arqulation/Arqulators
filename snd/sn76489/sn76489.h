/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_SN76489_H
#define ARQULATORS_SN76489_H

#include <stdint.h>

// The Texas Instruments SN76489 and the PSGs made like it: three tones and a noise channel. From
// arqGEN, a port of ares's, for arqGEN's SG-1000 and arqMOS's CreatiVision: its state. Its steps are
// in sn76489.inc, which each machine includes with its prefix and the chip's variant defined
// (sn76489.inc lists them).

struct Sn76489 {
	uint8_t gain[4];  // each channel's volume in percent (100 at power-on), for the mixing of whoever has the chip
	struct Sn76489Tone {
		uint8_t volume;
		uint16_t counter, pitch;
		uint8_t output;
	} tone[3];
	struct Sn76489Noise {
		uint8_t volume;
		uint16_t counter, pitch;
		uint8_t enable, rate;
		uint16_t lfsr;
		uint8_t flip, output;
	} noise;
	struct {
		uint8_t type, channel;
	} latch;
};

// Channel n's level, from a mixer's table of levels by attenuation, at the channel's gain.
static inline double sn76489Level(const struct Sn76489* s, const double* volume, const uint8_t output[4], int n) {
	return s->gain[n] == 100 ? volume[output[n]] : volume[output[n]] * s->gain[n] / 100.0;
}

#endif
