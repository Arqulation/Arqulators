/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The SP0256's steps (sp0256.h has its state). Included by each machine after it defines:
//   SP0256_NAME(x)      a prefix for the functions made here (e.g. intvVoice##x)
//   SP0256_BUS          the type passed through to SP0256_ROM (the machine)
//   SP0256_ROM(m, a)    the speech memory's byte at address a (0 to $FFFF): the chip's own ROM at $1000
//                       (2 KiB in the -012 and the AL2) and any speech ROMs the machine has beside it, 0
//                       where there's nothing
//   SP0256_SPB640       (optional) 1 for the SPB640 speech buffer in front of the chip, as in the
//                       Intellivoice: its FIFO answers at speech address $1800, and the machine gets
//                       SP0256_NAME(Spb640Read) and SP0256_NAME(Spb640Write). 0, the default, for the
//                       chip alone (The Voice).
//   SP0256_WIDE         (optional) 1 for the filter's output at 14 bits, as MAME gives it; 0, the
//                       default, for its top 8, as jzIntv gives it (see the notes at the end)
// and gets SP0256_NAME(Reset)(c); SP0256_NAME(Ald)(c, address), a pulse on ALD with address on A1-A8;
// SP0256_NAME(Lrq)(c) and SP0256_NAME(Sby)(c), the LRQ and SBY pins' levels (1 or 0);
// SP0256_NAME(Run)(m, c, out, n), which makes the next n samples into out[0] to out[n - 1] and gives 0
// when every one of them is 0; and SP0256_NAME(Loaded)(c), to call after a save state is put back into
// c (a crafted one checked, a saved one unchanged). With the SPB640, SP0256_NAME(Spb640Read)(c, offset)
// and SP0256_NAME(Spb640Write)(c, offset, value): its two 16-bit locations, at $0080 (offset 0) and
// $0081 (offset 1) in the Intellivision.
//
// Samples come at the chip's own rate, one every SP0256_CLOCKS_PER_SAMPLE cycles of its crystal (10 kHz),
// for the machine to resample: the 8-bit output times 256 (the 14-bit output times 4 with SP0256_WIDE).
// A machine runs the chip up to the time of each access before making it, as LRQ, SBY and the FIFO move
// with the samples.
//
// From GI's SP0256-AL2 data sheet: the pins (ALD, LRQ, SBY, the 3.12 MHz crystal), the allophones'
// addresses, and that the chip goes on with its last sound until a pause is spoken. What the
// microsequencer and the filter do is known only from Joe Zbiciak and Frank Palazzolo's reverse
// engineering, not from a GI document: from their notes (jzIntv's doc/voice/instr_set.txt and
// doc/tech/sp0256_instr_set.html), and from MAME's sp0256.cpp (0.289) where the notes stop. Where those
// disagree or leave a choice, the reasons are at the end.
//
// The microsequencer reads a stream of bits from speech memory, each byte's lowest bit first, starting
// at $1000 plus twice the address ALD loaded. An instruction is a 4-bit operand and a 4-bit opcode,
// then its data. Each parameter instruction sets some of the sixteen parameter registers and has the
// filter make a number of pitch periods with them (its 4-bit operand, with two more bits from SETMODE
// above it); the next instruction runs when they're done.

#ifndef SP0256_SPB640
#define SP0256_SPB640 0
#endif
#ifndef SP0256_WIDE
#define SP0256_WIDE 0
#endif

#include <stdbool.h>
#include <string.h>

// Where each stage's coefficients go in the instructions that load them, by MODE's wider-fields bit
// and the stage: the B field's bits and how far up its register they go, then the F field's. A field
// that reaches bit 7 brings its register's sign; a shorter one leaves the bits above it 0, and the bits
// below it 0 (or as they were, where an instruction merges)
static const uint8_t SP0256_NAME(LoadFields)[2][6][4] = {
	{ { 3, 4, 5, 3 }, { 3, 4, 5, 3 }, { 3, 4, 5, 3 }, { 4, 3, 6, 2 }, { 7, 1, 6, 2 }, { 8, 0, 8, 0 } },
	{ { 6, 1, 6, 2 }, { 6, 1, 6, 2 }, { 6, 1, 6, 2 }, { 6, 1, 7, 1 }, { 8, 0, 8, 0 }, { 8, 0, 8, 0 } },
};

// The same for the delta instructions, whose fields are signed steps added to the registers there
static const uint8_t SP0256_NAME(DeltaFields)[2][6][4] = {
	{ { 3, 4, 3, 3 }, { 3, 4, 3, 3 }, { 3, 4, 3, 3 }, { 3, 3, 4, 2 }, { 4, 1, 4, 2 }, { 5, 0, 5, 0 } },
	{ { 4, 1, 4, 2 }, { 4, 1, 4, 2 }, { 4, 1, 4, 2 }, { 4, 1, 5, 1 }, { 5, 0, 5, 0 }, { 5, 0, 5, 0 } },
};

// Power-on, or a reset: stopped, waiting for an address, silent, the FIFO empty
static void SP0256_NAME(Reset)(struct Sp0256* c) {
	memset(c, 0, sizeof(*c));
	c->noise = 1;
	c->page = 1;
	c->halted = true;
}

// The bits of v's lowest n in the other order
static inline unsigned SP0256_NAME(Reverse)(unsigned v, unsigned n) {
	unsigned r = 0;
	for (unsigned i = 0; i < n; i++) {
		r |= (v >> i & 1u) << (n - 1 - i);
	}
	return r;
}

// The next n bits of the stream (up to 8), its first bit lowest: from the FIFO while the
// microsequencer reads it (0s once it's empty, which nothing moves past), otherwise from speech memory
static unsigned SP0256_NAME(Bits)(SP0256_BUS* m, struct Sp0256* c, unsigned n) {
#if SP0256_SPB640
	if (c->fromFifo) {
		unsigned v = 0;
		for (unsigned i = 0; i < n && c->fifoCount; i++) {
			v |= (unsigned) (c->fifo[c->fifoOut] >> c->fifoBit & 1) << i;
			if (++c->fifoBit == 10) {
				c->fifoBit = 0;
				c->fifoOut = (uint8_t) ((c->fifoOut + 1) & 63);
				c->fifoCount--;
			}
		}
		return v;
	}
#endif
	unsigned const a = c->pc >> 3, shift = c->pc & 7;
	unsigned const w = (unsigned) SP0256_ROM(m, a & 0xFFFF) | (unsigned) SP0256_ROM(m, (a + 1) & 0xFFFF) << 8;
	c->pc = (c->pc + n) & 0x7FFFF;
	return w >> shift & ((1u << n) - 1);
}

// The coefficient table: a register's 7-bit magnitude to the filter's 9 bits, in steps of 8 from 9 to
// 297, then of 4 to 425, of 2 to 481 and of 1 to 511
static inline unsigned SP0256_NAME(Magnitude)(unsigned i) {
	return i == 0 ? 0 : i <= 37 ? 1 + 8 * i : i <= 69 ? 297 + 4 * (i - 37) : i <= 97 ? 425 + 2 * (i - 69) : 481 + (i - 97);
}

// A coefficient register as the filter uses it: the register as a signed byte, negated, its magnitude
// through the table (-128 gives 0)
static inline int16_t SP0256_NAME(Coefficient)(uint8_t r) {
	return r & 0x80 ? (int16_t) SP0256_NAME(Magnitude)((0u - r) & 0x7F) : (int16_t) -(int) SP0256_NAME(Magnitude)(r);
}

// The amplitude register as the excitation's height: its 5-bit mantissa shifted up by its 3-bit exponent
static inline int16_t SP0256_NAME(Amplitude)(uint8_t r) {
	return (int16_t) ((r & 0x1F) << (r >> 5));
}

// What the registers an instruction loaded set up for the filter
static void SP0256_NAME(Decode)(struct Sp0256* c) {
	c->amplitude = SP0256_NAME(Amplitude)(c->regs[0]);
	c->period = c->regs[1];
	for (int n = 0; n < 6; n++) {
		c->b[n] = SP0256_NAME(Coefficient)(c->regs[2 + 2 * n]);
		c->f[n] = SP0256_NAME(Coefficient)(c->regs[3 + 2 * n]);
	}
	c->interpolating = c->regs[14] || c->regs[15];
}

// A period's step: the amplitude and pitch registers each add theirs (wrapping round), and the filter
// takes the new values
static inline void SP0256_NAME(Interpolate)(struct Sp0256* c) {
	c->regs[0] = (uint8_t) (c->regs[0] + c->regs[14]);
	c->regs[1] = (uint8_t) (c->regs[1] + c->regs[15]);
	c->amplitude = SP0256_NAME(Amplitude)(c->regs[0]);
	c->period = c->regs[1];
}

// A field of an instruction's data put into register r, shift bits up: set (the bits below it 0),
// merged (the bits below it kept), or added as a signed step (the register wrapping round)
static inline void SP0256_NAME(Set)(SP0256_BUS* m, struct Sp0256* c, int r, unsigned bits, unsigned shift) {
	c->regs[r] = (uint8_t) (SP0256_NAME(Bits)(m, c, bits) << shift);
}

static inline void SP0256_NAME(Merge)(SP0256_BUS* m, struct Sp0256* c, int r, unsigned bits, unsigned shift) {
	unsigned const v = SP0256_NAME(Bits)(m, c, bits);
	c->regs[r] = (uint8_t) ((c->regs[r] & ((1u << shift) - 1)) | v << shift);
}

static inline void SP0256_NAME(Add)(SP0256_BUS* m, struct Sp0256* c, int r, unsigned bits, unsigned shift) {
	unsigned v = SP0256_NAME(Bits)(m, c, bits);
	if (v >> (bits - 1) & 1) {
		v -= 1u << bits;
	}
	c->regs[r] = (uint8_t) (c->regs[r] + (v << shift));
}

// A parameter instruction's data, as MODE lays it out (bit 1 wider fields, bit 0 a sixth stage). The
// loads (LOADALL, LOAD_2, LOAD_4, LOAD_C) clear every register first and set what they bring; the SETMSB
// instructions merge the top bits of some F coefficients and clear B5 and F5 with five stages; the
// deltas step registers; LOAD_E sets the amplitude and pitch; PAUSE clears everything, with a period of
// 64 samples.
static void SP0256_NAME(Load)(SP0256_BUS* m, struct Sp0256* c, unsigned op) {
	unsigned const wide = c->mode >> 1 & 1, last = c->mode & 1 ? 5 : 4;
	switch (op) {
	case SP0256_LOADALL:
		// Every register at 8 bits, and the two steps with a sixth stage
		memset(c->regs, 0, sizeof(c->regs));
		for (int r = 0; r < 14; r++) {
			SP0256_NAME(Set)(m, c, r, 8, 0);
		}
		if (last == 5) {
			SP0256_NAME(Set)(m, c, 14, 8, 0);
			SP0256_NAME(Set)(m, c, 15, 8, 0);
		}
		break;
	case SP0256_LOAD_2:
	case SP0256_LOAD_C:
	case SP0256_LOAD_4:
		// The amplitude's top 6 bits, the pitch, the stages (from the fourth for LOAD_4), and LOAD_2's
		// steps at 5 bits
		memset(c->regs, 0, sizeof(c->regs));
		SP0256_NAME(Set)(m, c, 0, 6, 2);
		SP0256_NAME(Set)(m, c, 1, 8, 0);
		for (unsigned n = op == SP0256_LOAD_4 ? 3 : 0; n <= last; n++) {
			const uint8_t* const f = SP0256_NAME(LoadFields)[wide][n];
			SP0256_NAME(Set)(m, c, (int) (2 + 2 * n), f[0], f[1]);
			SP0256_NAME(Set)(m, c, (int) (3 + 2 * n), f[2], f[3]);
		}
		if (op == SP0256_LOAD_2) {
			SP0256_NAME(Set)(m, c, 14, 5, 0);
			SP0256_NAME(Set)(m, c, 15, 5, 0);
		}
		break;
	case SP0256_SETMSB_3:
	case SP0256_SETMSB_5:
	case SP0256_SETMSB_A:
		// The amplitude, the pitch (not SETMSB_A's), F0 to F2's top bits, and SETMSB_3's steps
		if (last == 4) {
			c->regs[12] = c->regs[13] = 0;
		}
		SP0256_NAME(Set)(m, c, 0, 6, 2);
		if (op != SP0256_SETMSB_A) {
			SP0256_NAME(Set)(m, c, 1, 8, 0);
		}
		for (unsigned n = 0; n < 3; n++) {
			SP0256_NAME(Merge)(m, c, (int) (3 + 2 * n), SP0256_NAME(LoadFields)[wide][n][2], SP0256_NAME(LoadFields)[wide][n][3]);
		}
		if (op == SP0256_SETMSB_3) {
			SP0256_NAME(Set)(m, c, 14, 5, 0);
			SP0256_NAME(Set)(m, c, 15, 5, 0);
		}
		break;
	case SP0256_SETMSB_6:
		// The amplitude, and the top bits of F3, F4 and with a sixth stage F5
		if (last == 4) {
			c->regs[12] = c->regs[13] = 0;
		}
		SP0256_NAME(Set)(m, c, 0, 6, 2);
		for (unsigned n = 3; n <= last; n++) {
			SP0256_NAME(Merge)(m, c, (int) (3 + 2 * n), SP0256_NAME(LoadFields)[wide][n][2], SP0256_NAME(LoadFields)[wide][n][3]);
		}
		break;
	case SP0256_DELTA_9:
	case SP0256_DELTA_D:
		// Steps for the amplitude's top 6 bits, the pitch's low bits, and the stages (from the fourth for
		// DELTA_D)
		SP0256_NAME(Add)(m, c, 0, 4, 2);
		SP0256_NAME(Add)(m, c, 1, 5, 0);
		for (unsigned n = op == SP0256_DELTA_D ? 3 : 0; n <= last; n++) {
			const uint8_t* const f = SP0256_NAME(DeltaFields)[wide][n];
			SP0256_NAME(Add)(m, c, (int) (2 + 2 * n), f[0], f[1]);
			SP0256_NAME(Add)(m, c, (int) (3 + 2 * n), f[2], f[3]);
		}
		break;
	case SP0256_LOAD_E:
		SP0256_NAME(Set)(m, c, 0, 6, 2);
		SP0256_NAME(Set)(m, c, 1, 8, 0);
		break;
	default:
		memset(c->regs, 0, sizeof(c->regs));
		c->regs[1] = 64;
		break;
	}
}

// After a jump, a call or a return: the microsequencer reads the FIFO when it has landed on $1800,
// where the rest of a decle partly read is dropped
static inline void SP0256_NAME(Transfer)(struct Sp0256* c) {
#if SP0256_SPB640
	c->fromFifo = c->pc == 0x1800u << 3;
	if (c->fromFifo && c->fifoBit && c->fifoCount) {
		c->fifoBit = 0;
		c->fifoOut = (uint8_t) ((c->fifoOut + 1) & 63);
		c->fifoCount--;
	}
#else
	(void) c;
#endif
}

// The microsequencer, when an instruction's last period ends (and at every period's end while it
// waits): it takes a loaded address if it has stopped, then runs instructions until one gives the filter
// periods to make, or it stops. It gives up after 256 instructions that make none, so that a loop of
// jumps in crafted data can't hang the machine, and goes on from there at the next period's end.
static void SP0256_NAME(Sequence)(SP0256_BUS* m, struct Sp0256* c) {
	for (int steps = 0; steps < 256; steps++) {
		if (c->halted) {
			if (!c->loaded) {
				return;
			}
			// The address goes to the program counter, which LRQ falls for: $1000 plus twice it
			c->pc = (0x1000u + 2u * c->command) << 3;
			c->halted = c->loaded = c->fromFifo = false;
			memset(c->regs, 0, sizeof(c->regs));
		}
		unsigned const operand = SP0256_NAME(Bits)(m, c, 4), op = SP0256_NAME(Bits)(m, c, 4);
		switch (op) {
		case SP0256_RTS:
			c->prefix = 0;
			if (operand) {
				// SETPAGE: the page for later jumps, its bits most significant first
				c->page = (uint8_t) SP0256_NAME(Reverse)(operand, 4);
			} else if (c->stack) {
				c->pc = c->stack;
				c->stack = 0;
				SP0256_NAME(Transfer)(c);
			} else {
				// A return with nothing on the stack stops the microsequencer, and clears MODE. The
				// filter goes on with the last instruction's sound, without its steps.
				c->halted = true;
				c->pc = 0;
				c->fromFifo = c->interpolating = false;
				c->mode = 0;
			}
			break;
		case SP0256_JMP:
		case SP0256_JSR: {
			// The operand and the next 8 bits are the address's low 12 bits, most significant bit first;
			// the page is its top 4. JSR keeps the address of the byte after it.
			c->prefix = 0;
			unsigned const low = SP0256_NAME(Reverse)(SP0256_NAME(Bits)(m, c, 8), 8);
			if (op == SP0256_JSR) {
				c->stack = (c->pc + 7) & ~7u;
			}
			c->pc = ((unsigned) c->page << 12 | SP0256_NAME(Reverse)(operand, 4) << 8 | low) << 3;
			SP0256_NAME(Transfer)(c);
			break;
		}
		case SP0256_SETMODE:
			// The operand's first two bits go above the next instruction's repeat count; its third
			// gives wider fields and its fourth a sixth stage, until the next SETMODE
			c->mode = (uint8_t) ((operand >> 1 & 2) | (operand >> 3 & 1));
			c->prefix = (uint8_t) ((operand & 3) << 4);
			break;
		default: {
			// A repeat count of 0 does nothing and has no data
			unsigned const repeat = operand | c->prefix;
			c->prefix = 0;
			if (repeat) {
				SP0256_NAME(Load)(m, c, op);
				SP0256_NAME(Decode)(c);
				c->periods = (uint8_t) repeat;
				return;
			}
			break;
		}
		}
	}
}

// The start of a period (and of the first after a reset): when the instruction's periods are done, its
// steps are taken once more and the microsequencer runs; then the period's length is counted from the
// pitch (64 samples for noise and pauses), and the filter's delays start again from 0
static void SP0256_NAME(Begin)(SP0256_BUS* m, struct Sp0256* c) {
	if (!c->periods) {
		if (c->interpolating) {
			SP0256_NAME(Interpolate)(c);
		}
		SP0256_NAME(Sequence)(m, c);
	}
	if (c->periods) {
		c->periods--;
	}
	c->count = c->period ? c->period : 64;
	memset(c->delay, 0, sizeof(c->delay));
}

// The noise generator's next bit, from its 15-bit shift register
static inline unsigned SP0256_NAME(Noise)(struct Sp0256* c) {
	unsigned const bit = c->noise & 1;
	c->noise = (uint16_t) (c->noise >> 1 ^ (bit ? 0x4001u : 0));
	return bit;
}

// v's low 16 bits as a signed number
static inline int32_t SP0256_NAME(Wrap)(int32_t v) {
	return (int32_t) (((uint32_t) v & 0xFFFF) ^ 0x8000) - 0x8000;
}

// The filter, for one excitation sample: six two-pole stages in a row, each adding B times its older
// delay (over 512) and F times its newer (over 256, twice F over 512) to what comes in, in 16 bits that
// wrap round
static inline int32_t SP0256_NAME(Filter)(struct Sp0256* c, int32_t x) {
	for (int j = 0; j < 6; j++) {
		int32_t const y = SP0256_NAME(Wrap)(x + (c->b[j] * c->delay[j][1] >> 9) + (c->f[j] * c->delay[j][0] >> 8));
		c->delay[j][1] = c->delay[j][0];
		c->delay[j][0] = (int16_t) y;
		x = y;
	}
	return x;
}

// The filter's output as a sample: its top 8 of 12 bits, held at their ends, times 256 (with
// SP0256_WIDE, all 14, held, times 4)
static inline int16_t SP0256_NAME(Output)(int32_t y) {
#if SP0256_WIDE
	return (int16_t) ((y < -8192 ? -8192 : y > 8191 ? 8191 : y) * 4);
#else
	int32_t const v = y >> 4;
	return (int16_t) ((v < -128 ? -128 : v > 127 ? 127 : v) * 256);
#endif
}

// Whether the rest of the period under way is silent: the delays are clear, and nothing excites the
// filter (a voiced period's impulse has gone by, or the amplitude is 0)
static inline bool SP0256_NAME(Quiet)(const struct Sp0256* c) {
	if (!c->period && c->amplitude) {
		return false;
	}
	for (int j = 0; j < 6; j++) {
		if (c->delay[j][0] | c->delay[j][1]) {
			return false;
		}
	}
	return true;
}

// The next n samples into out. Gives 0 when they're all 0 (a machine may skip mixing them).
static int SP0256_NAME(Run)(SP0256_BUS* m, struct Sp0256* c, int16_t* out, unsigned n) {
	int sound = 0;
	while (n) {
		if (!c->count) {
			// A period's first sample: an impulse, or noise, at the amplitude before the period's step
			SP0256_NAME(Begin)(m, c);
			int32_t x = c->amplitude;
			if (!c->period && !SP0256_NAME(Noise)(c)) {
				x = -x;
			}
			c->count--;
			if (c->interpolating) {
				SP0256_NAME(Interpolate)(c);
			}
			int16_t const v = SP0256_NAME(Output)(SP0256_NAME(Filter)(c, x));
			*out++ = v;
			sound |= v;
			n--;
			continue;
		}
		// The rest of the period, or as much of it as is asked for: silence when nothing sounds, otherwise
		// the filter ringing after its impulse, or excited by noise
		unsigned const k = c->count < n ? c->count : n;
		c->count = (uint8_t) (c->count - k);
		n -= k;
		if (SP0256_NAME(Quiet)(c)) {
			memset(out, 0, k * sizeof(*out));
			out += k;
			if (!c->period) {
				for (unsigned i = 0; i < k; i++) {
					SP0256_NAME(Noise)(c);
				}
			}
		} else if (c->period) {
			for (unsigned i = 0; i < k; i++) {
				int16_t const v = SP0256_NAME(Output)(SP0256_NAME(Filter)(c, 0));
				*out++ = v;
				sound |= v;
			}
		} else {
			for (unsigned i = 0; i < k; i++) {
				int32_t const x = SP0256_NAME(Noise)(c) ? c->amplitude : -c->amplitude;
				int16_t const v = SP0256_NAME(Output)(SP0256_NAME(Filter)(c, x));
				*out++ = v;
				sound |= v;
			}
		}
	}
	return sound != 0;
}

// A pulse on ALD, with address on A1-A8. The data sheet has a host load an address only while LRQ is
// low; one loaded while an address still waits is lost.
static inline void SP0256_NAME(Ald)(struct Sp0256* c, uint8_t address) {
	if (!c->loaded) {
		c->command = address;
		c->loaded = true;
	}
}

// LRQ: 1 while a loaded address waits for the microsequencer, 0 when the host may load one
static inline int SP0256_NAME(Lrq)(const struct Sp0256* c) {
	return c->loaded;
}

// SBY: 1 while the microsequencer has stopped and no address waits
static inline int SP0256_NAME(Sby)(const struct Sp0256* c) {
	return c->halted && !c->loaded;
}

#if SP0256_SPB640
// The SPB640's locations: offset 0 reads bit 15 set while the SP0256 can take an address (its LRQ low),
// and offset 1 bit 15 set while the FIFO is full; the other bits read 0
static inline uint16_t SP0256_NAME(Spb640Read)(const struct Sp0256* c, unsigned offset) {
	if (offset & 1) {
		return c->fifoCount >= 64 ? 0x8000 : 0;
	}
	return c->loaded ? 0 : 0x8000;
}

// Offset 0 loads an address (the value's low 8 bits) through ALD. Offset 1 with bit 10 set empties the
// FIFO and resets the SP0256; otherwise it adds the value's low 10 bits to the FIFO, unless it's full.
static inline void SP0256_NAME(Spb640Write)(struct Sp0256* c, unsigned offset, uint16_t value) {
	if (!(offset & 1)) {
		SP0256_NAME(Ald)(c, (uint8_t) value);
	} else if (value & 0x400) {
		SP0256_NAME(Reset)(c);
	} else if (c->fifoCount < 64) {
		c->fifo[(c->fifoOut + c->fifoCount++) & 63] = value & 0x3FF;
	}
}
#endif

// After a save state is put back: the flags to 0 or 1 (read as bytes), the addresses to 19 bits and the
// stack to a byte, the coefficients and the amplitude to what the tables give, the noise register to 15
// bits and not all 0, the repeat count, page, MODE, prefix and FIFO positions to what the chip can have,
// and the FIFO's decles to 10 bits. (Nothing changes in a state the chip saved itself.)
static __attribute__((cold, unused)) void SP0256_NAME(Loaded)(struct Sp0256* c) {
	bool* const flags[] = { &c->loaded, &c->halted, &c->fromFifo, &c->interpolating };
	_Static_assert(sizeof(bool) == 1, "a bool is a byte");
	for (unsigned n = 0; n < sizeof(flags) / sizeof(flags[0]); n++) {
		unsigned char b;
		memcpy(&b, flags[n], 1);
		*flags[n] = b != 0;
	}
#if !SP0256_SPB640
	c->fromFifo = false;
#endif
	c->pc &= 0x7FFFF;
	c->stack &= 0x7FFF8;
	for (int n = 0; n < 6; n++) {
		c->b[n] = (int16_t) (c->b[n] < -511 ? -511 : c->b[n] > 511 ? 511 : c->b[n]);
		c->f[n] = (int16_t) (c->f[n] < -511 ? -511 : c->f[n] > 511 ? 511 : c->f[n]);
	}
	c->amplitude = (int16_t) (c->amplitude < 0 ? 0 : c->amplitude > 31 << 7 ? 31 << 7 : c->amplitude);
	c->noise &= 0x7FFF;
	if (!c->noise) {
		c->noise = 1;
	}
	for (int i = 0; i < 64; i++) {
		c->fifo[i] &= 0x3FF;
	}
	c->periods &= 63;
	c->page &= 15;
	if (!c->page) {
		c->page = 1;
	}
	c->mode &= 3;
	c->prefix &= 0x30;
	c->fifoOut &= 63;
	if (c->fifoCount > 64) {
		c->fifoCount = 64;
	}
	if (c->fifoBit > 9 || !c->fifoCount) {
		c->fifoBit = 0;
	}
}

// Notes on where the sources disagree or leave a choice. Only the data sheet is GI's; the rest is
// reverse engineering (the notes) and two emulators from the same engineer's code, MAME's sp0256.cpp
// (0.289, Joe Zbiciak's code ported to MAME) and jzIntv's own (2020), which differ in places.
// - The sample rate: 10 kHz, the 3.12 MHz crystal over 312. The data sheet asks for a 5 kHz low-pass
//   filter on the output, and its pauses' lengths (PA1 to PA5: 10, 30, 50, 100, 200 ms) are 1, 4, 7, 15
//   and 31 periods of 64 samples, 6.4 to 198.4 ms at 10 kHz. jzIntv makes 10 kHz. MAME divides the clock
//   by 336 (9,286 Hz), which with its 65-sample pause periods makes PA5 217 ms.
// - A pitch period of P lasts P samples, and noise and pauses 64: the notes give noise and silence "an
//   effective period equivalent to period==64". MAME's voiced periods last P + 1 (its count runs from P
//   down after the impulse's sample), its noise 64 and its pauses (pitch 64) 65. jzIntv's are P.
// - The filter's delays are cleared at the start of every period, voiced or noise (MAME). jzIntv clears
//   them when an instruction loads new parameters instead.
// - The steps (LOAD_2, SETMSB_3, LOADALL with a sixth stage) are taken at each period's first sample,
//   after its excitation, and once more when the instruction's last period ends, before the next one
//   runs (MAME); jzIntv doesn't take that last one. Instructions that don't clear every register leave
//   the steps going, as the notes' formats have it (MAME). jzIntv clears them after every parameter
//   instruction but LOAD_4 and LOAD_C (which clear them anyway), so that its steps never run: its code
//   seems to test the notes' bit strings for LOADALL, LOAD_2 and SETMSB_3 against the opcode's value.
//   Neither the -012 nor the AL2 has a step.
// - The noise register: 15 bits, feedback 4001h, stepped on noise samples only, a 1 giving +amplitude
//   (MAME). jzIntv steps it on every sample and gives -amplitude for a 1; the 2000 notes' code feeds
//   back 14000h.
// - The coefficient table's third entry is 17 (MAME, jzIntv), as its steps of 8 have it; the 2000 notes'
//   code has 12. MAME and jzIntv say the table is from GI's SP0250 data sheet, which isn't among the
//   sources here.
// - The output: the filter's sum shifted down 4 and held at -128 and 127, which MAME's and jzIntv's code
//   both call the original (jzIntv uses it). MAME builds a 14-bit output instead, "higher quality than
//   the original": SP0256_WIDE. That holds at -8192 and 8191, four times as loud before it clips.
// - The filter works in 16 bits that wrap, as both emulators' do; nothing gives the chip's own width.
// - SETMSB_3 loads the pitch, as MAME's and jzIntv's formats have it; the notes' title for it says so too,
//   but their format and text for it leave the pitch out. Neither the -012 nor the AL2 has SETMSB_3.
// - DELTA_9's step for B4 with narrow fields (MODE 00 and 01) goes in at bit 1, B4's top 7 bits, as
//   LOAD_C loads B4 and as the notes' DELTA_D and MAME's DELTA_9 have it; the notes' DELTA_9 says B4's
//   top 6 (bit 2). Both ROMs have DELTA_9 with narrow fields.
// - The data formats are otherwise the notes' (MAME's are the same). jzIntv's differ in places: LOADALL
//   with five stages loads five and the steps; of the loads only LOAD_4 clears every register first,
//   and DELTA_D does too; B5 and F5 are cleared in every parameter instruction with five stages.
// - MODE is cleared when the microsequencer stops: the later notes (September 2000) keep MODE "until it
//   is explicitly changed by SETMODE or the sequencer halts". The earlier notes say until the next
//   SETMODE, and MAME and jzIntv keep it. Every entry of the -012 and the AL2 sets MODE before an
//   instruction that depends on it; FIFO data might not.
// - SETMODE's two repeat bits go to the next instruction of any kind (MAME), which drops them unless it
//   takes a repeat count. The notes say "JMP/JSR instructions have no effect on it", which could mean
//   they pass the bits on. No SETMODE comes right before a jump, call or return in the -012 or the AL2.
// - When the microsequencer stops, the filter goes on with its last parameters, an impulse every period
//   or noise, as the data sheet says the chip goes on with its last allophone until a pause; the steps
//   stop. In MAME a voiced sound stops at once (the impulse due when it stops is dropped, and none
//   follow), noise goes on, and the registers are cleared, so that a stepping amplitude falls to 0. Every
//   word in the -012 ends with a pause; the AL2's allophones don't, as the data sheet warns.
// - A loaded address is taken at the end of a period, so up to 64 samples after ALD on a quiet chip
//   (MAME); an address loaded while one waits is lost (MAME, jzIntv; the data sheet only says to wait
//   for LRQ).
// - The SPB640's bit 15 at $0080 is set when the SP0256 can take an address: so MAME's spb640_r and
//   jzIntv have it, and Intellivision programs poll it that way (a clear bit 15 means "can't load"). The
//   SP0256's own LRQ pin is high while it can't (the data sheet), so the SPB640 gives its inverse.
// - Writing bit 10 at $0081 resets the SP0256 as well as emptying the FIFO (MAME, jzIntv, the code with
//   the notes); the comment over that code speaks only of clearing the FIFO.
// - An empty FIFO reads as 0s here, and nothing moves (a run of 0s is a return, which stops the
//   microsequencer). MAME reads stale decles and moves past the end, after which the FIFO reads as full
//   until it's reset. A decle written to a full FIFO is lost (MAME, jzIntv; the comment over the code
//   with the notes calls it unknown).
