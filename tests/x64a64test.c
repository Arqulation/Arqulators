/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * emit/x64a64.h's operations run on x86-64 and held against what AArch64 has them do: the arithmetic,
 * the flags and conditions after it, conditional compares, division, and calls with x30, each with its
 * operands in x86's registers and in memory. */
#include <stdio.h>
#include <stdlib.h>

#define A64X64_MAP { RDI, RSI, RDX, R9, -1, -1, -1, -1, -1, RAX, RCX, R8, -1, -1, -1, -1, -1, -1, -1, RBX, -1, -1, RBP, -1, -1, R12, R13, R14, R15, -1, -1 }
#define A64X64_LINK
#define A64X64_CHECK
#include "../emit/x64a64.h"

typedef uint64_t (*Fn)(uint64_t a, uint64_t b, uint64_t c);

static uint8_t* Code;
static unsigned Fails, Runs;

enum { ADCS, SBCS, ADDL1, ADDL7, EORL, EXTR1, EXTR16, REV16, MSUB, SDIV, SDIVX, CMN, TST, CCMPN, CCMPI, SUBS, ADDS, CMP, LDRSB, LDRSH, OPS };
static const char* const Names[OPS] = { "adcs", "sbcs", "add lsl 1", "add lsl 7", "eor lsr", "extr 1", "extr 16", "rev16", "msub", "sdiv w", "sdiv x", "cmn", "tst", "ccmp", "ccmp imm", "subs", "adds", "cmp", "ldrsb", "ldrsh" };

struct Flags { bool n, z, c, v; };

static struct Flags addFlags(uint32_t a, uint32_t b, unsigned carry, uint32_t* r)
{
	const uint64_t u = (uint64_t) a + b + carry;
	const int64_t s = (int64_t) (int32_t) a + (int32_t) b + carry;
	*r = (uint32_t) u;
	return (struct Flags) { *r >> 31, !*r, u >> 32, s != (int32_t) *r };
}

static bool holds(struct Flags f, int cond)
{
	switch (cond) {
	case A64_EQ: return f.z;
	case A64_NE: return !f.z;
	case A64_HS: return f.c;
	case A64_LO: return !f.c;
	case A64_HI: return f.c && !f.z;
	case A64_LS: return !(f.c && !f.z);
	case A64_GE: return f.n == f.v;
	case A64_LT: return f.n != f.v;
	case A64_GT: return !f.z && f.n == f.v;
	default: return !(!f.z && f.n == f.v);
	}
}

static uint8_t Bytes[4] = { 0x85, 0x92, 0x7F, 0x01 };

static uint64_t want(int op, uint64_t A, uint64_t B, uint64_t C, int cond)
{
	const uint32_t a = (uint32_t) A, b = (uint32_t) B, c = (uint32_t) C;
	uint32_t r = 0;
	struct Flags f = { 0 };
	switch (op) {
	case ADCS: f = addFlags(a, b, c != 0, &r); break;
	case SBCS: f = addFlags(a, ~b, c == 0, &r); break;
	case ADDL1: return (uint32_t) (a + (b << 1));
	case ADDL7: return (uint32_t) (a + (b << 7));
	case EORL: return a ^ b >> 9;
	case EXTR1: return b >> 1 | a << 31;
	case EXTR16: return b >> 16 | a << 16;
	case REV16: return (a & 0xFF00FF) << 8 | (a >> 8 & 0xFF00FF);
	case MSUB: return (uint32_t) (c - a * b);
	case SDIV: return b ? (a == 0x80000000 && b == ~0u ? a : (uint32_t) ((int32_t) a / (int32_t) b)) : 0;
	case SDIVX: return B ? (A == (uint64_t) 1 << 63 && B == ~(uint64_t) 0 ? A : (uint64_t) ((int64_t) A / (int64_t) B)) : 0;
	case CMN: f = addFlags(a, 1, 0, &r); r = 0; break;
	case TST: f = (struct Flags) { (a & 0x80808080) >> 31, !(a & 0x80808080), false, false }; break;
	case CCMPN:
	case CCMPI:
		if (a != b) {
			f = addFlags(a, op == CCMPN ? ~c : ~21u, 1, &r);
		} else {
			f.z = true;
		}
		r = 0;
		break;
	case SUBS: f = addFlags(a, ~b, 1, &r); break;
	case ADDS: f = addFlags(a, b, 0, &r); break;
	case CMP: f = addFlags(a, ~b, 1, &r); r = 0; break;
	case LDRSB: return (uint32_t) (int8_t) Bytes[a & 3];
	default: return (uint32_t) (int16_t) (Bytes[a & 2] | Bytes[(a & 2) + 1] << 8);
	}
	return (uint64_t) holds(f, cond) << 32 | r;
}

static bool asksFlags(int op)
{
	return op == ADCS || op == SBCS || (op >= CMN && op <= CMP);
}

// The operation with its operands in registers ra, rb, rc and its result in rd.
static Fn make(int op, int cond, int ra, int rb, int rc, int rd)
{
	struct A64 e = { .p = Code, .end = Code + 4096 };
	a64_entry(&e);
	a64_mov_x(&e, 9, 0), a64_mov_x(&e, 10, 1), a64_mov_x(&e, 11, 2);
	a64_stp_x_pre(&e, 19, 22, SP, -48);
	a64_stp_x(&e, 28, 30, SP, 16);
	a64_mov_x(&e, ra, 9), a64_mov_x(&e, rb, 10), a64_mov_x(&e, rc, 11);
	switch (op) {
	case ADCS: a64_cmp_w_imm(&e, rc, 1), a64_adcs_w(&e, rd, ra, rb); break;
	case SBCS: a64_cmp_w(&e, WZR, rc), a64_sbcs_w(&e, rd, ra, rb); break;
	case ADDL1: a64_add_w_lsl(&e, rd, ra, rb, 1); break;
	case ADDL7: a64_add_w_lsl(&e, rd, ra, rb, 7); break;
	case EORL: a64_eor_w_lsr(&e, rd, ra, rb, 9); break;
	case EXTR1: a64_extr_w(&e, rd, ra, rb, 1); break;
	case EXTR16: a64_extr_w(&e, rd, ra, rb, 16); break;
	case REV16: a64_rev16_w(&e, rd, ra); break;
	case MSUB: a64_msub_w(&e, rd, ra, rb, rc); break;
	case SDIV: a64_sdiv_w(&e, rd, ra, rb); break;
	case SDIVX: a64_sdiv_x(&e, rd, ra, rb); break;
	case CMN: a64_cmn_w_imm(&e, ra, 1); break;
	case TST: a64_tst_w_imm(&e, ra, 0x80808080); break;
	case CCMPN: a64_cmp_w(&e, ra, rb), a64_ccmp_w(&e, ra, rc, 4, A64_NE); break;
	case CCMPI: a64_cmp_w(&e, ra, rb), a64_ccmp_w_imm(&e, ra, 21, 4, A64_NE); break;
	case SUBS: a64_subs_w(&e, rd, ra, rb); break;
	case ADDS: a64_adds_w(&e, rd, ra, rb); break;
	case CMP: a64_cmp_w(&e, ra, rb); break;
	case LDRSB: a64_and_w_imm(&e, rb, ra, 3), a64_mov_x_imm(&e, rc, (uintptr_t) Bytes), a64_ldrsb_w_reg(&e, rd, rc, rb); break;
	case LDRSH: a64_and_w_imm(&e, rb, ra, 2), a64_mov_x_imm(&e, rc, (uintptr_t) Bytes), a64_ldrsh_w_reg(&e, rd, rc, rb); break;
	}
	if (asksFlags(op)) {
		a64_cset_w(&e, 11, cond);
		if ((op >= CMN && op <= CCMPI) || op == CMP) {
			a64_mov_w_imm(&e, rd, 0);
		}
	} else {
		a64_mov_w_imm(&e, 11, 0);
	}
	a64_mov_x(&e, 9, rd);
	a64_ldp_x(&e, 28, 30, SP, 16);
	a64_ldp_x_post(&e, 19, 22, SP, 48);
	a64_orr_x_lsl(&e, 9, 9, 11, 32);  // (x9 is RAX: what C gets)
	a64_ret(&e);
	return e.full ? NULL : (Fn) (void*) Code;
}

static uint64_t addC(uint64_t a, uint64_t b, uint64_t c)
{
	__attribute__((aligned(16))) volatile double d[2] = { (double) (uint32_t) a, 0 };  // (the stack aligned)
	return ((uintptr_t) d & 15) ? 0 : (uint64_t) d[0] + b * c;
}

// BL, BLR, ADR and BR with x30: 3 * (a + 5), then + b * c by a call to C.
static Fn makeCalls(void)
{
	struct A64 e = { .p = Code, .end = Code + 4096 };
	uint8_t* const sub = e.p;
	a64_add_w_imm(&e, 0, 0, 5);
	a64_ret(&e);
	uint8_t* const twice = e.p;  // x0 = 3 * (x0 + 5), by the first
	a64_stp_x_pre(&e, 29, 30, SP, -16);
	a64_patch(a64_bl(&e), sub);
	a64_add_w_lsl(&e, 0, 0, 0, 1);
	a64_ldp_x_post(&e, 29, 30, SP, 16);
	a64_br(&e, 30);
	uint8_t* const entry = e.p;
	a64_entry(&e);
	a64_stp_x_pre(&e, 29, 30, SP, -16);
	a64_mov_x_imm(&e, 9, (uintptr_t) twice);
	a64_blr(&e, 9);
	a64_mov_x_imm(&e, 16, (uintptr_t) addC);
	a64_call_c(&e, 16);
	a64_mov_x(&e, 14, 0);
	uint8_t* const back = a64_adr(&e, 30);
	uint8_t* const over = a64_b(&e);
	a64_mov_w_imm(&e, 14, 0);  // (jumped over)
	a64_patch(over, e.p);
	a64_br(&e, 30);
	a64_mov_w_imm(&e, 14, 0);  // (and this)
	a64_patch(back, e.p);
	a64_mov_x(&e, 9, 14);
	a64_ldp_x_post(&e, 29, 30, SP, 16);
	a64_ret(&e);
	return (Fn) (void*) entry;
}

int main(void)
{
	static const uint32_t vals[] = { 0, 1, 2, 3, 0x7F, 0x80, 21, 0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFF, 0xFFFFFFFE, 0x12345678, 0xDEADBEEF, 0xFF00, 0x10000 };
	static const int conds[] = { A64_EQ, A64_NE, A64_HS, A64_LO, A64_HI, A64_LS, A64_GE, A64_LT, A64_GT, A64_LE };
	static const int places[][4] = { { 1, 2, 3, 0 }, { 4, 5, 6, 7 }, { 28, 13, 3, 28 }, { 14, 2, 8, 2 }, { 9, 10, 11, 9 }, { 22, 4, 28, 13 } };
	Code = a64_code_alloc(1 << 16);
	if (!Code) {
		return 2;
	}
	const unsigned nv = sizeof(vals) / sizeof(vals[0]);
	for (int op = 0; op < OPS; op++) {
		for (unsigned p = 0; p < sizeof(places) / sizeof(places[0]); p++) {
			for (unsigned k = 0; k < (asksFlags(op) ? 10u : 1u); k++) {
				// (Not asked for: higher and lower or same after an addition, which x86 hasn't.)
				if (((op == ADCS || op == CMN || op == ADDS) && (conds[k] == A64_HI || conds[k] == A64_LS)) || (op == TST && conds[k] != A64_EQ && conds[k] != A64_NE) || ((op == CCMPN || op == CCMPI) && conds[k] > A64_NE && conds[k] < A64_GE)) {
					continue;
				}
				const Fn f = make(op, conds[k], places[p][0], places[p][1], places[p][2], places[p][3]);
				for (unsigned i = 0; i < nv * nv * 4; i++) {
					const uint32_t c = (op == ADCS || op == SBCS) ? i >> 8 & 1 : vals[(i >> 8) * 5 % nv];
					uint64_t a = vals[i % nv], b = vals[i / nv % nv];
					if (op == SDIVX) {
						a = a << 32 | vals[(i >> 8) * 3 % nv], b = (uint64_t) (int64_t) (int32_t) b;
					}
					const uint64_t r = f(a, b, c), w = want(op, a, b, c, conds[k]);
					Runs++;
					if (r != w && Fails++ < 20) {
						printf("%s places %u cond %d: %llx %llx %x gave %llx, not %llx\n", Names[op], p, conds[k], (unsigned long long) a, (unsigned long long) b, c, (unsigned long long) r, (unsigned long long) w);
					}
				}
			}
		}
	}
	const Fn calls = makeCalls();
	for (unsigned i = 0; i < nv; i++) {
		const uint64_t r = calls(vals[i], 7, 9), w = (uint64_t) (uint32_t) (3 * (vals[i] + 5)) + 63;
		Runs++;
		if (r != w && Fails++ < 20) {
			printf("calls: %x gave %llx, not %llx\n", vals[i], (unsigned long long) r, (unsigned long long) w);
		}
	}
	printf("%u runs, %u wrong\n", Runs, Fails);
	return Fails != 0;
}
