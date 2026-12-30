/* Copyright (c) Juergen Buchmueller, Manuel Abadia
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's sound/saa1099.cpp (BSD-3-Clause), by way of arqCADE's. */

#include "saa1099.h"

#include <string.h>

enum { PITCH = 0x08, OCTAVE = 0x10, TONES = 0x14, NOISES = 0x15, HISS = 0x16, ENVELOPE = 0x18, ALL = 0x1C };
enum { REVERSED = 1, COARSE = 0x10, ASKED = 0x20, SHAPED = 0x80, LONGEST = 511 << 8 };

void saa1099Power(struct Saa1099* s) {
	memset(s, 0, sizeof(*s));
	s->noise[0].bits = s->noise[1].bits = ~0u;
}

static int32_t halfWave(const struct Saa1099* s, unsigned n) {  // in clocks
	return (511 - s->regs[PITCH + n]) << (8 - (s->regs[OCTAVE + n / 2] >> (n & 1) * 4 & 7));
}

static unsigned shape(unsigned kind, unsigned step) {
	unsigned const up = step & 15;
	bool const again = kind & 1;
	switch (kind >> 1) {
	case 0: return again ? 15 : 0;
	case 1: return again || step < 16 ? 15 - up : 0;
	case 2: return again || step < 32 ? step & 16 ? 15 - up : up : 0;
	default: return again || step < 16 ? up : 0;
	}
}

static void envelopeStep(struct Saa1099* s, unsigned n) {
	unsigned const how = s->regs[ENVELOPE + n], mask = how & COARSE ? 14 : 15;
	if (!(how & SHAPED)) {
		s->volume[n][0] = s->volume[n][1] = 16;
		return;
	}
	s->step[n] = (uint8_t) (((s->step[n] + 1) & 63) | (s->step[n] & 32));  // (the second half of it goes on for ever)
	unsigned const level = shape(how >> 1 & 7, s->step[n]);
	s->volume[n][0] = (uint8_t) (level & mask);
	s->volume[n][1] = (uint8_t) ((how & REVERSED ? 15 - level : level) & mask);
}

static void sampleNext(struct Saa1099* s, int32_t* left, int32_t* right) {
	for (unsigned n = 0; n < SAA1099_CHANNELS; n++) {
		if (s->tone[n].left <= 0) {
			s->tone[n].left += halfWave(s, n), s->tone[n].high ^= 1;
			if (n % 3 == 1 && !(s->regs[ENVELOPE + n / 3] & ASKED)) {
				envelopeStep(s, n / 3);
			}
		}
		s->tone[n].left -= SAA1099_SAMPLE;
		unsigned const high = s->tone[n].high, hiss = s->noise[n / 3].bits & 1;
		bool const tone = s->regs[TONES] >> n & 1, noise = s->regs[NOISES] >> n & 1;
		unsigned const parts = noise ? tone ? high << hiss : hiss : tone ? high : 0;  // both: the noise halves the tone
		if (parts && !(s->muted >> n & 1)) {
			*left += (s->regs[n] & 15) * 32767 / 16 * s->volume[n / 3][0] / 16 / (int) parts;
			*right += (s->regs[n] >> 4) * 32767 / 16 * s->volume[n / 3][1] / 16 / (int) parts;
		}
	}
	for (unsigned n = 0; n < 2; n++) {
		unsigned const kind = s->regs[HISS] >> n * 4 & 3;
		if (s->noise[n].left <= 0) {
			s->noise[n].left += kind < 3 ? 256 << kind : halfWave(s, n * 3);
			s->noise[n].bits = s->noise[n].bits << 1 | ((s->noise[n].bits >> 17 ^ s->noise[n].bits >> 10) & 1);
		}
		s->noise[n].left -= SAA1099_SAMPLE;
	}
}

void saa1099Step(struct Saa1099* s, int32_t* left, int32_t* right) {
	*left = *right = 0;
	if (s->regs[ALL] & 1) {
		sampleNext(s, left, right);
	}
}

void saa1099Write(struct Saa1099* s, unsigned port, uint8_t data) {
	if (port & 1) {
		s->select = data & 31;
		for (unsigned n = 0; n < 2 && (s->select & ~1u) == ENVELOPE; n++) {
			if (s->regs[ENVELOPE + n] & ASKED) {
				envelopeStep(s, n);
			}
		}
		return;
	}
	s->regs[s->select] = data;
	if ((s->select & ~1u) == ENVELOPE) {
		s->step[s->select & 1] = 0;
	} else if (s->select == ALL && data & 2) {
		for (unsigned n = 0; n < SAA1099_CHANNELS; n++) {
			s->tone[n].high = 0, s->tone[n].left = halfWave(s, n);
		}
	}
}

static int32_t within(int32_t clocks) {
	return clocks <= -SAA1099_SAMPLE ? 0 : clocks > LONGEST ? LONGEST : clocks;
}

void saa1099Loaded(struct Saa1099* s) {
	s->select &= 31;
	for (unsigned n = 0; n < SAA1099_CHANNELS; n++) {
		s->tone[n].left = within(s->tone[n].left), s->tone[n].high &= 1;
	}
	for (unsigned n = 0; n < 2; n++) {
		s->noise[n].left = within(s->noise[n].left);
		s->step[n] &= 63;
		for (unsigned side = 0; side < 2; side++) {
			s->volume[n][side] = s->volume[n][side] > 16 ? 16 : s->volume[n][side];
		}
	}
}
