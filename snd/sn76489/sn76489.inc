/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */

// The SN76489's steps (sn76489.h has its state). Included by each machine after it defines:
//   SN76489_NAME(x)           a prefix for the functions made here (e.g. sgPsg##x)
//   SN76489_TI                (optional) 1 for Texas Instruments' own chips, the SN76489A and SN76496:
//                             a tone period of 0 lasts 0x400 steps, and the noise is a 15-bit register
//                             fed from its last two bits. 0, the default, for the PSG in Sega's VDPs,
//                             as ares has it: a period of 0 lasts one step, and the noise register has
//                             16 bits, fed from bits 0 and 3.
//   SN76489_WRITTEN(s, data)  (optional) told of each byte written, before the chip takes it
// and gets SN76489_NAME(Power)(s), SN76489_NAME(Write)(s, data), SN76489_NAME(Clock)(s, output):
// one step of the chip, which takes one every 16 of its input clock's cycles, and
// SN76489_NAME(Loaded)(s): after a save state is put back into s, to bring what it says into range.

#ifndef SN76489_TI
#define SN76489_TI 0
#endif
#ifndef SN76489_WRITTEN
#define SN76489_WRITTEN(s, data) ((void) 0)
#endif

#include <string.h>

// One step: each channel's volume (0 loudest, 15 silent) as it sounds now.
static inline void SN76489_NAME(Clock)(struct Sn76489* s, uint8_t output[4]) {
	for (int n = 0; n < 3; ++n) {
		struct Sn76489Tone* t = &s->tone[n];
		if (!t->counter || !--t->counter) {
#if SN76489_TI
			t->counter = t->pitch ? t->pitch : 0x400;
#else
			t->counter = t->pitch;
#endif
			t->output ^= 1;
		}
		output[n] = t->output ? t->volume : 15;
	}
	struct Sn76489Noise* noise = &s->noise;
	if (!noise->counter || !--noise->counter) {
		static const uint16_t rates[3] = { 0x10, 0x20, 0x40 };
#if SN76489_TI
		noise->counter = noise->rate < 3 ? rates[noise->rate] : noise->pitch ? noise->pitch : 0x400;
#else
		noise->counter = noise->rate < 3 ? rates[noise->rate] : noise->pitch;
#endif
		// On the 0 to 1 transition.
		if (noise->flip ^= 1) {
			noise->output = noise->lfsr & 1;
#if SN76489_TI
			// The 15-bit register's last bit is heard two steps after it leaves: these 16 bits are
			// that register and the first of the two.
			unsigned const feedback = (noise->lfsr >> 1 & 1) ^ (noise->lfsr >> 2 & noise->enable & 1);
#else
			unsigned const feedback = (noise->lfsr & 1) ^ (noise->lfsr >> 3 & noise->enable & 1);
#endif
			noise->lfsr = (uint16_t) (feedback << 15 | noise->lfsr >> 1);
		}
	}
	output[3] = noise->output ? noise->volume : 15;
}

static void SN76489_NAME(Write)(struct Sn76489* s, uint8_t data) {
	SN76489_WRITTEN(s, data);
	if (data & 0x80) {
		s->latch.type = data >> 4 & 1;
		s->latch.channel = data >> 5 & 3;
		if (s->latch.type) {
			if (s->latch.channel < 3) {
				s->tone[s->latch.channel].volume = data & 15;
			} else {
				s->noise.volume = data & 15;
			}
			return;
		}
		if (s->latch.channel < 3) {
			struct Sn76489Tone* t = &s->tone[s->latch.channel];
			t->pitch = (uint16_t) ((t->pitch & ~0xf) | (data & 15));
		}
	} else if (!s->latch.type) {
		if (s->latch.channel < 3) {
			struct Sn76489Tone* t = &s->tone[s->latch.channel];
			t->pitch = (uint16_t) ((t->pitch & 0xf) | (data & 0x3f) << 4);
		}
	} else {
		return;
	}
	if (s->latch.channel == 2) {
		s->noise.pitch = s->tone[2].pitch;
	}
	if (s->latch.channel == 3) {
		s->noise.rate = data & 3;
		s->noise.enable = data >> 2 & 1;
		s->noise.lfsr = 0x8000;
	}
}

// After a save state is put back: the volumes to 0 to 15, as a machine takes them to be, and the latch
// and the noise's bits to theirs. (No-ops for any state the chip saved itself.)
static inline void SN76489_NAME(Loaded)(struct Sn76489* s) {
	for (int n = 0; n < 3; n++) {
		s->tone[n].volume &= 15;
	}
	s->noise.volume &= 15;
	s->noise.rate &= 3;
	s->noise.enable &= 1;
	s->latch.type &= 1;
	s->latch.channel &= 3;
}

static void SN76489_NAME(Power)(struct Sn76489* s) {
	memset(s, 0, sizeof(*s));
	memset(s->gain, 100, sizeof(s->gain));
	s->tone[0].volume = s->tone[1].volume = s->tone[2].volume = s->noise.volume = 15;
	s->noise.lfsr = 0x8000;
}
