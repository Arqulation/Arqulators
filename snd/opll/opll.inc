/* Copyright (c) 2001-2026 Mitsutaka Okazaki
 * Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * After emu2413 (MIT) and ares (ISC); see LICENSES/MIT-emu2413.txt and LICENSES/ISC-ares.txt. */

// The OPLL's steps (opll.h has its state). Included by each machine after it defines:
//   OPLL_NAME(x)                     a prefix for the functions made here (e.g. msOpll##x)
//   OPLL_ROM                         (optional) the instruments: 18 rows of 8 bytes laid out as registers
//                                    0x00-0x07, instruments 1 to 15 then the bass drum, the hi-hat and
//                                    snare drum, and the tom-tom and top cymbal. opllRomYm2413, the
//                                    default, or opllRomVrc7.
//   OPLL_VOICES                      (optional) 9, the default, or 6 for the VRC7, which has neither the
//                                    last three voices nor the rhythm mode.
//   OPLL_WRITTEN(y, address, data)   (optional) told of each data byte written, before the chip takes it
// and gets OPLL_NAME(Power)(y), OPLL_NAME(Address)(y, address), OPLL_NAME(Write)(y, data) (to the
// address last given), OPLL_NAME(Clock)(y): one sample, which the chip makes every 72 of its input
// clock's cycles, the sum of the voices (each -2044 to 2040, a drum twice that), also left one by one in
// y->levels, and OPLL_NAME(Loaded)(y): after a save state is put back into y, to bring what it says into
// range. It can be included more than once, for a machine with both chips: the settings are undefined
// at its end.
//
// The chip's own pins give the sum upside down (a positive level pulls them down).
//
// Where the behaviour comes from. The YM2413 Application Manual where it says; otherwise what Wouter
// Vermaelen (andete) measured on a YM2413 (github.com/andete/ym2413, results/), the key-on's damping
// and the test register's phase as Mitsutaka Okazaki recorded them from a YM2413B (emu2413's wiki), and
// NESdev's VRC7 page for the test register. The structure is emu2413's, the 9-bit output ares's. Where
// this differs from both or from one, and what none of those settle:
//   - Key scale level: the manual's Table III-5 to the 0.375 dB. (emu2413 rounds up to 1.1 dB of it
//     away.) Open: which way round its two bits are. Table III-4 gives D7 alone 1.5 dB an octave and D6
//     alone 3 dB, as ares has it; andete measured the opposite on a YM2413 (results/20151216/ksl.txt),
//     as emu2413 has it. Here as measured: opllKeyScales is the one line that says so.
//   - Damping: rate 12, the manual's 10 ms, for the modulator as for the carrier, each until its own
//     envelope is at 124, where andete finds the attack to start.
//   - A modulator is not released with its key: it goes on to its sustain level, and past it if its
//     tone is percussive. (Measured; emu2413 stops it there.)
//   - An envelope at 124 or more is silent, and the attenuation stops at 127.
//   - The output has 9 bits and two zeros. Measured, the zeros are half a step apart.
//   - The snare drum's sustain level is the ROM dump's 4. (emu2413 has 6: with its decay and release rates
//     alike it sounds the same.)
//   - The hi-hat and the snare drum each take the noise as it is in their own slot, 3 steps apart.
//   - Open: whether the snare drum's phase is its own slot's (here, as in emu2413 and ares) or the
//     hi-hat's, and what the rhythm mode's switch does to a note being played.

#ifndef OPLL_ROM
#define OPLL_ROM opllRomYm2413
#endif
#ifndef OPLL_VOICES
#define OPLL_VOICES 9
#endif
#ifndef OPLL_WRITTEN
#define OPLL_WRITTEN(y, address, data) ((void) 0)
#endif

#include <math.h>
#include <stdbool.h>
#include <string.h>

#ifndef ARQULATORS_OPLL_TABLES
#define ARQULATORS_OPLL_TABLES
enum OpllState { OPLL_DAMP, OPLL_ATTACK, OPLL_DECAY, OPLL_SUSTAIN, OPLL_RELEASE };

// The YM2413's, from a dump of the chip's ROM (siliconpr0n.org, "YM2413 and VRC7 Instrument ROM Dumps").
__attribute__((unused)) static const uint8_t opllRomYm2413[18][8] = {
	{0x71, 0x61, 0x1e, 0x17, 0xd0, 0x78, 0x00, 0x17},  // violin
	{0x13, 0x41, 0x1a, 0x0d, 0xd8, 0xf7, 0x23, 0x13},  // guitar
	{0x13, 0x01, 0x99, 0x00, 0xf2, 0xc4, 0x11, 0x23},  // piano
	{0x31, 0x61, 0x0e, 0x07, 0xa8, 0x64, 0x70, 0x27},  // flute
	{0x32, 0x21, 0x1e, 0x06, 0xe0, 0x76, 0x00, 0x28},  // clarinet
	{0x31, 0x22, 0x16, 0x05, 0xe0, 0x71, 0x00, 0x18},  // oboe
	{0x21, 0x61, 0x1d, 0x07, 0x82, 0x81, 0x10, 0x07},  // trumpet
	{0x23, 0x21, 0x2d, 0x14, 0xa2, 0x72, 0x00, 0x07},  // organ
	{0x61, 0x61, 0x1b, 0x06, 0x64, 0x65, 0x10, 0x17},  // horn
	{0x41, 0x61, 0x0b, 0x18, 0x85, 0xf7, 0x71, 0x07},  // synthesizer
	{0x13, 0x01, 0x83, 0x11, 0xfa, 0xe4, 0x10, 0x04},  // harpsichord
	{0x17, 0xc1, 0x24, 0x07, 0xf8, 0xf8, 0x22, 0x12},  // vibraphone
	{0x61, 0x50, 0x0c, 0x05, 0xc2, 0xf5, 0x20, 0x42},  // synthesizer bass
	{0x01, 0x01, 0x55, 0x03, 0xc9, 0x95, 0x03, 0x02},  // acoustic bass
	{0x61, 0x41, 0x89, 0x03, 0xf1, 0xe4, 0x40, 0x13},  // electric guitar
	{0x01, 0x01, 0x18, 0x0f, 0xdf, 0xf8, 0x6a, 0x6d},  // bass drum
	{0x01, 0x01, 0x00, 0x00, 0xc8, 0xd8, 0xa7, 0x48},  // hi-hat, snare drum
	{0x05, 0x01, 0x00, 0x00, 0xf8, 0xaa, 0x59, 0x55},  // tom-tom, top cymbal
};

// The VRC7's, from the same dumps, as NESdev's VRC7 page has them.
__attribute__((unused)) static const uint8_t opllRomVrc7[18][8] = {
	{0x03, 0x21, 0x05, 0x06, 0xe8, 0x81, 0x42, 0x27},
	{0x13, 0x41, 0x14, 0x0d, 0xd8, 0xf6, 0x23, 0x12},
	{0x11, 0x11, 0x08, 0x08, 0xfa, 0xb2, 0x20, 0x12},
	{0x31, 0x61, 0x0c, 0x07, 0xa8, 0x64, 0x61, 0x27},
	{0x32, 0x21, 0x1e, 0x06, 0xe1, 0x76, 0x01, 0x28},
	{0x02, 0x01, 0x06, 0x00, 0xa3, 0xe2, 0xf4, 0xf4},
	{0x21, 0x61, 0x1d, 0x07, 0x82, 0x81, 0x11, 0x07},
	{0x23, 0x21, 0x22, 0x17, 0xa2, 0x72, 0x01, 0x17},
	{0x35, 0x11, 0x25, 0x00, 0x40, 0x73, 0x72, 0x01},
	{0xb5, 0x01, 0x0f, 0x0f, 0xa8, 0xa5, 0x51, 0x02},
	{0x17, 0xc1, 0x24, 0x07, 0xf8, 0xf8, 0x22, 0x12},
	{0x71, 0x23, 0x11, 0x06, 0x65, 0x74, 0x18, 0x16},
	{0x01, 0x02, 0xd3, 0x05, 0xc9, 0x95, 0x03, 0x02},
	{0x61, 0x63, 0x0c, 0x00, 0x94, 0xc0, 0x33, 0xf6},
	{0x21, 0x72, 0x0d, 0x00, 0xc1, 0xd5, 0x56, 0x06},
	{0x01, 0x01, 0x18, 0x0f, 0xdf, 0xf8, 0x6a, 0x6d},
	{0x01, 0x01, 0x00, 0x00, 0xc8, 0xd8, 0xa7, 0x68},
	{0x05, 0x01, 0x00, 0x00, 0xf8, 0xaa, 0x59, 0x55},
};

// The manual's MULTI, doubled.
static const uint8_t opllMultiples[16] = {1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30};

// The manual's key scale level at 6 dB an octave, by the F-number's top four bits: what block 0 lacks
// to have any, in the envelope's steps. (A block adds 16.)
static const uint8_t opllKeyLevels[16] = {112, 64, 48, 38, 32, 26, 22, 18, 16, 12, 10, 8, 6, 4, 2, 0};

// How far those are shifted down for each setting: 0 for none, then 1.5, 3 and 6 dB an octave as measured.
// (As the manual's Table III-4 prints it: {0, 1, 2, 0}.)
static const uint8_t opllKeyScales[4] = {0, 2, 1, 0};

// How the vibrato moves the F-number's double, by its top three bits: 14 cents at most.
static const int8_t opllVibrato[8][8] = {
	{0, 0, 0, 0, 0, 0, 0, 0},
	{0, 0, 1, 0, 0, 0, -1, 0},
	{0, 1, 2, 1, 0, -1, -2, -1},
	{0, 1, 3, 1, 0, -1, -3, -1},
	{0, 2, 4, 2, 0, -2, -4, -2},
	{0, 2, 5, 2, 0, -2, -5, -2},
	{0, 3, 6, 3, 0, -3, -6, -3},
	{0, 3, 7, 3, 0, -3, -7, -3},
};

// Which of 8 turns an envelope moves in, by the rate's lower two bits: bit n for turn n.
static const uint8_t opllTurns[4] = {0xaa, 0xba, 0xee, 0xfe};

// A period of each waveform as attenuation, 256 steps for 6 dB, with bit 15 for the sign. The second
// one's lower half is zero, with its sign.
static uint16_t opllSine[2][1024];
// 2 to the power of -n/256, times 2048.
static uint16_t opllPower[256];

static inline void opllTables(void) {
	if (opllPower[0]) {
		return;
	}
	for (unsigned n = 0; n < 256; ++n) {
		double const sine = sin((2 * n + 1) * 3.14159265358979323846 / 1024);
		uint16_t const level = (uint16_t) (-256 * log(sine) / log(2) + 0.5);
		opllSine[0][n] = opllSine[0][511 - n] = opllSine[1][n] = opllSine[1][511 - n] = level;
		opllSine[0][512 + n] = opllSine[0][1023 - n] = level | 0x8000;
		opllSine[1][512 + n] = opllSine[1][1023 - n] = 0x8fff;
	}
	for (unsigned n = 256; n--;) {
		opllPower[n] = (uint16_t) (1024 * pow(2, (255 - n) / 256.0) + 0.5);
	}
}
#endif

#define OPLL_Y struct Opll* y
#define OPLL_S struct OpllSlot* s

// The state's rate with the key's scaling, and how long it waits between steps.
static inline void OPLL_NAME(Pace)(OPLL_S) {
	unsigned const rate = s->rates[s->state];
	unsigned const sum = rate + (s->scaling >> 2);
	s->high = (uint8_t) (!rate ? 0 : sum < 15 ? sum : 15);
	s->low = s->scaling & 3;
	s->divider = s->high < 13 ? (uint8_t) (13 - s->high) : 0;
}

static inline void OPLL_NAME(Enter)(OPLL_S, unsigned state) {
	s->state = (uint8_t) state;
	OPLL_NAME(Pace)(s);
}

static inline bool OPLL_NAME(Rhythm)(const struct Opll* y) {
	return OPLL_VOICES == 9 && (y->regs[0x0e] & 0x20);
}

static void OPLL_NAME(Step)(const struct Opll* y, OPLL_S, unsigned voice, const uint8_t* tone) {
	unsigned const high = y->regs[0x20 + voice], fnumber = (high & 1u) << 8 | y->regs[0x10 + voice];
	int const vibrato = s->vibrato ? opllVibrato[fnumber >> 6][y->vibratoClock >> 10] : 0;
	s->step = ((uint32_t) ((int) fnumber * 2 + vibrato) * opllMultiples[*tone & 15] << (high >> 1 & 7) >> 2) & 0x7ffff;
}

// The voice's tone: the custom one, one of the ROM's, or its drums'.
static inline const uint8_t* OPLL_NAME(Tone)(const struct Opll* y, unsigned voice) {
	unsigned const tone = y->regs[0x30 + voice] >> 4;
	return OPLL_NAME(Rhythm)(y) && voice >= 6 ? (OPLL_ROM)[15 + voice - 6] : tone ? (OPLL_ROM)[tone - 1] : y->regs;
}

// What a voice's two slots take from the registers.
static void OPLL_NAME(Refresh)(OPLL_Y, unsigned voice) {
	const uint8_t* const tone = OPLL_NAME(Tone)(y, voice);
	unsigned const high = y->regs[0x20 + voice], volume = y->regs[0x30 + voice];
	unsigned const block = high >> 1 & 7, fnumber = (high & 1u) << 8 | y->regs[0x10 + voice];
	bool const drums = OPLL_NAME(Rhythm)(y) && voice >= 7;
	int const key = 16 * (int) block - opllKeyLevels[fnumber >> 5];
	for (unsigned n = 0; n < 2; ++n) {
		OPLL_S = &y->slots[2 * voice + n];
		uint8_t const flags = tone[n], release = tone[6 + n] & 15;
		bool const sustained = flags & 0x20;
		s->single = drums;
		s->tremolo = flags & 0x80 ? 0xff : 0;
		s->vibrato = flags >> 6 & 1;
		s->waveform = tone[3] >> (3 + n) & 1;
		s->feedback = n || drums ? 0 : tone[3] & 7;
		s->sustain = tone[6 + n] >> 4;
		s->scaling = (uint8_t) (flags & 0x10 ? block << 1 | fnumber >> 8 : block >> 1);
		s->rates[OPLL_DAMP] = 12;
		s->rates[OPLL_ATTACK] = tone[4 + n] >> 4;
		s->rates[OPLL_DECAY] = tone[4 + n] & 15;
		s->rates[OPLL_SUSTAIN] = sustained ? 0 : release;
		s->rates[OPLL_RELEASE] = high & 0x20 ? 5 : sustained ? release : 7;
		unsigned const scale = tone[2 + n] >> 6;
		unsigned const level = n ? (volume & 15) << 3 : drums ? (volume >> 4) << 3 : (tone[2] & 63u) << 1;
		s->level = (uint8_t) (level + (scale && key > 0 ? (unsigned) key >> opllKeyScales[scale] : 0));
		OPLL_NAME(Pace)(s);
		OPLL_NAME(Step)(y, s, voice, tone + n);
	}
}

// Each slot's key: its voice's, or its drum's as well.
static void OPLL_NAME(Keys)(OPLL_Y) {
	uint32_t keys = 0;
	for (unsigned voice = 0; voice < OPLL_VOICES; ++voice) {
		keys |= (y->regs[0x20 + voice] >> 4 & 1u) * 3u << 2 * voice;
	}
	if (OPLL_NAME(Rhythm)(y)) {
		unsigned const drums = y->regs[0x0e];
		keys |= (drums >> 4 & 1u) * 3u << 12;  // bass drum
		keys |= (drums & 1u) << 14;            // hi-hat
		keys |= (drums >> 3 & 1u) << 15;       // snare drum
		keys |= (drums >> 2 & 1u) << 16;       // tom-tom
		keys |= (drums >> 1 & 1u) << 17;       // top cymbal
	}
	for (unsigned n = 0; n < 2 * OPLL_VOICES; ++n) {
		OPLL_S = &y->slots[n];
		uint8_t const key = keys >> n & 1;
		if (s->key == key) {
			continue;
		}
		s->key = key;
		if (key) {
			OPLL_NAME(Enter)(s, OPLL_DAMP);
		} else if (n & 1 || s->single) {
			OPLL_NAME(Enter)(s, OPLL_RELEASE);
		}
	}
}

static inline void OPLL_NAME(Address)(OPLL_Y, uint8_t address) {
	y->address = address;
}

static inline void OPLL_NAME(Write)(OPLL_Y, uint8_t data) {
	unsigned address = y->address;
	OPLL_WRITTEN(y, address, data);
	if (address >= 0x40) {
		return;
	}
	if (address >= 0x10 && (address & 15) >= 9) {
		address -= 9;  // 0x19 is 0x10 again
	}
	y->regs[address] = data;
	if (address < 0x08) {
		for (unsigned voice = 0; voice < OPLL_VOICES; ++voice) {
			if (OPLL_NAME(Tone)(y, voice) == y->regs) {
				OPLL_NAME(Refresh)(y, voice);
			}
		}
	} else if (address == 0x0e) {
#if OPLL_VOICES == 9
		for (unsigned voice = 6; voice < 9; ++voice) {
			OPLL_NAME(Refresh)(y, voice);
		}
		OPLL_NAME(Keys)(y);
#endif
	} else if (address >= 0x10 && (address & 15) < OPLL_VOICES) {
		OPLL_NAME(Refresh)(y, address & 15);
		if (address >> 4 == 2) {
			OPLL_NAME(Keys)(y);
		}
	}
}

// One sample of a slot's envelope. True as its attack begins.
static inline bool OPLL_NAME(Envelope)(OPLL_S, unsigned clock) {
	unsigned const turns = opllTurns[s->low], wait = (1u << s->divider) - 1;
	if (s->state == OPLL_ATTACK) {
		// Below rate 12 it takes four steps in a row, then waits. (At rate 15 it stands still: only a key
		// goes straight to the top.)
		if (s->envelope && s->high && s->high < 15 && !(clock & wait & ~3u)) {
			unsigned shift = 4;
			if (s->high >= 12) {
				shift = 16 - s->high - (turns >> (clock >> 1 & 6) & 1);
			} else if (!(turns >> (clock >> s->divider & 7) & 1)) {
				return false;
			}
			s->envelope = (uint8_t) (s->envelope - (s->envelope >> shift) - 1);
		}
		if (!s->envelope) {
			OPLL_NAME(Enter)(s, OPLL_DECAY);
		}
		return false;
	}
	bool const turn = !(clock & wait);
	if (s->state == OPLL_DECAY && s->envelope >> 3 == s->sustain) {
		OPLL_NAME(Enter)(s, OPLL_SUSTAIN);
		return false;
	}
	if (turn && s->high && s->envelope < 127) {
		unsigned step;
		if (s->high < 13) {
			step = turns >> (clock >> s->divider & 7) & 1;
		} else if (s->high == 13) {
			step = turns >> ((clock >> 1 & 6) | (clock & 1)) & 1;
		} else {
			step = s->high == 15 ? 2 : 1 + (turns >> (clock >> 1 & 6) & 1);
		}
		s->envelope = (uint8_t) (s->envelope + step < 127 ? s->envelope + step : 127);
	}
	if (s->state == OPLL_DECAY && s->envelope >> 3 == s->sustain) {
		OPLL_NAME(Enter)(s, OPLL_SUSTAIN);
	} else if (s->state == OPLL_DAMP && turn && s->envelope >= 124) {
		if (s->rates[OPLL_ATTACK] + (s->scaling >> 2) >= 15) {
			s->envelope = 0;
			OPLL_NAME(Enter)(s, OPLL_DECAY);
		} else {
			OPLL_NAME(Enter)(s, OPLL_ATTACK);
		}
		return true;
	}
	return false;
}

// A slot's sample at a place in its waveform, 12 bits, one's complement.
static inline int OPLL_NAME(Wave)(const struct OpllSlot* s, unsigned index, unsigned tremolo, bool full) {
	unsigned envelope = s->envelope;
	if (full) {
		envelope = 0;
	} else if (envelope >= 124) {
		return 0;
	}
	unsigned attenuation = envelope + s->level + (tremolo & s->tremolo);
	attenuation = attenuation < 127 ? attenuation : 127;
	unsigned const sine = opllSine[s->waveform][index & 1023];
	unsigned const sum = (sine & 0x7fff) + (attenuation << 4);
	return (opllPower[sum & 255] >> (sum >> 8)) ^ -(int) (sine >> 15);
}

// What the DAC makes of it: 9 bits, with the two zeros half a step apart.
static inline int OPLL_NAME(Dac)(int wave) {
	return (wave & ~7) + (wave < 0 ? 4 : 0);
}

static inline void OPLL_NAME(Phase)(OPLL_S, bool hold) {
	s->phase = ((hold ? 0 : s->phase) + s->step) & 0x7ffff;
}

// A voice's modulator and carrier.
static inline int OPLL_NAME(Voice)(OPLL_Y, unsigned voice, unsigned tremolo) {
	struct OpllSlot *modulator = &y->slots[2 * voice], *carrier = modulator + 1;
	unsigned const test = y->regs[0x0f];
	OPLL_NAME(Envelope)(modulator, y->clock);
	OPLL_NAME(Phase)(modulator, test & 4);
	if (OPLL_NAME(Envelope)(carrier, y->clock)) {
		// The modulator has had its turn: it stays a sample behind.
		carrier->phase = modulator->phase = 0;
	}
	OPLL_NAME(Phase)(carrier, test & 4);
	int const feedback = modulator->feedback ? (modulator->output + modulator->prior) >> (8 - modulator->feedback) : 0;
	modulator->prior = modulator->output;
	modulator->output = (int16_t) OPLL_NAME(Wave)(modulator, (modulator->phase >> 9) + (unsigned) feedback, tremolo, test & 1);
	return OPLL_NAME(Dac)(OPLL_NAME(Wave)(carrier, (carrier->phase >> 9) + 2 * (unsigned) modulator->output, tremolo, test & 1));
}

static inline int OPLL_NAME(Gain)(const struct Opll* y, unsigned voice, int level) {
	return y->gain[voice] == 100 ? level : level * y->gain[voice] / 100;
}

#if OPLL_VOICES == 9
// The bass drum is voice 6 as it is; the others are a slot each. Each goes out twice a sample.
static inline int OPLL_NAME(Drums)(OPLL_Y, unsigned tremolo) {
	struct OpllSlot *hihat = &y->slots[14], *snare = &y->slots[15], *tom = &y->slots[16], *cymbal = &y->slots[17];
	bool const hold = y->regs[0x0f] & 4, full = y->regs[0x0f] & 1;
	int const bass = 2 * OPLL_NAME(Voice)(y, 6, tremolo);
	// The hi-hat's and the cymbal's phases mixed (as they were a sample ago)
	unsigned const h = hihat->phase >> 9, c = cymbal->phase >> 9;
	unsigned const mix = ((h >> 2 ^ h >> 7) | (h >> 3 ^ c >> 5) | (c >> 3 ^ c >> 5)) & 1;
	OPLL_NAME(Envelope)(hihat, y->clock);  // (the hi-hat's and the cymbal's phases go on through a key)
	if (OPLL_NAME(Envelope)(snare, y->clock)) {
		snare->phase = 0;
	}
	if (OPLL_NAME(Envelope)(tom, y->clock)) {
		tom->phase = 0;
	}
	OPLL_NAME(Envelope)(cymbal, y->clock);
	for (unsigned n = 14; n < 18; ++n) {
		OPLL_NAME(Phase)(&y->slots[n], hold);
	}
	// The noise moves a step a slot, 18 a sample: its second 9 begin here, at slot 9. The hi-hat is made
	// in slot 13 and the snare drum in slot 16.
	unsigned const hihatNoise = y->noise >> 4 & 1, snareNoise = y->noise >> 7 & 1, half = snare->phase >> 17 & 1;
	unsigned const hihatIndex = hihatNoise ? (mix ? 0x234 : 0x0d0) : (mix ? 0x2d0 : 0x034);
	int const hihatOut = OPLL_NAME(Dac)(OPLL_NAME(Wave)(hihat, hihatIndex, 0, full));
	int const snareOut = OPLL_NAME(Dac)(OPLL_NAME(Wave)(snare, half << 9 | (half ^ snareNoise) << 8, 0, full));
	int const tomOut = OPLL_NAME(Dac)(OPLL_NAME(Wave)(tom, tom->phase >> 9, 0, full));
	int const cymbalOut = OPLL_NAME(Dac)(OPLL_NAME(Wave)(cymbal, mix << 9 | 0x100, 0, full));
	y->levels[6] = (int16_t) OPLL_NAME(Gain)(y, 6, bass);
	y->levels[7] = (int16_t) OPLL_NAME(Gain)(y, 7, 2 * (hihatOut + snareOut));
	y->levels[8] = (int16_t) OPLL_NAME(Gain)(y, 8, 2 * (tomOut + cymbalOut));
	return y->levels[6] + y->levels[7] + y->levels[8];
}

// The noise, x^23 + x^9 + 1, nine steps on.
static inline void OPLL_NAME(Noise)(OPLL_Y) {
	uint32_t const out = y->noise & 0x1ff;
	y->noise = y->noise >> 9 ^ out << 14 ^ out;
}
#endif

static inline int OPLL_NAME(Clock)(OPLL_Y) {
	unsigned const test = y->regs[0x0f];
	y->clock++;
	// The LFOs: 3.7 Hz of 4.8 dB, and 6.1 Hz. (Test bit 1 holds them at their start, bit 3 speeds them up.)
	unsigned const before = y->vibratoClock >> 10;
	if (test & 0x0a) {
		y->tremoloClock = (uint16_t) (test & 2 ? 0 : (y->tremoloClock + 64) % (210 * 64));
		y->vibratoClock = (uint16_t) (test & 2 ? 0 : (y->vibratoClock + 1024) & 0x1fff);
	} else {
		y->tremoloClock = y->tremoloClock == 210 * 64 - 1 ? 0 : (uint16_t) (y->tremoloClock + 1);
		y->vibratoClock = (y->vibratoClock + 1) & 0x1fff;
	}
	if (y->vibratoClock >> 10 != before) {
		for (unsigned n = 0; n < 2 * OPLL_VOICES; ++n) {
			if (y->slots[n].vibrato) {
				OPLL_NAME(Step)(y, &y->slots[n], n >> 1, OPLL_NAME(Tone)(y, n >> 1) + (n & 1));
			}
		}
	}
	unsigned const place = y->tremoloClock >> 6;
	unsigned const tremolo = (place < 105 ? place : 210 - place) >> 3;
	bool const rhythm = OPLL_NAME(Rhythm)(y);
	int mix = 0;
#if OPLL_VOICES == 9
	OPLL_NAME(Noise)(y);
#endif
	for (unsigned voice = 0; voice < (rhythm ? 6u : OPLL_VOICES); ++voice) {
		int const level = OPLL_NAME(Gain)(y, voice, OPLL_NAME(Voice)(y, voice, tremolo));
		y->levels[voice] = (int16_t) level;
		mix += level;
	}
#if OPLL_VOICES == 9
	if (rhythm) {
		mix += OPLL_NAME(Drums)(y, tremolo);
	}
	OPLL_NAME(Noise)(y);
#endif
	return mix;
}

// After a save state is put back: what picks from a table, sets a shift or counts to a value it waits
// for, to the range the chip gives it, and what the registers say worked out again, so that a state from
// elsewhere can't read past a table. (No-ops for any state the chip saved itself.)
static inline void OPLL_NAME(Loaded)(OPLL_Y) {
	opllTables();
	y->tremoloClock %= 210 * 64;
	y->vibratoClock &= 0x1fff;
	y->noise &= 0x7fffff;
	if (!y->noise) {
		y->noise = 1;  // it would stay 0
	}
	for (unsigned n = 0; n < 2 * OPLL_VOICES; ++n) {
		OPLL_S = &y->slots[n];
		s->phase &= 0x7ffff;
		s->envelope &= 127;
		s->state = s->state <= OPLL_RELEASE ? s->state : OPLL_RELEASE;
		s->key &= 1;
		s->output = (int16_t) (s->output < -2048 ? -2048 : s->output > 2047 ? 2047 : s->output);
		s->prior = (int16_t) (s->prior < -2048 ? -2048 : s->prior > 2047 ? 2047 : s->prior);
	}
	for (unsigned voice = 0; voice < OPLL_VOICES; ++voice) {
		OPLL_NAME(Refresh)(y, voice);
	}
}

static inline void OPLL_NAME(Power)(OPLL_Y) {
	opllTables();
	memset(y, 0, sizeof(*y));
	memset(y->gain, 100, sizeof(y->gain));
	y->noise = 1;
	for (unsigned n = 0; n < 18; ++n) {
		y->slots[n].envelope = 127;
		y->slots[n].state = OPLL_RELEASE;
	}
	for (unsigned voice = 0; voice < OPLL_VOICES; ++voice) {
		OPLL_NAME(Refresh)(y, voice);
	}
}

#undef OPLL_Y
#undef OPLL_S
#undef OPLL_NAME
#undef OPLL_ROM
#undef OPLL_VOICES
#undef OPLL_WRITTEN
