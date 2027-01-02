/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A recompiler for x86e.inc's 80386, 80486 and Pentium, for the machine that includes this after it: x86jRun does what x86eRun does, to the clock.
// Besides what x86e.inc asks for, the machine defines
//   X86J_RAM, X86J_RAM_SIZE          the host's address of the memory, and its size; X86J_IS_RAM(at): there is some at this address
//   X86J_CODE(at)                    if it's there: the host's address of what is read here where X86J_IS_RAM isn't so, when code in it can be compiled
//                                   (a ROM, or RAM over one), or NULL. Fetching from it takes no time, or x86e.inc has X86P_FETCH for that
//   X86J_LINES                       the address lines let through, as a mask
//   X86J_STORE(at, n, data, left, rest)   if it's there: a write to a device with so many clocks left before it, of which more than `rest` have to be
//                                   left after it. The clocks it took, which are spent later with the block's; 0 when it isn't done and has to be as others
//   X86J_QUICK(at, n, data, left, rest)   if it's there: does such a write when it is one of those a program does most and nothing is in its way,
//                                   and says whether it did. It takes X86J_QUICK_CLOCKS
//   X86J_LEFT()                      the clocks that can pass with nothing happening that the CPU could see, less than 1 << 30
//   X86J_SLACK                       more clocks than any access of four bytes takes besides the instruction's own
//   X86J_PORT(port, write)           whether a port does nothing to the processor but its interrupt line
//   X86J_TOUCHED(page)               a page of 4 KB is about to be written, for as long as x86jForgetWrites isn't called
// and calls x86jRemap when X86J_IS_RAM or X86J_CODE changes but for the lines, and x86jWritten when anything but compiled code writes to a page x86jHasCode says has some.
//
// How it stays exact: a block of compiled code runs only when nothing can happen before it ends, and anything out of the ordinary (a fault, an
// instruction it doesn't know, a device that could need more time than there is) leaves it before the instruction, which x86e.inc then
// runs. So compiled code only ever does what is plain, and there is one place that says what the rest does.
//
// Written with emit/'s generators through the few operations in x86j-a64.h, x86j-a32.h and x86j-x64.h. The program's registers have the host's for good. Its
// flags are worked out only when something looks at them: until then the operands are kept, where they are if nothing overwrites them.
//
// The Pentium's clocks depend on what its pipes are doing (x86t.inc). So a block is for what they do where it starts, and all that follows is
// known when it is compiled; what they do at each of its ends is written down there.

// Where there is no generator for the host, or X86J_OPS says that no code can be made there, blocks are rows of operations that C runs (x86j-ops.h):
// slower than code, but still several times as fast as the interpreter.

#define X86J_HERE 1
#if !defined(X86J_OPS) && !((defined(__x86_64__) || defined(__aarch64__) || (defined(__arm__) && defined(__ARM_ARCH) && __ARM_ARCH >= 7)) && defined(__linux__))
#define X86J_OPS
#endif
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#ifndef X86J_OPS
#include <sys/mman.h>
#endif
#ifdef X86J_OPS
struct Emitter { uint8_t *start, *p, *end; };
#elif defined(__aarch64__)
#include "a64/emit.h"
#elif defined(__arm__)
#include "a32/emit.h"
#else
#include "x64/emit.h"
#endif

enum {
	X86J_CODE = 32 << 20, X86J_BLOCKS = 1 << 16, X86J_HASH = 1 << 15, X86J_LOOKUP = 1 << 14, X86J_MOST = 32, X86J_VIEWS = 1 << 10, X86J_PIPES = 1 << 12,
	X86J_COST = 160,                 // the clocks a block may take, but for its last instruction
#ifdef X86J_OPS
	X86J_ROOM = 192 << 10,           // of code memory, more than any block takes
#else
	X86J_ROOM = 48 << 10,
#endif
	X86J_AFTER = 6,                  // times a place is come to before it is compiled
	X86J_LOOSE = 24,                 // fields of a block that are read when it runs
	X86J_UNSTABLE = 24,              // times an instruction is rewritten before it is left to the interpreter
};
// Registers as the backends know them: the program's eight, three to work with, and the flags' operands (a, b, a result, a step's result)
enum { J_T0 = 8, J_T1, J_T2, J_A, J_B, J_R, J_S };
enum X86jOp { J_ADD, J_SUB, J_AND, J_OR, J_XOR, J_SHL, J_SHR, J_SAR, J_ROR };
enum X86jCond { J_EQ, J_NE, J_LO, J_HS, J_LS, J_HI, J_LT, J_GE, J_LE, J_GT };                    // (each pair is one and its opposite)
enum { J_CALL_READ, J_CALL_WRITE, J_CALL_MODIFY, J_CALL_SETTLE, J_CALL_MAP, J_CALL_PORT, J_CALL_SEGMENT, J_CALL_MATH, J_CALL_FLOAT, J_CALL_FLAGS, J_CALL_INTERRUPT, J_CALL_STRING, J_CALL_VECTOR, J_CALL_MANY, J_CALL_SEEK, J_CALLS };
// (MOVED: a segment isn't what the block was made for; RETIRED: its bytes have changed since, and others still jump to it)
enum X86jReason { J_LINK = 1, J_LINK_AWAY, J_RETIRED, J_MOVED, J_LOOK, J_BAIL, J_SHORT };
// Where flags come from: HELD ones are in Frame.flags
enum X86jKind { J_HELD, J_ADDED, J_CARRIED, J_SUBBED, J_BORROWED, J_LOGIC, J_SHLED, J_SHRED, J_SARED, J_TIMES, J_MULTIPLIED, J_SHLDED, J_SHRDED, J_DYNAMIC = 15 };
enum { J_STEP_NONE, J_STEP_UP, J_STEP_DOWN, J_STEP_DYNAMIC = 15 };

struct X86jEntry { uint32_t ip, view; uint64_t code; };   // (16 bytes everywhere)
// What compiled code reads and writes, at the start of the code memory so that it is near
struct X86jFrame {
#ifdef X86J_OPS
	uint32_t r[8], t[3], a, b, c, s;          // (all registers as J_T0 and the others number them: the operations work on them here)
#endif
	uint8_t *ram, *readable, *writable;       // and a byte for each page there could be: 0, it can just be read or written
	struct X86jEntry *lookup, *far;           // by ip and view, and in real mode by ip, segment and world
	uint32_t (*tlb)[2];
	uint32_t at, how, data;                   // a helper's operands, and what it read
	uint32_t irq;                             // an interrupt waits to be let
	uint32_t moved;                           // a segment that was loaded isn't of the kind the view has
	uint32_t to;                              // where a call goes, meanwhile
	uint32_t site;                            // the jump that a link is wanted for, from the start of the code
#ifndef X86J_OPS
	uint32_t r[8];
	uint32_t a, b, c, s;
#endif
	uint32_t kind;                            // the flags', and above it a step's: INC and DEC leave the carry as it was
	int32_t left;
	uint32_t ip, view, flags;
	uint32_t base[6], selector[6];
	uint32_t last[6][3];                      // where an operand of 1, 2 and 4 bytes may start at most
	uint32_t first[6];                        // and at least: in one that goes down that is above its limit
	uint32_t pipe;                            // what the Pentium's pipes do, by its number
	uint32_t system[3];                       // LDTR, TR and CR0 as they were on entering: nothing here changes them
};

struct X86jBlock {
	uint32_t ip, view, at, size;              // where it starts, in what the code segment and the mode were (with what the pipes do above X86J_VIEWS), by its physical address, and its bytes
	uint8_t *checked, *entry, *stale;         // (checked: from another page, first whether this one is still where it was)
	int32_t hash, page[2];                    // the next in each list
	uint16_t cost;
	uint8_t looseCount;
	bool dead, none;                          // (none: its first instruction is the interpreter's)
	struct { uint16_t at, size; } loose[X86J_LOOSE];   // the fields that aren't in the code
};

enum { J_ABOUT = 6 * 4 * 2 + 6 + 2, X86J_KNOWN = 64 };
struct X86jKnown { uint8_t about[J_ABOUT]; uint32_t kinds[6], view; };   // (view 0: nothing yet)
struct X86jView { uint32_t mode, base, limit, lines, cpu, world, next; };   // (world: the first view that differs only in where it starts)
enum { J_BIG = 1, J_BIG_STACK = 2, J_LATER = 4, J_PAGED = 8, J_USER = 16, J_GUARDED = 32, J_TRUSTED = 64, J_IN_REAL = 128, J_SEGMENTS = 8 };
// (GUARDED: a supervisor's writes too; TRUSTED: CLI and STI are let; IN_REAL: real mode, as it is after a reset, or with PAGED, which that
// never has, virtual-8086 mode)
static inline bool x86jVirtual_(uint32_t mode) { return (mode & (J_IN_REAL | J_PAGED)) == (J_IN_REAL | J_PAGED); }
enum { J_FLAT, J_REAL, J_LIMITED, J_DOWN, J_NOWHERE = J_DOWN };   // of a segment, with from bit 2 on whether it can be read and written: NOWHERE is a DOWN that can't

static struct X86jFrame* x86jFrame_;
static struct {
	uint8_t *code, *next, *end, *start;
	void *enter, *leave;
	struct X86jBlock* blocks;
	int32_t count, hash[X86J_HASH];
	uint8_t seen[1 << 16];
	uint32_t pages;                           // of the memory
	int32_t* pageBlocks;
	uint8_t* hasCode;                         // for each page
	uint8_t** baked;                          // a bit for each byte compiled as it was
	uint8_t** rewritten;                      // and how often it has been written since
	uint8_t* spare;                           // what is readable in the odd megabytes, while the 21st address line is off
	bool spared;                              // (and nothing has changed there since)
	struct X86jView views[X86J_VIEWS];
	uint32_t viewCount, view, lines, viewHash[256];
	uint32_t turned;                          // the segment another view is for
	struct { uint32_t from, to; } turns[256]; // from a view, by what a segment is now, to another (0: not known)
	uint32_t part;                            // a string has stopped part of the way: one more than what the pipes do after it
	uint64_t pipes[X86J_PIPES];               // what the Pentium's pipes have been found to do: the first is nothing
	uint32_t pipeCount;
	uint16_t pipeNext[X86J_PIPES], pipeHash[1 << 10];
	uint8_t about[J_ABOUT];                   // the segments the view and the frame are for
	uint32_t kinds[6];                        // and what each is in a view's mode
	struct X86jKnown known[X86J_KNOWN];       // the same for others there were, by what they are
	bool real;                                // which was real mode's, or like it
	uint64_t done;                            // the clocks spent in compiled code so far
	int32_t from;                             // the clocks there were when `left` was last set
	bool failed, ready, fresh;                // (fresh: a jump has just been made, or a block left)
} x86j_;

// --- Emitting

struct X86jPlace { enum { J_NONE, J_OWN, J_REG, J_CONST } how; int reg; uint32_t value; };
struct X86jFlags {
	uint8_t kind, n, count;
	uint8_t step, stepSize;
	struct X86jPlace a, b, r, s;
};
struct X86jInst {
	uint32_t ip, at, imm, disp;
	uint16_t op;                              // 0x100 more for those after 0Fh
	uint8_t length, prefixes, others, size, n;   // (others: the prefixes that aren't for a size)
	bool repeats, differs;            // a string instruction again and again; for as long as what it compares differs
	uint8_t mode, reg, rm, segment, scale;
	int8_t base, index, over;
	uint8_t immAt, immSize, dispAt, dispSize;
	bool narrow, memory, looseImm, looseDisp; // (16-bit addresses; fields the program rewrites, to be read when it runs)
	uint16_t cost;                            // the most clocks it takes, its prefixes' with them
	uint8_t less, more;                       // and how many fewer when it doesn't jump, and when it does
	uint8_t sib;
	uint16_t far;                             // protected mode's jump between segments: the selector
};
struct X86jCold { enum { J_COLD_READ, J_COLD_WRITE, J_COLD_MODIFY, J_COLD_MAP, J_COLD_BAIL, J_COLD_MOVED } what; uint8_t *site, *back; int d, address, data; uint32_t how; int inst; struct X86jFlags flags; };
struct X86jLink { uint8_t* site; uint32_t ip, pipe; bool away; };
static struct {
	struct Emitter e;
	struct X86jInst insts[X86J_MOST];
	struct X86jCold cold[X86J_MOST * 8];
	struct X86jLink links[4];
	unsigned count, colds, linkCount, now;
	uint32_t before[X86J_MOST + 1], cost, mode, next, limit, view, world, cpu, page, base;   // (the page by its linear address)
	uint32_t pipes[X86J_MOST + 1];            // what the pipes do before each, and after the last
	struct X86jFlags flags;
} j_;
static inline bool x86jPentium_(void) { return (j_.cpu & 3) >= X86_PENTIUM; }

#if defined(X86J_OPS)
#include "x86j-ops.h"
#elif defined(__aarch64__)
#include "x86j-a64.h"
#elif defined(__arm__)
#include "x86j-a32.h"
#else
#include "x86j-x64.h"
#endif

static struct X86jPlace const x86jNone_ = { J_NONE, 0, 0 };
static inline struct X86jPlace x86jIn_(int reg) { return (struct X86jPlace) { J_REG, reg, 0 }; }
static inline struct X86jPlace x86jOwn_(int reg) { return (struct X86jPlace) { J_OWN, reg, 0 }; }
static inline struct X86jPlace x86jConst_(uint32_t value) { return (struct X86jPlace) { J_CONST, 0, value }; }

static void x86jMove_(int own, struct X86jPlace* p) {
	if (p->how == J_REG) {
		jMov(own, p->reg);
	} else if (p->how == J_CONST) {
		jMovI(own, p->value);
	} else {
		return;
	}
	*p = x86jOwn_(own);
}
static void x86jPark_(struct X86jFlags* f) {
	x86jMove_(J_A, &f->a);
	x86jMove_(J_B, &f->b);
	x86jMove_(J_R, &f->r);
	x86jMove_(J_S, &f->s);
}
// A register of the program's is about to change: what the flags still need of it is moved
static void x86jLosing_(int reg) {
	struct X86jFlags* const f = &j_.flags;
	if (f->a.how == J_REG && f->a.reg == reg) {
		x86jMove_(J_A, &f->a);
	}
	if (f->b.how == J_REG && f->b.reg == reg) {
		x86jMove_(J_B, &f->b);
	}
	if (f->r.how == J_REG && f->r.reg == reg) {
		x86jMove_(J_R, &f->r);
	}
	if (f->s.how == J_REG && f->s.reg == reg) {
		x86jMove_(J_S, &f->s);
	}
}
static inline unsigned x86jLog_(unsigned n) { return n >> 1; }
static uint32_t x86jKindOf_(const struct X86jFlags* f) {
	return f->kind | x86jLog_(f->n) << 4 | (f->a.how == J_NONE) << 6 | (uint32_t) f->count << 7 | (uint32_t) (f->step | x86jLog_(f->stepSize) << 4) << 16;
}
// Leaves the kind for whoever comes next; what isn't known here is there already
static void x86jKind_(const struct X86jFlags* f) {
	uint32_t const kind = x86jKindOf_(f);
	if (f->kind != J_DYNAMIC) {
		jStoreI(offsetof(struct X86jFrame, kind), 4, kind);
	} else if (f->step != J_STEP_DYNAMIC) {
		jStoreI(offsetof(struct X86jFrame, kind) + 2, 2, kind >> 16);
	}
}
// Those that whoever came before left, known when it runs
static void x86jEither_(void) {
	j_.flags = (struct X86jFlags) { .kind = J_DYNAMIC, .n = 1, .step = J_STEP_DYNAMIC, .stepSize = 1, .a = x86jOwn_(J_A), .b = x86jOwn_(J_B), .r = x86jOwn_(J_R), .s = x86jOwn_(J_S) };
}
static void x86jHeld_(void) { j_.flags = (struct X86jFlags) { .kind = J_HELD, .n = 1, .stepSize = 1 }; }

// Works out the flags from what the frame has (called from compiled code, and after it)
static bool x86jSettle_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const kind = f->kind, step = kind >> 16;
	if (!kind) {
		return false;
	}
	unsigned const n = 1u << (kind >> 4 & 3), count = kind >> 7 & 31 ? kind >> 7 & 31 : f->b & 31;   // (a shift's by CL)
	uint32_t const mask = x86pMask_(n), b = f->b & mask;
	uint32_t const what = kind & 15;
	uint32_t const a = (kind & 64 && what == J_ADDED ? f->c - b : kind & 64 && what == J_SUBBED ? f->c + b : f->a) & mask;
	uint32_t const was = x86.flags;
	x86.flags = f->flags;
	switch (what) {
	case J_ADDED: x86pAdd_(a, b, 0, n); break;
	case J_SUBBED: x86pSub_(a, b, 0, n); break;
	case J_CARRIED: x86pAdd_(a, b, (f->c - a - b) & 1, n); break;
	case J_BORROWED: x86pSub_(a, b, (a - b - f->c) & 1, n); break;
	case J_LOGIC: x86pLogic_(f->c, n); break;
	case J_SHLED: x86eShift_(4, a, count, n); break;
	case J_SHRED: x86eShift_(5, a, count, n); break;
	case J_SARED: x86eShift_(7, a, count, n); break;
	case J_TIMES: x86eMultiplyShort_(a, b, n); break;
	case J_MULTIPLIED: x86eMultiplyFlags_(a, b, false, n, !((uint64_t) a * b >> 8 * n)); break;
	case J_SHLDED: x86eShiftDouble_(false, a, b, count, n); break;
	case J_SHRDED: x86eShiftDouble_(true, a, b, count, n); break;
	default: break;
	}
	if (step & 15) {
		bool const down = (step & 15) == J_STEP_DOWN;
		unsigned const m = 1u << (step >> 4 & 3);
		x86pStep_((down ? f->s + 1 : f->s - 1) & x86pMask_(m), down, m);
	}
	f->flags = x86.flags;
	x86.flags = was;
	f->kind = 0;
	return false;
}

// --- Loads and stores: the helpers for what isn't plain memory. True: the interpreter is to do it

static bool x86jBaked_(uint32_t at, unsigned n) {
	for (unsigned i = 0; i < n; i++) {
		uint32_t const page = (at + i) >> 12, place = (at + i) & 0xfff;
		if (page >= x86j_.pages || !x86j_.baked[page]) {
			i += 0xfff - place;
			continue;
		}
		if (!(place & 7) && !x86j_.baked[page][place >> 3]) {
			i += 7;
			continue;
		}
		if (x86j_.baked[page][place >> 3] >> (place & 7) & 1) {
			return true;
		}
	}
	return false;
}
static inline bool x86jPlain_(uint32_t at, unsigned n) { return X86J_IS_RAM(at) && X86J_IS_RAM(at + n - 1) && at + n - 1 >= at && !((at | (at + n - 1)) & ~X86J_LINES) && !((at ^ (at + n - 1)) & 0xfff00000); }
#ifndef X86J_CODE
#define X86J_CODE(at) ((uint8_t const*) NULL)
#endif
static inline uint8_t const* x86jCode_(uint32_t at) { return X86J_IS_RAM(at) ? X86J_RAM + at : X86J_CODE(at); }
// Whether there are n bytes in one piece that can be compiled
static inline bool x86jHasBytes_(uint32_t at, unsigned n) {
	if (x86jPlain_(at, n)) {
		return true;
	}
	uint8_t const *const first = X86J_IS_RAM(at) ? NULL : X86J_CODE(at), *const last = X86J_IS_RAM(at + n - 1) ? NULL : X86J_CODE(at + n - 1);
	return first && last == first + n - 1 && !((at | (at + n - 1)) & ~X86J_LINES);
}

// Writes to a page can go ahead from now on: nothing has to know of them. (Its number is of an operand's last byte; the first may be in the one before)
static void x86jOpen_(uint32_t page) {
	uint32_t const at = page << 12;
	if (!page || page == 0x100 || page >= x86j_.pages || !x86jPlain_(at, 1) || !x86jPlain_(at - 3, 1) || x86j_.hasCode[page] || (x86j_.hasCode[page - 1] && x86jBaked_(at - 3, 3))) {
		return;
	}
	X86J_TOUCHED(page);
	X86J_TOUCHED(page - 1);
	x86jFrame_->writable[page] = 0;
}

// The time as it is at an access: `rest` is what the block has left from there. Whether there is enough for a device's
static bool x86jSync_(uint32_t rest) {
	struct X86jFrame* const f = x86jFrame_;
	int32_t const left = f->left + (int32_t) rest;
	if (left - X86J_SLACK <= (int32_t) rest) {
		return false;
	}
	x86pSpend_((unsigned) (x86j_.from - left));
	x86j_.from = left;
	return true;
}
static void x86jSynced_(uint32_t rest) {
	x86j_.from = (int32_t) X86J_LEFT();
	x86jFrame_->left = x86j_.from - (int32_t) rest;
}
enum { J_STRICT = 8 };                        // (the interpreter may yet have to do it all: a device isn't to be read twice)
static bool x86jRead_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const at = f->at, rest = f->how >> 4;
	unsigned const n = f->how & 7;
	bool const plain = x86jPlain_(at, n);
	if (!plain && (f->how & J_STRICT || at + n - 1 < at || !x86jSync_(rest))) {
		return true;
	}
	f->data = x86ePhysicalLoad_(at, n);
	if (!plain) {
		x86jSynced_(rest);
	}
	return false;
}
// Whether a write goes to a page that has code, but not to a byte of it: programs that have their data beside it do it all the time
static inline bool x86jBeside_(uint32_t at, unsigned n) {
	uint32_t const page = at >> 12, place = at & 0xfff;
	if (place + n > 0x1000 || !x86jPlain_(at, n) || !x86j_.hasCode[page]) {
		return false;
	}
	uint8_t const* const baked = x86j_.baked[page] + (place >> 3);
	return !((baked[0] | (place >> 3 < 511 ? baked[1] << 8 : 0)) >> (place & 7) & ((1 << n) - 1));
}
// (These two are called all the time: what is rare in them is kept apart, for them to have few registers to put away)
static __attribute__((noinline)) bool x86jModifyMore_(void) {
	uint32_t const at = x86jFrame_->at;
	unsigned const n = x86jFrame_->how & 7;
	if (!x86jPlain_(at, n) || x86jBaked_(at, n)) {
		return true;
	}
	x86jOpen_((at + n - 1) >> 12);
	X86J_TOUCHED(at >> 12);
	X86J_TOUCHED((at + n - 1) >> 12);
	return false;
}
static bool x86jModify_(void) {
	uint32_t const at = x86jFrame_->at;
	if (x86jBeside_(at, x86jFrame_->how & 7)) {
		X86J_TOUCHED(at >> 12);
		return false;
	}
	return x86jModifyMore_();
}
static inline void x86jPut_(uint8_t* to, uint32_t data, unsigned n) {
	if (n == 1) {
		*to = (uint8_t) data;
	} else if (n == 2) {
		memcpy(to, &data, 2);
	} else {
		memcpy(to, &data, 4);
	}
}
static __attribute__((noinline)) bool x86jWriteMore_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const at = f->at, rest = f->how >> 4;
	unsigned const n = f->how & 7;
	bool const plain = x86jPlain_(at, n);
	if (plain && x86jBeside_(at, n)) {
		X86J_TOUCHED(at >> 12);
		x86jPut_(X86J_RAM + at, f->data, n);
		return false;
	}
#ifdef X86J_STORE
	unsigned const took = plain ? 0 : X86J_STORE(at, n, f->data, f->left + (int32_t) rest, (int32_t) rest);
	if (took) {
		f->left -= (int32_t) took;
		return false;
	}
#endif
	if (plain) {
		if (x86jModifyMore_()) {
			return true;
		}
		memcpy(X86J_RAM + at, &f->data, n);
		return false;
	}
	if (at + n - 1 < at || x86jBaked_(at, n) || !x86jSync_(rest)) {
		return true;
	}
	x86ePhysicalStore_(at, n, f->data & x86pMask_(n));
	x86jSynced_(rest);
	return false;
}
static bool x86jWrite_(void) {
#ifdef X86J_QUICK
	struct X86jFrame* const f = x86jFrame_;
	int32_t const rest = (int32_t) (f->how >> 4);
	if (X86J_QUICK(f->at, f->how & 7, f->data, f->left + rest, rest)) {
		f->left -= X86J_QUICK_CLOCKS;
		return false;
	}
#endif
	return x86jWriteMore_();
}

// IN and OUT, which with repeated strings are always a block's last: what comes due may be another time, and an interrupt may want to be let after it
// Virtual-8086 mode's ports, by the map in the task's state segment
static bool x86jAllowed_(uint32_t port, unsigned n) {
	uint32_t at = 102, data = 0;
	if (!x86.taskWide || x86.tssLimit < 103) {
		return false;
	}
	for (unsigned step = 0; step < 2; step++) {
		uint32_t const linear = x86.tss + at, * const known = x86.tlb[linear >> 12 & (X86_DATA_PAGES - 1)], place = (known[1] & 0xfffff000) | (linear & 0xfff);
		if (known[0] != ((linear & 0xfffff000) | 1) || (linear & 0xfff) == 0xfff || !x86jPlain_(place, 2)) {
			return false;
		}
		data = x86ePhysicalLoad_(place, 2);
		at = step ? at : data + (port >> 3);
		if (at >= x86.tssLimit) {
			return false;
		}
	}
	return !(data >> (port & 7) & ((1u << n) - 1));
}
static bool x86jPort_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint16_t const port = (uint16_t) f->at;
	unsigned const n = f->how & 7;
	bool const write = f->how & J_STRICT;
	if ((x86.flags & X86_VM && !x86jAllowed_(port, n)) || !X86J_PORT(port, write) || !X86J_PORT((uint16_t) (port + n - 1), write) || !x86jSync_(0)) {
		return true;
	}
	if (!write) {
		f->data = n == 1 ? X86P_IN8(port) : X86P_IN16(port);
	} else if (n == 1) {
		X86P_OUT8(port, (uint8_t) f->data);
	} else {
		X86P_OUT16(port, (uint16_t) f->data);
	}
	x86jSynced_(0);
	f->irq = x86.irq;
	if (x86.irq && f->flags & X86_IF) {
		x86j_.from = f->left = 0;
	}
	return false;
}

// What a segment is in a view's mode
// (In real mode a segment moves without its limit changing, so there none is flat just for being at nothing now: a program that has been in protected
// mode for longer ones goes on loading them)
static uint32_t x86jSegmentKind_(uint32_t base, uint32_t limit, uint8_t rights, bool real) {
	if (rights & X86_DOWN ? real || limit >= (rights & X86_BIG ? 0xffffffff : 0xffff) : limit < 3) {
		return J_NOWHERE;
	}
	unsigned const kind = rights & X86_DOWN ? J_DOWN : limit == 0xffffffff && !base && !real ? J_FLAT : limit == 0xffff ? J_REAL : J_LIMITED;
	return kind | (rights & 3u) << 2;
}
// Where its operands may start
static void x86jEnds_(uint32_t s) {
	struct X86jFrame* const f = x86jFrame_;
	bool const down = x86.rights[s] & X86_DOWN;
	uint32_t const last = !down ? x86.limit[s] : x86.rights[s] & X86_BIG ? 0xffffffff : 0xffff;
	f->first[s] = down ? x86.limit[s] + 1 : 0;
	for (unsigned n = 0; n < 3; n++) {
		f->last[s][n] = last - ((1u << n) - 1);
	}
}

// Whether the page tables let it be, without a trace if they don't
static bool x86jCould_(uint32_t at, bool write, bool user) {
	uint32_t const above = (x86.cr3 & 0xfffff000) | (at >> 22) << 2;
	if (!x86jPlain_(above, 4)) {
		return false;
	}
	uint32_t const table = x86ePhysicalLoad_(above, 4), place = (table & 0xfffff000) | (at >> 12 & 0x3ff) << 2;
	if (!(table & 1) || !x86jPlain_(place, 4) || x86jBaked_(above, 4) || x86jBaked_(place, 4)) {
		return false;
	}
	uint32_t const entry = x86ePhysicalLoad_(place, 4), want = (user ? 4 : 0) | (write && (user || x86.cr0 & X86_WP) ? 2 : 0);
	return entry & 1 && (table & entry & want) == want;
}
// Protected mode's DS, ES, FS or GS is loaded, if nothing is in the way. The code may not be right for the new one: `moved` then
// What the frame has of a segment, and what the view is known by
static void x86jSegmentIs_(uint32_t s) {
	struct X86jFrame* const f = x86jFrame_;
	f->base[s] = x86.base[s];
	x86jEnds_(s);
	memcpy(x86j_.about + 4 * s, &x86.base[s], 4);
	memcpy(x86j_.about + 24 + 4 * s, &x86.limit[s], 4);
	x86j_.about[48 + s] = x86.rights[s];
}
// A data segment has been loaded in protected mode: it is of the kind the view has, or another view comes next
static void x86jTook_(uint32_t s, uint32_t selector) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const kind = x86jSegmentKind_(x86.base[s], x86.limit[s], x86.rights[s], false) << (J_SEGMENTS + 4 * s);
	f->selector[s] = selector;
	f->moved = kind != x86j_.kinds[s];
	if (f->moved) {
		x86j_.turned = s;
	} else {
		x86jSegmentIs_(s);
	}
}
static bool x86jSegment_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const s = f->at, selector = f->data & 0xffff;
	bool const local = selector & 4;
	uint32_t at = (local ? x86.ldt : x86.gdt) + (selector & 0xfff8);
	if (x86.cr0 & X86_PE && !(selector & 0xfffc) && s != X86_CS && s != X86_SS) {
		x86pNoSegment_(s, selector);
		x86jTook_(s, selector);
		return false;
	}
	if (!(x86.cr0 & X86_PE) || (selector | 7) > (local ? x86.ldtLimit : x86.gdtLimit) || (at & 0xfff) > 0xff8) {
		return true;
	}
	uint32_t place = at;
	if (x86.care & X86_PAGED) {
		uint32_t const* const known = x86.tlb[at >> 12 & (X86_DATA_PAGES - 1)];
		if (known[0] != ((at & 0xfffff000) | 1) && !x86jCould_(at, false, false)) {
			return true;
		}
		place = x86eMap_(at, false, false);
	}
	if (!x86jPlain_(place, 8)) {
		return true;
	}
	struct X86eDescriptor const d = x86eDescriptor_(at);
	unsigned const level = x86pLevel_(d.access);
	if (s == X86_CS) {
		// (A jump within the segment there is: any other is the interpreter's)
		if (!(d.access & X86P_SEGMENT) || !x86pIsCode_(d.access) || (x86pIsOpen_(d.access) ? level > x86.cpl : level != x86.cpl || (selector & 3) > x86.cpl) ||
				!(d.access & X86P_PRESENT) || !(d.access & X86P_ACCESSED) || !(selector & 0xfffc) ||
				d.base != x86.base[s] || d.limit != x86.limit[s] || x86eRights_(&d) != x86.rights[s]) {
			return true;
		}
		f->selector[s] = x86.s[s] = (uint16_t) ((selector & 0xfffc) | x86.cpl);
		return false;
	}
	if (s == X86_SS) {
		if (!(selector & 0xfffc) || !x86pIsStack_(d.access) || level != x86.cpl || (selector & 3) != x86.cpl || !(d.access & X86P_PRESENT) || !(d.access & X86P_ACCESSED)) {
			return true;
		}
		// (How wide its pointer is may change too, so the view is looked for by everything)
		x86eCache_(s, selector, &d);
		f->selector[s] = selector;
		x86j_.turned = s;
		return false;
	}
	if (!x86pIsReadable_(d.access) || (!x86pIsOpen_(d.access) && (level < x86.cpl || level < (selector & 3))) || !(d.access & X86P_PRESENT) || !(d.access & X86P_ACCESSED)) {
		return true;
	}
	x86eCache_(s, selector, &d);
	x86jTook_(s, selector);
	return false;
}

// The page of an operand is looked up, and known from then on
static bool x86jMap_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const at = f->at;
	unsigned const n = f->how & 7;
	bool const write = f->how & J_STRICT, user = x86.cpl == 3;
	uint32_t const end = at + n - 1;
	bool const two = (at ^ end) >> 12;
	if (!x86jCould_(at, write, user) || (two && !x86jCould_(end, write, user))) {
		return true;
	}
	f->data = x86eMap_(at, write, user);
	return two && (x86eMap_(end, write, user) != f->data + n - 1 || !x86jPlain_(f->data, n));
}

// Where an operand is in plain memory, all of it in one page if there are pages
static bool x86jPlace_(uint32_t at, unsigned n, bool write, uint32_t* place) {
	*place = at;
	if (x86.care & X86_PAGED) {
		struct X86jFrame* const f = x86jFrame_;
		if ((at ^ (at + n - 1)) >> 12) {
			return false;
		}
		uint32_t const* const known = x86.tlb[at >> 12 & (X86_DATA_PAGES - 1)];
		uint32_t const want = 1 | (x86.cpl == 3 ? 4 : 0) | (write ? 0x40 | (x86.cpl == 3 || x86.cr0 & X86_WP ? 2 : 0) : 0);
		if (known[0] >> 12 != at >> 12 || want & ~known[1]) {
			f->at = at;
			f->how = 1 | (write ? J_STRICT : 0);
			if (x86jMap_()) {
				return false;
			}
			*place = f->data;
		} else {
			*place = (known[1] & 0xfffff000) | (at & 0xfff);
		}
	}
	return true;
}
static bool x86jReach_(uint32_t at, unsigned n, bool write, uint32_t* place) {
	if (!x86jPlace_(at, n, write, place)) {
		return false;
	}
	if (!x86jPlain_(*place, n) || (write && x86jBaked_(*place, n))) {
		return false;
	}
	for (uint32_t page = *place >> 12; write && page <= (*place + n - 1) >> 12; page++) {
		x86jOpen_(page);
		X86J_TOUCHED(page);
	}
	return true;
}

// Those whose flags are more work than what they do: the operand is in `data`, and AX and DX where they are between blocks
enum { J_MUL, J_IMUL, J_DIV, J_IDIV, J_IMUL2, J_TURNS = 8 };
static bool x86jMath_(void) {
	struct X86jFrame* const f = x86jFrame_;
	unsigned const n = f->how & 7, bits = 8 * n, what = f->how >> 4;
	uint32_t const b = f->data;
	if (what == J_DIV || what == J_IDIV) {
		// (One that may not fit is the interpreter's)
		uint32_t const mask = x86pMask_(n);
		uint64_t const a = n == 1 ? f->r[X86_AX] & 0xffff : (uint64_t) (f->r[X86_DX] & mask) << bits | (f->r[X86_AX] & mask);
		if (what == J_DIV) {
			if (a >> bits >= b) {
				return true;
			}
		} else {
			unsigned const spare = 64 - 2 * bits;
			int64_t const over = (int64_t) (a << spare) >> spare, by = (int64_t) ((uint64_t) b << (64 - bits)) >> (64 - bits);
			uint64_t const size = over < 0 ? -(uint64_t) over : (uint64_t) over, d = (uint64_t) (by < 0 ? -by : by);
			if (size >> (bits - 1) >= d) {
				return true;
			}
		}
	}
	x86.flags = f->flags;
	x86.r[X86_AX] = f->r[X86_AX];
	x86.r[X86_DX] = f->r[X86_DX];
	if (what >= J_TURNS) {
		f->data = x86eShift_(what - J_TURNS, b, f->to, n);
	} else if (what == J_IMUL2) {
		f->data = x86eMultiplyShort_(f->to, b, n);
	} else if (what >= J_DIV) {
		x86eDivide_(b, what == J_IDIV, n);
	} else {
		x86eMultiply_(b, what == J_IMUL, n);
	}
	if (f->how & 8 && !x86ePentium_()) {
		// (It was charged for all of the multiplier's bits)
		f->left += (int32_t) ((x86eLater_() ? 10 : 6) + bits - (what != J_MUL) - x86eMultiplyTime_(b, what != J_MUL, n));
	}
	f->r[X86_AX] = x86.r[X86_AX];
	f->r[X86_DX] = x86.r[X86_DX];
	f->flags = x86.flags;
	return false;
}

// The 80486's floating point, by the interpreter's arithmetic: its opcode and ModRM, the segment and the most clocks it takes are in `how`
enum { J_MEMORY = 1 << 11, J_NARROW = 1 << 15 };
static bool x86jFloat_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const how = f->how, at = f->at, ip = f->to;
	unsigned const op = how >> 8 & 7, byte = how & 0xff, reg = byte >> 3 & 7, all = op << 3 | reg, segment = how >> 12 & 7;
	if (x86.fpu.status & X87_ES) {
		return true;
	}
	if (!how) {                               // WAIT
		return (x86.cr0 & (X86_MP | X86_TS)) == (X86_MP | X86_TS);
	}
	if (x86.cr0 & (X86_EM | X86_TS)) {
		return true;
	}
	unsigned clocks = 0;
	uint32_t seen = X87_LONG;
	bool const quick = x87QuickMode_();
	if (how & J_MEMORY) {
		enum X86fUse const use = x86fUse_(all);
		unsigned const bytes = use ? x86fBytes_(all) : 2;
		uint32_t const offset = at - f->base[segment], end = offset + bytes - 1;
		uint32_t place;
		if (end < offset || offset < f->first[segment] || end > f->last[segment][0] || (how & J_NARROW && end > 0xffff) || !x86jReach_(at, bytes, use == X86F_GIVES || all == 017 || all == 057, &place)) {
			return true;
		}
		uint8_t* const data = X86J_RAM + place;
		if (!use) {
			if (all == 015) {
				uint16_t control;
				memcpy(&control, data, 2);
				if (x86ePentium_() && (control >> 8 & 3) != x86ePrecision_()) {
					return true;     // (a division takes another time from here on)
				}
				x86.fpu.control = (control & 0x1f3f) | 0x40;
				x87Summary_();
			} else {
				memcpy(data, all == 017 ? &x86.fpu.control : &x86.fpu.status, 2);
			}
			return false;
		}
		uint64_t low = 0;
		uint32_t high = 0;
		if (quick && !(op & 2)) {
			if (use == X86F_TAKES) {
				memcpy(&low, data, bytes);
				seen = x86fQuickTake_(all, low, &clocks);
			} else {
				seen = x86fQuickGive_(all, &low, &clocks);
				if (seen != X87_LONG) {
					memcpy(data, &low, bytes);
				}
			}
			if (seen != X87_LONG) {
				x86.fpu.data = offset;
				x86.fpu.ds = (uint16_t) f->selector[segment];
				goto done;
			}
			low = 0;
		}
		x87Begin_();
		if (use == X86F_TAKES) {
			memcpy(&low, data, bytes < 8 ? bytes : 8);
			if (bytes == 10) {
				memcpy(&high, data + 8, 2);
			}
			clocks = x86fTake_(all, low, high);
		} else {
			clocks = x86fGive_(all, &low, &high);
			if (x87Stores_()) {
				memcpy(data, &low, bytes < 8 ? bytes : 8);
				if (bytes == 10) {
					memcpy(data + 8, &high, 2);
				}
				x86fGiven_(all);
			}
		}
		x86.fpu.data = offset;
		x86.fpu.ds = (uint16_t) f->selector[segment];
	} else {
		if (all == 074) {
			f->data = x86.fpu.status;
			return false;
		}
		seen = quick ? x87QuickRegisters_(op, byte) : X87_LONG;
		if (seen != X87_LONG) {
			clocks = x87QuickTime_(op, byte);
			goto done;
		}
		x87Begin_();
		clocks = x87Registers_(op, byte);
	}
done:
	if (seen != X87_LONG) {
		x87QuickEnd_(seen);
	} else {
		x87End_();
	}
	x86.fpu.ip = ip;
	x86.fpu.cs = (uint16_t) f->selector[X86_CS];
	x86.fpu.opcode = (uint16_t) (op << 8 | byte);
	f->left += x86ePentium_() ? 0 : (int32_t) ((how >> 16) - clocks);
	return false;
}
static unsigned x86jFloatMost_(unsigned op, unsigned byte) {
	unsigned const reg = byte >> 3 & 7, all = op << 3 | reg;
	if (byte < 0xc0) {
		return x86fUse_(all) == X86F_GIVES ? 33 : 73 + 14;
	}
	return op == 1 && byte >= 0xf0 ? 313 : (op == 0 || op == 4 || op == 6) && (reg & 6) != 2 ? 73 : 8;
}

// MMX, by the interpreter's: its opcode, ModRM and segment are in `how`, a shift's number in `to`
enum { J_ALSO_NARROW = 1 << 19 };
static bool x86jVector_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const how = f->how;
	unsigned const op = how & 0xff, byte = how >> 8 & 0xff, segment = how >> 16 & 7, reg = byte >> 3 & 7, rm = byte & 7;
	bool const isMemory = byte < 0xc0 && op != 0x77, writes = op == 0x7e || op == 0x7f;
	if (x86.fpu.status & X87_ES || x86.cr0 & (X86_EM | X86_TS)) {
		return true;
	}
	uint64_t data = 0;
	if (isMemory) {
		unsigned const bytes = op == 0x6e || op == 0x7e || op < 0x63 ? 4 : 8;
		uint32_t const offset = f->at - f->base[segment], end = offset + bytes - 1;
		uint32_t place;
		if (end < offset || offset < f->first[segment] || end > f->last[segment][0] || (how & J_ALSO_NARROW && end > 0xffff) || !x86jReach_(f->at, bytes, writes, &place)) {
			return true;
		}
		if (writes) {
			memcpy(X86J_RAM + place, &x86.fpu.m[reg], bytes);
			x86mFill_();
			return false;
		}
		memcpy(&data, X86J_RAM + place, bytes);
	} else if (op == 0x6e) {
		data = f->data;
	} else {
		data = x86.fpu.m[rm];
	}
	x86mFill_();
	if (op == 0x77) {
		x86.fpu.used = 0;
	} else if (op == 0x7e) {
		f->data = (uint32_t) x86.fpu.m[reg];
	} else if (op == 0x7f) {
		x86mSet_(rm, x86.fpu.m[reg]);
	} else if (x86mIsShift_(op)) {
		x86mSet_(rm, x86mOperate_(x86mShift_(op, reg), data, f->to));
	} else {
		x86mSet_(reg, op == 0x6e || op == 0x6f ? data : x86mOperate_(op, x86.fpu.m[reg], data));
	}
	return false;
}

// Flags from the stack
static bool x86jFlags_(void) {
	struct X86jFrame* const f = x86jFrame_;
	x86.flags = f->flags;
	x86ePopFlags_(f->data & ~(uint32_t) X86_RF, f->how);
	if (x86.flags & (X86_TF | X86_AC) || (f->irq && x86.flags & X86_IF)) {
		return true;
	}
	f->flags = x86.flags;
	return false;
}

// Real mode's INT: what it leaves on the stack, and where it goes
static bool x86jInterrupt_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const at = f->at, vector = f->how, back = f->data, offset = at - f->base[X86_SS];
	uint32_t place, table;
	if (vector * 4 + 3 > x86.idtLimit || offset > 0xfffa || !x86jReach_(x86.idt + vector * 4, 4, false, &table) || !x86jReach_(at, 6, true, &place)) {
		return true;
	}
	memcpy(&f->to, X86J_RAM + table, 4);
	uint16_t const left[3] = { (uint16_t) back, (uint16_t) f->selector[X86_CS], (uint16_t) f->flags };
	memcpy(X86J_RAM + place, left, 6);
	f->flags &= ~(uint32_t) (X86_IF | X86_TF | X86_RF);
	return false;
}

// REP MOVS and REP STOS, when there is time for all of it and it's plain memory that no code is in
// From a device or to one, each in its turn and with its clocks, as the interpreter does: something can come due, or an interrupt, after any of them
static bool x86jStringAway_(uint32_t from, uint32_t to, uint32_t count, uint32_t by, int32_t each) {
	struct X86jFrame* const f = x86jFrame_;
	unsigned const n = f->how & 7;
	bool const moves = f->how & 8;
	uint32_t const reach = f->how & 16 ? 0xffff : 0xffffffff, cost = f->how >> 8, size = count * n, low = by == n ? to : to - (size - n);
	bool const plain = x86jPlain_(low, 1);
	if (plain != x86jPlain_(low + size - 1, 1) || low + size < low || (plain && x86jBaked_(low, size)) || !x86jSync_(0)) {
		return true;
	}
	uint32_t const data = f->r[X86_AX] & x86pMask_(n);
	uint32_t done = 0;
	bool stopped = false;
#ifdef X86J_STORES
	bool const many = by == n && !plain && (!moves || (x86jPlain_(from, 1) && x86jPlain_(from + size - 1, 1))) && !(x86.nmi || (x86.irq && f->flags & X86_IF));
#endif
	while (done < count && !stopped) {
#ifdef X86J_STORES
		if (many) {
			done += X86J_STORES(to + done * n, moves ? X86J_RAM + from + done * n : NULL, data, n, count - done, (unsigned) each);
			if (done == count) {
				break;
			}
		}
#endif
		x86ePhysicalStore_(to + done * by, n, moves ? x86ePhysicalLoad_(from + done * by, n) : data);
		x86pSpend_((unsigned) each);
		done++;
		stopped = x86.nmi || (x86.irq && f->flags & X86_IF) || !(X86P_MORE);
	}
	if (moves) {
		f->r[X86_SI] = (f->r[X86_SI] & ~reach) | ((f->r[X86_SI] + done * by) & reach);
	}
	f->r[X86_DI] = (f->r[X86_DI] & ~reach) | ((f->r[X86_DI] + done * by) & reach);
	f->r[X86_CX] = (f->r[X86_CX] & ~reach) | (count - done);
	x86jSynced_(0);
	f->irq = x86.irq;
	if (done < count) {
		// (It starts again, and takes its first clocks again: those the block gives back here are spent)
		f->left -= (int32_t) cost;
		x86j_.part = f->to + 1;
		return true;
	}
	if (stopped) {
		x86j_.from = f->left = 0;        // (after it)
	}
	return false;
}
// PUSHA, POPA and an ENTER without a level: in plain memory, all in one page if there are pages
enum { J_PUSHA, J_POPA, J_ENTER };
static bool x86jMany_(void) {
	struct X86jFrame* const f = x86jFrame_;
	unsigned const n = f->how & 7, what = f->how >> 4;
	uint32_t const span = f->how & 8 ? 0xffffffff : 0xffff, sp = f->r[X86_SP], size = what == J_ENTER ? n : 8 * n, base = f->base[X86_SS], more = f->to;
	uint32_t const low = (what == J_POPA ? sp : sp - size) & span, end = low + size - 1;
	uint32_t place, last;
	if (end < low || low < f->first[X86_SS] || end > span || end > f->last[X86_SS][0] || !x86jReach_(base + low, size, what != J_POPA, &place)) {
		return true;
	}
	uint8_t* const data = X86J_RAM + place;
	if (what == J_ENTER) {
		// (Where the pointer ends has to be a page that can be written, too)
		if (x86.care & X86_PAGED && !x86jPlace_(base + ((low - more) & span), n, true, &last)) {
			return true;
		}
		memcpy(data, &f->r[X86_BP], n);
		uint32_t const bp = (sp & ~span) | low;
		memcpy(&f->r[X86_BP], &bp, n);
		f->r[X86_SP] = (sp & ~span) | ((low - more) & span);
		return false;
	}
	uint32_t above = sp;
	for (unsigned i = 0; i < 8; i++) {
		if (what == J_PUSHA) {
			memcpy(data + (7 - i) * n, &f->r[i], n);
		} else if (i != X86_SP) {
			memcpy(&f->r[i], data + (7 - i) * n, n);
		} else if (n == 4) {
			memcpy(&above, data + (7 - i) * n, 4);
		}
	}
	f->r[X86_SP] = (above & ~span) | ((what == J_PUSHA ? low : sp + size) & span);
	return false;
}
static bool x86jString_(void) {
	struct X86jFrame* const f = x86jFrame_;
	unsigned const n = f->how & 7, segment = f->how >> 5 & 7;
	bool const moves = f->how & 8, down = f->flags & X86_DF;
	uint32_t const reach = f->how & 16 ? 0xffff : 0xffffffff, count = f->r[X86_CX] & reach, code = f->data, size = count * n;
	if (!count) {
		f->left += x86ePentium_() ? (moves ? 7 : 3) : !x86eLater_() ? 0 : moves ? 7 : 2;
		return false;
	}
	int32_t const clocks = (int32_t) (count < 0x10000 ? count : 0x10000) * (x86ePentium_() ? 1 : moves ? (x86eLater_() ? 3 : 4) : (x86eLater_() ? 4 : 5));
	if (count > 0x8000) {
		return true;
	}
	uint32_t const back = down ? size - n : 0, si = (f->r[X86_SI] & reach) - back, di = (f->r[X86_DI] & reach) - back, most = size - 1;
	if (di > reach - most || di < f->first[X86_ES] || di + most > f->last[X86_ES][0] ||
			(moves && (si > reach - most || si < f->first[segment] || si + most > f->last[segment][0]))) {
		return true;
	}
	uint32_t from = 0, to;
	uint32_t const how = f->how;
	f->ip = code;
	if ((moves && !x86jPlace_(f->base[segment] + si, size, false, &from)) || !x86jPlace_(f->base[X86_ES] + di, size, true, &to)) {
		return true;
	}
	if ((moves && !x86jPlain_(from, size)) || !x86jPlain_(to, size)) {
		f->how = how;
		return x86jStringAway_(from + back, to + back, count, down ? -n : n, clocks / (int32_t) count);
	}
	if (clocks > f->left || !x86jReach_(f->base[X86_ES] + di, size, true, &to)) {
		return true;
	}
	uint8_t *const d = X86J_RAM + to, *const s = X86J_RAM + from;
	if (moves && (to + size <= from || from + size <= to)) {
		memcpy(d, s, size);
	} else if (moves) {
		for (uint32_t i = 0; i < size; i += n) {
			uint32_t const at = down ? size - n - i : i;
			uint32_t data;
			memcpy(&data, s + at, n);
			memcpy(d + at, &data, n);
		}
	} else if (n == 1) {
		memset(d, (int) (f->r[X86_AX] & 0xff), size);
	} else {
		for (uint32_t i = 0; i < size; i += n) {
			memcpy(d + i, &f->r[X86_AX], n);
		}
	}
	uint32_t const by = down ? -size : size;
	if (moves) {
		f->r[X86_SI] = (f->r[X86_SI] & ~reach) | ((f->r[X86_SI] + by) & reach);
	}
	f->r[X86_DI] = (f->r[X86_DI] & ~reach) | ((f->r[X86_DI] + by) & reach);
	f->r[X86_CX] &= ~reach;
	f->left -= clocks;
	return false;
}

// CMPS and SCAS, repeated: a page at a time, and nothing is changed before it is known where it ends. How many there can be from a place on:
static uint32_t x86jRun_(uint32_t base, uint32_t offset, uint32_t first, uint32_t last, unsigned n, bool down) {
	uint32_t const place = (base + offset) & 0xfff;
	if (offset < first || offset > last || last - offset < n - 1 || place + n > 0x1000) {
		return 0;
	}
	uint32_t const inside = down ? (offset - first) / n : (last - offset - (n - 1)) / n, near = down ? place / n : (0x1000 - n - place) / n;
	return (inside < near ? inside : near) + 1;
}
static bool x86jSeek_(void) {
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const how = f->how, reach = how & 16 ? 0xffff : 0xffffffff, count = f->r[X86_CX] & reach;
	unsigned const n = how & 7, segment = how >> 5 & 7;
	bool const two = how & 8, differs = how & 256, down = f->flags & X86_DF, pentium = x86ePentium_();
	if (!count) {
		f->left += pentium ? 1 + differs : x86eLater_() ? 2 : 0;
		return false;
	}
	uint32_t const each = pentium ? 4 : x86eLater_() ? (two ? 7 : 5) : two ? 9 : 8, by = down ? -n : n, lastTo = f->last[X86_ES][0] < reach ? f->last[X86_ES][0] : reach,
		lastFrom = f->last[segment][0] < reach ? f->last[segment][0] : reach;
	uint32_t done = 0, a = f->r[X86_AX] & x86pMask_(n), b = 0;
	bool ended = false;
	while (done < count && !ended) {
		uint32_t const di = (f->r[X86_DI] + done * by) & reach, si = (f->r[X86_SI] + done * by) & reach;
		uint32_t run = x86jRun_(f->base[X86_ES], di, f->first[X86_ES], lastTo, n, down), from = 0, to;
		if (two) {
			uint32_t const other = x86jRun_(f->base[segment], si, f->first[segment], lastFrom, n, down);
			run = other < run ? other : run;
		}
		run = count - done < run ? count - done : run;
		if (!run || (int64_t) (done + 1) * each > f->left || (two && !x86jPlace_(f->base[segment] + si, n, false, &from)) || !x86jPlace_(f->base[X86_ES] + di, n, false, &to)) {
			return true;
		}
		uint32_t const back = down ? (run - 1) * n : 0, size = run * n;
		if ((two && !x86jPlain_(from - back, size)) || !x86jPlain_(to - back, size)) {
			return true;
		}
		for (uint32_t k = 0; k < run && !ended; k++, done++) {
			b = 0;
			memcpy(&b, X86J_RAM + (to + k * by), n);
			if (two) {
				a = 0;
				memcpy(&a, X86J_RAM + (from + k * by), n);
			}
			ended = (a == b) == differs;
		}
	}
	if ((int64_t) done * each > f->left) {
		return true;
	}
	x86.flags = f->flags;
	x86pSub_(a, b, 0, n);
	f->flags = x86.flags;
	if (two) {
		f->r[X86_SI] = (f->r[X86_SI] & ~reach) | ((f->r[X86_SI] + done * by) & reach);
	}
	f->r[X86_DI] = (f->r[X86_DI] & ~reach) | ((f->r[X86_DI] + done * by) & reach);
	f->r[X86_CX] = (f->r[X86_CX] & ~reach) | (count - done);
	f->left -= (int32_t) (done * each);
	return false;
}

static struct X86jCold* x86jLater_(int what, uint8_t* site) {
	struct X86jCold* const c = &j_.cold[j_.colds++];
	*c = (struct X86jCold) { .what = what, .site = site, .inst = (int) j_.now, .flags = j_.flags };
	return c;
}
static uint32_t x86jRest_(void) {
	// (A string instruction has taken its clocks by then)
	struct X86jInst const* const i = &j_.insts[j_.now];
	bool const early = i->op >= 0xa4 && i->op <= 0xad && i->op != 0xa8 && i->op != 0xa9;
	return j_.cost - j_.before[j_.now] - (early ? i->cost : j_.mode & J_LATER && !x86jPentium_() ? i->prefixes : 0);
}
static void x86jBailIf_(uint8_t* site) { x86jLater_(J_COLD_BAIL, site); }

// An address's own place in memory: through the page tables if there are any
static int x86jPhysical_(int address, unsigned n, bool write) {
	if (!(j_.mode & J_PAGED)) {
		return address;
	}
	uint8_t* sites[2];
	uint32_t const want = 1 | (j_.mode & J_USER ? 4 : 0) | (write ? 0x40 | (j_.mode & (J_USER | J_GUARDED) ? 2 : 0) : 0);
	unsigned const count = jTranslate(address, n, want, sites);
	for (unsigned i = 0; i < count; i++) {
		struct X86jCold* const c = x86jLater_(J_COLD_MAP, sites[i]);
		c->address = address;
		c->how = n | (write ? J_STRICT : 0);
		c->back = j_.e.p;
	}
	return J_T0;
}
static void x86jLoad_(int d, int address, unsigned n, bool strict) {
	address = x86jPhysical_(address, n, false);
	struct X86jCold* const c = x86jLater_(J_COLD_READ, jCheck(address, n, offsetof(struct X86jFrame, readable)));
	jRawLoad(d, address, n);
	c->d = d;
	c->address = address;
	c->how = n | (strict ? J_STRICT : 0) | x86jRest_() << 4;
	c->back = j_.e.p;
}
static void x86jStore_(int address, int s, unsigned n) {
	address = x86jPhysical_(address, n, true);
	struct X86jCold* const c = x86jLater_(J_COLD_WRITE, jCheck(address, n, offsetof(struct X86jFrame, writable)));
	jRawStore(address, s, n);
	c->data = s;
	c->address = address;
	c->how = n | x86jRest_() << 4;
	c->back = j_.e.p;
}
// For what is read and then written: from here on it can be done with jRawLoad and jRawStore
static int x86jBoth_(int address, unsigned n) {
	address = x86jPhysical_(address, n, true);
	struct X86jCold* const c = x86jLater_(J_COLD_MODIFY, jCheck(address, n, offsetof(struct X86jFrame, writable)));
	c->address = address;
	c->how = n;
	c->back = j_.e.p;
	return address;
}

static inline unsigned x86jClass_(uint32_t mode, unsigned segment) { return mode >> (J_SEGMENTS + 4 * segment) & 15; }
// Two operands next to each other are done as one, unless the second is at the start of the 64 KB again: a segment's end says so, but for a longer one's
static bool x86jJoined_;
// From a segment and an offset to an address, with the segment's checks
static int x86jLinear_(unsigned segment, int offset, unsigned n) {
	unsigned const kind = x86jClass_(j_.mode, segment) & 3;
	if (kind == J_FLAT) {
		return offset;
	}
	if (kind == J_REAL) {
		// (A byte at a 16-bit address always is in it)
		if (n > 1 || !j_.insts[j_.now].narrow) {
			x86jBailIf_(jBranchI(J_HI, offset, 0x10000 - n));
		}
	} else {
		if (x86jJoined_) {
			x86jBailIf_(jBranchI(J_HI, offset, 0x10000 - n));
		}
		jLoadFrame(J_T1, offsetof(struct X86jFrame, last) + 4 * (3 * segment + x86jLog_(n)));
		x86jBailIf_(jBranch(J_HI, offset, J_T1));
		if (kind == J_DOWN) {
			jLoadFrame(J_T1, offsetof(struct X86jFrame, first) + 4 * segment);
			x86jBailIf_(jBranch(J_LO, offset, J_T1));
		}
	}
	jAddFrame(J_T0, offset, offsetof(struct X86jFrame, base) + 4 * segment);
	return J_T0;
}
static int x86jStack_(uint32_t more, unsigned n);
static int x86jAddress_(const struct X86jInst* i, unsigned n);
static int x86jStackPair_(uint32_t more, unsigned n) {
	x86jJoined_ = !(j_.mode & J_BIG_STACK);
	int const at = x86jStack_(more, n);
	x86jJoined_ = false;
	return at;
}
static int x86jAddressPair_(const struct X86jInst* i, unsigned n) {
	x86jJoined_ = i->narrow;
	int const at = x86jAddress_(i, n);
	x86jJoined_ = false;
	return at;
}
// The bytes of an instruction that the program keeps rewriting, as they are when it runs
static void x86jField_(int d, const struct X86jInst* i, unsigned at, unsigned size, bool isSigned) {
	jLoadAt(d, i->at + at, size);
	if (size < 4 && isSigned) {
		jExtend(d, d, size, true);
	}
}
static int x86jOffset_(const struct X86jInst* i) {
	int const d = J_T0;
	int from = -1;
	if (i->base >= 0) {
		from = i->base;
	}
	if (i->index >= 0) {
		if (from < 0) {
			jShiftI(J_SHL, d, i->index, i->scale);
		} else {
			jAddShifted(d, from, i->index, i->scale);
		}
		from = d;
	}
	if (i->looseDisp) {
		x86jField_(J_T1, i, i->dispAt, i->dispSize, true);
		if (from < 0) {
			jMov(d, J_T1);
		} else {
			jOp(J_ADD, d, from, J_T1);
		}
		from = d;
	} else if (from < 0) {
		jMovI(d, i->narrow ? i->disp & 0xffff : i->disp);
		return d;
	} else if (i->disp) {
		jOpI(J_ADD, d, from, i->disp);
		from = d;
	}
	if (i->narrow) {
		jExtend(d, from, 2, false);
		from = d;
	}
	return from;
}
static int x86jAddress_(const struct X86jInst* i, unsigned n) { return x86jLinear_(i->segment, x86jOffset_(i), n); }

// --- The program's registers

// One's value, with nothing above it: in the register itself or in d
static int x86jGet_(int d, unsigned reg, unsigned n) {
	if (n == 4) {
		return (int) reg;
	}
	if (n == 1 && reg > 3) {
		jHigh(d, (int) reg - 4);
	} else {
		jExtend(d, (int) reg, n, false);
	}
	return d;
}
static void x86jSet_(unsigned reg, unsigned n, int from) {
	int const g = n == 1 ? (int) reg & 3 : (int) reg;
	x86jLosing_(g);
	if (n == 4) {
		jMov(g, from);
	} else {
		jInsert(g, from, n == 1 && reg > 3 ? 8 : 0, 8 * n);
	}
}
static void x86jSetI_(unsigned reg, unsigned n, uint32_t value) {
	if (n == 4) {
		x86jLosing_((int) reg);
		jMovI((int) reg, value);
	} else {
		jMovI(J_T2, value & x86pMask_(n));
		x86jSet_(reg, n, J_T2);
	}
}
// An immediate operand: a constant, or what the program has put there by now, in d
static struct X86jPlace x86jImmediate_(const struct X86jInst* i, int d, unsigned n) {
	if (!i->looseImm) {
		return x86jConst_(i->imm & x86pMask_(n));
	}
	x86jField_(d, i, i->immAt, i->immSize, true);
	if (n < 4) {
		jExtend(d, d, n, false);
	}
	return x86jIn_(d);
}

// --- Conditions

struct X86jTest { bool always, yes; enum X86jCond cond; int x, y; uint32_t value; };   // y -1: with the value
static struct X86jTest x86jCompare_(enum X86jCond cond, int x, struct X86jPlace y) {
	return (struct X86jTest) { .cond = cond, .x = x, .y = y.how == J_CONST ? -1 : y.reg, .value = y.value };
}
static struct X86jTest x86jZero_(enum X86jCond cond, int x) { return x86jCompare_(cond, x, x86jConst_(0)); }
static int x86jRegister_(struct X86jPlace p, int d) {
	if (p.how == J_CONST) {
		jMovI(d, p.value);
		return d;
	}
	if (p.reg == J_S) {
		jMov(d, J_S);
		return d;
	}
	return p.reg;
}
static void x86jSettleNow_(void) {
	x86jPark_(&j_.flags);
	x86jKind_(&j_.flags);
	jCall(J_CALL_SETTLE);
	x86jHeld_();
}
// A value moved up so that its sign is the register's; for constants too
static struct X86jPlace x86jUp_(struct X86jPlace p, unsigned n, int d) {
	unsigned const by = 32 - 8 * n;
	if (p.how == J_CONST) {
		p.value <<= by;
	} else if (by || p.reg == J_S) {
		int const from = x86jRegister_(p, d);
		if (by) {
			jShiftI(J_SHL, d, from, by);
		}
		return x86jIn_(by ? d : from);
	}
	return p;
}
// The carry of r = a + b and a carry, or a - b and a borrow, to J_T1: what two of the three top bits are, A's, B's and the result's the
// other way round, or with a borrow A's the other way round
static void x86jCarried_(bool adds, int a, struct X86jPlace b, int r, unsigned n) {
	int const plain = adds ? a : r;
	jNot(J_T2, adds ? r : a);
	if (b.how == J_CONST) {
		jOp(b.value >> (8 * n - 1) & 1 ? J_OR : J_AND, J_T1, plain, J_T2);
	} else {
		jOp(J_OR, J_T1, plain, b.reg);
		jOp(J_AND, J_T1, J_T1, J_T2);
		jOp(J_AND, J_T2, plain, b.reg);
		jOp(J_OR, J_T1, J_T1, J_T2);
	}
	jShiftI(J_SHR, J_T1, J_T1, 8 * n - 1);
	if (n < 4) {
		jAndI(J_T1, J_T1, 1);
	}
}
// A loop that starts with what takes the carry: the kind its own last arithmetic leaves (as x86jKindOf_ has it), or 0
static uint32_t x86jAround_(void) {
	struct X86jInst const* const last = &j_.insts[j_.count - 1];
	bool const jumps = (last->op & 0xf0) == 0x70 || (last->op >= 0x180 && last->op < 0x190) || last->op == 0xe9 || last->op == 0xeb;
	if (!jumps || (last->ip + last->length + last->imm) != j_.insts[0].ip) {
		return 0;
	}
	for (unsigned k = j_.count - 1; k--;) {
		struct X86jInst const* const i = &j_.insts[k];
		bool const plain = i->op < 0x40 && (i->op & 7) < 6, fixed = i->op >= 0x80 && i->op < 0x84;
		if (plain || fixed) {
			static uint8_t const kinds[] = { J_ADDED, 0, J_CARRIED, J_BORROWED, 0, 0, 0, 0 };
			uint32_t const kind = kinds[plain ? i->op >> 3 : i->reg];
			return kind ? kind | x86jLog_(i->n) << 4 : 0;
		}
		// (INC, DEC, moves and LEA leave it as it is. Of any other it isn't looked at)
		if (!((i->op >= 0x40 && i->op < 0x50) || (i->op >= 0x88 && i->op < 0x8c) || i->op == 0x8d || (i->op >= 0xa0 && i->op < 0xa4) || (i->op >= 0xb0 && i->op < 0xc0) ||
				((i->op & 0xfe) == 0xfe && i->reg < 2))) {
			return 0;
		}
	}
	return 0;
}
static bool x86jConditionOf_(unsigned c, struct X86jTest* t) {
	struct X86jFlags* const f = &j_.flags;
	unsigned const what = c >> 1 & 7, n = f->n;
	enum { O, B, Z, BE, S, P, L, LE };
	bool const stepped = f->step == J_STEP_UP || f->step == J_STEP_DOWN;
	if (stepped && what != B) {
		unsigned const m = f->stepSize, up = 32 - 8 * m;
		if (what == Z) {
			*t = x86jZero_(J_EQ, x86jRegister_(f->s, J_T1));
			return true;
		}
		if (what == S) {
			*t = x86jZero_(J_LT, x86jRegister_(x86jUp_(f->s, m, J_T1), J_T1));
			return true;
		}
		if (what == L || what == LE) {
			bool const down = f->step == J_STEP_DOWN;
			jOpI(J_ADD, J_T1, x86jRegister_(f->s, J_T1), down ? 1 : ~0u);
			if (up) {
				jShiftI(J_SHL, J_T1, J_T1, up);
			}
			*t = x86jCompare_(what == L ? J_LT : J_LE, J_T1, x86jConst_((down ? 1 : ~0u) << up));
			return true;
		}
		return false;
	}
	if (f->step != J_STEP_NONE && !stepped) {
		uint32_t const kind = what == B && !j_.now && f->kind == J_DYNAMIC ? x86jAround_() : 0;
		if (!kind) {
			return false;
		}
		// (Most often from the loop's own end. If it isn't, the flags are worked out, and either way the frame has what they are)
		jLoadFrame(J_T1, offsetof(struct X86jFrame, kind));
		jAndI(J_T1, J_T1, 0x3f);
		uint8_t* const other = jBranchI(J_NE, J_T1, kind);
		if ((kind & 15) == J_ADDED) {
			jTruth(J_T1, J_LO, J_R, J_B);
		} else {
			x86jCarried_((kind & 15) == J_CARRIED, J_A, x86jOwn_(J_B), J_R, 1u << (kind >> 4));
		}
		uint8_t* const done = jJump(NULL);
		jHere(other);
		jCall(J_CALL_SETTLE);
		jLoadFrame(J_T1, offsetof(struct X86jFrame, flags));
		jAndI(J_T1, J_T1, X86_CF);
		jHere(done);
		*t = x86jZero_(J_NE, J_T1);
		return true;
	}
	switch (f->kind) {
	case J_HELD: {
		static uint16_t const masks[] = { X86_OF, X86_CF, X86_ZF, X86_CF | X86_ZF, X86_SF, X86_PF };
		jLoadFrame(J_T1, offsetof(struct X86jFrame, flags));
		if (what < L) {
			jAndI(J_T1, J_T1, masks[what]);
		} else {
			jShiftI(J_SHR, J_T2, J_T1, 4);       // the overflow, at the sign's place
			jOp(J_XOR, J_T2, J_T2, J_T1);
			jAndI(J_T2, J_T2, X86_SF);
			if (what == LE) {
				jAndI(J_T1, J_T1, X86_ZF);
				jOp(J_OR, J_T1, J_T1, J_T2);
			} else {
				jMov(J_T1, J_T2);
			}
		}
		*t = x86jZero_(J_NE, J_T1);
		return true;
	}
	case J_SUBBED: {
		if (what == O || what == P) {
			return false;
		}
		if (f->a.how == J_NONE && (what == Z || what == S)) {
			*t = x86jZero_(what == Z ? J_EQ : J_LT, x86jRegister_(what == Z ? f->r : x86jUp_(f->r, n, J_T1), J_T1));
			return true;
		}
		struct X86jPlace a = f->a;
		if (a.how == J_NONE) {
			if (f->b.how == J_CONST) {
				jOpI(J_ADD, J_T1, x86jRegister_(f->r, J_T1), f->b.value);
			} else {
				jOp(J_ADD, J_T1, x86jRegister_(f->r, J_T1), f->b.reg);
			}
			if (n < 4) {
				jExtend(J_T1, J_T1, n, false);
			}
			a = x86jIn_(J_T1);
		}
		if (what == S) {
			int const x = x86jRegister_(a, J_T1);
			if (f->b.how == J_CONST) {
				jOpI(J_ADD, J_T1, x, -f->b.value);
			} else {
				jOp(J_SUB, J_T1, x, f->b.reg);
			}
			*t = x86jZero_(J_LT, x86jRegister_(x86jUp_(x86jIn_(J_T1), n, J_T1), J_T1));
			return true;
		}
		if (what == L || what == LE) {
			int const x = x86jRegister_(x86jUp_(a, n, J_T1), J_T1);
			*t = x86jCompare_(what == L ? J_LT : J_LE, x, x86jUp_(f->b, n, J_T2));
			return true;
		}
		*t = x86jCompare_(what == Z ? J_EQ : what == B ? J_LO : J_LS, x86jRegister_(a, J_T1), f->b);
		return true;
	}
	case J_ADDED: {
		if (what != Z && what != S && what != B) {
			return false;
		}
		struct X86jPlace r = f->r;
		if (r.how == J_NONE) {
			int const x = x86jRegister_(f->a, J_T1);
			if (f->b.how == J_CONST) {
				jOpI(J_ADD, J_T1, x, f->b.value);
			} else {
				jOp(J_ADD, J_T1, x, f->b.reg);
			}
			if (n < 4) {
				jExtend(J_T1, J_T1, n, false);
			}
			r = x86jIn_(J_T1);
		}
		*t = what == B ? x86jCompare_(J_LO, x86jRegister_(r, J_T1), f->b)
			: x86jZero_(what == Z ? J_EQ : J_LT, x86jRegister_(what == Z ? r : x86jUp_(r, n, J_T1), J_T1));
		return true;
	}
	case J_CARRIED: case J_BORROWED: case J_SHLED: case J_SHRED: case J_SARED: case J_LOGIC:
		if (what == Z || what == S) {
			*t = x86jZero_(what == Z ? J_EQ : J_LT, x86jRegister_(what == Z ? f->r : x86jUp_(f->r, n, J_T1), J_T1));
			return true;
		}
		if (f->kind == J_LOGIC) {
			if (what == O || what == B) {
				*t = (struct X86jTest) { .always = true };
				return true;
			}
			if (what == P) {
				return false;
			}
			*t = what == BE ? x86jZero_(J_EQ, x86jRegister_(f->r, J_T1)) : x86jZero_(what == L ? J_LT : J_LE, x86jRegister_(x86jUp_(f->r, n, J_T1), J_T1));
			return true;
		}
		if (f->kind == J_CARRIED || f->kind == J_BORROWED) {
			if (what != B || f->a.how < J_OWN || f->a.how == J_CONST || f->b.how == J_NONE || f->r.how < J_OWN || f->r.how == J_CONST ||
				f->a.reg == J_S || f->r.reg == J_S || (f->b.how != J_CONST && f->b.reg == J_S)) {
				return false;
			}
			x86jCarried_(f->kind == J_CARRIED, f->a.reg, f->b, f->r.reg, n);
			*t = x86jZero_(J_NE, J_T1);
			return true;
		}
		if (what == B && f->count && f->count <= 8 * n) {
			unsigned const bit = f->kind == J_SHLED ? 8 * n - f->count : f->count - 1u;
			int const a = x86jRegister_(f->a, J_T1);
			jShiftI(J_SHR, J_T1, a, bit);
			jAndI(J_T1, J_T1, 1);
			*t = x86jZero_(J_NE, J_T1);
			return true;
		}
		return false;
	default: return false;
	}
}
static struct X86jTest x86jCondition_(unsigned c) {
	struct X86jTest t;
	if (!x86jConditionOf_(c, &t)) {
		x86jSettleNow_();
		x86jConditionOf_(c, &t);
	}
	if (c & 1) {
		t.yes = !t.yes;
		t.cond ^= 1;
	}
	return t;
}
// The condition as 0 or 1
static struct X86jPlace x86jTruth_(unsigned c, int d) {
	struct X86jTest const t = x86jCondition_(c);
	if (t.always) {
		return x86jConst_(t.yes);
	}
	if (t.y < 0) {
		jTruthI(d, t.cond, t.x, t.value);
	} else {
		jTruth(d, t.cond, t.x, t.y);
	}
	return x86jIn_(d);
}

// --- Reading instructions. What isn't here ends a block, and is the interpreter's

static inline bool x86jCan_(unsigned segment, unsigned rights) {
	unsigned const c = x86jClass_(j_.mode, segment);
	return c != J_NOWHERE && (c >> 2 & rights) == rights;
}
// How often the bytes of a field have been rewritten
static unsigned x86jRewrites_(uint32_t at, unsigned n) {
	unsigned most = 0;
	for (unsigned i = 0; i < n; i++) {
		uint8_t const* const of = x86j_.rewritten[(at + i) >> 12];
		unsigned const times = of ? of[(at + i) & 0xfff] : 0;
		most = times > most ? times : most;
	}
	return most;
}

struct X86jReader { uint32_t at; unsigned done, most; bool over; };
static uint32_t x86jNext_(struct X86jReader* r, unsigned n) {
	uint32_t data = 0;
	if (r->done + n > r->most) {
		r->over = true;
		return 0;
	}
	memcpy(&data, x86jCode_(r->at + r->done), n);
	r->done += n;
	return data;
}
static uint32_t x86jNextSigned_(struct X86jReader* r, unsigned n) {
	uint32_t const data = x86jNext_(r, n);
	return n == 1 ? (uint32_t) (int32_t) (int8_t) data : n == 2 ? (uint32_t) (int32_t) (int16_t) data : data;
}
static void x86jReadModRm_(struct X86jInst* i, struct X86jReader* r) {
	uint32_t const byte = x86jNext_(r, 1);
	unsigned size = 0, segment = X86_DS;
	i->mode = (uint8_t) (byte >> 6);
	i->reg = byte >> 3 & 7;
	i->rm = byte & 7;
	i->memory = i->mode != 3;
	if (!i->memory) {
		return;
	}
	if (i->narrow) {
		static int8_t const bases[] = { X86_BX, X86_BX, X86_BP, X86_BP, X86_SI, X86_DI, X86_BP, X86_BX };
		static int8_t const indexes[] = { X86_SI, X86_DI, X86_SI, X86_DI, -1, -1, -1, -1 };
		bool const none = !i->mode && i->rm == 6;
		i->base = none ? -1 : bases[i->rm];
		i->index = indexes[i->rm];
		size = none || i->mode == 2 ? 2 : i->mode;
		segment = i->base == X86_BP ? X86_SS : X86_DS;
	} else {
		unsigned base = i->rm;
		if (base == 4) {
			uint32_t const sib = x86jNext_(r, 1);
			base = sib & 7;
			i->scale = (uint8_t) (sib >> 6);
			i->sib = (uint8_t) sib;
			i->index = (sib >> 3 & 7) == 4 ? -1 : (int8_t) (sib >> 3 & 7);
			if (i->index < 0 && !(j_.mode & J_LATER) && i->scale) {
				r->over = true;          // (the 80386's multiplied base)
			}
		}
		bool const none = !i->mode && base == 5;
		i->base = none ? -1 : (int8_t) base;
		size = none || i->mode == 2 ? 4 : i->mode;
		segment = i->base == X86_BP || i->base == X86_SP ? X86_SS : X86_DS;
	}
	i->segment = i->over >= 0 ? (uint8_t) i->over : (uint8_t) segment;
	if (size) {
		i->dispAt = (uint8_t) r->done;
		i->dispSize = (uint8_t) size;
		i->disp = x86jNextSigned_(r, size);
	}
}

// Whether a segment can be loaded: in real mode, where only its start changes with it, or else with the helper, that lets one of the same kind
static bool x86jLoads_(unsigned segment) {
	unsigned const kind = x86jClass_(j_.mode, segment) & 3;
	return segment != X86_SS && segment != X86_CS && (!(j_.mode & J_IN_REAL) || kind != J_DOWN);
}

enum X86jShape { J_ENDS, J_GOES, J_JUMPS, J_STOPS };      // the block ends before it, goes on after it, or ends with it: by a jump, or going on to the next
static void x86jTime_(struct X86jInst* i, unsigned reg, unsigned memory, unsigned laterReg, unsigned laterMemory) {
	bool const later = j_.mode & J_LATER;
	i->cost = (uint16_t) (i->memory ? (later ? laterMemory : memory) : later ? laterReg : reg);
}
static void x86jClocks_(struct X86jInst* i, unsigned first, unsigned later) { x86jTime_(i, first, first, later, later); }
static void x86jReadImm_(struct X86jInst* i, struct X86jReader* r, unsigned n) {
	i->immAt = (uint8_t) r->done;
	i->immSize = (uint8_t) n;
	i->imm = x86jNextSigned_(r, n);
}
// What the checks of protected mode take
// (SS is always a block's last: no interrupt comes before the instruction after it, which is known where the next block is found)
static bool x86jLoadsStack_(void) { return !(j_.mode & J_IN_REAL) || (x86jClass_(j_.mode, X86_SS) & 3) != J_DOWN; }
static void x86jLoadsFor_(struct X86jInst* i) { i->cost = (uint16_t) (i->cost + (j_.mode & J_IN_REAL ? 0 : j_.mode & J_LATER ? 6 : 15)); }

static enum X86jShape x86jRead1_(struct X86jInst* i, uint32_t ip, uint32_t at) {
	bool const wide = j_.mode & J_BIG;
	uint32_t const room = j_.limit - ip;
	struct X86jReader r = { .at = at, .most = room < X86E_LENGTH ? room + 1 : X86E_LENGTH };
	if (j_.mode & J_PAGED && r.most > 0x1000 - (at & 0xfff)) {
		r.most = 0x1000 - (at & 0xfff);
	}
	while (r.most && !x86jHasBytes_(at, r.most)) {
		r.most--;
	}
	*i = (struct X86jInst) { .ip = ip, .at = at, .over = -1, .base = -1, .index = -1, .size = wide ? 4 : 2, .narrow = !wide };
	uint32_t op;
	for (;; i->prefixes++) {
		op = x86jNext_(&r, 1);
		if (r.over) {
			return J_ENDS;
		}
		i->others += (op & 0xe7) == 0x26 || op == 0x64 || op == 0x65 || (op & 0xfe) == 0xf2;
		if ((op & 0xe7) == 0x26) {
			i->over = (int8_t) (op >> 3 & 3);
		} else if (op == 0x66) {
			i->size = wide ? 2 : 4;
		} else if (op == 0x67) {
			i->narrow = wide;
		} else if (op == 0x64 || op == 0x65) {
			i->over = (int8_t) (X86_FS + (op & 1));
		} else if ((op & 0xfe) == 0xf2) {
			i->repeats = true;
			i->differs = op == 0xf2;
		} else {
			break;
		}
	}
	if (i->repeats && (op & 0xfe) != 0xa4 && (op & 0xfe) != 0xaa && (op & 0xf6) != 0xa6) {
		return J_ENDS;
	}
	unsigned const size = i->size;
	unsigned n = i->n = (uint8_t) (op & 1 ? size : 1);
	enum X86jShape shape = J_GOES;
	unsigned need = 0;                        // of the operand in memory: to be read, written
	if (op == 0x0f) {
		op = 0x100 | x86jNext_(&r, 1);
		switch (op) {
		case 0x180 ... 0x18f:
			x86jReadImm_(i, &r, size);
			x86jClocks_(i, 9, 3);
			i->less = j_.mode & J_LATER ? 2 : 6;
			shape = J_JUMPS;
			break;
		case 0x100: case 0x101:
			// SLDT, STR and SMSW, that change nothing but where they write
			x86jReadModRm_(i, &r);
			i->n = i->memory ? 2 : (uint8_t) size;
			need = X86_WRITABLE;
			if (op & 1 ? i->reg != 4 : i->reg > 1 || j_.mode & J_IN_REAL) {
				return J_ENDS;
			}
			if (op & 1) {
				x86jTime_(i, 2, 3, 2, 3);
			} else {
				x86jTime_(i, 2, 2, 2, 3);
			}
			break;
		case 0x1a0: case 0x1a8: x86jClocks_(i, 2, 3); break;
		case 0x1a1: case 0x1a9:
			if (!x86jLoads_(op & 8 ? X86_GS : X86_FS)) {
				return J_ENDS;
			}
			x86jClocks_(i, 7, 3);
			x86jLoadsFor_(i);
			break;
		case 0x190 ... 0x19f: x86jReadModRm_(i, &r); i->n = 1; need = X86_WRITABLE; x86jTime_(i, 4, 5, 4, 4); break;
		case 0x1a4: case 0x1ac:
			x86jReadModRm_(i, &r);
			i->n = (uint8_t) size;
			i->imm = x86jNext_(&r, 1) & 31;
			if (i->memory || size != 4 || !i->imm) {
				return J_ENDS;
			}
			x86jClocks_(i, 3, 2);
			break;
		case 0x1ba:
			// BT, BTS, BTR and BTC
			x86jReadModRm_(i, &r);
			i->n = (uint8_t) size;
			i->imm = x86jNext_(&r, 1) & (8 * size - 1);
			if (i->reg < 4) {
				return J_ENDS;
			}
			if (i->reg == 4) {
				need = X86_READABLE;
				x86jTime_(i, 3, 6, 3, 3);
			} else {
				need = X86_READABLE | X86_WRITABLE;
				x86jTime_(i, 6, 8, 6, 8);
			}
			break;
		case 0x1af:
			x86jReadModRm_(i, &r);
			i->n = (uint8_t) size;
			need = X86_READABLE;
			x86jTime_(i, 5 + 8 * size, 8 + 8 * size, 9 + 8 * size, 9 + 8 * size);
			break;
		case 0x1b6: case 0x1b7: case 0x1be: case 0x1bf: x86jReadModRm_(i, &r); i->n = op & 1 ? 2 : 1; need = X86_READABLE; x86jTime_(i, 3, 6, 3, 3); break;
		case 0x1c8 ... 0x1cf:
			if (!(j_.mode & J_LATER) || size != 4) {
				return J_ENDS;
			}
			x86jClocks_(i, 1, 1);
			break;
		default:
			if ((j_.cpu & 3) != X86_PENTIUM_MMX || !x86mIs_(op & 0xff)) {
				return J_ENDS;
			}
			if (op != 0x177) {
				x86jReadModRm_(i, &r);
				need = op == 0x17e || op == 0x17f ? X86_WRITABLE : X86_READABLE;
			}
			if (x86mIsShift_(op & 0xff)) {
				i->imm = x86jNext_(&r, 1);
				if (i->memory || !x86mShifts_(op & 0xff, i->reg)) {
					return J_ENDS;
				}
			}
			break;
		}
	} else if (op < 0x40 && (op & 7) < 6) {
		if ((op & 7) > 3) {
			x86jReadImm_(i, &r, n);
			x86jClocks_(i, 2, 1);
		} else {
			bool const compare = op >> 3 == 7;
			x86jReadModRm_(i, &r);
			need = op & 2 || compare ? X86_READABLE : X86_READABLE | X86_WRITABLE;
			x86jTime_(i, 2, op & 2 ? 6 : compare ? 5 : 7, 1, op & 2 || compare ? 2 : 3);
		}
	} else {
		switch (op) {
		case 0x40 ... 0x4f: case 0x50 ... 0x57: case 0xb0 ... 0xbf: case 0xa8: case 0xa9: case 0x68: case 0x6a:
			x86jClocks_(i, 2, 1);
			if (op >= 0xb0) {
				i->n = (uint8_t) (op & 8 ? size : 1);
				x86jReadImm_(i, &r, i->n);
			} else if (op >= 0xa8) {
				x86jReadImm_(i, &r, n);
			} else if (op >= 0x68) {
				x86jReadImm_(i, &r, op & 2 ? 1 : size);
			}
			break;
		case 0x58 ... 0x5f: x86jClocks_(i, 4, 1); break;
		case 0x06: case 0x0e: case 0x16: case 0x1e: x86jClocks_(i, 2, 3); break;
		case 0x07: case 0x17: case 0x1f:
			if (op == 0x17 ? !x86jLoadsStack_() : !x86jLoads_(op >> 3)) {
				return J_ENDS;
			}
			shape = op == 0x17 ? J_JUMPS : J_GOES;
			x86jClocks_(i, 7, 3);
			x86jLoadsFor_(i);
			break;
		case 0x8c:
			x86jReadModRm_(i, &r);
			i->n = i->memory ? 2 : (uint8_t) size;
			need = X86_WRITABLE;
			if (i->reg > X86_GS) {
				return J_ENDS;
			}
			x86jClocks_(i, 2, 3);
			break;
		case 0x8e:
			x86jReadModRm_(i, &r);
			i->n = 2;
			need = X86_READABLE;
			if (i->reg > X86_GS || (i->reg == X86_SS ? !x86jLoadsStack_() : !x86jLoads_(i->reg))) {
				return J_ENDS;
			}
			shape = i->reg == X86_SS ? J_JUMPS : J_GOES;
			x86jTime_(i, 2, 5, 3, 3);
			x86jLoadsFor_(i);
			break;
		case 0x8f:
			x86jReadModRm_(i, &r);
			need = X86_WRITABLE;
			if (i->reg || !i->memory || i->base == X86_SP) {
				return J_ENDS;
			}
			i->n = (uint8_t) size;
			x86jClocks_(i, 5, 5);
			break;
		case 0xc4: case 0xc5:
			x86jReadModRm_(i, &r);
			need = X86_READABLE;
			if (!i->memory || size != 2 || !x86jLoads_(op & 1 ? X86_DS : X86_ES)) {
				return J_ENDS;
			}
			x86jClocks_(i, 7, 6);
			x86jLoadsFor_(i);
			break;
		case 0x9a: case 0xea:
			if (op == 0xea && !(j_.mode & J_IN_REAL)) {
				i->imm = x86jNext_(&r, size);
				i->far = (uint16_t) x86jNext_(&r, 2);
				if (i->imm > j_.limit) {
					return J_ENDS;
				}
				x86jClocks_(i, 29, 19);
				shape = J_JUMPS;
				break;
			}
			i->imm = x86jNext_(&r, 4);
			if (!(j_.mode & J_IN_REAL) || size != 2 || (i->imm & 0xffff) > j_.limit) {
				return J_ENDS;
			}
			x86jClocks_(i, op == 0xea ? 14 : 19, op == 0xea ? 17 : 18);
			shape = J_JUMPS;
			break;
		case 0xca: case 0xcb:
			i->imm = op & 1 ? 0 : x86jNext_(&r, 2);
			if (!(j_.mode & J_IN_REAL) || size != 2) {
				return J_ENDS;
			}
			x86jClocks_(i, 20, 13);
			shape = J_JUMPS;
			break;
		case 0xe4 ... 0xe7: case 0xec ... 0xef:
			i->n = op & 1 ? (uint8_t) size : 1;
			if (!(op & 8)) {
				i->imm = x86jNext_(&r, 1);
			}
			if (!(j_.mode & J_TRUSTED || x86jVirtual_(j_.mode)) || i->n == 4) {
				return J_ENDS;
			}
			x86jClocks_(i, (op & 2 ? 10 : 12) + (op >> 3 & 1), op & 2 ? 16 : 14);
			shape = J_STOPS;
			break;
		case 0xfa: case 0xfb:
			if (!(j_.mode & J_TRUSTED)) {
				return J_ENDS;
			}
			x86jClocks_(i, 3, 5);
			break;
		case 0xd2: case 0xd3:
			x86jReadModRm_(i, &r);
			need = X86_READABLE | X86_WRITABLE;
			if ((i->reg & 6) == 2) {
				x86jTime_(i, 9, 10, 9, 10);
			} else {
				x86jTime_(i, 3, 7, 3, 4);
			}
			break;
		case 0x69: case 0x6b: {
			x86jReadModRm_(i, &r);
			i->n = (uint8_t) size;
			x86jReadImm_(i, &r, op & 2 ? 1 : size);
			need = X86_READABLE;
			unsigned const time = x86eMultiplyTime_(i->imm & x86pMask_(size), true, size);     // (as this processor has it)
			x86jTime_(i, time, time + 3, time, time);
			break;
		}
		case 0x70 ... 0x7f:
			x86jReadImm_(i, &r, 1);
			x86jClocks_(i, 9, 3);
			i->less = j_.mode & J_LATER ? 2 : 6;
			shape = J_JUMPS;
			break;
		case 0x80 ... 0x83:
			x86jReadModRm_(i, &r);
			x86jReadImm_(i, &r, op == 0x83 ? 1 : n);
			need = i->reg == 7 ? X86_READABLE : X86_READABLE | X86_WRITABLE;
			x86jTime_(i, 2, i->reg == 7 ? 5 : 7, 1, i->reg == 7 ? 2 : 3);
			break;
		case 0x84: case 0x85: x86jReadModRm_(i, &r); need = X86_READABLE; x86jTime_(i, 2, 5, 1, 2); break;
		case 0x86: case 0x87: x86jReadModRm_(i, &r); need = X86_READABLE | X86_WRITABLE; x86jTime_(i, 3, 5, 3, 5); break;
		case 0x88: case 0x89: x86jReadModRm_(i, &r); need = X86_WRITABLE; x86jClocks_(i, 2, 1); break;
		case 0x8a: case 0x8b: x86jReadModRm_(i, &r); need = X86_READABLE; x86jTime_(i, 2, 4, 1, 1); break;
		case 0x8d:
			x86jReadModRm_(i, &r);
			if (!i->memory) {
				return J_ENDS;
			}
			x86jClocks_(i, 2, 1);
			break;
		case 0x90 ... 0x97: x86jClocks_(i, 3, op == 0x90 ? 1 : 3); break;
		case 0x98: x86jClocks_(i, 3, 3); break;
		case 0x99: x86jClocks_(i, 2, 3); break;
		case 0xa0 ... 0xa3:
			i->memory = true;
			i->segment = i->over >= 0 ? (uint8_t) i->over : X86_DS;
			i->dispAt = (uint8_t) r.done;
			i->dispSize = i->narrow ? 2 : 4;
			i->disp = x86jNext_(&r, i->dispSize);
			need = op & 2 ? X86_WRITABLE : X86_READABLE;
			x86jClocks_(i, op & 2 ? 2 : 4, 1);
			break;
		case 0xc0: case 0xc1: case 0xd0: case 0xd1:
			x86jReadModRm_(i, &r);
			if (op < 0xd0 && i->reg >= 4 && x86jRewrites_(r.at + r.done, 1) > 1) {
				i->immAt = (uint8_t) r.done;      // (a count that the program rewrites is read when it runs, as CL is)
				i->immSize = 1;
			}
			i->imm = (op < 0xd0 ? x86jNext_(&r, 1) : 1) & 31;
			need = X86_READABLE | X86_WRITABLE;
			if (!i->imm && !i->immSize) {
				return J_ENDS;
			}
			if ((i->reg & 6) == 2) {
				x86jTime_(i, 9, 10, op < 0xd0 ? 9 : 3, op < 0xd0 ? 10 : 4);
			} else {
				x86jTime_(i, 3, 7, op < 0xd0 ? 2 : 3, 4);
			}
			break;
		case 0xc2: case 0xc3: i->imm = op & 1 ? 0 : x86jNext_(&r, 2); x86jClocks_(i, 12, 5); shape = J_JUMPS; break;
		case 0xc6: case 0xc7:
			x86jReadModRm_(i, &r);
			x86jReadImm_(i, &r, n);
			need = X86_WRITABLE;
			if (i->reg) {
				return J_ENDS;
			}
			x86jClocks_(i, 2, 1);
			break;
		case 0xc9: x86jClocks_(i, 4, 5); break;
		case 0x60: x86jClocks_(i, 18, 11); break;
		case 0x61: x86jClocks_(i, 24, 9); break;
		case 0xc8:
			i->imm = x86jNext_(&r, 3);
			if (i->imm >> 16 & 31) {
				return J_ENDS;
			}
			x86jClocks_(i, 10, 14);
			break;
		case 0xe2:
			x86jReadImm_(i, &r, 1);
			x86jClocks_(i, 13, 7);
			i->less = j_.mode & J_LATER ? 1 : 0;
			shape = J_JUMPS;
			break;
		case 0xe8: case 0xe9: case 0xeb: x86jReadImm_(i, &r, op & 2 ? 1 : size); x86jClocks_(i, 9, 3); shape = J_JUMPS; break;
		case 0xf6: case 0xf7:
			x86jReadModRm_(i, &r);
			if (i->reg < 2) {
				x86jReadImm_(i, &r, n);
				need = X86_READABLE;
				x86jTime_(i, 2, 5, 1, 2);
			} else if (i->reg < 4) {
				need = X86_READABLE | X86_WRITABLE;
				x86jTime_(i, 2, 6, 1, 3);
			} else if (i->reg < 6) {
				unsigned const least = 8 * n - (i->reg & 1);
				need = X86_READABLE;
				x86jTime_(i, 6 + least, 9 + least, 10 + least, 10 + least);
			} else {
				unsigned const least = n == 1 ? 14 : n == 2 ? 22 : 38, more = i->reg & 1;
				need = X86_READABLE;
				x86jTime_(i, least + 5 * more, least + 5 * more + 3, least + 2 + 3 * more, least + 2 + 4 * more);
			}
			break;
		case 0x9b:
			if (!(j_.mode & J_LATER)) {
				return J_ENDS;
			}
			x86jClocks_(i, 6, 1);
			break;
		case 0x9c: case 0x9d:
			if (!(j_.mode & (J_TRUSTED | (op & 1 || x86jVirtual_(j_.mode) ? 0 : J_USER)))) {
				return J_ENDS;
			}
			x86jClocks_(i, op & 1 ? 5 : 4, op & 1 ? (j_.mode & J_IN_REAL ? 9 : 6) : j_.mode & J_IN_REAL ? 4 : 3);
			break;
		case 0x9e: case 0x9f: x86jClocks_(i, op & 1 ? 2 : 3, op & 1 ? 3 : 2); break;
		case 0xa4: case 0xa5: case 0xaa: case 0xab: case 0xac: case 0xad: {
			bool const moves = (op & 0xfe) == 0xa4;
			i->segment = i->over >= 0 ? (uint8_t) i->over : X86_DS;
			if (((op & 0xfe) != 0xaa && !x86jCan_(i->segment, X86_READABLE)) || (op < 0xac && !x86jCan_(X86_ES, X86_WRITABLE))) {
				return J_ENDS;
			}
			if (i->repeats) {
				shape = J_STOPS;             // (as a port: a device can be what it is from or to)
				x86jClocks_(i, 5, moves ? 12 : 7);
			} else {
				x86jClocks_(i, moves ? 8 : 5, moves ? 7 : 5);
			}
			break;
		}
		case 0xa6: case 0xa7: case 0xae: case 0xaf:
			i->segment = i->over >= 0 ? (uint8_t) i->over : X86_DS;
			if (!i->repeats || (op < 0xa8 && !x86jCan_(i->segment, X86_READABLE)) || !x86jCan_(X86_ES, X86_READABLE)) {
				return J_ENDS;
			}
			shape = J_STOPS;
			x86jClocks_(i, 5, 7);
			break;
		case 0xcc: case 0xcd:
			i->imm = op & 1 ? x86jNext_(&r, 1) : 3;
			if (!(j_.mode & J_IN_REAL) || x86jVirtual_(j_.mode)) {
				return J_ENDS;
			}
			x86jClocks_(i, op & 1 ? 37 : 33, op & 1 ? 30 : 26);
			shape = J_JUMPS;
			break;
		case 0xcf:
			if (!(j_.mode & J_IN_REAL) || !(j_.mode & J_TRUSTED) || size != 2) {
				return J_ENDS;
			}
			x86jClocks_(i, 22, 15);
			shape = J_JUMPS;
			break;
		case 0xd7:
			i->segment = i->over >= 0 ? (uint8_t) i->over : X86_DS;
			if (!x86jCan_(i->segment, X86_READABLE)) {
				return J_ENDS;
			}
			x86jClocks_(i, 5, 4);
			break;
		case 0xd8 ... 0xdf: {
			x86jReadModRm_(i, &r);
			unsigned const all = (op & 7) << 3 | i->reg, byte = 0xc0 | i->reg << 3 | i->rm;
			if (!(j_.mode & J_LATER)) {
				return J_ENDS;
			}
			if (i->memory) {
				enum X86fUse const use = x86fUse_(all);
				if (!use && all != 015 && all != 017 && all != 057) {
					return J_ENDS;
				}
				need = use == X86F_TAKES || all == 015 ? X86_READABLE : X86_WRITABLE;
				unsigned const most = use ? x86jFloatMost_(op & 7, 0 | i->reg << 3) : all == 015 ? 4 : 3;
				x86jClocks_(i, most, most);
			} else {
				unsigned const most = all == 074 ? 3 : x86jFloatMost_(op & 7, byte);
				if (x87Undefined_(op & 7, byte) || all == 034) {
					return J_ENDS;
				}
				x86jClocks_(i, most, most);
			}
			break;
		}
		case 0xf5: case 0xf8: case 0xf9: case 0xfc: case 0xfd: x86jClocks_(i, 2, 2); break;
		case 0xfe: case 0xff:
			x86jReadModRm_(i, &r);
			if (i->reg < 2) {
				need = X86_READABLE | X86_WRITABLE;
				x86jTime_(i, 2, 6, 1, 3);
			} else if (n == 2 && i->memory && (i->reg == 3 || i->reg == 5) && j_.mode & J_IN_REAL) {
				need = X86_READABLE;
				x86jClocks_(i, i->reg == 3 ? 24 : 45, i->reg == 3 ? 17 : 13);
				shape = J_JUMPS;
			} else if (n == 1 || (i->reg != 2 && i->reg != 4 && i->reg != 6)) {
				return J_ENDS;
			} else {
				need = X86_READABLE;
				if (i->reg == 6) {
					x86jTime_(i, 2, 5, 4, 4);
				} else {
					x86jTime_(i, 9, 12, 5, 5);
					shape = J_JUMPS;
				}
			}
			break;
		default: return J_ENDS;
		}
	}
	i->op = (uint16_t) op;
	i->length = (uint8_t) r.done;
	if (r.over || (i->memory && need && !x86jCan_(i->segment, need))) {
		return J_ENDS;
	}
	bool const pushes = (op >= 0x50 && op < 0x58) || op == 0x60 || op == 0xc8 || op == 0x68 || op == 0x6a || op == 0xe8 || op == 0x9a || op == 0x1a0 || op == 0x1a8 || op == 0x9c || op == 0xcc || op == 0xcd ||
		(op < 0x20 && (op & 7) == 6) || (op == 0xff && (i->reg == 2 || i->reg == 3 || i->reg == 6));
	bool const pops = (op >= 0x58 && op < 0x60) || op == 0x61 || op == 0xc2 || op == 0xc3 || op == 0xc9 || op == 0x8f || op == 0xca || op == 0xcb || op == 0x1a1 || op == 0x1a9 || op == 0x9d || op == 0xcf ||
		(op < 0x20 && (op & 7) == 7);
	if ((pushes && !x86jCan_(X86_SS, X86_WRITABLE)) || (pops && !x86jCan_(X86_SS, X86_READABLE))) {
		return J_ENDS;
	}
	if (j_.mode & J_LATER) {
		i->cost = (uint16_t) (i->cost + i->prefixes);
	}
	return shape;
}

// --- Compiling them

static void x86jLink_(uint32_t ip) {
	j_.links[j_.linkCount++] = (struct X86jLink) { jJump(NULL), ip, j_.pipes[j_.now + 1], j_.mode & J_PAGED && (j_.base + ip) >> 12 != j_.page >> 12 };
}
static void x86jDone_(void) {
	x86jPark_(&j_.flags);
	x86jKind_(&j_.flags);
}
// (Such a jump leaves the pipes with nothing)
static void x86jIdle_(void) {
	if (x86jPentium_()) {
		jStoreI(offsetof(struct X86jFrame, pipe), 4, 0);
	}
}
static void x86jFind_(void) {
	jLook(offsetof(struct X86jFrame, lookup), j_.view);
	x86jIdle_();
	jStoreFrame(offsetof(struct X86jFrame, ip), J_T0);
	jLeave(J_LOOK);
}
// An address reached by a jump that isn't written in the program
static void x86jInCode_(int to, unsigned size) {
	if (j_.limit != 0xffffffff && !(size == 2 && j_.limit >= 0xffff)) {
		x86jBailIf_(jBranchI(J_HI, to, j_.limit));
	}
}
static uint32_t x86jTarget_(const struct X86jInst* i) { return (i->ip + i->length + i->imm) & (i->size == 2 ? 0xffff : 0xffffffff); }

static int x86jStack_(uint32_t more, unsigned n) {
	int at = X86_SP;
	if (more) {
		jOpI(J_ADD, J_T0, X86_SP, more);
		at = J_T0;
	}
	if (!(j_.mode & J_BIG_STACK)) {
		jExtend(J_T0, at, 2, false);
		at = J_T0;
	}
	return x86jLinear_(X86_SS, at, n);
}
static void x86jMoveStack_(uint32_t by) {
	if (j_.mode & J_BIG_STACK) {
		x86jLosing_(X86_SP);
		jOpI(J_ADD, X86_SP, X86_SP, by);
	} else {
		jOpI(J_ADD, J_T2, X86_SP, by);
		x86jSet_(X86_SP, 2, J_T2);
	}
}
static void x86jPush_(int from, unsigned n) {
	x86jStore_(x86jStack_(-n, n), from, n);
	x86jMoveStack_(-n);
}
static void x86jApply_(enum X86jOp op, int d, int a, struct X86jPlace b) {
	if (b.how == J_CONST) {
		jOpI(op, d, a, b.value);
	} else {
		jOp(op, d, a, b.reg);
	}
}

// ADD OR ADC SBB AND SUB XOR CMP, and TEST as 8, of a register or memory with b, which is a constant, a register of the program's or J_B
static void x86jAlu_(unsigned op, bool memory, int address, unsigned reg, struct X86jPlace b, struct X86jPlace carry, unsigned n) {
	static uint8_t const ops[] = { J_ADD, J_OR, J_ADD, J_SUB, J_AND, J_SUB, J_XOR, J_SUB, J_AND };
	enum X86jOp const o = (enum X86jOp) ops[op];
	bool const adds = o == J_ADD, logic = o != J_ADD && o != J_SUB, keeps = op < 7, carries = carry.how == J_REG;
	struct X86jFlags f = { .kind = (uint8_t) (logic ? J_LOGIC : carries ? (adds ? J_CARRIED : J_BORROWED) : adds ? J_ADDED : J_SUBBED), .n = (uint8_t) n, .stepSize = 1, .b = b };
	if (carry.how == J_CONST && carry.value) {
		jMovI(J_T2, 1);
		carry = x86jIn_(J_T2);
		f.kind = adds ? J_CARRIED : J_BORROWED;
	}
	bool const withCarry = carry.how == J_REG;
	if (b.how == J_REG && b.reg == J_B) {
		f.b = x86jOwn_(J_B);
	}
	if (!memory && n == 4) {
		int const g = (int) reg;
		if (op == 7) {
			f.a = x86jIn_(g);
			j_.flags = f;
			return;
		}
		if (op == 8) {
			f.b = x86jNone_;
			if (b.how == J_REG && b.reg == g) {
				f.r = x86jIn_(g);
			} else {
				x86jApply_(o, J_R, g, b);
				f.r = x86jOwn_(J_R);
			}
			j_.flags = f;
			return;
		}
		if (!logic && b.how == J_REG && b.reg == g) {
			jMov(J_B, g);
			b = x86jIn_(J_B);
			f.b = x86jOwn_(J_B);
		}
		if (withCarry) {
			jMov(J_A, g);
			f.a = x86jOwn_(J_A);
		}
		x86jApply_(o, g, g, b);
		if (withCarry) {
			jOp(o, g, g, carry.reg);
		}
		f.r = x86jIn_(g);
		if (logic) {
			f.b = x86jNone_;
		}
		j_.flags = f;
		return;
	}
	if (memory) {
		if (keeps || address >= 0) {
			jRawLoad(J_A, address, n);
		}
	} else {
		x86jGet_(J_A, reg, n);
	}
	f.a = x86jOwn_(J_A);
	if (op == 7) {
		j_.flags = f;
		return;
	}
	x86jApply_(o, J_R, J_A, b);
	if (withCarry) {
		jOp(o, J_R, J_R, carry.reg);
	}
	if (n < 4 && !logic) {
		jExtend(J_R, J_R, n, false);
	}
	f.r = x86jOwn_(J_R);
	if (logic) {
		f.a = f.b = x86jNone_;
	}
	j_.flags = f;
	if (keeps) {
		if (memory) {
			jRawStore(address, J_R, n);
		} else {
			x86jSet_(reg, n, J_R);
		}
	}
}
static struct X86jPlace x86jCarry_(unsigned op) { return op == 2 || op == 3 ? x86jTruth_(2, J_T2) : x86jConst_(0); }
static struct X86jPlace x86jSource_(unsigned reg, unsigned n) { return x86jIn_(x86jGet_(J_B, reg, n)); }

// Once a segment's instruction has done everything
static void x86jMoved_(void) {
	if (!(j_.mode & J_IN_REAL)) {
		jLoadFrame(J_T1, offsetof(struct X86jFrame, moved));
		x86jLater_(J_COLD_MOVED, jBranchI(J_NE, J_T1, 0));
	}
}
static void x86jSelect_(unsigned segment, int from) {
	if (!(j_.mode & J_IN_REAL)) {
		jStoreFrame(offsetof(struct X86jFrame, data), from);
		jStoreI(offsetof(struct X86jFrame, at), 4, segment);
		jCall(J_CALL_SEGMENT);
		x86jBailIf_(jRefused());
		return;
	}
	jStoreFrame(offsetof(struct X86jFrame, selector) + 4 * segment, from);
	jShiftI(J_SHL, J_T1, from, 4);
	jStoreFrame(offsetof(struct X86jFrame, base) + 4 * segment, J_T1);
}
// Real mode's calls and jumps between segments. The two words are one operand, unless it goes over the segment's end
static void x86jPushFar_(void) {
	int const address = x86jBoth_(x86jStackPair_(-4u, 4), 4);
	jLoadFrame(J_T2, offsetof(struct X86jFrame, selector) + 4 * X86_CS);
	jShiftI(J_SHL, J_T2, J_T2, 16);
	jOpI(J_OR, J_T2, J_T2, j_.next & 0xffff);
	jRawStore(address, J_T2, 4);
	x86jMoveStack_(-4u);
}
// To the segment and offset in J_T0
static void x86jFindFar_(void) {
	jShiftI(J_SHR, J_T2, J_T0, 16);
	x86jSelect_(X86_CS, J_T2);
	jExtend(J_T2, J_T0, 2, false);
	jStoreFrame(offsetof(struct X86jFrame, ip), J_T2);
	x86jDone_();
	jLook(offsetof(struct X86jFrame, far), j_.world);
	x86jIdle_();
	jLeave(J_LOOK);
}
// With the helper: DIV and MUL of AX and DX by J_T2, and a rotate
static void x86jMathOf_(unsigned what, unsigned n, bool timed) {
	bool const uses = what < J_IMUL2;
	jStoreFrame(offsetof(struct X86jFrame, data), J_T2);
	jStoreI(offsetof(struct X86jFrame, how), 4, n | (timed ? 8 : 0) | what << 4);
	if (uses) {
		jStoreFrame(offsetof(struct X86jFrame, r) + 4 * X86_AX, X86_AX);
		jStoreFrame(offsetof(struct X86jFrame, r) + 4 * X86_DX, X86_DX);
	}
	jCall(J_CALL_MATH);
	if (what == J_DIV || what == J_IDIV) {
		x86jBailIf_(jRefused());
	}
	x86jHeld_();
	if (uses) {
		jLoadFrame(X86_AX, offsetof(struct X86jFrame, r) + 4 * X86_AX);
		jLoadFrame(X86_DX, offsetof(struct X86jFrame, r) + 4 * X86_DX);
	} else {
		jLoadFrame(J_T2, offsetof(struct X86jFrame, data));
	}
}
static void x86jFlagsOf_(int from, unsigned n) {
	jStoreFrame(offsetof(struct X86jFrame, data), from);
	jStoreI(offsetof(struct X86jFrame, how), 4, n);
	jCall(J_CALL_FLAGS);
	x86jBailIf_(jRefused());
	x86jHeld_();
}
// Whether the next one makes all the flags anew, and can't be left before it has: nobody sees them until then
static bool x86jUnseen_(void) {
	if (j_.now + 1 >= j_.count) {
		return false;
	}
	struct X86jInst const* const i = &j_.insts[j_.now + 1];
	unsigned const op = i->op;
	if (i->memory) {
		return false;
	}
	if (op < 0x40) {
		return (op & 7) < 6 && (op >> 3 & 6) != 2;
	}
	return ((op == 0x80 || op == 0x81 || op == 0x83) && (i->reg & 6) != 2) || op == 0x84 || op == 0x85 || op == 0xa8 || op == 0xa9;
}
// BT, BTS, BTR and BTC of bit `imm`. The carry is the bit, and the overflow what a rotation by as much would leave: the
// difference of the two bits below it
static void x86jBit_(const struct X86jInst* i) {
	unsigned const n = i->n, bits = 8 * n, what = i->reg & 3, low = (i->imm - 2) & (bits - 1);
	uint32_t const mask = 1u << i->imm;
	bool const unseen = x86jUnseen_();
	if (!unseen) {
		x86jSettleNow_();
	}
	int const address = i->memory && what ? x86jBoth_(x86jAddress_(i, n), n) : 0;
	if (!i->memory) {
		jMov(J_T2, x86jGet_(J_T2, i->rm, n));
	} else if (what) {
		jRawLoad(J_T2, address, n);
	} else {
		x86jLoad_(J_T2, x86jAddress_(i, n), n, false);
	}
	if (!unseen) {
		jMov(J_A, J_T2);
	}
	if (what) {
		jOpI(what == 1 ? J_OR : what == 2 ? J_AND : J_XOR, J_T2, J_T2, what == 2 ? ~mask : mask);
		if (i->memory) {
			jRawStore(address, J_T2, n);
		} else {
			x86jSet_(i->rm, n, J_T2);
		}
	}
	if (!unseen) {
		// (Turned so that the three bits are the lowest)
		if (n == 4) {
			jShiftI(low ? J_ROR : J_SHR, J_T1, J_A, low);
		} else {
			jShiftI(J_SHL, J_T1, J_A, 16);
			jOp(J_OR, J_T1, J_T1, J_A);
			jShiftI(J_SHR, J_T1, J_T1, low);
		}
		jShiftI(J_SHR, J_T0, J_T1, 1);
		jOp(J_XOR, J_T0, J_T0, J_T1);
		jAndI(J_T0, J_T0, 1);
		jShiftI(J_SHL, J_T0, J_T0, 11);
		jShiftI(J_SHR, J_T1, J_T1, 2);
		jAndI(J_T1, J_T1, 1);
		jOp(J_OR, J_T1, J_T1, J_T0);
		jChangeFrame(J_AND, offsetof(struct X86jFrame, flags), ~(uint32_t) (X86_CF | X86_OF));
		jLoadFrame(J_T0, offsetof(struct X86jFrame, flags));
		jOp(J_OR, J_T0, J_T0, J_T1);
		jStoreFrame(offsetof(struct X86jFrame, flags), J_T0);
	}
}
static void x86jTurn_(const struct X86jInst* i) {
	unsigned const n = i->n, bits = 8 * n, by = i->imm & (bits - 1);
	if ((i->op & 0xfe) != 0xd2 && !i->looseImm && i->reg < 2 && by) {
		// (To the right by `right`. Its carry is the bit that came round, at the bottom or the top)
		unsigned const right = i->reg ? by : bits - by;
		bool const unseen = x86jUnseen_();
		if (!unseen) {
			x86jSettleNow_();
		}
		int const address = i->memory ? x86jBoth_(x86jAddress_(i, n), n) : 0;
		if (i->memory) {
			jRawLoad(J_T2, address, n);
		} else {
			jMov(J_T2, x86jGet_(J_T2, i->rm, n));
		}
		if (n == 4) {
			jExtract(J_T2, J_T2, J_T2, right);
		} else {
			jShiftI(J_SHL, J_T1, J_T2, bits - right);
			jShiftI(J_SHR, J_T2, J_T2, right);
			jOp(J_OR, J_T2, J_T2, J_T1);
			jExtend(J_T2, J_T2, n, false);
		}
		if (i->memory) {
			jRawStore(address, J_T2, n);
		} else {
			x86jSet_(i->rm, n, J_T2);
		}
		if (!unseen) {
			// (OF is the top bit and the carry's difference to the left, the two top bits' to the right)
			jChangeFrame(J_AND, offsetof(struct X86jFrame, flags), ~(uint32_t) (X86_CF | X86_OF));
			jShiftI(J_SHR, J_T1, J_T2, bits - (i->reg ? 2 : 1));
			if (i->reg) {
				jShiftI(J_SHR, J_T0, J_T1, 1);
			} else {
				jAndI(J_T0, J_T2, 1);
			}
			jOp(J_XOR, J_T1, J_T1, J_T0);
			jAndI(J_T1, J_T1, 1);
			jShiftI(J_SHL, J_T1, J_T1, 11);
			jOp(J_OR, J_T1, J_T1, J_T0);
			jLoadFrame(J_T0, offsetof(struct X86jFrame, flags));
			jOp(J_OR, J_T0, J_T0, J_T1);
			jStoreFrame(offsetof(struct X86jFrame, flags), J_T0);
		}
		return;
	}
	x86jSettleNow_();
	int const address = i->memory ? x86jBoth_(x86jAddress_(i, n), n) : 0;
	if ((i->op & 0xfe) == 0xd2) {
		jAndI(J_T2, X86_CX, 31);
		jStoreFrame(offsetof(struct X86jFrame, to), J_T2);
	} else {
		jStoreI(offsetof(struct X86jFrame, to), 4, i->imm);
	}
	if (i->memory) {
		jRawLoad(J_T2, address, n);
	} else {
		jMov(J_T2, x86jGet_(J_T2, i->rm, n));
	}
	x86jMathOf_(J_TURNS + i->reg, n, false);
	if (i->memory) {
		jRawStore(address, J_T2, n);
	} else {
		x86jSet_(i->rm, n, J_T2);
	}
}
// A string instruction's register goes on to the next
static void x86jPass_(unsigned reg, const struct X86jInst* i) {
	unsigned const n = i->n;
	jLoadFrame(J_T1, offsetof(struct X86jFrame, flags));
	jAndI(J_T1, J_T1, X86_DF);
	jShiftI(J_SHR, J_T1, J_T1, 9 - x86jLog_(n));
	jMovI(J_T0, n);
	jOp(J_SUB, J_T1, J_T0, J_T1);
	jOp(J_ADD, J_T1, J_T1, (int) reg);
	x86jSet_(reg, i->narrow ? 2 : 4, J_T1);
}
static int x86jThere_(unsigned segment, unsigned reg, const struct X86jInst* i) {
	int at = (int) reg;
	if (i->narrow) {
		jExtend(J_T0, at, 2, false);
		at = J_T0;
	}
	return x86jLinear_(segment, at, i->n);
}
// By CL, or by a count that the program rewrites
static void x86jShiftCl_(const struct X86jInst* i) {
	static uint8_t const kinds[] = { J_SHLED, J_SHRED, J_SHLED, J_SARED }, ops[] = { J_SHL, J_SHR, J_SHL, J_SAR };
	unsigned const n = i->n, which = i->reg & 3;
	if (i->looseImm) {
		x86jField_(J_T2, i, i->immAt, 1, false);
		jAndI(J_T2, J_T2, 31);
	} else {
		jAndI(J_T2, X86_CX, 31);
	}
	if (!i->memory) {
		// By nothing, as for the first of the VGA's planes, the flags stay: so what they are from is left for whoever comes next, either way
		x86jPark_(&j_.flags);
		x86jKind_(&j_.flags);
		uint8_t* const none = jBranchI(J_EQ, J_T2, 0);
		x86jEither_();
		jMov(J_B, J_T2);
		jMov(J_A, x86jGet_(J_A, i->rm, n));
		if (which == 3 && n < 4) {
			jExtend(J_R, J_A, n, true);
		}
		jShift((enum X86jOp) ops[which], J_R, which == 3 && n < 4 ? J_R : J_A, J_B);
		if (n < 4) {
			jExtend(J_R, J_R, n, false);
		}
		struct X86jFlags const f = { .kind = kinds[which], .n = (uint8_t) n, .stepSize = 1, .a = x86jOwn_(J_A), .b = x86jOwn_(J_B), .r = x86jOwn_(J_R) };
		x86jKind_(&f);
		x86jSet_(i->rm, n, J_R);
		jHere(none);
		return;
	}
	x86jBailIf_(jBranchI(J_EQ, J_T2, 0));     // (the flags stay)
	int const address = x86jBoth_(x86jAddress_(i, n), n);
	jMov(J_B, J_T2);
	jRawLoad(J_A, address, n);
	int from = J_A;
	if (which == 3 && n < 4) {
		jExtend(J_R, J_A, n, true);
		from = J_R;
	}
	jShift((enum X86jOp) ops[which], J_R, from, J_B);
	if (n < 4) {
		jExtend(J_R, J_R, n, false);
	}
	j_.flags = (struct X86jFlags) { .kind = kinds[which], .n = (uint8_t) n, .stepSize = 1, .a = x86jOwn_(J_A), .b = x86jOwn_(J_B), .r = x86jOwn_(J_R) };
	jRawStore(address, J_R, n);
}

static void x86jShift1_(const struct X86jInst* i) {
	static uint8_t const kinds[] = { J_SHLED, J_SHRED, J_SHLED, J_SARED }, ops[] = { J_SHL, J_SHR, J_SHL, J_SAR };
	unsigned const n = i->n, which = i->reg & 3;
	int const address = i->memory ? x86jBoth_(x86jAddress_(i, n), n) : 0;
	struct X86jFlags const f = { .kind = kinds[which], .n = (uint8_t) n, .count = (uint8_t) i->imm, .stepSize = 1, .a = x86jOwn_(J_A), .r = x86jOwn_(J_R) };
	if (i->memory) {
		jRawLoad(J_A, address, n);
	} else {
		jMov(J_A, x86jGet_(J_A, i->rm, n));
	}
	int from = J_A;
	if (which == 3 && n < 4) {
		jExtend(J_R, J_A, n, true);
		from = J_R;
	}
	jShiftI((enum X86jOp) ops[which], J_R, from, i->imm);
	if (n < 4) {
		jExtend(J_R, J_R, n, false);
	}
	j_.flags = f;
	if (i->memory) {
		jRawStore(address, J_R, n);
	} else {
		x86jSet_(i->rm, n, J_R);
	}
}
static void x86jStep1_(const struct X86jInst* i, bool memory, unsigned reg, unsigned n, bool down) {
	int const address = memory ? x86jBoth_(x86jAddress_(i, n), n) : 0;
	uint32_t const by = down ? ~0u : 1;
	struct X86jFlags* const f = &j_.flags;
	f->step = J_STEP_NONE;
	f->s = x86jNone_;
	if (!memory && n == 4) {
		x86jLosing_((int) reg);
		jOpI(J_ADD, (int) reg, (int) reg, by);
		f->s = x86jIn_((int) reg);
	} else {
		if (memory) {
			jRawLoad(J_T2, address, n);
		} else {
			x86jGet_(J_T2, reg, n);
		}
		jOpI(J_ADD, J_T2, J_T2, by);
		if (n < 4) {
			jExtend(J_T2, J_T2, n, false);
		}
		if (memory) {
			jRawStore(address, J_T2, n);
		} else {
			x86jSet_(reg, n, J_T2);
		}
		jMov(J_S, J_T2);
		f->s = x86jOwn_(J_S);
	}
	f->step = down ? J_STEP_DOWN : J_STEP_UP;
	f->stepSize = (uint8_t) n;
}
static void x86jTimes_(const struct X86jInst* i, struct X86jPlace by, bool timed) {
	jMov(J_A, i->op == 0x1af ? (int) i->reg : i->memory ? J_T0 : (int) i->rm);
	x86jMove_(J_B, &by);
	if (timed && !x86jPentium_()) {
		jRefundBits(J_B, true);
	}
	j_.flags = (struct X86jFlags) { .kind = J_TIMES, .n = 4, .stepSize = 1, .a = x86jOwn_(J_A), .b = x86jOwn_(J_B) };
	jMul(J_T2, J_A, J_B);
	x86jSet_(i->reg, 4, J_T2);
}

static void x86jLeaveAt_(uint32_t ip, uint32_t pipe, enum X86jReason why) {
	if (x86jPentium_()) {
		jStoreI(offsetof(struct X86jFrame, pipe), 4, pipe);
	}
	jStoreI(offsetof(struct X86jFrame, ip), 4, ip);
	jLeave(why);
}
static void x86jEmit1_(const struct X86jInst* i) {
	uint32_t const op = i->op;
	unsigned const n = i->n, size = i->size;
	if (op < 0x40 && (op & 7) < 6) {
		unsigned const which = op >> 3;
		struct X86jPlace const carry = x86jCarry_(which);
		if ((op & 7) > 3) {
			x86jAlu_(which, false, 0, X86_AX, x86jImmediate_(i, J_B, n), carry, n);
		} else if (op & 2) {
			if (i->memory) {
				x86jLoad_(J_B, x86jAddress_(i, n), n, false);
				x86jAlu_(which, false, 0, i->reg, x86jIn_(J_B), carry, n);
			} else {
				x86jAlu_(which, false, 0, i->reg, x86jSource_(i->rm, n), carry, n);
			}
		} else if (i->memory && which == 7) {
			x86jLoad_(J_A, x86jAddress_(i, n), n, false);
			x86jAlu_(which, true, -1, 0, x86jSource_(i->reg, n), carry, n);
		} else {
			int const address = i->memory ? x86jBoth_(x86jAddress_(i, n), n) : 0;
			x86jAlu_(which, i->memory, address, i->rm, x86jSource_(i->reg, n), carry, n);
		}
		return;
	}
	switch (op) {
	case 0x40 ... 0x4f: x86jStep1_(i, false, op & 7, size, op & 8); break;
	case 0x06: case 0x0e: case 0x16: case 0x1e: case 0x1a0: case 0x1a8: {
		unsigned const segment = op < 0x100 ? op >> 3 : op & 8 ? X86_GS : X86_FS;
		int const at = x86jStack_(-size, 2);
		jLoadFrame(J_T2, offsetof(struct X86jFrame, selector) + 4 * segment);
		x86jStore_(at, J_T2, 2);
		x86jMoveStack_(-size);
		break;
	}
	case 0x07: case 0x17: case 0x1f: case 0x1a1: case 0x1a9:
		x86jLoad_(J_T2, x86jStack_(0, 2), 2, true);
		x86jSelect_(op < 0x100 ? op >> 3 : op & 8 ? X86_GS : X86_FS, J_T2);
		x86jMoveStack_(size);
		if (op == 0x17) {
			x86jDone_();
			x86jLeaveAt_(j_.next, j_.pipes[j_.count], J_MOVED);
			break;
		}
		x86jMoved_();
		break;
	case 0x8c: case 0x100: case 0x101:
		jLoadFrame(J_T2, op == 0x8c ? offsetof(struct X86jFrame, selector) + 4 * i->reg : offsetof(struct X86jFrame, system) + 4 * (op & 1 ? 2 : i->reg));
		if (i->memory) {
			x86jStore_(x86jAddress_(i, 2), J_T2, 2);
		} else {
			x86jSet_(i->rm, n, J_T2);
		}
		break;
	case 0x8e:
		if (i->memory) {
			x86jLoad_(J_T2, x86jAddress_(i, 2), 2, true);
		} else {
			x86jGet_(J_T2, i->rm, 2);
		}
		x86jSelect_(i->reg, J_T2);
		if (i->reg == X86_SS) {
			x86jDone_();
			x86jLeaveAt_(j_.next, j_.pipes[j_.count], J_MOVED);
			break;
		}
		x86jMoved_();
		break;
	case 0x8f:
		x86jLoad_(J_T2, x86jStack_(0, size), size, true);
		x86jStore_(x86jAddress_(i, size), J_T2, size);
		x86jMoveStack_(size);
		break;
	case 0xc4: case 0xc5:
		x86jLoad_(J_T0, x86jAddressPair_(i, 4), 4, true);
		jShiftI(J_SHR, J_T2, J_T0, 16);
		x86jSelect_(op & 1 ? X86_DS : X86_ES, J_T2);
		x86jSet_(i->reg, 2, jWorking(J_T2, J_T0, 2));
		x86jMoved_();
		break;
	case 0x9a: case 0xea:
		if (op == 0x9a) {
			x86jPushFar_();
		}
		jMovI(J_T2, j_.mode & J_IN_REAL ? i->imm >> 16 : i->far);
		x86jSelect_(X86_CS, J_T2);
		x86jDone_();
		x86jLink_(j_.mode & J_IN_REAL ? i->imm & 0xffff : i->imm);
		break;
	case 0xca: case 0xcb:
		x86jLoad_(J_T0, x86jStackPair_(0, 4), 4, true);
		x86jMoveStack_(4 + i->imm);
		x86jFindFar_();
		break;
	case 0xfa: jChangeFrame(J_AND, offsetof(struct X86jFrame, flags), ~(uint32_t) X86_IF); break;
	case 0xfb:
		// (One that waits comes after the next instruction)
		jLoadFrame(J_T1, offsetof(struct X86jFrame, irq));
		x86jBailIf_(jBranchI(J_NE, J_T1, 0));
		jChangeFrame(J_OR, offsetof(struct X86jFrame, flags), X86_IF);
		break;
	case 0xe4 ... 0xe7: case 0xec ... 0xef:
		if (op & 8) {
			jStoreFrame(offsetof(struct X86jFrame, at), X86_DX);
		} else {
			jStoreI(offsetof(struct X86jFrame, at), 4, i->imm);
		}
		jStoreI(offsetof(struct X86jFrame, how), 4, n | (op & 2 ? J_STRICT : 0));
		if (op & 2) {
			jStoreFrame(offsetof(struct X86jFrame, data), X86_AX);
		}
		jCall(J_CALL_PORT);
		x86jBailIf_(jRefused());
		if (!(op & 2)) {
			jLoadFrame(J_T2, offsetof(struct X86jFrame, data));
			x86jSet_(X86_AX, n, J_T2);
		}
		break;
	case 0xd2: case 0xd3:
		if (i->reg < 4) {
			x86jTurn_(i);
		} else {
			x86jShiftCl_(i);
		}
		break;
	case 0x50 ... 0x57: x86jPush_((int) op & 7, size); break;
	case 0x58 ... 0x5f:
		x86jLoad_(J_T2, x86jStack_(0, size), size, false);
		if (j_.mode & J_BIG_STACK) {
			x86jLosing_(X86_SP);
			jOpI(J_ADD, X86_SP, X86_SP, size);
		} else {
			jOpI(J_ADD, J_T0, X86_SP, size);
			x86jSet_(X86_SP, 2, J_T0);
		}
		x86jSet_(op & 7, size, J_T2);
		break;
	case 0x68: case 0x6a:
		jMovI(J_T2, i->imm);
		if (i->looseImm) {
			x86jField_(J_T2, i, i->immAt, i->immSize, true);
		}
		x86jPush_(J_T2, size);
		break;
	case 0x69: case 0x6b:
		if (i->memory) {
			x86jLoad_(J_T0, x86jAddress_(i, size), size, false);
		}
		if (size == 2) {
			jMov(J_T1, i->memory ? J_T0 : x86jGet_(J_T1, i->rm, 2));
			jStoreFrame(offsetof(struct X86jFrame, to), J_T1);
			jMovI(J_T2, i->imm & 0xffff);
			x86jMathOf_(J_IMUL2, 2, false);
			x86jSet_(i->reg, 2, J_T2);
			break;
		}
		x86jTimes_(i, x86jConst_(i->imm), false);
		break;
	case 0x70 ... 0x7f: case 0x180 ... 0x18f: {
		struct X86jTest const t = x86jCondition_(op);
		x86jDone_();
		if (t.always) {
			if (!t.yes && i->less) {
				jRefund(i->less);
			}
			x86jLink_(t.yes ? x86jTarget_(i) : j_.next);
			break;
		}
		uint8_t* const site = t.y < 0 ? jBranchI(t.cond, t.x, t.value) : jBranch(t.cond, t.x, t.y);
		if (i->less) {
			jRefund(i->less);
		}
		x86jLink_(j_.next);
		jHere(site);
		x86jLink_(x86jTarget_(i));
		break;
	}
	case 0x80 ... 0x83: {
		struct X86jPlace const carry = x86jCarry_(i->reg);
		if (i->memory && i->reg == 7) {
			x86jLoad_(J_A, x86jAddress_(i, n), n, false);
			x86jAlu_(7, true, -1, 0, x86jImmediate_(i, J_B, n), carry, n);
		} else {
			int const address = i->memory ? x86jBoth_(x86jAddress_(i, n), n) : 0;
			x86jAlu_(i->reg, i->memory, address, i->rm, x86jImmediate_(i, J_B, n), carry, n);
		}
		break;
	}
	case 0x84: case 0x85: case 0xa8: case 0xa9: case 0xf6: case 0xf7:
		if (op >= 0xf6 && i->reg > 1) {
			if (i->reg > 5 || (i->reg > 3 && n < 4)) {
				if (i->memory) {
					x86jLoad_(J_T2, x86jAddress_(i, n), n, true);
				} else {
					jMov(J_T2, x86jGet_(J_T2, i->rm, n));
				}
				x86jMathOf_(i->reg - 4u, n, i->reg < 6);
				break;
			}
			if (i->reg > 3) {
				bool const isSigned = i->reg & 1;
				if (i->memory) {
					x86jLoad_(J_B, x86jAddress_(i, 4), 4, false);
				} else {
					jMov(J_B, i->rm);
				}
				jMov(J_A, X86_AX);
				if (!x86jPentium_()) {
					jRefundBits(J_B, isSigned);
				}
				j_.flags = (struct X86jFlags) { .kind = isSigned ? J_TIMES : J_MULTIPLIED, .n = 4, .stepSize = 1, .a = x86jOwn_(J_A), .b = x86jOwn_(J_B) };
				jMulWide(J_T0, J_T2, J_A, J_B, isSigned);
				x86jSet_(X86_AX, 4, J_T0);
				x86jSet_(X86_DX, 4, J_T2);
				break;
			}
			int const address = i->memory ? x86jBoth_(x86jAddress_(i, n), n) : 0;
			bool const negates = i->reg == 3;
			int const from = negates ? J_B : J_T2;
			if (i->memory) {
				jRawLoad(from, address, n);
			} else {
				jMov(from, x86jGet_(from, i->rm, n));
			}
			if (negates) {
				jMovI(J_R, 0);
				jOp(J_SUB, J_R, J_R, J_B);
				if (n < 4) {
					jExtend(J_R, J_R, n, false);
				}
				j_.flags = (struct X86jFlags) { .kind = J_SUBBED, .n = (uint8_t) n, .stepSize = 1, .b = x86jOwn_(J_B), .r = x86jOwn_(J_R) };
			} else {
				jNot(J_T2, J_T2);
			}
			if (i->memory) {
				jRawStore(address, negates ? J_R : J_T2, n);
			} else {
				x86jSet_(i->rm, n, negates ? J_R : J_T2);
			}
			break;
		}
		if (i->memory) {
			x86jLoad_(J_A, x86jAddress_(i, n), n, false);
		}
		x86jAlu_(8, i->memory, -1, op < 0xa8 || op >= 0xf6 ? i->rm : X86_AX, op < 0xa8 ? x86jSource_(i->reg, n) : x86jImmediate_(i, J_B, n), x86jConst_(0), n);
		break;
	case 0x86: case 0x87:
		if (i->memory) {
			int const address = x86jBoth_(x86jAddress_(i, n), n);
			jRawLoad(J_T2, address, n);
			jRawStore(address, x86jGet_(J_T1, i->reg, n), n);
			x86jSet_(i->reg, n, J_T2);
		} else {
			jMov(J_T2, x86jGet_(J_T2, i->rm, n));
			jMov(J_T1, x86jGet_(J_T1, i->reg, n));
			x86jSet_(i->rm, n, J_T1);
			x86jSet_(i->reg, n, J_T2);
		}
		break;
	case 0x88: case 0x89:
		if (i->memory) {
			int const from = x86jGet_(J_T2, i->reg, n == 1 && i->reg > 3 ? 1 : 4);
			x86jStore_(x86jAddress_(i, n), from, n);
		} else {
			x86jSet_(i->rm, n, x86jGet_(J_T2, i->reg, n));
		}
		break;
	case 0x8a: case 0x8b:
		if (!i->memory) {
			x86jSet_(i->reg, n, x86jGet_(J_T2, i->rm, n));
		} else {
			x86jLoad_(J_T2, x86jAddress_(i, n), n, false);
			x86jSet_(i->reg, n, J_T2);
		}
		break;
	case 0x8d: x86jSet_(i->reg, size, jWorking(J_T2, x86jOffset_(i), size)); break;
	case 0x90: break;
	case 0x9b: case 0xd8 ... 0xdf: {
		unsigned const which = (op & 7) << 8 | i->reg << 3 | i->rm;
		uint32_t how = op == 0x9b ? 0 : i->memory ? which | (uint32_t) i->mode << 6 | J_MEMORY | (uint32_t) i->segment << 12 | (i->narrow ? J_NARROW : 0) : which | 0xc0;
		if (how & J_MEMORY) {
			jStoreFrame(offsetof(struct X86jFrame, at), x86jAddress_(i, 1));
		}
		jStoreI(offsetof(struct X86jFrame, how), 4, how | (how && !x86jPentium_() ? (uint32_t) (i->cost - i->prefixes) << 16 : 0));
		jStoreI(offsetof(struct X86jFrame, to), 4, i->ip);
		jStoreI(offsetof(struct X86jFrame, ip), 4, j_.page);
		jCall(J_CALL_FLOAT);
		x86jBailIf_(jRefused());
		if (op == 0xdf && !i->memory && i->reg == 4) {
			jLoadFrame(J_T2, offsetof(struct X86jFrame, data));
			x86jSet_(X86_AX, 2, J_T2);
		}
		break;
	}
	case 0x9c:
		x86jSettleNow_();
		jLoadFrame(J_T2, offsetof(struct X86jFrame, flags));
		jAndI(J_T2, J_T2, ~(uint32_t) (X86_RF | X86_VM));
		x86jPush_(J_T2, size);
		break;
	case 0x9d:
		x86jLoad_(J_T2, x86jStack_(0, size), size, true);
		x86jFlagsOf_(J_T2, size);
		x86jMoveStack_(size);
		break;
	case 0x9e: case 0x9f:
		x86jSettleNow_();
		jLoadFrame(J_T2, offsetof(struct X86jFrame, flags));
		if (op & 1) {
			x86jSet_(4, 1, J_T2);
			break;
		}
		x86jGet_(J_T1, 4, 1);
		jAndI(J_T1, J_T1, X86_ARITHMETIC & 0xff);
		jAndI(J_T2, J_T2, ~(uint32_t) (X86_ARITHMETIC & 0xff));
		jOp(J_OR, J_T2, J_T2, J_T1);
		jStoreFrame(offsetof(struct X86jFrame, flags), J_T2);
		break;
	case 0xa4: case 0xa5: case 0xaa: case 0xab: case 0xac: case 0xad:
		if (i->repeats) {
			static uint8_t const used[] = { X86_CX, X86_DI, X86_SI, X86_AX };
			bool const moves = op < 0xaa;
			for (unsigned k = 0; k < (moves ? 3 : 2); k++) {
				x86jLosing_(used[k]);
			}
			for (unsigned k = 0; k < 4; k++) {
				jStoreFrame(offsetof(struct X86jFrame, r) + 4 * used[k], used[k]);
			}
			jStoreI(offsetof(struct X86jFrame, how), 4, n | (moves ? 8 : 0) | (i->narrow ? 16 : 0) | (uint32_t) i->segment << 5 | (uint32_t) i->cost << 8);
			jStoreI(offsetof(struct X86jFrame, data), 4, j_.page);
			jStoreI(offsetof(struct X86jFrame, to), 4, x86jPentium_() ? j_.pipes[j_.now + 1] : 0);
			jCall(J_CALL_STRING);
			// (Refused it can be part of the way. To load them leaves what says so as it is)
			for (unsigned k = 0; k < (moves ? 3 : 2); k++) {
				jLoadFrame(used[k], offsetof(struct X86jFrame, r) + 4 * used[k]);
			}
			x86jBailIf_(jRefused());
			break;
		}
		if ((op & 0xfe) != 0xaa) {
			x86jLoad_(J_T2, x86jThere_(i->segment, X86_SI, i), n, true);
		}
		if (op < 0xac) {
			x86jStore_(x86jThere_(X86_ES, X86_DI, i), op < 0xaa ? J_T2 : X86_AX, n);
			x86jPass_(X86_DI, i);
		} else {
			x86jSet_(X86_AX, n, J_T2);
		}
		if ((op & 0xfe) != 0xaa) {
			x86jPass_(X86_SI, i);
		}
		break;
	case 0xa6: case 0xa7: case 0xae: case 0xaf: {
		static uint8_t const used[] = { X86_CX, X86_DI, X86_SI, X86_AX };
		x86jSettleNow_();
		for (unsigned k = 0; k < 4; k++) {
			jStoreFrame(offsetof(struct X86jFrame, r) + 4 * used[k], used[k]);
		}
		jStoreI(offsetof(struct X86jFrame, how), 4, n | (op < 0xa8 ? 8 : 0) | (i->narrow ? 16 : 0) | (uint32_t) i->segment << 5 | (i->differs ? 256 : 0));
		jCall(J_CALL_SEEK);
		for (unsigned k = 0; k < (op < 0xa8 ? 3 : 2); k++) {
			jLoadFrame(used[k], offsetof(struct X86jFrame, r) + 4 * used[k]);
		}
		x86jBailIf_(jRefused());
		break;
	}
	case 0xcc: case 0xcd:
		x86jSettleNow_();
		jStoreFrame(offsetof(struct X86jFrame, at), x86jStack_(-6u, 1));
		jStoreI(offsetof(struct X86jFrame, how), 4, i->imm);
		jStoreI(offsetof(struct X86jFrame, data), 4, j_.next & 0xffff);
		jCall(J_CALL_INTERRUPT);
		x86jBailIf_(jRefused());
		x86jMoveStack_(-6u);
		jLoadFrame(J_T0, offsetof(struct X86jFrame, to));
		x86jFindFar_();
		break;
	case 0xcf:
		x86jLoad_(J_T2, x86jStackPair_(0, 4), 4, true);
		jStoreFrame(offsetof(struct X86jFrame, to), J_T2);
		x86jLoad_(J_T2, x86jStack_(4, 2), 2, true);
		x86jFlagsOf_(J_T2, 2);
		x86jMoveStack_(6);
		jLoadFrame(J_T0, offsetof(struct X86jFrame, to));
		x86jFindFar_();
		break;
	case 0xd7:
		jExtend(J_T0, X86_AX, 1, false);
		jOp(J_ADD, J_T0, J_T0, X86_BX);
		if (i->narrow) {
			jExtend(J_T0, J_T0, 2, false);
		}
		x86jLoad_(J_T2, x86jLinear_(i->segment, J_T0, 1), 1, false);
		x86jSet_(X86_AX, 1, J_T2);
		break;
	case 0x91 ... 0x97:
		jMov(J_T2, x86jGet_(J_T2, X86_AX, size));
		jMov(J_T1, x86jGet_(J_T1, op & 7, size));
		x86jSet_(X86_AX, size, J_T1);
		x86jSet_(op & 7, size, J_T2);
		break;
	case 0x98:
		jExtend(J_T2, X86_AX, size / 2, true);
		x86jSet_(X86_AX, size, J_T2);
		break;
	case 0x99:
		if (size == 2) {
			jExtend(J_T2, X86_AX, 2, true);
		} else {
			jMov(J_T2, X86_AX);
		}
		jShiftI(J_SAR, J_T2, J_T2, 31);
		x86jSet_(X86_DX, size, J_T2);
		break;
	case 0xa0: case 0xa1:
		x86jLoad_(J_T2, x86jAddress_(i, n), n, false);
		x86jSet_(X86_AX, n, J_T2);
		break;
	case 0xa2: case 0xa3: x86jStore_(x86jAddress_(i, n), X86_AX, n); break;
	case 0xb0 ... 0xbf: {
		struct X86jPlace const p = x86jImmediate_(i, J_T2, n);
		if (p.how == J_CONST) {
			x86jSetI_(op & 7, n, p.value);
		} else {
			x86jSet_(op & 7, n, J_T2);
		}
		break;
	}
	case 0xc0: case 0xc1: case 0xd0: case 0xd1:
		if (i->reg < 4) {
			x86jTurn_(i);
		} else if (i->looseImm) {
			x86jShiftCl_(i);
		} else {
			x86jShift1_(i);
		}
		break;
	case 0xc2: case 0xc3:
		x86jLoad_(J_T0, x86jStack_(0, size), size, false);
		x86jInCode_(J_T0, size);
		x86jMoveStack_(size + i->imm);
		x86jDone_();
		x86jFind_();
		break;
	case 0xc6: case 0xc7:
		if (i->memory) {
			jMovI(J_T2, i->imm);
			if (i->looseImm) {
				x86jField_(J_T2, i, i->immAt, i->immSize, false);
			}
			x86jStore_(x86jAddress_(i, n), J_T2, n);
		} else {
			x86jSetI_(i->rm, n, i->imm);
		}
		break;
	case 0x60: case 0x61: case 0xc8: {
		unsigned const what = op == 0x60 ? J_PUSHA : op == 0x61 ? J_POPA : J_ENTER;
		static uint8_t const takes[3] = { 0xff, 1 << X86_SP, 1 << X86_SP | 1 << X86_BP }, gives[3] = { 1 << X86_SP, 0xff, 1 << X86_SP | 1 << X86_BP };
		for (unsigned k = 0; k < 8; k++) {
			if (gives[what] >> k & 1) {
				x86jLosing_((int) k);
			}
		}
		for (unsigned k = 0; k < 8; k++) {
			if ((takes[what] | gives[what]) >> k & 1) {
				jStoreFrame(offsetof(struct X86jFrame, r) + 4 * k, (int) k);
			}
		}
		jStoreI(offsetof(struct X86jFrame, how), 4, size | (j_.mode & J_BIG_STACK ? 8 : 0) | what << 4);
		jStoreI(offsetof(struct X86jFrame, to), 4, i->imm & 0xffff);
		jStoreI(offsetof(struct X86jFrame, ip), 4, j_.page);
		jCall(J_CALL_MANY);
		x86jBailIf_(jRefused());
		for (unsigned k = 0; k < 8; k++) {
			if (gives[what] >> k & 1) {
				jLoadFrame((int) k, offsetof(struct X86jFrame, r) + 4 * k);
			}
		}
		break;
	}
	case 0xc9: {
		int at = X86_BP;
		if (!(j_.mode & J_BIG_STACK)) {
			jExtend(J_T0, X86_BP, 2, false);
			at = J_T0;
		}
		x86jLoad_(J_T2, x86jLinear_(X86_SS, at, size), size, false);
		jOpI(J_ADD, J_T0, X86_BP, size);
		x86jSet_(X86_SP, j_.mode & J_BIG_STACK ? 4 : 2, J_T0);
		x86jSet_(X86_BP, size, J_T2);
		break;
	}
	case 0xe2: {
		x86jDone_();
		x86jLosing_(X86_CX);
		unsigned const wide = i->narrow ? 2 : 4;
		jOpI(J_ADD, J_T1, X86_CX, ~0u);
		x86jSet_(X86_CX, wide, J_T1);
		x86jDone_();
		if (wide == 2) {
			jExtend(J_T1, J_T1, 2, false);
		}
		uint8_t* const site = jBranchI(J_NE, J_T1, 0);
		if (i->less) {
			jRefund(i->less);
		}
		x86jLink_(j_.next);
		jHere(site);
		if (i->more) {
			jRefund(i->more);
		}
		x86jLink_(x86jTarget_(i));
		break;
	}
	case 0xe8:
		jMovI(J_T2, j_.next);
		x86jPush_(J_T2, size);
		x86jDone_();
		x86jLink_(x86jTarget_(i));
		break;
	case 0xe9: case 0xeb: x86jDone_(); x86jLink_(x86jTarget_(i)); break;
	case 0xf5: case 0xf8: case 0xf9:
		x86jSettleNow_();
		if (op != 0xf5) {
			jChangeFrame(J_AND, offsetof(struct X86jFrame, flags), ~(uint32_t) X86_CF);
		}
		if (op != 0xf8) {
			jChangeFrame(J_XOR, offsetof(struct X86jFrame, flags), X86_CF);
		}
		break;
	case 0xfc: jChangeFrame(J_AND, offsetof(struct X86jFrame, flags), ~(uint32_t) X86_DF); break;
	case 0xfd: jChangeFrame(J_OR, offsetof(struct X86jFrame, flags), X86_DF); break;
	case 0xfe: case 0xff:
		if (i->reg < 2) {
			x86jStep1_(i, i->memory, i->rm, n, i->reg);
			break;
		}
		if (i->reg & 1) {
			x86jLoad_(J_T0, x86jAddressPair_(i, 4), 4, true);
			if (i->reg == 3) {
				jStoreFrame(offsetof(struct X86jFrame, to), J_T0);
				x86jPushFar_();
				jLoadFrame(J_T0, offsetof(struct X86jFrame, to));
			}
			x86jFindFar_();
			break;
		}
		if (i->memory) {
			x86jLoad_(J_T0, x86jAddress_(i, size), size, i->reg != 4);
		} else {
			jMov(J_T0, x86jGet_(J_T0, i->rm, size));
		}
		if (i->reg == 6) {
			jMov(J_T2, J_T0);
			x86jPush_(J_T2, size);
			break;
		}
		x86jInCode_(J_T0, size);
		if (i->reg == 2) {
			jStoreFrame(offsetof(struct X86jFrame, to), J_T0);
			jMovI(J_T2, j_.next);
			x86jPush_(J_T2, size);
			jLoadFrame(J_T0, offsetof(struct X86jFrame, to));
		}
		x86jDone_();
		x86jFind_();
		break;
	case 0x190 ... 0x19f: {
		struct X86jPlace p = x86jTruth_(op, J_T2);
		x86jMove_(J_T2, &p);
		if (i->memory) {
			x86jStore_(x86jAddress_(i, 1), J_T2, 1);
		} else {
			x86jSet_(i->rm, 1, J_T2);
		}
		if (j_.mode & J_LATER && !x86jPentium_()) {
			if (!i->memory) {
				jOpI(J_XOR, J_T2, J_T2, 1);
			}
			jRefundBy(J_T2);
		}
		break;
	}
	case 0x1a4: case 0x1ac: {
		bool const right = op & 8;
		jMov(J_A, i->rm);
		jMov(J_B, i->reg);
		if (right) {
			jExtract(J_R, J_B, J_A, i->imm);
		} else {
			jExtract(J_R, J_A, J_B, 32 - i->imm);
		}
		j_.flags = (struct X86jFlags) { .kind = right ? J_SHRDED : J_SHLDED, .n = 4, .count = (uint8_t) i->imm, .stepSize = 1, .a = x86jOwn_(J_A), .b = x86jOwn_(J_B), .r = x86jOwn_(J_R) };
		x86jSet_(i->rm, 4, J_R);
		break;
	}
	case 0x1ba: x86jBit_(i); break;
	case 0x1af:
		if (size == 2) {
			if (i->memory) {
				x86jLoad_(J_T2, x86jAddress_(i, 2), 2, false);
			} else {
				x86jGet_(J_T2, i->rm, 2);
			}
			jStoreFrame(offsetof(struct X86jFrame, to), x86jGet_(J_T1, i->reg, 2));
			x86jMathOf_(J_IMUL2, 2, true);
			x86jSet_(i->reg, 2, J_T2);
			break;
		}
		if (i->memory) {
			x86jLoad_(J_B, x86jAddress_(i, 4), 4, false);
		}
		x86jTimes_(i, i->memory ? x86jOwn_(J_B) : x86jIn_(i->rm), true);
		break;
	case 0x1b6: case 0x1b7: case 0x1be: case 0x1bf: {
		if (i->memory) {
			x86jLoad_(J_T2, x86jAddress_(i, n), n, false);
		} else {
			x86jGet_(J_T2, i->rm, n);
		}
		if (op & 8) {
			jExtend(J_T2, J_T2, n, true);
		}
		x86jSet_(i->reg, size, J_T2);
		break;
	}
	case 0x160 ... 0x17f: case 0x1d0 ... 0x1ff: {
		unsigned const byte = op == 0x177 ? 0xc0 : (unsigned) i->mode << 6 | (unsigned) i->reg << 3 | i->rm;
		if (i->memory) {
			jStoreFrame(offsetof(struct X86jFrame, at), x86jAddress_(i, 1));
			jStoreI(offsetof(struct X86jFrame, ip), 4, j_.page);
		} else if (op == 0x16e) {
			jStoreFrame(offsetof(struct X86jFrame, data), i->rm);
		}
		jStoreI(offsetof(struct X86jFrame, how), 4, (op & 0xff) | byte << 8 | (i->memory ? (uint32_t) i->segment << 16 : 0) | (i->narrow ? J_ALSO_NARROW : 0));
		if (x86mIsShift_(op & 0xff)) {
			jStoreI(offsetof(struct X86jFrame, to), 4, i->imm);
		}
		jCall(J_CALL_VECTOR);
		x86jBailIf_(jRefused());
		if (op == 0x17e && !i->memory) {
			jLoadFrame(J_T2, offsetof(struct X86jFrame, data));
			x86jSet_(i->rm, 4, J_T2);
		}
		break;
	}
	default:                                  // BSWAP
		x86jLosing_((int) op & 7);
		jSwap((int) op & 7);
		break;
	}
}

static void x86jColds_(void) {
	for (unsigned k = 0; k < j_.colds; k++) {
		struct X86jCold* const c = &j_.cold[k];
		struct X86jInst const* const i = &j_.insts[c->inst];
		jHere(c->site);
		if (c->what == J_COLD_MOVED) {
			// (After it: what is left is given back)
			unsigned const then = (unsigned) c->inst + 1;
			x86jPark_(&c->flags);
			x86jKind_(&c->flags);
			jRefund(j_.cost - (then < j_.count ? j_.before[then] : j_.cost));
			x86jLeaveAt_(i->ip + i->length, j_.pipes[then], J_MOVED);
			continue;
		}
		if (c->what != J_COLD_BAIL) {
			if (c->what != J_COLD_MAP || !J_TRANSLATE_STORES) {
				jStoreFrame(offsetof(struct X86jFrame, at), c->address);
			}
			jStoreI(offsetof(struct X86jFrame, how), 4, c->how);
			if (c->what == J_COLD_WRITE) {
				jStoreFrame(offsetof(struct X86jFrame, data), c->data);
			}
			jCall(c->what == J_COLD_READ ? J_CALL_READ : c->what == J_COLD_WRITE ? J_CALL_WRITE : c->what == J_COLD_MAP ? J_CALL_MAP : J_CALL_MODIFY);
			uint8_t* const no = jRefused();
			if (c->what == J_COLD_READ) {
				jLoadFrame(c->d, offsetof(struct X86jFrame, data));
			} else if (c->what == J_COLD_MAP) {
				jLoadFrame(J_T0, offsetof(struct X86jFrame, data));
			}
			jJump(c->back);
			jHere(no);
		}
		x86jPark_(&c->flags);
		x86jKind_(&c->flags);
		jRefund(j_.cost - j_.before[c->inst]);
		x86jLeaveAt_(i->ip, j_.pipes[c->inst], J_BAIL);
	}
}

// --- The Pentium's clocks

static uint32_t x86jPipe_(uint64_t pipe) {
	if (!pipe) {
		return 0;
	}
	uint16_t* const first = &x86j_.pipeHash[(pipe * 0x9e3779b97f4a7c15u) >> 54];
	uint32_t n = *first;
	while (n && x86j_.pipes[n] != pipe) {
		n = x86j_.pipeNext[n];
	}
	if (!n) {
		// (There is always room: x86jRoom_)
		n = x86j_.pipeCount++;
		x86j_.pipes[n] = pipe;
		x86j_.pipeNext[n] = *first;
		*first = (uint16_t) n;
	}
	return n;
}
static inline bool x86jRoom_(void) { return x86j_.pipeCount < X86J_PIPES - X86J_MOST - 2; }

// Those that x86e.inc has the clocks of and x86tFacts_ doesn't, as they are in the modes they are compiled in
static int x86jOwnTime_(const struct X86jInst* i) {
	bool const real = j_.mode & J_IN_REAL;
	int const port = x86jVirtual_(j_.mode) ? 12 : real ? 0 : -3;
	switch (i->op) {
	case 0x9c: return real ? 3 : 9;
	case 0x9d: return real ? 4 : 14;
	case 0xa4: case 0xa5: return i->repeats ? 13 : 4;
	case 0xaa: case 0xab: return i->repeats ? 9 : 3;
	case 0xa6: case 0xa7: case 0xae: case 0xaf: return 8 + i->differs;
	case 0xcc: return 16;
	case 0xcd: return 17;
	case 0xcf: return 7;
	case 0xc8: return 11;
	case 0xe4: case 0xe5: case 0xec: case 0xed: return 7 + port;
	case 0xe6: case 0xe7: case 0xee: case 0xef: return 12 + port;
	default: return -1;
	}
}
static void x86jPentiumTime_(struct X86jInst* i, uint64_t* state) {
	struct X86tInst t = { .op = i->op, .byte = (uint8_t) (i->mode << 6 | i->reg << 3 | i->rm), .sib = i->sib, .prefixes = i->prefixes, .others = i->others, .length = i->length, .size = i->size,
		.narrow = i->narrow, .mmx = (j_.cpu & 3) == X86_PENTIUM_MMX, .repeats = i->repeats, .precision = (uint8_t) (j_.cpu >> 2), .own = (int16_t) x86jOwnTime_(i) };
	struct X86tPipe pipe, other;
	memcpy(&pipe, state, 8);
	i->less = i->more = 0;
	if (i->op == 0xe2) {
		other = pipe;
		t.own = 5;
		unsigned const jumps = x86tTake_(&other, &t);
		t.own = 6;
		unsigned const goes = x86tTake_(&pipe, &t);
		i->cost = (uint16_t) (jumps > goes ? jumps : goes);
		i->less = (uint8_t) (i->cost - goes);
		i->more = (uint8_t) (i->cost - jumps);
	} else {
		i->cost = (uint16_t) x86tTake_(&pipe, &t);
	}
	memcpy(state, &pipe, 8);
}

// --- The blocks

static bool x86jBakes_(const struct X86jBlock* b, uint32_t at) {
	uint32_t const place = at - b->at;
	if (place >= b->size) {
		return false;
	}
	for (unsigned i = 0; i < b->looseCount; i++) {
		if (place - b->loose[i].at < b->loose[i].size) {
			return false;
		}
	}
	return true;
}
static void x86jBake_(const struct X86jBlock* b, uint32_t page) {
	for (uint32_t at = b->at; at < b->at + b->size; at++) {
		if (at >> 12 == page && x86jBakes_(b, at)) {
			x86j_.baked[page][(at & 0xfff) >> 3] |= (uint8_t) (1u << (at & 7));
		}
	}
}
static void x86jForgetWrites(void) {
	if (x86j_.ready) {
		memset(x86jFrame_->writable, 1, 1 << 20);
	}
}
static void x86jForget(void) {
	if (!x86j_.ready) {
		return;
	}
	for (uint32_t page = 0; page < x86j_.pages; page++) {
		x86j_.pageBlocks[page] = -1;
		x86j_.hasCode[page] = 0;
		if (x86j_.baked[page]) {
			memset(x86j_.baked[page], 0, 512);
			memset(x86j_.rewritten[page], 0, 4096);
		}
	}
	memset(x86j_.hash, 0xff, sizeof(x86j_.hash));
	memset(x86j_.seen, 0, sizeof(x86j_.seen));
	memset(x86jFrame_->lookup, 0, X86J_LOOKUP * sizeof(struct X86jEntry));
	memset(x86jFrame_->far, 0, X86J_LOOKUP * sizeof(struct X86jEntry));
	memset(x86j_.viewHash, 0, sizeof(x86j_.viewHash));
	memset(x86j_.turns, 0, sizeof(x86j_.turns));
	memset(x86j_.known, 0, sizeof(x86j_.known));
	x86j_.count = 0;
	x86j_.viewCount = 1;
	memset(x86j_.pipeHash, 0, sizeof(x86j_.pipeHash));
	x86j_.pipeCount = 1;
	x86j_.next = x86j_.start;
	memset(x86j_.about, 0xff, sizeof(x86j_.about));
	x86jForgetWrites();
}
// Those it says it of, a byte for each: they stay where they are until x86jEnd
static inline uint8_t* x86jPages(void) { return x86j_.ready ? x86j_.hasCode : NULL; }
static inline bool x86jHasCode(uint32_t page) { return x86j_.ready && page < x86j_.pages && x86j_.hasCode[page]; }

static inline uint32_t x86jHash_(uint32_t ip, uint32_t view) { return (ip * 0x9e3779b1u ^ view * 0x85ebca6bu) >> 17; }
static void x86jKill_(int32_t index) {
	struct X86jBlock* const b = &x86j_.blocks[index];
	b->dead = true;
	jDivert(b->entry, b->stale);
	jFlush(b->entry, b->entry + 8);
	int32_t* at = &x86j_.hash[x86jHash_(b->ip, b->view)];
	while (*at != index) {
		at = &x86j_.blocks[*at].hash;
	}
	*at = b->hash;
	struct X86jEntry* const e = &x86jFrame_->lookup[b->ip & (X86J_LOOKUP - 1)];
	if (e->ip == b->ip && e->view == b->view) {
		e->view = 0;
	}
	struct X86jView const* const v = &x86j_.views[b->view % X86J_VIEWS];
	struct X86jEntry* const f = &x86jFrame_->far[b->ip & (X86J_LOOKUP - 1)];
	if (v->mode & J_IN_REAL && f->ip == (b->ip | v->base << 12)) {
		f->view = 0;
	}
}
// Which of a block's lists is this page's
static inline int32_t* x86jListed_(struct X86jBlock* b, uint32_t page) { return &b->page[page != b->at >> 12]; }
static __attribute__((noinline)) void x86jWritten(uint32_t at, uint32_t n) {
	for (uint32_t page = at >> 12; page <= (at + n - 1) >> 12; page++) {
		if (!x86jHasCode(page)) {
			continue;
		}
		uint32_t const from = page << 12 > at ? page << 12 : at, to = at + n < (page + 1) << 12 ? at + n : (page + 1) << 12;
		if (n <= 4 && !x86jBaked_(from, to - from)) {
			continue;
		}
		for (uint32_t i = from; i < to; i++) {
			uint8_t* const times = &x86j_.rewritten[page][i & 0xfff];
			*times += *times < 255 && x86j_.baked[page][(i & 0xfff) >> 3] >> (i & 7) & 1;
		}
		memset(x86j_.baked[page], 0, 512);
		int32_t* link = &x86j_.pageBlocks[page];
		while (*link >= 0) {
			int32_t const index = *link;
			struct X86jBlock* const b = &x86j_.blocks[index];
			for (uint32_t i = from > b->at ? from : b->at; !b->dead && i < to && i < b->at + b->size; i++) {
				if (x86jBakes_(b, i)) {
					x86jKill_(index);
				}
			}
			if (b->dead) {
				*link = *x86jListed_(b, page);
			} else {
				x86jBake_(b, page);
				link = x86jListed_(b, page);
			}
		}
		x86j_.hasCode[page] = x86j_.pageBlocks[page] >= 0;
	}
}

static void x86jReadable_(uint32_t page) {
	uint32_t const at = page << 12;
	x86jFrame_->readable[page] = !(page != 0x100 && page < x86j_.pages && X86J_IS_RAM(at) && X86J_IS_RAM(at + 4092) && at + 4095 < X86J_RAM_SIZE && !(at & ~x86j_.lines));
}
// The machine has put other memory in these n bytes: where X86J_IS_RAM is so there is another. Nothing compiled from them is run again
static __attribute__((unused)) void x86jRemap(uint32_t at, uint32_t n) {
	for (uint32_t page = at >> 12; x86j_.ready && page <= (at + n - 1) >> 12 && page < x86j_.pages; page++) {
		for (int32_t* const first = &x86j_.pageBlocks[page]; *first >= 0; *first = *x86jListed_(&x86j_.blocks[*first], page)) {
			if (!x86j_.blocks[*first].dead) {
				x86jKill_(*first);
			}
		}
		if (x86j_.baked[page]) {
			memset(x86j_.baked[page], 0, 512);
		}
		x86j_.hasCode[page] = 0;
		x86jReadable_(page);
		x86j_.spared = false;
		x86jFrame_->writable[page] = x86jFrame_->writable[page + 1] = 1;
	}
}

// Other address lines are let through. Extenders turn the 21st on and off each time they go to DOS and back, and with only that the odd
// megabytes alone are others (and the first page after each, where an operand's last byte may be)
static void x86jLinesAre_(uint32_t lines) {
	bool const only = (lines ^ x86j_.lines) == 1u << 20, open = lines >> 20 & 1;
	x86j_.lines = lines;
	if (!only) {
		for (uint32_t page = 0; page < x86j_.pages; page++) {
			x86jReadable_(page);
		}
		x86j_.spared = false;
		x86jForgetWrites();
		return;
	}
	uint8_t *const readable = x86jFrame_->readable, *const writable = x86jFrame_->writable;
	for (uint32_t page = 0x100; page < x86j_.pages; page += 0x200) {
		uint32_t const n = x86j_.pages - page < 0x101 ? x86j_.pages - page : 0x101;
		if (!open) {
			memcpy(x86j_.spare + page, readable + page, n);
			memset(readable + page, 1, n);
			memset(writable + page, 1, n);
		} else if (x86j_.spared) {
			memcpy(readable + page, x86j_.spare + page, n);
		} else {
			for (uint32_t k = 0; k < n; k++) {
				x86jReadable_(page + k);
			}
		}
	}
	x86j_.spared = !open;
}

// Where the code at an address is: false when that takes a fault, or more than there is here
static bool x86jWhere_(uint32_t ip, uint32_t* at) {
	*at = x86.base[X86_CS] + ip;
	if (x86.care & X86_PAGED) {
		uint32_t const* const known = x86.tlb[X86_DATA_PAGES + (*at >> 12 & (X86_CODE_PAGES - 1))];
		if ((known[0] != ((*at & 0xfffff000) | 1) || (x86.cpl == 3 && !(known[1] & 4))) && !x86jCould_(*at, false, x86.cpl == 3)) {
			return false;
		}
		*at = x86eMapCode_(*at);
	}
	return true;
}
// (By where the pipes are as well, which for the others is always at nothing)
static inline uint32_t x86jKey_(void) { return x86j_.view | x86jPipe_(x86.pipe) * X86J_VIEWS; }
static int32_t x86jFindBlock_(uint32_t ip, uint32_t at) {
	uint32_t const key = x86jKey_();
	int32_t index = x86j_.hash[x86jHash_(ip, key)];
	while (index >= 0 && (x86j_.blocks[index].ip != ip || x86j_.blocks[index].view != key || x86j_.blocks[index].at != at)) {
		index = x86j_.blocks[index].hash;
	}
	return index;
}
static int32_t x86jCompile_(uint32_t ip, uint32_t start) {
	if (x86j_.count == X86J_BLOCKS || !x86jRoom_() || x86j_.end - x86j_.next < X86J_ROOM) {
		x86jForget();
		return -2;
	}
	struct X86jView const v = x86j_.views[x86j_.view];
	memset(&j_.flags, 0, sizeof(j_.flags));
	j_.count = j_.colds = j_.linkCount = j_.now = 0;
	j_.mode = v.mode;
	j_.cpu = v.cpu;
	j_.limit = v.limit;
	j_.view = x86j_.view;
	j_.world = v.world;
	j_.cost = 0;
	j_.next = ip;
	struct X86jBlock b = { .ip = ip, .view = x86jKey_(), .at = start };
	j_.base = v.base;
	j_.page = (v.base + ip) & 0xfffff000;
	uint64_t pipe = x86.pipe;
	j_.pipes[0] = x86jPipe_(pipe);
	enum X86jShape shape = J_GOES;
	while (shape == J_GOES && j_.count < X86J_MOST && j_.cost < X86J_COST) {
		struct X86jInst* const i = &j_.insts[j_.count];
		uint32_t const at = start + (j_.next - ip);
		if (j_.mode & J_PAGED && j_.count && (at ^ start) >> 12) {
			break;
		}
		if (j_.next > j_.limit) {
			shape = J_ENDS;
			break;
		}
		shape = x86jRead1_(i, j_.next, at);
		if (shape == J_ENDS) {
			break;
		}
		// The bytes that change: an operand can be read when it runs, but not an opcode
		bool const plain = i->immSize && shape != J_JUMPS && !(i->op == 0x69 || i->op == 0x6b) && !((i->op == 0xc6 || i->op == 0xc7) && !i->memory);
		i->looseImm = plain && x86jRewrites_(at + i->immAt, i->immSize) > 1;
		i->looseDisp = i->dispSize && x86jRewrites_(at + i->dispAt, i->dispSize) > 1;
		if (b.looseCount + i->looseImm + i->looseDisp > X86J_LOOSE) {
			shape = J_GOES;        // (the next block has room for them)
			break;
		}
		unsigned most = 0;
		for (unsigned n = 0; n < i->length; n++) {
			if (!(i->looseImm && n - i->immAt < i->immSize) && !(i->looseDisp && n - i->dispAt < i->dispSize)) {
				unsigned const times = x86jRewrites_(at + n, 1);
				most = times > most ? times : most;
			}
		}
		if (most >= X86J_UNSTABLE) {
			shape = J_ENDS;
			break;
		}
		uint32_t const place = at - b.at;
		if (i->looseImm) {
			b.loose[b.looseCount].at = (uint16_t) (place + i->immAt);
			b.loose[b.looseCount++].size = i->immSize;
		}
		if (i->looseDisp) {
			b.loose[b.looseCount].at = (uint16_t) (place + i->dispAt);
			b.loose[b.looseCount++].size = i->dispSize;
		}
		if (shape == J_JUMPS && i->immSize && x86jTarget_(i) > j_.limit) {
			b.looseCount = (uint8_t) (b.looseCount - i->looseDisp);
			shape = J_ENDS;
			break;
		}
		if (x86jPentium_()) {
			x86jPentiumTime_(i, &pipe);
			j_.pipes[j_.count + 1] = x86jPipe_(pipe);
		}
		j_.before[j_.count++] = j_.cost;
		j_.cost += i->cost;
		j_.next += i->length;
	}
	b.none = !j_.count;
	if (b.none && !x86jHasBytes_(start, 1)) {
		return -1;
	}
	b.size = b.none ? 1 : j_.next - ip;
	b.cost = (uint16_t) j_.cost;
	j_.e = (struct Emitter) { x86j_.next, x86j_.next, x86j_.end };
	uint8_t* moved[2] = { NULL, NULL };
	unsigned movedCount = 0;
	b.checked = j_.e.p;
	if (j_.mode & J_PAGED) {
		movedCount = jSame(j_.page, start & 0xfffff000, j_.mode & J_USER ? 5 : 1, moved);
	}
	b.entry = j_.e.p;
	uint8_t* const few = jCharge(j_.cost);
	x86jEither_();
	uint32_t const end = j_.next;
	for (unsigned k = 0; k < j_.count; k++) {
		j_.now = k;
		j_.next = j_.insts[k].ip + j_.insts[k].length;
		x86jEmit1_(&j_.insts[k]);
	}
	if (shape != J_JUMPS) {
		x86jDone_();
		if (shape != J_ENDS) {
			x86jLink_(end);
		} else {
			x86jLeaveAt_(end, j_.pipes[j_.count], J_BAIL);
		}
	}
	x86jColds_();
	for (unsigned k = 0; k < j_.linkCount; k++) {
		jHere(j_.links[k].site);
		jStoreI(offsetof(struct X86jFrame, site), 4, (uint32_t) (j_.links[k].site - x86j_.code));
		x86jLeaveAt_(j_.links[k].ip, j_.links[k].pipe, j_.links[k].away ? J_LINK_AWAY : J_LINK);
	}
	jHere(few);
	jRefund(j_.cost);
	x86jLeaveAt_(ip, j_.pipes[0], J_SHORT);
	b.stale = j_.e.p;
	jStoreI(offsetof(struct X86jFrame, site), 4, x86j_.count);
	x86jLeaveAt_(ip, j_.pipes[0], J_RETIRED);
	for (unsigned k = 0; k < movedCount; k++) {
		jHere(moved[k]);
	}
	if (movedCount) {
		x86jLeaveAt_(ip, j_.pipes[0], J_LOOK);
	}
	if (j_.e.p > j_.e.end) {
		x86jForget();
		return -2;
	}
	jFlush(x86j_.next, j_.e.p);
	x86j_.next = (uint8_t*) (((uintptr_t) j_.e.p + 15) & ~(uintptr_t) 15);

	int32_t const index = x86j_.count++;
	int32_t* const hash = &x86j_.hash[x86jHash_(ip, b.view)];
	b.hash = *hash;
	*hash = index;
	b.page[0] = b.page[1] = -1;
	for (uint32_t page = b.at >> 12, last = (b.at + b.size - 1) >> 12; page <= last; page++) {
		if (!x86j_.baked[page]) {
			x86j_.baked[page] = calloc(1, 512);
			x86j_.rewritten[page] = calloc(1, 4096);
			if (!x86j_.baked[page] || !x86j_.rewritten[page]) {
				abort();
			}
		}
		*x86jListed_(&b, page) = x86j_.pageBlocks[page];
		x86j_.pageBlocks[page] = index;
		x86j_.hasCode[page] = 1;
		x86jBake_(&b, page);
		x86jFrame_->writable[page] = x86jFrame_->writable[page + 1] = 1;
	}
	x86j_.blocks[index] = b;
	return index;
}

// --- Running

static bool x86jStart_(void) {
	size_t const frame = (sizeof(struct X86jFrame) + 4095) & ~(size_t) 4095;
	x86j_.pages = X86J_RAM_SIZE >> 12;
#ifdef X86J_OPS
	x86j_.code = malloc(X86J_CODE);
	if (!x86j_.code) {
#else
	x86j_.code = mmap(NULL, X86J_CODE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (x86j_.code == MAP_FAILED) {
#endif
		x86j_.code = NULL;
		return false;
	}
	x86jFrame_ = (struct X86jFrame*) (void*) x86j_.code;
	x86j_.end = x86j_.code + X86J_CODE;
	x86jFrame_->readable = malloc((1 << 20) + 1);
	x86jFrame_->writable = malloc((1 << 20) + 1);
	x86jFrame_->lookup = calloc(X86J_LOOKUP, sizeof(struct X86jEntry));
	x86jFrame_->far = calloc(X86J_LOOKUP, sizeof(struct X86jEntry));
	x86j_.blocks = malloc(X86J_BLOCKS * sizeof(struct X86jBlock));
	x86j_.pageBlocks = malloc(x86j_.pages * sizeof(int32_t));
	x86j_.hasCode = calloc(x86j_.pages + 1, 1);
	x86j_.baked = calloc(x86j_.pages, sizeof(uint8_t*));
	x86j_.rewritten = calloc(x86j_.pages, sizeof(uint8_t*));
	x86j_.spare = malloc(x86j_.pages);
	x86j_.spared = false;
	if (!x86jFrame_->readable || !x86jFrame_->writable || !x86jFrame_->lookup || !x86jFrame_->far || !x86j_.blocks || !x86j_.pageBlocks || !x86j_.hasCode || !x86j_.baked || !x86j_.rewritten || !x86j_.spare) {
		return false;
	}
	x86jFrame_->ram = X86J_RAM;
	x86jFrame_->tlb = x86.tlb;
	memset(x86jFrame_->readable, 1, (1 << 20) + 1);
	x86jFrame_->writable[1 << 20] = 1;
	x86j_.lines = 0;
	j_.e = (struct Emitter) { x86j_.code, x86j_.code + frame, x86j_.end };
	static bool (*const helpers[])(void) = { x86jRead_, x86jWrite_, x86jModify_, x86jSettle_, x86jMap_, x86jPort_, x86jSegment_, x86jMath_, x86jFloat_, x86jFlags_, x86jInterrupt_, x86jString_, x86jVector_, x86jMany_, x86jSeek_ };
	void* at[J_CALLS];
	memcpy(at, helpers, sizeof(at));
	jStubs(at);
	jFlush(x86j_.code + frame, j_.e.p);
	x86j_.start = (uint8_t*) (((uintptr_t) j_.e.p + 63) & ~(uintptr_t) 63);
	x86j_.ready = true;
	x86jForget();
	return true;
}
static __attribute__((unused)) void x86jEnd(void) {
	if (x86jFrame_) {
		free(x86jFrame_->readable);
		free(x86jFrame_->writable);
		free(x86jFrame_->lookup);
		free(x86jFrame_->far);
	}
	for (uint32_t page = 0; page < x86j_.pages && x86j_.baked && x86j_.rewritten; page++) {
		free(x86j_.baked[page]);
		free(x86j_.rewritten[page]);
	}
	free(x86j_.blocks);
	free(x86j_.pageBlocks);
	free(x86j_.hasCode);
	free(x86j_.baked);
	free(x86j_.rewritten);
	free(x86j_.spare);
	if (x86j_.code) {
#ifdef X86J_OPS
		free(x86j_.code);
#else
		munmap(x86j_.code, X86J_CODE);
#endif
	}
	memset(&x86j_, 0, sizeof(x86j_));
	x86jFrame_ = NULL;
}

static void x86jKnow_(struct X86jKnown* known) {
	memcpy(known->about, x86j_.about, sizeof(known->about));
	memcpy(known->kinds, x86j_.kinds, sizeof(known->kinds));
	known->view = x86j_.view;
}

// What the code is compiled for: found again only when a segment, the mode or the address lines are others
// (As memcmp, of whole words: a call to it is felt where a program changes its segments all the time)
static inline bool x86jAlike_(const void* a, const void* b, unsigned size) {
	uint32_t differ = 0;
	for (unsigned n = 0; n < size; n += 4) {
		uint32_t one, two;
		memcpy(&one, (const uint8_t*) a + n, 4);
		memcpy(&two, (const uint8_t*) b + n, 4);
		differ |= one ^ two;
	}
	return !differ;
}
static bool x86jView_(void) {
	uint8_t about[sizeof(x86j_.about)];
	memcpy(about, x86.base, 24);
	memcpy(about + 24, x86.limit, 24);
	// (Put together in a register: read back whole, separate bytes would have to be waited for)
	uint64_t last = 0;
	_Static_assert(sizeof(x86.rights) == 6, "six segments");
	memcpy(&last, x86.rights, 6);
	uint32_t const x86jCpu = x86.model | (x86ePentium_() ? x86ePrecision_() << 2 : 0);
	last |= (uint64_t) (uint8_t) ((x86.cpl == 3) << 1 | (x86.cr0 & X86_PG ? 4 : 0) | (x86.cr0 & X86_WP ? 8 : 0) | (x86.cpl ? 16 : 0) | (x86.cr0 & X86_PE ? 32 : 0)) << 48;
	last |= (uint64_t) ((X86J_LINES >> 20 & 1) | (x86.flags & X86_VM ? 2 : 0) | ((x86.flags & X86_VM ? 3 : x86.cpl) <= x86pIopl_() ? 4 : 0) | x86jCpu << 3) << 56;
	memcpy(about + 48, &last, 8);
	if (x86jAlike_(about, x86j_.about, sizeof(about))) {
		return true;
	}
	struct X86jFrame* const f = x86jFrame_;
	uint32_t const x86jLines = X86J_LINES;
	if (x86jLines != x86j_.lines) {
		x86jLinesAre_(x86jLines);
	}
	// (A program and its extender go back and forth between the same few)
	uint64_t parts[sizeof(about) / 8];
	memcpy(parts, about, sizeof(about));
	uint64_t mixed = 0;
	for (unsigned n = 0; n < sizeof(about) / 8; n++) {
		mixed = (mixed ^ parts[n]) * 0x9e3779b97f4a7c15u;
		mixed ^= mixed >> 32;
	}
	struct X86jKnown* const known = &x86j_.known[mixed & (X86J_KNOWN - 1)];
	if (known->view && x86jLines == x86j_.lines && x86jAlike_(about, known->about, sizeof(about))) {
		x86j_.view = known->view;
		x86j_.real = x86j_.views[known->view].mode & J_IN_REAL;
		memcpy(x86j_.kinds, known->kinds, sizeof(x86j_.kinds));
		memcpy(x86j_.about, about, sizeof(about));
		for (unsigned s = 0; s < 6; s++) {
			x86jSegmentIs_(s);
		}
		return true;
	}
	struct X86jView v = { .base = x86.base[X86_CS], .limit = x86.limit[X86_CS], .lines = x86jLines, .cpu = x86jCpu };
	v.mode = (x86.rights[X86_CS] & X86_BIG ? J_BIG : 0) | (x86.rights[X86_SS] & X86_BIG ? J_BIG_STACK : 0) | (x86eLater_() ? J_LATER : 0) |
		(!(x86.cr0 & X86_PG) ? 0 : J_PAGED | (x86.cpl == 3 ? J_USER : 0) | (x86.cr0 & X86_WP ? J_GUARDED : 0));
	if (!(x86.cr0 & X86_PE)) {
		v.mode |= v.limit == 0xffff && x86.rights[X86_CS] == (X86_READABLE | X86_WRITABLE | X86_CODE) ? J_TRUSTED | J_IN_REAL : 0;   // (else little is let)
	} else if (x86.flags & X86_VM) {
		v.mode |= J_IN_REAL | (x86pIopl_() == 3 ? J_TRUSTED : 0);
	} else {
		v.mode |= x86.cpl <= x86pIopl_() ? J_TRUSTED : 0;
	}
	bool const real = v.mode & J_IN_REAL, before = x86j_.real;
	x86j_.real = real;
	for (unsigned s = 0; s < 6; s++) {
		// (Most often one has changed)
		if (real == before && !memcmp(about + 4 * s, x86j_.about + 4 * s, 4) && !memcmp(about + 24 + 4 * s, x86j_.about + 24 + 4 * s, 4) && about[48 + s] == x86j_.about[48 + s]) {
			v.mode |= x86j_.kinds[s];
			continue;
		}
		uint32_t const limit = x86.limit[s];
		x86j_.kinds[s] = x86jSegmentKind_(x86.base[s], limit, x86.rights[s], real) << (J_SEGMENTS + 4 * s);
		v.mode |= x86j_.kinds[s];
		f->base[s] = x86.base[s];
		x86jEnds_(s);
	}
	enum { SAME = offsetof(struct X86jView, world) };
	if (x86j_.view && x86j_.view < x86j_.viewCount && x86jAlike_(&x86j_.views[x86j_.view], &v, SAME)) {
		memcpy(x86j_.about, about, sizeof(about));
		x86jKnow_(known);
		return true;
	}
	uint32_t* const first = &x86j_.viewHash[((v.base >> 4) * 0x9e3779b1u ^ v.mode * 0x85ebca6bu) >> 24];
	uint32_t view = *first;
	while (view && !x86jAlike_(&x86j_.views[view], &v, SAME)) {
		view = x86j_.views[view].next;
	}
	if (!view) {
		if (x86j_.viewCount == X86J_VIEWS) {
			x86jForget();
		}
		view = x86j_.viewCount++;
		v.world = 1;
		while (v.world < view && (x86j_.views[v.world].mode != v.mode || x86j_.views[v.world].limit != v.limit || x86j_.views[v.world].lines != v.lines || x86j_.views[v.world].cpu != v.cpu)) {
			v.world++;
		}
		v.next = *first;
		*first = view;
		x86j_.views[view] = v;
	}
	x86j_.view = view;
	memcpy(x86j_.about, about, sizeof(about));
	x86jKnow_(known);
	return true;
}

// The view after a block in which only one segment has become of another kind
static void x86jNextView_(void) {
	uint32_t const s = x86j_.turned, shift = J_SEGMENTS + 4 * s, was = x86j_.view, kind = x86jSegmentKind_(x86.base[s], x86.limit[s], x86.rights[s], false),
		from = was << 7 | s << 4 | kind, at = (from * 0x9e3779b1u) >> 24;
	if (x86j_.turns[at].from == from && x86j_.turns[at].to) {
		x86j_.view = x86j_.turns[at].to;
		x86j_.kinds[s] = kind << shift;
		x86jSegmentIs_(s);
		return;
	}
	x86jView_();
	// (Unless all of them had to be forgotten for it)
	struct X86jView const *const a = &x86j_.views[was], *const b = &x86j_.views[x86j_.view];
	if (was < x86j_.viewCount && ((a->mode & ~(15u << shift)) | kind << shift) == b->mode && a->base == b->base && a->limit == b->limit && a->lines == b->lines && a->cpu == b->cpu) {
		x86j_.turns[at].from = from;
		x86j_.turns[at].to = x86j_.view;
	}
}

// Compiled when it has been come to often enough
static int32_t x86jNew_(uint32_t ip, uint32_t at) {
	uint8_t* const seen = &x86j_.seen[(ip ^ x86.base[X86_CS] ^ x86j_.view << 7) & 0xffff];
	if (*seen < X86J_AFTER) {
		++*seen;
		return -1;
	}
	return x86jCompile_(ip, at);
}

// From a block to the next for as long as there is one, and why it ended; 0 when nothing was done
static int x86jBlocks_(void) {
	struct X86jFrame* const f = x86jFrame_;
	// (Code that can't be compiled for where it is: that is known before anything else is looked at)
	if (!(x86.cr0 & X86_PG) && !x86jHasBytes_((x86.base[X86_CS] + x86.ip) & X86J_LINES, 1)) {
		return 0;
	}
	x86jView_();
	uint32_t at;
	if (!x86jWhere_(x86.ip, &at)) {
		return 0;
	}
	if (!x86jRoom_()) {
		x86jForget();
		return 0;
	}
	int32_t index = x86jFindBlock_(x86.ip, at);
	if (index < 0) {
		index = x86jNew_(x86.ip, at);
		if (index < 0) {
			return 0;
		}
	}
	if (x86j_.blocks[index].none) {
		return J_BAIL;
	}
	x86j_.from = (int32_t) X86J_LEFT();
	if (x86j_.from < x86j_.blocks[index].cost) {
		return J_SHORT;
	}
	memcpy(f->r, x86.r, sizeof(f->r));
	f->flags = x86.flags;
	f->kind = 0;
	f->irq = x86.irq;
	for (unsigned n = 0; n < 6; n++) {
		f->selector[n] = x86.s[n];
	}
	f->system[0] = x86.ldtr;
	f->system[1] = x86.tr;
	f->system[2] = x86.cr0;
	f->left = x86j_.from;
	f->pipe = 0;
	enum X86jReason why;
	bool waits = false;
	for (;;) {
		uint32_t const ip = x86j_.blocks[index].ip;
		int32_t const left = f->left;
		struct X86jBlock const* const b = &x86j_.blocks[index];
		if (b->view < X86J_VIEWS) {
			f->lookup[b->ip & (X86J_LOOKUP - 1)] = (struct X86jEntry) { b->ip, b->view, (uintptr_t) b->checked };
		}
		if (b->view < X86J_VIEWS && x86j_.views[b->view].mode & J_IN_REAL) {
			f->far[b->ip & (X86J_LOOKUP - 1)] = (struct X86jEntry) { b->ip | x86j_.views[b->view].base << 12, x86j_.views[b->view].world, (uintptr_t) b->checked };
		}
#ifdef X86J_OPS
		why = jRun_(b->entry);
#else
		enum X86jReason (*enter)(void*);
		memcpy(&enter, &x86j_.enter, sizeof(enter));
		why = enter(b->entry);
#endif
		x86.pipe = x86j_.pipes[x86j_.part ? x86j_.part - 1 : f->pipe];
		x86j_.part = 0;
		if (x86j_.views[x86j_.view].mode & J_IN_REAL) {
			for (unsigned n = 0; n < 6; n++) {
				x86.s[n] = (uint16_t) f->selector[n];
			}
			// (Only where the code is makes another view)
			bool const moved = f->base[X86_CS] != x86.base[X86_CS];
			memcpy(x86.base, f->base, sizeof(x86.base));
			if (moved) {
				x86jView_();
			} else {
				memcpy(x86j_.about, f->base, sizeof(f->base));
			}
		}
		// (After one that did nothing the instruction after a load of SS is still to come)
		waits = waits && f->ip == ip && f->left == left;
		if (why == J_MOVED) {
			if (x86j_.views[x86j_.view].mode & J_IN_REAL) {
				waits = true;
			} else if (x86j_.turned == X86_SS) {
				waits = true;
				x86jView_();
			} else {
				x86jNextView_();
			}
			why = J_LOOK;
		}
		if (why > J_LOOK || !x86jWhere_(f->ip, &at)) {
			break;
		}
		if (!x86jRoom_()) {
			x86jForget();
			break;
		}
		index = x86jFindBlock_(f->ip, at);
		if (index < 0 && waits) {
			index = x86jNew_(f->ip, at);         // (what comes after a load of SS is never come to from elsewhere)
		}
		if (index < 0 || x86j_.blocks[index].none) {
			break;
		}
		if (why == J_RETIRED) {
			// (Those that jump to the old one go on to the new one from now on)
			struct X86jBlock const *const old = &x86j_.blocks[f->site], *const new = &x86j_.blocks[index];
			if (old->dead && old->ip == new->ip && old->view == new->view && old->at == new->at) {
				jDivert(old->entry, new->entry);
				jFlush(old->entry, old->entry + 8);
			}
		} else if (why != J_LOOK) {
			uint8_t* const site = x86j_.code + f->site;
			jPatch(site, why == J_LINK ? x86j_.blocks[index].entry : x86j_.blocks[index].checked);
			jFlush(site, site + 4);
		}
	}
	x86jSettle_();
	memcpy(x86.r, f->r, sizeof(f->r));
	x86.flags = f->flags;
	x86.ip = f->ip;
	x86.inhibit = waits;
	x86j_.done += (unsigned) (x86j_.from - f->left);
	x86pSpend_((unsigned) (x86j_.from - f->left));
	return (int) why;
}

// Whether it can be: the first time, room for the code is asked for
static bool x86jReady(void) {
	if (!x86j_.ready && !x86j_.failed && !x86jStart_()) {
		x86j_.failed = true;
	}
	return x86j_.ready;
}
static __attribute__((unused)) void x86jRun(void) {
	if (!x86jReady()) {
		x86eRun();
		return;
	}
	if (setjmp(x86pOut_)) {
		x86eDeliver_();
		x86j_.fresh = true;
	}
	while (X86P_MORE) {
		if (x86j_.fresh && !(x86.inhibit | x86.shut | x86.halted | x86.trapped | x86.nmi | (x86.care & ~X86_PAGED)) &&
				!(x86.irq && x86.flags & X86_IF) && !(x86.flags & (X86_TF | X86_RF)) && (!(x86.flags & X86_VM) || x86.care & X86_PAGED)) {
			int const why = x86jBlocks_();
			if (why && (why <= J_LOOK || !(X86P_MORE))) {
				continue;
			}
			x86j_.fresh = why;
		}
		uint32_t const ip = x86.ip, base = x86.base[X86_CS];
		bool const after = x86j_.fresh;
		x86eStep_();
		// (After a block what it left is run, and then the next may follow)
		x86j_.fresh = after || x86.ip - ip > X86E_LENGTH || x86.ip == ip || x86.base[X86_CS] != base;
	}
}
