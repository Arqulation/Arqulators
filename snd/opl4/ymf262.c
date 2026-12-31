/* Copyright (c) 2021 Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After ymfm's ymfm_opl.cpp and ymfm_fm.ipp (BSD-3-Clause). */

#include "ymf262.h"

#include <math.h>
#include <string.h>

enum { TIMER_1 = 0x40, TIMER_2 = 0x20, QUIET = 0x380, SILENT = 0x3FF, TREMOLO_STEPS = 210 * 64, WAVE = 1024, MINUS = 0x8000, NOTHING = 0x7FFF };
enum { SPLIT = 0x08, DRUMS = 0xBD, FOURS = 0x104, NEW = 0x105 };  // registers

// --- Tables ---

static uint16_t sine[WAVE / 4];   // as attenuation, 256 steps for 6 dB
static uint16_t power[256];       // 2 to the power of -(n + 1)/256, times 8192

static void tables(void) {
	for (unsigned n = 0; n < 256 && !power[255]; n++) {
		sine[n] = (uint16_t) (-256 * log2(sin((2 * n + 1) * 3.14159265358979323846 / 1024)) + 0.5);
		power[n] = (uint16_t) (4 * (int) (1024 * pow(2, (255 - n) / 256.0) + 0.5));
	}
}

int32_t ymf262Volume(unsigned attenuation) {
	// The sawtooth and an envelope come to more than 31 halvings, which C can't shift by
	return attenuation < 0x2000 ? power[attenuation & 255] >> (attenuation >> 8) : 0;
}

unsigned ymf262Turn(unsigned rate, uint32_t clock) {
	// Which of 8 turns it moves in, by the rate's lower two bits, and from rate 48, where it does in all, in which of 4 twice as far
	static const uint8_t turns[4] = { 0xAA, 0xBA, 0xEE, 0xFE }, doubles[4] = { 0, 0x8, 0xA, 0xE };
	unsigned const high = rate >> 2, low = rate & 3;
	if (high < 12) {
		unsigned const divider = 11 - high;
		return high && !(clock & ((1u << divider) - 1)) ? (unsigned) turns[low] >> (clock >> divider & 7) & 1 : 0;
	}
	return high == 15 ? 8 : (1u << (high - 12)) << (doubles[low] >> (clock & 3) & 1);
}

// The attenuation at a place in a wave's period, with MINUS for its lower half
static unsigned waveAt(unsigned wave, unsigned place) {
	unsigned const half = place >> 9 & 1;
	switch (wave) {
	case 1:  // the upper half
		if (half) {
			return NOTHING;
		}
		break;
	case 3:  // the rising quarter of each half
		if (place & 0x100) {
			return NOTHING;
		}
		break;
	case 4: case 5:  // a whole period in the first half, and the same with both its halves upwards
		if (half) {
			return NOTHING;
		}
		place = place << 1;
		break;
	case 6:  // a square
		return half ? MINUS : 0;
	case 7:  // a sawtooth of a kind
		return half ? MINUS | (~place & 0x3FF) << 3 : (place & 0x3FF) << 3;
	default:
		break;
	}
	unsigned const at = place & 0xFF, minus = place & 0x200 && (wave == 0 || wave == 4 || wave == 1) ? MINUS : 0;
	return minus | sine[place & 0x100 ? 255 - at : at];
}

// --- The registers ---

static bool isNew(const struct Ymf262* y) {
	return y->regs[NEW] & 1;
}

// Where a voice's own registers are, and its slots'
static unsigned voiceAt(unsigned voice) {
	return voice / 9 * 0x100 + voice % 9;
}

static unsigned slotAt(unsigned voice, unsigned n) {
	return voice / 9 * 0x100 + voice % 9 / 3 * 8 + voice % 3 + 3 * n;
}

// The voice whose slots go with this one's: this one, or for the second of a pair that is one voice of four slots, the first
static unsigned leader(const struct Ymf262* y, unsigned voice) {
	unsigned const place = voice % 9;
	return place >= 3 && place < 6 && y->regs[FOURS] >> (voice / 9 * 3 + place - 3) & 1 ? voice - 3 : voice;
}

static uint32_t stepOf(const struct Ymf262* y, unsigned frequency, unsigned flags) {
	static const uint8_t multiples[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };  // (doubled)
	static const int8_t bends[8] = { 8, 4, 0, -4, -8, -4, 0, 4 };
	int const bend = flags & 0x40 ? bends[y->vibratoClock >> 10 & 7] >> (y->regs[DRUMS] & 0x40 ? 0 : 1) : 0;
	uint32_t const number = (uint32_t) ((int) ((frequency & 0x3FF) << 2) + (bend * (int) (frequency >> 7 & 7) >> 1)) & 0xFFF;
	return ((number << (frequency >> 10 & 7) >> 2) * multiples[flags & 15]) >> 1;
}

static unsigned frequencyOf(const struct Ymf262* y, unsigned voice) {
	unsigned const at = voiceAt(leader(y, voice));
	return (y->regs[0xB0 + at] & 0x1Fu) << 8 | y->regs[0xA0 + at];
}

static uint8_t rateOf(unsigned rate, unsigned key) {
	return (uint8_t) (!rate ? 0 : 4 * rate + key < 63 ? 4 * rate + key : 63);
}

// What a voice's two slots take from the registers
static void refresh(struct Ymf262* y, unsigned voice) {
	static const uint8_t keyLevels[16] = { 0, 24, 32, 37, 40, 43, 45, 47, 48, 50, 51, 52, 53, 54, 55, 56 }, keyScales[4] = { 0, 2, 1, 3 };
	unsigned const frequency = frequencyOf(y, voice), block = frequency >> 10;
	unsigned const key = block << 1 | (frequency >> (y->regs[SPLIT] & 0x40 ? 8 : 9) & 1);
	int const scaled = keyLevels[frequency >> 6 & 15] - 8 * (int) (7 - block);
	for (unsigned n = 0; n < 2; n++) {
		struct Ymf262Slot* const s = &y->slot[2 * voice + n];
		const uint8_t* const r = y->regs + slotAt(voice, n);
		unsigned const scale = keyScales[r[0x40] >> 6], raise = r[0x20] & 0x10 ? key : key >> 2, sustain = r[0x80] >> 4;
		s->step = stepOf(y, frequency, r[0x20]);
		s->level = (uint16_t) ((r[0x40] & 63u) * 8 + (scale && scaled > 0 ? (unsigned) scaled << scale : 0));
		s->sustain = (uint16_t) ((sustain == 15 ? 31 : sustain) << 5);
		s->rates[YMF262_ATTACK] = rateOf(r[0x60] >> 4, raise);
		s->rates[YMF262_DECAY] = rateOf(r[0x60] & 15, raise);
		s->rates[YMF262_RELEASE] = rateOf(r[0x80] & 15, raise);
		s->rates[YMF262_SUSTAIN] = r[0x20] & 0x20 ? 0 : s->rates[YMF262_RELEASE];
	}
}

static void refreshAll(struct Ymf262* y) {
	for (unsigned voice = 0; voice < YMF262_VOICES; voice++) {
		refresh(y, voice);
	}
}

static void key(struct Ymf262Slot* s, uint8_t bit, bool on) {
	uint8_t const was = s->key;
	s->key = (uint8_t) (on ? was | bit : was & ~bit);
	if (!was && s->key) {
		s->state = YMF262_ATTACK, s->phase = 0;
		s->envelope = s->rates[YMF262_ATTACK] >= 62 ? 0 : s->envelope;
	} else if (was && !s->key) {
		s->state = YMF262_RELEASE;
	}
}

static void keys(struct Ymf262* y, unsigned voice) {
	bool const on = y->regs[0xB0 + voiceAt(leader(y, voice))] & 0x20;
	key(&y->slot[2 * voice], 1, on), key(&y->slot[2 * voice + 1], 1, on);
}

static void drumKeys(struct Ymf262* y) {
	// The bass drum's two slots, the hi-hat's, the snare drum's, the tom-tom's and the top cymbal's
	static const uint8_t bits[6] = { 0x10, 0x10, 0x01, 0x08, 0x04, 0x02 };
	unsigned const on = y->regs[DRUMS] & 0x20 ? y->regs[DRUMS] : 0;
	for (unsigned n = 0; n < 6; n++) {
		key(&y->slot[12 + n], 2, on & bits[n]);
	}
}

void ymf262Address(struct Ymf262* y, unsigned address) {
	// (In place of an older chip it has only the first half, and the register that ends that.)
	y->address = (uint16_t) (isNew(y) || address == NEW ? address & 0x1FF : address & 0xFF);
}

static int64_t period(const struct Ymf262* y, unsigned timer) {
	return (int64_t) (256 - y->regs[2 + timer]) * (timer ? 16 : 4) * y->each;
}

static void timersWrite(struct Ymf262* y, uint8_t data, int64_t now) {
	if (data & 0x80) {
		y->status = 0;
		return;
	}
	y->regs[4] = data;
	y->status &= (uint8_t) ~data;
	for (unsigned n = 0; n < 2; n++) {
		if (!(data >> n & 1)) {
			y->due[n] = INT64_MAX;
		} else if (y->due[n] == INT64_MAX) {  // (the second counts every 16th sample, whenever it was started)
			y->due[n] = now + period(y, n) - (n ? (int64_t) (y->clock & 15) * y->each : 0);
		}
	}
}

void ymf262Timers(struct Ymf262* y, int64_t now) {
	for (unsigned n = 0; n < 2; n++) {
		for (; y->due[n] <= now; y->due[n] += period(y, n)) {
			y->status |= (n ? TIMER_2 : TIMER_1) & (uint8_t) ~y->regs[4];
		}
	}
}

uint8_t ymf262Status(const struct Ymf262* y) {
	return (uint8_t) (y->status | (ymf262Irq(y) ? 0x80 : 0));
}

void ymf262Write(struct Ymf262* y, uint8_t data, int64_t now) {
	unsigned const address = y->address, low = address & 0xFF, bank = address >> 8;
	if (address == 0x04) {
		timersWrite(y, data, now);
		return;
	}
	y->regs[address] = data;
	if (address == SPLIT) {
		refreshAll(y);
	} else if (address == FOURS) {
		refreshAll(y);
		for (unsigned voice = 0; voice < YMF262_VOICES; voice++) {
			keys(y, voice);
		}
	} else if (address == DRUMS) {
		refreshAll(y);
		drumKeys(y);
	} else if (low >= 0x20 && low < 0xA0 && (low & 0x1F) < 0x16 && (low & 7) < 6) {
		refresh(y, 9 * bank + (low >> 3 & 3) * 3 + (low & 7) % 3);
	} else if (low >= 0xA0 && low < 0xC0 && (low & 15) < 9) {
		unsigned const voice = 9 * bank + (low & 15);
		for (unsigned v = voice; v < YMF262_VOICES && v <= voice + 3; v += 3) {
			if (leader(y, v) == voice) {
				refresh(y, v);
				if (low >= 0xB0) {
					keys(y, v);
				}
			}
		}
	}
}

// --- A sample ---

static void envelope(struct Ymf262Slot* s, uint32_t clock) {
	if (s->state == YMF262_ATTACK && !s->envelope) {
		s->state = YMF262_DECAY;
	}
	if (s->state == YMF262_DECAY && s->envelope >= s->sustain) {
		s->state = YMF262_SUSTAIN;
	}
	unsigned const rate = s->rates[s->state], by = ymf262Turn(rate, clock);
	if (s->state != YMF262_ATTACK) {
		s->envelope = (uint16_t) (s->envelope + by < SILENT ? s->envelope + by : SILENT);
	} else if (rate < 62) {
		s->envelope = (uint16_t) (s->envelope + (~(int) s->envelope * (int) by >> 4));
	}
}

void ymf262Clock(struct Ymf262* y) {
	y->clock++;
	y->noise = (y->noise << 1 | ((y->noise >> 22 ^ y->noise >> 8 ^ y->noise >> 7 ^ y->noise) & 1)) & 0x7FFFFF;
	unsigned const tremolo = y->tremoloClock;
	y->tremolo = (uint8_t) ((tremolo < TREMOLO_STEPS / 2 ? tremolo : TREMOLO_STEPS + 63 - tremolo) >> (y->regs[DRUMS] & 0x80 ? 7 : 9));
	y->tremoloClock = (uint16_t) (tremolo + 1 < TREMOLO_STEPS ? tremolo + 1 : 0);
	for (unsigned voice = 0; voice < YMF262_VOICES && !(y->vibratoClock & 0x3FF); voice++) {  // (it goes by steps of 1024 samples)
		unsigned const frequency = frequencyOf(y, voice);
		y->slot[2 * voice].step = stepOf(y, frequency, y->regs[0x20 + slotAt(voice, 0)]);
		y->slot[2 * voice + 1].step = stepOf(y, frequency, y->regs[0x20 + slotAt(voice, 1)]);
	}
	for (unsigned n = 0; n < YMF262_SLOTS; n++) {
		struct Ymf262Slot* const s = &y->slot[n];
		if (s->state != YMF262_RELEASE || s->envelope != SILENT) {
			envelope(s, y->clock);
		}
		s->phase = (s->phase + s->step) & 0xFFFFF;
	}
	y->vibratoClock = (y->vibratoClock + 1) & 0x1FFF;
}

static bool sounds(const struct Ymf262Slot* s) {
	return s->envelope <= QUIET;
}

// A slot's sample at a place in its period, 14 bits
static int32_t sample(const struct Ymf262* y, unsigned voice, unsigned n, unsigned place) {
	const struct Ymf262Slot* const s = &y->slot[2 * voice + n];
	if (!sounds(s)) {
		return 0;
	}
	const uint8_t* const r = y->regs + slotAt(voice, n);
	unsigned const level = s->envelope + s->level + (r[0x20] & 0x80 ? y->tremolo : 0u);
	unsigned const wave = waveAt(r[0xE0] & (isNew(y) ? 7 : 3), place & (WAVE - 1));
	if (wave == NOTHING) {
		return 0;
	}
	int32_t const volume = ymf262Volume((wave & 0x7FFF) + (level < SILENT ? level : SILENT) * 4);
	return wave & MINUS ? -volume : volume;
}

static int32_t plain(const struct Ymf262* y, unsigned voice, unsigned n, int32_t bend) {
	return sample(y, voice, n, (y->slot[2 * voice + n].phase >> 10) + (unsigned) (bend >> 1));
}

// The first slot of a voice, which can bend itself
static int32_t first(struct Ymf262* y, unsigned voice) {
	struct Ymf262Slot* const s = &y->slot[2 * voice];
	unsigned const feedback = y->regs[0xC0 + voiceAt(voice)] >> 1 & 7;
	int32_t const bend = feedback ? (s->output + s->prior) >> (10 - feedback) : 0;
	s->prior = s->output;
	s->output = (int16_t) sample(y, voice, 0, (s->phase >> 10) + (unsigned) bend);
	return s->output;
}

static int32_t voiceOf(struct Ymf262* y, unsigned voice, bool four) {
	bool const apart = y->regs[0xC0 + voiceAt(voice)] & 1;
	int32_t const one = first(y, voice);
	int32_t const two = plain(y, voice, 1, apart ? 0 : one);
	if (!four) {
		return apart ? one + two : two;
	}
	// The other two slots follow the first two, or are beside them
	unsigned const other = voice + 3;
	bool const otherApart = y->regs[0xC0 + voiceAt(other)] & 1;
	if (!otherApart) {
		int32_t const last = plain(y, other, 1, plain(y, other, 0, two));
		return apart ? one + last : last;
	} else if (apart) {
		return one + plain(y, other, 0, two) + plain(y, other, 1, 0);
	}
	return two + plain(y, other, 1, plain(y, other, 0, 0));
}

// The bass drum is voice 6, where its first slot is heard only through the other; the rest are a slot each. All are twice as loud.
static void drums(struct Ymf262* y, int32_t out[3]) {
	unsigned const h = y->slot[14].phase >> 10, c = y->slot[17].phase >> 10, noise = y->noise >> 22 & 1;
	unsigned const mix = ((h >> 2 ^ h >> 7) | (h >> 3 ^ c >> 5) | (c >> 3 ^ c >> 5)) & 1;
	int32_t const bend = first(y, 6);
	out[0] = 2 * plain(y, 6, 1, y->regs[0xC6] & 1 ? 0 : bend);
	out[1] = 2 * (sample(y, 7, 0, mix << 9 | 0xD0u >> (2 * (noise ^ mix))) + sample(y, 7, 1, (h & 0x100 ? 0x200 : 0x100) ^ noise << 8));
	out[2] = 2 * (plain(y, 8, 0, 0) + sample(y, 8, 1, 0x100 | mix << 9));
}

void ymf262Output(struct Ymf262* y, int32_t out[4]) {
	int32_t drum[3];
	bool const withDrums = y->regs[DRUMS] & 0x20;
	out[0] = out[1] = out[2] = out[3] = 0;
	if (withDrums) {
		drums(y, drum);
	}
	for (unsigned voice = 0, place = 0; voice < YMF262_VOICES; voice++, place = place < 8 ? place + 1 : 0) {
		const struct Ymf262Slot* const s = &y->slot[2 * voice];
		// (Most are silent most of the time. The first three may be heard through others, and drums always are)
		if (s[0].envelope > QUIET && s[1].envelope > QUIET && !(s->output | s->prior) && place >= 3 && !(withDrums && voice >= 6 && voice < 9)) {
			continue;
		}
		bool const four = voice % 9 < 3 && leader(y, voice + 3) == voice, isDrum = withDrums && voice >= 6 && voice < 9;
		if (leader(y, voice) != voice || (!isDrum && !sounds(&s[0]) && !sounds(&s[1]) && !(four && (sounds(&s[6]) || sounds(&s[7]))) && !s->output && !s->prior)) {
			continue;
		}
		int32_t const heard = isDrum ? drum[voice - 6] : voiceOf(y, voice, four);
		unsigned const where = isNew(y) ? y->regs[0xC0 + voiceAt(voice)] >> 4 : 3;
		for (unsigned n = 0; n < 4; n++) {
			out[n] += where >> n & 1 ? heard : 0;
		}
	}
}

// --- Its state ---

void ymf262Power(struct Ymf262* y, uint32_t each) {
	tables();
	memset(y, 0, sizeof(*y));
	y->each = each, y->noise = 1;
	y->due[0] = y->due[1] = INT64_MAX;
	for (unsigned n = 0; n < YMF262_SLOTS; n++) {
		y->slot[n].envelope = SILENT, y->slot[n].state = YMF262_RELEASE;
	}
	refreshAll(y);
}

void ymf262Frame(struct Ymf262* y, int64_t cycles) {
	for (unsigned n = 0; n < 2; n++) {
		y->due[n] -= y->due[n] == INT64_MAX ? 0 : cycles;
	}
}

void ymf262Loaded(struct Ymf262* y) {
	tables();
	int64_t const most = (int64_t) 4096 * y->each;
	for (unsigned n = 0; n < 2; n++) {
		y->due[n] = y->due[n] == INT64_MAX || (y->due[n] >= -most && y->due[n] <= most) ? y->due[n] : INT64_MAX;
	}
	y->noise &= 0x7FFFFF, y->address &= 0x1FF, y->vibratoClock &= 0x1FFF, y->tremoloClock %= TREMOLO_STEPS;
	for (unsigned n = 0; n < YMF262_SLOTS; n++) {
		y->slot[n].state &= 3, y->slot[n].envelope &= SILENT;
	}
	refreshAll(y);
}
