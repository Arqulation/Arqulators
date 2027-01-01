/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The OPL's steps (opl.h has its state). Included by each machine after it defines:
//   OPL_NAME(x)          a prefix for the functions made here (e.g. msxOpl##x)
//   OPL_MEMORY(y)        (the Y8950 only; without it the chip is a YM3526) its ADPCM's memory
//   OPL_MEMORY_SIZE      its size in bytes, a power of two up to 256 KB
//   OPL_IO(y)            (optional) what its four I/O pins read
//   OPL_WAVES            (optional) the chip is a YM3812: registers E0 to F5 choose each slot's wave once bit 5 of 01 is set
// and gets OPL_NAME(Power)(y), OPL_NAME(Address)(y, address), OPL_NAME(Write)(y, data) and OPL_NAME(Read)(y) (the
// register last addressed), OPL_NAME(Status)(y), OPL_NAME(Irq)(y), OPL_NAME(Clock)(y): one sample, which the chip
// makes every 72 of its input clock's cycles, 16 bits as its DAC has them; OPL_NAME(Quiet)(y): how many samples can
// be made before it may interrupt, at least 1; and OPL_NAME(Loaded)(y): after a save state is put back into y, to
// bring what it says into range. The settings are undefined at its end.
//
// Where the behaviour comes from: Yamaha's Y8950 Application Manual, which says that its FM part is the YM3526.
// Where it differs from what others found on chips of the family, or says nothing:
//   - Key scale level: the manual's Table 3-4 gives bit 6 alone 1.5 dB an octave and bit 7 alone 3 dB. MAME's and
//     Nuked OPL3's notes have it the other way round, from a YM3812 and a YMF262: so it is here (oplKeyScales).
//   - The keyboard split: the manual has the F-number's second bit take part with NOTE SEL off, and its top bit with
//     it on. The same two found the opposite, and so it is here.
//   - The envelope's steps and their turns, the vibrato's and the tremolo's shapes, and how the drums are made from
//     the hi-hat's and the cymbal's phases aren't in the manual: they are as those two and ymfm have them, and give
//     the manual's Table 3-6 (tests/opltest.c).
//   - The ADPCM's weight against the FM is ymfm's: at its loudest it is as loud as one voice.
//   - Status bits 1 and 2 read as 1, as openMSX has them.
//   - The CPU's access to the memory takes a while: in the manual's 3-7 the flags are reset after each byte, and
//     what's then waited for is that byte's flag. It doesn't say how long; here it's the second sample after.
//   - Nothing is connected to the ADC: what's recorded is silence.
//   - The YM3812's three other waves are the sine's upper half alone, both its halves upwards, and the rising quarter of
//     each, as its data sheet draws them. What they leave out is silent, as Nuked OPL3 has it.

#include <math.h>
#include <stdbool.h>
#include <string.h>

#ifndef OPL_IO
#define OPL_IO(y) 0x0f
#endif

#ifndef ARQULATORS_OPL_TABLES
#define ARQULATORS_OPL_TABLES
enum OplState { OPL_ATTACK, OPL_DECAY, OPL_SUSTAIN, OPL_RELEASE };
enum { OPL_TIMER_1 = 0x40, OPL_TIMER_2 = 0x20, OPL_END = 0x10, OPL_READY = 0x08, OPL_FLAGS = 0x78 };

// The manual's MULTIPLE, doubled
static const uint8_t oplMultiples[16] = {1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30};

// The manual's Table 3-5 at 6 dB an octave, by the F-number's top four bits: what block 0 lacks to have any, in the
// envelope's steps. (A block adds 32.)
static const uint8_t oplKeyLevels[16] = {224, 128, 96, 76, 64, 52, 44, 36, 32, 24, 20, 16, 12, 8, 4, 0};
static const uint8_t oplKeyScales[4] = {0, 1, 2, 0};

// Which of 8 turns an envelope moves in, by the rate's lower two bits: bit n for turn n. From rate 13 it moves in
// all, twice as far in some of 4.
static const uint8_t oplTurns[4] = {0xaa, 0xba, 0xee, 0xfe}, oplDoubles[4] = {0, 0x8, 0xa, 0xe};

// A period of the sine as attenuation, 256 steps for 6 dB, with bit 15 for the sign; and 2 to the power of -n/256,
// times 4096
static uint16_t oplSine[1024], oplPower[256];

static inline void oplTables(void) {
	if (oplPower[0]) {
		return;
	}
	for (unsigned n = 0; n < 256; n++) {
		double const sine = sin((2 * n + 1) * 3.14159265358979323846 / 1024);
		uint16_t const level = (uint16_t) (-256 * log(sine) / log(2) + 0.5);
		oplSine[n] = oplSine[511 - n] = level;
		oplSine[512 + n] = oplSine[1023 - n] = level | 0x8000;
	}
	for (unsigned n = 256; n--;) {
		oplPower[n] = (uint16_t) (2 * (int) (1024 * pow(2, (255 - n) / 256.0) + 0.5));
	}
}
#endif

#define OPL_Y struct Opl* y
#define OPL_S struct OplSlot* s

static inline bool OPL_NAME(Irq)(const struct Opl* y) {
	return y->status & OPL_FLAGS;
}

static inline void OPL_NAME(Raise)(OPL_Y, uint8_t flag) {
	y->status |= flag & (uint8_t) ~y->regs[0x04];
}

// Where a voice's slot has its registers
static inline unsigned OPL_NAME(Place)(unsigned voice, unsigned n) {
	return voice / 3 * 8 + voice % 3 + 3 * n;
}

static inline void OPL_NAME(Enter)(OPL_S, unsigned state) {
	s->state = (uint8_t) state;
	unsigned const rate = s->rates[state], sum = 4 * rate + s->scaling;
	s->high = (uint8_t) (!rate ? 0 : sum < 60 ? sum >> 2 : 15);
	s->low = sum & 3;
}

static void OPL_NAME(Step)(const struct Opl* y, OPL_S, unsigned voice, unsigned flags) {
	unsigned const high = y->regs[0xb0 + voice], fnumber = (high & 3u) << 8 | y->regs[0xa0 + voice];
	int vibrato = 0;
	if (s->vibrato && (y->vibratoClock >> 10 & 3)) {
		// Up and down by the F-number's top three bits: 14 cents at most, or 7
		unsigned const turn = y->vibratoClock >> 10;
		vibrato = (int) (fnumber >> 7 >> (turn & 1) >> (y->regs[0xbd] & 0x40 ? 0 : 1));
		vibrato = turn & 4 ? -vibrato : vibrato;
	}
	s->step = (((uint32_t) ((int) fnumber + vibrato) << (high >> 2 & 7) >> 1) * oplMultiples[flags & 15] >> 1) & 0x7ffff;
}

// What a voice's two slots take from the registers
static void OPL_NAME(Refresh)(OPL_Y, unsigned voice) {
	unsigned const high = y->regs[0xb0 + voice], block = high >> 2 & 7, fnumber = (high & 3u) << 8 | y->regs[0xa0 + voice];
	unsigned const split = block << 1 | (fnumber >> (y->regs[0x08] & 0x40 ? 8 : 9) & 1);
	int const key = 32 * (int) block - oplKeyLevels[fnumber >> 6];
	for (unsigned n = 0; n < 2; n++) {
		OPL_S = &y->slots[2 * voice + n];
		const uint8_t* const r = y->regs + OPL_NAME(Place)(voice, n);
		uint8_t const flags = r[0x20], release = r[0x80] & 15;
		s->tremolo = flags >> 7;
		s->vibrato = flags >> 6 & 1;
#ifdef OPL_WAVES
		s->wave = y->regs[0x01] & 0x20 ? r[0xe0] & 3 : 0;
#endif
		s->feedback = n ? 0 : y->regs[0xc0 + voice] >> 1 & 7;
		s->sustain = r[0x80] >> 4 == 15 ? 31 : r[0x80] >> 4;
		s->scaling = (uint8_t) (flags & 0x10 ? split : split >> 2);
		s->rates[OPL_ATTACK] = r[0x60] >> 4;
		s->rates[OPL_DECAY] = r[0x60] & 15;
		s->rates[OPL_SUSTAIN] = flags & 0x20 ? 0 : release;
		s->rates[OPL_RELEASE] = release;
		unsigned const scale = r[0x40] >> 6;
		s->level = (uint16_t) ((r[0x40] & 63u) * 4 + (scale && key > 0 ? (unsigned) key >> oplKeyScales[scale] : 0));
		OPL_NAME(Enter)(s, s->state);
		OPL_NAME(Step)(y, s, voice, flags);
	}
}

// Each slot's key: its voice's, its drum's, or timer 1's
static void OPL_NAME(Keys)(OPL_Y) {
	uint32_t keys = y->csm ? 0x3ffff : 0;
	for (unsigned voice = 0; voice < 9; voice++) {
		keys |= (y->regs[0xb0 + voice] >> 5 & 1u) * 3u << 2 * voice;
	}
	unsigned const drums = y->regs[0xbd];
	if (drums & 0x20) {
		keys |= (drums >> 4 & 1u) * 3u << 12;  // bass drum
		keys |= (drums & 1u) << 14;            // hi-hat
		keys |= (drums >> 3 & 1u) << 15;       // snare drum
		keys |= (drums >> 2 & 1u) << 16;       // tom-tom
		keys |= (drums >> 1 & 1u) << 17;       // top cymbal
	}
	for (unsigned n = 0; n < 18; n++) {
		OPL_S = &y->slots[n];
		uint8_t const key = keys >> n & 1;
		if (s->key == key) {
			continue;
		}
		s->key = key;
		OPL_NAME(Enter)(s, key ? OPL_ATTACK : OPL_RELEASE);
		s->phase = key ? 0 : s->phase;
	}
}

// --- The Y8950's ADPCM

#ifdef OPL_MEMORY
enum { OPL_NAME(Mask) = OPL_MEMORY_SIZE - 1, OPL_NAME(Quietest) = 127 };

// Its memory's addresses are in 4 bytes; a ROM's in 32
static inline uint32_t OPL_NAME(Start)(const struct Opl* y) {
	return (uint32_t) (y->regs[0x0a] << 8 | y->regs[0x09]) << (y->regs[0x08] & 1 ? 5 : 2) & OPL_NAME(Mask);
}

static inline uint32_t OPL_NAME(Stop)(const struct Opl* y) {
	unsigned const shift = y->regs[0x08] & 1 ? 5 : 2;
	return (((uint32_t) (y->regs[0x0c] << 8 | y->regs[0x0b]) + 1) << shift) - 1;
}

static inline unsigned OPL_NAME(Prescale)(const struct Opl* y) {
	unsigned const n = (y->regs[0x0e] & 7u) << 8 | y->regs[0x0d];
	return n > 72 ? n : 72;
}

static inline void OPL_NAME(Rewind)(OPL_Y) {
	y->adpcm.at = OPL_NAME(Start)(y);
	y->adpcm.low = 0;
	y->adpcm.unread = 2;
}

// On to the next byte. True if that was the last: it's at the first again.
static inline bool OPL_NAME(Next)(OPL_Y) {
	if (y->adpcm.at == (OPL_NAME(Stop)(y) & OPL_NAME(Mask))) {
		y->adpcm.at = OPL_NAME(Start)(y);
		return true;
	}
	y->adpcm.at = (y->adpcm.at + 1) & OPL_NAME(Mask);
	return false;
}

static inline void OPL_NAME(Silence)(OPL_Y) {
	y->adpcm.value = y->adpcm.prior = 0;
	y->adpcm.step = OPL_NAME(Quietest);
}

static inline void OPL_NAME(Decode)(OPL_Y, unsigned code) {
	static const uint8_t widths[8] = {57, 57, 57, 57, 77, 102, 128, 153};  // in 1/64
	int32_t const change = (int32_t) (2 * (code & 7) + 1) * y->adpcm.step / 8;
	int32_t const value = y->adpcm.value + (code & 8 ? -change : change);
	uint32_t const step = (uint32_t) y->adpcm.step * widths[code & 7] / 64;
	y->adpcm.prior = y->adpcm.value;
	y->adpcm.value = value < -32768 ? -32768 : value > 32767 ? 32767 : value;
	y->adpcm.step = (uint16_t) (step < 127 ? 127 : step > 24576 ? 24576 : step);
}

static void OPL_NAME(Play)(OPL_Y) {
	bool const stored = y->regs[0x07] & 0x20;
	if (!y->adpcm.low) {
		if (stored) {
			y->adpcm.byte = OPL_MEMORY(y)[y->adpcm.at];
		} else if (y->adpcm.full) {
			y->adpcm.byte = y->adpcm.latch;
			y->adpcm.full = 0;
			OPL_NAME(Raise)(y, OPL_READY);
		} else {
			return;  // it waits for the CPU
		}
	}
	OPL_NAME(Decode)(y, y->adpcm.low ? y->adpcm.byte & 15 : y->adpcm.byte >> 4);
	y->adpcm.low ^= 1;
	if (!y->adpcm.low && stored && OPL_NAME(Next)(y)) {
		if (y->regs[0x07] & 0x10) {
			OPL_NAME(Silence)(y);
		} else {
			y->adpcm.busy = 0;
			OPL_NAME(Raise)(y, OPL_END);
		}
	}
}

// Half a byte of silence recorded
static void OPL_NAME(Record)(OPL_Y) {
	y->adpcm.low ^= 1;
	if (y->adpcm.low) {
		return;
	}
	if (!(y->regs[0x07] & 0x20)) {
		y->adpcm.latch = 0x08;
		OPL_NAME(Raise)(y, OPL_READY);
		return;
	}
	OPL_MEMORY(y)[y->adpcm.at] = 0x08;
	if (OPL_NAME(Next)(y)) {
		y->adpcm.busy = 0;
		OPL_NAME(Raise)(y, OPL_END);
	}
}

static int OPL_NAME(Adpcm)(OPL_Y) {
	bool const recording = y->regs[0x07] & 0x40;
	if (y->adpcm.wait && !--y->adpcm.wait) {
		OPL_NAME(Raise)(y, y->adpcm.due);
		y->adpcm.due = 0;
	}
	if ((y->adpcm.busy && recording) || (y->regs[0x08] & 0x08)) {
		y->adpcm.position += 72;
		if (y->adpcm.position >= OPL_NAME(Prescale)(y)) {
			y->adpcm.position -= OPL_NAME(Prescale)(y);
			if (y->regs[0x08] & 0x08) {
				OPL_NAME(Raise)(y, OPL_END);
			} else {
				OPL_NAME(Record)(y);
			}
		}
		return 0;
	}
	if (!y->adpcm.busy) {
		return 0;
	}
	y->adpcm.position += (uint32_t) (y->regs[0x11] << 8 | y->regs[0x10]);
	if (y->adpcm.position >> 16) {
		y->adpcm.position &= 0xffff;
		OPL_NAME(Play)(y);
	}
	int64_t const between = (int64_t) (y->adpcm.value - y->adpcm.prior) * y->adpcm.position >> 16;
	return y->adpcm.busy ? (y->adpcm.prior + (int) between) * y->regs[0x12] >> 11 : 0;
}

static void OPL_NAME(Control)(OPL_Y, uint8_t was) {
	unsigned const now = y->regs[0x07];
	if ((now ^ was) & 0xe0 || (now & 0x01)) {
		y->adpcm.due = y->adpcm.wait = 0;
	}
	if (now & 0x01) {
		y->adpcm.busy = y->adpcm.full = 0;
		y->regs[0x07] &= 0x7f;
		OPL_NAME(Silence)(y);
		OPL_NAME(Rewind)(y);
		return;
	}
	if ((now & 0x80) && !(was & 0x80)) {
		y->adpcm.busy = 1;
		y->adpcm.position = 0;
		y->adpcm.full = 0;
		OPL_NAME(Silence)(y);
		OPL_NAME(Rewind)(y);
	} else if (!(now & 0x80)) {
		y->adpcm.busy = 0;
		OPL_NAME(Rewind)(y);
	}
	if ((now ^ was) & 0xe0 && (now & 0xa0) != 0xa0 && (now & 0xe0)) {
		OPL_NAME(Raise)(y, OPL_READY);  // the CPU can begin
	}
}

static void OPL_NAME(DataWrite)(OPL_Y, uint8_t data) {
	unsigned const mode = y->regs[0x07] & 0xe0;
	if (mode == 0x60) {
		OPL_MEMORY(y)[y->adpcm.at] = data;
		y->adpcm.due |= OPL_READY | (OPL_NAME(Next)(y) ? OPL_END : 0);
		y->adpcm.wait = 2;
	} else if (mode == 0x80) {
		y->adpcm.latch = data;
		y->adpcm.full = 1;
	}
}

static uint8_t OPL_NAME(DataRead)(OPL_Y) {
	uint8_t const data = y->adpcm.latch;
	if ((y->regs[0x07] & 0xe0) == 0x20) {
		// Two reads before the first byte's; the end comes with the last one's
		if (y->adpcm.unread) {
			y->adpcm.unread--;
		} else if (y->adpcm.at == OPL_NAME(Start)(y)) {
			y->adpcm.due |= OPL_END;
		}
		if (!y->adpcm.unread) {
			y->adpcm.latch = OPL_MEMORY(y)[y->adpcm.at];
			OPL_NAME(Next)(y);
		}
		y->adpcm.due |= OPL_READY;
		y->adpcm.wait = 2;
	}
	return data;
}
#endif

// --- The registers

static inline void OPL_NAME(Address)(OPL_Y, uint8_t address) {
	y->address = address;
}

static inline uint8_t OPL_NAME(Status)(const struct Opl* y) {
#ifdef OPL_MEMORY
	uint8_t const busy = y->adpcm.busy;
#else
	uint8_t const busy = 0;
#endif
	return (uint8_t) ((OPL_NAME(Irq)(y) ? 0x80 : 0) | y->status | 0x06 | busy);
}

static uint8_t OPL_NAME(Read)(OPL_Y) {
#ifdef OPL_MEMORY
	switch (y->address) {
	case 0x0f: return OPL_NAME(DataRead)(y);
	case 0x19: return (uint8_t) ((y->regs[0x19] & y->regs[0x18]) | (OPL_IO(y) & ~y->regs[0x18])) & 0x0f;
	case 0x1a: return 0;
	default: break;  // (0x05 is the keyboard: none)
	}
#endif
	(void) y;
	return 0xff;
}

static void OPL_NAME(Write)(OPL_Y, uint8_t data) {
	unsigned const address = y->address;
	uint8_t const was = y->regs[address];
	if (address == 0x04) {
		if (data & 0x80) {
			y->status = 0;
			return;
		}
		y->regs[0x04] = data;
		y->status &= (uint8_t) ~data;
		for (unsigned n = 0; n < 2; n++) {
			if (data & ~was & 1u << n) {
				y->timers[n] = (uint16_t) ((256 - y->regs[0x02 + n]) * (n ? 16 : 4));
			}
		}
		return;
	}
	y->regs[address] = data;
	switch (address >> 4) {
	case 0x0: case 0x1:
		if (address == 0x08 && ((data ^ was) & 0x40)) {
			for (unsigned voice = 0; voice < 9; voice++) {
				OPL_NAME(Refresh)(y, voice);
			}
		}
#ifdef OPL_WAVES
		if (address == 0x01 && ((data ^ was) & 0x20)) {
			for (unsigned voice = 0; voice < 9; voice++) {
				OPL_NAME(Refresh)(y, voice);
			}
		}
#endif
#ifdef OPL_MEMORY
		if (address == 0x07) {
			OPL_NAME(Control)(y, was);
		} else if (address == 0x0f) {
			OPL_NAME(DataWrite)(y, data);
		} else if (address >= 0x08 && address <= 0x0a && !y->adpcm.busy) {
			OPL_NAME(Rewind)(y);
		}
#endif
		break;
#ifdef OPL_WAVES
	case 0xe: case 0xf:
#endif
	case 0x2: case 0x3: case 0x4: case 0x5: case 0x6: case 0x7: case 0x8: case 0x9: {
		unsigned const place = address & 0x1f;
		if (place < 0x16 && (place & 7) < 6) {
			OPL_NAME(Refresh)(y, place / 8 * 3 + (place & 7) % 3);
		}
		break;
	}
	case 0xa: case 0xb: case 0xc:
		if (address == 0xbd) {
			for (unsigned voice = 0; voice < 9; voice++) {
				OPL_NAME(Refresh)(y, voice);  // (the vibrato's depth)
			}
			OPL_NAME(Keys)(y);
		} else if ((address & 15) < 9) {
			OPL_NAME(Refresh)(y, address & 15);
			if (address >> 4 == 0xb) {
				OPL_NAME(Keys)(y);
			}
		}
		break;
	default:
		break;
	}
}

// --- A sample

// How far the envelope moves now
static inline unsigned OPL_NAME(Turn)(const struct OplSlot* s, uint32_t clock) {
	if (s->high < 13) {
		unsigned const divider = 12u - s->high;
		return s->high && !(clock & ((1u << divider) - 1)) ? (unsigned) oplTurns[s->low] >> (clock >> divider & 7) & 1 : 0;
	}
	return s->high == 15 ? 4 : (1u << (s->high - 13)) << (oplDoubles[s->low] >> (clock & 3) & 1);
}

static inline void OPL_NAME(Envelope)(OPL_S, uint32_t clock) {
	if (s->state == OPL_ATTACK) {
		if (s->high == 15) {
			s->envelope = 0;
		} else if (s->envelope) {
			s->envelope = (uint16_t) (s->envelope + (~(int) s->envelope * (int) OPL_NAME(Turn)(s, clock) >> 3));
		}
		if (!s->envelope) {
			OPL_NAME(Enter)(s, OPL_DECAY);
		}
		return;
	}
	if (s->state == OPL_DECAY && s->envelope >> 4 == s->sustain) {
		OPL_NAME(Enter)(s, OPL_SUSTAIN);
	}
	unsigned const to = s->envelope + OPL_NAME(Turn)(s, clock);
	s->envelope = (uint16_t) (to < 511 ? to : 511);
}

// A slot's sample at a place in its period, 13 bits, one's complement
static inline int OPL_NAME(Wave)(const struct OplSlot* s, unsigned index, unsigned tremolo) {
	unsigned const attenuation = s->envelope + s->level + (s->tremolo ? tremolo : 0);
	if (s->envelope >= 504 || attenuation >= 511) {
		return 0;
	}
#ifdef OPL_WAVES
	if ((s->wave == 1 && (index & 0x200)) || (s->wave == 3 && (index & 0x100))) {
		return 0;
	}
	index &= s->wave > 1 ? 0x1ff : 0x3ff;
#endif
	unsigned const sine = oplSine[index & 1023], sum = (sine & 0x7fff) + (attenuation << 3);
	return (oplPower[sum & 255] >> (sum >> 8)) ^ -(int) (sine >> 15);
}

static inline void OPL_NAME(Move)(OPL_Y, OPL_S) {
	OPL_NAME(Envelope)(s, y->clock);
	s->phase = (s->phase + s->step) & 0x7ffff;
}

static inline int OPL_NAME(Voice)(OPL_Y, unsigned voice, unsigned tremolo) {
	struct OplSlot *modulator = &y->slots[2 * voice], *carrier = modulator + 1;
	OPL_NAME(Move)(y, modulator);
	OPL_NAME(Move)(y, carrier);
	int const feedback = modulator->feedback ? (modulator->output + modulator->prior) >> (9 - modulator->feedback) : 0;
	modulator->prior = modulator->output;
	modulator->output = (int16_t) OPL_NAME(Wave)(modulator, (modulator->phase >> 9) + (unsigned) feedback, tremolo);
	if (y->regs[0xc0 + voice] & 1) {
		// (The bass drum has only its carrier then)
		int const both = voice == 6 && (y->regs[0xbd] & 0x20) ? 0 : modulator->output;
		return both + OPL_NAME(Wave)(carrier, carrier->phase >> 9, tremolo);
	}
	return OPL_NAME(Wave)(carrier, (carrier->phase >> 9) + (unsigned) modulator->output, tremolo);
}

// The bass drum is voice 6 as it is; the others are a slot each. Each goes out twice a sample.
static inline int OPL_NAME(Drums)(OPL_Y, unsigned tremolo) {
	struct OplSlot *hihat = &y->slots[14], *snare = &y->slots[15], *tom = &y->slots[16], *cymbal = &y->slots[17];
	int const bass = OPL_NAME(Voice)(y, 6, tremolo);
	unsigned const h = hihat->phase >> 9, c = cymbal->phase >> 9;
	unsigned const mix = ((h >> 2 ^ h >> 7) | (h >> 3 ^ c >> 5) | (c >> 3 ^ c >> 5)) & 1;
	for (unsigned n = 14; n < 18; n++) {
		OPL_NAME(Move)(y, &y->slots[n]);
	}
	// The noise moves a step a slot, 18 a sample: its second 9 begin here, at slot 9. The hi-hat is made in slot 13
	// and the snare drum, from the hi-hat's phase, in slot 16.
	unsigned const hihatNoise = y->noise >> 4 & 1, snareNoise = y->noise >> 7 & 1, half = h >> 8 & 1;
	return 2 * (bass + OPL_NAME(Wave)(hihat, mix << 9 | (hihatNoise == mix ? 0x34 : 0xd0), tremolo) +
		OPL_NAME(Wave)(snare, half << 9 | (half ^ snareNoise) << 8, tremolo) + OPL_NAME(Wave)(tom, tom->phase >> 9, tremolo) +
		OPL_NAME(Wave)(cymbal, mix << 9 | 0x100, tremolo));
}

// The noise, x^23 + x^9 + 1, nine steps on
static inline void OPL_NAME(Noise)(OPL_Y) {
	uint32_t const out = y->noise & 0x1ff;
	y->noise = y->noise >> 9 ^ out << 14 ^ out;
}

// What goes to the DAC: ten bits and an exponent
static inline int OPL_NAME(Dac)(int v) {
	v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
	unsigned shift = 0;
	for (int top = v < 0 ? ~v : v; top >> shift > 511; shift++) {}
	return (int) ((unsigned) (v >> shift) << shift);
}

static int OPL_NAME(Clock)(OPL_Y) {
	y->clock++;
	if (y->csm) {
		y->csm = 0;
		OPL_NAME(Keys)(y);
	}
	for (unsigned n = 0; n < 2; n++) {
		if ((y->regs[0x04] & 1u << n) && !--y->timers[n]) {
			y->timers[n] = (uint16_t) ((256 - y->regs[0x02 + n]) * (n ? 16 : 4));
			OPL_NAME(Raise)(y, n ? OPL_TIMER_2 : OPL_TIMER_1);
			if (!n && (y->regs[0x08] & 0x80)) {
				y->csm = 1;
				OPL_NAME(Keys)(y);
			}
		}
	}
	// The LFOs: 3.7 Hz of 4.8 dB or 1, and 6.1 Hz
	unsigned const before = y->vibratoClock >> 10;
	y->tremoloClock = y->tremoloClock == 210 * 64 - 1 ? 0 : (uint16_t) (y->tremoloClock + 1);
	y->vibratoClock = (y->vibratoClock + 1) & 0x1fff;
	if (y->vibratoClock >> 10 != before) {
		for (unsigned n = 0; n < 18; n++) {
			if (y->slots[n].vibrato) {
				OPL_NAME(Step)(y, &y->slots[n], n >> 1, y->regs[0x20 + OPL_NAME(Place)(n >> 1, n & 1)]);
			}
		}
	}
	unsigned const place = y->tremoloClock >> 6;
	unsigned const tremolo = (place < 105 ? place : 210 - place) >> (y->regs[0xbd] & 0x80 ? 2 : 4);
	bool const rhythm = y->regs[0xbd] & 0x20;
	int mix = 0;
	OPL_NAME(Noise)(y);
	for (unsigned voice = 0; voice < (rhythm ? 6 : 9); voice++) {
		mix += OPL_NAME(Voice)(y, voice, tremolo);
	}
	if (rhythm) {
		mix += OPL_NAME(Drums)(y, tremolo);
	}
	OPL_NAME(Noise)(y);
#ifdef OPL_MEMORY
	mix += OPL_NAME(Adpcm)(y);
	if (y->regs[0x08] & 0x04) {
		// The CPU's own sample
		int const value = (y->regs[0x15] << 2 | y->regs[0x16] >> 6) - 512;
		unsigned const exponent = y->regs[0x17] & 7;
		return value * 64 >> (7 - (exponent ? exponent : 1));
	}
#endif
	return OPL_NAME(Dac)(mix);
}

static uint32_t OPL_NAME(Quiet)(const struct Opl* y) {
	uint32_t quiet = 1 << 20;
	if (OPL_NAME(Irq)(y)) {
		return quiet;
	}
	for (unsigned n = 0; n < 2; n++) {
		if ((y->regs[0x04] & 1u << n) && !(y->regs[0x04] & (n ? OPL_TIMER_2 : OPL_TIMER_1)) && y->timers[n] < quiet) {
			quiet = y->timers[n];
		}
	}
#ifdef OPL_MEMORY
	if (y->adpcm.wait && y->adpcm.wait < quiet) {
		quiet = y->adpcm.wait;
	}
	if ((y->adpcm.busy || (y->regs[0x08] & 0x08)) && (~y->regs[0x04] & (OPL_END | OPL_READY))) {
		bool const timed = (y->regs[0x08] & 0x08) || (y->regs[0x07] & 0x40);
		uint32_t const each = timed ? 72 : (uint32_t) (y->regs[0x11] << 8 | y->regs[0x10]), all = timed ? OPL_NAME(Prescale)(y) : 0x10000;
		uint64_t halves = 1;
		if (y->adpcm.busy && (y->regs[0x07] & 0x20) && !(y->regs[0x08] & 0x08)) {
			halves = 2 * (uint64_t) ((OPL_NAME(Stop)(y) - y->adpcm.at) & OPL_NAME(Mask)) + 2 - y->adpcm.low;
		}
		if (each) {
			uint64_t const far = halves * all, samples = far > y->adpcm.position ? (far - y->adpcm.position) / each : 0;
			quiet = samples < quiet ? (uint32_t) samples : quiet;
		}
	}
#endif
	return quiet ? quiet : 1;
}

// After a save state is put back: what picks from a table, sets a shift or counts to a value it waits for, to the
// range the chip gives it, and what the registers say worked out again. (No-ops for a state the chip saved itself.)
static void OPL_NAME(Loaded)(OPL_Y) {
	oplTables();
	y->tremoloClock %= 210 * 64;
	y->vibratoClock &= 0x1fff;
	y->noise &= 0x7fffff;
	y->noise = y->noise ? y->noise : 1;  // it would stay 0
	y->status &= OPL_FLAGS;
	y->csm &= 1;
	for (unsigned n = 0; n < 2; n++) {
		uint16_t const most = n ? 4096 : 1024;
		if ((y->regs[0x04] & 1u << n) && (!y->timers[n] || y->timers[n] > most)) {
			y->timers[n] = most;
		}
	}
	for (unsigned n = 0; n < 18; n++) {
		OPL_S = &y->slots[n];
		s->phase &= 0x7ffff;
		s->envelope &= 511;
		s->state &= 3;
		s->key &= 1;
		s->output = (int16_t) (s->output < -4096 ? -4096 : s->output > 4095 ? 4095 : s->output);
		s->prior = (int16_t) (s->prior < -4096 ? -4096 : s->prior > 4095 ? 4095 : s->prior);
	}
	for (unsigned voice = 0; voice < 9; voice++) {
		OPL_NAME(Refresh)(y, voice);
	}
#ifdef OPL_MEMORY
	y->adpcm.at &= OPL_NAME(Mask);
	y->adpcm.position &= 0xffff;
	y->adpcm.value = y->adpcm.value < -32768 ? -32768 : y->adpcm.value > 32767 ? 32767 : y->adpcm.value;
	y->adpcm.prior = y->adpcm.prior < -32768 ? -32768 : y->adpcm.prior > 32767 ? 32767 : y->adpcm.prior;
	y->adpcm.step = y->adpcm.step < 127 ? 127 : y->adpcm.step > 24576 ? 24576 : y->adpcm.step;
	y->adpcm.busy &= 1;
	y->adpcm.low &= 1;
	y->adpcm.full &= 1;
	y->adpcm.unread = y->adpcm.unread < 2 ? y->adpcm.unread : 2;
	y->adpcm.wait = y->adpcm.wait < 2 ? y->adpcm.wait : 2;
	y->adpcm.due = y->adpcm.wait ? y->adpcm.due & (OPL_END | OPL_READY) : 0;
#endif
}

static void OPL_NAME(Power)(OPL_Y) {
	oplTables();
	memset(y, 0, sizeof(*y));
	y->regs[0x04] = 0x18;
	y->noise = 1;
	for (unsigned n = 0; n < 18; n++) {
		y->slots[n].envelope = 511;
		y->slots[n].state = OPL_RELEASE;
	}
	for (unsigned voice = 0; voice < 9; voice++) {
		OPL_NAME(Refresh)(y, voice);
	}
#ifdef OPL_MEMORY
	OPL_NAME(Silence)(y);
	y->adpcm.unread = 2;
#endif
}

#undef OPL_Y
#undef OPL_S
#undef OPL_NAME
#undef OPL_MEMORY
#undef OPL_MEMORY_SIZE
#undef OPL_IO
#undef OPL_WAVES
