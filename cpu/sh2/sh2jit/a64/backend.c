/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The SH-2 recompiler's AArch64 backend (sh2jit.c is the shared front end). x86-64 runs it too where
 * sh2config.h has SH2_X64_AS_A64: Turbo's timing hangs on where its code looks at the limit and for
 * exceptions, so two machines play the same only with the same code. */
#include "../../sh2jit-internal.h"

#if SH2JIT_A64

#if defined(__x86_64__)
// The CPU, the timestamp, the limit, the RAM, its map and one of Turbo's in registers C keeps; the
// calls' arguments, x9-x11 and x3 in others; the rest in memory.
#define A64X64_MAP { RDI, RSI, RDX, R9, -1, -1, -1, -1, -1, RAX, RCX, R8, -1, -1, -1, -1, -1, -1, -1, RBX, -1, -1, RBP, -1, -1, R12, R13, R14, R15, -1, -1 }
#define A64X64_LINK
#include "x64a64.h"
#else
#include "a64emit.h"
#endif

jitins* backendCodeAlloc(size_t size)
{
#ifdef MADV_HUGEPAGE
	// On 2 MB pages where the system has them for the asking: a small core's TLB holds few pages, and the code
	// that runs is spread over many of 4 KB.
	const size_t big = (size_t) 2 << 20;
	a64ins* const p = a64_code_alloc(size + big);
	if (p) {
		jitins* const code = (jitins*) (((uintptr_t) p + big - 1) & ~(uintptr_t) (big - 1));
		(void) madvise(code, size, MADV_HUGEPAGE);
		return code;
	}
#endif
	return a64_code_alloc(size);
}

void backendLink(jitins* site, const void* to)
{
	a64_link(site, to);
}

// A link site back to what a64_link_site wrote (on into the chain's lookup).
void backendUnlink(jitins* site)
{
	a64_unlink(site);
}

// Registers. x19 the CPU running, x20 the other CPU, x21 the host address of the block's first
// instruction, x22 the timestamp, x23 &SH7095_mem_timestamp, x24 the bus time (the master's, written
// back before memory accesses, switches and exits), x25 the next event's time, x26 the timers' next
// time, x27 MA_until, x28 EPending, x29 EPending as the last DoID saw it (bit 0: the last fetch found
// a word other than the compiled one, Pipe_IF holding it). Scratch: x0-x17, x30.
//
// Both CPUs run in native code together: when the master's turn ends (the run loop's slave
// catch-up) it saves where it goes on (jit_resume) and jumps to where the slave left off, and back;
// a CPU with no native code at its state sends both back to C (the Exit stub), the run loop carrying
// on from the same point.
// x25, x26: the limits a boundary compares the timestamp with (master: the slave's timestamp + 1;
// the next event and the timers, or 0x80000000 once the bus time has reached the event; slave: the
// lower of the master's timestamp and the timers), x18 MA_until - 0x20000000 (a fetch at PC & 2).
enum { RC = 19, ROTHER = 20, RPAGE = 21, RTS = 22, RMEMP = 23, RMEM = 24, RLIM = 25, RMA = 27, REP = 28, RSNAP = 29, RMAK = 18 };

void (*EnterStub)(struct Sh2* c, void* code);
void (*MatStub)(struct Sh2* c, uint32_t snap, void* mat);
static a64ins* StubExit;
static a64ins* StubDispatch;
static a64ins* StubGo[2];        // Fast's: the same with the registers as they are
static a64ins* StubExitLazy[2];  // x9: the boundary's state writer
static a64ins* StubExitMem[2];
static a64ins* StubLinkMiss[2];
static a64ins* StubSwitch[2];    // x9: the state writer or 0, x30: where to go on
static a64ins* StubBoundary[2];  // a boundary's slow path: x9 the state writer or 0, x30 its compare
static a64ins* StubResume[2];
void* ResumeStub[2];
static a64ins* StubDiv[2];       // Turbo's: the division unit's register at w1 read into w0, or (1) written with w2
#ifdef SH2_WINDOW
static a64ins* StubWindow[2][3];  // Turbo's: a write of w2 at w1, of 1, 2 or 4 bytes
#endif
static a64ins* StubJump[2];      // Turbo's: a jump to w2 that found no block (jumpSeen), or the limit reached
// Ic: w1 a line's address; w0 = 0 when a way of its set holds it as memory does (sh2.h ic_way), the
// lookup then done (the LRU bits, ic_ok, ic_k, ic_ptr); 1 otherwise.
static a64ins* StubIcWay;
// Ic, a fetch's lookup out of line (w1 the address, w2 for Cmp the 32 bits compiled): a way's, else
// sh2JitFetch's (Cmp: other bits leave as a fetch miss does, Pipe_IF and x29 bit 0). IcTry: a way's,
// else sh2JitFetchIf's, w0 its result.
static a64ins* StubIcMiss[2];
static a64ins* StubIcMissCmp[2];
static a64ins* StubIcTry[2];
// A helper called from a block (arguments in w1, w2; result in w0): the cached registers written
// back before and loaded again after.
static const void* const Helpers[] = {
	sh2JitRead8, sh2JitRead16, sh2JitRead32, sh2JitRead16I, sh2JitRead32I,
	sh2JitWrite8, sh2JitWrite16, sh2JitWrite32, sh2JitMacL, sh2JitLdcSr, sh2JitMacW, sh2JitFetch, sh2JitFetchIf, sh2JitStale,
	sh2JitMacLSum, sh2JitCount, sh2JitTas, sh2TurboWrite8, sh2TurboWrite16, sh2TurboWrite32,
#ifdef SH2_POLL_PORTS
	sh2JitPoll,
#endif
	sh2JitFetchWord,
};
#define NHELPERS (sizeof(Helpers) / sizeof(Helpers[0]))
static bool isTurboWrite(const void* fn)
{
	return fn == (const void*) sh2TurboWrite8 || fn == (const void*) sh2TurboWrite16 || fn == (const void*) sh2TurboWrite32;
}
static bool isWriteHelper(const void* fn)
{
	return fn == (const void*) sh2JitWrite8 || fn == (const void*) sh2JitWrite16 || fn == (const void*) sh2JitWrite32 || fn == (const void*) sh2JitTas ||
	       isTurboWrite(fn);
}
static a64ins* StubHelper[2][NHELPERS];
// Turbo's count and wait loop rounds (sh2JitCount, sh2JitPoll): back with the limit it had.
#ifdef SH2_JIT_RAM_STORES
static a64ins* StubStore[2][3];  // Fast's: a write of w2 to the RAM at w1, of 1, 2 or 4 bytes
#endif
static a64ins* StubRound[2][3];
#ifdef SH2_POLL_PORTS
#define RoundPoll sh2JitPoll
#else
#define RoundPoll sh2JitCount
#endif
#ifdef SH2_SPINS
#define RoundSpin sh2JitSpin
#else
#define RoundSpin sh2JitCount
#endif
// Turbo's: the RAM (x26) and its code map (x27, the others' MA_until; jit_map: every word marked while
// the CPU's DMA runs). Its blocks keep SH-2 registers in x3-x8, x13, x14 and x21 (turbo.inc).
#define RRAM 26
#define RMAP 27

static void emitLimit(struct A64* e, unsigned which)
{
	a64_ldr_w(e, 11, RC, OFF(FRT_WDT_NextTS));
	if (which == 0) {
		if (Turn) {
			a64_ldr_w(e, RLIM, RC, OFF(jit_turn_until));
		} else {
			// (An inactive slave's timestamp is 0x7FFFFFFF: no +1 past it.)
			a64_ldr_w(e, 10, ROTHER, OFF(timestamp));
			a64_adds_w_imm(e, RLIM, 10, 1);
			a64_csel_w(e, RLIM, 10, RLIM, A64_VS);
		}
		a64_cmp_w(e, RLIM, 11);
		a64_csel_w(e, RLIM, RLIM, 11, A64_LT);
		a64_ldr_x(e, 16, RC, OFF(jit_next_event));
		a64_ldr_w(e, 12, 16, 0);
		if (!Turn) {
			// (In turns, the master stops only at its turn's end or when the bus time reaches the event.)
			a64_cmp_w(e, RLIM, 12);
			a64_csel_w(e, RLIM, RLIM, 12, A64_LT);
		}
		a64_movz_w(e, 13, 0x8000, 1);
		a64_cmp_w(e, RMEM, 12);
		a64_csel_w(e, RLIM, 13, RLIM, A64_GE);
		a64_ldr_w(e, 12, RC, OFF(DMA_PenaltyKludgeAccum));
		a64_cmp_w(e, 12, WZR);
		a64_csel_w(e, RLIM, 13, RLIM, A64_NE);
	} else {
		a64_ldr_w(e, 10, ROTHER, OFF(timestamp));
		a64_cmp_w(e, 10, 11);
		a64_csel_w(e, RLIM, 10, 11, A64_LT);
		a64_movz_w(e, 13, 0x8000, 1);
	}
	// (Compiled code written over: into the Boundary stub, which leaves.)
	a64_ldr_w(e, 10, RC, OFF(jit_drop));
	a64_cmp_w(e, 10, WZR);
	a64_csel_w(e, RLIM, 13, RLIM, A64_NE);
	if (Lean) {
		// (Turbo: an exception pending too, which its code looks for nowhere else but after an LDC to SR.)
		a64_ldr_w(e, 10, RC, OFF(EPending));
		a64_cmp_w(e, 10, WZR);
		a64_csel_w(e, RLIM, 13, RLIM, A64_NE);
	}
}

#if defined(__APPLE__) && defined(__aarch64__)
#define X18_IS_THE_SYSTEMS
#endif

// (For a fetch of a longword's second word, which only waits for a time no code gets to: Fast's doesn't look.)
// Apple's systems keep x18 to themselves and may clear it at any time: there regMAK() works the value
// out where it is used.
static void updateMAK(struct A64* e)
{
#ifdef X18_IS_THE_SYSTEMS
	(void) e;
#else
	if (SH2_MODE != SH2_MODE_FAST) {
		a64_movz_w(e, 9, 0x2000, 1);
		a64_sub_w(e, RMAK, RMA, 9);
	}
#endif
}

// The register holding MA_until - 0x20000000, for the compare that follows.
static int regMAK(struct A64* e)
{
#ifdef X18_IS_THE_SYSTEMS
	a64_movz_w(e, 17, 0x2000, 1);
	a64_sub_w(e, 17, RMA, 17);
	return 17;
#else
	(void) e;
	return RMAK;
#endif
}

// The cached registers from memory, and the limit (after a memory access or the other CPU's turn).
static void emitReload(struct A64* e, unsigned which)
{
	a64_ldr_w(e, RTS, RC, OFF(timestamp));
	a64_ldr_w(e, RMEM, RMEMP, 0);
	if (!Lean) {
		a64_ldr_w(e, RMA, RC, OFF(MA_until));
		updateMAK(e);
	}
	if (!Lean) {
		a64_ldr_w(e, REP, RC, OFF(EPending));
		a64_ldr_x(e, RRAM, RC, OFF(jit_ram));
	} else {
		a64_ldr_x(e, RMAP, RC, OFF(jit_map));
	}
	emitLimit(e, which);
}


// Fast's code keeps MA_until in its register alone, the timestamp's way.
#define FAST (!Lean && SH2_MODE == SH2_MODE_FAST)
static void stubWriteBack(struct A64* e, unsigned which)
{
	a64_str_w(e, RTS, RC, OFF(timestamp));
	if (FAST) {
		a64_str_w(e, RMA, RC, OFF(MA_until));
	}
	if (which == 0) {
		a64_str_w(e, RMEM, RMEMP, 0);
	}
}

// Turbo and Fast: the CPU in x[c], its state written, goes back to C in the middle of a block: the place and that
// state kept (sh2.h jit_again), so it goes on there if nothing has changed by then.
static void emitPlaceKept(struct A64* e, int c)
{
	a64_ldr_x(e, 10, c, OFF(jit_back));
	a64_str_x(e, 10, c, OFF(jit_again));
	a64_ldr_w(e, 10, c, OFF(PC));
	a64_str_w(e, 10, c, OFF(jit_again_pc));
	a64_ldr_w(e, 10, c, OFF(Pipe_ID));
	a64_str_w(e, 10, c, OFF(jit_again_id));
	a64_ldr_w(e, 10, c, OFF(Pipe_IF));
	a64_str_w(e, 10, c, OFF(jit_again_if));
	a64_ldr_w(e, 10, c, OFF(timestamp));
	a64_str_w(e, 10, c, OFF(jit_again_ts));
}

// Turbo: the start of a read's stub, for reads that touch neither the bus nor anything else: the machine's
// ROM with the cache on (sh2config.h SH2_JIT_ROM) and a cache's data array (area 6), done here
// with the cycle MemRead() takes, back to the caller; any other goes on.
static void emitPlainReads(struct A64* e, unsigned size)
{
	a64ins* toSlow[5];
	unsigned n = 0;
	if (size > 1) {
		a64_mov_w_imm(e, 9, size - 1);
		a64_tst_w(e, 1, 9);
		toSlow[n++] = a64_bcond(e, A64_NE);
	}
#ifdef SH2_JIT_ROM
	a64_lsr_w_imm(e, 9, 1, 25);
	a64_cmp_w_imm(e, 9, SH2_JIT_ROM >> 25);
	a64ins* const notRom = a64_bcond(e, A64_NE);
	a64_mov_x_imm(e, 10, OFF(CCR));
	a64_ldrb_w_reg(e, 10, RC, 10);
	a64_mov_x_imm(e, 16, (uintptr_t) &SH2_JIT_ROM_SIZE);
	a64_ldr_w(e, 11, 16, 0);
	a64_ubfm_w(e, 9, 1, 0, 24);
	toSlow[n++] = a64_tbz(e, 10, 0);
	a64_cmp_w(e, 9, 11);
	toSlow[n++] = a64_bcond(e, A64_HS);
	a64_mov_x_imm(e, 16, (uintptr_t) SH7095_FastMap);
	a64_lsr_w_imm(e, 9, 1, SH7095_EXT_MAP_GRAN_BITS);
	a64_ldr_x_reg_lsl3(e, 16, 16, 9);
	if (size == 1) {
		a64_eor_w_imm(e, 9, 1, 1);
		a64_ldrb_w_reg(e, 0, 16, 9);
	} else if (size == 2) {
		a64_ldrh_w_reg(e, 0, 16, 1);
	} else {
		a64_ldr_w_reg(e, 0, 16, 1);
		a64_ror_w_imm(e, 0, 0, 16);
	}
	a64_add_w_imm(e, RTS, RTS, 1);
	a64_ret(e);
	a64_patch(notRom, e->p);
#endif
	a64_lsr_w_imm(e, 9, 1, 29);
	a64_cmp_w_imm(e, 9, 6);
	toSlow[n++] = a64_bcond(e, A64_NE);
	// (sh2.c lineIndex: entry A >> 4 & 63, way A >> 10 & 3, the bytes in host-order 32-bit words)
	a64_ubfm_w(e, 9, 1, 4, 9);
	a64_add_x_lsl(e, 16, RC, 9, 6);
	a64_add_x_lsl(e, 16, 16, 9, 4);
	a64_ubfm_w(e, 9, 1, 10, 11);
	a64_add_x_lsl(e, 16, 16, 9, 4);
	a64_mov_x_imm(e, 10, OFF(Cache) + offsetof(struct Sh2CacheEntry, Data));
	a64_add_x(e, 16, 16, 10);
	a64_ubfm_w(e, 9, 1, 0, 3);
	if (size == 1) {
		a64_mov_w_imm(e, 10, 3);
		a64_eor_w(e, 9, 9, 10);
		a64_ldrb_w_reg(e, 0, 16, 9);
	} else if (size == 2) {
		a64_mov_w_imm(e, 10, 2);
		a64_eor_w(e, 9, 9, 10);
		a64_ldrh_w_reg(e, 0, 16, 9);
	} else {
		a64_ldr_w_reg(e, 0, 16, 9);
	}
	a64_add_w_imm(e, RTS, RTS, 1);
	a64_ret(e);
	for (unsigned i = 0; i < n; i++) {
		a64_patch(toSlow[i], e->p);
	}
}

void backendStubs(void)
{
	struct A64 a = { .p = Code, .end = Code + (64u << 10) / sizeof(a64ins) };
	struct A64* e = &a;
	a64ins* toExit[32];
	unsigned nExit = 0;
	a64ins* toMiss[4];
	unsigned nMiss = 0;
	a64ins* toDispatch[2];
	unsigned nDispatch = 0;

	codeMemWrite();
	// EnterStub(c, code)
	EnterStub = (void (*)(struct Sh2*, void*)) (void*) e->p;
	a64_entry(e);
	a64_stp_x_pre(e, 29, 30, SP, -96);
	a64_stp_x(e, 19, 20, SP, 16);
	a64_stp_x(e, 21, 22, SP, 32);
	a64_stp_x(e, 23, 24, SP, 48);
	a64_stp_x(e, 25, 26, SP, 64);
	a64_stp_x(e, 27, 28, SP, 80);
	a64_mov_x(e, 19, 0);
	a64_mov_x_imm(e, 20, (uintptr_t) &CPU[0]);
	a64_mov_x_imm(e, 10, (uintptr_t) &CPU[1]);
	a64_cmp_x(e, 19, 20);
	a64_csel_x(e, 20, 10, 20, A64_EQ);
	a64_mov_x_imm(e, RMEMP, (uintptr_t) &SH7095_mem_timestamp);
	if (Lean) {
		a64_mov_x_imm(e, RRAM, (uintptr_t) SH2_JIT_RAM);
	} else {
		a64_ldr_x(e, RRAM, 19, OFF(jit_ram));
	}
	if (Lean) {
		a64_ldr_x(e, RMAP, 19, OFF(jit_map));
	} else {
		a64_mov_x_imm(e, RMAP, (uintptr_t) sh2CodeMap);
	}
	a64_br(e, 1);

	// MatStub(c, snap, mat)
	MatStub = (void (*)(struct Sh2*, uint32_t, void*)) (void*) e->p;
	a64_entry(e);
	a64_br(e, 2);

	// Exit: back to C (this CPU's state already written; the other's written by its jit_mat if it
	// is switched out), neither CPU resumable.
	StubExit = e->p;
	a64_ldr_x(e, 10, 20, OFF(jit_resume));
	a64ins* noOther = a64_cbz_x(e, 10);
	a64_ldr_x(e, 11, 20, OFF(jit_mat));
	a64ins* noMat = a64_cbz_x(e, 11);
	a64_mov_x(e, 0, 20);
	a64_ldr_w(e, 1, 20, OFF(jit_snap));
	a64_blr(e, 11);
	a64_patch(noMat, e->p);
	if (Lean) {
		emitPlaceKept(e, 20);
	}
	a64_patch(noOther, e->p);
	a64_str_x(e, XZR, 19, OFF(jit_resume));
	a64_str_x(e, XZR, 20, OFF(jit_resume));
	a64_ldp_x(e, 19, 20, SP, 16);
	a64_ldp_x(e, 21, 22, SP, 32);
	a64_ldp_x(e, 23, 24, SP, 48);
	a64_ldp_x(e, 25, 26, SP, 64);
	a64_ldp_x(e, 27, 28, SP, 80);
	a64_ldp_x_post(e, 29, 30, SP, 96);
	a64_ret(e);

	// Dispatch: into the block for x19's state (written in memory), else Exit.
	StubDispatch = e->p;
	a64_ldr_w(e, 10, 19, OFF(PC));
	a64_lsr_w_imm(e, 11, 10, 1);
	a64_lsr_w_imm(e, 12, 10, 17);
	a64_eor_w(e, 11, 11, 12);
	a64_lsr_w_imm(e, 12, 10, 25);
	a64_eor_w(e, 11, 11, 12);
	a64_ubfm_w(e, 11, 11, 0, TABLE_BITS - 1);
	a64_ldr_x(e, 12, 19, OFF(jit_table));
	a64_add_x_lsl(e, 12, 12, 11, 5);
	a64_ldr_w(e, 13, 12, offsetof(struct Entry, pc));
	a64_cmp_w(e, 13, 10);
	toMiss[nMiss++] = a64_bcond(e, A64_NE);
	a64_ldr_w(e, 13, 12, offsetof(struct Entry, pipe_id));
	a64_ldr_w(e, 14, 19, OFF(Pipe_ID));
	a64_cmp_w(e, 13, 14);
	toMiss[nMiss++] = a64_bcond(e, A64_NE);
	a64_ldr_w(e, 13, 12, offsetof(struct Entry, pipe_if));
	a64_ldr_w(e, 14, 19, OFF(Pipe_IF));
	a64_cmp_w(e, 13, 14);
	toMiss[nMiss++] = a64_bcond(e, A64_NE);
	a64_ldr_w(e, 13, 19, OFF(timestamp));
	a64_ldr_w(e, 14, 19, OFF(FRT_WDT_NextTS));
	a64_cmp_w(e, 13, 14);
	toExit[nExit++] = a64_bcond(e, A64_GE);
	if (Ic) {
		// (Compiled code fetches through the cache, with instruction fills on.)
		a64_mov_x_imm(e, 14, OFF(CCR));
		a64_ldrb_w_reg(e, 13, 19, 14);
		a64_mov_w_imm(e, 14, CCR_CE | CCR_ID);
		a64_and_w(e, 13, 13, 14);
		a64_cmp_w_imm(e, 13, CCR_CE);
		toExit[nExit++] = a64_bcond(e, A64_NE);
	}
	if (Lean) {
		a64_ldr_w(e, 13, 19, OFF(EPending));
		toExit[nExit++] = a64_cbnz_w(e, 13);
	}
	a64_ldr_x(e, 13, 12, offsetof(struct Entry, code));
	toMiss[nMiss++] = a64_cbz_x(e, 13);
	a64_str_w(e, WZR, 19, OFF(jit_drop));
	if (Lean && !Ic) {
		// (Turbo: from a block, its registers are this CPU's; the slave's way in from C loads them.)
		a64_ldr_x(e, 14, 12, offsetof(struct Entry, fast));
		a64_cmp_x(e, 14, XZR);
		a64_csel_x(e, 13, 14, 13, A64_NE);
	}
	a64_br(e, 13);
	if (STEADY) {
		// (Fast and Turbo: a block not in the table, which holds one a slot, is found or compiled from here: leaving
		// for it would end the turn early, and so the timing would hang on what had run before.)
		for (unsigned i = 0; i < nMiss; i++) {
			a64_patch(toMiss[i], e->p);
		}
		a64_mov_x(e, 0, 19);
		a64_mov_x_imm(e, 16, (uintptr_t) dispatchMiss);
		a64_call_c(e, 16);
		toExit[nExit++] = a64_cbz_x(e, 0);
		a64_br(e, 0);
	} else {
		for (unsigned i = 0; i < nMiss; i++) {
			toExit[nExit++] = toMiss[i];
		}
	}

	// IcWay (x9-x17 and x30 are free here).
	{
		a64ins* const entry = e->p;
		a64_ubfm_w(e, 9, 1, 4, 9);
		a64_add_x_lsl(e, 10, RC, 9, 4);
		a64_mov_x_imm(e, 11, OFF(ic_way));
		a64_add_x(e, 10, 10, 11);
		a64_ldp_w(e, 11, 12, 10, 0);
		a64_ldp_w(e, 13, 14, 10, 8);
		a64ins* found[4];
		a64_cmp_w(e, 11, 1);
		found[0] = a64_bcond(e, A64_EQ);
		a64_cmp_w(e, 12, 1);
		found[1] = a64_bcond(e, A64_EQ);
		a64_cmp_w(e, 13, 1);
		found[2] = a64_bcond(e, A64_EQ);
		a64_cmp_w(e, 14, 1);
		found[3] = a64_bcond(e, A64_EQ);
		a64_mov_w_imm(e, 0, 1);
		a64_ret(e);
		a64ins* common[4];
		for (unsigned k = 0; k < 4; k++) {
			a64_patch(found[k], e->p);
			a64_mov_w_imm(e, 15, k);
			a64_mov_w_imm(e, 16, sh2LruUpdate(k) & 0xFF);
			a64_mov_w_imm(e, 17, sh2LruUpdate(k) >> 8);
			common[k] = a64_b(e);
		}
		for (unsigned k = 0; k < 4; k++) {
			a64_patch(common[k], e->p);
		}
		// The LRU bits.
		a64_add_x(e, 10, RC, 9);
		a64_mov_x_imm(e, 11, OFF(Cache_LRU));
		a64_add_x(e, 10, 10, 11);
		a64_ldrb_w(e, 12, 10, 0);
		a64_and_w(e, 12, 12, 16);
		a64_orr_w(e, 12, 12, 17);
		a64_strb_w(e, 12, 10, 0);
		// ic_ok[s] = the line; ic_ptr[s] = &Cache[s].Data[way]
		a64_add_x_lsl(e, 10, RC, 9, 2);
		a64_mov_x_imm(e, 11, OFF(ic_ok));
		a64_add_x(e, 10, 10, 11);
		a64_str_w(e, 1, 10, 0);
		// ic_k[s] = ic_area[A >> 19] | (A >> 10 & 0x3FF)
		a64_ubfm_w(e, 10, 1, 19, 28);
		a64_ldr_x(e, 11, RC, OFF(ic_area));
		a64_add_x_lsl(e, 11, 11, 10, 1);
		a64_ldrh_w(e, 10, 11, 0);
		a64_ubfm_w(e, 12, 1, 10, 19);
		a64_orr_w(e, 10, 10, 12);
		a64_add_x_lsl(e, 11, RC, 9, 1);
		a64_strh_w(e, 10, 11, OFF(ic_k));
		a64_add_x_lsl(e, 10, RC, 9, 6);
		a64_add_x_lsl(e, 10, 10, 9, 4);
		a64_add_x_lsl(e, 10, 10, 15, 4);
		a64_mov_x_imm(e, 11, OFF(Cache) + offsetof(struct Sh2CacheEntry, Data));
		a64_add_x(e, 10, 10, 11);
		a64_add_x_lsl(e, 12, RC, 9, 3);
		a64_mov_x_imm(e, 11, OFF(ic_ptr));
		a64_add_x(e, 12, 12, 11);
		a64_str_x(e, 10, 12, 0);
		a64_mov_w_imm(e, 0, 0);
		a64_ret(e);
		StubIcWay = entry;
	}

	// Resume: a CPU's registers again after the other's turn, then on where it left (jit_back).
	for (unsigned w = 0; w < 2; w++) {
		StubResume[w] = e->p;
		if (Turn && w == 0) {
			a64_ldr_w(e, 10, RMEMP, 0);
			a64_ldr_w(e, 11, RC, OFF(jit_bus));
			a64_cmp_w(e, 11, 10);
			a64_csel_w(e, 10, 11, 10, A64_GT);
			a64_str_w(e, 10, RMEMP, 0);
			a64_str_w(e, WZR, RC, OFF(jit_held));
		}
		// (From C: the bus time is as it left it.)
		ResumeStub[w] = e->p;
		if (STEADY) {
			a64_ldr_w(e, 10, RC, OFF(jit_drop));
			a64ins* const none = a64_cbz_w(e, 10);
			a64_mov_x(e, 0, RC);
			a64_ldr_x(e, 1, RC, OFF(jit_back));
			a64_mov_x_imm(e, 16, (uintptr_t) dropStands);
			a64_call_c(e, 16);
			a64_patch(none, e->p);
		}
		emitReload(e, w);
		a64_ldr_w(e, RSNAP, RC, OFF(jit_snap));
		a64_ldr_x(e, RPAGE, RC, OFF(jit_page));
		a64_ldr_x(e, 30, RC, OFF(jit_back));
		a64_br(e, 30);
	}

	for (unsigned w = 0; FAST && w < 2; w++) {
		// Go: on into the block for x19's state (written in memory), from a boundary; Dispatch when there's none.
		StubGo[w] = e->p;
		a64_ldr_w(e, 10, RC, OFF(PC));
		a64_lsr_w_imm(e, 11, 10, 1);
		a64_eor_w_lsr(e, 11, 11, 10, 17);
		a64_eor_w_lsr(e, 11, 11, 10, 25);
		a64_ubfm_w(e, 11, 11, 0, TABLE_BITS - 1);
		a64_mov_x_imm(e, 12, (uintptr_t) Table[w]);
		a64_add_x_lsl(e, 12, 12, 11, 5);
		a64_ldr_w(e, 9, 12, offsetof(struct Entry, pc));
		a64_ldr_w(e, 11, 12, offsetof(struct Entry, pipe_id));
		a64_ldr_w(e, 15, 12, offsetof(struct Entry, pipe_if));
		a64_ldr_x(e, 17, 12, offsetof(struct Entry, fast));
		a64_ldr_w(e, 12, RC, OFF(Pipe_ID));
		a64_cmp_w(e, 9, 10);
		a64_ccmp_w(e, 11, 12, 0, A64_EQ);
		a64_ldr_w(e, 12, RC, OFF(Pipe_IF));
		a64_ccmp_w(e, 15, 12, 0, A64_EQ);
		a64ins* const other = a64_bcond(e, A64_NE);
		a64ins* const none = a64_cbz_x(e, 17);
		a64_br(e, 17);
		a64_patch(other, e->p);
		a64_patch(none, e->p);
		stubWriteBack(e, w);
		a64_patch(a64_b(e), StubDispatch);
	}

	for (unsigned w = 0; w < 2; w++) {
		// ExitLazy: the registers written back, the pipeline state by x9(x0 = CPU, w1 = snapshot).
		StubExitLazy[w] = e->p;
		stubWriteBack(e, w);
		a64_mov_x(e, 0, RC);
		a64_mov_w(e, 1, RSNAP);
		a64_blr(e, 9);
		toExit[nExit++] = a64_b(e);
		// ExitMem: the registers written back (the state is in memory).
		StubExitMem[w] = e->p;
		stubWriteBack(e, w);
		toExit[nExit++] = a64_b(e);
		// LinkMiss: the same for a link whose block the table doesn't hold. (Fast and Turbo: the Dispatch stub finds or
		// compiles it.)
		StubLinkMiss[w] = StubExitMem[w];
		if (STEADY) {
			StubLinkMiss[w] = e->p;
			stubWriteBack(e, w);
			a64_patch(a64_b(e), StubDispatch);
		}
		// Switch: this CPU noted (registers written back, snapshot, page, state writer, where to go
		// on) and resumable through StubResume, then on where the other left off. The master's
		// other: or into its block (Dispatch); the slave's: or, the master not in native code, C.
		StubSwitch[w] = e->p;
		stubWriteBack(e, w);
		if (Turn && w == 0) {
			// Back from the catch-up through the turn's end again, as the run loop starts a turn.
			a64_str_w(e, RTS, RC, OFF(jit_turn_until));
			a64_ldr_w(e, 10, RMEMP, 0);
			a64_str_w(e, 10, RC, OFF(jit_bus));
			a64_ldr_w(e, 10, ROTHER, OFF(timestamp));
			a64_str_w(e, 10, RMEMP, 0);
			a64_movz_w(e, 10, 1, 0);
			a64_str_w(e, 10, RC, OFF(jit_held));
		}
		a64_str_w(e, RSNAP, RC, OFF(jit_snap));
		a64_str_x(e, RPAGE, RC, OFF(jit_page));
		a64_str_x(e, 9, RC, OFF(jit_mat));
		a64_str_x(e, 30, RC, OFF(jit_back));
		if (w == 1) {
			a64_ldr_x(e, 10, ROTHER, OFF(jit_resume));
			a64ins* masterThere = a64_cbnz_x(e, 10);
			// Back to C: this slave's pipeline state written (x9 if lazy), not resumable.
			a64ins* noMat = a64_cbz_x(e, 9);
			a64_mov_x(e, 0, RC);
			a64_mov_w(e, 1, RSNAP);
			a64_blr(e, 9);
			a64_patch(noMat, e->p);
			if (Lean || FAST) {
				emitPlaceKept(e, RC);
			}
			toExit[nExit++] = a64_b(e);
			a64_patch(masterThere, e->p);
		}
		a64_mov_x_imm(e, 10, (uintptr_t) StubResume[w]);
		a64_str_x(e, 10, RC, OFF(jit_resume));
		a64_mov_x(e, 10, RC);
		a64_mov_x(e, RC, ROTHER);
		a64_mov_x(e, ROTHER, 10);
		a64_ldr_x(e, 10, RC, OFF(jit_resume));
		a64ins* none = w == 0 ? a64_cbz_x(e, 10) : NULL;
		a64_str_x(e, XZR, RC, OFF(jit_resume));
		a64_br(e, 10);
		if (w == 0) {
			// The slave has nothing to go on with: its catch-up in C; then into its block, or back
			// to the master.
			a64_patch(none, e->p);
			a64_mov_x_imm(e, 16, (uintptr_t) SlaveCatchUp);
			a64_call_c(e, 16);
			if (Lean || FAST) {
				a64_cmp_w_imm(e, 0, 2);
				a64ins* const notKept = a64_bcond(e, A64_NE);
				a64_mov_x_imm(e, 10, (uintptr_t) StubResume[1]);
				a64_br(e, 10);
				a64_patch(notKept, e->p);
			}
			toDispatch[nDispatch++] = a64_cbnz_w(e, 0);
			a64_mov_x(e, 10, RC);
			a64_mov_x(e, RC, ROTHER);
			a64_mov_x(e, ROTHER, 10);
			a64_ldr_x(e, 10, RC, OFF(jit_resume));
			a64_str_x(e, XZR, RC, OFF(jit_resume));
			a64_br(e, 10);
		}
	}

	// Boundary: a boundary's timestamp reached its limit. The run loop's work in its order: the DMA
	// timing penalty, the other CPU's turn, the bus time, the next event and the timers; back to the
	// compare (x30) with the limit again, or out.
	for (unsigned w = 0; w < 2; w++) {
		StubBoundary[w] = e->p;
		a64ins* out[8];
		unsigned nout = 0;
		a64ins* dropped = NULL;
		if (Lean) {
			a64_ldr_w(e, 10, RC, OFF(EPending));
			out[nout++] = a64_cbnz_w(e, 10);
			if (w == 1) {
				// (Here only for code written over, not for its time: it stays its turn.)
				a64_ldr_w(e, 10, RC, OFF(jit_drop));
				a64ins* const none = a64_cbz_w(e, 10);
				a64_ldr_w(e, 10, ROTHER, OFF(timestamp));
				a64_cmp_w(e, RTS, 10);
				a64ins* const late = a64_bcond(e, A64_GE);
				a64_ldr_w(e, 10, RC, OFF(FRT_WDT_NextTS));
				a64_cmp_w(e, RTS, 10);
				dropped = a64_bcond(e, A64_LT);
				a64_patch(none, e->p);
				a64_patch(late, e->p);
			}
		} else {
			a64_ldr_w(e, 10, RC, OFF(jit_drop));
			dropped = a64_cbnz_w(e, 10);
		}
		if (w == 0 && Turn) {
			a64_ldr_w(e, 10, RC, OFF(DMA_PenaltyKludgeAccum));
			a64ins* none = a64_cbz_w(e, 10);
			a64_add_w(e, RTS, RTS, 10);
			a64_str_w(e, WZR, RC, OFF(DMA_PenaltyKludgeAccum));
			a64_patch(none, e->p);
			a64_ldr_x(e, 16, RC, OFF(jit_next_event));
			a64_ldr_w(e, 11, 16, 0);
			a64_ldr_w(e, 10, RC, OFF(jit_turn_until));
			a64_cmp_w(e, RTS, 10);
			a64ins* ended = a64_bcond(e, A64_GE);
			a64_cmp_w(e, RMEM, 11);
			a64ins* ended2 = a64_bcond(e, A64_GE);
			a64ins* timers = a64_b(e);
			a64_patch(ended, e->p);
			a64_patch(ended2, e->p);
			// The turn is over: the slave catches up (in C if it's in a wait loop), then the bus time
			// is the master's if behind
			a64_ldr_w(e, 10, RC, OFF(jit_solo));
			out[nout++] = a64_cbnz_w(e, 10);
			a64_ldr_w(e, 10, ROTHER, OFF(timestamp));
			a64_cmp_w(e, RTS, 10);
			a64_patch(a64_bcond(e, A64_GT), StubSwitch[0]);
			a64_cmp_w(e, RMEM, RTS);
			a64_csel_w(e, RMEM, RMEM, RTS, A64_GT);
			a64_cmp_w(e, RMEM, 11);
			out[nout++] = a64_bcond(e, A64_GE);
			a64_add_w_imm(e, 14, RTS, (uint32_t) Turn);
			a64_cmp_w(e, 14, 11);
			a64_csel_w(e, 14, 14, 11, A64_LT);
			a64_str_w(e, 14, RC, OFF(jit_turn_until));
			a64_patch(timers, e->p);
			a64_ldr_w(e, 12, RC, OFF(FRT_WDT_NextTS));
			a64_cmp_w(e, RTS, 12);
			out[nout++] = a64_bcond(e, A64_GE);
		} else if (w == 0) {
			a64_ldr_w(e, 10, RC, OFF(DMA_PenaltyKludgeAccum));
			a64ins* none = a64_cbz_w(e, 10);
			a64_add_w(e, RTS, RTS, 10);
			a64_str_w(e, WZR, RC, OFF(DMA_PenaltyKludgeAccum));
			a64_patch(none, e->p);
			a64_ldr_w(e, 10, ROTHER, OFF(timestamp));
			a64_cmp_w(e, RTS, 10);
			a64_patch(a64_bcond(e, A64_GT), StubSwitch[0]);
			a64_cmp_w(e, RMEM, RTS);
			a64_csel_w(e, RMEM, RMEM, RTS, A64_GT);
			a64_ldr_x(e, 16, RC, OFF(jit_next_event));
			a64_ldr_w(e, 11, 16, 0);
			a64_cmp_w(e, RMEM, 11);
			out[nout++] = a64_bcond(e, A64_GE);
			a64_ldr_w(e, 12, RC, OFF(FRT_WDT_NextTS));
			a64_cmp_w(e, RTS, 12);
			out[nout++] = a64_bcond(e, A64_GE);
		} else {
			a64_ldr_w(e, 12, RC, OFF(FRT_WDT_NextTS));
			a64_cmp_w(e, RTS, 12);
			out[nout++] = a64_bcond(e, A64_GE);
			a64_patch(a64_b(e), StubSwitch[1]);
		}
		if (w == 0) {
			if (Lean) {
				a64_ldr_w(e, 10, RC, OFF(jit_drop));
				dropped = a64_cbnz_w(e, 10);
			}
			emitLimit(e, 0);
			a64_br(e, 30);
		}
		if (Lean) {
			// Compiled code was written over. On in this block if it wasn't this one's, else into the block for
			// the state here: in both without leaving, so what else is compiled changes no timing.
			a64_patch(dropped, e->p);
			a64_stp_x_pre(e, 9, 30, SP, -16);
			a64_mov_x(e, 0, RC);
			a64_mov_x(e, 1, 30);
			a64_mov_x_imm(e, 16, (uintptr_t) dropStands);
			a64_call_c(e, 16);
			a64_ldp_x_post(e, 9, 30, SP, 16);
			a64ins* const gone = a64_cbz_w(e, 0);
			emitLimit(e, w);
			a64_br(e, 30);
			a64_patch(gone, e->p);
			a64_str_w(e, WZR, RC, OFF(jit_drop));
			stubWriteBack(e, w);
			a64ins* const written = a64_cbz_x(e, 9);
			a64_mov_x(e, 0, RC);
			a64_mov_w(e, 1, RSNAP);
			a64_blr(e, 9);
			a64_patch(written, e->p);
			emitLimit(e, w);
			a64_patch(a64_b(e), StubDispatch);
		}
		for (unsigned i = 0; i < nout; i++) {
			a64_patch(out[i], e->p);
		}
		if (FAST) {
			// Out for an event or a timer: its place kept, to go on there after.
			a64_str_w(e, RSNAP, RC, OFF(jit_snap));
			a64_str_x(e, RPAGE, RC, OFF(jit_page));
			a64_str_x(e, 30, RC, OFF(jit_back));
			stubWriteBack(e, w);
			a64ins* const written = a64_cbz_x(e, 9);
			a64_mov_x(e, 0, RC);
			a64_mov_w(e, 1, RSNAP);
			a64_blr(e, 9);
			a64_patch(written, e->p);
			emitPlaceKept(e, RC);
			toExit[nExit++] = a64_b(e);
		}
		if (!Lean) {
			a64_patch(dropped, e->p);
		}
		a64ins* lazy = a64_cbnz_x(e, 9);
		a64_patch(a64_b(e), StubExitMem[w]);
		a64_patch(lazy, e->p);
		a64_patch(a64_b(e), StubExitLazy[w]);
	}

	// Div: 32 bits of the division unit (3D code's divider, a dozen accesses for each point) as sh2.c
	// OnChipRegRead() and OnChipRegWrite() have them, the timestamp on to where the access ends. "Not
	// equal" when it's something else, or an overflow, and nothing has been done. (x9-x12 and x15-x17.)
	for (unsigned write = 0; Lean && write < 2; write++) {
		a64ins* fail[8];
		unsigned nfail = 0;
		StubDiv[write] = e->p;
		a64_mvn_w(e, 9, 1);
		a64_and_w_imm(e, 9, 9, ~0x1Cu);
		a64_cmp_w_imm(e, 9, 0xE3);  // (0xFFFFFF00 to 0xFFFFFF1C)
		fail[nfail++] = a64_bcond(e, A64_NE);
		a64_and_w_imm(e, 10, 1, 0x1C);
		// When the access can start: after the CPU's last, and a division in progress.
		a64_ldr_w(e, 11, RC, OFF(MA_until));
		a64_add_w_imm(e, 9, RTS, 1);
		a64_cmp_w(e, 11, 9);
		a64_csel_w(e, 11, 11, 9, A64_GT);
		if (!write) {
			a64_add_w_imm(e, 11, 11, 1);
		}
		a64_ldr_w(e, 12, RC, OFF(divide_finish_timestamp));
		a64_cmp_w(e, 11, 12);
		a64_csel_w(e, 11, 11, 12, A64_GT);
		if (!write) {
			// DVSR and DVDNT at 0 and 4, DVDNTH and the three after it from 0x10.
			a64_and_w_imm(e, 12, 10, 0x18);
			a64_cmp_w_imm(e, 12, 8);
			fail[nfail++] = a64_bcond(e, A64_EQ);
			a64_sub_w_imm(e, 12, 10, 8);
			a64_csel_w(e, 10, 10, 12, A64_LO);
			a64_mov_x_imm(e, 12, OFF(DVSR));
			a64_add_x(e, 12, RC, 12);
			a64_ldr_w_reg(e, 0, 12, 10);
		} else {
			a64_ldr_w(e, 15, RC, OFF(DVSR));
			a64_cmp_w_imm(e, 10, 4);
			a64ins* const low = a64_bcond(e, A64_LS);
			a64_cmp_w_imm(e, 10, 0x14);
			a64ins* const both = a64_bcond(e, A64_EQ);
			a64_cmp_w_imm(e, 10, 0x10);
			fail[nfail++] = a64_bcond(e, A64_NE);
			a64_str_w(e, 2, RC, OFF(DVDNTH));
			a64ins* const high = a64_b(e);
			a64_patch(low, e->p);
			a64ins* const dividend = a64_bcond(e, A64_EQ);
			a64_str_w(e, 2, RC, OFF(DVSR));
			a64ins* const divisor = a64_b(e);
			// DVDNT: 32 bits by 32.
			a64_patch(dividend, e->p);
			fail[nfail++] = a64_cbz_w(e, 15);
			a64_cmn_w_imm(e, 15, 1);
			a64ins* const plain = a64_bcond(e, A64_NE);
			a64_mov_w_imm(e, 9, 0x80000000);
			a64_cmp_w(e, 2, 9);
			fail[nfail++] = a64_bcond(e, A64_EQ);
			a64_patch(plain, e->p);
			a64_sdiv_w(e, 9, 2, 15);
			a64_msub_w(e, 12, 9, 15, 2);
			a64_add_w_imm(e, 16, 11, 40);
			a64ins* const divided = a64_b(e);
			// DVDNTL: DVDNTH and it by 32, the quotient within 31 bits and a sign.
			a64_patch(both, e->p);
			fail[nfail++] = a64_cbz_w(e, 15);
			a64_ldr_w(e, 9, RC, OFF(DVDNTH));
			a64_mov_w(e, 10, 2);
			a64_orr_x_lsl(e, 10, 10, 9, 32);
			a64_sxtw(e, 15, 15);
			a64_sdiv_x(e, 9, 10, 15);
			a64_sxtw(e, 16, 9);
			a64_cmp_x(e, 16, 9);
			fail[nfail++] = a64_bcond(e, A64_NE);
			a64_mov_w_imm(e, 16, 0x80000000);
			a64_cmp_w(e, 9, 16);
			fail[nfail++] = a64_bcond(e, A64_EQ);
			a64_msub_w(e, 12, 9, 15, 2);
			a64_add_w_imm(e, 16, RTS, 39);
			a64_patch(divided, e->p);
			a64_str_w(e, 16, RC, OFF(divide_finish_timestamp));
			a64_str_w(e, 9, RC, OFF(DVDNT));
			a64_str_w(e, 9, RC, OFF(DVDNTL));
			a64_str_w(e, 9, RC, OFF(DVDNTL_Shadow));
			a64_str_w(e, 12, RC, OFF(DVDNTH));
			a64_str_w(e, 12, RC, OFF(DVDNTH_Shadow));
			a64_patch(high, e->p);
			a64_patch(divisor, e->p);
			a64_ldr_w(e, 9, RC, OFF(park_ops));
			a64_add_w_imm(e, 9, 9, 1);
			a64_str_w(e, 9, RC, OFF(park_ops));
		}
		a64_str_w(e, 11, RC, OFF(MA_until));
		a64_mov_w(e, RTS, 11);
		a64_cmp_w(e, WZR, WZR);
		a64_ret(e);
		for (unsigned i = 0; i < nfail; i++) {
			a64_patch(fail[i], e->p);
		}
		a64_mov_w_imm(e, 9, 1);
		a64_cmp_w(e, 9, WZR);
		a64_ret(e);
	}

#ifdef SH2_JIT_RAM_STORES
	// Store: a write to the RAM as sh2.c MemWrite(), ExtBusWrite() and BSC_BusWrite() have it, the limit
	// brought in as the helper's way back would. "Not equal" when it's something else, over compiled code or
	// a cache's line of it, and nothing has been done. (x0, x9-x12 and x15-x17; x3-x8, x13 and x14 stay.)
	for (unsigned w = 0; FAST && w < 2; w++) {
		for (unsigned k = 0; k < 3; k++) {
			const unsigned size = 1u << k;
			a64ins* fail[8];
			unsigned nfail = 0;
			StubStore[w][k] = e->p;
			a64_and_w_imm(e, 9, 1, ~0x20000000u);
			a64_eor_w_imm(e, 9, 9, 0x06000000);
			a64_tst_w_imm(e, 9, 0xFE000000 | (size - 1));
			fail[nfail++] = a64_bcond(e, A64_NE);
			a64_ubfm_w(e, 9, 9, 0, SH2_JIT_RAM_BITS - 1);
#ifdef SH2_RAM_CACHED_PAGE
			a64_lsr_w_imm(e, 10, 9, 8);
			a64_cmp_w_imm(e, 10, SH2_RAM_CACHED_PAGE);
			fail[nfail++] = a64_bcond(e, A64_EQ);
#endif
			a64_mov_x_imm(e, 16, (uintptr_t) sh2CodeMap);
			a64_lsr_w_imm(e, 10, 9, 1);
			if (size == 4) {
				a64_ldrh_w_reg(e, 10, 16, 10);
			} else {
				a64_ldrb_w_reg(e, 10, 16, 10);
			}
			a64_mov_x_imm(e, 16, (uintptr_t) sh2IcLines);
			a64_lsr_w_imm(e, 11, 9, 4);
			a64_ldrb_w_reg(e, 11, 16, 11);
			a64_ldr_w(e, 12, RC, OFF(DMA_PenaltyKludgeAmount));
			a64_orr_w(e, 10, 10, 11);
			a64_orr_w(e, 10, 10, 12);
			fail[nfail++] = a64_cbnz_w(e, 10);
			fail[nfail++] = a64_cbz_x(e, RRAM);
			// (Through the cache: not if one of its lines holds it, which the write brings up to date.)
			a64ins* const past = a64_tbnz(e, 1, 29);
			a64_ubfm_w(e, 17, 1, 4, 9);
			a64_add_x_lsl(e, 16, RC, 17, 6);
			a64_add_x_lsl(e, 16, 16, 17, 4);
			a64_mov_x_imm(e, 10, OFF(Cache) + offsetof(struct Sh2CacheEntry, Tag));
			a64_add_x(e, 16, 16, 10);
			a64_and_w_imm(e, 17, 1, 0x1FFFFC00);
			a64_ldp_w(e, 10, 11, 16, 0);
			a64_ldp_w(e, 12, 15, 16, 8);
			a64_cmp_w(e, 17, 10);
			a64_ccmp_w(e, 17, 11, 4, A64_NE);
			a64_ccmp_w(e, 17, 12, 4, A64_NE);
			a64_ccmp_w(e, 17, 15, 4, A64_NE);
			fail[nfail++] = a64_bcond(e, A64_EQ);
			a64_patch(past, e->p);

			// The write, and what the data lines hold after it.
			a64_mov_x_imm(e, 16, (uintptr_t) &SH7095_DB);
			if (size == 4) {
				a64_str_w(e, 2, 16, 0);
				a64_ror_w_imm(e, 10, 2, 16);
				a64_str_w_reg(e, 10, RRAM, 9);
			} else if (size == 2) {
				a64_strh_w_reg(e, 2, RRAM, 9);
				a64_and_w_imm(e, 9, 1, 2);
				a64_eor_w_imm(e, 9, 9, 2);
				a64_strh_w_reg(e, 2, 16, 9);
			} else {
				a64_eor_w_imm(e, 9, 9, 1);
				a64_strb_w_reg(e, 2, RRAM, 9);
				a64_and_w_imm(e, 9, 1, 3);
				a64_eor_w_imm(e, 9, 9, 3);
				a64_strb_w_reg(e, 2, 16, 9);
			}
			a64_ldr_w(e, 9, RC, OFF(park_ops));
			a64_add_w_imm(e, 9, 9, 1);
			a64_str_w(e, 9, RC, OFF(park_ops));
			a64_mov_x_imm(e, 16, (uintptr_t) sh2IdleDirtyAt());
			a64_mov_w_imm(e, 9, 3);
			a64_strb_w(e, 9, 16, 0);

			// The bus's time: after a turn round from a read, and the SDRAM's last write.
			a64_cmp_w(e, RMEM, RTS);
			a64_csel_w(e, 15, RMEM, RTS, A64_GT);
			a64_ldr_w(e, 12, RC, OFF(BSC.last_mem_time));
			a64_ldr_w(e, 10, RC, OFF(BSC.last_mem_type));
			a64_cmp_w(e, 15, 12);
			a64_csel_w(e, 10, 10, WZR, A64_EQ);
			a64_and_w_imm(e, 10, 10, 1);
			a64_add_w(e, 15, 15, 10);
			a64_ldr_w(e, 11, RC, OFF(BSC.sdram_finish_time));
			a64_cmp_w(e, 15, 11);
			a64_csel_w(e, 15, 15, 11, A64_GT);
			a64_add_w_imm(e, RMEM, 15, SH2_SDRAM_WRITE);
			a64_add_w_imm(e, 10, RMEM, SH2_SDRAM_RECOVERY);
			a64_str_w(e, 10, RC, OFF(BSC.sdram_finish_time));
			a64_str_w(e, RMEM, RMEMP, 0);
			a64_str_w(e, RMEM, RC, OFF(BSC.last_mem_time));
			a64_and_w_imm(e, 9, 1, 0x07FFFFFF);
			a64_str_w(e, 9, RC, OFF(BSC.last_mem_addr));
			a64_str_w(e, WZR, RC, OFF(BSC.last_mem_type));
			// The CPU's: MA_until = max(MA_until, timestamp + 1, the last write's end + 1).
			a64_ldr_w(e, 10, RC, OFF(write_finish_timestamp));
			a64_str_w(e, RMEM, RC, OFF(write_finish_timestamp));
			a64_cmp_w(e, 10, RTS);
			a64_csel_w(e, 10, 10, RTS, A64_GT);
			a64_add_w_imm(e, 10, 10, 1);
			a64_cmp_w(e, RMA, 10);
			a64_csel_w(e, RMA, RMA, 10, A64_GT);
			if (w == 0) {
				a64_ldr_x(e, 16, RC, OFF(jit_next_event));
				a64_ldr_w(e, 12, 16, 0);
				a64_movz_w(e, 9, 0x8000, 1);
				a64_cmp_w(e, RMEM, 12);
				a64_csel_w(e, RLIM, 9, RLIM, A64_GE);
			}
			a64_cmp_w(e, WZR, WZR);
			a64_ret(e);
			for (unsigned i = 0; i < nfail; i++) {
				a64_patch(fail[i], e->p);
			}
			a64_mov_w_imm(e, 9, 1);
			a64_cmp_w(e, 9, WZR);
			a64_ret(e);
		}
	}
#endif

#ifdef SH2_WINDOW
	// Window: a write to where the machine takes them as plain memory (sh2config.h SH2_WINDOW), as sh2.c
	// MemWrite() and directBusWrite() have it, the limit brought in as the helper's way back would. "Not
	// equal" when it's something else, and nothing has been done. (x0, x9-x12 and x15-x17.)
	for (unsigned w = 0; Lean && w < 2; w++) {
		for (unsigned k = 0; k < 3; k++) {
			const unsigned size = 1u << k;
			a64ins* fail[8];
			unsigned nfail = 0;
			StubWindow[w][k] = e->p;
			a64_and_w_imm(e, 9, 1, ~0x20000000u);
			a64_lsr_w_imm(e, 9, 9, 25);
			a64_cmp_w_imm(e, 9, 0x04000000 >> 25);
			fail[nfail++] = a64_bcond(e, A64_NE);
			// (Through the cache: not if one of its lines may hold it, which the write brings up to date.)
			a64ins* const past = a64_tbnz(e, 1, 29);
			a64_ubfm_w(e, 9, 1, 4, 9);
			a64_add_x_lsl(e, 16, RC, 9, 6);
			a64_add_x_lsl(e, 16, 16, 9, 4);
			a64_mov_x_imm(e, 10, OFF(Cache) + offsetof(struct Sh2CacheEntry, Tag));
			a64_add_x(e, 16, 16, 10);
			a64_and_w_imm(e, 9, 1, 0x1FFFFC00);
			a64_ldp_w(e, 10, 11, 16, 0);
			a64_ldp_w(e, 12, 15, 16, 8);
			a64_cmp_w(e, 9, 10);
			a64_ccmp_w(e, 9, 11, 4, A64_NE);
			a64_ccmp_w(e, 9, 12, 4, A64_NE);
			a64_ccmp_w(e, 9, 15, 4, A64_NE);
			fail[nfail++] = a64_bcond(e, A64_EQ);
			a64_patch(past, e->p);
			if (size > 1) {
				a64_tst_w_imm(e, 1, size - 1);
				fail[nfail++] = a64_bcond(e, A64_NE);
			}
			a64_mov_x_imm(e, 16, (uintptr_t) &SH2_WINDOW);
			a64_ldr_x(e, 17, 16, 0);
			fail[nfail++] = a64_cbz_x(e, 17);
			// (Zero bytes don't always go through.)
			if (size == 1) {
				a64_tst_w_imm(e, 2, 0xFF);
				fail[nfail++] = a64_bcond(e, A64_EQ);
			} else {
				a64ins* const plain = a64_tbz(e, 1, 17);
				a64_mov_w_imm(e, 9, size == 2 ? 0x0101 : 0x01010101);
				a64_mov_w(e, 10, 2);
				if (size == 2) {
					a64_uxth_w(e, 10, 2);
				}
				a64_sub_w(e, 9, 10, 9);
				a64_mvn_w(e, 10, 10);
				a64_and_w(e, 9, 9, 10);
				a64_tst_w_imm(e, 9, 0x80808080);
				fail[nfail++] = a64_bcond(e, A64_NE);
				a64_patch(plain, e->p);
			}
			// w15: when the bus takes it.
			a64_ldr_w(e, 11, 16, 8);
			a64_cmp_w(e, RMEM, RTS);
			a64_csel_w(e, 15, RMEM, RTS, A64_GT);
			a64_ldr_w(e, 12, RC, OFF(BSC.last_mem_time));
			a64_ldr_w(e, 10, RC, OFF(BSC.last_mem_type));
			a64_cmp_w(e, 15, 12);
			a64_csel_w(e, 10, 10, WZR, A64_EQ);
			a64_and_w_imm(e, 10, 10, 1);
			a64_add_w(e, 15, 15, 10);
			a64_cmp_w(e, 15, 11);
			fail[nfail++] = a64_bcond(e, A64_LT);
			a64_ldr_w(e, 9, RC, OFF(DMA_PenaltyKludgeAmount));
			fail[nfail++] = a64_cbnz_w(e, 9);

			// The write, and what the data lines hold after it.
			a64_mov_x_imm(e, 16, (uintptr_t) &SH7095_DB);
			a64_ubfm_w(e, 9, 1, 0, 16);
			if (size == 4) {
				a64_str_w(e, 2, 16, 0);
				a64_ror_w_imm(e, 10, 2, 16);
				a64_str_w_reg(e, 10, 17, 9);
			} else if (size == 2) {
				a64_strh_w_reg(e, 2, 17, 9);
				a64_and_w_imm(e, 9, 1, 2);
				a64_eor_w_imm(e, 9, 9, 2);
				a64_strh_w_reg(e, 2, 16, 9);
			} else {
				a64_eor_w_imm(e, 9, 9, 1);
				a64_strb_w_reg(e, 2, 17, 9);
				a64_and_w_imm(e, 9, 1, 3);
				a64_eor_w_imm(e, 9, 9, 3);
				a64_strb_w_reg(e, 2, 16, 9);
			}
			a64_ldr_w(e, 9, RC, OFF(park_ops));
			a64_add_w_imm(e, 9, 9, 1);
			a64_str_w(e, 9, RC, OFF(park_ops));
			a64_mov_x_imm(e, 16, (uintptr_t) sh2IdleDirtyAt());
			a64_mov_w_imm(e, 9, 3);
			a64_strb_w(e, 9, 16, 0);

			// The CPU goes on once its last access and the write before this one are over.
			a64_ldr_w(e, 10, RC, OFF(MA_until));
			a64_add_w_imm(e, RTS, RTS, 1);
			a64_cmp_w(e, RTS, 10);
			a64_csel_w(e, RTS, 10, RTS, A64_LT);
			a64_ldr_w(e, 10, RC, OFF(write_finish_timestamp));
			a64_add_w_imm(e, 10, 10, 1);
			a64_cmp_w(e, RTS, 10);
			a64_csel_w(e, RTS, 10, RTS, A64_LT);
			a64_str_w(e, RTS, RC, OFF(MA_until));
			a64_add_w_imm(e, RMEM, 15, size == 4 ? 2 * SH2_WINDOW_TIME : SH2_WINDOW_TIME);
			a64_str_w(e, RMEM, RMEMP, 0);
			a64_str_w(e, RMEM, RC, OFF(write_finish_timestamp));
			a64_str_w(e, RMEM, RC, OFF(BSC.last_mem_time));
			a64_and_w_imm(e, 9, 1, 0x07FFFFFF);
			a64_str_w(e, 9, RC, OFF(BSC.last_mem_addr));
			a64_str_w(e, WZR, RC, OFF(BSC.last_mem_type));
			a64_str_w(e, RLIM, RC, OFF(jit_lim));
			if (w == 0) {
				a64_ldr_x(e, 16, RC, OFF(jit_next_event));
				a64_ldr_w(e, 12, 16, 0);
				a64_movz_w(e, 9, 0x8000, 1);
				a64_cmp_w(e, RMEM, 12);
				a64_csel_w(e, RLIM, 9, RLIM, A64_GE);
			}
			a64_cmp_w(e, WZR, WZR);
			a64_ret(e);
			for (unsigned i = 0; i < nfail; i++) {
				a64_patch(fail[i], e->p);
			}
			a64_mov_w_imm(e, 9, 1);
			a64_cmp_w(e, 9, WZR);
			a64_ret(e);
		}
	}
#endif

	for (unsigned w = 0; Lean && w < 2; w++) {
		StubJump[w] = e->p;
		stubWriteBack(e, w);
		a64_mov_x(e, 0, RC);
		a64_mov_w(e, 1, 2);
		a64_mov_x_imm(e, 16, (uintptr_t) jumpSeen);
		a64_call_c(e, 16);
		a64ins* const limit = e->p;
		a64_cmp_w(e, RTS, RLIM);
		a64ins* const reached = a64_bcond(e, A64_GE);
		stubWriteBack(e, w);
		a64_patch(a64_b(e), StubDispatch);
		a64_patch(reached, e->p);
		a64_mov_x(e, 9, XZR);
		a64_patch(a64_adr(e, 30), limit);
		a64_patch(a64_b(e), StubBoundary[w]);
	}

	for (unsigned w = 0; w < 2; w++) {
		for (unsigned h = 0; h < 3; h++) {
			StubRound[w][h] = e->p;
			stubWriteBack(e, w);
			a64_stp_x_pre(e, 29, 30, SP, -16);
			a64_mov_x(e, 0, RC);
			a64_mov_x_imm(e, 16, h == 2 ? (uintptr_t) RoundSpin : h ? (uintptr_t) RoundPoll : (uintptr_t) sh2JitCount);
			a64_call_c(e, 16);
			a64_ldr_w(e, RTS, RC, OFF(timestamp));
			a64_ldr_w(e, RMEM, RMEMP, 0);
			a64_ldp_x_post(e, 29, 30, SP, 16);
			a64_ret(e);
		}
		for (unsigned h = 0; h < NHELPERS; h++) {
			StubHelper[w][h] = e->p;
			if (Lean) {
				const void* const fn = Helpers[h];
				const unsigned size = fn == (const void*) sh2JitRead8 ? 1 : fn == (const void*) sh2JitRead16 || fn == (const void*) sh2JitRead16I ? 2 : fn == (const void*) sh2JitRead32 || fn == (const void*) sh2JitRead32I ? 4 : 0;
				if (size) {
					emitPlainReads(e, size);
				}
			}
			stubWriteBack(e, w);
			if (Lean && isWriteHelper(Helpers[h])) {
				a64_str_w(e, RLIM, RC, OFF(jit_lim));  // (as it was before the write: turboWritten)
			}
			a64_stp_x_pre(e, 29, 30, SP, -16);
			a64_mov_x(e, 0, RC);
			a64_mov_x_imm(e, 16, (uintptr_t) Helpers[h]);
			a64_call_c(e, 16);
			if (STEADY) {
				a64_ldr_w(e, 10, RC, OFF(jit_drop));
				a64ins* const none = a64_cbz_w(e, 10);
				a64_ldr_x(e, 1, SP, 8);
				a64_stp_x_pre(e, 0, 30, SP, -16);
				a64_mov_x(e, 0, RC);
				a64_mov_x_imm(e, 16, (uintptr_t) dropStands);
				a64_call_c(e, 16);
				a64_ldp_x_post(e, 0, 30, SP, 16);
				a64_patch(none, e->p);
			}
			a64_mov_w(e, 17, 0);
			emitReload(e, w);
			if (Lean) {
				// (Turbo's code doesn't wait for a register's load or the pipeline, but what went
				// through the bus or a chip takes its time: the timestamp on to where the access ends.)
				// (Not a write of the RAM's over compiled code: it takes what one in line does.)
				a64ins* const plain = isTurboWrite(Helpers[h]) ? a64_cbnz_w(e, 17) : NULL;
				a64_ldr_w(e, 9, RC, OFF(MA_until));
				a64_cmp_w(e, RTS, 9);
				a64_csel_w(e, RTS, 9, RTS, A64_LT);
				if (plain) {
					a64_patch(plain, e->p);
				}
			}
			a64_mov_w(e, 0, 17);
			a64_ldp_x_post(e, 29, 30, SP, 16);
			a64_ret(e);
		}
	}

	for (unsigned w = 0; w < 2; w++) {
		unsigned hFetch = 0, hFetchIf = 0;
		for (unsigned h = 0; h < NHELPERS; h++) {
			hFetch = Helpers[h] == (const void*) sh2JitFetch ? h : hFetch;
			hFetchIf = Helpers[h] == (const void*) sh2JitFetchIf ? h : hFetchIf;
		}
		for (unsigned kind = 0; kind < 3; kind++) {
			a64ins* const entry = e->p;
			a64_stp_x_pre(e, 1, 2, SP, -32);
			a64_str_x(e, 30, SP, 16);
			a64_movn_w(e, 9, 0xF, 0);
			a64_and_w(e, 1, 1, 9);
			a64_patch(a64_bl(e), StubIcWay);
			a64ins* found = a64_cbz_w(e, 0);
			a64_ldp_x(e, 1, 2, SP, 0);
			a64_patch(a64_bl(e), StubHelper[w][kind == 2 ? hFetchIf : hFetch]);
			a64ins* same = NULL;
			if (kind == 1) {
				a64_ldr_x(e, 2, SP, 8);
				a64_cmp_w(e, 0, 2);
				same = a64_bcond(e, A64_EQ);
				a64_lsr_w_imm(e, 15, 0, 16);
				a64_str_w(e, 15, RC, OFF(Pipe_IF));
				a64_mov_w_imm(e, 9, 1);
				a64_orr_w(e, RSNAP, RSNAP, 9);
			}
			a64_patch(found, e->p);
			if (same) {
				a64_patch(same, e->p);
			}
			a64_ldr_x(e, 30, SP, 16);
			a64_ldp_x_post(e, 1, 2, SP, 32);
			a64_ret(e);
			(kind == 0 ? StubIcMiss : kind == 1 ? StubIcMissCmp : StubIcTry)[w] = entry;
		}
	}

	for (unsigned i = 0; i < nExit; i++) {
		a64_patch(toExit[i], StubExit);
	}
	a64ins* const slaveDispatch = e->p;
	if (Lean && !Ic) {
		emitReload(e, 1);
	}
	a64_patch(a64_b(e), StubDispatch);
	for (unsigned i = 0; i < nDispatch; i++) {
		a64_patch(toDispatch[i], slaveDispatch);
	}
	CodeBlocks = e->p;
	codeMemFlush((char*) Code, (char*) e->p);
	codeMemRun();
	if (getenv("ARQ_SAT_JITSTATS")) {
		fprintf(stderr, "stubs: exit +%lx dispatch +%lx resume +%lx +%lx exitlazy +%lx +%lx exitmem +%lx +%lx switch +%lx +%lx end +%lx\n",
			(long) ((char*) StubExit - (char*) Code), (long) ((char*) StubDispatch - (char*) Code), (long) ((char*) StubResume[0] - (char*) Code), (long) ((char*) StubResume[1] - (char*) Code),
			(long) ((char*) StubExitLazy[0] - (char*) Code), (long) ((char*) StubExitLazy[1] - (char*) Code), (long) ((char*) StubExitMem[0] - (char*) Code), (long) ((char*) StubExitMem[1] - (char*) Code),
			(long) ((char*) StubSwitch[0] - (char*) Code), (long) ((char*) StubSwitch[1] - (char*) Code), (long) ((char*) CodeBlocks - (char*) Code));
	}
}

// ---- Emission

// Where the state is at a step boundary: lazy (PC and the pipeline known at compile time, the
// EPending snapshot in x29), or written in memory.
struct State {
	bool lazy;
	uint32_t pc, pid, pif;
	// A delay slot's: written as it is, whatever is pending (which waits for the slot).
	bool inSlot;
};

// Out-of-line pieces emitted after the block's main path.
enum { TH_FMISS, TH_MAT, TH_EXITLAZY, TH_SLOW, TH_ICMISS, TH_ICABORT, TH_ICENTRY, TH_CHECK };

// Turbo: which of the SH-2's registers are where (turbo.inc).
enum { GUESTS = 22 };
struct Regs {
	int8_t host[GUESTS];   // the AArch64 register it's in (-1: none, in memory or known)
	uint32_t dirty;        // ahead of memory
	uint32_t known;        // a constant, val
	uint32_t val[GUESTS];  // (0 unless known)
};
// As they were where code out of line leaves the main path.
static struct Regs RegSnaps[BLOCK_MAX * 5 + 16];

struct Thunk {
	unsigned kind;
	a64ins* site;    // FMISS: the branch to it; MAT: the ADR of it; EXITLAZY: the first branch
	a64ins* back;    // FMISS: where it goes on
	struct State st;
	unsigned mat;      // EXITLAZY, SWITCH: its state writer's thunk (~0: none)
	unsigned exitThunk;  // SWITCH: the lazy exit (~0: a memory-state exit)
	a64ins* sites[6];
	unsigned nsites;
	a64ins* adrs[4];
	unsigned nadrs;
	// ICMISS: the fetch's address, and (cmp) the 32 bits compiled for it. ICABORT: cmp, the step's
	// timestamp and snapshot put back.
	uint32_t addr;
	uint32_t expect;
	bool cmp;
	// EXITLAZY: the timestamp's steps its branches leave with, still to be added.
	uint16_t tsPend;
	// Turbo's EXITLAZY, SLOW and CHECK: the registers where they leave (RegSnaps).
	uint16_t regs;
	bool pending;  // Turbo's EXITLAZY: for an exception pending, taken at the boundary it leaves from
};

struct Ctx {
	struct A64 e;
	// Turbo: the timestamp's steps not added yet (tsFlush), added where it's looked at, where code
	// branches or is branched to.
	uint16_t tsPend;
	struct A64 cold;  // where emitThunks() puts the out-of-line pieces
	uint64_t* stats;
	unsigned which;
	uint32_t pageAddr;  // the SH-2 address x21 points at
	a64ins* fastEntry;
	a64ins* thunkStart;
	struct Thunk thunks[BLOCK_MAX * 5 + 16];
	unsigned nthunks;
	a64ins* memExits[BLOCK_MAX * 8 + 16];  // to the block's one ExitMem trampoline
	a64ins* memTramp;
	unsigned nmemExits;
	// Registers whose WB_until the timestamp is known to have reached on this path through the block
	// (the timestamp never goes back; only a load into the register moves its WB_until on).
	uint16_t wbDone;
	// A block from the RAM: its instructions aren't compared with memory as it runs (the
	// code map drops it when they're written, and running code leaves at its next boundary, where
	// its pipeline holds what was fetched before the write).
	bool noFetch;
	// Turbo: a helper has been called since the limit was last looked at (what it did may have
	// moved the limit, or need the run loop at once), so the next instruction's boundary looks.
	bool helped;
	// Turbo: EPending (x28) is known to be 0 here, and with it the snapshot (x29): no helper since a
	// snapshot taken whole was looked at.
	bool repZero;
	// Fast: EPending (x28) is known to be 0 (repZero), the snapshot (x29) is, and the snapshot is what
	// EPending is now: what the checks at the boundaries leave known, so most needn't be made again.
	bool snapZero;
	bool snapIsRep;
	// More of the work RAM's words its code depends on (the places it goes on to without fetching).
	uint32_t marks[2 * BLOCK_MAX + 8];
	unsigned nmarks;
	// Ic: the cache lines this path through the block has looked up since a helper, each still the one
	// its set last looked up (a lookup of it again changes nothing).
	struct IcSeen {
		uint32_t line[8];
		unsigned n;
	} icSeen;
	// The timestamp is known to be at or past MA_until (a fetch waited for it, and nothing has moved
	// MA_until since): a fetch's wait would change nothing.
	bool maBehind;
	// Turbo: the SH-2's registers in AArch64 registers, those the instruction being compiled uses, and
	// when each was last used; and whether this path through the block has written to the RAM.
	struct Regs regs;
	unsigned nsnaps;
	uint32_t regPinned, regClock, regUsed[GUESTS];
	bool wrote;
	// Turbo: a write's way back from its helper (and where to), which looks at the limit itself if the
	// next boundary comes right there; otherwise, or with checkNext, the boundary does.
	a64ins* coldBack;
	a64ins* coldAt;
	bool checkNext;
	bool missed;        // a fetch since the last boundary may have found a changed word (x29 bit 0)
	unsigned srChecks;  // boundaries until exceptions pending are looked for after an LDC to SR
	// A branch back to the block's start stays in the block, its registers kept (loop: as they
	// are at the head; not known until the block has been compiled once, which ends at `again`).
	const struct Regs* loop;
	a64ins* head;
	bool again;
	struct Regs end;
	// Branches to places further on in the block, by the registers and timestamp they leave with, and what
	// Fast knows there of the waits and the exceptions pending.
	struct Join {
		uint32_t at;
		a64ins* site;
		struct Regs regs;
		uint16_t tsPend;
		bool wrote;
		uint16_t wbDone;
		bool repZero, snapZero, snapIsRep, maBehind;
	} joins[8];
	unsigned njoins;
	uint32_t at;  // the instruction being compiled
	bool joined;  // past the block's end: what's left of the joins goes on elsewhere
};

static struct Ctx* TsCtx;

static void tsFlush(struct Ctx* x)
{
	if (x->tsPend) {
		a64_add_w_imm(&x->e, RTS, RTS, x->tsPend);
		x->tsPend = 0;
	}
}

// Whether the work RAM's code from A to A + n changes itself (sh2.h sh2CodeSmc).
static void tsStep(struct Ctx* x)
{
	if (TsCtx == x && x->tsPend < 4095) {
		x->tsPend++;
	} else {
		a64_add_w_imm(&x->e, RTS, RTS, 1);
	}
}

static inline void tsBranch(const struct A64* e)
{
	if (TsCtx && e == &TsCtx->e) {
		tsFlush(TsCtx);
	}
}

static inline void tsPatch(a64ins* at, const a64ins* target)
{
	if (TsCtx && target == TsCtx->e.p && TsCtx->tsPend) {
		tsFlush(TsCtx);
		target = TsCtx->e.p;
	}
	(a64_patch)(at, target);
}

// (Branches that leave the pending steps as they are.)
static a64ins* a64_cbz_w_far(struct A64* e, int rt)
{
	return a64_cbz_w(e, rt);
}

static a64ins* a64_cbnz_w_far(struct A64* e, int rt)
{
	return a64_cbnz_w(e, rt);
}

// (A branch, and a place branched to, has the pending steps added first.)
#define a64_bcond(e, c) (tsBranch(e), (a64_bcond)((e), (c)))
#define a64_b(e) (tsBranch(e), (a64_b)(e))
#define a64_bl(e) (tsBranch(e), (a64_bl)(e))
#define a64_br(e, r) (tsBranch(e), (a64_br)((e), (r)))
#define a64_ret(e) (tsBranch(e), (a64_ret)(e))
#define a64_cbz_w(e, r) (tsBranch(e), (a64_cbz_w)((e), (r)))
#define a64_cbz_x(e, r) (tsBranch(e), (a64_cbz_x)((e), (r)))
#define a64_cbnz_w(e, r) (tsBranch(e), (a64_cbnz_w)((e), (r)))
#define a64_cbnz_x(e, r) (tsBranch(e), (a64_cbnz_x)((e), (r)))
#define a64_tbz(e, r, b) (tsBranch(e), (a64_tbz)((e), (r), (b)))
#define a64_tbnz(e, r, b) (tsBranch(e), (a64_tbnz)((e), (r), (b)))
#define a64_link_site(e) (tsBranch(e), (a64_link_site)(e))
#define a64_patch(at, target) tsPatch((at), (target))

static void stat(struct Ctx* x, unsigned what)
{
	if (!WantStats || what >= ST__COUNT) {
		return;
	}
	a64_mov_x_imm(&x->e, 16, (uintptr_t) &x->stats[what]);
	a64_ldr_x(&x->e, 17, 16, 0);
	a64_add_x_imm(&x->e, 17, 17, 1);
	a64_str_x(&x->e, 17, 16, 0);
}

static void helperCall(struct Ctx* x, const void* fn);
static void callHelper(struct Ctx* x, const void* fn);
// Turbo's code and Fast's have the SH-2's registers in AArch64 registers (turbo.inc).
#define KEEPS (Lean || SH2_MODE == SH2_MODE_FAST)
#include "turbo.inc"

// A field of the CPU's into rt, and back. (Turbo: an SH-2 register is where the block has it.)
static void ld(struct Ctx* x, int rt, uint32_t off)
{
	const int g = KEEPS ? guestAt(off) : -1;
	if (g >= 0) {
		uint32_t v;
		if (regKnown(x, g, &v)) {
			a64_mov_w_imm(&x->e, rt, v);
		} else {
			a64_mov_w(&x->e, rt, g == GSR ? regReadSr(x) : regRead(x, g));
		}
		return;
	}
	if (rt == RTS) {
		tsFlush(x);
	}
	a64_ldr_w(&x->e, rt, RC, off);
}

static void st(struct Ctx* x, int rt, uint32_t off)
{
	const int g = KEEPS ? guestAt(off) : -1;
	if (g >= 0) {
		if (g == GSR) {
			regWriteSr(x, rt);
		} else {
			a64_mov_w(&x->e, regWrite(x, g), rt);
		}
		return;
	}
	if (rt == RTS) {
		tsFlush(x);
	}
	a64_str_w(&x->e, rt, RC, off);
}
static void imm(struct Ctx* x, int rd, uint32_t v) { a64_mov_w_imm(&x->e, rd, v); }

static struct Thunk* newThunk(struct Ctx* x, unsigned kind)
{
	if (x->nthunks >= sizeof(x->thunks) / sizeof(x->thunks[0])) {
		x->e.full = true;
		return &x->thunks[0];
	}
	struct Thunk* t = &x->thunks[x->nthunks++];
	memset(t, 0, sizeof(*t));
	t->kind = kind;
	if (kind == TH_ICMISS || kind == TH_ICABORT) {
		x->maBehind = false;
	}
	return t;
}

static void memExit(struct Ctx* x, a64ins* br)
{
	if (x->nmemExits >= sizeof(x->memExits) / sizeof(x->memExits[0])) {
		x->e.full = true;
		return;
	}
	x->memExits[x->nmemExits++] = br;
}

// The cached registers from memory (after a memory access or the other CPU's turn).
static void reloadRegs(struct Ctx* x)
{
	emitReload(&x->e, x->which);
}

static void setPage(struct Ctx* x)
{
	a64_mov_x_imm(&x->e, RPAGE, wordHost(x->which, x->pageAddr));
}

// Writes the cached registers that can be ahead of memory (the timestamp; the master's bus time).
static void writeBack(struct Ctx* x)
{
	st(x, RTS, OFF(timestamp));
	if (FAST) {
		st(x, RMA, OFF(MA_until));
	}
	if (x->which == 0) {
		a64_str_w(&x->e, RMEM, RMEMP, 0);
	}
}


// PC and the pipeline of a lazy state into memory: of the CPU at base, the snapshot in snap.
static void writeStateAt(struct Ctx* x, const struct State* s, int base, int snap)
{
	struct A64* e = &x->e;
	imm(x, 9, s->pc);
	a64_str_w(e, 9, base, OFF(PC));
	if (s->inSlot) {
		imm(x, 9, s->pid);
		a64_str_w(e, 9, base, OFF(Pipe_ID));
		imm(x, 9, s->pif);
		a64_str_w(e, 9, base, OFF(Pipe_IF));
		if (Ic && (s->pc & 2)) {
			imm(x, 9, (uint32_t) wordAt(s->pc - 2) << 16 | wordAt(s->pc));
			a64_str_w(e, 9, base, OFF(IBuffer));
		}
		return;
	}
	a64_lsr_w_imm(e, 10, snap, 1);
	a64_lsl_w_imm(e, 10, 10, 1);
	imm(x, 9, s->pid);
	a64_orr_w(e, 9, 9, 10);
	a64_str_w(e, 9, base, OFF(Pipe_ID));
	a64ins* skip = a64_tbnz(e, snap, 0);
	imm(x, 9, s->pif);
	a64_str_w(e, 9, base, OFF(Pipe_IF));
	if (Ic && (x->noFetch || s->pc == x->pageAddr + 4) && (s->pc & 2)) {
		// (The fetch at PC takes its word from the 32 bits fetched before.)
		imm(x, 9, (uint32_t) wordAt(s->pc - 2) << 16 | wordAt(s->pc));
		a64_str_w(e, 9, base, OFF(IBuffer));
	}
	a64_patch(skip, e->p);
}

static void writeState(struct Ctx* x, const struct State* s)
{
	writeStateAt(x, s, RC, RSNAP);
}

// A memory access through a helper (arguments in w1, w2): the registers written back, then reloaded.
// The check that a lookup of line L would change nothing (sh2.h ic_k), the flags NE when it would.
static void icCmp(struct Ctx* x, uint32_t L)
{
	const uint32_t key = icKeyOf(L);
	a64_ldrh_w(&x->e, 9, RC, OFF(ic_k) + 2 * ((L >> 4) & 0x3F));
	if (key > 0xFFF) {
		a64_mov_w_imm(&x->e, 16, key);
		a64_cmp_w(&x->e, 9, 16);
	} else {
		a64_cmp_w_imm(&x->e, 9, key);
	}
}

static bool icKnown(const struct Ctx* x, uint32_t L)
{
	for (unsigned i = 0; i < x->icSeen.n; i++) {
		if (x->icSeen.line[i] == L) {
			return true;
		}
	}
	return false;
}

// Line L looked up: the others of its set no longer the set's last.
static void icSaw(struct Ctx* x, uint32_t L)
{
	struct IcSeen* const v = &x->icSeen;
	unsigned n = 0;
	for (unsigned i = 0; i < v->n; i++) {
		if (((v->line[i] ^ L) & 0x3F0) || v->line[i] == L) {
			v->line[n++] = v->line[i];
		}
	}
	v->n = n;
	if (!icKnown(x, L)) {
		if (v->n == 8) {
			memmove(v->line, v->line + 1, 7 * sizeof(v->line[0]));
			v->n = 7;
		}
		v->line[v->n++] = L;
	}
}

static void helperCall(struct Ctx* x, const void* fn)
{
	x->helped = true;
	x->repZero = false;
	x->snapIsRep = false;
	x->icSeen.n = 0;
	x->maBehind = false;
	for (unsigned h = 0; h < NHELPERS; h++) {
		if (Helpers[h] == fn) {
			a64_patch(a64_bl(&x->e), StubHelper[x->which][h]);
			return;
		}
	}
	x->e.full = true;
}

// (The registers written back for it and loaded again: for code only some ways through the block run.)
static void callHelperBack(struct Ctx* x, const void* fn)
{
	if (KEEPS) {
		tsFlush(x);
		regsStore(&x->e, &x->regs);
	}
	helperCall(x, fn);
	if (KEEPS) {
		regsLoad(&x->e, &x->regs, -1);
		x->checkNext |= isWriteHelper(fn);
	}
}

// (Fast: loaded again where they're next used.)
static void callHelper(struct Ctx* x, const void* fn)
{
	if (KEEPS && !Lean) {
		regsStore(&x->e, &x->regs);
		regsDrop(&x->regs);
		helperCall(x, fn);
		return;
	}
	callHelperBack(x, fn);
}

// timestamp = max(timestamp, WB_until[r])
static void wbCheck(struct Ctx* x, unsigned r)
{
	if (Lean) {
		return;
	}
	if (x->wbDone & (1u << r)) {
		return;
	}
	x->wbDone |= 1u << r;
	ld(x, 9, OFF_WB(r));
	tsFlush(x);
	a64_cmp_w(&x->e, RTS, 9);
	a64_csel_w(&x->e, RTS, 9, RTS, A64_LT);
}

// SR's T = w12
static void setT(struct Ctx* x)
{
	ld(x, 11, OFF(SR));
	a64_bfi0_w(&x->e, 11, 12);
	st(x, 11, OFF(SR));
}

static void setTCond(struct Ctx* x, int cond)
{
	a64_cset_w(&x->e, 12, cond);
	setT(x);
}

// The timing of FetchIF() at addr (forceFill: FetchIF_ForceIBufferFill()), without the load.
static void fetchTiming(struct Ctx* x, uint32_t addr, bool forceFill)
{
	struct A64* e = &x->e;
	if (!Lean && !x->maBehind) {
		const bool whole = forceFill || !(addr & 2);
		if (FAST && !whole) {
			tsStep(x);
			return;
		}
		tsFlush(x);
		a64_cmp_w(e, RTS, whole ? RMA : regMAK(e));
		a64_csel_w(e, RTS, RMA, RTS, A64_LT);
		x->maBehind = whole;
	}
	tsStep(x);
	if (FAST) {
		// (No register's load ends later than the cycle after MA_until.)
		x->wbDone = 0xFFFF;
	}
}

// Ic: before the fetch through the cache of the 32 bits at addr, the line looked up (cmp: the bits
// compared with expect after a lookup by sh2JitFetch, a different word leaving as a fetch miss does).
static void icCheck(struct Ctx* x, uint32_t addr, bool cmp, uint32_t expect)
{
	struct A64* e = &x->e;
	const uint32_t L = addr & ~0xFu;
	if (icKnown(x, L)) {
		return;
	}
	icCmp(x, L);
	struct Thunk* t = newThunk(x, TH_ICMISS);
	t->site = a64_bcond(e, A64_NE);
	tsFlush(x);
	t->back = e->p;
	t->addr = addr & ~3u;
	t->cmp = cmp;
	t->expect = expect;
	icSaw(x, L);
}

// Ic: icCheck() for a fetch whose words the code took when it was compiled (a branch's target, its
// state not in memory): a line not looked up is by sh2JitFetchIf, and one the cache holds with other
// words leaves at the step's start (ex) for the interpreter (restore: with the timestamp and snapshot
// the step began with).
static void icAbort(struct Ctx* x, uint32_t addr, struct Thunk* ex, bool restore, uint32_t staleAt)
{
	struct A64* e = &x->e;
	const uint32_t L = addr & ~0xFu;
	if (icKnown(x, L)) {
		return;
	}
	icCmp(x, L);
	struct Thunk* t = newThunk(x, TH_ICABORT);
	t->site = a64_bcond(e, A64_NE);
	tsFlush(x);
	t->back = e->p;
	t->addr = addr & ~3u;
	t->exitThunk = ex - x->thunks;
	t->cmp = restore;
	t->expect = staleAt;
	icSaw(x, L);
}

// Ic: the 32 bits at addr from its cache line into w9 and IBuffer (after icCheck).
static void icWord(struct Ctx* x, uint32_t addr)
{
	struct A64* e = &x->e;
	a64_ldr_x(e, 16, RC, OFF(ic_ptr) + 8 * ((addr >> 4) & 0x3F));
	a64_ldr_w(e, 9, 16, addr & 0xC);
	st(x, 9, OFF(IBuffer));
}

// Ic: the fetch at addr (forceFill: FetchIF_ForceIBufferFill()) with its timing, the word into w15.
static void fetchConstIc(struct Ctx* x, uint32_t addr, bool forceFill)
{
	struct A64* e = &x->e;
	if (forceFill || !(addr & 2)) {
		icCheck(x, addr, false, 0);
		fetchTiming(x, addr, forceFill);
		icWord(x, addr);
		if (addr & 2) {
			a64_uxth_w(e, 15, 9);
		} else {
			a64_lsr_w_imm(e, 15, 9, 16);
		}
	} else {
		fetchTiming(x, addr, false);
		a64_ldrh_w(e, 15, RC, OFF(IBuffer));
	}
}

// DoIDIF() inside the block: the snapshot of EPending, the fetch at addr checked against the
// compiled word (a different word: Pipe_IF written, x29 bit 0 set, the boundary leaves).
// DoID(true)'s pending exceptions into a register: the interrupt bit cleared, and nothing pending unless
// another exception is.
// The snapshot of the exceptions pending.
static void emitSnap(struct Ctx* x)
{
	if (!FAST || !x->repZero || !x->snapZero) {
		a64_mov_w(&x->e, RSNAP, REP);
		x->snapZero = x->repZero;
	}
	x->snapIsRep = true;
}

static void emitPendingNoInt(struct Ctx* x, int reg)
{
	struct A64* e = &x->e;
	x->snapIsRep = false;
	if (FAST && x->repZero) {
		if (!x->snapZero) {
			a64_mov_w(e, reg, WZR);
			x->snapZero = true;
		}
		return;
	}
	x->snapZero = false;
	imm(x, 9, ~(1u << (PEX_INT + EPENDING_PEXBITS_SHIFT)));
	a64_and_w(e, reg, REP, 9);
	imm(x, 9, 0xFFu << EPENDING_PEXBITS_SHIFT);
	a64_tst_w(e, reg, 9);
	a64_csel_w(e, reg, reg, WZR, A64_NE);
}

static void emitDoIDIF(struct Ctx* x, uint32_t addr, uint16_t want, bool intPrevent)
{
	struct A64* e = &x->e;
	if (Lean) {
		// (Turbo looks for exceptions where the limit is reached: emitLimit.)
	} else if (intPrevent) {
		emitPendingNoInt(x, RSNAP);
	} else {
		emitSnap(x);
	}
	if (Ic && !(addr & 2)) {
		icCheck(x, addr, x->noFetch, (uint32_t) want << 16 | wordAt(addr + 2));
	}
	fetchTiming(x, addr, false);
	if (x->noFetch) {
		return;
	}
	if (!Ic) {
		a64_ldrh_w(e, 15, RPAGE, addr - x->pageAddr);
	} else if ((addr & 2) && addr == x->pageAddr + 4) {
		// (The block's first fetch: its word was checked where the block was entered.)
		return;
	} else if (!(addr & 2)) {
		icWord(x, addr);
		a64_lsr_w_imm(e, 15, 9, 16);
	} else {
		a64_ldrh_w(e, 15, RC, OFF(IBuffer));
	}
	imm(x, 9, want);
	a64_cmp_w(e, 15, 9);
	struct Thunk* t = newThunk(x, TH_FMISS);
	t->site = a64_bcond(e, A64_NE);
	tsFlush(x);
	t->back = e->p;
	x->repZero = false;
	x->snapZero = false;
	x->missed = true;
}

// The run loop's work after this CPU's step (s: where the state is), then the checks of the next
// step: the timers, and for a lazy state the pipeline (x29).
// A lazy state's writer and exit (more branches can be added to the exit's sites).
static struct Thunk* lazyExit(struct Ctx* x, const struct State* s, struct Thunk** matOut)
{
	struct Thunk* mat = newThunk(x, TH_MAT);
	mat->st = *s;
	struct Thunk* ex = newThunk(x, TH_EXITLAZY);
	ex->st = *s;
	ex->mat = mat - x->thunks;
	if (matOut) {
		*matOut = mat;
	}
	return ex;
}

static void exitSite(struct Thunk* ex, a64ins* br)
{
	if (ex->nsites < 6) {
		ex->sites[ex->nsites++] = br;
	}
}

// The exit for a branch with the timestamp's steps now pending: ex, or one like it if ex's branches
// leave with others.
static struct Thunk* exitFor(struct Ctx* x, struct Thunk* ex)
{
	const unsigned regs = KEEPS ? regsKeep(x) : 0;
	if (!ex->nsites) {
		ex->tsPend = x->tsPend;
		ex->regs = regs;
	}
	if (ex->tsPend == x->tsPend && ex->regs == regs) {
		return ex;
	}
	struct Thunk* const t = newThunk(x, TH_EXITLAZY);
	t->st = ex->st;
	t->mat = ex->mat;
	t->tsPend = x->tsPend;
	t->regs = regs;
	return t;
}

// Turbo: a branch for a write that did something to the code after it: it was over compiled code, left an
// exception pending, or brought the limit in and it's reached (tsPend: with the steps pending).
static a64ins* turboWritten(struct A64* e, unsigned tsPend)
{
	int ts = RTS;
	if (tsPend) {
		a64_add_w_imm(e, ts = 11, RTS, tsPend);
	}
	a64_ldr_w(e, 9, RC, OFF(jit_drop));
	a64_ldr_w(e, 10, RC, OFF(EPending));
	a64_orr_w(e, 9, 9, 10);
	a64_ldr_w(e, 10, RC, OFF(jit_lim));
	a64_cmp_w(e, RLIM, 10);
	a64_ccmp_w(e, RLIM, ts, 0, A64_LT);
	a64_cset_w(e, 10, A64_LE);
	a64_orr_w(e, 9, 9, 10);
	return a64_cbnz_w(e, 9);
}

// Turbo: the limit is looked at where a block ends (not `inner`) and where the slave is about to use the
// memory. An exception pending puts the limit in the past (emitLimit), so it's taken where the limit is
// next looked at, by the interpreter; but after an LDC to SR, which may open the mask for one instruction
// only, it's looked for on its own. After a write that went the long way only what the write itself did
// is looked at, on its helper's way back or here (after): turboWritten. A write that takes the bus time to
// a chip's next event, or leaves a DMA's cycles to wait for, stops there: games hang if the code goes on
// first. Not a limit that was there already: a program that gives a chip a command and then sets its busy
// flag, in two writes, would have every interrupt due since the block began come between the two.
static struct Thunk* turboLoopWork(struct Ctx* x, const struct State* s, bool inner)
{
	struct A64* e = &x->e;
	const bool full = !inner;
	const bool after = !full && (x->checkNext || (x->coldBack && x->coldAt != e->p));
	const bool sr = x->srChecks && !--x->srChecks;
	struct Thunk* mat = NULL;
	struct Thunk* ex = NULL;
	if (s->lazy && (full || after || sr || x->coldBack || x->missed)) {
		ex = lazyExit(x, s, &mat);
	}
	if (full || after) {
		tsFlush(x);
	}
	if (full || after || x->coldBack) {
		struct Thunk* const t = newThunk(x, full || after ? TH_SLOW : TH_CHECK);
		t->mat = mat ? (unsigned) (mat - x->thunks) : ~0u;
		t->back = e->p;
		t->regs = regsKeep(x);
		t->tsPend = x->tsPend;
		if (full) {
			a64_cmp_w(e, RTS, RLIM);
			t->site = a64_bcond(e, A64_GE);
		} else if (after) {
			t->site = turboWritten(e, 0);
		} else {
			t->site = x->coldBack;
		}
	}
	if (ex && !s->inSlot) {
		if (x->missed) {
			exitSite(exitFor(x, ex), (a64_cbnz_w)(e, RSNAP));
		}
		if (sr) {
			struct Thunk* const t = newThunk(x, TH_EXITLAZY);
			t->st = *s;
			t->mat = ex->mat;
			t->tsPend = x->tsPend;
			t->regs = regsKeep(x);
			t->pending = true;
			(a64_ldr_w)(e, 9, RC, OFF(EPending));
			exitSite(t, (a64_cbnz_w)(e, 9));
		}
		x->missed = false;
	} else if (sr) {
		x->srChecks = 1;
	}
	x->coldBack = NULL;
	x->checkNext = false;
	return ex;
}

static struct Thunk* emitLoopWork(struct Ctx* x, const struct State* s, bool inner)
{
	struct A64* e = &x->e;
	struct Thunk* mat = NULL;
	struct Thunk* ex = NULL;
	if (Lean) {
		return turboLoopWork(x, s, inner);
	}
	x->helped = false;
	if (s->lazy) {
		ex = lazyExit(x, s, &mat);
	}
	// Fast path: below the limit, the master's bus time on, nothing pending in the snapshot.
	tsFlush(x);
	struct Thunk* slow = newThunk(x, TH_SLOW);
	slow->mat = mat ? (unsigned) (mat - x->thunks) : ~0u;
	slow->back = e->p;
	slow->regs = KEEPS ? regsKeep(x) : 0;
	a64_cmp_w(e, RTS, RLIM);
	slow->site = a64_bcond(e, A64_GE);
	// (In turns the bus time catches up with the master only at a turn's end.)
	if (x->which == 0 && !Turn) {
		a64_cmp_w(e, RMEM, RTS);
		a64_csel_w(e, RMEM, RMEM, RTS, A64_GT);
	}
	if (ex && !s->inSlot) {
		if (!FAST || !x->snapZero) {
			exitSite(exitFor(x, ex), a64_cbnz_w(e, RSNAP));
		}
		// (The slow way back above leaves the block if there's one by then.)
		x->snapZero = true;
		x->repZero |= x->snapIsRep;
	}
	return ex;
}

// After the loop work at a memory state: on into the block for PC = pc when there is one, else exit.
// (lazy: the state isn't in memory yet; it's written where the place has to be looked up.)
static void emitChainOrExit(struct Ctx* x, uint32_t pc, unsigned what, const struct State* lazy)
{
	struct A64* e = &x->e;
	stat(x, what);
	if (KEEPS) {
		regsFlush(x);
	}
	// (A state in memory may carry pending exceptions in Pipe_ID: Turbo's link compares it first.)
	if (x->noFetch && (lazy || Lean) && !(pc & 1) && codeKnown(pc - 4, 2)) {
		const uint16_t w = *(const uint16_t*) (SH2_FETCH_TABLE[(pc - 4) >> SH7095_EXT_MAP_GRAN_BITS] + (pc - 4));
		const uint32_t pid = w | (uint32_t) Decode[w] << 24;
		const uint32_t pif = *(const uint16_t*) (SH2_FETCH_TABLE[(pc - 2) >> SH7095_EXT_MAP_GRAN_BITS] + (pc - 2));
		const struct Entry* en = &Table[x->which][TABLE_INDEX(pc)];
		if (!lazy) {
			ld(x, 11, OFF(Pipe_ID));
			imm(x, 10, pid);
			a64_cmp_w(e, 11, 10);
			memExit(x, a64_bcond(e, A64_NE));
		}
		a64ins* const site = a64_link_site(e);
		if (!e->full) {
			const bool now = en->fast && en->pc == pc && en->pipe_id == pid && en->pipe_if == pif;
			if (linkAdd(site, x->which, pc, pid, pif, now) && now) {
				linkBranch(site, linkTarget(en));
			}
		}
	}
	if (lazy) {
		if (Lean && x->noFetch) {
			a64_mov_w(e, RSNAP, WZR);  // (It was one of the block's registers.)
		}
		writeState(x, lazy);
	}
	a64_mov_x_imm(e, 16, (uintptr_t) &Table[x->which][TABLE_INDEX(pc)]);
	a64_ldr_w(e, 10, 16, offsetof(struct Entry, pc));
	imm(x, 11, pc);
	a64_cmp_w(e, 10, 11);
	memExit(x, a64_bcond(e, A64_NE));
	a64_ldr_w(e, 10, 16, offsetof(struct Entry, pipe_id));
	ld(x, 11, OFF(Pipe_ID));
	a64_cmp_w(e, 10, 11);
	memExit(x, a64_bcond(e, A64_NE));
	a64_ldr_w(e, 10, 16, offsetof(struct Entry, pipe_if));
	ld(x, 11, OFF(Pipe_IF));
	a64_cmp_w(e, 10, 11);
	memExit(x, a64_bcond(e, A64_NE));
	a64_ldr_x(e, 17, 16, offsetof(struct Entry, fast));
	memExit(x, a64_cbz_x(e, 17));
	a64_br(e, 17);
}

static void emitThunksCold(struct Ctx* x);

static void emitThunks(struct Ctx* x)
{
	// Emitted through x->e like the rest, with x->e pointing at the cold part meanwhile.
	const struct A64 hot = x->e;
	x->e = x->cold;
	emitThunksCold(x);
	x->cold = x->e;
	x->e = hot;
	x->e.full |= x->cold.full;
}

// To the Boundary stub from where the registers are as t has them, and back.
static void turboBoundary(struct Ctx* x, const struct Thunk* t)
{
	struct A64* e = &x->e;
	const struct Regs* const r = &RegSnaps[t->regs];
	regsStore(e, r);
	if (Lean && x->noFetch) {
		a64_mov_w(e, RSNAP, WZR);  // (It was one of the block's registers.)
	}
	if (t->mat != ~0u) {
		// (Its state writer is already emitted: made first, emitted first.)
		a64_patch(a64_adr(e, 9), x->thunks[t->mat].site);
	} else {
		a64_mov_x(e, 9, XZR);
	}
	a64ins* const on = a64_adr(e, 30);
	a64_patch(a64_b(e), StubBoundary[x->which]);
	a64_patch(on, e->p);
	if (FAST) {
		// (An exception came up meanwhile: on by the interpreter, the code here takes it that there's none.)
		a64ins* const none = a64_cbz_w(e, REP);
		if (t->mat != ~0u) {
			a64_patch(a64_adr(e, 9), x->thunks[t->mat].site);
			a64_patch(a64_b(e), StubExitLazy[x->which]);
		} else {
			a64_patch(a64_b(e), StubExitMem[x->which]);
		}
		a64_patch(none, e->p);
	}
	regsLoad(e, r, -1);
}

static void emitThunksCold(struct Ctx* x)
{
	struct A64* e = &x->e;
	// The block's memory-state exits.
	a64ins* memTramp = e->p;
	x->memTramp = memTramp;
	a64_patch(a64_b(e), StubLinkMiss[x->which]);
	for (unsigned i = 0; i < x->nmemExits; i++) {
		a64_patch(x->memExits[i], memTramp);
	}
	for (unsigned i = 0; i < x->nthunks; i++) {
		struct Thunk* t = &x->thunks[i];
		switch (t->kind) {
		case TH_ICENTRY:
			// (The state is in memory: the interpreter's step.)
			a64_patch(t->site, e->p);
			a64_mov_w_imm(e, 9, 1);
			st(x, 9, OFF(jit_icstep));
			a64_patch(a64_b(e), x->memTramp);
			break;
		case TH_ICMISS:
			a64_patch(t->site, e->p);
			imm(x, 1, t->addr);
			if (t->cmp) {
				imm(x, 2, t->expect);
			}
			a64_patch(a64_bl(e), (t->cmp ? StubIcMissCmp : StubIcMiss)[x->which]);
			a64_patch(a64_b(e), t->back);
			break;
		case TH_ICABORT: {
			a64_patch(t->site, e->p);
			a64ins* stale = NULL;
			if (t->expect) {
				// (A lookup after this one in the step that would leave: before this one's done.)
				imm(x, 1, t->expect);
				callHelper(x, (const void*) sh2JitStale);
				stale = a64_cbnz_w(e, 0);
			}
			imm(x, 1, t->addr);
			a64_patch(a64_bl(e), StubIcTry[x->which]);
			a64_patch(a64_cbz_w(e, 0), t->back);
			if (stale) {
				a64_patch(stale, e->p);
			}
			if (t->cmp) {
				ld(x, RTS, OFF(jit_ts0));
				ld(x, RSNAP, OFF(jit_snap0));
			}
			a64_mov_w_imm(e, 9, 1);
			st(x, 9, OFF(jit_icstep));
			a64_patch(a64_b(e), x->thunks[t->exitThunk].back);
			break;
		}
		case TH_FMISS:
			a64_patch(t->site, e->p);
			st(x, 15, OFF(Pipe_IF));
			a64_mov_w_imm(e, 9, 1);
			a64_orr_w(e, RSNAP, RSNAP, 9);
			a64_patch(a64_b(e), t->back);
			break;
		case TH_MAT:
			// The state writer: x0 the CPU, w1 its snapshot.
			for (unsigned k = 0; k < t->nadrs; k++) {
				a64_patch(t->adrs[k], e->p);
			}
			t->site = e->p;
			writeStateAt(x, &t->st, 0, 1);
			a64_ret(e);
			break;
		case TH_SLOW:
			// To the Boundary stub with the state writer (x9) and the compare to come back to (x30).
			a64_patch(t->site, e->p);
			stat(x, ST_X_OTHER);
			if (KEEPS) {
				turboBoundary(x, t);
				a64_patch(a64_b(e), t->back);
				break;
			}
			if (t->mat != ~0u) {
				// (Its state writer is already emitted: made first, emitted first.)
				a64_patch(a64_adr(e, 9), x->thunks[t->mat].site);
			} else {
				a64_mov_x(e, 9, XZR);
			}
			a64_patch(a64_adr(e, 30), t->back);
			a64_patch(a64_b(e), StubBoundary[x->which]);
			break;
		case TH_CHECK: {
			// Back from a write's helper: to where the block goes on, unless the write did something to it.
			a64_patch(t->site, e->p);
			a64ins* const again = e->p;
			a64ins* const out = turboWritten(e, t->tsPend);
			a64_patch(a64_b(e), t->back);
			a64_patch(out, e->p);
			if (t->tsPend) {
				a64_add_w_imm(e, RTS, RTS, t->tsPend);
			}
			turboBoundary(x, t);
			if (t->tsPend) {
				a64_sub_w_imm(e, RTS, RTS, t->tsPend);
			}
			a64_patch(a64_b(e), again);
			break;
		}
		case TH_EXITLAZY:
			t->back = e->p;
			for (unsigned k = 0; k < t->nsites; k++) {
				a64_patch(t->sites[k], e->p);
			}
			if (t->tsPend) {
				a64_add_w_imm(e, RTS, RTS, t->tsPend);
			}
			stat(x, ST_X_EVENT);
			if (KEEPS) {
				regsStore(e, &RegSnaps[t->regs]);
				if (Lean && x->noFetch) {
					a64_mov_w(e, RSNAP, WZR);  // (It was one of the block's registers.)
				}
				if (t->pending) {
					a64_ldr_w(e, 9, RC, OFF(EPending));
					a64_orr_w(e, RSNAP, RSNAP, 9);
				}
			}
			if (x->thunks[t->mat].site) {
				t->site = a64_adr(e, 9);
				a64_patch(t->site, x->thunks[t->mat].site);
			} else {
				// (Its writer comes later: an ADR patched below.)
				x->thunks[t->mat].adrs[x->thunks[t->mat].nadrs < 4 ? x->thunks[t->mat].nadrs++ : 3] = a64_adr(e, 9);
			}
			a64_patch(a64_b(e), StubExitLazy[x->which]);
			break;
		}
	}
}



// Turbo: whether an instruction's boundary only looks at the pipeline's snapshot, not at the
// limit. Not the slave's before an instruction that reads or writes memory: it may not do that
// ahead of the master's time, where the master could yet write what it read or write over what it
// wrote (a flag set and then cleared, and both wait for the other).
static bool leanBoundary(const struct Ctx* x, unsigned op)
{
	return x->which == 0 || isRegisterOp(op);
}



// MA_until has a new value in its register.
static void maMoved(struct Ctx* x)
{
	if (!FAST) {
		st(x, RMA, OFF(MA_until));
	}
	x->maBehind = false;
}

// MA_until = max(MA_until, MM_until, timestamp + 1); MM_until = MA_until + extra (memory kept current).
static void emitMulTiming(struct Ctx* x, unsigned extra)
{
	struct A64* e = &x->e;
	if (Lean) {
		return;
	}
	ld(x, 9, OFF(MM_until));
	a64_cmp_w(e, RMA, 9);
	a64_csel_w(e, 9, RMA, 9, A64_GT);
	tsFlush(x);
	a64_add_w_imm(e, 10, RTS, 1);
	a64_cmp_w(e, 9, 10);
	a64_csel_w(e, RMA, 9, 10, A64_GT);
	maMoved(x);
	a64_add_w_imm(e, 9, RMA, extra);
	st(x, 9, OFF(MM_until));
	updateMAK(e);
}

// MA_until = max(MA_until, MM_until[, timestamp + 1]): an access to MACH or MACL waits for the
// multiplier (memory kept current).
static void emitMacWait(struct Ctx* x, bool own)
{
	struct A64* e = &x->e;
	if (Lean) {
		return;
	}
	ld(x, 9, OFF(MM_until));
	a64_cmp_w(e, RMA, 9);
	a64_csel_w(e, RMA, RMA, 9, A64_GT);
	if (own) {
		tsFlush(x);
		a64_add_w_imm(e, 10, RTS, 1);
		a64_cmp_w(e, RMA, 10);
		a64_csel_w(e, RMA, RMA, 10, A64_GT);
	}
	maMoved(x);
	updateMAK(e);
}

// A helper called out of line, from the main path's branches in `from` (0 where there's none): in the
// cold part, then back to where the main path goes on.
static void callHelperCold(struct Ctx* x, const void* fn, a64ins* const* from, unsigned n)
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
	callHelperBack(x, fn);
	a64ins* const back = a64_b(&x->e);
	x->cold = x->e;
	x->e = hot;
	x->tsPend = tsPend;
	x->e.full |= x->cold.full;
	a64_patch(back, x->e.p);
}

// With w9 the RAM offset: a branch when it's in the page each CPU reads through its own cache
// (sh2config.h SH2_RAM_CACHED_PAGE), which goes through the helper's; NULL without one.
static a64ins* cachedPageCheck(struct Ctx* x)
{
#ifdef SH2_RAM_CACHED_PAGE
	struct A64* e = &x->e;
	a64_lsr_w_imm(e, 10, 9, 8);
	a64_cmp_w_imm(e, 10, SH2_RAM_CACHED_PAGE);
	return a64_bcond(e, A64_EQ);
#else
	(void) x;
	return NULL;
#endif
}

// MA_until = max(MA_until, timestamp + 1)
static void readTime(struct Ctx* x)
{
	struct A64* e = &x->e;
	if (x->maBehind) {
		a64_add_w_imm(e, RMA, RTS, 1);
	} else {
		a64_add_w_imm(e, 9, RTS, 1);
		a64_cmp_w(e, RMA, 9);
		a64_csel_w(e, RMA, 9, RMA, A64_LT);
	}
	maMoved(x);
}

// Fast: a read of the RAM in line while the cache is on (x26 nonzero), as MemRead() has it
// without a data cache (ea in w1, the value into w0 unextended past its size's load); else the helper.
static void emitRamReadFast(struct Ctx* x, unsigned size, const void* fn)
{
	struct A64* e = &x->e;
#ifdef SH2_RAM_CACHED_PAGE
	a64ins* const range = turboRange(x, size, false, 1);
	a64ins* const cacheOff = a64_cbz_x(e, RRAM);
	turboLoad(x, size, -1, 0, false);
	readTime(x);
	callHelperCold(x, fn, (a64ins* const[]) { range, cacheOff }, 2);
	return;
#endif
	if (size == 1) {
		a64_lsr_w_imm(e, 9, 1, SH2_JIT_RAM_AREA);
	} else {
		a64_ror_w_imm(e, 9, 1, SH2_JIT_RAM_AREA);
		a64_ubfm_w(e, 9, 9, 0, 32 - SH2_JIT_RAM_AREA + (size == 4));
	}
	a64_cmp_w_imm(e, 9, SH2_JIT_RAM_BASE >> SH2_JIT_RAM_AREA);
	a64ins* slow = a64_bcond(e, A64_NE);
	a64ins* off = a64_cbz_x(e, RRAM);
	a64_ubfm_w(e, 9, 1, 0, SH2_JIT_RAM_BITS - 1);
	a64ins* const vars = cachedPageCheck(x);
	if (size == 1) {
		a64_eor_w_imm(e, 9, 9, 1);
		a64_ldrb_w_reg(e, 0, RRAM, 9);
	} else if (size == 2) {
		a64_ldrh_w_reg(e, 0, RRAM, 9);
	} else {
		a64_ldr_w_reg(e, 0, RRAM, 9);
		a64_ror_w_imm(e, 0, 0, 16);
	}
	readTime(x);
	a64ins* const from[3] = { slow, off, vars };
	callHelperCold(x, fn, from, 3);
}

// MemReadN(ea in w1) into w0.
static void emitRead(struct Ctx* x, unsigned size)
{
	const void* const fn = size == 1 ? (const void*) sh2JitRead8 : size == 2 ? (const void*) sh2JitRead16 : (const void*) sh2JitRead32;
	if (SH2_MODE == SH2_MODE_FAST) {
		emitRamReadFast(x, size, fn);
	} else {
		callHelper(x, fn);
	}
}

// WB_READx(n, ea in w1)
static void emitWbRead(struct Ctx* x, unsigned n, unsigned size)
{
	emitRead(x, size);
	if (size == 1) {
		a64_sxtb_w(&x->e, 0, 0);
	} else if (size == 2) {
		a64_sxth_w(&x->e, 0, 0);
	}
	st(x, 0, OFF_R(n));
	if (!Lean) {
		a64_add_w_imm(&x->e, 9, RMA, 1);
		st(x, 9, OFF_WB(n));
	}
	x->wbDone &= ~(1u << n);
}

// MemWriteN(ea in w1, value in w2)
static void emitWrite(struct Ctx* x, unsigned size)
{
	if (Lean) {
		turboWrite(x, (struct Ea) { false, 0, 1 }, size, 2);
		return;
	}
#ifdef SH2_JIT_RAM_STORES
	if (FAST) {
		struct A64* const e = &x->e;
		a64_patch(a64_bl(e), StubStore[x->which][size >> 1]);
		a64ins* const other = a64_bcond(e, A64_NE);
		callHelperCold(x, size == 1 ? (const void*) sh2JitWrite8 : size == 2 ? (const void*) sh2JitWrite16 : (const void*) sh2JitWrite32, &other, 1);
		x->maBehind = false;
		return;
	}
#endif
	callHelper(x, size == 1 ? (const void*) sh2JitWrite8 : size == 2 ? (const void*) sh2JitWrite16 : (const void*) sh2JitWrite32);
}

// MAC.L's and MAC.W's helpers leave their registers in memory.
static void macGone(struct Ctx* x, unsigned n, unsigned m)
{
	if (KEEPS) {
		regGone(x, n);
		regGone(x, m);
		regGone(x, GMACH);
		regGone(x, GMACL);
	}
}

// Fast: the registers a register instruction waits for (their WB_until), and the multiplier's timing.
static void registerWaits(struct Ctx* x, unsigned op, unsigned n, unsigned m)
{
	switch (op) {
	case OP_CLRT: case OP_SETT: case OP_NOP: case OP_CLRMAC: case OP_DIV0U:
		return;
	case OP_MULS_W_REG_REG: case OP_MULU_W_REG_REG:
		emitMulTiming(x, 2);
		return;
	case OP_AND_IMM_REG0: case OP_OR_IMM_REG0: case OP_XOR_IMM_REG0: case OP_TST_IMM_REG0: case OP_CMP_EQ_IMM_REG0:
		wbCheck(x, 0);
		return;
	case OP_MOV_IMM_REG: case OP_MOVT_REG: case OP_ADD_IMM_REG: case OP_CMP_PZ_REG: case OP_CMP_PL_REG: case OP_DT:
	case OP_SHLL_REG: case OP_SHLR_REG: case OP_SHAR_REG: case OP_SHLL2_REG: case OP_SHLR2_REG: case OP_SHLL8_REG:
	case OP_SHLR8_REG: case OP_SHLL16_REG: case OP_SHLR16_REG: case OP_ROTL_REG: case OP_ROTR_REG: case OP_ROTCL_REG:
	case OP_ROTCR_REG:
		wbCheck(x, n);
		return;
	}
	wbCheck(x, n);
	wbCheck(x, m);
}

static void emitSimpleBody(struct Ctx* x, unsigned op, uint16_t w)
{
	struct A64* e = &x->e;
	const unsigned n = (w >> 8) & 0xF;
	const unsigned m = (w >> 4) & 0xF;
	if (Lean && turboBody(x, op, w)) {
		return;
	}
	if (!Lean && KEEPS && isRegisterOp(op)) {
		registerWaits(x, op, n, m);
		turboBody(x, op, w);
		return;
	}
	switch (op) {
	case OP_MOV_IMM_REG:
		wbCheck(x, n);
		imm(x, 10, (uint32_t) (int8_t) w);
		st(x, 10, OFF_R(n));
		break;
	case OP_MOV_REG_REG:
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(m));
		st(x, 10, OFF_R(n));
		break;
	case OP_MOV_B_REGINDIR_REG:
	case OP_MOV_W_REGINDIR_REG:
	case OP_MOV_L_REGINDIR_REG:
		ld(x, 1, OFF_R(m));
		emitWbRead(x, n, op == OP_MOV_B_REGINDIR_REG ? 1 : op == OP_MOV_W_REGINDIR_REG ? 2 : 4);
		break;
	case OP_MOV_B_REGINDIRPI_REG:
	case OP_MOV_W_REGINDIRPI_REG:
	case OP_MOV_L_REGINDIRPI_REG: {
		const unsigned size = op == OP_MOV_B_REGINDIRPI_REG ? 1 : op == OP_MOV_W_REGINDIRPI_REG ? 2 : 4;
		ld(x, 1, OFF_R(m));
		a64_add_w_imm(e, 10, 1, size);
		st(x, 10, OFF_R(m));
		emitWbRead(x, n, size);
		break;
	}
	case OP_MOV_L_REGINDIRDISP_REG:
		ld(x, 1, OFF_R(m));
		a64_add_w_imm(e, 1, 1, (w & 0xF) << 2);
		emitWbRead(x, n, 4);
		break;
	case OP_MOV_B_REG_REGINDIR:
	case OP_MOV_W_REG_REGINDIR:
	case OP_MOV_L_REG_REGINDIR:
		ld(x, 2, OFF_R(m));
		ld(x, 1, OFF_R(n));
		emitWrite(x, op == OP_MOV_B_REG_REGINDIR ? 1 : op == OP_MOV_W_REG_REGINDIR ? 2 : 4);
		break;
	case OP_MOV_B_REG_REGINDIRPD:
	case OP_MOV_W_REG_REGINDIRPD:
	case OP_MOV_L_REG_REGINDIRPD: {
		const unsigned size = op == OP_MOV_B_REG_REGINDIRPD ? 1 : op == OP_MOV_W_REG_REGINDIRPD ? 2 : 4;
		ld(x, 2, OFF_R(m));
		ld(x, 1, OFF_R(n));
		a64_sub_w_imm(e, 1, 1, size);
		st(x, 1, OFF_R(n));
		emitWrite(x, size);
		break;
	}
	case OP_MOV_L_REG_REGINDIRDISP:
		ld(x, 1, OFF_R(n));
		a64_add_w_imm(e, 1, 1, (w & 0xF) << 2);
		ld(x, 2, OFF_R(m));
		emitWrite(x, 4);
		break;
	case OP_MOVT_REG:
		wbCheck(x, n);
		ld(x, 10, OFF(SR));
		a64_ubfm_w(e, 10, 10, 0, 0);
		st(x, 10, OFF_R(n));
		break;
	case OP_SWAP_W_REG_REG:
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(m));
		a64_lsl_w_imm(e, 11, 10, 16);
		a64_lsr_w_imm(e, 12, 10, 16);
		a64_orr_w(e, 10, 11, 12);
		st(x, 10, OFF_R(n));
		break;
	case OP_SWAP_B_REG_REG:
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(m));
		a64_lsr_w_imm(e, 11, 10, 16);
		a64_lsl_w_imm(e, 11, 11, 16);   // R[m] & 0xFFFF0000
		a64_ubfm_w(e, 12, 10, 24, 7);   // (R[m] << 8) & 0xFF00
		a64_ubfm_w(e, 13, 10, 8, 15);   // (R[m] >> 8) & 0xFF
		a64_orr_w(e, 11, 11, 12);
		a64_orr_w(e, 10, 11, 13);
		st(x, 10, OFF_R(n));
		break;
	case OP_ADD_REG_REG:
	case OP_SUB_REG_REG:
	case OP_AND_REG_REG:
	case OP_OR_REG_REG:
	case OP_XOR_REG_REG:
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(n));
		ld(x, 11, OFF_R(m));
		if (op == OP_ADD_REG_REG) {
			a64_add_w(e, 10, 10, 11);
		} else if (op == OP_SUB_REG_REG) {
			a64_sub_w(e, 10, 10, 11);
		} else if (op == OP_AND_REG_REG) {
			a64_and_w(e, 10, 10, 11);
		} else if (op == OP_OR_REG_REG) {
			a64_orr_w(e, 10, 10, 11);
		} else {
			a64_eor_w(e, 10, 10, 11);
		}
		st(x, 10, OFF_R(n));
		break;
	case OP_ADD_IMM_REG:
		wbCheck(x, n);
		ld(x, 10, OFF_R(n));
		imm(x, 11, (uint32_t) (int8_t) w);
		a64_add_w(e, 10, 10, 11);
		st(x, 10, OFF_R(n));
		break;
	case OP_AND_IMM_REG0:
	case OP_OR_IMM_REG0:
	case OP_XOR_IMM_REG0:
		wbCheck(x, 0);
		ld(x, 10, OFF_R(0));
		imm(x, 11, (uint8_t) w);
		if (op == OP_AND_IMM_REG0) {
			a64_and_w(e, 10, 10, 11);
		} else if (op == OP_OR_IMM_REG0) {
			a64_orr_w(e, 10, 10, 11);
		} else {
			a64_eor_w(e, 10, 10, 11);
		}
		st(x, 10, OFF_R(0));
		break;
	case OP_TST_IMM_REG0:
		wbCheck(x, 0);
		ld(x, 10, OFF_R(0));
		imm(x, 11, (uint8_t) w);
		a64_tst_w(e, 10, 11);
		setTCond(x, A64_EQ);
		break;
	case OP_TST_REG_REG:
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(n));
		ld(x, 11, OFF_R(m));
		a64_tst_w(e, 10, 11);
		setTCond(x, A64_EQ);
		break;
	case OP_TST_B_IMM_IDXGBRINDIR:
		if (Lean) {
			turboReadTo(x, eaSum(x, 0, GGBR), 1, false, 0, -1, true, -1);
			tsStep(x);
			tsStep(x);
			a64_mov_w_imm(e, 11, (uint8_t) w);
			a64_tst_w(e, 0, 11);
			turboCond(x, A64_EQ);
			break;
		}
		ld(x, 1, OFF(GBR));
		ld(x, 9, OFF_R(0));
		a64_add_w(e, 1, 1, 9);
		emitRead(x, 1);
		tsStep(x);
		tsStep(x);
		imm(x, 11, (uint8_t) w);
		a64_tst_w(e, 0, 11);
		setTCond(x, A64_EQ);
		break;
	case OP_CMP_EQ_IMM_REG0:
		wbCheck(x, 0);
		ld(x, 10, OFF_R(0));
		imm(x, 11, (uint32_t) (int8_t) w);
		a64_cmp_w(e, 10, 11);
		setTCond(x, A64_EQ);
		break;
	case OP_CMP_EQ_REG_REG:
	case OP_CMP_HS_REG_REG:
	case OP_CMP_GE_REG_REG:
	case OP_CMP_HI_REG_REG:
	case OP_CMP_GT_REG_REG:
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(n));
		ld(x, 11, OFF_R(m));
		a64_cmp_w(e, 10, 11);
		setTCond(x, op == OP_CMP_EQ_REG_REG ? A64_EQ : op == OP_CMP_HS_REG_REG ? A64_HS : op == OP_CMP_GE_REG_REG ? A64_GE : op == OP_CMP_HI_REG_REG ? A64_HI : A64_GT);
		break;
	case OP_CMP_PZ_REG:
	case OP_CMP_PL_REG:
		wbCheck(x, n);
		ld(x, 10, OFF_R(n));
		a64_cmp_w(e, 10, WZR);
		setTCond(x, op == OP_CMP_PZ_REG ? A64_GE : A64_GT);
		break;
	case OP_DT:
		wbCheck(x, n);
		ld(x, 10, OFF_R(n));
		a64_sub_w_imm(e, 10, 10, 1);
		st(x, 10, OFF_R(n));
		a64_cmp_w(e, 10, WZR);
		setTCond(x, A64_EQ);
		break;
	case OP_EXTS_B_REG_REG:
	case OP_EXTS_W_REG_REG:
	case OP_EXTU_B_REG_REG:
	case OP_EXTU_W_REG_REG:
	case OP_NEG_REG_REG:
	case OP_NOT_REG_REG:
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(m));
		if (op == OP_EXTS_B_REG_REG) {
			a64_sxtb_w(e, 10, 10);
		} else if (op == OP_EXTS_W_REG_REG) {
			a64_sxth_w(e, 10, 10);
		} else if (op == OP_EXTU_B_REG_REG) {
			a64_uxtb_w(e, 10, 10);
		} else if (op == OP_EXTU_W_REG_REG) {
			a64_uxth_w(e, 10, 10);
		} else if (op == OP_NEG_REG_REG) {
			a64_neg_w(e, 10, 10);
		} else {
			a64_mvn_w(e, 10, 10);
		}
		st(x, 10, OFF_R(n));
		break;
	case OP_SHLL_REG:
	case OP_SHLR_REG:
	case OP_SHAR_REG:
		wbCheck(x, n);
		ld(x, 10, OFF_R(n));
		if (op == OP_SHLL_REG) {
			a64_lsr_w_imm(e, 12, 10, 31);
			a64_lsl_w_imm(e, 10, 10, 1);
		} else {
			a64_ubfm_w(e, 12, 10, 0, 0);
			if (op == OP_SHLR_REG) {
				a64_lsr_w_imm(e, 10, 10, 1);
			} else {
				a64_asr_w_imm(e, 10, 10, 1);
			}
		}
		st(x, 10, OFF_R(n));
		setT(x);
		break;
	case OP_SHLL2_REG: case OP_SHLR2_REG: case OP_SHLL8_REG: case OP_SHLR8_REG: case OP_SHLL16_REG: case OP_SHLR16_REG: {
		const int s = (op == OP_SHLL2_REG || op == OP_SHLR2_REG) ? 2 : (op == OP_SHLL8_REG || op == OP_SHLR8_REG) ? 8 : 16;
		wbCheck(x, n);
		ld(x, 10, OFF_R(n));
		if (op == OP_SHLL2_REG || op == OP_SHLL8_REG || op == OP_SHLL16_REG) {
			a64_lsl_w_imm(e, 10, 10, s);
		} else {
			a64_lsr_w_imm(e, 10, 10, s);
		}
		st(x, 10, OFF_R(n));
		break;
	}
	case OP_CLRT:
	case OP_SETT:
		imm(x, 12, op == OP_SETT);
		setT(x);
		break;
	case OP_NOP:
		break;
	case OP_MOV_B_REG0_REGINDIRDISP:
	case OP_MOV_W_REG0_REGINDIRDISP: {
		const unsigned size = op == OP_MOV_B_REG0_REGINDIRDISP ? 1 : 2;
		ld(x, 1, OFF_R(m));
		a64_add_w_imm(e, 1, 1, (w & 0xF) * size);
		ld(x, 2, OFF_R(0));
		emitWrite(x, size);
		break;
	}
	case OP_MOV_B_REGINDIRDISP_REG0:
	case OP_MOV_W_REGINDIRDISP_REG0: {
		const unsigned size = op == OP_MOV_B_REGINDIRDISP_REG0 ? 1 : 2;
		ld(x, 1, OFF_R(m));
		a64_add_w_imm(e, 1, 1, (w & 0xF) * size);
		emitWbRead(x, 0, size);
		break;
	}
	case OP_MOV_B_REG_IDXREGINDIR:
	case OP_MOV_W_REG_IDXREGINDIR:
	case OP_MOV_L_REG_IDXREGINDIR:
		ld(x, 1, OFF_R(0));
		ld(x, 9, OFF_R(n));
		a64_add_w(e, 1, 1, 9);
		ld(x, 2, OFF_R(m));
		emitWrite(x, op == OP_MOV_B_REG_IDXREGINDIR ? 1 : op == OP_MOV_W_REG_IDXREGINDIR ? 2 : 4);
		break;
	case OP_MOV_B_IDXREGINDIR_REG:
	case OP_MOV_W_IDXREGINDIR_REG:
	case OP_MOV_L_IDXREGINDIR_REG:
		ld(x, 1, OFF_R(0));
		ld(x, 9, OFF_R(m));
		a64_add_w(e, 1, 1, 9);
		emitWbRead(x, n, op == OP_MOV_B_IDXREGINDIR_REG ? 1 : op == OP_MOV_W_IDXREGINDIR_REG ? 2 : 4);
		break;
	case OP_MOV_B_REG0_GBRINDIRDISP:
	case OP_MOV_W_REG0_GBRINDIRDISP:
	case OP_MOV_L_REG0_GBRINDIRDISP: {
		const unsigned size = op == OP_MOV_B_REG0_GBRINDIRDISP ? 1 : op == OP_MOV_W_REG0_GBRINDIRDISP ? 2 : 4;
		ld(x, 1, OFF(GBR));
		imm(x, 9, (w & 0xFF) * size);
		a64_add_w(e, 1, 1, 9);
		ld(x, 2, OFF_R(0));
		emitWrite(x, size);
		break;
	}
	case OP_MOV_B_GBRINDIRDISP_REG0:
	case OP_MOV_W_GBRINDIRDISP_REG0:
	case OP_MOV_L_GBRINDIRDISP_REG0: {
		const unsigned size = op == OP_MOV_B_GBRINDIRDISP_REG0 ? 1 : op == OP_MOV_W_GBRINDIRDISP_REG0 ? 2 : 4;
		ld(x, 1, OFF(GBR));
		imm(x, 9, (w & 0xFF) * size);
		a64_add_w(e, 1, 1, 9);
		emitWbRead(x, 0, size);
		break;
	}
	case OP_XTRCT_REG_REG:
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(n));
		ld(x, 11, OFF_R(m));
		a64_lsr_w_imm(e, 10, 10, 16);
		a64_lsl_w_imm(e, 11, 11, 16);
		a64_orr_w(e, 10, 10, 11);
		st(x, 10, OFF_R(n));
		break;
	case OP_ADDC_REG_REG:
	case OP_SUBC_REG_REG:
		// result = R[n] +/- R[m] +/- T, 33 bits; T = bit 32.
		ld(x, 10, OFF_R(n));
		ld(x, 11, OFF_R(m));
		ld(x, 13, OFF(SR));
		a64_ubfm_w(e, 13, 13, 0, 0);
		wbCheck(x, n);
		wbCheck(x, m);
		if (op == OP_ADDC_REG_REG) {
			a64_add_x(e, 10, 10, 11);   // (zero-extended W)
			a64_add_x(e, 10, 10, 13);
		} else {
			a64_sub_x(e, 10, 10, 11);
			a64_sub_x(e, 10, 10, 13);
		}
		st(x, 10, OFF_R(n));
		a64_lsr_x_imm(e, 12, 10, 32);
		a64_ubfm_w(e, 12, 12, 0, 0);
		setT(x);
		break;
	case OP_CLRMAC:
		st(x, WZR, OFF(MACH));
		st(x, WZR, OFF(MACL));
		break;
	case OP_MULS_W_REG_REG:
	case OP_MULU_W_REG_REG:
		emitMulTiming(x, 2);
		ld(x, 10, OFF_R(n));
		ld(x, 11, OFF_R(m));
		if (op == OP_MULS_W_REG_REG) {
			a64_sxth_w(e, 10, 10);
			a64_sxth_w(e, 11, 11);
		} else {
			a64_uxth_w(e, 10, 10);
			a64_uxth_w(e, 11, 11);
		}
		a64_mul_w(e, 10, 10, 11);
		st(x, 10, OFF(MACL));
		break;
	case OP_MAC_L:
		imm(x, 1, (n << 4) | m);
		callHelper(x, (const void*) sh2JitMacL);
		macGone(x, n, m);
		break;
	case OP_MAC_W:
		imm(x, 1, (n << 4) | m);
		callHelper(x, (const void*) sh2JitMacW);
		macGone(x, n, m);
		break;
	case OP_ROTL_REG:
	case OP_ROTR_REG:
	case OP_ROTCL_REG:
	case OP_ROTCR_REG: {
		// The bit rotated out into T (w12); the bit in from it, or from T as it was.
		const bool left = op == OP_ROTL_REG || op == OP_ROTCL_REG, carry = op == OP_ROTCL_REG || op == OP_ROTCR_REG;
		wbCheck(x, n);
		ld(x, 10, OFF_R(n));
		if (left) {
			a64_lsr_w_imm(e, 12, 10, 31);
		} else {
			a64_ubfm_w(e, 12, 10, 0, 0);
		}
		if (carry) {
			ld(x, 13, OFF(SR));
			a64_ubfm_w(e, 13, 13, 0, 0);
		} else {
			a64_mov_w(e, 13, 12);
		}
		if (left) {
			a64_lsl_w_imm(e, 10, 10, 1);
		} else {
			a64_lsr_w_imm(e, 10, 10, 1);
			a64_lsl_w_imm(e, 13, 13, 31);
		}
		a64_orr_w(e, 10, 10, 13);
		st(x, 10, OFF_R(n));
		setT(x);
		break;
	}
	case OP_DIV0U:
		ld(x, 11, OFF(SR));
		imm(x, 9, ~0x301u);
		a64_and_w(e, 11, 11, 9);
		st(x, 11, OFF(SR));
		break;
	case OP_DIV0S_REG_REG:
		// Q and M the signs of Rn and Rm, T whether they differ.
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 10, OFF_R(n));
		ld(x, 14, OFF_R(m));
		a64_lsr_w_imm(e, 10, 10, 31);
		a64_lsr_w_imm(e, 14, 14, 31);
		ld(x, 11, OFF(SR));
		imm(x, 9, ~0x301u);
		a64_and_w(e, 11, 11, 9);
		a64_eor_w(e, 12, 10, 14);
		a64_orr_w(e, 11, 11, 12);
		a64_lsl_w_imm(e, 10, 10, 8);
		a64_orr_w(e, 11, 11, 10);
		a64_lsl_w_imm(e, 14, 14, 9);
		a64_orr_w(e, 11, 11, 14);
		st(x, 11, OFF(SR));
		break;
	case OP_DIV1_REG_REG:
		// A step of the division (sh2_ops.inc), without branches.
		wbCheck(x, n);
		wbCheck(x, m);
		ld(x, 11, OFF(SR));
		ld(x, 10, OFF_R(n));
		ld(x, 14, OFF_R(m));
		a64_lsr_w_imm(e, 12, 10, 31);          // new Q: Rn's top bit
		a64_ubfm_w(e, 13, 11, 0, 0);           // T
		a64_lsl_w_imm(e, 10, 10, 1);
		a64_orr_w(e, 10, 10, 13);              // Rn = Rn << 1 | T (tmp)
		if (m == n) {
			a64_orr_w(e, 14, 10, 10);          // (Rm is Rn after the shift, as the manual's DIV1 has it)
		}
		a64_ubfm_w(e, 3, 11, 9, 9);            // M
		a64_ubfm_w(e, 4, 11, 8, 8);            // Q
		a64_eor_w(e, 12, 12, 3);               // new Q ^= M
		a64_sub_w(e, 6, 10, 14);
		a64_add_w(e, 7, 10, 14);
		a64_cmp_w(e, 6, 10);
		a64_cset_w(e, 8, A64_HI);              // Rn - Rm > tmp
		a64_cmp_w(e, 7, 10);
		a64_cset_w(e, 9, A64_LO);              // Rn + Rm < tmp
		a64_cmp_w(e, 4, 3);
		a64_csel_w(e, 6, 6, 7, A64_EQ);        // Q == M: the difference, else the sum
		a64_csel_w(e, 8, 8, 9, A64_EQ);
		a64_eor_w(e, 12, 12, 8);
		st(x, 6, OFF_R(n));
		// SR's Q = new Q, T = (new Q == M).
		imm(x, 9, ~0x101u);
		a64_and_w(e, 11, 11, 9);
		a64_lsl_w_imm(e, 13, 12, 8);
		a64_orr_w(e, 11, 11, 13);
		a64_cmp_w(e, 12, 3);
		a64_cset_w(e, 13, A64_EQ);
		a64_orr_w(e, 11, 11, 13);
		st(x, 11, OFF(SR));
		break;
	}
}


// MOV.W/MOV.L @(disp,PC),Rn and MOVA: with PC as it is where the instruction runs (pc; ~0 for the PC
// in memory, in a delay slot whose target is only known at run time).
static void emitPcRel(struct Ctx* x, unsigned op, uint16_t w, uint32_t pc)
{
	struct A64* e = &x->e;
	const unsigned n = (w >> 8) & 0xF;
	const bool word = op == OP_MOV_W_PCREL_REG;
	const uint32_t disp = (w & 0xFF) << (word ? 1 : 2);
	if (op == OP_MOVA_PCREL_REG0) {
		wbCheck(x, 0);
	}
	const uint32_t L = (word ? pc : (pc & ~3u)) + disp;
	if (op != OP_MOVA_PCREL_REG0 && Lean && pc != ~0u && x->noFetch && literalKnown(L) && x->nmarks + 2 + 2 * x->njoins <= sizeof(x->marks) / sizeof(x->marks[0])) {
		// A literal of the work RAM's (its words are marks, so a write over them drops the block) or the ROM's.
		x->marks[x->nmarks++] = L;
		if (word) {
			regSet(x, n, (uint32_t) (int16_t) wordAt(L));
		} else {
			x->marks[x->nmarks++] = L + 2;
			regSet(x, n, (uint32_t) wordAt(L) << 16 | wordAt(L + 2));
		}
		if (codeFixed(L)) {
			tsStep(x);  // (from the cache)
		}
		tsStep(x);
		return;
	}
	if (Lean && pc != ~0u) {
		if (op == OP_MOVA_PCREL_REG0) {
			regSet(x, 0, L);
		} else {
			turboRead(x, (struct Ea) { true, L, 0 }, word ? 2 : 4, word, n, false);
		}
		return;
	}
	if (pc != ~0u) {
		imm(x, 1, (word ? pc : (pc & ~3u)) + disp);
	} else {
		ld(x, 1, OFF(PC));
		if (!word) {
			a64_lsr_w_imm(e, 1, 1, 2);
			a64_lsl_w_imm(e, 1, 1, 2);
		}
		if (disp) {
			a64_add_w_imm(e, 1, 1, disp);
		}
	}
	if (op == OP_MOVA_PCREL_REG0) {
		st(x, 1, OFF_R(0));
		return;
	}
	if (Lean) {
		turboRead(x, (struct Ea) { false, 0, 1 }, word ? 2 : 4, word, n, false);
		return;
	}
	const void* const fn = word ? (const void*) sh2JitRead16I : (const void*) sh2JitRead32I;
	if (FAST && pc != ~0u && L >> 29 == 0 && SH2_JIT_IN_RAM(L) && !SH2_RAM_CACHED(L)) {
		a64ins* const cacheOff = a64_cbz_x(e, RRAM);
		if (x->noFetch && literalKnown(L) && x->nmarks + 2 <= sizeof(x->marks) / sizeof(x->marks[0])) {
			// (Its words are marks: a write over them drops the block, and the next boundary leaves it.)
			readTime(x);
			callHelperCold(x, fn, &cacheOff, 1);
			x->marks[x->nmarks++] = L;
			if (!word) {
				x->marks[x->nmarks++] = L + 2;
			}
			regSet(x, n, word ? (uint32_t) (int16_t) wordAt(L) : (uint32_t) wordAt(L) << 16 | wordAt(L + 2));
			a64_add_w_imm(e, 9, RMA, 1);
			st(x, 9, OFF_WB(n));
			x->wbDone &= ~(1u << n);
			return;
		}
		turboLoad(x, word ? 2 : 4, L & SH2_JIT_RAM_MASK, 0, false);
		readTime(x);
		callHelperCold(x, fn, &cacheOff, 1);
	} else {
		callHelper(x, fn);
	}
	if (word) {
		a64_sxth_w(e, 0, 0);
	}
	st(x, 0, OFF_R(n));
	if (!Lean) {
		a64_add_w_imm(e, 9, RMA, 1);
		st(x, 9, OFF_WB(n));
	}
	x->wbDone &= ~(1u << n);
}

// A delay slot's instruction, with PC as it is there (the target + 2).
// The body of an STS, LDS, STC or LDC, or of one through memory.
static void emitSysBody(struct Ctx* x, unsigned op, uint16_t w)
{
	struct A64* e = &x->e;
	const unsigned n = (w >> 8) & 0xF;
	const unsigned r = (w >> 4) & 3;
	static const uint32_t sysOff[3] = { OFF(MACH), OFF(MACL), OFF(PR) };
	static const uint32_t ctrlOff[3] = { OFF(SR), OFF(GBR), OFF(VBR) };
	switch (op) {
	case OP_STS:
		if (r < 2) {
			emitMacWait(x, true);
		}
		ld(x, 10, sysOff[r]);
		st(x, 10, OFF_R(n));
		break;
	case OP_LDS:
		if (r < 2) {
			emitMacWait(x, true);
		}
		ld(x, 10, OFF_R(n));
		st(x, 10, sysOff[r]);
		break;
	case OP_STC:
		ld(x, 10, ctrlOff[r]);
		st(x, 10, OFF_R(n));
		break;
	case OP_LDC:
		ld(x, 10, OFF_R(n));
		if (r == 0) {
			a64_mov_w(e, 1, 10);
			callHelper(x, (const void*) sh2JitLdcSr);
			if (KEEPS) {
				regGone(x, GSR);
				regGone(x, GT);
			}
			if (Lean) {
				x->srChecks = 2;
			}
		} else {
			st(x, 10, ctrlOff[r]);
		}
		break;
	case OP_STS_L:
		ld(x, 1, OFF_R(n));
		a64_sub_w_imm(e, 1, 1, 4);
		st(x, 1, OFF_R(n));
		if (r < 2) {
			emitMacWait(x, false);
		}
		ld(x, 2, sysOff[r]);
		emitWrite(x, 4);
		break;
	case OP_LDS_L:
		if (Lean) {
			// (As a MOV.L @Rn+ into it.)
			struct Ea at = eaReg(x, n, 0);
			if (at.known) {
				regSet(x, n, at.at + 4);
			} else {
				a64_mov_w(e, 1, at.reg);
				at.reg = 1;
				const int h = regChange(x, n);
				a64_add_w_imm(e, h, h, 4);
			}
			turboRead(x, at, 4, false, r == 0 ? GMACH : r == 1 ? GMACL : GPR, true);
			break;
		}
		ld(x, 1, OFF_R(n));
		a64_add_w_imm(e, 10, 1, 4);
		st(x, 10, OFF_R(n));
		emitRead(x, 4);
		st(x, 0, sysOff[r]);
		if (r < 2) {
			emitMacWait(x, false);
		}
		break;
	case OP_STC_L:
		ld(x, 1, OFF_R(n));
		a64_sub_w_imm(e, 1, 1, 4);
		st(x, 1, OFF_R(n));
		ld(x, 2, ctrlOff[r]);
		emitWrite(x, 4);
		tsStep(x);
		break;
	case OP_LDC_L:
		ld(x, 1, OFF_R(n));
		a64_add_w_imm(e, 10, 1, 4);
		st(x, 10, OFF_R(n));
		tsStep(x);
		callHelper(x, (const void*) sh2JitRead32);
		if (r == 0) {
			a64_mov_w(e, 1, 0);
			callHelper(x, (const void*) sh2JitLdcSr);
			if (KEEPS) {
				regGone(x, GSR);
				regGone(x, GT);
			}
		} else {
			st(x, 0, ctrlOff[r]);
		}
		tsStep(x);
		break;
	}
}

static void emitSlotBody(struct Ctx* x, unsigned slotOp, uint16_t slotWord, uint32_t target)
{
	x->regPinned = 0;
	if (isIntDisOp(slotOp)) {
		emitSysBody(x, slotOp, slotWord);
	} else if (isPcRelOp(slotOp)) {
		emitPcRel(x, slotOp, slotWord, target != ~0u ? target + 2 : ~0u);
	} else {
		emitSimpleBody(x, slotOp, slotWord);
	}
}

static bool inPage(const struct Ctx* x, uint32_t A)
{
	return (A >> SH7095_EXT_MAP_GRAN_BITS) == (x->pageAddr >> SH7095_EXT_MAP_GRAN_BITS) && A - x->pageAddr < 4000 && compilableAddr(A);
}

// The fetch at a target known at run time (w5 = the address, even, below 0x80000000): its timing
// (FetchIF, or FetchIF_ForceIBufferFill) and the word into w15.
static void fetchDynamicIc(struct Ctx* x, int addrReg, bool forceFill);
static void fetchDynamic(struct Ctx* x, int addrReg, bool forceFill)
{
	struct A64* e = &x->e;
	if (Ic) {
		fetchDynamicIc(x, addrReg, forceFill);
		return;
	}
	if (Lean) {
	} else if (!forceFill) {
		// FetchIF(): timestamp < MA_until - ((PC & 2) << 28)
		a64_ubfm_w(e, 9, addrReg, 1, 1);
		a64_lsl_w_imm(e, 9, 9, 29);
		a64_sub_w(e, 9, RMA, 9);
		tsFlush(x);
		a64_cmp_w(e, RTS, 9);
		a64_csel_w(e, RTS, RMA, RTS, A64_LT);
	} else {
		tsFlush(x);
		a64_cmp_w(e, RTS, RMA);
		a64_csel_w(e, RTS, RMA, RTS, A64_LT);
	}
	tsStep(x);
	a64ins* const array = a64_tbnz(e, addrReg, 31);
#ifdef SH2_FETCH_OWN
	imm(x, 9, SH2_FETCH_OWN);
	a64_tst_w(e, addrReg, 9);
	a64ins* const own = a64_bcond(e, A64_EQ);
#endif
	a64_mov_x_imm(e, 16, (uintptr_t) SH2_FETCH_TABLE);
	a64_lsr_w_imm(e, 9, addrReg, SH7095_EXT_MAP_GRAN_BITS);
	a64_ldr_x_reg_lsl3(e, 16, 16, 9);
	a64_ldrh_w_reg(e, 15, 16, addrReg);
	// (Not in the fast map: the helper's word, the address register kept in memory over it.)
	a64ins* const done = a64_b(e);
	a64_patch(array, e->p);
#ifdef SH2_FETCH_OWN
	a64_patch(own, e->p);
#endif
	st(x, addrReg, OFF(jit_ictmp));
	a64_mov_w(e, 1, addrReg);
	callHelperBack(x, (const void*) sh2JitFetchWord);
	a64_mov_w(e, 15, 0);
	ld(x, addrReg, OFF(jit_ictmp));
	a64_patch(done, e->p);
}

// fetchDynamic() through the cache: the line looked up (or sh2JitFetch, the address register kept in
// memory over it), the 32 bits from it into IBuffer, then the timing; a fetch at PC & 2 (not forced)
// takes its word from IBuffer.
static void fetchDynamicIc(struct Ctx* x, int r, bool forceFill)
{
	struct A64* e = &x->e;
	a64ins* odd = forceFill ? NULL : a64_tbnz(e, r, 1);
	a64_ubfm_w(e, 9, r, 4, 9);
	a64_add_x_lsl(e, 16, RC, 9, 2);
	a64_ldr_w(e, 10, 16, OFF(ic_ok));
	a64_movn_w(e, 11, 0xF, 0);
	a64_and_w(e, 11, r, 11);
	a64_cmp_w(e, 10, 11);
	a64ins* miss = a64_bcond(e, A64_NE);
	a64ins* const back = e->p;
	a64_ubfm_w(e, 9, r, 4, 9);
	a64_add_x_lsl(e, 16, RC, 9, 3);
	a64_ldr_x(e, 16, 16, OFF(ic_ptr));
	a64_mov_w_imm(e, 11, 0xC);
	a64_and_w(e, 10, r, 11);
	a64_ldr_w_reg(e, 9, 16, 10);
	st(x, 9, OFF(IBuffer));
	a64_cmp_w(e, RTS, RMA);
	a64_csel_w(e, RTS, RMA, RTS, A64_LT);
	tsStep(x);
	a64_lsr_w_imm(e, 15, 9, 16);
	if (forceFill) {
		a64_uxth_w(e, 10, 9);
	}
	a64ins* done = a64_b(e);
	// The lookup: a way holding the line as memory does, else the helper.
	a64_patch(miss, e->p);
	st(x, r, OFF(jit_ictmp));
	a64_movn_w(e, 1, 0x3, 0);
	a64_and_w(e, 1, r, 1);
	a64_patch(a64_bl(e), StubIcMiss[x->which]);
	x->icSeen.n = 0;
	x->maBehind = false;
	ld(x, r, OFF(jit_ictmp));
	a64_patch(a64_b(e), back);
	if (odd) {
		a64_patch(odd, e->p);
		// FetchIF(): timestamp < MA_until - 0x20000000 (PC & 2)
		a64_cmp_w(e, RTS, regMAK(e));
		a64_csel_w(e, RTS, RMA, RTS, A64_LT);
		tsStep(x);
		a64_ldrh_w(e, 15, RC, OFF(IBuffer));
	}
	a64_patch(done, e->p);
	if (forceFill) {
		// (A target at PC & 2: its word is the low half.)
		a64_mov_w_imm(e, 11, 2);
		a64_tst_w(e, r, 11);
		a64_csel_w(e, 15, 10, 15, A64_NE);
	}
	x->icSeen.n = 0;
	x->maBehind = false;
}

// After a delayed branch has set Pipe_ID (the slot, marked), Pipe_IF (the target's word) and
// PC = target + 2 in memory: the slot instruction's step, then on to the target (constTarget, or
// ~0 for a target known only at run time, then PC - 2).
static void emitSlotAndOn(struct Ctx* x, uint32_t constTarget, uint16_t slotWord)
{
	struct A64* e = &x->e;
	const unsigned slotOp = Decode[slotWord];
	const struct State mem = { false, 0, 0, 0, false };
	emitLoopWork(x, &mem, leanBoundary(x, slotOp));
	stat(x, ST_INSTR);
	// DoIDIF() from the target's word: Pipe_ID, then the fetch at PC (after the body where it holds
	// interrupts off for the next instruction).
	const bool after = isIntDisOp(slotOp);
	int pending = REP;
	if (after) {
		emitSlotBody(x, slotOp, slotWord, constTarget);
		if (!Lean) {
			emitPendingNoInt(x, pending = RSNAP);
		}
	}
	ld(x, 10, OFF(Pipe_IF));
	a64_mov_x_imm(e, 16, (uintptr_t) Decode);
	a64_ldrb_w_reg(e, 11, 16, 10);
	a64_lsl_w_imm(e, 11, 11, 24);
	a64_orr_w(e, 10, 10, 11);
	if (!Lean) {
		a64_orr_w(e, 10, 10, pending);
	}
	st(x, 10, OFF(Pipe_ID));
	if (constTarget != ~0u && Ic) {
		fetchConstIc(x, constTarget + 2, false);
	} else if (constTarget != ~0u) {
		fetchTiming(x, constTarget + 2, false);
		a64_mov_x_imm(e, 16, wordHost(x->which, constTarget + 2));
		a64_ldrh_w(e, 15, 16, 0);
	} else {
		const int to = KEEPS ? 2 : 5;
		ld(x, to, OFF(PC));
		fetchDynamic(x, to, false);
	}
	st(x, 15, OFF(Pipe_IF));
	if (!after) {
		emitSlotBody(x, slotOp, slotWord, constTarget);
	}
	ld(x, 9, OFF(PC));
	a64_add_w_imm(e, 9, 9, 2);
	st(x, 9, OFF(PC));
	if (KEEPS) {
		regsFlush(x);
	}
	emitLoopWork(x, &mem, false);
	if (constTarget != ~0u) {
		emitChainOrExit(x, constTarget + 4, ST_X_CHAIN, NULL);
	} else {
		// Into the block for this state if there's one (the Dispatch stub), with the registers
		// written back first.
		stat(x, ST_X_CHAIN);
		if (FAST) {
			a64_patch(a64_b(e), StubGo[x->which]);
		} else {
			writeBack(x);
			a64_patch(a64_b(e), StubDispatch);
		}
		a64_mov_x(e, 17, XZR);
		a64_br(e, 17);   // (not reached: marks the block's end for the check in compile())
	}
}


// Turbo: to the block at w2 by its address alone, if it has been jumped to before (sh2jit.c Jumps), with
// the registers written back and no state written; otherwise by the Jump stub.
static void turboJump(struct Ctx* x)
{
	struct A64* e = &x->e;
	stat(x, ST_X_CHAIN);
	regsFlush(x);
	tsFlush(x);
	a64_ldr_x(e, 10, RC, OFF(jit_jumps));
	a64_ubfm_w(e, 9, 2, 1, JUMP_BITS);
	a64_add_x_lsl(e, 10, 10, 9, 4);
	a64_ldr_w(e, 9, 10, offsetof(struct Sh2Jump, at));
	a64_ldr_x(e, 17, 10, offsetof(struct Sh2Jump, fast));
	// (Another block's, or none: as with the limit reached.)
	a64_cmp_w(e, 9, 2);
	a64_ccmp_w(e, RTS, RLIM, 0, A64_EQ);
	a64ins* const no = a64_bcond(e, A64_GE);
	a64_br(e, 17);
	a64_patch(no, e->p);
	a64_patch(a64_b(e), StubJump[x->which]);
	a64_br(e, 17);   // (not reached: marks the block's end for the check in compile())
}

// Whether a branch to T (known when the block is compiled) is taken without its state going
// into memory: the place's block is branched to, and the state written only where it has to be.
static bool lazyTarget(const struct Ctx* x, uint32_t T)
{
	return x->noFetch && T != ~0u && !(T & 1) && codeKnown(T, 2) &&
	       x->nmarks + 2 + 2 * x->njoins <= sizeof(x->marks) / sizeof(x->marks[0]);
}

// At T with the state not in memory: the pending exceptions taken stock of, the loop's work, and on.
static void emitOnLazy(struct Ctx* x, uint32_t T, bool snap)
{
	const uint16_t wT = wordAt(T);
	const struct State on = { true, T + 4, wT | (uint32_t) Decode[wT] << 24, wordAt(T + 2), false };
	if (snap && !Lean) {
		emitSnap(x);
	}
	if (KEEPS && !x->joined && T >= x->at + 4 && T - x->at <= 96 && x->njoins < sizeof(x->joins) / sizeof(x->joins[0]) &&
	    (FAST || (!x->coldBack && !x->checkNext && !x->missed && !x->srChecks))) {
		// Further on in the block, if it gets there (turboJoin).
		x->joins[x->njoins++] = (struct Join) { T, (a64_b)(&x->e), x->regs, x->tsPend, x->wrote,
		                                        x->wbDone, x->repZero, x->snapZero, x->snapIsRep, x->maBehind };
		return;
	}
	if (KEEPS && T == x->pageAddr) {
		// Round the block again.
		if (!x->loop) {
			if (!x->again) {
				x->again = true;
				x->end = x->regs;
			}
			return;
		}
		regsTo(x, x->loop);
		emitLoopWork(x, &on, false);
		a64_patch(a64_b(&x->e), x->head);
		a64_br(&x->e, 17);   // (not reached: marks the block's end for the check in compile())
		return;
	}
	if (KEEPS) {
		regsFlush(x);
	}
	emitLoopWork(x, &on, false);
	emitChainOrExit(x, T + 4, ST_X_CHAIN, &on);
	x->marks[x->nmarks++] = T;
	x->marks[x->nmarks++] = T + 2;
}

// A delayed branch to T, its state not in memory: the slot's step, then on at T.
static void emitSlotLazy(struct Ctx* x, uint32_t T, uint16_t slotWord)
{
	const unsigned slotOp = Decode[slotWord];
	const struct State inSlot = { true, T + 2, slotWord | (uint32_t) (Decode[slotWord] | 0x80) << 24, wordAt(T), true };
	struct Thunk* ex = emitLoopWork(x, &inSlot, leanBoundary(x, slotOp));
	stat(x, ST_INSTR);
	if (Ic && !((T + 2) & 2)) {
		icAbort(x, T + 2, ex, false, 0);
	}
	if (isIntDisOp(slotOp)) {
		// (These do both after it, with interrupts held off for the instruction at T.)
		emitSlotBody(x, slotOp, slotWord, T);
		if (!Lean) {
			emitPendingNoInt(x, RSNAP);
		}
		fetchTiming(x, T + 2, false);
	} else {
		// (The slot's step takes stock of the pending exceptions and fetches at T + 2 before its body.)
		if (!Lean) {
			emitSnap(x);
		}
		fetchTiming(x, T + 2, false);
		emitSlotBody(x, slotOp, slotWord, T);
	}
	emitOnLazy(x, T, false);
}


// The poll's word in the RAM or sh2config.h SH2_POLL_RAM2's 1 MiB (cached or cache-through), or in one of
// its ports (SH2_POLL_PORTS): the timestamp to the limit.
static void emitPollSkip(struct Ctx* x, const struct Poll* p)
{
	struct A64* e = &x->e;
	ld(x, 9, p->base < 16 ? OFF_R(p->base) : OFF(GBR));
	if (p->disp) {
		a64_add_w_imm(e, 9, 9, p->disp);
	}
	a64_mov_w_imm(e, 11, POLL_FTCSR);
	a64_cmp_w(e, 9, 11);
	a64ins* const own = a64_bcond(e, A64_EQ);
#ifdef SH2_POLL_PORTS
	a64_lsr_w_imm(e, 10, 9, 4);
	a64_mov_w_imm(e, 11, SH2_POLL_PORTS >> 4);
	a64_cmp_w(e, 10, 11);
	a64ins* const port = a64_bcond(e, A64_EQ);
#endif
	a64_lsr_w_imm(e, 10, 9, 29);
	a64_cmp_w_imm(e, 10, 1);
	a64ins* const area = a64_bcond(e, A64_HI);
	a64_ubfm_w(e, 9, 9, 20, 26);
	a64_cmp_w_imm(e, 9, 0x60);
#ifdef SH2_POLL_RAM2
	a64ins* const high = a64_bcond(e, A64_HS);
	a64_cmp_w_imm(e, 9, SH2_POLL_RAM2);
	a64ins* const low = a64_bcond(e, A64_NE);
	a64_patch(high, e->p);
#else
	a64ins* const low = a64_bcond(e, A64_LO);
#endif
#ifdef SH2_POLL_PORTS
	a64_patch(port, e->p);
#endif
	if (x->which == 1) {
		a64ins* const on = a64_b(e);
		a64_patch(own, e->p);
		// The slave waiting for its next signal, none there: the master's slow steps can end (sh2JitSpin).
		a64_mov_x_imm(e, 10, OFF(FRT.FTCSR));
		a64_ldrb_w_reg(e, 10, RC, 10);
		a64ins* const there = a64_tbnz(e, 10, 7);
		a64_str_w(e, WZR, ROTHER, OFF(jit_close_until));
		a64_patch(there, e->p);
		a64_patch(on, e->p);
	} else {
		a64_patch(own, e->p);
	}
	tsFlush(x);
	a64_cmp_w(e, RTS, RLIM);
	a64_csel_w(e, RTS, RLIM, RTS, A64_LT);
	a64_patch(area, e->p);
	a64_patch(low, e->p);
}

// Turbo: a loop's round as its code would have run it, to the limit the code has.
static void roundCall(struct Ctx* x, unsigned h)
{
	tsFlush(x);
	regsStore(&x->e, &x->regs);
	a64_str_w(&x->e, RLIM, RC, OFF(jit_lim));
	a64_patch(a64_bl(&x->e), StubRound[x->which][h]);
	regsLoad(&x->e, &x->regs, -1);
	x->repZero = false;
	x->icSeen.n = 0;
}

// A countdown loop's round: sh2JitCount with its head and register.
static void emitCountRound(struct Ctx* x, uint32_t head, unsigned n)
{
	if (Lean && n < 16) {
		regRead(x, n);
		regWritten(x, n);  // (It moves the count on: not a constant any more.)
	}
	a64_mov_w_imm(&x->e, 1, head);
	a64_mov_w_imm(&x->e, 2, n);
	if (Lean) {
		roundCall(x, 0);
	} else {
		callHelper(x, (const void*) sh2JitCount);
		if (KEEPS && n < 16) {
			regGone(x, n);
		}
	}
}

#ifdef SH2_SPINS
// Turbo: a wait loop of any shape, at its branch back to head: sh2JitSpin (slot: the branch's delay slot, or 0).
static void emitSpin(struct Ctx* x, uint32_t head, uint32_t slot)
{
	a64_mov_w_imm(&x->e, 1, head);
	a64_mov_w_imm(&x->e, 2, slot);
	roundCall(x, 2);
}
#endif

#ifdef SH2_POLL_PORTS
// A wait loop's round: sh2JitPoll with its head and the address it read, if one of the ports
// (timedOnly: the timed ones alone, Turbo's emitPollSkip having taken the rest).
static void emitPollRound(struct Ctx* x, const struct Poll* p, uint32_t head, bool timedOnly)
{
	struct A64* e = &x->e;
#ifndef SH2_POLL_TIMED
	if (timedOnly) {
		return;
	}
#endif
	ld(x, 2, p->base < 16 ? OFF_R(p->base) : OFF(GBR));
	if (p->disp) {
		a64_add_w_imm(e, 2, 2, p->disp);
	}
	a64_lsr_w_imm(e, 9, 2, 4);
#ifdef SH2_POLL_TIMED
	a64_mov_w_imm(e, 10, SH2_POLL_TIMED >> 4);
	a64_cmp_w(e, 9, 10);
	a64ins* const timed = a64_bcond(e, A64_EQ);
#endif
	a64ins* elsewhere;
	if (timedOnly) {
		elsewhere = a64_b(e);
	} else {
		a64_mov_w_imm(e, 10, SH2_POLL_PORTS >> 4);
		a64_cmp_w(e, 9, 10);
#ifdef SH2_POLL_RAM_MASK
		a64ins* const port = a64_bcond(e, A64_EQ);
		a64_mov_w_imm(e, 10, SH2_POLL_RAM_MASK);
		a64_and_w(e, 9, 2, 10);
		a64_mov_w_imm(e, 10, SH2_POLL_RAM_BASE);
		a64_cmp_w(e, 9, 10);
		elsewhere = a64_bcond(e, A64_NE);
		a64_patch(port, e->p);
#else
		elsewhere = a64_bcond(e, A64_NE);
#endif
	}
#ifdef SH2_POLL_TIMED
	a64_patch(timed, e->p);
#endif
	a64_mov_w_imm(e, 1, head);
	if (Lean) {
		roundCall(x, 1);
	} else {
		callHelperBack(x, (const void*) sh2JitPoll);
	}
	a64_patch(elsewhere, e->p);
}
#endif

// What's known where a join leaves, as the main path's (Fast).
static void joinKnown(struct Ctx* x, const struct Join* j)
{
	x->wbDone = j->wbDone;
	x->repZero = j->repZero;
	x->snapZero = j->snapZero;
	x->snapIsRep = j->snapIsRep;
	x->maBehind = j->maBehind;
}

// The joins to A, where the main path is now (dead: it isn't, the place is only branched to).
static void turboJoin(struct Ctx* x, uint32_t A, bool dead)
{
	unsigned i = 0;
	if (dead) {
		// The first of them is the main path from here.
		while (x->joins[i].at != A) {
			i++;
		}
		x->regs = x->joins[i].regs;
		x->tsPend = x->joins[i].tsPend;
		x->wrote = x->joins[i].wrote;
		joinKnown(x, &x->joins[i]);
	}
	turboMeet(x, A);
	const struct Regs regs = x->regs;
	const uint16_t tsPend = x->tsPend;
	bool wrote = x->wrote;
	const struct A64 hot = x->e;
	unsigned kept = 0;
	for (i = 0; i < x->njoins; i++) {
		struct Join* const j = &x->joins[i];
		if (j->at != A) {
			x->joins[kept++] = *j;
			continue;
		}
		wrote &= j->wrote;
		x->wbDone &= j->wbDone;
		x->repZero &= j->repZero;
		x->snapZero &= j->snapZero;
		x->snapIsRep &= j->snapIsRep;
		x->maBehind &= j->maBehind;
		// (Out of line, unless there's nothing to do.)
		x->e = x->cold;
		x->tsPend = 0;
		a64ins* const start = x->e.p;
		x->regs = j->regs;
		regsTo(x, &regs);
		if (j->tsPend > tsPend) {
			a64_add_w_imm(&x->e, RTS, RTS, j->tsPend - tsPend);
		} else if (j->tsPend < tsPend) {
			a64_sub_w_imm(&x->e, RTS, RTS, tsPend - j->tsPend);
		}
		if (x->e.p == start) {
			(a64_patch)(j->site, hot.p);
		} else {
			(a64_patch)(j->site, start);
			(a64_patch)((a64_b)(&x->e), hot.p);
		}
		x->cold = x->e;
	}
	x->njoins = kept;
	x->e = hot;
	x->e.full |= x->cold.full;
	x->regs = regs;
	x->tsPend = tsPend;
	x->wrote = wrote;
}

// Past a branch always taken: nothing from before it goes on.
static void turboDead(struct Ctx* x)
{
	x->coldBack = NULL;
	x->checkNext = false;
	x->missed = false;
	x->srChecks = 0;
}

// Whether a branch further back goes to A.
static bool turboJoins(const struct Ctx* x, uint32_t A)
{
	for (unsigned i = 0; i < x->njoins; i++) {
		if (x->joins[i].at == A) {
			return true;
		}
	}
	return false;
}

// (loop: Turbo's, how a loop's registers are at its head, once *found from a first try.)
static void* compileBlock(struct Sh2* c, unsigned which, void** fast, const struct Regs* loop, struct Regs* found)
{
	const uint32_t A0 = c->PC - 4;
	if (!compilableAddr(A0) || (c->Pipe_ID >> 16) != (uint32_t) Decode[(uint16_t) c->Pipe_ID] << 8 || Decode[(uint16_t) c->Pipe_ID] >= 0x80) {
		return NULL;
	}
	if ((uint16_t) c->Pipe_IF != c->Pipe_IF || wordAt(A0 + 2) != c->Pipe_IF || wordAt(A0) != (uint16_t) c->Pipe_ID) {
		return NULL;
	}

	static struct Ctx x;
	memset(&x, 0, sizeof(x));
	x.which = which;
	x.stats = Stats[which];
	x.pageAddr = A0;
	x.e.p = CodeNext;
	x.e.end = HotEnd;
	x.cold.p = ColdNext;
	x.cold.end = ColdEnd;
	x.noFetch = noFetchAt(A0);
	x.icSeen.n = 0;
	regsForget(&x.regs);
	TsCtx = Lean && !Ic ? &x : NULL;
	const int32_t link0 = LinkCount;
	a64ins* const start = CodeNext;
	struct A64* e = &x.e;

	// Full entry: the registers from memory; fast entry: only x21.
	reloadRegs(&x);
	x.fastEntry = e->p;
	if (Ic && (c->PC & 2)) {
		// The word at PC is taken from IBuffer: with the state from memory, checked (IcEntryLen, the
		// same for every block; a link from a block that took it as compiled goes past).
		ld(&x, 9, OFF(IBuffer));
		const uint32_t want = (uint32_t) wordAt(c->PC - 2) << 16 | wordAt(c->PC);
		a64_mov_w_imm32(e, 10, want);
		a64_cmp_w(e, 9, 10);
		struct Thunk* t = newThunk(&x, TH_ICENTRY);
		t->site = a64_bcond(e, A64_NE);
		IcEntryLen = (size_t) (e->p - x.fastEntry);
	}
	// (Nothing is pending where a block starts; an exit at its first step writes the snapshot.)
	// Turbo has other uses for it and x21 where the code doesn't read its instructions.
	x.snapZero = true;
	if (!Lean || !x.noFetch) {
		a64_mov_w(e, RSNAP, WZR);
		setPage(&x);
	}
	x.loop = loop;
	if (loop) {
		regsTo(&x, loop);
		x.head = e->p;
	}

	unsigned count = 0;
	uint32_t A = A0;
	for (;;) {
		if (x.njoins && turboJoins(&x, A)) {
			turboJoin(&x, A, false);
		}
		if (x.again) {
			// (Compiled again with the loop's registers kept.)
			break;
		}
		x.at = A;
		x.regPinned = 0;
		const uint16_t w = wordAt(A);
		const uint16_t w1 = wordAt(A + 2);
		const uint16_t w2 = wordAt(A + 4);
		const unsigned op = Decode[w];
		const unsigned n = (w >> 8) & 0xF;
		const unsigned m = (w >> 4) & 0xF;
		const bool slotOk = isSimpleOp(Decode[w1]) || isPcRelOp(Decode[w1]) || isSlotSysOp(w1);
		bool ok = isSimpleOp(op) || isIntDisOp(op) || isMulLOp(op) || op == OP_MOV_W_PCREL_REG || op == OP_MOV_L_PCREL_REG || op == OP_MOVA_PCREL_REG0;
		uint32_t constTarget = ~0u;
		if (op == OP_BF || op == OP_BT || op == OP_BF_S || op == OP_BT_S) {
			constTarget = (A + 4) + ((uint32_t) (int8_t) w << 1);
			ok = compilableAddr(constTarget) && compilableAddr(constTarget + 2) && ((op != OP_BF_S && op != OP_BT_S) || slotOk);
		} else if (op == OP_BRA || op == OP_BSR) {
			constTarget = braTarget(A, w);
			ok = compilableAddr(constTarget) && compilableAddr(constTarget + 2) && slotOk;
		} else if (op == OP_BRAF_REG || op == OP_BSRF_REG || op == OP_JMP_REGINDIR || op == OP_JSR_REGINDIR || op == OP_RTS) {
			ok = slotOk;
		}
		ok |= Lean && op == OP_TAS_B_REGINDIR;
		if (isIntDisOp(op) && ((w >> 4) & 3) == 3) {
			ok = false;
		}
		// (Lean times them as it always has: by the interpreter.)
		if (Lean && (op == OP_STC_L || op == OP_LDC_L)) {
			ok = false;
		}
		// Turbo: a jump that writes no state (turboJump).
		const bool jump = Lean && x.noFetch && slotOk && !isPcRelOp(Decode[w1]) && (op == OP_BRAF_REG || op == OP_BSRF_REG || op == OP_JMP_REGINDIR || op == OP_JSR_REGINDIR || op == OP_RTS);
		// The state before this instruction (lazy).
		const struct State before = { true, A + 4, w | ((uint32_t) op << 24), w1, false };
		// (A block ends early rather than run out of room for its thunks and exits.)
		const bool room = x.nthunks + 24 + 4 * x.njoins <= sizeof(x.thunks) / sizeof(x.thunks[0]) && x.nmemExits + 40 + 8 * x.njoins <= sizeof(x.memExits) / sizeof(x.memExits[0]);
		if (count && (!ok || !inPage(&x, A + 4) || count >= BLOCK_MAX || !room)) {
			// Block end: the loop's work, the state written, then on into the next block if any.
			stat(&x, ST_X_END);
			emitLoopWork(&x, &before, false);
			emitChainOrExit(&x, A + 4, ST__COUNT, &before);
			break;
		}
		struct Thunk* exBefore = NULL;
		if (count) {
			// (The slave's delay slot after such a jump may use the memory: looked at here, a cycle or two early.)
			exBefore = emitLoopWork(&x, &before, leanBoundary(&x, op) && (!jump || leanBoundary(&x, Decode[w1])));
		}
		if (!ok || !inPage(&x, A + 4)) {
			break;
		}
		stat(&x, ST_INSTR);

		if (op == OP_BRA || op == OP_BSR || op == OP_BRAF_REG || op == OP_BSRF_REG || op == OP_JMP_REGINDIR || op == OP_JSR_REGINDIR || op == OP_RTS) {
			// A bra to itself with a nop goes round to the limit (sh2JitCount skips the rounds).
			if (!Ic && op == OP_BRA && constTarget == A && w1 == 0x0009) {
				emitCountRound(&x, A, 16);
			}
#ifdef SH2_SPINS
			if (Lean && op == OP_BRA && spinLoop(constTarget, A)) {
				emitSpin(&x, constTarget, wordAt(A + 2));
			}
#endif
			// BEGIN_OP_DLYIDIF; UCDelayBranch(target). A target known only at run time that's odd or
			// at 0x80000000 and up (an address error, the cache's arrays), or in a CPU's own code
			// (sh2.h SH2_FETCH_OWN), is left to the interpreter.
			const int to = KEEPS ? 2 : 5;  // (w5 is one of Turbo's registers)
			uint32_t at;
			if ((jump || (FAST && x.noFetch)) && constTarget == ~0u && op != OP_RTS && regKnown(&x, n, &at)) {
				// A literal's address: known when it's compiled after all.
				at += op == OP_BRAF_REG || op == OP_BSRF_REG ? A + 4 : 0;
				if (lazyTarget(&x, at) && compilableAddr(at) && compilableAddr(at + 2)) {
					constTarget = at;
				}
			}
			if (constTarget == ~0u) {
				if (op == OP_RTS) {
					ld(&x, to, OFF(PR));
				} else {
					ld(&x, to, OFF_R(n));
					if (op == OP_BRAF_REG || op == OP_BSRF_REG) {
						imm(&x, 9, A + 4);
						a64_add_w(e, to, to, 9);
					}
				}
				imm(&x, 9, Ic ? 0xE0000001 : 1);
				a64_tst_w(e, to, 9);
				if (!exBefore) {
					exBefore = lazyExit(&x, &before, NULL);
				}
				a64ins* const fine = a64_bcond(e, A64_EQ);
				a64_mov_w_imm(e, 9, 1);
				st(&x, 9, OFF(jit_icstep));
				{
					struct Thunk* const t = exitFor(&x, exBefore);
					exitSite(t, (a64_b)(e));
				}
				a64_patch(fine, e->p);
#ifdef SH2_FETCH_OWN
				if (Ic) {
					imm(&x, 9, SH2_FETCH_OWN);
					a64_tst_w(e, 5, 9);
					a64ins* const shared = a64_bcond(e, A64_NE);
					a64_mov_w_imm(e, 9, 1);
					st(&x, 9, OFF(jit_icstep));
					exitSite(exBefore, a64_b(e));
					a64_patch(shared, e->p);
				}
#endif
			}
			if (op == OP_BSR || op == OP_BSRF_REG || op == OP_JSR_REGINDIR) {
				if (Lean) {
					regSet(&x, GPR, A + 4);
				} else {
					imm(&x, 9, A + 4);
					st(&x, 9, OFF(PR));
				}
			}
			if (jump && constTarget == ~0u) {
				// (An RTS goes where PR says before its delay slot, which often loads the caller's PR.)
				const bool kept = op != OP_RTS || ((Decode[w1] == OP_LDS || Decode[w1] == OP_LDS_L) && ((w1 >> 4) & 0xF) == 2);
				if (kept) {
					st(&x, to, OFF(jit_ictmp));
				}
				// (The instruction's cycle, and the two fetches at the target.)
				for (unsigned i = 0; i < 3; i++) {
					tsStep(&x);
				}
				stat(&x, ST_INSTR);
				emitSlotBody(&x, Decode[w1], w1, ~0u);
				ld(&x, to, kept ? OFF(jit_ictmp) : OFF(PR));
				turboDead(&x);
				turboJump(&x);
				count += 2;
				if (turboJoins(&x, A + 4)) {
					A += 4;
					turboJoin(&x, A, true);
					continue;
				}
				break;
			}
			if (lazyTarget(&x, constTarget)) {
				// (The instruction's cycle and the fetch at the target.)
				if (Ic) {
					if (!exBefore) {
						exBefore = lazyExit(&x, &before, NULL);
					}
					st(&x, RTS, OFF(jit_ts0));
					st(&x, RSNAP, OFF(jit_snap0));
				}
				tsStep(&x);
				if (Ic) {
					icAbort(&x, constTarget, exBefore, true, 0);
				}
				fetchTiming(&x, constTarget, true);
				count++;
				emitSlotLazy(&x, constTarget, w1);
				count++;
				if (turboJoins(&x, A + 4)) {
					A += 4;
					turboDead(&x);
					turboJoin(&x, A, true);
					continue;
				}
				break;
			}
			imm(&x, 9, w1 | ((uint32_t) (Decode[w1] | 0x80) << 24));
			st(&x, 9, OFF(Pipe_ID));
			tsStep(&x);
			if (constTarget != ~0u && Ic) {
				fetchConstIc(&x, constTarget, true);
				imm(&x, 9, constTarget + 2);
			} else if (constTarget != ~0u) {
				fetchTiming(&x, constTarget, true);
				a64_mov_x_imm(e, 16, wordHost(x.which, constTarget));
				a64_ldrh_w(e, 15, 16, 0);
				imm(&x, 9, constTarget + 2);
			} else {
				fetchDynamic(&x, to, true);
				a64_add_w_imm(e, 9, to, 2);
			}
			st(&x, 15, OFF(Pipe_IF));
			st(&x, 9, OFF(PC));
			count++;
			emitSlotAndOn(&x, constTarget, w1);
			count++;
			if (turboJoins(&x, A + 4)) {
				A += 4;
				turboDead(&x);
				turboJoin(&x, A, true);
				continue;
			}
			break;
		}

		if (isIntDisOp(op)) {
			// BEGIN_OP_DLYIDIF; the body; DoIDIF(true).
			emitSysBody(&x, op, w);
			emitDoIDIF(&x, A + 4, w2, true);
		} else if (isMulLOp(op)) {
			// BEGIN_OP_DLYIDIF: timestamp++, the multiplier's timing, DoIDIF(false), the product.
			tsStep(&x);
			emitMulTiming(&x, 4);
			emitDoIDIF(&x, A + 4, w2, false);
			ld(&x, 10, OFF_R(n));
			ld(&x, 11, OFF_R(m));
			if (op == OP_MUL_L_REG_REG) {
				a64_mul_w(e, 10, 10, 11);
				st(&x, 10, OFF(MACL));
			} else {
				if (op == OP_DMULS_L_REG_REG) {
					a64_smull(e, 10, 10, 11);
				} else {
					a64_umull(e, 10, 10, 11);
				}
				st(&x, 10, OFF(MACL));
				a64_lsr_x_imm(e, 10, 10, 32);
				st(&x, 10, OFF(MACH));
			}
		} else {
			const bool isBf = op == OP_BF || op == OP_BT || op == OP_BF_S || op == OP_BT_S;
			const bool lz = isBf && lazyTarget(&x, constTarget);
			const bool bfLazy = Ic && lz;
			if (bfLazy) {
				if (!exBefore) {
					exBefore = lazyExit(&x, &before, NULL);
				}
				st(&x, RTS, OFF(jit_ts0));
				st(&x, RSNAP, OFF(jit_snap0));
				// (A lookup by the helper here would be done twice if the target's check left.)
				if (!((A + 4) & 2)) {
					icAbort(&x, A + 4, exBefore, false, constTarget);
				}
			}
			emitDoIDIF(&x, A + 4, w2, false);
			if (op == OP_BF || op == OP_BT || op == OP_BF_S || op == OP_BT_S) {
				int t = 10;
				if (KEEPS) {
					t = regRead(&x, GT);
				} else {
					ld(&x, t, OFF(SR));
				}
				const bool onFalse = op == OP_BF || op == OP_BF_S;
				// (T in a register is 0 or 1 whole; Turbo's steps pending are added by each way for itself.)
				a64ins* notTaken = KEEPS ? (onFalse ? a64_cbnz_w_far(e, t) : a64_cbz_w_far(e, t)) : onFalse ? a64_tbnz(e, t, 0) : a64_tbz(e, t, 0);
				const uint16_t tsPend = x.tsPend;
				const struct Regs regs = x.regs;
				const bool wrote = x.wrote;
				const bool missed = x.missed;
				const unsigned srChecks = x.srChecks;
				if (Lean && (op == OP_BF || op == OP_BT)) {
					const struct Poll poll = pollSkipLoop(constTarget, A);
					if (poll.ok) {
						emitPollSkip(&x, &poll);
					}
				}
				const uint16_t wbDone = x.wbDone;
				const bool helped = x.helped;
				const bool repZero = x.repZero, snapZero = x.snapZero, snapIsRep = x.snapIsRep;
				const struct IcSeen icSeen = x.icSeen;
				const bool maBehind = x.maBehind;
#ifdef SH2_POLL_PORTS
				if (!Ic && (op == OP_BF || op == OP_BT)) {
					const struct Poll poll = pollRoundShape(constTarget, A);
					if (poll.ok) {
						emitPollRound(&x, &poll, constTarget, Lean && pollSkipLoop(constTarget, A).ok);
					}
				}
#endif
#ifdef SH2_SPINS
				if (Lean && !((op == OP_BF || op == OP_BT) && pollTaken(constTarget, A)) && spinLoop(constTarget, A)) {
					emitSpin(&x, constTarget, op == OP_BF_S || op == OP_BT_S ? wordAt(A + 2) : 0);
				}
#endif
				unsigned countReg;
				if (!Ic && (op == OP_BF || op == OP_BF_S) && countLoopShape(constTarget, A, op == OP_BF_S, &countReg)) {
					emitCountRound(&x, constTarget, countReg);
				}
				const uintptr_t host = wordHost(x.which, constTarget), host2 = wordHost(x.which, constTarget + 2);
				if (bfLazy) {
					icAbort(&x, constTarget, exBefore, true, (op == OP_BF || op == OP_BT) && !((constTarget + 2) & 2) && ((constTarget + 2) & ~0xFu) != (constTarget & ~0xFu) ? constTarget + 2 : 0);
				}
				if (Lean && !x.noFetch && constTarget == x.pageAddr && SH2_JIT_IN_RAM(constTarget)) {
					// Round a block that compares its instructions with memory: while the two at its head, fetched
					// by the branch, are as compiled, without leaving it.
					a64_mov_x_imm(e, 16, host);
					a64_ldr_w(e, 9, 16, 0);
					imm(&x, 10, (uint32_t) wordAt(constTarget + 2) << 16 | wordAt(constTarget));
					a64_cmp_w(e, 9, 10);
					a64ins* const other = a64_bcond(e, A64_NE);
					const uint16_t pend = x.tsPend;
					// (Another word after the branch doesn't matter now.)
					a64_mov_w(e, RSNAP, WZR);
					x.missed = false;
					fetchTiming(&x, constTarget, true);
					if (op == OP_BF || op == OP_BT) {
						fetchTiming(&x, constTarget + 2, false);
						emitOnLazy(&x, constTarget, true);
					} else {
						emitSlotLazy(&x, constTarget, w1);
					}
					(a64_patch)(other, e->p);
					x.tsPend = pend;
					x.regs = regs;
					x.wrote = wrote;
					x.missed = missed;
					x.srChecks = srChecks;
				}
				if (lz) {
					if (op == OP_BF || op == OP_BT) {
						fetchTiming(&x, constTarget, true);
						if (bfLazy && !((constTarget + 2) & 2)) {
							icAbort(&x, constTarget + 2, exBefore, true, 0);
						}
						fetchTiming(&x, constTarget + 2, false);
						emitOnLazy(&x, constTarget, true);
					} else {
						fetchTiming(&x, constTarget, true);
						emitSlotLazy(&x, constTarget, w1);
					}
				} else if (op == OP_BF || op == OP_BT) {
					// Branch(): the fetch at the target, PC on, DoIDIF at target + 2; the state into memory.
					if (Ic) {
						fetchConstIc(&x, constTarget, true);
						a64_mov_w(e, 10, 15);
					} else {
						fetchTiming(&x, constTarget, true);
						a64_mov_x_imm(e, 16, host);
						a64_ldrh_w(e, 10, 16, 0);
					}
					a64_mov_x_imm(e, 17, (uintptr_t) Decode);
					a64_ldrb_w_reg(e, 11, 17, 10);
					a64_lsl_w_imm(e, 11, 11, 24);
					a64_orr_w(e, 10, 10, 11);
					if (!Lean) {
		a64_orr_w(e, 10, 10, REP);
	}
					st(&x, 10, OFF(Pipe_ID));
					if (Ic) {
						fetchConstIc(&x, constTarget + 2, false);
					} else {
						fetchTiming(&x, constTarget + 2, false);
						a64_mov_x_imm(e, 16, host2);
						a64_ldrh_w(e, 15, 16, 0);
					}
					st(&x, 15, OFF(Pipe_IF));
					imm(&x, 9, constTarget + 4);
					st(&x, 9, OFF(PC));
					const struct State mem = { false, 0, 0, 0, false };
					emitLoopWork(&x, &mem, false);
					emitChainOrExit(&x, constTarget + 4, ST_X_CHAIN, NULL);
				} else {
					// DelayBranch(): the slot (Pipe_ID's word, its exception bits dropped), the fetch at
					// the target, then the slot's step.
					imm(&x, 9, w1 | ((uint32_t) (Decode[w1] | 0x80) << 24));
					st(&x, 9, OFF(Pipe_ID));
					if (Ic) {
						fetchConstIc(&x, constTarget, true);
					} else {
						fetchTiming(&x, constTarget, true);
						a64_mov_x_imm(e, 16, host);
						a64_ldrh_w(e, 15, 16, 0);
					}
					st(&x, 15, OFF(Pipe_IF));
					imm(&x, 9, constTarget + 2);
					st(&x, 9, OFF(PC));
					emitSlotAndOn(&x, constTarget, w1);
				}
				if (Lean) {
					if (x.njoins && x.joins[x.njoins - 1].site == notTaken + 1 && e->p == notTaken + 2) {
						// (A branch over a branch: the one branch.)
						*notTaken ^= 1u << 24;
						x.joins[x.njoins - 1].site = notTaken;
						e->p = notTaken + 1;
					} else {
						(a64_patch)(notTaken, e->p);
					}
					x.tsPend = tsPend;
				} else {
					a64_patch(notTaken, e->p);
				}
				x.wbDone = wbDone;
				x.helped = helped;
				x.repZero = repZero;
				x.snapZero = snapZero;
				x.snapIsRep = snapIsRep;
				x.icSeen = icSeen;
				x.maBehind = maBehind;
				x.regs = regs;
				x.wrote = wrote;
				x.missed = missed;
				x.srChecks = srChecks;
			} else if (isPcRelOp(op)) {
				emitPcRel(&x, op, w, A + 4);
			} else {
				emitSimpleBody(&x, op, w);
			}
		}
		count++;
		A += 2;
	}
	if (!count) {
		return NULL;
	}
	if (x.again) {
		*found = x.end;
		regsLoop(found, x.noFetch);
		linksRollback(link0);
		return NULL;
	}
	x.joined = true;
	for (unsigned i = 0; i < x.njoins; i++) {
		// (The block ended before the place.)
		const struct Join* const j = &x.joins[i];
		turboDead(&x);
		x.regs = j->regs;
		x.tsPend = j->tsPend;
		x.wrote = j->wrote;
		joinKnown(&x, j);
		(a64_patch)(j->site, e->p);
		emitOnLazy(&x, j->at, false);
	}
	if (!a64_ends_br(e, 17)) {
		// Every way through ends in the chain's BR x17; anything else is a mistake here.
		linksRollback(link0);
		return NULL;
	}
	x.thunkStart = e->p;
	emitThunks(&x);
	if (e->full) {
		linksRollback(link0);
		return NULL;
	}
	codeMemFlush((char*) start, (char*) e->p);
	codeMemFlush((char*) ColdNext, (char*) x.cold.p);
	StatBytes += (uintptr_t) e->p - (uintptr_t) start + (uintptr_t) x.cold.p - (uintptr_t) ColdNext;
	StatHotBytes += (uintptr_t) x.thunkStart - (uintptr_t) start;
	// ARQ_SAT_JITDUMP=file: the 200th block compiled, raw, with its SH-2 address in a comment line.
	if (StatBlocks == (getenv("ARQ_SAT_JITDUMPN") ? (uint64_t) atoll(getenv("ARQ_SAT_JITDUMPN")) : 200) && getenv("ARQ_SAT_JITDUMP")) {
		FILE* f = fopen(getenv("ARQ_SAT_JITDUMP"), "wb");
		if (f) {
			fwrite(start, 1, (uintptr_t) e->p - (uintptr_t) start, f);
			fclose(f);
			printf("dumped block at %08x (%u instructions, main path %u bytes)\n", A0, count, (unsigned) ((uintptr_t) x.thunkStart - (uintptr_t) start));
		}
	}
	blockKeep(which, c, A0, A + 2, x.marks, x.noFetch ? x.nmarks : 0, x.noFetch, start, x.fastEntry);
	CodeNext = e->p;
	ColdNext = x.cold.p;
	StatBlocks++;
	StatInstrs += count;
	*fast = x.fastEntry;
	return start;
}

void* backendCompile(struct Sh2* c, unsigned which, void** fast)
{
	struct Regs loop = { .known = ~0u };
	void* const code = compileBlock(c, which, fast, NULL, &loop);
	return code || loop.known ? code : compileBlock(c, which, fast, &loop, NULL);
}


#endif