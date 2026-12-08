/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_GB_JIT_DECODE_H
#define ARQULATORS_GB_JIT_DECODE_H

// What the recompiler needs to know of an SM83 instruction before compiling it: its length, its
// M-cycles, and how it ends a block. Opcodes and timings as cpu-run.h runs them.

static inline int instLength(uint8_t op) {
	switch (op) {
	case 0x01: case 0x11: case 0x21: case 0x31: case 0x08:
	case 0xC2: case 0xCA: case 0xD2: case 0xDA: case 0xC3:
	case 0xC4: case 0xCC: case 0xD4: case 0xDC: case 0xCD:
	case 0xEA: case 0xFA:
		return 3;
	case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E:
	case 0x10: case 0x18: case 0x20: case 0x28: case 0x30: case 0x38:
	case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE:
	case 0xCB: case 0xE0: case 0xF0: case 0xE8: case 0xF8:
		return 2;
	default:
		return 1;
	}
}

// Instructions compiled code leaves to the interpreter: those that change how the CPU goes on (HALT,
// STOP, EI where it can't be compiled) and the opcodes that lock it up. RETI is compiled: a return
// that leaves for the run loop only when an interrupt is waiting.
static inline bool jitStepOnly(const struct Inst* in) {
	switch (in->op) {
	case 0x10: case 0x76: case 0xFB:
	case 0xD3: case 0xDB: case 0xDD: case 0xE3: case 0xE4: case 0xEB: case 0xEC: case 0xED: case 0xF4: case 0xFC: case 0xFD:
		return true;
	default:
		return false;
	}
}

// Whether the instruction can change the PC; a block ends with it.
static inline bool isTerminator(const struct Inst* in) {
	uint8_t op = in->op;
	switch (op) {
	case 0x18: case 0x20: case 0x28: case 0x30: case 0x38:
	case 0xC0: case 0xC8: case 0xD0: case 0xD8: case 0xC9: case 0xD9:
	case 0xC2: case 0xCA: case 0xD2: case 0xDA: case 0xC3: case 0xE9:
	case 0xC4: case 0xCC: case 0xD4: case 0xDC: case 0xCD:
		return true;
	default:
		return (op & 0xC7) == 0xC7;
	}
}

// The instruction's M-cycles; a conditional one's when its condition fails.
static inline int instCycles(const struct Inst* in) {
	static const uint8_t cycles[256] = {
		1, 3, 2, 2, 1, 1, 2, 1, 5, 2, 2, 2, 1, 1, 2, 1, 1, 3, 2, 2, 1, 1, 2, 1, 3, 2, 2, 2, 1, 1, 2, 1,
		2, 3, 2, 2, 1, 1, 2, 1, 2, 2, 2, 2, 1, 1, 2, 1, 2, 3, 2, 2, 3, 3, 3, 1, 2, 2, 2, 2, 1, 1, 2, 1,
		1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
		1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1, 2, 2, 2, 2, 2, 2, 1, 2, 1, 1, 1, 1, 1, 1, 2, 1,
		1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
		1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
		2, 3, 3, 4, 3, 4, 2, 4, 2, 4, 3, 2, 3, 6, 2, 4, 2, 3, 3, 1, 3, 4, 2, 4, 2, 4, 3, 1, 3, 1, 2, 4,
		3, 3, 2, 1, 1, 4, 2, 4, 4, 1, 4, 1, 1, 1, 2, 4, 3, 3, 2, 1, 1, 4, 2, 4, 3, 2, 4, 1, 1, 1, 2, 4,
	};
	if (in->op == 0xCB) {
		// On (HL): BIT reads it, the rest read and write it.
		return (in->cb & 7) != 6 ? 2 : (in->cb >> 6) == 1 ? 3 : 4;
	}
	return cycles[in->op];
}

// Whether the instruction reads or writes memory other than its own bytes: such an access can go to
// an I/O register, which can change what comes next (an interrupt, an event sooner, the ROM mapped).
static inline bool accessesMemory(const struct Inst* in) {
	uint8_t op = in->op;
	if (op == 0xCB) {
		return (in->cb & 7) == 6;
	}
	if (op >= 0x40 && op < 0xC0) {
		return (op & 7) == 6 || (op >= 0x70 && op < 0x78);
	}
	switch (op) {
	case 0x02: case 0x12: case 0x22: case 0x32: case 0x0A: case 0x1A: case 0x2A: case 0x3A:
	case 0x34: case 0x35: case 0x36: case 0x08:
	case 0xC1: case 0xD1: case 0xE1: case 0xF1: case 0xC5: case 0xD5: case 0xE5: case 0xF5:
	case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE:
		return (op & 0xC7) != 0xC6;
	case 0xE0: case 0xF0: case 0xE2: case 0xF2: case 0xEA: case 0xFA:
		return true;
	default:
		return false;
	}
}

static inline void decodeInst(struct Inst* in, uint16_t address, const uint8_t* bytes) {
	in->address = address;
	in->op = bytes[0];
	in->length = instLength(in->op);
	in->cb = in->op == 0xCB ? bytes[1] : 0;
	in->imm = in->length == 3 ? bytes[1] | bytes[2] << 8 : in->length == 2 ? bytes[1] : 0;
	in->patchable = false;
	in->poly = NULL;
}

#endif
