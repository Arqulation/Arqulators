/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The quick loop: Fast's and Turbo's steps where the recompiler can't run, for a host that gives no memory
 * for code. It does what sh2Step() does, instruction by instruction and with the same timing (each
 * instruction's code is sh2_ops.inc's), in less work:
 *
 * - The PC, the clocks, the pipeline and SR stay in the host's registers, and each instruction's code jumps
 *   straight to the next one's.
 * - One compare a step (lim) stands for the turn's end, the bus's time, the timers and a pending exception.
 *   Whatever could bring one about (anything on the bus but the high work RAM, on-chip registers) sets lim
 *   so that it's looked at before the next step (Look).
 * - Reads the data cache would only pass on (Fast) and writes to the high work RAM are done in line.
 *
 * The rarer instructions, exceptions and a halted CPU go through sh2StepCpu(). Wait loops are looked for and
 * skipped at the very steps runTurns() does it, as a frame can come out differently by when one is found. */

// Whether A, with or without its cache-through bit, is the RAM. The RAM repeats through all of area 3 unless the
// machine says otherwise (sh2config.h).
#ifndef SH2_QUICK_RAM
#define SH2_QUICK_RAM(A) (((A) & 0xDE000000) == 0x06000000)
#endif

// A write to the high work RAM (MemWrite, ExtBusWrite, BSC_BusWrite and the machine's part), not to the page
// that goes through the cache. ts and ma: the CPU's timestamp and MA_until; what ma becomes is given back.
static INLINE int32_t quickRamWrite(struct Sh2* const c, const int32_t ts, int32_t ma, const uint32_t A, const uint32_t V, const unsigned size)
{
	const unsigned ena = (A >> 4) & 0x3F;
	if (UNLIKELY((c->cache_used >> ena) & 1) && !(A >> 29) && (c->CCR & CCR_CE)) {
		Cache_WriteUpdate(c, A, V, size);
	}
	ma = MAX(MAX(ma, ts + 1), c->write_finish_timestamp + 1);
	c->park_ops++;
	c->DMA_PenaltyKludgeAccum += c->DMA_PenaltyKludgeAmount;
	IdleDirty = 3;
	int32_t t = MAX(SH7095_mem_timestamp, ts);
	t += (t == c->BSC.last_mem_time) & c->BSC.last_mem_type;
	const uint32_t shift = ((A & 3) ^ (4 - size)) << 3;
	SH7095_DB = (SH7095_DB & ~(typeMask(size) << shift)) | V << shift;
	sh2IcWrite(A);
	const uint32_t off = A & SH2_JIT_RAM_MASK;
	if (size == 4) {
		ne16_wbo_be32(SH2_JIT_RAM, off, V);
	} else if (size == 2) {
		ne16_wbo_be16(SH2_JIT_RAM, off, V);
	} else {
		ne16_wbo_be8(SH2_JIT_RAM, off, V);
	}
	t = MAX(t, c->BSC.sdram_finish_time) + SH2_SDRAM_WRITE;
	SH7095_mem_timestamp = t;
	c->BSC.sdram_finish_time = t + SH2_SDRAM_RECOVERY;
	c->BSC.last_mem_addr = A & 0x07FFFFFF;
	c->BSC.last_mem_type = 0;
	c->BSC.last_mem_time = t;
	c->write_finish_timestamp = t;
	return ma;
}

// Whether instructions can't be fetched on from A through one entry of the fast map for the next 2 KiB: A in
// the cache's data array, or near the end of a page the next one doesn't follow on from. (An odd A is an
// address error on its way.)
static NO_INLINE bool quickFarFetch(const struct Sh2* c, uint32_t A)
{
	(void) c;
	return (A & 0x80000001) || SH2_FETCH_MAP(c, A) != SH2_FETCH_MAP(c, A + 0x1000);
}

// An instruction fetch as FetchIF() has it, from anywhere.
static NO_INLINE uint32_t quickFetch(struct Sh2* c, uint32_t A)
{
	if (A & 0x80000000) {
		return SH2_FETCH_ARRAY(c, A, lineRead(c->Cache[(A >> 4) & 0x3F].Data[(A >> 10) & 0x3], A, 2));
	}
	return *(const uint16_t*) (SH2_FETCH_MAP(c, A) + A);
}

// The CPU as the rest of the core knows it, from the quick loop's registers.
static INLINE void quickOut(struct Sh2* c, uint32_t pc, uint32_t sr, int32_t ts, int32_t ma, uint32_t pipeId, uint32_t pipeIf)
{
	c->PC = pc;
	c->SR = sr;
	c->timestamp = ts;
	c->MA_until = ma;
	c->Pipe_ID = pipeId;
	c->Pipe_IF = pipeIf;
}

static INLINE void quickIn(const struct Sh2* c, uint32_t* pc, uint32_t* sr, int32_t* ts, int32_t* ma, uint32_t* pipeId, uint32_t* pipeIf)
{
	*pc = c->PC;
	*sr = c->SR;
	*ts = c->timestamp;
	*ma = c->MA_until;
	*pipeId = c->Pipe_ID;
	*pipeIf = c->Pipe_IF;
}

#undef MemRead8
#undef MemRead16
#undef MemRead32
#undef MemRead16_I
#undef MemRead32_I
#undef MemWrite8
#undef MemWrite16
#undef MemWrite32
#undef FetchIF
#undef FetchIF_ForceIBufferFill
#undef DoID
#undef DoIDIF
#undef DelayBranch
#undef Branch
#undef UCDelayBranch
#undef SH2_WB_DUE

#define R c->R
#define PC pc
#define SR sr
#define GBR c->GBR
#define VBR c->VBR
#define CtrlRegs c->CtrlRegs
#define MACH c->MACH
#define MACL c->MACL
#define PR c->PR
#define SysRegs c->SysRegs
#define timestamp ts
#define MA_until ma
#define MM_until c->MM_until
#define WB_until c->WB_until
#define EPending c->EPending
#define Pipe_ID c->Pipe_ID
#define Pipe_IF c->Pipe_IF
#define UCRead_IF_Kludge c->UCRead_IF_Kludge
#define Standby c->Standby
#define ExtHalt c->ExtHalt
#define DMACH c->DMACH
#define DMAOR c->DMAOR
#define SBYCR c->SBYCR
#define WDT c->WDT

#define SH2_OPSEL sel
// WB_until[] never holds a time past MA_until + 1, so once the clock is past MA_until there's nothing to wait for.
#define SH2_WB_DUE (ts <= ma)

// The CPU as the rest of the core knows it, at any point of a step, and back.
#define QUICK_OUT() quickOut(c, pc, sr, ts, ma, id | op << 24, next)
#define QUICK_IN() \
	{ \
		quickIn(c, &pc, &sr, &ts, &ma, &id, &next); \
		op = id >> 24; \
		id &= 0x00FFFFFF; \
		lim = INT32_MIN; \
	}

// (region 0 with the cache on)
#define QUICK_READ(A, outval, size, call) \
	{ \
		const uint32_t A_ = (A); \
		if (LIKELY((A_ >> 25) == cached) && LIKELY(SH2_QUICK_RAM(A_)) && LIKELY(!SH2_RAM_CACHED(A_)) && LIKELY(!(A_ & ((size) - 1)))) { \
			const uint32_t off_ = A_ & SH2_JIT_RAM_MASK; \
			ma = MAX(ma, ts + 1); \
			outval = (size) == 1 ? ne16_rbo_be8(SH2_JIT_RAM, off_) : (size) == 2 ? ne16_rbo_be16(SH2_JIT_RAM, off_) : ne16_rbo_be32(SH2_JIT_RAM, off_); \
		} else if (LIKELY(cached == 3) && !(A_ >> 27) && (A_ >> 25) != 3 && SH2_PLAIN(A_) && !(A_ & ((size) - 1))) { \
			const uintptr_t m_ = SH7095_FastMap[A_ >> SH7095_EXT_MAP_GRAN_BITS]; \
			ma = MAX(ma, ts + 1); \
			outval = (size) == 1 ? ne16_rbo_be8((const void*) m_, A_) : (size) == 2 ? ne16_rbo_be16((const void*) m_, A_) : ne16_rbo_be32((const void*) m_, A_); \
		} else { \
			QUICK_OUT(); \
			outval = call(c, A_); \
			QUICK_IN(); \
		} \
	}
#define MemRead8(A, outval) QUICK_READ(A, outval, 1, sh2JitRead8)
#define MemRead16(A, outval) QUICK_READ(A, outval, 2, sh2JitRead16)
#define MemRead32(A, outval) QUICK_READ(A, outval, 4, sh2JitRead32)
#define MemRead16_I(A, outval) QUICK_READ(A, outval, 2, sh2JitRead16I)
#define MemRead32_I(A, outval) QUICK_READ(A, outval, 4, sh2JitRead32I)

#define QUICK_WRITE(A, V, size, call) \
	{ \
		const uint32_t A_ = (A), V_ = (V) & typeMask(size); \
		if (LIKELY(SH2_QUICK_RAM(A_)) && LIKELY(!SH2_RAM_CACHED(A_)) && LIKELY(!(A_ & ((size) - 1)))) { \
			ma = quickRamWrite(c, ts, ma, A_, V_, size); \
			if (UNLIKELY(SH7095_mem_timestamp >= busEnd) || UNLIKELY(c->DMA_PenaltyKludgeAmount)) \
				lim = INT32_MIN; \
		} else { \
			QUICK_OUT(); \
			call(c, A_, V_); \
			QUICK_IN(); \
		} \
	}
#define MemWrite8(A, V) QUICK_WRITE(A, V, 1, sh2JitWrite8)
#define MemWrite16(A, V) QUICK_WRITE(A, V, 2, sh2JitWrite16)
#define MemWrite32(A, V) QUICK_WRITE(A, V, 4, sh2JitWrite32)

// (No exception is pending in here, see Look, but for one an instruction brings about itself before this:
// those that read or write memory first, the ones with IntPreventNext.)
#define DoID(IntPreventNext) \
	{ \
		id = next; \
		op = InstrDecodeTab[next]; \
		if ((IntPreventNext) && UNLIKELY(EPending)) { \
			uint32_t epo = EPending & ~(1u << (PEX_INT + EPENDING_PEXBITS_SHIFT)); \
			if (epo & (0xFFu << EPENDING_PEXBITS_SHIFT)) { \
				id |= epo & 0x00FFFFFF; \
				op |= epo >> 24; \
			} \
		} \
	}
#define FetchIF() \
	{ \
		const int32_t due_ = ma - ((int32_t) (pc & 2) << 28); \
		ts = MAX(ts, due_); \
		next = *(const uint16_t*) (base + pc); \
		ts++; \
	}
#define DoIDIF(IntPreventNext) \
	{ \
		DoID(IntPreventNext); \
		FetchIF(); \
	}
// A taken branch's fetch of its target.
#define FetchIF_ForceIBufferFill() \
	{ \
		ts = MAX(ts, ma); \
		base = SH2_FETCH_MAP(c, pc); \
		if (UNLIKELY((pc & 0x80000000) || (pc & 0xF000) == 0xF000)) \
			goto FarTarget; \
		next = *(const uint16_t*) (base + pc); \
		ts++; \
	}
#define DelayBranch(target_) \
	{ \
		pc = (target_); \
		op |= 0x80; \
		if (UNLIKELY(pc & 1)) \
			goto OddTarget; \
		FetchIF_ForceIBufferFill(); \
	}
#define UCDelayBranch(target_) \
	{ \
		pc = (target_); \
		id = next; \
		op = InstrDecodeTab[next] | 0x80; \
		ts++; \
		if (UNLIKELY(pc & 1)) \
			goto OddTarget; \
		FetchIF_ForceIBufferFill(); \
	}
#define Branch(need_addbt, target_) \
	{ \
		pc = (target_); \
		if (UNLIKELY(pc & 1)) { \
			goto OddBranch; \
		} \
		if (UNLIKELY((pc & 0x80000000) || (pc & 0xF000) == 0xF000)) \
			goto FarBranch; \
		ts = MAX(ts, ma); \
		base = SH2_FETCH_MAP(c, pc); \
		next = *(const uint16_t*) (base + pc); \
		ts++; \
		pc += 2; \
		DoIDIF(false); \
	}

#define QUICK_LABEL_(n) Q##n
#define QUICK_LABEL(n) QUICK_LABEL_(n)
#define QUICK_NEXT() \
	{ \
		tick--; \
		if (UNLIKELY((ts >= lim) | (tick == 0) | (pc == head))) \
			goto Look; \
		goto *handlers[op]; \
	}

enum { QUICK_SPAN = 1000 };

// Steps of a CPU until its timestamp reaches until; the master's (events: the next event's time), as
// runTurns() has them, also until the bus's time reaches that, or until it's being looked at for a wait loop.
static NO_INLINE void sh2Quick(struct Sh2* const c, const int32_t until, const int32_t* const events)
{
	static const void* const handlers[256] = {
#define QUICK_TABLE
#include "sh2quick_ops.inc"
#undef QUICK_TABLE
	};
	uint32_t pc, sr, id, op, next;
	int32_t ts, ma, lim;
	uintptr_t base;
	uint32_t cached;                           // 3 with the cache on (A >> 25 of the high work RAM), else nothing's
	int32_t busEnd;
	uint32_t tick = events ? IdleTick : 0;     // steps to the next look for wait loops (the slave's: never)
	uint32_t head;                             // where the master's wait loop starts, while there's one to skip (else nowhere)
	QUICK_IN();
	goto Begin;

Far:
	lim = INT32_MIN;
Stepped:
	tick--;
Look:
	// After a step: what runTurns() does then.
	if (events) {
		if (UNLIKELY(c->DMA_PenaltyKludgeAccum)) {
			ts += c->DMA_PenaltyKludgeAccum;
			c->DMA_PenaltyKludgeAccum = 0;
			lim = INT32_MIN;
		}
		if (UNLIKELY(IdleMode[0]) && pc == Idle[0].head && !MasterTried) {
			QUICK_OUT();
			masterIdle(*events);
			QUICK_IN();
		}
		if (!tick) {
			// (idleTick())
			tick = IDLE_TICK;
			for (unsigned w = 0; w < 2; w++) {
				if (!IdleMode[w] && !--Idle[w].countdown) {
					QUICK_OUT();
					idleTry(w);
					lim = INT32_MIN;
				}
			}
		}
		if (LIKELY(ts < lim)) {
			goto *handlers[op];
		}
		if (ts >= until || SH7095_mem_timestamp >= *events || IdleMode[0] == IDLE_DETECT) {
			IdleTick = tick;
			QUICK_OUT();
			return;
		}
	} else if (ts >= until) {
		QUICK_OUT();
		return;
	}

Begin:
	busEnd = events ? *events : INT32_MAX;
	head = events && UNLIKELY(IdleMode[0]) && !MasterTried ? Idle[0].head : ~0u;
	if (UNLIKELY(EPending) || UNLIKELY(id >> 16) || UNLIKELY(quickFarFetch(c, pc))) {
		goto QSlow;
	}
	if (UNLIKELY(ts >= c->FRT_WDT_NextTS)) {
		QUICK_OUT();
		FRT_WDT_Update(c);
		FRT_WDT_Recalc_NET(c);
		QUICK_IN();
		if (UNLIKELY(EPending)) {
			goto QSlow;
		}
	}
	// (No further than the fetches may run on from here without a branch: an instruction takes a cycle or more.)
	lim = MIN(MIN(until, c->FRT_WDT_NextTS), ts + QUICK_SPAN);
	if (events && SH7095_mem_timestamp >= busEnd) {
		lim = INT32_MIN;  // (a turn is a step at least, wherever it starts)
	}
	base = SH2_FETCH_MAP(c, pc);
	cached = (c->CCR & CCR_CE) ? 3 : ~0u;
	goto *handlers[op];

QSlow:
	QUICK_OUT();
	if (events || !haltSkip(c, until, false)) {
		sh2StepCpu(c);
	}
	QUICK_IN();
	goto Stepped;

OddTarget:
	// A branch to an odd address: its address error is taken after the delay slot.
	SetPEX(PEX_CPUADDR);
	pc += 2;
	goto Far;

OddBranch:
	// (Taken without a delay slot, at once.)
	SetPEX(PEX_CPUADDR);
	id = next | (EPending & 0x00FFFFFF);
	op = 0xFF;
	pc += 2;
	goto Far;

FarBranch:
	// Branch() to where the fetches may not run on from: its two fetches, each through the map.
	ts = MAX(ts, ma);
	next = quickFetch(c, pc);
	ts++;
	pc += 2;
	DoID(false)
	if (!(pc & 2)) {
		ts = MAX(ts, ma);
	}
	next = quickFetch(c, pc);
	ts++;
	pc += 2;
	goto Far;

FarTarget:
	// The same for a delayed branch's one, or the count is up.
	next = quickFetch(c, pc);
	ts++;
	pc += 2;
	goto Far;

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#include "sh2quick_ops.inc"
#pragma GCC diagnostic pop
}

#undef R
#undef PC
#undef SR
#undef GBR
#undef VBR
#undef CtrlRegs
#undef MACH
#undef MACL
#undef PR
#undef SysRegs
#undef timestamp
#undef MA_until
#undef MM_until
#undef WB_until
#undef EPending
#undef Pipe_ID
#undef Pipe_IF
#undef UCRead_IF_Kludge
#undef Standby
#undef ExtHalt
#undef DMACH
#undef DMAOR
#undef SBYCR
#undef WDT
#undef SH2_OPSEL
