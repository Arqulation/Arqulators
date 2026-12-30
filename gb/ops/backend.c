/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "../jit.h"

// The block interpreter: the recompiler with blocks compiled to rows of 16-byte operations that one C
// function runs, for hosts that let nobody make code to run. Everything outside the backend is the
// recompiler's, and the operations do just what the other backends' code does. As arqGBA's
// src/cpu/ops. Off unless a frontend asks for it (gbJitSetBlocks).
#if GB_JIT_BACKEND

#include "../jit-internal.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

// An operation: what runs it, and sixteen bytes in all on every CPU. Some are followed by slots that
// hold more of their operands.
union Op {
	struct {
		const void* run;
		uint8_t a, b;
		// The dots to count before it; a check's, the most it covers
		uint16_t cyc;
		union {
			uint32_t imm;
			// How far on another operation is, in bytes
			int32_t rel;
		};
	};
	uint32_t data[4];
	void* pointer;
	uint64_t align[2];
};
_Static_assert(sizeof(union Op) == 16, "operations are 16 bytes");

// The ALU's eight operations, and the eight shifts, in the opcodes' order
#define ALU_OPS(X) X(ADD) X(ADC) X(SUB) X(SBC) X(AND) X(XOR) X(OR) X(CP)
#define SHIFTS(X) X(RLC) X(RRC) X(RL) X(RR) X(SLA) X(SRA) X(SWAP) X(SRL)
// NZ, Z, NC, C
#define CONDITIONS(X) X(NZ, z) X(Z, !z) X(NC, !carry) X(C, carry)
// Where an access is: a register pair, an address, FF00 plus C, or worked out before it
#define PLACES(X) X(PAIR, PAIR(op->b)) X(FIXED, op->imm) X(HIGH_C, 0xFF00u | cpu->c) X(AT, at)
// Operations a check usually follows: each has a second form that makes that check itself, still there
// after it.
#define CHECKED(X) X(READ_INC) X(READ_DEC) X(WRITE_INC) X(WRITE_DEC) X(WRITE_HRAM) X(PUSH) X(PUSH_AF) X(POP) X(POP_AF) X(BIT_T)
// Operations that a condition usually follows, and the slots before it: each has forms for each
// condition that do the condition's operation too, which stays after it. COUNT is DEC rr, LD A,r and
// OR r on the pair's halves.
#define TESTS(X, ...) X(OR, 1, __VA_ARGS__) X(AND, 1, __VA_ARGS__) X(AND_IMM, 1, __VA_ARGS__) X(CP, 1, __VA_ARGS__) X(CP_IMM, 1, __VA_ARGS__) \
	X(INC, 1, __VA_ARGS__) X(DEC, 1, __VA_ARGS__) X(BIT, 1, __VA_ARGS__) X(COUNT, 3, __VA_ARGS__)
#define OTHERS(X) \
	X(XOR_WRITE_INC) X(XOR_WRITE_INC_CHECK) \
	X(MISS) X(WAIT) X(CHECK) X(HEAD) X(CAREFUL) X(LINK) X(JUMP) X(JUMP_CHECK) X(DISPATCH) X(LEAVE) X(MARK) X(IDLE) \
	X(MOVE) X(SET) X(SET_PAIR) X(SET_SP) X(SP_PAIR) X(SET_T) X(FROM_T) \
	X(READ_HRAM) X(READ_IO) X(WRITE_IO) X(READ_STAT) X(READ_LY) X(SP_LOW) X(SP_HIGH) \
	X(PUSH_IMM) X(RET) X(RETI) X(GO_HL) \
	X(INC) X(DEC) X(INC_T) X(DEC_T) X(INC_PAIR) X(DEC_PAIR) X(INC_SP) X(DEC_SP) X(STEP_BUG) \
	X(CLEAR_Z) X(BIT) X(RES) X(RES_T) X(SET_BIT) X(SET_BIT_T) \
	X(ADD_HL) X(ADD_HL_SP) X(ADD_SP) X(HL_SP) X(DAA) X(CPL) X(SCF) X(CCF) X(DI) X(EI) \
	X(PATCH_T) X(PATCH_PAIR) X(PATCH_SP) X(PATCH_AT) X(PATCH_HIGH) X(FORM_WORD) X(FORM)

enum {
#define X(N) OP_##N, OP_##N##_IMM, OP_##N##_T,
	ALU_OPS(X)
#undef X
#define X(N) OP_##N, OP_##N##_T,
	SHIFTS(X)
#undef X
#define X(N, passes) OP_SKIP_##N,
	CONDITIONS(X)
#undef X
	// (as it is, and to a check)
#define X(N, passes) OP_BRANCH_##N, OP_BRANCH_##N##_CHECK,
	CONDITIONS(X)
#undef X
	// A test with a condition's operation: a branch, a branch to a check, and a skip
#define TEST(T, slots, N) OP_##T##_BRANCH_##N, OP_##T##_BRANCH_##N##_CHECK, OP_##T##_SKIP_##N,
#define X(N, passes) TESTS(TEST, N)
	CONDITIONS(X)
#undef X
#undef TEST
	// To a register and to t; from a register and from t
#define X(N, where) OP_READ_##N, OP_READ_##N##_CHECK, OP_READ_##N##_T, OP_READ_##N##_T_CHECK, OP_WRITE_##N, OP_WRITE_##N##_CHECK, OP_WRITE_##N##_T, OP_WRITE_##N##_T_CHECK,
	PLACES(X)
#undef X
#define X(N) OP_##N, OP_##N##_CHECK,
	CHECKED(X)
#undef X
#define X(N) OP_##N,
	OTHERS(X)
#undef X
	OPS
};

#define RARE(x) __builtin_expect(!!(x), 0)
#define RELATIVE(op, by) ((const union Op*) (const void*) ((const uint8_t*) (op) + (int32_t) (by)))

// Registers are named by where they are in struct GBCpu; a pair by its high half, the low one after it.
#define REG(name) ((uint8_t) offsetof(struct GBCpu, name))
static const uint8_t registers[8] = { REG(b), REG(c), REG(d), REG(e), REG(h), REG(l), 0, REG(a) };
static const uint8_t pairs[3] = { REG(b), REG(d), REG(h) };
_Static_assert(offsetof(struct GBCpu, c) == offsetof(struct GBCpu, b) + 1 && offsetof(struct GBCpu, e) == offsetof(struct GBCpu, d) + 1 &&
               offsetof(struct GBCpu, l) == offsetof(struct GBCpu, h) + 1, "a pair's halves are together");

// An access that isn't to memory the CPU reaches straight, by one of jit.c's gbJitSlow functions.
// Returns the dots after it, counted from the time to stop at, which it can change.
static __attribute__((noinline)) int32_t slowAccess(struct GB* gb, const union Op* op, void (*access)(struct GB*, uint32_t), uint32_t argument, int32_t cyc) {
	// The operation after it says which instruction it's in, for what asks for the PC.
	gb->siteReturn = op + 1;
	gb->now = gb->jitLimit + (uint32_t) cyc;
	access(gb, argument);
	return (int32_t) (gb->now - gb->jitLimit);
}

// Whether STAT and LY can be read as they are: no event is due, nor the PPU's next step.
static inline bool ppuStill(const struct GB* gb, int32_t cyc) {
	uint32_t const now = gb->jitLimit + (uint32_t) cyc;
	return !gb->dma.active && (int32_t) (now - gb->nextEvent) < 0 && (!(gb->ppu.lcdc & 0x80) || (int32_t) (now - gb->ppu.nextAt) < 0);
}

// At a waiting loop's start: how many dots of times round to skip (the other backends' emitIdleSkip).
// op's slots are the loads to check.
static __attribute__((noinline)) int32_t idleSkip(struct GB* gb, const union Op* op, int32_t cyc) {
	const uint8_t* const r = (const uint8_t*) &gb->cpu;
	int32_t skipped = 0;
	int32_t const round = cyc - gb->idleCycles;
	bool same = gb->idleMark == op->imm && gb->eventRuns == gb->idleRuns && gb->jitLimit == gb->idleNext && !gb->dma.active && round > 0;
	int32_t left = ~cyc;
	for (int i = 0; same && i < op->a; ++i) {
		uint32_t const base = op[1 + i].data[0];
		if (base != IDLE_FIXED) {
			uint32_t const address = base == IDLE_HIGH_C ? 0xFF00u | gb->cpu.c : (uint32_t) r[pairs[base - IDLE_BC]] << 8 | r[pairs[base - IDLE_BC] + 1];
			if ((address >= 0xC000 && address < 0xE000) || (address >= 0xFF80 && address < 0xFFFF)) {
				continue;
			}
			if (address != 0xFF41 && address != 0xFF44) {
				same = false;
				break;
			}
		}
		if (gb->ppu.nextAt != gb->idleStable) {
			same = false;
			break;
		}
		if (gb->ppu.lcdc & 0x80) {
			int32_t const stable = (int32_t) (gb->ppu.nextAt - gb->jitLimit - (uint32_t) cyc) - 1;
			left = stable < left ? stable : left;
		}
	}
	if (same && left >= 0) {
		skipped = left / round * round;
	}
	gb->idleMark = 0;
	gb->idleCycles = cyc + skipped;
	gb->idleRuns = gb->eventRuns;
	gb->idleNext = gb->jitLimit;
	if (op->a) {
		gb->idleStable = gb->ppu.nextAt;
	}
	return skipped;
}

// (each operation keeps a jump of its own, which the CPU's branch predictor tells apart)
#ifdef __clang__
#define RUNNER __attribute__((noinline))
#else
#define RUNNER __attribute__((noinline, noclone, optimize("no-gcse", "no-crossjumping")))
#endif

// Runs operations from entry until they leave, and says why (enum ExitReason). Without a console it
// only tells where each kind is.
static RUNNER int opsRun(struct GB* gb, const union Op* op, const void* const** table) {
	static const void* const labels[OPS] = {
#define X(N) &&ALU_##N, &&ALU_##N##_IMM, &&ALU_##N##_T,
		ALU_OPS(X)
#undef X
#define X(N) &&SHIFT_##N, &&SHIFT_##N##_T,
		SHIFTS(X)
#undef X
#define X(N, passes) &&SKIP_##N,
		CONDITIONS(X)
#undef X
#define X(N, passes) &&BRANCH_##N, &&BRANCH_##N##_CHECK,
		CONDITIONS(X)
#undef X
#define TEST(T, slots, N) &&T##_BRANCH_##N, &&T##_BRANCH_##N##_CHECK, &&T##_SKIP_##N,
#define X(N, passes) TESTS(TEST, N)
		CONDITIONS(X)
#undef X
#undef TEST
#define X(N, where) &&READ_##N, &&READ_##N##_CHECK, &&READ_##N##_T, &&READ_##N##_T_CHECK, &&WRITE_##N, &&WRITE_##N##_CHECK, &&WRITE_##N##_T, &&WRITE_##N##_T_CHECK,
		PLACES(X)
#undef X
#define X(N) &&DO_##N, &&DO_##N##_CHECK,
		CHECKED(X)
#undef X
#define X(N) &&DO_##N,
		OTHERS(X)
#undef X
	};
	if (!gb) {
		*table = labels;
		return 0;
	}
	struct GBCpu* const cpu = &gb->cpu;
	uint8_t* const r = (uint8_t*) cpu;
	// Dots counted from the time to stop at
	int32_t cyc = (int32_t) (gb->now - gb->jitLimit);
	// The flags: Z when z is 0, H in bit 4 of half, the carry 0 or 1, N where F has it
	uint32_t z, half, carry, n;
	// A byte between memory and what's done with it; an address; a PC to go on at
	uint32_t t = 0, at = 0, pc = 0, word = 0;
	int reason;

#define FLAGS_IN() (z = ~cpu->f & 0x80u, n = cpu->f & 0x40u, half = cpu->f >> 1, carry = cpu->f >> 4 & 1u)
#define FLAGS() (uint8_t) ((uint32_t) !z << 7 | n | (half & 0x10) << 1 | carry << 4)
#define SPILL() (cpu->f = FLAGS(), gb->now = gb->jitLimit + (uint32_t) cyc)
#define FILL() do { cyc = (int32_t) (gb->now - gb->jitLimit); FLAGS_IN(); } while (0)
#define GO() goto *op->run
#define NEXT() do { ++op; GO(); } while (0)
	// Whether the last instruction a check covers starts before the time to stop at
#define CHECK() do { if (RARE(cyc + (int32_t) op->cyc >= 0)) { op = RELATIVE(op, op->rel); GO(); } } while (0)
#define NEXT_CHECK() do { ++op; CHECK(); NEXT(); } while (0)
#define BOTH(LABEL, WHAT) LABEL: WHAT; NEXT(); LABEL##_CHECK: WHAT; NEXT_CHECK();
#define PAIR(high) ((uint32_t) r[high] << 8 | r[(high) + 1])
#define PAIR_TO(high, value) do { uint32_t const to = value; r[high] = (uint8_t) (to >> 8); r[(high) + 1] = (uint8_t) to; } while (0)
	FLAGS_IN();
	GO();

	// The ALU, on A and y
#define ADDED(sum, minus) uint32_t const w = sum; half = x ^ y ^ w; carry = w >> 8 & 1; z = w & 0xFF; n = minus
#define DO_ALU_ADD ADDED(x + y, 0); cpu->a = (uint8_t) w
#define DO_ALU_ADC ADDED(x + y + carry, 0); cpu->a = (uint8_t) w
#define DO_ALU_SUB ADDED(x - y, 0x40); cpu->a = (uint8_t) w
#define DO_ALU_SBC ADDED(x - y - carry, 0x40); cpu->a = (uint8_t) w
#define DO_ALU_CP ADDED(x - y, 0x40)
#define LOGIC(result, h) z = result; half = h; carry = 0; n = 0; cpu->a = (uint8_t) z
#define DO_ALU_AND LOGIC(x & y, 0x10)
#define DO_ALU_XOR LOGIC(x ^ y, 0)
#define DO_ALU_OR LOGIC(x | y, 0)
#define X(N) \
	ALU_##N: { uint32_t const x = cpu->a, y = r[op->a]; DO_ALU_##N; } NEXT(); \
	ALU_##N##_IMM: { uint32_t const x = cpu->a, y = op->imm; DO_ALU_##N; } NEXT(); \
	ALU_##N##_T: { uint32_t const x = cpu->a, y = t; DO_ALU_##N; } NEXT();
	ALU_OPS(X)
#undef X

	// Shifts of the byte x
#define DO_SHIFT_RLC carry = x >> 7; x = (x << 1 | carry) & 0xFF
#define DO_SHIFT_RRC carry = x & 1; x = x >> 1 | carry << 7
#define DO_SHIFT_RL uint32_t const out = x >> 7; x = (x << 1 | carry) & 0xFF; carry = out
#define DO_SHIFT_RR uint32_t const out = x & 1; x = x >> 1 | carry << 7; carry = out
#define DO_SHIFT_SLA carry = x >> 7; x = x << 1 & 0xFF
#define DO_SHIFT_SRA carry = x & 1; x = x >> 1 | (x & 0x80)
#define DO_SHIFT_SWAP carry = 0; x = (x << 4 | x >> 4) & 0xFF
#define DO_SHIFT_SRL carry = x & 1; x >>= 1
#define X(N) \
	SHIFT_##N: { uint32_t x = r[op->a]; DO_SHIFT_##N; z = x; half = n = 0; r[op->a] = (uint8_t) x; } NEXT(); \
	SHIFT_##N##_T: { uint32_t x = t; DO_SHIFT_##N; z = x; half = n = 0; t = x; } NEXT();
	SHIFTS(X)
#undef X

	// A condition that fails goes past what it's on; a branch taken goes there, counting b more. The
	// instruction's own dots count either way.
#define SKIP(passes) cyc += op->cyc; if (passes) { NEXT(); } op = RELATIVE(op, op->rel); GO();
#define BRANCH(passes) cyc += op->cyc; if (passes) { cyc += op->b; op = RELATIVE(op, op->rel); GO(); } NEXT();
#define BRANCH_CHECK(passes) cyc += op->cyc; if (passes) { cyc += op->b; op = RELATIVE(op, op->rel); CHECK(); } NEXT();
#define STEPPED(OUT, IN, BY, FULL, MINUS) do { z = ((IN) + (BY)) & 0xFF; OUT = (uint8_t) z; half = (uint32_t) ((z & 15) == (FULL)) << 4; n = MINUS; } while (0)
#define TESTED(IN) (z = (IN) & op->b, half = 0x10, n = 0)
#define TEST_OR uint32_t const x = cpu->a, y = r[op->a]; DO_ALU_OR
#define TEST_AND uint32_t const x = cpu->a, y = r[op->a]; DO_ALU_AND
#define TEST_AND_IMM uint32_t const x = cpu->a, y = op->imm; DO_ALU_AND
#define TEST_CP uint32_t const x = cpu->a, y = r[op->a]; DO_ALU_CP
#define TEST_CP_IMM uint32_t const x = cpu->a, y = op->imm; DO_ALU_CP
#define TEST_INC STEPPED(r[op->a], r[op->a], 1u, 0, 0)
#define TEST_DEC STEPPED(r[op->a], r[op->a], -1u, 15, 0x40)
#define TEST_BIT TESTED(r[op->a])
#define TEST_COUNT uint32_t const left = PAIR(op->a) - 1; PAIR_TO(op->a, left); LOGIC((left >> 8 | left) & 0xFF, 0)
#define TEST(T, slots, N, passes) \
	T##_BRANCH_##N: { TEST_##T; } op += slots; BRANCH(passes) \
	T##_BRANCH_##N##_CHECK: { TEST_##T; } op += slots; BRANCH_CHECK(passes) \
	T##_SKIP_##N: { TEST_##T; } op += slots; SKIP(passes)
#define X(N, passes) \
	SKIP_##N: SKIP(passes) \
	BRANCH_##N: BRANCH(passes) \
	BRANCH_##N##_CHECK: BRANCH_CHECK(passes) \
	TESTS(TEST, N, passes)
	CONDITIONS(X)
#undef X
#undef TEST

	// Memory, as the interpreter's read8 and write8 go: a page the CPU reaches straight, high RAM, or C.
	// A byte compiled code was made from goes to gbWrite, which takes its blocks away.
#define READ(OUT, WHERE, SLOW) do { \
		uint32_t const from = WHERE; \
		const uint8_t* const page = gb->readMap[from >> 12]; \
		cyc += op->cyc; \
		if (page) { \
			OUT = page[from & 0xFFF]; \
		} else if (from - 0xFF80 < 0x7F) { \
			OUT = gb->hram[from - 0xFF80]; \
		} else { \
			cyc = slowAccess(gb, op, SLOW, from, cyc); \
			OUT = gb->jitByte; \
		} \
	} while (0)
#define WRITE(WHERE, WHAT) do { \
		uint32_t const to = WHERE; \
		uint8_t* const page = gb->jitWriteMap[to >> 12]; \
		cyc += op->cyc; \
		if (page && !gb->jitCodeMap[to >> 12][to & 0xFFF]) { \
			page[to & 0xFFF] = (uint8_t) (WHAT); \
		} else if (!page && to - 0xFF80 < 0x7F && !gb->jitCode[GB_SIZE_WRAM + to - 0xFF80]) { \
			gb->hram[to - 0xFF80] = (uint8_t) (WHAT); \
		} else { \
			gb->jitByte = (uint8_t) (WHAT); \
			cyc = slowAccess(gb, op, gbJitSlowWrite, to, cyc); \
		} \
	} while (0)
#define X(N, where) \
	BOTH(READ_##N, READ(r[op->a], where, gbJitSlowRead)) \
	BOTH(READ_##N##_T, READ(t, where, gbJitSlowRead)) \
	BOTH(WRITE_##N, WRITE(where, r[op->a])) \
	BOTH(WRITE_##N##_T, WRITE(where, t))
	PLACES(X)
#undef X
	// b: on the original Game Boy, for the OAM bug
	BOTH(DO_READ_INC, READ(cpu->a, PAIR(REG(h)), op->b ? gbJitSlowReadStep : gbJitSlowRead); PAIR_TO(REG(h), PAIR(REG(h)) + 1))
	BOTH(DO_READ_DEC, READ(cpu->a, PAIR(REG(h)), op->b ? gbJitSlowReadStep : gbJitSlowRead); PAIR_TO(REG(h), PAIR(REG(h)) - 1))
	BOTH(DO_WRITE_INC, WRITE(PAIR(REG(h)), cpu->a); PAIR_TO(REG(h), PAIR(REG(h)) + 1))
	BOTH(DO_WRITE_DEC, WRITE(PAIR(REG(h)), cpu->a); PAIR_TO(REG(h), PAIR(REG(h)) - 1))
#define XOR_WRITE_INC() do { { uint32_t const x = cpu->a, y = r[op->a]; DO_ALU_XOR; } ++op; WRITE(PAIR(REG(h)), cpu->a); PAIR_TO(REG(h), PAIR(REG(h)) + 1); } while (0)
	BOTH(DO_XOR_WRITE_INC, XOR_WRITE_INC())
DO_READ_HRAM:
	cpu->a = gb->hram[op->imm];
	NEXT();
#define WRITE_HIGH() do { \
		cyc += op->cyc; \
		if (RARE(gb->jitCode[GB_SIZE_WRAM + op->imm])) { \
			gb->jitByte = cpu->a; \
			cyc = slowAccess(gb, op, gbJitSlowWrite, 0xFF80 + op->imm, cyc); \
		} else { \
			gb->hram[op->imm] = cpu->a; \
		} \
	} while (0)
	BOTH(DO_WRITE_HRAM, WRITE_HIGH())
DO_READ_LY:
	if (ppuStill(gb, cyc + op->cyc)) {
		cyc += op->cyc;
		cpu->a = gb->ppu.ly;
		NEXT();
	}
	goto DO_READ_IO;
DO_READ_STAT:
	if (ppuStill(gb, cyc + op->cyc)) {
		cyc += op->cyc;
		cpu->a = (uint8_t) ((gb->ppu.stat & 0x78) | 0x80 | gb->ppu.coincidence << 2 | (gb->ppu.lcdc & 0x80 ? gb->ppu.mode : 0));
		NEXT();
	}
DO_READ_IO:
	cyc = slowAccess(gb, op, gbJitSlowRead, op->imm, cyc + op->cyc);
	cpu->a = gb->jitByte;
	NEXT();
DO_WRITE_IO:
	gb->jitByte = cpu->a;
	cyc = slowAccess(gb, op, gbJitSlowWrite, op->imm, cyc + op->cyc);
	NEXT();

	// The stack
#define PUSH(WHAT) do { \
		uint32_t const pushed = WHAT; \
		uint32_t const to = (cpu->sp - 2u) & 0xFFFF; \
		uint8_t* const page = gb->jitWriteMap[to >> 12]; \
		uint8_t* where = NULL; \
		cyc += op->cyc; \
		if (page) { \
			const uint8_t* const marks = &gb->jitCodeMap[to >> 12][to & 0xFFF]; \
			if ((to & 0xFFF) != 0xFFF && !(marks[0] | marks[1])) { \
				where = &page[to & 0xFFF]; \
			} \
		} else if (to - 0xFF80 < 0x7E && !(gb->jitCode[GB_SIZE_WRAM + to - 0xFF80] | gb->jitCode[GB_SIZE_WRAM + to - 0xFF7F])) { \
			where = &gb->hram[to - 0xFF80]; \
		} \
		if (where) { \
			where[0] = (uint8_t) pushed; \
			where[1] = (uint8_t) (pushed >> 8); \
			cpu->sp = (uint16_t) to; \
		} else { \
			cyc = slowAccess(gb, op, gbJitSlowPush, pushed, cyc); \
		} \
	} while (0)
#define POP(OUT) do { \
		uint32_t const from = cpu->sp; \
		const uint8_t* const page = gb->readMap[from >> 12]; \
		const uint8_t* const where = page ? ((from & 0xFFF) != 0xFFF ? &page[from & 0xFFF] : NULL) : from - 0xFF80 < 0x7E ? &gb->hram[from - 0xFF80] : NULL; \
		cyc += op->cyc; \
		if (where) { \
			OUT = where[0] | (uint32_t) where[1] << 8; \
			cpu->sp = (uint16_t) (from + 2); \
		} else { \
			cyc = slowAccess(gb, op, gbJitSlowPop, 0, cyc); \
			OUT = gb->jitWord; \
		} \
	} while (0)
	BOTH(DO_PUSH, PUSH(PAIR(op->a)))
	BOTH(DO_PUSH_AF, PUSH((uint32_t) cpu->a << 8 | FLAGS()))
DO_PUSH_IMM:
	PUSH(op->imm);
	NEXT();
	BOTH(DO_POP, POP(word); PAIR_TO(op->a, word))
	BOTH(DO_POP_AF, POP(word); cpu->a = (uint8_t) (word >> 8); cpu->f = word & 0xF0; FLAGS_IN())
	// imm: the dots after the pop
DO_RET:
	POP(pc);
	cyc += op->rel;
	goto dispatch;
	// A return with IME on; an interrupt already waiting is taken by the run loop.
DO_RETI:
	POP(pc);
	cyc += op->rel;
	cpu->ime = 1;
	if (gb->ie & gb->ifl & 0x1F) {
		gb->attention = true;
		goto DO_MISS;
	}
	goto dispatch;
DO_GO_HL:
	cyc += op->cyc;
	pc = PAIR(REG(h));
	goto dispatch;
DO_DISPATCH:
	cyc += op->cyc;
	pc = op->imm;
	// The block at pc, as memory is mapped now
dispatch: {
	uint32_t const page = gb->jitPageKey[pc >> 12];
	if (page != ~0u) {
		uint32_t const key = page | pc | (uint32_t) (gb->mcycle & 2) << 15;
		const struct LookupEntry* const entry = &gb->jitLookup[lookupHash(key)];
		if (entry->key == key) {
			op = entry->entry;
			GO();
		}
	}
}
DO_MISS:
	gb->exitPc = pc;
	reason = EXIT_LOOKUP;
	goto leave;

DO_WAIT:
	cyc += op->cyc;
	NEXT();
DO_JUMP:
	cyc += op->cyc;
	op = RELATIVE(op, op->rel);
	GO();
DO_JUMP_CHECK:
	cyc += op->cyc;
	op = RELATIVE(op, op->rel);
	CHECK();
	NEXT();
DO_CHECK:
	CHECK();
	NEXT();
DO_LEAVE:
	cyc += op->cyc;
	gb->exitPc = op->imm;
	reason = op->a;
	goto leave;
	// An idle loop's head: once events have run since the run loop last looked at it, it leaves for the
	// run loop to look again.
DO_HEAD:
	if (gb->eventRuns != gb->idleHeadRuns) {
		goto DO_LEAVE;
	}
	NEXT();
DO_MARK:
	gb->idleMark = op->imm;
	NEXT();
DO_IDLE:
	cyc += idleSkip(gb, op, cyc);
	// (the first instruction's check is after its slots)
	op += op->a;
	NEXT_CHECK();
DO_LINK: {
	struct Link* const link = op[1].pointer;
	gb->exitPc = keyPc(link->targetKey);
	gb->exitLink = link;
	reason = EXIT_LINK;
	goto leave;
}
	// What comes before an instruction runs (events, an interrupt taken), and the copy goes on, at rel,
	// if the CPU is still to run this instruction. The slots hold the block and the PC.
DO_CAREFUL: {
	SPILL();
	int const what = gbJitHelperCareful(gb, op[1].pointer, op[2].data[0]);
	FILL();
	if (what == CAREFUL_RUN) {
		op = RELATIVE(op, op->rel);
		GO();
	}
	if (what == CAREFUL_GOTO) {
		pc = cpu->pc;
		goto dispatch;
	}
	reason = EXIT_EXACT;
	goto leave;
}

	// Loads
DO_MOVE:
	r[op->a] = r[op->b];
	NEXT();
DO_SET:
	r[op->a] = (uint8_t) op->imm;
	NEXT();
DO_SET_PAIR:
	PAIR_TO(op->a, op->imm);
	NEXT();
DO_SET_SP:
	cpu->sp = (uint16_t) op->imm;
	NEXT();
DO_SP_PAIR:
	cpu->sp = (uint16_t) PAIR(op->a);
	NEXT();
DO_SET_T:
	t = op->imm;
	NEXT();
DO_FROM_T:
	r[op->a] = (uint8_t) t;
	NEXT();
DO_SP_LOW:
	t = cpu->sp & 0xFF;
	NEXT();
DO_SP_HIGH:
	t = cpu->sp >> 8;
	NEXT();

	// Steps by one. The byte ones keep the carry.
DO_INC:
	STEPPED(r[op->a], r[op->a], 1u, 0, 0);
	NEXT();
DO_DEC:
	STEPPED(r[op->a], r[op->a], -1u, 15, 0x40);
	NEXT();
DO_INC_T:
	STEPPED(t, t, 1u, 0, 0);
	NEXT();
DO_DEC_T:
	STEPPED(t, t, -1u, 15, 0x40);
	NEXT();
DO_INC_PAIR:
	PAIR_TO(op->a, PAIR(op->a) + 1);
	NEXT();
DO_DEC_PAIR:
	PAIR_TO(op->a, PAIR(op->a) - 1);
	NEXT();
DO_INC_SP:
	++cpu->sp;
	NEXT();
DO_DEC_SP:
	--cpu->sp;
	NEXT();
	// The original Game Boy's OAM bug, for a register in FE00-FEFF (b: SP), an M-cycle in: the dots
	// before it count only for this.
DO_STEP_BUG: {
	uint32_t const from = op->b ? cpu->sp : PAIR(op->a);
	if (RARE(from >> 8 == 0xFE)) {
		cyc = slowAccess(gb, op, gbJitSlowStep, from, cyc + op->cyc) - op->cyc;
	}
	NEXT();
}

DO_CLEAR_Z:
	z = 1;
	NEXT();
	// b: the bit
DO_BIT:
	TESTED(r[op->a]);
	NEXT();
	BOTH(DO_BIT_T, TESTED(t))
DO_RES:
	r[op->a] &= (uint8_t) ~op->b;
	NEXT();
DO_RES_T:
	t &= (uint8_t) ~op->b;
	NEXT();
DO_SET_BIT:
	r[op->a] |= op->b;
	NEXT();
DO_SET_BIT_T:
	t |= op->b;
	NEXT();

	// 16-bit sums: H from bit 11, C from bit 15; with SP and a signed byte, both from the low byte's
#define ADD_HL(WHAT) do { uint32_t const x = PAIR(REG(h)), y = WHAT, w = x + y; half = (x ^ y ^ w) >> 8; carry = w >> 16; n = 0; PAIR_TO(REG(h), w); } while (0)
#define SP_OFFSET(OUT) uint32_t const x = cpu->sp & 0xFF, y = op->imm & 0xFF, w = x + y; half = x ^ y ^ w; carry = w >> 8; n = 0; z = 1; \
	uint32_t const OUT = (cpu->sp + (uint32_t) (int8_t) op->imm) & 0xFFFF
DO_ADD_HL:
	ADD_HL(PAIR(op->a));
	NEXT();
DO_ADD_HL_SP:
	ADD_HL(cpu->sp);
	NEXT();
DO_ADD_SP: {
	SP_OFFSET(sum);
	cpu->sp = (uint16_t) sum;
	NEXT();
}
DO_HL_SP: {
	SP_OFFSET(sum);
	PAIR_TO(REG(h), sum);
	NEXT();
}
DO_DAA:
	SPILL();
	gbJitHelperDaa(gb);
	FILL();
	NEXT();
DO_CPL:
	cpu->a ^= 0xFF;
	half = 0x10;
	n = 0x40;
	NEXT();
DO_SCF:
	carry = 1;
	half = n = 0;
	NEXT();
DO_CCF:
	carry ^= 1;
	half = n = 0;
	NEXT();
DO_DI:
	cpu->ime = 0;
	cpu->imePending = 0;
	NEXT();
	// With what comes before the instruction after it, at imm, which takes b dots
DO_EI: {
	cyc += op->cyc;
	SPILL();
	int const leaves = gbJitHelperEi(gb, op->b);
	FILL();
	if (leaves) {
		gb->exitPc = op->imm;
		reason = EXIT_LOOKUP;
		goto leave;
	}
	NEXT();
}

	// Operands the game rewrites, read from work or high RAM as they run
#define BYTES ((const uint8_t*) gb + op->imm)
DO_PATCH_T:
	t = BYTES[0];
	NEXT();
DO_PATCH_PAIR:
	r[op->a + 1] = BYTES[0];
	r[op->a] = BYTES[1];
	NEXT();
DO_PATCH_SP:
	cpu->sp = (uint16_t) (BYTES[0] | BYTES[1] << 8);
	NEXT();
DO_PATCH_AT:
	at = BYTES[0] | (uint32_t) BYTES[1] << 8;
	NEXT();
DO_PATCH_HIGH:
	at = 0xFF00u | BYTES[0];
	NEXT();
	// An instruction the game keeps rewriting: goes to the operations for the form it holds.
DO_FORM_WORD:
	memcpy(&word, BYTES, 4);
	NEXT();
DO_FORM:
	if ((word & op[1].data[0]) == op->imm) {
		op = RELATIVE(op, op[1].data[1]);
		GO();
	}
	op += 2;
	GO();

leave:
	SPILL();
	return reason;
}

// Where opsRun has the code for each kind of operation; the same for every console.
static const void* const* opsTable;

// Compiling.

enum {
#define TEST(T, slots, unused) TEST_KIND_##T,
	TESTS(TEST, 0)
#undef TEST
	TEST_KINDS
};
static const uint8_t testSlots[TEST_KINDS] = {
#define TEST(T, slots, unused) slots,
	TESTS(TEST, 0)
#undef TEST
};

// The form of a test that does a branch on a condition; the branch to a check and the skip follow it.
static int testKind(int test, int condition) {
	return OP_OR_BRANCH_NZ + condition * (OP_OR_BRANCH_Z - OP_OR_BRANCH_NZ) + test * (OP_AND_BRANCH_NZ - OP_OR_BRANCH_NZ);
}

struct Stub {
	union Op* check;
	int pending;
	int index;
	uint8_t* resume;
};

struct Compiler {
	struct Jit* jit;
	struct GB* gb;
	struct Block* block;
	uint8_t* p;
	uint8_t* end;
	// The operation just emitted, if it has a form that makes the check after it, and that form
	union Op* unchecked;
	int checkedKind;
	// The same for one joined with the operation before it
	union Op* uncheckedJoined;
	// The last three operations, latest first, while they are together
	union Op* last;
	int kinds[3];
	// The last DEC rr
	union Op* countdown;
	// Written instead of memory past the end; the block is then compiled again elsewhere.
	union Op spare;
	struct Inst* insts;
	int count;
	int M;
	bool careful;
	uint8_t liveAfter[MAX_BLOCK_INSTS];
	bool checkpoint[MAX_BLOCK_INSTS + 1];
	int cur;
	int pending;
	struct Stub stubs[MAX_BLOCK_INSTS + 2];
	int stubCount;
	struct Link links[3 * MAX_BLOCK_INSTS + 16];
	int linkCount;
	uint32_t idleExit;
	struct IdleLoad idleLoads[4];
	int idleLoadCount;
};

#include "../jit-compile.h"
#include "../jit-layout.h"

// The next 16 bytes of the block, zeroed.
static union Op* slot(struct Compiler* c) {
	union Op* const op = c->p + sizeof(union Op) <= c->end ? (union Op*) (void*) c->p : &c->spare;
	memset(op, 0, sizeof(*op));
	c->p += sizeof(*op);
	return op;
}

static union Op* emit(struct Compiler* c, int kind, int a, int b, uint32_t imm) {
	union Op* const op = slot(c);
	op->run = opsTable[kind];
	c->unchecked = kind >= OP_READ_PAIR && kind <= OP_BIT_T ? op : NULL;
	c->checkedKind = kind + 1;
	bool const together = c->last && c->last + 1 == op;
	c->kinds[2] = together ? c->kinds[1] : -1;
	c->kinds[1] = together ? c->kinds[0] : -1;
	c->kinds[0] = kind;
	c->last = op;
	c->countdown = kind == OP_DEC_PAIR ? op : c->countdown;
	c->uncheckedJoined = NULL;
	if (kind == OP_WRITE_INC && c->kinds[1] == OP_XOR) {
		c->uncheckedJoined = op - 1;
		op[-1].run = opsTable[OP_XOR_WRITE_INC];
	}
	op->a = (uint8_t) a;
	op->b = (uint8_t) b;
	op->imm = imm;
	return op;
}

// The same, counting the dots so far first.
static union Op* emitTimed(struct Compiler* c, int kind, int a, int b, uint32_t imm) {
	union Op* const op = emit(c, kind, a, b, imm);
	op->cyc = (uint16_t) c->pending;
	resetPending(c);
	return op;
}

static int32_t distance(const union Op* op, const uint8_t* to) {
	return (int32_t) ((intptr_t) to - (intptr_t) op);
}

// Joins the condition just emitted (NZ, Z, NC, C) with the test before it, if there's one. Returns 0,
// or 1 and which test.
static int joinTest(struct Compiler* c, int condition, bool skip) {
	static const int16_t kinds[] = {
#define TEST(T, slots, unused) OP_##T,
#define OP_COUNT -2
		TESTS(TEST, 0)
#undef OP_COUNT
#undef TEST
	};
	union Op* const op = c->last;
	int test = 0;
	while (test < TEST_KINDS && kinds[test] != c->kinds[1]) {
		++test;
	}
	if (test == TEST_KINDS) {
		return 0;
	}
	if (c->kinds[1] == OP_OR && c->kinds[2] == OP_MOVE && c->countdown == op - 3) {
		int const pair = op[-3].a;
		int const moved = op[-2].b;
		if (op[-2].a == REG(a) && op[-1].a != moved && (moved == pair || moved == pair + 1) && (op[-1].a == pair || op[-1].a == pair + 1)) {
			test = TEST_KINDS - 1;
		}
	}
	(op - testSlots[test])->run = opsTable[testKind(test, condition) + (skip ? 2 : 0)];
	return 1 + test;
}

static void flushPending(struct Compiler* c) {
	if (c->pending) {
		emitTimed(c, OP_WAIT, 0, 0, 0);
	}
}

// A jump to the block with a key, from the operation about to be emitted: at first to what leaves for
// the run loop to link it.
static struct Link* linkHere(struct Compiler* c, uint32_t key) {
	struct Link* const link = &c->links[c->linkCount++];
	*link = (struct Link) { .site = c->p, .targetKey = key, .from = c->block };
	return link;
}

static bool goesRound(const struct Compiler* c, uint16_t target) {
	return c->idleExit && c->cur == c->count - 1 && target == c->idleExit;
}

// Goes on at a PC known when compiling: by a link where the block there is the same one whenever this
// block runs, otherwise looked up as it runs.
static void directBranch(struct Compiler* c, uint16_t target) {
	if (goesRound(c, target)) {
		emit(c, OP_MARK, 0, 0, c->block->key);
	}
	uint32_t const key = gbJitLinkKey(c->jit, c->block, target);
	if (key == ~0u) {
		emitTimed(c, OP_DISPATCH, 0, 0, target);
		return;
	}
	linkHere(c, key);
	emitTimed(c, OP_JUMP, 0, 0, 0);
}

// An access, with where it is noted for what asks for the PC.
static void access(struct Compiler* c, const struct Inst* in, int kind, int a, int b, uint32_t imm) {
	emitTimed(c, kind, a, b, imm);
	gbJitRecordSite(c->jit, c->p, (uint16_t) (in->address + in->length));
}

// Where in the console's state a patchable instruction's operand is; back is the bytes before it.
static uint32_t operandAt(const struct Compiler* c, const struct Inst* in, int back) {
	uint32_t const offset = c->block->ramOffset + (uint32_t) (in->address - c->block->pc) + 1 - (uint32_t) back;
	return (uint32_t) (offset >= GB_SIZE_WRAM ? offsetof(struct GB, hram) + (offset - GB_SIZE_WRAM) : offsetof(struct GB, wram) + offset);
}

static void emitPrefixed(struct Compiler* c, uint8_t cb, bool memory) {
	int const bit = cb >> 3 & 7;
	static const uint16_t kinds[3][2] = { { OP_BIT, OP_BIT_T }, { OP_RES, OP_RES_T }, { OP_SET_BIT, OP_SET_BIT_T } };
	int const reg = registers[cb & 7];
	if (cb < 0x40) {
		emit(c, OP_RLC + bit * (OP_RRC - OP_RLC) + memory, reg, 0, 0);
	} else {
		emit(c, kinds[(cb >> 6) - 1][memory], reg, 1 << bit, 0);
	}
}

// A conditional jump or call: what it does when taken follows, then finishes with what it does when not.
static union Op* beginCond(struct Compiler* c, uint8_t op) {
	int const condition = op >> 3 & 3;
	union Op* const skip = emitTimed(c, OP_SKIP_NZ + condition, 0, 0, 0);
	joinTest(c, condition, true);
	return skip;
}

static void elseCond(struct Compiler* c, const struct Inst* in, union Op* skip) {
	skip->rel = distance(skip, c->p);
	resetPending(c);
	directBranch(c, (uint16_t) (in->address + in->length));
}

static void condJump(struct Compiler* c, const struct Inst* in, uint16_t target) {
	uint32_t const key = gbJitLinkKey(c->jit, c->block, target);
	if (key != ~0u && !goesRound(c, target)) {
		linkHere(c, key);
		int const condition = in->op >> 3 & 3;
		union Op* const branch = emitTimed(c, OP_BRANCH_NZ + condition * (OP_BRANCH_Z - OP_BRANCH_NZ), 1 + condition, c->M, 0);
		branch->a |= (uint8_t) (joinTest(c, condition, false) << 4);
		directBranch(c, (uint16_t) (in->address + in->length));
		return;
	}
	union Op* const skip = beginCond(c, in->op);
	pendAdd(c, 1);
	directBranch(c, target);
	elseCond(c, in, skip);
}

static void emitBody(struct Compiler* c, const struct Inst* in) {
	uint8_t const op = in->op;
	uint16_t const next = (uint16_t) (in->address + in->length);
	enum { A = REG(a), HL = REG(h) };
	if (op >= 0x40 && op < 0x80) { // LD r,r'
		int const dst = op >> 3 & 7;
		int const src = op & 7;
		pendAdd(c, 1);
		if (src == 6) {
			access(c, in, OP_READ_PAIR, registers[dst], HL, 0);
			pendAdd(c, 1);
		} else if (dst == 6) {
			access(c, in, OP_WRITE_PAIR, registers[src], HL, 0);
			pendAdd(c, 1);
		} else if (dst != src) {
			emit(c, OP_MOVE, registers[dst], registers[src], 0);
		}
		return;
	}
	if (op >= 0x80 && op < 0xC0) { // ALU A,r
		int const src = op & 7;
		int const kind = OP_ADD + (op >> 3 & 7) * (OP_ADC - OP_ADD);
		pendAdd(c, 1);
		if (src == 6) {
			access(c, in, OP_READ_PAIR_T, 0, HL, 0);
			emit(c, kind + 2, 0, 0, 0);
			pendAdd(c, 1);
		} else {
			emit(c, kind, registers[src], 0, 0);
		}
		return;
	}
	switch (op) {
	case 0x00: // NOP
		pendAdd(c, 1);
		break;
	case 0x01: case 0x11: case 0x21: case 0x31: // LD rr,nn
		pendAdd(c, 3);
		if (in->patchable) {
			emit(c, op == 0x31 ? OP_PATCH_SP : OP_PATCH_PAIR, op == 0x31 ? 0 : pairs[op >> 4], 0, operandAt(c, in, 0));
		} else {
			emit(c, op == 0x31 ? OP_SET_SP : OP_SET_PAIR, op == 0x31 ? 0 : pairs[op >> 4], 0, in->imm);
		}
		break;
	case 0x02: case 0x12: // LD (BC),A and LD (DE),A
		pendAdd(c, 1);
		access(c, in, OP_WRITE_PAIR, A, pairs[op >> 4], 0);
		pendAdd(c, 1);
		break;
	case 0x22: case 0x32: // LD (HL+),A and LD (HL-),A
		pendAdd(c, 1);
		access(c, in, op == 0x22 ? OP_WRITE_INC : OP_WRITE_DEC, 0, 0, 0);
		pendAdd(c, 1);
		break;
	case 0x0A: case 0x1A: // LD A,(BC) and LD A,(DE)
		pendAdd(c, 1);
		access(c, in, OP_READ_PAIR, A, pairs[op >> 4], 0);
		pendAdd(c, 1);
		break;
	case 0x2A: case 0x3A: // LD A,(HL+) and LD A,(HL-)
		pendAdd(c, 1);
		access(c, in, op == 0x2A ? OP_READ_INC : OP_READ_DEC, 0, !gbColor(c->gb), 0);
		pendAdd(c, 1);
		break;
	case 0x03: case 0x13: case 0x23: case 0x33: // INC rr
	case 0x0B: case 0x1B: case 0x2B: case 0x3B: { // DEC rr
		bool const sp = op >> 4 == 3;
		int const pair = sp ? 0 : pairs[op >> 4];
		pendAdd(c, 1);
		if (!gbColor(c->gb)) {
			emit(c, OP_STEP_BUG, pair, sp, 0)->cyc = (uint16_t) c->pending;
			gbJitRecordSite(c->jit, c->p, next);
		}
		pendAdd(c, 1);
		emit(c, sp ? (op & 8 ? OP_DEC_SP : OP_INC_SP) : (op & 8 ? OP_DEC_PAIR : OP_INC_PAIR), pair, 0, 0);
		break;
	}
	case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x3C: // INC r
	case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x3D: // DEC r
		pendAdd(c, 1);
		emit(c, op & 1 ? OP_DEC : OP_INC, registers[op >> 3 & 7], 0, 0);
		break;
	case 0x34: case 0x35: // INC (HL) and DEC (HL)
		pendAdd(c, 1);
		access(c, in, OP_READ_PAIR_T, 0, HL, 0);
		pendAdd(c, 1);
		emit(c, op & 1 ? OP_DEC_T : OP_INC_T, 0, 0, 0);
		access(c, in, OP_WRITE_PAIR_T, 0, HL, 0);
		pendAdd(c, 1);
		break;
	case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x3E: // LD r,n
		pendAdd(c, 2);
		if (in->patchable) {
			emit(c, OP_PATCH_T, 0, 0, operandAt(c, in, 0));
			emit(c, OP_FROM_T, registers[op >> 3 & 7], 0, 0);
		} else {
			emit(c, OP_SET, registers[op >> 3 & 7], 0, in->imm);
		}
		break;
	case 0x36: // LD (HL),n
		pendAdd(c, 2);
		emit(c, in->patchable ? OP_PATCH_T : OP_SET_T, 0, 0, in->patchable ? operandAt(c, in, 0) : in->imm);
		access(c, in, OP_WRITE_PAIR_T, 0, HL, 0);
		pendAdd(c, 1);
		break;
	case 0x07: case 0x0F: case 0x17: case 0x1F: // RLCA, RRCA, RLA, RRA
		pendAdd(c, 1);
		emitPrefixed(c, op, false);
		emit(c, OP_CLEAR_Z, 0, 0, 0);
		break;
	case 0x08: // LD (nn),SP
		pendAdd(c, 3);
		emit(c, OP_SP_LOW, 0, 0, 0);
		access(c, in, OP_WRITE_FIXED_T, 0, 0, in->imm);
		pendAdd(c, 1);
		emit(c, OP_SP_HIGH, 0, 0, 0);
		access(c, in, OP_WRITE_FIXED_T, 0, 0, (uint16_t) (in->imm + 1));
		pendAdd(c, 1);
		break;
	case 0x09: case 0x19: case 0x29: case 0x39: // ADD HL,rr
		pendAdd(c, 2);
		emit(c, op == 0x39 ? OP_ADD_HL_SP : OP_ADD_HL, op == 0x39 ? 0 : pairs[op >> 4], 0, 0);
		break;
	case 0x18: // JR e
		pendAdd(c, 3);
		directBranch(c, (uint16_t) (next + (int8_t) in->imm));
		break;
	case 0x20: case 0x28: case 0x30: case 0x38: // JR cc,e
		pendAdd(c, 2);
		condJump(c, in, (uint16_t) (next + (int8_t) in->imm));
		break;
	case 0x27: // DAA
		pendAdd(c, 1);
		emit(c, OP_DAA, 0, 0, 0);
		break;
	case 0x2F: // CPL
		pendAdd(c, 1);
		emit(c, OP_CPL, 0, 0, 0);
		break;
	case 0x37: // SCF
		pendAdd(c, 1);
		emit(c, OP_SCF, 0, 0, 0);
		break;
	case 0x3F: // CCF
		pendAdd(c, 1);
		emit(c, OP_CCF, 0, 0, 0);
		break;
	case 0xC0: case 0xC8: case 0xD0: case 0xD8: { // RET cc
		pendAdd(c, 2);
		union Op* const skip = beginCond(c, op);
		access(c, in, OP_RET, 0, 0, (uint32_t) (3 * c->M));
		elseCond(c, in, skip);
		break;
	}
	case 0xC9: // RET
	case 0xD9: // RETI
		pendAdd(c, 1);
		access(c, in, op == 0xC9 ? OP_RET : OP_RETI, 0, 0, (uint32_t) (3 * c->M));
		break;
	case 0xC1: case 0xD1: case 0xE1: // POP rr
	case 0xF1: // POP AF
		pendAdd(c, 1);
		access(c, in, op == 0xF1 ? OP_POP_AF : OP_POP, op == 0xF1 ? 0 : pairs[op >> 4 & 3], 0, 0);
		pendAdd(c, 2);
		break;
	case 0xC5: case 0xD5: case 0xE5: // PUSH rr
	case 0xF5: // PUSH AF
		pendAdd(c, 2);
		access(c, in, op == 0xF5 ? OP_PUSH_AF : OP_PUSH, op == 0xF5 ? 0 : pairs[op >> 4 & 3], 0, 0);
		pendAdd(c, 2);
		break;
	case 0xC2: case 0xCA: case 0xD2: case 0xDA: // JP cc,nn
		pendAdd(c, 3);
		condJump(c, in, in->imm);
		break;
	case 0xC3: // JP nn
		pendAdd(c, 4);
		directBranch(c, in->imm);
		break;
	case 0xE9: // JP HL
		pendAdd(c, 1);
		emitTimed(c, OP_GO_HL, 0, 0, 0);
		break;
	case 0xC4: case 0xCC: case 0xD4: case 0xDC: { // CALL cc,nn
		pendAdd(c, 3);
		union Op* const skip = beginCond(c, op);
		pendAdd(c, 1);
		access(c, in, OP_PUSH_IMM, 0, 0, next);
		pendAdd(c, 2);
		directBranch(c, in->imm);
		elseCond(c, in, skip);
		break;
	}
	case 0xCD: // CALL nn
		pendAdd(c, 4);
		access(c, in, OP_PUSH_IMM, 0, 0, next);
		pendAdd(c, 2);
		directBranch(c, in->imm);
		break;
	case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF: // RST
		pendAdd(c, 2);
		access(c, in, OP_PUSH_IMM, 0, 0, next);
		pendAdd(c, 2);
		directBranch(c, op & 0x38);
		break;
	case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE: { // ALU A,n
		int const kind = OP_ADD + (op >> 3 & 7) * (OP_ADC - OP_ADD);
		pendAdd(c, 2);
		if (in->patchable) {
			emit(c, OP_PATCH_T, 0, 0, operandAt(c, in, 0));
			emit(c, kind + 2, 0, 0, 0);
		} else {
			emit(c, kind + 1, 0, 0, in->imm & 0xFF);
		}
		break;
	}
	case 0xCB:
		pendAdd(c, 2);
		if ((in->cb & 7) != 6) {
			emitPrefixed(c, in->cb, false);
			break;
		}
		access(c, in, OP_READ_PAIR_T, 0, HL, 0);
		pendAdd(c, 1);
		emitPrefixed(c, in->cb, true);
		if (in->cb >> 6 != 1) {
			access(c, in, OP_WRITE_PAIR_T, 0, HL, 0);
			pendAdd(c, 1);
		}
		break;
	case 0xE0: // LDH (n),A
		pendAdd(c, 2);
		if (in->patchable) {
			emit(c, OP_PATCH_HIGH, 0, 0, operandAt(c, in, 0));
			access(c, in, OP_WRITE_AT, A, 0, 0);
		} else if (hramAccess(in)) {
			access(c, in, OP_WRITE_HRAM, 0, 0, in->imm - 0x80u);
		} else {
			access(c, in, OP_WRITE_IO, 0, 0, 0xFF00u | in->imm);
		}
		pendAdd(c, 1);
		break;
	case 0xF0: // LDH A,(n)
		pendAdd(c, 2);
		if (in->patchable) {
			emit(c, OP_PATCH_HIGH, 0, 0, operandAt(c, in, 0));
			access(c, in, OP_READ_AT, A, 0, 0);
		} else if (hramAccess(in)) {
			emit(c, OP_READ_HRAM, 0, 0, in->imm - 0x80u);
		} else {
			// The MegaDuck has other registers where STAT and LY are.
			bool const duck = c->gb->cart.mapper == GB_MEGADUCK;
			access(c, in, in->imm == 0x41 && !duck ? OP_READ_STAT : in->imm == 0x44 && !duck ? OP_READ_LY : OP_READ_IO, 0, 0, 0xFF00u | in->imm);
		}
		pendAdd(c, 1);
		break;
	case 0xE2: // LD (C),A
	case 0xF2: // LD A,(C)
		pendAdd(c, 1);
		access(c, in, op == 0xE2 ? OP_WRITE_HIGH_C : OP_READ_HIGH_C, A, 0, 0);
		pendAdd(c, 1);
		break;
	case 0xEA: // LD (nn),A
	case 0xFA: // LD A,(nn)
		pendAdd(c, 3);
		if (in->patchable) {
			emit(c, OP_PATCH_AT, 0, 0, operandAt(c, in, 0));
			access(c, in, op == 0xEA ? OP_WRITE_AT : OP_READ_AT, A, 0, 0);
		} else {
			access(c, in, op == 0xEA ? OP_WRITE_FIXED : OP_READ_FIXED, A, 0, in->imm);
		}
		pendAdd(c, 1);
		break;
	case 0xE8: // ADD SP,e
		pendAdd(c, 4);
		emit(c, OP_ADD_SP, 0, 0, in->imm);
		break;
	case 0xF8: // LD HL,SP+e
		pendAdd(c, 3);
		emit(c, OP_HL_SP, 0, 0, in->imm);
		break;
	case 0xF9: // LD SP,HL
		pendAdd(c, 2);
		emit(c, OP_SP_PAIR, HL, 0, 0);
		break;
	case 0xFB: { // EI, with what comes before the instruction after it (gbJitHelperEi)
		const struct Inst* const after = &c->insts[c->cur + 1];
		pendAdd(c, 1);
		emitTimed(c, OP_EI, 0, instCycles(after) * c->M, after->address);
		break;
	}
	case 0xF3: // DI
		pendAdd(c, 1);
		emit(c, OP_DI, 0, 0, 0);
		break;
	default:
		// (jit.c ends a block before anything else.)
		abort();
	}
}

// An instruction the game keeps rewriting: runs the form it holds now, or leaves to compile a new one.
// Forms of other lengths each go on at their own next instruction; otherwise they meet again after it.
static void emitPoly(struct Compiler* c, const struct Inst* in) {
	const struct Poly* const poly = in->poly;
	flushPending(c);
	emit(c, OP_FORM_WORD, 0, 0, operandAt(c, in, 1));
	union Op* forms[MAX_FORMS];
	union Op* more[MAX_FORMS];
	for (int i = 0; i < poly->count; ++i) {
		forms[i] = emit(c, OP_FORM, 0, 0, poly->ops[i] & poly->masks[i]);
		more[i] = slot(c);
		more[i]->data[0] = poly->masks[i];
	}
	linkHere(c, (c->block->key & ~0xFFFFu) | in->address)->formMiss = true;
	emit(c, OP_JUMP, 0, 0, 0);
	union Op* joins[MAX_FORMS];
	int joinCount = 0;
	for (int i = 0; i < poly->count; ++i) {
		const struct Inst* const form = &poly->forms[i];
		more[i]->data[1] = (uint32_t) distance(forms[i], c->p);
		resetPending(c);
		if (jitStepOnly(form)) {
			emit(c, OP_LEAVE, EXIT_STEP, 0, in->address);
			continue;
		}
		emitBody(c, form);
		if (isTerminator(form)) {
			continue;
		}
		if (!poly->sameLength) {
			directBranch(c, (uint16_t) (form->address + form->length));
			continue;
		}
		joins[joinCount++] = emitTimed(c, OP_JUMP, 0, 0, 0);
	}
	for (int i = 0; i < joinCount; ++i) {
		joins[i]->rel = distance(joins[i], c->p);
	}
	resetPending(c);
}

static void emitInst(struct Compiler* c, int index) {
	const struct Inst* const in = &c->insts[index];
	c->cur = index;
	if (c->careful) {
		// Enters here between instructions, with nothing pending.
		c->block->entries[index] = c->p;
	}
	if (c->careful || c->checkpoint[index]) {
		if (c->uncheckedJoined) {
			c->uncheckedJoined->run = opsTable[OP_XOR_WRITE_INC_CHECK];
		}
		if (c->unchecked) {
			c->unchecked->run = opsTable[c->checkedKind];
		}
		union Op* const check = emit(c, OP_CHECK, 0, 0, 0);
		check->cyc = (uint16_t) (c->pending + (c->careful ? 0 : ahead(c, index)));
		c->stubs[c->stubCount++] = (struct Stub) { .check = check, .pending = c->pending, .index = index, .resume = c->p };
	}
	if (in->poly) {
		emitPoly(c, in);
	} else {
		emitBody(c, in);
	}
	if (c->careful) {
		flushPending(c);
	}
}

static bool compileInStretch(struct Jit* jit, struct Block* block, struct Inst* insts, int count) {
	struct Compiler c = {
		.jit = jit,
		.gb = jit->gb,
		.block = block,
		.insts = insts,
		.count = count,
		.M = keyFast(block->key) ? 2 : 4,
		.careful = block->careful,
		.p = block->careful ? jit->coldNext : jit->codeNext,
		.end = block->careful ? jit->coldEnd : jit->hotEnd,
	};
	resetPending(&c);
	analyze(&c);
	c.idleExit = idleExit(&c);

	block->entry = c.p;
	if (block->idleHead) {
		emit(&c, OP_HEAD, EXIT_LOOKUP, 0, insts[0].address);
	}
	if (c.idleExit) {
		emit(&c, OP_IDLE, c.idleLoadCount, 0, block->key);
		for (int i = 0; i < c.idleLoadCount; ++i) {
			slot(&c)->data[0] = c.idleLoads[i].base;
		}
	}
	for (int i = 0; i < count; ++i) {
		emitInst(&c, i);
	}
	const struct Inst* const last = &insts[count - 1];
	// A rewritten instruction's other forms go on past the one it held when compiled, unless each
	// went on by itself.
	if ((!isTerminator(last) || last->poly) && !(last->poly && !last->poly->sameLength)) {
		// The block ended before an instruction that is the interpreter's, at the end of the ROM's
		// 4 KiB, or at its longest.
		uint16_t const next = (uint16_t) (last->address + last->length);
		struct Inst after;
		uint32_t const key = gbJitLinkKey(jit, block, next);
		bool step = false;
		if (key != ~0u && (next & 0xFFF)) {
			decodeInst(&after, next, gbJitCodeAt(jit->gb, key));
			step = jitStepOnly(&after);
		}
		if (step) {
			emitTimed(&c, OP_LEAVE, EXIT_STEP, 0, next);
		} else {
			directBranch(&c, next);
		}
	}

	// Cold operations: the checks' ways out, and unlinked branches.
	uint8_t* const bodyEnd = c.p;
	if (c.p > c.end) {
		abandon(&c);
		return false;
	}
	if (!c.careful) {
		c.p = jit->coldNext;
		c.end = jit->coldEnd;
	}
	block->cold = c.careful ? block->entry : c.p;
	for (int i = 0; i < c.stubCount; ++i) {
		const struct Stub* const stub = &c.stubs[i];
		uint16_t const pc = insts[stub->index].address;
		stub->check->rel = distance(stub->check, c.p);
		if (block->careful) {
			union Op* const op = emit(&c, OP_CAREFUL, 0, 0, 0);
			op->rel = distance(op, stub->resume);
			slot(&c)->pointer = block;
			slot(&c)->data[0] = pc;
			continue;
		}
		// Continues in the careful copy from the same instruction, once there is one.
		struct Link* const link = linkHere(&c, block->key + (uint32_t) (pc - block->pc));
		link->careful = true;
		link->index = stub->index;
		emit(&c, OP_JUMP, 0, 0, 0)->cyc = (uint16_t) stub->pending;
	}
	block->outCount = c.linkCount;
	block->out = malloc((size_t) (c.linkCount ? c.linkCount : 1) * sizeof(*block->out));
	memcpy(block->out, c.links, (size_t) c.linkCount * sizeof(*block->out));
	for (int i = 0; i < block->outCount; ++i) {
		block->out[i].stub = c.p;
		emit(&c, OP_LINK, 0, 0, 0);
		slot(&c)->pointer = &block->out[i];
	}
	if (c.p > c.end) {
		abandon(&c);
		return false;
	}
	for (int i = 0; i < block->outCount; ++i) {
		union Op* const site = (union Op*) (void*) block->out[i].site;
		site->rel = distance(site, block->out[i].stub);
	}
	if (!c.careful) {
		jit->codeNext = bodyEnd;
	}
	jit->coldNext = c.p;
	return true;
}

// (a jump's a: 0, or 1 and its condition; with 1 and the test it's joined with in the high half)
static void backendPatchJump(uint8_t* site, const void* target) {
	union Op* const op = (union Op*) (void*) site;
	codeMemWrite();
	op->rel = distance(op, target);
	int const condition = (op->a & 15) - 1;
	int const test = (op->a >> 4) - 1;
	bool const check = ((const union Op*) target)->run == opsTable[OP_CHECK];
	op->run = opsTable[(condition >= 0 ? OP_BRANCH_NZ + condition * (OP_BRANCH_Z - OP_BRANCH_NZ) : OP_JUMP) + check];
	if (test >= 0) {
		(op - testSlots[test])->run = opsTable[testKind(test, condition) + check];
	}
	codeMemRun();
}

static int enter(struct GB* gb, void* entry) {
	return opsRun(gb, entry, NULL);
}

static bool backendInit(struct Jit* jit) {
	const void* const* table;
	opsRun(NULL, NULL, &table);
	opsTable = table;
	jit->enter = enter;
	union Op* const miss = (union Op*) (void*) jit->codeNext;
	memset(miss, 0, sizeof(*miss));
	miss->run = opsTable[OP_MISS];
	jit->lookupMiss = jit->codeNext;
	jit->codeNext += sizeof(*miss);
	return true;
}

const struct GbJitBackend gbOpsBackend = { backendInit, backendCompile, backendPatchJump, backendReset };

#endif
