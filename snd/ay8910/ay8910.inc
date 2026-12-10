/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The AY-3-8910 family's steps (ay8910.h has its state). Included by each machine after it defines:
//   AY8910_NAME(x)        a prefix for the functions made here (e.g. intvPsg##x)
//   AY8910_8914           (optional) 1 for the AY-3-8914 (the Intellivision's): two envelope bits in each
//                         amplitude register, choosing the envelope at full, half or quarter strength,
//                         and its own register map (AY8910_NAME(Register)). 0, the default, for the
//                         AY-3-8910, 8912 and 8913: one envelope bit.
//   AY8910_PORT_IN(s, n)  (optional) the byte I/O port n (0 for A, 1 for B) reads while it's an input;
//                         0xFF, nothing pulling a line low, by default
// and gets AY8910_NAME(Power)(s), AY8910_NAME(Store)(s, r, v) and AY8910_NAME(Load)(s, r) for register r
// by the AY-3-8910's numbering, AY8910_NAME(Step)(s, level): one step of the chip, which takes one
// every 8 of its input clock's cycles, AY8910_NAME(Levels)(s, level): the levels as they stand, and
// AY8910_NAME(Skip)(s, steps, channels): as many steps at once as leave some channels' levels as they
// stand, for a machine that steps the chip in runs instead of one step at a time, and
// AY8910_NAME(Loaded)(s): after a save state is put back into s, to bring what it says into range.
//
// From GI's data sheet: a tone's square has a period of 16 clocks times its 12-bit period register, so
// it changes level every 8 times it; the noise register shifts every 16 clocks times its 5-bit period;
// the envelope's 16 steps take 16 clocks times its 16-bit period each. A period of 0 counts as 1.

#ifndef AY8910_8914
#define AY8910_8914 0
#endif
#ifndef AY8910_PORT_IN
#define AY8910_PORT_IN(s, n) ((uint8_t) 0xFF)
#endif

#include <stdbool.h>
#include <string.h>

// The bits each register keeps, which are the bits it reads back: the 8914 keeps a sixth bit in its
// amplitude registers, its second envelope bit
static const uint8_t AY8910_NAME(Kept)[16] = {
	0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF,
	AY8910_8914 ? 0x3F : 0x1F, AY8910_8914 ? 0x3F : 0x1F, AY8910_8914 ? 0x3F : 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF,
};

#if AY8910_8914
// The AY-3-8914's register at each of its 16 addresses, by the 8910's numbering: the three tones' fine
// periods, the envelope's fine period, the tones' coarse periods, the envelope's coarse period, the
// enables, the noise period, the envelope's shape, the three amplitudes and the two ports
static inline int AY8910_NAME(Register)(int address) {
	static const uint8_t map[16] = { 0, 2, 4, 11, 1, 3, 5, 12, 7, 6, 13, 8, 9, 10, 14, 15 };
	return map[address & 15];
}
#endif

static void AY8910_NAME(Power)(struct Ay8910* s) {
	memset(s, 0, sizeof(*s));
	s->noiseShift = 1;
	s->envelopeStep = 15;
}

static void AY8910_NAME(Store)(struct Ay8910* s, int r, uint8_t v) {
	r &= 15;
	s->regs[r] = v & AY8910_NAME(Kept)[r];
	// Writing the shape starts the envelope again from its first step: down from 15, or up from 0
	// with the attack bit. One that doesn't continue holds when its ramp ends, at 0 either way.
	if (r == 13) {
		s->envelopeStep = 15;
		s->envelopeAttack = v & 4 ? 15 : 0;
		s->envelopeHolding = 0;
		s->envelopeCount = 0;
		s->envelopeHalf = 0;
	}
}

static uint8_t AY8910_NAME(Load)(struct Ay8910* s, int r) {
	r &= 15;
	// A port set as an input reads what's on its lines
	if (r == 14 && !(s->regs[7] & 0x40)) {
		return AY8910_PORT_IN(s, 0);
	}
	if (r == 15 && !(s->regs[7] & 0x80)) {
		return AY8910_PORT_IN(s, 1);
	}
	return s->regs[r];
}

// After a save state is put back: each register to the bits it keeps, and the envelope's step and
// direction to 0 to 15, as a machine takes a level to be. (No-ops for any state the chip saved itself.)
static inline void AY8910_NAME(Loaded)(struct Ay8910* s) {
	for (int r = 0; r < 16; r++) {
		s->regs[r] &= AY8910_NAME(Kept)[r];
	}
	s->envelopeStep &= 15;
	s->envelopeAttack &= 15;
	s->noiseShift &= 0x1FFFF;
}

// The envelope's level now, 0 to 15
static inline unsigned AY8910_NAME(Envelope)(const struct Ay8910* s) {
	return (unsigned) (s->envelopeStep ^ s->envelopeAttack);
}

// Steps until a count toward period (0 counting as 1) next reaches it, from count: 1 or more. A count
// left past a period just lowered reaches it at the next step.
static inline unsigned AY8910_NAME(UntilWrap)(unsigned count, unsigned period) {
	unsigned const p = period ? period : 1;
	return count + 1 >= p ? 1 : p - count;
}

// The noise register's shift
static inline void AY8910_NAME(NoiseShift)(struct Ay8910* s) {
	// Its input is its two lowest bits xored; its output its lowest bit
	s->noiseShift = (s->noiseShift >> 1) | (((s->noiseShift ^ (s->noiseShift >> 3)) & 1) << 16);
}

// The envelope's step, while it isn't holding: one down its ramp, or what its shape does at the ramp's end
static inline void AY8910_NAME(EnvelopeTick)(struct Ay8910* s) {
	uint8_t const shape = s->regs[13];
	if (s->envelopeStep) {
		s->envelopeStep--;
	} else if (!(shape & 8)) {
		// Not continuing: hold at 0
		s->envelopeHolding = 1;
		s->envelopeAttack = 0;
	} else {
		// Alternating shapes turn at each ramp's end; holding ones stay at the end they reached
		if (shape & 2) {
			s->envelopeAttack ^= 15;
		}
		if (shape & 1) {
			s->envelopeHolding = 1;
		} else {
			s->envelopeStep = 15;
		}
	}
}

// The levels as the counters stand: level[n] is channel n's amplitude where its mixer's output is high,
// 0 where it's low. What Step gives, after it moves the counters.
static inline void AY8910_NAME(Levels)(const struct Ay8910* s, uint8_t level[3]) {
	// Each channel: (tone or tone disabled) and (noise or noise disabled)
	unsigned const enables = s->regs[7], noise = s->noiseShift & 1;
	for (int n = 0; n < 3; n++) {
		bool const high = ((s->toneOut >> n & 1) | (enables >> n & 1)) & (noise | (enables >> (n + 3) & 1));
		unsigned const amplitude = s->regs[8 + n];
#if AY8910_8914
		// Bits 5 and 4: 0 the fixed level; 1, 2 and 3 the envelope's at a quarter, a half or full
		unsigned const mode = amplitude >> 4 & 3;
		level[n] = high ? (uint8_t) (mode ? AY8910_NAME(Envelope)(s) >> (3 - mode) : (amplitude & 15)) : 0;
#else
		level[n] = high ? (uint8_t) (amplitude & 16 ? AY8910_NAME(Envelope)(s) : (amplitude & 15)) : 0;
#endif
	}
}

// One step (8 clocks), and the levels after it
static inline void AY8910_NAME(Step)(struct Ay8910* s, uint8_t level[3]) {
	for (int n = 0; n < 3; n++) {
		unsigned const period = (unsigned) (s->regs[n * 2] | (s->regs[n * 2 + 1] << 8));
		if (++s->toneCount[n] >= (period ? period : 1)) {
			s->toneCount[n] = 0;
			s->toneOut ^= (uint8_t) (1u << n);
		}
	}
	unsigned const noisePeriod = s->regs[6];
	if (++s->noiseCount >= (noisePeriod ? noisePeriod : 1)) {
		s->noiseCount = 0;
		// The register shifts at every second end of the noise's period
		if ((s->noiseHalf ^= 1) == 0) {
			AY8910_NAME(NoiseShift)(s);
		}
	}
	unsigned const envelopePeriod = (unsigned) (s->regs[11] | (s->regs[12] << 8));
	if (++s->envelopeCount >= (envelopePeriod ? envelopePeriod : 1)) {
		s->envelopeCount = 0;
		if ((s->envelopeHalf ^= 1) == 0 && !s->envelopeHolding) {
			AY8910_NAME(EnvelopeTick)(s);
		}
	}
	AY8910_NAME(Levels)(s, level);
}

// Up to steps steps at once, as many as leave the levels of the channels in channels (bit n channel n) as
// Levels gives them now: what that many Steps would do to the counters, the levels each would give being
// those. Returns how many it took, 0 when the next step may change one of those levels. Only what can
// change a channel's level stops it: its tone's flip if its tone is enabled, the noise's output changing
// if its noise is, and the envelope's step if it follows the envelope (none for a channel fixed at 0).
static unsigned AY8910_NAME(Skip)(struct Ay8910* s, unsigned steps, unsigned channels) {
	unsigned const enables = s->regs[7];
	unsigned tones = 0;
	bool noise = false, envelope = false;
	for (int n = 0; n < 3; n++) {
		unsigned const amplitude = s->regs[8 + n];
#if AY8910_8914
		bool const follows = (amplitude & 0x30) != 0;
#else
		bool const follows = (amplitude & 16) != 0;
#endif
		if (!(channels >> n & 1) || (!follows && !(amplitude & 15))) {
			continue;
		}
		tones |= (~enables >> n & 1u) << n;
		noise |= !(enables >> (n + 3) & 1);
		envelope |= follows;
	}
	// The steps it can take: up to the first step that can change a level, not counting it
	unsigned take = steps, tonePeriod[3], toneFirst[3];
	for (int n = 0; n < 3; n++) {
		unsigned const period = (unsigned) (s->regs[n * 2] | (s->regs[n * 2 + 1] << 8));
		tonePeriod[n] = period ? period : 1;
		toneFirst[n] = AY8910_NAME(UntilWrap)(s->toneCount[n], period);
		if ((tones >> n & 1) && toneFirst[n] - 1 < take) {
			take = toneFirst[n] - 1;
		}
	}
	// The noise's register shifts at its period's ends 2, 4, 6 and on from the next (1, 3, 5 when its half
	// is 1), and each shift brings the next bit down to its output: of its next 16 shifts, the first to
	// bring down a bit unlike the output now can change it. The 17th brings down one not yet made.
	unsigned const noisePeriod = s->regs[6] ? s->regs[6] : 1;
	unsigned const noiseFirst = AY8910_NAME(UntilWrap)(s->noiseCount, noisePeriod);
	if (noise) {
		unsigned shift = 1;
		while (shift < 17 && (s->noiseShift >> shift & 1) == (s->noiseShift & 1)) {
			shift++;
		}
		unsigned const at = noiseFirst + (2 * shift - s->noiseHalf - 1) * noisePeriod;
		if (at - 1 < take) {
			take = at - 1;
		}
	}
	// The envelope steps at its period's ends the same way, while not holding
	unsigned const envelopePeriod = (unsigned) (s->regs[11] | (s->regs[12] << 8));
	unsigned const envelopeP = envelopePeriod ? envelopePeriod : 1;
	unsigned const envelopeFirst = AY8910_NAME(UntilWrap)(s->envelopeCount, envelopePeriod);
	if (envelope && !s->envelopeHolding) {
		unsigned const at = envelopeFirst + (1u - s->envelopeHalf) * envelopeP;
		if (at - 1 < take) {
			take = at - 1;
		}
	}
	if (!take) {
		return 0;
	}
	// Take them: each count's ends of its period in them, and what they do
	for (int n = 0; n < 3; n++) {
		if (take < toneFirst[n]) {
			s->toneCount[n] = (uint16_t) (s->toneCount[n] + take);
		} else {
			unsigned const after = take - toneFirst[n];
			s->toneCount[n] = (uint16_t) (after % tonePeriod[n]);
			s->toneOut ^= (uint8_t) ((~(after / tonePeriod[n]) & 1u) << n);
		}
	}
	if (take < noiseFirst) {
		s->noiseCount = (uint8_t) (s->noiseCount + take);
	} else {
		unsigned const ends = 1 + (take - noiseFirst) / noisePeriod;
		s->noiseCount = (uint8_t) ((take - noiseFirst) % noisePeriod);
		for (unsigned i = (ends + s->noiseHalf) / 2; i; i--) {
			AY8910_NAME(NoiseShift)(s);
		}
		s->noiseHalf ^= (uint8_t) (ends & 1);
	}
	if (take < envelopeFirst) {
		s->envelopeCount = (uint16_t) (s->envelopeCount + take);
	} else {
		unsigned const ends = 1 + (take - envelopeFirst) / envelopeP;
		s->envelopeCount = (uint16_t) ((take - envelopeFirst) % envelopeP);
		for (unsigned i = (ends + s->envelopeHalf) / 2; i && !s->envelopeHolding; i--) {
			AY8910_NAME(EnvelopeTick)(s);
		}
		s->envelopeHalf ^= (uint8_t) (ends & 1);
	}
	return take;
}
