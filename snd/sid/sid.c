/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The SID, written from MOS's 6581 data sheet and what has been measured of the chips since: the envelope's rate and
// exponential counters, the noise register's taps, the 6581's uneven converters. What two waveforms at once give is a
// model of the chip's shared output lines, not a table read from one.
#include "sid.h"

#include <string.h>

enum { GATE = 1, SYNC = 2, RING = 4, TEST = 8, TRIANGLE = 16, SAW = 32, PULSE = 64, NOISE = 128 };
enum { ATTACK, DECAY, RELEASE };
enum { NOISE_ALL = 0x7FFFFF, NOISE_OUT = 0x144A25 };  // the noise register, and its bits that go to the waveform's lines
// How long the test bit has to be held for the noise register's bits to leak to 1: 10 seconds on the 8580
static const uint32_t leaks[2] = { 0x8000, 0x950000 };

// Cycles between an envelope's steps: the data sheet's times for a whole attack, as the chip's counter has them
static const uint16_t rates[16] = { 9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907, 11720, 19532, 31251 };

// Below each of these levels a falling envelope takes so many times as long, which makes the curve
static unsigned slowness(unsigned level) {
	return level > 93 ? 1 : level > 54 ? 2 : level > 26 ? 4 : level > 14 ? 8 : level > 6 ? 16 : level ? 30 : 1;
}

// --- The converters

// The voices' levels from the 12-bit waveforms and 8-bit envelopes: straight on the 8580. The 6581's ladders are uneven
// (their resistors aren't quite 2 to 1, and the last has none to ground), worked out here with whole numbers.
static uint16_t waveLevel[2][4096];
static uint8_t envelopeLevel[2][256];
// What's left of the bits of two or more waveforms at once, which share lines: a 0 pulls its neighbours down
static uint16_t shared[2][4096];
static bool made;

static void ladder(uint16_t* out, unsigned bits, unsigned full) {
	// Each bit's part of the output, by going along the ladder from it both ways: resistors of 2.2 to 1, times 1000
	enum { R = 1000, R2 = 2200 };
	uint64_t part[12], all = 0;
	for (unsigned bit = 0; bit < bits; bit++) {
		// (Voltages in millionths of the bit's own)
		uint64_t resistance = 0, volts = 1000000;
		bool open = true;  // nothing below the lowest bit
		for (unsigned i = 0; i < bit; i++) {
			resistance = open ? R + R2 : R + resistance * R2 / (resistance + R2);
			open = false;
		}
		uint64_t below = resistance;
		if (open) {
			below = R2;
		} else {
			volts = volts * below / (below + R2);
			below = below * R2 / (below + R2);
		}
		for (unsigned i = bit + 1; i < bits; i++) {
			below += R;
			volts = volts * R2 / (below + R2);
			below = below * R2 / (below + R2);
		}
		part[bit] = volts;
		all += volts;
	}
	for (unsigned v = 0; v < 1u << bits; v++) {
		uint64_t sum = 0;
		for (unsigned bit = 0; bit < bits; bit++) {
			sum += v >> bit & 1 ? part[bit] : 0;
		}
		out[v] = (uint16_t) ((sum * full + all / 2) / all);
	}
}

static void makeTables(void) {
	if (made) {
		return;
	}
	uint16_t envelope[256];
	ladder(waveLevel[SID_6581], 12, 4095);
	ladder(envelope, 8, 255);
	for (unsigned i = 0; i < 4096; i++) {
		waveLevel[SID_8580][i] = (uint16_t) i;
	}
	for (unsigned i = 0; i < 256; i++) {
		envelopeLevel[SID_6581][i] = (uint8_t) envelope[i];
		envelopeLevel[SID_8580][i] = (uint8_t) i;
	}
	for (unsigned model = 0; model < 2; model++) {
		// The 6581 holds fewer of them up
		unsigned const most = model == SID_6581 ? 230 : 420;
		for (unsigned v = 0; v < 4096; v++) {
			unsigned kept = 0;
			for (int bit = 0; bit < 12; bit++) {
				unsigned pull = 0;
				for (int other = 0; other < 12; other++) {
					unsigned const away = (unsigned) (other > bit ? other - bit : bit - other);
					pull += v >> other & 1 ? 0 : 512u >> away;
				}
				kept |= v >> bit & 1 && pull < most ? 1u << bit : 0;
			}
			shared[model][v] = (uint16_t) kept;
		}
	}
	made = true;
}

// --- The registers

// The filter's: how far its integrators go in a cycle, in 2^20ths, and its resonance's damping in 1024ths
static void setFilter(struct Sid* s) {
	uint32_t const c = (s->reg[0x15] & 7u) | (uint32_t) s->reg[0x16] << 3;
	unsigned const resonance = s->reg[0x17] >> 4;
	uint32_t hertz;
	if (s->model == SID_8580) {
		hertz = 30 + c * 12500 / 2047;
	} else {
		// From about 220 Hz, slowly at first, to 18 kHz: chips differ widely
		uint64_t const cube = (uint64_t) c * c * (512 + 3 * c / 4);
		hertz = 220 + (uint32_t) (cube * 17800 / ((uint64_t) 2047 * 2047 * 2047));
	}
	// 2 pi / 985248 x 2^20 is 6.687
	s->cutoff = (int32_t) (hertz * 6687 / 1000);
	s->damping = s->model == SID_8580 ? (int32_t) (1448 - resonance * 74) : (int32_t) (1024 * 1000 / (707 + resonance * 67));
}

void sidReset(struct Sid* s) {
	uint8_t const model = s->model, muted = s->muted, potX = s->potX, potY = s->potY;
	memset(s, 0, sizeof(*s));
	s->model = model, s->muted = muted, s->potX = potX, s->potY = potY;
	for (int i = 0; i < 3; i++) {
		// (Reset holds the noise register as the test bit does, and lets it go with a 0)
		s->voice[i].noise = NOISE_ALL - 1;
		s->voice[i].stage = RELEASE;
		s->voice[i].idle = 1;
		s->voice[i].phase = 0x555555;
	}
	setFilter(s);
}

void sidPower(struct Sid* s, enum SidModel model) {
	makeTables();
	memset(s, 0, sizeof(*s));
	s->model = (uint8_t) model;
	s->potX = s->potY = 0xFF;
	sidReset(s);
}

void sidSetModel(struct Sid* s, enum SidModel model) {
	makeTables();
	s->model = (uint8_t) model;
	setFilter(s);
}

uint8_t sidRead(struct Sid* s, unsigned reg) {
	switch (reg & 31) {
	case SID_POT_X: s->bus = s->potX; break;
	case SID_POT_Y: s->bus = s->potY; break;
	case SID_OSC3: s->bus = (uint8_t) (s->voice[2].wave >> 4); break;
	case SID_ENV3: s->bus = s->voice[2].level; break;
	default: return s->bus;
	}
	s->busAge = 0;
	return s->bus;
}

static void shiftNoise(struct SidVoice* v) {
	v->noise = (v->noise << 1 | ((v->noise >> 22 ^ v->noise >> 17) & 1)) & NOISE_ALL;
}

// The test bit holds the noise register halfway through a shift, and the waveforms' lines still reach it there: which
// bits are lost as the bit is let go with another waveform. A line has to be low before and after, but for some pairs
// where a pulse's or a stronger waveform's lines win. Worked out from what reads back from both chips.
static uint32_t lostBits(enum SidModel model, unsigned was, unsigned now) {
	enum { LOW2 = 0x05, LOW3 = 0x25, T = 1, S = 2, P = 4, N = 8 };
	if (!(was & N) || !(now & N)) {
		return 0;
	}
	if (was & now & (T | S)) {
		return NOISE_OUT;
	}
	if (model == SID_6581) {
		return was & P && now & P && was & (T | S) ? LOW3 : 0;
	}
	if (was & S && now & T) {
		return NOISE_OUT;
	}
	if ((was & (T | S | P)) == P && now & (T | S)) {
		return (now & (T | S)) == (T | S) ? NOISE_OUT : (now & (T | S | P)) == S ? 0 : LOW2;
	}
	return 0;
}

void sidWrite(struct Sid* s, unsigned reg, uint8_t data) {
	reg &= 31;
	s->bus = data;
	s->busAge = 0;
	if (reg >= sizeof(s->reg)) {
		return;
	}
	s->reg[reg] = data;
	if (reg >= 0x15) {
		setFilter(s);
		return;
	}
	struct SidVoice* const v = &s->voice[reg / 7];
	const uint8_t* const r = s->reg + reg / 7 * 7;
	switch (reg % 7) {
	case 0: case 1: v->frequency = (uint16_t) (r[0] | r[1] << 8); break;
	case 2: case 3: v->pulse = (uint16_t) (r[2] | (r[3] & 15) << 8); break;
	case 4: {
		uint8_t const was = v->control;
		v->control = data;
		if ((was ^ data) & GATE) {
			v->stage = data & GATE ? ATTACK : RELEASE;
			v->idle = data & GATE ? 0 : v->idle;
		}
		if (data & TEST) {
			v->phase = 0;
			v->shift = 0;
			v->still = was & TEST ? v->still : 0;
		} else if (was & TEST) {
			// The register moves on as it's let go, its new bit from what the test bit holds high
			uint32_t const held = v->noise & ~lostBits(s->model, was >> 4, data >> 4);
			v->noise = (held << 1 | (~held >> 17 & 1)) & NOISE_ALL;
		}
		if (!(data & 0xF0) && was & 0xF0) {
			v->still = 0;
		}
		break;
	}
	case 5: v->attack = data; break;
	default: v->sustain = data; break;
	}
}

// --- A cycle

static inline void envelope(struct SidVoice* v) {
	unsigned const nibble = v->stage == ATTACK ? v->attack >> 4 : v->stage == DECAY ? v->attack & 15 : v->sustain & 15;
	// The counter is looked at only for being the step's: one already past it goes all the way round
	v->rate = (v->rate + 1) & 0x7FFF;
	if (v->rate != rates[nibble]) {
		return;
	}
	v->rate = 0;
	if (v->stage == ATTACK) {
		v->slow = 0;
		if (!v->idle && ++v->level == 0xFF) {
			v->stage = DECAY;
		}
		return;
	}
	if (++v->slow < slowness(v->level)) {
		return;
	}
	v->slow = 0;
	if (v->idle || (v->stage == DECAY && v->level == (v->sustain >> 4) * 0x11)) {
		return;
	}
	if (!--v->level) {
		v->idle = 1;
	}
}

static inline unsigned noiseWave(uint32_t n) {
	return (n >> 9 & 0x800) | (n >> 8 & 0x400) | (n >> 5 & 0x200) | (n >> 3 & 0x100) | (n >> 2 & 0x80) | (n << 1 & 0x40) | (n << 3 & 0x20) |
		(n << 4 & 0x10);
}

// The triangle, turned over in its second half; ring modulation turns it by the other oscillator's top bit too, while
// that's low
static inline unsigned triangle(const struct SidVoice* v, uint32_t ringPhase) {
	uint32_t const turn = v->control & RING ? v->phase ^ ~ringPhase : v->phase;
	return ((turn & 0x800000 ? ~v->phase : v->phase) >> 11) & 0xFFF;
}

static inline unsigned waveform(struct Sid* s, struct SidVoice* v, uint32_t ringPhase) {
	unsigned const chosen = v->control >> 4;
	uint32_t const top = v->phase >> 12;
	switch (chosen) {
	case 0:
		// Nothing drives the converter, which holds its level for a good while
		if (v->still < 0x40000 && ++v->still == 0x40000) {
			v->wave = 0;
		}
		return v->wave;
	case 1: case 2: {
		uint16_t const at = v->late;
		v->late = (uint16_t) (chosen == 1 ? triangle(v, ringPhase) : top);
		return v->wave = s->model == SID_8580 ? at : v->late;
	}
	case 4: return v->wave = v->control & TEST || top >= v->pulse ? 0xFFF : 0;
	case 8: return v->wave = (uint16_t) noiseWave(v->noise);
	default: break;
	}
	unsigned both = 0xFFF;
	if (chosen & 1) {
		// (With the saw as well, the triangle isn't turned over)
		both &= chosen & 2 ? v->phase >> 11 & 0xFFF : triangle(v, ringPhase);
	}
	both &= chosen & 2 ? top : 0xFFF;
	both &= chosen & 4 && !(v->control & TEST) && top < v->pulse ? 0 : 0xFFF;
	if (chosen & 8) {
		both &= noiseWave(v->noise);
		// The lines pulled down write 0s back into the register, which empties it
		if (!(v->control & TEST)) {
			unsigned const kept = both;
			v->noise &= ~(uint32_t) NOISE_OUT | (kept & 0x800) << 9 | (kept & 0x400) << 8 | (kept & 0x200) << 5 | (kept & 0x100) << 3 |
				(kept & 0x80) << 2 | (kept & 0x40) >> 1 | (kept & 0x20) >> 3 | (kept & 0x10) >> 4;
		}
	} else {
		both = shared[s->model][both];
	}
	// The 6581's saw is the oscillator's own bits, whose top one is pulled down with the line
	if (s->model == SID_6581 && chosen & 2 && !(both & 0x800)) {
		v->phase &= 0x7FFFFF;
	}
	return v->wave = (uint16_t) both;
}

static inline void oscillate(struct SidVoice* v, enum SidModel model) {
	v->rose = 0;
	if (v->control & TEST) {
		v->phase = 0;
		// Held long enough, the noise register's bits all leak to 1
		if (v->still < leaks[model] && ++v->still == leaks[model]) {
			v->noise = NOISE_ALL;
		}
		return;
	}
	uint32_t const was = v->phase;
	v->phase = (was + v->frequency) & 0xFFFFFF;
	uint32_t const up = ~was & v->phase;
	v->rose = up >> 23 & 1;
	// The noise register takes two cycles to move on
	if (v->shift && !--v->shift) {
		shiftNoise(v);
	}
	if (up & 0x080000) {
		v->shift = 2;
	}
}

// All three voices, the filter and the volume: the output, about 16 bits of it
static inline int32_t cycle(struct Sid* s) {
	for (int i = 0; i < 3; i++) {
		envelope(&s->voice[i]);
		oscillate(&s->voice[i], (enum SidModel) s->model);
	}
	for (int i = 0; i < 3; i++) {
		// Synced to the voice before, but for one that is itself started over by its own in this cycle
		struct SidVoice* const v = &s->voice[i];
		const struct SidVoice* const by = &s->voice[(i + 2) % 3];
		if (v->control & SYNC && by->rose && !(by->control & SYNC && s->voice[(i + 1) % 3].rose)) {
			v->phase = 0;
		}
	}
	// The middle of a voice, which the 6581 has well below the converter's, and what a silent one still puts out there
	int32_t const zero = s->model == SID_6581 ? 0x380 : 0x800, rest = s->model == SID_6581 ? 0x800 * 255 : 0;
	unsigned const route = s->reg[0x17], mode = s->reg[0x18];
	int32_t direct = 0, filtered = 0;
	for (int i = 0; i < 3; i++) {
		struct SidVoice* const v = &s->voice[i];
		int32_t const wave = waveLevel[s->model][waveform(s, v, s->voice[(i + 2) % 3].phase)];
		int32_t const level = s->muted >> i & 1 ? 0 : ((wave - zero) * envelopeLevel[s->model][v->level] + rest) >> 7;
		if (route >> i & 1) {
			filtered += level;
		} else if (i != 2 || !(mode & 0x80)) {
			direct += level;
		}
	}
	s->low -= (int32_t) ((int64_t) s->cutoff * s->band >> 20);
	s->band -= (int32_t) ((int64_t) s->cutoff * s->high >> 20);
	s->high = (int32_t) ((int64_t) s->band * s->damping >> 10) - s->low - filtered * 256;
	// (The integrators can't go past the chip's supply)
	enum { MOST = 1 << 25 };
	s->low = s->low > MOST ? MOST : s->low < -MOST ? -MOST : s->low;
	s->band = s->band > MOST ? MOST : s->band < -MOST ? -MOST : s->band;
	s->high = s->high > MOST ? MOST : s->high < -MOST ? -MOST : s->high;
	int32_t const out = direct - (((mode & 0x10 ? s->low : 0) + (mode & 0x20 ? s->band : 0) + (mode & 0x40 ? s->high : 0)) >> 8);
	return out * (int32_t) (mode & 15);
}

// Half of the filter to the samples, which is the same from either end: flat to 17 kHz and 70 dB down from 29 kHz
static const int16_t taps[SID_TAPS / 2] = {
	1, 3, 6, 8, 7, 1, -9, -22, -33, -35, -23, 5, 42, 79, 100, 91, 44, -36, -131, -208, -236, -186, -55, 135, 333, 472, 486, 333, 17,
	-401, -810, -1065, -1030, -608, 223, 1391, 2735, 4040, 5074, 5646,
};

static int16_t sample(struct Sid* s) {
	int64_t sum = 0;
	for (unsigned i = 0; i < SID_TAPS / 2; i++) {
		sum += (int64_t) taps[i] * (s->past[(s->next + i) % SID_TAPS] + s->past[(s->next + SID_TAPS - 1 - i) % SID_TAPS]);
	}
	// The voices at their loudest, all three at full volume, are some 180,000 either way, four times over
	int32_t v = (int32_t) (sum >> 20);
	// The capacitor at the output: about 3 Hz
	int64_t const steady = s->steady;
	s->steady += (((int64_t) v << 16) - steady) >> 11;
	v -= (int32_t) (steady >> 16);
	return (int16_t) (v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v);
}

size_t sidRun(struct Sid* s, uint32_t cycles, int16_t* out, size_t most) {
	size_t made = 0;
	// What was last on its data pins fades
	s->busAge += cycles;
	if (s->busAge > 0x1D00) {
		s->busAge = 0x1D01;
		s->bus = 0;
	}
	while (cycles--) {
		s->sum += cycle(s);
		if (++s->cycles < 4) {
			continue;
		}
		s->past[s->next] = s->sum;
		s->next = (uint8_t) ((s->next + 1) % SID_TAPS);
		s->sum = 0;
		s->cycles = 0;
		if (++s->taps == SID_SAMPLE_CYCLES / 4) {
			s->taps = 0;
			int16_t const v = sample(s);
			if (made < most) {
				out[made++] = v;
			}
		}
	}
	return made;
}

void sidLoaded(struct Sid* s) {
	makeTables();
	s->model = s->model == SID_8580 ? SID_8580 : SID_6581;
	setFilter(s);
	s->cycles &= 3;
	s->taps %= SID_SAMPLE_CYCLES / 4;
	s->next %= SID_TAPS;
	for (int i = 0; i < 3; i++) {
		struct SidVoice* const v = &s->voice[i];
		v->phase &= 0xFFFFFF, v->noise &= NOISE_ALL;
		v->rate &= 0x7FFF, v->pulse &= 0xFFF, v->wave &= 0xFFF, v->late &= 0xFFF;
		v->shift = v->shift > 2 ? 0 : v->shift;
		v->stage = v->stage > RELEASE ? RELEASE : v->stage;
	}
	// A crafted state's levels, brought to where the sums of them fit
	int32_t* const levels[] = { &s->low, &s->band, &s->high };
	for (int i = 0; i < 3; i++) {
		*levels[i] = *levels[i] > 1 << 25 ? 1 << 25 : *levels[i] < -(1 << 25) ? -(1 << 25) : *levels[i];
	}
	enum { SUM_MOST = 1 << 29 };
	s->sum = s->sum > SUM_MOST || s->sum < -SUM_MOST ? 0 : s->sum;
	for (int i = 0; i < SID_TAPS; i++) {
		s->past[i] = s->past[i] > SUM_MOST || s->past[i] < -SUM_MOST ? 0 : s->past[i];
	}
	s->steady = s->steady > INT64_C(1) << 40 || s->steady < -(INT64_C(1) << 40) ? 0 : s->steady;
}
