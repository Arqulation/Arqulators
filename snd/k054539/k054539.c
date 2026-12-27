/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/sound/k054539.cpp (BSD-3-Clause). */

#include "k054539.h"

#include <math.h>
#include <string.h>

// A voice's 32 registers, and those after them
enum { PITCH = 0, VOLUME = 3, ECHO_VOLUME = 4, PLACE = 5, ECHO_DELAY = 6, LOOP = 8, POSITION = 12 };
enum { INPUT_PLACE = 0x13F, KINDS = 0x200, KEY_ON = 0x214, KEY_OFF = 0x215, TIMER = 0x227, ACTIVE = 0x22C, DATA = 0x22D, BANK = 0x22E, CONTROL = 0x22F };
enum { PLAYS = 0x01, READS = 0x10, TIMES = 0x20, STAYS = 0x80 };        // the bits of CONTROL
enum { BYTES = 0, WORDS = 4, PACKED = 8, BACKWARDS = 0x20 };            // of the first of a voice's two bytes in KINDS
enum { RAM_BANK = 0x80, BANK_SIZE = 0x20000, ECHO = 0x2000, FULL = 0x10000, SCALE = 24 };
enum { TIMER_CLOCKS = K054539_CLOCKS * 14400 / 2 };                     // over 38 and the timer's register: half a turn of its pin
enum { PLACES = 15, MIDDLE = 7 };
#define MOST 1.80                                                       // times a sample's size
static double loudness[256], places[PLACES];

void k054539Rom(struct K054539Wiring* w, const uint8_t* rom, uint32_t size) {
	w->rom = rom, w->size = size, w->mameLike = false;
	for (w->mask = 0; w->mask < size - 1; w->mask = w->mask << 1 | 1) {
	}
	for (unsigned i = 0; i < 256; i++) {
		loudness[i] = pow(10, -36.0 / 64 / 20 * i) / 4;  // 36 dB for 64 steps, and a quarter for the eight voices that are added up
	}
	for (unsigned i = 0; i < PLACES; i++) {
		places[i] = sqrt(i / (PLACES - 1.0));            // (the power stays the same wherever a voice is)
	}
	for (unsigned i = 0; i < K054539_VOICES; i++) {
		w->gain[i] = 1;
	}
}

static uint8_t rom(const struct K054539Wiring* w, uint32_t address) {
	address &= w->mask & 0xFFFFFF;
	return address < w->size ? w->rom[address] : 0;
}

void k054539Power(struct K054539* k) {
	memset(k, 0, sizeof(*k));
}

static uint32_t three(const uint8_t* r) {
	return r[0] | (uint32_t) r[1] << 8 | (uint32_t) r[2] << 16;
}

// From the right (11) to the left (1F); some programs write 81 to 8F for the same
static unsigned placeOf(unsigned place) {
	return place >= 0x81 && place <= 0x8F ? place - 0x81 : place >= 0x11 && place <= 0x1F ? place - 0x11 : MIDDLE;
}

struct Level {
	int32_t left, right, echo;    // in 2^-SCALE
	unsigned delay;
};

static int32_t fixed(double gain) {
	return (int32_t) ((gain > MOST ? MOST : gain) * (1 << SCALE));
}

static void levelMake(const struct K054539* k, const struct K054539Wiring* w, unsigned n, struct Level* l) {
	const uint8_t* const r = &k->registers[32 * n];
	unsigned const echo = r[VOLUME] + r[ECHO_VOLUME], place = placeOf(r[PLACE]);
	double const loud = loudness[r[VOLUME]] * (double) w->gain[n];
	l->left = fixed(loud * places[place]), l->right = fixed(loud * places[PLACES - 1 - place]);
	l->echo = fixed(loudness[echo > 255 ? 255 : echo] * (double) w->gain[n] / 2);
	l->delay = (unsigned) (r[ECHO_DELAY] | r[ECHO_DELAY + 1] << 8) >> 3;
}

static void silence(struct K054539* k, unsigned n) {
	if (!(k->registers[CONTROL] & STAYS)) {
		k->registers[ACTIVE] &= (uint8_t) ~(1u << n);
	}
}

// What is at a voice's position, or at its loop's start if that is the mark of the end; false if it has come to its end
static bool fetch(const struct K054539Wiring* w, struct K054539Voice* v, unsigned kind, bool loops, uint32_t loop) {
	static const int16_t steps[16] = { 0, 0x100, 0x200, 0x400, 0x800, 0x1000, 0x2000, 0x4000, 0, -0x4000, -0x2000, -0x1000, -0x800, -0x400, -0x200, -0x100 };
	v->before = v->now;
	for (;; loops = false) {
		uint32_t const at = kind == PACKED ? v->position >> 1 : v->position;
		int32_t data = rom(w, at);
		bool over;
		if (kind == BYTES) {
			data = (int16_t) (data << 8), over = data == INT16_MIN;
		} else if (kind == WORDS) {
			data = (int16_t) (data | rom(w, at + 1) << 8), over = data == INT16_MIN;
		} else {
			over = data == 0x88;
			data = v->before + steps[v->position & 1 ? data >> 4 : data & 15];
			data = data > INT16_MAX ? INT16_MAX : data < INT16_MIN ? INT16_MIN : data;
		}
		if (!over || !loops) {
			v->now = (int16_t) (over ? 0 : data);
			return !over;
		}
		v->position = kind == PACKED ? loop << 1 : loop;
	}
}

static void voiceStep(struct K054539* k, const struct K054539Wiring* w, unsigned n) {
	uint8_t* const r = &k->registers[32 * n];
	const uint8_t* const how = &k->registers[KINDS + 2 * n];
	struct K054539Voice* const v = &k->voices[n];
	unsigned const kind = how[0] & 0x0C;
	bool const backwards = how[0] & BACKWARDS;
	int32_t const pitch = (int32_t) three(&r[PITCH]);
	uint32_t const step = (backwards ? UINT32_MAX : 1u) * (kind == WORDS ? 2 : 1);
	if (three(&r[POSITION]) != v->position) {
		v->position = three(&r[POSITION]), v->part = 0, v->now = v->before = 0;
	}
	if (kind == 0x0C) {
		return;  // (nobody knows what that would be)
	}
	if (kind == PACKED) {
		v->position <<= 1, v->part <<= 1;
		v->position |= v->part >> 16 & 1, v->part &= 0xFFFF;
	}
	v->part += backwards ? -pitch : pitch;
	while (v->part < 0 || v->part >= FULL) {
		v->part += backwards ? FULL : -FULL;
		v->position += step;
		if (!fetch(w, v, kind, how[1] & 1, three(&r[LOOP]))) {
			silence(k, n);
			v->part &= FULL - 1;
			break;
		}
	}
	if (kind == PACKED) {
		v->part = v->part >> 1 | (int32_t) (v->position & 1) << 15;
		v->position >>= 1;
	}
	v->position &= 0xFFFFFF;
	if (!(k->registers[CONTROL] & STAYS)) {
		r[POSITION] = (uint8_t) v->position, r[POSITION + 1] = (uint8_t) (v->position >> 8), r[POSITION + 2] = (uint8_t) (v->position >> 16);
	}
}

unsigned k054539To(struct K054539* k, const struct K054539Wiring* w, int64_t clock, int32_t (*out)[2], unsigned most) {
	struct Level levels[K054539_VOICES];
	bool const plays = k->registers[CONTROL] & PLAYS;
	unsigned made = 0;
	for (unsigned i = 0; plays && i < K054539_VOICES && k->at + K054539_CLOCKS <= clock; i++) {
		levelMake(k, w, i, &levels[i]);
	}
	for (; made < most && k->at + K054539_CLOCKS <= clock; k->at += K054539_CLOCKS) {
		int64_t left = 0, right = 0;
		if (plays) {
			left = right = (int64_t) k->ram[k->echoAt] * (1 << SCALE);
			k->ram[k->echoAt] = 0;
			for (unsigned i = 0; i < K054539_VOICES; i++) {
				if (k->registers[ACTIVE] >> i & 1) {
					const struct Level* const l = &levels[i];
					voiceStep(k, w, i);
					int64_t const value = k->voices[i].now;
					left += value * l->left, right += value * l->right;
					// A delay of 0 is the longest: the place has just been read. (MAME adds the present place twice.)
					int16_t* const echo = &k->ram[(l->delay + (w->mameLike ? 2u : 1u) * k->echoAt) & (ECHO - 1)];
					*echo = (int16_t) (*echo + value * l->echo / (1 << SCALE));
				}
			}
			k->echoAt = (k->echoAt + 1) & (ECHO - 1);
		}
		out[made][0] = (int32_t) (left >> SCALE), out[made++][1] = (int32_t) (right >> SCALE);
	}
	return made;
}

static unsigned ramAt(const struct K054539* k) {
	return (k->pointer & 0x3FFF) | (k->pointer & 0x10000) >> 2;
}

static void timerSet(struct K054539* k, int64_t clock) {
	uint32_t const sum = TIMER_CLOCKS + k->rest;
	k->fires = clock + sum / k->period, k->rest = sum % k->period;
}

void k054539Write(struct K054539* k, int64_t clock, unsigned n, uint8_t data) {
	bool const later = k->registers[CONTROL] & PLAYS;
	if (n >= K054539_REGISTERS) {
		return;
	}
	if (n < 32 * K054539_VOICES) {
		unsigned const at = (n & 31) - POSITION;
		if (later && at < 3) {
			k->starts[n >> 5][at] = data;
			return;
		}
	} else if (n == KEY_ON || n == KEY_OFF) {
		for (unsigned i = 0; i < K054539_VOICES; i++) {
			if (!(data >> i & 1)) {
				continue;
			}
			if (n == KEY_OFF) {
				silence(k, i);
				continue;
			}
			if (later) {
				memcpy(&k->registers[32 * i + POSITION], k->starts[i], 3);
			}
			k->registers[ACTIVE] |= (uint8_t) (k->registers[CONTROL] & STAYS ? 0 : 1u << i);
		}
	} else if (n == TIMER) {
		k->period = 38u + data, k->rest = 0, k->pin = 0;
		timerSet(k, clock);
	} else if (n == DATA) {
		if (k->bank == RAM_BANK) {
			((uint8_t*) k->ram)[ramAt(k)] = data;
		}
		k->pointer = (k->pointer + 1) & (BANK_SIZE - 1);
	} else if (n == BANK) {
		k->bank = data, k->pointer = 0;
	} else if (n == CONTROL && !(data & TIMES)) {
		k->pin = 0;
	}
	k->registers[n] = data;
}

uint8_t k054539Read(struct K054539* k, const struct K054539Wiring* w, unsigned n) {
	if (n >= K054539_REGISTERS) {
		return 0;
	}
	if (n != DATA) {
		return k->registers[n];
	}
	if (!(k->registers[CONTROL] & READS)) {
		return 0;
	}
	uint8_t const data = k->bank == RAM_BANK ? ((const uint8_t*) k->ram)[ramAt(k)] : rom(w, (uint32_t) k->bank * BANK_SIZE + k->pointer);
	k->pointer = (k->pointer + 1) & (BANK_SIZE - 1);
	return data;
}

int64_t k054539Next(const struct K054539* k) {
	return k->period && (k->registers[CONTROL] & TIMES) ? k->fires : INT64_MAX;
}

bool k054539Timer(struct K054539* k, int64_t clock) {
	bool rose = false;
	while (k->period && k->fires <= clock) {
		if (k->registers[CONTROL] & TIMES) {
			k->pin ^= 1;
			rose |= k->pin;
		}
		timerSet(k, k->fires);
	}
	return rose;
}

void k054539Input(const struct K054539* k, float* left, float* right) {
	unsigned const written = k->registers[INPUT_PLACE], place = written < 0x80 ? placeOf(written) : MIDDLE;
	*left = (float) places[place], *right = (float) places[PLACES - 1 - place];
}

void k054539Frame(struct K054539* k, int64_t clocks) {
	k->at -= clocks, k->fires -= clocks;
	if (!k->period) {
		k->fires = 0;
	}
}

void k054539Loaded(struct K054539* k) {
	k->at = k->at < -100000 || k->at > 1000000 ? 0 : k->at;
	k->fires = k->fires < -100000 || k->fires > 1000000 ? 0 : k->fires;
	k->period = k->period && (k->period < 38 || k->period > 38 + 255) ? 38 : k->period;
	k->rest %= k->period ? k->period : 1;
	for (unsigned i = 0; i < K054539_VOICES; i++) {
		k->voices[i].part &= 0xFFFF;
	}
	k->pin &= 1, k->echoAt &= ECHO - 1, k->pointer &= BANK_SIZE - 1;
}
