/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Turbo's compiled code with the SH-2's registers in AArch64 registers (backend.c includes this). Fast's
 * has the registers the same way, and its register instructions; its memory accesses and timing are
 * backend.c's.
 *
 * Within a block, a register the code uses is loaded once and written back where something else may
 * look at it: before a helper that needs it, at an exit, at the other CPU's turn and where the block
 * goes on to another. What's in which register is known as the block is compiled (struct Regs). A way
 * out of the block's main path (a helper out of line, an exit, the limit reached) has the registers as
 * they were there written back, and loaded again if it comes back (regsStore, regsLoad), so the main path
 * itself does neither. A register known to hold a constant is only put in one when it's needed there.
 *
 * SR's T bit is kept on its own, 0 or 1 (GT): a compare writes only that, and it goes back into SR with
 * the rest. While it's kept, bit 0 of SR's own register means nothing. */

// R0-R15 are 0 to 15.
enum { GGBR = 16, GPR, GMACH, GMACL, GSR, GT };

static const uint32_t GuestOff[GUESTS] = {
	OFF_R(0), OFF_R(1), OFF_R(2), OFF_R(3), OFF_R(4), OFF_R(5), OFF_R(6), OFF_R(7),
	OFF_R(8), OFF_R(9), OFF_R(10), OFF_R(11), OFF_R(12), OFF_R(13), OFF_R(14), OFF_R(15),
	OFF(GBR), OFF(PR), OFF(MACH), OFF(MACL), OFF(SR), 0,
};

// The registers given out, RPAGE and RSNAP only in a block that doesn't read its instructions as it runs
// (their address, and whether one had changed). x0-x2, x9-x12, x15-x17 and x30 stay free for the code
// between.
#if defined(__x86_64__)
static const uint8_t RegPool[] = { 3, REP, 4, 5, 6, 7, 8, 13, 14, RPAGE, RSNAP };  // (x86's own registers first)
#else
static const uint8_t RegPool[] = { 3, 4, 5, 6, 7, 8, 13, 14, REP, RPAGE, RSNAP };
#endif

// Those of them that aren't free in this block. (Fast's code looks for exceptions and changed instructions at
// each boundary.)
static uint32_t regsHeld(bool noFetch)
{
	return Lean && noFetch ? 0 : 1u << RPAGE | 1u << RSNAP | (Lean ? 0 : 1u << REP);
}

// (R0 is the first field of struct Sh2.)
static int guestAt(uint32_t off)
{
	if (off <= OFF_R(15)) {
		return (int) (off - OFF_R(0)) >> 2;
	}
	for (int g = GGBR; g <= GSR; g++) {
		if (GuestOff[g] == off) {
			return g;
		}
	}
	return -1;
}

static void regsForget(struct Regs* r)
{
	memset(r, 0, sizeof(*r));
	memset(r->host, -1, sizeof(r->host));
}

// ---- Out of line and at a block's end: all of them, as r has them. (w9 is used.)

static void storeT(struct A64* e, const struct Regs* r, int sr)
{
	if (r->known & (1u << GT)) {
		if (r->val[GT]) {
			a64_orr_w_imm(e, sr, sr, 1);
		} else {
			a64_and_w_imm(e, sr, sr, ~1u);
		}
	} else {
		a64_bfi0_w(e, sr, r->host[GT]);
	}
}

static void storeOne(struct A64* e, const struct Regs* r, unsigned g)
{
	if (r->host[g] >= 0) {
		a64_str_w(e, r->host[g], RC, GuestOff[g]);
	} else if (!r->val[g]) {
		a64_str_w(e, WZR, RC, GuestOff[g]);
	} else {
		a64_mov_w_imm(e, 9, r->val[g]);
		a64_str_w(e, 9, RC, GuestOff[g]);
	}
}

static void regsStore(struct A64* e, const struct Regs* r)
{
	uint32_t dirty = r->dirty;
	if (dirty & (1u << GT)) {
		int sr = r->host[GSR];
		if (sr < 0) {
			sr = 9;
			a64_ldr_w(e, sr, RC, OFF(SR));
		}
		storeT(e, r, sr);
		a64_str_w(e, sr, RC, OFF(SR));
		dirty &= ~((1u << GSR) | (1u << GT));
	}
	for (unsigned g = 0; dirty; g++, dirty >>= 1) {
		if (dirty & 1) {
			storeOne(e, r, g);
		}
	}
}

// (but: one whose value is about to be written anyway, or -1.)
static void regsLoad(struct A64* e, const struct Regs* r, int but)
{
	for (int g = 0; g < GT; g++) {
		if (r->host[g] >= 0 && g != but) {
			a64_ldr_w(e, r->host[g], RC, GuestOff[g]);
		}
	}
	if (r->host[GT] >= 0 && but != GT) {
		if (r->host[GSR] >= 0) {
			a64_ubfm_w(e, r->host[GT], r->host[GSR], 0, 0);
		} else {
			a64_ldr_w(e, r->host[GT], RC, OFF(SR));
			a64_ubfm_w(e, r->host[GT], r->host[GT], 0, 0);
		}
	}
}

// The registers as they are now, for code out of line emitted later.
static unsigned regsKeep(struct Ctx* x)
{
	if (x->nsnaps && !memcmp(&RegSnaps[x->nsnaps - 1], &x->regs, sizeof(x->regs))) {
		return x->nsnaps - 1;
	}
	if (x->nsnaps >= sizeof(RegSnaps) / sizeof(RegSnaps[0])) {
		x->e.full = true;
		return 0;
	}
	RegSnaps[x->nsnaps] = x->regs;
	return x->nsnaps++;
}

// After regsStore, before a helper: what they were in is given up, constants stay known.
static void regsDrop(struct Regs* r)
{
	memset(r->host, -1, sizeof(r->host));
	r->dirty = 0;
}

// ---- On the main path

static void hostFree(struct Ctx* x, unsigned g)
{
	struct Regs* const r = &x->regs;
	const uint32_t bit = 1u << g;
	if (r->dirty & bit) {
		if (g == GT) {
			// (T back into SR, in its register or in memory.)
			if (r->host[GSR] >= 0) {
				storeT(&x->e, r, r->host[GSR]);
				r->dirty |= 1u << GSR;
			} else {
				// (w30: an instruction may have something in the others.)
				a64_ldr_w(&x->e, 30, RC, OFF(SR));
				storeT(&x->e, r, 30);
				a64_str_w(&x->e, 30, RC, OFF(SR));
			}
		} else {
			storeOne(&x->e, r, g);
		}
	}
	r->dirty &= ~bit;
	r->known &= ~bit;
	r->val[g] = 0;
	r->host[g] = -1;
}

// A register for g (its value not in it yet), the one used longest ago given up when there's none left.
static int hostFor(struct Ctx* x, unsigned g)
{
	struct Regs* const r = &x->regs;
	x->regPinned |= 1u << g;
	x->regUsed[g] = ++x->regClock;
	if (r->host[g] >= 0) {
		return r->host[g];
	}
	uint32_t taken = 0;
	for (unsigned i = 0; i < GUESTS; i++) {
		if (r->host[i] >= 0) {
			taken |= 1u << r->host[i];
		}
	}
	taken |= regsHeld(x->noFetch);
	for (unsigned i = 0; i < sizeof(RegPool); i++) {
		if (!(taken & (1u << RegPool[i]))) {
			return r->host[g] = (int8_t) RegPool[i];
		}
	}
	int oldest = -1;
	for (int i = 0; i < (int) GUESTS; i++) {
		if (r->host[i] >= 0 && !(x->regPinned & (1u << i)) && (oldest < 0 || x->regUsed[i] < x->regUsed[oldest])) {
			oldest = i;
		}
	}
	if (oldest < 0) {
		x->e.full = true;
		return RegPool[0];
	}
	const int8_t h = r->host[oldest];
	if (r->known & (1u << oldest)) {
		// (A constant is kept without its register.)
		r->host[oldest] = -1;
	} else {
		hostFree(x, (unsigned) oldest);
	}
	return r->host[g] = h;
}

static bool regKnown(const struct Ctx* x, unsigned g, uint32_t* v)
{
	*v = x->regs.val[g];
	return x->regs.known >> g & 1;
}

// g's value in a register, to read. (SR: without T, which is GT's.)
static int regRead(struct Ctx* x, unsigned g)
{
	struct Regs* const r = &x->regs;
	if (r->host[g] >= 0) {
		return hostFor(x, g);
	}
	const int h = hostFor(x, g);
	if (r->known & (1u << g)) {
		a64_mov_w_imm(&x->e, h, r->val[g]);
	} else if (g == GT) {
		if (r->host[GSR] >= 0) {
			a64_ubfm_w(&x->e, h, r->host[GSR], 0, 0);
		} else {
			a64_ldr_w(&x->e, h, RC, OFF(SR));
			a64_ubfm_w(&x->e, h, h, 0, 0);
		}
	} else {
		a64_ldr_w(&x->e, h, RC, GuestOff[g]);
	}
	return h;
}

static void regWritten(struct Ctx* x, unsigned g)
{
	x->regs.dirty |= 1u << g;
	x->regs.known &= ~(1u << g);
	x->regs.val[g] = 0;
}

// A register that will be all of g's new value.
static int regWrite(struct Ctx* x, unsigned g)
{
	const int h = hostFor(x, g);
	regWritten(x, g);
	return h;
}

// g's value in a register, to change.
static int regChange(struct Ctx* x, unsigned g)
{
	const int h = regRead(x, g);
	regWritten(x, g);
	return h;
}

static void regSet(struct Ctx* x, unsigned g, uint32_t v)
{
	struct Regs* const r = &x->regs;
	r->host[g] = -1;
	r->dirty |= 1u << g;
	r->known |= 1u << g;
	r->val[g] = v;
}

// g was changed in memory (by a helper, after regsStore).
static void regGone(struct Ctx* x, unsigned g)
{
	struct Regs* const r = &x->regs;
	r->host[g] = -1;
	r->dirty &= ~(1u << g);
	r->known &= ~(1u << g);
	r->val[g] = 0;
}

// SR whole, T in it.
static int regReadSr(struct Ctx* x)
{
	const int sr = regRead(x, GSR);
	if (x->regs.dirty & (1u << GT)) {
		storeT(&x->e, &x->regs, sr);
		x->regs.dirty = (x->regs.dirty & ~(1u << GT)) | 1u << GSR;
	}
	return sr;
}

static void regWriteSr(struct Ctx* x, int from)
{
	regGone(x, GT);
	const int sr = regWrite(x, GSR);
	a64_mov_w(&x->e, sr, from);
}

// All written back and forgotten, where the block goes on to another.
static void regsFlush(struct Ctx* x)
{
	regsStore(&x->e, &x->regs);
	regsForget(&x->regs);
}

// The registers made to be as `to` has them, which is how another way through the block left them or will
// find them: what `to` keeps elsewhere is written back, what it has and isn't here loaded. (A constant
// `to` knows is known here too.)
static void regsTo(struct Ctx* x, const struct Regs* to)
{
	struct Regs* const r = &x->regs;
	struct A64* const e = &x->e;
	// (T first, which goes into SR.)
	for (unsigned k = 0; k < GUESTS; k++) {
		const unsigned g = k ? k - 1 : GT;
		const uint32_t bit = 1u << g;
		if (to->known & bit) {
			if (r->dirty & ~to->dirty & bit) {
				hostFree(x, g);
			}
			r->host[g] = to->host[g] == r->host[g] ? r->host[g] : -1;
		} else if (r->host[g] >= 0 ? r->host[g] != to->host[g] : (r->known & bit) && to->host[g] < 0) {
			hostFree(x, g);
		} else if (r->dirty & ~to->dirty & bit) {
			// (Kept, and written back.)
			const int8_t h = r->host[g];
			const uint32_t known = r->known & bit, v = r->val[g];
			hostFree(x, g);
			r->host[g] = h;
			r->known |= known;
			r->val[g] = v;
		}
	}
	// (SR before T, which may be taken from it.)
	for (int g = GSR; g >= 0; g--) {
		if (to->host[g] >= 0 && r->host[g] < 0) {
			if (r->known & (1u << g)) {
				a64_mov_w_imm(e, to->host[g], r->val[g]);
			} else {
				a64_ldr_w(e, to->host[g], RC, GuestOff[g]);
			}
			r->host[g] = to->host[g];
		}
	}
	if (to->host[GT] >= 0 && r->host[GT] < 0) {
		if (r->known & (1u << GT)) {
			a64_mov_w_imm(e, to->host[GT], r->val[GT]);
		} else if (r->host[GSR] >= 0) {
			a64_ubfm_w(e, to->host[GT], r->host[GSR], 0, 0);
		} else {
			a64_ldr_w(e, to->host[GT], RC, OFF(SR));
			a64_ubfm_w(e, to->host[GT], to->host[GT], 0, 0);
		}
	}
	*r = *to;
}

// How a loop's registers are at its head, from how they were at its end when it was compiled without
// keeping them: those in a register there stay in it, and constants get one if there is one.
static void regsLoop(struct Regs* r, bool noFetch)
{
	uint32_t taken = regsHeld(noFetch);
	for (unsigned g = 0; g < GUESTS; g++) {
		taken |= r->host[g] >= 0 ? 1u << r->host[g] : 0;
	}
	for (unsigned g = 0; g < GUESTS; g++) {
		for (unsigned i = 0; r->host[g] < 0 && (r->known >> g & 1) && i < sizeof(RegPool); i++) {
			if (!(taken >> RegPool[i] & 1)) {
				r->host[g] = (int8_t) RegPool[i];
				taken |= 1u << RegPool[i];
			}
		}
		r->val[g] = 0;
		if (r->host[g] < 0) {
			r->dirty &= ~(1u << g);
		}
	}
	r->known = 0;
}

// Where ways through the block meet (the main path and the joins to A): a constant that isn't one on
// all of them goes into a register.
static void turboMeet(struct Ctx* x, uint32_t A)
{
	for (unsigned g = 0; g < GUESTS; g++) {
		bool same = true;
		for (unsigned i = 0; i < x->njoins; i++) {
			const struct Regs* const r = &x->joins[i].regs;
			same &= x->joins[i].at != A || ((r->known >> g & 1) && r->val[g] == x->regs.val[g]);
		}
		if ((x->regs.known >> g & 1) && !same) {
			x->regPinned = 0;
			regRead(x, g);
			x->regs.known &= ~(1u << g);
			x->regs.val[g] = 0;
		}
	}
}

// g = f (both by their place in struct Sh2).
static void regCopy(struct Ctx* x, unsigned g, unsigned f)
{
	uint32_t v;
	if (g == f) {
		return;
	}
	if (regKnown(x, f, &v)) {
		regSet(x, g, v);
		return;
	}
	const int from = regRead(x, f);
	a64_mov_w(&x->e, regWrite(x, g), from);
}

// ---- Memory

// An address: a register plus a displacement (reg, the sum), or a constant.
struct Ea {
	bool known;
	uint32_t at;
	int reg;
};

// A helper called for an access at a with, for a write, its value in w[val]: the registers as `snap` has
// them written back and loaded again, a read's value into w[dst] (sign: 1 or 2 bytes sign-extended).
// keep: another register to keep over it (-1: none), in jit_mac.
static void turboHelper(struct Ctx* x, const void* fn, const struct Regs* snap, struct Ea a, int val, int dst, unsigned sign, int keep, int but)
{
	struct A64* const e = &x->e;
	regsStore(e, snap);
	if (keep >= 0) {
		a64_str_w(e, keep, RC, OFF(jit_mac));
	}
	if (a.known) {
		a64_mov_w_imm(e, 1, a.at);
	} else if (a.reg != 1) {
		a64_mov_w(e, 1, a.reg);
	}
	if (val >= 0 && val != 2) {
		a64_mov_w(e, 2, val);
	}
	helperCall(x, fn);
	regsLoad(e, snap, but);
	if (keep >= 0) {
		a64_ldr_w(e, keep, RC, OFF(jit_mac));
	}
	if (dst >= 0) {
		if (sign == 1) {
			a64_sxtb_w(e, dst, 0);
		} else if (sign == 2) {
			a64_sxth_w(e, dst, 0);
		} else if (dst) {
			a64_mov_w(e, dst, 0);
		}
	}
}

static const void* turboFn(unsigned size, bool write, bool data);

// An access at a by a stub that does some of them: a branch for when it's not one. Its registers are none of the
// SH-2's, so nothing is written back.
static a64ins* turboStub(struct Ctx* x, a64ins* stub, struct Ea a, int val, int dst)
{
	struct A64* const e = &x->e;
	if (a.known) {
		a64_mov_w_imm(e, 1, a.at);
	} else if (a.reg != 1) {
		a64_mov_w(e, 1, a.reg);
	}
	if (val >= 0 && val != 2) {
		a64_mov_w(e, 2, val);
	}
	a64_patch(a64_bl(e), stub);
	a64ins* const no = (a64_bcond)(e, A64_NE);
	if (dst > 0) {
		a64_mov_w(e, dst, 0);
	}
	return no;
}

// 32 bits of the division unit's.
static a64ins* turboDiv(struct Ctx* x, struct Ea a, int val, int dst)
{
	return turboStub(x, StubDiv[val >= 0], a, val, dst);
}

// The same out of line, from the main path's branches in `from`, then back to where the main path goes on.
static a64ins* turboSlow(struct Ctx* x, const void* fn, a64ins* const* from, unsigned n, const struct Regs* snap, struct Ea a, int val, int dst, unsigned sign, int keep, int but)
{
	const struct A64 hot = x->e;
	const uint16_t tsPend = x->tsPend;
	x->e = x->cold;
	x->tsPend = 0;
	for (unsigned i = 0; i < n; i++) {
		if (from[i]) {
			a64_patch(from[i], x->e.p);
		}
	}
	// (The steps the main path has yet to add, for the helper's time alone.)
	if (tsPend) {
		a64_add_w_imm(&x->e, RTS, RTS, tsPend);
	}
	a64ins* done = NULL;
#ifdef SH2_WINDOW
	a64ins* written = NULL;
	for (unsigned k = 0; k < 3; k++) {
		if (fn == turboFn(1u << k, true, true) && !a.known) {
			a64ins* const no = turboStub(x, StubWindow[x->which][k], a, val, dst);
			written = (a64_b)(&x->e);
			(a64_patch)(no, x->e.p);
			a.reg = 1;
			val = 2;
		}
	}
#endif
	if (fn == (const void*) sh2JitRead32 || (fn == (const void*) sh2TurboWrite32 && !a.known)) {
		a64ins* const no = turboDiv(x, a, val, dst);
		done = (a64_b)(&x->e);
		(a64_patch)(no, x->e.p);
		a.reg = a.known ? 0 : 1;
		val = val >= 0 ? 2 : val;
	}
	turboHelper(x, fn, snap, a, val, dst, sign, keep, but);
	if (done) {
		(a64_patch)(done, x->e.p);
	}
#ifdef SH2_WINDOW
	if (written) {
		(a64_patch)(written, x->e.p);
	}
#endif
	if (tsPend) {
		a64_sub_w_imm(&x->e, RTS, RTS, tsPend);
	}
	a64ins* const back = a64_b(&x->e);
	x->cold = x->e;
	x->e = hot;
	x->tsPend = tsPend;
	x->e.full |= x->cold.full;
	(a64_patch)(back, x->e.p);
	return back;
}

// Whether a constant address is in the RAM read and written in line.
static bool turboPlain(uint32_t A, unsigned size)
{
	return SH2_JIT_RAM_AT(A) && !(A & (size - 1)) && !SH2_RAM_CACHED(A);
}

static const void* turboFn(unsigned size, bool write, bool data)
{
	if (write) {
		return size == 1 ? (const void*) sh2TurboWrite8 : size == 2 ? (const void*) sh2TurboWrite16 : (const void*) sh2TurboWrite32;
	}
	if (!data) {
		return size == 2 ? (const void*) sh2JitRead16I : (const void*) sh2JitRead32I;
	}
	return size == 1 ? (const void*) sh2JitRead8 : size == 2 ? (const void*) sh2JitRead16 : (const void*) sh2JitRead32;
}

// Whether w[ea] is an aligned address of the RAM: a branch when not, its offset in w9 when it is. A read
// looks for the page each CPU reads through its own cache too; the code map has that page marked for a
// write (sh2jit.c codeMapClear). (These branches leave the pending steps to turboSlow.)
static a64ins* turboRange(struct Ctx* x, unsigned size, bool write, int ea)
{
	struct A64* const e = &x->e;
	a64_eor_w_imm(e, 9, ea, SH2_JIT_RAM_BASE);
#ifdef SH2_RAM_CACHED_PAGE
	if (!write) {
		a64_ubfm_w(e, 10, 9, 8, SH2_JIT_RAM_BITS - 1);
		a64_tst_w_imm(e, 9, ~0u << SH2_JIT_RAM_AREA | (size - 1));
		a64_ccmp_w_imm(e, 10, SH2_RAM_CACHED_PAGE, 4, A64_EQ);
		a64ins* const slow = (a64_bcond)(e, A64_EQ);
		a64_ubfm_w(e, 9, 9, 0, SH2_JIT_RAM_BITS - 1);
		return slow;
	}
#endif
	(void) write;
	a64_tst_w_imm(e, 9, ~0u << SH2_JIT_RAM_AREA | (size - 1));
	a64ins* const slow = (a64_bcond)(e, A64_NE);
	a64_ubfm_w(e, 9, 9, 0, SH2_JIT_RAM_BITS - 1);
	return slow;
}

// The RAM at an offset in w9 (at < 0) or the constant `at`, into w[dst].
static void turboLoad(struct Ctx* x, unsigned size, int64_t at, int dst, bool sign)
{
	struct A64* const e = &x->e;
	if (at >= 0) {
		const uint32_t o = (uint32_t) at ^ (size == 1);
		if (o / size < 4096) {
			if (size == 4) {
				a64_ldr_w(e, dst, RRAM, o);
			} else if (size == 2) {
				(sign ? a64_ldrsh_w : a64_ldrh_w)(e, dst, RRAM, o);
			} else {
				(sign ? a64_ldrsb_w : a64_ldrb_w)(e, dst, RRAM, o);
			}
			if (size == 4) {
				a64_ror_w_imm(e, dst, dst, 16);
			}
			return;
		}
		a64_mov_w_imm(e, 9, o);
	} else if (size == 1) {
		a64_eor_w_imm(e, 9, 9, 1);
	}
	if (size == 4) {
		a64_ldr_w_reg(e, dst, RRAM, 9);
		a64_ror_w_imm(e, dst, dst, 16);
	} else if (size == 2) {
		(sign ? a64_ldrsh_w_reg : a64_ldrh_w_reg)(e, dst, RRAM, 9);
	} else {
		(sign ? a64_ldrsb_w_reg : a64_ldrb_w_reg)(e, dst, RRAM, 9);
	}
}

static struct Ea eaReg(struct Ctx* x, unsigned g, int32_t disp)
{
	struct Ea a = { false, 0, 0 };
	uint32_t v;
	if (regKnown(x, g, &v)) {
		a.known = true;
		a.at = v + (uint32_t) disp;
		return a;
	}
	const int h = regRead(x, g);
	a.reg = h;
	if (disp) {
		a64_add_w_imm(&x->e, 1, h, (uint32_t) disp);
		a.reg = 1;
	}
	return a;
}

static struct Ea eaSum(struct Ctx* x, unsigned g, unsigned f)
{
	uint32_t v, w;
	const bool kg = regKnown(x, g, &v), kf = regKnown(x, f, &w);
	if (kg && kf) {
		return (struct Ea) { true, v + w, 0 };
	}
	const int a = regRead(x, g), b = regRead(x, f);
	a64_add_w(&x->e, 1, a, b);
	return (struct Ea) { false, 0, 1 };
}

// A read into w[dst] (the main path's), dg the SH-2 register it's for (-1: none), whose old value a helper
// needn't leave there. data: false for a PC-relative one.
static void turboReadTo(struct Ctx* x, struct Ea a, unsigned size, bool sign, int dst, int dg, bool data, int keep)
{
	const void* const fn = turboFn(size, false, data);
	const struct Regs snap = x->regs;
	if (a.known && turboPlain(a.at, size)) {
		turboLoad(x, size, a.at & SH2_JIT_RAM_MASK, dst, sign);
		tsStep(x);
		return;
	}
	if (a.known && size == 4 && a.at >= 0xFFFFFF00 && a.at < 0xFFFFFF20) {
		tsFlush(x);
		a64ins* const from[1] = { turboDiv(x, a, -1, dst) };
		turboSlow(x, fn, from, 1, &snap, a, -1, dst, 0, keep, dg);
	} else if (a.known) {
		// (Not one that's read in line.)
		tsFlush(x);
		turboHelper(x, fn, &snap, a, -1, dst, sign ? size : 0, keep, dg);
	} else {
		a64ins* const from[1] = { turboRange(x, size, false, a.reg) };
		turboLoad(x, size, -1, dst, sign);
		turboSlow(x, fn, from, 1, &snap, a, -1, dst, sign ? size : 0, keep, dg);
	}
	tsStep(x);
}

// A read into the SH-2's register g.
static void turboRead(struct Ctx* x, struct Ea a, unsigned size, bool sign, unsigned g, bool data)
{
	if (x->regs.known & (1u << g)) {
		regGone(x, g);  // (The register it's given has nothing to write back.)
	}
	const int h = hostFor(x, g);
	turboReadTo(x, a, size, sign, h, (int) g, data, -1);
	regWritten(x, g);
}

// A write of w[val].
static void turboWrite(struct Ctx* x, struct Ea a, unsigned size, int val)
{
	struct A64* const e = &x->e;
	const void* const fn = turboFn(size, true, true);
	const struct Regs snap = x->regs;
	a64ins* from[2] = { NULL, NULL };
	if (a.known && size == 4 && a.at >= 0xFFFFFF00 && a.at < 0xFFFFFF20) {
		tsFlush(x);
		from[0] = turboDiv(x, a, val, -1);
		turboSlow(x, fn, from, 1, &snap, a, 2, -1, 0, -1, -1);
		x->checkNext = true;
		tsStep(x);
		return;
	}
	if (a.known && !turboPlain(a.at, size)) {
		tsFlush(x);
		turboHelper(x, fn, &snap, a, val, -1, 0, -1, -1);
		x->checkNext = true;
		tsStep(x);
		return;
	}
	if (a.known) {
		a64_mov_w_imm(e, 9, a.at & SH2_JIT_RAM_MASK);
	} else {
		from[0] = turboRange(x, size, true, a.reg);
	}
	// A write over compiled code goes the long way, which drops the code; and so does any while this
	// CPU's DMA runs, which pays its penalty (sh2.c dmaPenalty: x27 then has every word marked).
	a64_lsr_w_imm(e, 10, 9, 1);
	if (size == 4) {
		a64_ldrh_w_reg(e, 10, RMAP, 10);
	} else {
		a64_ldrb_w_reg(e, 10, RMAP, 10);
	}
	from[1] = (a64_cbnz_w)(e, 10);
	if (!x->wrote) {
		// Counted once on a path through the block: a wait loop only asks whether anything was written.
		a64_ldr_w(e, 10, RC, OFF(park_ops));
		a64_add_w_imm(e, 10, 10, 1);
		a64_str_w(e, 10, RC, OFF(park_ops));
	}
	if (size == 4) {
		a64_ror_w_imm(e, 10, val, 16);
		a64_str_w_reg(e, 10, RRAM, 9);
	} else if (size == 2) {
		a64_strh_w_reg(e, val, RRAM, 9);
	} else {
		a64_eor_w_imm(e, 9, 9, 1);
		a64_strb_w_reg(e, val, RRAM, 9);
	}
	x->wrote = true;
	x->checkNext |= x->coldBack != NULL;  // (another write in the same instruction)
	x->coldBack = turboSlow(x, fn, from, 2, &snap, a, val, -1, 0, -1, -1);
	x->coldAt = e->p;
	tsStep(x);
}

// ---- Instructions

static void turboCond(struct Ctx* x, int cond)
{
	a64_cset_w(&x->e, regWrite(x, GT), cond);
}

// A simple instruction (isSimpleOp), or false for emitSimpleBody() to do through ld() and st().
static bool turboBody(struct Ctx* x, unsigned op, uint16_t w)
{
	struct A64* const e = &x->e;
	const unsigned n = (w >> 8) & 0xF, m = (w >> 4) & 0xF;
	uint32_t v, u;
	switch (op) {
	case OP_MOV_IMM_REG:
		regSet(x, n, (uint32_t) (int8_t) w);
		return true;
	case OP_MOV_REG_REG:
		regCopy(x, n, m);
		return true;

	case OP_MOV_B_REGINDIR_REG:
	case OP_MOV_W_REGINDIR_REG:
	case OP_MOV_L_REGINDIR_REG: {
		const unsigned size = op == OP_MOV_B_REGINDIR_REG ? 1 : op == OP_MOV_W_REGINDIR_REG ? 2 : 4;
		turboRead(x, eaReg(x, m, 0), size, size < 4, n, true);
		return true;
	}
	case OP_MOV_B_REGINDIRPI_REG:
	case OP_MOV_W_REGINDIRPI_REG:
	case OP_MOV_L_REGINDIRPI_REG: {
		const unsigned size = op == OP_MOV_B_REGINDIRPI_REG ? 1 : op == OP_MOV_W_REGINDIRPI_REG ? 2 : 4;
		struct Ea a = eaReg(x, m, 0);
		if (a.known) {
			regSet(x, m, a.at + size);
		} else {
			a64_mov_w(e, 1, a.reg);
			a.reg = 1;
			const int h = regChange(x, m);
			a64_add_w_imm(e, h, h, size);
		}
		turboRead(x, a, size, size < 4, n, true);
		return true;
	}
	case OP_MOV_L_REGINDIRDISP_REG:
		turboRead(x, eaReg(x, m, (w & 0xF) << 2), 4, false, n, true);
		return true;
	case OP_MOV_B_REGINDIRDISP_REG0:
	case OP_MOV_W_REGINDIRDISP_REG0: {
		const unsigned size = op == OP_MOV_B_REGINDIRDISP_REG0 ? 1 : 2;
		turboRead(x, eaReg(x, m, (w & 0xF) * size), size, true, 0, true);
		return true;
	}
	case OP_MOV_B_IDXREGINDIR_REG:
	case OP_MOV_W_IDXREGINDIR_REG:
	case OP_MOV_L_IDXREGINDIR_REG: {
		const unsigned size = op == OP_MOV_B_IDXREGINDIR_REG ? 1 : op == OP_MOV_W_IDXREGINDIR_REG ? 2 : 4;
		turboRead(x, eaSum(x, 0, m), size, size < 4, n, true);
		return true;
	}
	case OP_MOV_B_GBRINDIRDISP_REG0:
	case OP_MOV_W_GBRINDIRDISP_REG0:
	case OP_MOV_L_GBRINDIRDISP_REG0: {
		const unsigned size = op == OP_MOV_B_GBRINDIRDISP_REG0 ? 1 : op == OP_MOV_W_GBRINDIRDISP_REG0 ? 2 : 4;
		turboRead(x, eaReg(x, GGBR, (w & 0xFF) * size), size, size < 4, 0, true);
		return true;
	}

	case OP_MOV_B_REG_REGINDIR:
	case OP_MOV_W_REG_REGINDIR:
	case OP_MOV_L_REG_REGINDIR: {
		const int val = regRead(x, m);
		turboWrite(x, eaReg(x, n, 0), op == OP_MOV_B_REG_REGINDIR ? 1 : op == OP_MOV_W_REG_REGINDIR ? 2 : 4, val);
		return true;
	}
	case OP_MOV_B_REG_REGINDIRPD:
	case OP_MOV_W_REG_REGINDIRPD:
	case OP_MOV_L_REG_REGINDIRPD: {
		const unsigned size = op == OP_MOV_B_REG_REGINDIRPD ? 1 : op == OP_MOV_W_REG_REGINDIRPD ? 2 : 4;
		int val = regRead(x, m);
		if (m == n) {
			a64_mov_w(e, 2, val);  // (as it was before)
			val = 2;
		}
		struct Ea a = { false, 0, 0 };
		if (regKnown(x, n, &v)) {
			a.known = true;
			a.at = v - size;
			regSet(x, n, a.at);
		} else {
			a.reg = regChange(x, n);
			a64_sub_w_imm(e, a.reg, a.reg, size);
		}
		turboWrite(x, a, size, val);
		return true;
	}
	case OP_MOV_L_REG_REGINDIRDISP: {
		const int val = regRead(x, m);
		turboWrite(x, eaReg(x, n, (w & 0xF) << 2), 4, val);
		return true;
	}
	case OP_MOV_B_REG0_REGINDIRDISP:
	case OP_MOV_W_REG0_REGINDIRDISP: {
		const unsigned size = op == OP_MOV_B_REG0_REGINDIRDISP ? 1 : 2;
		const int val = regRead(x, 0);
		turboWrite(x, eaReg(x, m, (w & 0xF) * size), size, val);
		return true;
	}
	case OP_MOV_B_REG_IDXREGINDIR:
	case OP_MOV_W_REG_IDXREGINDIR:
	case OP_MOV_L_REG_IDXREGINDIR: {
		const int val = regRead(x, m);
		turboWrite(x, eaSum(x, 0, n), op == OP_MOV_B_REG_IDXREGINDIR ? 1 : op == OP_MOV_W_REG_IDXREGINDIR ? 2 : 4, val);
		return true;
	}
	case OP_MOV_B_REG0_GBRINDIRDISP:
	case OP_MOV_W_REG0_GBRINDIRDISP:
	case OP_MOV_L_REG0_GBRINDIRDISP: {
		const unsigned size = op == OP_MOV_B_REG0_GBRINDIRDISP ? 1 : op == OP_MOV_W_REG0_GBRINDIRDISP ? 2 : 4;
		const int val = regRead(x, 0);
		turboWrite(x, eaReg(x, GGBR, (w & 0xFF) * size), size, val);
		return true;
	}

	case OP_ADD_IMM_REG: {
		const int32_t i = (int8_t) w;
		if (regKnown(x, n, &v)) {
			regSet(x, n, v + (uint32_t) i);
			return true;
		}
		const int h = regChange(x, n);
		if (i < 0) {
			a64_sub_w_imm(e, h, h, (uint32_t) -i);
		} else {
			a64_add_w_imm(e, h, h, (uint32_t) i);
		}
		return true;
	}
	case OP_ADD_REG_REG:
	case OP_SUB_REG_REG:
	case OP_AND_REG_REG:
	case OP_OR_REG_REG:
	case OP_XOR_REG_REG: {
		if (op == OP_ADD_REG_REG && regKnown(x, n, &v) && regKnown(x, m, &u)) {
			regSet(x, n, v + u);
			return true;
		}
		const int b = regRead(x, m), a = regChange(x, n);
		(op == OP_ADD_REG_REG ? a64_add_w : op == OP_SUB_REG_REG ? a64_sub_w : op == OP_AND_REG_REG ? a64_and_w : op == OP_OR_REG_REG ? a64_orr_w : a64_eor_w)(e, a, a, b);
		return true;
	}
	case OP_AND_IMM_REG0:
	case OP_OR_IMM_REG0:
	case OP_XOR_IMM_REG0: {
		const uint32_t i = (uint8_t) w;
		if (!i) {
			if (op == OP_AND_IMM_REG0) {
				regSet(x, 0, 0);
			}
			return true;
		}
		const int h = regChange(x, 0);
		if (a64_logimm32(i) >= 0) {
			(op == OP_AND_IMM_REG0 ? a64_and_w_imm : op == OP_OR_IMM_REG0 ? a64_orr_w_imm : a64_eor_w_imm)(e, h, h, i);
		} else {
			a64_mov_w_imm(e, 9, i);
			(op == OP_AND_IMM_REG0 ? a64_and_w : op == OP_OR_IMM_REG0 ? a64_orr_w : a64_eor_w)(e, h, h, 9);
		}
		return true;
	}
	case OP_NEG_REG_REG:
	case OP_NOT_REG_REG:
	case OP_EXTS_B_REG_REG:
	case OP_EXTS_W_REG_REG:
	case OP_EXTU_B_REG_REG:
	case OP_EXTU_W_REG_REG: {
		const int b = regRead(x, m), a = regWrite(x, n);
		(op == OP_NEG_REG_REG ? a64_neg_w : op == OP_NOT_REG_REG ? a64_mvn_w : op == OP_EXTS_B_REG_REG ? a64_sxtb_w : op == OP_EXTS_W_REG_REG ? a64_sxth_w : op == OP_EXTU_B_REG_REG ? a64_uxtb_w : a64_uxth_w)(e, a, b);
		return true;
	}
	case OP_SWAP_W_REG_REG: {
		const int b = regRead(x, m);
		a64_ror_w_imm(e, regWrite(x, n), b, 16);
		return true;
	}
	case OP_SWAP_B_REG_REG: {
		// The low two bytes the other way round.
		const int b = regRead(x, m);
		a64_rev16_w(e, 9, b);
		const int a = regWrite(x, n);
		if (a != b) {
			a64_mov_w(e, a, b);
		}
		a64_bfm_w(e, a, 9, 0, 15);
		return true;
	}
	case OP_XTRCT_REG_REG: {
		const int b = regRead(x, m), a = regChange(x, n);
		a64_extr_w(e, a, b, a, 16);
		return true;
	}

	case OP_MOVT_REG:
		regCopy(x, n, GT);
		return true;
	case OP_CLRT:
	case OP_SETT:
		regSet(x, GT, op == OP_SETT);
		return true;
	case OP_NOP:
		return true;
	case OP_TST_IMM_REG0: {
		const uint32_t i = (uint8_t) w;
		const int a = regRead(x, 0);
		if (a64_logimm32(i) >= 0) {
			a64_tst_w_imm(e, a, i);
		} else {
			a64_mov_w_imm(e, 9, i);
			a64_tst_w(e, a, 9);
		}
		turboCond(x, A64_EQ);
		return true;
	}
	case OP_TST_REG_REG: {
		const int a = regRead(x, n), b = regRead(x, m);
		a64_tst_w(e, a, b);
		turboCond(x, A64_EQ);
		return true;
	}
	case OP_CMP_EQ_IMM_REG0: {
		const int32_t i = (int8_t) w;
		const int a = regRead(x, 0);
		if (i < 0) {
			a64_cmn_w_imm(e, a, (uint32_t) -i);
		} else {
			a64_cmp_w_imm(e, a, (uint32_t) i);
		}
		turboCond(x, A64_EQ);
		return true;
	}
	case OP_CMP_EQ_REG_REG:
	case OP_CMP_HS_REG_REG:
	case OP_CMP_GE_REG_REG:
	case OP_CMP_HI_REG_REG:
	case OP_CMP_GT_REG_REG: {
		const int a = regRead(x, n), b = regRead(x, m);
		a64_cmp_w(e, a, b);
		turboCond(x, op == OP_CMP_EQ_REG_REG ? A64_EQ : op == OP_CMP_HS_REG_REG ? A64_HS : op == OP_CMP_GE_REG_REG ? A64_GE : op == OP_CMP_HI_REG_REG ? A64_HI : A64_GT);
		return true;
	}
	case OP_CMP_PZ_REG:
	case OP_CMP_PL_REG:
		a64_cmp_w_imm(e, regRead(x, n), 0);
		turboCond(x, op == OP_CMP_PZ_REG ? A64_GE : A64_GT);
		return true;
	case OP_DT: {
		const int a = regChange(x, n);
		a64_subs_w_imm(e, a, a, 1);
		turboCond(x, A64_EQ);
		return true;
	}

	case OP_SHLL_REG:
	case OP_SHLR_REG:
	case OP_SHAR_REG: {
		const int a = regChange(x, n), t = regWrite(x, GT);
		if (op == OP_SHLL_REG) {
			a64_lsr_w_imm(e, t, a, 31);
			a64_lsl_w_imm(e, a, a, 1);
		} else {
			a64_ubfm_w(e, t, a, 0, 0);
			(op == OP_SHLR_REG ? a64_lsr_w_imm : a64_asr_w_imm)(e, a, a, 1);
		}
		return true;
	}
	case OP_SHLL2_REG: case OP_SHLL8_REG: case OP_SHLL16_REG:
	case OP_SHLR2_REG: case OP_SHLR8_REG: case OP_SHLR16_REG: {
		const int s = (op == OP_SHLL2_REG || op == OP_SHLR2_REG) ? 2 : (op == OP_SHLL8_REG || op == OP_SHLR8_REG) ? 8 : 16;
		const bool left = op == OP_SHLL2_REG || op == OP_SHLL8_REG || op == OP_SHLL16_REG;
		if (regKnown(x, n, &v)) {
			regSet(x, n, left ? v << s : v >> s);
			return true;
		}
		const int a = regChange(x, n);
		(left ? a64_lsl_w_imm : a64_lsr_w_imm)(e, a, a, s);
		return true;
	}
	case OP_ROTL_REG:
	case OP_ROTR_REG: {
		const int a = regChange(x, n), t = regWrite(x, GT);
		if (op == OP_ROTL_REG) {
			a64_ror_w_imm(e, a, a, 31);
			a64_ubfm_w(e, t, a, 0, 0);
		} else {
			a64_ubfm_w(e, t, a, 0, 0);
			a64_ror_w_imm(e, a, a, 1);
		}
		return true;
	}
	case OP_ROTCL_REG:
	case OP_ROTCR_REG: {
		const int a = regChange(x, n), t = regChange(x, GT);
		if (op == OP_ROTCL_REG) {
			a64_lsr_w_imm(e, 9, a, 31);
			a64_add_w_lsl(e, a, t, a, 1);
			a64_mov_w(e, t, 9);
		} else {
			// (T under Rn's bit 0, and the 32 bits from bit 1 of the two.)
			a64_ubfm_w(e, 9, a, 0, 0);
			a64_extr_w(e, a, t, a, 1);
			a64_mov_w(e, t, 9);
		}
		return true;
	}

	case OP_ADDC_REG_REG:
	case OP_SUBC_REG_REG: {
		const int b = regRead(x, m), a = regChange(x, n), t = regChange(x, GT);
		if (op == OP_ADDC_REG_REG) {
			a64_cmp_w_imm(e, t, 1);  // (the carry: T)
			a64_adcs_w(e, a, a, b);
			a64_cset_w(e, t, A64_HS);
		} else {
			a64_cmp_w(e, WZR, t);    // (the carry: not T)
			a64_sbcs_w(e, a, a, b);
			a64_cset_w(e, t, A64_LO);
		}
		return true;
	}
	case OP_DIV0U: {
		const int sr = regChange(x, GSR);
		a64_and_w_imm(e, sr, sr, ~0x300u);
		regSet(x, GT, 0);
		return true;
	}
	case OP_DIV0S_REG_REG: {
		// Q and M the signs of Rn and Rm, T whether they differ.
		const int a = regRead(x, n), b = regRead(x, m), sr = regChange(x, GSR), t = regWrite(x, GT);
		a64_lsr_w_imm(e, 9, a, 31);
		a64_lsr_w_imm(e, 10, b, 31);
		a64_bfm_w(e, sr, 9, 24, 0);
		a64_bfm_w(e, sr, 10, 23, 0);
		a64_eor_w(e, t, 9, 10);
		return true;
	}
	case OP_DIV1_REG_REG: {
		// A step of the division: Rn and T shifted up, then Rm taken off when Q and M agree or added when
		// they don't; with q the bit shifted out and c the carry of that, Q is q ^ M ^ c and T is
		// whether it's M.
		const int b = regRead(x, m), a = regChange(x, n), sr = regChange(x, GSR), t = regChange(x, GT);
		const int d = m == n ? 11 : b;  // (Rm is Rn after the shift, as the manual's DIV1 has it)
		a64_lsr_w_imm(e, 10, a, 31);
		a64_add_w_lsl(e, 11, t, a, 1);
		a64_eor_w_lsr(e, 12, sr, sr, 1);  // (bit 8: Q ^ M)
		a64_subs_w(e, 0, 11, d);
		a64_cset_w(e, 1, A64_LO);
		a64_adds_w(e, 2, 11, d);
		a64_cset_w(e, 9, A64_HS);
		a64_tst_w_imm(e, 12, 0x100);
		a64_csel_w(e, a, 0, 2, A64_EQ);
		a64_csel_w(e, 1, 1, 9, A64_EQ);
		a64_eor_w(e, 10, 10, 1);
		a64_eor_w_imm(e, t, 10, 1);
		a64_eor_w_lsr(e, 12, 10, sr, 9);
		a64_bfm_w(e, sr, 12, 24, 0);
		return true;
	}

	case OP_CLRMAC:
		regSet(x, GMACH, 0);
		regSet(x, GMACL, 0);
		return true;
	case OP_MULS_W_REG_REG:
	case OP_MULU_W_REG_REG: {
		const int a = regRead(x, n), b = regRead(x, m);
		(op == OP_MULS_W_REG_REG ? a64_sxth_w : a64_uxth_w)(e, 9, a);
		(op == OP_MULS_W_REG_REG ? a64_sxth_w : a64_uxth_w)(e, 10, b);
		a64_mul_w(e, regWrite(x, GMACL), 9, 10);
		return true;
	}
	case OP_MAC_L: {
		// @Rn+ into w2, then @Rm+ into w0 (w2 kept over it), their product onto MACH:MACL.
		struct Ea ea[2];
		for (unsigned k = 0; k < 2; k++) {
			const unsigned g = k ? m : n;
			if (regKnown(x, g, &v)) {
				ea[k] = (struct Ea) { true, v, 0 };
				regSet(x, g, v + 4);
			} else {
				const int h = regChange(x, g);
				a64_mov_w(e, 1, h);
				a64_add_w_imm(e, h, h, 4);
				ea[k] = (struct Ea) { false, 0, 1 };
			}
			turboReadTo(x, ea[k], 4, false, k ? 0 : 2, -1, true, k ? 2 : -1);
		}
		const int sr = regRead(x, GSR), hi = regChange(x, GMACH), lo = regChange(x, GMACL);
		// (With S set the sum saturates, in C. A TBNZ wouldn't reach the code out of line.)
		a64_tst_w_imm(e, sr, 2);
		a64ins* const sat[1] = { a64_bcond(e, A64_NE) };
		const struct Regs snap = x->regs;
		a64_smull(e, 10, 2, 0);
		a64_orr_x_lsl(e, 11, lo, hi, 32);
		a64_add_x(e, 10, 10, 11);
		a64_mov_w(e, lo, 10);
		a64_lsr_x_imm(e, hi, 10, 32);
		turboSlow(x, (const void*) sh2JitMacLSum, sat, 1, &snap, (struct Ea) { false, 0, 2 }, 0, -1, 0, -1, -1);
		tsStep(x);
		return true;
	}
	case OP_TAS_B_REGINDIR:
		// (In C: a CPU waiting for the other to clear the byte goes round here without leaving for the interpreter.)
		if (regKnown(x, n, &v)) {
			a64_mov_w_imm(e, 1, v);
		} else {
			a64_mov_w(e, 1, regRead(x, n));
		}
		callHelper(x, (const void*) sh2JitTas);
		a64_cmp_w_imm(e, 0, 0);
		turboCond(x, A64_EQ);
		return true;
	case OP_MAC_W:
		// (In C, which leaves its registers in memory.)
		a64_mov_w_imm(e, 1, (n << 4) | m);
		callHelper(x, (const void*) sh2JitMacW);
		regGone(x, n);
		regGone(x, m);
		regGone(x, GMACH);
		regGone(x, GMACL);
		return true;
	}
	return false;
}
