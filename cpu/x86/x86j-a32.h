/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// x86j.inc's operations on 32-bit ARM, from ARMv7-A on. The program's registers are in R4 to R11, what is worked with in R0 R1 R2 (R1 is lost
// by jCheck, jTranslate, jLook and jRefundBits), the frame at R12 and the memory at LR; there is no room for the flags' operands, which stay in
// the frame. R3 is the operations' own, and LR too when they need another: it is read again after.

static int8_t const jHost_[] = { 4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, -1, -1, -1, -1 };
static uint8_t const jCc_[] = { C_EQ, C_NE, C_LO, C_HS, C_LS, C_HI, C_LT, C_GE, C_LE, C_GT };
#define E_ (&j_.e)
#define JF_(field) ((int32_t) offsetof(struct X86jFrame, field))
enum { JR_T1 = 1, JR_X = 3, JR_FRAME = 12, JR_RAM = 14, JR_Y = 14 };

static int32_t jSlot_(int r) { return r == J_A ? JF_(a) : r == J_B ? JF_(b) : r == J_R ? JF_(c) : JF_(s); }
// A register's value where an instruction can have it; where a result is made, and put away
static int jIn_(int r, int spare) {
	if (jHost_[r] >= 0) {
		return jHost_[r];
	}
	aLdr(E_, spare, JR_FRAME, jSlot_(r));
	return spare;
}
static int jOut_(int r) { return jHost_[r] >= 0 ? jHost_[r] : JR_X; }
static void jPut_(int r) {
	if (jHost_[r] < 0) {
		aStr(E_, JR_X, JR_FRAME, jSlot_(r));
	}
}
static void jRam_(void) { aLdr(E_, JR_RAM, JR_FRAME, JF_(ram)); }

static void jLoadFrame(int d, unsigned at) {
	aLdr(E_, jOut_(d), JR_FRAME, (int32_t) at);
	jPut_(d);
}
static void jStoreFrame(unsigned at, int s) { aStr(E_, jIn_(s, JR_X), JR_FRAME, (int32_t) at); }
static void jStoreI(unsigned at, unsigned n, uint32_t value) {
	aMovI(E_, JR_X, value);
	if (n == 4) {
		aStr(E_, JR_X, JR_FRAME, (int32_t) at);
	} else {
		aMemH(E_, false, H_HALF, JR_X, JR_FRAME, (int32_t) at);
	}
}

static int jDp_(enum X86jOp op) { return op == J_ADD ? D_ADD : op == J_SUB ? D_SUB : op == J_AND ? D_AND : op == J_OR ? D_ORR : D_EOR; }
static void jOpI_(enum X86jOp op, int d, int a, uint32_t value) {
	if (op == J_SUB) {
		op = J_ADD;
		value = -value;
	}
	if (immEncode(value) >= 0) {
		aDpI(E_, C_AL, jDp_(op), false, d, a, value);
	} else if (op == J_ADD && immEncode(-value) >= 0) {
		aDpI(E_, C_AL, D_SUB, false, d, a, -value);
	} else if (op == J_AND && immEncode(~value) >= 0) {
		aDpI(E_, C_AL, D_BIC, false, d, a, ~value);
	} else {
		aMovI(E_, JR_Y, value);
		aDpR(E_, C_AL, jDp_(op), false, d, a, JR_Y, S_LSL, 0);
		jRam_();
	}
}
static void jChangeFrame(enum X86jOp op, unsigned at, uint32_t value) {
	aLdr(E_, JR_X, JR_FRAME, (int32_t) at);
	jOpI_(op, JR_X, JR_X, value);
	aStr(E_, JR_X, JR_FRAME, (int32_t) at);
}
static void jMov(int d, int s) {
	if (d == s) {
		return;
	}
	if (jHost_[d] < 0) {
		aStr(E_, jIn_(s, JR_X), JR_FRAME, jSlot_(d));
	} else if (jHost_[s] < 0) {
		aLdr(E_, jHost_[d], JR_FRAME, jSlot_(s));
	} else {
		aMov(E_, jHost_[d], jHost_[s]);
	}
}
static void jMovI(int d, uint32_t value) {
	aMovI(E_, jOut_(d), value);
	jPut_(d);
}
// d = a op b, b shifted by a constant
static void jOpShifted_(int op, int d, int a, int b, int shift, unsigned by) {
	int const x = jIn_(a, JR_X), y = jIn_(b, JR_Y);
	aDpR(E_, C_AL, op, false, jOut_(d), x, y, shift, (int) by);
	if (y == JR_Y) {
		jRam_();
	}
	jPut_(d);
}
static void jOp(enum X86jOp op, int d, int a, int b) { jOpShifted_(jDp_(op), d, a, b, S_LSL, 0); }
static void jOpI(enum X86jOp op, int d, int a, uint32_t value) {
	jOpI_(op, jOut_(d), jIn_(a, JR_X), value);
	jPut_(d);
}
static void jAndI(int d, int a, uint32_t value) { jOpI(J_AND, d, a, value); }
static void jNot(int d, int a) {
	aDpR(E_, C_AL, D_MVN, false, jOut_(d), 0, jIn_(a, JR_X), S_LSL, 0);
	jPut_(d);
}
static int jShifts_(enum X86jOp op) { return op == J_SHL ? S_LSL : op == J_SHR ? S_LSR : op == J_SAR ? S_ASR : S_ROR; }
static void jShiftI(enum X86jOp op, int d, int a, unsigned by) {
	if (!by) {
		jMov(d, a);
		return;
	}
	aDpR(E_, C_AL, D_MOV, false, jOut_(d), 0, jIn_(a, JR_X), jShifts_(op), (int) by);
	jPut_(d);
}
// By a register's count, 1 to 31
static void jShift(enum X86jOp op, int d, int a, int by) {
	int const x = jIn_(a, JR_X), y = jIn_(by, JR_Y);
	aDpRR(E_, C_AL, D_MOV, false, jOut_(d), 0, x, jShifts_(op), y);
	if (y == JR_Y) {
		jRam_();
	}
	jPut_(d);
}
// d = the 32 bits of high:low from bit `from` on, 1 to 31. d is neither
static void jExtract(int d, int high, int low, unsigned from) {
	aDpR(E_, C_AL, D_MOV, false, JR_X, 0, jIn_(high, JR_X), S_LSL, (int) (32 - from));
	int const y = jIn_(low, JR_Y);
	aDpR(E_, C_AL, D_ORR, false, jOut_(d), JR_X, y, S_LSR, (int) from);
	if (y == JR_Y) {
		jRam_();
	}
	jPut_(d);
}
static void jExtend(int d, int s, unsigned n, bool isSigned) {
	aExtend(E_, n == 1 ? (isSigned ? X_SXTB : X_UXTB) : isSigned ? X_SXTH : X_UXTH, jOut_(d), jIn_(s, JR_X));
	jPut_(d);
}
static void jHigh(int d, int s) {
	aUbfx(E_, jOut_(d), jIn_(s, JR_X), 8, 8);
	jPut_(d);
}
static void jInsert(int d, int s, unsigned at, unsigned bits) { aBfi(E_, jHost_[d], jIn_(s, JR_X), (int) at, (int) bits); }
static int jWorking(int d, int s, unsigned n) {
	(void) d;
	(void) n;
	return s;
}
static void jAddShifted(int d, int a, int b, unsigned scale) { jOpShifted_(D_ADD, d, a, b, S_LSL, scale); }
static void jAddFrame(int d, int a, unsigned at) {
	aLdr(E_, JR_X, JR_FRAME, (int32_t) at);
	aDpR(E_, C_AL, D_ADD, false, jHost_[d], jHost_[a], JR_X, S_LSL, 0);
}
static void jMul(int d, int a, int b) {
	int const x = jIn_(a, JR_X), y = jIn_(b, JR_Y);
	aMul(E_, false, jOut_(d), x, y);
	if (y == JR_Y) {
		jRam_();
	}
	jPut_(d);
}
static void jMulWide(int low, int high, int a, int b, bool isSigned) {
	int const x = jIn_(a, JR_X), y = jIn_(b, JR_Y);
	aMull(E_, isSigned ? M_SMULL : M_UMULL, false, jHost_[low], jHost_[high], x, y);
	if (y == JR_Y) {
		jRam_();
	}
}
static void jSwap(int d) { emit32(E_, 0xe6bf0f30 | (uint32_t) jHost_[d] << 12 | (uint32_t) jHost_[d]); }

// --- Memory

static uint8_t* jCheck(int address, unsigned n, unsigned map) {
	int from = jHost_[address], by = 12;
	if (n > 1) {
		// (Over the end of all addresses is a page more)
		aDpI(E_, C_AL, D_ADD, true, JR_X, from, n - 1);
		aDpR(E_, C_AL, D_MOV, false, JR_X, 0, JR_X, S_ROR, 0);
		from = JR_X;
		by = 11;
	}
	aLdr(E_, JR_T1, JR_FRAME, (int32_t) map);
	emit32(E_, 0xe7d00020 | JR_T1 << 16 | JR_X << 12 | (uint32_t) by << 7 | (uint32_t) from);   // LDRB, the page's
	aDpI(E_, C_AL, D_CMP, true, 0, JR_X, 0);
	return aB(E_, C_NE, NULL);
}
static void jMemory_(bool load, int r, int at, unsigned n) {
	if (n == 2) {
		aMemHR(E_, load, H_HALF, r, JR_RAM, at);
	} else {
		aMemR(E_, load, n == 1, r, JR_RAM, at, 0);
	}
}
static void jRawLoad(int d, int address, unsigned n) {
	jMemory_(true, jOut_(d), jHost_[address], n);
	jPut_(d);
}
static void jRawStore(int address, int s, unsigned n) { jMemory_(false, jIn_(s, JR_X), jHost_[address], n); }
static void jLoadAt(int d, uint32_t at, unsigned n) {
	aMovI(E_, JR_X, at);
	jMemory_(true, jOut_(d), JR_X, n);
	jPut_(d);
}

// --- Page tables

enum { J_TRANSLATE_STORES = 1 };
// J_T0 = where an address is, if its page is known and lets it; the operand's last byte is compared, so not over a page's end
static unsigned jTranslate(int address, unsigned n, uint32_t want, uint8_t* sites[2]) {
	int const from = jHost_[address];
	int end = from;
	aStr(E_, from, JR_FRAME, JF_(at));
	aUbfx(E_, JR_X, from, 12, X86_DATA_PAGE_BITS);
	aLdr(E_, JR_T1, JR_FRAME, JF_(tlb));
	aDpR(E_, C_AL, D_ADD, false, JR_T1, JR_T1, JR_X, S_LSL, 3);
	aLdr(E_, JR_X, JR_T1, 0);
	if (n > 1) {
		aDpI(E_, C_AL, D_ADD, false, JR_Y, from, n - 1);
		end = JR_Y;
	}
	aDpR(E_, C_AL, D_EOR, false, JR_X, JR_X, end, S_LSL, 0);
	aDpR(E_, C_AL, D_MOV, true, JR_X, 0, JR_X, S_LSR, 12);
	if (n > 1) {
		jRam_();
	}
	sites[0] = aB(E_, C_NE, NULL);
	aLdr(E_, JR_T1, JR_T1, 4);
	aDpR(E_, C_AL, D_MVN, false, JR_X, 0, JR_T1, S_LSL, 0);
	aDpI(E_, C_AL, D_TST, true, 0, JR_X, want);
	sites[1] = aB(E_, C_NE, NULL);
	aBfi(E_, JR_T1, from, 0, 12);
	aMov(E_, jHost_[J_T0], JR_T1);
	return 2;
}
// Whether a page of code is known to be at a place, with those rights
static unsigned jSame(uint32_t page, uint32_t place, uint32_t rights, uint8_t* sites[2]) {
	int32_t const at = (int32_t) (X86_DATA_PAGES + (page >> 12 & (X86_CODE_PAGES - 1))) * 8;
	aLdr(E_, JR_T1, JR_FRAME, JF_(tlb));
	aLdr(E_, JR_X, JR_T1, at);
	aLdr(E_, JR_T1, JR_T1, at + 4);
	aMovI(E_, JR_Y, page | 1);
	aDpR(E_, C_AL, D_CMP, true, 0, JR_X, JR_Y, S_LSL, 0);
	sites[0] = aB(E_, C_NE, NULL);
	aMovI(E_, JR_Y, place | rights);
	aDpR(E_, C_AL, D_EOR, false, JR_X, JR_T1, JR_Y, S_LSL, 0);
	aMovI(E_, JR_Y, 0xfffff000 | rights);
	aDpR(E_, C_AL, D_TST, true, 0, JR_X, JR_Y, S_LSL, 0);
	jRam_();
	sites[1] = aB(E_, C_NE, NULL);
	return 2;
}

// --- Going elsewhere

static void jCompare_(int x, int y) {
	int const a = jIn_(x, JR_X), b = jIn_(y, JR_Y);
	aDpR(E_, C_AL, D_CMP, true, 0, a, b, S_LSL, 0);
	if (b == JR_Y) {
		jRam_();
	}
}
static void jCompareI_(int x, uint32_t value) {
	int const a = jIn_(x, JR_X);
	if (immEncode(value) >= 0) {
		aDpI(E_, C_AL, D_CMP, true, 0, a, value);
	} else if (immEncode(-value) >= 0) {
		aDpI(E_, C_AL, D_CMN, true, 0, a, -value);
	} else {
		aMovI(E_, JR_Y, value);
		aDpR(E_, C_AL, D_CMP, true, 0, a, JR_Y, S_LSL, 0);
		jRam_();
	}
}
static uint8_t* jBranch(enum X86jCond cond, int x, int y) {
	jCompare_(x, y);
	return aB(E_, jCc_[cond], NULL);
}
static uint8_t* jBranchI(enum X86jCond cond, int x, uint32_t value) {
	jCompareI_(x, value);
	return aB(E_, jCc_[cond], NULL);
}
static void jSet_(int d, enum X86jCond cond) {
	aDpI(E_, C_AL, D_MOV, false, jOut_(d), 0, 0);
	aDpI(E_, jCc_[cond], D_MOV, false, jOut_(d), 0, 1);
	jPut_(d);
}
static void jTruth(int d, enum X86jCond cond, int x, int y) {
	jCompare_(x, y);
	jSet_(d, cond);
}
static void jTruthI(int d, enum X86jCond cond, int x, uint32_t value) {
	jCompareI_(x, value);
	jSet_(d, cond);
}
static uint8_t* jJump(const void* to) { return aB(E_, C_AL, to); }
static void jHere(uint8_t* site) { patchHere(E_, site); }
static void jPatch(uint8_t* site, const void* to) { patchBranch(site, to); }
// The first instruction of a block becomes a jump elsewhere
static void jDivert(uint8_t* at, const void* to) {
	uint32_t const jump = 0xea000000;
	memcpy(at, &jump, 4);
	patchBranch(at, to);
}
static void jFlush(void* from, void* to) { __builtin___clear_cache((char*) from, (char*) to); }

// The clocks of a block, all at once: the jump is made when there aren't as many
static uint8_t* jCharge(uint32_t clocks) {
	aLdr(E_, JR_X, JR_FRAME, JF_(left));
	if (immEncode(clocks) >= 0) {
		aDpI(E_, C_AL, D_SUB, true, JR_X, JR_X, clocks);
	} else {
		aMovI(E_, JR_Y, clocks);
		aDpR(E_, C_AL, D_SUB, true, JR_X, JR_X, JR_Y, S_LSL, 0);
		jRam_();
	}
	aStr(E_, JR_X, JR_FRAME, JF_(left));
	return aB(E_, C_MI, NULL);
}
static void jRefund(uint32_t clocks) { jChangeFrame(J_ADD, offsetof(struct X86jFrame, left), clocks); }
static void jRefundBy(int s) {
	aLdr(E_, JR_X, JR_FRAME, JF_(left));
	aDpR(E_, C_AL, D_ADD, false, JR_X, JR_X, jHost_[s], S_LSL, 0);
	aStr(E_, JR_X, JR_FRAME, JF_(left));
}
// What a multiplication by this takes less than the longest: a clock for each bit it hasn't, but for the last three
static void jRefundBits(int by, bool isSigned) {
	int const x = jIn_(by, JR_X);
	if (isSigned) {
		aDpR(E_, C_AL, D_EOR, false, JR_T1, x, x, S_ASR, 31);
	}
	aDpI(E_, C_AL, D_ORR, false, JR_T1, isSigned ? JR_T1 : x, 4);
	aClz(E_, JR_T1, JR_T1);
	if (isSigned) {
		aDpI(E_, C_AL, D_SUB, false, JR_T1, JR_T1, 1);
	}
	jRefundBy(J_T1);
}
static void jLeave(enum X86jReason why) {
	aMovI(E_, 0, (uint32_t) why);
	aB(E_, C_AL, x86j_.leave);
}
// To the code for the address in J_T0, if it is known; else on
static void jLook(unsigned table, uint32_t view) {
	int const key = jHost_[J_T0];
	aUbfx(E_, JR_X, key, 0, __builtin_ctz(X86J_LOOKUP));
	aLdr(E_, JR_T1, JR_FRAME, (int32_t) table);
	aDpR(E_, C_AL, D_ADD, false, JR_T1, JR_T1, JR_X, S_LSL, 4);
	aLdr(E_, JR_X, JR_T1, 0);
	aMovI(E_, JR_Y, view);
	aDpR(E_, C_AL, D_CMP, true, 0, JR_X, key, S_LSL, 0);
	aMem(E_, C_EQ, true, false, JR_X, JR_T1, 4);
	aDpR(E_, C_EQ, D_CMP, true, 0, JR_X, JR_Y, S_LSL, 0);
	jRam_();
	aMem(E_, C_EQ, true, false, PC, JR_T1, 8);
}
// A helper: everything but R3 is as it was after it. The jump is made when it says no
static void* jHelp_[J_CALLS];
static void jCall(unsigned which) {
	aBl(E_, jHelp_[which]);
	jRam_();
}
static uint8_t* jRefused(void) { return aB(E_, C_NE, NULL); }

static void jStubs(void* const helpers[J_CALLS]) {
	uint32_t const saved = 0xff8, kept = 0x100f;     // R3 to R11, which is one more than it takes; R0 to R3 and R12
	x86j_.enter = E_->p;
	aPush(E_, saved | 1u << LR);
	aMov(E_, JR_X, 0);
	aMovI(E_, JR_FRAME, (uint32_t) (uintptr_t) x86jFrame_);
	jRam_();
	for (unsigned i = 0; i < 8; i++) {
		jLoadFrame((int) i, offsetof(struct X86jFrame, r) + 4 * i);
	}
	aBx(E_, JR_X);
	x86j_.leave = E_->p;
	for (unsigned i = 0; i < 8; i++) {
		jStoreFrame(offsetof(struct X86jFrame, r) + 4 * i, (int) i);
	}
	aPop(E_, saved | 1u << PC);
	for (unsigned h = 0; h < J_CALLS; h++) {
		jHelp_[h] = E_->p;
		aPush(E_, kept | 1u << LR);
		aMovI(E_, JR_X, (uint32_t) (uintptr_t) helpers[h]);
		aBlx(E_, JR_X);
		aDpI(E_, C_AL, D_TST, true, 0, 0, 1);
		aPop(E_, kept | 1u << PC);
	}
}
