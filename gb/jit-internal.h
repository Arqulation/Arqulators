/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_GB_JIT_INTERNAL_H
#define ARQULATORS_GB_JIT_INTERNAL_H

#include "jit.h"

// The recompiler's own structures (blocks, links, sites) and what jit.c and the backends share. Laid
// out as arqGBA's (its src/cpu/jit-internal.h), less what only the GBA needs: the prefetch buffer,
// wait states and ARM's two instruction sets. Code is compiled from the cartridge's ROM, the work
// RAM and high RAM, whose code maps follow arqGBA's.

enum {
	MAX_BLOCK_INSTS = 64,
	// The code memory's stretches come from it in slots of this size (jit-layout.h's STRETCH)
	JIT_SLOT = 1 << 20,
	LOOKUP_BITS = 16,
	LOOKUP_SIZE = 1 << LOOKUP_BITS,
	// The code memory. A full one is emptied (gbJitFlush); a cartridge's code is at most a few MiB
	// compiled, so that is rare.
	CODE_SIZE = 16 << 20,
	MARKS_PER_MIB = 8,
	BLOCK_HASH_SIZE = 1 << 16,
};

// How the compiled code covering a byte of work or high RAM depends on it, as arqGBA's code maps: its bits
// are compiled in, it's a patchable instruction's operand, it's only looked at past a block's end,
// or it's checked when it runs. CODE_MAP_FIELD is set with them on a byte that is an operand of an
// instruction that can be compiled patchable (patchField), so a write there keeps the shape.
enum {
	CODE_MAP_BAKED = 1,
	CODE_MAP_PATCHABLE = 2,
	CODE_MAP_TAIL = 3,
	CODE_MAP_CHECKED = 4,
	CODE_MAP_KIND = 7,
	CODE_MAP_FIELD = 8,
};

enum {
	MAX_FORMS = 4,
	FORM_SET_BITS = 11,
	FORM_SETS = 1 << FORM_SET_BITS,
};

enum ExitReason {
	// Stopped at an instruction boundary inside a block; exitPc is valid.
	EXIT_CHECK,
	// A branch target wasn't in the lookup table.
	EXIT_LOOKUP,
	// A direct branch that isn't linked yet; exitLink is the link to patch.
	EXIT_LINK,
	// Stopped before an instruction compiled code leaves to the interpreter.
	EXIT_STEP,
	// A careful copy's check left the state as it is, PC included.
	EXIT_EXACT,
};

// Keys combine the address with what else decides the code there and its timing: bit 16 is set at
// double speed (an M-cycle is 2 dots, not 4), and from bit 17 up is which 4 KiB of the ROM is mapped
// at the address.
// A block's key: its PC, whether the CPU runs at double speed, and which 4 KiB it was compiled from:
// the ROM's pages by number, the work RAM's from RAM_PAGE, high RAM's at HRAM_PAGE.
enum { RAM_PAGE = 0x7FF0, HRAM_PAGE = RAM_PAGE + (GB_SIZE_WRAM >> 12) };

// RAM code is told apart by its offset in work RAM, high RAM following it from GB_SIZE_WRAM.
enum { RAM_CODE_SIZE = GB_SIZE_WRAM + 0x80 };

static inline uint32_t blockKey(uint32_t pc, uint32_t romPage, bool fast) {
	return pc | (uint32_t) fast << 16 | romPage << 17;
}

static inline uint32_t keyPc(uint32_t key) {
	return key & 0xFFFF;
}

static inline bool keyFast(uint32_t key) {
	return key >> 16 & 1;
}

static inline uint32_t keyRomPage(uint32_t key) {
	return key >> 17;
}

static inline uint32_t lookupHash(uint32_t key) {
	return (key ^ (key >> 13)) & (LOOKUP_SIZE - 1);
}

struct LookupEntry {
	uint32_t key;
	uint32_t pad;
	void* entry;
};

// An instruction as the compiler sees it.
struct Inst {
	uint16_t address;
	uint8_t op;
	// A CB-prefixed instruction's second byte
	uint8_t cb;
	uint8_t length;
	// Its immediate byte or word
	uint16_t imm;
	// Compiled to read its operand from work RAM as it runs (arqGBA's patchable), or for each form
	// its bytes have had.
	bool patchable;
	const struct Poly* poly;
};

// An instruction the game keeps rewriting, compiled to run whichever of the forms seen there it
// currently holds: each form's bytes (the first in the low byte) and the bits that tell them apart;
// a patchable form reads its operand when it runs, so its operand doesn't count. sameLength: all the
// forms are as long, so the block can go on past them.
struct Poly {
	int count;
	struct Inst forms[MAX_FORMS];
	uint32_t ops[MAX_FORMS];
	uint32_t masks[MAX_FORMS];
	bool sameLength;
};

// The forms seen at an instruction the game keeps rewriting, most recent first.
struct FormSet {
	// Its offset in the work RAM plus one; 0 when the slot is free.
	uint32_t at;
	uint32_t ops[MAX_FORMS];
	uint8_t count;
	// Forms that had to make room for another. Past a limit, the instruction is compiled as it
	// stands and thrown away when it changes, like other code.
	uint8_t dropped;
};

#include "jit-decode.h"

struct Block;

struct Link {
	uint8_t* site;
	uint8_t* stub;
	uint32_t targetKey;
	// Leaves a block's check for its careful copy, at an instruction index.
	bool careful;
	int index;
	struct Block* from;
	struct Block* to;
	struct Link* nextIncoming;
	// A rewritten instruction holds a form its block wasn't compiled for (emitPoly).
	bool formMiss;
};

// Where a memory access in compiled code came from, so that what asks for the PC during a slow
// access gets it (the wave channel does).
struct Site {
	// The call's return address, and the PC as the access sees it: past the instruction's bytes.
	const uint8_t* ret;
	uint16_t pc;
};

// A compiled run of instructions, entered at its first.
struct Block {
	// Times a check fired in it before it had a careful copy (jit.c: CAREFUL_AFTER), counted from the
	// frame in firesFrom.
	uint8_t checkFires;
	uint32_t firesFrom;
	uint32_t key;
	// The addresses it runs from and to
	uint16_t pc;
	uint32_t end;
	bool valid;
	// Whether this is a careful copy, which looks for events before each instruction and lets them
	// run there. Entries are where each instruction's code starts.
	bool careful;
	// A block's careful copy, and the copy's block
	struct Block* twin;
	struct Block* parent;
	uint8_t** entries;
	// Instructions in it, and where each starts, in bytes from pc
	int count;
	uint8_t offsets[MAX_BLOCK_INSTS];
	// Its host code
	uint8_t* entry;
	// Where its cold code starts
	uint8_t* cold;
	// Jumps into it from other blocks, and its own jumps out
	struct Link* incoming;
	struct Link* out;
	int outCount;
	// The hash chain, and the list of every block
	struct Block* hashNext;
	struct Block* allNext;
	// The bytes of code it took, body and cold code
	uint32_t codeBytes;
	// Made from work RAM: its offset there, the bytes it was made from (for revive), and the list of
	// blocks waiting to be revived. stop: the offset past the bytes it looked at, past its last
	// instruction the next one's (CODE_MAP_TAIL).
	bool ram;
	uint32_t ramOffset;
	uint32_t stop;
	uint8_t* bytes;
	struct Block* dormantNext;
	// One bit per instruction: compiled to read its operand as it runs, or for each form its bytes
	// have had.
	uint64_t patchable;
	uint64_t polymorphic;
	// Each instruction's operand bytes that can be compiled patchable (gbJitPatchField).
	uint8_t fields[MAX_BLOCK_INSTS];
	// The idle span (see jit.c) this block lies in, plus one, or 0, worked out again when the spans
	// change (idleSpanGen); and whether it was compiled as an idle loop's head, with the check that
	// leaves for the run loop at its start.
	uint8_t idleSpan;
	uint32_t idleSpanGen;
	bool idleHead;
};

// A loop the CPU was seen going round twice the same way: from the same state back to it, in the
// same number of dots, with the second time reading and writing just as the first. As long as what
// it reads before writing is unchanged, each time round is the same until an event comes. As
// arqGBA's.
enum {
	IDLE_LOOPS = 32,
	IDLE_READS = 8,
	// The instructions a probe follows looking for two times round.
	IDLE_PROBE_STEPS = 128,
	// Each time round's reads and writes of memory that can change.
	IDLE_ACCESSES = 32,
	IDLE_SPANS = 64,
	IDLE_HEADS = 8,
	// Events landing in a loop this many times in a frame make its head an idle head; a head where
	// this many probes skipped nothing stops being one.
	IDLE_NOMINATE = 16,
	IDLE_GIVE_UP = 64,
	// A waiting loop spans at most this many bytes of code.
	IDLE_SPAN_BYTES = 1024,
};

// The CPU state a time round starts from.
struct IdleState {
	uint16_t pc;
	uint16_t sp;
	uint8_t a, f, b, c, d, e, h, l;
	bool ime;
	uint8_t mcycle;
};

struct IdleRead {
	uint16_t address;
	uint8_t value;
};

struct IdleAccess {
	uint16_t address;
	uint8_t value;
	bool write;
};

struct IdleLoop {
	bool valid;
	struct IdleState start;
	int32_t period;
	// What a time round reads without having written it first, and what it writes.
	int reads;
	struct IdleRead read[IDLE_READS];
	int writes;
	struct IdleRead write[IDLE_READS];
};

// Whether compiled code for the block with this key starts by checking for events since the run
// loop last looked at it as an idle loop's head.
bool gbJitIsIdleHead(const struct Jit*, uint32_t key);

// The blocks over each 256 bytes of work RAM.
struct PageNode {
	struct Block* block;
	struct PageNode* next;
};
enum { RAM_PAGE_SHIFT = 8 };

struct GbJitBackend;

struct Jit {
	struct GB* gb;
	const struct GbJitBackend* backend;
	// Whether the code memory can hold code the host runs.
	bool executable;
	uint8_t* code;
	uint8_t* codeEnd;
	size_t codeSize;
	uint8_t* codeStart;
	uint8_t* codeNext;
	// Blocks' bodies are kept apart from their cold code (jit-layout.h): the end of the bodies' part
	// of the stretch being filled, the cold cursor and the end of its part.
	uint8_t* hotEnd;
	uint8_t* coldNext;
	uint8_t* coldEnd;
	uint8_t* hotMark;
	uint8_t* coldMark;
	int currentSlot;
	struct StretchMark {
		uint8_t* start;
		uint8_t* hotEnd;
	}* marks;
	int markCount;
	int markCap;
	uint8_t* freshNext;
	// Bumped whenever compiled code goes away, so the run loop knows what it held on to may be gone.
	uint64_t codeEpoch;

	struct LookupEntry* lookup;
	struct Block* hash[BLOCK_HASH_SIZE];
	struct Block* allBlocks;
	// Sites by return address, an open hash that doubles when half full.
	struct Site* sites;
	uint32_t siteCount;
	uint32_t siteCap;

	bool flushRequested;
	// The interpreter runs instead of compiled code (gbJitSetInterpreter)
	bool interpret;
	// Instructions the interpreter still has to run after compiled code left, and a time it runs
	// until.
	int steps;
	uint32_t stepUntil;
	bool stepping;
	// A careful copy's check ran what comes before an instruction (gbCpuBoundary) and then couldn't go
	// on: the run loop steps that instruction without running it again.
	bool boundaryDone;
	bool first;
	// Block starts stepped through instead of compiled, being met for the first time; how many times
	// each (by lookup slot) has been; and the straight line being stepped through.
	uint8_t seenCount[LOOKUP_SIZE];
	uint32_t coldPc;
	int coldLeft;
	// Where the CPU comes back to at a point no branch chose, after the interpreter stepped up to an
	// event.
	bool midResume;
	// The ROM's pages the CPU could read straight (bits 0-7), and where the first four were mapped,
	// when blocks were last compiled: links between blocks rely on both.
	uint32_t romReadable;
	const uint8_t* lowMap[4];

	// Shared routines
	int (*enter)(struct GB*, void* entry);
	uint8_t* exitRoutine;
	uint8_t* spillRoutine;
	uint8_t* reloadRoutine;
	uint8_t* dispatchPc;
	uint8_t* dispatchKey;
	// The dispatch routine's miss path: an empty lookup entry points here.
	uint8_t* lookupMiss;
	uint8_t* exitLinkRoutine;
	// read, write, push, pop, and on the original Game Boy the OAM bug's (enum MemKind)
	uint8_t* memRoutines[6];
	// The same going straight to gbRead and gbWrite, for I/O registers
	uint8_t* slowRoutines[2];
	uint8_t* daaRoutine;
	// LDH A,(41) and LDH A,(44): STAT and LY read straight while the PPU has nothing to catch up
	uint8_t* statRoutine;
	uint8_t* lyRoutine;

	uint64_t compiled;
	uint64_t hotBytes, coldBytes, wastedBytes;
	uint64_t carefulCompiles, carefulBytes;
	uint64_t carefulAtFlush;
	uint64_t carefulPutOff;
	uint64_t deferred;
	uint64_t flushes;
	uint64_t flushReasons[2];
	uint64_t stepped;
	uint64_t midSteps;
	uint64_t entries;
	uint64_t exits[5];
	uint64_t carefulChecks;
	// Why careful copies' checks left: the run's end, the run loop's own reasons, an interrupt taken or
	// the CPU stopped, the instruction left to the interpreter; and EI's helper leaving.
	uint64_t carefulLeaves[4];
	uint64_t eiLeaves;
	// EXIT_LOOKUP to code not compiled, to a block not in the table, to none; and interrupts careful
	// checks took.
	uint64_t lookups[3];
	uint64_t interrupts;
	uint64_t slowAccesses;
	// gbJitSlowRead's and gbJitSlowWrite's addresses, by 4 KiB
	// Work and high RAM compiled code was made from (arqGBA's code maps), by RAM offset: a mark for
	// each byte a block's instructions cover, the blocks by page, how many blocks each 4 KiB holds
	// (writes to those go through gbWrite, which sees the marks), and blocks gone with their bytes, to
	// revive.
	uint8_t codeMap[RAM_CODE_SIZE];
	struct PageNode* pages[(RAM_CODE_SIZE + (1 << RAM_PAGE_SHIFT) - 1) >> RAM_PAGE_SHIFT];
	uint32_t pageBlocks[(RAM_CODE_SIZE + 0xFFF) >> 12];
	struct Block* dormant[BLOCK_HASH_SIZE];
	// For each byte: the value last compiled there, and how many times it has been rewritten since
	// (jit.c's PATCH_THRESHOLD); rewrites that changed more than a patchable operand, each soon after
	// the one before, and the frame of the last one (SPLIT_THRESHOLD, REWRITE_FRAMES).
	uint8_t smcByte[RAM_CODE_SIZE];
	uint8_t smcCount[RAM_CODE_SIZE];
	uint8_t smcShapes[RAM_CODE_SIZE];
	uint16_t smcShapeFrame[RAM_CODE_SIZE];
	struct FormSet formSets[FORM_SETS];
	uint64_t codeWrites, invalidations, revived, patchWrites, patchableCompiles, formMisses, hramCompiles;

	// Idle loops (jit.c), as arqGBA's: those learnt; loops compiled code may go round, from a block
	// ending in a jump back to an earlier block (the head) through that jump, as block keys, with how
	// many times events ran in one of their blocks this frame; the heads compiled to leave for the
	// run loop once events have run since it last looked (idleCheck), with the probes made at each
	// and the times round skipped there; and heads that never skipped, which aren't made heads again
	// until a flush.
	struct IdleLoop idleLoops[IDLE_LOOPS];
	int idleNext;
	struct {
		uint32_t head;
		uint32_t end;
		uint32_t hits;
		uint32_t frame;
	} idleSpans[IDLE_SPANS];
	int idleSpanNext;
	uint32_t idleSpanGen;
	struct {
		uint32_t key;
		uint32_t probes;
		uint32_t skips;
	} idleHeads[IDLE_HEADS];
	uint32_t idleRejected[IDLE_HEADS];
	int idleRejectedNext;
	// While probing: which time round it is (1 or 2), each one's accesses, and whether anything
	// rules the loop out.
	int idleLap;
	int idleAccesses[2];
	struct IdleAccess idleAccess[2][IDLE_ACCESSES];
	bool idleBad;
	// Arrivals by a hash of their state. A probe is made only at a state seen before, since an idle
	// loop comes round again and again; a failed probe puts off the next one at that state.
	struct {
		uint32_t hash;
		uint8_t wait;
		uint8_t fails;
	} idleSeen[256];
	uint64_t idleProbes, idleFound, idleSkips, idleDots, idleNominated;
	uint64_t slowPages[2][16];
};

enum MemKind {
	// The address in, a pointer to the byte out
	MEM_READ,
	// The address in; the byte from jitByte
	MEM_WRITE,
	// A word pushed, and popped
	MEM_PUSH,
	MEM_POP,
	// On the original Game Boy, for the OAM bug: a read as its address register steps (LD A,(HL+) and
	// LD A,(HL-)), as MEM_READ; and a 16-bit register in OAM stepping (INC rr, DEC rr), its old value
	// in, called only for one in FE00-FEFF.
	MEM_READ_STEP,
	MEM_STEP,
};

void gbJitRecordSite(struct Jit*, const uint8_t* ret, uint16_t pc);
// The code a block's key was made from, as memory holds it now.
const uint8_t* gbJitCodeAt(const struct GB*, uint32_t key);
// The bytes of an instruction that compiled code can read from work RAM as it runs, a bit each from
// bit 1 (its operand); 0 for one that isn't compiled that way (arqGBA's patchField).
uint8_t gbJitPatchField(const struct Inst*);
// The key a direct jump from a block to target links to, or ~0 where it's looked up as it runs.
uint32_t gbJitLinkKey(const struct Jit*, const struct Block* from, uint16_t target);

// Where a load in a waiting loop reads: an address in the instruction, or one in BC, DE, HL or
// FF00 plus C.
enum {
	IDLE_FIXED,
	IDLE_BC,
	IDLE_DE,
	IDLE_HL,
	IDLE_HIGH_C,
};

// A load a waiting loop makes that is checked as it runs (jit-compile.h's idleExit): where from
// (IDLE_FIXED and the others), and the address for IDLE_FIXED.
struct IdleLoad {
	uint8_t base;
	uint16_t address;
};
// With ARQ_GB_PERFMAP set, names generated code for perf in /tmp/perf-<pid>.map.
void gbJitNameCode(const void* start, const void* end, const char* name);
void gbJitNameBlock(const struct Block*, const void* bodyEnd, const void* cold, const void* end);

// Backend
// What makes blocks into something the host can run: the host CPU's own (a64/, a32/ or x64/), which
// makes code, or the block interpreter (ops/), which any host has.
struct GbJitBackend {
	bool (*init)(struct Jit*);
	bool (*compile)(struct Jit*, struct Block*, struct Inst* insts, int count);
	void (*patchJump)(uint8_t* site, const void* target);
	// Called when the code memory is empty again (at start and after a flush); codeNext is where
	// blocks begin.
	void (*reset)(struct Jit*);
};
#if GB_JIT_NATIVE
extern const struct GbJitBackend gbNativeBackend;
#endif
extern const struct GbJitBackend gbOpsBackend;
// For jit-layout.h when the code memory is full: here always NULL, and the caller flushes.
uint8_t* gbJitReclaimSlot(struct Jit*);

// Runtime helpers called from generated code
void gbJitSlowRead(struct GB*, uint32_t address);
void gbJitSlowWrite(struct GB*, uint32_t address);
void gbJitSlowPush(struct GB*, uint32_t value);
void gbJitSlowPop(struct GB*, uint32_t unused);
void gbJitSlowReadStep(struct GB*, uint32_t address);
void gbJitSlowStep(struct GB*, uint32_t address);
void gbJitHelperDaa(struct GB*);
enum {
	CAREFUL_RUN,
	CAREFUL_LEAVE,
	CAREFUL_GOTO,
};
int gbJitHelperCareful(struct GB*, const struct Block*, uint32_t pc);
int gbJitHelperEi(struct GB*, uint32_t xDots);

#endif
