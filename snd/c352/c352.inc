/* Copyright (c) R. Belmont, superctr
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 * After MAME 0.289's src/devices/sound/c352.cpp (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// The C352's steps (c352.h has its state). Included by each emulator, in one file of its own, after it defines:
//   C352_NAME(x)                a prefix for the functions made here (e.g. boardC352##x)
//   C352_TO                     the type passed through to C352_OUT (where the sound goes)
//   C352_OUT(to, fl, fr, rl, rr)  takes a sample of each output: front left and right, rear left and right
// and gets C352_NAME(Power)(c); C352_NAME(To)(c, rom, size, sample, to), which runs it up to a sample and is called
// before anything is read or written; C352_NAME(Read) and C352_NAME(Write), by 16-bit words; C352_NAME(Frame)(c,
// samples), which takes a frame off its count of samples; and C352_NAME(Loaded)(c), after a state is put back.

#include "c352.h"

#include <string.h>

enum { FRONT, REAR, PACE, MODE, BANK, START, END, LOOP };
enum {
	PLAYS = 0x8000, KEY_ON = 0x4000, KEY_OFF = 0x2000, LOOPED = 0x800, REAR_LEFT_TURNED = 0x200, FRONT_LEFT_TURNED = 0x100, RIGHT_TURNED = 0x80, GOES_BACK = 0x40,
	LINKED = 0x20, NOISE = 0x10, PACKED = 8, STEPS = 4, LOOPS = 2, REVERSE = 1, KEYS = 0x202, CONTROL = 0x200, SEEDED = 0x1234,
};

static int16_t unpacked[256];

static void table(void) {
	int loud = 0;
	for (int i = 0; i < 128 && !unpacked[255]; i++) {
		unpacked[i] = (int16_t) (loud << 5), unpacked[i + 128] = (int16_t) (~(loud << 5) & 0xFFE0);
		loud += i < 16 ? 1 : i < 24 ? 2 : i < 48 ? 4 : i < 100 ? 8 : 16;
	}
}

static void step(struct C352* c, struct C352Voice* v, const uint8_t* rom, uint32_t size) {
	uint16_t* const mode = &v->registers[MODE];
	v->before = v->last;
	if (*mode & NOISE) {
		c->noise = (uint16_t) (c->noise >> 1 ^ (c->noise & 1 ? 0xFFF6 : 0));
		v->last = (int16_t) c->noise;
		return;
	}
	uint8_t const byte = v->place < size ? rom[v->place] : 0;
	uint16_t const place = (uint16_t) v->place;
	v->last = *mode & PACKED ? unpacked[byte] : (int16_t) (byte << 8);
	if (*mode & LOOPS && *mode & REVERSE) {      // back and forth
		if (*mode & GOES_BACK && place == v->registers[LOOP]) {
			*mode &= (uint16_t) ~GOES_BACK;
		} else if (!(*mode & GOES_BACK) && place == v->registers[END]) {
			*mode |= GOES_BACK;
		}
		v->place = (v->place + (*mode & GOES_BACK ? 0xFFFFFF : 1)) & 0xFFFFFF;
	} else if (place != v->registers[END]) {
		v->place = (v->place + (*mode & REVERSE ? 0xFFFFFF : 1)) & 0xFFFFFF;
	} else if (*mode & LOOPS) {
		v->place = (*mode & LINKED ? (uint32_t) (v->registers[START] & 0xFF) << 16 : v->place & 0xFF0000) | v->registers[LOOP];
		*mode |= LOOPED;
	} else {
		*mode = (uint16_t) ((*mode | KEY_OFF) & ~PLAYS);
		v->last = 0;
	}
}

static void louder(uint8_t* now, uint8_t to) {
	*now = (uint8_t) (*now + (*now < to) - (*now > to));
}

void C352_NAME(To)(struct C352* c, const uint8_t* rom, uint32_t size, int64_t sample, C352_TO* to) {
	for (; c->at < sample; c->at++) {
		int32_t out[C352_OUTPUTS] = { 0 };
		for (unsigned n = 0; n < C352_VOICES; n++) {
			struct C352Voice* const v = &c->voice[n];
			if (!(v->registers[MODE] & PLAYS)) {
				continue;
			}
			uint32_t const next = v->part + v->registers[PACE];
			if (next & 0x10000) {
				step(c, v, rom, size);
			}
			if ((next ^ v->part) & 0x18000) {
				louder(&v->loud[0], v->registers[FRONT] >> 8), louder(&v->loud[1], v->registers[FRONT] & 0xFF);
				louder(&v->loud[2], v->registers[REAR] >> 8), louder(&v->loud[3], v->registers[REAR] & 0xFF);
			}
			v->part = next & 0xFFFF;
			uint16_t const mode = v->registers[MODE];
			int32_t const s = mode & STEPS ? v->last : (int16_t) (v->before + (int32_t) ((int64_t) v->part * (v->last - v->before) >> 16));
			out[0] += (mode & FRONT_LEFT_TURNED ? -s : s) * v->loud[0] >> 8, out[1] += (mode & RIGHT_TURNED ? -s : s) * v->loud[1] >> 8;
			out[2] += (mode & REAR_LEFT_TURNED ? -s : s) * v->loud[2] >> 8, out[3] += (mode & RIGHT_TURNED ? -s : s) * v->loud[3] >> 8;
		}
		C352_OUT(to, (int16_t) (out[0] >> 3), (int16_t) (out[1] >> 3), (int16_t) (out[2] >> 3), (int16_t) (out[3] >> 3));
	}
}

uint16_t C352_NAME(Read)(const struct C352* c, unsigned word) {
	return word < C352_VOICES * 8 ? c->voice[word / 8].registers[word % 8] : word == CONTROL ? c->control : 0;
}

void C352_NAME(Write)(struct C352* c, unsigned word, uint16_t data, uint16_t mask) {
	if (word < C352_VOICES * 8) {
		uint16_t* const r = &c->voice[word / 8].registers[word % 8];
		*r = (uint16_t) ((*r & ~mask) | (data & mask));
	} else if (word == CONTROL) {
		c->control = (uint16_t) ((c->control & ~mask) | (data & mask));
	} else if (word == KEYS && mask == 0xFFFF) {
		for (unsigned n = 0; n < C352_VOICES; n++) {
			struct C352Voice* const v = &c->voice[n];
			uint16_t* const mode = &v->registers[MODE];
			if (*mode & KEY_ON) {
				v->place = (uint32_t) (v->registers[BANK] & 0xFF) << 16 | v->registers[START];
				v->last = v->before = 0, v->part = 0xFFFF;
				*mode = (uint16_t) ((*mode | PLAYS) & ~(KEY_ON | LOOPED));
				memset(v->loud, 0, sizeof(v->loud));
			}
			if (*mode & KEY_OFF) {
				*mode &= (uint16_t) ~(PLAYS | KEY_OFF);
				v->part = 0xFFFF;
			}
		}
	}
}

void C352_NAME(Power)(struct C352* c) {
	table();
	memset(c, 0, sizeof(*c));
	c->noise = SEEDED;
}

void C352_NAME(Frame)(struct C352* c, int64_t samples) {
	c->at -= samples;
}

void C352_NAME(Loaded)(struct C352* c) {
	table();
	c->at = 0;
	for (unsigned n = 0; n < C352_VOICES; n++) {
		c->voice[n].place &= 0xFFFFFF, c->voice[n].part &= 0xFFFF;
	}
}
