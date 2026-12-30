/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The recompiler's structures, which v810jit.inc includes: what its front end and its backend share

enum {
	MAX_INSTS = 48,
	MAX_WORST = 160, // clocks that a block may take at most, so that events don't fall inside so often
	LOOKUP_BITS = 16,
	CODE_SIZE = sizeof(void*) == 8 ? 32 << 20 : 16 << 20, // (32-bit ARM's branches reach 32 MiB)
	STRETCH = 1 << 20, // of which the first three eighths are blocks' bodies, and the rest their cold code
	STRETCHES = CODE_SIZE / STRETCH - 1, // (the stubs come before them)
	SMALL_STRETCH = 88 << 10, // these are to test by
	SMALL_STRETCHES = 3,
	HOT_ROOM = 16 << 10,
	COLD_ROOM = 48 << 10,
	CAREFUL_AFTER = 3, // events in a block before it gets its careful copy
	COMPILE_AFTER = 2,
	IDLE_SAMPLE = 8,   // one event in this many is looked at
	IDLE_NOMINATE = 2, // of those, in a loop
	// Rounds without anything passed over
#ifdef V810_OWN_BUS
	IDLE_GIVE_UP = 1024, // (the bus may take hundreds to be as it was)
#else
	IDLE_GIVE_UP = 16384, // (some loops are busy for thousands before they wait)
#endif
};

// What is left after a JMP to where no block is
#ifdef V810_OWN_BUS
#define AFTER_JUMP V810JIT_AFTER(0x06u << 10)
#else
#define AFTER_JUMP 0x80000000u // (nothing, but told from an event)
#endif

enum Kind {
	K_MOV, K_ADD, K_SUB, K_CMP, K_SHL, K_SHR, K_SAR, K_JMP, K_MUL, K_MULU, K_OR, K_AND, K_XOR, K_NOT, K_MOVI, K_ADDI, K_SETF, K_CMPI,
	K_SHLI, K_SHRI, K_SARI, K_BCOND, K_MOVEA, K_ADDI16, K_JR, K_JAL, K_ORI, K_ANDI, K_XORI, K_MOVHI, K_LOAD, K_STORE, K_STEP, K_END,
};

struct Inst {
	uint32_t pc, imm; // imm: extended; a branch's target
	uint8_t kind, len, r1, r2;
	uint8_t access, cond;
	uint8_t cost;     // what it takes at least on going on
	uint8_t loaded, stored; // as it leaves them
	uint16_t rest;    // the most clocks from its end to the last instruction's start
#ifdef V810_OWN_BUS
	uint32_t after;   // what it leaves for the next (V810JIT_AFTER)
	uint8_t wait, variant; // V810JIT_WAITS and V810JIT_VARIANT, after the one before it
	uint64_t run;     // with the cache off: the fetches from here to the next that has to know the time, if they're asked for here
#endif
};

struct Block;

struct Link {
	uint8_t* site;
	uint8_t* stub;
	uint32_t target; // a key
	struct Block* from;
	struct Block* to;
	struct Link* next; // of those into the same block
	uint32_t number;
};

struct Block {
	uint32_t key, pc, end;
	uint32_t seen;          // up to where it depends on the program: the way on from its end is by what comes there too
	uint32_t before;        // loaded and stored << 8, as they have to be on coming in
	bool valid, careful, idle, uncached;
	uint8_t miss;           // clocks for each word of it that the cache hasn't
	uint8_t fires;
	uint32_t backTo, backAt; // the branch back it ends in, if any (backTo is odd if not)
	uint32_t hits;
	struct Block* twin;     // its careful copy, or the block it's a copy of: they come and go together
	uint8_t* entry;
	uint8_t* late;          // where it goes when something is due inside it: to its twin, once it has one
	struct Link* incoming;
	struct Link* out;
	unsigned outs;
	struct Block* hashNext; // valid or not
	struct Block* stretchNext;
	uint8_t stretch;        // where its code is
	uint32_t size;          // of its code
	uint8_t* bytes;         // what it was compiled from, up to seen
};

struct Lookup {
	uint32_t pc, pad;
	void* code;
#if UINTPTR_MAX == UINT32_MAX
	uint32_t more; // compiled code takes it to be 16 bytes
#endif
};

// Compiled code reaches these from the map's start, by small negative offsets
struct Head {
	V810JIT_BUS* f;
	struct V810* cpu;
	uint8_t* ram;
	struct Lookup* lookup;
	int32_t limit;    // as it was when room was worked out
	int32_t room;     // the clocks to it
	uint32_t flags;   // as the host has them
	uint32_t pc;
	uint32_t after;   // loaded, and stored << 8
	uint32_t link;    // the link that compiled code left by, plus one
	uint32_t info;    // a helper's: clocks not taken from room yet, and those the block needs after it << 16
	uint32_t raw;     // left with everything in place already
	uint8_t wrote;    // a store was made
};

struct Jit {
	struct Head h __attribute__((aligned(64)));
	uint8_t map[V810JIT_RAM_SIZE >> V810JIT_PAGE];
	V810JIT_BUS* f;
	struct Lookup* lookup;
	uint8_t* code;
	uint8_t* start; // past the stubs
	uint8_t* hot;
	uint8_t* hotEnd;
	uint8_t* cold;
	uint8_t* coldEnd;
	struct Block* hash[1 << 12];
	struct Block* in[STRETCHES]; // by stretch, valid or not
	uint32_t live[STRETCHES];    // bytes of code in use there
	unsigned stretch, stretches, used; // the one being filled, how many there may be, and how many were begun
	uint32_t stretchSize;
	const struct Block* pinned;  // it gets a careful copy now
	struct PageNode {
		struct Block* block;
		struct PageNode* next;
	}* pages[V810JIT_RAM_SIZE >> 10];
	struct Link** links; // by number
	uint32_t linkCount, linkCap, linkSpare;
	uint8_t seen[1 << LOOKUP_BITS];
	uint32_t next;       // where the exact processor gets to without a branch
	uint32_t trap;       // the address trap's: no block goes over it
	uint32_t idle[64];   // branches whose loops look like waiting ones, and those that weren't
	uint32_t notIdle[64];
	uint16_t idleRounds[64];
#ifdef V810_OWN_BUS
	struct Loop {
		uint32_t to, at, hits; // where it goes back to, the branch that does, and how often an event found it there
	} loops[1024];             // outside the RAM, by every 16 bytes of them
#endif
	bool killed;
	bool ops;            // its blocks are operations (v810ops.inc)
	void (*enter)(void* map, void* code);
	bool stats;
	uint64_t compiled, carefuls, revived, kills, reclaims, flushes, entries, stepped, exits[4], refused[8], ends[64], skips, helped[V810JIT_KINDS * 2];
};

#define HEAD(field) ((int) offsetof(struct Head, field) - (int) offsetof(struct Jit, map))

// A block is known by its address, by whether the instruction cache is off, and by whether loads or stores went right
// before it if it starts with another, which then takes another time: that's in the top four bits, by which the
// addresses of programs don't differ
enum { VARIANT_UNCACHED = 8 };
#define JUMP_UNCACHED ((uint32_t) VARIANT_UNCACHED << 28 | 1) // from an address to what a JMP looks for (jumpKey), and back

static inline uint32_t keyOf(uint32_t pc, unsigned variant) {
	return pc ^ variant << 28;
}

static inline uint32_t pcOf(uint32_t key) {
	return V810JIT_PC_OF(key);
}

#ifndef V810_OWN_BUS
static uint32_t jitKey(const V810JIT_BUS* f, uint32_t pc, bool loaded, unsigned stored);
#endif

static inline uint32_t lookupAt(uint32_t pc) {
	return (pc >> 1 ^ pc >> 17) & ((1u << LOOKUP_BITS) - 1);
}

static struct Link* jitNewLink(struct Jit* j, struct Block* from, uint32_t target, uint32_t* number);

// Helpers, called from compiled code. Bit 32 of what they return: leave.
static uint64_t jitHelpLoad(V810JIT_BUS* f, uint32_t a, uint32_t kind);
static uint64_t jitHelpStore(V810JIT_BUS* f, uint32_t a, uint64_t kindAndValue);
static uint64_t jitHelpWritten(V810JIT_BUS* f, uint32_t a, uint32_t size);
static uint64_t jitHelpStep(V810JIT_BUS* f, uint32_t pc, uint32_t next);
static uint64_t jitHelpAgain(V810JIT_BUS* f, uint32_t from);
#ifdef V810_OWN_BUS
static uint64_t jitHelpMiss(V810JIT_BUS* f, uint32_t a, uint32_t ahead);
#ifdef V810JIT_PROGRAM
static uint64_t jitHelpRun(V810JIT_BUS* f, uint32_t a, uint64_t run);
static uint64_t jitHelpJumped(V810JIT_BUS* f, uint32_t a, uint32_t none);
#endif
#endif

// Backends: code of the host's own (v810jit-a64.inc), and operations (v810ops.inc)
#if V810JIT_NATIVE
static bool backendInit(struct Jit* j);
static void backendFree(struct Jit* j);
static bool backendCompile(struct Jit* j, struct Block* b, const struct Inst* in, unsigned count, unsigned worst);
static void backendLink(uint8_t* site, const void* to);
static uint32_t backendFlags(uint32_t psw);  // to the host's
static uint32_t backendPsw(uint32_t flags);  // and back
#endif
#if V810JIT_OPS
static bool opsInit(struct Jit* j);
static bool opsCompile(struct Jit* j, struct Block* b, const struct Inst* in, unsigned count, unsigned worst);
static void opsLink(uint8_t* site, const void* to);
#endif

#if V810JIT_NATIVE && V810JIT_OPS
#define EITHER(j, native, ops_) ((j)->ops ? (ops_) : (native))
#elif V810JIT_OPS
#define EITHER(j, native, ops_) (ops_)
#else
#define EITHER(j, native, ops_) (native)
#endif

static inline void linkTo(const struct Jit* j, uint8_t* site, const void* to) {
	(void) j;
	EITHER(j, backendLink(site, to), opsLink(site, to));
}

static inline uint32_t flagsOf(const struct Jit* j, uint32_t psw) {
	(void) j;
	return EITHER(j, backendFlags(psw), psw & 15);
}

static inline uint32_t pswOf(const struct Jit* j, uint32_t flags) {
	(void) j;
	return EITHER(j, backendPsw(flags), flags);
}

// Operations can't have Z and S both set, which only a program that puts them there itself does
static inline bool oddFlags(const struct Jit* j, uint32_t psw) {
	(void) j;
	(void) psw;
	return EITHER(j, false, (psw & (V810_Z | V810_S)) == (V810_Z | V810_S));
}
