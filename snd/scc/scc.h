/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_SCC_H
#define ARQULATORS_SCC_H

#include <stdint.h>

// Konami's SCC, the K051649: five channels, each playing a wave of 32 signed bytes, in MSX cartridges and
// on arcade boards. Its state. Its steps are in scc.inc, which each machine includes with its prefix
// defined (scc.inc lists what it gets). Konami published nothing on it; it's written from what is known of
// its registers, with MAME's k051649.cpp (BSD-3-Clause, Bryan McPhail) read for how it behaves, never for
// code.

enum { SCC_CHANNELS = 5, SCC_WAVE = 32 };

struct Scc {
	// Each channel's wave. The K051649's fourth and fifth channels have one between them, kept in both.
	int8_t wave[SCC_CHANNELS][SCC_WAVE];
	// Each channel's 12-bit period, the clocks it is into its wave's step, and that step (0 to 31)
	uint16_t period[SCC_CHANNELS], count[SCC_CHANNELS];
	uint8_t position[SCC_CHANNELS];
	uint8_t volume[SCC_CHANNELS];
	// The channels on (bit n channel n), and the test register
	uint8_t keys, test;
};

#endif
