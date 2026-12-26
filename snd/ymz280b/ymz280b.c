/* Copyright (c) Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/sound/ymz280b.cpp (BSD-3-Clause). */

#include "ymz280b.h"

#include <string.h>

enum { ONE = 512, STEP_LEAST = 0x7F, STEP_MOST = 0x6000, VOICES = 8 };
enum { KEYS_ON = 0x80, MEMORY = 0x40, INTERRUPTS = 0x10 };  // bits of the last register
enum { ADPCM = 1, BYTES, WORDS };

void ymz280bPower(struct Ymz280b* y) {
	memset(y, 0, sizeof(*y));
	for (unsigned n = 0; n < VOICES; n++) {
		y->voice[n].part = ONE;
	}
	for (unsigned n = 0; n < 4; n++) {
		y->shares[n] = n << 22;
	}
}

static uint8_t byteAt(const struct Ymz280b* y, const struct Ymz280bRom* rom, uint32_t at) {
	at = y->shares[at >> 22 & 3] + (at & 0x3FFFFF);
	return at < rom->size ? rom->data[at] : 0;
}

// --- A voice ---

static void decode(struct Ymz280bVoice* v, unsigned nibble) {
	static const uint16_t scale[8] = { 0xE6, 0xE6, 0xE6, 0xE6, 0x133, 0x199, 0x200, 0x266 };
	int32_t const difference = v->step * (int32_t) ((nibble & 7) * 2 + 1) / 8, signal = v->signal + (nibble & 8 ? -difference : difference);
	v->signal = signal > 32767 ? 32767 : signal < -32768 ? -32768 : signal;
	int32_t const step = v->step * scale[nibble & 7] >> 8;
	v->step = step > STEP_MOST ? STEP_MOST : step < STEP_LEAST ? STEP_LEAST : step;
}

static unsigned stepOf(const struct Ymz280bVoice* v) {  // half bytes to a sample
	return v->mode == ADPCM ? 1 : v->mode == BYTES ? 2 : 4;
}

// The next of a voice's samples. True when it was the last.
static bool next(const struct Ymz280b* y, struct Ymz280bVoice* v, const struct Ymz280bRom* rom) {
	v->before = v->now;
	if (!v->playing) {
		// (How the chip goes to silence isn't known. By MAME a voice that ends dies away, and one whose key is let go stops at once.)
		v->now = !v->fades ? 0 : v->now < 0 ? -(-v->now * 15 >> 4) : v->now * 15 >> 4;
		v->fades &= v->now != 0;
		return false;
	}
	uint8_t const byte = byteAt(y, rom, v->place >> 1);
	if (v->mode == ADPCM) {
		decode(v, v->place & 1 ? byte & 15 : byte >> 4);
		v->now = v->signal;
	} else if (v->mode == BYTES) {
		v->now = (int8_t) byte * 256;
	} else {
		v->now = (int16_t) (byteAt(y, rom, (v->place >> 1) + 1) << 8 | byte);
	}
	v->place += stepOf(v);
	if (v->loops) {
		if (v->mode == ADPCM && v->place == v->loopStart && !v->looped) {
			v->loopSignal = v->signal, v->loopStep = v->step;
		}
		if (v->place >= v->loopEnd && v->keyed) {
			v->place = v->loopStart;
			if (v->mode == ADPCM) {
				v->signal = v->loopSignal, v->step = v->loopStep;
				v->looped = 1;
			}
		}
	}
	if (v->place < v->stop) {
		return false;
	}
	v->playing = 0, v->fades = 1;
	return true;
}

static void voiceRun(struct Ymz280b* y, unsigned n, const struct Ymz280bRom* rom, int32_t (*sums)[2], unsigned count) {
	struct Ymz280bVoice* const v = &y->voice[n];
	int32_t const left = v->pan <= 8 ? v->level : v->level * (15 - v->pan) / 7;
	int32_t const right = v->pan >= 8 ? v->level : v->pan ? v->level * (v->pan - 1) / 7 : 0;
	for (unsigned i = 0; i < count; i++) {
		if (!v->playing && !v->now && !v->before) {
			v->part = ONE;  // (the next sound begins at once)
			return;
		}
		if (v->part >= ONE) {
			v->part -= ONE;
			y->status |= (uint8_t) (next(y, v, rom) << n);
		}
		int32_t const level = (v->before * (ONE - v->part) + v->now * v->part) >> 9;
		sums[i][0] += level * left / 2;
		sums[i][1] += level * right / 2;
		v->part = (uint16_t) (v->part + v->pitch + 1);
		if (v->part >= ONE) {
			v->part -= ONE;
			y->status |= (uint8_t) (next(y, v, rom) << n);
		}
	}
}

unsigned ymz280bTo(struct Ymz280b* y, const struct Ymz280bRom* rom, int64_t clock, int32_t (*out)[2], unsigned most) {
	int64_t const due = clock - y->at < YMZ280B_SAMPLE ? 0 : (clock - y->at) / YMZ280B_SAMPLE;
	unsigned const count = due < most ? (unsigned) due : most;
	memset(out, 0, count * sizeof(out[0]));
	for (unsigned n = 0; n < VOICES; n++) {
		voiceRun(y, n, rom, out, count);
	}
	y->at += (int64_t) count * YMZ280B_SAMPLE;
	return count;
}

int64_t ymz280bNext(const struct Ymz280b* y) {
	int64_t samples = INT64_MAX;
	for (unsigned n = 0; n < VOICES; n++) {
		const struct Ymz280bVoice* const v = &y->voice[n];
		if (!v->playing || !(y->control & INTERRUPTS) || !(y->mask >> n & 1) || (y->status >> n & 1)) {
			continue;
		}
		uint32_t end = v->stop;
		if (v->loops && v->keyed) {
			if (v->loopEnd <= v->stop && v->loopStart < v->stop) {
				continue;  // (it goes on until its key is let go)
			}
			end = v->loopEnd < end ? v->loopEnd : end;
		}
		unsigned const each = stepOf(v), pitch = v->pitch + 1;
		int64_t const left = end > v->place ? (end - v->place + each - 1) / each : 1;  // samples of its own, with the last
		int64_t const due = (left * ONE - v->part + pitch - 1) / pitch;
		samples = due < 1 ? 1 : due < samples ? due : samples;
	}
	return samples == INT64_MAX ? INT64_MAX : y->at + samples * YMZ280B_SAMPLE;
}

// --- Its registers ---

static void voiceWrite(struct Ymz280b* y, unsigned address, uint8_t data) {
	struct Ymz280bVoice* const v = &y->voice[address >> 2 & 7];
	unsigned const row = address >> 5;
	if (row) {  // where it starts, its loop's two ends and where it stops, the highest byte first
		uint32_t* const places[4] = { &v->start, &v->loopStart, &v->loopEnd, &v->stop };
		uint32_t* const place = places[address & 3];
		unsigned const shift = 25 - 8 * row;
		*place = (*place & ~(UINT32_C(0xFF) << shift)) | (uint32_t) data << shift;
		return;
	}
	switch (address & 3) {
	case 0:
		v->pitch = (uint16_t) ((v->pitch & 0x100) | data);
		break;
	case 1:
		v->loops = data >> 4 & 1;
		if (data & 0x60) {
			v->mode = data >> 5 & 3;
		} else {
			data &= 0x7F;  // (no kind of samples: as a key let go)
		}
		v->pitch = (uint16_t) ((v->pitch & 0xFF) | (v->mode == ADPCM ? 0u : (data & 1u) << 8));
		if (!v->keyed && (data & 0x80) && (y->control & KEYS_ON)) {
			v->playing = 1, v->fades = 0, v->looped = 0;
			v->place = v->start;
			v->signal = v->loopSignal = 0;
			v->step = v->loopStep = STEP_LEAST;
		} else if (v->keyed && !(data & 0x80)) {
			v->playing = v->fades = 0;
		}
		v->keyed = data >> 7;
		break;
	case 2:
		v->level = data;
		break;
	default:
		v->pan = data & 15;
		break;
	}
}

static void controlWrite(struct Ymz280b* y, uint8_t data) {
	bool const was = y->control & KEYS_ON, is = data & KEYS_ON;
	for (unsigned n = 0; n < VOICES && was != is; n++) {
		struct Ymz280bVoice* const v = &y->voice[n];
		if (!is) {
			v->playing = v->fades = 0;
		} else if (v->keyed && v->loops) {
			v->playing = 1;
		}
	}
	y->control = data;
}

void ymz280bWrite(struct Ymz280b* y, const struct Ymz280bRom* rom, unsigned port, uint8_t data) {
	if (!(port & 1)) {
		y->address = data;
		return;
	}
	if (y->address < 0x80) {
		voiceWrite(y, y->address, data);
		return;
	}
	switch (y->address) {
	case 0x84: case 0x85:
		y->memoryPart[y->address & 1] = data;
		break;
	case 0x86:
		y->memoryAt = (uint32_t) y->memoryPart[0] << 16 | (uint32_t) y->memoryPart[1] << 8 | data;
		if (y->control & MEMORY) {
			y->memoryByte = byteAt(y, rom, y->memoryAt);
		}
		break;
	case 0x87:
		if (y->control & MEMORY) {
			if (rom->ram && y->memoryAt < rom->size) {
				rom->ram[y->memoryAt] = data;
			}
			y->memoryAt = (y->memoryAt + 1) & 0xFFFFFF;
		}
		break;
	case 0xFE:
		y->mask = data;
		break;
	case 0xFF:
		controlWrite(y, data);
		break;
	default:  // (80 to 82 are for a chip of effects beside it, which no board here has)
		break;
	}
}

uint8_t ymz280bRead(struct Ymz280b* y, const struct Ymz280bRom* rom, unsigned port) {
	if (port & 1) {
		uint8_t const status = y->status;
		y->status = 0;
		return status;
	}
	if (!(y->control & MEMORY)) {
		return 0xFF;
	}
	uint8_t const data = y->memoryByte;
	y->memoryByte = byteAt(y, rom, y->memoryAt);
	y->memoryAt = (y->memoryAt + 1) & 0xFFFFFF;
	return data;
}

static int32_t level16(int32_t v) {
	return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

static int32_t stepSize(int32_t v) {
	return v > STEP_MOST ? STEP_MOST : v < STEP_LEAST ? STEP_LEAST : v;
}

void ymz280bLoaded(struct Ymz280b* y) {
	for (unsigned n = 0; n < VOICES; n++) {
		struct Ymz280bVoice* const v = &y->voice[n];
		v->part = v->part > ONE ? ONE : v->part;
		v->pitch &= 0x1FF, v->mode &= 3, v->pan &= 15;
		v->signal = level16(v->signal), v->loopSignal = level16(v->loopSignal), v->before = level16(v->before), v->now = level16(v->now);
		if (v->step || v->loopStep) {  // (both 0 until the voice first plays)
			v->step = stepSize(v->step), v->loopStep = stepSize(v->loopStep);
		}
	}
	y->memoryAt &= 0xFFFFFF;
	y->at = y->at < -1000000 || y->at > 1000000 ? 0 : y->at;
}
