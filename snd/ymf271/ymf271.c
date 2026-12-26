/* Copyright (c) Olivier Galibert, R. Belmont, hap
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's ymf271.cpp (BSD-3-Clause). */

// What is taken otherwise than in MAME: an LFO's period to the sample (MAME cuts its step to 1/65536 of a turn, which stops the slow ones), the depths of
// its tremolo as the manual gives them (5.9, 11.8 and 23.6 dB, added to the volume in dB), and an FM voice that sounds on when its first operator has
// died away. Not known, and left out as in MAME: the detuning, a sample as a modulator, samples that run to and fro.

#include "ymf271.h"

#include <math.h>
#include <string.h>

enum { ATTACK, DECAY, SUSTAIN, RELEASE };
enum { SAMPLED = 7, WAVE = 1024, LOUDEST = 255 << 16, FIRST = (255 - 160) << 16, MEMORY = 0x7FFFFF };
enum Reg { KEY, LFO_RATE, LFO_DEPTHS, MULTIPLE, LEVEL, ATTACK_RATE, DECAY_RATE, SUSTAIN_RATE, RELEASE_RATE, PITCH, OCTAVE, FORM, WAY, OUTPUTS, OUTPUTS2 };

// How long the volume takes from one end to the other, in ms, by rate from 4 on
static const float attacks[60] = {
	6188.12f, 4980.68f, 4144.76f, 3541.04f, 3094.06f, 2490.34f, 2072.38f, 1770.52f, 1547.03f, 1245.17f, 1036.19f, 885.26f, 773.51f, 622.59f, 518.10f,
	441.63f, 386.76f, 311.29f, 259.05f, 221.32f, 193.38f, 155.65f, 129.52f, 110.66f, 96.69f, 77.82f, 64.76f, 55.33f, 48.34f, 38.91f, 32.38f, 27.66f,
	24.17f, 19.46f, 16.19f, 13.83f, 12.09f, 9.73f, 8.10f, 6.92f, 6.04f, 4.86f, 4.05f, 3.46f, 3.02f, 2.47f, 2.14f, 1.88f, 1.70f, 1.38f, 1.16f, 1.02f,
	0.88f, 0.70f, 0.57f, 0.48f, 0.43f, 0.43f, 0.43f, 0.07f,
};
static const float decays[60] = {
	93599.64f, 74837.91f, 62392.02f, 53475.56f, 46799.82f, 37418.96f, 31196.01f, 26737.78f, 23399.91f, 18709.48f, 15598.00f, 13368.89f, 11699.95f,
	9354.74f, 7799.00f, 6684.44f, 5849.98f, 4677.37f, 3899.50f, 3342.22f, 2924.99f, 2338.68f, 1949.75f, 1671.11f, 1462.49f, 1169.34f, 974.88f, 835.56f,
	731.25f, 584.67f, 487.44f, 417.78f, 365.62f, 292.34f, 243.72f, 208.89f, 182.81f, 146.17f, 121.86f, 104.44f, 91.41f, 73.08f, 60.93f, 52.22f, 45.69f,
	36.55f, 33.85f, 26.09f, 22.83f, 18.28f, 15.22f, 13.03f, 11.41f, 9.12f, 7.60f, 6.51f, 5.69f, 5.69f, 5.69f, 5.69f,
};
static const float outputs[16] = { 0, 2.5f, 6, 8.5f, 12, 14.5f, 18.1f, 20.6f, 24.1f, 26.6f, 30.1f, 32.6f, 36.1f, 96.1f, 96.1f, 96.1f };  // dB down
static const float cents[8] = { 0, 3.378f, 5.0646f, 6.7495f, 10.1143f, 20.1699f, 40.1076f, 79.307f };                                   // the LFO's depths
static const uint8_t modulations[8] = { 16, 8, 4, 2, 1, 32, 64, 128 };

// How the operators of a voice hang together. What goes into the third, the second and the fourth, and what is heard: a bit for each operator.
// The first modulates itself, or the third does it.
enum { S1 = 1, S2 = 2, S3 = 4, S4 = 8 };
struct Way {
	uint8_t third, second, fourth, heard;
	bool long_;
};
static const struct Way ways4[16] = {
	{ S1, S3, S2, S4, false }, { S1, S3, S2, S4, true }, { 0, S1 | S3, S2, S4, false }, { 0, S3, S1 | S2, S4, false },
	{ S1, 0, S3 | S2, S4, false }, { S1, 0, S3 | S2, S4, true }, { S1, 0, S2, S3 | S4, false }, { S1, 0, S2, S3 | S4, true },
	{ 0, S3, S2, S1 | S4, false }, { 0, 0, S3 | S2, S1 | S4, false }, { S1, 0, 0, S2 | S3 | S4, false }, { S1, 0, 0, S2 | S3 | S4, true },
	{ S1, S1, S1, S2 | S3 | S4, false }, { 0, S3, 0, S1 | S2 | S4, false }, { S1, 0, S2, S1 | S3 | S4, false }, { 0, 0, 0, S1 | S2 | S3 | S4, false },
};
static const struct Way ways3[8] = {
	{ S1, S3, 0, S2, false }, { S1, S3, 0, S2, true }, { 0, S1 | S3, 0, S2, false }, { 0, S3, 0, S1 | S2, false },
	{ S1, 0, 0, S2 | S3, false }, { S1, 0, 0, S2 | S3, true }, { 0, 0, 0, S1 | S2 | S3, false }, { S1, 0, 0, S1 | S2 | S3, false },
};
static const struct Way ways2[4] = { { S1, 0, 0, S3, false }, { S1, 0, 0, S3, true }, { 0, 0, 0, S1 | S3, false }, { S1, 0, 0, S1 | S3, false } };

static int16_t waves[8][WAVE];
static float bends[4][8][256];       // what the LFO makes of a pitch, by its form, its depth and where it is
static uint8_t trembles[4][256];     // and of a volume: 0 to 63 steps of 3/32 dB
static uint32_t wobbles[256];        // its step for each sample
static int32_t volumes[1024 + 252];  // steps of 3/32 dB
static int32_t levels[128], sides[16];

static void tables(void) {
	if (volumes[0]) {
		return;
	}
	for (int i = 0; i < WAVE; i++) {
		double const pi = 3.14159265358979323846, m = sin((i * 2 + 1) * pi / WAVE), m2 = sin((i * 4 + 1) * pi / WAVE);
		bool const first = i < WAVE / 2;
		waves[0][i] = (int16_t) (m * 32767);
		waves[1][i] = (int16_t) (m * m * (first ? 32767 : -32768));
		waves[2][i] = (int16_t) (first ? m * 32767 : -m * 32767);
		waves[3][i] = (int16_t) (first ? m * 32767 : 0);
		waves[4][i] = (int16_t) (first ? m2 * 32767 : 0);
		waves[5][i] = (int16_t) (first ? fabs(m2) * 32767 : 0);
		waves[6][i] = 32767, waves[7][i] = 0;
	}
	for (int i = 0; i < 256; i++) {
		double const saw = (i & 127) / 127.0 - (i < 128 ? 0 : 1), square = i < 128 ? 1 : -1;
		double const part = (i & 63) / 64.0, triangle = i < 64 ? part : i < 128 ? 1 - part : i < 192 ? -part : part - 1;
		double const forms[4] = { 0, saw, square, triangle };
		for (int form = 0; form < 4; form++) {
			for (int depth = 0; depth < 8; depth++) {
				bends[form][depth][i] = (float) pow(2, cents[depth] * forms[form] / 1200);
			}
		}
		int const turn = i & 127;
		trembles[0][i] = 0, trembles[1][i] = (uint8_t) (63 - i / 4), trembles[2][i] = i < 128 ? 63 : 0;
		trembles[3][i] = (uint8_t) (i < 128 ? 63 - turn / 2 : turn / 2);
		int const rate = 256 - i, coarse = rate >> 4, fine = rate & 15;
		uint32_t const period = coarse ? (uint32_t) (fine | 16) << (coarse + 6) : (uint32_t) fine << 7;  // samples to a turn
		wobbles[i] = (uint32_t) ((UINT64_C(1) << 32) / period);
	}
	for (int i = 0; i < 1024 + 252; i++) {
		volumes[i] = (int32_t) (65536 / pow(10, i / 4.0 / (256.0 / 96) / 20));
	}
	for (int i = 0; i < 128; i++) {
		levels[i] = (int32_t) (65536 / pow(10, 0.75 * i / 20));
	}
	for (int i = 0; i < 16; i++) {
		sides[i] = (int32_t) (65536 / pow(10, outputs[i] / 20.0));
	}
}

// --- A slot ---

static unsigned form(const struct Ymf271Slot* s) {
	return s->regs[FORM] & 7;
}

static double tone(const struct Ymf271Slot* s) {  // how far it goes with each sample, before the LFO
	unsigned const fine = s->pitch & 0xFFF, octave = s->pitch >> 12, multiple = s->regs[MULTIPLE] & 15;
	double const step = (octave < 8 ? 128 << octave : octave == 8 ? 0.5 : 1 << (octave - 9)) * (multiple ? multiple : 0.5);  // (from the eighth on they are below)
	return form(s) == SAMPLED ? step * (2 * (fine | 0x800)) / (1 << (s->kind & 3)) / 8 : step * (2 * fine) / 8;
}

static int32_t speed(const struct Ymf271Slot* s, const float* times, unsigned rate, double way) {  // the volume's step for a rate, with the key's part
	unsigned const fine = s->pitch & (form(s) == SAMPLED ? 0x7FF : 0xFFF);
	unsigned const third = form(s) == SAMPLED ? (fine >= 0x100) + (fine >= 0x300) + (fine >= 0x500) : (fine >= 0x780) + (fine >= 0x900) + (fine >= 0xA80);
	unsigned const key = (s->pitch >> 12 & 7) * 4 + third, scale = s->regs[ATTACK_RATE] >> 5;
	unsigned const more = !scale ? 0 : scale < 5 ? key >> (4 - scale) : key + (1u << (scale - 4)) < 31 ? key + (1u << (scale - 4)) : 31;
	unsigned const all = rate + more < 63 ? rate + more : 63;
	return all < 4 ? 0 : (int32_t) (way / (times[all - 4] * 44.1) * 65536);
}

static unsigned held(const struct Ymf271Slot* s) {  // how far down it goes before the second decay
	return (unsigned) s->regs[RELEASE_RATE] >> 4 << 4;
}

static void keyOn(struct Ymf271Slot* s) {
	s->steps[ATTACK] = speed(s, attacks, (s->regs[ATTACK_RATE] & 31) * 2u, 255);
	s->steps[DECAY] = -speed(s, decays, (s->regs[DECAY_RATE] & 31) * 2u, held(s));
	s->steps[SUSTAIN] = -speed(s, decays, (s->regs[SUSTAIN_RATE] & 31) * 2u, 255);
	s->steps[RELEASE] = -speed(s, decays, (s->regs[RELEASE_RATE] & 15) * 4u, 255);
	s->place = 0, s->wobble = 0, s->back[0] = s->back[1] = 0;
	s->volume = FIRST, s->state = ATTACK, s->active = 1;
}

static inline int32_t loudness(struct Ymf271Slot* s) {  // moves the volume and the LFO on by a sample; 65536 is the loudest
	s->volume += s->steps[s->state];
	if (s->state == ATTACK) {
		if (s->volume >= LOUDEST) {
			s->volume = LOUDEST, s->state = DECAY;
		}
	} else if (s->volume <= 0) {
		s->volume = 0, s->active = 0;
	} else if (s->state == DECAY && s->volume >> 16 <= 255 - (int) held(s)) {
		s->state = SUSTAIN;
	}
	s->wobble += wobbles[s->regs[LFO_RATE]];
	unsigned const depths = s->regs[LFO_DEPTHS], tremolo = depths >> 6;
	unsigned const down = (255 - (unsigned) (s->volume >> 16)) * 4 + (tremolo ? (unsigned) trembles[depths & 3][s->wobble >> 24] << (tremolo - 1) : 0);
	return (int32_t) ((int64_t) volumes[down] * levels[s->regs[LEVEL] & 0x7F] >> 16);
}

static inline void onward(struct Ymf271Slot* s, double tone) {
	unsigned const depths = s->regs[LFO_DEPTHS], vibrato = depths >> 3 & 7;
	s->place += (uint32_t) (vibrato ? tone * bends[depths & 3][vibrato][s->wobble >> 24] : tone);
}

static inline void out(const struct Ymf271Slot* s, int32_t level, int32_t* mix) {
	mix[0] += (int32_t) ((int64_t) level * sides[s->regs[OUTPUTS] >> 4] >> 16);
	mix[1] += (int32_t) ((int64_t) level * sides[s->regs[OUTPUTS] & 15] >> 16);
	mix[2] += (int32_t) ((int64_t) level * sides[s->regs[OUTPUTS2] >> 4] >> 16);
	mix[3] += (int32_t) ((int64_t) level * sides[s->regs[OUTPUTS2] & 15] >> 16);
}

// --- Samples ---

static inline int32_t byteAt(const struct Ymf271Bus* bus, uint32_t address) {
	address &= MEMORY & ~bus->open;
	return bus->read ? bus->read(address) : address < bus->size ? bus->data[address] : 0;
}

static uint16_t endOf(unsigned number) {  // its bit among those that have ended; only each fourth slot has one
	return number & 3 ? 0 : (uint16_t) (1u << (number / 12 + (number % 12 >> 2) * 4));
}

static void looped(struct Ymf271* y, struct Ymf271Slot* s, unsigned number) {
	s->place += ((uint64_t) s->loop << 16) - ((uint64_t) s->end << 16);
	y->ended |= endOf(number);
	if (s->place >> 16 > s->end) {        // (the loop is shorter than a step, or begins behind the end)
		s->place = (s->place & 0xFFFF) | (uint64_t) (s->loop <= s->end ? s->loop : s->end) << 16;
	}
}

static void sampled(struct Ymf271* y, const struct Ymf271Bus* bus, unsigned number, int32_t (*mix)[4], unsigned n) {
	struct Ymf271Slot* const s = &y->slot[number];
	if (!s->active || form(s) != SAMPLED) {
		return;
	}
	double const step = tone(s);
	for (unsigned i = 0; i < n; i++) {
		if (s->place >> 16 > s->end) {
			looped(y, s, number);
		}
		int32_t level;
		uint32_t const at = (uint32_t) (s->place >> 16);
		if (s->kind & 4) {                // three bytes for two
			uint32_t const from = s->start + (at >> 1) * 3;
			int32_t const middle = byteAt(bus, from + 1);
			level = (int16_t) (byteAt(bus, from + (at & 1) * 2) << 8 | (at & 1 ? middle << 4 & 0xF0 : middle & 0xF0));
		} else {
			level = (int16_t) (byteAt(bus, s->start + at) << 8);
		}
		out(s, (int32_t) ((int64_t) level * loudness(s) >> 16), mix[i]);
		onward(s, step);
	}
}

// --- FM ---

static inline int32_t operator(struct Ymf271Slot* s, double tone, int64_t bent) {  // bent: by how much of 1/65536 of a step the others move its wave
	int32_t const loud = loudness(s);
	int32_t const level = (int32_t) ((int64_t) waves[form(s)][(s->place + (uint64_t) bent) >> 16 & (WAVE - 1)] * loud >> 16);
	onward(s, tone);
	return level;
}

static inline int64_t modulated(const struct Ymf271Slot* s, unsigned from, int32_t first, int32_t second, int32_t third) {
	int64_t const sum = (int64_t) (from & S1 ? first : 0) + (from & S2 ? second : 0) + (from & S3 ? third : 0);
	return sum * 256 * modulations[s->regs[FORM] >> 4 & 7];
}

// A voice of the slots s[0] to s[3]; the ones that are NULL have nothing to do with it
static void voice(struct Ymf271Slot* const* s, const struct Way* w, int32_t (*mix)[4], unsigned n) {
	double tones[4];
	bool active = false;
	for (unsigned o = 0; o < 4; o++) {
		tones[o] = s[o] ? tone(s[o]) : 0;
		active |= s[o] && s[o]->active;
	}
	if (!active) {
		return;
	}
	int const feedback = s[0]->regs[FORM] >> 4 & 7, back = feedback ? 1 << (feedback - 1) : 0;
	for (unsigned i = 0; i < n; i++) {
		int32_t const last = s[0]->back[1];
		int32_t const first = operator(s[0], tones[0], ((int64_t) s[0]->back[0] + last) / 2);
		int32_t const third = operator(s[2], tones[2], modulated(s[2], w->third, first, 0, 0));
		int32_t const second = s[1] ? operator(s[1], tones[1], modulated(s[1], w->second, first, 0, third)) : 0;
		int32_t const fourth = s[3] ? operator(s[3], tones[3], modulated(s[3], w->fourth, first, second, third)) : 0;
		s[0]->back[0] = last, s[0]->back[1] = (w->long_ ? third : first) * 16 * back;
		if (w->heard & S1) {
			out(s[0], first, mix[i]);
		}
		if (w->heard & S2) {
			out(s[1], second, mix[i]);
		}
		if (w->heard & S3) {
			out(s[2], third, mix[i]);
		}
		if (w->heard & S4) {
			out(s[3], fourth, mix[i]);
		}
	}
}

static void group(struct Ymf271* y, const struct Ymf271Bus* bus, unsigned g, int32_t (*mix)[4], unsigned n) {
	struct Ymf271Slot* const s[4] = { &y->slot[g], &y->slot[g + 12], &y->slot[g + 24], &y->slot[g + 36] };
	unsigned const kind = y->groups[g] & 3;
	if (kind == 0) {
		voice(s, &ways4[s[0]->regs[WAY] & 15], mix, n);
	} else if (kind == 1) {
		for (unsigned half = 0; half < 2; half++) {
			struct Ymf271Slot* const two[4] = { s[half], NULL, s[half + 2], NULL };
			voice(two, &ways2[s[half]->regs[WAY] & 3], mix, n);
		}
	} else if (kind == 2) {
		struct Ymf271Slot* const three[4] = { s[0], s[1], s[2], NULL };
		voice(three, &ways3[s[0]->regs[WAY] & 7], mix, n);
		sampled(y, bus, g + 36, mix, n);
	} else {
		for (unsigned i = 0; i < 4; i++) {
			sampled(y, bus, g + 12 * i, mix, n);
		}
	}
}

// --- The timers ---

static int64_t period(const struct Ymf271* y, unsigned timer) {
	return timer ? (int64_t) YMF271_SAMPLE * 16 * (256 - y->periods[1]) : (int64_t) YMF271_SAMPLE * (1024 - y->periods[0]);
}

static void timersTo(struct Ymf271* y, int64_t clock) {
	for (unsigned t = 0; t < 2; t++) {
		for (; y->ends[t] <= clock; y->ends[t] += period(y, t)) {
			y->status |= (uint8_t) (1 << t);
			y->asks |= y->enable >> 2 & 1 << t;
		}
	}
}

unsigned ymf271To(struct Ymf271* y, const struct Ymf271Bus* bus, int64_t clock, int32_t (*out)[4], unsigned most) {
	timersTo(y, clock);
	y->now = clock;
	int64_t const due = clock - y->at < YMF271_SAMPLE ? 0 : (clock - y->at) / YMF271_SAMPLE;
	unsigned const n = due < most ? (unsigned) due : most;
	memset(out, 0, n * sizeof(out[0]));
	for (unsigned g = 0; n && g < YMF271_GROUPS; g++) {
		group(y, bus, g, out, n);
	}
	y->at += (int64_t) n * YMF271_SAMPLE;
	return n;
}

// --- Its registers ---

static void slotWrite(struct Ymf271* y, unsigned number, unsigned reg, uint8_t data) {
	struct Ymf271Slot* const s = &y->slot[number];
	if (reg > OUTPUTS2) {
		return;
	}
	s->regs[reg] = data;
	if (reg == PITCH) {                   // the octave waits for it
		s->pitch = (uint16_t) (s->regs[OCTAVE] << 8 | data);
	} else if (reg == KEY && data & 1) {
		y->ended &= (uint16_t) ~endOf(number);
		keyOn(s);
	} else if (reg == KEY && s->active) {
		s->state = RELEASE;
	}
}

static unsigned groupOf(uint8_t address) {  // or YMF271_GROUPS for none
	return (address & 3) == 3 ? YMF271_GROUPS : (address >> 2 & 3) * 3u + (address & 3);
}

static void voiceWrite(struct Ymf271* y, unsigned bank, uint8_t address, uint8_t data) {
	unsigned const g = groupOf(address), reg = address >> 4;
	if (g == YMF271_GROUPS) {
		return;
	}
	// The key, the pitch, the way and the outputs of a voice are its first slot's, for all of them.
	static const uint8_t with[4][4] = { { S1 | S2 | S3 | S4, S2, S3, S4 }, { S1 | S3, S2 | S4, S3, S4 }, { S1 | S2 | S3, S2, S3, S4 }, { S1, S2, S3, S4 } };
	bool const common = reg == KEY || reg == PITCH || reg == OCTAVE || reg == WAY || reg == OUTPUTS || reg == OUTPUTS2;
	unsigned const which = common ? with[y->groups[g] & 3][bank] : 1u << bank;
	for (unsigned i = 0; i < 4; i++) {
		if (which >> i & 1) {
			slotWrite(y, g + 12 * i, reg, data);
		}
	}
}

static void sampleWrite(struct Ymf271* y, uint8_t address, uint8_t data) {
	unsigned const g = groupOf(address), reg = address >> 4;
	if (g == YMF271_GROUPS || reg > 9) {
		return;
	}
	struct Ymf271Slot* const s = &y->slot[4 * g];
	if (reg == 9) {
		s->kind = data;
		return;
	}
	uint32_t* const what = reg < 3 ? &s->start : reg < 6 ? &s->end : &s->loop;
	unsigned const shift = reg % 3 * 8;
	*what = (*what & ~(UINT32_C(0xFF) << shift)) | (uint32_t) (shift == 16 ? data & 0x7F : data) << shift;
}

static void timerWrite(struct Ymf271* y, const struct Ymf271Bus* bus, uint8_t address, uint8_t data) {
	if (address < 0x10) {
		if (groupOf(address) < YMF271_GROUPS) {
			y->groups[groupOf(address)] = data;
		}
	} else if (address == 0x10) {
		y->periods[0] = (uint16_t) ((y->periods[0] & 3) | data << 2);
	} else if (address == 0x11) {
		y->periods[0] = (uint16_t) ((y->periods[0] & 0x3FC) | (data & 3));
	} else if (address == 0x12) {
		y->periods[1] = data;
	} else if (address == 0x13) {
		for (unsigned t = 0; t < 2; t++) {
			if (~y->enable & data & 1 << t) {
				y->ends[t] = y->now + period(y, t);
			}
		}
		y->status &= (uint8_t) ~(data >> 4 & 3), y->asks &= (uint8_t) ~(data >> 4 & 3);
		y->enable = data;
	} else if (address >= 0x14 && address < 0x17) {
		unsigned const shift = (address - 0x14u) * 8;
		y->address = (y->address & ~(UINT32_C(0xFF) << shift)) | (uint32_t) data << shift;
		if (address == 0x16) {
			y->address &= MEMORY, y->reads = data >> 7;
		}
	} else if (address == 0x17) {
		y->address = (y->address + 1) & MEMORY;
		if (!y->reads && bus->write) {
			bus->write(y->address & ~bus->open, data);
		}
	}
}

void ymf271Write(struct Ymf271* y, const struct Ymf271Bus* bus, unsigned port, uint8_t data) {
	port &= 15;
	y->ports[port] = data;
	if (port < 8 && port & 1) {
		voiceWrite(y, port >> 1, y->ports[port - 1], data);
	} else if (port == 9) {
		sampleWrite(y, y->ports[8], data);
	} else if (port == 13) {
		timerWrite(y, bus, y->ports[12], data);
	}
}

uint8_t ymf271Read(struct Ymf271* y, const struct Ymf271Bus* bus, unsigned port) {
	port &= 15;
	if (port == 0) {
		return (uint8_t) (y->status | (y->ended & 15) << 3);
	} else if (port == 1) {
		return (uint8_t) (y->ended >> 4);
	} else if (port == 2 && y->reads) {
		uint8_t const data = y->latch;
		y->address = (y->address + 1) & MEMORY;
		y->latch = (uint8_t) byteAt(bus, y->address);
		return data;
	}
	return 0xFF;
}

void ymf271Reset(struct Ymf271* y) {
	for (unsigned i = 0; i < YMF271_SLOTS; i++) {
		y->slot[i].active = 0, y->slot[i].volume = 0;
	}
	y->ends[0] = y->ends[1] = INT64_MAX;
	y->status = y->asks = y->enable = 0;
}

void ymf271Power(struct Ymf271* y) {
	tables();
	memset(y, 0, sizeof(*y));
	ymf271Reset(y);
}

void ymf271Frame(struct Ymf271* y, int64_t cycles) {
	y->at -= cycles, y->now -= cycles;
	for (unsigned t = 0; t < 2; t++) {
		if (y->ends[t] != INT64_MAX) {
			y->ends[t] -= cycles;
		}
	}
}

void ymf271Loaded(struct Ymf271* y) {
	tables();
	y->now = y->now < -(1 << 24) || y->now > 1 << 24 ? 0 : y->now;
	y->at = y->at <= y->now && y->at > y->now - YMF271_SAMPLE ? y->at : y->now;
	y->address &= MEMORY, y->ended &= 0xFFF, y->status &= 3, y->asks &= 3, y->reads &= 1;
	y->periods[0] &= 0x3FF, y->periods[1] &= 0xFF;
	for (unsigned t = 0; t < 2; t++) {
		if (y->ends[t] != INT64_MAX && (y->ends[t] < y->now || y->ends[t] > y->now + INT64_C(384) * 16 * 256)) {
			y->ends[t] = y->now + period(y, t);
		}
	}
	for (unsigned i = 0; i < YMF271_SLOTS; i++) {
		struct Ymf271Slot* const s = &y->slot[i];
		s->start &= MEMORY, s->loop &= MEMORY, s->end &= MEMORY, s->state &= 3, s->active &= 1;
		s->volume = s->volume < 0 ? 0 : s->volume > LOUDEST ? LOUDEST : s->volume;
		for (unsigned r = 0; r < 4; r++) {
			int32_t const step = r ? -s->steps[r] : s->steps[r];
			s->steps[r] = step < 0 || step > 1 << 26 ? 0 : s->steps[r];
		}
	}
}
