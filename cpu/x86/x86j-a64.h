/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// x86j.inc's operations on AArch64. The program's registers are in W19 to W26, what is worked with in W9 W10 W11, the flags' operands in W12
// to W15, the clocks left in W5; X2 and X3 have the maps of what can be read and written, X4 the places known, X7 the pages, X27 the frame and X28 the
// memory. W16, W17 and W6 are the operations' own.

static uint8_t const jHost_[] = { 19, 20, 21, 22, 23, 24, 25, 26, 9, 10, 11, 12, 13, 14, 15 };
static uint8_t const jCc_[] = { C_EQ, C_NE, C_LO, C_HS, C_LS, C_HI, C_LT, C_GE, C_LE, C_GT };
#define E_ (&j_.e)
#define H_(r) (jHost_[r])
enum { JR_READABLE = 2, JR_WRITABLE = 3, JR_LOOKUP = 4, JR_LEFT = 5, JR_OTHER = 6, JR_TLB = 7, JR_X = 16, JR_Y = 17, JR_FRAME = 27, JR_RAM = 28 };

static void jLoadFrame(int d, unsigned at) { aLdr(E_, H_(d), JR_FRAME, at); }
static void jStoreFrame(unsigned at, int s) { aStr(E_, H_(s), JR_FRAME, at); }
static void jStoreI(unsigned at, unsigned n, uint32_t value) {
	int from = ZR;
	if (value) {
		from = JR_X;
		aMovImm(E_, from, value);
	}
	if (n == 4) {
		aStr(E_, from, JR_FRAME, at);
	} else {
		aStrh(E_, from, JR_FRAME, at);
	}
}

static uint32_t jDp_(enum X86jOp op) { return op == J_ADD ? A_ADD : op == J_SUB ? A_SUB : op == J_AND ? A_AND : op == J_OR ? A_ORR : A_EOR; }
static void jOpI_(enum X86jOp op, int d, int a, uint32_t value) {
	if (op == J_ADD || op == J_SUB) {
		aAddImm(E_, d, a, (int32_t) (op == J_ADD ? value : -value), JR_X);
	} else if (!aLogicImm(E_, op == J_AND ? A_AND_IMM : op == J_OR ? A_ORR_IMM : A_EOR_IMM, d, a, value)) {
		aMovImm(E_, JR_X, value);
		aDp(E_, jDp_(op), d, a, JR_X, S_LSL, 0);
	}
}
static void jChangeFrame(enum X86jOp op, unsigned at, uint32_t value) {
	aLdr(E_, JR_Y, JR_FRAME, at);
	jOpI_(op, JR_Y, JR_Y, value);
	aStr(E_, JR_Y, JR_FRAME, at);
}
static void jMov(int d, int s) {
	if (d != s) {
		aMov(E_, H_(d), H_(s));
	}
}
static void jMovI(int d, uint32_t value) { aMovImm(E_, H_(d), value); }
static void jOp(enum X86jOp op, int d, int a, int b) { aDp(E_, jDp_(op), H_(d), H_(a), H_(b), S_LSL, 0); }
static void jOpI(enum X86jOp op, int d, int a, uint32_t value) { jOpI_(op, H_(d), H_(a), value); }
static void jAndI(int d, int a, uint32_t value) { jOpI(J_AND, d, a, value); }
static void jNot(int d, int a) { aMvn(E_, H_(d), H_(a)); }
static void jShiftI(enum X86jOp op, int d, int a, unsigned by) {
	if (!by) {
		jMov(d, a);
	} else if (op == J_SHL) {
		aLslImm(E_, H_(d), H_(a), by);
	} else if (op == J_SHR) {
		aLsrImm(E_, H_(d), H_(a), by);
	} else if (op == J_SAR) {
		aAsrImm(E_, H_(d), H_(a), by);
	} else {
		aRorImm(E_, H_(d), H_(a), by);
	}
}
// By a register's count, 1 to 31
static void jShift(enum X86jOp op, int d, int a, int by) { aDp(E_, op == J_SHL ? A_LSLV : op == J_SHR ? A_LSRV : A_ASRV, H_(d), H_(a), H_(by), S_LSL, 0); }
// d = the 32 bits of high:low from bit `from` on, 1 to 31
static void jExtract(int d, int high, int low, unsigned from) { emit32(E_, 0x13800000 | (uint32_t) H_(low) << 16 | from << 10 | (uint32_t) H_(high) << 5 | H_(d)); }
static void jExtend(int d, int s, unsigned n, bool isSigned) {
	if (!isSigned) {
		aUbfx(E_, H_(d), H_(s), 0, 8 * n);
	} else if (n == 1) {
		aSxtb(E_, H_(d), H_(s));
	} else {
		aSxth(E_, H_(d), H_(s));
	}
}
static void jHigh(int d, int s) { aUbfx(E_, H_(d), H_(s), 8, 8); }
static void jInsert(int d, int s, unsigned at, unsigned bits) { aBfi(E_, H_(d), H_(s), at, bits); }
static int jWorking(int d, int s, unsigned n) {
	(void) d;
	(void) n;
	return s;
}
static void jAddShifted(int d, int a, int b, unsigned scale) { aDp(E_, A_ADD, H_(d), H_(a), H_(b), S_LSL, scale); }
static void jAddFrame(int d, int a, unsigned at) {
	aLdr(E_, JR_X, JR_FRAME, at);
	aDp(E_, A_ADD, H_(d), H_(a), JR_X, S_LSL, 0);
}
static void jMul(int d, int a, int b) { aMadd(E_, H_(d), H_(a), H_(b), ZR); }
static void jMulWide(int low, int high, int a, int b, bool isSigned) {
	if (isSigned) {
		aSmull(E_, JR_X, H_(a), H_(b));
	} else {
		aUmull(E_, JR_X, H_(a), H_(b));
	}
	aMov(E_, H_(low), JR_X);
	aLsrImmX(E_, H_(high), JR_X, 32);
}
static void jSwap(int d) { aRev(E_, H_(d), H_(d)); }

// --- Memory

static uint8_t* jCheck(int address, unsigned n, unsigned map) {
	int from = H_(address);
	if (n > 1) {
		aDpImm(E_, A_ADD_IMM | W64, JR_X, from, n - 1);
		from = JR_X;
	}
	aLsrImmX(E_, JR_X, from, 12);
	aLdst(E_, L_LDRB, JR_X, map == offsetof(struct X86jFrame, readable) ? JR_READABLE : JR_WRITABLE, JR_X, L_LSL);
	return aCbnz(E_, JR_X, NULL);
}
static void jRawLoad(int d, int address, unsigned n) { aLdst(E_, n == 1 ? L_LDRB : n == 2 ? L_LDRH : L_LDR, H_(d), JR_RAM, H_(address), L_UXTW); }
static void jRawStore(int address, int s, unsigned n) { aLdst(E_, n == 1 ? L_STRB : n == 2 ? L_STRH : L_STR, H_(s), JR_RAM, H_(address), L_UXTW); }
static void jLoadAt(int d, uint32_t at, unsigned n) {
	aMovImm(E_, JR_X, at);
	aLdst(E_, n == 1 ? L_LDRB : n == 2 ? L_LDRH : L_LDR, H_(d), JR_RAM, JR_X, L_UXTW);
}

// --- Page tables

enum { J_TRANSLATE_STORES = 0 };
// J_T0 = where an address is, if its page is known and lets it; the operand's last byte is compared, so not over a page's end
static unsigned jTranslate(int address, unsigned n, uint32_t want, uint8_t* sites[2]) {
	int end = H_(address);
	aUbfx(E_, JR_X, end, 12, X86_DATA_PAGE_BITS);
	aDp(E_, A_ADD | W64, JR_X, JR_TLB, JR_X, S_LSL, 3);
	aLdpW(E_, JR_X, JR_Y, JR_X, 0);
	if (n > 1) {
		aDpImm(E_, A_ADD_IMM, JR_OTHER, end, n - 1);
		end = JR_OTHER;
	}
	aDp(E_, A_EOR, JR_X, JR_X, end, S_LSL, 0);
	aMovImm(E_, JR_OTHER, want);
	aDp(E_, A_BIC, JR_OTHER, JR_OTHER, JR_Y, S_LSL, 0);
	aDp(E_, A_ORR, JR_OTHER, JR_OTHER, JR_X, S_LSR, 12);
	sites[0] = aCbnz(E_, JR_OTHER, NULL);
	aBfi(E_, JR_Y, H_(address), 0, 12);
	aMov(E_, H_(J_T0), JR_Y);
	return 1;
}
// Whether a page of code is known to be at a place, with those rights
static unsigned jSame(uint32_t page, uint32_t place, uint32_t rights, uint8_t* sites[2]) {
	aLdrX(E_, JR_X, JR_TLB, (X86_DATA_PAGES + (page >> 12 & (X86_CODE_PAGES - 1))) * 8);
	aMovImm64(E_, JR_Y, (uint64_t) (place | rights) << 32 | page | 1);
	aDp(E_, A_EOR | W64, JR_X, JR_X, JR_Y, S_LSL, 0);
	// (Of the entry only the place and the rights asked for)
	aMovImm64(E_, JR_Y, (uint64_t) (0xfffff000 | rights) << 32 | 0xffffffff);
	aDp(E_, A_ANDS | W64, ZR, JR_X, JR_Y, S_LSL, 0);
	sites[0] = aBcond(E_, C_NE, NULL);
	return 1;
}

// --- Going elsewhere

static void jCompareI_(int x, uint32_t value) {
	if (value < 0x1000) {
		aDpImm(E_, A_SUBS_IMM, ZR, H_(x), value);
	} else if (-value < 0x1000) {
		aDpImm(E_, A_ADDS_IMM, ZR, H_(x), -value);
	} else {
		aMovImm(E_, JR_X, value);
		aDp(E_, A_SUBS, ZR, H_(x), JR_X, S_LSL, 0);
	}
}
static uint8_t* jBranch(enum X86jCond cond, int x, int y) {
	aDp(E_, A_SUBS, ZR, H_(x), H_(y), S_LSL, 0);
	return aBcond(E_, jCc_[cond], NULL);
}
static uint8_t* jBranchI(enum X86jCond cond, int x, uint32_t value) {
	if (!value && cond == J_EQ) {
		return aCbz(E_, H_(x), NULL);
	}
	if (!value && cond == J_NE) {
		return aCbnz(E_, H_(x), NULL);
	}
	jCompareI_(x, value);
	return aBcond(E_, jCc_[cond], NULL);
}
static void jTruth(int d, enum X86jCond cond, int x, int y) {
	aDp(E_, A_SUBS, ZR, H_(x), H_(y), S_LSL, 0);
	aCset(E_, H_(d), jCc_[cond]);
}
static void jTruthI(int d, enum X86jCond cond, int x, uint32_t value) {
	jCompareI_(x, value);
	aCset(E_, H_(d), jCc_[cond]);
}
static uint8_t* jJump(const void* to) { return aB(E_, to); }
static void jHere(uint8_t* site) { patchHere(E_, site); }
static void jPatch(uint8_t* site, const void* to) { patchBranch(site, to); }
// The first instruction of a block becomes a jump elsewhere
static void jDivert(uint8_t* at, const void* to) {
	uint32_t const jump = 0x14000000;
	memcpy(at, &jump, 4);
	patchBranch(at, to);
}
static void jFlush(void* from, void* to) { __builtin___clear_cache((char*) from, (char*) to); }

// The clocks of a block, all at once: the jump is made when there aren't as many
static uint8_t* jCharge(uint32_t clocks) {
	aDpImm(E_, A_SUBS_IMM, JR_LEFT, JR_LEFT, clocks);
	return aBcond(E_, C_MI, NULL);
}
static void jRefund(uint32_t clocks) { aDpImm(E_, A_ADD_IMM, JR_LEFT, JR_LEFT, clocks); }
static void jRefundBy(int s) { aDp(E_, A_ADD, JR_LEFT, JR_LEFT, H_(s), S_LSL, 0); }
// What a multiplication by this takes less than the longest: a clock for each bit it hasn't, but for the last three
static void jRefundBits(int by, bool isSigned) {
	if (isSigned) {
		aDp(E_, A_EOR, JR_X, H_(by), H_(by), S_ASR, 31);
	}
	aLogicImm(E_, A_ORR_IMM, JR_X, isSigned ? JR_X : H_(by), 4);
	aClz(E_, JR_X, JR_X);
	aDp(E_, A_ADD, JR_LEFT, JR_LEFT, JR_X, S_LSL, 0);
	if (isSigned) {
		aDpImm(E_, A_SUB_IMM, JR_LEFT, JR_LEFT, 1);
	}
}
static void jLeave(enum X86jReason why) {
	aMovImm(E_, 0, (uint32_t) why);
	aB(E_, x86j_.leave);
}
// To the code for the address in J_T0, if it is known; else on
static void jLook(unsigned table, uint32_t view) {
	int from = JR_LOOKUP;
	if (table != offsetof(struct X86jFrame, lookup)) {
		from = JR_Y;
		aLdrX(E_, from, JR_FRAME, table);
	}
	aAndBits(E_, JR_X, H_(J_T0), 0, (unsigned) __builtin_ctz(X86J_LOOKUP));
	aDp(E_, A_ADD | W64, JR_X, from, JR_X, S_LSL, 4);
	aLdpW(E_, JR_Y, JR_OTHER, JR_X, 0);
	aDp(E_, A_SUBS, ZR, JR_Y, H_(J_T0), S_LSL, 0);
	uint8_t* const other = aBcond(E_, C_NE, NULL);
	aDpImm(E_, A_SUBS_IMM, ZR, JR_OTHER, view);
	uint8_t* const another = aBcond(E_, C_NE, NULL);
	aLdrX(E_, JR_X, JR_X, 8);
	aBr(E_, JR_X);
	jHere(other);
	jHere(another);
}
// A helper: everything is as it was after it. The jump is made when it says no
static void* jHelp_[J_CALLS];
static void jCall(unsigned which) { aBl(E_, jHelp_[which]); }
static uint8_t* jRefused(void) { return aCbnz(E_, JR_Y, NULL); }

static void jOwn_(void) {
	aLdrX(E_, JR_READABLE, JR_FRAME, offsetof(struct X86jFrame, readable));
	aLdrX(E_, JR_WRITABLE, JR_FRAME, offsetof(struct X86jFrame, writable));
	aLdrX(E_, JR_LOOKUP, JR_FRAME, offsetof(struct X86jFrame, lookup));
	aLdrX(E_, JR_TLB, JR_FRAME, offsetof(struct X86jFrame, tlb));
	aLdr(E_, JR_LEFT, JR_FRAME, offsetof(struct X86jFrame, left));
}
static void jStubs(void* const helpers[J_CALLS]) {
	static unsigned const slots[] = { offsetof(struct X86jFrame, a), offsetof(struct X86jFrame, b), offsetof(struct X86jFrame, c), offsetof(struct X86jFrame, s) };
	x86j_.enter = E_->p;
	aPush(E_, 29, 30, 96);
	for (int i = 0; i < 5; i++) {
		aStp(E_, 19 + 2 * i, 20 + 2 * i, 16 + 16 * i);
	}
	aMovX(E_, JR_X, 0);
	aMovImm64(E_, JR_FRAME, (uint64_t) (uintptr_t) x86jFrame_);
	aLdrX(E_, JR_RAM, JR_FRAME, offsetof(struct X86jFrame, ram));
	jOwn_();
	for (unsigned i = 0; i < 8; i++) {
		jLoadFrame((int) i, offsetof(struct X86jFrame, r) + 4 * i);
	}
	for (unsigned i = 0; i < 4; i++) {
		jLoadFrame(J_A + (int) i, slots[i]);
	}
	aBr(E_, JR_X);
	x86j_.leave = E_->p;
	for (unsigned i = 0; i < 8; i++) {
		jStoreFrame(offsetof(struct X86jFrame, r) + 4 * i, (int) i);
	}
	for (unsigned i = 0; i < 4; i++) {
		jStoreFrame(slots[i], J_A + (int) i);
	}
	aStr(E_, JR_LEFT, JR_FRAME, offsetof(struct X86jFrame, left));
	for (int i = 0; i < 5; i++) {
		aLdp(E_, 19 + 2 * i, 20 + 2 * i, 16 + 16 * i);
	}
	aPop(E_, 29, 30, 96);
	aRet(E_);
	for (unsigned h = 0; h < J_CALLS; h++) {
		jHelp_[h] = E_->p;
		aPush(E_, 9, 10, 64);
		aStp(E_, 11, 12, 16);
		aStp(E_, 13, 14, 32);
		aStp(E_, 15, 30, 48);
		aStr(E_, JR_LEFT, JR_FRAME, offsetof(struct X86jFrame, left));
		for (unsigned i = 0; i < 4; i++) {
			jStoreFrame(slots[i], J_A + (int) i);
		}
		aMovImm64(E_, JR_X, (uint64_t) (uintptr_t) helpers[h]);
		aBlr(E_, JR_X);
		aUbfx(E_, JR_Y, 0, 0, 1);
		aLdp(E_, 11, 12, 16);
		aLdp(E_, 13, 14, 32);
		aLdp(E_, 15, 30, 48);
		aPop(E_, 9, 10, 64);
		jOwn_();
		aRet(E_);
	}
}
