/* Copyright (c) 2021 Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After ymfm's ymfm_opl.cpp and ymfm_pcm.cpp (BSD-3-Clause). */

#include "ymf278b.h"

#include <string.h>

enum Ymf278bState { ATTACK, DECAY, SUSTAIN, RELEASE, REVERB };
enum { FM_CLOCKS = 684, SILENT = 0x3FF, QUIET = 0x200, REVERB_FROM = 0xC0, DAMPED = 0x80, HEADER = 12, ONE = 0x10000 };
enum { BUSY_FM = 56, BUSY_WAVES = 88, LOADING = 13 };  // (the last one is about 300 microseconds in samples)
// Registers, those from WAVE on with one for each voice
enum { MODE = 0x02, PLACE = 0x03, DATA = 0x06, WAVE = 0x08, PITCH = 0x20, OCTAVE = 0x38, LEVEL = 0x50, KEY = 0x68, WOBBLE = 0x80, RATES = 0x98, SUSTAINS = 0xB0,
	RELEASES = 0xC8, TREMOLO = 0xE0, MIX_FM = 0xF8, MIX_WAVES = 0xF9 };

static uint8_t byteAt(const struct Ymf278bMemory* memory, uint32_t at) {
	at = memory->banks ? (uint32_t) memory->banks[at >> 20 & 3] << 20 | (at & 0xFFFFF) : at;
	at &= 0x3FFFFF;
	if (memory->ram && at - memory->ramAt < memory->ramSize) {
		return memory->ram[at - memory->ramAt];
	}
	if (at >= memory->size && memory->size && !(memory->size & (memory->size - 1))) {
		at &= memory->size - 1;
	}
	return at < memory->size ? memory->data[at] : 0;
}

// --- A voice ---

static int signed4(unsigned x) {
	return (int) (x & 7) - (int) (x & 8);
}

static uint8_t rateOf(unsigned rate, int add) {
	int const sum = 4 * (int) rate + add;
	return (uint8_t) (!rate ? 0 : rate == 15 || sum > 63 ? 63 : sum < 0 ? 0 : sum);
}

static void refresh(struct Ymf278b* y, unsigned n) {
	static const uint8_t wobbleSteps[8] = { 1, 12, 19, 25, 31, 35, 37, 42 }, tremolos[8] = { 0, 0x14, 0x20, 0x28, 0x30, 0x40, 0x50, 0x80 };
	static const uint8_t vibratos[8] = { 0, 2, 3, 4, 6, 12, 24, 48 };
	struct Ymf278bVoice* const v = &y->voice[n];
	const uint8_t* const r = y->regs + n;
	int const octave = signed4(r[OCTAVE] >> 4), pan = signed4(r[KEY]);
	unsigned const number = r[PITCH] >> 1 | (r[OCTAVE] & 7u) << 7, sustain = r[SUSTAINS] >> 4, correction = r[RELEASES] >> 4;
	v->step = octave + 7 < 0 ? (0x400 | number) >> 3 : (0x400 | number) << (octave + 7) >> 2;
	v->left = (uint16_t) (pan == 7 || pan == -8 ? SILENT : pan > 0 ? 0x20 * pan : 0);
	v->right = (uint16_t) (pan <= -7 ? SILENT : pan < 0 ? -0x20 * pan : 0);
	v->wobbleStep = wobbleSteps[r[WOBBLE] >> 3 & 7], v->vibrato = vibratos[r[WOBBLE] & 7], v->tremolo = tremolos[r[TREMOLO] & 7];

	int const add = correction == 15 ? 0 : 2 * (octave + (int) correction) + (int) (number >> 9);
	v->sustain = (uint16_t) ((sustain == 15 ? 31 : sustain) << 5);
	v->rates[ATTACK] = rateOf(r[RATES] >> 4, add), v->rates[DECAY] = rateOf(r[RATES] & 15, add);
	v->rates[SUSTAIN] = rateOf(r[SUSTAINS] & 15, add), v->rates[RELEASE] = rateOf(r[RELEASES] & 15, add);
	v->rates[REVERB] = 5;
	if (r[KEY] & 0x40) {  // damped: soon 12 dB down, and then gone at once
		v->sustain = DAMPED;
		v->rates[DECAY] = 48, v->rates[SUSTAIN] = v->rates[RELEASE] = 63;
	}
	if (r[LEVEL] & 1) {
		v->level = (uint32_t) (r[LEVEL] >> 1) << 10;
	}
}

static void change(struct Ymf278b* y, unsigned n) {
	struct Ymf278bVoice* const v = &y->voice[n];
	refresh(y, n);
	v->changed = 0;
	if (v->asks) {
		bool const on = v->asks & 1;
		if (on && !v->key && v->state != ATTACK) {
			v->state = ATTACK;
			v->wobble = y->regs[KEY + n] & 0x20 ? 0 : v->wobble;
			v->envelope = v->rates[ATTACK] == 63 ? 0 : v->envelope;
			v->place = v->next = 0;
		} else if (!on && v->key && v->state < RELEASE) {
			v->state = RELEASE;
		}
		v->key = on, v->asks = 0;
	}
}

static void envelope(struct Ymf278bVoice* v, uint32_t clock, bool reverb) {
	if (v->state == ATTACK && !v->envelope) {
		v->state = DECAY;
	}
	if (v->state == DECAY && v->envelope >= v->sustain) {
		v->state = SUSTAIN;
	}
	unsigned const by = ymf262Turn(v->rates[v->state], clock);
	if (v->state == ATTACK) {
		v->envelope = (uint16_t) (v->envelope + (~(int) v->envelope * (int) by >> 4));
		return;
	}
	v->envelope = (uint16_t) (v->envelope + by < SILENT ? v->envelope + by : SILENT);
	v->state = reverb && v->envelope >= REVERB_FROM ? REVERB : v->state;
}

// A triangle of 0 to 127 and back
static int triangle(uint32_t wobble) {
	int const at = (int) (wobble >> 10 & 0x7F);
	return wobble >> 17 & 1 ? 0x7F - at : at;
}

static int32_t sampleAt(const struct Ymf278bVoice* v, const struct Ymf278bMemory* memory, uint32_t place) {
	uint32_t const at = place >> 16;
	if (!v->kind) {
		return (int8_t) byteAt(memory, v->start + at) * 256;
	} else if (v->kind == 2) {
		return (int16_t) (byteAt(memory, v->start + 2 * at) << 8 | byteAt(memory, v->start + 2 * at + 1));
	}
	uint32_t const pair = v->start + at / 2 * 3;
	uint8_t const low = byteAt(memory, pair + 1);
	return at & 1 ? (int16_t) (byteAt(memory, pair + 2) << 8 | (low & 0xF0)) : (int16_t) (byteAt(memory, pair) << 8 | (low << 4 & 0xF0));
}

static uint32_t loops(const struct Ymf278bVoice* v, uint32_t place) {
	return place >= v->end ? place + v->loop - v->end : place;
}

static void voiceTo(struct Ymf278b* y, unsigned n, const struct Ymf278bMemory* memory, int32_t out[4]) {
	struct Ymf278bVoice* const v = &y->voice[n];
	v->wobble = y->regs[KEY + n] & 0x20 ? 0 : (v->wobble + v->wobbleStep) & 0x3FFFF;  // (held at its start by that bit)
	uint32_t const level = (uint32_t) (y->regs[LEVEL + n] >> 1) << 10;
	if (v->level < level) {  // from the loudest to the softest in 156 ms, and back in half of that
		v->level = v->level + 19 < level ? v->level + 19 : level;
	} else if (v->level > level) {
		v->level = v->level > level + 38 ? v->level - 38 : level;
	}
	if (v->state >= RELEASE && v->envelope == SILENT) {
		return;
	}
	// The envelopes go on at every other sample: 0 to 90 dB in 89,165 ms at rate 4, as the chip's manual has it. (ymfm has them twice as fast.)
	if (y->clock & 1) {
		envelope(v, y->clock >> 1, y->regs[OCTAVE + n] & 8);
	}
	uint32_t step = v->step;
	if (v->vibrato) {
		step += (uint32_t) ((triangle(v->wobble + ONE) - 0x40) * v->vibrato >> 7);
	}
	v->place = v->next, v->next = loops(v, v->place + step);
	if (v->envelope > QUIET || y->regs[MODE] & 1) {  // (none is heard while the memory is the CPU's)
		return;
	}
	unsigned const heard = v->envelope + (v->tremolo ? (unsigned) triangle(v->wobble) * v->tremolo >> 7 : 0) + (v->level >> 8);
	int32_t const sample = sampleAt(v, memory, v->place);
	unsigned const left = heard + v->left, right = heard + v->right, to = y->regs[KEY + n] >> 3 & 2;
	out[to] += ymf262Volume((left < SILENT ? left : SILENT) * 4) * sample >> 15;
	out[to + 1] += ymf262Volume((right < SILENT ? right : SILENT) * 4) * sample >> 15;
}

// --- The chip ---

static int32_t held(int32_t x) {
	return x > 32767 ? 32767 : x < -32768 ? -32768 : x;
}

void ymf278bSample(struct Ymf278b* y, const struct Ymf278bMemory* memory, int32_t out[2], bool all) {
	static const int16_t scales[8] = { 0x7FA, 0x5A4, 0x3FD, 0x2D2, 0x1FE, 0x169, 0xFF, 0 };  // 3 dB each
	// Its FM half has 192 samples to 171 of these
	y->part += 21;
	if (y->part >= 171) {
		y->part -= 171;
		ymf262Clock(&y->fm);
	}
	ymf262Clock(&y->fm);
	int32_t fm[4], waves[4] = { 0 };
	ymf262Output(&y->fm, fm);
	y->clock++;
	for (unsigned n = 0; n < YMF278B_VOICES; n++) {
		if (y->voice[n].changed) {
			change(y, n);
		}
		voiceTo(y, n, memory, waves);
	}
	y->loading -= y->loading != 0;
	int32_t left = held((fm[0] * scales[y->regs[MIX_FM] & 7] + waves[0] * scales[y->regs[MIX_WAVES] & 7]) >> 11);
	int32_t right = held((fm[1] * scales[y->regs[MIX_FM] >> 3 & 7] + waves[1] * scales[y->regs[MIX_WAVES] >> 3 & 7]) >> 11);
	if (all) {
		left += held(fm[2]) + held(waves[2]), right += held(fm[3]) + held(waves[3]);
	}
	out[0] = left, out[1] = right;
}

static uint32_t memoryAt(struct Ymf278b* y) {
	uint32_t const at = (y->regs[PLACE] & 0x3Fu) << 16 | (uint32_t) y->regs[PLACE + 1] << 8 | y->regs[PLACE + 2], next = at + 1;
	y->regs[PLACE] = next >> 16 & 0x3F, y->regs[PLACE + 1] = (uint8_t) (next >> 8), y->regs[PLACE + 2] = (uint8_t) next;
	return at;
}

// A voice gets another of the waves whose list is in the memory, with the registers that this has for it
static void wave(struct Ymf278b* y, const struct Ymf278bMemory* memory, unsigned n) {
	static const uint8_t registers[5] = { WOBBLE, RATES, SUSTAINS, RELEASES, TREMOLO };
	struct Ymf278bVoice* const v = &y->voice[n];
	uint32_t const number = y->regs[WAVE + n] | (y->regs[PITCH + n] & 1u) << 8, bank = y->regs[MODE] >> 2 & 7;
	uint32_t const from = number >= 384 && bank ? bank * 0x80000 + (number - 384) * HEADER : number * HEADER;
	uint8_t list[HEADER];
	for (unsigned i = 0; i < HEADER; i++) {
		list[i] = byteAt(memory, from + i);
	}
	v->kind = list[0] >> 6;
	v->start = (list[0] & 0x3Fu) << 16 | (uint32_t) list[1] << 8 | list[2];
	v->loop = (uint32_t) (list[3] << 8 | list[4]) << 16;
	v->end = (0u - (uint32_t) (list[5] << 8 | list[6])) << 16;
	for (unsigned i = 0; i < 5; i++) {
		y->regs[registers[i] + n] = list[7 + i];
	}
	v->envelope = SILENT;
	y->loading = LOADING;
}

static void waveWrite(struct Ymf278b* y, const struct Ymf278bMemory* memory, unsigned at, uint8_t data) {
	if (at == DATA && y->regs[MODE] & 1) {
		uint32_t const to = memoryAt(y) - memory->ramAt;
		if (memory->ram && to < memory->ramSize) {
			memory->ram[to] = data;
		}
		return;
	}
	y->regs[at] = data;
	if (at < WAVE || at >= MIX_FM) {
		return;
	}
	unsigned const n = (at - WAVE) % YMF278B_VOICES;
	y->voice[n].changed = 1;
	if (at < PITCH) {
		wave(y, memory, n);
	} else if (at >= KEY && at < WOBBLE) {
		y->voice[n].asks |= 2 | data >> 7;
	}
}

void ymf278bWrite(struct Ymf278b* y, const struct Ymf278bMemory* memory, unsigned port, uint8_t data, int64_t now) {
	bool const two = y->fm.regs[0x105] & 2;
	switch (port & 7) {
	case 0: case 2:
		y->address = data;
		ymf262Address(&y->fm, (port & 2) << 7 | data);
		break;
	case 1: case 3:
		if (!(y->address & 0x200)) {
			ymf262Write(&y->fm, data, now);
			y->showsKind |= !two && y->fm.regs[0x105] & 2;
		}
		y->busy = now + BUSY_FM;
		break;
	case 4:
		y->address = 0x200 | data;
		break;
	case 5:
		if (two && y->address & 0x200) {
			waveWrite(y, memory, y->address & 0xFF, data);
		}
		y->busy = two ? now + BUSY_WAVES : y->busy;
		break;
	default:
		break;
	}
}

uint8_t ymf278bRead(struct Ymf278b* y, const struct Ymf278bMemory* memory, unsigned port, int64_t now) {
	unsigned const mode = y->fm.regs[0x105] & 3, at = y->address & 0xFF;
	if (!(port & 7)) {
		if (y->showsKind) {
			y->showsKind = 0;
			return mode & 2 ? 2 : mode ? 0 : 6;
		}
		return (uint8_t) (ymf262Status(&y->fm) | (mode & 2 ? (now < y->busy) | (y->loading ? 2 : 0) : 0));
	} else if ((port & 7) != 5) {
		return 0xFF;
	} else if (!(y->address & 0x200)) {
		return 0;
	} else if (at == DATA && y->regs[MODE] & 1) {
		return byteAt(memory, memoryAt(y));
	}
	return y->regs[at] | (at == MODE ? 0x20 : 0);  // (the upper three bits tell what chip it is)
}

void ymf278bPower(struct Ymf278b* y) {
	memset(y, 0, sizeof(*y));
	ymf262Power(&y->fm, FM_CLOCKS);
	y->regs[MIX_FM] = 0x1B;
	y->showsKind = 1;
	for (unsigned n = 0; n < YMF278B_VOICES; n++) {
		struct Ymf278bVoice* const v = &y->voice[n];
		v->envelope = SILENT, v->state = RELEASE, v->level = 0x7F << 10;
		refresh(y, n);
	}
}

void ymf278bFrame(struct Ymf278b* y, int64_t cycles) {
	y->busy = y->busy > cycles ? y->busy - cycles : 0;
	ymf262Frame(&y->fm, cycles);
}

void ymf278bLoaded(struct Ymf278b* y) {
	y->fm.each = FM_CLOCKS;
	ymf262Loaded(&y->fm);
	y->busy = y->busy < 0 || y->busy > 1000000 ? 0 : y->busy;
	y->address &= 0x3FF, y->part %= 171, y->showsKind &= 1;
	for (unsigned n = 0; n < YMF278B_VOICES; n++) {
		struct Ymf278bVoice* const v = &y->voice[n];
		uint32_t const level = v->level;
		v->state = v->state > REVERB ? RELEASE : v->state, v->kind &= 3, v->envelope &= SILENT, v->wobble &= 0x3FFFF, v->key &= 1;
		if (!v->changed) {
			refresh(y, n);
			v->level = level;
		}
	}
}
