/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "jit-internal.h"
#include "codemem.h"

#if GB_JIT_BACKEND

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// The recompiler's host-independent part, laid out as arqGBA's (its src/cpu/jit.c): the run loop,
// the blocks and their lookup, the links between them, careful copies, and what compiled code calls.
//
// The interpreter (cpu.c) is the exact CPU. It runs events only between instructions, each
// peripheral catching up when it is touched, so compiled code has only to stop where the interpreter
// would: a block counts its own dots against the next event, and where an event comes due among its
// instructions its careful copy takes over, which looks before each instruction and lets the
// interpreter's own between-instructions work (gbCpuBoundary) run there. What changes how the CPU
// goes on (HALT, STOP, and EI where the instruction after it isn't compiled with it) is left to the
// interpreter; RETI leaves for the run loop only when an interrupt is waiting.
//
// The cartridge's ROM, the work RAM and high RAM are compiled, a block never crossing 4 KiB of the
// ROM or work RAM, and a block's key says which 4 KiB it is from: switching banks changes the keys the
// CPU looks up, not the blocks. RAM blocks are kept by arqGBA's code maps: each byte a block was made
// from is marked, a 4 KiB of work RAM holding blocks is written through gbWrite rather than writeMap
// (high RAM's writes all look at the marks), and a write that changes a marked byte takes the blocks
// over it away, to come back if the bytes do. As in arqGBA,
// an instruction whose operand the game keeps rewriting is compiled to read it as it runs
// (patchable), and one the game keeps turning into others is compiled for each form it has had,
// checking which it holds when it runs (polymorphic).

enum {
	// Times a block's start is stepped through before it's compiled.
	COMPILE_AFTER = 2,
	// Rewrites of a work RAM instruction after which it is compiled patchable, if it can be; and
	// rewrites that changed more than its operand, each within REWRITE_FRAMES frames of the last,
	// after which it is compiled for each of its forms. As arqGBA's.
	PATCH_THRESHOLD = 2,
	SPLIT_THRESHOLD = 2,
	REWRITE_FRAMES = 1200,
	// How many forms a rewritten instruction can go through before it is compiled as it stands.
	FORM_DROP_LIMIT = 8,
	// Checks that fire in a block, within CAREFUL_FRAMES frames, before it gets a careful copy; until
	// then the interpreter steps up to the event.
	CAREFUL_AFTER = 8,
	CAREFUL_FRAMES = 60,
	// At most this share of the code memory goes to careful copies between flushes.
	CAREFUL_SHARE = 3,
};

// Diagnostics, by environment variable as arqGBA's: ARQ_GB_STATS prints counts when the recompiler
// is let go, ARQ_GB_SMCLOG the first writes to work RAM code, ARQ_GB_PERFMAP names generated code for perf, ARQ_GB_DUMP=<dir> writes each block's
// host code there, and ARQ_GB_CHECK runs the interpreter over every stretch compiled code ran and
// compares the two consoles whole.
static struct {
	bool read;
	bool stats;
	bool check;
	bool smcLog;
	const char* dump;
	FILE* perfmap;
	int checkFailures;
} debug;

static void readDebugSettings(void) {
	if (debug.read) {
		return;
	}
	debug.read = true;
	debug.stats = getenv("ARQ_GB_STATS");
	debug.check = getenv("ARQ_GB_CHECK");
	debug.smcLog = getenv("ARQ_GB_SMCLOG");
	debug.dump = getenv("ARQ_GB_DUMP");
	if (getenv("ARQ_GB_PERFMAP")) {
		char name[64];
		snprintf(name, sizeof(name), "/tmp/perf-%d.map", (int) getpid());
		debug.perfmap = fopen(name, "w");
	}
}

void gbJitNameCode(const void* start, const void* end, const char* name) {
	if (debug.perfmap) {
		fprintf(debug.perfmap, "%lx %lx gb.%s\n", (unsigned long) (uintptr_t) start, (unsigned long) ((const uint8_t*) end - (const uint8_t*) start), name);
		fflush(debug.perfmap);
	}
}

void gbJitNameBlock(const struct Block* block, const void* bodyEnd, const void* cold, const void* end) {
	if (debug.perfmap) {
		char name[48];
		snprintf(name, sizeof(name), "%s%04X.%X", block->careful ? "careful." : "", block->pc, keyRomPage(block->key));
		if (!block->careful) {
			gbJitNameCode(block->entry, bodyEnd, name);
		}
		gbJitNameCode(cold, end, block->careful ? name : "cold");
	}
	if (debug.dump) {
		char path[512];
		snprintf(path, sizeof(path), "%s/%s%04X-%X.bin", debug.dump, block->careful ? "careful-" : "", block->pc, keyRomPage(block->key));
		FILE* file = fopen(path, "wb");
		if (file) {
			if (!block->careful) {
				fwrite(block->entry, 1, (size_t) ((const uint8_t*) bodyEnd - block->entry), file);
			}
			fwrite(cold, 1, (size_t) ((const uint8_t*) end - (const uint8_t*) cold), file);
			fclose(file);
		}
	}
}

// The time compiled code counts up to: the next event, or the end of the run if that is sooner.
static uint32_t limitOf(const struct GB* gb) {
	return gbSince(gb->nextEvent, gb->jitUntil) < 0 ? gb->nextEvent : gb->jitUntil;
}

// Makes compiled code's next check fire.
static void yield(struct GB* gb) {
	gb->jitLimit = gb->now;
}

// Each 4 KiB's part of the keys (gb->jitPageKey), as memory is mapped now: ~0 where code isn't
// compiled, outside the ROM, work RAM and high RAM (echo RAM, VRAM, the cartridge's RAM) or where the
// CPU can't read it straight (the boot ROM over it, OAM DMA under way, a cheat on the page). High RAM
// is read straight even during OAM DMA, whose routine runs there; keyAt takes the rest of its 4 KiB
// out.
static void notePageKeys(struct GB* gb) {
	for (int i = 0; i < 16; ++i) {
		const uint8_t* page = gb->readMap[i];
		uint32_t key = ~0u;
		if (page && page == gb->memMap[i]) {
			if (i < 8) {
				uintptr_t offset = (uintptr_t) page - (uintptr_t) gb->rom;
				if (offset < gb->romSize) {
					key = blockKey(0, (uint32_t) (offset >> 12), false);
				}
			} else if (i == 0xC || i == 0xD) {
				key = blockKey(0, RAM_PAGE + (uint32_t) ((page - gb->wram) >> 12), false);
			}
		}
		if (i == 0xF) {
			key = blockKey(0, HRAM_PAGE, false);
		}
		gb->jitPageKey[i] = key;
	}
}

// The key of the block at a PC as memory is mapped now, or ~0 where code isn't compiled.
static uint32_t keyAt(const struct GB* gb, uint16_t pc) {
	uint32_t page = gb->jitPageKey[pc >> 12];
	if (page == ~0u || (pc >= 0xF000 && (pc < 0xFF80 || pc == 0xFFFF))) {
		return ~0u;
	}
	return page | pc | (uint32_t) (gb->mcycle == 2) << 16;
}

static bool ramKey(uint32_t key) {
	return keyRomPage(key) >= RAM_PAGE;
}

static uint32_t ramOffset(uint32_t key) {
	if (keyRomPage(key) == HRAM_PAGE) {
		return GB_SIZE_WRAM + (keyPc(key) & 0x7F);
	}
	return (keyRomPage(key) - RAM_PAGE) * 0x1000 + (keyPc(key) & 0xFFF);
}

// The byte at a RAM offset: work RAM, then high RAM.
static uint8_t* ramBytes(struct GB* gb, uint32_t offset) {
	return offset < GB_SIZE_WRAM ? gb->wram + offset : gb->hram + (offset - GB_SIZE_WRAM);
}

const uint8_t* gbJitCodeAt(const struct GB* gb, uint32_t key) {
	if (ramKey(key)) {
		return ramBytes((struct GB*) gb, ramOffset(key));
	}
	return gb->rom + (size_t) keyRomPage(key) * 0x1000 + (keyPc(key) & 0xFFF);
}

// The ROM's pages the CPU can read straight, as a bit each.
static uint32_t romReadable(const struct GB* gb) {
	uint32_t readable = 0;
	for (int i = 0; i < 8; ++i) {
		readable |= (uint32_t) (gb->readMap[i] && gb->readMap[i] == gb->memMap[i]) << i;
	}
	return readable;
}

static void noteMap(struct Jit* jit) {
	jit->romReadable = romReadable(jit->gb);
	memcpy(jit->lowMap, jit->gb->memMap, sizeof(jit->lowMap));
}

// The key a direct branch from a block to target links to, or ~0 when where target is depends on
// more than the block being where it is: then the branch looks its target up as it runs. The first
// 16 KiB are taken as mapped now (gbJitMapped throws the blocks away if that changes); in the
// switchable 16 KiB a block and its target go together only within the same bank, or the same 8 KiB
// for a mapper that switches halves.
uint32_t gbJitLinkKey(const struct Jit* jit, const struct Block* from, uint16_t target) {
	const struct GB* gb = jit->gb;
	// Work RAM's first 4 KiB is always the same; the second only within a block's own bank, like the
	// ROM's.
	if (target >= 0xC000 && target < 0xD000) {
		return blockKey(target, RAM_PAGE, keyFast(from->key));
	}
	if (target >= 0xD000 && target < 0xE000 && (from->pc >> 12) == 0xD && ramKey(from->key)) {
		return blockKey(target, keyRomPage(from->key), keyFast(from->key));
	}
	// High RAM is always the same.
	if (target >= 0xFF80 && target != 0xFFFF) {
		return blockKey(target, HRAM_PAGE, keyFast(from->key));
	}
	if (target >= 0x8000) {
		return ~0u;
	}
	if (target < 0x4000) {
		uint32_t key = keyAt(gb, target);
		return key == ~0u ? key : blockKey(target, keyRomPage(key), keyFast(from->key));
	}
	uint32_t unit = gb->cart.halves ? 0x2000 : 0x4000;
	if (from->pc < 0x4000 || ((from->pc ^ target) & ~(unit - 1))) {
		return ~0u;
	}
	return blockKey(target, keyRomPage(from->key) + (target >> 12) - (from->pc >> 12), keyFast(from->key));
}

// Sites.

static uint32_t siteHash(const uint8_t* ret, uint32_t cap) {
	return (uint32_t) (((uintptr_t) ret * 0x9E3779B97F4A7C15ull) >> 40) & (cap - 1);
}

void gbJitRecordSite(struct Jit* jit, const uint8_t* ret, uint16_t pc) {
	if (2 * (jit->siteCount + 1) > jit->siteCap) {
		uint32_t cap = jit->siteCap ? 2 * jit->siteCap : 4096;
		struct Site* sites = calloc(cap, sizeof(*sites));
		for (uint32_t i = 0; i < jit->siteCap; ++i) {
			if (jit->sites[i].ret) {
				uint32_t at = siteHash(jit->sites[i].ret, cap);
				while (sites[at].ret) {
					at = (at + 1) & (cap - 1);
				}
				sites[at] = jit->sites[i];
			}
		}
		free(jit->sites);
		jit->sites = sites;
		jit->siteCap = cap;
	}
	uint32_t at = siteHash(ret, jit->siteCap);
	while (jit->sites[at].ret && jit->sites[at].ret != ret) {
		at = (at + 1) & (jit->siteCap - 1);
	}
	if (!jit->sites[at].ret) {
		++jit->siteCount;
	}
	jit->sites[at] = (struct Site) { ret, pc };
}

// The PC during a memory access from compiled code, found from the access's return address.
uint16_t gbJitSyncPc(struct GB* gb) {
	const struct Jit* jit = gb->jit;
	if (!jit || !jit->siteCap) {
		return gb->cpu.pc;
	}
	const uint8_t* ret = gb->siteReturn;
	for (uint32_t at = siteHash(ret, jit->siteCap); jit->sites[at].ret; at = (at + 1) & (jit->siteCap - 1)) {
		if (jit->sites[at].ret == ret) {
			return jit->sites[at].pc;
		}
	}
	return gb->cpu.pc;
}

// Blocks.

static uint32_t hashBlock(uint32_t key) {
	return ((key ^ (key >> 16)) * 0x9E3779B1u >> 16) & (BLOCK_HASH_SIZE - 1);
}

// Returns the block starting at a key, or NULL.
static struct Block* findBlock(struct Jit* jit, uint32_t key) {
	struct Block* block = jit->hash[hashBlock(key)];
	for (; block; block = block->hashNext) {
		if (block->key == key) {
			return block;
		}
	}
	return NULL;
}

// A block whose instructions run through the key's address, other than one starting there, and
// which of its instructions is there; NULL if none has an instruction starting there.
static struct Block* blockWithin(struct Jit* jit, uint32_t key, int* index) {
	uint32_t pc = keyPc(key);
	for (uint32_t back = 1; back < 3 * MAX_BLOCK_INSTS && back <= (pc & 0xFFF); ++back) {
		struct Block* block = findBlock(jit, key - back);
		if (block && block->valid && block->end > pc) {
			for (int i = 0; i < block->count; ++i) {
				if (block->offsets[i] == back) {
					*index = i;
					return block;
				}
			}
			return NULL;
		}
	}
	return NULL;
}

static void emptyLookup(struct Jit* jit) {
	for (int i = 0; i < LOOKUP_SIZE; ++i) {
		jit->lookup[i].key = ~0u;
		jit->lookup[i].entry = jit->lookupMiss;
	}
}

// Enters a block in the hash table, and in the direct-mapped table the dispatcher tries first.
static void registerBlock(struct Jit* jit, struct Block* block) {
	uint32_t h = hashBlock(block->key);
	block->hashNext = jit->hash[h];
	jit->hash[h] = block;
	struct LookupEntry* entry = &jit->lookup[lookupHash(block->key)];
	entry->key = block->key;
	entry->entry = block->entry;
}

// Work and high RAM's code maps.

// The interpreter's writes to the work RAM's 4 KiB that hold blocks go through gbWrite (wramWrite),
// which sees the marks; the rest through writeMap as gbMapRom left it. Its writes to high RAM all
// look at the marks (gbHramWritten). Compiled code's memory
// routines look at the mark of the byte they store to (jitCodeMap), as arqGBA's do.
static void applyCodePages(struct GB* gb) {
	const struct Jit* jit = gb->jit;
	for (int i = 0; i < 16; ++i) {
		gb->jitWriteMap[i] = NULL;
		gb->jitCodeMap[i] = NULL;
	}
	for (int i = 0xC; i <= 0xE; ++i) {
		if (gb->memMap[i]) {
			uint32_t page = (uint32_t) ((gb->memMap[i] - gb->wram) >> 12);
			gb->writeMap[i] = jit->pageBlocks[page] ? NULL : (uint8_t*) gb->memMap[i];
			gb->jitWriteMap[i] = (uint8_t*) gb->memMap[i];
			gb->jitCodeMap[i] = jit->codeMap + page * 0x1000;
		}
	}
}

// The offset in the work RAM past a block's instructions.
static uint32_t bodyStop(const struct Block* block) {
	return block->ramOffset + (block->end - block->pc);
}

// How a block depends on the bytes in [from, to) it covers: an instruction's bits are compiled in,
// it's a patchable instruction's operand, it's checked when it runs, or it's only looked at past the
// end. As arqGBA's markWords: a byte another block compiled in stays so, and a byte keeps
// CODE_MAP_FIELD only while every block over it has it as an operand.
static void markBytes(struct Jit* jit, const struct Block* block, uint32_t from, uint32_t to) {
	uint8_t* map = jit->codeMap;
	uint32_t const body = bodyStop(block);
	for (int i = 0; i < block->count; ++i) {
		uint32_t at = block->ramOffset + block->offsets[i];
		uint32_t next = i + 1 < block->count ? block->ramOffset + block->offsets[i + 1] : body;
		bool const patchable = (block->patchable >> i) & 1;
		bool const polymorphic = (block->polymorphic >> i) & 1;
		for (uint32_t offset = at; offset < next; ++offset) {
			if (offset < from || offset >= to) {
				continue;
			}
			uint8_t kind = map[offset] & CODE_MAP_KIND;
			bool const field = !polymorphic && ((block->fields[i] >> (offset - at)) & 1);
			bool const fresh = !kind || kind == CODE_MAP_TAIL;
			uint8_t flag = field && (fresh || (map[offset] & CODE_MAP_FIELD)) ? CODE_MAP_FIELD : 0;
			if (polymorphic) {
				if (fresh) {
					kind = CODE_MAP_CHECKED;
				}
			} else if (patchable && field) {
				if (kind != CODE_MAP_BAKED) {
					kind = CODE_MAP_PATCHABLE;
				}
			} else {
				kind = CODE_MAP_BAKED;
			}
			map[offset] = kind | flag;
		}
	}
	for (uint32_t offset = body > from ? body : from; offset < block->stop && offset < to; ++offset) {
		if (!map[offset]) {
			map[offset] = CODE_MAP_TAIL;
		}
	}
}

// Lists a work RAM block by the pages it covers, and marks its bytes.
static void addPages(struct Jit* jit, struct Block* block) {
	uint32_t from = block->ramOffset;
	uint32_t to = block->stop;
	for (uint32_t page = from >> RAM_PAGE_SHIFT; page <= (to - 1) >> RAM_PAGE_SHIFT; ++page) {
		struct PageNode* node = malloc(sizeof(*node));
		node->block = block;
		node->next = jit->pages[page];
		jit->pages[page] = node;
	}
	markBytes(jit, block, from, to);
	if (jit->pageBlocks[from >> 12]++ == 0) {
		applyCodePages(jit->gb);
	}
}

static void emptyEntry(struct Jit* jit, struct LookupEntry* entry) {
	entry->key = ~0u;
	entry->entry = jit->lookupMiss;
}

// Points jumps into a block that is going away back at their stubs, which look the target up.
static void unlinkIncoming(struct Jit* jit, struct Block* block) {
	for (struct Link* link = block->incoming; link; link = link->nextIncoming) {
		jit->backend->patchJump(link->site, link->stub);
		link->to = NULL;
	}
	block->incoming = NULL;
}

// Also takes a block that is going away off the lists of the blocks it jumps to, its exits pointed
// back at their stubs so that a revived block links afresh.
static void removeOutgoing(struct Jit* jit, struct Block* block) {
	for (int i = 0; i < block->outCount; ++i) {
		struct Link* link = &block->out[i];
		if (!link->to) {
			continue;
		}
		jit->backend->patchJump(link->site, link->stub);
		struct Link** prev = &link->to->incoming;
		while (*prev && *prev != link) {
			prev = &(*prev)->nextIncoming;
		}
		if (*prev) {
			*prev = link->nextIncoming;
		}
		link->to = NULL;
	}
}

// Makes a block unreachable: no jump leads to it and no lookup finds it. Its code stays in place
// until the next flush, since the CPU may be inside it; a work RAM block waits on the dormant list.
static void removeBlock(struct Jit* jit, struct Block* block) {
	if (!block->valid) {
		return;
	}
	block->valid = false;
	unlinkIncoming(jit, block);
	removeOutgoing(jit, block);
	if (block->twin) {
		removeBlock(jit, block->twin);
		block->twin->parent = NULL;
		block->twin = NULL;
	}
	if (block->careful) {
		return;
	}
	struct Block** prev = &jit->hash[hashBlock(block->key)];
	while (*prev && *prev != block) {
		prev = &(*prev)->hashNext;
	}
	if (*prev) {
		*prev = block->hashNext;
	}
	struct LookupEntry* entry = &jit->lookup[lookupHash(block->key)];
	if (entry->key == block->key) {
		emptyEntry(jit, entry);
	}
	if (block->ram) {
		// Once copied back, rewritten instructions could hold forms a polymorphic block wasn't
		// compiled for, so only the others wait to be revived.
		if (block->bytes) {
			uint32_t h = hashBlock(block->key);
			block->dormantNext = jit->dormant[h];
			jit->dormant[h] = block;
		}
		if (--jit->pageBlocks[block->ramOffset >> 12] == 0) {
			applyCodePages(jit->gb);
		}
	}
}

// Removes the work RAM blocks whose instructions overlap [from, to), and returns whether there were
// any. Bytes stay marked while a remaining block still covers them.
static bool removeBlocks(struct Jit* jit, uint32_t from, uint32_t to) {
	bool removed = false;
	for (uint32_t page = from >> RAM_PAGE_SHIFT; page <= (to - 1) >> RAM_PAGE_SHIFT; ++page) {
		uint32_t base = page << RAM_PAGE_SHIFT;
		uint32_t top = base + (1u << RAM_PAGE_SHIFT);
		uint32_t dirtyFrom = top;
		uint32_t dirtyTo = base;
		struct PageNode** prev = &jit->pages[page];
		while (*prev) {
			struct PageNode* node = *prev;
			struct Block* block = node->block;
			uint32_t start = block->ramOffset;
			uint32_t stop = block->stop;
			if (block->valid && start < to && bodyStop(block) > from) {
				removeBlock(jit, block);
				removed = true;
			}
			if (!block->valid) {
				dirtyFrom = start < dirtyFrom ? (start < base ? base : start) : dirtyFrom;
				dirtyTo = stop > dirtyTo ? (stop > top ? top : stop) : dirtyTo;
				*prev = node->next;
				free(node);
				continue;
			}
			prev = &node->next;
		}
		// Marks combine by priority, so marking just this part again gives the same result as
		// marking the whole page.
		if (dirtyFrom < dirtyTo) {
			memset(&jit->codeMap[dirtyFrom], 0, dirtyTo - dirtyFrom);
			for (struct PageNode* node = jit->pages[page]; node; node = node->next) {
				markBytes(jit, node->block, dirtyFrom, dirtyTo);
			}
		}
	}
	return removed;
}

// Every work RAM block goes, its bytes changed by more than the CPU (a state loaded, a reset).
static void removeRamBlocks(struct Jit* jit) {
	removeBlocks(jit, 0, RAM_CODE_SIZE);
}

// Called when a write changes a byte of work or high RAM the map marks (arqGBA's wordWritten). Rewrites are
// counted, and later compiles decide by that count. A patchable instruction's operand needs nothing
// done, since its code reads it from memory as it runs; neither does a checked byte, or one only
// looked at past a block's end. Anything else removes the blocks compiled from the byte, and
// compiled code leaves if it is running, in case it is one of them.
void gbJitCodeWritten(struct GB* gb, uint32_t offset) {
	struct Jit* jit = gb->jit;
	if (!jit) {
		return;
	}
	uint8_t const mark = jit->codeMap[offset];
	uint8_t const old = jit->smcByte[offset];
	uint8_t const now = *ramBytes(gb, offset);
	if (!mark || now == old) {
		return;
	}
	++jit->codeWrites;
	// Every rewrite counts, so an instruction the game keeps switching between forms is still
	// compiled to read its operand.
	bool const sameShape = mark & CODE_MAP_FIELD;
	if (jit->smcCount[offset] < 255) {
		++jit->smcCount[offset];
	}
	if (!sameShape) {
		// A game reloading code here now and then isn't rewriting it as it runs.
		uint16_t const frame = (uint16_t) gb->frameCount;
		if ((uint16_t) (frame - jit->smcShapeFrame[offset]) > REWRITE_FRAMES) {
			jit->smcShapes[offset] = 0;
		}
		jit->smcShapeFrame[offset] = frame;
		if (jit->smcShapes[offset] < 255) {
			++jit->smcShapes[offset];
		}
	}
	jit->smcByte[offset] = now;
	uint8_t const kind = mark & CODE_MAP_KIND;
	if (kind == CODE_MAP_TAIL || kind == CODE_MAP_CHECKED || (kind == CODE_MAP_PATCHABLE && sameShape)) {
		++jit->patchWrites;
		return;
	}
	++jit->invalidations;
	if (debug.smcLog) {
		static int logged;
		if (logged++ < 40) {
			fprintf(stderr, "write %04X (ram %04X): %02X -> %02X mark %d, pc %04X, frame %u\n",
			        (unsigned) (offset >= GB_SIZE_WRAM ? 0xFF80 + (offset - GB_SIZE_WRAM) : offset < 0x1000 ? 0xC000 + offset : 0xD000 + (offset & 0xFFF)), (unsigned) offset, old, now, mark, gbJitPc(gb),
			        (unsigned) gb->frameCount);
		}
	}
	if (removeBlocks(jit, offset, offset + 1)) {
		if (gb->jitRunning) {
			gb->jitLeave = true;
			yield(gb);
		}
	}
}

// Rewritten code (arqGBA's).

// The operand bytes of an instruction compiled code can read as it runs, a bit each from bit 1: a
// load's constant, an ALU operation's, and a memory address in the instruction (arqGBA's patchField:
// a load or store's offset and a data-processing constant). Not a jump's target, nor SP's offsets.
uint8_t gbJitPatchField(const struct Inst* in) {
	switch (in->op) {
	case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x3E:
	case 0x36:
	case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE:
	case 0xE0: case 0xF0:
		return 2;
	case 0x01: case 0x11: case 0x21: case 0x31:
	case 0xEA: case 0xFA:
		return 6;
	default:
		return 0;
	}
}

// Whether an instruction is compiled to read its operand when it runs, so one form covers them all.
static bool patchableInst(const struct Inst* in) {
	return gbJitPatchField(in) != 0;
}

// An instruction's bytes, the first in the low byte, and the bits of them that tell its forms apart.
static uint32_t instOps(const uint8_t* code, int length) {
	uint32_t ops = 0;
	for (int i = 0; i < length; ++i) {
		ops |= (uint32_t) code[i] << (8 * i);
	}
	return ops;
}

static uint32_t formMask(const struct Inst* in) {
	uint32_t mask = in->length == 3 ? 0xFFFFFF : in->length == 2 ? 0xFFFF : 0xFF;
	if (in->patchable) {
		uint8_t const field = gbJitPatchField(in);
		for (int i = 1; i < 3; ++i) {
			if ((field >> i) & 1) {
				mask &= ~(0xFFu << (8 * i));
			}
		}
	}
	return mask;
}

// The most rewrites of any of an instruction's bytes, and whether the game keeps changing it into
// other instructions as it runs.
static int rewrites(const struct Jit* jit, uint32_t offset, int length) {
	int most = 0;
	for (int i = 0; i < length && offset + i < RAM_CODE_SIZE; ++i) {
		most = jit->smcCount[offset + i] > most ? jit->smcCount[offset + i] : most;
	}
	return most;
}

static bool reshaped(const struct Jit* jit, uint32_t offset, int length) {
	for (int i = 0; i < length && offset + i < RAM_CODE_SIZE; ++i) {
		if (jit->smcShapes[offset + i] >= SPLIT_THRESHOLD) {
			return true;
		}
	}
	return false;
}

// A rewritten instruction's known forms are kept in a small hash table.
static struct FormSet* formSet(struct Jit* jit, uint32_t offset) {
	return &jit->formSets[(offset * 0x9E3779B1u) >> (32 - FORM_SET_BITS)];
}

// Whether an instruction has gone through more forms than the table keeps, so keeping them doesn't
// pay.
static bool formsKeepChanging(struct Jit* jit, uint32_t offset) {
	struct FormSet* set = formSet(jit, offset);
	return set->at == offset + 1 && set->dropped >= FORM_DROP_LIMIT;
}

// A rewritten instruction is compiled to check which form it holds when it runs. One whose forms
// keep changing too gets a block of its own, so a new form only costs that block.
static bool alone(struct Jit* jit, uint32_t offset, int length) {
	return reshaped(jit, offset, length) && formsKeepChanging(jit, offset);
}

// Moves the form the instruction holds now to the front of those seen there, then decodes them all.
static void learnForms(struct Jit* jit, uint32_t offset, uint16_t address, const uint8_t* code, struct Poly* poly) {
	struct FormSet* set = formSet(jit, offset);
	if (set->at != offset + 1) {
		set->at = offset + 1;
		set->count = 0;
		set->dropped = 0;
	}
	struct Inst now;
	decodeInst(&now, address, code);
	now.patchable = patchableInst(&now);
	uint32_t const ops = instOps(code, now.length);
	uint32_t const mask = formMask(&now);
	int at = 0;
	while (at < set->count && ((set->ops[at] ^ ops) & mask)) {
		++at;
	}
	if (at == set->count) {
		if (set->count < MAX_FORMS) {
			++set->count;
		} else {
			--at;
			if (set->dropped < 255) {
				++set->dropped;
			}
		}
	}
	memmove(&set->ops[1], &set->ops[0], at * sizeof(*set->ops));
	set->ops[0] = ops;
	poly->count = set->count;
	poly->sameLength = true;
	for (int i = 0; i < set->count; ++i) {
		uint8_t bytes[3] = { (uint8_t) set->ops[i], (uint8_t) (set->ops[i] >> 8), (uint8_t) (set->ops[i] >> 16) };
		struct Inst* form = &poly->forms[i];
		decodeInst(form, address, bytes);
		form->patchable = patchableInst(form);
		poly->ops[i] = set->ops[i];
		poly->masks[i] = formMask(form);
		poly->sameLength = poly->sameLength && form->length == poly->forms[0].length;
	}
}

// Patchable instructions may come back with other operands.
static bool sameCode(const struct Block* block, const uint8_t* code) {
	for (int i = 0; i < block->count; ++i) {
		uint32_t at = block->offsets[i];
		uint32_t next = i + 1 < block->count ? block->offsets[i + 1] : block->end - block->pc;
		uint8_t const ignored = (block->patchable >> i) & 1 ? block->fields[i] : 0;
		for (uint32_t b = at; b < next; ++b) {
			if (code[b] != block->bytes[b] && !((ignored >> (b - at)) & 1)) {
				return false;
			}
		}
	}
	return true;
}

// Whether a block dates from before an instruction in it became one the game keeps rewriting or
// patching.
static bool outdated(struct Jit* jit, const struct Block* block) {
	for (int i = 0; i < block->count; ++i) {
		uint32_t offset = block->ramOffset + block->offsets[i];
		struct Inst in;
		decodeInst(&in, block->pc + block->offsets[i], block->bytes + block->offsets[i]);
		if (reshaped(jit, offset, in.length)) {
			return true;
		}
		if (!((block->patchable >> i) & 1) && rewrites(jit, offset, in.length) >= PATCH_THRESHOLD && patchableInst(&in)) {
			return true;
		}
	}
	return false;
}

// Notes the bytes a block covers as compiled from (arqGBA's smcWord).
static void noteBytes(struct GB* gb, const struct Block* block) {
	memcpy(&gb->jit->smcByte[block->ramOffset], ramBytes(gb, block->ramOffset), block->stop - block->ramOffset);
}

// A work RAM block whose bytes are back as they were doesn't need compiling again.
static struct Block* revive(struct GB* gb, uint32_t key) {
	struct Jit* jit = gb->jit;
	for (struct Block** prev = &jit->dormant[hashBlock(key)]; *prev; prev = &(*prev)->dormantNext) {
		struct Block* block = *prev;
		// A head's check left in a block that is no longer one would leave at its start forever.
		if (block->key != key || block->idleHead != gbJitIsIdleHead(jit, key) || !sameCode(block, gbJitCodeAt(gb, key)) || outdated(jit, block)) {
			continue;
		}
		*prev = block->dormantNext;
		block->valid = true;
		noteBytes(gb, block);
		addPages(jit, block);
		registerBlock(jit, block);
		++jit->revived;
		return block;
	}
	return NULL;
}

static void freeAll(struct Jit* jit) {
	for (struct Block* block = jit->allBlocks; block;) {
		struct Block* next = block->allNext;
		free(block->out);
		free(block->entries);
		free(block->bytes);
		free(block);
		block = next;
	}
	jit->allBlocks = NULL;
	memset(jit->hash, 0, sizeof(jit->hash));
	memset(jit->dormant, 0, sizeof(jit->dormant));
	for (size_t i = 0; i < sizeof(jit->pages) / sizeof(jit->pages[0]); ++i) {
		for (struct PageNode* node = jit->pages[i]; node;) {
			struct PageNode* next = node->next;
			free(node);
			node = next;
		}
		jit->pages[i] = NULL;
	}
	memset(jit->codeMap, 0, sizeof(jit->codeMap));
	memset(jit->pageBlocks, 0, sizeof(jit->pageBlocks));
	applyCodePages(jit->gb);
	jit->siteCount = 0;
	if (jit->sites) {
		memset(jit->sites, 0, jit->siteCap * sizeof(*jit->sites));
	}
}

uint8_t* gbJitReclaimSlot(struct Jit* jit) {
	(void) jit;
	return NULL;
}

// Throws all compiled code away and starts again from the bottom of the code memory.
void gbJitFlush(struct GB* gb) {
	struct Jit* jit = gb->jit;
	if (!jit) {
		return;
	}
	freeAll(jit);
	emptyLookup(jit);
	memset(jit->idleLoops, 0, sizeof(jit->idleLoops));
	memset(jit->idleSpans, 0, sizeof(jit->idleSpans));
	memset(jit->idleHeads, 0, sizeof(jit->idleHeads));
	memset(jit->idleRejected, 0, sizeof(jit->idleRejected));
	++jit->idleSpanGen;
	memset(jit->seenCount, 0, sizeof(jit->seenCount));
	jit->codeNext = jit->codeStart;
	++jit->codeEpoch;
	++jit->flushes;
	jit->carefulAtFlush = jit->carefulBytes;
	jit->flushRequested = false;
	jit->coldLeft = 0;
	noteMap(jit);
	jit->backend->reset(jit);
}

// EI is compiled when the instruction after it is in the same block (gbJitHelperEi), compiled as
// it stands.
static bool eiCompilable(const struct GB* gb, uint32_t key, const uint8_t* code, uint32_t at, uint32_t room) {
	if (at + 1 >= room) {
		return false;
	}
	struct Inst next;
	decodeInst(&next, keyPc(key) + at + 1, code + at + 1);
	bool const rewritten = ramKey(key) && reshaped(gb->jit, ramOffset(key) + at + 1, next.length);
	return at + 1 + next.length <= room && !jitStepOnly(&next) && !rewritten;
}

static void idleSpan(struct Jit* jit, const struct Block* block, const struct Inst* last);
static void idleNote(struct GB* gb, const struct Block* block);

// Compiles the block at a key: instructions up to and including the first that can change the PC, or
// up to one compiled code leaves to the interpreter, the end of the 4 KiB, or MAX_BLOCK_INSTS. In
// work RAM, as arqGBA's compileBlock: an instruction the game keeps turning into others is compiled
// for each of its forms (the block going on past it while one of them does and they're all as long),
// one whose forms keep changing gets a block of its own, and one whose operand keeps being rewritten
// reads it as it runs. With parent, its careful copy, which compiles the same way. NULL when nothing
// there can be compiled, or the code memory is full.
static struct Block* compileBlock(struct GB* gb, uint32_t key, struct Block* parent, bool* full) {
	struct Jit* jit = gb->jit;
	struct Inst insts[MAX_BLOCK_INSTS];
	struct Poly polys[MAX_BLOCK_INSTS];
	int polyCount = 0;
	const uint8_t* code = gbJitCodeAt(gb, key);
	uint32_t pc = keyPc(key);
	// High RAM ends before IE.
	uint32_t room = keyRomPage(key) == HRAM_PAGE ? 0xFFFF - pc : 0x1000 - (pc & 0xFFF);
	bool const ram = ramKey(key);
	uint32_t const base = ram ? ramOffset(key) : 0;
	bool const careful = parent != NULL;
	uint32_t at = 0;
	int count = 0;
	// Each form of a rewritten instruction is compiled, so all of them count against the block's size.
	int units = 0;
	struct Block* block = calloc(1, sizeof(*block));
	*full = false;
	while (count < MAX_BLOCK_INSTS && !(careful && count == parent->count)) {
		int length = instLength(code[at]);
		if (at + length > room) {
			break;
		}
		struct Inst* in = &insts[count];
		decodeInst(in, pc + at, code + at);
		uint32_t const offset = base + at;
		bool ends;
		if (ram && (careful ? (parent->polymorphic >> count) & 1 : reshaped(jit, offset, length))) {
			// The block continues past a form that ends it, unless all the forms do or they differ
			// in length.
			struct Poly* poly = &polys[polyCount];
			learnForms(jit, offset, in->address, code + at, poly);
			if (count && units + poly->count + 1 > MAX_BLOCK_INSTS) {
				break;
			}
			++polyCount;
			units += poly->count - 1;
			in->poly = poly;
			block->polymorphic |= 1ull << count;
			ends = !poly->sameLength;
			bool allEnd = true;
			for (int i = 0; i < poly->count; ++i) {
				allEnd = allEnd && (isTerminator(&poly->forms[i]) || jitStepOnly(&poly->forms[i]));
			}
			ends = ends || allEnd;
		} else {
			if (jitStepOnly(in) && !(in->op == 0xFB && eiCompilable(gb, key, code, at, room) && count + 1 < MAX_BLOCK_INSTS)) {
				break;
			}
			if (ram && (careful ? (parent->patchable >> count) & 1 : patchableInst(in) && rewrites(jit, offset, length) >= PATCH_THRESHOLD)) {
				in->patchable = true;
				block->patchable |= 1ull << count;
				++jit->patchableCompiles;
			}
			block->fields[count] = gbJitPatchField(in);
			ends = isTerminator(in);
		}
		block->offsets[count++] = at;
		at += length;
		++units;
		if (ends || units >= MAX_BLOCK_INSTS) {
			break;
		}
		if (ram && !careful && at < room) {
			int const nextLength = instLength(code[at]);
			if (alone(jit, offset, length) || (at + nextLength <= room && alone(jit, base + at, nextLength))) {
				break;
			}
		}
	}
	if (!count) {
		free(block);
		return NULL;
	}
	block->key = key;
	block->pc = pc;
	block->end = pc + at;
	block->count = count;
	block->valid = true;
	block->careful = careful;
	block->parent = parent;
	block->ram = ram;
	if (ram) {
		// The instruction after the last is looked at too (CODE_MAP_TAIL).
		block->ramOffset = base;
		jit->hramCompiles += keyRomPage(key) == HRAM_PAGE;
		uint32_t tail = at < room ? (uint32_t) instLength(code[at]) : 0;
		block->stop = base + at + (at + tail <= room ? tail : room - at);
		noteBytes(gb, block);
	}
	if (block->careful) {
		block->entries = calloc(count, sizeof(*block->entries));
	}
	block->idleHead = !careful && gbJitIsIdleHead(jit, key);
	if (!jit->backend->compile(jit, block, insts, count)) {
		free(block->entries);
		free(block);
		*full = true;
		return NULL;
	}
	block->allNext = jit->allBlocks;
	jit->allBlocks = block;
	if (!careful) {
		idleSpan(jit, block, &insts[count - 1]);
	}
	if (!block->careful) {
		if (ram) {
			if (!block->polymorphic) {
				block->bytes = malloc(at);
				memcpy(block->bytes, code, at);
			}
			addPages(jit, block);
		}
		registerBlock(jit, block);
	}
	++jit->compiled;
	return block;
}

// Returns the block for a key: an existing one or a new one; NULL while its start is still being
// stepped through, or when there is nothing to compile there.
static struct Block* getBlock(struct GB* gb, uint32_t key) {
	struct Jit* jit = gb->jit;
	struct Block* block = findBlock(jit, key);
	if (block) {
		return block;
	}
	if (ramKey(key) && (block = revive(gb, key))) {
		return block;
	}
	// Code met for the first times is stepped through, and compiled when it comes round again; the
	// interpreter then steps on to the end of the block without looking each instruction up.
	uint8_t* seen = &jit->seenCount[lookupHash(key)];
	if (*seen < COMPILE_AFTER && !debug.check) {
		++*seen;
		++jit->deferred;
		jit->coldLeft = MAX_BLOCK_INSTS - 1;
		return NULL;
	}
	bool full;
	block = compileBlock(gb, key, NULL, &full);
	if (!block && full) {
		++jit->flushReasons[1];
		gbJitFlush(gb);
		block = compileBlock(gb, key, NULL, &full);
	}
	return block;
}

// Whether careful copies have taken their share of the code memory since it was last emptied.
static bool carefulFull(const struct Jit* jit) {
	return jit->carefulBytes - jit->carefulAtFlush > jit->codeSize / CAREFUL_SHARE;
}

// Returns a block's careful copy, compiled the first time it is wanted, or NULL if there's no room
// before the next flush.
static struct Block* twinOf(struct GB* gb, struct Block* block) {
	if (!block->twin) {
		bool full;
		block->twin = compileBlock(gb, block->key, block, &full);
	}
	return block->twin;
}

// Where the block's careful copy has one of its instructions, or NULL. The copy is made later than the
// block, so a rewritten instruction can hold a form of another length by then, and the copy ends there.
static void* twinEntry(const struct Block* block, int index) {
	const struct Block* twin = block->twin;
	return twin && twin->valid && index < twin->count && twin->offsets[index] == block->offsets[index] ? twin->entries[index] : NULL;
}

// Patches a block's exit to jump straight to its target, now that the target exists.
static void linkExit(struct Jit* jit, struct Link* link, struct Block* target) {
	(void) jit;
	if (!link->from->valid || link->to || !target->valid) {
		return;
	}
	if (link->careful && link->index >= target->count) {
		return;
	}
	link->to = target;
	link->nextIncoming = target->incoming;
	target->incoming = link;
	jit->backend->patchJump(link->site, link->careful ? target->entries[link->index] : target->entry);
}

// Called from compiled code.

// After a memory access that went to gbRead or gbWrite: what it changed (an interrupt, an event
// sooner, the map) has compiled code leave at the check that follows the instruction.
static void afterAccess(struct GB* gb) {
	++gb->jit->slowAccesses;
	gb->siteValid = false;
	if (gb->attention || gb->jitLeave) {
		yield(gb);
	} else if (gb->cpu.ime && (gb->ie & gb->ifl & 0x1F)) {
		// An interrupt waits (EI before this instruction): the check after it fires, as the limit
		// gbJitHelperEi put there would have made it.
		gb->jitLimit = gb->now;
	} else {
		gb->jitLimit = limitOf(gb);
	}
}

static uint8_t readNow(struct GB* gb, uint16_t address) {
	const uint8_t* page = gb->readMap[address >> 12];
	if (page) {
		return page[address & 0xFFF];
	}
	if (address >= 0xFF80 && address != 0xFFFF) {
		return gb->hram[address & 0x7F];
	}
	return gbRead(gb, address);
}

static void writeNow(struct GB* gb, uint16_t address, uint8_t value) {
	uint8_t* page = gb->writeMap[address >> 12];
	if (page) {
		page[address & 0xFFF] = value;
	} else if (address >= 0xFF80 && address != 0xFFFF) {
		gb->hram[address & 0x7F] = value;
	} else {
		gbWrite(gb, address, value);
	}
}

// A read that isn't of memory the CPU reads straight; the byte is left in jitByte.
void gbJitSlowRead(struct GB* gb, uint32_t address) {
	++gb->jit->slowPages[0][address >> 12];
	gb->siteValid = true;
	gb->jitByte = gbRead(gb, address);
	afterAccess(gb);
}

// The same for a write of jitByte.
void gbJitSlowWrite(struct GB* gb, uint32_t address) {
	++gb->jit->slowPages[1][address >> 12];
	gb->siteValid = true;
	gbWrite(gb, address, gb->jitByte);
	afterAccess(gb);
}

// MEM_READ_STEP's: a read the OAM bug takes for a read and a write at once.
void gbJitSlowReadStep(struct GB* gb, uint32_t address) {
	gb->oamStepRead = true;
	gbJitSlowRead(gb, address);
	gb->oamStepRead = false;
}

// MEM_STEP's: INC rr or DEC rr from FE00-FEFF, an M-cycle after the instruction started, as the
// interpreter's stepped.
void gbJitSlowStep(struct GB* gb, uint32_t address) {
	gb->siteValid = true;
	if (!gbColor(gb)) {
		gbOamBug(gb, address, GB_OAM_WRITE);
	}
	afterAccess(gb);
}

// A push that isn't wholly to memory the CPU writes straight: the high byte, then the low byte an
// M-cycle later. On the original Game Boy, SP in OAM is stepped first, in the M-cycle before (the
// interpreter's stepped).
void gbJitSlowPush(struct GB* gb, uint32_t value) {
	struct GBCpu* cpu = &gb->cpu;
	gb->siteValid = true;
	if ((cpu->sp >> 8) == 0xFE && !gbColor(gb)) {
		gb->now -= gb->mcycle;
		gbOamBug(gb, cpu->sp, GB_OAM_WRITE);
		gb->now += gb->mcycle;
	}
	writeNow(gb, --cpu->sp, value >> 8);
	gb->now += gb->mcycle;
	writeNow(gb, --cpu->sp, value);
	gb->now -= gb->mcycle;
	afterAccess(gb);
}

// The same for a pop; the word is left in jitWord.
void gbJitSlowPop(struct GB* gb, uint32_t unused) {
	(void) unused;
	struct GBCpu* cpu = &gb->cpu;
	gb->siteValid = true;
	gb->oamStepRead = true;
	uint8_t lo = readNow(gb, cpu->sp++);
	gb->oamStepRead = false;
	gb->now += gb->mcycle;
	gb->jitWord = lo | readNow(gb, cpu->sp++) << 8;
	gb->now -= gb->mcycle;
	afterAccess(gb);
}

// A careful copy's check before the instruction at pc: the time has reached the next event, the end
// of the run, or whatever made compiled code yield. What the interpreter does between instructions
// runs here. Compiled code goes on if that left the CPU about to run the same instruction as before
// (CAREFUL_RUN), or, as arqGBA's does after an IRQ taken, at the PC an interrupt taken left
// (CAREFUL_GOTO); otherwise it leaves with the state as it stands.
int gbJitHelperCareful(struct GB* gb, const struct Block* block, uint32_t pc) {
	struct Jit* jit = gb->jit;
	struct GBCpu* cpu = &gb->cpu;
	++jit->carefulChecks;
	cpu->pc = pc;
	gb->jitRunning = false;
	gb->idleMark = 0;
	for (;;) {
		if (gbSince(gb->jitUntil, gb->now) <= 0 || gb->frameEnded) {
			++jit->carefulLeaves[0];
			return CAREFUL_LEAVE;
		}
		if (gb->jitLeave || jit->flushRequested) {
			++jit->carefulLeaves[1];
			return CAREFUL_LEAVE;
		}
		bool first;
		uint32_t const runs = gb->eventRuns;
		bool const ready = gbCpuBoundary(gb, gb->jitUntil, &first);
		if (gb->eventRuns != runs && block->valid) {
			idleNote(gb, block->careful && block->parent ? block->parent : block);
		}
		if (ready) {
			// The interpreter runs an instruction after its look even with the time already at its
			// limit.
			if (first || gb->attention || gb->jitLeave || jit->flushRequested || gbSince(gb->now, limitOf(gb)) >= 0) {
				// The instruction is the interpreter's, without what comes before it run again.
				jit->boundaryDone = true;
				jit->first = first;
				++jit->carefulLeaves[3];
				return CAREFUL_LEAVE;
			}
			break;
		}
		// An interrupt taken, and the interpreter looks again; or the CPU halted or stopped.
		if (cpu->halted || cpu->stopped || cpu->locked || cpu->stalled) {
			++jit->carefulLeaves[2];
			return CAREFUL_LEAVE;
		}
		++jit->interrupts;
	}
	gb->jitLimit = limitOf(gb);
	gb->jitRunning = true;
	if (cpu->pc == pc && block->valid && keyAt(gb, block->pc) == block->key) {
		return CAREFUL_RUN;
	}
	return CAREFUL_GOTO;
}

// EI, compiled with the instruction after it, which takes xDots dots: what the interpreter does
// between the two (events due, an interrupt to take, EI taking effect) is done here, or compiled code
// leaves for the run loop to do it. Going on, with an interrupt waiting, the time compiled code counts
// up to is put at the end of that instruction, so that the check after it fires and the interpreter's
// look between instructions takes the interrupt there; with none, that look finds nothing the checks
// don't (an interrupt requested meanwhile makes compiled code leave).
int gbJitHelperEi(struct GB* gb, uint32_t xDots) {
	struct GBCpu* cpu = &gb->cpu;
	cpu->imePending = true;
	if (gbSince(gb->now, limitOf(gb)) >= 0 || gb->jitLeave || gb->jit->flushRequested || gb->frameEnded ||
	    (cpu->ime && (gb->ie & gb->ifl & 0x1F)) || cpu->haltBug || gb->cgb.hdmaDue) {
		++gb->jit->eiLeaves;
		return CAREFUL_LEAVE;
	}
	cpu->imePending = false;
	cpu->ime = true;
	uint32_t const limit = limitOf(gb);
	uint32_t const soon = gb->now + xDots;
	gb->jitLimit = (gb->ie & gb->ifl & 0x1F) && gbSince(soon, limit) < 0 ? soon : limit;
	return CAREFUL_RUN;
}

// The run loop.

// ARQ_GB_CHECK: the interpreter run over the stretch compiled code just ran, from a copy of the
// console as it was, and the two compared.
static void checkAgainst(struct GB* gb, const struct GB* before, uint32_t key) {
	static struct GB other;
	memcpy(&other, before, sizeof(other));
	other.jit = NULL;
	other.jitCode = NULL;
	gbMapRom(&other);
	gbCpuRun(&other, gb->now);
	other.attention = gb->attention;
	if (!memcmp(&other, gb, gbStateSize()) || debug.checkFailures >= 8) {
		return;
	}
	++debug.checkFailures;
	const struct GBCpu* a = &other.cpu;
	const struct GBCpu* b = &gb->cpu;
	const uint8_t* code = gbJitCodeAt(gb, key);
	fprintf(stderr, "jit: from %04X (page %X, bytes %02X %02X %02X %02X) the consoles differ, frame %u\n", keyPc(key), keyRomPage(key), code[0], code[1], code[2],
	        code[3], (unsigned) gb->frameCount);
	fprintf(stderr, " before      AF %02X%02X BC %02X%02X DE %02X%02X HL %02X%02X SP %04X\n", before->cpu.a, before->cpu.f, before->cpu.b, before->cpu.c,
	        before->cpu.d, before->cpu.e, before->cpu.h, before->cpu.l, before->cpu.sp);
	fprintf(stderr, " interpreter AF %02X%02X BC %02X%02X DE %02X%02X HL %02X%02X SP %04X PC %04X dots %u\n", a->a, a->f, a->b, a->c, a->d, a->e, a->h, a->l,
	        a->sp, a->pc, (unsigned) (other.now - before->now));
	fprintf(stderr, " recompiler  AF %02X%02X BC %02X%02X DE %02X%02X HL %02X%02X SP %04X PC %04X dots %u\n", b->a, b->f, b->b, b->c, b->d, b->e, b->h, b->l,
	        b->sp, b->pc, (unsigned) (gb->now - before->now));
	const uint8_t* pa = (const uint8_t*) &other;
	const uint8_t* pb = (const uint8_t*) gb;
	for (size_t i = 0, shown = 0; i < gbStateSize() && shown < 8; ++i) {
		if (pa[i] != pb[i]) {
			fprintf(stderr, " byte %zu: interpreter %02X recompiler %02X\n", i, pa[i], pb[i]);
			++shown;
		}
	}
}

// ARQ_GB_CHECK: the console as compiled code was entered, and where.
static struct GB checkBefore;
static uint32_t checkKey;

static void stepOne(struct GB* gb, bool first) {
	++gb->jit->stepped;
	gbCpuStep(gb, first);
}

// Steps through the instruction at key while a block's start is met the first times (getBlock), the
// straight line after it stepped through without looking each instruction up, up to left more.
static void stepCold(struct GB* gb, bool first, uint32_t key, int left) {
	struct Jit* jit = gb->jit;
	struct Inst in;
	decodeInst(&in, keyPc(key), gbJitCodeAt(gb, key));
	bool const rewritten = ramKey(key) && reshaped(jit, ramOffset(key), in.length);
	jit->coldLeft = isTerminator(&in) || jitStepOnly(&in) || rewritten ? 0 : left;
	stepOne(gb, first);
	jit->coldPc = gb->cpu.pc;
}

// Idle loops that span blocks and calls (struct IdleLoop), as arqGBA's: the interpreter goes round
// one twice to learn it, and later arrivals at its start in the same state skip the times round
// before the next event.

// Data a loop may read: memory only the CPU changes (work RAM and high RAM), the ROM where the CPU
// reads it straight, and the keys.
static bool idleReadable(const struct GB* gb, uint16_t address) {
	if (address < 0x8000) {
		return gb->readMap[address >> 12] != NULL;
	}
	return (address >= 0xC000 && address < 0xFE00) || (address >= 0xFF80 && address != 0xFFFF) || address == 0xFF00;
}

// Each time round's reads and writes, in order; the two times round must match.
static void idleLog(struct GB* gb, uint16_t address, uint8_t value, bool write) {
	struct Jit* jit = gb->jit;
	int lap = jit->idleLap - 1;
	if (jit->idleAccesses[lap] == IDLE_ACCESSES) {
		jit->idleBad = true;
		return;
	}
	jit->idleAccess[lap][jit->idleAccesses[lap]++] = (struct IdleAccess) { address, value, write };
}

void gbJitIdleRead(struct GB* gb, uint16_t address, uint8_t value) {
	if (!idleReadable(gb, address)) {
		gb->jit->idleBad = true;
		return;
	}
	// The ROM doesn't change.
	if (address >= 0x8000) {
		idleLog(gb, address, value, false);
	}
}

// Writes go to RAM.
void gbJitIdleWrite(struct GB* gb, uint16_t address, uint8_t value) {
	if (!((address >= 0xC000 && address < 0xFE00) || (address >= 0xFF80 && address != 0xFFFF))) {
		gb->jit->idleBad = true;
		return;
	}
	idleLog(gb, address, value, true);
}

// From the second time round: what it reads without having written it first, to check on arrival,
// and what each address it writes is left holding, to write when skipping.
static bool idleSummarize(struct Jit* jit, struct IdleLoop* loop) {
	const struct IdleAccess* log = jit->idleAccess[1];
	int count = jit->idleAccesses[1];
	loop->reads = 0;
	loop->writes = 0;
	for (int i = 0; i < count; ++i) {
		struct IdleRead access = { log[i].address, log[i].value };
		if (log[i].write) {
			int w = 0;
			while (w < loop->writes && loop->write[w].address != access.address) {
				++w;
			}
			if (w == loop->writes) {
				if (loop->writes == IDLE_READS) {
					return false;
				}
				++loop->writes;
			}
			loop->write[w] = access;
			continue;
		}
		bool own = false;
		for (int w = 0; w < loop->writes && !own; ++w) {
			own = loop->write[w].address == access.address;
		}
		if (own) {
			continue;
		}
		if (loop->reads == IDLE_READS) {
			return false;
		}
		loop->read[loop->reads++] = access;
	}
	return true;
}

// What a time round depends on.
static void idleCapture(const struct GB* gb, struct IdleState* s) {
	const struct GBCpu* cpu = &gb->cpu;
	memset(s, 0, sizeof(*s));
	s->pc = cpu->pc;
	s->sp = cpu->sp;
	s->a = cpu->a;
	s->f = cpu->f;
	s->b = cpu->b;
	s->c = cpu->c;
	s->d = cpu->d;
	s->e = cpu->e;
	s->h = cpu->h;
	s->l = cpu->l;
	s->ime = cpu->ime;
	s->mcycle = gb->mcycle;
}

static uint32_t idleHash(const struct IdleState* s) {
	const uint8_t* bytes = (const uint8_t*) s;
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < sizeof(*s); ++i) {
		h = (h ^ bytes[i]) * 16777619u;
	}
	return h;
}

// Skips the times round that end before the next event: their writes are made and their dots
// counted.
static void idleSkip(struct GB* gb, const struct IdleLoop* loop) {
	struct Jit* jit = gb->jit;
	int32_t room = gbSince(limitOf(gb), gb->now);
	if (room <= loop->period) {
		return;
	}
	for (int i = 0; i < loop->writes; ++i) {
		gbWrite(gb, loop->write[i].address, loop->write[i].value);
	}
	int32_t add = (room - 1) / loop->period * loop->period;
	gb->now += add;
	++jit->idleSkips;
	jit->idleDots += add;
}

// A return or a jump to HL: where compiled code leaves its links for a lookup.
static bool indirectBranch(const struct Inst* in) {
	switch (in->op) {
	case 0xC0: case 0xC8: case 0xC9: case 0xD0: case 0xD8: case 0xD9: case 0xE9:
		return true;
	default:
		return false;
	}
}

// Goes round from here twice on the interpreter; it's a loop if the two times round match. Each
// instruction runs only as the interpreter's own loop would run it, with nothing due before it.
static void idleProbe(struct GB* gb, const struct IdleState* start) {
	struct Jit* jit = gb->jit;
	struct GBCpu* cpu = &gb->cpu;
	uint32_t runs = gb->eventRuns;
	uint32_t const limit = limitOf(gb);
	uint32_t from = gb->now;
	int32_t period = 0;
	struct IdleState now;
	jit->idleLap = 1;
	jit->idleAccesses[0] = 0;
	jit->idleAccesses[1] = 0;
	jit->idleBad = false;
	gb->idleProbing = true;
	bool found = false;
	int indirect = 0;
	++jit->idleProbes;
	for (int i = 0; i < IDLE_PROBE_STEPS && !jit->idleBad; ++i) {
		uint32_t key = keyAt(gb, cpu->pc);
		if (key == ~0u || (cpu->pc & 0xFFF) > 0xFFD || gb->attention || cpu->imePending || gbSince(gb->now, limit) >= 0 ||
		    (cpu->ime && (gb->ie & gb->ifl & 0x1F))) {
			break;
		}
		struct Inst in;
		decodeInst(&in, cpu->pc, gbJitCodeAt(gb, key));
		// What changes how the CPU goes on is the run loop's.
		if (jitStepOnly(&in)) {
			break;
		}
		if (jit->idleLap == 2) {
			indirect += indirectBranch(&in);
		}
		gbCpuStepProbe(gb);
		++jit->stepped;
		if (gb->eventRuns != runs || cpu->halted || gb->dma.active || cpu->ime != start->ime) {
			break;
		}
		key = keyAt(gb, cpu->pc);
		if (key == ~0u || ramKey(key)) {
			break;
		}
		if (cpu->pc != start->pc) {
			continue;
		}
		idleCapture(gb, &now);
		if (memcmp(&now, start, sizeof(now))) {
			continue;
		}
		if (jit->idleLap == 1) {
			period = gb->now - from;
			from = gb->now;
			jit->idleLap = 2;
			continue;
		}
		// A loop with no indirect branch costs compiled code little to go round, less than leaving
		// for the run loop after each event would.
		found = !jit->idleBad && indirect && (int32_t) (gb->now - from) == period && jit->idleAccesses[0] == jit->idleAccesses[1];
		for (int a = 0; a < jit->idleAccesses[0] && found; ++a) {
			const struct IdleAccess* x = &jit->idleAccess[0][a];
			const struct IdleAccess* y = &jit->idleAccess[1][a];
			found = x->address == y->address && x->value == y->value && x->write == y->write;
		}
		break;
	}
	gb->idleProbing = false;
	jit->idleLap = 0;
	uint32_t hash = idleHash(start);
	unsigned slot = hash & 255;
	if (!found) {
		if (jit->idleSeen[slot].fails < 6) {
			++jit->idleSeen[slot].fails;
		}
		jit->idleSeen[slot].wait = (1 << jit->idleSeen[slot].fails) - 1;
		return;
	}
	struct IdleLoop* loop = &jit->idleLoops[jit->idleNext];
	if (!idleSummarize(jit, loop)) {
		loop->valid = false;
		return;
	}
	++jit->idleFound;
	jit->idleSeen[slot].fails = 0;
	jit->idleNext = (jit->idleNext + 1) % IDLE_LOOPS;
	loop->valid = true;
	loop->start = *start;
	loop->period = period;
}

bool gbJitIsIdleHead(const struct Jit* jit, uint32_t key) {
	for (int i = 0; i < IDLE_HEADS; ++i) {
		if (jit->idleHeads[i].key == key) {
			return true;
		}
	}
	return false;
}

// When recompiled, a block takes on or drops the start of an idle loop's head.
static void idleRecompile(struct Jit* jit, uint32_t key) {
	struct Block* block = findBlock(jit, key);
	if (block) {
		removeBlock(jit, block);
	}
}

// Counts a probe or a skip at a head; one that keeps probing without ever skipping stops being a
// head.
static void idleHeadCount(struct Jit* jit, uint32_t key, bool probe) {
	for (int i = 0; i < IDLE_HEADS; ++i) {
		if (jit->idleHeads[i].key != key) {
			continue;
		}
		if (!probe) {
			++jit->idleHeads[i].skips;
		} else if (++jit->idleHeads[i].probes >= IDLE_GIVE_UP && !jit->idleHeads[i].skips) {
			jit->idleHeads[i].key = 0;
			jit->idleRejected[jit->idleRejectedNext] = key;
			jit->idleRejectedNext = (jit->idleRejectedNext + 1) % IDLE_HEADS;
			idleRecompile(jit, key);
		}
		return;
	}
}

// A block ending in a jump back to an earlier block of the ROM: a loop that may be idle.
static void idleSpan(struct Jit* jit, const struct Block* block, const struct Inst* last) {
	int32_t target;
	switch (last->op) {
	case 0x18:
		target = (uint16_t) (last->address + 2 + (int8_t) last->imm);
		break;
	case 0xC3:
		target = last->imm;
		break;
	default:
		return;
	}
	if (ramKey(block->key) || target >= block->pc || last->address - target > IDLE_SPAN_BYTES) {
		return;
	}
	uint32_t head = gbJitLinkKey(jit, block, (uint16_t) target);
	if (head == ~0u) {
		return;
	}
	for (int i = 0; i < IDLE_SPANS; ++i) {
		if (jit->idleSpans[i].head == head) {
			return;
		}
	}
	jit->idleSpans[jit->idleSpanNext].head = head;
	jit->idleSpans[jit->idleSpanNext].end = (block->key & ~0xFFFFu) | last->address;
	jit->idleSpans[jit->idleSpanNext].hits = 0;
	jit->idleSpans[jit->idleSpanNext].frame = 0;
	jit->idleSpanNext = (jit->idleSpanNext + 1) % IDLE_SPANS;
	++jit->idleSpanGen;
}

// Called when events ran in compiled code at block. If that happens often enough in a frame within
// a loop's span, its head becomes an idle head, replacing the one that has skipped least.
static void idleNote(struct GB* gb, const struct Block* constBlock) {
	struct Jit* jit = gb->jit;
	struct Block* block = (struct Block*) constBlock;
	if (block->idleSpanGen != jit->idleSpanGen) {
		block->idleSpanGen = jit->idleSpanGen;
		block->idleSpan = 0;
		uint32_t key = block->key;
		for (int i = 0; i < IDLE_SPANS; ++i) {
			uint32_t head = jit->idleSpans[i].head;
			if (head && key >= head && key <= jit->idleSpans[i].end) {
				block->idleSpan = i + 1;
				break;
			}
		}
	}
	if (!block->idleSpan) {
		return;
	}
	typeof(jit->idleSpans[0])* span = &jit->idleSpans[block->idleSpan - 1];
	if (span->frame != gb->frameCount) {
		span->frame = gb->frameCount;
		span->hits = 0;
	}
	if (++span->hits != IDLE_NOMINATE || gbJitIsIdleHead(jit, span->head)) {
		return;
	}
	for (int i = 0; i < IDLE_HEADS; ++i) {
		if (jit->idleRejected[i] == span->head) {
			return;
		}
	}
	int slot = 0;
	for (int i = 1; i < IDLE_HEADS; ++i) {
		if (jit->idleHeads[i].skips < jit->idleHeads[slot].skips) {
			slot = i;
		}
	}
	uint32_t old = jit->idleHeads[slot].key;
	jit->idleHeads[slot].key = span->head;
	jit->idleHeads[slot].probes = 0;
	jit->idleHeads[slot].skips = 0;
	++jit->idleNominated;
	if (old) {
		idleRecompile(jit, old);
	}
	idleRecompile(jit, span->head);
}

// What a loop reads, as it reads it now.
static uint8_t idlePeek(struct GB* gb, uint16_t address) {
	return gbRead(gb, address);
}

// Called at a ROM PC compiled code is about to run from. At a known idle loop's start, skips ahead;
// at an unknown place, probes, unless probes there keep failing. Returns whether the CPU moved on.
static bool idleCheck(struct GB* gb, uint32_t key) {
	struct Jit* jit = gb->jit;
	struct GBCpu* cpu = &gb->cpu;
	// Too close to the next event to be worth it: arqGBA's 256 cycles, the same time in dots.
	if (ramKey(key) || gbSince(limitOf(gb), gb->now) < 64) {
		return false;
	}
	struct IdleState now;
	idleCapture(gb, &now);
	for (int i = 0; i < IDLE_LOOPS; ++i) {
		const struct IdleLoop* loop = &jit->idleLoops[i];
		if (!loop->valid || loop->start.pc != cpu->pc || memcmp(&now, &loop->start, sizeof(now))) {
			continue;
		}
		bool same = true;
		for (int r = 0; r < loop->reads && same; ++r) {
			same = idlePeek(gb, loop->read[r].address) == loop->read[r].value;
		}
		if (same) {
			idleSkip(gb, loop);
			idleHeadCount(jit, key, false);
			return false;
		}
	}
	uint32_t hash = idleHash(&now);
	unsigned slot = hash & 255;
	if (jit->idleSeen[slot].hash != hash) {
		jit->idleSeen[slot].hash = hash;
		jit->idleSeen[slot].wait = 0;
		jit->idleSeen[slot].fails = 0;
		return false;
	}
	if (jit->idleSeen[slot].wait) {
		--jit->idleSeen[slot].wait;
		return false;
	}
	idleHeadCount(jit, key, true);
	idleProbe(gb, &now);
	return true;
}

void gbJitRunLoop(struct GB* gb, uint32_t until) {
	struct Jit* jit = gb->jit;
	struct GBCpu* cpu = &gb->cpu;
	gb->jitUntil = until;
	// A careful copy to continue in straight away, entered where its block's check fired.
	void* resume = NULL;
	uint32_t resumeKey = ~0u;
	while (gbSince(until, gb->now) > 0 && !gb->frameEnded) {
		void* resumeHere = resume;
		resume = NULL;
		bool first;
		if (!gbCpuBoundary(gb, until, &first)) {
			continue;
		}
		if (jit->stepping && gbSince(gb->now, jit->stepUntil) >= 0) {
			jit->stepping = false;
			jit->midResume = true;
		}
		if (jit->flushRequested) {
			resumeHere = NULL;
			++jit->flushReasons[0];
			gbJitFlush(gb);
		}
		uint32_t pc = cpu->pc;
		uint32_t key = keyAt(gb, pc);
		// An idle head left for this keeps going until events run again, whether looked at or not.
		bool const head = key != ~0u && gbJitIsIdleHead(jit, key);
		if (head) {
			gb->idleHeadRuns = gb->eventRuns;
		}
		// The rest of a block met for the first time (getBlock), while it runs on in a straight line.
		if (jit->coldLeft && pc == jit->coldPc && key != ~0u) {
			stepCold(gb, first, key, jit->coldLeft - 1);
			continue;
		}
		jit->coldLeft = 0;
		// What the interpreter runs: an instruction whose first fetch is special, the one after which it
		// looks again (attention), those still owed after compiled code left, and code that isn't the
		// ROM's.
		// Code compiled code doesn't run (outside the ROM, or with OAM DMA under way): the interpreter
		// runs it in its own loop, until it comes back.
		if (key == ~0u && !jit->steps && !jit->stepping) {
			jit->stepped += gbCpuRunOutside(gb, until, first);
			continue;
		}
		if (first || gb->attention || jit->steps || jit->stepping || key == ~0u) {
			if (jit->steps) {
				--jit->steps;
			}
			stepOne(gb, first);
			continue;
		}
		if (head) {
			bool stepped = idleCheck(gb, key);
			gb->idleHeadRuns = gb->eventRuns;
			if (stepped) {
				continue;
			}
		}
		struct LookupEntry* cached = &jit->lookup[lookupHash(key)];
		void* entry = resumeHere && resumeKey == key ? resumeHere : cached->key == key ? cached->entry : NULL;
		// Back from an event at whatever instruction it came in: compiled code that covers it carries
		// on in its careful copy, or to its end on the interpreter, rather than in a block compiled
		// from there.
		bool const mid = jit->midResume;
		jit->midResume = false;
		if (!entry && mid && !findBlock(jit, key)) {
			int index = 0;
			struct Block* within = blockWithin(jit, key, &index);
			entry = within ? twinEntry(within, index) : NULL;
			if (!entry && within) {
				++jit->midSteps;
				stepCold(gb, first, key, within->count - index - 1);
				continue;
			}
		}
		if (!entry) {
			struct Block* block = getBlock(gb, key);
			if (!block) {
				stepCold(gb, first, key, jit->coldLeft);
				continue;
			}
			entry = block->entry;
		}
		if (debug.check) {
			memcpy(&checkBefore, gb, sizeof(checkBefore));
			checkKey = key;
		}
		gb->jitLimit = limitOf(gb);
		gb->jitLeave = false;
		// A waiting loop is skipped only after a time round entirely in compiled code.
		gb->idleMark = 0;
		gb->jitRunning = true;
		++jit->entries;
		int reason = jit->enter(gb, entry);
		gb->jitRunning = false;
		if (gb->jitSwitchFrom) {
			uint32_t const cycles = (gb->now - gb->jitSwitchAt) / gb->jitSwitchFrom;
			gb->now = gb->jitSwitchAt + cycles * gb->mcycle;
			gb->jitSwitchFrom = 0;
		}
		++jit->exits[reason];
		// A check stops before the event it saw; the interpreter runs until that time has come.
		uint32_t seen = gb->jitLimit;
		if (reason != EXIT_EXACT) {
			cpu->pc = gb->exitPc;
		}
		gb->jitLeave = false;
		if (debug.check && !jit->boundaryDone) {
			checkAgainst(gb, &checkBefore, key);
		}
		switch (reason) {
		case EXIT_CHECK:
			jit->stepUntil = seen;
			jit->stepping = true;
			break;
		case EXIT_STEP:
			jit->steps = 1;
			break;
		case EXIT_LOOKUP: {
			// Another block took its slot, so it takes the slot back.
			uint32_t at = keyAt(gb, cpu->pc);
			struct Block* target = at != ~0u ? findBlock(jit, at) : NULL;
			++jit->lookups[at == ~0u ? 0 : target ? 1 : 2];
			if (target) {
				struct LookupEntry* slot = &jit->lookup[lookupHash(at)];
				slot->key = at;
				slot->entry = target->entry;
			}
			break;
		}
		case EXIT_LINK: {
			struct Link* link = gb->exitLink;
			if (link->careful) {
				// The time reaches the next event among the instructions after the check, so continue in
				// the careful copy. Until that has happened in a block a few times, the interpreter
				// steps up to the event instead, as when there's no room for a copy.
				struct Block* from = link->from;
				bool const earned = from->twin || (from->checkFires >= CAREFUL_AFTER && !carefulFull(jit));
				if (!earned) {
					if (gb->frameCount - from->firesFrom > CAREFUL_FRAMES) {
						from->checkFires = 0;
						from->firesFrom = gb->frameCount;
					}
					if (from->checkFires < CAREFUL_AFTER) {
						++from->checkFires;
					}
					++jit->carefulPutOff;
				}
				if (earned && !jit->flushRequested && from->valid) {
					struct Block* twin = twinOf(gb, from);
					void* const copied = twinEntry(from, link->index);
					if (copied) {
						linkExit(jit, link, twin);
						resume = copied;
						// The copy's page, not the one mapped now: the block may have switched its own
						// bank (work RAM's at FF70, or the ROM's) before the check, and then the
						// instruction here is another's.
						resumeKey = (from->key & ~0xFFFFu) | cpu->pc;
						break;
					}
				}
				jit->stepUntil = seen;
				jit->stepping = true;
				break;
			}
			if (link->formMiss) {
				// When compiled again, the block and any other starting at the instruction learn the form
				// it holds now.
				++jit->formMisses;
				removeBlock(jit, link->from);
				struct Block* at = findBlock(jit, keyAt(gb, cpu->pc));
				if (at) {
					removeBlock(jit, at);
				}
				break;
			}
			// A block not met yet is left to the run loop, which steps through it the first times.
			uint32_t target = link->targetKey;
			if (!jit->flushRequested && keyAt(gb, cpu->pc) == target && (findBlock(jit, target) || jit->seenCount[lookupHash(target)] >= COMPILE_AFTER)) {
				uint64_t epoch = jit->codeEpoch;
				struct Block* block = getBlock(gb, target);
				if (block && epoch == jit->codeEpoch) {
					linkExit(jit, link, block);
				}
			}
			break;
		}
		}
		if (jit->boundaryDone) {
			// A careful copy's check ran what comes before the instruction and left it to the
			// interpreter, which runs it now, as it runs one after its own look between instructions
			// whatever that found (the frame's end, the time run out).
			jit->boundaryDone = false;
			stepOne(gb, jit->first);
			if (debug.check) {
				checkAgainst(gb, &checkBefore, checkKey);
			}
		}
	}
}

void gbJitSetInterpreter(struct GB* gb, bool interpret) {
	gb->jitInterpret = interpret;
	if (gb->jit) {
		gb->jit->interpret = interpret;
		gbJitStateLoaded(gb);
	}
}

void gbJitStateLoaded(struct GB* gb) {
	struct Jit* jit = gb->jit;
	if (!jit) {
		return;
	}
	jit->steps = 0;
	jit->stepping = false;
	jit->boundaryDone = false;
	jit->coldLeft = 0;
	jit->midResume = false;
	gb->jitRunning = false;
	gb->jitLeave = false;
	gb->siteValid = false;
	removeRamBlocks(jit);
}

void gbJitMapped(struct GB* gb) {
	struct Jit* jit = gb->jit;
	if (gb->jitRunning) {
		gb->jitLeave = true;
	}
	notePageKeys(gb);
	applyCodePages(gb);
	// While OAM DMA has the bus nothing is read straight; the map counts again when it is done.
	if (gb->dma.active) {
		return;
	}
	if (romReadable(gb) != jit->romReadable || memcmp(jit->lowMap, gb->memMap, sizeof(jit->lowMap))) {
		if (jit->allBlocks) {
			jit->flushRequested = true;
		}
		noteMap(jit);
	}
}

static void printStats(const struct Jit* jit) {
	fprintf(stderr, "gb jit: %llu blocks (%llu careful), %llu KiB bodies, %llu KiB cold (%llu careful), %llu wasted, %llu flushes (%llu asked, %llu full)\n",
	        (unsigned long long) jit->compiled, (unsigned long long) jit->carefulCompiles, (unsigned long long) jit->hotBytes >> 10,
	        (unsigned long long) jit->coldBytes >> 10, (unsigned long long) jit->carefulBytes >> 10, (unsigned long long) jit->wastedBytes >> 10,
	        (unsigned long long) jit->flushes, (unsigned long long) jit->flushReasons[0], (unsigned long long) jit->flushReasons[1]);
	fprintf(stderr, "gb jit: %llu entries; exits: check %llu, lookup %llu, link %llu, step %llu, exact %llu\n", (unsigned long long) jit->entries,
	        (unsigned long long) jit->exits[EXIT_CHECK], (unsigned long long) jit->exits[EXIT_LOOKUP], (unsigned long long) jit->exits[EXIT_LINK],
	        (unsigned long long) jit->exits[EXIT_STEP], (unsigned long long) jit->exits[EXIT_EXACT]);
	fprintf(stderr, "gb jit: lookups left for: code not compiled %llu, a block there %llu, none there %llu; %llu interrupts taken in careful checks\n",
	        (unsigned long long) jit->lookups[0], (unsigned long long) jit->lookups[1], (unsigned long long) jit->lookups[2], (unsigned long long) jit->interrupts);
	fprintf(stderr, "gb jit: careful checks left: run's end %llu, run loop's %llu, interrupt or stopped %llu, to the interpreter %llu; EI's helper left %llu\n",
	        (unsigned long long) jit->carefulLeaves[0], (unsigned long long) jit->carefulLeaves[1], (unsigned long long) jit->carefulLeaves[2],
	        (unsigned long long) jit->carefulLeaves[3], (unsigned long long) jit->eiLeaves);
	fprintf(stderr, "gb jit: %llu stepped (%llu first times, %llu mid-block), %llu careful checks, %llu put off, %llu slow accesses, %u sites\n",
	        (unsigned long long) jit->stepped, (unsigned long long) jit->deferred, (unsigned long long) jit->midSteps, (unsigned long long) jit->carefulChecks,
	        (unsigned long long) jit->carefulPutOff, (unsigned long long) jit->slowAccesses, (unsigned) jit->siteCount);
	for (int w = 0; w < 2; ++w) {
		fprintf(stderr, "gb jit: slow %s by 4 KiB:", w ? "writes" : "reads");
		for (int i = 0; i < 16; ++i) {
			fprintf(stderr, " %llu", (unsigned long long) jit->slowPages[w][i]);
		}
		fprintf(stderr, "\n");
	}
	fprintf(stderr, "gb jit: idle loops: %llu heads nominated, %llu probes, %llu found, %llu skips, %llu dots skipped\n", (unsigned long long) jit->idleNominated,
	        (unsigned long long) jit->idleProbes, (unsigned long long) jit->idleFound, (unsigned long long) jit->idleSkips, (unsigned long long) jit->idleDots);
	fprintf(stderr, "gb jit: work and high RAM: %llu writes to code, %llu took blocks away, %llu left them (patchable or checked), %llu revived; %llu patchable compiles, %llu form misses, %llu high RAM blocks\n",
	        (unsigned long long) jit->codeWrites, (unsigned long long) jit->invalidations, (unsigned long long) jit->patchWrites,
	        (unsigned long long) jit->revived, (unsigned long long) jit->patchableCompiles, (unsigned long long) jit->formMisses,
	        (unsigned long long) jit->hramCompiles);
}

static const struct GbJitBackend* chooseBackend(const struct Jit* jit) {
#if GB_JIT_NATIVE
	if (jit->executable && jit->gb->jitBlocks != GB_BLOCKS_ALWAYS) {
		return &gbNativeBackend;
	}
#endif
	(void) jit;
	return &gbOpsBackend;
}

// Lays the empty code memory out for the backend to use, what its blocks share first.
static void startBackend(struct Jit* jit) {
	jit->backend = chooseBackend(jit);
	jit->codeNext = jit->code;
	codeMemWrite();
	jit->backend->init(jit);
	codeMemRun();
	// Blocks start on a slot's boundary past the shared routines.
	jit->codeStart = jit->code + (((size_t) (jit->codeNext - jit->code) + JIT_SLOT - 1) & ~(size_t) (JIT_SLOT - 1));
	jit->codeNext = jit->codeStart;
	emptyLookup(jit);
	jit->backend->reset(jit);
}

void gbJitSetBlocks(struct GB* gb, enum GBBlocks when) {
	gb->jitBlocks = (uint8_t) when;
	if (gb->jit && gb->jit->backend != chooseBackend(gb->jit)) {
		gbJitFlush(gb);
		startBackend(gb->jit);
		gbJitStateLoaded(gb);
	}
}

bool gbJitInit(struct GB* gb) {
	readDebugSettings();
	if (gb->jit) {
		return true;
	}
	struct Jit* jit = calloc(1, sizeof(*jit));
	if (!jit) {
		return false;
	}
	jit->gb = gb;
	jit->codeSize = CODE_SIZE;
	void* code = MAP_FAILED;
#if GB_JIT_NATIVE
	code = mmap(NULL, jit->codeSize, PROT_READ | PROT_WRITE | PROT_EXEC, CODEMEM_FLAGS, -1, 0);
	jit->executable = code != MAP_FAILED;
#endif
	if (!jit->executable && gb->jitBlocks != GB_BLOCKS_NEVER) {
		code = mmap(NULL, jit->codeSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	}
	jit->lookup = malloc(LOOKUP_SIZE * sizeof(*jit->lookup));
	jit->markCap = (int) (jit->codeSize >> 20) * MARKS_PER_MIB;
	jit->marks = calloc((size_t) jit->markCap, sizeof(*jit->marks));
	if (code == MAP_FAILED || !jit->lookup || !jit->marks) {
		if (code != MAP_FAILED) {
			munmap(code, jit->codeSize);
		}
		free(jit->lookup);
		free(jit->marks);
		free(jit);
		return false;
	}
	jit->code = code;
	jit->codeEnd = jit->code + jit->codeSize;
	jit->codeNext = jit->code;
	gb->jit = jit;
	gb->jitLookup = jit->lookup;
	gb->jitCode = jit->codeMap;
	notePageKeys(gb);
	gb->jitInterpret = false;
	startBackend(jit);
	noteMap(jit);
	gbJitStateLoaded(gb);
	return true;
}

void gbJitDeinit(struct GB* gb) {
	struct Jit* jit = gb->jit;
	if (!jit) {
		return;
	}
	if (debug.stats) {
		printStats(jit);
	}
	freeAll(jit);
	gb->jit = NULL;
	gb->jitCode = NULL;
	gbMapRom(gb);
	munmap(jit->code, jit->codeSize);
	free(jit->sites);
	free(jit->lookup);
	free(jit->marks);
	free(jit);
	gb->jit = NULL;
	gb->jitLookup = NULL;
}

#endif
