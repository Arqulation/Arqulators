/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The V810's recompiler, laid out as arqGBA's is: blocks that count their own clocks, a careful copy of a block that
// checks for what's due before each instruction, links between blocks, a map of the memory that code was compiled from,
// removed blocks that come back with their code, and loops that only wait passed over. What isn't compiled, and the
// stretch up to an event until a block has earned its careful copy, runs on the exact processor (v810.inc). A machine
// ends up the same with it or without.
//
// One file of the machine's includes this, having defined the macros below; docs/V810.md goes through them.
//
//   V810JIT_NAME(x)         x with the machine's prefix
//   V810JIT_BUS             the machine's type
//   V810JIT_ENV             the name of the environment variable that turns it off with 0, and with 2 has it make
//                           operations where it could make code. With STATS, SMALL and DUMP
//                           after it: 1 tells what it did, 1 gives it little code memory, a folder gets each block's code
//   V810JIT_CPU(m)          its struct V810*
//   V810JIT_SLOT(m)         its struct Jit*, as a place to keep it: NULL without one
//   V810JIT_LIMIT(m)        the clock at which something is due
//   V810JIT_RAM(m), V810JIT_RAM_AT, V810JIT_RAM_SIZE
//                           the memory that compiled code reaches by itself: where the machine keeps it, its address, and
//                           its size, a power of 2 that the address is a multiple of. Constants, but for the first
//   V810JIT_SOURCE(m, a)    where the program at a is, in the RAM or in what never changes, or NULL
//   V810JIT_SPACE(m, a)     how many bytes of it follow there, or 0
//   V810JIT_PC_OF(k)        an address of a program again from its lower 28 bits, the rest being anything
//   V810JIT_MISS(m, a)      the clocks for each word of program at a that the cache hasn't, 1 to V810JIT_MISS_MOST
//   V810JIT_LOAD(m, kind, a), V810JIT_STORE(m, kind, a, v)
//                           an access that isn't the RAM's, or isn't aligned, as v810.inc would make it: a isn't aligned yet,
//                           a load gives all 32 bits, and v has the whole register
//   V810JIT_STEP(m)         V810_NAME(Step)
//   V810JIT_WANTED(m)       V810_NAME(Wanted)
//   V810JIT_AGAIN(m, from)  as V810_AGAIN: may take the clock on past rounds that only wait
//   V810JIT_WROTE(m, w)     compiled code wrote to the RAM if w isn't 0: for telling whether a loop only waits
//
// With V810_OWN_BUS every access goes to V810JIT_LOAD and _STORE, the RAM's too, and they add all its clocks. The clocks
// that V810_BEGIN adds have to follow from the instruction and from what the one before left, which the machine puts in
// up to 32 bits, 0 if it's nothing. A branch, taken or not, and a jump leave nothing that makes a difference. Then
// there are also:
//
//   V810JIT_BEFORE(m), V810JIT_SET_BEFORE(m, b)
//                           what the last instruction left, from the machine and to it
//   V810JIT_AFTER(op)       what an instruction leaves, from its first halfword
//   V810JIT_WAITS(b, op)    the clocks V810_BEGIN adds to one after that
//   V810JIT_VARIANT(b, op)  1 to 7 by the difference that makes to it, in clocks or to its access, or 0 for none
//   V810JIT_LIKE(v, op)     something left that makes that difference
//   V810JIT_ACCESS(m, kind, v)
//                           told before each V810JIT_LOAD of the instruction's variant
//   V810JIT_MISSED(m, a, most)
//                           the clocks from now to have a word of program at a, or -1 with nothing done if they're over most
//   V810JIT_JUMP_CLOCKS     V810_JUMP_CLOCKS with the cache on: a constant
// and, if it likes, for loads from the RAM without a call (all these or none):
//   V810JIT_FREE_AT, V810JIT_REFRESH_AT, V810JIT_STORES_AT
//                           where it keeps when the bus is free, when it's next wanted by something but a store (both 32
//                           bits, in clocks), and how many stores wait (8 bits), as offsets from its struct V810
//   V810JIT_RAM_CLOCKS(n)   what n bytes take on the bus
//   V810JIT_IN_ROW(v)       whether a variant is a load right after one, V810JIT_ROW one that is, and
//   V810JIT_AFTER_LOAD(row) the clocks from the bus's end to the next instruction
//
// and for programs with the cache off, which otherwise run exactly (both or neither):
//   V810JIT_PROGRAM(m, a, run, most)
//                           the clocks waited in a run of fetches from a on (setRuns has its form), without the run's own
//                           between them, or -1 with nothing done if they're over most. If it ends in a jump, that too,
//                           but for V810JIT_JUMP_CLOCKS
//   V810JIT_JUMPED(m)       V810_JUMP_CLOCKS, which have to be V810JIT_JUMP_CLOCKS
//
// V810JIT_MISS, V810JIT_WROTE and V810JIT_RAM_WAITS aren't asked for.
//
// It may define V810JIT_RAM_WAITS(kind), clocks that the RAM adds to an access, V810JIT_MISS_MOST, and V810_MORE if
// v810.inc has it too.
//
// The clock must not be past a due event by more than one instruction, so whatever makes one due sooner lowers the limit.

#include "v810jit.h"

#if V810JIT_HERE

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#ifndef V810JIT_RAM_WAITS
#define V810JIT_RAM_WAITS(kind) 0
#endif
#ifndef V810JIT_JUMP_CLOCKS
#define V810JIT_JUMP_CLOCKS 3
#endif
#ifdef V810_OWN_BUS
#undef V810JIT_MISS
#undef V810JIT_WROTE
#define V810JIT_MISS(m, a) 0
#define V810JIT_WROTE(m, w) ((void) 0)
#endif
#ifndef V810JIT_MISS_MOST
#define V810JIT_MISS_MOST 8
#endif

_Static_assert(!(V810JIT_RAM_SIZE & (V810JIT_RAM_SIZE - 1)) && !(V810JIT_RAM_AT & (V810JIT_RAM_SIZE - 1)), "the RAM's size and place");

#include "v810jit-internal.inc"

// --- Decoding ---

static const uint8_t* programAt(const V810JIT_BUS* f, uint32_t pc) {
	return V810JIT_SOURCE(f, pc);
}

static bool inRam(uint32_t a) {
	return a - V810JIT_RAM_AT < V810JIT_RAM_SIZE;
}

static uint32_t half(const uint8_t* p) {
	return p[0] | (uint32_t) p[1] << 8;
}

static void decode(const V810JIT_BUS* f, uint32_t pc, struct Inst* in) {
	uint8_t const* const p = programAt(f, pc);
	uint32_t const op = half(p);
	unsigned const code = op >> 10;
	*in = (struct Inst) { .pc = pc, .r1 = op & 31, .r2 = op >> 5 & 31, .len = code < 0x28 ? 2 : 4, .cost = 1, .kind = K_END };
	uint32_t const small = (uint32_t) ((int32_t) (op << 27) >> 27);
	if (code < 0x28) {
#ifdef V810_MORE
		enum { K_MORE = K_STEP }; // the machine's own instructions
#else
		enum { K_MORE = K_END };
#endif
		static const uint8_t kinds[0x20] = {
			K_MOV, K_ADD, K_SUB, K_CMP, K_SHL, K_SHR, K_JMP, K_SAR, K_MUL, K_STEP, K_MULU, K_STEP, K_OR, K_AND, K_XOR, K_NOT,
			K_MOVI, K_ADDI, K_SETF, K_CMPI, K_SHLI, K_SHRI, K_MORE, K_SARI, K_END, K_END, K_END, K_END, K_END, K_STEP, K_MORE, K_END,
		};
		in->kind = code < 0x20 ? kinds[code] : K_BCOND;
		in->imm = code >= 0x14 ? in->r1 : small;
		in->cost = in->kind == K_JMP ? V810JIT_JUMP_CLOCKS : in->kind == K_MUL || in->kind == K_MULU ? 13 : 1;
#ifdef V810_OWN_BUS
		if (code == 0x1C && in->r1 != 24 && in->r1 != 25) {
			in->kind = K_STEP; // LDSR, but for the cache's and the trap's registers, which blocks depend on
		}
#endif
		if (in->kind == K_BCOND) {
			in->cond = op >> 9 & 15;
			in->imm = pc + (uint32_t) ((int32_t) (op << 23) >> 23 & ~1);
		} else if (in->kind == K_SETF) {
			in->cond = in->r1 & 15;
		}
		return;
	}
	uint32_t const low = half(p + 2);
	in->imm = (uint32_t) (int32_t) (int16_t) low;
	switch (code) {
	case 0x28: in->kind = K_MOVEA; break;
	case 0x29: in->kind = K_ADDI16; break;
	case 0x2A:
	case 0x2B:
		in->kind = code == 0x2A ? K_JR : K_JAL;
		in->imm = pc + ((uint32_t) ((int32_t) (op << 22) >> 6) | (low & 0xFFFE));
		in->cost = V810JIT_JUMP_CLOCKS;
		break;
	case 0x2C: in->kind = K_ORI; in->imm = low; break;
	case 0x2D: in->kind = K_ANDI; in->imm = low; break;
	case 0x2E: in->kind = K_XORI; in->imm = low; break;
	case 0x2F: in->kind = K_MOVHI; in->imm = low << 16; break;
	case 0x30: in->kind = K_LOAD; in->access = V810JIT_S8; break;
	case 0x31: in->kind = K_LOAD; in->access = V810JIT_S16; break;
	case 0x33: in->kind = K_LOAD; in->access = V810JIT_32; break;
	case 0x34: in->kind = K_STORE; in->access = V810JIT_8; break;
	case 0x35: in->kind = K_STORE; in->access = V810JIT_16; break;
	case 0x37: in->kind = K_STORE; in->access = V810JIT_32; break;
	case 0x38: in->kind = K_LOAD; in->access = V810JIT_IN8; break;
	case 0x39: in->kind = K_LOAD; in->access = V810JIT_IN16; break;
	case 0x3B: in->kind = K_LOAD; in->access = V810JIT_IN32; break;
	case 0x3C: in->kind = K_STORE; in->access = V810JIT_IN8; break;
	case 0x3D: in->kind = K_STORE; in->access = V810JIT_IN16; break;
	case 0x3F: in->kind = K_STORE; in->access = V810JIT_IN32; break;
	case 0x3A:
	case 0x3E: in->kind = K_STEP; break; // CAXI, and floating point
	default: break;
	}
}

#ifndef V810_OWN_BUS
static uint32_t jitKey(const V810JIT_BUS* f, uint32_t pc, bool loaded, unsigned stored) {
	unsigned const off = V810JIT_CPU(f)->chcw & 2 ? 0 : VARIANT_UNCACHED;
	uint8_t const* const p = loaded || stored ? programAt(f, pc) : NULL;
	if (!p) {
		return keyOf(pc, off);
	}
	unsigned const code = p[1] >> 2;
	bool const load = code == 0x30 || code == 0x31 || code == 0x33;
	bool const store = code == 0x34 || code == 0x35 || code == 0x37 || code == 0x3C || code == 0x3D || code == 0x3F;
	return keyOf(pc, off | (load && loaded ? 1 : store && stored ? stored + 1 : 0));
}

#else
static uint32_t keyAfter(const V810JIT_BUS* f, uint32_t pc, uint32_t before) {
	uint8_t const* const p = before ? programAt(f, pc) : NULL;
	return keyOf(pc, p ? V810JIT_VARIANT(before, half(p)) : 0);
}
#endif

// The key of where the processor is
#ifdef V810_OWN_BUS
#define KEY_NOW(f, c, pc) (keyAfter(f, pc, V810JIT_BEFORE(f)) ^ ((c)->chcw & 2 ? 0 : (uint32_t) VARIANT_UNCACHED << 28))
#else
#define KEY_NOW(f, c, pc) jitKey(f, pc, (c)->loaded, (c)->stored)
#endif

// --- Blocks ---

static struct Block** hashOf(struct Jit* j, uint32_t pc) {
	return &j->hash[(pc >> 1 ^ pc >> 13) & 0xFFF];
}

static struct Link* jitNewLink(struct Jit* j, struct Block* from, uint32_t target, uint32_t* number) {
	uint32_t n = j->linkSpare;
	if (n) {
		j->linkSpare = (uint32_t) (uintptr_t) j->links[n - 1];
	} else if (j->linkCount == j->linkCap) {
		uint32_t const cap = j->linkCap ? j->linkCap * 2 : 4096;
		struct Link** const more = realloc(j->links, cap * sizeof *more);
		if (!more) {
			return NULL;
		}
		j->links = more;
		j->linkCap = cap;
	}
	struct Link* const l = &from->out[from->outs++];
	n = n ? n : ++j->linkCount;
	*l = (struct Link) { .target = target, .from = from, .number = n };
	j->links[n - 1] = l;
	*number = n;
	return l;
}

// A block's links' numbers are for others again: until then each spare one's place has the next's number
static void spareLinks(struct Jit* j, struct Block* b) {
	while (b->outs) {
		uint32_t const n = b->out[--b->outs].number;
		j->links[n - 1] = (struct Link*) (uintptr_t) j->linkSpare;
		j->linkSpare = n;
	}
}

static void freeBlock(struct Block* b) {
	free(b->out);
	free(b->bytes);
	free(b);
}

// Where a JMP looks for a block. It has any address, also one whose top bits make it look like another's key: with the
// cache off it looks for an odd number, and blocks for after a load or a store, where no JMP goes, aren't there.
static bool jumpKey(uint32_t key, uint32_t* look) {
	uint32_t const variant = (key ^ pcOf(key)) >> 28;
	*look = key | (variant == VARIANT_UNCACHED);
	return !variant || variant == VARIANT_UNCACHED;
}

// What's in a place where no block is: a number that's looked for in another place
static uint32_t nowhere(uint32_t place) {
	return place ? 1 : 3;
}

static void setLookup(struct Jit* j, uint32_t key, void* code) {
	uint32_t pc;
	if (!jumpKey(key, &pc)) {
		return;
	}
	struct Lookup* const l = &j->lookup[lookupAt(pc)];
	if (code) {
		l->pc = pc;
		l->code = code;
	} else if (l->pc == pc) {
		l->pc = nowhere(lookupAt(pc));
		l->code = NULL;
	}
}

static void markPages(struct Jit* j, const struct Block* b) {
	for (uint32_t a = (b->pc - V810JIT_RAM_AT) >> V810JIT_PAGE; a <= (b->seen - 1 - V810JIT_RAM_AT) >> V810JIT_PAGE; a++) {
		j->map[a] = 1;
	}
}

static bool addPages(struct Jit* j, struct Block* b) {
	if (!inRam(b->pc)) {
		return true;
	}
	for (uint32_t p = (b->pc - V810JIT_RAM_AT) >> 10; p <= (b->seen - 1 - V810JIT_RAM_AT) >> 10; p++) {
		struct PageNode* const n = malloc(sizeof *n);
		if (!n) {
			return false;
		}
		*n = (struct PageNode) { b, j->pages[p] };
		j->pages[p] = n;
	}
	markPages(j, b);
	return true;
}

static void removeBlock(struct Jit* j, struct Block* b) {
	if (!b->valid) {
		return;
	}
	b->valid = false;
	j->live[b->stretch] -= b->size;
	j->kills++;
	if (!b->careful) {
		setLookup(j, b->key, NULL);
	}
	for (struct Link* l = b->incoming; l; l = l->next) {
		l->to = NULL;
		linkTo(j, l->site, l->stub);
	}
	b->incoming = NULL;
	for (unsigned n = 0; n < b->outs; n++) {
		struct Link* const l = &b->out[n];
		if (l->to) {
			struct Link** at = &l->to->incoming;
			while (*at && *at != l) {
				at = &(*at)->next;
			}
			if (*at) {
				*at = l->next;
			}
			l->to = NULL;
			linkTo(j, l->site, l->stub);
		}
	}
	if (inRam(b->pc) && !b->careful) {
		for (uint32_t p = (b->pc - V810JIT_RAM_AT) >> 10; p <= (b->seen - 1 - V810JIT_RAM_AT) >> 10; p++) {
			for (struct PageNode** at = &j->pages[p]; *at; at = &(*at)->next) {
				if ((*at)->block == b) {
					struct PageNode* const gone = *at;
					*at = gone->next;
					free(gone);
					break;
				}
			}
		}
		for (uint32_t a = (b->pc - V810JIT_RAM_AT) >> V810JIT_PAGE; a <= (b->seen - 1 - V810JIT_RAM_AT) >> V810JIT_PAGE; a++) {
			j->map[a] = 0;
		}
		for (uint32_t p = (b->pc - V810JIT_RAM_AT) >> 10; p <= (b->seen - 1 - V810JIT_RAM_AT) >> 10; p++) {
			for (const struct PageNode* n = j->pages[p]; n; n = n->next) {
				markPages(j, n->block);
			}
		}
	}
	if (b->twin) {
		removeBlock(j, b->twin);
	}
}

// Lays a stretch out from its start: nothing in it may be in use
static void fill(struct Jit* j, unsigned n) {
	uint8_t* const base = j->start + (size_t) n * j->stretchSize;
	j->stretch = n;
	j->hot = base;
	j->hotEnd = base + j->stretchSize / 8 * 3;
	j->cold = j->hotEnd;
	j->coldEnd = base + j->stretchSize;
}

static void takeOff(struct Block** list, const struct Block* b, bool hash) {
	while (*list && *list != b) {
		list = hash ? &(*list)->hashNext : &(*list)->stretchNext;
	}
	if (*list) {
		*list = hash ? b->hashNext : b->stretchNext;
	}
}

// All blocks with code in a stretch go, each with its careful copy or the block it's a copy of, so nothing leads there
static void evict(struct Jit* j, unsigned n) {
	while (j->in[n]) {
		struct Block* const b = j->in[n];
		struct Block* const pair[2] = { b, b->twin };
		removeBlock(j, b);
		for (unsigned i = 0; i < 2; i++) {
			struct Block* const gone = pair[i];
			if (gone) {
				takeOff(&j->in[gone->stretch], gone, false);
				if (!gone->careful) {
					takeOff(hashOf(j, gone->key), gone, true);
				}
				spareLinks(j, gone);
				freeBlock(gone);
			}
		}
	}
	j->reclaims++;
}

// Goes on in the next stretch, or, with all of them begun, in the one with the least code still in use. Not in the one
// just filled, nor where the block is that gets a careful copy.
static bool nextStretch(struct Jit* j) {
	if (j->used < j->stretches) {
		fill(j, j->used++);
		return true;
	}
	int least = -1;
	for (unsigned n = 0; n < j->stretches; n++) {
		if (n != j->stretch && !(j->pinned && n == j->pinned->stretch) && (least < 0 || j->live[n] < j->live[least])) {
			least = (int) n;
		}
	}
	if (least < 0) {
		return false;
	}
	evict(j, (unsigned) least);
	fill(j, (unsigned) least);
	return true;
}

static void flush(struct Jit* j) {
	for (unsigned n = 0; n < STRETCHES; n++) {
		for (struct Block* b = j->in[n], *next; b; b = next) {
			next = b->stretchNext;
			freeBlock(b);
		}
		j->in[n] = NULL;
		j->live[n] = 0;
	}
	memset(j->hash, 0, sizeof j->hash);
	for (unsigned p = 0; p < sizeof j->pages / sizeof *j->pages; p++) {
		for (struct PageNode* n = j->pages[p], *next; n; n = next) {
			next = n->next;
			free(n);
		}
		j->pages[p] = NULL;
	}
	memset(j->map, 0, sizeof j->map);
	for (unsigned n = 0; n < 1u << LOOKUP_BITS; n++) {
		j->lookup[n] = (struct Lookup) { .pc = nowhere(n) };
	}
	j->linkCount = j->linkSpare = 0;
	j->used = 1;
	fill(j, 0);
	j->flushes++;
}

static bool among(const uint32_t* list, uint32_t pc) {
	return list[pc >> 1 & 63] == pc;
}

#ifdef V810JIT_PROGRAM
// With the cache off: where the fetches are asked for, and which. An instruction's work doesn't depend on the time but for
// loads, stores and those left to the exact processor, so all the fetches up to such a one, or a branch, are asked for
// at once. A run has the clocks from each halfword's fetch to the next, plus one, in four bits each from the lowest
// on, and at the top whether it ends in a jump. (In a careful copy each instruction is one.) Returns the clocks all of
// them wait if the bus does nothing else, about.
static unsigned setRuns(struct Inst* in, unsigned count, bool careful) {
	enum { MOST = 15 };
	struct Inst* first = NULL;
	unsigned n = 0;
	for (struct Inst* i = in; i < in + count; i++) {
		if (i->kind == K_STEP) {
			first = NULL;
			continue;
		}
		if (!first || careful || n + i->len / 2 > MOST) {
			first = i;
			n = 0;
		}
		bool const jump = i->kind == K_JR || i->kind == K_JAL || i->kind == K_JMP || (i->kind == K_BCOND && i->cond == 5);
		unsigned const work = jump || i->kind == K_BCOND ? 0 : i->cost; // (a branch that isn't taken takes its clock later)
		if (i->len == 4) {
			first->run |= (uint64_t) (i->wait + 1) << 4 * n++;
			first->run |= (uint64_t) (work + 1) << 4 * n++;
		} else {
			first->run |= (uint64_t) (i->wait + work + 1) << 4 * n++;
		}
		first->run |= (uint64_t) jump << 60;
		first = i->kind == K_LOAD || i->kind == K_STORE || i->kind == K_BCOND ? NULL : first;
	}
	return (in[count - 1].pc - in->pc) / 2 * 4;
}
#endif

static struct Block* compile(struct Jit* j, uint32_t key, bool careful) {
	V810JIT_BUS* const f = j->f;
	uint32_t const pc = pcOf(key);
	unsigned const variant = (key ^ pc) >> 28 & 7;
	bool const uncached = (key ^ pc) >> 28 & VARIANT_UNCACHED;
	// The same code as before, come back
	for (struct Block* b = *hashOf(j, key); b && !careful; b = b->hashNext) {
		if (b->key == key && !b->valid && !b->careful && !memcmp(b->bytes, programAt(f, pc), b->seen - pc) && b->idle == among(j->idle, b->backAt) &&
			(j->trap < b->pc || j->trap >= b->end)) {
			b->valid = true;
			j->live[b->stretch] += b->size;
			if (b->twin) {
				b->twin->valid = true;
				j->live[b->twin->stretch] += b->twin->size;
			}
			b->fires = 0;
			if (!addPages(j, b)) {
				return NULL;
			}
			setLookup(j, key, b->entry);
			j->revived++;
			return b;
		}
	}
	struct Inst in[MAX_INSTS];
	unsigned count = 0, worst = 0, stored = variant > 1 ? variant - 1 : 0, links = 0;
	unsigned const perWord = V810JIT_MISS(f, pc);
	uint32_t at = pc, words = ~0u;
	bool loaded = variant == 1, ended = false;
	uint16_t before[MAX_INSTS]; // the most clocks before each
#ifdef V810_OWN_BUS
	uint32_t const like = variant ? V810JIT_LIKE(variant, half(programAt(f, pc))) : 0;
	uint32_t prior = like;
#endif
	while (count < MAX_INSTS) {
		uint32_t const space = V810JIT_SPACE(f, at);
		if (space < 4 || at == j->trap) {
			break;
		}
		struct Inst* const i = &in[count];
		decode(f, at, i);
		if (i->kind == K_END || worst > MAX_WORST) {
			break;
		}
#ifdef V810_OWN_BUS
		uint32_t const op = half(programAt(f, at));
		i->cost = i->kind == K_LOAD || i->kind == K_STORE ? 0 : i->cost;
		i->wait = i->kind == K_STEP ? 0 : (uint8_t) V810JIT_WAITS(prior, op); // (a step counts its own)
		i->variant = (uint8_t) V810JIT_VARIANT(prior, op);
		i->after = prior = V810JIT_AFTER(op);
		worst += i->wait;
		(void) loaded;
#else
		if (i->kind == K_LOAD) {
			i->cost = i->access >= V810JIT_IN8 ? 3 : loaded ? 2 : 3;
		} else if (i->kind == K_STORE) {
			i->cost = stored >= 2 ? 2 : 1;
		}
#endif
		loaded = i->kind == K_LOAD && i->access < V810JIT_IN8;
		stored = i->kind == K_STORE ? stored < 2 ? stored + 1 : 2 : 0;
		i->loaded = loaded;
		i->stored = (uint8_t) stored;
#ifdef V810_OWN_BUS
		before[count++] = (uint16_t) (worst - i->wait);
#else
		before[count++] = (uint16_t) worst;
#endif
		for (uint32_t w = at >> 2; w <= (at + i->len - 1) >> 2; w++) {
			worst += w != words && !uncached ? perWord : 0;
			words = w;
		}
		worst += i->cost + (uncached ? i->len / 2 * (perWord / 2) : 0) + (i->access < V810JIT_IN8 && (i->kind == K_LOAD || i->kind == K_STORE) ? V810JIT_RAM_WAITS(i->access) : 0);
		at += i->len;
		links += i->kind == K_BCOND;
		if (i->kind == K_JR || i->kind == K_JAL || i->kind == K_JMP || (i->kind == K_BCOND && (i->imm <= i->pc || i->cond == 5))) {
			ended = true;
			break;
		}
	}
	if (!count) {
		return NULL;
	}
	for (unsigned n = 0; n < count; n++) {
		in[n].rest = n + 1 < count ? (uint16_t) (before[count - 1] - before[n + 1]) : 0;
	}
	unsigned most = before[count - 1];
#ifdef V810JIT_PROGRAM
	most += uncached ? setRuns(in, count, careful) : 0;
#endif
	struct Block* const b = calloc(1, sizeof *b);
	if (!b) {
		return NULL;
	}
	b->key = key;
	b->pc = pc;
#ifdef V810_OWN_BUS
	b->before = like;
#else
	b->before = (variant == 1) | (variant > 1 ? variant - 1 : 0) << 8;
#endif
	b->end = at;
	b->seen = !ended && V810JIT_SPACE(f, at) >= 2 ? at + 2 : at;
	b->careful = careful;
	b->uncached = uncached;
	b->miss = (uint8_t) perWord;
	b->backTo = 1;
	const struct Inst* const last = &in[count - 1];
	if (ended && last->kind == K_BCOND && last->imm <= last->pc) {
		b->backTo = last->imm;
		b->backAt = last->pc;
		b->idle = among(j->idle, last->pc);
#ifdef V810_OWN_BUS
		if (!inRam(pc) && b->backAt - b->backTo <= 1024) {
			for (uint32_t p = b->backTo >> 4; p <= b->backAt >> 4; p++) {
				struct Loop* const l = &j->loops[p & 1023];
				// (Of loops in loops the innermost)
				if (l->at < p << 4 || l->to >= (p + 1) << 4 || l->at - l->to >= b->backAt - b->backTo) {
					*l = (struct Loop) { b->backTo, b->backAt, 0 };
				}
			}
		}
#endif
	}
	b->bytes = malloc(b->seen - pc);
	b->out = calloc((links + 2) * EITHER(j, 1, 2), sizeof *b->out); // (operations have a block's instructions twice)
	if (!b->bytes || !b->out) {
		free(b->bytes);
		free(b->out);
		free(b);
		return NULL;
	}
	memcpy(b->bytes, programAt(f, pc), b->seen - pc);
	for (unsigned tries = 0; ; tries++) {
		const uint8_t* const hot = j->hot;
		const uint8_t* const cold = j->cold;
		if (j->hotEnd - hot >= HOT_ROOM && j->coldEnd - cold >= COLD_ROOM && EITHER(j, backendCompile(j, b, in, count, most), opsCompile(j, b, in, count, most))) {
			b->size = (uint32_t) ((j->hot - hot) + (j->cold - cold));
			break;
		}
		spareLinks(j, b);
		unsigned const reclaims = (unsigned) j->reclaims;
		bool const more = !tries && nextStretch(j);
		j->killed |= reclaims != (unsigned) j->reclaims; // a link the caller has may be gone
		if (!more) {
			freeBlock(b);
			return NULL;
		}
	}
	b->valid = true;
	b->stretch = (uint8_t) j->stretch;
	j->live[b->stretch] += b->size;
	b->stretchNext = j->in[b->stretch];
	j->in[b->stretch] = b;
	j->compiled++;
	j->ends[ended ? last->kind : K_END]++;
	if (careful) {
		j->carefuls++;
		return b;
	}
	b->hashNext = *hashOf(j, key);
	*hashOf(j, key) = b;
	if (!addPages(j, b)) {
		b->valid = false;
		return NULL;
	}
	setLookup(j, key, b->entry);
	return b;
}

static struct Block* find(struct Jit* j, uint32_t key) {
	for (struct Block* b = *hashOf(j, key); b; b = b->hashNext) {
		if (b->key == key && b->valid) {
			return b;
		}
	}
	return NULL;
}

// --- Changes to the program ---

void V810JIT_NAME(Written)(V810JIT_BUS* f, uint32_t address, unsigned size) {
	struct Jit* const j = V810JIT_SLOT(f);
	for (struct PageNode* n = j->pages[(address - V810JIT_RAM_AT) >> 10], *next; n; n = next) {
		next = n->next;
		struct Block* const b = n->block;
		if (address < b->seen && address + size > b->pc && memcmp(b->bytes, V810JIT_RAM(f) + (b->pc - V810JIT_RAM_AT), b->seen - b->pc)) {
			removeBlock(j, b);
			j->killed = true;
		}
	}
}

void V810JIT_NAME(StateLoaded)(V810JIT_BUS* f) {
	struct Jit* const j = V810JIT_SLOT(f);
	if (!j) {
		return;
	}
	for (unsigned n = 0; n < j->used; n++) {
		for (struct Block* b = j->in[n]; b; b = b->stretchNext) {
			if (b->valid && !b->careful && inRam(b->pc) && memcmp(b->bytes, V810JIT_RAM(f) + (b->pc - V810JIT_RAM_AT), b->seen - b->pc)) {
				removeBlock(j, b);
			}
		}
	}
	j->next = 1;
}

const uint8_t* V810JIT_NAME(Map)(const V810JIT_BUS* f) {
	return V810JIT_SLOT(f) ? V810JIT_SLOT(f)->map : NULL;
}

// --- From compiled code ---

// After a helper: whether compiled code has to leave, and the room it goes on with
static uint64_t settle(struct Jit* j) {
	V810JIT_BUS* const f = j->f;
	int32_t const pending = j->h.info & 0xFFFF, need = (int32_t) (j->h.info >> 16);
	bool const leave = j->killed || V810JIT_LIMIT(f) <= V810JIT_CPU(f)->clock + need || V810JIT_WANTED(f);
	j->h.limit = V810JIT_LIMIT(f);
	j->h.room = (int32_t) ((uint32_t) V810JIT_LIMIT(f) - (uint32_t) V810JIT_CPU(f)->clock + (leave ? 0 : (uint32_t) pending));
	return (uint64_t) leave << 32;
}

// What compiled code calls. Operations call them too, by name: without this they'd be inlined there, and what they
// call themselves no longer in them, which made the recompiler up to 4% slower
#define HELPER __attribute__((noinline))

static HELPER uint64_t jitHelpLoad(V810JIT_BUS* f, uint32_t a, uint32_t kind) {
	struct Jit* const j = V810JIT_SLOT(f);
#ifdef V810_OWN_BUS
	unsigned const variant = kind >> 4;
	kind &= 15;
	V810JIT_ACCESS(f, kind, variant);
#endif
	j->helped[kind]++;
	V810JIT_CPU(f)->clock += j->h.info & 0xFFFF;
	uint32_t const v = V810JIT_LOAD(f, kind, a);
	return v | settle(j);
}

static HELPER uint64_t jitHelpStore(V810JIT_BUS* f, uint32_t a, uint64_t kindAndValue) {
	struct Jit* const j = V810JIT_SLOT(f);
	unsigned const kind = (unsigned) (kindAndValue >> 32);
	j->helped[V810JIT_KINDS + kind]++;
	V810JIT_CPU(f)->clock += j->h.info & 0xFFFF;
	V810JIT_STORE(f, kind, a, (uint32_t) kindAndValue);
	return settle(j);
}

static HELPER uint64_t jitHelpWritten(V810JIT_BUS* f, uint32_t a, uint32_t size) {
	struct Jit* const j = V810JIT_SLOT(f);
	V810JIT_CPU(f)->clock += j->h.info & 0xFFFF;
	V810JIT_NAME(Written)(f, a, size);
	return settle(j);
}

#ifdef V810_OWN_BUS
// A word of program that the cache hasn't. ahead: the clocks from where compiled code would leave, which is before the
// instruction, to when the word is asked for. If something would be due before the block can go on, it's left to the
// exact processor with nothing done.
static HELPER uint64_t jitHelpMiss(V810JIT_BUS* f, uint32_t a, uint32_t ahead) {
	struct Jit* const j = V810JIT_SLOT(f);
	struct V810* const c = V810JIT_CPU(f);
	int32_t const pending = j->h.info & 0xFFFF, need = (int32_t) (j->h.info >> 16);
	c->clock += pending;
	int32_t const most = V810JIT_LIMIT(f) - c->clock - (int32_t) ahead - need - 1;
	c->clock += (int32_t) ahead;
	int32_t const clocks = most < 0 ? -1 : V810JIT_MISSED(f, a, most);
	c->clock -= (int32_t) ahead;
	j->h.limit = V810JIT_LIMIT(f);
	if (clocks < 0) {
		j->h.room = V810JIT_LIMIT(f) - c->clock;
		return UINT64_C(1) << 32;
	}
	uint32_t* const tag = &c->tag[a >> 3 & 127];
	*tag = ((*tag ^ a) & ~UINT32_C(1023) ? 0 : *tag & 3) | 1u << (a >> 2 & 1) | (a & ~UINT32_C(1023));
	c->clock += clocks;
	j->h.room = V810JIT_LIMIT(f) - c->clock + pending;
	return 0;
}
#endif

#ifdef V810JIT_PROGRAM
// The fetches of a run (setRuns), or none of them if something would be due before the block can go on. The run's own
// clocks are the block's.
static HELPER uint64_t jitHelpRun(V810JIT_BUS* f, uint32_t a, uint64_t run) {
	struct Jit* const j = V810JIT_SLOT(f);
	struct V810* const c = V810JIT_CPU(f);
	int32_t const pending = j->h.info & 0xFFFF, need = (int32_t) (j->h.info >> 16);
	c->clock += pending;
	int32_t const most = V810JIT_LIMIT(f) - c->clock - need - 1;
	int32_t const clocks = most < 0 ? -1 : V810JIT_PROGRAM(f, a, run, most);
	j->h.limit = V810JIT_LIMIT(f);
	if (clocks < 0) {
		j->h.room = V810JIT_LIMIT(f) - c->clock;
		return UINT64_C(1) << 32;
	}
	c->clock += clocks;
	j->h.room = V810JIT_LIMIT(f) - c->clock + pending;
	return 0;
}

// A branch on a condition is taken, with the cache off
static HELPER uint64_t jitHelpJumped(V810JIT_BUS* f, uint32_t a, uint32_t none) {
	struct Jit* const j = V810JIT_SLOT(f);
	struct V810* const c = V810JIT_CPU(f);
	int32_t const pending = j->h.info & 0xFFFF;
	(void) a;
	(void) none;
	c->clock += pending;
	V810JIT_JUMPED(f);
	j->h.limit = V810JIT_LIMIT(f);
	j->h.room = V810JIT_LIMIT(f) - c->clock + pending;
	return 0;
}
#endif

// One instruction that isn't compiled
static HELPER uint64_t jitHelpStep(V810JIT_BUS* f, uint32_t pc, uint32_t next) {
	struct Jit* const j = V810JIT_SLOT(f);
	struct V810* const c = V810JIT_CPU(f);
	c->clock += j->h.info & 0xFFFF;
	c->pc = pc;
	c->psw = (c->psw & ~15u) | pswOf(j, j->h.flags);
	c->loaded = false;
	c->stored = 0;
#ifdef V810_OWN_BUS
	V810JIT_SET_BEFORE(f, j->h.after);
#endif
	V810JIT_STEP(f);
	j->h.flags = flagsOf(j, c->psw);
	uint64_t const leave = settle(j);
	if (leave) {
		return leave;
	}
	return c->pc != next || oddFlags(j, c->psw) ? j->h.room -= j->h.info & 0xFFFF, UINT64_C(1) << 32 : 0;
}

// Has every block that ends in a loop's branch compiled again: one may lead into the loop, and others start inside it,
// where an interrupt came back
static void compileLoopAgain(struct Jit* j, uint32_t at, bool idle) {
	for (unsigned n = 0; n < j->used; n++) {
		for (struct Block* b = j->in[n]; b; b = b->stretchNext) {
			if (b->valid && b->idle != idle && !(b->backTo & 1) && b->backAt == at) {
				removeBlock(j, b);
			}
		}
	}
}

static HELPER uint64_t jitHelpAgain(V810JIT_BUS* f, uint32_t from) {
	struct Jit* const j = V810JIT_SLOT(f);
	struct V810* const c = V810JIT_CPU(f);
	c->psw = (c->psw & ~15u) | pswOf(j, j->h.flags);
	c->loaded = false;
	c->stored = 0;
#ifdef V810_OWN_BUS
	V810JIT_SET_BEFORE(f, j->h.after);
#endif
	V810JIT_WROTE(f, j->h.wrote);
	j->h.wrote = 0;
	int32_t const before = c->clock;
	V810JIT_AGAIN(f, from);
	unsigned const n = from >> 1 & 63;
	if (c->clock != before) {
		j->idleRounds[n] = 0;
		j->skips++;
	} else if (j->idle[n] == from && ++j->idleRounds[n] > IDLE_GIVE_UP) {
		// It does something: compiled again, as other loops are
		j->idle[n] = 1;
		j->notIdle[n] = from;
		compileLoopAgain(j, from, false);
	}
	settle(j);
	return 0;
}

// --- Running ---

// An event came while the program was at pc: if that's in a loop time after time, it may only be waiting
static void nominate(struct Jit* j, uint32_t pc) {
#ifdef V810_OWN_BUS
	// A program that never leaves its ROM waits there, and no page leads to its blocks
	struct Loop* const l = &j->loops[pc >> 4 & 1023];
	if (!inRam(pc)) {
		if (pc >= l->to && pc <= l->at && !among(j->idle, l->at) && !among(j->notIdle, l->at) && ++l->hits >= IDLE_NOMINATE) {
			j->idle[l->at >> 1 & 63] = l->at;
			j->idleRounds[l->at >> 1 & 63] = 0;
			compileLoopAgain(j, l->at, true);
		}
		return;
	}
#endif
	for (struct PageNode* n = inRam(pc) ? j->pages[(pc - V810JIT_RAM_AT) >> 10] : NULL; n; n = n->next) {
		struct Block* const b = n->block;
		if (b->backTo & 1 || pc < b->backTo || pc > b->backAt || b->backAt - b->backTo > 1024 || b->idle || among(j->notIdle, b->backAt)) {
			continue;
		}
		if (++b->hits >= IDLE_NOMINATE) {
			j->idle[b->backAt >> 1 & 63] = b->backAt;
			j->idleRounds[b->backAt >> 1 & 63] = 0;
			removeBlock(j, b);
			return;
		}
	}
}

void V810JIT_NAME(Stepped)(V810JIT_BUS* f, uint32_t from) {
	struct Jit* const j = V810JIT_SLOT(f);
	uint32_t const pc = V810JIT_CPU(f)->pc;
	// Where a branch or an interrupt goes, a block may start
	j->next = pc == from + 2 || pc == from + 4 ? pc : 1;
#ifdef V810_OWN_BUS
	// And after what no block can have in it
	const uint8_t* const p = programAt(f, from);
	unsigned const code = p ? p[1] >> 2 : 0;
	j->next = (code >= 0x18 && code <= 0x1C) || code == 0x1F ? 1 : j->next;
#endif
	j->stepped++;
}

static bool over(const struct Block* b, uint32_t a) {
	return a >= b->pc && a < b->end;
}

// Compiled code doesn't look for the trap, whether it's on or not, so that address is the exact processor's
static void moveTrap(struct Jit* j, uint32_t a) {
	j->trap = a;
	for (unsigned n = 0; n < j->used; n++) {
		for (struct Block* b = j->in[n]; b; b = b->stretchNext) {
			if (b->valid && !b->careful && over(b, a)) {
				removeBlock(j, b);
			}
		}
	}
}

bool V810JIT_NAME(Run)(V810JIT_BUS* f) {
	struct Jit* const j = V810JIT_SLOT(f);
	struct V810* const c = V810JIT_CPU(f);
	uint32_t const pc = c->pc;
	if (c->adtre != j->trap) {
		moveTrap(j, c->adtre);
	}
	if (c->halted || c->dead || (c->psw & V810_AE && pc == c->adtre) || !V810JIT_SOURCE(f, pc) || V810JIT_WANTED(f) || oddFlags(j, c->psw)) {
		j->refused[c->halted ? 0 : c->psw & V810_AE ? 6 : !V810JIT_SOURCE(f, pc) ? 7 : 2]++;
		return false;
	}
#if defined V810_OWN_BUS && !defined V810JIT_PROGRAM
	if (!(c->chcw & 2)) {
		j->refused[1]++;
		return false;
	}
#endif
	uint32_t const key = KEY_NOW(f, c, pc);
	uint32_t look;
	bool const looks = jumpKey(key, &look);
	struct Lookup const* const l = &j->lookup[lookupAt(look)];
	void* code = looks && l->pc == look ? l->code : NULL;
	if (!code) {
		struct Block* b = find(j, key);
		if (!b) {
			uint8_t* const seen = &j->seen[lookupAt(key)];
			if (j->next == pc || ++*seen < COMPILE_AFTER) {
				j->refused[j->next == pc ? 3 : 4]++;
				return false;
			}
			*seen = COMPILE_AFTER;
			b = compile(j, key, false);
			if (!b) {
				j->next = pc; // for the exact processor
				j->refused[5]++;
				return false;
			}
		}
		setLookup(j, key, b->entry);
		code = b->entry;
	}
	int32_t const clock = c->clock;
	for (;;) {
		j->killed = false;
		j->h.limit = V810JIT_LIMIT(f);
		j->h.room = V810JIT_LIMIT(f) - c->clock;
		j->h.flags = flagsOf(j, c->psw);
		j->h.link = j->h.raw = 0;
		j->entries++;
		j->enter(j->map, code);
		c->clock = (int32_t) ((uint32_t) j->h.limit - (uint32_t) j->h.room);
		if (!j->h.raw) {
			c->pc = j->h.pc;
			c->psw = (c->psw & ~15u) | pswOf(j, j->h.flags);
#ifdef V810_OWN_BUS
			V810JIT_SET_BEFORE(f, j->h.after);
#else
			c->loaded = j->h.after & 1;
			c->stored = (uint8_t) (j->h.after >> 8);
#endif
		}
		V810JIT_WROTE(f, j->h.wrote);
		j->h.wrote = 0;
		if (!j->h.link) {
			break;
		}
		// A way on that isn't linked yet
		struct Link* const way = j->links[j->h.link - 1];
		struct Block* to = find(j, way->target);
		j->exits[0]++;
		if (!to) {
			uint8_t* const seen = &j->seen[lookupAt(way->target)];
			if (++*seen < COMPILE_AFTER) {
				break;
			}
			*seen = COMPILE_AFTER;
			uint32_t const there = pcOf(way->target);
			to = V810JIT_SOURCE(f, there) ? compile(j, way->target, false) : NULL;
			if (!to || j->killed) {
				break; // (and if all the code was thrown away, the link was too)
			}
		}
		if (!way->to && way->from->valid) { // (a loop given up on was thrown away while it ran)
			way->to = to;
			way->next = to->incoming;
			to->incoming = way;
			linkTo(j, way->site, to->entry);
		}
		code = to->entry;
		if (c->clock >= V810JIT_LIMIT(f)) {
			break;
		}
	}
	// (From inside a block, the exact processor goes on until a branch. Where a JMP went, one may start.)
	uint32_t const now = c->pc;
	j->next = !j->h.raw && j->h.after == AFTER_JUMP ? 1 : now;
	if (++j->exits[1] % IDLE_SAMPLE == 0) {
		nominate(j, now);
	}
	if (j->h.raw || c->clock >= V810JIT_LIMIT(f)) {
		return c->clock != clock || now != pc;
	}
	// Something is due inside the block here, which has no careful copy yet
	struct Block* const b = find(j, KEY_NOW(f, c, now));
	if (b && !b->twin && V810JIT_LIMIT(f) - c->clock <= MAX_WORST * 2 && !V810JIT_WANTED(f) && ++b->fires >= CAREFUL_AFTER) {
		j->exits[2]++;
		j->pinned = b;
		struct Block* const twin = compile(j, b->key, true);
		j->pinned = NULL;
		if (twin) {
			b->twin = twin;
			twin->twin = b;
			linkTo(j, b->late, twin->entry);
			return true; // to go into it
		}
	}
	j->exits[3]++;
	return c->clock != clock || now != pc;
}

bool V810JIT_NAME(Init)(V810JIT_BUS* f) {
	const char* const set = getenv(V810JIT_ENV);
	if (V810JIT_SLOT(f) || (set && *set == '0')) {
		return V810JIT_SLOT(f);
	}
	struct Jit* j = NULL;
	if (posix_memalign((void**) &j, 64, sizeof *j)) {
		return false;
	}
	memset(j, 0, sizeof *j);
	j->f = f;
	j->lookup = malloc(sizeof(struct Lookup) << LOOKUP_BITS);
	j->h.f = f;
	j->h.cpu = V810JIT_CPU(f);
	j->h.ram = V810JIT_RAM(f);
	j->h.lookup = j->lookup;
	for (unsigned n = 0; n < 64; n++) {
		j->idle[n] = j->notIdle[n] = 1;
	}
#if V810JIT_OPS
	bool ready = false;
#if V810JIT_NATIVE
	ready = j->lookup && !(set && *set == '2') && backendInit(j);
#endif
	j->ops = !ready;
	if (!j->lookup || (!ready && !opsInit(j))) {
#else
	if (!j->lookup || !backendInit(j)) {
#endif
		free(j->lookup);
		free(j);
		return false;
	}
	j->stats = getenv(V810JIT_ENV "STATS") != NULL;
	V810JIT_SLOT(f) = j;
	const char* const small = getenv(V810JIT_ENV "SMALL"); // to see code memory run out soon
	j->stretchSize = small && *small == '1' ? SMALL_STRETCH : STRETCH;
	j->stretches = small && *small == '1' ? SMALL_STRETCHES : STRETCHES;
	flush(j);
	j->flushes = 0;
	return true;
}

void V810JIT_NAME(Free)(V810JIT_BUS* f) {
	struct Jit* const j = V810JIT_SLOT(f);
	if (!j) {
		return;
	}
	if (j->stats) {
		fprintf(stderr, "jit: compiled %llu careful %llu back %llu gone %llu stretches emptied %llu; entered %llu, exact %llu, left unlinked %llu, for good %llu, for a careful copy %llu, inside %llu; rounds passed over %llu\n",
			(unsigned long long) j->compiled, (unsigned long long) j->carefuls, (unsigned long long) j->revived, (unsigned long long) j->kills,
			(unsigned long long) j->reclaims, (unsigned long long) j->entries, (unsigned long long) j->stepped, (unsigned long long) j->exits[0],
			(unsigned long long) j->exits[1], (unsigned long long) j->exits[2], (unsigned long long) j->exits[3], (unsigned long long) j->skips);
		fprintf(stderr, "jit: exact halted %llu, cache off %llu, a trap set %llu (at %X), no memory %llu, else %llu, inside a block %llu, new %llu, not compiled %llu\n",
			(unsigned long long) j->refused[0], (unsigned long long) j->refused[1], (unsigned long long) j->refused[6], j->trap,
			(unsigned long long) j->refused[7], (unsigned long long) j->refused[2], (unsigned long long) j->refused[3],
			(unsigned long long) j->refused[4], (unsigned long long) j->refused[5]);
		fprintf(stderr, "jit: helped");
		for (unsigned n = 0; n < V810JIT_KINDS * 2; n++) {
			fprintf(stderr, " %llu", (unsigned long long) j->helped[n]);
		}
		fprintf(stderr, "\n");
	}
	flush(j);
#if V810JIT_NATIVE
	if (!j->ops) {
		backendFree(j);
	}
#endif
	if (j->ops) {
		free(j->code);
	}
	free(j->links);
	free(j->lookup);
	free(j);
	V810JIT_SLOT(f) = NULL;
}

#if V810JIT_NATIVE
#include "v810jit-a64.inc"
#endif
#if V810JIT_OPS
#include "v810ops.inc"
#endif

#endif
