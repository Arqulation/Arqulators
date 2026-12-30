/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * a64emit.h's operations as x86-64 code, so the recompilers written for AArch64 run on x86-64 as
 * they are. Code is counted in bytes. Each AArch64 register is an x86 register (A64X64_MAP, from the
 * file that includes this: x0-x2 in RDI, RSI, RDX for calls of C; x19-x29 only in registers C keeps)
 * or a slot in A64Slots, a data page before the code; R10 and R11 are scratch, RSP is SP. BL, BLR and
 * RET are CALL and RET (the code saving x30 around them as AArch64 needs is harmless); x30 as a
 * register (ADR, BR, loads and stores) is its slot. With A64X64_LINK defined, for code that uses the
 * x30 of a BL as a register, BL and BLR leave the return address there and RET goes to it: the stack
 * then holds only what the code itself pushes.
 *
 * Flags: compares, TST and ADDS/SUBS set x86's, and the conditions read them as AArch64 would (the
 * carry the other way round after a subtraction). Of the operations that leave AArch64's flags
 * alone, MOV, loads and stores, ADD/SUB of an immediate or an X register, CSEL, CSET and the
 * branches without a register test leave x86's alone too; the rest change them. With A64X64_CHECK defined, code that needs flags changed since
 * they were set stops the program as it's made. */
#ifndef X64A64_H
#define X64A64_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "a64logimm.h"
#include "codemem.h"
#include "x64/emit.h"

typedef uint8_t a64ins;

struct A64 {
	union {
		struct Emitter x;
		struct {
			uint8_t* start;
			uint8_t* p;    // next instruction
			uint8_t* end;  // the buffer's end
		};
	};
	bool full;
	bool addFlags;     // the flags are an addition's
	bool flags;        // (A64X64_CHECK) nothing has changed them since they were set
	uint8_t* brEnd;    // past the last BR, and its register
	int brReg;
};

enum { A64_EQ = 0, A64_NE, A64_HS, A64_LO, A64_MI, A64_PL, A64_VS, A64_VC, A64_HI, A64_LS, A64_GE, A64_LT, A64_GT, A64_LE, A64_AL };
enum { XZR = 31, WZR = 31, SP = 31 };
enum { X64_S0 = R10, X64_S1 = R11 };

static uint64_t* A64Slots;
static const int8_t A64X64Map[31] = A64X64_MAP;
// Where code goes once the buffer is full (the block is dropped; its branches are patched here).
static uint8_t A64Sink[1 << 16];

// The emitter, with room for one operation (else the sink).
static inline struct Emitter* X(struct A64* e)
{
	if (e->p + 128 > e->end) {
		if (e->end != A64Sink + sizeof(A64Sink)) {
			e->full = true;
		}
		e->p = A64Sink;
		e->end = A64Sink + sizeof(A64Sink);
	}
	return &e->x;
}

// [rip + target]: op... modrm disp32 (imm bytes of immediate after it).
static inline void x64Rip(struct A64* e, int width, const uint8_t* op, int n, int reg, const void* target, int imm)
{
	struct Emitter* x = X(e);
	if (width == 2) {
		e8(x, 0x66);
	}
	const int rex = (width == 8 ? 8 : 0) | (reg & 8 ? 4 : 0);
	if (rex) {
		e8(x, 0x40 | rex);
	}
	for (int i = 0; i < n; i++) {
		e8(x, op[i]);
	}
	e8(x, ((reg & 7) << 3) | 5);
	e32(x, (uint32_t) ((const uint8_t*) target - (x->p + 4 + imm)));
}

static inline void x64SlotLoad(struct A64* e, int h, int r)
{
	const uint8_t op = 0x8B;
	x64Rip(e, 8, &op, 1, h, &A64Slots[r], 0);
}

static inline void x64SlotStore(struct A64* e, int r, int h)
{
	const uint8_t op = 0x89;
	x64Rip(e, 8, &op, 1, h, &A64Slots[r], 0);
}

// The x86 register holding AArch64 register r (ZR: s, zeroed without touching the flags).
static inline int x64In(struct A64* e, int r, int s)
{
	if (r == 31) {
		xMovIKeepFlags(X(e), s, 0);
		return s;
	}
	if (A64X64Map[r] >= 0) {
		return A64X64Map[r];
	}
	x64SlotLoad(e, s, r);
	return s;
}

// The base of an address (31: SP).
static inline int x64Base(struct A64* e, int r, int s)
{
	return r == 31 ? RSP : x64In(e, r, s);
}

// Where a result for r is made, and its slot written after (a W result zero-extended, as x86 does).
static inline int x64Out(int r, int s)
{
	return r < 31 && A64X64Map[r] >= 0 ? A64X64Map[r] : s;
}

static inline void x64Put(struct A64* e, int r, int h)
{
	if (r < 31 && A64X64Map[r] < 0) {
		x64SlotStore(e, r, h);
	}
}

// The flags as an operation leaves them: set, by an addition or not, or changed by the way.
static inline void x64Flags(struct A64* e, bool add)
{
	e->addFlags = add;
	e->flags = true;
}

static inline void x64NoFlags(struct A64* e)
{
	e->flags = false;
}

static inline void x64NeedFlags(const struct A64* e)
{
#ifdef A64X64_CHECK
	if (!e->flags) {
		fprintf(stderr, "x64a64.h: flags used that aren't there any more\n");
		abort();
	}
#else
	(void) e;
#endif
}

static inline int x64Cc(const struct A64* e, int cond)
{
	x64NeedFlags(e);
	static const int8_t sub[] = { CC_E, CC_NE, CC_AE, CC_B, CC_S, CC_NS, CC_O, CC_NO, CC_A, CC_BE, CC_GE, CC_L, CC_G, CC_LE };
	if (e->addFlags && (cond == A64_HS || cond == A64_LO)) {
		return cond == A64_HS ? CC_B : CC_AE;
	}
#ifdef A64X64_CHECK
	if (e->addFlags && (cond == A64_HI || cond == A64_LS)) {
		fprintf(stderr, "x64a64.h: higher, or lower or same, after an addition (x86 hasn't one)\n");
		abort();
	}
#endif
	return sub[cond];
}

// ---- Moves and constants
static inline void a64_mov_w_imm(struct A64* e, int rd, uint32_t v)
{
	const int h = x64Out(rd, X64_S0);
	xMovIKeepFlags(X(e), h, v);
	x64Put(e, rd, h);
}

static inline void a64_mov_w_imm32(struct A64* e, int rd, uint32_t v) { a64_mov_w_imm(e, rd, v); }
static inline void a64_movz_w(struct A64* e, int rd, uint32_t imm16, int hw) { a64_mov_w_imm(e, rd, (imm16 & 0xFFFF) << (hw * 16)); }
static inline void a64_movn_w(struct A64* e, int rd, uint32_t imm16, int hw) { a64_mov_w_imm(e, rd, ~((imm16 & 0xFFFF) << (hw * 16))); }

static inline void a64_mov_x_imm(struct A64* e, int rd, uint64_t v)
{
	const int h = x64Out(rd, X64_S0);
	if (v >> 32) {
		xMovI64(X(e), h, v);
	} else {
		xMovIKeepFlags(X(e), h, (uint32_t) v);
	}
	x64Put(e, rd, h);
}

static inline void x64Mov(struct A64* e, int width, int rd, int rm)
{
	const int s = x64In(e, rm, X64_S0);
	const int h = x64Out(rd, X64_S0);
	if (width == 4 || h != s) {
		emitOp1(X(e), width, 0x89, s, R(h));
	}
	x64Put(e, rd, h);
}

static inline void a64_mov_w(struct A64* e, int rd, int rm) { x64Mov(e, 4, rd, rm); }
static inline void a64_mov_x(struct A64* e, int rd, int rm) { x64Mov(e, 8, rd, rm); }

// ---- Arithmetic and logic
// rd = rn alu rm (rm < 0: the immediate imm).
static inline void x64Alu(struct A64* e, int alu, int width, int rd, int rn, int rm, int32_t imm)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	const int m = rm >= 0 ? x64In(e, rm, X64_S1) : -1;
	const int d = x64Out(rd, X64_S0);
	// (Made in S0 when the destination is rm's register: MOV after the operation keeps its flags.)
	const int t = m >= 0 && d == m && d != n ? X64_S0 : d;
	if (width == 4 || t != n) {
		emitOp1(X(e), width, 0x89, n, R(t));
	}
	if (m >= 0) {
		xAluRR(X(e), alu, width, R(t), m);
	} else {
		xAluI(X(e), alu, width, R(t), imm);
	}
	if (t != d) {
		emitOp1(X(e), width, 0x89, t, R(d));
	}
	x64Put(e, rd, d);
}

// rd = rn + rm << sh or rn + imm, by LEA (the flags kept).
static inline void x64Lea(struct A64* e, int width, int rd, int rn, int rm, int sh, int32_t imm)
{
	const int n = x64Base(e, rn, X64_S0);
	const int h = rd == 31 ? RSP : x64Out(rd, X64_S0);
	if (rm < 0) {
		xLea(X(e), width, h, M(n, imm));
	} else {
		const int m = x64In(e, rm, X64_S1);
		xLea(X(e), width, h, MI(n, m, 1 << sh, 0));
	}
	x64Put(e, rd, h);
}

static inline void a64_add_w_imm(struct A64* e, int rd, int rn, uint32_t imm12) { x64Lea(e, 4, rd, rn, -1, 0, (int32_t) imm12); }
static inline void a64_sub_w_imm(struct A64* e, int rd, int rn, uint32_t imm12) { x64Lea(e, 4, rd, rn, -1, 0, -(int32_t) imm12); }
static inline void a64_add_x_imm(struct A64* e, int rd, int rn, uint32_t imm12) { x64Lea(e, 8, rd, rn, -1, 0, (int32_t) imm12); }
static inline void a64_sub_x_imm(struct A64* e, int rd, int rn, uint32_t imm12) { x64Lea(e, 8, rd, rn, -1, 0, -(int32_t) imm12); }
static inline void a64_add_w(struct A64* e, int rd, int rn, int rm) { x64Lea(e, 4, rd, rn, rm, 0, 0); }
static inline void a64_add_x(struct A64* e, int rd, int rn, int rm) { x64Lea(e, 8, rd, rn, rm, 0, 0); }

static inline void a64_add_x_lsl(struct A64* e, int rd, int rn, int rm, int sh)
{
	if (sh <= 3) {
		x64Lea(e, 8, rd, rn, rm, sh, 0);
		return;
	}
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	const int m = x64In(e, rm, X64_S1);
	emitOp1(X(e), 8, 0x89, m, R(X64_S1));
	xShiftI(X(e), X_SHL, 8, R(X64_S1), sh);
	const int h = x64Out(rd, X64_S0);
	xLea(X(e), 8, h, MI(n, X64_S1, 1, 0));
	x64Put(e, rd, h);
}

static inline void a64_adds_w_imm(struct A64* e, int rd, int rn, uint32_t imm12) { x64Alu(e, X_ADD, 4, rd, rn, -1, (int32_t) imm12); x64Flags(e, true); }
static inline void a64_subs_w_imm(struct A64* e, int rd, int rn, uint32_t imm12) { x64Alu(e, X_SUB, 4, rd, rn, -1, (int32_t) imm12); x64Flags(e, false); }
static inline void a64_adds_w(struct A64* e, int rd, int rn, int rm) { x64Alu(e, X_ADD, 4, rd, rn, rm, 0); x64Flags(e, true); }
static inline void a64_subs_w(struct A64* e, int rd, int rn, int rm) { x64Alu(e, X_SUB, 4, rd, rn, rm, 0); x64Flags(e, false); }
static inline void a64_adds_x(struct A64* e, int rd, int rn, int rm) { x64Alu(e, X_ADD, 8, rd, rn, rm, 0); x64Flags(e, true); }
static inline void a64_sub_w(struct A64* e, int rd, int rn, int rm) { x64Alu(e, X_SUB, 4, rd, rn, rm, 0); }
static inline void a64_sub_x(struct A64* e, int rd, int rn, int rm) { x64Alu(e, X_SUB, 8, rd, rn, rm, 0); }
static inline void a64_and_w(struct A64* e, int rd, int rn, int rm) { x64Alu(e, X_AND, 4, rd, rn, rm, 0); }
static inline void a64_orr_w(struct A64* e, int rd, int rn, int rm) { x64Alu(e, X_OR, 4, rd, rn, rm, 0); }
static inline void a64_eor_w(struct A64* e, int rd, int rn, int rm) { x64Alu(e, X_XOR, 4, rd, rn, rm, 0); }
static inline void a64_and_w_imm(struct A64* e, int rd, int rn, uint32_t v) { x64Alu(e, X_AND, 4, rd, rn, -1, (int32_t) v); }
static inline void a64_orr_w_imm(struct A64* e, int rd, int rn, uint32_t v) { x64Alu(e, X_OR, 4, rd, rn, -1, (int32_t) v); }
static inline void a64_eor_w_imm(struct A64* e, int rd, int rn, uint32_t v) { x64Alu(e, X_XOR, 4, rd, rn, -1, (int32_t) v); }

static inline void a64_cmp_w(struct A64* e, int rn, int rm)
{
	const int n = x64In(e, rn, X64_S0);
	xAluRR(X(e), X_CMP, 4, R(n), x64In(e, rm, X64_S1));
	x64Flags(e, false);
}

static inline void a64_cmp_x(struct A64* e, int rn, int rm)
{
	const int n = x64In(e, rn, X64_S0);
	xAluRR(X(e), X_CMP, 8, R(n), x64In(e, rm, X64_S1));
	x64Flags(e, false);
}

static inline void a64_cmp_w_imm(struct A64* e, int rn, uint32_t imm12)
{
	xAluI(X(e), X_CMP, 4, R(x64In(e, rn, X64_S0)), (int32_t) imm12);
	x64Flags(e, false);
}

static inline void a64_tst_w(struct A64* e, int rn, int rm)
{
	const int n = x64In(e, rn, X64_S0);
	xTest(X(e), 4, R(n), x64In(e, rm, X64_S1));
	x64Flags(e, false);
}

static inline void a64_tst_w_imm(struct A64* e, int rn, uint32_t v)
{
	xTestI(X(e), 4, R(x64In(e, rn, X64_S0)), v);
	x64Flags(e, false);
}

static inline void a64_cmn_w_imm(struct A64* e, int rn, uint32_t imm12)
{
	const int n = x64In(e, rn, X64_S0);
	emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	xAluI(X(e), X_ADD, 4, R(X64_S0), (int32_t) imm12);
	x64Flags(e, true);
}

// With the carry in and out: x86's is the borrow after a subtraction, so it's turned round where the
// flags are the other kind.
static inline void a64_adcs_w(struct A64* e, int rd, int rn, int rm)
{
	x64NeedFlags(e);
	if (!e->addFlags) {
		xCmc(X(e));
	}
	x64Alu(e, X_ADC, 4, rd, rn, rm, 0);
	x64Flags(e, true);
}

static inline void a64_sbcs_w(struct A64* e, int rd, int rn, int rm)
{
	x64NeedFlags(e);
	if (e->addFlags) {
		xCmc(X(e));
	}
	x64Alu(e, X_SBB, 4, rd, rn, rm, 0);
	x64Flags(e, false);
}

// If cond, rn compared with rm (rm < 0: with imm), else the flags of nzcv: 4 (equal), or 0, which only
// EQ, NE and the signed conditions may then be asked of.
static inline void x64Ccmp(struct A64* e, int rn, int rm, uint32_t imm, uint32_t nzcv, int cond)
{
	const int cc = x64Cc(e, cond);
	const int n = x64In(e, rn, X64_S0);
	const int m = rm >= 0 ? x64In(e, rm, X64_S1) : -1;
	struct Emitter* x = X(e);
	uint8_t* const yes = xJcc(x, cc, NULL);
	// (RSP: a number above 0.)
	if (nzcv == 4) {
		xAluRR(x, X_CMP, 8, R(RSP), RSP);
	} else {
		xAluI(x, X_CMP, 8, R(RSP), 0);
	}
	uint8_t* const on = xJmp(x, NULL);
	patchHere(x, yes);
	if (m >= 0) {
		xAluRR(x, X_CMP, 4, R(n), m);
	} else {
		xAluI(x, X_CMP, 4, R(n), (int32_t) imm);
	}
	patchHere(x, on);
	x64Flags(e, false);
}

static inline void a64_ccmp_w(struct A64* e, int rn, int rm, uint32_t nzcv, int cond) { x64Ccmp(e, rn, rm, 0, nzcv, cond); }
static inline void a64_ccmp_w_imm(struct A64* e, int rn, uint32_t imm5, uint32_t nzcv, int cond) { x64Ccmp(e, rn, -1, imm5, nzcv, cond); }

// rd = op(rm) for a one-operand x86 operation (NOT, NEG).
static inline void x64Unary(struct A64* e, int neg, int rd, int rm)
{
	x64Mov(e, 4, rd, rm);
	if (neg) {
		x64NoFlags(e);
	}
	const int h = x64In(e, rd, X64_S0);
	(neg ? xNeg : xNot)(X(e), 4, R(h));
	x64Put(e, rd, h);
}

static inline void a64_mvn_w(struct A64* e, int rd, int rm) { x64Unary(e, 0, rd, rm); }
static inline void a64_neg_w(struct A64* e, int rd, int rm) { x64Unary(e, 1, rd, rm); }

static inline void a64_mul_w(struct A64* e, int rd, int rn, int rm)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	xImul(X(e), 4, X64_S0, R(x64In(e, rm, X64_S1)));
	const int h = x64Out(rd, X64_S0);
	emitOp1(X(e), 4, 0x89, X64_S0, R(h));
	x64Put(e, rd, h);
}

// rd = the 64-bit product of rn's and rm's low 32 bits.
static inline void x64Mull(struct A64* e, bool sign, int rd, int rn, int rm)
{
	x64NoFlags(e);
	const int m = x64In(e, rm, X64_S1);
	if (sign) {
		xMovsxd(X(e), X64_S1, R(m));
	} else {
		emitOp1(X(e), 4, 0x89, m, R(X64_S1));
	}
	const int n = x64In(e, rn, X64_S0);
	if (sign) {
		xMovsxd(X(e), X64_S0, R(n));
	} else {
		emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	}
	xImul(X(e), 8, X64_S0, R(X64_S1));
	const int h = x64Out(rd, X64_S0);
	emitOp1(X(e), 8, 0x89, X64_S0, R(h));
	x64Put(e, rd, h);
}

static inline void a64_smull(struct A64* e, int rd, int rn, int rm) { x64Mull(e, true, rd, rn, rm); }
static inline void a64_umull(struct A64* e, int rd, int rn, int rm) { x64Mull(e, false, rd, rn, rm); }

// rd = rn shifted or rotated by a constant.
static inline void x64Shift(struct A64* e, int shift, int width, int rd, int rn, int s)
{
	const int n = x64In(e, rn, X64_S0);
	const int h = x64Out(rd, X64_S0);
	if (width == 4 || h != n) {
		emitOp1(X(e), width, 0x89, n, R(h));
	}
	if (s) {
		x64NoFlags(e);
		xShiftI(X(e), shift, width, R(h), s);
	}
	x64Put(e, rd, h);
}

static inline void a64_lsl_w_imm(struct A64* e, int rd, int rn, int s) { x64Shift(e, X_SHL, 4, rd, rn, s); }
static inline void a64_lsr_w_imm(struct A64* e, int rd, int rn, int s) { x64Shift(e, X_SHR, 4, rd, rn, s); }
static inline void a64_asr_w_imm(struct A64* e, int rd, int rn, int s) { x64Shift(e, X_SAR, 4, rd, rn, s); }
static inline void a64_ror_w_imm(struct A64* e, int rd, int rn, int s) { x64Shift(e, X_ROR, 4, rd, rn, s); }
static inline void a64_lsr_x_imm(struct A64* e, int rd, int rn, int s) { x64Shift(e, X_SHR, 8, rd, rn, s); }
static inline void a64_lsl_x_imm(struct A64* e, int rd, int rn, int s) { x64Shift(e, X_SHL, 8, rd, rn, s); }

// rm shifted first.
static inline void a64_add_w_lsl(struct A64* e, int rd, int rn, int rm, int s)
{
	if (s <= 3) {
		x64Lea(e, 4, rd, rn, rm, s, 0);
		return;
	}
	const int m = x64In(e, rm, X64_S1);
	emitOp1(X(e), 4, 0x89, m, R(X64_S1));
	xShiftI(X(e), X_SHL, 4, R(X64_S1), s);
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	const int h = x64Out(rd, X64_S0);
	xLea(X(e), 4, h, MI(n, X64_S1, 1, 0));
	x64Put(e, rd, h);
}

static inline void a64_eor_w_lsr(struct A64* e, int rd, int rn, int rm, int s)
{
	x64NoFlags(e);
	const int m = x64In(e, rm, X64_S1);
	emitOp1(X(e), 4, 0x89, m, R(X64_S1));
	xShiftI(X(e), X_SHR, 4, R(X64_S1), s);
	xAluRR(X(e), X_XOR, 4, R(X64_S1), x64In(e, rn, X64_S0));
	const int h = x64Out(rd, X64_S1);
	if (h != X64_S1) {
		emitOp1(X(e), 4, 0x89, X64_S1, R(h));
	}
	x64Put(e, rd, h);
}

// The 32 bits from bit s of rn:rm (SHRD).
static inline void a64_extr_w(struct A64* e, int rd, int rn, int rm, int s)
{
	x64NoFlags(e);
	const int m = x64In(e, rm, X64_S0);
	emitOp1(X(e), 4, 0x89, m, R(X64_S0));
	const int n = x64In(e, rn, X64_S1);
	emitOp2(X(e), 4, 0x0F, 0xAC, n, R(X64_S0));
	e8(X(e), (uint8_t) s);
	const int h = x64Out(rd, X64_S0);
	if (h != X64_S0) {
		emitOp1(X(e), 4, 0x89, X64_S0, R(h));
	}
	x64Put(e, rd, h);
}

// The bytes of each half the other way round.
static inline void a64_rev16_w(struct A64* e, int rd, int rn)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	xBswap(X(e), 4, X64_S0);
	xShiftI(X(e), X_ROR, 4, R(X64_S0), 16);
	const int h = x64Out(rd, X64_S0);
	if (h != X64_S0) {
		emitOp1(X(e), 4, 0x89, X64_S0, R(h));
	}
	x64Put(e, rd, h);
}

// ra - rn * rm
static inline void a64_msub_w(struct A64* e, int rd, int rn, int rm, int ra)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	xImul(X(e), 4, X64_S0, R(x64In(e, rm, X64_S1)));
	const int a = x64In(e, ra, X64_S1);
	emitOp1(X(e), 4, 0x89, a, R(X64_S1));
	xAluRR(X(e), X_SUB, 4, R(X64_S1), X64_S0);
	const int h = x64Out(rd, X64_S1);
	if (h != X64_S1) {
		emitOp1(X(e), 4, 0x89, X64_S1, R(h));
	}
	x64Put(e, rd, h);
}

// Signed division as AArch64 has it: 0 by 0, and the lowest number by -1 itself, where IDIV would trap.
static inline void x64Sdiv(struct A64* e, int width, int rd, int rn, int rm)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	const int m = x64In(e, rm, X64_S1);
	emitOp1(X(e), width, 0x89, n, R(X64_S0));
	emitOp1(X(e), width, 0x89, m, R(X64_S1));
	struct Emitter* x = X(e);
	xTest(x, width, R(X64_S1), X64_S1);
	uint8_t* const zero = xJcc(x, CC_E, NULL);
	xAluI(x, X_CMP, width, R(X64_S1), -1);
	uint8_t* const minus = xJcc(x, CC_E, NULL);
	xPush(x, RAX);
	xPush(x, RDX);
	xMovRR(x, width, RAX, X64_S0);
	if (width == 8) {
		e8(x, 0x48);
	}
	e8(x, 0x99);  // (CDQ, CQO)
	emitOp1(x, width, 0xF7, 7, R(X64_S1));
	xMovRR(x, width, X64_S0, RAX);
	xPop(x, RDX);
	xPop(x, RAX);
	uint8_t* const done = xJmp(x, NULL);
	patchHere(x, minus);
	xNeg(x, width, R(X64_S0));
	uint8_t* const done2 = xJmp(x, NULL);
	patchHere(x, zero);
	xMovI(x, X64_S0, 0);
	patchHere(x, done);
	patchHere(x, done2);
	const int h = x64Out(rd, X64_S0);
	if (h != X64_S0) {
		emitOp1(X(e), width, 0x89, X64_S0, R(h));
	}
	x64Put(e, rd, h);
}

static inline void a64_sdiv_w(struct A64* e, int rd, int rn, int rm) { x64Sdiv(e, 4, rd, rn, rm); }
static inline void a64_sdiv_x(struct A64* e, int rd, int rn, int rm) { x64Sdiv(e, 8, rd, rn, rm); }

// rd = rn shifted by rm's low five bits: the count goes through CL, RCX swapped with S1 around the
// shift and so kept.
static inline void x64ShiftV(struct A64* e, int shift, int rd, int rn, int rm)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	if (n != X64_S0) {
		emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	}
	const int m = x64In(e, rm, X64_S1);
	if (m != X64_S1) {
		emitOp1(X(e), 4, 0x89, m, R(X64_S1));
	}
	emitOp1(X(e), 8, 0x87, X64_S1, R(RCX));
	xShiftCl(X(e), shift, 4, R(X64_S0));
	emitOp1(X(e), 8, 0x87, X64_S1, R(RCX));
	const int h = x64Out(rd, X64_S0);
	if (h != X64_S0) {
		emitOp1(X(e), 4, 0x89, X64_S0, R(h));
	}
	x64Put(e, rd, h);
}

static inline void a64_lslv_w(struct A64* e, int rd, int rn, int rm) { x64ShiftV(e, X_SHL, rd, rn, rm); }
static inline void a64_lsrv_w(struct A64* e, int rd, int rn, int rm) { x64ShiftV(e, X_SHR, rd, rn, rm); }
static inline void a64_asrv_w(struct A64* e, int rd, int rn, int rm) { x64ShiftV(e, X_SAR, rd, rn, rm); }

// The leading zeros by BSR (with no LZCNT on every x86-64): 31 - the top bit's place, 32 for 0.
static inline void a64_clz_w(struct A64* e, int rd, int rn)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	xMovI(X(e), X64_S1, 63);
	xBsr(X(e), 4, X64_S0, R(n));
	xCmov(X(e), CC_E, 4, X64_S0, R(X64_S1));
	xAluI(X(e), X_XOR, 4, R(X64_S0), 31);
	const int h = x64Out(rd, X64_S0);
	if (h != X64_S0) {
		emitOp1(X(e), 4, 0x89, X64_S0, R(h));
	}
	x64Put(e, rd, h);
}

static inline void a64_orr_x_lsl(struct A64* e, int rd, int rn, int rm, int s)
{
	x64NoFlags(e);
	const int m = x64In(e, rm, X64_S1);
	emitOp1(X(e), 8, 0x89, m, R(X64_S1));
	xShiftI(X(e), X_SHL, 8, R(X64_S1), s);
	const int n = x64In(e, rn, X64_S0);
	const int h = x64Out(rd, X64_S0);
	if (h != n) {
		emitOp1(X(e), 8, 0x89, n, R(h));
	}
	xAluRR(X(e), X_OR, 8, R(h), X64_S1);
	x64Put(e, rd, h);
}

// rd = rn's byte or halfword, zero- or sign-extended (srcWidth 1, 2; 4: sign-extended W into X).
static inline void x64Extend(struct A64* e, bool sign, int srcWidth, int rd, int rn)
{
	const int n = x64In(e, rn, X64_S0);
	const int h = x64Out(rd, X64_S0);
	if (srcWidth == 4) {
		xMovsxd(X(e), h, R(n));
	} else if (sign) {
		xMovsx(X(e), h, srcWidth, R(n));
	} else {
		xMovzx(X(e), h, srcWidth, R(n));
	}
	x64Put(e, rd, h);
}

static inline void a64_uxtb_w(struct A64* e, int rd, int rn) { x64Extend(e, false, 1, rd, rn); }
static inline void a64_uxth_w(struct A64* e, int rd, int rn) { x64Extend(e, false, 2, rd, rn); }
static inline void a64_sxtb_w(struct A64* e, int rd, int rn) { x64Extend(e, true, 1, rd, rn); }
static inline void a64_sxth_w(struct A64* e, int rd, int rn) { x64Extend(e, true, 2, rd, rn); }
static inline void a64_sxtw(struct A64* e, int rd, int rn) { x64Extend(e, true, 4, rd, rn); }

static inline uint32_t x64Mask(int bits)
{
	return bits >= 32 ? 0xFFFFFFFF : (1u << bits) - 1;
}

// UBFM/SBFM: bits immr..imms of rn to the bottom (imms >= immr), else bits 0..imms to bit 32 - immr.
static inline void x64Bfm(struct A64* e, bool sign, int rd, int rn, int immr, int imms)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	if (imms >= immr) {
		if (sign) {
			if (31 - imms) {
				xShiftI(X(e), X_SHL, 4, R(X64_S0), 31 - imms);
			}
			if (31 - imms + immr) {
				xShiftI(X(e), X_SAR, 4, R(X64_S0), 31 - imms + immr);
			}
		} else {
			if (immr) {
				xShiftI(X(e), X_SHR, 4, R(X64_S0), immr);
			}
			if (imms - immr + 1 < 32 - immr) {
				xAluI(X(e), X_AND, 4, R(X64_S0), (int32_t) x64Mask(imms - immr + 1));
			}
		}
	} else {
		if (sign) {
			xShiftI(X(e), X_SHL, 4, R(X64_S0), 31 - imms);
			xShiftI(X(e), X_SAR, 4, R(X64_S0), 31 - imms);
		} else if (imms < 31) {
			xAluI(X(e), X_AND, 4, R(X64_S0), (int32_t) x64Mask(imms + 1));
		}
		xShiftI(X(e), X_SHL, 4, R(X64_S0), 32 - immr);
	}
	const int h = x64Out(rd, X64_S0);
	emitOp1(X(e), 4, 0x89, X64_S0, R(h));
	x64Put(e, rd, h);
}

static inline void a64_ubfm_w(struct A64* e, int rd, int rn, int immr, int imms) { x64Bfm(e, false, rd, rn, immr, imms); }
static inline void a64_sbfm_w(struct A64* e, int rd, int rn, int immr, int imms) { x64Bfm(e, true, rd, rn, immr, imms); }

// BFM: rn's field put into rd, rd's other bits kept.
static inline void a64_bfm_w(struct A64* e, int rd, int rn, int immr, int imms)
{
	x64NoFlags(e);
	uint32_t mask;
	const int n = x64In(e, rn, X64_S0);
	emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	if (imms >= immr) {
		mask = x64Mask(imms - immr + 1);
		if (immr) {
			xShiftI(X(e), X_SHR, 4, R(X64_S0), immr);
		}
		xAluI(X(e), X_AND, 4, R(X64_S0), (int32_t) mask);
	} else {
		mask = x64Mask(imms + 1) << (32 - immr);
		xAluI(X(e), X_AND, 4, R(X64_S0), (int32_t) x64Mask(imms + 1));
		xShiftI(X(e), X_SHL, 4, R(X64_S0), 32 - immr);
	}
	const int d = x64In(e, rd, X64_S1);
	xAluI(X(e), X_AND, 4, R(d), (int32_t) ~mask);
	xAluRR(X(e), X_OR, 4, R(d), X64_S0);
	x64Put(e, rd, d);
}

static inline void a64_bfi0_w(struct A64* e, int rd, int rn) { a64_bfm_w(e, rd, rn, 0, 0); }

static inline void a64_bfxil32_x(struct A64* e, int rd, int rn)
{
	x64NoFlags(e);
	const int n = x64In(e, rn, X64_S0);
	emitOp1(X(e), 4, 0x89, n, R(X64_S0));
	const int d = x64In(e, rd, X64_S1);
	xShiftI(X(e), X_SHR, 8, R(d), 32);
	xShiftI(X(e), X_SHL, 8, R(d), 32);
	xAluRR(X(e), X_OR, 8, R(d), X64_S0);
	x64Put(e, rd, d);
}

static inline void x64Csel(struct A64* e, int width, int rd, int rn, int rm, int cond)
{
	const int cc = x64Cc(e, cond);
	const int n = x64In(e, rn, X64_S0);
	const int m = x64In(e, rm, X64_S1);
	const int h = x64Out(rd, X64_S0);
	if (h == n) {
		xCmov(X(e), cc ^ 1, width, h, R(m));
	} else if (h == m) {
		xCmov(X(e), cc, width, h, R(n));
	} else {
		emitOp1(X(e), width, 0x89, m, R(h));
		xCmov(X(e), cc, width, h, R(n));
	}
	x64Put(e, rd, h);
}

static inline void a64_csel_w(struct A64* e, int rd, int rn, int rm, int cond) { x64Csel(e, 4, rd, rn, rm, cond); }
static inline void a64_csel_x(struct A64* e, int rd, int rn, int rm, int cond) { x64Csel(e, 8, rd, rn, rm, cond); }

static inline void a64_cset_w(struct A64* e, int rd, int cond)
{
	xSetcc(X(e), x64Cc(e, cond), R(X64_S0));
	const int h = x64Out(rd, X64_S0);
	xMovzx(X(e), h, 1, R(X64_S0));
	x64Put(e, rd, h);
}

// ---- Loads and stores
static inline void x64Load(struct A64* e, int width, int rt, struct Opnd m)
{
	const int h = x64Out(rt, X64_S0);
	if (width < 4) {
		xMovzx(X(e), h, width, m);
	} else {
		xLoad(X(e), width, h, m);
	}
	x64Put(e, rt, h);
}

static inline void x64Store(struct A64* e, int width, int rt, struct Opnd m)
{
	if (rt == 31) {
		if (width == 8) {
			emitOp1(X(e), 8, 0xC7, 0, m);
			e32(X(e), 0);
		} else {
			xStoreI(X(e), width, m, 0);
		}
		return;
	}
	xStore(X(e), width, m, x64In(e, rt, X64_S0));
}

static inline void a64_ldr_w(struct A64* e, int rt, int rn, uint32_t off) { x64Load(e, 4, rt, M(x64Base(e, rn, X64_S1), (int32_t) off)); }
static inline void a64_ldr_x(struct A64* e, int rt, int rn, uint32_t off) { x64Load(e, 8, rt, M(x64Base(e, rn, X64_S1), (int32_t) off)); }
static inline void a64_ldrh_w(struct A64* e, int rt, int rn, uint32_t off) { x64Load(e, 2, rt, M(x64Base(e, rn, X64_S1), (int32_t) off)); }
static inline void a64_ldrb_w(struct A64* e, int rt, int rn, uint32_t off) { x64Load(e, 1, rt, M(x64Base(e, rn, X64_S1), (int32_t) off)); }
static inline void a64_str_w(struct A64* e, int rt, int rn, uint32_t off) { const int b = x64Base(e, rn, X64_S1); x64Store(e, 4, rt, M(b, (int32_t) off)); }
static inline void a64_str_x(struct A64* e, int rt, int rn, uint32_t off) { const int b = x64Base(e, rn, X64_S1); x64Store(e, 8, rt, M(b, (int32_t) off)); }
static inline void a64_strh_w(struct A64* e, int rt, int rn, uint32_t off) { const int b = x64Base(e, rn, X64_S1); x64Store(e, 2, rt, M(b, (int32_t) off)); }
static inline void a64_strb_w(struct A64* e, int rt, int rn, uint32_t off) { const int b = x64Base(e, rn, X64_S1); x64Store(e, 1, rt, M(b, (int32_t) off)); }

// [rn + rm << sh], the address in S1 when either is in a slot (the value then goes through S0).
static inline struct Opnd x64Index(struct A64* e, int rn, int rm, int sh)
{
	const bool slots = (rn != 31 && A64X64Map[rn] < 0) || A64X64Map[rm] < 0;
	if (!slots) {
		return MI(x64Base(e, rn, X64_S1), A64X64Map[rm], 1 << sh, 0);
	}
	const int m = x64In(e, rm, X64_S0);
	const int n = x64Base(e, rn, X64_S1);
	xLea(X(e), 8, X64_S1, MI(n, m, 1 << sh, 0));
	return M(X64_S1, 0);
}

static inline void x64LoadSigned(struct A64* e, int width, int rt, struct Opnd m)
{
	const int h = x64Out(rt, X64_S0);
	xMovsx(X(e), h, width, m);
	x64Put(e, rt, h);
}

static inline void a64_ldrsh_w(struct A64* e, int rt, int rn, uint32_t off) { x64LoadSigned(e, 2, rt, M(x64Base(e, rn, X64_S1), (int32_t) off)); }
static inline void a64_ldrsb_w(struct A64* e, int rt, int rn, uint32_t off) { x64LoadSigned(e, 1, rt, M(x64Base(e, rn, X64_S1), (int32_t) off)); }
static inline void a64_ldrsh_w_reg(struct A64* e, int rt, int rn, int rm) { x64LoadSigned(e, 2, rt, x64Index(e, rn, rm, 0)); }
static inline void a64_ldrsb_w_reg(struct A64* e, int rt, int rn, int rm) { x64LoadSigned(e, 1, rt, x64Index(e, rn, rm, 0)); }
static inline void a64_ldrb_w_reg(struct A64* e, int rt, int rn, int rm) { x64Load(e, 1, rt, x64Index(e, rn, rm, 0)); }
static inline void a64_ldrh_w_reg(struct A64* e, int rt, int rn, int rm) { x64Load(e, 2, rt, x64Index(e, rn, rm, 0)); }
static inline void a64_ldr_w_reg(struct A64* e, int rt, int rn, int rm) { x64Load(e, 4, rt, x64Index(e, rn, rm, 0)); }
static inline void a64_ldr_w_reg_lsl2(struct A64* e, int rt, int rn, int rm) { x64Load(e, 4, rt, x64Index(e, rn, rm, 2)); }
static inline void a64_ldr_x_reg_lsl3(struct A64* e, int rt, int rn, int rm) { x64Load(e, 8, rt, x64Index(e, rn, rm, 3)); }
static inline void a64_str_w_reg(struct A64* e, int rt, int rn, int rm) { const struct Opnd m = x64Index(e, rn, rm, 0); x64Store(e, 4, rt, m); }
static inline void a64_strh_w_reg(struct A64* e, int rt, int rn, int rm) { const struct Opnd m = x64Index(e, rn, rm, 0); x64Store(e, 2, rt, m); }
static inline void a64_strb_w_reg(struct A64* e, int rt, int rn, int rm) { const struct Opnd m = x64Index(e, rn, rm, 0); x64Store(e, 1, rt, m); }
static inline void a64_str_w_reg_lsl2(struct A64* e, int rt, int rn, int rm) { const struct Opnd m = x64Index(e, rn, rm, 2); x64Store(e, 4, rt, m); }

static inline void x64Pair(struct A64* e, bool load, int width, int rt, int rt2, int rn, int off)
{
	const int b = x64Base(e, rn, X64_S1);
	if (load) {
		// (The base kept until the second load when the first overwrites it.)
		if (x64Out(rt, X64_S0) == b) {
			x64Load(e, width, rt2, M(b, off + width));
			x64Load(e, width, rt, M(b, off));
		} else {
			x64Load(e, width, rt, M(b, off));
			x64Load(e, width, rt2, M(b, off + width));
		}
	} else {
		x64Store(e, width, rt, M(b, off));
		x64Store(e, width, rt2, M(b, off + width));
	}
}

static inline void a64_ldp_w(struct A64* e, int rt, int rt2, int rn, int off) { x64Pair(e, true, 4, rt, rt2, rn, off); }
static inline void a64_ldp_x(struct A64* e, int rt, int rt2, int rn, int off) { x64Pair(e, true, 8, rt, rt2, rn, off); }
static inline void a64_stp_x(struct A64* e, int rt, int rt2, int rn, int off) { x64Pair(e, false, 8, rt, rt2, rn, off); }

static inline void a64_stp_x_pre(struct A64* e, int rt, int rt2, int rn, int off)
{
	a64_add_x_imm(e, rn, rn, (uint32_t) off);
	x64Pair(e, false, 8, rt, rt2, rn, 0);
}

static inline void a64_ldp_x_post(struct A64* e, int rt, int rt2, int rn, int off)
{
	x64Pair(e, true, 8, rt, rt2, rn, 0);
	a64_add_x_imm(e, rn, rn, (uint32_t) off);
}

// ---- Branches. Each returns where it is, for a64_patch() (a JMP, Jcc or the LEA of an ADR).
static inline uint8_t* a64_b(struct A64* e)
{
	X(e);
	uint8_t* at = e->p;
	xJmp(&e->x, NULL);
	return at;
}

static inline uint8_t* x64Jcc(struct A64* e, int cc)
{
	X(e);
	uint8_t* at = e->p;
	xJcc(&e->x, cc, NULL);
	return at;
}

static inline uint8_t* a64_bcond(struct A64* e, int cond) { return x64Jcc(e, x64Cc(e, cond)); }

static inline uint8_t* x64Cb(struct A64* e, int width, int rt, bool nz)
{
	x64NoFlags(e);
	const int h = x64In(e, rt, X64_S0);
	xTest(X(e), width, R(h), h);
	return x64Jcc(e, nz ? CC_NE : CC_E);
}

static inline uint8_t* a64_cbz_w(struct A64* e, int rt) { return x64Cb(e, 4, rt, false); }
static inline uint8_t* a64_cbnz_w(struct A64* e, int rt) { return x64Cb(e, 4, rt, true); }
static inline uint8_t* a64_cbz_x(struct A64* e, int rt) { return x64Cb(e, 8, rt, false); }
static inline uint8_t* a64_cbnz_x(struct A64* e, int rt) { return x64Cb(e, 8, rt, true); }

static inline uint8_t* x64Tb(struct A64* e, int rt, int bit, bool nz)
{
	x64NoFlags(e);
	const int h = x64In(e, rt, X64_S0);
	if (bit < 32) {
		xTestI(X(e), 4, R(h), 1u << bit);
		return x64Jcc(e, nz ? CC_NE : CC_E);
	}
	xBtI(X(e), 8, R(h), bit);
	return x64Jcc(e, nz ? CC_B : CC_AE);
}

static inline uint8_t* a64_tbz(struct A64* e, int rt, int bit) { return x64Tb(e, rt, bit, false); }
static inline uint8_t* a64_tbnz(struct A64* e, int rt, int bit) { return x64Tb(e, rt, bit, true); }

static inline uint8_t* a64_adr(struct A64* e, int rd)
{
	const int h = x64Out(rd, X64_S0);
	X(e);
	uint8_t* at = e->p;
	const uint8_t op = 0x8D;
	x64Rip(e, 8, &op, 1, h, e->p, 0);
	x64Put(e, rd, h);
	return at;
}

#ifdef A64X64_LINK
// x30 = the address `after` bytes past this.
static inline void x64LinkHere(struct A64* e, int after)
{
	const uint8_t op = 0x8D;
	x64Rip(e, 8, &op, 1, X64_S0, e->p, 0);
	x64SlotStore(e, 30, X64_S0);
	patchRel32(e->p - 11, e->p + after);
}
#endif

static inline uint8_t* a64_bl(struct A64* e)
{
	X(e);
#ifdef A64X64_LINK
	x64LinkHere(e, 5);
	uint8_t* at = e->p;
	xJmp(&e->x, e->p);
#else
	uint8_t* at = e->p;
	xCall(&e->x, e->p);
#endif
	// (What's called may leave its result in them.)
	x64Flags(e, false);
	return at;
}

static inline void a64_blr(struct A64* e, int rn)
{
#ifdef A64X64_LINK
	const int h = x64In(e, rn, X64_S1);
	X(e);
	x64LinkHere(e, h & 8 ? 3 : 2);
	xJmpR(&e->x, h);
#else
	xCallR(X(e), x64In(e, rn, X64_S1));
#endif
	x64Flags(e, false);
}

static inline void a64_br(struct A64* e, int rn)
{
	xJmpR(X(e), x64In(e, rn, X64_S0));
	e->brEnd = e->p;
	e->brReg = rn;
}

// Where C calls into the code: its return address, on the stack, to x30.
static inline void a64_entry(struct A64* e)
{
#ifdef A64X64_LINK
	xPop(X(e), X64_S0);
	x64SlotStore(e, 30, X64_S0);
#else
	(void) e;
#endif
}

static inline void a64_ret(struct A64* e)
{
#ifdef A64X64_LINK
	xJmpR(X(e), x64In(e, 30, X64_S0));
#else
	xRet(X(e));
#endif
}

// A call of a C function (its address in rn): x0-x2 are its arguments, x0 its result. (The stack
// aligned for it: code called with CALL runs 8 bytes off.)
static inline void a64_call_c(struct A64* e, int rn)
{
	x64NoFlags(e);
	const int f = x64In(e, rn, X64_S1);
	struct Emitter* x = X(e);
	emitOp1(x, 8, 0x89, RSP, R(X64_S0));
	xAluI(x, X_AND, 8, R(RSP), -16);
	xPush(x, X64_S0);
	xPush(x, X64_S0);
	xCallR(x, f);
	xLoad(x, 8, RSP, M(RSP, 0));
	const int h = x64Out(0, X64_S0);
	emitOp1(X(e), 8, 0x89, RAX, R(h));
	x64Put(e, 0, h);
}

static inline uint8_t* a64_link_site(struct A64* e)
{
	struct Emitter* x = X(e);
	uint8_t* at = e->p;
	static const uint8_t nop5[5] = { 0x0F, 0x1F, 0x44, 0x00, 0x00 };
	for (int i = 0; i < 5; i++) {
		e8(x, nop5[i]);
	}
	return at;
}

static inline bool a64_ends_br(const struct A64* e, int rn)
{
	return e->brEnd == e->p && e->brReg == rn;
}

// Points the branch (or ADR) at `at` to `target`.
static inline void a64_patch(uint8_t* at, const uint8_t* target)
{
	if (!at || (at >= A64Sink && at < A64Sink + sizeof(A64Sink))) {
		return;
	}
	if (at[0] == 0xE9 || at[0] == 0xE8) {
		patchRel32(at + 1, target);
	} else if (at[0] == 0x0F) {
		patchRel32(at + 2, target);
	} else {
		patchRel32(at + 3, target);  // LEA r64, [rip + disp32]
	}
}

// Executable memory for size bytes of code, after the page of slots (NULL if there's none).
static inline a64ins* a64_code_alloc(size_t size)
{
	void* p = mmap(NULL, size + 4096, PROT_READ | PROT_WRITE | PROT_EXEC, CODEMEM_FLAGS, -1, 0);
	if (p == MAP_FAILED) {
		return NULL;
	}
	A64Slots = p;
	return (a64ins*) p + 4096;
}

static inline void a64_link(uint8_t* at, const void* target)
{
	at[0] = 0xE9;
	patchRel32(at + 1, target);
}

// Back to what a64_link_site() wrote.
static inline void a64_unlink(uint8_t* at)
{
	static const uint8_t nop5[5] = { 0x0F, 0x1F, 0x44, 0x00, 0x00 };
	memcpy(at, nop5, sizeof(nop5));
}

#endif
