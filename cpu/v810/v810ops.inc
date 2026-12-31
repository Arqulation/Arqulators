/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The recompiler's backend for where no code may be made, which v810jit.inc includes: a block becomes operations of 16
// bytes (12 with 32-bit pointers), and one function runs them, each going straight to the next one's code. All about
// blocks is v810jit.inc's: finding and linking them, their careful copies, what's due, changed programs and loops that
// only wait. The registers stay where the machine has them, and the flags are apart while operations run: a value that
// has Z and S, the carry, and OV as another's top bit.
//
// A block has its instructions twice. It starts with a look at whether all its words are in the instruction cache, and
// then runs those that don't look again. Otherwise it runs the others, which look at each word when it's fetched.

struct Op {
	const void* go; // the code that does it. In an operation's second part: where else it may go
	uint32_t imm;
	uint8_t r1, r2;
	uint16_t n;
};

// All of this apart from the recompiler's functions: between them it took their place in a small instruction cache, and made
// the recompiler up to 4% slower on a Cortex-A55 without running once
#if defined(__ELF__)
#define OPS_APART __attribute__((noinline, section(".text.v810ops")))
#else
#define OPS_APART __attribute__((noinline))
#endif

_Static_assert(!(sizeof(struct Op) & 3) && sizeof(struct Op) <= 16, "an operation's size");

#define OP(p) ((struct Op*) (void*) (p))

// Conditions in a branch's own code: all but 5 (always) and 13 (never)
#define OPS_CONDITIONS(X, ...) X(0, __VA_ARGS__) X(1, __VA_ARGS__) X(2, __VA_ARGS__) X(3, __VA_ARGS__) X(4, __VA_ARGS__) \
	X(6, __VA_ARGS__) X(7, __VA_ARGS__) X(8, __VA_ARGS__) X(9, __VA_ARGS__) X(10, __VA_ARGS__) X(11, __VA_ARGS__) \
	X(12, __VA_ARGS__) X(14, __VA_ARGS__) X(15, __VA_ARGS__)

// Those without a condition. With F they set the flags; with I the second operand is imm
#define OPS_PLAIN(X) \
	X(ENTER) X(ENTER_1) X(ENTER_1_MOVI) X(ENTER_2) X(ENTER_2_MOVI) X(ENTER_UNCACHED) X(CHECK) X(MISS) X(CACHE) X(RUN) X(JUMPED) \
	X(GO) X(AGAIN) X(JUMP) X(JUMP_UNCACHED) X(EXIT) X(EXIT_LINK) X(STEP) X(ZERO) \
	X(LATE_ADD) X(LATE_SUB) X(LATE_LOGIC) \
	X(MOV) X(MOVI) X(ADD) X(ADDI) X(SUB) X(ADDF) X(ADDFI) X(SUBF) X(CMP) X(CMPI) \
	X(OR) X(AND) X(XOR) X(NOT) X(ORI) X(ANDI) X(XORI) X(ORF) X(ANDF) X(XORF) X(NOTF) X(ORFI) X(ANDFI) X(XORFI) \
	X(SHL) X(SHR) X(SAR) X(SHLI) X(SHRI) X(SARI) X(SHLF) X(SHRF) X(SARF) X(SHLFI) X(SHRFI) X(SARFI) \
	X(MUL) X(MULU) X(MULF) X(MULUF) X(SETF) \
	X(MOVI_LOAD_S16) X(MOVI_LOAD_32) X(MOVI_ADDI) \
	X(LOAD) X(LOAD_S8) X(LOAD_S16) X(LOAD_32) X(LOAD_ROW_S8) X(LOAD_ROW_S16) X(LOAD_ROW_32) \
	X(STORE) X(STORE_8) X(STORE_16) X(STORE_32)

// A branch: inside a block, or at its end; alone, or with what sets its flags
#define OPS_BRANCHES(X) X(IN) X(IN_CMP) X(IN_CMPI) X(IN_ADDFI) X(END) X(END_CMP) X(END_CMPI) X(END_ADDFI) \
	X(LOAD_S16_END_CMPI)

enum OpCode {
#define X(name) OP_##name,
	OPS_PLAIN(X)
#undef X
#define X(name) OP_##name, OP_##name##_LAST = OP_##name + 15,
	OPS_BRANCHES(X)
#undef X
	OPS
};

static const void* opsCode[OPS];

#define OPS_HEAD(map) ((struct Jit*) (void*) ((char*) (map) - offsetof(struct Jit, map)))

// Runs operations from code on, or with none, says where each one's code is
static OPS_APART void opsRun(void* map, void* code) {
	if (!code) {
#define X(name) opsCode[OP_##name] = &&do_##name;
		OPS_PLAIN(X)
#undef X
#define Y(cond, name) opsCode[OP_##name + cond] = &&do_##name##_##cond;
#define X(name) OPS_CONDITIONS(Y, name)
		OPS_BRANCHES(X)
#undef X
#undef Y
		return;
	}
	struct Jit* const j = OPS_HEAD(map);
	V810JIT_BUS* const f = j->f;
	struct V810* const c = j->h.cpu;
	uint32_t* const r = c->r;
	const struct Op* op = code;
	int32_t room = j->h.room;
	uint32_t zs = j->h.flags & V810_Z ? 0 : j->h.flags & V810_S ? 0x80000000 : 1;
	uint32_t cy = j->h.flags >> 3 & 1, ov = j->h.flags << 29;
	uint32_t a, b, v;

#define NEXT(by) do { op += (by); goto *op->go; } while (0)
#define GOTO(p) do { op = OP(p); goto *op->go; } while (0)
#define PACK() ((uint32_t) !zs | zs >> 31 << 1 | ov >> 31 << 2 | cy << 3)
#define UNPACK(p) (zs = (p) & V810_Z ? 0 : (p) & V810_S ? 0x80000000 : 1, cy = (p) >> 3 & 1, ov = (p) << 29)
#define SET_ADD(x, y, to) (a = (x), b = (y), v = a + b, zs = v, cy = v < a, ov = ~(a ^ b) & (a ^ v), (void) (to))
#define SET_SUB(x, y) (a = (x), b = (y), v = a - b, zs = v, cy = a < b, ov = (a ^ b) & (a ^ v))
#define SET_LOGIC(x) (v = (x), zs = v, ov = 0)
#define CALL(info_, call) (j->h.info = (info_), c->clock = j->h.limit - room, call)

	goto *op->go;

	// --- A block's start ---

do_ENTER: // imm the first word, r1 how many lines, r2 the words wanted of the first and << 2 of the last, n the clocks
	if (__builtin_expect(room <= op->n, 0)) {
		GOTO(op[1].go);
	}
	{
		uint32_t line = op->imm;
		unsigned lines = op->r1, want = op->r2 & 3;
		uint32_t bad = 0;
		while (--lines) {
			bad |= (c->tag[line >> 3 & 127] ^ ((line & ~UINT32_C(1023)) | want)) & (~UINT32_C(1023) | want);
			line += 8;
			want = 3;
		}
		want = op->r2 >> 2;
		bad |= (c->tag[line >> 3 & 127] ^ ((line & ~UINT32_C(1023)) | want)) & (~UINT32_C(1023) | want);
		if (__builtin_expect(bad != 0, 0)) {
			NEXT(op[1].imm);
		}
	}
	NEXT(2);
	// The same for one line and for two, which most blocks are, and with the constant that many begin with
#define LINE_BAD(line, want) ((c->tag[(line) >> 3 & 127] ^ (((line) & ~UINT32_C(1023)) | (want))) & (~UINT32_C(1023) | (want)))
#define ENTER_LINES(bad) \
	if (__builtin_expect(room <= op->n, 0)) { \
		GOTO(op[1].go); \
	} \
	a = op->imm; \
	if (__builtin_expect((bad) != 0, 0)) { \
		NEXT(op[1].imm); \
	}
#define ENTER_BAD_1 LINE_BAD(a, (uint32_t) op->r2 >> 2)
#define ENTER_BAD_2 (LINE_BAD(a, op->r2 & 3u) | LINE_BAD(a + 8, (uint32_t) op->r2 >> 2))
do_ENTER_1: ENTER_LINES(ENTER_BAD_1) NEXT(2);
do_ENTER_2: ENTER_LINES(ENTER_BAD_2) NEXT(2);
do_ENTER_1_MOVI: ENTER_LINES(ENTER_BAD_1) r[op[2].r2] = op[2].imm; NEXT(3);
do_ENTER_2_MOVI: ENTER_LINES(ENTER_BAD_2) r[op[2].r2] = op[2].imm; NEXT(3);
do_ENTER_UNCACHED:
	if (__builtin_expect(room <= op->n, 0)) {
		GOTO(op[1].go);
	}
	NEXT(2);
do_CHECK: // whether something is due before the instruction, in a careful copy
	if (__builtin_expect(room <= op->n, 0)) {
		GOTO(op[1].go);
	}
	NEXT(2);

	// --- The program's words ---

do_MISS: // imm the word: the bus has to be asked for it
#ifdef V810_OWN_BUS
	v = 1u << (op->imm >> 2 & 1);
	if ((c->tag[op->imm >> 3 & 127] & (~UINT32_C(1023) | v)) != ((op->imm & ~UINT32_C(1023)) | v)) {
		uint64_t const leave = CALL(op[1].imm, jitHelpMiss(f, op->imm, op->n));
		room = j->h.room;
		if (leave) {
			GOTO(op[1].go);
		}
	}
#endif
	NEXT(2);
do_CACHE: // imm a line, r1 the words of it, n the clocks for each it hasn't
	{
		uint32_t* const tag = &c->tag[op->imm >> 3 & 127];
		uint32_t const has = (*tag ^ op->imm) & ~UINT32_C(1023) ? 0 : *tag & 3, gets = op->r1 & ~has;
		if (gets) {
			*tag = (op->imm & ~UINT32_C(1023)) | has | gets;
			room -= (int32_t) (((gets >> 1) + (gets & 1)) * op->n);
		}
	}
	NEXT(1);
do_RUN: // imm the address; the run is in the third part
#ifdef V810JIT_PROGRAM
	{
		uint64_t run;
		memcpy(&run, op + 2, sizeof run);
		uint64_t const leave = CALL(op[1].imm, jitHelpRun(f, op->imm, run));
		room = j->h.room;
		if (leave) {
			GOTO(op[1].go);
		}
	}
#endif
	NEXT(3);
do_JUMPED:
#ifdef V810JIT_PROGRAM
	CALL(op->n, jitHelpJumped(f, 0, 0));
	room = j->h.room;
#endif
	NEXT(1);

	// --- Ways on ---

do_GO:
	room -= op->n;
	GOTO(op[1].go);
do_AGAIN: // imm the branch's address, and what it leaves in the second part
	room -= op->n;
#ifdef V810_OWN_BUS
	j->h.after = op[1].imm;
#endif
	j->h.flags = PACK();
	CALL(0, jitHelpAgain(f, op->imm));
	room = j->h.room;
	NEXT(2);
do_JUMP:
	room -= op->n;
	v = a = r[op->r1] & ~1u;
	goto jump;
do_JUMP_UNCACHED:
	room -= op->n;
	a = r[op->r1] & ~1u;
	v = a ^ JUMP_UNCACHED;
jump:
	{
		const struct Lookup* const l = &j->lookup[lookupAt(v)];
		if (__builtin_expect(l->pc == v, 1)) {
			GOTO(l->code);
		}
	}
	j->h.pc = a;
	j->h.after = AFTER_JUMP;
	goto leave;
do_EXIT_LINK: // imm the address, and in the second part what's left (n and r1 aren't enough) and the link's number
	j->h.link = op[1].imm;
	j->h.pc = op->imm;
	j->h.after = (uint32_t) (uintptr_t) op[1].go;
	goto leave;
do_EXIT:
	room -= op->n;
	j->h.pc = op->imm;
	j->h.after = op[1].imm;
leave:
	r[0] = 0;
	j->h.flags = PACK();
	j->h.room = room;
	return;
do_STEP: // imm its address, n its length, and in the second part the info and what came before
#ifdef V810_OWN_BUS
	j->h.after = (uint32_t) (uintptr_t) op[1].go;
#endif
	j->h.flags = PACK();
	{
		uint64_t const leave = CALL(op[1].imm, jitHelpStep(f, op->imm, op->imm + op->n));
		room = j->h.room;
		if (__builtin_expect(leave != 0, 0)) {
			j->h.raw = 1;
			return;
		}
	}
	UNPACK(j->h.flags);
	NEXT(2);
do_ZERO: // after what wrote to register 0
	r[0] = 0;
	NEXT(1);

	// --- Flags that an instruction left for later ---

do_LATE_ADD: // r1 and r2 the operands, 255 for one that's to be had from the result (the second part's) or from imm
	b = op->r2 == 255 ? op->imm : r[op->r2];
	a = op->r1 == 255 ? r[op[1].r1] - b : r[op->r1];
	SET_ADD(a, b, 0);
	NEXT(2);
do_LATE_SUB:
	b = op->r2 == 255 ? op->imm : r[op->r2];
	a = op->r1 == 255 ? r[op[1].r1] + b : r[op->r1];
	SET_SUB(a, b);
	NEXT(2);
do_LATE_LOGIC:
	SET_LOGIC(r[op->r1]);
	NEXT(1);

	// --- Arithmetic: r2 is what's written ---

do_MOV: r[op->r2] = r[op->r1]; NEXT(1);
do_MOVI: r[op->r2] = op->imm; NEXT(1);
do_MOVI_ADDI: r[op->r2] = op->imm; op++; r[op->r2] = r[op->r1] + op->imm; NEXT(1);
do_ADD: r[op->r2] += r[op->r1]; NEXT(1);
do_ADDI: r[op->r2] = r[op->r1] + op->imm; NEXT(1);
do_SUB: r[op->r2] -= r[op->r1]; NEXT(1);
do_ADDF: SET_ADD(r[op->r2], r[op->r1], 0); r[op->r2] = v; NEXT(1);
do_ADDFI: SET_ADD(r[op->r1], op->imm, 0); r[op->r2] = v; NEXT(1);
do_SUBF: SET_SUB(r[op->r2], r[op->r1]); r[op->r2] = v; NEXT(1);
do_CMP: SET_SUB(r[op->r2], r[op->r1]); NEXT(1);
do_CMPI: SET_SUB(r[op->r2], op->imm); NEXT(1);
do_OR: r[op->r2] |= r[op->r1]; NEXT(1);
do_AND: r[op->r2] &= r[op->r1]; NEXT(1);
do_XOR: r[op->r2] ^= r[op->r1]; NEXT(1);
do_NOT: r[op->r2] = ~r[op->r1]; NEXT(1);
do_ORI: r[op->r2] = r[op->r1] | op->imm; NEXT(1);
do_ANDI: r[op->r2] = r[op->r1] & op->imm; NEXT(1);
do_XORI: r[op->r2] = r[op->r1] ^ op->imm; NEXT(1);
do_ORF: SET_LOGIC(r[op->r2] | r[op->r1]); r[op->r2] = v; NEXT(1);
do_ANDF: SET_LOGIC(r[op->r2] & r[op->r1]); r[op->r2] = v; NEXT(1);
do_XORF: SET_LOGIC(r[op->r2] ^ r[op->r1]); r[op->r2] = v; NEXT(1);
do_NOTF: SET_LOGIC(~r[op->r1]); r[op->r2] = v; NEXT(1);
do_ORFI: SET_LOGIC(r[op->r1] | op->imm); r[op->r2] = v; NEXT(1);
do_ANDFI: SET_LOGIC(r[op->r1] & op->imm); r[op->r2] = v; NEXT(1);
do_XORFI: SET_LOGIC(r[op->r1] ^ op->imm); r[op->r2] = v; NEXT(1);
do_SHL: r[op->r2] <<= r[op->r1] & 31; NEXT(1);
do_SHR: r[op->r2] >>= r[op->r1] & 31; NEXT(1);
do_SAR: r[op->r2] = (uint32_t) ((int32_t) r[op->r2] >> (r[op->r1] & 31)); NEXT(1);
do_SHLI: r[op->r2] <<= op->imm; NEXT(1);
do_SHRI: r[op->r2] >>= op->imm; NEXT(1);
do_SARI: r[op->r2] = (uint32_t) ((int32_t) r[op->r2] >> op->imm); NEXT(1);
do_SHLF: b = r[op->r1] & 31; goto left;
do_SHLFI: b = op->imm;
left:
	a = r[op->r2];
	cy = b ? a >> (32 - b) & 1 : 0;
	SET_LOGIC(a << b);
	r[op->r2] = v;
	NEXT(1);
do_SHRF: b = r[op->r1] & 31; goto right;
do_SHRFI: b = op->imm;
right:
	a = r[op->r2];
	cy = b ? a >> (b - 1) & 1 : 0;
	SET_LOGIC(a >> b);
	r[op->r2] = v;
	NEXT(1);
do_SARF: b = r[op->r1] & 31; goto sign;
do_SARFI: b = op->imm;
sign:
	a = r[op->r2];
	cy = b ? a >> (b - 1) & 1 : 0;
	SET_LOGIC((uint32_t) ((int32_t) a >> b));
	r[op->r2] = v;
	NEXT(1);
do_MULF:
	{
		int64_t const product = (int64_t) (int32_t) r[op->r2] * (int32_t) r[op->r1];
		zs = (uint32_t) product;
		ov = product != (int32_t) product ? 0x80000000 : 0;
		r[30] = (uint32_t) ((uint64_t) product >> 32);
		r[op->r2] = (uint32_t) product;
	}
	NEXT(1);
do_MULUF:
	{
		uint64_t const product = (uint64_t) r[op->r2] * r[op->r1];
		zs = (uint32_t) product;
		ov = product >> 32 ? 0x80000000 : 0;
		r[30] = (uint32_t) (product >> 32);
		r[op->r2] = (uint32_t) product;
	}
	NEXT(1);
do_MUL:
	{
		int64_t const product = (int64_t) (int32_t) r[op->r2] * (int32_t) r[op->r1];
		r[30] = (uint32_t) ((uint64_t) product >> 32);
		r[op->r2] = (uint32_t) product;
	}
	NEXT(1);
do_MULU:
	{
		uint64_t const product = (uint64_t) r[op->r2] * r[op->r1];
		r[30] = (uint32_t) (product >> 32);
		r[op->r2] = (uint32_t) product;
	}
	NEXT(1);

#define HOLDS(cond) (((cond) & 8) != 0) != (((cond) & 7) == 0 ? ov >> 31 : ((cond) & 7) == 1 ? cy : ((cond) & 7) == 2 ? !zs : \
	((cond) & 7) == 3 ? cy | !zs : ((cond) & 7) == 4 ? zs >> 31 : ((cond) & 7) == 5 ? 1 : \
	((cond) & 7) == 6 ? (zs ^ ov) >> 31 : ((zs ^ ov) >> 31 | !zs))

do_SETF: // r1 the condition
	switch (op->r1 & 15) {
#define X(n) case n: v = HOLDS(n); break;
	X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14)
#undef X
	default: v = HOLDS(15); break;
	}
	r[op->r2] = v;
	NEXT(1);

	// --- Branches: n is what's to take off if it's taken, and the second and third part where it goes then and else ---

#define BRANCH_IN(cond) if (HOLDS(cond)) { room -= op->n; GOTO(op[1].go); } NEXT(2);
#define BRANCH_END(cond) if (HOLDS(cond)) { room -= op->n; GOTO(op[1].go); } room -= op->n - V810JIT_JUMP_CLOCKS + 1; GOTO(op[2].go);
#define X(cond, _) \
	do_IN_##cond: BRANCH_IN(cond) \
	do_IN_CMP_##cond: SET_SUB(r[op->r2], r[op->r1]); BRANCH_IN(cond) \
	do_IN_CMPI_##cond: SET_SUB(r[op->r2], op->imm); BRANCH_IN(cond) \
	do_IN_ADDFI_##cond: SET_ADD(r[op->r1], op->imm, 0); r[op->r2] = v; BRANCH_IN(cond) \
	do_END_##cond: BRANCH_END(cond) \
	do_END_CMP_##cond: SET_SUB(r[op->r2], r[op->r1]); BRANCH_END(cond) \
	do_END_CMPI_##cond: SET_SUB(r[op->r2], op->imm); BRANCH_END(cond) \
	do_END_ADDFI_##cond: SET_ADD(r[op->r1], op->imm, 0); r[op->r2] = v; BRANCH_END(cond)
	OPS_CONDITIONS(X, 0)
#undef X

	// --- Loads and stores: imm is added to r1. The second part has the way out, the info, the kind and the variant ---

do_LOAD:
	a = r[op->r1] + op->imm;
load:
	{
#ifdef V810_OWN_BUS
		uint64_t const got = CALL(op[1].imm, jitHelpLoad(f, a, op[1].r1 | (uint32_t) op[1].r2 << 4));
#else
		uint64_t const got = CALL(op[1].imm, jitHelpLoad(f, a, op[1].r1));
#endif
		room = j->h.room;
		r[op->r2] = (uint32_t) got;
		if (__builtin_expect(got >> 32 != 0, 0)) {
			r[0] = 0; // the way out may have flags to work out from it
			GOTO(op[1].go);
		}
	}
	NEXT(2);

#ifdef V810_OWN_BUS
#ifdef V810JIT_STORES_AT
#define FIELD(at, type) (*(type*) (void*) ((char*) c + (at)))
	// When nothing else wants the bus and nothing is due so soon that the block would be left, it's all here
#define LOAD_RAM(size, row, type, sign, then) \
	a = r[op->r1] + op->imm; \
	b = a ^ V810JIT_RAM_AT; \
	if (__builtin_expect(!(b & (~(uint32_t) (V810JIT_RAM_SIZE - 1) | (size - 1))) && !FIELD(V810JIT_STORES_AT, uint8_t), 1)) { \
		int32_t const pending = op[1].imm & 0xFFFF, free_ = FIELD(V810JIT_FREE_AT, int32_t); \
		int32_t const now = j->h.limit - room + pending, start = now >= free_ ? now : free_; \
		int32_t const end = start + V810JIT_RAM_CLOCKS(size), left = j->h.limit - (end + (int32_t) V810JIT_AFTER_LOAD(row)); \
		if (__builtin_expect(start < FIELD(V810JIT_REFRESH_AT, int32_t) && left > (int32_t) (op[1].imm >> 16), 1)) { \
			type got; \
			room = left + pending; \
			FIELD(V810JIT_FREE_AT, int32_t) = end; \
			memcpy(&got, j->h.ram + b, sizeof got); \
			r[op->r2] = (uint32_t) (sign) got; \
			then; \
		} \
	} \
	goto load;
#else
#define LOAD_RAM(size, row, type, sign, then) a = r[op->r1] + op->imm; goto load;
#endif
#else
#define LOAD_RAM(size, row, type, sign, then) \
	a = r[op->r1] + op->imm; \
	b = a ^ V810JIT_RAM_AT; \
	if (__builtin_expect(!(b & (~(uint32_t) (V810JIT_RAM_SIZE - 1) | (size - 1))), 1)) { \
		type got; \
		room -= V810JIT_RAM_WAITS(size == 4 ? V810JIT_32 : size == 2 ? V810JIT_S16 : V810JIT_S8); \
		memcpy(&got, j->h.ram + b, sizeof got); \
		r[op->r2] = (uint32_t) (sign) got; \
		then; \
	} \
	goto load;
#endif
	// Joined with what comes before or after: the operations are where they'd be alone, and only the first one's go differs
do_MOVI_LOAD_S16: r[op->r2] = op->imm; op++; LOAD_RAM(2, 0, int16_t, int32_t, NEXT(2))
do_MOVI_LOAD_32: r[op->r2] = op->imm; op++; LOAD_RAM(4, 0, uint32_t, uint32_t, NEXT(2))
#define X(cond, _) \
	do_LOAD_S16_END_CMPI_##cond: LOAD_RAM(2, 0, int16_t, int32_t, op += 2; SET_SUB(r[op->r2], op->imm); BRANCH_END(cond))
	OPS_CONDITIONS(X, 0)
#undef X
do_LOAD_S8: LOAD_RAM(1, 0, int8_t, int32_t, NEXT(2))
do_LOAD_S16: LOAD_RAM(2, 0, int16_t, int32_t, NEXT(2))
do_LOAD_32: LOAD_RAM(4, 0, uint32_t, uint32_t, NEXT(2))
do_LOAD_ROW_S8: LOAD_RAM(1, 1, int8_t, int32_t, NEXT(2))
do_LOAD_ROW_S16: LOAD_RAM(2, 1, int16_t, int32_t, NEXT(2))
do_LOAD_ROW_32: LOAD_RAM(4, 1, uint32_t, uint32_t, NEXT(2))

do_STORE:
	a = r[op->r1] + op->imm;
store:
	{
		uint64_t const leave = CALL(op[1].imm, jitHelpStore(f, a, (uint64_t) op[1].r1 << 32 | r[op->r2]));
		room = j->h.room;
		if (__builtin_expect(leave != 0, 0)) {
			GOTO(op[1].go);
		}
	}
	NEXT(2);

#ifdef V810_OWN_BUS
#define STORE_RAM(size, type) goto do_STORE;
#else
#define STORE_RAM(size, type) \
	a = r[op->r1] + op->imm; \
	b = a ^ V810JIT_RAM_AT; \
	j->h.wrote = 1; \
	if (__builtin_expect(!(b & (~(uint32_t) (V810JIT_RAM_SIZE - 1) | (size - 1))), 1)) { \
		type const put = (type) r[op->r2]; \
		room -= V810JIT_RAM_WAITS(size == 4 ? V810JIT_32 : size == 2 ? V810JIT_16 : V810JIT_8); \
		memcpy(j->h.ram + b, &put, sizeof put); \
		if (__builtin_expect(j->map[b >> V810JIT_PAGE], 0)) { \
			v = size; \
			goto written; \
		} \
		NEXT(2); \
	} \
	goto store;
#endif
do_STORE_8: STORE_RAM(1, uint8_t)
do_STORE_16: STORE_RAM(2, uint16_t)
do_STORE_32: STORE_RAM(4, uint32_t)
#ifndef V810_OWN_BUS
written:
	{
		uint64_t const leave = CALL(op[1].imm, jitHelpWritten(f, a, v));
		room = j->h.room;
		if (leave) {
			GOTO(op[1].go);
		}
	}
	NEXT(2);
#else
	goto store; // (never: so that the label is used)
#endif

#undef NEXT
#undef GOTO
#undef PACK
#undef UNPACK
#undef SET_ADD
#undef SET_SUB
#undef SET_LOGIC
#undef CALL
#undef HOLDS
#undef BRANCH_IN
#undef BRANCH_END
#undef LOAD_RAM
#undef STORE_RAM
#undef FIELD
}

static void opsLink(uint8_t* site, const void* to) {
	OP(site)->go = to;
}

static OPS_APART bool opsInit(struct Jit* j) {
	opsRun(NULL, NULL);
	j->code = calloc(1, CODE_SIZE); // (most of it is never touched)
	j->start = j->code ? (uint8_t*) (((uintptr_t) j->code + 63) & ~(uintptr_t) 63) : NULL;
	j->enter = opsRun;
	return j->code;
}

// --- Blocks ---

enum OpsLate { OPS_NONE, OPS_ADD, OPS_SUB, OPS_LOGIC };

struct Ops {
	struct Jit* j;
	struct Block* b;
	const struct Inst* in;
	unsigned count, at;
	struct Op* e;        // the body, and the cold part
	struct Op* c;
	bool looks;          // at the cache for each word
	uint32_t cost;       // clocks not taken from room yet
	uint32_t checked;    // the word of program up to which the cache was looked at
	enum OpsLate late;   // flags not worked out yet, and from what they can be got
	int lateA, lateB, lateR; // registers, or -1: first, second (or lateImm), and the result
	uint32_t lateImm;
	bool failed;
};

static struct Op* opsPut(struct Op** at, enum OpCode code, unsigned r1, unsigned r2, uint32_t imm, uint32_t n) {
	struct Op* const op = (*at)++;
	*op = (struct Op) { opsCode[code], imm, (uint8_t) r1, (uint8_t) r2, (uint16_t) n };
	return op;
}

static struct Op* opsPart(struct Op** at, const void* go, uint32_t imm) {
	struct Op* const op = (*at)++;
	*op = (struct Op) { go, imm, 0, 0, 0 };
	return op;
}

// Whether an instruction may be left before it starts, for a word that the cache hasn't
static bool opsAsks(const struct Ops* x, unsigned n) {
#ifdef V810_OWN_BUS
	const struct Inst* const i = &x->in[n];
	if (x->b->uncached) {
		return !n || i->run;
	}
	return x->looks && (!n || (i->pc + i->len - 1) >> 2 != (i->pc - 1) >> 2);
#else
	(void) x;
	(void) n;
	return false;
#endif
}

// Which of these flags are looked at from an instruction on, before others take their place: in low bits those that have
// to be there, and above 4 those that only a way out needs
static unsigned opsSeen(const struct Ops* x, unsigned from, unsigned mask) {
	static const uint8_t reads[8] = { V810_OV, V810_CY, V810_Z, V810_CY | V810_Z, V810_S, 0, V810_S | V810_OV, V810_S | V810_OV | V810_Z };
	unsigned hard = 0, soft = 0;
	for (unsigned n = from; n < x->count && mask; n++) {
		const struct Inst* const i = &x->in[n];
		soft |= x->b->careful || opsAsks(x, n) || (n + 1 < x->count && opsAsks(x, n + 1)) ? mask : 0;
		switch (i->kind) {
		case K_ADD: case K_SUB: case K_CMP: case K_SHL: case K_SHR: case K_SAR: case K_ADDI: case K_CMPI:
		case K_SHLI: case K_SHRI: case K_SARI: case K_ADDI16:
			mask = 0;
			break;
		case K_MUL: case K_MULU: case K_OR: case K_AND: case K_XOR: case K_NOT: case K_ORI: case K_ANDI: case K_XORI:
			mask &= V810_CY;
			break;
		case K_SETF: hard |= mask & reads[i->cond & 7]; break;
		case K_BCOND: case K_STEP: hard |= mask; break;
		case K_LOAD: case K_STORE: soft |= mask; break;
		default: break;
		}
	}
	return hard | mask | soft << 4;
}

static void opsLateFlags(struct Ops* x, struct Op** e) {
	if (x->late == OPS_LOGIC) {
		opsPut(e, OP_LATE_LOGIC, (unsigned) x->lateR, 0, 0, 0);
	} else if (x->late != OPS_NONE) {
		opsPut(e, x->late == OPS_ADD ? OP_LATE_ADD : OP_LATE_SUB, x->lateA < 0 ? 255 : (unsigned) x->lateA,
			x->lateB < 0 ? 255 : (unsigned) x->lateB, x->lateImm, 0);
		opsPart(e, NULL, 0)->r1 = (uint8_t) (x->lateR < 0 ? 0 : x->lateR);
	}
}

static void opsSettle(struct Ops* x) {
	opsLateFlags(x, &x->e);
	x->late = OPS_NONE;
}

// Before the instruction writes a register: late flags that need it are worked out, if anything will look at them
static void opsWillWrite(struct Ops* x, unsigned g) {
	if (x->late == OPS_NONE || !g) {
		return;
	}
	bool const needs = x->late == OPS_LOGIC ? x->lateR == (int) g : x->lateB == (int) g || (x->lateA >= 0 ? x->lateA : x->lateR) == (int) g;
	if (!needs) {
		return;
	}
	if (opsSeen(x, x->at, 15)) {
		opsLateFlags(x, &x->e);
	}
	x->late = OPS_NONE;
}

static uint32_t opsInfo(const struct Ops* x, uint32_t cost, uint32_t rest) {
	return cost | (x->b->careful ? 0 : rest) << 16;
}

static uint32_t opsAfter(const struct Ops* x, unsigned n) { // what came before instruction n
#ifdef V810_OWN_BUS
	return n ? x->in[n - 1].after : x->b->before;
#else
	return n ? x->in[n - 1].loaded | (uint32_t) x->in[n - 1].stored << 8 : x->b->before;
#endif
}

static uint32_t opsAfterJump(const struct Inst* i) {
#ifdef V810_OWN_BUS
	return i->after;
#else
	(void) i;
	return 0;
#endif
}

// A way out in the cold part, with so many clocks to take off
static const struct Op* opsExit(struct Ops* x, uint32_t pc, uint32_t after, uint32_t cost) {
	const struct Op* const at = x->c;
	opsLateFlags(x, &x->c);
	opsPut(&x->c, OP_EXIT, 0, 0, pc, cost);
	opsPart(&x->c, NULL, after);
	return at;
}

// Has a part lead to a block, once there is one
static void opsTo(struct Ops* x, struct Op* site, uint32_t target, uint32_t after) {
	site->go = x->c;
	if (!V810JIT_SOURCE(x->j->f, pcOf(target))) {
		opsPut(&x->c, OP_EXIT, 0, 0, target, 0);
		opsPart(&x->c, NULL, after);
		return;
	}
	target ^= x->b->uncached ? (uint32_t) VARIANT_UNCACHED << 28 : 0;
	uint32_t number;
	struct Link* const l = jitNewLink(x->j, x->b, target, &number);
	if (!l) {
		x->failed = true;
		return;
	}
	l->site = (uint8_t*) site;
	l->stub = (uint8_t*) x->c;
	opsPut(&x->c, OP_EXIT_LINK, 0, 0, pcOf(target), 0);
	opsPart(&x->c, (const void*) (uintptr_t) after, number);
}

static void opsGo(struct Ops* x, struct Op** e, uint32_t cost, uint32_t target, uint32_t after) {
	opsPut(e, OP_GO, 0, 0, 0, cost);
	struct Op* const site = opsPart(e, NULL, 0);
	opsTo(x, site, target, after);
}

// The words that an instruction is fetched from
static OPS_APART void opsWords(struct Ops* x, unsigned n) {
	const struct Inst* const i = &x->in[n];
#ifdef V810JIT_PROGRAM
	if (x->b->uncached) {
		if (n == x->at && i->run) {
			opsPut(&x->e, OP_RUN, 0, 0, i->pc, 0);
			struct Op* const way = opsPart(&x->e, NULL, opsInfo(x, x->cost, (uint32_t) i->rest + i->cost + i->wait));
			memset(x->e, 0, sizeof *x->e);
			memcpy(x->e++, &i->run, sizeof i->run);
			way->go = opsExit(x, i->pc, opsAfter(x, n), 0);
		}
		return;
	}
#endif
	if (!x->looks || x->b->uncached) {
		return;
	}
	for (unsigned part = 0; part < 2; part++) {
		uint32_t const word = (part ? i->pc + i->len - 1 : i->pc) & ~3u;
#ifdef V810_OWN_BUS
		if (i->kind == K_STEP || (x->checked != 1 && word <= x->checked)) {
			continue;
		}
		const struct Inst* const now = &x->in[x->at];
		x->checked = word;
		opsPut(&x->e, OP_MISS, 0, 0, word, (n != x->at ? (uint32_t) now->wait + now->cost : 0) + (part ? i->wait : 0u));
		struct Op* const way = opsPart(&x->e, NULL, opsInfo(x, x->cost, (uint32_t) now->rest + now->cost + now->wait));
		way->go = opsExit(x, now->pc, opsAfter(x, x->at), 0);
#else
		if (x->checked != 1 && word <= x->checked) {
			continue;
		}
		x->checked = word;
		opsPut(&x->e, OP_CACHE, word & 4 ? 2 : 1, 0, word & ~7u, x->b->miss);
#endif
	}
}

// The operation this many before the next one becomes joined with it, if it's this one. (The second part of another has no
// operation's code in it, so it can't be taken for one)
static void opsJoin(const struct Ops* x, int before, enum OpCode alone, enum OpCode joined) {
	if (x->e - OP(x->b->entry) >= before && x->e[-before].go == opsCode[alone]) {
		x->e[-before].go = opsCode[joined];
	}
}

static void opsZero(struct Ops* x, unsigned g) {
	if (!g) {
		opsPut(&x->e, OP_ZERO, 0, 0, 0, 0);
	}
}

static OPS_APART void opsAddSub(struct Ops* x, const struct Inst* i, bool sub, bool keep, bool immediate, unsigned first) {
	unsigned const seen = opsSeen(x, x->at + 1, 15), r2 = i->r2, second = i->r1;
	x->late = OPS_NONE;
	keep = keep && r2;
	bool const canLate = seen >> 4 && !(seen & 15) && (keep ? immediate || second != r2 : i->kind == K_CMP || i->kind == K_CMPI);
	if (!(seen & 15) && (!seen || canLate)) {
		if (keep) {
			if (immediate) {
				if (first) {
					opsJoin(x, 1, OP_MOVI, OP_MOVI_ADDI);
				}
				opsPut(&x->e, first ? OP_ADDI : OP_MOVI, first, r2, i->imm, 0);
			} else {
				opsPut(&x->e, sub ? OP_SUB : OP_ADD, second, r2, 0, 0);
			}
		}
		if (seen) {
			x->late = sub ? OPS_SUB : OPS_ADD;
			x->lateA = !keep || first != r2 ? (int) first : -1;
			x->lateB = immediate ? -1 : (int) second;
			x->lateImm = i->imm;
			x->lateR = keep ? (int) r2 : -1;
		}
		return;
	}
	if (i->kind == K_CMP || i->kind == K_CMPI) {
		opsPut(&x->e, immediate ? OP_CMPI : OP_CMP, second, r2, i->imm, 0);
		return;
	}
	opsPut(&x->e, immediate ? OP_ADDFI : sub ? OP_SUBF : OP_ADDF, immediate ? first : second, r2, i->imm, 0);
	opsZero(x, r2);
}

static OPS_APART void opsLogic(struct Ops* x, const struct Inst* i) {
	unsigned const seen = opsSeen(x, x->at + 1, 15);
	if (x->late != OPS_NONE && x->late != OPS_LOGIC && seen & (V810_CY | V810_CY << 4)) {
		opsSettle(x);
	}
	x->late = OPS_NONE;
	bool const now = seen & 15 || (seen && !i->r2);
	enum OpCode code;
	switch (i->kind) {
	case K_OR: code = now ? OP_ORF : OP_OR; break;
	case K_AND: code = now ? OP_ANDF : OP_AND; break;
	case K_XOR: code = now ? OP_XORF : OP_XOR; break;
	case K_NOT: code = now ? OP_NOTF : OP_NOT; break;
	case K_ORI: code = now ? OP_ORFI : OP_ORI; break;
	case K_ANDI: code = now ? OP_ANDFI : OP_ANDI; break;
	default: code = now ? OP_XORFI : OP_XORI; break;
	}
	if (now || i->r2) {
		opsPut(&x->e, code, i->r1, i->r2, i->imm, 0);
		opsZero(x, i->r2);
	}
	if (seen && !now) {
		x->late = OPS_LOGIC;
		x->lateR = (int) i->r2;
		x->lateA = x->lateB = -1;
	}
}

static OPS_APART void opsShift(struct Ops* x, const struct Inst* i) {
	unsigned const seen = opsSeen(x, x->at + 1, 15);
	x->late = OPS_NONE;
	enum OpCode code;
	switch (i->kind) {
	case K_SHL: code = seen ? OP_SHLF : OP_SHL; break;
	case K_SHR: code = seen ? OP_SHRF : OP_SHR; break;
	case K_SAR: code = seen ? OP_SARF : OP_SAR; break;
	case K_SHLI: code = seen ? OP_SHLFI : OP_SHLI; break;
	case K_SHRI: code = seen ? OP_SHRFI : OP_SHRI; break;
	default: code = seen ? OP_SARFI : OP_SARI; break;
	}
	if (seen || i->r2) {
		opsPut(&x->e, code, i->r1, i->r2, i->imm, 0);
		opsZero(x, i->r2);
	}
}

static OPS_APART void opsMultiply(struct Ops* x, const struct Inst* i) {
	unsigned const seen = opsSeen(x, x->at + 1, 15);
	if (x->late != OPS_NONE && x->late != OPS_LOGIC && seen & (V810_CY | V810_CY << 4)) {
		opsSettle(x);
	}
	x->late = OPS_NONE;
	opsPut(&x->e, i->kind == K_MUL ? seen ? OP_MULF : OP_MUL : seen ? OP_MULUF : OP_MULU, i->r1, i->r2, 0, 0);
	opsZero(x, i->r2);
}

static OPS_APART void opsAccess(struct Ops* x, const struct Inst* i) {
	static const uint8_t loads[V810JIT_KINDS] = { [V810JIT_S8] = OP_LOAD_S8, [V810JIT_S16] = OP_LOAD_S16, [V810JIT_32] = OP_LOAD_32,
		[V810JIT_IN8] = OP_LOAD, [V810JIT_IN16] = OP_LOAD, [V810JIT_IN32] = OP_LOAD };
	static const uint8_t stores[V810JIT_KINDS] = { [V810JIT_8] = OP_STORE_8, [V810JIT_16] = OP_STORE_16, [V810JIT_32] = OP_STORE_32,
		[V810JIT_IN8] = OP_STORE, [V810JIT_IN16] = OP_STORE, [V810JIT_IN32] = OP_STORE };
	enum OpCode code = i->kind == K_LOAD ? loads[i->access] : stores[i->access];
#ifdef V810_OWN_BUS
	if (i->kind == K_STORE || x->b->uncached) {
		code = i->kind == K_STORE ? OP_STORE : OP_LOAD;
	}
#ifdef V810JIT_STORES_AT
	else if (code != OP_LOAD && V810JIT_IN_ROW(i->variant)) {
		code += OP_LOAD_ROW_S8 - OP_LOAD_S8;
	}
#endif
#endif
	if (code == OP_LOAD_S16 || code == OP_LOAD_32) {
		opsJoin(x, 1, OP_MOVI, code == OP_LOAD_32 ? OP_MOVI_LOAD_32 : OP_MOVI_LOAD_S16);
	}
	opsPut(&x->e, code, i->r1, i->r2, i->imm, 0);
	struct Op* const way = opsPart(&x->e, NULL, opsInfo(x, x->cost + i->cost, i->rest));
	way->r1 = i->access;
#ifdef V810_OWN_BUS
	way->r2 = i->variant;
#endif
	way->go = opsExit(x, i->pc + i->len, opsAfter(x, x->at + 1), 0);
	if (i->kind == K_LOAD) {
		opsZero(x, i->r2);
	}
}

// code is that of the branch alone or of one with what sets its flags, whose operands follow
static OPS_APART void opsBranch(struct Ops* x, const struct Inst* i, bool last, unsigned with, unsigned r1, unsigned r2, uint32_t imm) {
	uint32_t const next = i->pc + i->len, after = opsAfterJump(i);
	if (i->cond == 13) {
		x->cost += 1;
		if (last) {
			opsGo(x, &x->e, x->cost, next, after);
		}
		return;
	}
	bool const again = last && x->b->idle && i->imm <= i->pc;
	uint32_t const taken = x->cost + V810JIT_JUMP_CLOCKS;
	struct Op** e = &x->e;
	bool jumped = false;
	if (i->cond != 5) {
#ifdef V810JIT_PROGRAM
		jumped = x->b->uncached;
#endif
		if (last && with == 2 && !jumped) {
			opsJoin(x, 2, OP_LOAD_S16, (enum OpCode) (OP_LOAD_S16_END_CMPI + i->cond));
		}
		opsPut(&x->e, (enum OpCode) ((last ? OP_END : OP_IN) + with * 16 + i->cond), r1, r2, imm, jumped ? 0 : taken);
		struct Op* const way = opsPart(&x->e, NULL, 0);
		if (last) {
			struct Op* const other = opsPart(&x->e, NULL, 0);
			if (jumped) {
				// (the clocks can't be taken off with the branch, as the helper wants them apart)
				x->e -= 3;
				opsPut(&x->e, (enum OpCode) (OP_IN + with * 16 + i->cond), r1, r2, imm, 0);
				x->e++;
				opsGo(x, &x->e, x->cost + 1, next, after);
			} else {
				opsTo(x, other, next, after);
			}
		}
		if (!jumped && !again) {
			opsTo(x, way, i->imm, after);
			x->cost += 1;
			return;
		}
		way->go = x->c;
		e = &x->c;
	}
	// What more there is to being taken. (In the cold part all of it is in a row, and what it leads to after that)
	struct Op ops[8];
	struct Op* o = ops;
	if (jumped) {
		opsPut(&o, OP_JUMPED, 0, 0, 0, x->cost);
	}
	if (again) {
		opsPut(&o, OP_AGAIN, 0, 0, i->pc, i->cond == 5 || jumped ? taken : 0);
		opsPart(&o, NULL, after);
	}
	opsPut(&o, OP_GO, 0, 0, 0, again || (!jumped && i->cond != 5) ? 0 : taken);
	memcpy(*e, ops, (size_t) (o - ops) * sizeof *o);
	*e += o - ops;
	struct Op* const site = opsPart(e, NULL, 0);
	opsTo(x, site, i->imm, after);
	x->cost += 1;
}

static OPS_APART void opsBody(struct Ops* x) {
	struct Block* const b = x->b;
	bool ended = false;
	x->cost = 0;
	x->checked = 1;
	x->late = OPS_NONE;
	for (unsigned n = 0; n < x->count; n++) {
		const struct Inst* const i = &x->in[n];
		x->at = n;
		if (b->careful) {
			opsPut(&x->e, OP_CHECK, 0, 0, 0, x->cost);
			struct Op* const way = opsPart(&x->e, NULL, 0);
			way->go = opsExit(x, i->pc, opsAfter(x, n), x->cost);
		}
		opsWords(x, n);
		x->cost += b->uncached && i->kind != K_STEP ? i->len / 2 * (b->miss / 2) : 0;
		const struct Inst* const next = n + 1 < x->count ? i + 1 : NULL;
		if (!b->careful && next && (next->kind == K_BCOND || next->kind == K_SETF) &&
			i->kind != K_LOAD && i->kind != K_STORE && i->kind != K_STEP && i->kind != K_BCOND) {
			opsWords(x, n + 1);
		}
#ifdef V810_OWN_BUS
		x->cost += i->wait;
#endif
		if (!b->careful && !b->uncached && next && next->kind == K_BCOND && (next->cond & 7) != 5 &&
			(i->kind == K_CMP || i->kind == K_CMPI || ((i->kind == K_ADDI || i->kind == K_ADDI16) && i->r2))) {
			// The two in one
			x->late = OPS_NONE;
			x->cost += 1;
			x->at = ++n;
#ifdef V810_OWN_BUS
			x->cost += next->wait;
#endif
			bool const last = n + 1 == x->count;
			opsBranch(x, next, last, i->kind == K_CMP ? 1 : i->kind == K_CMPI ? 2 : 3, i->kind == K_ADDI ? i->r2 : i->r1, i->r2, i->imm);
			ended = last;
			continue;
		}
		switch (i->kind) {
		case K_MOV: case K_MOVI: case K_MOVEA: case K_MOVHI:
			x->cost += 1;
			if (!i->r2) {
				break;
			}
			opsWillWrite(x, i->r2);
			if (i->kind == K_MOVI || (i->kind != K_MOV && !i->r1)) {
				opsPut(&x->e, OP_MOVI, 0, i->r2, i->imm, 0);
			} else {
				if (i->kind != K_MOV) {
					opsJoin(x, 1, OP_MOVI, OP_MOVI_ADDI);
				}
				opsPut(&x->e, i->kind == K_MOV ? OP_MOV : OP_ADDI, i->r1, i->r2, i->imm, 0);
			}
			break;
		case K_ADD: opsAddSub(x, i, false, true, false, i->r2); x->cost += 1; break;
		case K_SUB: opsAddSub(x, i, true, true, false, i->r2); x->cost += 1; break;
		case K_CMP: opsAddSub(x, i, true, false, false, i->r2); x->cost += 1; break;
		case K_ADDI: opsAddSub(x, i, false, true, true, i->r2); x->cost += 1; break;
		case K_CMPI: opsAddSub(x, i, true, false, true, i->r2); x->cost += 1; break;
		case K_ADDI16: opsAddSub(x, i, false, true, true, i->r1); x->cost += 1; break;
		case K_SHL: case K_SHR: case K_SAR: case K_SHLI: case K_SHRI: case K_SARI:
			opsShift(x, i);
			x->cost += 1;
			break;
		case K_OR: case K_AND: case K_XOR: case K_NOT: case K_ORI: case K_ANDI: case K_XORI:
			opsLogic(x, i);
			x->cost += 1;
			break;
		case K_MUL: case K_MULU:
			opsMultiply(x, i);
			x->cost += 13;
			break;
		case K_SETF:
			x->cost += 1;
			if (i->r2) {
				opsSettle(x);
				opsPut(&x->e, OP_SETF, i->cond, i->r2, 0, 0);
			}
			break;
		case K_LOAD:
			opsWillWrite(x, i->r2);
			opsAccess(x, i);
			x->cost += i->cost;
			break;
		case K_STORE:
			opsAccess(x, i);
			x->cost += i->cost;
			break;
		case K_STEP:
			opsSettle(x);
			opsPut(&x->e, OP_STEP, 0, 0, i->pc, i->len);
			opsPart(&x->e, (const void*) (uintptr_t) opsAfter(x, n), opsInfo(x, x->cost, i->rest));
			break;
		case K_JR: case K_JAL:
			if (i->kind == K_JAL) {
				opsWillWrite(x, 31);
				opsPut(&x->e, OP_MOVI, 0, 31, i->pc + 4, 0);
			}
			opsSettle(x);
			opsGo(x, &x->e, x->cost + V810JIT_JUMP_CLOCKS, i->imm, opsAfterJump(i));
			ended = true;
			break;
		case K_JMP:
			opsSettle(x);
			opsPut(&x->e, b->uncached ? OP_JUMP_UNCACHED : OP_JUMP, i->r1, 0, 0, x->cost + V810JIT_JUMP_CLOCKS);
			ended = true;
			break;
		default: // K_BCOND
			opsSettle(x);
			ended = n + 1 == x->count;
			opsBranch(x, i, ended, 0, 0, 0, 0);
			break;
		}
	}
	if (!ended) {
		opsSettle(x);
		const struct Inst* const last = &x->in[x->count - 1];
#ifdef V810_OWN_BUS
		opsGo(x, &x->e, x->cost, keyAfter(x->j->f, b->end, last->after), last->after);
#else
		opsGo(x, &x->e, x->cost, jitKey(x->j->f, b->end, last->loaded, last->stored) ^ (b->uncached ? (uint32_t) VARIANT_UNCACHED << 28 : 0),
			last->loaded | (uint32_t) last->stored << 8);
#endif
	}
}

static OPS_APART bool opsCompile(struct Jit* j, struct Block* b, const struct Inst* in, unsigned count, unsigned worst) {
	struct Ops x = { .j = j, .b = b, .in = in, .count = count, .e = OP(j->hot), .c = OP(j->cold) };
	b->entry = j->hot;
	struct Op* const start = x.e;
	if (!b->careful) {
		uint32_t const first = b->pc & ~3u, last = (b->end - 1) & ~3u;
		unsigned const lines = (last >> 3) - (first >> 3) + 1;
		unsigned const from = first & 4 ? 2 : 3, to = last & 4 ? 3 : 1;
		opsPut(&x.e, b->uncached ? OP_ENTER_UNCACHED : lines == 1 ? OP_ENTER_1 : lines == 2 ? OP_ENTER_2 : OP_ENTER, lines, from | (lines > 1 ? to : from & to) << 2, first, worst);
		struct Op* const way = opsPart(&x.e, x.c, 0);
		opsPut(&x.c, OP_GO, 0, 0, 0, 0);
		struct Op* const late = opsPart(&x.c, NULL, 0);
		b->late = (uint8_t*) late;
		late->go = opsExit(&x, b->pc, b->before, 0);
		if (!b->uncached) {
			opsBody(&x);
			way->imm = (uint32_t) (x.e - start);
			if (lines <= 2 && start[2].go == opsCode[OP_MOVI]) {
				start->go = opsCode[lines == 1 ? OP_ENTER_1_MOVI : OP_ENTER_2_MOVI];
			}
		}
	}
	x.looks = true;
	opsBody(&x);
	if (x.failed) {
		return false;
	}
	j->hot = (uint8_t*) x.e;
	j->cold = (uint8_t*) x.c;
	return true;
}
