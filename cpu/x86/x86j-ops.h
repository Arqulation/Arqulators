/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// x86j.inc's operations where no code can be made: a block is a row of small operations, and one function in C runs them, each going straight on to
// the next. All else is as with the others (finding blocks, linking them, dropping them, what is left to the interpreter), so it does what they do, to
// the clock.
//
// Those that often come one after another are done as one: the first of them then does what the next ones do too and goes on after them. They stay
// where they are, so a jump to the middle finds what it wants, and what is changed in them later is seen. A block's first one stays by itself, as it
// is made a jump when the block is dropped.

struct X86jDo {
	const void* run;
	uint8_t a, b;
	union {
		struct { uint8_t c, n; };
		int16_t to;                               // a jump within the block: how many further on. Or a place in the frame
	};
	uint32_t imm;                             // (a jump elsewhere: how many bytes further on)
};
_Static_assert(!(sizeof(struct X86jDo) & 3), "a row of them has no gaps");

#define J_WIDTHS(X, N) X(N##1) X(N##2) X(N##4)
#define J_CONDITIONS(X, N) X(N##EQ) X(N##NE) X(N##LO) X(N##HS) X(N##LS) X(N##HI) X(N##LT) X(N##GE) X(N##LE) X(N##GT)
#define J_DOES(X) \
	X(LOADF) X(STOREF) X(STOREI2) X(STOREI4) X(CHANGE_ADD) X(CHANGE_AND) X(CHANGE_OR) X(CHANGE_XOR) X(MOV) X(MOVI) \
	X(ADD) X(SUB) X(AND) X(OR) X(XOR) X(ADDI) X(ANDI) X(ORI) X(XORI) X(NOT) \
	X(SHLI) X(SHRI) X(SARI) X(RORI) X(SHL) X(SHR) X(SAR) X(EXTRACT) X(ZERO1) X(ZERO2) X(SIGN1) X(SIGN2) X(HIGH) X(LOW1) X(HIGH1) X(LOW2) \
	X(ADDSH) X(ADDF) X(MUL) X(UMULL) X(SMULL) X(SWAP) J_WIDTHS(X, CHECKR) J_WIDTHS(X, CHECKW) J_WIDTHS(X, RAWL) J_WIDTHS(X, RAWS) J_WIDTHS(X, AT) \
	X(TRANSLATE) X(SAME) J_CONDITIONS(X, B_) J_CONDITIONS(X, BI_) J_CONDITIONS(X, T_) J_CONDITIONS(X, TI_) \
	X(REFUND) X(REFUNDBY) X(REFUNDU) X(REFUNDS) X(CALL) X(REFUSED) X(CHARGE) X(JUMP) X(LOOK) X(LOOKFAR) X(LEAVE) X(DATA)
enum X86jDoes {
#define X(N) JD_##N,
	J_DOES(X)
#undef X
	JD_KINDS,
};

// What each does. (`o` is the operation, which when it is done with others isn't the one that is run)
#define JW(r) (w[r])
#define JD_GOES(o) do { op = (o) + (o)->to; J_GO(); } while (0)
#define JD_RARE(x) __builtin_expect(!!(x), 0)
#define JD_FRAME(at) ((uint8_t*) f + (at))
#define JDO_LOADF(o) memcpy(&JW((o)->a), JD_FRAME((o)->imm), 4)
#define JDO_STOREF(o) memcpy(JD_FRAME((o)->imm), &JW((o)->a), 4)
#define JDO_STOREI2(o) memcpy(JD_FRAME((o)->to), &(uint16_t) { (uint16_t) (o)->imm }, 2)
#define JDO_STOREI4(o) memcpy(JD_FRAME((o)->to), &(o)->imm, 4)
#define JD_CHANGE(o, OP) do { uint32_t v_; memcpy(&v_, JD_FRAME((o)->to), 4); v_ = v_ OP (o)->imm; memcpy(JD_FRAME((o)->to), &v_, 4); } while (0)
#define JDO_CHANGE_ADD(o) JD_CHANGE(o, +)
#define JDO_CHANGE_AND(o) JD_CHANGE(o, &)
#define JDO_CHANGE_OR(o) JD_CHANGE(o, |)
#define JDO_CHANGE_XOR(o) JD_CHANGE(o, ^)
#define JDO_MOV(o) JW((o)->a) = JW((o)->b)
#define JDO_MOVI(o) JW((o)->a) = (o)->imm
#define JDO_ADD(o) JW((o)->a) = JW((o)->b) + JW((o)->c)
#define JDO_SUB(o) JW((o)->a) = JW((o)->b) - JW((o)->c)
#define JDO_AND(o) JW((o)->a) = JW((o)->b) & JW((o)->c)
#define JDO_OR(o) JW((o)->a) = JW((o)->b) | JW((o)->c)
#define JDO_XOR(o) JW((o)->a) = JW((o)->b) ^ JW((o)->c)
#define JDO_ADDI(o) JW((o)->a) = JW((o)->b) + (o)->imm
#define JDO_ANDI(o) JW((o)->a) = JW((o)->b) & (o)->imm
#define JDO_ORI(o) JW((o)->a) = JW((o)->b) | (o)->imm
#define JDO_XORI(o) JW((o)->a) = JW((o)->b) ^ (o)->imm
#define JDO_NOT(o) JW((o)->a) = ~JW((o)->b)
#define JDO_SHLI(o) JW((o)->a) = JW((o)->b) << (o)->n
#define JDO_SHRI(o) JW((o)->a) = JW((o)->b) >> (o)->n
#define JDO_SARI(o) JW((o)->a) = (uint32_t) ((int32_t) JW((o)->b) >> (o)->n)
#define JDO_RORI(o) JW((o)->a) = JW((o)->b) >> (o)->n | JW((o)->b) << (32 - (o)->n)
#define JDO_SHL(o) JW((o)->a) = JW((o)->b) << (JW((o)->c) & 31)
#define JDO_SHR(o) JW((o)->a) = JW((o)->b) >> (JW((o)->c) & 31)
#define JDO_SAR(o) JW((o)->a) = (uint32_t) ((int32_t) JW((o)->b) >> (JW((o)->c) & 31))
#define JDO_EXTRACT(o) JW((o)->a) = JW((o)->c) >> (o)->n | JW((o)->b) << (32 - (o)->n)
#define JDO_ZERO1(o) JW((o)->a) = (uint8_t) JW((o)->b)
#define JDO_ZERO2(o) JW((o)->a) = (uint16_t) JW((o)->b)
#define JDO_SIGN1(o) JW((o)->a) = (uint32_t) (int8_t) JW((o)->b)
#define JDO_SIGN2(o) JW((o)->a) = (uint32_t) (int16_t) JW((o)->b)
#define JDO_HIGH(o) JW((o)->a) = JW((o)->b) >> 8 & 0xff
#define JDO_LOW1(o) JW((o)->a) = (JW((o)->a) & 0xffffff00) | (uint8_t) JW((o)->b)
#define JDO_HIGH1(o) JW((o)->a) = (JW((o)->a) & 0xffff00ff) | (uint32_t) (uint8_t) JW((o)->b) << 8
#define JDO_LOW2(o) JW((o)->a) = (JW((o)->a) & 0xffff0000) | (uint16_t) JW((o)->b)
#define JDO_ADDSH(o) JW((o)->a) = JW((o)->b) + (JW((o)->c) << (o)->n)
#define JDO_ADDF(o) do { uint32_t v_; memcpy(&v_, JD_FRAME((o)->imm), 4); JW((o)->a) = JW((o)->b) + v_; } while (0)
#define JDO_MUL(o) JW((o)->a) = JW((o)->b) * JW((o)->c)
#define JDO_UMULL(o) do { uint64_t const v_ = (uint64_t) JW((o)->c) * JW((o)->n); JW((o)->a) = (uint32_t) v_; JW((o)->b) = (uint32_t) (v_ >> 32); } while (0)
#define JDO_SMULL(o) do { int64_t const v_ = (int64_t) (int32_t) JW((o)->c) * (int32_t) JW((o)->n); JW((o)->a) = (uint32_t) v_; JW((o)->b) = (uint32_t) ((uint64_t) v_ >> 32); } while (0)
#define JDO_SWAP(o) JW((o)->a) = __builtin_bswap32(JW((o)->a))
// (Memory is looked at by the operand's last byte's page: of what is past the last address there is one more in the maps)
#define JD_CHECK(o, MAP, N) if (JD_RARE(MAP[((uint64_t) JW((o)->a) + (N) - 1) >> 12])) JD_GOES(o)
#define JDO_CHECKR1(o) JD_CHECK(o, readable, 1)
#define JDO_CHECKR2(o) JD_CHECK(o, readable, 2)
#define JDO_CHECKR4(o) JD_CHECK(o, readable, 4)
#define JDO_CHECKW1(o) JD_CHECK(o, writable, 1)
#define JDO_CHECKW2(o) JD_CHECK(o, writable, 2)
#define JDO_CHECKW4(o) JD_CHECK(o, writable, 4)
#define JD_READ(d, at, TYPE) do { TYPE v_; memcpy(&v_, ram + (uint32_t) (at), sizeof(v_)); d = v_; } while (0)
#define JD_WRITE(at, s, TYPE) do { TYPE const v_ = (TYPE) (s); memcpy(ram + (uint32_t) (at), &v_, sizeof(v_)); } while (0)
#define JDO_RAWL1(o) JD_READ(JW((o)->a), JW((o)->b), uint8_t)
#define JDO_RAWL2(o) JD_READ(JW((o)->a), JW((o)->b), uint16_t)
#define JDO_RAWL4(o) JD_READ(JW((o)->a), JW((o)->b), uint32_t)
#define JDO_RAWS1(o) JD_WRITE(JW((o)->b), JW((o)->a), uint8_t)
#define JDO_RAWS2(o) JD_WRITE(JW((o)->b), JW((o)->a), uint16_t)
#define JDO_RAWS4(o) JD_WRITE(JW((o)->b), JW((o)->a), uint32_t)
#define JDO_AT1(o) JD_READ(JW((o)->a), (o)->imm, uint8_t)
#define JDO_AT2(o) JD_READ(JW((o)->a), (o)->imm, uint16_t)
#define JDO_AT4(o) JD_READ(JW((o)->a), (o)->imm, uint32_t)
// a: the address, b: the operand's bytes but one, imm: what the page has to let. (The entry's first word has bit 0 set when it is one)
#define JDO_TRANSLATE(o) do { \
	uint32_t const at_ = JW((o)->a), * const known_ = tlb[at_ >> 12 & (X86_DATA_PAGES - 1)]; \
	if (JD_RARE((known_[0] ^ (at_ + (o)->b)) >> 12 | ((o)->imm & ~known_[1]))) JD_GOES(o); \
	JW(J_T0) = (known_[1] & 0xfffff000) | (at_ & 0xfff); \
} while (0)
// a: the rights, imm: the page; and where it has to be in the next one's imm
#define JDO_SAME(o) do { \
	uint32_t const* const known_ = tlb[X86_DATA_PAGES + ((o)->imm >> 12 & (X86_CODE_PAGES - 1))]; \
	if (JD_RARE((known_[0] ^ ((o)->imm | 1)) | ((known_[1] ^ ((o)[1].imm | (o)->a)) & (0xfffff000 | (o)->a)))) JD_GOES(o); \
} while (0)
#define JD_EQ(x, y) ((x) == (y))
#define JD_NE(x, y) ((x) != (y))
#define JD_LO(x, y) ((x) < (y))
#define JD_HS(x, y) ((x) >= (y))
#define JD_LS(x, y) ((x) <= (y))
#define JD_HI(x, y) ((x) > (y))
#define JD_LT(x, y) ((int32_t) (x) < (int32_t) (y))
#define JD_GE(x, y) ((int32_t) (x) >= (int32_t) (y))
#define JD_LE(x, y) ((int32_t) (x) <= (int32_t) (y))
#define JD_GT(x, y) ((int32_t) (x) > (int32_t) (y))
#define JD_B(o, C) if (JD_##C(JW((o)->a), JW((o)->b))) JD_GOES(o)
#define JD_BI(o, C) if (JD_##C(JW((o)->a), (o)->imm)) JD_GOES(o)
#define JD_T(o, C) JW((o)->a) = JD_##C(JW((o)->b), JW((o)->c))
#define JD_TI(o, C) JW((o)->a) = JD_##C(JW((o)->b), (o)->imm)
#define JDO_B_EQ(o) JD_B(o, EQ)
#define JDO_B_NE(o) JD_B(o, NE)
#define JDO_B_LO(o) JD_B(o, LO)
#define JDO_B_HS(o) JD_B(o, HS)
#define JDO_B_LS(o) JD_B(o, LS)
#define JDO_B_HI(o) JD_B(o, HI)
#define JDO_B_LT(o) JD_B(o, LT)
#define JDO_B_GE(o) JD_B(o, GE)
#define JDO_B_LE(o) JD_B(o, LE)
#define JDO_B_GT(o) JD_B(o, GT)
#define JDO_BI_EQ(o) JD_BI(o, EQ)
#define JDO_BI_NE(o) JD_BI(o, NE)
#define JDO_BI_LO(o) JD_BI(o, LO)
#define JDO_BI_HS(o) JD_BI(o, HS)
#define JDO_BI_LS(o) JD_BI(o, LS)
#define JDO_BI_HI(o) JD_BI(o, HI)
#define JDO_BI_LT(o) JD_BI(o, LT)
#define JDO_BI_GE(o) JD_BI(o, GE)
#define JDO_BI_LE(o) JD_BI(o, LE)
#define JDO_BI_GT(o) JD_BI(o, GT)
#define JDO_T_EQ(o) JD_T(o, EQ)
#define JDO_T_NE(o) JD_T(o, NE)
#define JDO_T_LO(o) JD_T(o, LO)
#define JDO_T_HS(o) JD_T(o, HS)
#define JDO_T_LS(o) JD_T(o, LS)
#define JDO_T_HI(o) JD_T(o, HI)
#define JDO_T_LT(o) JD_T(o, LT)
#define JDO_T_GE(o) JD_T(o, GE)
#define JDO_T_LE(o) JD_T(o, LE)
#define JDO_T_GT(o) JD_T(o, GT)
#define JDO_TI_EQ(o) JD_TI(o, EQ)
#define JDO_TI_NE(o) JD_TI(o, NE)
#define JDO_TI_LO(o) JD_TI(o, LO)
#define JDO_TI_HS(o) JD_TI(o, HS)
#define JDO_TI_LS(o) JD_TI(o, LS)
#define JDO_TI_HI(o) JD_TI(o, HI)
#define JDO_TI_LT(o) JD_TI(o, LT)
#define JDO_TI_GE(o) JD_TI(o, GE)
#define JDO_TI_LE(o) JD_TI(o, LE)
#define JDO_TI_GT(o) JD_TI(o, GT)
#define JDO_REFUND(o) left += (int32_t) (o)->imm
#define JDO_REFUNDBY(o) left += (int32_t) JW((o)->a)
// (What a multiplication by this takes less than the longest: a clock for each bit it hasn't, but for the last three)
#define JDO_REFUNDU(o) left += __builtin_clz(JW((o)->a) | 4)
#define JDO_REFUNDS(o) left += __builtin_clz((JW((o)->a) ^ (uint32_t) ((int32_t) JW((o)->a) >> 31)) | 4) - 1
#define JDO_CALL(o) do { \
	f->left = left; \
	f->a = JW(J_A); \
	f->b = JW(J_B); \
	f->c = JW(J_R); \
	f->s = JW(J_S); \
	refused = jHelpers_[(o)->a](); \
	left = f->left; \
} while (0)
#define JDO_REFUSED(o) if (JD_RARE(refused)) JD_GOES(o)
#define JDO_CHARGE(o) left -= (int32_t) (o)->imm; if (JD_RARE(left < 0)) JD_GOES(o)
#define JDO_JUMP(o) op = (const struct X86jDo*) (const void*) ((const uint8_t*) (o) + (int32_t) (o)->imm); J_GO()
#define JD_LOOK(o, TABLE) do { \
	struct X86jEntry const* const e_ = &TABLE[JW(J_T0) & (X86J_LOOKUP - 1)]; \
	if (e_->ip == JW(J_T0) && e_->view == (o)->imm) { \
		op = (const struct X86jDo*) (const void*) (uintptr_t) e_->code; \
		J_GO(); \
	} \
} while (0)
#define JDO_LOOK(o) JD_LOOK(o, lookup)
#define JDO_LOOKFAR(o) JD_LOOK(o, f->far)
#define JDO_LEAVE(o) why = (enum X86jReason) (o)->imm; goto leave
#define JDO_DATA(o)

// Those done as one. (None has a block's first, or goes on after one that never does)
#define J_PAIRS(X)
#define J_TRIPLES(X)
enum {
	JD_PAIRS_ = JD_KINDS - 1,
#define X(A, B) JD_##A##_##B,
	J_PAIRS(X)
#undef X
#define X(A, B, C) JD_##A##_##B##_##C,
	J_TRIPLES(X)
#undef X
	JD_ALL,
};

static bool (*jHelpers_[J_CALLS])(void);
static const void* const* jLabels_;

#ifdef __clang__
#define J_RUNNER __attribute__((noinline))
#else
#define J_RUNNER __attribute__((noinline, noclone, optimize("no-gcse", "no-crossjumping")))   // (each operation keeps a jump of its own)
#endif
// Runs a block and those after it, and says why it stopped. Without one it only tells where each operation is done
static J_RUNNER enum X86jReason jRun_(const uint8_t* entry) {
	static const void* const labels[JD_ALL] = {
#define X(N) &&do_##N,
		J_DOES(X)
#undef X
#define X(A, B) &&do_##A##_##B,
		J_PAIRS(X)
#undef X
#define X(A, B, C) &&do_##A##_##B##_##C,
		J_TRIPLES(X)
#undef X
	};
	if (!entry) {
		jLabels_ = labels;
		return J_LOOK;
	}
	struct X86jFrame* const f = x86jFrame_;
	uint8_t* const ram = f->ram;
	uint8_t const *const readable = f->readable, *const writable = f->writable;
	uint32_t const (*const tlb)[2] = (uint32_t const (*)[2]) f->tlb;
	struct X86jEntry const* const lookup = f->lookup;
	uint32_t w[J_S + 1];
	const struct X86jDo* op = (const struct X86jDo*) (const void*) entry;
	int32_t left = f->left;
	bool refused = false;
	enum X86jReason why;
	memcpy(w, f->r, sizeof(f->r));
	w[J_T0] = w[J_T1] = w[J_T2] = 0;
	w[J_A] = f->a;
	w[J_B] = f->b;
	w[J_R] = f->c;
	w[J_S] = f->s;
#define J_GO() goto *op->run
	J_GO();
#define X(N) do_##N: { JDO_##N(op); op++; J_GO(); }
	J_DOES(X)
#undef X
#define X(A, B) do_##A##_##B: { JDO_##A(op); JDO_##B(op + 1); op += 2; J_GO(); }
	J_PAIRS(X)
#undef X
#define X(A, B, C) do_##A##_##B##_##C: { JDO_##A(op); JDO_##B(op + 1); JDO_##C(op + 2); op += 3; J_GO(); }
	J_TRIPLES(X)
#undef X
leave:
	memcpy(f->r, w, sizeof(f->r));
	f->a = w[J_A];
	f->b = w[J_B];
	f->c = w[J_R];
	f->s = w[J_S];
	f->left = left;
	return why;
}

// --- Making them

enum { J_ROW = X86J_ROOM / sizeof(struct X86jDo) };
static uint8_t jKinds_[J_ROW];                 // of the block that is made
static struct X86jDo* jPut_(enum X86jDoes kind, int a, int b, int c, unsigned n, uint32_t imm) {
	static struct X86jDo none;
	size_t const at = (size_t) (j_.e.p - j_.e.start) / sizeof(none);
	struct X86jDo* const o = at < J_ROW && j_.e.p + sizeof(none) <= j_.e.end ? (struct X86jDo*) (void*) j_.e.p : &none;
	*o = (struct X86jDo) { .run = jLabels_[kind], .a = (uint8_t) a, .b = (uint8_t) b, .c = (uint8_t) c, .n = (uint8_t) n, .imm = imm };
	if (at < J_ROW) {
		jKinds_[at] = (uint8_t) kind;
	} else {
		j_.e.end = j_.e.start;                    // (too much for a block: it is seen when it's done)
	}
	j_.e.p += sizeof(none);
	return o;
}
static uint8_t* jSite_(struct X86jDo* o) { return (uint8_t*) o; }
static void jFramed_(enum X86jDoes kind, unsigned at, uint32_t value) { jPut_(kind, 0, 0, 0, 0, value)->to = (int16_t) at; }
static inline unsigned jWidth_(unsigned n) { return n >> 1; }

static void jLoadFrame(int d, unsigned at) { jPut_(JD_LOADF, d, 0, 0, 0, at); }
static void jStoreFrame(unsigned at, int s) { jPut_(JD_STOREF, s, 0, 0, 0, at); }
static void jStoreI(unsigned at, unsigned n, uint32_t value) { jFramed_(n == 4 ? JD_STOREI4 : JD_STOREI2, at, value); }
static void jChangeFrame(enum X86jOp op, unsigned at, uint32_t value) {
	jFramed_(op == J_ADD || op == J_SUB ? JD_CHANGE_ADD : op == J_AND ? JD_CHANGE_AND : op == J_OR ? JD_CHANGE_OR : JD_CHANGE_XOR, at, op == J_SUB ? -value : value);
}
static void jMov(int d, int s) {
	if (d != s) {
		jPut_(JD_MOV, d, s, 0, 0, 0);
	}
}
static void jMovI(int d, uint32_t value) { jPut_(JD_MOVI, d, 0, 0, 0, value); }
static void jOp(enum X86jOp op, int d, int a, int b) { jPut_(op == J_ADD ? JD_ADD : op == J_SUB ? JD_SUB : op == J_AND ? JD_AND : op == J_OR ? JD_OR : JD_XOR, d, a, b, 0, 0); }
static void jOpI(enum X86jOp op, int d, int a, uint32_t value) {
	jPut_(op == J_ADD || op == J_SUB ? JD_ADDI : op == J_AND ? JD_ANDI : op == J_OR ? JD_ORI : JD_XORI, d, a, 0, 0, op == J_SUB ? -value : value);
}
static void jAndI(int d, int a, uint32_t value) { jOpI(J_AND, d, a, value); }
static void jNot(int d, int a) { jPut_(JD_NOT, d, a, 0, 0, 0); }
static void jShiftI(enum X86jOp op, int d, int a, unsigned by) {
	if (!by) {
		jMov(d, a);
	} else {
		jPut_(op == J_SHL ? JD_SHLI : op == J_SHR ? JD_SHRI : op == J_SAR ? JD_SARI : JD_RORI, d, a, 0, by, 0);
	}
}
static void jShift(enum X86jOp op, int d, int a, int by) { jPut_(op == J_SHL ? JD_SHL : op == J_SHR ? JD_SHR : JD_SAR, d, a, by, 0, 0); }
// d = the 32 bits of high:low from bit `from` on, 1 to 31
static void jExtract(int d, int high, int low, unsigned from) { jPut_(JD_EXTRACT, d, high, low, from, 0); }
static void jExtend(int d, int s, unsigned n, bool isSigned) { jPut_(isSigned ? (n == 1 ? JD_SIGN1 : JD_SIGN2) : n == 1 ? JD_ZERO1 : JD_ZERO2, d, s, 0, 0, 0); }
static void jHigh(int d, int s) { jPut_(JD_HIGH, d, s, 0, 0, 0); }
static void jInsert(int d, int s, unsigned at, unsigned bits) { jPut_(bits == 16 ? JD_LOW2 : at ? JD_HIGH1 : JD_LOW1, d, s, 0, 0, 0); }
static int jWorking(int d, int s, unsigned n) {
	(void) d;
	(void) n;
	return s;
}
static void jAddShifted(int d, int a, int b, unsigned scale) { jPut_(JD_ADDSH, d, a, b, scale, 0); }
static void jAddFrame(int d, int a, unsigned at) { jPut_(JD_ADDF, d, a, 0, 0, at); }
static void jMul(int d, int a, int b) { jPut_(JD_MUL, d, a, b, 0, 0); }
static void jMulWide(int low, int high, int a, int b, bool isSigned) { jPut_(isSigned ? JD_SMULL : JD_UMULL, low, high, a, (unsigned) b, 0); }
static void jSwap(int d) { jPut_(JD_SWAP, d, 0, 0, 0, 0); }

static uint8_t* jCheck(int address, unsigned n, unsigned map) {
	return jSite_(jPut_((enum X86jDoes) ((map == offsetof(struct X86jFrame, readable) ? JD_CHECKR1 : JD_CHECKW1) + jWidth_(n)), address, 0, 0, 0, 0));
}
static void jRawLoad(int d, int address, unsigned n) { jPut_((enum X86jDoes) (JD_RAWL1 + jWidth_(n)), d, address, 0, 0, 0); }
static void jRawStore(int address, int s, unsigned n) { jPut_((enum X86jDoes) (JD_RAWS1 + jWidth_(n)), s, address, 0, 0, 0); }
static void jLoadAt(int d, uint32_t at, unsigned n) { jPut_((enum X86jDoes) (JD_AT1 + jWidth_(n)), d, 0, 0, 0, at); }

enum { J_TRANSLATE_STORES = 0 };
static unsigned jTranslate(int address, unsigned n, uint32_t want, uint8_t* sites[2]) {
	sites[0] = jSite_(jPut_(JD_TRANSLATE, address, (int) n - 1, 0, 0, want));
	return 1;
}
static unsigned jSame(uint32_t page, uint32_t place, uint32_t rights, uint8_t* sites[2]) {
	sites[0] = jSite_(jPut_(JD_SAME, (int) rights, 0, 0, 0, page));
	jPut_(JD_DATA, 0, 0, 0, 0, place);
	return 1;
}

static uint8_t* jBranch(enum X86jCond cond, int x, int y) { return jSite_(jPut_((enum X86jDoes) (JD_B_EQ + cond), x, y, 0, 0, 0)); }
static uint8_t* jBranchI(enum X86jCond cond, int x, uint32_t value) { return jSite_(jPut_((enum X86jDoes) (JD_BI_EQ + cond), x, 0, 0, 0, value)); }
static void jTruth(int d, enum X86jCond cond, int x, int y) { jPut_((enum X86jDoes) (JD_T_EQ + cond), d, x, y, 0, 0); }
static void jTruthI(int d, enum X86jCond cond, int x, uint32_t value) { jPut_((enum X86jDoes) (JD_TI_EQ + cond), d, x, 0, 0, value); }
static void jPatch(uint8_t* site, const void* to) { ((struct X86jDo*) (void*) site)->imm = (uint32_t) (int32_t) ((const uint8_t*) to - site); }
static uint8_t* jJump(const void* to) {
	uint8_t* const site = jSite_(jPut_(JD_JUMP, 0, 0, 0, 0, 0));
	if (to) {
		jPatch(site, to);
	}
	return site;
}
static void jHere(uint8_t* site) {
	struct X86jDo* const o = (struct X86jDo*) (void*) site;
	if (o->run == jLabels_[JD_JUMP]) {
		jPatch(site, j_.e.p);
	} else {
		o->to = (int16_t) ((j_.e.p - site) / (ptrdiff_t) sizeof(*o));
	}
}
static void jDivert(uint8_t* at, const void* to) {
	((struct X86jDo*) (void*) at)->run = jLabels_[JD_JUMP];
	jPatch(at, to);
}
// A block is done: what is often done together is from now on
static void jFlush(void* from, void* to) {
	static struct { uint16_t kind; uint8_t of[3]; } const rows[] = {
#define X(A, B, C) { JD_##A##_##B##_##C, { JD_##A, JD_##B, JD_##C } },
		J_TRIPLES(X)
#undef X
#define X(A, B) { JD_##A##_##B, { JD_##A, JD_##B, JD_KINDS } },
		J_PAIRS(X)
#undef X
		{ 0, { JD_KINDS } },
	};
	static uint16_t next[sizeof(rows) / sizeof(*rows)], first[JD_KINDS];
	static bool known;
	if (!known) {
		for (unsigned n = sizeof(rows) / sizeof(*rows) - 1; n--;) {
			next[n] = first[rows[n].of[0]];
			first[rows[n].of[0]] = (uint16_t) (n + 1);
		}
		known = true;
	}
	if (from != j_.e.start || to != j_.e.p) {
		return;
	}
	struct X86jDo* const o = (struct X86jDo*) from;
	size_t const count = (size_t) ((uint8_t*) to - (uint8_t*) from) / sizeof(*o);
	for (size_t n = 0; n < count; n++) {
		for (unsigned r = first[jKinds_[n]]; r; r = next[r - 1]) {
			uint8_t const* const of = rows[r - 1].of;
			if (n + 1 < count && of[1] == jKinds_[n + 1] && (of[2] == JD_KINDS || (n + 2 < count && of[2] == jKinds_[n + 2]))) {
				o[n].run = jLabels_[rows[r - 1].kind];
				break;
			}
		}
	}
}

static uint8_t* jCharge(uint32_t clocks) { return jSite_(jPut_(JD_CHARGE, 0, 0, 0, 0, clocks)); }
static void jRefund(uint32_t clocks) { jPut_(JD_REFUND, 0, 0, 0, 0, clocks); }
static void jRefundBy(int s) { jPut_(JD_REFUNDBY, s, 0, 0, 0, 0); }
static void jRefundBits(int by, bool isSigned) { jPut_(isSigned ? JD_REFUNDS : JD_REFUNDU, by, 0, 0, 0, 0); }
static void jLeave(enum X86jReason why) { jPut_(JD_LEAVE, 0, 0, 0, 0, why); }
static void jLook(unsigned table, uint32_t view) { jPut_(table == offsetof(struct X86jFrame, lookup) ? JD_LOOK : JD_LOOKFAR, 0, 0, 0, 0, view); }
static void jCall(unsigned which) { jPut_(JD_CALL, (int) which, 0, 0, 0, 0); }
static uint8_t* jRefused(void) { return jSite_(jPut_(JD_REFUSED, 0, 0, 0, 0, 0)); }
static void jStubs(void* const helpers[J_CALLS]) {
	memcpy(jHelpers_, helpers, sizeof(jHelpers_));
	jRun_(NULL);
}
