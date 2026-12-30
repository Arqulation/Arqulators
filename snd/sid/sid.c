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
enum { SID_BLOCK = 256 };  // cycles run at once
enum { GATED = 4, BUSY = 8 };  // how long a gate's change takes to have all its effects; and at most anything in the envelope
enum { NOISE_ALL = 0x7FFFFF, NOISE_OUT = 0x144A25 };  // the noise register, and its bits that go to the waveform's lines
// How long the test bit has to be held for the noise register's bits to leak to 1: 10 seconds on the 8580
static const uint32_t leaks[2] = { 0x8000, 0x950000 };

// Cycles between an envelope's steps: the data sheet's times for a whole attack, as the chip's counter has them
static const uint16_t rates[16] = { 9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907, 11720, 19532, 31251 };

// A falling envelope takes this many times as long once it has been at one of these levels, which makes the curve
static unsigned slowness(unsigned level, unsigned now) {
	switch (level) {
	case 0: case 255: return 1;
	case 93: return 2;
	case 54: return 4;
	case 26: return 8;
	case 14: return 16;
	case 6: return 30;
	default: return now;
	}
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
		s->voice[i].stage = s->voice[i].times = RELEASE;
		s->voice[i].slowness = 1;
		s->voice[i].gated = GATED;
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
			v->gated = 0;
			v->busy = BUSY;
		}
		if (data & TEST) {
			v->phase = 0;
			v->shift = 0;
			// (The register is still on the lines as the bit is set: a triangle or saw starting over pulls them all down)
			if (!(was & TEST) && data & NOISE && data & (TRIANGLE | SAW)) {
				v->noise &= ~(uint32_t) NOISE_OUT;
			}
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

// What's on its way through the envelope. The delays are those that agree with everything measured of a real chip's
// level after its gate changes, a cycle at a time.
static void envelopeMoves(struct SidVoice* v) {
	v->busy--;
	if (v->gated < GATED) {
		bool const on = v->control & GATE;
		switch (++v->gated) {
		case 1:
			// For one cycle an attack goes by the decay's times
			v->times = on ? DECAY : v->times;
			break;
		case 2: v->stage = v->times = on ? ATTACK : RELEASE; break;
		case 4:
			// Steps already on their way go the new way
			v->up = on;
			v->idle = on ? 0 : v->idle;
			break;
		default: break;
		}
	}
	if (v->fall && !--v->fall && v->control & GATE) {
		v->times = DECAY;
	}
	if (v->step) {
		v->step = 0;
		if (v->stage == ATTACK) {
			v->slow = 0;
			v->move = 4;
		} else if (++v->slow >= v->slowness) {
			v->slow = 0;
			if (v->stage != DECAY || v->level != (v->sustain >> 4) * 0x11) {
				v->move = v->slowness == 1 ? 4 : 5;
			}
		}
	}
	if (!v->move || --v->move || v->idle) {
		return;
	}
	v->level = (uint8_t) (v->level + (v->up ? 1 : -1));
	if (v->up && v->level == 0xFF) {
		v->up = 0;
		v->stage = DECAY;
		v->fall = 2;
		v->busy = BUSY;
	}
	v->slowness = (uint8_t) slowness(v->level, v->slowness);
	v->idle = !v->level;
}

static inline void envelope(struct SidVoice* v) {
	if (v->busy) {
		envelopeMoves(v);
	}
	unsigned const nibble = v->times == ATTACK ? v->attack >> 4 : v->times == DECAY ? v->attack & 15 : v->sustain & 15;
	// The counter is looked at only for being the step's: one already past it goes all the way round. It's a shift
	// register of 15 bits, which is never all 0s but when it starts over
	v->rate = v->rate == 0x7FFF ? 1 : v->rate + 1;
	if (v->rate == rates[nibble]) {
		v->rate = 0;
		v->step = 1;
		v->busy = BUSY;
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
	bool const high = v->high || v->control & TEST;
	v->high = top >= v->pulse;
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
	case 4: return v->wave = high ? 0xFFF : 0;
	case 8: return v->wave = (uint16_t) noiseWave(v->noise);
	default: break;
	}
	unsigned both = 0xFFF;
	if (chosen & 1) {
		// (With the saw as well, the triangle isn't turned over)
		both &= chosen & 2 ? v->phase >> 11 & 0xFFF : triangle(v, ringPhase);
	}
	both &= chosen & 2 ? top : 0xFFF;
	both &= chosen & 4 && !high ? 0 : 0xFFF;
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

// A cycle of the filter
static inline void filter(struct Sid* s, int32_t filtered) {
	s->low -= (int32_t) ((int64_t) s->cutoff * s->band >> 20);
	s->band -= (int32_t) ((int64_t) s->cutoff * s->high >> 20);
	s->high = (int32_t) ((int64_t) s->band * s->damping >> 10) - s->low - filtered * 256;
	// (The integrators can't go past the chip's supply)
	enum { MOST = 1 << 25 };
	s->low = s->low > MOST ? MOST : s->low < -MOST ? -MOST : s->low;
	s->band = s->band > MOST ? MOST : s->band < -MOST ? -MOST : s->band;
	s->high = s->high > MOST ? MOST : s->high < -MOST ? -MOST : s->high;
}

// What comes out of the chip with that much going past the filter
static inline int32_t volume(const struct Sid* s, int32_t direct) {
	unsigned const mode = s->reg[0x18];
	int32_t const out = direct - (((mode & 0x10 ? s->low : 0) + (mode & 0x20 ? s->band : 0) + (mode & 0x40 ? s->high : 0)) >> 8);
	return out * (int32_t) (mode & 15);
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
	filter(s, filtered);
	return volume(s, direct);
}

#ifndef SID_WHOLE  // (defined to check that they are the same)
// Voices that aren't tied to each other by sync or ring modulation can run one after the other, each for a while
static bool apart(const struct Sid* s) {
	bool tied = false;
	for (int i = 0; i < 3; i++) {
		unsigned const control = s->voice[i].control;
		tied |= control & SYNC || (control & RING && control & TRIANGLE);
	}
	return !tied;
}

// Runs an envelope for up to n cycles, for as long as its level stays: how many that were. *moved: the cycle after those is done too, and
// changed it.
static unsigned envelopeRun(struct SidVoice* v, unsigned n, bool* moved) {
	uint8_t const level = v->level;
	unsigned done = 0, since = 0;
	struct SidVoice was = *v;
	*moved = false;
	while (done < n) {
		unsigned const nibble = v->times == ATTACK ? v->attack >> 4 : v->times == DECAY ? v->attack & 15 : v->sustain & 15;
		if (!v->busy) {
			// Nothing happens until the cycle in which the counter gets to its step, or starts over
			unsigned const last = v->rate < rates[nibble] ? rates[nibble] - 1u : 0x7FFFu, left = n - done;
			unsigned const quiet = last - v->rate < left ? last - v->rate : left;
			v->rate = (uint16_t) (v->rate + quiet);
			done += quiet, since += quiet;
			if (done == n) {
				break;
			}
		}
		envelope(v);
		if (v->level != level) {
			*moved = true;
			break;
		}
		done++, since++;
		// (Fast ones are never quiet, but at 0 or at the level that's held each step is like the one before: then all of those can go)
		if (!v->rate) {
			if (since == rates[nibble] && v->busy == was.busy && v->step == was.step && v->move == was.move && v->slow == was.slow &&
				v->gated == was.gated && v->fall == was.fall && v->times == was.times && v->up == was.up && v->stage == was.stage &&
				v->idle == was.idle && v->slowness == was.slowness && !was.rate) {
				done += (n - done) / since * since;
			}
			was = *v, since = 0;
		}
	}
	return done;
}

// One voice's oscillator and waveform for n cycles at one level of its envelope, as cycle has them, added to out: gives the last level.
// (Its waveforms are given, so that there's a loop for each with nothing to choose)
static inline __attribute__((always_inline)) int32_t stretch(struct Sid* s, struct SidVoice* voice, int32_t gain, int32_t* out, unsigned n, unsigned chosen) {
	struct SidVoice v = *voice;
	enum SidModel const model = (enum SidModel) s->model;
	int32_t const zero = model == SID_6581 ? 0x380 : 0x800, rest = model == SID_6581 ? 0x800 * 255 : 0;
	int32_t level = 0;
	if (v.control >> 4 != chosen) {
		__builtin_unreachable();
	}
	for (unsigned i = 0; i < n; i++) {
		oscillate(&v, model);
		level = ((waveLevel[model][waveform(s, &v, 0)] - zero) * gain + rest) >> 7;
		out[i] += level;
	}
	*voice = v;
	return level;
}

// One voice for so many cycles, added to out
static void voiceRun(struct Sid* s, struct SidVoice* v, int32_t* out, unsigned n) {
	enum { SETTLED = 2, FADED = 0x40000 };
	unsigned begun = 0;  // (a cycle whose envelope has run)
	while (n) {
		int32_t const gain = envelopeLevel[s->model][v->level];
		bool moved;
		unsigned const same = begun + envelopeRun(v, n - begun, &moved);
		begun = moved;
		// (An oscillator that stands still gives the same again and again, once what's a cycle behind has come)
		unsigned const chosen = v->control >> 4;
		bool const still = !v->frequency && !(v->control & TEST) && !v->shift && (chosen ? !(chosen & (chosen - 1)) : v->still >= FADED);
		unsigned const moves = still && same > SETTLED ? SETTLED : same;
		int32_t level;
		switch (chosen) {
		case 0: level = stretch(s, v, gain, out, moves, 0); break;
		case 1: level = stretch(s, v, gain, out, moves, 1); break;
		case 2: level = stretch(s, v, gain, out, moves, 2); break;
		case 4: level = stretch(s, v, gain, out, moves, 4); break;
		case 8: level = stretch(s, v, gain, out, moves, 8); break;
		default: level = stretch(s, v, gain, out, moves, chosen); break;
		}
		for (unsigned i = moves; i < same; i++) {
			out[i] += level;
		}
		out += same, n -= same;
	}
}

// So many cycles at once, of voices that are apart: what comes out in each
static void cyclesRun(struct Sid* s, int32_t* out, unsigned n) {
	int32_t filtered[SID_BLOCK] = { 0 }, unheard[SID_BLOCK] = { 0 };
	unsigned const route = s->reg[0x17], mode = s->reg[0x18];
	memset(out, 0, n * sizeof(*out));
	for (int i = 0; i < 3; i++) {
		bool const muted = s->muted >> i & 1;
		voiceRun(s, &s->voice[i], muted ? unheard : route >> i & 1 ? filtered : i != 2 || !(mode & 0x80) ? out : unheard, n);
	}
	// (Nothing comes out of an empty filter)
	if (route & 7 & ~s->muted || s->low || s->band || s->high) {
		for (unsigned i = 0; i < n; i++) {
			filter(s, filtered[i]);
			out[i] = volume(s, out[i]);
		}
	} else {
		for (unsigned i = 0; i < n; i++) {
			out[i] *= (int32_t) (mode & 15);
		}
	}
}
#endif

// Half of the filter to the samples, which is the same from either end: flat to 17 kHz and 70 dB down from 29 kHz
static const int16_t taps[SID_TAPS / 2] = {
	1, 3, 6, 8, 7, 1, -9, -22, -33, -35, -23, 5, 42, 79, 100, 91, 44, -36, -131, -208, -236, -186, -55, 135, 333, 472, 486, 333, 17,
	-401, -810, -1065, -1030, -608, 223, 1391, 2735, 4040, 5074, 5646,
};

static int16_t sample(struct Sid* s) {
	int32_t line[SID_TAPS];
	memcpy(line, s->past + s->next, (SID_TAPS - s->next) * sizeof(*line));
	memcpy(line + SID_TAPS - s->next, s->past, s->next * sizeof(*line));
	int64_t sum = 0;
	for (unsigned i = 0; i < SID_TAPS / 2; i++) {
		sum += (int64_t) taps[i] * (line[i] + line[SID_TAPS - 1 - i]);
	}
	// The voices at their loudest, all three at full volume, are some 180,000 either way, four times over
	int32_t v = (int32_t) (sum >> 20);
	// The capacitor at the output: about 3 Hz
	int64_t const steady = s->steady;
	s->steady += ((int64_t) v * 65536 - steady) >> 11;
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
	while (cycles) {
		int32_t block[SID_BLOCK];
		unsigned const n = cycles < SID_BLOCK ? cycles : SID_BLOCK;
		cycles -= n;
#ifndef SID_WHOLE
		if (apart(s)) {
			cyclesRun(s, block, n);
		} else
#endif
		for (unsigned i = 0; i < n; i++) {
			block[i] = cycle(s);
		}
		for (unsigned i = 0; i < n; i++) {
			s->sum += block[i];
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
		v->times = v->times > RELEASE ? RELEASE : v->times;
		v->gated = v->gated > GATED ? GATED : v->gated;
		v->busy = v->busy > BUSY ? BUSY : v->busy;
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
