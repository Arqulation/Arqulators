/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The recompiler's backend, which v810jit.inc includes: for AArch64, for 32-bit ARM through v810jit-a32.h, and for x86-64
// through x64a64.h

// w0 to w3 are scratch. The rest of these are spread over what x86-64 has, and the others are slots there.
#ifdef __x86_64__
#define A64X64_MAP { RDI, RSI, RDX, -1, -1, R8, R9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, R15, -1, -1, -1, -1, -1, RBP, RBX, R12, R13, R14, -1 }
#include "../../emit/x64a64.h"
enum { F_N = 7, F_Z = 6, F_C = 0, F_V = 11 };
#else
#ifdef __arm__
#include "v810jit-a32.h"
#else
#include "../../emit/a64emit.h"
#endif
enum { F_N = 31, F_Z = 30, F_C = 29, F_V = 28 };
#endif

#ifdef __arm__
enum {
	W0, W1, W2, W3,
	RFLAGS = 8,
	RROOM = 9,
	RRAM = 10,
	RCPU = 11,
	RTAG = 14, // so it's lost in calls
};
#define RMAP R12 // (only to name it)

static const uint8_t host[32] = { [6] = 4, [7] = 5, [10] = 6, [29] = 7 };
#else
enum {
	W0, W1, W2, W3,
	RCALL = 16,
	RTAG = 17,  // the current KiB of program, as a full line's tag
	RFLAGS = 25,
	RROOM = 26, // the clocks to the limit, but for those the block has still to take off
	RRAM = 27,
	RCPU = 28,
	RMAP = 29,
};

// Which registers the processor's are in, or 0: those that programs use the most. w4 to w15 are lost in calls.
static const uint8_t host[32] = {
	[1] = 4, [3] = 19, [6] = 5, [7] = 6, [8] = 7, [9] = 8, [10] = 9, [11] = 10, [12] = 11, [13] = 12, [14] = 13, [15] = 14, [16] = 15,
	[17] = 20, [18] = 21, [19] = 22, [29] = 23, [31] = 24,
};
#endif

enum { REGS = offsetof(struct V810, r), TAGS = offsetof(struct V810, tag), CLOCK = offsetof(struct V810, clock) };

static uint8_t* stubExit;     // w0 the address, w1 what the last instruction was
static uint8_t* stubExitLink; // and w2 the link's number
static uint8_t* stubLeft;     // everything is in place
static uint8_t* stubDispatch; // w0 the address
static uint8_t* stubDispatchUncached;
static uint8_t* stubMiss[V810JIT_MISS_MOST + 1]; // by the clocks a word takes: w0 a word's address, w1 which of its line's words
static uint8_t* stubLoad;     // w0 the address, w1 the kind, w2 the info
static uint8_t* stubStore;    // w0 the address, w1 the value, w2 the info, w3 the kind
static uint8_t* stubWritten;  // w0 the address, w1 the size, w2 the info
static uint8_t* stubStep;     // w0 the address, w1 the next, w2 the info
static uint8_t* stubAgain;    // w0 the branch's address
#ifdef V810_OWN_BUS
static uint8_t* stubMissed;   // w0 the word's address, w1 the clocks ahead, w2 the info
#ifdef V810JIT_PROGRAM
static uint8_t* stubRun;      // w0 the address, w1 and w3 the run, w2 the info
static uint8_t* stubJumped;   // w2 the info
#endif
#endif
#ifdef V810JIT_STORES_AT
static uint8_t* stubQuiet[V810JIT_KINDS][2]; // loads by their kind, and whether one went right before: w0 the address, w2 the info
#endif

#define BYTES(p) ((uint8_t*) (p))
#define CODE(p) ((a64ins*) (void*) (p))

static uint32_t backendFlags(uint32_t psw) {
	return (psw & V810_Z ? 1u << F_Z : 0) | (psw & V810_S ? 1u << F_N : 0) | (psw & V810_OV ? 1u << F_V : 0) | (psw & V810_CY ? 1u << F_C : 0);
}

static uint32_t backendPsw(uint32_t flags) {
	return (flags >> F_Z & 1) * V810_Z | (flags >> F_N & 1) * V810_S | (flags >> F_V & 1) * V810_OV | (flags >> F_C & 1) * V810_CY;
}

static void backendLink(uint8_t* site, const void* to) {
	a64_link(CODE(site), to);
}

// --- What the emitter hasn't ---

static void emitTest(struct A64* e, int rn, uint32_t mask) {
#ifdef __x86_64__
	int const h = x64In(e, rn, X64_S0);
	xTestI(X(e), 4, R(h), mask);
#elif defined(__arm__)
	uint32_t const low = ~mask >> __builtin_ctz(~mask);
	if (immEncode(mask) >= 0) {
		A32(aDpI(&a_, C_AL, D_TST, true, 0, rn, mask));
	} else if (!(low & (low + 1))) {
		// All but some bits in a row: turned round to the top, and out
		int const from = __builtin_ctz(~mask), many = __builtin_popcount(~mask);
		if (from) {
			A32(aDpR(&a_, C_AL, D_MOV, false, R12, 0, rn, S_ROR, from); aDpR(&a_, C_AL, D_MOV, true, R12, 0, R12, S_LSR, many));
		} else {
			A32(aDpR(&a_, C_AL, D_MOV, true, R12, 0, rn, S_LSR, many));
		}
	} else {
		A32(aMovI(&a_, R12, mask); aDpR(&a_, C_AL, D_TST, true, 0, rn, R12, S_LSL, 0));
	}
#else
	a64(e, 0x7200001F | (uint32_t) a64_logimm32(mask) << 10 | (uint32_t) rn << 5);
#endif
}

// The flags as they are, into a register
static void emitGetFlags(struct A64* e, int rd) {
#ifdef __x86_64__
	int const h = x64Out(rd, X64_S0);
	e8(X(e), 0x9C);
	xPop(X(e), h);
	x64Put(e, rd, h);
#elif defined(__arm__)
	A32(aMrs(&a_, rd));
#else
	a64(e, 0xD53B4200 | (uint32_t) rd);
#endif
}

static bool emitFits(uint32_t v) { // a logical instruction's immediate
#ifdef __x86_64__
	return v != 0;
#elif defined(__arm__)
	return immEncode(v) >= 0;
#else
	return a64_logimm32(v) >= 0;
#endif
}

// By small offsets that may be negative
static void emitLoadX(struct A64* e, int rt, int rn, int off) {
#ifdef __x86_64__
	a64_ldr_x(e, rt, rn, (uint32_t) off);
#elif defined(__arm__)
	(void) rn;
	A32(aMovI(&a_, R12, e->map - 256); aLdr(&a_, rt, R12, 256 + off));
#else
	a64(e, 0xF8400000 | ((uint32_t) off & 0x1FF) << 12 | (uint32_t) rn << 5 | (uint32_t) rt);
#endif
}

static void emitLoadW(struct A64* e, int rt, int rn, int off) {
#ifdef __x86_64__
	a64_ldr_w(e, rt, rn, (uint32_t) off);
#elif defined(__arm__)
	emitLoadX(e, rt, rn, off);
#else
	a64(e, 0xB8400000 | ((uint32_t) off & 0x1FF) << 12 | (uint32_t) rn << 5 | (uint32_t) rt);
#endif
}

static void emitStoreW(struct A64* e, int rt, int rn, int off) {
#ifdef __x86_64__
	a64_str_w(e, rt, rn, (uint32_t) off);
#elif defined(__arm__)
	(void) rn;
	A32(aMovI(&a_, R12, e->map - 256); aStr(&a_, rt, R12, 256 + off));
#else
	a64(e, 0xB8000000 | ((uint32_t) off & 0x1FF) << 12 | (uint32_t) rn << 5 | (uint32_t) rt);
#endif
}

static __attribute__((unused)) void emitStoreB(struct A64* e, int rt, int rn, int off) {
#ifdef __x86_64__
	a64_strb_w(e, rt, rn, (uint32_t) off);
#elif defined(__arm__)
	(void) rn;
	A32(aMovI(&a_, R12, e->map - 256); aStrb(&a_, rt, R12, 256 + off));
#else
	a64(e, 0x38000000 | ((uint32_t) off & 0x1FF) << 12 | (uint32_t) rn << 5 | (uint32_t) rt);
#endif
}

// A load by its kind from the machine's memory
static void emitLoad(struct A64* e, unsigned access, int rt, int rm) {
	switch (access) {
	case V810JIT_32: a64_ldr_w_reg(e, rt, RRAM, rm); break;
#ifdef __x86_64__
	case V810JIT_S8: a64_ldrb_w_reg(e, rt, RRAM, rm); a64_sxtb_w(e, rt, rt); break;
	default: a64_ldrh_w_reg(e, rt, RRAM, rm); a64_sxth_w(e, rt, rt); break;
#elif defined(__arm__)
	case V810JIT_S8: A32(aMemHR(&a_, true, H_SBYTE, rt, RRAM, rm)); break;
	default: A32(aMemHR(&a_, true, H_SHALF, rt, RRAM, rm)); break;
#else
	case V810JIT_S8: a64(e, 0x38E06800 | (uint32_t) rm << 16 | RRAM << 5 | (uint32_t) rt); break;
	default: a64(e, 0x78E06800 | (uint32_t) rm << 16 | RRAM << 5 | (uint32_t) rt); break;
#endif
	}
}

// Whether there's code from around the address in w0, into w3
static void emitMapped(struct A64* e) {
#ifdef __arm__
	A32(aMovI(&a_, R12, e->map); emit32(&a_, cond(C_AL) | 0x07D00020 | R12 << 16 | W3 << 12 | V810JIT_PAGE << 7 | W0)); // LDRB w3, [r12, w0, LSR #5]
#else
	a64_lsr_w_imm(e, W3, W0, V810JIT_PAGE);
	a64_ldrb_w_reg(e, W3, RMAP, W3);
#endif
}

static void emitTo(a64ins* site, const void* to) {
	a64_patch(site, CODE(to));
}

static void emitGo(struct A64* e, const void* to) {
	emitTo(a64_b(e), to);
}

static void emitCall(struct A64* e, const void* to) {
	emitTo(a64_bl(e), to);
}

// --- Stubs ---

static bool lost(int h) { // in a call
#ifdef __arm__
	(void) h;
	return false;
#else
	return h < 19;
#endif
}

// Whether this one and the next go in one instruction
static bool paired(unsigned n, bool all) {
#ifdef __aarch64__
	_Static_assert(REGS + 4 * 31 < 256, "in reach of a pair");
	return n < 31 && host[n + 1] && (all || lost(host[n + 1]));
#else
	(void) n;
	(void) all;
	return false;
#endif
}

#ifndef __aarch64__
static void a64_stp_w(struct A64* e, int rt, int rt2, int rn, int off) { // (never asked for)
	(void) e, (void) rt, (void) rt2, (void) rn, (void) off;
}
#define a64_ldp_w a64_stp_w
#endif

static void saveRegs(struct A64* e, bool all) {
	for (unsigned n = 1; n < 32; n++) {
		if (host[n] && (all || lost(host[n]))) {
			if (paired(n, all)) {
				a64_stp_w(e, host[n], host[n + 1], RCPU, REGS + 4 * (int) n);
				n++;
				continue;
			}
			a64_str_w(e, host[n], RCPU, REGS + 4 * n);
		}
	}
}

static void loadRegs(struct A64* e, bool all) {
	for (unsigned n = 1; n < 32; n++) {
		if (host[n] && (all || lost(host[n]))) {
			if (paired(n, all)) {
				a64_ldp_w(e, host[n], host[n + 1], RCPU, REGS + 4 * (int) n);
				n++;
				continue;
			}
			a64_ldr_w(e, host[n], RCPU, REGS + 4 * n);
		}
	}
}

static uint8_t* helper(struct A64* e, const void* function, bool all, bool store) {
	uint8_t* const at = BYTES(e->p);
#ifdef __arm__
	A32(aPush(&a_, 1u << R12 | 1u << LR));
	saveRegs(e, all);
	emitStoreW(e, W2, RMAP, HEAD(info));
	if (all) {
		emitStoreW(e, RFLAGS, RMAP, HEAD(flags));
	}
	// The machine, the address, and either a word or two that are one of 64 bits
	a64_mov_w(e, W2, W1);
	a64_mov_w(e, W1, W0);
	(void) store;
	emitLoadW(e, W0, RMAP, HEAD(limit));
	a64_sub_w(e, W0, W0, RROOM);
	a64_str_w(e, W0, RCPU, CLOCK);
	emitLoadX(e, W0, RMAP, HEAD(f));
	A32(aMovI(&a_, R12, (uintptr_t) function); aBlx(&a_, R12));
	loadRegs(e, all);
	emitLoadW(e, RROOM, RMAP, HEAD(room));
	if (all) {
		emitLoadW(e, RFLAGS, RMAP, HEAD(flags));
	}
	A32(aPop(&a_, 1u << R12 | 1u << PC));
	return at;
#else
	a64_stp_x_pre(e, RTAG, 30, SP, -16);
	saveRegs(e, all);
	emitStoreW(e, W2, RMAP, HEAD(info));
	if (all) {
		emitStoreW(e, RFLAGS, RMAP, HEAD(flags));
	}
	if (store) {
		a64_lsl_x_imm(e, W3, W3, 32);
		a64_mov_w(e, W1, W1);
		a64_add_x(e, W2, W3, W1);
	} else {
		a64_mov_w(e, W2, W1);
	}
	a64_mov_w(e, W1, W0);
	emitLoadW(e, W0, RMAP, HEAD(limit));
	a64_sub_w(e, W0, W0, RROOM);
	a64_str_w(e, W0, RCPU, CLOCK);
	emitLoadX(e, W0, RMAP, HEAD(f));
	a64_mov_x_imm(e, RCALL, (uintptr_t) function);
	a64_call_c(e, RCALL);
	loadRegs(e, all);
	emitLoadW(e, RROOM, RMAP, HEAD(room));
	if (all) {
		emitLoadW(e, RFLAGS, RMAP, HEAD(flags));
	}
	a64_ldp_x_post(e, RTAG, 30, SP, 16);
	a64_ret(e);
	return at;
#endif
}

// Words not in the instruction cache, at so many clocks each
static void missStub(struct A64* e, unsigned clocks) {
	stubMiss[clocks] = BYTES(e->p);
#ifdef __arm__
	A32(aPush(&a_, 1u << W0 | 1u << LR));
#else
	a64_stp_x_pre(e, W0, 30, SP, -16);
#endif
	a64_ubfm_w(e, W2, W0, 3, 9);
	a64_add_x_lsl(e, W2, RCPU, W2, 2);
	a64_ldr_w(e, W3, W2, TAGS);
	a64_eor_w(e, W0, W0, W3);
	a64_lsr_w_imm(e, W0, W0, 10);
	a64_and_w_imm(e, W3, W3, 3);
	a64_cmp_w_imm(e, W0, 0);
	a64_mov_w_imm(e, W0, 0);
	a64_csel_w(e, W3, W3, W0, A64_EQ); // the words it has
	a64_mvn_w(e, W0, W3);
	a64_and_w(e, W1, W1, W0);
	a64_orr_w(e, W3, W3, W1);
#ifdef __arm__
	A32(aPop(&a_, 1u << W0 | 1u << LR));
#else
	a64_ldp_x_post(e, W0, 30, SP, 16);
#endif
	a64_lsr_w_imm(e, W0, W0, 10);
	a64_lsl_w_imm(e, W0, W0, 10);
	a64_orr_w(e, W0, W0, W3);
	a64_str_w(e, W0, W2, TAGS);
	a64_lsr_w_imm(e, W0, W1, 1);
	a64_and_w_imm(e, W1, W1, 1);
	a64_add_w(e, W0, W0, W1);
	a64_mov_w(e, W1, W0);
	unsigned bit = 1;
	while (bit * 2 <= clocks) {
		bit *= 2;
	}
	while (bit >>= 1) {
		a64_add_w(e, W0, W0, W0);
		if (clocks & bit) {
			a64_add_w(e, W0, W0, W1);
		}
	}
	a64_sub_w(e, RROOM, RROOM, W0);
	a64_ret(e);
}

#ifdef V810JIT_STORES_AT
// A load from the RAM when nothing else wants the bus and nothing is due so soon that the block would be left: all of it
// here, with no register lost. Any other goes on to stubLoad.
static uint8_t* quietLoad(struct A64* e, unsigned kind, bool row) {
	uint8_t* const at = BYTES(e->p);
	uint32_t const size = kind == V810JIT_32 ? 4 : kind == V810JIT_S16 ? 2 : 1, after = V810JIT_AFTER_LOAD(row);
	a64_mov_w_imm(e, W3, V810JIT_RAM_AT);
	a64_eor_w(e, W3, W0, W3);
	emitTest(e, W3, ~(uint32_t) (V810JIT_RAM_SIZE - 1) | (size - 1));
	a64ins* const elsewhere = a64_bcond(e, A64_NE);
	a64_ldrb_w(e, W1, RCPU, V810JIT_STORES_AT);
	a64ins* const stores = a64_cbnz_w(e, W1);
	emitStoreW(e, RROOM, RMAP, HEAD(room)); // (one register more)
	emitLoadW(e, W1, RMAP, HEAD(limit));
	a64_sub_w(e, W1, W1, RROOM);
	a64_ubfm_w(e, W3, W2, 0, 15);
	a64_add_w(e, W1, W1, W3);
	// It starts now or when the bus is free
	a64_ldr_w(e, W3, RCPU, V810JIT_FREE_AT);
	a64_cmp_w(e, W1, W3);
	a64ins* const now = a64_bcond(e, A64_GE);
	a64_mov_w(e, W1, W3);
	emitTo(now, e->p);
	a64_ldr_w(e, W3, RCPU, V810JIT_REFRESH_AT);
	a64_cmp_w(e, W1, W3);
	a64ins* const refresh = a64_bcond(e, A64_GE);
	a64_add_w_imm(e, W1, W1, V810JIT_RAM_CLOCKS(size) + after);
	emitLoadW(e, RROOM, RMAP, HEAD(limit));
	a64_sub_w(e, RROOM, RROOM, W1);
	a64_lsr_w_imm(e, W3, W2, 16);
	a64_cmp_w(e, RROOM, W3);
	a64ins* const due = a64_bcond(e, A64_LE);
	a64_ubfm_w(e, W3, W2, 0, 15);
	a64_add_w(e, RROOM, RROOM, W3);
	if (after) {
		a64_sub_w_imm(e, W1, W1, after);
	}
	a64_str_w(e, W1, RCPU, V810JIT_FREE_AT);
	a64_mov_w_imm(e, W3, V810JIT_RAM_AT);
	a64_eor_w(e, W3, W0, W3);
	emitLoad(e, kind, W0, W3);
#ifdef __arm__
	a64_mov_w_imm(e, W1, 0); // (as what a helper gives back: not to leave)
#endif
	a64_ret(e);
	emitTo(refresh, e->p);
	emitTo(due, e->p);
	emitLoadW(e, RROOM, RMAP, HEAD(room));
	emitTo(elsewhere, e->p);
	emitTo(stores, e->p);
	a64_mov_w_imm(e, W1, kind | (row ? V810JIT_ROW : 0u) << 4);
	emitGo(e, stubLoad);
	return at;
}
#endif

static void stubs(struct Jit* j, struct A64* e) {
	j->enter = (void (*)(void*, void*)) (void*) e->p;
#ifdef __arm__
	A32(aPush(&a_, 0x4FF8)); // r3 to r11 and lr
#else
	a64_stp_x_pre(e, 29, 30, SP, -96);
	a64_stp_x(e, 19, 20, SP, 16);
	a64_stp_x(e, 21, 22, SP, 32);
	a64_stp_x(e, 23, 24, SP, 48);
	a64_stp_x(e, 25, 26, SP, 64);
	a64_stp_x(e, 27, 28, SP, 80);
	a64_mov_x(e, RMAP, W0);
#endif
	emitLoadX(e, RCPU, RMAP, HEAD(cpu));
	emitLoadX(e, RRAM, RMAP, HEAD(ram));
	emitLoadW(e, RROOM, RMAP, HEAD(room));
	emitLoadW(e, RFLAGS, RMAP, HEAD(flags));
	loadRegs(e, true);
	a64_br(e, W1);

	stubExitLink = BYTES(e->p);
	emitStoreW(e, W2, RMAP, HEAD(link));
	stubExit = BYTES(e->p);
	emitStoreW(e, W0, RMAP, HEAD(pc));
	emitStoreW(e, W1, RMAP, HEAD(after));
	emitStoreW(e, RFLAGS, RMAP, HEAD(flags));
	saveRegs(e, true);
	a64ins* const out = a64_b(e);
	stubLeft = BYTES(e->p);
	a64_mov_w_imm(e, W0, 1);
	emitStoreW(e, W0, RMAP, HEAD(raw));
	emitTo(out, e->p);
	emitStoreW(e, RROOM, RMAP, HEAD(room));
#ifdef __arm__
	A32(aPop(&a_, 0x8FF8));
#else
	a64_ldp_x(e, 19, 20, SP, 16);
	a64_ldp_x(e, 21, 22, SP, 32);
	a64_ldp_x(e, 23, 24, SP, 48);
	a64_ldp_x(e, 25, 26, SP, 64);
	a64_ldp_x(e, 27, 28, SP, 80);
	a64_ldp_x_post(e, 29, 30, SP, 96);
	a64_ret(e);
#endif

	for (unsigned uncached = 0; uncached < 2; uncached++) {
		*(uncached ? &stubDispatchUncached : &stubDispatch) = BYTES(e->p);
		if (uncached) {
			a64_eor_w_imm(e, W0, W0, (uint32_t) VARIANT_UNCACHED << 28);
		}
		a64_lsr_w_imm(e, W1, W0, 1);
		a64_lsr_w_imm(e, W2, W0, 17);
		a64_eor_w(e, W1, W1, W2);
		a64_ubfm_w(e, W1, W1, 0, LOOKUP_BITS - 1);
		emitLoadX(e, W2, RMAP, HEAD(lookup));
		a64_add_x_lsl(e, W2, W2, W1, 4);
		a64_ldr_w(e, W1, W2, offsetof(struct Lookup, pc));
		a64_cmp_w(e, W1, W0);
		a64ins* const none = a64_bcond(e, A64_NE);
		a64_ldr_x(e, W2, W2, offsetof(struct Lookup, code));
		a64_br(e, W2);
		emitTo(none, e->p);
		if (uncached) {
			a64_eor_w_imm(e, W0, W0, (uint32_t) VARIANT_UNCACHED << 28);
		}
#ifdef V810_OWN_BUS
		a64_mov_w_imm(e, W1, V810JIT_AFTER(0x06u << 10)); // a JMP's
#else
		a64_mov_w_imm(e, W1, 0);
#endif
		emitGo(e, stubExit);
	}

	for (unsigned clocks = 1; clocks <= V810JIT_MISS_MOST; clocks++) {
		missStub(e, clocks);
	}

	stubLoad = helper(e, (const void*) jitHelpLoad, false, false);
	stubStore = helper(e, (const void*) jitHelpStore, false, true);
#ifdef V810JIT_STORES_AT
	for (unsigned row = 0; row < 2; row++) {
		stubQuiet[V810JIT_S8][row] = quietLoad(e, V810JIT_S8, row);
		stubQuiet[V810JIT_S16][row] = quietLoad(e, V810JIT_S16, row);
		stubQuiet[V810JIT_32][row] = quietLoad(e, V810JIT_32, row);
	}
#endif
	stubWritten = helper(e, (const void*) jitHelpWritten, false, false);
	stubStep = helper(e, (const void*) jitHelpStep, true, false);
	stubAgain = helper(e, (const void*) jitHelpAgain, true, false);
#ifdef V810_OWN_BUS
	stubMissed = helper(e, (const void*) jitHelpMiss, false, false);
#ifdef V810JIT_PROGRAM
	stubRun = helper(e, (const void*) jitHelpRun, false, true);
	stubJumped = helper(e, (const void*) jitHelpJumped, false, false);
#endif
#endif
}

static bool backendInit(struct Jit* j) {
	j->code = BYTES(a64_code_alloc(CODE_SIZE));
	if (!j->code) {
		return false;
	}
	struct A64 e = { .p = CODE(j->code), .end = CODE(j->code + 8192) };
#ifdef __arm__
	e.map = (uintptr_t) j->map;
#endif
	stubs(j, &e);
	if (e.full) {
		return false;
	}
	__builtin___clear_cache((char*) j->code, (char*) e.p);
	j->start = j->code + 8192;
	return true;
}

static void backendFree(struct Jit* j) {
#ifdef __x86_64__
	munmap(j->code - 4096, CODE_SIZE + 4096);
#else
	munmap(j->code, CODE_SIZE);
#endif
}

// --- Blocks ---

// Flags that the last instruction to set them left, not worked out yet: from what they can be got again
enum Late { LATE_NONE, LATE_ADD, LATE_SUB, LATE_LOGIC };

struct Ctx {
	struct Jit* j;
	struct Block* b;
	const struct Inst* in;
	unsigned count, at;
	struct A64 e, c;     // the body, and the cold code
	uint32_t cost;       // clocks not taken from RROOM yet
	uint32_t checked;    // the word of program up to which the cache was looked at
	uint32_t tagBase;    // what RTAG is for, or 1
	enum Late late;
	int lateA, lateB, lateR; // registers, or -1: first, second (or lateImm), and the result
	uint32_t lateImm;
	int fresh;           // the host's flags are the last instruction's: 0 no, or that instruction's Late
	bool failed;
};

static int readReg(struct Ctx* x, struct A64* e, unsigned g, int scratch) {
	if (host[g]) {
		return host[g];
	}
	if (g) {
		a64_ldr_w(e, scratch, RCPU, REGS + 4 * g);
	} else {
		a64_mov_w_imm(e, scratch, 0);
	}
	(void) x;
	return scratch;
}

static int destReg(unsigned g, int scratch) {
	return host[g] ? host[g] : scratch;
}

static void wrote(struct A64* e, unsigned g, int h) {
	if (g && !host[g]) {
		a64_str_w(e, h, RCPU, REGS + 4 * g);
	}
}

static void emitAdd(struct A64* e, int rd, int rn, uint32_t v, int scratch) {
	if (v < 4096) {
		a64_add_w_imm(e, rd, rn, v);
	} else if (0u - v < 4096) {
		a64_sub_w_imm(e, rd, rn, 0u - v);
	} else {
		a64_mov_w_imm(e, scratch, v);
		a64_add_w(e, rd, rn, scratch);
	}
}

static unsigned condReads(unsigned cond) {
	static const uint8_t reads[8] = { V810_OV, V810_CY, V810_Z, V810_CY | V810_Z, V810_S, 0, V810_S | V810_OV, V810_S | V810_OV | V810_Z };
	return reads[cond & 7];
}

#ifdef V810_OWN_BUS
// Whether an instruction is the first of the block in a word of program: having that may be a way out, before it or
// before the one ahead of it (cacheAhead)
static bool asks(const struct Ctx* x, unsigned n) {
	const struct Inst* const i = &x->in[n];
	if (x->b->uncached) {
		return !n || i->run;
	}
	return !n || (i->pc + i->len - 1) >> 2 != (i->pc - 1) >> 2;
}
#endif

// Which of these flags are looked at from an instruction on, before others take their place: in low bits those
// that have to be in RFLAGS, and above 4 those that only a way out needs
static unsigned observed(const struct Ctx* x, unsigned from, unsigned mask) {
	unsigned hard = 0, soft = 0;
	for (unsigned n = from; n < x->count && mask; n++) {
		const struct Inst* const i = &x->in[n];
		soft |= x->b->careful ? mask : 0;
#ifdef V810_OWN_BUS
		soft |= asks(x, n) || (n + 1 < x->count && asks(x, n + 1)) ? mask : 0;
#endif
		switch (i->kind) {
		case K_ADD: case K_SUB: case K_CMP: case K_SHL: case K_SHR: case K_SAR: case K_ADDI: case K_CMPI:
		case K_SHLI: case K_SHRI: case K_SARI: case K_ADDI16:
			mask = 0;
			break;
		case K_MUL: case K_MULU: case K_OR: case K_AND: case K_XOR: case K_NOT: case K_ORI: case K_ANDI: case K_XORI:
			mask &= V810_CY;
			break;
		case K_SETF: hard |= mask & condReads(i->cond); break;
		case K_BCOND: case K_STEP: hard |= mask; break;
		case K_LOAD: case K_STORE: soft |= mask; break;
		default: break;
		}
	}
	return hard | mask | soft << 4;
}

// RFLAGS from the host's flags after an addition or subtraction. other: the host did the other of the two.
static void takeFlags(struct Ctx* x, struct A64* e, enum Late what, bool other) {
	emitGetFlags(e, RFLAGS);
#ifdef __x86_64__
	bool const turn = other;
	x->fresh = turn ? 0 : x->fresh;
#else
	bool const turn = what == LATE_SUB; // its carry after a subtraction is the other way round, however it was made
	(void) x;
	(void) other;
#endif
	(void) what;
	if (turn) {
		a64_eor_w_imm(e, RFLAGS, RFLAGS, 1u << F_C);
	}
}

// The flags of a register that a64_tst_w has just looked at
static void emitGetTested(struct A64* e, int rd) {
	emitGetFlags(e, rd);
#ifdef __arm__
	A32(aDpI(&a_, C_AL, D_BIC, false, rd, rd, 1u << F_C));
#endif
}

// ... and after a logical one: carry stays
static void takeLogic(struct A64* e, int scratch) {
	emitGetTested(e, scratch);
	a64_and_w_imm(e, RFLAGS, RFLAGS, 1u << F_C);
	a64_orr_w(e, RFLAGS, RFLAGS, scratch);
}

// rd (31: only the flags) = rn plus or minus an immediate. Whether the host did the other of the two
static bool emitSet(struct A64* e, bool sub, int rd, int rn, uint32_t v, int scratch) {
	bool const small = v < 4096, other = !small && 0u - v < 4096;
	if (small || other) {
		uint32_t const by = small ? v : 0u - v;
		if (sub != other) {
			if (rd == 31) {
				a64_cmp_w_imm(e, rn, by);
			} else {
				a64_subs_w_imm(e, rd, rn, by);
			}
		} else {
			a64_adds_w_imm(e, rd == 31 ? scratch : rd, rn, by);
		}
	} else {
		a64_mov_w_imm(e, scratch, v);
		if (sub) {
			if (rd == 31) {
				a64_cmp_w(e, rn, scratch);
			} else {
				a64_subs_w(e, rd, rn, scratch);
			}
		} else {
			a64_adds_w(e, rd == 31 ? scratch : rd, rn, scratch);
		}
	}
	return other;
}

// The late flags, worked out again, in either part of the code. w2 and w3 are lost, not w0 and w1.
static void lateFlags(struct Ctx* x, struct A64* e) {
	if (x->late == LATE_NONE) {
		return;
	}
	if (x->late == LATE_LOGIC) {
		int const r = readReg(x, e, (unsigned) x->lateR, W2);
		a64_tst_w(e, r, r);
		takeLogic(e, W2);
		return;
	}
	bool const sub = x->late == LATE_SUB;
	int a;
	if (x->lateA >= 0) {
		a = readReg(x, e, (unsigned) x->lateA, W2);
	} else {
		// The first operand from the result
		int const r = readReg(x, e, (unsigned) x->lateR, W2);
		if (x->lateB < 0) {
			emitAdd(e, W2, r, sub ? x->lateImm : 0u - x->lateImm, W3);
		} else {
			int const b = readReg(x, e, (unsigned) x->lateB, W3);
			(sub ? a64_add_w : a64_sub_w)(e, W2, r, b);
		}
		a = W2;
	}
	bool other = false;
	if (x->lateB < 0) {
		other = emitSet(e, sub, 31, a, x->lateImm, W3);
	} else {
		int const b = readReg(x, e, (unsigned) x->lateB, W3);
		if (sub) {
			a64_cmp_w(e, a, b);
		} else {
			a64_adds_w(e, W3, a, b);
		}
	}
	int const fresh = x->fresh;
	takeFlags(x, e, x->late, other);
	x->fresh = fresh;
}

static void settleFlags(struct Ctx* x) {
	if (x->late != LATE_NONE) {
		lateFlags(x, &x->e);
		x->late = LATE_NONE;
		x->fresh = 0;
	}
}

// Before the instruction writes a register: late flags that need it are worked out, if anything will look at them
static void willWrite(struct Ctx* x, unsigned g) {
	if (x->late == LATE_NONE || !g) {
		return;
	}
	bool const needs = x->late == LATE_LOGIC ? x->lateR == (int) g : x->lateB == (int) g || (x->lateA >= 0 ? x->lateA : x->lateR) == (int) g;
	if (!needs) {
		return;
	}
	if (observed(x, x->at, 15)) {
		settleFlags(x);
	}
	x->late = LATE_NONE;
}

// After a call to a stub, on 32-bit ARM: the tag was in the link register. In the body of the code it's made again where
// it's needed next, and cold code, which goes back to a body that has it, does so at once.
static void retag(struct Ctx* x, struct A64* e) {
#ifdef __arm__
	if (e == &x->e) {
		x->tagBase = 1;
	} else if (x->tagBase != 1) {
		a64_mov_w_imm(e, RTAG, x->tagBase);
	}
#else
	(void) x;
	(void) e;
#endif
}

static uint32_t info(const struct Ctx* x, uint32_t cost, const struct Inst* i) {
	return cost | (uint32_t) (x->b->careful ? 0 : i->rest) << 16;
}

static uint32_t afterOf(const struct Inst* i) {
#ifdef V810_OWN_BUS
	return i->after;
#else
	return i->loaded | (uint32_t) i->stored << 8;
#endif
}

// What a branch or a jump leaves
static uint32_t afterJump(const struct Inst* i) {
#ifdef V810_OWN_BUS
	return i->after;
#else
	(void) i;
	return 0;
#endif
}

// What the exact processor has to know was before the instruction, for a helper that needs it
static void tellBefore(struct Ctx* x, uint32_t before) {
#ifdef V810_OWN_BUS
	a64_mov_w_imm(&x->e, W3, before);
	emitStoreW(&x->e, W3, RMAP, HEAD(after));
#else
	(void) x;
	(void) before;
#endif
}

// A way out from the cold code, with RROOM right
static void coldExit(struct Ctx* x, uint32_t pc, uint32_t after) {
	lateFlags(x, &x->c);
	a64_mov_w_imm(&x->c, W0, pc);
	a64_mov_w_imm(&x->c, W1, after);
	emitGo(&x->c, stubExit);
}

static void coldLink(struct Ctx* x, struct A64* e, uint32_t target, uint32_t after) {
	// (Where no program can be, keys stand for something else)
	if (!V810JIT_SOURCE(x->j->f, pcOf(target))) {
		a64_mov_w_imm(e, W0, target);
		a64_mov_w_imm(e, W1, after);
		emitGo(e, stubExit);
		return;
	}
	target ^= x->b->uncached ? (uint32_t) VARIANT_UNCACHED << 28 : 0;
	uint32_t number;
	struct Link* const l = jitNewLink(x->j, x->b, target, &number);
	if (!l) {
		x->failed = true;
		return;
	}
	l->site = BYTES(a64_link_site(e));
	l->stub = BYTES(x->c.p);
	a64_mov_w_imm(&x->c, W0, pcOf(target));
	a64_mov_w_imm(&x->c, W1, after);
	a64_mov_w_imm(&x->c, W2, number);
	emitGo(&x->c, stubExitLink);
}

static bool looks(const struct Inst* i) { // at the clock, or may leave
	return i->kind == K_LOAD || i->kind == K_STORE || i->kind == K_STEP || i->kind == K_BCOND;
}

static void askedToLeave(struct A64* e) { // w3
#ifdef __arm__
	a64_mov_w(e, W3, W1);
#else
	a64_lsr_x_imm(e, W3, W0, 32);
#endif
}

#ifdef V810_OWN_BUS
// The instruction cache, for a word that an instruction is fetched from, so many clocks after the start of the
// instruction being compiled
static void cacheAhead(struct Ctx* x, uint32_t word, unsigned ahead) {
	if (x->checked != 1 && word <= x->checked) {
		return;
	}
	x->checked = word;
	struct A64* const e = &x->e;
	struct A64* const c = &x->c;
	const struct Inst* const i = &x->in[x->at];
	uint32_t const base = (word & ~1023u) | 3;
	if (x->tagBase != base) {
		a64_mov_w_imm(e, RTAG, base);
		x->tagBase = base;
	}
	a64_ldr_w(e, W0, RCPU, TAGS + 4 * (word >> 3 & 127));
	a64_eor_w(e, W0, W0, RTAG);
	a64ins* miss;
	if (word & 4) {
		a64_cmp_w_imm(e, W0, 1);
		miss = a64_bcond(e, A64_HI);
	} else {
		emitTest(e, W0, 0xFFFFFC01);
		miss = a64_bcond(e, A64_NE);
	}
	x->fresh = 0;
	emitTo(miss, c->p);
	a64_mov_w_imm(c, W0, word);
	a64_mov_w_imm(c, W1, ahead);
	a64_mov_w_imm(c, W2, x->cost | (uint32_t) (x->b->careful ? 0 : i->rest + i->cost + i->wait) << 16);
	emitCall(c, stubMissed);
	retag(x, c);
	askedToLeave(c);
	emitTo(a64_cbz_w(c, W3), e->p);
	coldExit(x, i->pc, x->at ? afterOf(i - 1) : x->b->before);
}
#endif

// The instruction cache, for a word that an instruction is fetched from: the rest of its line at once, if the block
// gets there with nothing looking at the clock before
static void cache(struct Ctx* x, unsigned n, uint32_t word) {
	if (x->b->uncached || (x->checked != 1 && word <= x->checked)) {
		return;
	}
	unsigned need = word & 4 ? 2 : 1;
	x->checked = word;
	if (need == 1 && !x->b->careful) {
		uint32_t const other = word + 4;
		for (unsigned k = n; k < x->count; k++) {
			if (((x->in[k].pc + x->in[k].len - 1) & ~3u) >= other) {
				need = 3;
				x->checked = other;
				break;
			}
			if (looks(&x->in[k])) {
				break;
			}
		}
	}
	struct A64* const e = &x->e;
	uint32_t const base = (word & ~1023u) | 3;
	if (x->tagBase != base) {
		a64_mov_w_imm(e, RTAG, base);
		x->tagBase = base;
	}
	a64_ldr_w(e, W0, RCPU, TAGS + 4 * (word >> 3 & 127));
	a64ins* miss;
	if (need == 3) {
		a64_cmp_w(e, W0, RTAG);
		miss = a64_bcond(e, A64_NE);
	} else {
		a64_eor_w(e, W0, W0, RTAG);
		if (need == 1) {
			emitTest(e, W0, 0xFFFFFC01);
			miss = a64_bcond(e, A64_NE);
		} else {
			a64_cmp_w_imm(e, W0, 1);
			miss = a64_bcond(e, A64_HI);
		}
	}
	x->fresh = 0;
	emitTo(miss, x->c.p);
	a64_mov_w_imm(&x->c, W0, word & ~7u);
	a64_mov_w_imm(&x->c, W1, need);
	emitCall(&x->c, stubMiss[x->b->miss]);
	retag(x, &x->c);
	emitGo(&x->c, e->p);
}

#ifdef V810JIT_PROGRAM
// With the cache off, the fetches from the instruction being compiled on
static void fetches(struct Ctx* x) {
	const struct Inst* const i = &x->in[x->at];
	struct A64* const e = &x->e;
	if (!i->run) {
		return;
	}
	a64_mov_w_imm(e, W0, i->pc);
	a64_mov_w_imm(e, W1, (uint32_t) i->run);
	a64_mov_w_imm(e, W3, (uint32_t) (i->run >> 32));
	a64_mov_w_imm(e, W2, x->cost | (uint32_t) (x->b->careful ? 0 : i->rest + i->cost + i->wait) << 16);
	emitCall(e, stubRun);
	retag(x, e);
	x->fresh = 0;
	askedToLeave(e);
	emitTo(a64_cbnz_w(e, W3), x->c.p);
	coldExit(x, i->pc, x->at ? afterOf(i - 1) : x->b->before);
}

// ... and when a branch on a condition is taken, in either part of the code
static void jumped(struct Ctx* x, struct A64* e) {
	if (x->b->uncached) {
		a64_mov_w_imm(e, W2, x->cost);
		emitCall(e, stubJumped);
		retag(x, e);
	}
}
#endif

static void cacheInst(struct Ctx* x, unsigned n) {
	const struct Inst* const i = &x->in[n];
#ifdef V810JIT_PROGRAM
	if (x->b->uncached) {
		if (n == x->at) {
			fetches(x);
		}
		return;
	}
#endif
#ifdef V810_OWN_BUS
	// (Its second halfword comes after the wait. The next one's first comes after all of this one.)
	unsigned const ahead = n != x->at ? x->in[x->at].wait + x->in[x->at].cost : 0;
	if (i->kind != K_STEP) {
		cacheAhead(x, i->pc & ~3u, ahead);
		cacheAhead(x, (i->pc + i->len - 1) & ~3u, ahead + i->wait);
	}
	return;
#endif
	cache(x, n, i->pc & ~3u);
	cache(x, n, (i->pc + i->len - 1) & ~3u);
}

// After an instruction that sets flags: late (or taken already, from the host's)
static void setLate(struct Ctx* x, enum Late what, int a, int b, uint32_t v, int r) {
	x->late = what;
	x->lateA = a;
	x->lateB = b;
	x->lateImm = v;
	x->lateR = r;
}

static void addSub(struct Ctx* x, const struct Inst* i, bool sub, bool keep, bool immediate, unsigned r1) {
	struct A64* const e = &x->e;
	unsigned const seen = observed(x, x->at + 1, 15);
	x->late = LATE_NONE;
	unsigned const r2 = i->r2;
	enum Late const what = sub ? LATE_SUB : LATE_ADD;
	// (ADDI's first operand is r1, and only its)
	unsigned const first = i->kind == K_ADDI16 ? r1 : r2;
	unsigned const second = r1;
	int const a = readReg(x, e, first, W0);
	int const b = immediate ? -1 : readReg(x, e, second, W1);
	int const d = keep && r2 ? destReg(r2, W2) : W2;
	bool const canLate = seen >> 4 && !(seen & 15) && (keep ? r2 && (immediate || second != r2) : first != 0);
	if (!(seen & 15) && (!seen || canLate)) {
		if (keep) {
			if (immediate) {
				emitAdd(e, d, a, sub ? 0u - i->imm : i->imm, W3);
			} else {
				(sub ? a64_sub_w : a64_add_w)(e, d, a, b);
			}
			wrote(e, r2, d);
		}
		x->fresh = 0;
		if (seen) {
			bool const kept = !keep || first != r2;
			setLate(x, what, kept ? (int) first : -1, immediate ? -1 : (int) second, i->imm, keep ? (int) r2 : -1);
		}
		return;
	}
	bool other = false;
	if (immediate) {
		other = emitSet(e, sub, keep ? d : 31, a, i->imm, W3);
	} else if (sub) {
		if (keep) {
			a64_subs_w(e, d, a, b);
		} else {
			a64_cmp_w(e, a, b);
		}
	} else {
		a64_adds_w(e, d, a, b);
	}
	x->fresh = what;
	takeFlags(x, e, what, other);
	if (keep) {
		wrote(e, r2, d);
	}
}

// d has the result, just made
static void logicFlags(struct Ctx* x, unsigned r2, int d, unsigned seen) {
	struct A64* const e = &x->e;
	x->fresh = 0;
	if (!(seen & 15) && r2) {
		x->late = seen ? LATE_LOGIC : LATE_NONE;
		x->lateR = (int) r2;
		x->lateA = x->lateB = -1;
		return;
	}
	x->late = LATE_NONE;
	if (seen) {
		a64_tst_w(e, d, d);
		takeLogic(e, W3);
#ifndef __x86_64__
		x->fresh = LATE_LOGIC;
#endif
	}
}

static void logic(struct Ctx* x, const struct Inst* i) {
	struct A64* const e = &x->e;
	unsigned const seen = observed(x, x->at + 1, 15);
	if (x->late != LATE_NONE && seen & (V810_CY | V810_CY << 4)) {
		if (x->late == LATE_LOGIC) {
			x->late = LATE_NONE; // the carry is in place
		} else {
			settleFlags(x);
		}
	}
	x->late = LATE_NONE;
	int const d = i->r2 ? destReg(i->r2, W2) : W2;
	int const s = readReg(x, e, i->r1, W0);
	switch (i->kind) {
	case K_NOT: a64_mvn_w(e, d, s); break;
	case K_OR: case K_AND: case K_XOR: {
		int const a = readReg(x, e, i->r2, W1);
		(i->kind == K_OR ? a64_orr_w : i->kind == K_AND ? a64_and_w : a64_eor_w)(e, d, a, s);
		break;
	}
	default:
		if (!i->imm) {
			if (i->kind == K_ANDI) {
				a64_mov_w_imm(e, d, 0);
			} else {
				a64_mov_w(e, d, s);
			}
			break;
		}
		if (emitFits(i->imm)) {
			(i->kind == K_ORI ? a64_orr_w_imm : i->kind == K_ANDI ? a64_and_w_imm : a64_eor_w_imm)(e, d, s, i->imm);
		} else {
			a64_mov_w_imm(e, W1, i->imm);
			(i->kind == K_ORI ? a64_orr_w : i->kind == K_ANDI ? a64_and_w : a64_eor_w)(e, d, s, W1);
		}
		break;
	}
	wrote(e, i->r2, d);
	logicFlags(x, i->r2, d, seen);
}

static void shift(struct Ctx* x, const struct Inst* i) {
	struct A64* const e = &x->e;
	unsigned const seen = observed(x, x->at + 1, 15);
	x->late = LATE_NONE;
	x->fresh = 0;
	int const d = i->r2 ? destReg(i->r2, W2) : W2;
	int const v = readReg(x, e, i->r2, W0);
	bool const left = i->kind == K_SHL || i->kind == K_SHLI, sign = i->kind == K_SAR || i->kind == K_SARI;
	if (i->kind >= K_SHLI) {
		int const by = (int) i->imm;
		if (seen && by) {
			int const bit = left ? 32 - by : by - 1;
			a64_ubfm_w(e, W1, v, bit, bit);
		} else if (seen) {
			a64_mov_w_imm(e, W1, 0);
		}
		if (!by) {
			a64_mov_w(e, d, v);
		} else {
			(left ? a64_lsl_w_imm : sign ? a64_asr_w_imm : a64_lsr_w_imm)(e, d, v, by);
		}
	} else {
		int const r = readReg(x, e, i->r1, W3);
		if (seen) {
			// The last bit out, or none
			if (left) {
				a64_neg_w(e, W1, r);
			} else {
				a64_sub_w_imm(e, W1, r, 1);
			}
			a64_lsrv_w(e, W1, v, W1);
			emitTest(e, r, 31);
			a64_csel_w(e, W1, W1, WZR, A64_NE);
			a64_and_w_imm(e, W1, W1, 1);
		}
		(left ? a64_lslv_w : sign ? a64_asrv_w : a64_lsrv_w)(e, d, v, r);
	}
	wrote(e, i->r2, d);
	if (seen) {
		a64_tst_w(e, d, d);
		emitGetTested(e, RFLAGS);
		if (F_C) {
			a64_lsl_w_imm(e, W1, W1, F_C);
		}
		a64_orr_w(e, RFLAGS, RFLAGS, W1);
	}
}

static void multiply(struct Ctx* x, const struct Inst* i) {
	struct A64* const e = &x->e;
	unsigned const seen = observed(x, x->at + 1, 15);
	if (x->late != LATE_NONE && seen & (V810_CY | V810_CY << 4) && x->late != LATE_LOGIC) {
		settleFlags(x);
	}
	x->late = LATE_NONE;
	x->fresh = 0;
	int const a = readReg(x, e, i->r2, W0), b = readReg(x, e, i->r1, W1);
#ifdef __arm__
	A32(aMull(&a_, i->kind == K_MUL ? M_SMULL : M_UMULL, false, W0, W1, a, b));
	int const high = destReg(30, W1);
	a64_mov_w(e, high, W1);
	wrote(e, 30, high);
	if (i->r2) {
		int const d = destReg(i->r2, W0);
		a64_mov_w(e, d, W0);
		wrote(e, i->r2, d);
	}
	if (seen) {
		a64_tst_w(e, W0, W0);
		takeLogic(e, W3);
		if (i->kind == K_MUL) {
			A32(aDpR(&a_, C_AL, D_CMP, true, 0, W1, W0, S_ASR, 31));
		} else {
			a64_cmp_w_imm(e, W1, 0);
		}
		A32(aDpI(&a_, C_NE, D_ORR, false, RFLAGS, RFLAGS, 1u << F_V));
	}
#else
	(i->kind == K_MUL ? a64_smull : a64_umull)(e, W0, a, b);
	int const high = destReg(30, W1);
	a64_lsr_x_imm(e, high, W0, 32);
	wrote(e, 30, high);
	if (i->r2) {
		int const d = destReg(i->r2, W2);
		a64_mov_w(e, d, W0);
		wrote(e, i->r2, d);
	}
	if (seen) {
		a64_tst_w(e, W0, W0);
		takeLogic(e, W3);
		if (i->kind == K_MUL) {
			a64_sxtw(e, W1, W0);
		} else {
			a64_mov_w(e, W1, W0);
		}
		a64_cmp_x(e, W1, W0);
		a64_cset_w(e, W1, A64_NE);
		a64_lsl_w_imm(e, W1, W1, F_V);
		a64_orr_w(e, RFLAGS, RFLAGS, W1);
	}
#endif
}

// Whether the condition holds: the host's condition if its flags are still the last instruction's, else -1 with
// w0 made nonzero if it does
static int condition(struct Ctx* x, unsigned cond) {
	struct A64* const e = &x->e;
	static const int8_t hosts[8] = { A64_VS, -1, A64_EQ, -1, A64_MI, -1, A64_LT, A64_LE };
	int c = -1;
	if (x->fresh) {
		c = hosts[cond & 7];
		if (x->fresh == LATE_SUB) {
			c = (cond & 7) == 1 ? A64_LO : (cond & 7) == 3 ? A64_LS : c;
		} else if (x->fresh == LATE_ADD) {
			c = (cond & 7) == 1 ? A64_HS : c;
		}
	}
	if (c >= 0) {
		return cond & 8 ? c ^ 1 : c;
	}
	uint32_t const Z = 1u << F_Z, C = 1u << F_C, V = 1u << F_V, N = 1u << F_N;
	int from = RFLAGS;
	uint32_t mask;
	switch (cond & 7) {
	case 0: mask = V; break;
	case 1: mask = C; break;
	case 2: mask = Z; break;
	case 3:
		mask = C;
		a64_lsr_w_imm(e, W0, RFLAGS, F_Z - F_C);
		a64_orr_w(e, W0, W0, RFLAGS);
		from = W0;
		break;
	case 4: mask = N; break;
	default:
		// S other than OV, where the lower of the two is
		mask = F_N > F_V ? V : N;
		a64_lsr_w_imm(e, W0, RFLAGS, F_N > F_V ? F_N - F_V : F_V - F_N);
		a64_eor_w(e, W0, W0, RFLAGS);
		from = W0;
		if ((cond & 7) == 7) {
			int const low = F_N > F_V ? F_V : F_N;
			if (F_Z > low) {
				a64_lsr_w_imm(e, W1, RFLAGS, F_Z - low);
			} else {
				a64_lsl_w_imm(e, W1, RFLAGS, low - F_Z);
			}
			a64_orr_w(e, W0, W0, W1);
		}
		break;
	}
	emitTest(e, from, mask);
	x->fresh = 0;
	return cond & 8 ? A64_EQ : A64_NE;
}

static void takeRoom(struct A64* e, uint32_t cost) {
	if (cost) {
		a64_sub_w_imm(e, RROOM, RROOM, cost);
	}
}

// w0 from an address to where that is in the RAM, or back
static void aim(struct A64* e) {
	if (V810JIT_RAM_AT) {
		a64_mov_w_imm(e, W3, V810JIT_RAM_AT);
		a64_eor_w(e, W0, W0, W3);
	}
}

static void access(struct Ctx* x, const struct Inst* i) {
	struct A64* const e = &x->e;
	struct A64* const c = &x->c;
#ifdef V810_OWN_BUS
	bool const load = i->kind == K_LOAD, port = true; // all of them are the machine's
#else
	bool const load = i->kind == K_LOAD, port = i->access >= V810JIT_IN8;
#endif
	uint32_t const next = i->pc + i->len, cost = x->cost + i->cost;
	int const d = load ? i->r2 ? destReg(i->r2, W2) : W2 : 0;
	int const base = readReg(x, e, i->r1, W0);
	x->fresh = 0;
	emitAdd(e, W0, base, i->imm, W3);
	a64ins* slow = NULL;
	if (!port) {
		// Out of memory, or not aligned
		aim(e);
		emitTest(e, W0, ~(uint32_t) (V810JIT_RAM_SIZE - 1) | (i->access == V810JIT_32 ? 3 : i->access == V810JIT_16 || i->access == V810JIT_S16 ? 1 : 0));
		slow = a64_bcond(e, A64_NE);
		takeRoom(e, V810JIT_RAM_WAITS(i->access));
		if (load) {
			emitLoad(e, i->access, d, W0);
			wrote(e, i->r2, d);
		} else {
			int const v = readReg(x, e, i->r2, W1);
			(i->access == V810JIT_8 ? a64_strb_w_reg : i->access == V810JIT_16 ? a64_strh_w_reg : a64_str_w_reg)(e, v, RRAM, W0);
			emitMapped(e);
			a64ins* const code = a64_cbnz_w(e, W3);
			emitTo(code, c->p);
			aim(c); // (it's told the address)
			a64_mov_w_imm(c, W1, i->access == V810JIT_8 ? 1 : i->access == V810JIT_16 ? 2 : 4);
			a64_mov_w_imm(c, W2, info(x, cost, i));
			emitCall(c, stubWritten);
			retag(x, c);
			askedToLeave(c);
			emitTo(a64_cbz_w(c, W3), e->p);
			coldExit(x, next, afterOf(i));
		}
	}
	// The slow way, in line for a port
	struct A64* const s = port ? e : c;
	if (slow) {
		emitTo(slow, c->p);
		aim(c);
	}
#ifdef V810JIT_STORES_AT
	const uint8_t* const quiet = load && !x->b->uncached ? stubQuiet[i->access][V810JIT_IN_ROW(i->variant)] : NULL;
#else
	const uint8_t* const quiet = NULL;
#endif
	if (load) {
#ifdef V810_OWN_BUS
		if (!quiet) {
			a64_mov_w_imm(s, W1, i->access | (uint32_t) i->variant << 4);
		}
#else
		a64_mov_w_imm(s, W1, i->access);
#endif
	} else {
		a64_mov_w(s, W1, readReg(x, s, i->r2, W1));
		a64_mov_w_imm(s, W3, i->access);
	}
	a64_mov_w_imm(s, W2, info(x, cost, i));
	emitCall(s, quiet ? quiet : load ? stubLoad : stubStore);
	retag(x, s);
	askedToLeave(s);
	if (load && i->r2) {
		a64_mov_w(s, d, W0);
		wrote(s, i->r2, d);
	}
	if (port) {
		emitTo(a64_cbnz_w(s, W3), c->p);
	} else {
		emitTo(a64_cbz_w(s, W3), e->p);
	}
	coldExit(x, next, afterOf(i));
}

static void branch(struct Ctx* x, const struct Inst* i, bool last) {
	struct A64* const e = &x->e;
	struct A64* const c = &x->c;
	uint32_t const next = i->pc + i->len;
	settleFlags(x);
	if (i->cond == 13) {
		x->cost += 1;
		if (last) {
			takeRoom(e, x->cost);
			coldLink(x, e, next, afterJump(i));
		}
		return;
	}
	a64ins* past = NULL;
	if (i->cond != 5) {
		int const cond = condition(x, i->cond);
		if (!last) {
			emitTo(a64_bcond(e, cond), c->p);
#ifdef V810JIT_PROGRAM
			jumped(x, c);
#endif
			takeRoom(c, x->cost + V810JIT_JUMP_CLOCKS);
			coldLink(x, c, i->imm, afterJump(i));
			x->cost += 1;
			return;
		}
		past = a64_bcond(e, cond ^ 1);
#ifdef V810JIT_PROGRAM
		jumped(x, e);
#endif
	}
	takeRoom(e, x->cost + V810JIT_JUMP_CLOCKS);
	if (x->b->idle && i->imm <= i->pc) {
		tellBefore(x, afterJump(i));
		a64_mov_w_imm(e, W0, i->pc);
		a64_mov_w_imm(e, W2, 0);
		emitCall(e, stubAgain);
	}
	coldLink(x, e, i->imm, afterJump(i));
	if (past) {
		emitTo(past, e->p);
		takeRoom(e, x->cost + 1);
		coldLink(x, e, next, afterJump(i));
	}
}

static bool backendCompile(struct Jit* j, struct Block* b, const struct Inst* in, unsigned count, unsigned worst) {
	struct Ctx x = { .j = j, .b = b, .in = in, .count = count, .checked = 1, .tagBase = 1,
		.e = { .p = CODE(j->hot), .end = CODE(j->hotEnd) }, .c = { .p = CODE(j->cold), .end = CODE(j->coldEnd) } };
	struct A64* const e = &x.e;
#ifdef __arm__
	e->map = x.c.map = (uintptr_t) j->map;
#endif
	b->entry = j->hot;
	if (!b->careful) {
		a64_cmp_w_imm(e, RROOM, worst);
		emitTo(a64_bcond(e, A64_LE), x.c.p);
		b->late = BYTES(a64_link_site(&x.c));
		coldExit(&x, b->pc, b->before);
	}
#ifndef V810_OWN_BUS
	for (unsigned n = 0; n < count; n++) {
		if (in[n].kind == K_STORE && in[n].access < V810JIT_IN8) {
			a64_mov_w_imm(e, W0, 1);
			emitStoreB(e, W0, RMAP, HEAD(wrote));
			break;
		}
	}
#endif
	bool ended = false;
	for (unsigned n = 0; n < count; n++) {
		const struct Inst* const i = &in[n];
		x.at = n;
		if (b->careful) {
			a64_cmp_w_imm(e, RROOM, x.cost);
			emitTo(a64_bcond(e, A64_LE), x.c.p);
			takeRoom(&x.c, x.cost);
			coldExit(&x, i->pc, n ? afterOf(&in[n - 1]) : b->before);
			x.fresh = 0;
		}
		cacheInst(&x, n);
		// Without the cache each halfword's fetch takes half a word's clocks (which a step on the exact processor counts itself)
		x.cost += b->uncached && i->kind != K_STEP ? i->len / 2 * (b->miss / 2) : 0;
		if (!b->careful && n + 1 < count && (in[n + 1].kind == K_BCOND || in[n + 1].kind == K_SETF) && !looks(i)) {
			cacheInst(&x, n + 1); // so that the flags in between stay
		}
#ifdef V810_OWN_BUS
		x.cost += i->wait;
#endif
		int d;
		switch (i->kind) {
		case K_MOV: case K_MOVI: case K_MOVEA: case K_MOVHI:
			x.cost += 1;
			if (!i->r2) {
				break;
			}
			willWrite(&x, i->r2);
			d = destReg(i->r2, W2);
			if (i->kind == K_MOVI || ((i->kind == K_MOVEA || i->kind == K_MOVHI) && !i->r1)) {
				a64_mov_w_imm(e, d, i->imm);
			} else if (i->kind == K_MOV) {
				a64_mov_w(e, d, readReg(&x, e, i->r1, W0));
			} else {
				emitAdd(e, d, readReg(&x, e, i->r1, W0), i->imm, W3);
			}
			wrote(e, i->r2, d);
			break;
		case K_ADD: addSub(&x, i, false, true, false, i->r1); x.cost += 1; break;
		case K_SUB: addSub(&x, i, true, true, false, i->r1); x.cost += 1; break;
		case K_CMP: addSub(&x, i, true, false, false, i->r1); x.cost += 1; break;
		case K_ADDI: addSub(&x, i, false, true, true, 0); x.cost += 1; break;
		case K_CMPI: addSub(&x, i, true, false, true, 0); x.cost += 1; break;
		case K_ADDI16: addSub(&x, i, false, true, true, i->r1); x.cost += 1; break;
		case K_SHL: case K_SHR: case K_SAR: case K_SHLI: case K_SHRI: case K_SARI:
			shift(&x, i);
			x.cost += 1;
			break;
		case K_OR: case K_AND: case K_XOR: case K_NOT: case K_ORI: case K_ANDI: case K_XORI:
			logic(&x, i);
			x.cost += 1;
			break;
		case K_MUL: case K_MULU:
			multiply(&x, i);
			x.cost += 13;
			break;
		case K_SETF: {
			x.cost += 1;
			if (!i->r2) {
				break;
			}
			settleFlags(&x);
			d = destReg(i->r2, W2);
			if ((i->cond & 7) == 5) {
				a64_mov_w_imm(e, d, i->cond == 5);
			} else {
				a64_cset_w(e, d, condition(&x, i->cond));
			}
			wrote(e, i->r2, d);
			break;
		}
		case K_LOAD:
			willWrite(&x, i->r2);
			access(&x, i);
			x.cost += i->cost;
			break;
		case K_STORE:
			access(&x, i);
			x.cost += i->cost;
			break;
		case K_STEP:
			settleFlags(&x);
			tellBefore(&x, n ? afterOf(i - 1) : b->before);
			a64_mov_w_imm(e, W0, i->pc);
			a64_mov_w_imm(e, W1, i->pc + i->len);
			a64_mov_w_imm(e, W2, info(&x, x.cost, i));
			emitCall(e, stubStep);
			retag(&x, e);
#ifdef __arm__
			a64_orr_w(e, W0, W0, W1);
			emitTo(a64_cbnz_w(e, W0), x.c.p);
#else
			emitTo(a64_cbnz_x(e, W0), x.c.p);
#endif
			emitGo(&x.c, stubLeft);
			x.fresh = 0;
			break;
		case K_JR: case K_JAL:
			if (i->kind == K_JAL) {
				willWrite(&x, 31);
				d = destReg(31, W2);
				a64_mov_w_imm(e, d, i->pc + 4);
				wrote(e, 31, d);
			}
			settleFlags(&x);
			takeRoom(e, x.cost + V810JIT_JUMP_CLOCKS);
			coldLink(&x, e, i->imm, afterJump(i));
			ended = true;
			break;
		case K_JMP: {
			settleFlags(&x);
			takeRoom(e, x.cost + V810JIT_JUMP_CLOCKS);
			int const r = readReg(&x, e, i->r1, W0);
			a64_and_w_imm(e, W0, r, ~1u);
			emitGo(e, b->uncached ? stubDispatchUncached : stubDispatch);
			ended = true;
			break;
		}
		default: // K_BCOND
			branch(&x, i, n + 1 == count);
			ended = n + 1 == count;
			break;
		}
	}
	if (!ended) {
		settleFlags(&x);
		takeRoom(e, x.cost);
		const struct Inst* const last = &in[count - 1];
#ifdef V810_OWN_BUS
		coldLink(&x, e, keyAfter(j->f, b->end, afterOf(last)), afterOf(last));
#else
		coldLink(&x, e, jitKey(j->f, b->end, last->loaded, last->stored) ^ (b->uncached ? (uint32_t) VARIANT_UNCACHED << 28 : 0), afterOf(last));
#endif
	}
	if (e->full || x.c.full || x.failed) {
		return false;
	}
	uint8_t* const hot = j->hot;
	uint8_t* const cold = j->cold;
	j->hot = (uint8_t*) (((uintptr_t) e->p + 15) & ~(uintptr_t) 15);
	j->cold = (uint8_t*) (((uintptr_t) x.c.p + 3) & ~(uintptr_t) 3);
	__builtin___clear_cache((char*) hot, (char*) j->hot);
	__builtin___clear_cache((char*) cold, (char*) j->cold);
	for (unsigned n = 0; n < b->outs; n++) {
		backendLink(b->out[n].site, b->out[n].stub);
	}
	const char* const dump = getenv(V810JIT_ENV "DUMP"); // a file for each block's code, its body and then its cold part
	if (dump) {
		static unsigned number;
		char name[512];
		snprintf(name, sizeof name, "%s/%05u-%08X%s", dump, number++, b->pc, b->careful ? "c" : "");
		FILE* const o = fopen(name, "wb");
		if (o) {
			fwrite(hot, 1, (size_t) (j->hot - hot), o);
			fwrite(cold, 1, (size_t) (j->cold - cold), o);
			fclose(o);
		}
	}
	return true;
}
