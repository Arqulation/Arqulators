/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_SP0256_H
#define ARQULATORS_SP0256_H

#include <stdbool.h>
#include <stdint.h>

// General Instrument's SP0256 speech processor, and the SPB640 speech buffer the Intellivoice puts in
// front of it: its state. Written for arqCLSC's Intellivoice (an SP0256-012) and the Odyssey2's The
// Voice, for any machine with the chip. Its steps are in sp0256.inc, which each machine includes with
// its prefix and its speech memory defined (sp0256.inc lists them).
//
// The chip makes one sample for every 312 cycles of its 3.12 MHz crystal: 10,000 a second.
#define SP0256_CLOCKS_PER_SAMPLE 312

// The microsequencer's opcodes, by their 4 bits' value with the first bit read lowest. The
// reverse-engineering notes write each in the order its bits are read, first bit leftmost, and name
// some by that: their LOAD_2, "0010", is 4 here, their JMP, "0111", 14. Code 0 is RTS, or SETPAGE when
// its operand isn't 0.
enum {
	SP0256_RTS, SP0256_SETMODE, SP0256_LOAD_4, SP0256_LOAD_C, SP0256_LOAD_2, SP0256_SETMSB_A, SP0256_SETMSB_6,
	SP0256_LOAD_E, SP0256_LOADALL, SP0256_DELTA_9, SP0256_SETMSB_5, SP0256_DELTA_D, SP0256_SETMSB_3, SP0256_JSR,
	SP0256_JMP, SP0256_PAUSE
};

struct Sp0256 {
	// The microsequencer: the bit it reads next and the one-entry stack, each a speech memory byte
	// address times 8 plus the bit in that byte (the stack always on a byte, 0 when empty)
	uint32_t pc, stack;
	// The filter as the last instruction set it up: each of its six two-pole stages' B and F
	// coefficients (-511 to 511, from the coefficient table) and its two delays, and the
	// excitation's amplitude (0 to 31 << 7)
	int16_t b[6], f[6];
	int16_t delay[6][2];
	int16_t amplitude;
	// The noise generator's 15-bit shift register, never all zeros
	uint16_t noise;
	// The SPB640's FIFO: 64 decles (10-bit words) the host pushes, which the microsequencer reads when
	// it jumps to speech address $1800
	uint16_t fifo[64];
	// The sixteen parameter registers as the microsequencer writes them: the amplitude (a 3-bit
	// exponent over a 5-bit mantissa), the pitch period, B0, F0, B1, F1 to B5, F5, and the steps
	// added to the amplitude and the pitch at each pitch period
	uint8_t regs[16];
	// The pitch period in samples, 0 for noise; the samples left in the period under way (0: a new
	// period starts with the next sample); the periods left of the instruction (0 to 63)
	uint8_t period, count, periods;
	// The page JMP and JSR jump within (1 to 15); the MODE bits (bit 1 for wider fields, bit 0 for a
	// sixth stage); the repeat count's two high bits from SETMODE (0, 16, 32 or 48)
	uint8_t page, mode, prefix;
	// The address ALD loaded last, and whether it waits for the microsequencer (the LRQ pin)
	uint8_t command;
	bool loaded;
	// Whether the microsequencer has stopped and waits for an address, whether it reads the FIFO, and
	// whether the amplitude and pitch step at each period
	bool halted, fromFifo, interpolating;
	// The FIFO's oldest decle, how many it holds (0 to 64), and the bits of the oldest already read
	// (0 to 9)
	uint8_t fifoOut, fifoCount, fifoBit;
};

#endif
