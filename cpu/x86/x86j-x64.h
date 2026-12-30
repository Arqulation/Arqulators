/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// x86j.inc's operations on x86-64. The program's registers are in RBX RBP RSI RDI R12-R15, what is worked with in RAX RCX RDX (RCX is lost by
// jCheck and jLook), the flags' operands in R8 R9 R10 and, for J_S, in the frame; the memory is at R11. The frame is near the code, so
// it is reached from the instruction pointer.

static uint8_t const jHost_[] = { RBX, RBP, RSI, RDI, R12, R13, R14, R15, RAX, RCX, RDX, R8, R9, R10 };
static uint8_t const jCc_[] = { CC_E, CC_NE, CC_B, CC_AE, CC_BE, CC_A, CC_L, CC_GE, CC_LE, CC_G };
#define E_ (&j_.e)
#define H_(r) (jHost_[r])

// An instruction with an operand in the frame; `after` is the bytes of its constant
static void jFrame_(int width, const uint8_t* op, int n, int reg, unsigned at, int after) {
	if (width == 2) {
		e8(E_, 0x66);
	}
	int const rex = (width == 8 ? 8 : 0) | (reg & 8 ? 4 : 0);
	if (rex || (width == 1 && reg >= 4)) {
		e8(E_, (uint8_t) (0x40 | rex));
	}
	for (int i = 0; i < n; i++) {
		e8(E_, op[i]);
	}
	e8(E_, (uint8_t) ((reg & 7) << 3 | 5));
	e32(E_, (uint32_t) ((uint8_t*) x86jFrame_ + at - (E_->p + 4 + after)));
}
static void jFrame1_(int width, uint8_t op, int reg, unsigned at) { jFrame_(width, &op, 1, reg, at, 0); }
static void jLoadFrame(int d, unsigned at) { jFrame1_(4, 0x8b, H_(d), at); }
static void jStoreFrame(unsigned at, int s) { jFrame1_(4, 0x89, H_(s), at); }
static void jStoreI(unsigned at, unsigned n, uint32_t value) {
	uint8_t const op = 0xc7;
	jFrame_((int) n, &op, 1, 0, at, (int) n);
	for (unsigned i = 0; i < n; i++) {
		e8(E_, (uint8_t) (value >> 8 * i));
	}
}
static void jFrameI_(int op, unsigned at, uint32_t value) {
	uint8_t const code = 0x81;
	jFrame_(4, &code, 1, op, at, 4);
	e32(E_, value);
}
static void jChangeFrame(enum X86jOp op, unsigned at, uint32_t value) { jFrameI_(op == J_ADD ? X_ADD : op == J_AND ? X_AND : op == J_OR ? X_OR : X_XOR, at, value); }

static void jMov(int d, int s) {
	if (d == s) {
		return;
	}
	if (d == J_S) {
		jStoreFrame(offsetof(struct X86jFrame, s), s);
	} else if (s == J_S) {
		jLoadFrame(d, offsetof(struct X86jFrame, s));
	} else {
		xMovRR(E_, 4, H_(d), H_(s));
	}
}
static void jMovI(int d, uint32_t value) {
	if (d == J_S) {
		jStoreI(offsetof(struct X86jFrame, s), 4, value);
	} else {
		xMovI(E_, H_(d), value);
	}
}
static int jAlu_(enum X86jOp op) { return op == J_ADD ? X_ADD : op == J_SUB ? X_SUB : op == J_AND ? X_AND : op == J_OR ? X_OR : X_XOR; }
static void jOp(enum X86jOp op, int d, int a, int b) {
	if (d == a) {
		xAluRR(E_, jAlu_(op), 4, R(H_(d)), H_(b));
	} else if (op == J_ADD) {
		xLea(E_, 4, H_(d), MI(H_(a), H_(b), 1, 0));
	} else if (d == b) {
		if (op == J_SUB) {
			xNeg(E_, 4, R(H_(d)));
			op = J_ADD;
		}
		xAluRR(E_, jAlu_(op), 4, R(H_(d)), H_(a));
	} else {
		jMov(d, a);
		xAluRR(E_, jAlu_(op), 4, R(H_(d)), H_(b));
	}
}
static void jOpI(enum X86jOp op, int d, int a, uint32_t value) {
	if (op == J_ADD && d != a) {
		xLea(E_, 4, H_(d), M(H_(a), (int32_t) value));
		return;
	}
	jMov(d, a);
	xAluI(E_, jAlu_(op), 4, R(H_(d)), (int32_t) value);
}
static void jAndI(int d, int a, uint32_t value) { jOpI(J_AND, d, a, value); }
static void jNot(int d, int a) { jMov(d, a); xNot(E_, 4, R(H_(d))); }
static void jShiftI(enum X86jOp op, int d, int a, unsigned by) {
	jMov(d, a);
	if (by) {
		xShiftI(E_, op == J_SHL ? X_SHL : op == J_SHR ? X_SHR : op == J_SAR ? X_SAR : X_ROR, 4, R(H_(d)), (int) by);
	}
}
// By a register's count, 1 to 31. d isn't it
static void jShift(enum X86jOp op, int d, int a, int by) {
	jMov(J_T1, by);
	jMov(d, a);
	xShiftCl(E_, op == J_SHL ? X_SHL : op == J_SHR ? X_SHR : X_SAR, 4, R(H_(d)));
}
// d = the 32 bits of high:low from bit `from` on, 1 to 31. d is neither
static void jExtract(int d, int high, int low, unsigned from) {
	jMov(d, low);
	emitOp2(E_, 4, 0x0f, 0xac, H_(high), R(H_(d)));
	e8(E_, (uint8_t) from);
}
static void jExtend(int d, int s, unsigned n, bool isSigned) {
	if (isSigned) {
		xMovsx(E_, H_(d), (int) n, R(H_(s)));
	} else {
		xMovzx(E_, H_(d), (int) n, R(H_(s)));
	}
}
static void jHigh(int d, int s) {
	jShiftI(J_SHR, d, s, 8);
	jExtend(d, d, 1, false);
}
// (s is one of those to work with)
static void jInsert(int d, int s, unsigned at, unsigned bits) {
	if (at) {
		xShiftI(E_, X_ROR, 4, R(H_(d)), (int) at);
	}
	xMovRR(E_, (int) bits / 8, H_(d), H_(s));
	if (at) {
		xShiftI(E_, X_ROL, 4, R(H_(d)), (int) at);
	}
}
// A value in a register to work with
static int jWorking(int d, int s, unsigned n) {
	(void) n;
	jMov(d, s);
	return d;
}
static void jAddShifted(int d, int a, int b, unsigned scale) { xLea(E_, 4, H_(d), MI(H_(a), H_(b), 1 << scale, 0)); }
static void jAddFrame(int d, int a, unsigned at) {
	if (d != a) {
		jLoadFrame(d, at);
		xAluRR(E_, X_ADD, 4, R(H_(d)), H_(a));
	} else {
		jFrame1_(4, 0x03, H_(d), at);
	}
}
static void jMul(int d, int a, int b) {
	if (d == b) {
		b = a;
	} else {
		jMov(d, a);
	}
	xImul(E_, 4, H_(d), R(H_(b)));
}
static void jMulWide(int low, int high, int a, int b, bool isSigned) {
	(void) low;                               // (they are always RAX and RDX)
	(void) high;
	xMovRR(E_, 4, RAX, H_(a));
	xMulWide(E_, 4, R(H_(b)), isSigned);
}
static void jSwap(int d) { xBswap(E_, 4, H_(d)); }

// --- Memory

static uint8_t* jCheck(int address, unsigned n, unsigned map) {
	if (n == 1) {
		xMovRR(E_, 4, RCX, H_(address));
	} else {
		xLea(E_, 8, RCX, M(H_(address), (int32_t) n - 1));
	}
	xShiftI(E_, X_SHR, 8, R(RCX), 12);
	jFrame1_(8, 0x03, RCX, map);
	xAluI(E_, X_CMP, 1, M(RCX, 0), 0);
	return xJcc(E_, CC_NE, NULL);
}
static void jRawLoad(int d, int address, unsigned n) {
	struct Opnd const m = MI(R11, H_(address), 1, 0);
	if (n == 4) {
		xLoad(E_, 4, H_(d), m);
	} else {
		xMovzx(E_, H_(d), (int) n, m);
	}
}
static void jRawStore(int address, int s, unsigned n) { xStore(E_, (int) n, MI(R11, H_(address), 1, 0), H_(s)); }
static void jLoadAt(int d, uint32_t at, unsigned n) {
	if (n == 4) {
		xLoad(E_, 4, H_(d), M(R11, (int32_t) at));
	} else {
		xMovzx(E_, H_(d), (int) n, M(R11, (int32_t) at));
	}
}

// --- Page tables

enum { J_TRANSLATE_STORES = 1 };              // the address is in the frame for the helper
static void jKnown_(void) {
	xShiftI(E_, X_SHR, 4, R(RCX), 12);
	xAluI(E_, X_AND, 4, R(RCX), X86_DATA_PAGES - 1);
	xShiftI(E_, X_SHL, 4, R(RCX), 3);
	jFrame1_(8, 0x03, RCX, offsetof(struct X86jFrame, tlb));
}
// J_T0 = where an address is, if its page is known and lets it; the operand's last byte is compared, so not over a page's end
static unsigned jTranslate(int address, unsigned n, uint32_t want, uint8_t* sites[2]) {
	jStoreFrame(offsetof(struct X86jFrame, at), address);
	xMovRR(E_, 4, RCX, H_(address));
	jKnown_();
	if (n > 1) {
		xLea(E_, 4, RAX, M(H_(address), (int32_t) n - 1));
	} else {
		xMovRR(E_, 4, RAX, H_(address));
	}
	xAluRM(E_, X_XOR, 4, RAX, M(RCX, 0));
	xShiftI(E_, X_SHR, 4, R(RAX), 12);
	sites[0] = xJcc(E_, CC_NE, NULL);
	xLoad(E_, 4, RCX, M(RCX, 4));
	xMovRR(E_, 4, RAX, RCX);
	xNot(E_, 4, R(RAX));
	xTestI(E_, 1, R(RAX), want);
	sites[1] = xJcc(E_, CC_NE, NULL);
	jLoadFrame(J_T0, offsetof(struct X86jFrame, at));
	xAluI(E_, X_AND, 4, R(RAX), 0xfff);
	xAluI(E_, X_AND, 4, R(RCX), -0x1000);
	xAluRR(E_, X_OR, 4, R(RAX), RCX);
	return 2;
}
// Whether a page of code is known to be at a place, with those rights
static unsigned jSame(uint32_t page, uint32_t place, uint32_t rights, uint8_t* sites[2]) {
	jFrame1_(8, 0x8b, RCX, offsetof(struct X86jFrame, tlb));
	int32_t const at = (int32_t) (X86_DATA_PAGES + (page >> 12 & (X86_CODE_PAGES - 1))) * 8;
	xAluI(E_, X_CMP, 4, M(RCX, at), (int32_t) (page | 1));
	sites[0] = xJcc(E_, CC_NE, NULL);
	xLoad(E_, 4, RCX, M(RCX, at + 4));
	xAluI(E_, X_AND, 4, R(RCX), (int32_t) (0xfffff000 | rights));
	xAluI(E_, X_CMP, 4, R(RCX), (int32_t) (place | rights));
	sites[1] = xJcc(E_, CC_NE, NULL);
	return 2;
}

// --- Going elsewhere

static void jCompareI_(int x, uint32_t value) {
	if (value) {
		xAluI(E_, X_CMP, 4, R(H_(x)), (int32_t) value);
	} else {
		xTest(E_, 4, R(H_(x)), H_(x));
	}
}
static uint8_t* jBranch(enum X86jCond cond, int x, int y) {
	xAluRR(E_, X_CMP, 4, R(H_(x)), H_(y));
	return xJcc(E_, jCc_[cond], NULL);
}
static uint8_t* jBranchI(enum X86jCond cond, int x, uint32_t value) {
	jCompareI_(x, value);
	return xJcc(E_, jCc_[cond], NULL);
}
static void jSet_(int d, enum X86jCond cond) {
	xSetcc(E_, jCc_[cond], R(H_(d)));
	jExtend(d, d, 1, false);
}
static void jTruth(int d, enum X86jCond cond, int x, int y) {
	xAluRR(E_, X_CMP, 4, R(H_(x)), H_(y));
	jSet_(d, cond);
}
static void jTruthI(int d, enum X86jCond cond, int x, uint32_t value) {
	jCompareI_(x, value);
	jSet_(d, cond);
}
static uint8_t* jJump(const void* to) { return xJmp(E_, to); }
static void jHere(uint8_t* site) { patchHere(E_, site); }
static void jPatch(uint8_t* site, const void* to) { patchRel32(site, to); }
// The first instruction of a block becomes a jump elsewhere
static void jDivert(uint8_t* at, const void* to) {
	at[0] = 0xe9;
	patchRel32(at + 1, to);
}
static void jFlush(void* from, void* to) { (void) from; (void) to; }

// The clocks of a block, all at once: the jump is made when there aren't as many
static uint8_t* jCharge(uint32_t clocks) {
	jFrameI_(X_SUB, offsetof(struct X86jFrame, left), clocks);
	return xJcc(E_, CC_L, NULL);
}
static void jRefund(uint32_t clocks) { jFrameI_(X_ADD, offsetof(struct X86jFrame, left), clocks); }
static void jRefundBy(int s) { jFrame1_(4, 0x01, H_(s), offsetof(struct X86jFrame, left)); }
// What a multiplication by this takes less than the longest: a clock for each bit it hasn't, but for the last three
static void jRefundBits(int by, bool isSigned) {
	jMov(J_T1, by);
	if (isSigned) {
		jShiftI(J_SAR, J_T1, J_T1, 31);
		jOp(J_XOR, J_T1, J_T1, by);
	}
	jOpI(J_OR, J_T1, J_T1, 4);
	xBsr(E_, 4, RCX, R(RCX));
	xNeg(E_, 4, R(RCX));
	jOpI(J_ADD, J_T1, J_T1, isSigned ? 30 : 31);
	jRefundBy(J_T1);
}
static void jLeave(enum X86jReason why) {
	xMovI(E_, RAX, (uint32_t) why);
	xJmp(E_, x86j_.leave);
}
// To the code for the address in J_T0, if it is known; else on
static void jLook(unsigned table, uint32_t view) {
	xMovRR(E_, 4, RCX, RAX);
	xAluI(E_, X_AND, 4, R(RCX), X86J_LOOKUP - 1);
	xShiftI(E_, X_SHL, 4, R(RCX), 4);
	jFrame1_(8, 0x03, RCX, table);
	xAluRR(E_, X_CMP, 4, M(RCX, 0), RAX);
	uint8_t* const other = xJcc(E_, CC_NE, NULL);
	xAluI(E_, X_CMP, 4, M(RCX, 4), (int32_t) view);
	uint8_t* const another = xJcc(E_, CC_NE, NULL);
	xJmpM(E_, M(RCX, 8));
	jHere(other);
	jHere(another);
}
// A helper: everything but the carry is as it was after it. The jump is made when it says no
static void* jHelp_[J_CALLS];
static void jCall(unsigned which) { xCall(E_, jHelp_[which]); }
static uint8_t* jRefused(void) { return xJcc(E_, CC_B, NULL); }

static uint8_t const jKept_[] = { RAX, RCX, RDX, RSI, RDI, R8, R9, R10, R11 };
static void jStubs(void* const helpers[J_CALLS]) {
	static uint8_t const saved[] = { RBX, RBP, R12, R13, R14, R15 };
	static unsigned const slots[] = { offsetof(struct X86jFrame, a), offsetof(struct X86jFrame, b), offsetof(struct X86jFrame, c) };
	x86j_.enter = E_->p;
	for (unsigned i = 0; i < 6; i++) {
		xPush(E_, saved[i]);
	}
	xAluI(E_, X_SUB, 8, R(RSP), 8);
	xMovRR(E_, 8, RAX, RDI);
	jFrame1_(8, 0x8b, R11, offsetof(struct X86jFrame, ram));
	for (unsigned i = 0; i < 8; i++) {
		jLoadFrame((int) i, offsetof(struct X86jFrame, r) + 4 * i);
	}
	for (unsigned i = 0; i < 3; i++) {
		jLoadFrame(J_A + (int) i, slots[i]);
	}
	xJmpR(E_, RAX);
	x86j_.leave = E_->p;
	for (unsigned i = 0; i < 8; i++) {
		jStoreFrame(offsetof(struct X86jFrame, r) + 4 * i, (int) i);
	}
	for (unsigned i = 0; i < 3; i++) {
		jStoreFrame(slots[i], J_A + (int) i);
	}
	xAluI(E_, X_ADD, 8, R(RSP), 8);
	for (unsigned i = 6; i-- > 0;) {
		xPop(E_, saved[i]);
	}
	xRet(E_);
	for (unsigned h = 0; h < J_CALLS; h++) {
		jHelp_[h] = E_->p;
		for (unsigned i = 0; i < 9; i++) {
			xPush(E_, jKept_[i]);
		}
		// (With the way back that is ten: the stack is as calls want it)
		for (unsigned i = 0; i < 3; i++) {
			jStoreFrame(slots[i], J_A + (int) i);
		}
		xMovI64(E_, RAX, (uint64_t) (uintptr_t) helpers[h]);
		xCallR(E_, RAX);
		xBtI(E_, 4, R(RAX), 0);
		for (unsigned i = 9; i-- > 0;) {
			xPop(E_, jKept_[i]);
		}
		xRet(E_);
	}
}
