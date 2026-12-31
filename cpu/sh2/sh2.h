/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The Saturn's two SH-2s (Hitachi SH7095): a C port of Mednafen 1.32.1's SH7095 (ss/sh7095.h,
 * sh7095.inc, sh7095_ops.inc; Copyright (C) 2015-2021 Mednafen Team, GPL-2.0-or-later), without its
 * instruction-cache emulation for the slave (the resumable slave loop). */
#ifndef SH2_H
#define SH2_H

#include "sh2base.h"
#include "sh2config.h"

// Whether the slave's interrupt storms are skipped (sh2.c sh2SlaveStorm), which leaves out their bus
// timings: Turbo, unless a machine says otherwise.
#ifndef SH2_STORMS
#define SH2_STORMS (SH2_MODE == SH2_MODE_TURBO)
#endif

// The fast map's page for an instruction fetch at A without the cache: a machine whose CPUs see
// different code somewhere has its own in sh2config.h, and SH2_FETCH_OWN, the address bits none of
// which are set where it does.
#ifndef SH2_FETCH_MAP
#define SH2_FETCH_MAP(c, A) SH7095_FastMap[(A) >> SH7095_EXT_MAP_GRAN_BITS]
#endif

// The table that map is in, for compiled code to read (by A >> SH7095_EXT_MAP_GRAN_BITS): a machine whose
// own map is another table, the same for both CPUs, names it.
#ifndef SH2_FETCH_TABLE
#define SH2_FETCH_TABLE SH7095_FastMap
#endif

// An instruction V fetched at A from the cache's data array, as the CPU executes it: a machine whose
// CPU decrypts its program as it fetches has its own in sh2config.h.
#ifndef SH2_FETCH_ARRAY
#define SH2_FETCH_ARRAY(c, A, V) (V)
#endif

// Turbo skips wait loops of any shape (sh2jit.c sh2JitSpin) on a machine with SH2_POLL_PORTS below, or with
// SH2_SPIN_LOOPS.
#if defined(SH2_POLL_PORTS) || defined(SH2_SPIN_LOOPS)
#define SH2_SPINS
#endif
// With ports, the slave stays in one from turn to turn, not entered, while what it reads stays the same.
#if defined(SH2_POLL_PORTS) && defined(SH2_POLL_TIMED_WORD)
#define SH2_PARKS
#endif

// A machine may have 16 bytes of ports that only a write changes, at SH2_POLL_PORTS (cache-through):
// in Fast, a wait loop on one goes round only as often as it must (sh2JitPoll). So may a work RAM that
// only the CPUs write while a slice runs (their DMA between slices), where A & SH2_POLL_RAM_MASK is
// SH2_POLL_RAM_BASE. And so may 16 bytes of ports at SH2_POLL_TIMED (cache-through) whose value
// changes with time alone while a slice runs: SH2_POLL_UNTIL(W, A, from) is the time up to which a
// read of A by CPU W gives what its last read, at from, gave (from when it can't tell).
// Turbo's loops of any shape may read more ports like those, where SH2_SPIN_TIMED(A) says so:
// SH2_POLL_TIMED_WORD gives those too, and SH2_SPIN_TIMED_BITS(A) which of A's bits the time moves.
#if defined(SH2_POLL_TIMED_WORD) && !defined(SH2_SPIN_TIMED)
#define SH2_SPIN_TIMED(A) (((A) >> 4) == (SH2_POLL_TIMED >> 4))
#define SH2_SPIN_TIMED_BITS(A) SH2_POLL_TIMED_BITS
#endif

enum {
	PEX_POWERON = 0,
	PEX_RESET = 1,
	PEX_CPUADDR = 2,
	PEX_DMAADDR = 3,
	PEX_INT = 4,
	PEX_NMI = 5,
	PEX_PSEUDO_DMABURST = 6,
	PEX_PSEUDO_EXTHALT = 7,
};
enum { EPENDING_PEXBITS_SHIFT = 16 };
#define EPENDING_OP_OR 0xFF000000u

enum {
	EXCEPTION_POWERON = 0,
	EXCEPTION_RESET,
	EXCEPTION_ILLINSTR,
	EXCEPTION_ILLSLOT,
	EXCEPTION_CPUADDR,
	EXCEPTION_DMAADDR,
	EXCEPTION_NMI,
	EXCEPTION_BREAK,
	EXCEPTION_TRAP,
	EXCEPTION_INT,
};

enum {
	VECNUM_POWERON = 0,
	VECNUM_RESET = 2,
	VECNUM_ILLINSTR = 4,
	VECNUM_ILLSLOT = 6,
	VECNUM_CPUADDR = 9,
	VECNUM_DMAADDR = 10,
	VECNUM_NMI = 11,
	VECNUM_BREAK = 12,
	VECNUM_TRAP_BASE = 32,
	VECNUM_INT_BASE = 64,
};

enum { CCR_CE = 0x01, CCR_ID = 0x02, CCR_OD = 0x04, CCR_TW = 0x08, CCR_CP = 0x10, CCR_W0 = 0x40, CCR_W1 = 0x80 };

struct Sh2CacheEntry {
	// An INvalidity bit (invalid when 1) in each tag's low bit.
	uint32_t Tag[4];
	uint8_t Data[4][16];
};

struct Sh2 {
	uint32_t R[16];
	uint32_t PC;
	union {
		struct {
			uint32_t SR;
			uint32_t GBR;
			uint32_t VBR;
		};
		uint32_t CtrlRegs[3];
	};
	int32_t timestamp;
	int32_t MA_until;
	int32_t MM_until;
	int32_t write_finish_timestamp;
	union {
		struct {
			uint32_t MACH;
			uint32_t MACL;
			uint32_t PR;
		};
		uint32_t SysRegs[3];
	};
	uint32_t EPending;
	uint32_t Pipe_ID;
	uint32_t Pipe_IF;
	uint32_t IBuffer;
	int32_t WB_until[16];

	_Alignas(16) struct Sh2CacheEntry Cache[64];
	uint8_t Cache_LRU[64];
	int32_t CCRC_Replace_OR[2];
	uint8_t CCRC_Replace_AND;
	uint8_t CCR;

	struct {
		uint16_t BCR1;
		uint8_t BCR2;
		uint16_t WCR;
		uint16_t MCR;
		uint8_t RTCSR;
		uint8_t RTCSRM;
		uint8_t RTCNT;
		uint8_t RTCOR;
		int32_t sdram_finish_time;
		int32_t last_mem_time;
		uint32_t last_mem_addr;
		uint32_t last_mem_type;
	} BSC;

	uint32_t UCRead_IF_Kludge;

	bool NMILevel;
	uint8_t IRL;
	uint16_t IPRA;
	uint16_t IPRB;
	uint16_t VCRWDT;
	uint16_t VCRA;
	uint16_t VCRB;
	uint16_t VCRC;
	uint16_t VCRD;
	uint16_t ICR;

	uint8_t SBYCR;
	bool Standby;

	struct {
		int32_t lastts;
		bool FTI;
		bool FTCI;
		uint16_t FRC;
		uint16_t OCR[2];
		uint16_t FICR;
		uint8_t TIER;
		uint8_t FTCSR;
		uint8_t FTCSRM;
		uint8_t TCR;
		uint8_t TOCR;
		uint8_t RW_Temp;
	} FRT;
	uint32_t FRT_WDT_ClockDivider;
	int32_t FRT_WDT_NextTS;

	struct {
		uint8_t WTCSR;
		uint8_t WTCSRM;
		uint8_t WTCNT;
		uint8_t RSTCSR;
		uint8_t RSTCSRM;
	} WDT;

	int32_t DMA_Timestamp;
	int32_t DMA_SGEndTimestamp;
	bool DMA_RoundRobinRockinBoppin;
	uint32_t DMA_PenaltyKludgeAmount;
	uint32_t DMA_PenaltyKludgeAccum;
	struct {
		uint32_t SAR;
		uint32_t DAR;
		uint32_t TCR;
		uint16_t CHCR;
		uint16_t CHCRM;
		uint8_t VCR;
		uint8_t DRCR;
	} DMACH[2];
	uint8_t DMAOR;
	uint8_t DMAORM;

	int32_t divide_finish_timestamp;
	uint32_t DVSR;
	uint32_t DVDNT;
	uint32_t DVDNTH;
	uint32_t DVDNTL;
	uint32_t DVDNTH_Shadow;
	uint32_t DVDNTL_Shadow;
	uint16_t VCRDIV;
	uint8_t DVCR;

	struct {
		uint8_t SMR, BRR, SCR, TDR, SSR, SSRM, RDR, RSR, TSR;
	} SCI;

	bool ExtHalt;
	uint8_t ExtHaltDMA;

	// Turbo: the state at the last interrupt's acceptance, and whether its handler was RTE; NOP.
	uint32_t storm_pc, storm_sr, storm_r15;
	bool storm_seen, storm_rte;
	// Not saved: which CPU (0 master, 1 slave), its DMA event, the SCU's vector for its external
	// interrupts.
	unsigned which;
	unsigned event_id_dma;
	uint8_t (*ExIVecFetch)(void);
	// Counts what a wait loop skipped through mustn't do (sh2.c "Wait loops"): bus accesses, on-chip
	// register writes, cache changes other than the LRU bits, reads of the free-running timer's or
	// watchdog's counter, interrupt rechecks.
	uint32_t park_ops;
	// By cache set, the line an instruction fetch last went through while a lookup of it would change
	// nothing and it holds what memory does (its address; 1 for none), and that line's data: fetches
	// from it skip the lookup, and the recompiler's code runs on as long as it stays.
	uint32_t ic_ok[64];
	// The same as a key for the recompiler's compare (sh2.c icKey; 0 for none).
	uint16_t ic_k[64];
	const uint16_t* ic_area;  // sh2IcArea
	const uint8_t* ic_ptr[64];
	// By set and way, the line held there when it holds what memory does (1: none known).
	uint32_t ic_way[64][4];
	uint64_t cache_used;  // the cache's sets written since its last purge, a bit each
	uint32_t jit_ictmp;  // the recompiler's: a register kept over a fetch's lookup
	uint32_t jit_ts0, jit_snap0;  // and the timestamp and snapshot where a branch's step began
	uint32_t jit_icstep;  // nonzero: the code left a step for the interpreter to do
	uint16_t* jit_ram;  // Fast's compiled code: the RAM (sh2config.h SH2_JIT_RAM), NULL while the cache is off (its reads then go the long way)
	// The recompiler's: where this CPU's native code goes on when the other CPU hands back (NULL
	// outside native code), and its block table.
	void* jit_resume;
	void* jit_table;
	int32_t* jit_mem_ts;
	const int32_t* jit_next_event;
	void* jit_page;   // x21 while switched out
	void* jit_mat;    // writes its pipeline state if both go back to C while it's switched out
	void* jit_back;   // where its code goes on after the other CPU's turn
	// Turbo's slave and either of Fast's, back in C at a turn's end or for an event: where its code goes on if
	// nothing changes first (these).
	void* jit_again;
	uint32_t jit_again_pc, jit_again_id, jit_again_if;
	int32_t jit_again_ts;
	uint32_t jit_snap;
	// Balanced and Fast (the master's): where its turn ends, and the bus time held while the slave
	// catches up on its own
	int32_t jit_turn_until;
	int32_t jit_close_until;  // the master's: its turns are short ones, and end in C, until then (sh2Signal())
	int32_t jit_bus;
	int32_t jit_held;  // jit_bus is the master's while the slave's catch-up runs
	int32_t jit_solo;  // the master's turns end in C (the slave in a wait loop: parked, or being checked)
	uint32_t jit_drop;  // compiled code was written over: this CPU's native code leaves at its next boundary
	uint32_t jit_mac;   // Turbo's compiled MAC.L: the first operand over the second read
	const uint8_t* jit_map;  // Turbo's compiled code: the code map, or while this CPU's DMA runs one with every word marked, so its writes go the long way
	const struct Sh2Jump* jit_jumps;  // Turbo's: this CPU's blocks by address, for a jump to one known only as it runs
	int32_t jit_lim;    // Turbo's limit in its compiled code, for a count or wait loop's round
};

extern struct Sh2 CPU[2];
// The time on the SH-2s' shared bus, ahead of a CPU's own timestamp while it waits on the bus.
extern int32_t SH7095_mem_timestamp;
bool sh2SlaveStorm(int32_t bound);
extern uint32_t SH7095_BusLock;
// The last value on the external data bus.
extern uint32_t SH7095_DB;
uint8_t* sh2IdleDirtyAt(void);  // for compiled code that writes past the bus's functions

void sh2Init(struct Sh2* c, unsigned which, unsigned dmaEvent, uint8_t (*exIVecFetch)(void));
void sh2TruePowerOn(struct Sh2* c);
void sh2Reset(struct Sh2* c, bool powerOnReset, bool fromInternalWdt);
void sh2SetActive(struct Sh2* c, bool active);
void sh2AdjustTS(struct Sh2* c, int32_t delta);
void sh2ForceInternalEventUpdates(struct Sh2* c);
void sh2SetNMI(struct Sh2* c, bool level);
void sh2SetIRL(struct Sh2* c, unsigned level);
void sh2SetMD5(struct Sh2* c, bool level);
void sh2CachePurge(struct Sh2* c);
void sh2SetFTI(struct Sh2* c, bool state);
void sh2Signal(void);
void sh2SetFTCI(struct Sh2* c, bool state);
void sh2SetExtHalt(struct Sh2* c, bool state);
void sh2SetExtHaltDMAKludgeFromVDP2(struct Sh2* c, bool state);
int32_t sh2DmaUpdate(struct Sh2* c, int32_t et);
void sh2DmaBusTimingKludge(struct Sh2* c);
// A machine with DMA request lines (sh2config.h SH2_DREQ(c, ch), its level, and optionally
// SH2_DACK(c, ch) after each transfer they asked for): one went active.
void sh2DmaRequest(struct Sh2* c);
void sh2CacheWriteUpdate8(struct Sh2* c, uint32_t A, uint8_t V);
// One instruction (the pipeline's next stage) of the master or slave.
void sh2StepMaster(void);
void sh2StepSlave(void);
void sh2StepCpu(struct Sh2* c);
bool sh2HaltSkip(struct Sh2* c, int32_t until);
int32_t sh2RunSlice(const int32_t* next_event_ts);
#ifdef SH2_QUICK
// The quick loop where the recompiler is off, in Fast and Turbo (false: a step at a time there too).
extern bool sh2QuickOn;
#endif
// Parking the slave and skipping the master in wait loops (on by default; exact either way), and how
// much it did: loops found and turns skipped per CPU, slave steps run to bring it up to date.
extern bool sh2IdleOn;
// At the start of each frame, where states are saved and loaded (Turbo).
void sh2FrameStart(void);
// Brings a parked slave up to date (at the end of the frame's run; whatever else reaches the slave
// does this itself).
void sh2ParkSync(void);
void sh2IdleStats(uint64_t found[2], uint64_t turns[2], uint64_t* steps);
void sh2SlaveSettle(void);
// Saves or loads a CPU's state (load: true). A loaded one is checked first: whatever a crafted state
// could make go wrong is brought back to what the CPU itself leaves (sh2.c loadedCheck()).
void sh2StateAction(struct Sh2* c, SH2_STATE* sm, bool load);

// SDRAM's clocks: a line read, a write, and from a write to when it takes the next. The Saturn's, unless
// the machine has its own (sh2config.h).
#ifndef SH2_SDRAM_READ
#define SH2_SDRAM_READ 7
#define SH2_SDRAM_WRITE 2
#define SH2_SDRAM_RECOVERY 2
#endif

// The recompiler's RAM (sh2config.h SH2_JIT_RAM): 1 << SH2_JIT_RAM_BITS bytes from SH2_JIT_RAM_BASE,
// mirrored over the 1 << SH2_JIT_RAM_AREA bytes there. Area 3 where a machine doesn't say otherwise.
#ifndef SH2_JIT_RAM_BASE
#define SH2_JIT_RAM_BASE 0x06000000u
#define SH2_JIT_RAM_AREA 25
#elif defined(SH2_JIT_RAM_STORES)
#error "SH2_JIT_RAM_STORES is for a RAM in area 3"
#endif
// (Those stores count a synchronous DRAM's clocks, and the bus's idle cycles.)
#if defined(SH2_JIT_RAM_STORES) && (defined(SH2_RAM_SYNCHRONOUS) || defined(SH2_BUS_IDLES))
#error "SH2_JIT_RAM_STORES is for a synchronous DRAM"
#endif
#define SH2_JIT_RAM_MASK ((1u << SH2_JIT_RAM_BITS) - 1)
#define SH2_JIT_IN_RAM(A) (((A) & 0x07FFFFFF & ~SH2_JIT_RAM_MASK) == SH2_JIT_RAM_BASE)
#define SH2_JIT_RAM_AT(A) (((A) >> SH2_JIT_RAM_AREA) == (SH2_JIT_RAM_BASE >> SH2_JIT_RAM_AREA))  // (all 32 bits)

// Code that nothing but the machine changes, which then calls sh2CodeChanged() (A: the whole address):
// compiled as it stands, in Fast too.
#ifndef SH2_CODE_STILL
#define SH2_CODE_STILL(A) false
#endif
// Whether the code map keeps count of the code there: the RAM's, but where a machine doesn't report its
// own writes to it. (It leaves the RAM out of SH2_CODE, too.)
#ifndef SH2_JIT_KEPT
#define SH2_JIT_KEPT(A) SH2_JIT_IN_RAM(A)
#endif
#ifdef SH2_RAM_CACHED_PAGE
#define SH2_RAM_CACHED(A) ((((A) & SH2_JIT_RAM_MASK) >> 8) == SH2_RAM_CACHED_PAGE)
#else
#define SH2_RAM_CACHED(A) false
#endif

// Turbo keeps count of the code it compiled from other memory too, where sh2config.h names it: SH2_CODE_PLACE(A) (A:
// the low 27 bits) is 1 to SH2_CODE_PLACES in memory of up to the RAM's size at a multiple of it, whose every
// write calls sh2CodeWriteAt() (or that has none), and 0 elsewhere. sh2CodeOff(): an address's place in the maps.
#ifndef SH2_CODE_PLACE
#define SH2_CODE_PLACE(A) 0u
#define SH2_CODE_PLACES 0
#endif
#define SH2_CODE_SPAN ((SH2_CODE_PLACES + 1u) << SH2_JIT_RAM_BITS)
static INLINE uint32_t sh2CodeOff(uint32_t A)
{
	return (uint32_t) SH2_CODE_PLACE(A & 0x07FFFFFF) << SH2_JIT_RAM_BITS | (A & SH2_JIT_RAM_MASK);
}

// Where the recompiler's code came from in its RAM (a byte per word, nonzero where a
// compiled block took its instructions), so a write there drops the code; and, by 256 bytes, how
// often code an SH-2 wrote over has run again changed (code that changes itself is compiled to
// compare its instructions with memory as it runs instead).
extern uint8_t sh2CodeMap[SH2_CODE_SPAN >> 1];
extern uint8_t sh2CodeMapAll[((SH2_JIT_RAM_MASK + 1) >> 1) + 1];  // (Turbo's, every word marked)
extern uint8_t sh2CodeSmc[SH2_CODE_SPAN >> 8];
enum { SH2_CODE_SMC = 3 };
extern void (*sh2CodeDrop)(void);
void sh2CodeChanged(void);
void sh2CodeLoaded(const uint16_t* before, const uint16_t* now);
void sh2CodeLoadedAt(uint32_t A, const uint16_t* before, const uint16_t* now);  // (the same for the place at A)
void sh2CodeWritten(uint32_t A, unsigned size);
// Turbo, where play has to go on from a save as from loading it (at that save, and at every load): code that changes
// itself is counted from none again.
void sh2CodeReplay(void);
void sh2CodeHit(uint32_t A, unsigned size);
void sh2CodeWrittenAt(uint32_t off, unsigned size, bool cpu);  // (off: sh2CodeOff())
// The line holding A dropped from both SH-2s' caches, for a write that doesn't come from either.
void sh2Purge(uint32_t A);
// A write to RAM the SH-2s may run from (the machine calls these): the lines noted in its cache set go for both SH-2s when they may be the one
// written (sh2.h ic_ok, ic_way; compared by the offset in the RAM).
extern uint32_t* sh2IcOk[2];
extern uint16_t* sh2IcK[2];
extern uint32_t (*sh2IcWay[2])[4];
extern uint8_t sh2IcLines[(SH2_JIT_RAM_MASK + 1) >> 4];  // nonzero where a line with this offset may be noted
extern uint16_t sh2IcArea[1024];
static INLINE void sh2IcWrite(uint32_t A)
{
	if (LIKELY(!sh2IcLines[(A & SH2_JIT_RAM_MASK) >> 4])) {
		return;
	}
	sh2IcLines[(A & SH2_JIT_RAM_MASK) >> 4] = 0;
	const unsigned s = (A >> 4) & 0x3F;
	for (unsigned c = 0; c < 2; c++) {
		if (!((sh2IcOk[c][s] ^ A) & SH2_JIT_RAM_MASK & ~15u)) {
			sh2IcOk[c][s] = 1;
			sh2IcK[c][s] = 0;
		}
		uint32_t* const w = sh2IcWay[c][s];
		for (unsigned k = 0; k < 4; k++) {
			if (!((w[k] ^ A) & SH2_JIT_RAM_MASK & ~15u)) {
				w[k] = 1;
			}
		}
	}
}
// The same for code taken from a cache's data array (area 6, read directly): by line (way * 64 +
// entry) for each SH-2, the words compiled code came from (bit n: the word at 2n; some may stay set
// after their code has gone), and for a write the words it changes (SH2_LINE_WORDS: size bytes at A).
extern uint8_t sh2CacheCode[2][256];
void sh2CacheCodeWritten(unsigned which, unsigned line, unsigned words);
#define SH2_LINE_WORDS(A, size) ((2u << ((((A) + (size) - 1) >> 1) & 7)) - (1u << (((A) >> 1) & 7)))
static INLINE void sh2CacheWrite(unsigned which, unsigned way, unsigned entry, unsigned words)
{
	if (UNLIKELY(sh2CacheCode[which][way << 6 | entry] & words)) {
		sh2CacheCodeWritten(which, way << 6 | entry, words);
	}
}
static INLINE void sh2CodeWrite(uint32_t A, unsigned size)
{
	sh2IcWrite(A);
	if (UNLIKELY(sh2CodeMap[(A & SH2_JIT_RAM_MASK) >> 1] | sh2CodeMap[((A + size - 1) & SH2_JIT_RAM_MASK) >> 1])) {
		sh2CodeWritten(A, size);
	}
}
static INLINE void sh2CodeWriteCpu(uint32_t A, unsigned size)
{
	sh2IcWrite(A);
	if (UNLIKELY(sh2CodeMap[(A & SH2_JIT_RAM_MASK) >> 1] | sh2CodeMap[((A + size - 1) & SH2_JIT_RAM_MASK) >> 1])) {
		sh2CodeHit(A, size);
	}
}
// The same for memory at a place of its own (SH2_CODE_PLACE), A its whole address; cpu: written by an SH-2.
static INLINE void sh2CodeWriteAt(uint32_t A, unsigned size, bool cpu)
{
	sh2IcWrite(A);
	const uint32_t off = sh2CodeOff(A);
	if (UNLIKELY(sh2CodeMap[off >> 1] | sh2CodeMap[(off + size - 1) >> 1])) {
		sh2CodeWrittenAt(off, size, cpu);
	}
}

#endif
