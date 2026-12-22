/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_GB_JIT_COMPILE_H
#define ARQULATORS_GB_JIT_COMPILE_H

// What the backends share of compiling a block and that doesn't depend on the host: which
// instructions are followed by a check, which flags are still wanted after each, and the M-cycles
// counted but not yet added to the cycle counter, and waiting loops. Included after the backend's
// struct Compiler (jit, gb, block, insts, count, M, careful, liveAfter, checkpoint, pending,
// idleLoads, idleLoadCount), as arqGBA's jit-compile.h is.

enum {
	F_Z = 1,
	F_N = 2,
	F_H = 4,
	F_C = 8,
	F_ALL = 15,
};

// LDH to or from high RAM, which is compiled inline: it can't reach an I/O register.
static bool hramAccess(const struct Inst* in) {
	return (in->op == 0xE0 || in->op == 0xF0) && !in->patchable && in->imm >= 0x80 && in->imm != 0xFF;
}

// Whether what follows the instruction can't be known when compiling: where it goes on, or what an
// access of its to an I/O register changed. A check follows it. A store to high RAM from code there
// can rewrite the instructions after it.
static bool isDynamic(const struct Inst* in) {
	bool const inlined = hramAccess(in) && !(in->op == 0xE0 && in->address >= 0xFF80);
	return isTerminator(in) || (accessesMemory(in) && !inlined);
}

static uint8_t flagReads(const struct Inst* in) {
	uint8_t op = in->op;
	if (op == 0xCB) {
		return (in->cb & 0xF0) == 0x10 ? F_C : 0;
	}
	if (op >= 0x80 && op < 0xC0) {
		return (op & 0xF8) == 0x88 || (op & 0xF8) == 0x98 ? F_C : 0;
	}
	switch (op) {
	case 0x17: case 0x1F: case 0x3F: case 0xCE: case 0xDE:
	case 0x30: case 0x38: case 0xD0: case 0xD8: case 0xD2: case 0xDA: case 0xD4: case 0xDC:
		return F_C;
	case 0x20: case 0x28: case 0xC0: case 0xC8: case 0xC2: case 0xCA: case 0xC4: case 0xCC:
		return F_Z;
	case 0x27:
		return F_N | F_H | F_C;
	case 0xF5:
		return F_ALL;
	default:
		return 0;
	}
}

static uint8_t flagWrites(const struct Inst* in) {
	uint8_t op = in->op;
	if (op == 0xCB) {
		return in->cb < 0x40 ? F_ALL : in->cb < 0x80 ? F_Z | F_N | F_H : 0;
	}
	if ((op >= 0x80 && op < 0xC0) || (op & 0xC7) == 0xC6) {
		return F_ALL;
	}
	if (op < 0x40 && ((op & 7) == 4 || (op & 7) == 5)) {
		return F_Z | F_N | F_H;
	}
	switch (op) {
	case 0x09: case 0x19: case 0x29: case 0x39: case 0x37: case 0x3F:
		return F_N | F_H | F_C;
	case 0x07: case 0x0F: case 0x17: case 0x1F: case 0xE8: case 0xF8: case 0xF1:
		return F_ALL;
	case 0x27:
		return F_Z | F_H | F_C;
	case 0x2F:
		return F_N | F_H;
	default:
		return 0;
	}
}

// Marks the instructions a check comes before, and works out the flags still wanted after each: at
// a check all of them, since the careful copy or the interpreter may go on from there.
static void analyze(struct Compiler* c) {
	for (int i = 0; i <= c->count; ++i) {
		// After EI and the instruction after it, the time compiled code counts up to has come
		// (gbJitHelperEi).
		// After an instruction compiled for each of its forms, whichever ran (emitPoly).
		c->checkpoint[i] = c->careful || i == 0 || isDynamic(&c->insts[i - 1]) || c->insts[i - 1].poly || (i >= 2 && c->insts[i - 2].op == 0xFB);
	}
	uint8_t live = F_ALL;
	for (int i = c->count - 1; i >= 0; --i) {
		if (c->checkpoint[i + 1]) {
			live = F_ALL;
		}
		c->liveAfter[i] = live;
		const struct Inst* in = &c->insts[i];
		uint8_t reads = flagReads(in);
		uint8_t writes = flagWrites(in);
		if (in->poly) {
			// By the time it runs it may hold a form it wasn't compiled for, which reads any of them.
			reads = F_ALL;
		}
		live = reads | (live & (uint8_t) ~writes);
	}
}

// At a check before instruction index: the dots from there to the start of the last instruction the
// check covers (up to the next check). If that start is at or past the next event, the interpreter
// would have stopped for the event somewhere among them, and the check fires.
static int ahead(const struct Compiler* c, int index) {
	int cycles = 0;
	for (int i = index; i + 1 < c->count && !c->checkpoint[i + 1]; ++i) {
		cycles += instCycles(&c->insts[i]);
	}
	return cycles * c->M;
}

static void resetPending(struct Compiler* c) {
	c->pending = 0;
}

// Counts M-cycles gone by.
static void pendAdd(struct Compiler* c, int cycles) {
	c->pending += cycles * c->M;
}

// Waiting loops, as arqGBA's jit-compile.h finds them (idleExit).

// Registers, a bit each, for what an instruction reads and writes.
enum {
	R_BIT_A = 1,
	R_BIT_B = 2,
	R_BIT_C = 4,
	R_BIT_D = 8,
	R_BIT_E = 16,
	R_BIT_H = 32,
	R_BIT_L = 64,
};

// Where a load in a waiting loop reads: an address in the instruction, or one in BC, DE, HL or
// FF00 plus C.
enum {
	IDLE_FIXED,
	IDLE_BC,
	IDLE_DE,
	IDLE_HL,
	IDLE_HIGH_C,
};

// The register of an instruction's three-bit field (B C D E H L (HL) A); 0 for (HL).
static uint8_t regBit(int field) {
	static const uint8_t bits[8] = { R_BIT_B, R_BIT_C, R_BIT_D, R_BIT_E, R_BIT_H, R_BIT_L, 0, R_BIT_A };
	return bits[field & 7];
}

// What an instruction of a waiting loop reads and writes, and where it loads from (*load: -1 for
// none). False for one that can't be in a waiting loop: a store, a stack or SP access, a jump, a
// change to IME, or a load that moves its pointer.
static bool idleInst(const struct Inst* in, uint8_t* reads, uint8_t* writes, int* load) {
	uint8_t op = in->op;
	*reads = 0;
	*writes = 0;
	*load = -1;
	static const uint8_t pairs[3] = { R_BIT_B | R_BIT_C, R_BIT_D | R_BIT_E, R_BIT_H | R_BIT_L };
	if (op == 0xCB) {
		int field = in->cb & 7;
		if (field == 6) {
			if ((in->cb >> 6) != 1) {
				return false;
			}
			*reads = pairs[2];
			*load = IDLE_HL;
			return true;
		}
		*reads = regBit(field);
		*writes = (in->cb >> 6) == 1 ? 0 : regBit(field);
		return true;
	}
	if (op >= 0x40 && op < 0x80) {
		int to = op >> 3 & 7, from = op & 7;
		if (to == 6) {
			return false;
		}
		*writes = regBit(to);
		if (from == 6) {
			*reads = pairs[2];
			*load = IDLE_HL;
		} else {
			*reads = regBit(from);
		}
		return true;
	}
	if (op >= 0x80 && op < 0xC0) {
		int from = op & 7;
		*reads = R_BIT_A | (from == 6 ? pairs[2] : regBit(from));
		*load = from == 6 ? IDLE_HL : -1;
		*writes = (op & 0xF8) == 0xB8 ? 0 : R_BIT_A;
		return true;
	}
	switch (op) {
	case 0x00:
	case 0x37: case 0x3F:
		return true;
	case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x3E:
		*writes = regBit(op >> 3);
		return true;
	case 0x04: case 0x05: case 0x0C: case 0x0D: case 0x14: case 0x15: case 0x1C: case 0x1D:
	case 0x24: case 0x25: case 0x2C: case 0x2D: case 0x3C: case 0x3D:
		*reads = *writes = regBit(op >> 3);
		return true;
	case 0x03: case 0x0B: case 0x13: case 0x1B: case 0x23: case 0x2B:
		*reads = *writes = pairs[op >> 4];
		return true;
	case 0x01: case 0x11: case 0x21:
		*writes = pairs[op >> 4];
		return true;
	case 0x09: case 0x19: case 0x29:
		*reads = pairs[2] | pairs[op >> 4];
		*writes = pairs[2];
		return true;
	case 0x07: case 0x0F: case 0x17: case 0x1F: case 0x27: case 0x2F:
		*reads = *writes = R_BIT_A;
		return true;
	case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE:
		*reads = R_BIT_A;
		*writes = op == 0xFE ? 0 : R_BIT_A;
		return true;
	case 0x0A:
		*reads = pairs[0];
		*writes = R_BIT_A;
		*load = IDLE_BC;
		return true;
	case 0x1A:
		*reads = pairs[1];
		*writes = R_BIT_A;
		*load = IDLE_DE;
		return true;
	case 0xF2:
		*reads = R_BIT_C;
		*writes = R_BIT_A;
		*load = IDLE_HIGH_C;
		return true;
	case 0xF0: case 0xFA:
		*writes = R_BIT_A;
		*load = IDLE_FIXED;
		return true;
	default:
		return false;
	}
}

// Where a jump goes, or -1 for an instruction that isn't a direct jump (JR, JP; not CALL).
static int32_t jumpTarget(const struct Inst* in) {
	switch (in->op) {
	case 0x18: case 0x20: case 0x28: case 0x30: case 0x38:
		return (uint16_t) (in->address + 2 + (int8_t) in->imm);
	case 0xC2: case 0xCA: case 0xD2: case 0xDA: case 0xC3:
		return in->imm;
	default:
		return -1;
	}
}

static bool unconditional(const struct Inst* in) {
	return in->op == 0x18 || in->op == 0xC3;
}

// Whether the instruction at address is a lone jump back to start.
static bool branchesBack(struct Compiler* c, uint16_t address, uint16_t start) {
	uint32_t key = gbJitLinkKey(c->jit, c->block, address);
	if (key == ~0u || (address & 0xFFF) > 0xFFD) {
		return false;
	}
	struct Inst in;
	decodeInst(&in, address, gbJitCodeAt(c->gb, key));
	return unconditional(&in) && jumpTarget(&in) == start;
}

// What a waiting loop may load from: work RAM and high RAM (EWRAM and IWRAM in arqGBA); and STAT and
// LY, checked as it runs against the PPU's next step (DISPSTAT and VCOUNT in arqGBA).
static bool idleFixedOk(uint16_t address) {
	return (address >= 0xC000 && address < 0xE000) || (address >= 0xFF80 && address < 0xFFFF);
}

// Finds a loop waiting on memory: it goes from the block's start round to it again, through the
// last instruction to the start or to a lone jump back there. It stores nothing, loads only from
// work RAM, high RAM, STAT or LY (at an address in the instruction, or through registers it
// never changes, checked as it runs), and each register and flag it reads is either set first that
// time round or never set. Each time round then goes like the one before, as long as no event comes.
// Returns where the way back leaves the block, or 0.
static uint32_t idleExit(struct Compiler* c) {
	const struct Inst* last = &c->insts[c->count - 1];
	uint16_t start = c->insts[0].address;
	c->idleLoadCount = 0;
	int32_t target = jumpTarget(last);
	// The MegaDuck has other registers where STAT and LY are.
	bool duck = c->gb->cart.mapper == GB_MEGADUCK;
	if (c->careful || c->block->polymorphic || c->block->patchable || target < 0) {
		return 0;
	}
	uint32_t exit;
	if (target == start || branchesBack(c, (uint16_t) target, start)) {
		exit = (uint32_t) target;
	} else if (!unconditional(last) && branchesBack(c, (uint16_t) (last->address + last->length), start)) {
		exit = last->address + last->length;
	} else {
		return 0;
	}
	uint8_t written = 0;
	uint8_t flagsWritten = 0;
	for (int i = 0; i < c->count - 1; ++i) {
		uint8_t reads, writes;
		int load;
		if (!idleInst(&c->insts[i], &reads, &writes, &load)) {
			return 0;
		}
		written |= writes;
		flagsWritten |= flagWrites(&c->insts[i]);
	}
	uint8_t set = 0;
	uint8_t flagsSet = 0;
	for (int i = 0; i < c->count; ++i) {
		const struct Inst* in = &c->insts[i];
		if (flagReads(in) & flagsWritten & ~flagsSet) {
			return 0;
		}
		if (i == c->count - 1) {
			break;
		}
		uint8_t reads, writes;
		int load;
		idleInst(in, &reads, &writes, &load);
		if (reads & written & ~set) {
			return 0;
		}
		if (load == IDLE_FIXED) {
			uint16_t address = in->op == 0xF0 ? 0xFF00 | in->imm : in->imm;
			if (!idleFixedOk(address)) {
				if ((address != 0xFF41 && address != 0xFF44) || duck || c->idleLoadCount == 4) {
					return 0;
				}
				c->idleLoads[c->idleLoadCount++] = (struct IdleLoad) { IDLE_FIXED, address };
			}
		} else if (load >= 0 && duck) {
			return 0;
		} else if (load >= 0) {
			// Through registers the loop never changes (reads & written is clear above only for
			// those set first, which would make the address change with what was loaded).
			static const uint8_t bases[5] = { 0, R_BIT_B | R_BIT_C, R_BIT_D | R_BIT_E, R_BIT_H | R_BIT_L, R_BIT_C };
			if ((bases[load] & written) || c->idleLoadCount == 4) {
				return 0;
			}
			c->idleLoads[c->idleLoadCount++] = (struct IdleLoad) { (uint8_t) load, 0 };
		}
		set |= writes;
		flagsSet |= flagWrites(in);
	}
	return exit;
}

#endif
