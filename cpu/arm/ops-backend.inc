/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
// The backend for hosts where no code can be made: blocks become rows of small operations, and one function in C runs them,
// each going straight on to the next. All else (finding blocks, linking them, dropping them when their memory is written,
// what is left to the interpreter) is as with the others, so it does what they do, to the instruction.
//
// The emulator includes this after <stddef.h>, <string.h> and its recompiler's own header, which has struct Block, struct JitEntry,
// struct JitIdle, struct JitLink, enum JitExit, jitSlot, jitAddSite and what of an instruction compiles (aluCompiles and the rest;
// arqPALM's src/t3/jit-compile.h was the first), and after defining:
//   OPS_NAME(x)                 the names of Init, Compile and PatchJump
//   OPS_MACHINE, OPS_JIT        the machine's type and its recompiler's. The machine has left, jitSite and jit; the recompiler
//                               code, codeStart, codeNext, siteCount, enter and core[]
//   OPS_CPU_TYPE, OPS_CPU(m)    its processor, with r[], cpsr and spsr
//   OPS_CORES, OPS_CORE(m)      how many tables of blocks there are, and the one in use
//   OPS_PAGE                    the type of a page last used, with tag (its address) and host (its memory less that)
//   OPS_ROW, OPS_ROWS(m)        the type of a pointer to those for the mode the processor is in, and that pointer
//   OPS_PLACE(rows, at, write)  the one an address belongs in
//   OPS_LOAD, OPS_STORE, OPS_PROBE, OPS_SYSTEM   the functions called when that isn't it, and for the system's instructions:
//                               a load's value with bit 32 set, or 0; whether a store was done; a page's memory less its
//                               address, or NULL; the code to go on at, or NULL
//
// The guest's registers stay in the CPU's struct. r15 there is free while a block runs: where an instruction reads it, an
// operation before puts in what it reads as, and one that writes it is followed by the jump

struct Op {
	const void* run;
	union {
		struct {
			uint8_t a, b, c;
			uint8_t count;   // instructions to take off those left
		};
		int32_t need;    // for one that is jumped to from another block: with fewer left than this, it runs; else what is after it
	};
	uint32_t imm;    // (for a jump: how far on it goes, in bytes)
};

// In enum AluOp's order
#define ALU_OPS(X) X(AND) X(EOR) X(SUB) X(RSB) X(ADD) X(ADC) X(SBC) X(RSC) X(TST) X(TEQ) X(CMP) X(CMN) X(ORR) X(MOV) X(BIC) X(MVN)
// The conditions, in their order
#define CONDITIONS(X) \
	X(EQ, !z) X(NE, z) X(CS, carry) X(CC, !carry) X(MI, (int32_t) n < 0) X(PL, (int32_t) n >= 0) X(VS, (int32_t) v < 0) X(VC, (int32_t) v >= 0) \
	X(HI, carry && z) X(LS, !carry || !z) X(GE, (int32_t) (n ^ v) >= 0) X(LT, (int32_t) (n ^ v) < 0) X(GT, z && (int32_t) (n ^ v) >= 0) X(LE, !z || (int32_t) (n ^ v) < 0)
// In enum MemKind's order: the loads and the stores, with the type in memory and whether the sign goes on
#define LOADS(X) X(LDR, uint32_t, 0) X(LDRH, uint16_t, 0) X(LDRB, uint8_t, 0) X(LDRSB, int8_t, 1) X(LDRSH, int16_t, 1)
#define STORES(X) X(STR, uint32_t) X(STRH, uint16_t) X(STRB, uint8_t)
#define OTHERS(X) \
	X(ENTER) X(GONE) X(JUMP) X(LOOK) X(LOOKED) X(FLUSH) X(DISPATCH) X(INTERWORK) X(BX) X(BAIL) X(SYSTEM) X(IDLE_NEW) X(IDLE) X(SKIP) X(SET) X(TO_THUMB) X(TO_ARM) \
	X(LSL) X(LSR) X(ASR) X(ROR) X(RRX) X(LSL_C) X(LSR_C) X(ASR_C) X(ROR_C) X(RRX_C) X(BY_REG) X(ROTATED) \
	X(MOV_LSL) X(MOV_LSR) X(MOV_ASR) X(MOV_LSL_S) X(MOV_LSR_S) X(MOV_ASR_S) X(ADD_LSL) \
	X(SET_SET) X(LSL_LSR) X(ADD_ADD) X(LDR_LDR) \
	X(OFFSET) X(OFFSET_M) X(LDR_AT) X(LDRD) X(STRD) X(SWP) X(LDM) X(STM) \
	X(MUL) X(MUL_S) X(MLA) X(MLA_S) X(MULL) X(SMUL) X(CLZ) X(MRS) X(MSR)

enum {
#define X(N) OP_##N, OP_##N##_S, OP_##N##_R, OP_##N##_RS, OP_##N##_M, OP_##N##_MS,
	ALU_OPS(X)
#undef X
#define X(N, passes) OP_SKIP_##N,
	CONDITIONS(X)
#undef X
#define X(N, passes) OP_B_##N,
	CONDITIONS(X)
#undef X
#define X(N, passes) OP_CMP_I_##N,
	CONDITIONS(X)
#undef X
#define X(N, passes) OP_CMP_R_##N,
	CONDITIONS(X)
#undef X
#define X(N, passes) OP_SUB_I_##N,
	CONDITIONS(X)
#undef X
#define X(N, ...) OP_##N##_I, OP_##N##_R, OP_##N##_A,
	LOADS(X)
	STORES(X)
#undef X
#define X(N) OP_OTHER_##N,
	OTHERS(X)
#undef X
	OPS
};
// What an operation on data takes second: a constant, a register, or what a shift before it left
enum { FORM_IMM = 0, FORM_REG = 2, FORM_SHIFTED = 4 };

enum { ALWAYS = INT32_MAX };   // (what to need, to run whatever is left)
enum { MULL_SIGNED = 1, MULL_ADDS = 2, MULL_FLAGS = 4 };

#define RELATIVE(op, by) ((const struct Op*) (const void*) ((const uint8_t*) (op) + (int32_t) (by)))

// Runs operations until they leave, and says why (enum JitExit). Without a machine it only tells where each kind is
#ifdef __clang__
#define RUNNER __attribute__((noinline))
#else
#define RUNNER __attribute__((noinline, noclone, optimize("no-gcse", "no-crossjumping")))   // (each operation keeps a jump of its own)
#endif
static RUNNER uint32_t opsRun(OPS_MACHINE* machine, const uint8_t* entry, const void* const** table) {
	static const void* const labels[OPS] = {
#define X(N) &&N##_I, &&N##_IS, &&N##_R, &&N##_RS, &&N##_M, &&N##_MS,
		ALU_OPS(X)
#undef X
#define X(N, passes) &&SKIP_##N,
		CONDITIONS(X)
#undef X
#define X(N, passes) &&B_##N,
		CONDITIONS(X)
#undef X
#define X(N, passes) &&CMP_I_##N,
		CONDITIONS(X)
#undef X
#define X(N, passes) &&CMP_R_##N,
		CONDITIONS(X)
#undef X
#define X(N, passes) &&SUB_I_##N,
		CONDITIONS(X)
#undef X
#define X(N, ...) &&N##_I, &&N##_R, &&N##_A,
		LOADS(X)
		STORES(X)
#undef X
#define X(N) &&OTHER_##N,
		OTHERS(X)
#undef X
	};
	if (!machine) {
		*table = labels;
		return 0;
	}
	OPS_CPU_TYPE* const cpu = OPS_CPU(machine);
	uint32_t* const r = cpu->r;
	int const core = OPS_CORE(machine);
	OPS_ROW rows = OPS_ROWS(machine);
	const struct Op* op = (const struct Op*) (const void*) entry;
	int32_t left = machine->left;
	// The flags: N and V in bit 31, Z when z is 0, the carry 0 or 1
	uint32_t n, z, carry, v;
	// What a shift left, with its carry; a load or store's address, and its base moved
	uint32_t m = 0, out = 0, address = 0, moved = 0;
	uint32_t key, why;

#define FLAGS_IN() (n = cpu->cpsr, z = ~cpu->cpsr & PSR_Z, carry = cpu->cpsr >> 29 & 1, v = cpu->cpsr << 3)
#define PACKED() ((n & PSR_N) | (uint32_t) !z << 30 | carry << 29 | (v >> 31) << 28)
#define FLAGS_OUT() (cpu->cpsr = (cpu->cpsr & 0x0fffffff) | PACKED())
#define GO() goto *op->run
#define NEXT() do { ++op; GO(); } while (0)
// To another block's first operation, which has nothing to do but when it can't all run (or isn't a block's)
#define ARRIVE() do { if (RARE(left < op->need)) { GO(); } NEXT(); } while (0)
#define RARE(x) __builtin_expect(!!(x), 0)
#define MISSES(page, at, size) RARE((page)->tag != ((at) & (0xfffff000u | ((size) - 1))))
	FLAGS_IN();
	GO();

	// Data processing: x and y, the result d
#define LOGICAL_FLAGS(CARRY) n = z = d; CARRY
#define ADD_FLAGS() n = z = d; v = ~(x ^ y) & (x ^ d)
#define SUB_FLAGS() n = z = d; v = (x ^ y) & (x ^ d)
#define DO_AND(S, CARRY) uint32_t const d = x & y; if (S) { LOGICAL_FLAGS(CARRY); } r[op->a] = d
#define DO_EOR(S, CARRY) uint32_t const d = x ^ y; if (S) { LOGICAL_FLAGS(CARRY); } r[op->a] = d
#define DO_ORR(S, CARRY) uint32_t const d = x | y; if (S) { LOGICAL_FLAGS(CARRY); } r[op->a] = d
#define DO_BIC(S, CARRY) uint32_t const d = x & ~y; if (S) { LOGICAL_FLAGS(CARRY); } r[op->a] = d
#define DO_MOV(S, CARRY) uint32_t const d = y; if (S) { LOGICAL_FLAGS(CARRY); } r[op->a] = d
#define DO_MVN(S, CARRY) uint32_t const d = ~y; if (S) { LOGICAL_FLAGS(CARRY); } r[op->a] = d
#define DO_TST(S, CARRY) uint32_t const d = x & y; LOGICAL_FLAGS(CARRY)
#define DO_TEQ(S, CARRY) uint32_t const d = x ^ y; LOGICAL_FLAGS(CARRY)
#define DO_ADD(S, CARRY) uint32_t const d = x + y; if (S) { ADD_FLAGS(); carry = d < x; } r[op->a] = d
#define DO_CMN(S, CARRY) uint32_t const d = x + y; ADD_FLAGS(); carry = d < x
#define DO_SUB(S, CARRY) uint32_t const d = x - y; if (S) { SUB_FLAGS(); carry = x >= y; } r[op->a] = d
#define DO_CMP(S, CARRY) uint32_t const d = x - y; SUB_FLAGS(); carry = x >= y
#define DO_RSB(S, CARRY) uint32_t const d = y - x; if (S) { n = z = d; v = (x ^ y) & (y ^ d); carry = y >= x; } r[op->a] = d
#define DO_ADC(S, CARRY) uint64_t const w = (uint64_t) x + y + carry; uint32_t const d = (uint32_t) w; if (S) { ADD_FLAGS(); carry = (uint32_t) (w >> 32); } r[op->a] = d
#define DO_SBC(S, CARRY) uint64_t const w = (uint64_t) x + (uint32_t) ~y + carry; uint32_t const d = (uint32_t) w; if (S) { SUB_FLAGS(); carry = (uint32_t) (w >> 32); } r[op->a] = d
#define DO_RSC(S, CARRY) uint64_t const w = (uint64_t) y + (uint32_t) ~x + carry; uint32_t const d = (uint32_t) w; if (S) { n = z = d; v = (x ^ y) & (y ^ d); carry = (uint32_t) (w >> 32); } r[op->a] = d
#define ALU(LABEL, DO, Y, S, CARRY) LABEL: { uint32_t const x = r[op->b], y = (Y); (void) x; DO(S, CARRY); NEXT(); }
#define X(N) \
	ALU(N##_I, DO_##N, op->imm, 0, ) \
	ALU(N##_IS, DO_##N, op->imm, 1, ) \
	ALU(N##_R, DO_##N, r[op->c], 0, ) \
	ALU(N##_RS, DO_##N, r[op->c], 1, ) \
	ALU(N##_M, DO_##N, m, 0, ) \
	ALU(N##_MS, DO_##N, m, 1, carry = out)
	ALU_OPS(X)
#undef X

	// A shift by a constant (1 to 31, or 32 as each has it), for the next operation
OTHER_LSL: m = r[op->c] << op->imm; NEXT();
OTHER_LSR: m = (uint32_t) ((uint64_t) r[op->c] >> op->imm); NEXT();
OTHER_ASR: m = (uint32_t) ((int64_t) (int32_t) r[op->c] >> op->imm); NEXT();
OTHER_ROR: m = r[op->c] >> op->imm | r[op->c] << (32 - op->imm); NEXT();
OTHER_RRX: m = r[op->c] >> 1 | carry << 31; NEXT();
OTHER_LSL_C: { uint32_t const y = r[op->c]; m = y << op->imm; out = y >> (32 - op->imm) & 1; NEXT(); }
OTHER_LSR_C: { uint32_t const y = r[op->c]; m = (uint32_t) ((uint64_t) y >> op->imm); out = y >> (op->imm - 1) & 1; NEXT(); }
OTHER_ASR_C: { uint32_t const y = r[op->c]; m = (uint32_t) ((int64_t) (int32_t) y >> op->imm); out = y >> (op->imm - 1) & 1; NEXT(); }
OTHER_ROR_C: { uint32_t const y = r[op->c]; m = y >> op->imm | y << (32 - op->imm); out = m >> 31; NEXT(); }
OTHER_RRX_C: { uint32_t const y = r[op->c]; m = y >> 1 | carry << 31; out = y & 1; NEXT(); }
OTHER_ROTATED: m = op->imm; out = op->imm >> 31; NEXT();
OTHER_BY_REG: {
	uint32_t const y = r[op->c], by = r[op->b] & 0xff;
	if (!by) {
		m = y;
		out = carry;
		NEXT();
	}
	switch (op->a) {
	case SHIFT_LSL:
		m = by < 32 ? y << by : 0;
		out = by <= 32 ? (uint32_t) ((uint64_t) y << by >> 32) & 1 : 0;
		break;
	case SHIFT_LSR:
		m = by < 32 ? y >> by : 0;
		out = by <= 32 ? y >> (by - 1) & 1 : 0;
		break;
	case SHIFT_ASR:
		m = (uint32_t) ((int32_t) y >> (by < 32 ? by : 31));
		out = (uint32_t) ((int32_t) y >> (by < 32 ? by - 1 : 31)) & 1;
		break;
	default:
		m = y >> (by & 31) | y << (-by & 31);
		out = m >> 31;
		break;
	}
	NEXT();
}
	// The commonest of them whole
OTHER_MOV_LSL: r[op->a] = r[op->c] << op->imm; NEXT();
OTHER_MOV_LSR: r[op->a] = (uint32_t) ((uint64_t) r[op->c] >> op->imm); NEXT();
OTHER_MOV_ASR: r[op->a] = (uint32_t) ((int64_t) (int32_t) r[op->c] >> op->imm); NEXT();
OTHER_MOV_LSL_S: { uint32_t const y = r[op->c]; carry = y >> (32 - op->imm) & 1; n = z = r[op->a] = y << op->imm; NEXT(); }
OTHER_MOV_LSR_S: { uint32_t const y = r[op->c]; carry = y >> (op->imm - 1) & 1; n = z = r[op->a] = (uint32_t) ((uint64_t) y >> op->imm); NEXT(); }
OTHER_MOV_ASR_S: { uint32_t const y = r[op->c]; carry = y >> (op->imm - 1) & 1; n = z = r[op->a] = (uint32_t) ((int64_t) (int32_t) y >> op->imm); NEXT(); }
OTHER_ADD_LSL: r[op->a] = r[op->b] + (r[op->c] << op->imm); NEXT();

	// The conditions: over what doesn't pass, and on to another block
#define X(N, passes) SKIP_##N: if (!(passes)) { op = RELATIVE(op, op->imm); GO(); } NEXT();
	CONDITIONS(X)
#undef X
OTHER_SKIP: op = RELATIVE(op, op->imm); GO();
	// (a jump always follows one that goes to another block)
#define BRANCH(passes) left -= op->count; if (!(passes)) { ++op; } op = RELATIVE(op, op->imm); ARRIVE();
#define X(N, passes) B_##N: BRANCH(passes)
	CONDITIONS(X)
#undef X
	// A comparison and the branch after it
#define X(N, passes) CMP_I_##N: { uint32_t const x = r[op->b], y = op->imm; DO_CMP(1, ); ++op; BRANCH(passes) }
	CONDITIONS(X)
#undef X
#define X(N, passes) CMP_R_##N: { uint32_t const x = r[op->b], y = r[op->c]; DO_CMP(1, ); ++op; BRANCH(passes) }
	CONDITIONS(X)
#undef X
#define X(N, passes) SUB_I_##N: { uint32_t const x = r[op->b], y = op->imm; DO_SUB(1, ); ++op; BRANCH(passes) }
	CONDITIONS(X)
#undef X

	// Loads and stores: from a page last used, else as C does it, else by the interpreter. What the instruction changes comes
	// after all that may leave
#define LOAD(TYPE, SIGNED, AT, DONE) { \
	uint32_t const at = (AT); \
	const OPS_PAGE* const page = OPS_PLACE(rows, at, 0); \
	uint32_t value; \
	if (MISSES(page, at, sizeof(TYPE))) { \
		uint64_t const got = OPS_LOAD(machine, at, sizeof(TYPE), SIGNED); \
		if (!(got >> 32)) { \
			goto OTHER_BAIL; \
		} \
		value = (uint32_t) got; \
	} else { \
		TYPE held; \
		memcpy(&held, page->host + at, sizeof(held)); \
		value = (uint32_t) held; \
	} \
	DONE; \
	NEXT(); \
}
#define STORE(TYPE, AT, DONE) { \
	uint32_t const at = (AT); \
	const OPS_PAGE* const page = OPS_PLACE(rows, at, 1); \
	TYPE const value = (TYPE) r[op->a]; \
	if (MISSES(page, at, sizeof(TYPE))) { \
		if (!OPS_STORE(machine, at, value, sizeof(TYPE))) { \
			goto OTHER_BAIL; \
		} \
	} else { \
		memcpy(page->host + at, &value, sizeof(value)); \
	} \
	DONE; \
	NEXT(); \
}
#define X(N, TYPE, SIGNED) \
	N##_I: LOAD(TYPE, SIGNED, r[op->b] + op->imm, r[op->a] = value) \
	N##_R: LOAD(TYPE, SIGNED, r[op->b] + (r[op->c] << op->imm), r[op->a] = value) \
	N##_A: LOAD(TYPE, SIGNED, address, r[op->b] = moved; r[op->a] = value)
	LOADS(X)
#undef X
#define X(N, TYPE) \
	N##_I: STORE(TYPE, r[op->b] + op->imm, ) \
	N##_R: STORE(TYPE, r[op->b] + (r[op->c] << op->imm), ) \
	N##_A: STORE(TYPE, address, r[op->b] = moved)
	STORES(X)
#undef X
	// Pairs that are often together
OTHER_SET_SET: r[op->a] = op->imm; ++op; r[op->a] = op->imm; NEXT();
OTHER_LSL_LSR: r[op->a] = r[op->c] << op->imm; ++op; r[op->a] = (uint32_t) ((uint64_t) r[op->c] >> op->imm); NEXT();
OTHER_ADD_ADD: r[op->a] = r[op->b] + op->imm; ++op; r[op->a] = r[op->b] + op->imm; NEXT();
OTHER_LDR_LDR: {
	uint32_t const at = r[op->b] + op->imm;
	const OPS_PAGE* const page = OPS_PLACE(rows, at, 0);
	if (MISSES(page, at, 4)) {
		goto LDR_I;
	}
	memcpy(&r[op->a], page->host + at, 4);
	++op;
	goto LDR_I;
}
OTHER_LDR_AT: LOAD(uint32_t, 0, op->imm, r[op->a] = value)
	// a: 1 for the address after the move, 2 for the base to be moved, 4 for down
OTHER_OFFSET: {
	uint32_t const base = r[op->b];
	uint32_t const to = base + op->imm;
	address = op->a & 1 ? to : base;
	moved = op->a & 2 ? to : base;
	NEXT();
}
OTHER_OFFSET_M: {
	uint32_t const base = r[op->b];
	uint32_t const to = op->a & 4 ? base - m : base + m;
	address = op->a & 1 ? to : base;
	moved = op->a & 2 ? to : base;
	NEXT();
}
OTHER_LDRD: {
	uint32_t const at = address & ~3u;
	uint64_t const low = OPS_LOAD(machine, at, 4, 0);
	uint64_t const high = low >> 32 ? OPS_LOAD(machine, at + 4, 4, 0) : 0;
	if (!(high >> 32)) {
		goto OTHER_BAIL;
	}
	r[op->b] = moved;
	r[op->a] = (uint32_t) low;
	r[op->a + 1] = (uint32_t) high;
	NEXT();
}
OTHER_STRD: {
	uint32_t const at = address & ~3u;
	if (!OPS_STORE(machine, at, r[op->a], 4) || !OPS_STORE(machine, at + 4, r[op->a + 1], 4)) {
		goto OTHER_BAIL;
	}
	r[op->b] = moved;
	NEXT();
}
OTHER_SWP: {
	uint32_t const at = r[op->b];
	uint64_t const was = OPS_LOAD(machine, at, op->imm, 0);
	if (!(was >> 32) || !OPS_STORE(machine, at, r[op->c], op->imm)) {
		goto OTHER_BAIL;
	}
	r[op->a] = (uint32_t) was;
	NEXT();
}
	// b the base; c and a the first word's place from it and where it ends up, in words; imm the registers, and bit 16 when
	// the base moves. (A block that isn't all in one page is the interpreter's)
#define WORDS(WRITE) \
	uint32_t const base = r[op->b], end = base + 4 * (uint32_t) (int32_t) (int8_t) op->a; \
	uint32_t const at = (base + 4 * (uint32_t) (int32_t) (int8_t) op->c) & ~3u; \
	uint32_t list = op->imm & 0xffff; \
	if ((at ^ (at + 4 * (uint32_t) __builtin_popcount(list) - 4)) >> 12) { \
		goto OTHER_BAIL; \
	} \
	const OPS_PAGE* const page = OPS_PLACE(rows, at, WRITE); \
	uint8_t* host = page->host; \
	if (MISSES(page, at, 1) && !(host = OPS_PROBE(machine, at, WRITE))) { \
		goto OTHER_BAIL; \
	} \
	host += at;
OTHER_LDM: {
	WORDS(0)
	do {
		memcpy(&r[__builtin_ctz(list)], host, 4);
		host += 4;
		list &= list - 1;
	} while (list);
	if (op->imm >> 16) {
		r[op->b] = end;
	}
	NEXT();
}
OTHER_STM: {
	WORDS(1)
	do {
		memcpy(host, &r[__builtin_ctz(list)], 4);
		host += 4;
		list &= list - 1;
	} while (list);
	if (op->imm >> 16) {
		r[op->b] = end;
	}
	NEXT();
}

	// Multiplies: r[b] is what is added
OTHER_MUL: r[op->a] = r[op->c] * r[op->imm]; NEXT();
OTHER_MUL_S: n = z = r[op->a] = r[op->c] * r[op->imm]; NEXT();
OTHER_MLA: r[op->a] = r[op->c] * r[op->imm] + r[op->b]; NEXT();
OTHER_MLA_S: n = z = r[op->a] = r[op->c] * r[op->imm] + r[op->b]; NEXT();
OTHER_MULL: {
	// a and b the low and the high word's register, imm the other factor's and MULL_...
	uint32_t const x = r[op->c], y = r[op->imm & 15], how = op->imm >> 4;
	uint64_t d = how & MULL_SIGNED ? (uint64_t) ((int64_t) (int32_t) x * (int32_t) y) : (uint64_t) x * y;
	if (how & MULL_ADDS) {
		d += (uint64_t) r[op->b] << 32 | r[op->a];
	}
	r[op->a] = (uint32_t) d;
	r[op->b] = (uint32_t) (d >> 32);
	if (how & MULL_FLAGS) {
		n = (uint32_t) (d >> 32);
		z = (uint32_t) d | n;
	}
	NEXT();
}
OTHER_SMUL: {
	// imm: the opcode's halves (bits 5 and 6), the operation (from 8) and the other factor (from 0)
	uint32_t const whole = r[op->c], other = r[op->imm & 15];
	int32_t const x = (int16_t) (op->imm & 0x20 ? whole >> 16 : whole), y = (int16_t) (op->imm & 0x40 ? other >> 16 : other);
	unsigned const which = op->imm >> 8;
	if (which == 0xa) {
		uint64_t const sum = ((uint64_t) r[op->a] << 32 | r[op->b]) + (uint64_t) (int64_t) (x * y);
		r[op->b] = (uint32_t) sum;
		r[op->a] = (uint32_t) (sum >> 32);
		NEXT();
	}
	uint32_t const product = which == 9 ? (uint32_t) (((int64_t) (int32_t) whole * y) >> 16) : (uint32_t) (x * y);
	if (which == 8 || (which == 9 && !(op->imm & 0x20))) {
		uint32_t const add = r[op->b], sum = product + add;
		cpu->cpsr |= (~(product ^ add) & (product ^ sum)) >> 31 << 27;
		r[op->a] = sum;
	} else {
		r[op->a] = product;
	}
	NEXT();
}
OTHER_CLZ: r[op->a] = r[op->c] ? (uint32_t) __builtin_clz(r[op->c]) : 32; NEXT();
OTHER_MRS:
	FLAGS_OUT();
	r[op->a] = op->b ? cpu->spsr : cpu->cpsr;
	NEXT();
OTHER_MSR: {
	uint32_t const value = op->b ? r[op->c] : op->imm;
	cpu->cpsr = (cpu->cpsr & 0x07ffffff) | (value & 0xf8000000u);
	FLAGS_IN();
	NEXT();
}

OTHER_SET: r[op->a] = op->imm; NEXT();
OTHER_TO_THUMB: cpu->cpsr |= PSR_T; NEXT();
OTHER_TO_ARM: cpu->cpsr &= ~PSR_T; NEXT();
OTHER_FLUSH: left -= op->count; NEXT();

	// A block's first: all of it runs, or, with fewer instructions left, none
OTHER_ENTER:
	if (left < op->need) {
		r[15] = op->imm;
		why = EXIT_REST;
		goto leave;
	}
	NEXT();
OTHER_JUMP:
	left -= op->count;
	op = RELATIVE(op, op->imm);
	ARRIVE();
	// (the first of a block that is no more)
OTHER_GONE:
	op = RELATIVE(op, op->imm);
	ARRIVE();
OTHER_LOOK:
	r[15] = op->imm;
OTHER_LOOKED:
	why = EXIT_LOOK;
	goto leave;
	// To the address in r15: in the instruction set of a, or in the one its bit 0 says
OTHER_DISPATCH:
	key = (r[15] & ~1u) | op->a;
	goto dispatch;
OTHER_BX: {
	uint32_t const to = r[op->c];
	if (op->b) {
		r[14] = op->imm;
	}
	r[15] = to;
}
OTHER_INTERWORK:
	key = r[15];
	cpu->cpsr = (cpu->cpsr & ~PSR_T) | (key & 1) << 5;
dispatch: {
	left -= op->count;
	const struct JitEntry* const to = &machine->jit->core[core].entries[jitSlot(key)];
	if (RARE(to->key != key)) {
		r[15] = (key & ~1u) + (key & 1 ? 2 : 4);
		why = EXIT_LOOK;
		goto leave;
	}
	op = (const struct Op*) (const void*) to->entry;
	ARRIVE();
}
	// An instruction of the system's, at imm
OTHER_SYSTEM: {
	machine->left = left;
	FLAGS_OUT();
	const uint8_t* const to = OPS_SYSTEM(machine, op->imm, op->count);
	if (!to) {
		goto OTHER_BAIL;
	}
	left = machine->left;
	rows = OPS_ROWS(machine);
	FLAGS_IN();
	op = (const struct Op*) (const void*) to;
	ARRIVE();
}
OTHER_BAIL:
	machine->jitSite = (uintptr_t) op;
	why = EXIT_SITE;
	goto leave;

	// A reading loop (struct JitIdle): come to anew, and gone round
OTHER_IDLE_NEW: machine->jit->core[core].blocks[op->imm].idle.valid = false; NEXT();
OTHER_IDLE: {
	struct Block* const block = &machine->jit->core[core].blocks[op->imm];
	struct JitIdle* const idle = &block->idle;
	uint32_t const flags = PACKED();
	uint32_t other = (idle->valid ? 0 : 1) | (idle->regs[16] ^ flags);
	for (uint32_t w = idle->written & 0x7fff; w; w &= w - 1) {
		int const i = __builtin_ctz(w);
		other |= idle->regs[i] ^ r[i];
		idle->regs[i] = r[i];
	}
	idle->regs[16] = flags;
	idle->valid = true;
	if (!other) {
		left %= block->count;
	}
	NEXT();
}

leave:
	machine->left = left;
	FLAGS_OUT();
	return why;
}

static const void* const* labels;

static uint32_t opsEnter(OPS_MACHINE* machine, const uint8_t* entry) { return opsRun(machine, entry, NULL); }

void OPS_NAME(PatchJump)(uint8_t* site, const void* target) {
	struct Op* const op = (struct Op*) (void*) site;
	if (op->run == labels[OP_OTHER_ENTER]) {
		op->run = labels[OP_OTHER_GONE];
		op->need = ALWAYS;
	}
	op->imm = (uint32_t) (int32_t) ((const uint8_t*) target - site);
}

bool OPS_NAME(Init)(OPS_JIT* jit) {
	opsRun(NULL, NULL, &labels);
	struct Op* const op = (struct Op*) (void*) jit->code;
	*op = (struct Op) { .run = labels[OP_OTHER_LOOKED], .need = ALWAYS };
	for (int core = 0; core < OPS_CORES; ++core) {
		jit->core[core].look = jit->code;
	}
	jit->enter = opsEnter;
	jit->codeStart = jit->code + 64;
	return true;
}

// Compiling a block.

struct Compiler {
	struct Op* p;
	struct Op* end;
	struct Op* first;   // the block's first after ENTER: from there on two can be joined
	OPS_JIT* jit;
	int core;
	struct Block* block;
	uint32_t index;
	// Instructions not yet taken off those left, the one being compiled with them
	int pending;
	bool live[MAX_INSTS];
	bool thumb;
	// Jumps to blocks not there yet: what each does until it is linked
	struct { struct Op* site; uint32_t r15; } looks[MAX_LINKS + 4];
	int lookCount;
	struct JitLink* links;
	int* linkCount;
};

// Two operations that one can do: the first is changed, and does the second, which stays where it is for what it says
static void join(struct Compiler* c, struct Op* second, int kind) {
	if (second <= c->first || c->p == c->end) {
		return;
	}
	struct Op* const op = second - 1;
	if (kind >= OP_B_EQ && kind < OP_B_EQ + COND_AL) {
		int const cond = kind - OP_B_EQ;
		op->run = op->run == labels[OP_CMP + 1] ? labels[OP_CMP_I_EQ + cond] : op->run == labels[OP_CMP + 1 + FORM_REG] ? labels[OP_CMP_R_EQ + cond] :
			op->run == labels[OP_SUB + 1] ? labels[OP_SUB_I_EQ + cond] : op->run;
	} else if (kind == OP_OTHER_SET && op->run == labels[OP_OTHER_SET]) {
		op->run = labels[OP_OTHER_SET_SET];
	} else if (kind == OP_OTHER_MOV_LSR && op->run == labels[OP_OTHER_MOV_LSL]) {
		op->run = labels[OP_OTHER_LSL_LSR];
	} else if (kind == OP_ADD && op->run == labels[OP_ADD]) {
		op->run = labels[OP_OTHER_ADD_ADD];
	} else if (kind == OP_LDR_I && op->run == labels[OP_LDR_I]) {
		op->run = labels[OP_OTHER_LDR_LDR];
	}
}

static struct Op* put(struct Compiler* c, int kind, unsigned a, unsigned b, unsigned rc, uint32_t imm) {
	struct Op* const op = c->p;
	*op = (struct Op) { .run = labels[kind], .a = (uint8_t) a, .b = (uint8_t) b, .c = (uint8_t) rc, .imm = imm };
	join(c, op, kind);
	if (c->p < c->end) {
		++c->p;
	}
	return op;
}

static struct Op* putCounted(struct Compiler* c, int kind, unsigned a, unsigned b, unsigned rc, uint32_t imm) {
	struct Op* const op = put(c, kind, a, b, rc, imm);
	op->count = (uint8_t) c->pending;
	return op;
}

// The same for one that may leave the instruction to the interpreter
static struct Op* putLeaving(struct Compiler* c, const struct Inst* in, int kind, unsigned a, unsigned b, unsigned rc, uint32_t imm) {
	jitAddSite(c->jit, (const uint8_t*) c->p, in->address, (unsigned) c->pending - 1);
	return put(c, kind, a, b, rc, imm);
}

static void flush(struct Compiler* c) {
	if (c->pending) {
		putCounted(c, OP_OTHER_FLUSH, 0, 0, 0, 0);
		c->pending = 0;
	}
}

static struct Op* condSkip(struct Compiler* c, int cond) {
	return cond == COND_AL ? NULL : put(c, cond == 0xf ? OP_OTHER_SKIP : OP_SKIP_EQ + cond, 0, 0, 0, 0);
}

static void patchHere(struct Compiler* c, struct Op* skip) {
	if (skip) {
		skip->imm = (uint32_t) ((const uint8_t*) c->p - (const uint8_t*) skip);
	}
}

// What r15 is to read as in the next operations
static void pcIs(struct Compiler* c, uint32_t value) { put(c, OP_OTHER_SET, 15, 0, 0, value); }

// A shift by a constant other than LSL by 0, into m
static void shift(struct Compiler* c, const struct Operand* o, bool carry) {
	int const by = carry ? OP_OTHER_LSL_C - OP_OTHER_LSL : 0;
	if (o->type == SHIFT_ROR && !o->amount) {
		put(c, OP_OTHER_RRX + by, 0, 0, o->rm, 0);
	} else {
		put(c, OP_OTHER_LSL + o->type + by, 0, 0, o->rm, o->amount ? o->amount : 32);
	}
}

static void compileAlu(struct Compiler* c, const struct Inst* in, bool flags) {
	const struct Operand* const o = &in->op2;
	if (isTest(in->op) && !flags) {
		return;   // (nobody looks at what it finds)
	}
	if (in->rd == 15) {
		flush(c);
	}
	struct Op* const skip = condSkip(c, in->cond);
	bool const one = in->op == ALU_MOV || in->op == ALU_MVN;
	if ((!one && in->rn == 15) || (!o->isImm && !o->byReg && o->rm == 15)) {
		pcIs(c, pcRead(in));
	}
	unsigned const n = one ? 0 : in->rn;
	int const kind = OP_AND + in->op * (OP_EOR - OP_AND) + flags;
	bool const logical = isLogical(in->op);
	if (o->isImm) {
		if (flags && logical && o->immRotated) {
			put(c, OP_OTHER_ROTATED, 0, 0, 0, o->imm);
			put(c, kind + FORM_SHIFTED, in->rd, n, 0, 0);
		} else {
			put(c, kind + FORM_IMM, in->rd, n, 0, o->imm);
		}
	} else if (o->byReg) {
		put(c, OP_OTHER_BY_REG, o->type, o->rs, o->rm, 0);
		put(c, kind + FORM_SHIFTED, in->rd, n, 0, 0);
	} else if (o->type == SHIFT_LSL && !o->amount) {
		put(c, kind + FORM_REG, in->rd, n, o->rm, 0);
	} else if (in->op == ALU_MOV && o->type != SHIFT_ROR) {
		put(c, (flags ? OP_OTHER_MOV_LSL_S : OP_OTHER_MOV_LSL) + o->type, in->rd, 0, o->rm, o->amount ? o->amount : 32);
	} else if (in->op == ALU_ADD && !flags && o->type == SHIFT_LSL) {
		put(c, OP_OTHER_ADD_LSL, in->rd, n, o->rm, o->amount);
	} else {
		shift(c, o, flags && logical);
		put(c, kind + FORM_SHIFTED, in->rd, n, 0, 0);
	}
	if (in->rd == 15) {
		putCounted(c, OP_OTHER_DISPATCH, c->thumb, 0, 0, 0);
	}
	patchHere(c, skip);
}

static void compileMem(struct Compiler* c, const struct Inst* in) {
	const struct Operand* const o = &in->op2;
	uint32_t const base = in->thumb ? pcRead(in) & ~3u : pcRead(in);
	struct Op* const skip = condSkip(c, in->cond);
	bool const jumps = in->load && in->rd == 15;
	int const kind = OP_LDR_I + 3 * memKind(in);
	bool const plain = in->pre && !in->writeback && in->size != 8;
	if (plain && in->load && in->rn == 15 && in->size == 4 && o->isImm) {
		// A constant beside the code: known now when it is in the ROM
		uint32_t const at = in->up ? base + o->imm : base - o->imm;
		uint32_t value;
		if (!jumps && !(at & 3) && c->block->page == PAGE_FIXED && !((at ^ in->address) >> 12)) {
			memcpy(&value, c->block->host + (at & 0xfff), 4);
			put(c, OP_OTHER_SET, in->rd, 0, 0, value);
		} else {
			putLeaving(c, in, OP_OTHER_LDR_AT, in->rd, 0, 0, at);
		}
	} else {
		if (in->rn == 15) {
			pcIs(c, base);
		} else if (!in->load && in->rd == 15) {
			pcIs(c, pcRead(in) + 4);
		}
		if (plain && o->isImm) {
			putLeaving(c, in, kind, in->rd, in->rn, 0, in->up ? o->imm : -o->imm);
		} else if (plain && in->up && o->type == SHIFT_LSL) {
			putLeaving(c, in, kind + 1, in->rd, in->rn, o->rm, o->amount);
		} else {
			unsigned const how = (in->pre ? 1 : 0) | (in->writeback ? 2 : 0) | (in->up ? 0 : 4);
			if (o->isImm) {
				put(c, OP_OTHER_OFFSET, how, in->rn, 0, in->up ? o->imm : -o->imm);
			} else {
				if (o->type == SHIFT_LSL && !o->amount) {
					put(c, OP_OTHER_LSL, 0, 0, o->rm, 0);
				} else {
					shift(c, o, false);
				}
				put(c, OP_OTHER_OFFSET_M, how, in->rn, 0, 0);
			}
			putLeaving(c, in, in->size == 8 ? (in->load ? OP_OTHER_LDRD : OP_OTHER_STRD) : kind + 2, in->rd, in->rn, 0, 0);
		}
	}
	if (jumps) {
		putCounted(c, OP_OTHER_INTERWORK, 0, 0, 0, 0);
	}
	patchHere(c, skip);
}

static void compileMultiple(struct Compiler* c, const struct Inst* in) {
	struct Op* const skip = condSkip(c, in->cond);
	if (!in->load && (in->list & 0x8000)) {
		pcIs(c, pcRead(in) + (in->thumb ? 2 : 4));
	}
	putLeaving(c, in, in->load ? OP_OTHER_LDM : OP_OTHER_STM, (unsigned) (transferEnd(in) / 4), in->rn, (unsigned) (transferStart(in) / 4), in->list | (uint32_t) in->writeback << 16);
	if (in->load && (in->list & 0x8000)) {
		putCounted(c, OP_OTHER_INTERWORK, 0, 0, 0, 0);
	}
	patchHere(c, skip);
}

static void compileMul(struct Compiler* c, const struct Inst* in, bool flags) {
	struct Op* const skip = condSkip(c, in->cond);
	unsigned const x = in->thumb ? in->rs : in->rm, y = in->thumb ? in->rd : in->rs;
	if (x == 15 || y == 15) {
		pcIs(c, pcRead(in));
	}
	put(c, (in->accumulate ? OP_OTHER_MLA : OP_OTHER_MUL) + flags, in->rd, in->rn, x, y);
	patchHere(c, skip);
}

static void compileMull(struct Compiler* c, const struct Inst* in, bool flags) {
	struct Op* const skip = condSkip(c, in->cond);
	if (in->rm == 15 || in->rs == 15) {
		pcIs(c, pcRead(in));
	}
	put(c, OP_OTHER_MULL, in->rd, in->rdHi, in->rm, in->rs | (uint32_t) ((in->signedMul ? MULL_SIGNED : 0) | (in->accumulate ? MULL_ADDS : 0) | (flags ? MULL_FLAGS : 0)) << 4);
	patchHere(c, skip);
}

// Goes on to the block at target: op, or a jump of its own
static void goOn(struct Compiler* c, struct Op* op, uint32_t target, bool thumb) {
	if (!op) {
		op = putCounted(c, OP_OTHER_JUMP, 0, 0, 0, 0);
	}
	c->pending = 0;
	c->looks[c->lookCount].site = op;
	c->looks[c->lookCount++].r15 = (target & ~1u) + (thumb ? 2 : 4);
	if (*c->linkCount < MAX_LINKS) {
		c->links[(*c->linkCount)++] = (struct JitLink) { .key = (target & ~1u) | thumb, .site = (uint8_t*) op };
	}
}

static void compileBranch(struct Compiler* c, const struct Inst* in, const struct Inst* bl1) {
	uint32_t const after = in->address + (in->thumb ? 2 : 4);
	bool const idle = in->kind == I_B && c->block->isIdle && !in->link && (in->target & ~1u) == (c->block->key & ~1u);
	if (in->kind == I_B && !in->link && !idle && in->cond < COND_AL) {
		goOn(c, putCounted(c, OP_B_EQ + in->cond, 0, 0, 0, 0), in->target, in->thumb);
		goOn(c, NULL, after, in->thumb);
		return;
	}
	if (in->cond != COND_AL || idle) {
		flush(c);
	}
	struct Op* const skip = condSkip(c, in->cond);
	if (in->kind == I_B) {
		if (in->link) {
			put(c, OP_OTHER_SET, 14, 0, 0, in->address + 4);
		}
		if (idle) {
			put(c, OP_OTHER_IDLE, 0, 0, 0, c->index);
			struct Op* const back = put(c, OP_OTHER_JUMP, 0, 0, 0, 0);
			back->imm = (uint32_t) (int32_t) (c->block->guard - (uint8_t*) back);
		} else {
			goOn(c, NULL, in->target, in->thumb);
		}
	} else if (in->kind == I_BLX) {
		put(c, OP_OTHER_SET, 14, 0, 0, in->address + 4);
		put(c, OP_OTHER_TO_THUMB, 0, 0, 0, 0);
		goOn(c, NULL, in->target, true);
	} else {
		// The second half of Thumb's BL or BLX: the target is known when the first half came just before
		bool const thumb = in->kind == I_BL2;
		if (!bl1) {
			put(c, OP_ADD + FORM_IMM, 15, 14, 0, in->target);
			if (!thumb) {
				put(c, OP_BIC + FORM_IMM, 15, 15, 0, 3);
			}
		}
		put(c, OP_OTHER_SET, 14, 0, 0, (in->address + 2) | 1);
		if (!thumb) {
			put(c, OP_OTHER_TO_ARM, 0, 0, 0, 0);
		}
		if (bl1) {
			goOn(c, NULL, thumb ? bl1->target + in->target : (bl1->target + in->target) & ~3u, thumb);
		} else {
			putCounted(c, OP_OTHER_DISPATCH, thumb, 0, 0, 0);
		}
	}
	if (skip) {
		patchHere(c, skip);
		goOn(c, NULL, after, in->thumb);
	}
}

static void compileBx(struct Compiler* c, const struct Inst* in) {
	if (in->cond != COND_AL) {
		flush(c);
	}
	struct Op* const skip = condSkip(c, in->cond);
	if (in->rm == 15) {
		struct Inst from = *in;
		from.address &= in->thumb ? ~3u : ~0u;   // (as step has it: BX PC goes to a whole word)
		pcIs(c, pcRead(&from));
	}
	putCounted(c, OP_OTHER_BX, 0, in->link, in->rm, in->thumb ? (in->address + 2) | 1 : in->address + 4);
	patchHere(c, skip);
}

// Whether it was compiled; else it is the interpreter's
static bool compileOne(struct Compiler* c, const struct Inst* in, bool flags) {
	struct Op* skip;
	switch (in->kind) {
	case I_ALU:
		if (!aluCompiles(in)) {
			return false;
		}
		compileAlu(c, in, flags && in->setFlags);
		return true;
	case I_MEM:
		if (!memCompiles(in) || (in->rn == 15 && in->rd == 15 && !in->load)) {
			return false;
		}
		compileMem(c, in);
		return true;
	case I_BLOCK:
		if (!blockCompiles(in)) {
			return false;
		}
		compileMultiple(c, in);
		return true;
	case I_BX:
		compileBx(c, in);
		return true;
	case I_MUL:
		if (!mulCompiles(in)) {
			return false;
		}
		compileMul(c, in, flags && in->setFlags);
		return true;
	case I_MULL:
		if (!mullCompiles(in)) {
			return false;
		}
		compileMull(c, in, flags && in->setFlags);
		return true;
	case I_SMUL:
		if (!smulCompiles(in)) {
			return false;
		}
		skip = condSkip(c, in->cond);
		put(c, OP_OTHER_SMUL, in->rd, in->rn, in->rm, in->rs | (in->opcode & 0x60) | (uint32_t) in->op << 8);
		break;
	case I_CLZ:
		if (in->rd == 15 || in->rm == 15) {
			return false;
		}
		skip = condSkip(c, in->cond);
		put(c, OP_OTHER_CLZ, in->rd, 0, in->rm, 0);
		break;
	case I_MRS:
		if (in->rd == 15) {
			return false;
		}
		skip = condSkip(c, in->cond);
		put(c, OP_OTHER_MRS, in->rd, in->spsr, 0, 0);
		break;
	case I_MSR:
		if (!msrCompiles(in)) {
			return false;
		}
		if (!(in->fieldMask & 0xf0000000u)) {
			return true;
		}
		skip = condSkip(c, in->cond);
		put(c, OP_OTHER_MSR, 0, !in->op2.isImm, in->op2.rm, in->op2.imm);
		break;
	case I_SWP:
		if (in->rd == 15 || in->rn == 15 || in->rm == 15) {
			return false;
		}
		skip = condSkip(c, in->cond);
		putLeaving(c, in, OP_OTHER_SWP, in->rd, in->rn, in->rm, in->size);
		break;
	case I_BL1:
		skip = condSkip(c, in->cond);
		put(c, OP_OTHER_SET, 14, 0, 0, in->target);
		break;
	case I_COPROC:
		return cacheOp(c->core, in);   // (nothing to do for the caches)
	case I_NOP:
		return true;
	default:
		return false;
	}
	patchHere(c, skip);
	return true;
}

bool OPS_NAME(Compile)(OPS_JIT* jit, int core, struct Block* block, const struct Inst* insts, struct JitLink* links, int* linkCount) {
	struct Compiler compiler = { .jit = jit, .core = core, .block = block, .links = links, .linkCount = linkCount, .thumb = block->key & 1 };
	struct Compiler* const c = &compiler;
	int const count = block->count;
	uint32_t const siteCount = jit->siteCount;
	uint32_t const r15 = (block->key & ~1u) + (c->thumb ? 2 : 4);
	c->p = (struct Op*) (void*) jit->codeNext;
	c->end = c->p + BLOCK_ROOM / sizeof(struct Op) - 1;
	c->index = (uint32_t) (block - jit->core[core].blocks);
	*linkCount = 0;
	block->entry = (uint8_t*) c->p;
	if (block->isIdle) {
		put(c, OP_OTHER_IDLE_NEW, 0, 0, 0, c->index)->need = ALWAYS;
	}
	block->guard = (uint8_t*) c->p;
	put(c, OP_OTHER_ENTER, 0, 0, 0, r15)->need = count;
	c->first = c->p;
	liveFlags(core, insts, count, c->live);
	bool ended = false;
	const struct Inst* bl1 = NULL;
	for (int i = 0; i < count && !ended; ++i) {
		const struct Inst* const in = &insts[i];
		++c->pending;
		if (in->kind == I_B || in->kind == I_BL2 || in->kind == I_BLX || in->kind == I_BLX2) {
			compileBranch(c, in, bl1 && bl1->cond == COND_AL ? bl1 : NULL);
			ended = true;
		} else if (!compileOne(c, in, c->live[i])) {
			if (systemCall(core, in)) {
				putLeaving(c, in, OP_OTHER_SYSTEM, 0, 0, 0, in->address)->count = (uint8_t) c->pending;
				ended = true;
			} else {
				struct Op* const skip = condSkip(c, in->cond);
				putLeaving(c, in, OP_OTHER_BAIL, 0, 0, 0, 0);
				patchHere(c, skip);
				ended = !skip;
			}
		}
		bl1 = in->kind == I_BL1 ? in : NULL;
	}
	if (!ended) {
		goOn(c, NULL, insts[count - 1].address + (c->thumb ? 2 : 4), c->thumb);
	}
	for (int i = 0; i < c->lookCount; ++i) {
		c->looks[i].site->imm = (uint32_t) ((const uint8_t*) c->p - (const uint8_t*) c->looks[i].site);
		put(c, OP_OTHER_LOOK, 0, 0, 0, c->looks[i].r15)->need = ALWAYS;
	}
	struct Op* const leave = put(c, OP_OTHER_LOOK, 0, 0, 0, r15);
	leave->need = ALWAYS;
	block->leave = (uint8_t*) leave;
	if (c->p == c->end) {
		jit->siteCount = siteCount;
		return false;
	}
	jit->codeNext = (uint8_t*) (((uintptr_t) c->p + 15) & ~(uintptr_t) 15);
	return true;
}
