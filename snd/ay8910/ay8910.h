/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_AY8910_H
#define ARQULATORS_AY8910_H

#include <stdint.h>

// General Instrument's AY-3-8910 family of PSGs (programmable sound generators): three square tones, a
// noise generator and an envelope, with two 8-bit I/O ports. Written from GI's AY-3-8910/8912 data sheet
// for arqCLSC's Intellivision (its AY-3-8914), for any emulator with one of the family: its state. Its
// steps are in ay8910.inc, which each machine includes with its prefix and the chip's variant defined
// (ay8910.inc lists them). Registers are kept by the AY-3-8910's numbering (R0 to R15, octal R0 to R17
// in GI's sheets), whatever the variant's own map.

struct Ay8910 {
	uint8_t regs[16];
	// Tones A, B and C: each one's count of steps toward its period, and its square's level (bit n
	// for channel n)
	uint16_t toneCount[3];
	uint8_t toneOut;
	// Noise: the 17-bit shift register, its count toward its period, and the divider by 2 that comes
	// before the register shifts
	uint32_t noiseShift;
	uint8_t noiseCount, noiseHalf;
	// The envelope: its count toward its period, the divider by 2 before it, the step of its 16
	// (15 down to 0), whether its ramp now rises (15 to xor the step with) and whether it holds
	uint16_t envelopeCount;
	uint8_t envelopeHalf, envelopeStep, envelopeAttack, envelopeHolding;
	// The register the next data access goes to (the 8910's numbering)
	uint8_t address;
};

#endif
