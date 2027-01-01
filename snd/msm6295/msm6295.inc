/* Copyright (c) Mirko Buffoni, Aaron Giles, Andrew Gardner
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * After MAME 0.289 (BSD-3-Clause), commit f34f02505e32c1993c6a782b6814232cbfc74e36:
 * src/devices/sound/okim6295.cpp (Mirko Buffoni, Aaron Giles) and okiadpcm.cpp (Andrew Gardner, Aaron
 * Giles); see LICENSES/BSD-3-Clause-MAME.txt. */

// The MSM6295's steps (msm6295.h has its state). Included by each machine after it defines:
//   MSM6295_NAME(x)       a prefix for the functions made here (e.g. boardOki##x)
//   MSM6295_BUS           the type passed through to MSM6295_ROM (the machine)
//   MSM6295_ROM(m, s, a)  the sample ROM's byte at address a (0 to $3FFFF) for the chip s: through the
//                         board's banks if it has them, and as the board mirrors a ROM smaller than that.
//                         a is a plain variable, so it may be used more than once.
//   MSM6295_FINE          (optional) 1 for the voices' levels with the volume's fraction, in 32nds of a
//                         step; 0, the default, for whole steps, as MAME adds them up (see below)
//   MSM6295_ONE_BYTE      (optional) true where samples of a single byte are to be played (see below)
// and gets MSM6295_NAME(Power)(s, pin7), MSM6295_NAME(Reset)(s): the reset pin, which stops the voices;
// MSM6295_NAME(Pin7)(s, high): the SS pin, which a board may move at any time; MSM6295_NAME(Divider)(s):
// the clocks each sample takes, 132 or 165; MSM6295_NAME(Write)(m, s, data): a command byte;
// MSM6295_NAME(Read)(s): the status, bit n set while voice n plays, the upper four bits set;
// MSM6295_NAME(Run)(m, s, out, n), which makes the next n samples into out[0] to out[n - 1] and gives 0
// when every one of them is 0; and MSM6295_NAME(Loaded)(s), to call after a save state is put back into s
// (a crafted one checked, a saved one unchanged).
//
// The samples are the chip's own, one every Divider clocks, for the machine to resample. It runs the chip
// up to the time of each write, read, change of bank and change of pin 7 before making it: a voice reads
// the ROM as it goes, and the status shows the samples already made.
//
// Levels. The decoder gives a voice 12 bits, -2048 to 2047, and its volume takes some of that away, by
// 32nds: 32, 22, 16, 11, 8, 6, 4, 3, 2 and then 0 for the last seven. A sample here is the sum of the four
// voices in steps of that 12-bit scale, not clipped: -8192 to 8188. One voice at its loudest fills the
// chip's 12-bit DAC, so full scale is 2048. (What the chip does with a sum past it is not known here; MAME
// doesn't clip it either.) MAME drops each voice's fraction, toward 0, before it adds them, and so does
// this: MAME's level, where 1.0 is full scale, is exactly out[n] / 2048.0, before the route's gain. With
// MSM6295_FINE the fractions stay: each voice is its 12 bits times its volume's 32nds, a sample is -262144
// to 262016, full scale is 65536, and out[n] / 65536.0 may differ from MAME's level by less than a step
// for each voice.
//
// (MAME runs its stream at the clock divided by 132 or 165 with the fraction of a hertz dropped.)
//
// A command is two bytes: $80 and the sample's number, then the voices to start (bits 4 to 7 for voices 0
// to 3) and their volume. Or it is one, with bit 7 clear, that stops the voices of bits 3 to 6. A voice
// that is playing is not started again: it has to end or be stopped first. The table at the ROM's start
// has 8 bytes for each sample: its first and last bytes' addresses, three bytes each with the highest
// first, and two unused. One whose last address isn't past its first isn't played. (But where a machine
// defines MSM6295_ONE_BYTE as something true, one whose two addresses are the same is that byte. Programs
// that start such a sample and then wait for the status to show it say that the chip plays it.)

#ifndef MSM6295_FINE
#define MSM6295_FINE 0
#endif
#ifndef MSM6295_ONE_BYTE
#define MSM6295_ONE_BYTE 0
#endif

#include <stdbool.h>
#include <string.h>

#ifndef ARQULATORS_MSM6295_TABLES
#define ARQULATORS_MSM6295_TABLES
// Each volume, in 32nds. The manual gives nine, about 3 dB apart; past those there is silence.
static const uint8_t msm6295Volumes[16] = { 32, 22, 16, 11, 8, 6, 4, 3, 2, 0, 0, 0, 0, 0, 0, 0 };

// How a nibble's lower three bits move the step size
static const int8_t msm6295Moves[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

// What each nibble adds to the level at each of the 49 step sizes: an eighth of the step, and its half
// quarter, half and whole for the nibble's bits 0 to 2, each with its fraction dropped; bit 3 is the sign.
// A step size is 16 times 1.1 to the power of its number, with its fraction dropped.
#define MSM6295_ADDS(s, n) ((s) / 8 + ((n) & 1) * ((s) / 4) + ((n) >> 1 & 1) * ((s) / 2) + ((n) >> 2) * (s))
#define MSM6295_STEP(s) { \
	MSM6295_ADDS(s, 0), MSM6295_ADDS(s, 1), MSM6295_ADDS(s, 2), MSM6295_ADDS(s, 3), \
	MSM6295_ADDS(s, 4), MSM6295_ADDS(s, 5), MSM6295_ADDS(s, 6), MSM6295_ADDS(s, 7), \
	-MSM6295_ADDS(s, 0), -MSM6295_ADDS(s, 1), -MSM6295_ADDS(s, 2), -MSM6295_ADDS(s, 3), \
	-MSM6295_ADDS(s, 4), -MSM6295_ADDS(s, 5), -MSM6295_ADDS(s, 6), -MSM6295_ADDS(s, 7) }
static const int16_t msm6295Adds[49][16] = {
	MSM6295_STEP(16), MSM6295_STEP(17), MSM6295_STEP(19), MSM6295_STEP(21), MSM6295_STEP(23), MSM6295_STEP(25),
	MSM6295_STEP(28), MSM6295_STEP(31), MSM6295_STEP(34), MSM6295_STEP(37), MSM6295_STEP(41), MSM6295_STEP(45),
	MSM6295_STEP(50), MSM6295_STEP(55), MSM6295_STEP(60), MSM6295_STEP(66), MSM6295_STEP(73), MSM6295_STEP(80),
	MSM6295_STEP(88), MSM6295_STEP(97), MSM6295_STEP(107), MSM6295_STEP(118), MSM6295_STEP(130), MSM6295_STEP(143),
	MSM6295_STEP(157), MSM6295_STEP(173), MSM6295_STEP(190), MSM6295_STEP(209), MSM6295_STEP(230), MSM6295_STEP(253),
	MSM6295_STEP(279), MSM6295_STEP(307), MSM6295_STEP(337), MSM6295_STEP(371), MSM6295_STEP(408), MSM6295_STEP(449),
	MSM6295_STEP(494), MSM6295_STEP(544), MSM6295_STEP(598), MSM6295_STEP(658), MSM6295_STEP(724), MSM6295_STEP(796),
	MSM6295_STEP(876), MSM6295_STEP(963), MSM6295_STEP(1060), MSM6295_STEP(1166), MSM6295_STEP(1282), MSM6295_STEP(1411),
	MSM6295_STEP(1552),
};
#undef MSM6295_STEP
#undef MSM6295_ADDS
#endif

static void MSM6295_NAME(Power)(struct Msm6295* s, bool pin7) {
	memset(s, 0, sizeof(*s));
	s->pin7 = pin7;
}

// (A command's first byte stays, as in MAME.)
static inline void MSM6295_NAME(Reset)(struct Msm6295* s) {
	for (int n = 0; n < 4; n++) {
		s->voices[n].playing = 0;
	}
}

static inline void MSM6295_NAME(Pin7)(struct Msm6295* s, bool high) {
	s->pin7 = high;
}

static inline unsigned MSM6295_NAME(Divider)(const struct Msm6295* s) {
	return s->pin7 ? 132 : 165;
}

static inline uint8_t MSM6295_NAME(Read)(const struct Msm6295* s) {
	uint8_t status = 0xF0;
	for (int n = 0; n < 4; n++) {
		status |= (uint8_t) (s->voices[n].playing << n);
	}
	return status;
}

// Three bytes of the table, of which 18 bits count
static inline uint32_t MSM6295_NAME(Place)(MSM6295_BUS* m, struct Msm6295* s, uint32_t a) {
	uint32_t place = 0;
	for (uint32_t const end = a + 3; a < end; a++) {
		place = place << 8 | (uint8_t) MSM6295_ROM(m, s, a);
	}
	(void) m;
	(void) s;
	return place & 0x3FFFF;
}

static void MSM6295_NAME(Write)(MSM6295_BUS* m, struct Msm6295* s, uint8_t data) {
	if (s->command) {
		uint32_t const entry = (s->command & 0x7Fu) * 8;
		s->command = 0;
		for (int n = 0; n < 4; n++) {
			struct Msm6295Voice* const v = &s->voices[n];
			if (!(data >> (4 + n) & 1) || v->playing) {
				continue;
			}
			uint32_t const first = MSM6295_NAME(Place)(m, s, entry), last = MSM6295_NAME(Place)(m, s, entry + 3);
			if (first < last || (MSM6295_ONE_BYTE && first == last)) {
				v->playing = 1;
				v->base = first;
				v->sample = 0;
				v->count = 2 * (last - first + 1);
				v->signal = 0;
				v->step = 0;
				v->volume = data & 15;
			}
		}
	} else if (data & 0x80) {
		s->command = data;
	} else {
		for (int n = 0; n < 4; n++) {
			if (data >> (3 + n) & 1) {
				s->voices[n].playing = 0;
			}
		}
	}
}

// Up to n samples of a voice that plays, added to out
static inline void MSM6295_NAME(Voice)(MSM6295_BUS* m, struct Msm6295* s, struct Msm6295Voice* v, int32_t* out, uint32_t n) {
	uint32_t sample = v->sample;
	uint32_t const left = v->count - sample, end = sample + (n < left ? n : left);
	int32_t const volume = msm6295Volumes[v->volume];
	if (volume) {
		int32_t signal = v->signal;
		int step = v->step;
		unsigned byte = 0;
		bool have = false;
		for (; sample < end; sample++) {
			// The upper nibble plays first
			if (!have || !(sample & 1)) {
				uint32_t const a = (v->base + (sample >> 1)) & 0x3FFFF;
				byte = (uint8_t) MSM6295_ROM(m, s, a);
				have = true;
			}
			unsigned const nibble = sample & 1 ? byte & 15 : byte >> 4;
			signal += msm6295Adds[step][nibble];
			signal = signal > 2047 ? 2047 : signal < -2048 ? -2048 : signal;
			step += msm6295Moves[nibble & 7];
			step = step > 48 ? 48 : step < 0 ? 0 : step;
#if MSM6295_FINE
			*out++ += signal * volume;
#else
			*out++ += signal * volume / 32;
#endif
		}
		v->signal = (int16_t) signal;
		v->step = (uint8_t) step;
	}
	// (Nothing can hear what a silent voice's decoder does: its volume stays until it starts again.)
	v->sample = end;
	v->playing = end < v->count;
	(void) m;
	(void) s;
}

static bool MSM6295_NAME(Run)(MSM6295_BUS* m, struct Msm6295* s, int32_t* out, uint32_t n) {
	bool sounds = false;
	memset(out, 0, n * sizeof(*out));
	if (!n) {
		return false;
	}
	for (int i = 0; i < 4; i++) {
		struct Msm6295Voice* const v = &s->voices[i];
		if (v->playing) {
			sounds |= msm6295Volumes[v->volume] != 0;
			MSM6295_NAME(Voice)(m, s, v, out, n);
		}
	}
	return sounds;
}

// After a save state is put back: each field to what the chip can give it, so that a state from elsewhere
// can't read past a table or the ROM, or play past its sample's end. (No-ops for any state the chip saved
// itself.)
static inline void MSM6295_NAME(Loaded)(struct Msm6295* s) {
	for (int n = 0; n < 4; n++) {
		struct Msm6295Voice* const v = &s->voices[n];
		v->base &= 0x3FFFF;
		v->count = v->count > 0x80000 ? 0x80000 : v->count & ~1u;
		v->sample = v->sample > v->count ? v->count : v->sample;
		v->playing = v->playing && v->sample < v->count;
		v->signal = (int16_t) (v->signal < -2048 ? -2048 : v->signal > 2047 ? 2047 : v->signal);
		v->step = v->step > 48 ? 48 : v->step;
		v->volume &= 15;
	}
	s->command = s->command & 0x80 ? s->command : 0;
	s->pin7 = s->pin7 != 0;
}

#undef MSM6295_NAME
#undef MSM6295_BUS
#undef MSM6295_ROM
#undef MSM6295_FINE
#undef MSM6295_ONE_BYTE
