/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The SH-2 recompiler's shared front end: the code map, the entries, links, kept blocks and the run
 * loop's way into native code. Each architecture's backend (sh2jit/<arch>/backend.c) compiles.
 *
 * A block is compiled for one CPU's state at a step boundary (PC, Pipe_ID, Pipe_IF) and does, instruction by instruction, what the interpreter (sh2_ops.inc) does,
 * and between instructions what the run loop does (sh2RunSlice: the DMA timing kludge, the slave
 * catching up, the bus time, the next event), so the results are the interpreter's. It leaves the
 * moment the interpreter's next step would differ from the compiled one: the other CPU's turn, an
 * event due, the timers due, a pending exception or interrupt (Pipe_ID's exception bits), or code
 * that changed (each fetched word is compared with the compiled one). The CPU's state stays in
 * registers between the points where something else could change it (memory accesses, the other
 * CPU's turn), PC and the pipeline only being written at exits; reads and writes go through the
 * interpreter's own MemRead/MemWrite.
 *
 * Supported so far: moves, loads and stores through registers, PC-relative loads, the common ALU,
 * compare and shift instructions, BF/BT, and BRA with an ALU or load/store instruction in its delay
 * slot. Anything else ends the block and runs in the interpreter. */
#include "sh2jit-internal.h"
#include "codemem.h"

bool sh2JitOn;

// ---- Code written over (sh2.h)

uint8_t sh2CodeMap[SH2_CODE_SPAN >> 1];
uint8_t sh2CodeMapAll[((SH2_JIT_RAM_MASK + 1) >> 1) + 1];
uint8_t sh2CodeSmc[SH2_CODE_SPAN >> 8];
void (*sh2CodeDrop)(void);
void (*sh2CodeKill)(uint32_t off, unsigned size, bool cpu);

// No compiled code in the RAM. (Turbo: but for the page each CPU reads through its own cache, whose words
// stay marked, so compiled writes there go the long way without looking for it.)
static void codeMapClear(void)
{
	memset(sh2CodeMap, 0, sizeof(sh2CodeMap));
#ifdef SH2_RAM_CACHED_PAGE
	if (Lean) {
		memset(&sh2CodeMap[SH2_RAM_CACHED_PAGE << 7], 0xFF, 0x80);
	}
#endif
}

void sh2CodeChanged(void)
{
	codeMapClear();
	if (sh2CodeDrop) {
		sh2CodeDrop();
	}
}

// A state loaded: compiled code over RAM words it changed goes, as for a write; the rest stays.
void sh2CodeLoaded(const uint16_t* before, const uint16_t* now)
{
	sh2CodeLoadedAt(SH2_JIT_RAM_BASE, before, now);
}

void sh2CodeLoadedAt(uint32_t A, const uint16_t* before, const uint16_t* now)
{
	if (!sh2CodeKill) {
		sh2CodeChanged();
		return;
	}
	const uint8_t* const map = &sh2CodeMap[sh2CodeOff(A) >> 1];
	for (uint32_t i = 0; i < (SH2_JIT_RAM_MASK + 1) >> 1; i++) {
		if (map[i] && before[i] != now[i]) {
			sh2CodeKill(sh2CodeOff(A) | i << 1, 2, false);
		}
	}
}

void sh2CodeWrittenAt(uint32_t off, unsigned size, bool cpu)
{
	if (sh2CodeKill) {
		sh2CodeKill(off, size, cpu);
	} else {
		sh2CodeChanged();
	}
}

void sh2CodeWritten(uint32_t A, unsigned size)
{
	if (sh2CodeKill) {
		sh2CodeKill(A & SH2_JIT_RAM_MASK, size, false);
	} else {
		sh2CodeChanged();
	}
}

uint8_t sh2CacheCode[2][256];
static void (*CacheKill)(unsigned which, unsigned line, unsigned words);
static bool CodeRewritten;  // an SH-2 wrote over compiled code since the last sh2CodeReplay()

void sh2CacheCodeWritten(unsigned which, unsigned line, unsigned words)
{
	if (CacheKill) {
		CacheKill(which, line, words);
	}
}

void sh2CodeHit(uint32_t A, unsigned size)
{
	if (sh2CodeKill) {
		sh2CodeKill(A & SH2_JIT_RAM_MASK, size, true);
	} else {
		sh2CodeChanged();
	}
}
#if SH2JIT_NATIVE

struct Entry Table[2][1u << TABLE_BITS];
static struct Sh2Jump Jumps[2][1u << JUMP_BITS];

jitins* CodeBlocks;
// Balanced and Fast: the master's turn in cycles before the slave catches up (sh2.c runTurns); 0 in Exact
int32_t Turn;
// Turbo: compiled code without the write-back, fetch and multiplier timing, and with the turn's
// limit looked at only where a block ends.
bool Lean;
// Balanced: instruction fetches go through the cache (sh2.c FetchLine). The code looks up a line
// where it starts on it (sh2.h ic_ok: a lookup that would change nothing), or calls sh2JitFetch.
bool Ic;

jitins* Code;
jitins* CodeNext;   // the current chunk's hot (main path) part
jitins* HotEnd;
jitins* ColdNext;   // its cold (out-of-line) part
jitins* ColdEnd;

void chunkAt(jitins* base)
{
	CodeNext = base;
	HotEnd = base + CHUNK_UNITS / 2;
	ColdNext = HotEnd;
	ColdEnd = base + CHUNK_UNITS;
}

// Room for another block here, or in the next chunk (false: the buffer is full).
static bool blocksRoom(void);
bool chunkRoom(bool move)
{
	if (!blocksRoom()) {
		return false;
	}
	if (CodeNext + (64u << 10) / sizeof(jitins) <= HotEnd && ColdNext + (128u << 10) / sizeof(jitins) <= ColdEnd) {
		return true;
	}
	if (ColdEnd + CHUNK_UNITS > Code + CODE_SIZE / sizeof(jitins)) {
		return false;
	}
	if (move) {
		chunkAt(ColdEnd);
	}
	return true;
}
const int32_t* NextEvent;
const uint8_t* Decode;
uint64_t StatBlocks, StatRuns, StatInstrs, StatFlushes, StatBytes, StatHotBytes, StatDrops;
uint64_t Stats[2][ST__COUNT];
// With ARQ_SAT_JITSTATS: the steps left to the interpreter, by op (Pipe_ID's top byte).
static uint64_t InterpOps[256];
bool WantStats;
// Compiled once a state has come up this often (ARQ_SAT_JITHOT).
static uint16_t Threshold;



static const struct Sh2* WordCpu;  // the CPU whose memory code is read from

// Turbo: whether the slave can go on in the block it left (jit_again), its state being as it was then. Every way
// back to it asks this first: where it checks the time would else depend on what had been compiled before, and a
// state loaded would play on differently.
static bool placeKept(struct Sh2* c)
{
	if (!c->jit_again || (c->jit_drop && !dropStands(c, c->jit_again)) || c->timestamp != c->jit_again_ts || c->PC != c->jit_again_pc || c->Pipe_ID != c->jit_again_id || c->Pipe_IF != c->jit_again_if) {
		return false;
	}
	c->jit_back = c->jit_again;
	c->jit_again = NULL;
	WordCpu = c;
	return true;
}

#if SH2JIT_A64
#define FAST (!Lean && SH2_MODE == SH2_MODE_FAST)

// Fast: the same for either CPU, back in C for an event, a timer or the other's turn. What it does there is the
// same in the block it left as in one compiled from where it is, which there would be for nearly every
// instruction: the copies crowd the caches. (Not with an exception pending: the block takes it that there's none.)
static bool fastPlaceKept(struct Sh2* c)
{
	void* const at = c->jit_again;
	c->jit_again = NULL;
	if (!at || (c->jit_drop && !dropStands(c, at)) || c->EPending || (c->Pipe_ID & 0x80FF0000) || c->timestamp != c->jit_again_ts || c->PC != c->jit_again_pc || c->Pipe_ID != c->jit_again_id || c->Pipe_IF != c->jit_again_if) {
		return false;
	}
	// (The run loop's calls each run an instruction at least, and a block from its start does; the way back looks
	// at the limit first.)
	if (c == &CPU[0] ? SH7095_mem_timestamp >= *c->jit_next_event || c->timestamp >= c->jit_turn_until || c->DMA_PenaltyKludgeAccum : c->timestamp >= CPU[0].timestamp) {
		return false;
	}
	c->jit_back = at;
	WordCpu = c;
	return true;
}
#else
#define FAST false
#define fastPlaceKept(c) false
#endif

// The slave's catch-up when it has no native code to go on with (from the master's Switch stub):
// interpreter steps as the run loop does, until it catches up (0) or there's a block for its state
// (1, then into it through Dispatch), or it goes on in the one it left (2).
int SlaveCatchUp(void)
{
	struct Sh2* const s = &CPU[1];
#ifdef SH2_PARKS
	if (Lean && CPU[0].timestamp > s->timestamp && sh2SpinStays(s, CPU[0].timestamp)) {
		return 0;
	}
#endif
	while (LIKELY(CPU[0].timestamp > s->timestamp)) {
		if (UNLIKELY(s->jit_icstep)) {
			s->jit_icstep = 0;
			sh2StepCpu(s);
			continue;
		}
		if (UNLIKELY(((s->Pipe_ID >> 24) | 0x80) == 0xFF) && SH2_STORMS && sh2SlaveStorm(CPU[0].timestamp)) {
			break;
		}
		if (s->timestamp < s->FRT_WDT_NextTS) {
			if ((Lean && placeKept(s)) || (FAST && fastPlaceKept(s))) {
				return 2;
			}
			if (lookupOrCompile(s, 1, false)) {
				return 1;
			}
		}
		if (!sh2HaltSkip(s, CPU[0].timestamp)) {
			sh2StepCpu(s);
		}
	}
	return 0;
}

// The cached registers from memory, and the limits from them (after a memory access or the other
// CPU's turn).
// The limit a boundary compares the timestamp with (x25). Master: the lowest of the slave's
// timestamp + 1, the next event and the timers, or 0x80000000 when the bus time has reached the
// event or a DMA timing penalty waits (all into the Boundary stub). Slave: the lower of the master's
// timestamp and the timers.
// Links: where a block of the work RAM's code goes on to a place known when it's compiled, it
// branches straight to that place's block (its state is what the block was compiled for, as long
// as the code map hasn't dropped the code), once there is one: until then the place is looked up as
// ever, and the branch is written in when the block is compiled.
struct Link {
	jitins* site;
	uint32_t pc, pid, pif;
	int32_t next;
	uint8_t which;
	bool patched;
};
enum { LINKS = 1 << 17, LINK_HEADS = 1 << 14 };
static struct Link Links[LINKS];
static int32_t LinkHeads[LINK_HEADS];
int32_t LinkCount = -1;
static uint64_t StatLinks;

void linksReset(void)
{
	for (unsigned i = 0; i < LINK_HEADS; i++) {
		LinkHeads[i] = -1;
	}
	LinkCount = 0;
}

// The links a block added since `from` taken back (it wasn't kept: its room is used again).
void linksRollback(int32_t from)
{
	while (LinkCount > from) {
		const struct Link* l = &Links[--LinkCount];
		LinkHeads[TABLE_INDEX(l->pc) & (LINK_HEADS - 1)] = l->next;
	}
}

void linkBranch(jitins* site, const void* to)
{
	backendLink(site, to);
	StatLinks++;
}

static void linkUndo(jitins* site)
{
	backendUnlink(site);
}

// A link noted (patched: already branching to its block); false if there's no room for it.
bool linkAdd(jitins* site, unsigned which, uint32_t pc, uint32_t pid, uint32_t pif, bool patched)
{
	if (LinkCount < 0 || LinkCount >= LINKS) {
		return false;
	}
	struct Link* l = &Links[LinkCount];
	l->site = site;
	l->pc = pc;
	l->pid = pid;
	l->pif = pif;
	l->which = which;
	l->patched = patched;
	l->next = LinkHeads[TABLE_INDEX(pc) & (LINK_HEADS - 1)];
	LinkHeads[TABLE_INDEX(pc) & (LINK_HEADS - 1)] = LinkCount++;
	return true;
}

// A block was compiled: the places waiting for it branch to it.
// Where a link goes in a block: past the check of IBuffer of one entered at PC & 2 (Ic).
size_t IcEntryLen;
void* linkTarget(const struct Entry* en)
{
	return Ic && (en->pc & 2) ? (void*) ((jitins*) en->fast + IcEntryLen) : en->fast;
}

static void linksResolve(unsigned which, const struct Entry* en)
{
	if (LinkCount < 0 || !en->fast) {
		return;
	}
	for (int32_t i = LinkHeads[TABLE_INDEX(en->pc) & (LINK_HEADS - 1)]; i >= 0; i = Links[i].next) {
		struct Link* l = &Links[i];
		if (!l->patched && l->which == which && l->pc == en->pc && l->pid == en->pipe_id && l->pif == en->pipe_if) {
			linkBranch(l->site, linkTarget(en));
			l->patched = true;
		}
	}
}

// ---- Blocks kept (as the dynarecs of Yabause's forks and armGBA do): a write over a block's
// instructions takes out only that block (its entry and the links into it), and a block wanted again
// whose instructions are unchanged is taken back instead of compiled anew. Its room is reused at
// the next flush.
struct Blk {
	void* code;
	void* fast;
	uint32_t pc, pid, pif;
	uint32_t lo, hi;  // its first and last word (the code map's marks, with the marks after)
	uint32_t src;     // in SrcPool: the words lo..hi, then each mark's address and word
	uint32_t slo, shi;  // the lowest and highest of those words' offsets in the RAM
	uint8_t nmarks, which;
	bool live, noFetch;
	bool byCpu;       // taken out by an SH-2's write
	uint32_t frame;   // the one it was compiled or taken back in (FrameNo)
	int32_t next;     // the next block in its key's list
	const jitins* cold;  // its code out of line: a block's follows those of the blocks before
};
enum { BLKS = 1 << 17, BLK_HEADS = 1 << 14, SRC_POOL = 1 << 21, MEMBERS = 1 << 19, REGION_BITS = 6, REGIONS = SH2_CODE_SPAN >> REGION_BITS };
static struct Blk Blks[BLKS];
static uint32_t FrameNo;
// Fast and Turbo: the 256 bytes (as sh2CodeSmc has them) an SH-2 has written other code over, ever.
static bool SmcSeen[SH2_CODE_SPAN >> 8];
static uint32_t SmcList[SH2_CODE_SPAN >> 8], SmcCount;
static int32_t BlkCount, BlkHeads[BLK_HEADS];
static uint32_t SrcPool[SRC_POOL], SrcUsed;
// By 64 bytes of the RAM: the code-map blocks with a word there.
static struct {
	int32_t blk, next;
} Members[MEMBERS];
static int32_t MemberCount, RegionHeads[REGIONS];
// By line of a cache's data array (sh2.h sh2CacheCode): the blocks taken from it.
static int32_t CacheHeads[2][256];

// A block of code from a cache's data array (area 6), and the line of the array an address is in.
static bool blkInCache(const struct Blk* b)
{
	return (b->lo >> 29) == 6;
}

static unsigned cacheLine(uint32_t A)
{
	return ((A >> 10) & 3) << 6 | ((A >> 4) & 0x3F);
}

// Code that no write reaches, compiled as it stands: what sh2config.h names so (SH2_CODE_STILL), and Turbo's from
// the cartridge's ROM (SH2_JIT_ROM). (The machine calls sh2CodeChanged() if it changes it all the same.)
bool codeFixed(uint32_t A)
{
#ifdef SH2_JIT_ROM
	return SH2_CODE_STILL(A) || (Lean && A < 0x40000000 && (A & 0x1FFFFFFF) - SH2_JIT_ROM < SH2_JIT_ROM_SIZE);
#else
	(void) A;
	return SH2_CODE_STILL(A);
#endif
}

// Whether the words from A to A + n are ones compiled code can take as they are: a write over them takes it out,
// or there's none.
bool codeKnown(uint32_t A, uint32_t n)
{
	return (codeKept(A) && codeKept(A + n) && !smcNear(A, n)) || (codeFixed(A) && codeFixed(A + n));
}

// The same of a literal, read in no more time than the ROM's in the cache.
bool literalKnown(uint32_t L)
{
	return (SH2_JIT_RAM_AT(L) && !SH2_RAM_CACHED(L) && !smcNear(L, 4)) || (L < 0x20000000 && codeFixed(L) && codeFixed(L + 2));
}

static void cacheWord(unsigned which, uint32_t a)
{
	sh2CacheCode[which][cacheLine(a)] |= 1u << ((a >> 1) & 7);
}


#define BLK_HASH(which, pc) ((TABLE_INDEX(pc) ^ ((which) << 13)) & (BLK_HEADS - 1))

void blocksReset(void)
{
	BlkCount = 0;
	SrcUsed = 0;
	MemberCount = 0;
	for (unsigned i = 0; i < BLK_HEADS; i++) {
		BlkHeads[i] = -1;
	}
	for (unsigned i = 0; i < REGIONS; i++) {
		RegionHeads[i] = -1;
	}
	for (unsigned w = 0; w < 2; w++) {
		for (unsigned i = 0; i < 256; i++) {
			CacheHeads[w][i] = -1;
		}
	}
	memset(sh2CacheCode, 0, sizeof(sh2CacheCode));
}

static bool blocksRoom(void)
{
	return BlkCount < BLKS && SrcUsed + 8 * BLOCK_MAX + 32 <= SRC_POOL && MemberCount + 2 * BLOCK_MAX + 16 <= MEMBERS && LinkCount + 4 * BLOCK_MAX <= LINKS;
}

static void tablesClear(void)
{
	memset(Table, 0, sizeof(Table));
	for (unsigned i = 0; i < 1u << JUMP_BITS; i++) {
		Jumps[0][i].at = Jumps[1][i].at = JUMP_NONE(i);
	}
}

static uint32_t blkMark(const struct Blk* b, unsigned i)
{
	return SrcPool[b->src + ((b->hi - b->lo) >> 1) + 1 + 2 * i];
}

// The code map counts the live blocks that use a word (from 255 on, for good).
static void blkCountWord(uint32_t a, int d)
{
	uint8_t* const n = &sh2CodeMap[sh2CodeOff(a) >> 1];
	if (*n != 255 && (d > 0 || *n)) {
		*n += d;
	}
}

static void blkCount(const struct Blk* b, int d)
{
	if (blkInCache(b)) {
		// (A cache's words are cleared where a write finds them gone: cacheKill.)
		for (uint32_t a = b->lo; d > 0 && a <= b->hi; a += 2) {
			cacheWord(b->which, a);
		}
		for (unsigned i = 0; d > 0 && i < b->nmarks; i++) {
			cacheWord(b->which, blkMark(b, i));
		}
		return;
	}
	for (uint32_t a = b->lo; !codeFixed(b->lo) && a <= b->hi; a += 2) {
		blkCountWord(a, d);
	}
	for (unsigned i = 0; i < b->nmarks; i++) {
		blkCountWord(blkMark(b, i), d);
	}
}

// Whether a word of the RAM (its offset) is one the block was compiled from.
static bool blkUses(const struct Blk* b, uint32_t off)
{
	if (off < b->slo || off > b->shi) {
		return false;
	}
	if (!codeFixed(b->lo) && !((off ^ sh2CodeOff(b->lo)) >> SH2_JIT_RAM_BITS) && ((off - b->lo) & SH2_JIT_RAM_MASK) <= ((b->hi - b->lo) & SH2_JIT_RAM_MASK)) {
		return true;
	}
	for (unsigned i = 0; i < b->nmarks; i++) {
		if (((sh2CodeOff(blkMark(b, i)) ^ off) & ~1u) == 0) {
			return true;
		}
	}
	return false;
}

static void blkJoin(int32_t id, uint32_t a)
{
	int32_t* const head = blkInCache(&Blks[id]) ? &CacheHeads[Blks[id].which][cacheLine(a)] : &RegionHeads[sh2CodeOff(a) >> REGION_BITS];
	if (*head < 0 || Members[*head].blk != id) {
		Members[MemberCount].blk = id;
		Members[MemberCount].next = *head;
		*head = MemberCount++;
	}
}

void blockKeep(unsigned which, const struct Sh2* c, uint32_t lo, uint32_t hi, const uint32_t* marks, unsigned nmarks, bool noFetch, void* code, void* fast)
{
	// (The ROM's words need no marks.)
	uint32_t kept[2 * BLOCK_MAX + 8];
	unsigned n = 0;
	for (unsigned i = 0; i < nmarks; i++) {
		if (!codeFixed(marks[i])) {
			kept[n++] = marks[i];
		}
	}
	marks = kept;
	nmarks = n;
	const bool fixed = codeFixed(lo);
	const int32_t id = BlkCount++;
	struct Blk* b = &Blks[id];
	b->code = code;
	b->fast = fast;
	b->cold = ColdNext;
	b->pc = c->PC;
	b->pid = c->Pipe_ID;
	b->pif = c->Pipe_IF;
	b->lo = lo;
	b->hi = hi;
	b->src = SrcUsed;
	b->slo = sh2CodeOff(lo) & ~1u;
	b->shi = sh2CodeOff(hi) & ~1u;
	if (fixed) {
		b->slo = SH2_CODE_SPAN - 2;
		b->shi = 0;
	} else if (b->shi < b->slo) {
		b->slo = 0;
		b->shi = SH2_CODE_SPAN - 2;
	}
	for (unsigned i = 0; i < nmarks; i++) {
		b->slo = MIN(b->slo, sh2CodeOff(marks[i]) & ~1u);
		b->shi = MAX(b->shi, sh2CodeOff(marks[i]) & ~1u);
	}
	b->nmarks = nmarks;
	b->which = which;
	b->live = true;
	b->noFetch = noFetch;
	b->byCpu = false;
	b->frame = FrameNo;
	for (uint32_t a = lo; a <= hi; a += 2) {
		SrcPool[SrcUsed++] = wordAt(a);
	}
	for (unsigned i = 0; i < nmarks; i++) {
		SrcPool[SrcUsed++] = marks[i];
		SrcPool[SrcUsed++] = wordAt(marks[i]);
	}
	b->next = BlkHeads[BLK_HASH(which, b->pc)];
	BlkHeads[BLK_HASH(which, b->pc)] = id;
	if (noFetch) {
		// (With the word past the last instruction, a delay slot or what the end's state carries.)
		for (uint32_t a = lo; !fixed && a <= hi; a += 2) {
			blkJoin(id, a);
		}
		for (unsigned i = 0; i < nmarks; i++) {
			blkJoin(id, marks[i]);
		}
		blkCount(b, 1);
	}
}

static void blkKill(struct Blk* b, bool cpu)
{
	b->live = false;
	// (Fast and Turbo count what this frame ran alone: a CPU that has just loaded a state has no other blocks.)
	b->byCpu = cpu && (!STEADY || b->frame == FrameNo);
	struct Entry* en = &Table[b->which][TABLE_INDEX(b->pc)];
	if (en->code == b->code) {
		en->code = NULL;
		en->fast = NULL;
		en->seen = 0;
		en->tried = false;
	}
	struct Sh2Jump* jump = &Jumps[b->which][JUMP_INDEX(b->pc - 4)];
	if (jump->at == b->pc - 4) {
		jump->at = JUMP_NONE(jump - Jumps[b->which]);
	}
	for (int32_t i = LinkHeads[TABLE_INDEX(b->pc) & (LINK_HEADS - 1)]; i >= 0; i = Links[i].next) {
		struct Link* l = &Links[i];
		if (l->patched && l->which == b->which && l->pc == b->pc && l->pid == b->pid && l->pif == b->pif) {
			linkUndo(l->site);
			l->patched = false;
		}
	}
}

// The code map's: a write over words blocks were compiled from (before it's made).
static void codeKill(uint32_t off, unsigned size, bool cpu)
{
	const uint32_t w0 = off & ~1u, w1 = ((off & ~SH2_JIT_RAM_MASK) | ((off + size - 1) & SH2_JIT_RAM_MASK)) & ~1u;
	bool any = false;
	for (uint32_t r = w0 >> REGION_BITS; r <= w1 >> REGION_BITS; r++) {
		for (int32_t m = RegionHeads[r]; m >= 0; m = Members[m].next) {
			struct Blk* b = &Blks[Members[m].blk];
			if (b->live && (blkUses(b, w0) || blkUses(b, w1))) {
				CodeRewritten |= cpu;
				blkKill(b, cpu);
				blkCount(b, -1);
				any = true;
			}
		}
	}
	if (any) {
		CPU[0].jit_drop = CPU[1].jit_drop = 1;
		StatDrops++;
	}
}

// A jump to `target` that found no block: the state there written, and if there's a block for it, in its
// place for the next one.
void jumpSeen(struct Sh2* c, uint32_t target)
{
	const uint16_t w = sh2JitFetchWord(c, target);
	c->PC = target + 4;
	c->Pipe_ID = w | (uint32_t) Decode[w] << 24;
	c->Pipe_IF = sh2JitFetchWord(c, target + 2);
	if (Jumps[c->which][JUMP_INDEX(target)].at == target) {
		return; // (In its place: only the limit was reached.)
	}
	const struct Entry* en = &Table[c->which][TABLE_INDEX(c->PC)];
	if (en->fast && en->pc == c->PC && en->pipe_id == c->Pipe_ID && en->pipe_if == c->Pipe_IF && (codeKept(target) || codeFixed(target)) && noFetchAt(target)) {
		Jumps[c->which][JUMP_INDEX(target)] = (struct Sh2Jump) { target, en->fast };
	}
}

// Whether the code map keeps count of the code at A: the RAM's, and Turbo's from sh2config.h's other places.
bool codeKept(uint32_t A)
{
	return SH2_JIT_KEPT(A) || (Lean && (A >> 29) <= 1 && SH2_CODE_PLACE(A & 0x07FFFFFF));
}

// Whether a block from A0 is compiled without comparing its instructions with memory as it runs.
bool noFetchAt(uint32_t A0)
{
	// (Code an SH-2 keeps writing over gets the compare back; a cache's array has no compare.)
	return (codeKept(A0) && !smcNear(A0, BLOCK_MAX * 2 + 8)) || (codeFixed(A0) && codeFixed(A0 + BLOCK_MAX * 2 + 8)) || (A0 >> 29) == 6;
}

// The words of a line of a cache's data array (as sh2.h sh2CacheCode) that a block taken from it uses.
static unsigned blkLineWords(const struct Blk* b, unsigned line)
{
	unsigned words = 0;
	for (uint32_t a = b->lo; a <= b->hi; a += 2) {
		words |= cacheLine(a) == line ? 1u << ((a >> 1) & 7) : 0;
	}
	for (unsigned i = 0; i < b->nmarks; i++) {
		const uint32_t a = blkMark(b, i);
		words |= cacheLine(a) == line ? 1u << ((a >> 1) & 7) : 0;
	}
	return words;
}

// A write to words of a line of a cache's data array: the blocks taken from them go, and the line
// keeps the words of the rest.
static void cacheKill(unsigned which, unsigned line, unsigned words)
{
	bool any = false;
	unsigned left = 0;
	for (int32_t m = CacheHeads[which][line]; m >= 0; m = Members[m].next) {
		struct Blk* b = &Blks[Members[m].blk];
		const unsigned uses = b->live ? blkLineWords(b, line) : 0;
		if (uses & words) {
			blkKill(b, false);
			any = true;
		} else {
			left |= uses;
		}
	}
	sh2CacheCode[which][line] = (uint8_t) left;
	if (any) {
		CPU[0].jit_drop = CPU[1].jit_drop = 1;
		StatDrops++;
	}
}

// Fast and Turbo, compiled code written over (jit_drop): whether the block with its code at `at` still stands, the
// CPU going on in it then. Asked as soon as it's back in its code, before anything looks at jit_drop: a write over
// other blocks, which a CPU that has just loaded a state wouldn't have, changes nothing then.
bool dropStands(struct Sh2* c, const void* at)
{
	int32_t lo = 0, hi = BlkCount;
	const bool cold = (size_t) ((const jitins*) at - CodeBlocks) % CHUNK_UNITS >= CHUNK_UNITS / 2;
	while (lo < hi) {
		const int32_t mid = (lo + hi) / 2;
		if ((cold ? (const void*) Blks[mid].cold : (const void*) Blks[mid].code) <= at) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	if (!lo || !Blks[lo - 1].live) {
		return false;
	}
	c->jit_drop = 0;
	return true;
}

// The blocks noFetchAt() would have asked about these 256 bytes for go. (All of those compiled without the compare.)
static bool smcDrop(uint32_t r)
{
	const uint32_t from = r << 8 >= BLOCK_MAX * 2 + 8 ? (r << 8) - (BLOCK_MAX * 2 + 8) : 0;
	bool any = false;
	for (uint32_t g = from >> REGION_BITS; g <= ((r << 8) + 255) >> REGION_BITS; g++) {
		for (int32_t m = RegionHeads[g]; m >= 0; m = Members[m].next) {
			struct Blk* const b = &Blks[Members[m].blk];
			const uint32_t lo = sh2CodeOff(b->lo);
			if (b->live && !codeFixed(b->lo) && lo >> 8 <= r && (lo + BLOCK_MAX * 2 + 8) >> 8 >= r) {
				blkKill(b, false);
				blkCount(b, -1);
				any = true;
			}
		}
	}
	return any;
}

// An SH-2 wrote other instructions over a block and they run: code that changes itself, by 256 bytes
// as sh2CodeSmc counts it.
static void smcAdd(uint32_t at)
{
	const uint32_t r = sh2CodeOff(at) >> 8;
	sh2CodeSmc[r] += sh2CodeSmc[r] < 255;
	if (!STEADY) {
		return;
	}
	if (!SmcSeen[r]) {
		SmcSeen[r] = true;
		SmcList[SmcCount++] = r;
	}
	// (The blocks from before would go on without the compare, and only a CPU that had been running has them.)
	if (sh2CodeSmc[r] == SH2_CODE_SMC && smcDrop(r)) {
		CPU[0].jit_drop = CPU[1].jit_drop = 1;
	}
}

// (The code that compares its instructions with memory as it runs takes other times than the rest, and what a page
// has counted isn't in the states. The compiled code itself stays, to be found again.)
void sh2CodeReplay(void)
{
	if (!STEADY) {
		return;
	}
	FrameNo++;
	// (Where code changes itself each frame starts without blocks, as it would after a state is loaded.)
	for (uint32_t i = 0; i < SmcCount; i++) {
		smcDrop(SmcList[i]);
	}
	if (!CodeRewritten) {
		return;
	}
	CodeRewritten = false;
	memset(sh2CodeSmc, 0, sizeof(sh2CodeSmc));
	for (int32_t i = 0; i < BlkCount; i++) {
		struct Blk* const b = &Blks[i];
		if (b->live && !b->noFetch && codeKept(b->lo)) {
			blkKill(b, false);
		}
		b->byCpu = false;
	}
}

// Whether memory still has the block's instructions; if not, *at: near the first that differs.
static bool blkSame(const struct Blk* b, uint32_t* at)
{
	const uint32_t* src = &SrcPool[b->src];
	bool same = true;
	for (uint32_t a = b->lo; same && a <= b->hi; a += 2) {
		same = *src++ == wordAt(a);
	}
	*at = b->lo;
	for (unsigned k = 0; same && k < b->nmarks; k++, src += 2) {
		same = src[1] == wordAt(src[0]);
		*at = same || !codeFixed(*at) ? *at : src[0];
	}
	return same;
}

// A kept block for this CPU's state whose instructions are unchanged (NULL: none).
static void* blockAgain(const struct Sh2* c, unsigned which, void** fast)
{
	uint32_t at;
	// (Counted first in Fast and Turbo: an older block that fits again would hide it.)
	for (int32_t i = STEADY ? BlkHeads[BLK_HASH(which, c->PC)] : -1; i >= 0; i = Blks[i].next) {
		struct Blk* b = &Blks[i];
		if (b->byCpu && b->which == which && b->pc == c->PC && b->pid == c->Pipe_ID && b->pif == c->Pipe_IF && !blkSame(b, &at)) {
			b->byCpu = false;
			smcAdd(at);
		}
	}
	for (int32_t i = BlkHeads[BLK_HASH(which, c->PC)]; i >= 0; i = Blks[i].next) {
		struct Blk* b = &Blks[i];
		if (b->which != which || b->pc != c->PC || b->pid != c->Pipe_ID || b->pif != c->Pipe_IF || b->noFetch != noFetchAt(b->lo)) {
			continue;
		}
		if (!blkSame(b, &at)) {
			if (b->byCpu) {
				b->byCpu = false;
				smcAdd(at);
			}
			continue;
		}
		if (!b->live && b->noFetch) {
			blkCount(b, 1);
		}
		b->live = true;
		b->frame = FrameNo;
		*fast = b->fast;
		return b->code;
	}
	return NULL;
}

// The code map's: a write over compiled code. No block is found again, and a running one leaves at
// its next boundary (Turbo: where it next looks at its limit); the code's room is reused at the
// next flush.
static void dropCode(void)
{
	tablesClear();
	linksReset();
	blocksReset();
	CPU[0].jit_drop = CPU[1].jit_drop = 1;
	StatDrops++;
}

void sh2JitInit(const int32_t* next_event_ts)
{
	NextEvent = next_event_ts;
	Decode = sh2DecodeTab();
	if (!Code) {
		Code = backendCodeAlloc(CODE_SIZE);
		if (!Code) {
			sh2JitOn = false;
			return;
		}
	}
	Turn = SH2_TURN();
	Lean = SH2_MODE == SH2_MODE_TURBO;
	// Fast's and Turbo's blocks don't time quite like the interpreter: compiled on first sight, a loaded state
	// runs the same.
	Threshold = STEADY ? 1 : 2;
	Ic = SH2_MODE == SH2_MODE_BALANCED;
	sh2CodeDrop = dropCode;
	sh2CodeKill = codeKill;
	CacheKill = cacheKill;
	codeMapClear();
	memset(sh2CodeMapAll, 0xFF, sizeof(sh2CodeMapAll));
	memset(sh2CodeSmc, 0, sizeof(sh2CodeSmc));
	backendStubs();
	chunkAt(CodeBlocks);
	tablesClear();
	linksReset();
	blocksReset();
	for (unsigned w = 0; w < 2; w++) {
		CPU[w].jit_table = Table[w];
		CPU[w].jit_jumps = Jumps[w];
		CPU[w].jit_resume = NULL;
		CPU[w].jit_again = NULL;
		CPU[w].jit_mem_ts = &SH7095_mem_timestamp;
		CPU[w].jit_next_event = NextEvent;
		CPU[w].jit_held = 0;
	}
	// On by default; ARQ_SAT_JIT=0 leaves the SH-2s to the interpreter.
	sh2JitOn = !getenv("ARQ_SAT_JIT") || atoi(getenv("ARQ_SAT_JIT"));
	WantStats = getenv("ARQ_SAT_JITSTATS") != NULL;
	if (getenv("ARQ_SAT_JITHOT")) {
		Threshold = atoi(getenv("ARQ_SAT_JITHOT"));
	}
}

void sh2JitPrintStats(void)
{
	static const char* const names[ST__COUNT] = { "instructions", "other CPU's turn", "exit event", "exit timers", "exit pipeline", "chained", "exit block end" };
	for (unsigned w = 0; w < 2; w++) {
		printf("%s:", w ? "slave" : "master");
		for (unsigned i = 0; i < ST__COUNT; i++) {
			printf(" %s %llu", names[i], (unsigned long long) Stats[w][i]);
		}
		printf("\n");
	}
	{
		unsigned order[256];
		for (unsigned i = 0; i < 256; i++) {
			order[i] = i;
		}
		for (unsigned i = 0; i < 256; i++) {
			for (unsigned j = i + 1; j < 256; j++) {
				if (InterpOps[order[j]] > InterpOps[order[i]]) {
					unsigned t = order[i];
					order[i] = order[j];
					order[j] = t;
				}
			}
		}
		printf("interpreted by op:");
		for (unsigned i = 0; i < 24 && InterpOps[order[i]]; i++) {
			printf(" %02x:%llu", order[i], (unsigned long long) InterpOps[order[i]]);
		}
		printf("\n");
	}
	printf("links: %llu\n", (unsigned long long) StatLinks);
	printf("code: %llu drops, %llu flushes, %llu bytes compiled, %.0f bytes per instruction (%.0f in line)\n", (unsigned long long) StatDrops, (unsigned long long) StatFlushes, (unsigned long long) StatBytes, StatInstrs ? (double) StatBytes / StatInstrs : 0.0,
		StatInstrs ? (double) StatHotBytes / StatInstrs : 0.0);
}

void sh2JitEnable(bool on)
{
	sh2JitOn = on && Code;
}

void sh2JitCodeRange(uintptr_t* start, uintptr_t* blocks, uintptr_t* end)
{
	*start = (uintptr_t) Code;
	*blocks = (uintptr_t) CodeBlocks;
	*end = (uintptr_t) (Code + CODE_SIZE / sizeof(jitins));
}

void sh2JitStats(uint64_t* blocks, uint64_t* runs, uint64_t* instrs)
{
	*blocks = StatBlocks;
	*runs = StatRuns;
	*instrs = StatInstrs;
}

bool smcNear(uint32_t A, uint32_t n)
{
	for (uint32_t r = sh2CodeOff(A) >> 8; r <= sh2CodeOff(A + n) >> 8; r++) {
		if (sh2CodeSmc[r] >= SH2_CODE_SMC) {
			return true;
		}
	}
	return false;
}

// The CPU a block is looked up or compiled for: whose cache array area 6 is.

// The host address of the instruction word at A (compilable) for CPU which. (In a cache's data array
// the two words of each 32 bits are the other way round, sh2.c lineIndex.)
uintptr_t wordHost(unsigned which, uint32_t A)
{
	if (UNLIKELY((A >> 29) == 6)) {
		return (uintptr_t) &CPU[which].Cache[(A >> 4) & 0x3F].Data[(A >> 10) & 3][(A & 0xE) ^ 2];
	}
	return SH2_FETCH_MAP(&CPU[which], A) + A;
}

uint16_t wordAt(uint32_t A)
{
	const uint16_t w = *(const uint16_t*) wordHost(WordCpu->which, A);
	return (A >> 29) == 6 ? SH2_FETCH_ARRAY(WordCpu, A, w) : w;
}

// Code from plain memory (sh2config.h SH2_CODE, read through SH2_FETCH_MAP), cached or
// cache-through; and without the instruction cache, its data array's first 4 KiB in area 6 (as RAM
// in two-way mode).
bool compilableAddr(uint32_t A)
{
	if ((A >> 29) == 6) {
		return !Ic && A < 0xC0001000;
	}
	if ((A >> 29) > (Ic ? 0 : 1)) {
		return false;
	}
	return SH2_CODE(A & 0x07FFFFFF);
}

// Ic: the key a lookup of line L leaves (sh2.c icKey), for compiled code to compare with ic_k; a line
// with no key never matches.
uint32_t icKeyOf(uint32_t L)
{
	const uint32_t area = sh2IcArea[(L >> 19) & 0x3FF];
	return area == 0xFFFF ? 1 : area | ((L >> 10) & 0x3FF);
}

// Within the block's page (x21 + a small offset, the same fast-map granule).
// ---- What the backends share about the ops they compile

bool isSimpleOp(unsigned op)
{
	switch (op) {
	case OP_MOV_IMM_REG: case OP_MOV_REG_REG:
	case OP_MOV_B_REG_REGINDIR: case OP_MOV_W_REG_REGINDIR: case OP_MOV_L_REG_REGINDIR:
	case OP_MOV_B_REGINDIR_REG: case OP_MOV_W_REGINDIR_REG: case OP_MOV_L_REGINDIR_REG:
	case OP_MOV_B_REG_REGINDIRPD: case OP_MOV_W_REG_REGINDIRPD: case OP_MOV_L_REG_REGINDIRPD:
	case OP_MOV_B_REGINDIRPI_REG: case OP_MOV_W_REGINDIRPI_REG: case OP_MOV_L_REGINDIRPI_REG:
	case OP_MOV_L_REG_REGINDIRDISP: case OP_MOV_L_REGINDIRDISP_REG:
	case OP_MOVT_REG: case OP_SWAP_B_REG_REG: case OP_SWAP_W_REG_REG:
	case OP_ADD_REG_REG: case OP_ADD_IMM_REG: case OP_CMP_EQ_IMM_REG0: case OP_CMP_EQ_REG_REG:
	case OP_CMP_HS_REG_REG: case OP_CMP_GE_REG_REG: case OP_CMP_HI_REG_REG: case OP_CMP_GT_REG_REG:
	case OP_CMP_PZ_REG: case OP_CMP_PL_REG: case OP_DT:
	case OP_EXTS_B_REG_REG: case OP_EXTS_W_REG_REG: case OP_EXTU_B_REG_REG: case OP_EXTU_W_REG_REG:
	case OP_NEG_REG_REG: case OP_SUB_REG_REG: case OP_AND_REG_REG: case OP_AND_IMM_REG0:
	case OP_NOT_REG_REG: case OP_OR_REG_REG: case OP_OR_IMM_REG0: case OP_TST_REG_REG:
	case OP_TST_IMM_REG0: case OP_TST_B_IMM_IDXGBRINDIR: case OP_XOR_REG_REG: case OP_XOR_IMM_REG0:
	case OP_SHAR_REG: case OP_SHLL_REG: case OP_SHLR_REG: case OP_SHLL2_REG: case OP_SHLR2_REG:
	case OP_SHLL8_REG: case OP_SHLR8_REG: case OP_SHLL16_REG: case OP_SHLR16_REG:
	case OP_CLRT: case OP_NOP: case OP_SETT:
	case OP_MOV_B_REG0_REGINDIRDISP: case OP_MOV_W_REG0_REGINDIRDISP: case OP_MOV_B_REGINDIRDISP_REG0:
	case OP_MOV_W_REGINDIRDISP_REG0: case OP_MOV_B_REG_IDXREGINDIR: case OP_MOV_W_REG_IDXREGINDIR:
	case OP_MOV_L_REG_IDXREGINDIR: case OP_MOV_B_IDXREGINDIR_REG: case OP_MOV_W_IDXREGINDIR_REG:
	case OP_MOV_L_IDXREGINDIR_REG: case OP_MOV_B_REG0_GBRINDIRDISP: case OP_MOV_W_REG0_GBRINDIRDISP:
	case OP_MOV_L_REG0_GBRINDIRDISP: case OP_MOV_B_GBRINDIRDISP_REG0: case OP_MOV_W_GBRINDIRDISP_REG0:
	case OP_MOV_L_GBRINDIRDISP_REG0: case OP_XTRCT_REG_REG: case OP_ADDC_REG_REG: case OP_SUBC_REG_REG:
	case OP_CLRMAC: case OP_MULS_W_REG_REG: case OP_MULU_W_REG_REG: case OP_MAC_L: case OP_MAC_W:
	case OP_DIV1_REG_REG: case OP_DIV0S_REG_REG: case OP_DIV0U:
	case OP_ROTL_REG: case OP_ROTR_REG: case OP_ROTCL_REG: case OP_ROTCR_REG:
		return true;
	}
	return false;
}

// Instructions that only work on registers (and the PC-relative loads, of constants): what one CPU
// does with them the other can't see.
bool isRegisterOp(unsigned op)
{
	switch (op) {
	case OP_MOV_IMM_REG: case OP_MOV_REG_REG: case OP_MOV_W_PCREL_REG: case OP_MOV_L_PCREL_REG: case OP_MOVA_PCREL_REG0:
	case OP_MOVT_REG: case OP_SWAP_B_REG_REG: case OP_SWAP_W_REG_REG:
	case OP_ADD_REG_REG: case OP_ADD_IMM_REG: case OP_CMP_EQ_IMM_REG0: case OP_CMP_EQ_REG_REG:
	case OP_CMP_HS_REG_REG: case OP_CMP_GE_REG_REG: case OP_CMP_HI_REG_REG: case OP_CMP_GT_REG_REG:
	case OP_CMP_PZ_REG: case OP_CMP_PL_REG: case OP_DT:
	case OP_EXTS_B_REG_REG: case OP_EXTS_W_REG_REG: case OP_EXTU_B_REG_REG: case OP_EXTU_W_REG_REG:
	case OP_NEG_REG_REG: case OP_SUB_REG_REG: case OP_AND_REG_REG: case OP_AND_IMM_REG0:
	case OP_NOT_REG_REG: case OP_OR_REG_REG: case OP_OR_IMM_REG0: case OP_TST_REG_REG:
	case OP_TST_IMM_REG0: case OP_XOR_REG_REG: case OP_XOR_IMM_REG0:
	case OP_SHAR_REG: case OP_SHLL_REG: case OP_SHLR_REG: case OP_SHLL2_REG: case OP_SHLR2_REG:
	case OP_SHLL8_REG: case OP_SHLR8_REG: case OP_SHLL16_REG: case OP_SHLR16_REG:
	case OP_ROTL_REG: case OP_ROTR_REG: case OP_ROTCL_REG: case OP_ROTCR_REG:
	case OP_DIV1_REG_REG: case OP_DIV0S_REG_REG: case OP_DIV0U:
	case OP_CLRT: case OP_NOP: case OP_SETT: case OP_XTRCT_REG_REG: case OP_ADDC_REG_REG: case OP_SUBC_REG_REG:
	case OP_CLRMAC: case OP_MULS_W_REG_REG: case OP_MULU_W_REG_REG:
	case OP_BF: case OP_BT: case OP_BF_S: case OP_BT_S: case OP_BRA:
		return true;
	}
	return false;
}

// Instructions whose body comes before their DoIDIF, with interrupts held off for the next one
// (PART_OP_INTDIS), and the 32-bit multiplies (their timing before DoIDIF).
bool isIntDisOp(unsigned op)
{
	return op == OP_STS || op == OP_LDS || op == OP_STS_L || op == OP_LDS_L || op == OP_STC || op == OP_LDC || op == OP_STC_L || op == OP_LDC_L;
}

bool isMulLOp(unsigned op)
{
	return op == OP_MUL_L_REG_REG || op == OP_DMULS_L_REG_REG || op == OP_DMULU_L_REG_REG;
}

bool isPcRelOp(unsigned op)
{
	return op == OP_MOV_W_PCREL_REG || op == OP_MOV_L_PCREL_REG || op == OP_MOVA_PCREL_REG0;
}

bool isSlotSysOp(uint16_t w)
{
	const unsigned op = Decode[w];
	return !Ic && (op == OP_STS || op == OP_LDS || op == OP_STS_L || op == OP_LDS_L || op == OP_STC) && ((w >> 4) & 3) != 3;
}

uint32_t braTarget(uint32_t A, uint16_t w)
{
	return (A + 4) + ((uint32_t) ((int32_t) ((uint32_t) w << 20) >> 20) << 1);
}

struct Poll pollLoop(uint32_t T, uint32_t B)
{
	struct Poll p = { false, 0, 0 };
	unsigned loads = 0, written = 0;
	if (T >= B || B - T > 6) {
		return p;
	}
	for (uint32_t A = T; A < B; A += 2) {
		const uint16_t w = wordAt(A);
		const unsigned n = (w >> 8) & 0xF, m = (w >> 4) & 0xF;
		if ((w & 0xF00C) == 0x6000 && (w & 3) != 3) {
			// mov.b/w/l @Rm,Rn
			p.base = m;
			p.disp = 0;
			written |= 1u << n;
			loads++;
		} else if ((w & 0xFE00) == 0x8400) {
			// mov.b/w @(disp,Rm),R0
			p.base = m;
			p.disp = (w & 0xF) << ((w >> 8) & 1);
			written |= 1;
			loads++;
		} else if ((w & 0xF000) == 0x5000) {
			// mov.l @(disp,Rm),Rn
			p.base = m;
			p.disp = (w & 0xF) << 2;
			written |= 1u << n;
			loads++;
		} else if ((w & 0xFC00) == 0xC400 && ((w >> 8) & 3) != 3) {
			// mov.b/w/l @(disp,GBR),R0
			p.base = 16;
			p.disp = (w & 0xFF) << ((w >> 8) & 3);
			written |= 1;
			loads++;
		} else if ((w & 0xF00F) != 0x2008 && (w & 0xF00F) != 0x3000 && (w & 0xFF00) != 0xC800 && (w & 0xFF00) != 0x8800) {
			// (Only tst and cmp/eq besides.)
			return p;
		}
	}
	p.ok = loads == 1 && (p.base == 16 || !(written & (1u << p.base)));
	return p;
}

bool countLoopShape(uint32_t T, uint32_t B, bool slot, unsigned* n)
{
	unsigned dts = 0, adds = 0, tsts = 0, reg = 16;
	if (T >= B || B - T > 16) {
		return false;
	}
	for (uint32_t A = T; A < B + (slot ? 4 : 2); A += 2) {
		const uint16_t w = wordAt(A);
		const unsigned r = (w >> 8) & 0xF;
		if (A == B || w == 0x0009) {
			continue;
		}
		if ((w & 0xF0FF) == 0x4010 && A < B) {
			dts++;  // dt Rn
		} else if ((w & 0xF0FF) == 0x70FF) {
			adds++;  // add #-1,Rn
		} else if ((w & 0xF00F) == 0x2008 && ((w >> 4) & 0xF) == r && A < B) {
			tsts++;  // tst Rn,Rn
		} else {
			return false;
		}
		if (reg != 16 && r != reg) {
			return false;
		}
		reg = r;
	}
	*n = reg;
	return dts + adds == 1 && tsts == adds;
}

#ifdef SH2_SPINS
struct Poll pollRoundShape(uint32_t T, uint32_t B)
{
	struct Poll p = { false, 0, 0 };
	unsigned loads = 0;
	uint32_t written = 0, constant = 0;
	if (T >= B || B - T > 12) {
		return p;
	}
	for (uint32_t A = T; A < B; A += 2) {
		const uint16_t w = wordAt(A);
		const unsigned n = (w >> 8) & 0xF, m = (w >> 4) & 0xF;
		unsigned base = 0, wr = 32;
		bool load = false;
		if ((w & 0xF00C) == 0x6000 && (w & 3) != 3) {
			load = true, base = m, wr = n, p.disp = 0;  // mov.b/w/l @Rm,Rn
		} else if ((w & 0xFE00) == 0x8400) {
			load = true, base = m, wr = 0, p.disp = (w & 0xF) << ((w >> 8) & 1);  // mov.b/w @(disp,Rm),R0
		} else if ((w & 0xF000) == 0x5000) {
			load = true, base = m, wr = n, p.disp = (w & 0xF) << 2;  // mov.l @(disp,Rm),Rn
		} else if ((w & 0xFC00) == 0xC400 && ((w >> 8) & 3) != 3) {
			load = true, base = 16, wr = 0, p.disp = (w & 0xFF) << ((w >> 8) & 3);  // mov.b/w/l @(disp,GBR),R0
		} else if ((w & 0xB000) == 0x9000 || (w & 0xF000) == 0xE000) {
			wr = n;  // mov.w/l @(disp,PC),Rn, mov #imm,Rn
		} else if ((w & 0xF00C) == 0x2008) {
			wr = (w & 3) ? n : 32;  // tst, and, xor, or
		} else if ((w & 0xF00F) == 0x3000 || (w & 0xF00F) == 0x3002 || (w & 0xF00F) == 0x3003 || (w & 0xF00F) == 0x3006 ||
		           (w & 0xF00F) == 0x3007 || (w & 0xF0FB) == 0x4011 || (w & 0xFF00) == 0x8800 || w == 0x0009) {
			// cmp/eq, cmp/hs, cmp/ge, cmp/hi, cmp/gt, cmp/pz, cmp/pl, cmp/eq #imm,R0, nop
		} else if ((w & 0xFC00) == 0xC800) {
			wr = (w & 0x0300) ? 0 : 32;  // tst, and, xor, or #imm,R0
		} else if ((w & 0xF00F) == 0x6003 || (w & 0xF00E) == 0x6008 || (w & 0xF00C) == 0x600C) {
			wr = n;  // mov Rm,Rn, swap, extu, exts
		} else {
			return p;
		}
		if (load) {
			if (loads++ || (base < 16 && (written & (1u << base)) && !(constant & (1u << base)))) {
				return p;
			}
			p.base = base;
			written = 0;
		}
		if (wr < 16) {
			written |= 1u << wr;
			constant = (constant & ~(1u << wr)) | (uint32_t) (!load && ((w & 0xB000) == 0x9000 || (w & 0xF000) == 0xE000)) << wr;
		}
	}
	p.ok = loads == 1 && (p.base == 16 || !(written & (1u << p.base)));
	return p;
}
#endif

#ifdef SH2_SPINS
// Whether every round of a loop pollRoundShape took does the same while the word it reads stays: no
// instruction reads a register that the loop writes, but for what the same round wrote before.
static bool pollRepeats(uint32_t T, uint32_t B)
{
	uint32_t written = 0;
	for (unsigned pass = 0; pass < 2; pass++) {
		uint32_t fresh = 0;
		for (uint32_t A = T; A < B; A += 2) {
			const uint16_t w = wordAt(A);
			const uint32_t rn = 1u << ((w >> 8) & 0xF), rm = 1u << ((w >> 4) & 0xF);
			uint32_t reads = 0, writes = 0;
			switch (w >> 12) {
			case 0x2:  // tst, and, xor, or Rm,Rn
				reads = rn | rm;
				writes = (w & 3) ? rn : 0;
				break;
			case 0x3:  // cmp Rm,Rn
				reads = rn | rm;
				break;
			case 0x4:  // cmp/pz, cmp/pl Rn
				reads = rn;
				break;
			case 0x5:  // mov.l @(disp,Rm),Rn
			case 0x6:  // mov.x @Rm,Rn, mov, swap, extu, exts
				reads = rm;
				writes = rn;
				break;
			case 0x8:  // mov.x @(disp,Rm),R0, cmp/eq #imm,R0
				reads = (w & 0x0F00) == 0x0800 ? 1 : rm;
				writes = (w & 0x0F00) == 0x0800 ? 0 : 1;
				break;
			case 0x9:  // mov.w @(disp,PC),Rn
			case 0xD:  // mov.l @(disp,PC),Rn
			case 0xE:  // mov #imm,Rn
				writes = rn;
				break;
			case 0xC:  // mov.x @(disp,GBR),R0; tst, and, xor, or #imm,R0
				reads = (w & 0x0800) ? 1 : 0;
				writes = !(w & 0x0800) || (w & 0x0300) ? 1 : 0;
				break;
			case 0x0:  // nop
				break;
			default:
				return false;
			}
			if (pass && (reads & written & ~fresh)) {
				return false;
			}
			fresh |= writes;
		}
		written = fresh;
	}
	return true;
}
#endif

#ifdef SH2_SPINS
// ---- Turbo's wait loops of any shape
//
// A round that writes no memory and reads no register another round wrote does the same each time, until
// something else writes what it reads; and nothing else runs in a CPU's turn. So at a branch back to the
// loop's head, one round is worked out from the registers and memory as they are: if it comes back to the
// head, the CPU's time goes on to its limit. The loop's next round is run by its code as always, so the
// registers a round leaves needn't be written.
enum { SPIN_T = 16, SPIN_GBR, SPIN_REGS, SPIN_OPS = 96, SPIN_ROUND = 64, SPIN_SPAN = 0x1000 };

// What an instruction that only uses registers (R0-R15, T, GBR), or also reads memory, reads and writes;
// false for any other.
static bool spinOp(uint16_t w, uint32_t* reads, uint32_t* writes, bool* load)
{
	const uint32_t rn = 1u << ((w >> 8) & 0xF), rm = 1u << ((w >> 4) & 0xF), t = 1u << SPIN_T;
	*reads = *writes = 0;
	*load = false;
	switch (w >> 12) {
	case 0x0:
		if (w == 0x0009) {
			return true;  // nop
		}
		if (w == 0x0008 || w == 0x0018) {
			*writes = t;  // clrt, sett
			return true;
		}
		if ((w & 0xF0FF) == 0x0029) {
			*reads = t, *writes = rn;  // movt
			return true;
		}
		if ((w & 0xF) >= 0xC && (w & 0xF) <= 0xE) {
			*reads = rm | 1, *writes = rn, *load = true;  // mov.x @(R0,Rm),Rn
			return true;
		}
		return false;
	case 0x2:
		if ((w & 0xF) < 8 || (w & 0xF) > 0xB) {
			return false;
		}
		*reads = rn | rm, *writes = (w & 3) ? rn : t;  // tst, and, xor, or
		return true;
	case 0x3:
		*reads = rn | rm;
		switch (w & 0xF) {
		case 0x0: case 0x2: case 0x3: case 0x6: case 0x7:
			*writes = t;  // cmp
			return true;
		case 0x8: case 0xC:
			*writes = rn;  // sub, add
			return true;
		}
		return false;
	case 0x4:
		*reads = rn;
		switch (w & 0xFF) {
		case 0x11: case 0x15:
			*writes = t;  // cmp/pz, cmp/pl
			return true;
		case 0x00: case 0x01: case 0x04: case 0x05: case 0x20: case 0x21:
			*writes = rn | t;  // shll, shlr, rotl, rotr, shal, shar
			return true;
		case 0x08: case 0x09: case 0x18: case 0x19: case 0x28: case 0x29:
			*writes = rn;  // shll2 to shlr16
			return true;
		}
		return false;
	case 0x5:
		*reads = rm, *writes = rn, *load = true;  // mov.l @(disp,Rm),Rn
		return true;
	case 0x6:
		if ((w & 0xF) >= 4 && (w & 0xF) != 7 && (w & 0xF) != 8 && (w & 0xF) != 9 && (w & 0xF) < 0xB) {
			return false;  // (mov.x @Rm+,Rn, negc)
		}
		*reads = rm, *writes = rn, *load = (w & 0xF) < 3;
		return true;
	case 0x7:
		*reads = *writes = rn;  // add #imm,Rn
		return true;
	case 0x8:
		if ((w & 0x0E00) == 0x0400) {
			*reads = rm, *writes = 1, *load = true;  // mov.b/w @(disp,Rm),R0
			return true;
		}
		*reads = 1, *writes = t;  // cmp/eq #imm,R0
		return (w & 0x0F00) == 0x0800;
	case 0x9: case 0xD:
		*writes = rn, *load = true;  // mov.w/l @(disp,PC),Rn
		return true;
	case 0xE:
		*writes = rn;  // mov #imm,Rn
		return true;
	case 0xC: {
		const unsigned kind = (w >> 8) & 0xF;
		if (kind == 0xC) {
			*reads = 1 | 1u << SPIN_GBR, *writes = t, *load = true;  // tst.b #imm,@(R0,GBR)
			return true;
		}
		if (kind >= 4 && kind <= 6) {
			*reads = 1u << SPIN_GBR, *writes = 1, *load = true;  // mov.x @(disp,GBR),R0
			return true;
		}
		*reads = 1, *writes = kind == 8 ? t : 1;  // tst, and, xor, or #imm,R0
		return kind >= 8 && kind <= 0xB;
	}
	}
	return false;
}

// The same for a delay slot (one that reads by its PC, the target's there, isn't taken).
static bool spinSlotOp(uint16_t w, uint32_t* reads, uint32_t* writes, bool* load)
{
	return (w & 0xB000) != 0x9000 && spinOp(w, reads, writes, load);
}

// Whether an instruction gives a register a new value from its old one (else a round that starts with what the
// last one left in it can come to leave the same).
static inline bool spinSum(uint16_t w)
{
	return (w >> 12) == 0x7 || (w & 0xF00B) == 0x3008 || ((w >> 12) == 0x4 && (w & 0xFF) != 0x11 && (w & 0xFF) != 0x15);
}

struct Spin {
	uint32_t head, needs, written, sums;
	unsigned ops;
	bool back, load;
};

// Every way from pc: those that come back to the head noted, those that go elsewhere left.
static void spinWalk(struct Spin* s, uint32_t pc, uint32_t written, uint32_t needs, bool load, bool first)
{
	for (;; first = false) {
		if (pc == s->head && !first) {
			s->back = true;
			s->load |= load;
			s->needs |= needs;
			s->written |= written;
			return;
		}
		if (s->ops >= SPIN_OPS || !compilableAddr(pc) || !compilableAddr(pc + 2)) {
			return;
		}
		s->ops++;
		const uint16_t w = wordAt(pc);
		uint32_t reads, writes;
		bool loads;
		const bool bra = (w >> 12) == 0xA, slot = bra || (w & 0xFD00) == 0x8D00;
		if (bra || (w & 0xF900) == 0x8900) {
			uint32_t after = written, wants = needs;
			if (!bra) {
				needs |= (1u << SPIN_T) & ~written;
				wants = needs;
			}
			bool ok = true, slotLoad = false;
			if (slot) {
				ok = spinSlotOp(wordAt(pc + 2), &reads, &writes, &slotLoad);
				s->sums |= ok && spinSum(wordAt(pc + 2)) ? writes : 0;
				wants |= ok ? reads & ~after : 0;
				after |= ok ? writes : 0;
			}
			const uint32_t to = bra ? braTarget(pc, w) : pc + 4 + ((uint32_t) (int8_t) w << 1);
			if (bra) {
				if (!ok) {
					return;
				}
				pc = to, written = after, needs = wants;
				load |= slotLoad;
				continue;
			}
			if (ok) {
				spinWalk(s, to, after, wants, load | slotLoad, false);
			}
			pc += 2;
			continue;
		}
		if (!spinOp(w, &reads, &writes, &loads)) {
			return;
		}
		needs |= reads & ~written;
		written |= writes;
		s->sums |= spinSum(w) ? writes : 0;
		load |= loads;
		pc += 2;
	}
}

bool spinLoop(uint32_t T, uint32_t B)
{
	if (T > B || B - T > SPIN_SPAN) {
		return false;
	}
	struct Spin s = { .head = T };
	spinWalk(&s, T, 0, 0, false, true);
#ifdef SH2_POLL_PORTS
	return s.back && s.load && s.ops < SPIN_OPS && !(s.needs & s.written & s.sums);
#else
	return s.back && s.load && s.ops < SPIN_OPS && !(s.needs & s.written);
#endif
}

// Whether the round worked out looked for the other CPU's signal.
static bool SpinSignal;

#ifdef SH2_POLL_TIMED_WORD
// The time up to which what the round read stays, and whether it reads the bits that only time moves the
// other way round.
static int32_t SpinUntil;
static bool SpinTimed, SpinFlip;
#endif

// What a read gives, if it's of something that stays as it is while this CPU's turn lasts.
static bool spinRead(unsigned which, uint32_t A, unsigned size, uint32_t* v)
{
	const uint32_t A27 = A & 0x07FFFFFF;
	uint16_t word[2];
	if (A & (size - 1)) {
		return false;
	}
	if (A == POLL_FTCSR) {
		SpinSignal = true;
		*v = CPU[which].FRT.FTCSR;
		return true;
	}
	if ((A | 0x10) == 0xFFFFFF9Cu && size == 4) {
		// A DMA channel's CHCR, for its end: a transfer goes on between the turns (DMA_Update), and only the
		// CPU itself writes it.
		*v = CPU[which].DMACH[(A >> 4) & 1].CHCR;
		return true;
	}
	for (unsigned i = 0; i < (size == 4 ? 2 : 1); i++) {
		const uint32_t at = (A27 & ~1u) + 2 * i;
		if (SH2_RAM_CACHED(A)) {
			return false;  // (each CPU's own cache's)
		}
#ifdef SH2_POLL_RAM2
		const bool ram = (A27 >> 25) == 3 || (A27 >> 20) == SH2_POLL_RAM2;
#else
		const bool ram = (A27 >> 25) == 3;
#endif
		if ((A >> 29) <= (ram ? 1u : 0u) && SH2_PLAIN(at)) {
			word[i] = *(const uint16_t*) (SH7095_FastMap[at >> SH7095_EXT_MAP_GRAN_BITS] + at);
#ifdef SH2_POLL_PORTS
		} else if ((A >> 4) == (SH2_POLL_PORTS >> 4)) {
			word[i] = SH2_POLL_PORT(which, at);
#endif
#ifdef SH2_POLL_TIMED_WORD
		} else if (SH2_SPIN_TIMED(A)) {
			int32_t until;
			if (!SH2_POLL_TIMED_WORD(which, at, MAX(SH7095_mem_timestamp, CPU[which].timestamp), &word[i], &until)) {
				return false;
			}
			SpinTimed = true;
			SpinUntil = MIN(SpinUntil, until);
			word[i] ^= SpinFlip ? SH2_SPIN_TIMED_BITS(A) : 0;
#endif
		} else if ((A >> 6) == (0xFFFFFF40u >> 6) && size > 1) {
			word[i] = 0;  // (the user break controller's, which sh2.c doesn't have: OnChipRegRead)
		} else {
			return false;
		}
	}
	*v = size == 4 ? (uint32_t) word[0] << 16 | word[1] : size == 2 ? word[0] : (uint8_t) (word[0] >> (A & 1 ? 0 : 8));
	return true;
}

static inline uint32_t spinExt(uint32_t v, unsigned size)
{
	return size == 1 ? (uint32_t) (int8_t) v : size == 2 ? (uint32_t) (int16_t) v : v;
}

// The rounds worked out last for each CPU that came back to their heads: another with the same code, the same
// values in the registers it needs and the same from each of its reads, in order, comes back too.
enum { SPIN_READS = 12, SPIN_SEEN = 4, SPIN_PIECES = 6 };
struct SpinSeen {
	uint32_t head, needs, lo, hi;
	unsigned reads, words, pieces;  // (pieces: 0 with nothing seen)
	bool either;  // the bits that time moves make no difference (out of the reads' masks)
	uint32_t r[SPIN_REGS];
	struct { uint32_t at, size, value, mask; } read[SPIN_READS];
	struct { uint32_t pc; unsigned words; uintptr_t host; } piece[SPIN_PIECES];  // the code, straight on
	uint16_t code[2 * SPIN_ROUND];  // (a round's most: each step a word and its slot's)
};
static struct SpinSeen SpinSeen[2][SPIN_SEEN];
static struct SpinSeen* SpinNote;  // the one being worked out

static bool spinNoted(unsigned which, uint32_t A, unsigned size, uint32_t* v)
{
	struct SpinSeen* const s = SpinNote;
	if (!spinRead(which, A, size, v)) {
		return false;
	}
	if (s->reads < SPIN_READS) {
		s->read[s->reads].at = A;
		s->read[s->reads].size = size;
		s->read[s->reads].value = *v;
		s->read[s->reads].mask = ~0u;
	}
	s->reads++;
	return true;
}

// The word of code at pc, the next of the round.
static uint16_t spinCode(unsigned which, uint32_t pc)
{
	struct SpinSeen* const s = SpinNote;
	const uintptr_t host = wordHost(which, pc);
	const uint16_t w = *(const uint16_t*) host;
	const unsigned n = s->pieces;
	if (n && n <= SPIN_PIECES && s->piece[n - 1].host + 2 * s->piece[n - 1].words == host && s->piece[n - 1].pc + 2 * s->piece[n - 1].words == pc) {
		s->piece[n - 1].words++;
	} else {
		if (n < SPIN_PIECES) {
			s->piece[n].pc = pc;
			s->piece[n].words = 1;
			s->piece[n].host = host;
		}
		s->pieces = n + 1;
	}
	s->code[s->words++] = w;
	return w;
}

static uint32_t spinReg(const struct Sh2* c, unsigned n)
{
	return n < 16 ? c->R[n] : n == SPIN_T ? c->SR & 1 : c->GBR;
}

static inline void spinStart(void)
{
	SpinSignal = false;
#ifdef SH2_POLL_TIMED_WORD
	SpinUntil = INT32_MAX;
	SpinTimed = SpinFlip = false;
#endif
}

// Whether what the round in s read, and its code, are as they were.
static bool spinSame(const struct Sh2* c, const struct SpinSeen* s)
{
	for (unsigned i = 0; i < s->reads; i++) {
		uint32_t v;
		if (!spinRead(c->which, s->read[i].at, s->read[i].size, &v) || ((v ^ s->read[i].value) & s->read[i].mask)) {
			return false;
		}
	}
	const uint16_t* code = s->code;
	for (unsigned i = 0; i < s->pieces; i++) {
		const unsigned words = s->piece[i].words;
		if (wordHost(c->which, s->piece[i].pc) != s->piece[i].host || wordHost(c->which, s->piece[i].pc + 2 * (words - 1)) != s->piece[i].host + 2 * (words - 1) ||
		    memcmp((const void*) s->piece[i].host, code, 2 * words)) {
			return false;
		}
		code += words;
	}
	return true;
}

// (r: the registers at the head: spinHead.)
static bool spinAgain(const struct Sh2* c, const struct SpinSeen* s, uint32_t head, const uint32_t* r)
{
	if (s->head != head || !s->pieces) {
		return false;
	}
	for (uint32_t m = s->needs; m; m &= m - 1) {
		const unsigned n = (unsigned) __builtin_ctz(m);
		if (r[n] != s->r[n]) {
			return false;
		}
	}
	return spinSame(c, s);
}

// One instruction that spinOp takes, on r (R0-R15, T, GBR).
static bool spinStep(unsigned which, uint32_t* r, uint32_t pc, uint16_t w)
{
	const unsigned n = (w >> 8) & 0xF, m = (w >> 4) & 0xF, low = w & 0xF;
	const uint32_t a = r[n], b = r[m];
	uint32_t ea = 0, v;
	unsigned size = 1u << (low & 3), to = n;
	switch (w >> 12) {
	case 0x0:
		if (low >= 0xC) {
			ea = r[0] + b;
			break;
		}
		if (low == 8) {
			r[SPIN_T] = w == 0x0018;
		} else if (w != 0x0009) {
			r[n] = r[SPIN_T];
		}
		return true;
	case 0x2:
		if (low == 8) {
			r[SPIN_T] = !(a & b);
		} else {
			r[n] = low == 9 ? a & b : low == 0xA ? a ^ b : a | b;
		}
		return true;
	case 0x3:
		if (low >= 8) {
			r[n] = low == 8 ? a - b : a + b;
		} else {
			r[SPIN_T] = low == 0 ? a == b : low == 2 ? a >= b : low == 3 ? (int32_t) a >= (int32_t) b : low == 6 ? a > b : (int32_t) a > (int32_t) b;
		}
		return true;
	case 0x4:
		switch (w & 0xFF) {
		case 0x11: r[SPIN_T] = (int32_t) a >= 0; break;
		case 0x15: r[SPIN_T] = (int32_t) a > 0; break;
		case 0x00: case 0x20: r[SPIN_T] = a >> 31, r[n] = a << 1; break;
		case 0x01: r[SPIN_T] = a & 1, r[n] = a >> 1; break;
		case 0x21: r[SPIN_T] = a & 1, r[n] = (uint32_t) ((int32_t) a >> 1); break;
		case 0x04: r[SPIN_T] = a >> 31, r[n] = a << 1 | a >> 31; break;
		case 0x05: r[SPIN_T] = a & 1, r[n] = a >> 1 | a << 31; break;
		case 0x08: r[n] = a << 2; break;
		case 0x09: r[n] = a >> 2; break;
		case 0x18: r[n] = a << 8; break;
		case 0x19: r[n] = a >> 8; break;
		case 0x28: r[n] = a << 16; break;
		case 0x29: r[n] = a >> 16; break;
		}
		return true;
	case 0x5:
		ea = b + (low << 2), size = 4;
		break;
	case 0x6:
		switch (low) {
		case 0x3: r[n] = b; return true;
		case 0x7: r[n] = ~b; return true;
		case 0x8: r[n] = (b & 0xFFFF0000) | (b & 0xFF) << 8 | (b >> 8 & 0xFF); return true;
		case 0x9: r[n] = b << 16 | b >> 16; return true;
		case 0xB: r[n] = 0 - b; return true;
		case 0xC: r[n] = (uint8_t) b; return true;
		case 0xD: r[n] = (uint16_t) b; return true;
		case 0xE: r[n] = (uint32_t) (int8_t) b; return true;
		case 0xF: r[n] = (uint32_t) (int16_t) b; return true;
		}
		ea = b;
		break;
	case 0x7:
		r[n] = a + (uint32_t) (int8_t) w;
		return true;
	case 0x8:
		if (n == 8) {
			r[SPIN_T] = r[0] == (uint32_t) (int8_t) w;
			return true;
		}
		size = 1u << (n & 1), ea = b + low * size, to = 0;
		break;
	case 0x9:
		size = 2, ea = pc + 4 + (w & 0xFF) * 2;
		break;
	case 0xD:
		size = 4, ea = (pc & ~3u) + 4 + (w & 0xFF) * 4;
		break;
	case 0xE:
		r[n] = (uint32_t) (int8_t) w;
		return true;
	case 0xC:
		if (n == 8) {
			r[SPIN_T] = !(r[0] & (w & 0xFF));
			return true;
		}
		if (n == 0xC) {
			if (!spinNoted(which, r[0] + r[SPIN_GBR], 1, &v)) {
				return false;
			}
			r[SPIN_T] = !(v & (w & 0xFF));
			return true;
		}
		if (n > 8) {
			r[0] = n == 9 ? r[0] & (w & 0xFF) : n == 0xA ? r[0] ^ (w & 0xFF) : r[0] | (w & 0xFF);
			return true;
		}
		size = 1u << (n - 4), ea = r[SPIN_GBR] + (w & 0xFF) * size, to = 0;
		break;
	}
	if (!spinNoted(which, ea, size, &v)) {
		return false;
	}
	r[to] = spinExt(v, size);
	return true;
}

// The registers as the next round starts: the CPU's, with the delay slot of the branch back to the head (0:
// none) run, as it is yet to be. What the slot reads isn't noted: the round reads it again at its own end.
static bool spinHead(const struct Sh2* c, uint32_t slot, uint32_t* r)
{
	static struct SpinSeen note;
	uint32_t reads, writes;
	bool load;
	for (unsigned n = 0; n < SPIN_REGS; n++) {
		r[n] = spinReg(c, n);
	}
	if (!slot || slot == 0x0009) {
		return true;
	}
	SpinNote = &note;
	note.reads = 0;
	return spinSlotOp((uint16_t) slot, &reads, &writes, &load) && spinStep(c->which, r, 0, (uint16_t) slot);
}

// The round just looked at comes back to its head: on to the turn's limit (or to when what it reads changes).
static void spinSkip(struct Sh2* c, uint32_t lo, uint32_t hi)
{
	if (SpinSignal && c == &CPU[1] && !(c->FRT.FTCSR & 0x80)) {
		// The slave done with what it was last signalled for: no list of the master's is being read as it's
		// filled (sh2.c closeSteps).
		CPU[0].jit_close_until = c->timestamp;
	}
	int32_t t = c->jit_lim;
#ifdef SH2_POLL_TIMED_WORD
	t = MIN(t, SpinUntil);
#endif
	c->timestamp = MAX(c->timestamp, t);
	sh2SpinSpan(c, lo, hi);
}

// One round from the CPU's state as it is, noted in s: whether it comes back to head. The code may have been
// written over since spinLoop took it: what a round reads and writes is looked at again.
static bool spinRound(struct Sh2* c, struct SpinSeen* s, uint32_t head, uint32_t slot)
{
	const unsigned which = c->which;
	uint32_t r[SPIN_REGS];
	uint32_t needs = 0, written = 0, reads, writes, pc = head, lo = head, hi = head;
	bool load;
	if (!spinHead(c, slot, r)) {
		return false;
	}
	memcpy(s->r, r, sizeof(r));
	SpinNote = s;
	s->either = false;
	s->head = head;
	s->reads = s->words = s->pieces = 0;
	for (unsigned i = 0; i < SPIN_ROUND; i++) {
		if (!compilableAddr(pc) || !compilableAddr(pc + 2)) {
			break;
		}
		lo = pc < lo ? pc : lo;
		hi = pc > hi ? pc : hi;
		const uint16_t w = spinCode(which, pc);
		const bool bra = (w >> 12) == 0xA;
		if (bra || (w & 0xF900) == 0x8900) {
			bool taken = true;
			if (!bra) {
				needs |= (1u << SPIN_T) & ~written;
				taken = r[SPIN_T] == (((w >> 9) & 1) ? 0u : 1u);  // bf, bf/s: bit 9
			}
			if (!taken) {
				pc += 2;
				continue;
			}
			if (bra || (w & 0x0400)) {
				const uint16_t next = spinCode(which, pc + 2);
				if (!spinSlotOp(next, &reads, &writes, &load) || !spinStep(which, r, pc + 2, next)) {
					break;
				}
				needs |= reads & ~written;
				written |= writes;
			}
			pc = bra ? braTarget(pc, w) : pc + 4 + ((uint32_t) (int8_t) w << 1);
			if (pc == head) {
#ifdef SH2_POLL_PORTS
				// (What the next round starts with from this one: the same again.)
				for (uint32_t m = needs & written; m; m &= m - 1) {
					const unsigned n = (unsigned) __builtin_ctz(m);
					if (r[n] != s->r[n]) {
						return false;
					}
				}
#else
				if (needs & written) {
					return false;
				}
#endif
				s->needs = needs, s->lo = lo, s->hi = hi;
				if (s->reads > SPIN_READS || s->pieces > SPIN_PIECES) {
					s->pieces = 0;
				}
				return true;
			}
			continue;
		}
		if (!spinOp(w, &reads, &writes, &load) || !spinStep(which, r, pc, w)) {
			break;
		}
		needs |= reads & ~written;
		written |= writes;
		pc += 2;
	}
	return false;
}

#ifdef SH2_POLL_TIMED_WORD
// Whether the round in s comes back too with the bits that time moves the other way round, by the same reads:
// then they're out of what the next is compared by.
static bool spinEither(struct Sh2* c, struct SpinSeen* s, uint32_t head, uint32_t slot)
{
	static struct SpinSeen other;
	SpinFlip = true;
	const bool back = spinRound(c, &other, head, slot);
	SpinFlip = false;
	if (!back || !s->pieces || other.reads != s->reads) {
		return false;
	}
	for (unsigned i = 0; i < s->reads; i++) {
		if (other.read[i].at != s->read[i].at || other.read[i].size != s->read[i].size) {
			return false;
		}
	}
	for (unsigned i = 0; i < s->reads; i++) {
		s->read[i].mask = ~(s->read[i].value ^ other.read[i].value);
	}
	return true;
}
#endif

#ifdef SH2_PARKS
// The slave left in such a loop at its limit, with nothing in it that time moves: until it runs on, it's still
// there while what it reads stays the same, and needn't be entered to go round.
static const struct SpinSeen* SpinLeft;
static int32_t SpinLeftTs;  // when

void sh2SpinLeave(void)
{
	SpinLeft = NULL;
}

// The slave's turn up to a time, if it only goes round the loop it was left in. (It stops a few clocks after the
// skip to its limit, in the code of the round: later or elsewhere, it has gone on.)
bool sh2SpinStays(struct Sh2* c, int32_t until)
{
	const struct SpinSeen* const s = SpinLeft;
	if (!s) {
		return false;
	}
	bool there = c->timestamp >= SpinLeftTs && c->timestamp - SpinLeftTs < 32 && !c->EPending && until < c->FRT_WDT_NextTS && (!c->jit_drop || (c->jit_again && dropStands(c, c->jit_again))) && !c->DMA_PenaltyKludgeAccum;
	if (there) {
		there = false;
		for (unsigned i = 0; i < s->pieces; i++) {
			there |= c->PC - s->piece[i].pc < 2 * s->piece[i].words + 4;  // (PC: up to two words on from what runs next)
		}
	}
	if (there) {
		spinStart();
		there = spinSame(c, s);
	}
	if (!there) {
		SpinLeft = NULL;
		return false;
	}
	if (SpinSignal && !(c->FRT.FTCSR & 0x80)) {
		CPU[0].jit_close_until = c->timestamp;  // (as spinSkip)
	}
	if (c->jit_again_ts == c->timestamp) {
		c->jit_again_ts = until;  // (it goes on from the same place after: placeKept)
	}
	c->timestamp = SpinLeftTs = until;
	return true;
}

#endif

// At the branch back to head (spinLoop took it), before the branch's delay slot (0: it has none).
void sh2JitSpin(struct Sh2* c, uint32_t head, uint32_t slot)
{
	uint32_t r[SPIN_REGS];
	if (c->timestamp >= c->jit_lim) {
		return;
	}
	struct SpinSeen* const s = &SpinSeen[c->which][(head >> 1 ^ head >> 4) & (SPIN_SEEN - 1)];
	spinStart();
	if (!spinHead(c, slot, r) || !spinAgain(c, s, head, r)) {
		spinStart();
		if (!spinRound(c, s, head, slot)) {
			s->pieces = 0;
			return;
		}
#ifdef SH2_POLL_TIMED_WORD
		s->either = SpinTimed && spinEither(c, s, head, slot);
#endif
	}
#ifdef SH2_POLL_TIMED_WORD
	if (s->either) {
		SpinUntil = INT32_MAX;
	}
#endif
	spinSkip(c, s->lo, s->hi);
#ifdef SH2_PARKS
	if (c == &CPU[1] && s->pieces && c->timestamp >= c->jit_lim) {
		SpinLeftTs = c->timestamp;
		SpinLeft = !SpinTimed || s->either ? s : NULL;
	}
#endif

}
#endif

struct Poll pollSkipLoop(uint32_t T, uint32_t B)
{
	struct Poll p = pollLoop(T, B);
#ifdef SH2_SPINS
	if (!p.ok) {
		p = pollRoundShape(T, B);
		p.ok = p.ok && pollRepeats(T, B);
	}
#endif
	return p;
}

#ifdef SH2_SPINS
bool pollTaken(uint32_t T, uint32_t B)
{
#ifdef SH2_POLL_PORTS
	return pollRoundShape(T, B).ok;
#else
	return pollSkipLoop(T, B).ok;
#endif
}
#endif

static void noteInterp(const struct Sh2* c)
{
	if (WantStats) {
		InterpOps[c->Pipe_ID >> 24]++;
	}
}

// The compiled code's room started over.
static void codeFlush(void)
{
	StatFlushes++;
	CPU[0].jit_again = CPU[1].jit_again = NULL;
	chunkAt(CodeBlocks);
	tablesClear();
	codeMapClear();
	linksReset();
	blocksReset();
}

// (When it's full hangs on all that was compiled before. In mid-frame a CPU would lose its place in its block, or
// leave its turn for the room.)
void sh2JitFrameStart(void)
{
	if (sh2JitOn && STEADY && (ColdEnd > Code + CODE_SIZE / sizeof(jitins) / 4 * 3 || BlkCount > BLKS / 4 * 3 || SrcUsed > SRC_POOL / 4 * 3 || MemberCount > MEMBERS / 4 * 3 || LinkCount > LINKS / 4 * 3)) {
		codeFlush();
	}
}

// The entry for this CPU's state with native code, compiling it the second time the state comes
// up (mayFlush: the code buffer may be started over, never while native code is running).
struct Entry* lookupOrCompile(struct Sh2* c, unsigned which, bool mayFlush)
{
	c->jit_drop = 0;
	WordCpu = c;
	// (Not where code is compiled from: leaves the table's entries for code that is.)
	if ((c->Pipe_ID & 0x80FF0000) != 0 || !compilableAddr(c->PC)) {
		return NULL;
	}
	if (Ic && ((c->CCR & (CCR_CE | CCR_ID)) != CCR_CE || ((c->PC & 2) && (!compilableAddr(c->PC - 4) || c->IBuffer != ((uint32_t) wordAt(c->PC - 2) << 16 | wordAt(c->PC)))))) {
		// (Compiled code fetches through the cache and takes a word at PC & 2 from what memory holds.)
		return NULL;
	}
	struct Entry* en = &Table[which][TABLE_INDEX(c->PC)];
	if (LIKELY(en->code && en->pc == c->PC && en->pipe_id == c->Pipe_ID && en->pipe_if == c->Pipe_IF)) {
		return en;
	}
	if (en->pc != c->PC || en->pipe_id != c->Pipe_ID || en->pipe_if != c->Pipe_IF) {
		en->pc = c->PC;
		en->pipe_id = c->Pipe_ID;
		en->pipe_if = c->Pipe_IF;
		en->seen = 0;
		en->tried = false;
		en->code = NULL;
		en->fast = NULL;
	}
	if (!en->tried && ++en->seen >= Threshold) {
		if (!mayFlush && !chunkRoom(false)) {
			return NULL;
		}
		en->tried = true;
		void* fast = NULL;
		en->code = blockAgain(c, which, &fast);
		if (!en->code) {
			if (!chunkRoom(true)) {
				codeFlush();
			}
			codeMemWrite();
			en->code = backendCompile(c, which, &fast);
			codeMemRun();
		}
		en->fast = en->code ? fast : NULL;
		linksResolve(which, en);
		return en->code ? en : NULL;
	}
	return NULL;
}

// (mayFlush: false while other native code is running, under a helper's call.)
#if SH2JIT_A64
// Turbo's code leaves with an exception pending: the interpreter takes it, before the instruction the
// code would go on with. One later, a loop that starts by reading a flag its interrupt handler sets, and
// clears it further on, would always have read it just before the handler. Not in a delay slot, nor after
// an instruction that keeps interrupts off for the next. (Out of line: Fast's way in is jitRun.)
static __attribute__((cold, noinline)) void turboPending(struct Sh2* c)
{
	const uint32_t last = c->PC - 6;
	WordCpu = c;
	if (c->Pipe_ID >> 24 == Decode[(uint16_t) c->Pipe_ID] && !(compilableAddr(last) && isIntDisOp(Decode[wordAt(last)]))) {
		c->Pipe_ID |= c->EPending;
	}
	noteInterp(c);
}
#endif

#if SH2JIT_A64
extern void* ResumeStub[2];
#endif

#if SH2JIT_A64 || SH2JIT_X64 || SH2JIT_A32
// Fast and Turbo, from the Dispatch stub: where to go in the block for this CPU's state, which the table doesn't hold
// (NULL: out to the run loop).
void* dispatchMiss(struct Sh2* c)
{
	if (c->timestamp >= c->FRT_WDT_NextTS) {
		return NULL;
	}
#if SH2JIT_A64
	if (Lean && c->EPending) {
		return NULL;
	}
	const struct Entry* const en = lookupOrCompile(c, c->which, false);
	return !en ? NULL : Lean && en->fast ? en->fast : en->code;
#else
	// (Into it as Dispatch goes into one the table has: by its way in from C, whatever is pending.)
	const struct Entry* const en = lookupOrCompile(c, c->which, false);
	return en ? en->code : NULL;
#endif
}
#endif

static inline __attribute__((always_inline)) bool jitRun(struct Sh2* c, unsigned which, bool mayFlush, const bool turbo)
{
	if (UNLIKELY(c->timestamp >= c->FRT_WDT_NextTS)) {
		noteInterp(c);
		return false;
	}
	if (UNLIKELY(c->jit_icstep)) {
		// (Native code left a step to the interpreter: a fetch from a line not looked up.)
		c->jit_icstep = 0;
		noteInterp(c);
		return false;
	}
#if SH2JIT_A64
	if (turbo && UNLIKELY(c->EPending)) {
		turboPending(c);
		return false;
	}
	if (turbo && which) {
		// The slave goes on in the block its turn ended in, not in a copy compiled from there: with short
		// turns there would be one for nearly every instruction, and the caches hold few.
		void* code = ResumeStub[1];
		if (!placeKept(c)) {
			const struct Entry* const en = lookupOrCompile(c, which, mayFlush);
			if (!en) {
				noteInterp(c);
				return false;
			}
			code = en->code;
		}
		StatRuns++;
		EnterStub(c, code);
		return true;
	}
#endif
#if SH2JIT_A64
	if (!turbo && FAST && c->jit_again && fastPlaceKept(c)) {
		StatRuns++;
		EnterStub(c, ResumeStub[which]);
		return true;
	}
#endif
	struct Entry* en = lookupOrCompile(c, which, mayFlush);
	if (!en) {
		noteInterp(c);
		return false;
	}
	StatRuns++;
	if (WantStats) {
		// A native run that leaves the state as it was: no progress (a bug).
		const uint32_t pc0 = c->PC, id0 = c->Pipe_ID;
		const int32_t ts0 = c->timestamp;
		EnterStub(c, en->code);
		static unsigned same;
		if (c->PC == pc0 && c->Pipe_ID == id0 && c->timestamp == ts0) {
			if (++same > 1000) {
				fprintf(stderr, "no progress: cpu%u PC %08x Pipe_ID %08x Pipe_IF %08x ts %d other ts %d code %p\n", which, c->PC, c->Pipe_ID, c->Pipe_IF, c->timestamp, CPU[which ^ 1].timestamp, en->code);
				abort();
			}
		} else {
			same = 0;
		}
		return true;
	}
	EnterStub(c, en->code);
	return true;
}

bool sh2JitRun(struct Sh2* c, unsigned which)
{
	return jitRun(c, which, true, false);
}

bool sh2JitRunTurbo(struct Sh2* c, unsigned which)
{
	return jitRun(c, which, true, true);
}

bool sh2JitRunNested(struct Sh2* c, unsigned which)
{
	// (syncSlave() asks with the recompiler off too, or with no memory for code: its tables were never set up then.)
	if (!sh2JitOn) {
		return false;
	}
	return Lean ? jitRun(c, which, false, true) : jitRun(c, which, false, false);
}

// A CPU switched out in native code (its catch-up or turn to go on with, jit_resume): its state
// written (jit_mat, as the Exit stub does) and that left behind, so C can step it on.
void sh2JitSettle(struct Sh2* c)
{
	if (c->jit_resume) {
		if (c->jit_mat) {
#if SH2JIT_A64
			MatStub(c, c->jit_snap, c->jit_mat);
#else
			((void (*)(struct Sh2*, uint32_t)) c->jit_mat)(c, c->jit_snap);
#endif
		}
		if (FAST || (Lean && c == &CPU[1])) {
			// (Its place kept, as the Exit stub does.)
			c->jit_again = c->jit_back;
			c->jit_again_pc = c->PC;
			c->jit_again_id = c->Pipe_ID;
			c->jit_again_if = c->Pipe_IF;
			c->jit_again_ts = c->timestamp;
		}
		c->jit_resume = NULL;
	}
}

#else

void sh2CodeReplay(void)
{
}

void sh2JitFrameStart(void)
{
}

void sh2JitInit(const int32_t* next_event_ts)
{
	(void) next_event_ts;
	sh2JitOn = false;
}

void sh2JitEnable(bool on)
{
	(void) on;
}

bool sh2JitRun(struct Sh2* c, unsigned which)
{
	(void) c, (void) which;
	return false;
}

bool sh2JitRunTurbo(struct Sh2* c, unsigned which)
{
	(void) c, (void) which;
	return false;
}

bool sh2JitRunNested(struct Sh2* c, unsigned which)
{
	(void) c, (void) which;
	return false;
}

void sh2JitSettle(struct Sh2* c)
{
	(void) c;
}

void sh2JitStats(uint64_t* blocks, uint64_t* runs, uint64_t* instrs)
{
	*blocks = *runs = *instrs = 0;
}

void sh2JitPrintStats(void)
{
}

void sh2JitCodeRange(uintptr_t* start, uintptr_t* blocks, uintptr_t* end)
{
	*start = *blocks = *end = 0;
}

#ifdef SH2_PARKS
// sh2.c parks an idle slave with or without a recompiler; without one it is never left parked.
void sh2SpinLeave(void)
{
}

bool sh2SpinStays(struct Sh2* c, int32_t until)
{
	(void) c, (void) until;
	return false;
}
#endif

#endif
