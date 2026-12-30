/* Copyright (c) Olivier Galibert, R. Belmont, hap, superctr
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/sound/zsg2.cpp (BSD-3-Clause). */

#include "zsg2.h"

#include <string.h>

enum { PLAYS = 0x8000 };
enum { KEYS_ON = 0, KEYS_OFF = 4, PLACE_LOW = 0x1C, PLACE_HIGH, DATA_LOW, DATA_HIGH };  // the registers after the voices'

static int32_t within(int32_t x) {
	return x < -32768 ? -32768 : x > 32767 ? 32767 : x;
}

static uint32_t block(const struct Zsg2Rom* rom, uint32_t n) {
	if (n >= rom->size / 4) {
		return 0;
	}
	const uint8_t* b = rom->data + 4 * (size_t) n;
	return b[0] | (uint32_t) b[1] << 8 | (uint32_t) b[2] << 16 | (uint32_t) b[3] << 24;
}

// Four samples of 7 bits, the last one's in what the others leave, and how far they are shifted down
static void unpack(struct Zsg2Voice* v, const struct Zsg2Rom* rom) {
	uint32_t const b = block(rom, v->page | v->at);
	uint8_t const raw[4] = {
		b >> 8 & 0x7F, b >> 16 & 0x7F, b >> 24 & 0x7F, (uint8_t) ((b >> 9 & 0x40) | (b >> 18 & 0x20) | (b >> 27 & 0x10) | (b & 15)),
	};
	v->samples[0] = v->samples[4];
	for (int i = 0; i < 4; i++) {
		int32_t const x = (int16_t) (raw[i] << 9) >> (b >> 4 & 15);
		v->before += x - ((v->before + 0x20) >> 6);
		v->samples[i + 1] = (int16_t) within(v->before >> 1);
	}
}

static uint16_t glide(uint16_t from, uint16_t to, int16_t step) {
	int32_t const x = from + step;
	return (uint16_t) (step < 0 ? (x < to ? to : x) : (x > to ? to : x));
}

void zsg2Clock(struct Zsg2* z, const struct Zsg2Rom* rom, int32_t out[4]) {
	static const uint16_t gains[32] = {  // 1 dB a step
		0, 2072, 2325, 2608, 2927, 3284, 3685, 4134, 4639, 5205, 5840, 6553, 7353, 8250, 9257, 10386,
		11653, 13075, 14671, 16461, 18470, 20723, 23252, 26089, 29273, 32845, 36853, 41349, 46395, 52056, 58408, 65535,
	};
	out[0] = out[1] = out[2] = out[3] = 0;
	for (unsigned n = 0; n < ZSG2_VOICES; n++) {
		struct Zsg2Voice* const v = &z->voices[n];
		if (!(v->status & PLAYS)) {
			continue;
		}
		v->part += v->step;
		if (v->part >= 0x10000) {
			if (++v->at >= v->end) {
				v->at = v->loop;
				if (v->at + 1 >= v->end) {
					v->volume = 0;
					v->status &= (uint16_t) ~PLAYS;
					continue;
				}
			}
			if (v->at == v->start) {
				v->before = 0;
			}
			v->part &= 0xFFFF;
			unpack(v, rom);
		}
		unsigned const i = v->part >> 14;
		int32_t x = v->samples[i];
		x += (int32_t) (((int64_t) (v->part << 2 & 0xFFFF) * (int16_t) (v->samples[i + 1] - x)) >> 16);
		v->filtered = (int32_t) ((uint32_t) v->filtered + (uint32_t) (x - (v->filtered >> 16)) * v->cutoff);
		x = v->filtered >> 16;
		if (!v->cutoff) {
			v->filtered >>= 1;
		}
		x = (int32_t) (((int64_t) x * v->volume) >> 16);
		for (unsigned k = 0; k < 4; k++) {
			out[k] += (int32_t) (((int64_t) (v->gain[k] & 0x80 ? -x : x) * gains[v->gain[k] & 31]) >> 16);
		}
		if (z->odd) {
			v->volume = glide(v->volume, v->volumeTo, v->volumeStep);
			v->cutoff = glide(v->cutoff, v->cutoffTo, v->cutoffStep);
		}
	}
	for (unsigned k = 0; k < 4; k++) {
		out[k] = within(out[k]);
	}
	z->odd ^= 1;
}

static int16_t glideStep(uint8_t v) {  // a digit with a sign, and how far it is shifted up
	int16_t const digit = (int16_t) ((v & 15) << 12);
	return (int16_t) ((int16_t) ((uint32_t) ((digit >> 12) ^ 8) << (v >> 4)) >> 4);
}

static void voiceWrite(struct Zsg2Voice* v, unsigned n, uint16_t data) {
	v->registers[n] = data;
	switch (n) {
	case 0x0: v->start = (v->start & 0xFF00) | data >> 8; break;
	case 0x1: v->start = (v->start & 0xFF) | (data & 0xFF) << 8, v->page = (uint32_t) (data & 0xFF00) << 8; break;
	case 0x3: v->status = (uint16_t) ((v->status & PLAYS) | (data & 0x7FFF)); break;
	case 0x4: v->step = data + 1u; break;
	case 0x5: v->loop = (v->loop & 0xFF00) | (data & 0xFF), v->gain[3] = (uint8_t) (data >> 8); break;
	case 0x6: v->end = data; break;
	case 0x7: v->loop = (v->loop & 0xFF) | (data & 0xFF) << 8, v->gain[2] = (uint8_t) (data >> 8); break;
	case 0x8: v->cutoffFirst = data; break;
	case 0x9: v->cutoff = data; break;
	case 0xB: v->volume = data; break;
	case 0xC: v->cutoffTo = data; break;
	case 0xD: v->gain[1] = (uint8_t) (data >> 8), v->cutoffStep = glideStep((uint8_t) data); break;
	case 0xE: v->volumeTo = data; break;
	case 0xF: v->gain[0] = (uint8_t) (data >> 8), v->volumeStep = glideStep((uint8_t) data); break;
	}
}

void zsg2Write(struct Zsg2* z, unsigned n, uint16_t data) {
	if (n < 0x300) {
		voiceWrite(&z->voices[n >> 4], n & 15, data);
		return;
	}
	n -= 0x300;
	if (n < KEYS_ON + 3 || (n >= KEYS_OFF && n < KEYS_OFF + 3)) {
		for (unsigned i = 0; i < 16; i++) {
			struct Zsg2Voice* const v = &z->voices[(n & 3) << 4 | i];
			if (!(data >> i & 1)) {
				continue;
			}
			v->volume = 0;
			if (n >= KEYS_OFF) {
				v->status &= (uint16_t) ~PLAYS;
				continue;
			}
			v->status |= PLAYS;
			v->at = v->start - 1, v->part = 0x10000;
			v->volumeStep = 0x400;
			v->cutoff = v->cutoffFirst;
			v->filtered = 0;
		}
	} else if (n == PLACE_LOW) {
		z->place = (z->place & 0x3FFFC000) | data >> 2;
	} else if (n == PLACE_HIGH) {
		z->place = (z->place & 0x3FFF) | (uint32_t) data << 14;
	} else if (n < 32) {
		z->registers[n] = data;
	}
}

uint16_t zsg2Read(const struct Zsg2* z, const struct Zsg2Rom* rom, unsigned n) {
	if (n < 0x300) {
		const struct Zsg2Voice* const v = &z->voices[n >> 4];
		return (n & 15) == 3 ? v->status : (n & 15) == 9 ? v->cutoff : (n & 15) == 11 ? v->volume : v->registers[n & 15];
	}
	n -= 0x300;
	return n == 0x14 ? 0 : n == DATA_LOW ? (uint16_t) block(rom, z->place) : n == DATA_HIGH ? (uint16_t) (block(rom, z->place) >> 16) : n < 32 ? z->registers[n] : 0;
}

void zsg2Power(struct Zsg2* z) {
	memset(z, 0, sizeof(*z));
	for (unsigned n = 0; n < ZSG2_VOICES; n++) {
		z->voices[n].step = 1;
		z->voices[n].volumeStep = z->voices[n].cutoffStep = glideStep(0);
	}
}

void zsg2Loaded(struct Zsg2* z) {
	z->odd &= 1;
	z->place &= 0x3FFFFFFF;
	for (unsigned n = 0; n < ZSG2_VOICES; n++) {
		struct Zsg2Voice* const v = &z->voices[n];
		v->part = v->part > 0x1FFFF ? 0 : v->part;  // (a voice that has ended stays past its block)
		v->step = v->step > 0x10000 ? 0x10000 : v->step;
		v->before = v->before < -(1 << 24) || v->before > 1 << 24 ? 0 : v->before;
	}
}
