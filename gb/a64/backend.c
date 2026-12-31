/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "../jit-internal.h"

#if GB_JIT_NATIVE && defined(__aarch64__)

#include "a64/emit.h"
#include "codemem.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

// The recompiler's AArch64 backend, laid out as arqGBA's (its src/cpu/a64/backend.c).
//
// Register use in generated code:
//   x19  the console            w20  dots counted from the time to stop at (now - jitLimit)
//   w21  F, as the SM83 has it  w22  A      w23-w28  B, C, D, E, H, L      w29  SP
//   x9   the console's fields from rom on (the recompiler's), x10 high RAM
//   w0-w8, w16, w17  scratch; memory routines take an address in w0 and a byte or pushed word in
//   w1, return a byte read or word popped in w0, and keep the console's registers.

#define OFF(field) ((uint32_t) offsetof(struct GB, field))
// The recompiler's fields, from x9.
#define TAIL(field) ((uint32_t) (offsetof(struct GB, field) - offsetof(struct GB, rom)))

enum {
	R_GB = 19,
	R_CYC = 20,
	R_F = 21,
	R_A = 22,
	R_SP = 29,
	R_TAIL = 9,
	R_HRAM = 10,
	LR = 30,
};

// Immediate forms of the logical operations.
enum {
	I_AND = 0x12000000,
	I_ORR = 0x32000000,
	I_EOR = 0x52000000,
	I_ANDS = 0x72000000,
};

// The SM83's B, C, D, E, H, L, (HL), A.
static const int guest8[8] = { 23, 24, 25, 26, 27, 28, -1, R_A };

// Tells the host about code that was written or changed; otherwise it may run what was there
// before.
static void flushCode(void* start, void* end) {
	codeMemFlush((char*) start, (char*) end);
}

// Points the branch at site somewhere else. This is how blocks are linked.
static void backendPatchJump(uint8_t* site, const void* target) {
	codeMemWrite();
	patchBranch(site, target);
	codeMemRun();
	flushCode(site, site + 4);
}

// Calls a C function anywhere in the address space.
static void callAbs(struct Emitter* e, const void* fn) {
	aMovImm64(e, 16, (uint64_t) (uintptr_t) fn);
	aBlr(e, 16);
}

// CBZ on an x register, patched later.
static uint8_t* aCbzX(struct Emitter* e, int rt) {
	return emitSite(e, 0xB4000000 | rt);
}

static void logic(struct Emitter* e, uint32_t op, int rd, int rn, uint32_t value) {
	if (!aLogicImm(e, op, rd, rn, value)) {
		abort();
	}
}

// Shared routines.

// The routine that stores the registers held in host registers, and the time, to the console.
// Keeps x0-x8.
static void emitSpill(struct Emitter* e) {
	aStrb(e, R_A, R_GB, OFF(cpu.a));
	aStrb(e, R_F, R_GB, OFF(cpu.f));
	for (int r = 0; r < 6; ++r) {
		aStrb(e, guest8[r], R_GB, OFF(cpu.b) + r);
	}
	aStrh(e, R_SP, R_GB, OFF(cpu.sp));
	aLdr(e, 16, R_TAIL, TAIL(jitLimit));
	aDp(e, A_ADD, 16, 16, R_CYC, S_LSL, 0);
	aStr(e, 16, R_GB, OFF(now));
	aRet(e);
}

// The other way; also points x9 and x10 where they go. Keeps x0-x8.
static void emitReload(struct Emitter* e) {
	aAddImmX(e, R_TAIL, R_GB, OFF(rom));
	aAddImmX(e, R_HRAM, R_GB, OFF(hram));
	aLdrb(e, R_A, R_GB, OFF(cpu.a));
	aLdrb(e, R_F, R_GB, OFF(cpu.f));
	for (int r = 0; r < 6; ++r) {
		aLdrb(e, guest8[r], R_GB, OFF(cpu.b) + r);
	}
	aLdrh(e, R_SP, R_GB, OFF(cpu.sp));
	aLdr(e, R_CYC, R_GB, OFF(now));
	aLdr(e, 16, R_TAIL, TAIL(jitLimit));
	aDp(e, A_SUB, R_CYC, R_CYC, 16, S_LSL, 0);
	aRet(e);
}

// The routine C calls to run compiled code: saves the host's registers, loads the console's, and
// jumps to the given block.
static void emitEnter(struct Jit* jit, struct Emitter* e) {
	aPush(e, 19, 20, 96);
	aStp(e, 21, 22, 16);
	aStp(e, 23, 24, 32);
	aStp(e, 25, 26, 48);
	aStp(e, 27, 28, 64);
	aStp(e, 29, LR, 80);
	aMovX(e, R_GB, 0);
	aBl(e, jit->reloadRoutine);
	aMovX(e, 2, SP);
	aStrX(e, 2, R_TAIL, TAIL(hostStack));
	aBr(e, 1);
}

// The way back out: stores the console's registers, restores the host's, and returns the reason.
static void emitExit(struct Jit* jit, struct Emitter* e) {
	aLdrX(e, 2, R_TAIL, TAIL(hostStack));
	aMovX(e, SP, 2);
	aBl(e, jit->spillRoutine);
	aLdr(e, 0, R_TAIL, TAIL(exitReason));
	aLdp(e, 21, 22, 16);
	aLdp(e, 23, 24, 32);
	aLdp(e, 25, 26, 48);
	aLdp(e, 27, 28, 64);
	aLdp(e, 29, LR, 80);
	aPop(e, 19, 20, 96);
	aRet(e);
}

// The shared tail of the exit stubs of unlinked branches; x0 holds the link.
static void emitExitLink(struct Jit* jit, struct Emitter* e) {
	aLdr(e, 1, 0, offsetof(struct Link, targetKey));
	aStr(e, 1, R_TAIL, TAIL(exitPc));
	aStrX(e, 0, R_TAIL, TAIL(exitLink));
	aMovImm(e, 1, EXIT_LINK);
	aStr(e, 1, R_TAIL, TAIL(exitReason));
	aB(e, jit->exitRoutine);
}

// Goes on at the PC in w0: works out the key of the block there as memory is mapped now (its 4 KiB's
// part from gb->jitPageKey, and the speed), looks it up and jumps to it. Anything not compiled, or not
// in the table, leaves for the run loop.
static void emitDispatchPc(struct Jit* jit, struct Emitter* e) {
	aLsrImm(e, 1, 0, 12);
	aLslImm(e, 1, 1, 2);
	aAddImmX(e, 2, R_TAIL, TAIL(jitPageKey));
	aLdst(e, L_LDR, 2, 2, 1, L_UXTW);
	aDpImm(e, A_ADDS_IMM, ZR, 2, 1);
	uint8_t* outside = aBcond(e, C_EQ, NULL);
	aDp(e, A_ORR, 2, 2, 0, S_LSL, 0);
	aLdrb(e, 3, R_GB, OFF(mcycle));
	logic(e, I_AND, 3, 3, 2);
	aDp(e, A_ORR, 2, 2, 3, S_LSL, 15);
	jit->dispatchKey = e->p;
	aLsrImm(e, 3, 2, 13);
	aDp(e, A_EOR, 3, 3, 2, S_LSL, 0);
	aAndBits(e, 3, 3, 0, LOOKUP_BITS);
	aLdrX(e, 4, R_TAIL, TAIL(jitLookup));
	aDp(e, A_ADD | W64, 4, 4, 3, S_LSL, 4);
	aLdr(e, 5, 4, 0);
	aDp(e, A_SUBS, ZR, 5, 2, S_LSL, 0);
	uint8_t* miss = aBcond(e, C_NE, NULL);
	aLdrX(e, 5, 4, 8);
	aBr(e, 5);
	patchHere(e, outside);
	patchHere(e, miss);
	jit->lookupMiss = e->p;
	aStr(e, 0, R_TAIL, TAIL(exitPc));
	aMovImm(e, 1, EXIT_LOOKUP);
	aStr(e, 1, R_TAIL, TAIL(exitReason));
	aB(e, jit->exitRoutine);
}

// A memory routine's way out to C: the console's state stored, the access made by one of jit.c's
// gbJitSlow functions (the address or pushed word as its argument), the state loaded again, since
// the access may have changed the time compiled code counts up to. The return address is kept for
// anything that asks for the PC.
static void emitSlowPath(struct Jit* jit, struct Emitter* e, int kind) {
	static void (*const slow[6])(struct GB*, uint32_t) = { gbJitSlowRead, gbJitSlowWrite, gbJitSlowPush, gbJitSlowPop, gbJitSlowReadStep, gbJitSlowStep };
	aStrX(e, LR, R_TAIL, TAIL(siteReturn));
	aPush(e, LR, ZR, 16);
	if (kind == MEM_WRITE) {
		aStrb(e, 1, R_TAIL, TAIL(jitByte));
	}
	if (kind == MEM_READ || kind == MEM_WRITE || kind == MEM_READ_STEP || kind == MEM_STEP) {
		aMov(e, 1, 0);
	}
	aBl(e, jit->spillRoutine);
	aMovX(e, 0, R_GB);
	callAbs(e, slow[kind]);
	aBl(e, jit->reloadRoutine);
	if (kind == MEM_READ || kind == MEM_READ_STEP) {
		aLdrb(e, 0, R_TAIL, TAIL(jitByte));
	} else if (kind == MEM_POP) {
		aLdrh(e, 0, R_TAIL, TAIL(jitWord));
	}
	aPop(e, LR, ZR, 16);
	aRet(e);
}

// LDH A,(41) and LDH A,(44), STAT and LY, which games read over and over waiting for the PPU: with
// the time short of the next event (gbIoRead would run it) and the LCD off or the time short of the
// PPU's next step, gbPpuRead would find nothing to catch up and give back its fields as they are,
// so they're read here, as it would make them. Otherwise, or with OAM DMA under way, the slow path.
// The byte is left in w0.
static void emitPpuRead(struct Jit* jit, struct Emitter* e, uint8_t reg) {
	aLdrb(e, 2, R_GB, OFF(dma.active));
	uint8_t* dma = aCbnz(e, 2, NULL);
	aLdr(e, 2, R_TAIL, TAIL(jitLimit));
	aDp(e, A_ADD, 2, 2, R_CYC, S_LSL, 0);
	aLdr(e, 3, R_GB, OFF(nextEvent));
	aDp(e, A_SUBS, ZR, 2, 3, S_LSL, 0);
	uint8_t* event = aBcond(e, C_PL, NULL);
	aLdrb(e, 4, R_GB, OFF(ppu.lcdc));
	uint8_t* off = aTbz(e, 4, 7, NULL);
	aLdr(e, 3, R_GB, OFF(ppu.nextAt));
	aDp(e, A_SUBS, ZR, 2, 3, S_LSL, 0);
	uint8_t* due = aBcond(e, C_PL, NULL);
	patchHere(e, off);
	if (reg == 0x44) {
		aLdrb(e, 0, R_GB, OFF(ppu.ly));
	} else {
		aLdrb(e, 0, R_GB, OFF(ppu.stat));
		logic(e, I_AND, 0, 0, 0x78);
		logic(e, I_ORR, 0, 0, 0x80);
		aLdrb(e, 3, R_GB, OFF(ppu.coincidence));
		aDp(e, A_ORR, 0, 0, 3, S_LSL, 2);
		uint8_t* dark = aTbz(e, 4, 7, NULL);
		aLdrb(e, 3, R_GB, OFF(ppu.mode));
		aDp(e, A_ORR, 0, 0, 3, S_LSL, 0);
		patchHere(e, dark);
	}
	aRet(e);
	patchHere(e, dma);
	patchHere(e, event);
	patchHere(e, due);
	aMovImm(e, 0, 0xFF00 | reg);
	aB(e, jit->slowRoutines[MEM_READ]);
}

// w3 = the address in high RAM's terms (address - FF80); branches to slow unless it is below limit.
static void hramIndex(struct Emitter* e, int address, unsigned limit, uint8_t** slow, int* slowCount) {
	aAddImm(e, 3, address, -0xFF80, 16);
	aDpImm(e, A_SUBS_IMM, ZR, 3, limit);
	slow[(*slowCount)++] = aBcond(e, C_HS, NULL);
}

// The memory routines, as the interpreter's read8 and write8 go: a page the CPU reads or writes
// straight, high RAM, or the slow path. Push and pop take the straight way when both bytes are in
// one such page or in high RAM.
static uint8_t* emitMemRoutine(struct Jit* jit, struct Emitter* e, int kind) {
	uint8_t* start = e->p;
	uint8_t* slow[6];
	int slowCount = 0;
	switch (kind) {
	case MEM_READ:
	case MEM_READ_STEP:
	case MEM_WRITE: {
		bool const write = kind == MEM_WRITE;
		aLsrImm(e, 2, 0, 12);
		aLslImm(e, 2, 2, 3);
		if (write) {
			// A byte compiled code was made from goes to gbWrite, which takes its blocks away.
			aAddImmX(e, 3, R_TAIL, TAIL(jitCodeMap));
			aLdst(e, L_LDRX, 5, 3, 2, L_UXTW);
		}
		aAddImmX(e, 3, R_TAIL, write ? TAIL(jitWriteMap) : TAIL(readMap));
		aLdst(e, L_LDRX, 2, 3, 2, L_UXTW);
		uint8_t* noPage = aCbzX(e, 2);
		aAndBits(e, 3, 0, 0, 12);
		if (write) {
			aLdst(e, L_LDRB, 6, 5, 3, L_UXTW);
			slow[slowCount++] = aCbnz(e, 6, NULL);
		}
		aLdst(e, write ? L_STRB : L_LDRB, write ? 1 : 0, 2, 3, L_UXTW);
		aRet(e);
		patchHere(e, noPage);
		hramIndex(e, 0, 0x7F, slow, &slowCount);
		if (write) {
			// High RAM's marks follow work RAM's.
			aLdrX(e, 5, R_TAIL, TAIL(jitCode));
			aAddImmX(e, 5, 5, GB_SIZE_WRAM);
			aLdst(e, L_LDRB, 6, 5, 3, L_UXTW);
			slow[slowCount++] = aCbnz(e, 6, NULL);
		}
		aLdst(e, write ? L_STRB : L_LDRB, write ? 1 : 0, R_HRAM, 3, L_UXTW);
		aRet(e);
		break;
	}
	case MEM_PUSH:
	case MEM_POP: {
		bool const push = kind == MEM_PUSH;
		// The lower of the two addresses in w4: SP after a push, SP before a pop.
		if (push) {
			aDpImm(e, A_SUB_IMM, 4, R_SP, 2);
			aAndBits(e, 4, 4, 0, 16);
		} else {
			aMov(e, 4, R_SP);
		}
		aLsrImm(e, 2, 4, 12);
		aLslImm(e, 2, 2, 3);
		if (push) {
			aAddImmX(e, 3, R_TAIL, TAIL(jitCodeMap));
			aLdst(e, L_LDRX, 5, 3, 2, L_UXTW);
		}
		aAddImmX(e, 3, R_TAIL, push ? TAIL(jitWriteMap) : TAIL(readMap));
		aLdst(e, L_LDRX, 2, 3, 2, L_UXTW);
		uint8_t* noPage = aCbzX(e, 2);
		aAndBits(e, 3, 4, 0, 12);
		aDpImm(e, A_SUBS_IMM, ZR, 3, 0xFFF);
		slow[slowCount++] = aBcond(e, C_EQ, NULL);
		if (push) {
			aLdst(e, L_LDRH, 6, 5, 3, L_UXTW);
			slow[slowCount++] = aCbnz(e, 6, NULL);
		}
		if (push) {
			aLdst(e, L_STRH, 1, 2, 3, L_UXTW);
			aMov(e, R_SP, 4);
		} else {
			aLdst(e, L_LDRH, 0, 2, 3, L_UXTW);
			aDpImm(e, A_ADD_IMM, R_SP, R_SP, 2);
			aAndBits(e, R_SP, R_SP, 0, 16);
		}
		aRet(e);
		patchHere(e, noPage);
		hramIndex(e, 4, 0x7E, slow, &slowCount);
		if (push) {
			aLdrX(e, 5, R_TAIL, TAIL(jitCode));
			aAddImmX(e, 5, 5, GB_SIZE_WRAM);
			aLdst(e, L_LDRH, 6, 5, 3, L_UXTW);
			slow[slowCount++] = aCbnz(e, 6, NULL);
			aLdst(e, L_STRH, 1, R_HRAM, 3, L_UXTW);
			aMov(e, R_SP, 4);
		} else {
			aLdst(e, L_LDRH, 0, R_HRAM, 3, L_UXTW);
			aDpImm(e, A_ADD_IMM, R_SP, R_SP, 2);
			aAndBits(e, R_SP, R_SP, 0, 16);
		}
		aRet(e);
		break;
	}
	}
	for (int i = 0; i < slowCount; ++i) {
		patchHere(e, slow[i]);
	}
	emitSlowPath(jit, e, kind);
	return start;
}

static bool backendInit(struct Jit* jit) {
	struct Emitter e = { .start = jit->codeNext, .p = jit->codeNext, .end = jit->codeEnd };
	jit->spillRoutine = e.p;
	emitSpill(&e);
	jit->reloadRoutine = e.p;
	emitReload(&e);
	jit->enter = (int (*)(struct GB*, void*)) (void*) e.p;
	emitEnter(jit, &e);
	jit->exitRoutine = e.p;
	emitExit(jit, &e);
	jit->exitLinkRoutine = e.p;
	emitExitLink(jit, &e);
	jit->dispatchPc = e.p;
	emitDispatchPc(jit, &e);
	for (int kind = 0; kind < 4; ++kind) {
		jit->memRoutines[kind] = emitMemRoutine(jit, &e, kind);
	}
	for (int kind = 0; kind < 2; ++kind) {
		jit->slowRoutines[kind] = e.p;
		emitSlowPath(jit, &e, kind);
	}
	jit->memRoutines[MEM_READ_STEP] = emitMemRoutine(jit, &e, MEM_READ_STEP);
	jit->memRoutines[MEM_STEP] = e.p;
	emitSlowPath(jit, &e, MEM_STEP);
	jit->statRoutine = e.p;
	emitPpuRead(jit, &e, 0x41);
	jit->lyRoutine = e.p;
	emitPpuRead(jit, &e, 0x44);
	uint8_t* end = e.p;
	flushCode(jit->codeNext, end);
	// For ARQ_GB_PERFMAP.
	static const char* const kinds[4] = { "read", "write", "push", "pop" };
	gbJitNameCode(jit->spillRoutine, jit->reloadRoutine, "spill");
	gbJitNameCode(jit->reloadRoutine, (void*) jit->enter, "reload");
	gbJitNameCode((void*) jit->enter, jit->exitRoutine, "enter");
	gbJitNameCode(jit->exitRoutine, jit->exitLinkRoutine, "exit");
	gbJitNameCode(jit->exitLinkRoutine, jit->dispatchPc, "exitLink");
	gbJitNameCode(jit->dispatchPc, jit->memRoutines[0], "dispatch");
	for (int kind = 0; kind < 4; ++kind) {
		char name[32];
		snprintf(name, sizeof(name), "mem.%s", kinds[kind]);
		gbJitNameCode(jit->memRoutines[kind], kind < 3 ? jit->memRoutines[kind + 1] : jit->slowRoutines[0], name);
	}
	gbJitNameCode(jit->slowRoutines[0], end, "mem.io");
	jit->codeNext = e.p;
	return true;
}

// Block compiler.

struct Stub {
	uint8_t* site;
	uint16_t pc;
	int pending;
	// The instruction it comes before.
	int index;
	// In a careful copy: where the instruction's code continues after the check.
	uint8_t* resume;
};

struct Compiler {
	struct Jit* jit;
	struct GB* gb;
	struct Block* block;
	struct Emitter e;
	struct Inst* insts;
	int count;
	// Dots in an M-cycle: 4, or 2 at double speed.
	int M;
	bool careful;
	uint8_t liveAfter[MAX_BLOCK_INSTS];
	bool checkpoint[MAX_BLOCK_INSTS + 1];
	int cur;
	// Dots counted but not yet added to w20.
	int pending;
	struct Stub stubs[MAX_BLOCK_INSTS + 2];
	int stubCount;
	// A conditional branch needs two.
	struct Link links[3 * MAX_BLOCK_INSTS + 16];
	uint8_t* linkSites[3 * MAX_BLOCK_INSTS + 16];
	int linkCount;
	// A waiting loop's way back (jit-compile.h's idleExit), or 0, and the loads it checks as it runs.
	uint32_t idleExit;
	struct IdleLoad idleLoads[4];
	int idleLoadCount;
};

#include "../jit-compile.h"
#include "../jit-layout.h"


// Adds the dots counted so far to the cycle counter.
static void flushPending(struct Compiler* c) {
	if (c->pending) {
		aDpImm(&c->e, A_ADD_IMM, R_CYC, R_CYC, c->pending);
	}
	resetPending(c);
}

static void emitCheck(struct Compiler* c, int index, int ahead) {
	struct Emitter* e = &c->e;
	aDpImm(e, A_ADDS_IMM, ZR, R_CYC, c->pending + ahead);
	struct Stub* stub = &c->stubs[c->stubCount++];
	stub->site = aBcond(e, C_GE, NULL);
	stub->pc = c->insts[index].address;
	stub->pending = c->pending;
	stub->index = index;
}

// Jumps to the block with a key. It is emitted as a jump to a stub that leaves for the run loop,
// and is patched to go straight there once the block exists.
static void emitLinkTo(struct Compiler* c, uint32_t key) {
	struct Link* link = &c->links[c->linkCount];
	c->linkSites[c->linkCount++] = aB(&c->e, NULL);
	*link = (struct Link) { .targetKey = key, .from = c->block };
}

// Goes on at a PC known when compiling: by a link where the block there is the same one whenever
// this block runs, otherwise looked up as it runs. The dots counted are added first.
static void emitDirectBranch(struct Compiler* c, uint16_t target) {
	flushPending(c);
	if (c->idleExit && c->cur == c->count - 1 && target == c->idleExit) {
		aMovImm(&c->e, 2, c->block->key);
		aStr(&c->e, 2, R_TAIL, TAIL(idleMark));
	}
	uint32_t key = gbJitLinkKey(c->jit, c->block, target);
	if (key != ~0u) {
		emitLinkTo(c, key);
		return;
	}
	aMovImm(&c->e, 0, target);
	aB(&c->e, c->jit->dispatchPc);
}

// Goes on at the PC in w0.
static void emitIndirect(struct Compiler* c) {
	flushPending(c);
	aB(&c->e, c->jit->dispatchPc);
}

// Flags.

static uint8_t live(const struct Compiler* c) {
	return c->liveAfter[c->cur];
}

// F from w2 holding C in bit 0, H in bit 1, and a zero result's test (Z) done: Z, then N.
static void setFlags(struct Compiler* c, bool n) {
	struct Emitter* e = &c->e;
	aCset(e, 3, C_EQ);
	aDp(e, A_ORR, 2, 2, 3, S_LSL, 3);
	if (n) {
		logic(e, I_ORR, 2, 2, 4);
	}
	aLslImm(e, R_F, 2, 4);
}

// Jumps when the condition (NZ, Z, NC, C) holds, or with negate when it doesn't.
static uint8_t* emitCondJump(struct Compiler* c, int cc, bool negate) {
	unsigned const bit = cc & 2 ? 4 : 7;
	bool const set = (cc & 1) != negate;
	return set ? aTbnz(&c->e, R_F, bit, NULL) : aTbz(&c->e, R_F, bit, NULL);
}

// Memory.

// Calls a memory routine with the dots counted so far added, so that an access that goes to C sees
// the time it is made at, and notes where the call came from.
static void callMem(struct Compiler* c, const struct Inst* in, uint8_t* routine) {
	flushPending(c);
	aBl(&c->e, routine);
	gbJitRecordSite(c->jit, c->e.p, in->address + in->length);
}

// Reads the byte at the address in w0 to w0.
static void emitRead(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_READ]);
}

// Writes w1 to the address in w0.
static void emitWrite(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_WRITE]);
}

static int pairHi(int rr) {
	return guest8[2 * rr];
}

static int pairLo(int rr) {
	return guest8[2 * rr + 1];
}

// A register pair (BC, DE, HL, SP) to rd.
static void getPair(struct Compiler* c, int rd, int rr) {
	if (rr == 3) {
		aMov(&c->e, rd, R_SP);
	} else {
		aDp(&c->e, A_ORR, rd, pairLo(rr), pairHi(rr), S_LSL, 8);
	}
}

// rn's low 16 bits to a register pair.
static void setPair(struct Compiler* c, int rr, int rn) {
	if (rr == 3) {
		aAndBits(&c->e, R_SP, rn, 0, 16);
	} else {
		aUbfx(&c->e, pairHi(rr), rn, 8, 8);
		aAndBits(&c->e, pairLo(rr), rn, 0, 8);
	}
}

// FF00 plus C, to w0.
static void highAddress(struct Compiler* c) {
	logic(&c->e, I_ORR, 0, guest8[1], 0xFF00);
}

// Instructions.

// The eight ALU operations on A with the value in w1.
static void emitAlu(struct Compiler* c, int op) {
	struct Emitter* e = &c->e;
	bool const flags = live(c) & F_ALL;
	switch (op) {
	case 0: // ADD
	case 1: // ADC
	case 2: // SUB
	case 3: // SBC
	case 7: // CP
		aDp(e, op < 2 ? A_ADD : A_SUB, 0, R_A, 1, S_LSL, 0);
		if (op == 1 || op == 3) {
			aUbfx(e, 2, R_F, 4, 1);
			aDp(e, op == 1 ? A_ADD : A_SUB, 0, 0, 2, S_LSL, 0);
		}
		if (flags) {
			// H from bit 4 of A ^ value ^ result, C from bit 8.
			aDp(e, A_EOR, 3, R_A, 1, S_LSL, 0);
			aDp(e, A_EOR, 3, 3, 0, S_LSL, 0);
			aUbfx(e, 3, 3, 4, 1);
			aUbfx(e, 2, 0, 8, 1);
			aDp(e, A_ORR, 2, 2, 3, S_LSL, 1);
			logic(e, I_ANDS, ZR, 0, 0xFF);
			setFlags(c, op >= 2);
		}
		if (op != 7) {
			aAndBits(e, R_A, 0, 0, 8);
		}
		break;
	case 4: // AND
	case 5: // XOR
	case 6: // OR
		aDp(e, op == 4 ? A_AND : op == 5 ? A_EOR : A_ORR, R_A, R_A, 1, S_LSL, 0);
		if (flags) {
			aMovImm(e, 2, op == 4 ? 2 : 0);
			logic(e, I_ANDS, ZR, R_A, 0xFF);
			setFlags(c, false);
		}
		break;
	}
}

// INC or DEC of the byte in reg: Z, N and H, C kept.
static void emitIncDec(struct Compiler* c, int reg, bool dec) {
	struct Emitter* e = &c->e;
	aDpImm(e, dec ? A_SUB_IMM : A_ADD_IMM, reg, reg, 1);
	aAndBits(e, reg, reg, 0, 8);
	if (!(live(c) & (F_Z | F_N | F_H))) {
		return;
	}
	aAndBits(e, 2, reg, 0, 4);
	aDpImm(e, A_SUBS_IMM, ZR, 2, dec ? 0xF : 0);
	aCset(e, 2, C_EQ);
	aDpImm(e, A_SUBS_IMM, ZR, reg, 0);
	aCset(e, 3, C_EQ);
	logic(e, I_AND, R_F, R_F, 0x10);
	aDp(e, A_ORR, R_F, R_F, 2, S_LSL, 5);
	aDp(e, A_ORR, R_F, R_F, 3, S_LSL, 7);
	if (dec) {
		logic(e, I_ORR, R_F, R_F, 0x40);
	}
}

// The rotates and shifts of the byte in reg (the CB-prefixed ones, and RLCA, RRCA, RLA and RRA with
// clearZ): result in reg, F from it and the bit shifted out.
static void emitShift(struct Compiler* c, int kind, int reg, bool clearZ) {
	struct Emitter* e = &c->e;
	switch (kind) {
	case 0: // RLC
		aLsrImm(e, 2, reg, 7);
		aDp(e, A_ORR, reg, 2, reg, S_LSL, 1);
		break;
	case 1: // RRC
		aAndBits(e, 2, reg, 0, 1);
		aDp(e, A_ORR, reg, reg, 2, S_LSL, 8);
		aLsrImm(e, reg, reg, 1);
		break;
	case 2: // RL
		aLsrImm(e, 2, reg, 7);
		aUbfx(e, 3, R_F, 4, 1);
		aDp(e, A_ORR, reg, 3, reg, S_LSL, 1);
		break;
	case 3: // RR
		aAndBits(e, 2, reg, 0, 1);
		aUbfx(e, 3, R_F, 4, 1);
		aDp(e, A_ORR, reg, reg, 3, S_LSL, 8);
		aLsrImm(e, reg, reg, 1);
		break;
	case 4: // SLA
		aLsrImm(e, 2, reg, 7);
		aLslImm(e, reg, reg, 1);
		break;
	case 5: // SRA
		aAndBits(e, 2, reg, 0, 1);
		aSxtb(e, reg, reg);
		aAsrImm(e, reg, reg, 1);
		break;
	case 6: // SWAP
		aMovImm(e, 2, 0);
		aDp(e, A_ORR, reg, reg, reg, S_LSL, 8);
		aLsrImm(e, reg, reg, 4);
		break;
	default: // SRL
		aAndBits(e, 2, reg, 0, 1);
		aLsrImm(e, reg, reg, 1);
		break;
	}
	aAndBits(e, reg, reg, 0, 8);
	if (!(live(c) & F_ALL)) {
		return;
	}
	if (clearZ) {
		aLslImm(e, R_F, 2, 4);
	} else {
		aDpImm(e, A_SUBS_IMM, ZR, reg, 0);
		setFlags(c, false);
	}
}

// The CB-prefixed operations on the byte in reg.
static void emitPrefixed(struct Compiler* c, uint8_t cb, int reg) {
	struct Emitter* e = &c->e;
	int bit = cb >> 3 & 7;
	switch (cb >> 6) {
	case 0:
		emitShift(c, bit, reg, false);
		break;
	case 1: // BIT: Z from the bit, H set, C kept
		if (live(c) & F_ALL) {
			aUbfx(e, 2, reg, bit, 1);
			logic(e, I_EOR, 2, 2, 1);
			logic(e, I_AND, R_F, R_F, 0x10);
			logic(e, I_ORR, R_F, R_F, 0x20);
			aDp(e, A_ORR, R_F, R_F, 2, S_LSL, 7);
		}
		break;
	case 2: // RES
		aBfi(e, reg, ZR, bit, 1);
		break;
	default: // SET
		logic(e, I_ORR, reg, reg, 1u << bit);
		break;
	}
}

// Pushes the word in w1.
static void emitPush(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_PUSH]);
	pendAdd(c, 2);
}

// Pops a word to w0.
static void emitPop(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_POP]);
	pendAdd(c, 2);
}

// SP plus a signed byte to w0, for ADD SP,e and LD HL,SP+e: H and C from the low byte's unsigned
// addition, Z and N clear.
static void emitSpOffset(struct Compiler* c, uint8_t offset) {
	struct Emitter* e = &c->e;
	if (live(c) & F_ALL) {
		aAndBits(e, 2, R_SP, 0, 8);
		aDpImm(e, A_ADD_IMM, 2, 2, offset);
		aUbfx(e, 2, 2, 8, 1);
		aAndBits(e, 3, R_SP, 0, 4);
		aDpImm(e, A_ADD_IMM, 3, 3, offset & 0xF);
		aUbfx(e, 3, 3, 4, 1);
		aDp(e, A_ORR, 2, 2, 3, S_LSL, 1);
		aLslImm(e, R_F, 2, 4);
	}
	aAddImm(e, 0, R_SP, (int8_t) offset, 16);
	aAndBits(e, 0, 0, 0, 16);
}

// A conditional branch's two ways on: the instruction's M-cycles so far are counted on both, taken
// adds its own.
static uint8_t* beginCond(struct Compiler* c, int cc, int* pending) {
	uint8_t* skip = emitCondJump(c, cc, true);
	*pending = c->pending;
	return skip;
}

static void elseCond(struct Compiler* c, const struct Inst* in, uint8_t* skip, int pending) {
	patchHere(&c->e, skip);
	c->pending = pending;
	emitDirectBranch(c, in->address + in->length);
}

// x3 = where in the console's state a work RAM instruction's operand is, for a patchable instruction
// to read as it runs (arqGBA's patchable loads and constants); back is the bytes before it.
static void operandAddress(struct Compiler* c, const struct Inst* in, int back) {
	uint32_t const offset = c->block->ramOffset + (in->address - c->block->pc) + 1 - back;
	aMovImm(&c->e, 3, offset >= GB_SIZE_WRAM ? OFF(hram) + (offset - GB_SIZE_WRAM) : OFF(wram) + offset);
	aDp(&c->e, A_ADD | W64, 3, R_GB, 3, S_LSL, 0);
}

// w0 = FF00 plus the byte at x3.
static void highOperand(struct Compiler* c) {
	aLdrb(&c->e, 0, 3, 0);
	aMovImm(&c->e, 4, 0xFF00);
	aDp(&c->e, A_ORR, 0, 0, 4, S_LSL, 0);
}

static void emitBody(struct Compiler* c, const struct Inst* in) {
	struct Emitter* e = &c->e;
	uint8_t op = in->op;
	uint16_t next = in->address + in->length;
	int pending;
	uint8_t* skip;
	if (op >= 0x40 && op < 0x80) { // LD r,r'
		int dst = op >> 3 & 7;
		int src = op & 7;
		pendAdd(c, 1);
		if (src == 6) {
			getPair(c, 0, 2);
			emitRead(c, in);
			aMov(e, guest8[dst], 0);
			pendAdd(c, 1);
		} else if (dst == 6) {
			aMov(e, 1, guest8[src]);
			getPair(c, 0, 2);
			emitWrite(c, in);
			pendAdd(c, 1);
		} else if (dst != src) {
			aMov(e, guest8[dst], guest8[src]);
		}
		return;
	}
	if (op >= 0x80 && op < 0xC0) { // ALU A,r
		int src = op & 7;
		pendAdd(c, 1);
		if (src == 6) {
			getPair(c, 0, 2);
			emitRead(c, in);
			aMov(e, 1, 0);
			pendAdd(c, 1);
		} else {
			aMov(e, 1, guest8[src]);
		}
		emitAlu(c, op >> 3 & 7);
		return;
	}
	switch (op) {
	case 0x00: // NOP
		pendAdd(c, 1);
		break;
	case 0x01:
	case 0x11:
	case 0x21:
	case 0x31: // LD rr,nn
		pendAdd(c, 3);
		if (in->patchable) {
			operandAddress(c, in, 0);
			if (op == 0x31) {
				aLdrh(e, R_SP, 3, 0);
			} else {
				aLdrb(e, pairLo(op >> 4), 3, 0);
				aLdrb(e, pairHi(op >> 4), 3, 1);
			}
		} else if (op == 0x31) {
			aMovImm(e, R_SP, in->imm);
		} else {
			aMovImm(e, pairHi(op >> 4), in->imm >> 8);
			aMovImm(e, pairLo(op >> 4), in->imm & 0xFF);
		}
		break;
	case 0x02:
	case 0x12: // LD (BC),A and LD (DE),A
		pendAdd(c, 1);
		aMov(e, 1, R_A);
		getPair(c, 0, op >> 4);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x22:
	case 0x32: // LD (HL+),A and LD (HL-),A
		pendAdd(c, 1);
		aMov(e, 1, R_A);
		getPair(c, 0, 2);
		emitWrite(c, in);
		getPair(c, 0, 2);
		aDpImm(e, op == 0x22 ? A_ADD_IMM : A_SUB_IMM, 0, 0, 1);
		setPair(c, 2, 0);
		pendAdd(c, 1);
		break;
	case 0x0A:
	case 0x1A: // LD A,(BC) and LD A,(DE)
		pendAdd(c, 1);
		getPair(c, 0, op >> 4);
		emitRead(c, in);
		aMov(e, R_A, 0);
		pendAdd(c, 1);
		break;
	case 0x2A:
	case 0x3A: // LD A,(HL+) and LD A,(HL-)
		pendAdd(c, 1);
		getPair(c, 0, 2);
		callMem(c, in, c->jit->memRoutines[gbColor(c->gb) ? MEM_READ : MEM_READ_STEP]);
		aMov(e, R_A, 0);
		getPair(c, 0, 2);
		aDpImm(e, op == 0x2A ? A_ADD_IMM : A_SUB_IMM, 0, 0, 1);
		setPair(c, 2, 0);
		pendAdd(c, 1);
		break;
	case 0x03:
	case 0x13:
	case 0x23:
	case 0x33: // INC rr
	case 0x0B:
	case 0x1B:
	case 0x2B:
	case 0x3B: // DEC rr
		if (gbColor(c->gb)) {
			pendAdd(c, 2);
		} else {
			// The original Game Boy's OAM bug, for a register in FE00-FEFF: an M-cycle in, as the
			// interpreter's stepped, with the dots counted so far added only around the call.
			pendAdd(c, 1);
			getPair(c, 0, op >> 4);
			aLsrImm(e, 1, 0, 8);
			aDpImm(e, A_SUBS_IMM, ZR, 1, 0xFE);
			uint8_t* skip = aBcond(e, C_NE, NULL);
			if (c->pending) {
				aDpImm(e, A_ADD_IMM, R_CYC, R_CYC, c->pending);
			}
			aBl(e, c->jit->memRoutines[MEM_STEP]);
			gbJitRecordSite(c->jit, c->e.p, in->address + in->length);
			if (c->pending) {
				aDpImm(e, A_SUB_IMM, R_CYC, R_CYC, c->pending);
			}
			patchHere(e, skip);
			pendAdd(c, 1);
		}
		getPair(c, 0, op >> 4);
		aDpImm(e, op & 8 ? A_SUB_IMM : A_ADD_IMM, 0, 0, 1);
		setPair(c, op >> 4, 0);
		break;
	case 0x04:
	case 0x0C:
	case 0x14:
	case 0x1C:
	case 0x24:
	case 0x2C:
	case 0x3C: // INC r
	case 0x05:
	case 0x0D:
	case 0x15:
	case 0x1D:
	case 0x25:
	case 0x2D:
	case 0x3D: // DEC r
		pendAdd(c, 1);
		emitIncDec(c, guest8[op >> 3 & 7], op & 1);
		break;
	case 0x34:
	case 0x35: // INC (HL) and DEC (HL)
		pendAdd(c, 1);
		getPair(c, 0, 2);
		emitRead(c, in);
		pendAdd(c, 1);
		aMov(e, 1, 0);
		emitIncDec(c, 1, op & 1);
		getPair(c, 0, 2);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x06:
	case 0x0E:
	case 0x16:
	case 0x1E:
	case 0x26:
	case 0x2E:
	case 0x3E: // LD r,n
		pendAdd(c, 2);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aLdrb(e, guest8[op >> 3 & 7], 3, 0);
		} else {
			aMovImm(e, guest8[op >> 3 & 7], in->imm);
		}
		break;
	case 0x36: // LD (HL),n
		pendAdd(c, 2);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aLdrb(e, 1, 3, 0);
		} else {
			aMovImm(e, 1, in->imm);
		}
		getPair(c, 0, 2);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x07: // RLCA
	case 0x0F: // RRCA
	case 0x17: // RLA
	case 0x1F: // RRA
		pendAdd(c, 1);
		emitShift(c, op >> 3 & 3, R_A, true);
		break;
	case 0x08: // LD (nn),SP
		pendAdd(c, 3);
		aAndBits(e, 1, R_SP, 0, 8);
		aMovImm(e, 0, in->imm);
		emitWrite(c, in);
		pendAdd(c, 1);
		aLsrImm(e, 1, R_SP, 8);
		aMovImm(e, 0, (uint16_t) (in->imm + 1));
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x09:
	case 0x19:
	case 0x29:
	case 0x39: // ADD HL,rr: Z kept, H from bit 11, C from bit 15
		pendAdd(c, 2);
		getPair(c, 0, 2);
		getPair(c, 1, op >> 4);
		if (live(c) & (F_N | F_H | F_C)) {
			aAndBits(e, 2, 0, 0, 12);
			aAndBits(e, 3, 1, 0, 12);
			aDp(e, A_ADD, 2, 2, 3, S_LSL, 0);
			aUbfx(e, 2, 2, 12, 1);
			aDp(e, A_ADD, 0, 0, 1, S_LSL, 0);
			aUbfx(e, 3, 0, 16, 1);
			logic(e, I_AND, R_F, R_F, 0x80);
			aDp(e, A_ORR, R_F, R_F, 2, S_LSL, 5);
			aDp(e, A_ORR, R_F, R_F, 3, S_LSL, 4);
		} else {
			aDp(e, A_ADD, 0, 0, 1, S_LSL, 0);
		}
		setPair(c, 2, 0);
		break;
	case 0x18: // JR e
		pendAdd(c, 3);
		emitDirectBranch(c, next + (int8_t) in->imm);
		break;
	case 0x20:
	case 0x28:
	case 0x30:
	case 0x38: // JR cc,e
		pendAdd(c, 2);
		skip = beginCond(c, op >> 3 & 3, &pending);
		pendAdd(c, 1);
		emitDirectBranch(c, next + (int8_t) in->imm);
		elseCond(c, in, skip, pending);
		break;
	case 0x27: // DAA, by the interpreter's own
		pendAdd(c, 1);
		aBl(e, c->jit->spillRoutine);
		aMovX(e, 0, R_GB);
		callAbs(e, gbJitHelperDaa);
		aBl(e, c->jit->reloadRoutine);
		break;
	case 0x2F: // CPL
		pendAdd(c, 1);
		logic(e, I_EOR, R_A, R_A, 0xFF);
		logic(e, I_ORR, R_F, R_F, 0x60);
		break;
	case 0x37: // SCF
		pendAdd(c, 1);
		logic(e, I_AND, R_F, R_F, 0x80);
		logic(e, I_ORR, R_F, R_F, 0x10);
		break;
	case 0x3F: // CCF: N and H cleared (F's low four bits are always clear)
		pendAdd(c, 1);
		aBfi(e, R_F, ZR, 5, 2);
		logic(e, I_EOR, R_F, R_F, 0x10);
		break;
	case 0xC0:
	case 0xC8:
	case 0xD0:
	case 0xD8: // RET cc
		pendAdd(c, 2);
		skip = beginCond(c, op >> 3 & 3, &pending);
		emitPop(c, in);
		pendAdd(c, 1);
		emitIndirect(c);
		elseCond(c, in, skip, pending);
		break;
	case 0xC9: // RET
		pendAdd(c, 1);
		emitPop(c, in);
		pendAdd(c, 1);
		emitIndirect(c);
		break;
	case 0xD9: { // RETI: a return with IME on, as the interpreter's; an interrupt already waiting is
		// taken by the run loop (attention). The PC is in w0.
		pendAdd(c, 1);
		emitPop(c, in);
		pendAdd(c, 1);
		flushPending(c);
		aMovImm(e, 1, 1);
		aStrb(e, 1, R_GB, OFF(cpu.ime));
		aLdrb(e, 2, R_GB, OFF(ie));
		aLdrb(e, 3, R_GB, OFF(ifl));
		aDp(e, A_AND, 2, 2, 3, S_LSL, 0);
		aAndBits(e, 2, 2, 0, 5);
		uint8_t* waiting = aCbnz(e, 2, NULL);
		aB(e, c->jit->dispatchPc);
		patchHere(e, waiting);
		aAddImmX(e, 3, R_GB, OFF(attention));
		aStrb(e, 1, 3, 0);
		aB(e, c->jit->lookupMiss);
		break;
	}
	case 0xC1:
	case 0xD1:
	case 0xE1: // POP rr
		pendAdd(c, 1);
		emitPop(c, in);
		setPair(c, op >> 4 & 3, 0);
		break;
	case 0xF1: // POP AF
		pendAdd(c, 1);
		emitPop(c, in);
		aUbfx(e, R_A, 0, 8, 8);
		logic(e, I_AND, R_F, 0, 0xF0);
		break;
	case 0xC5:
	case 0xD5:
	case 0xE5: // PUSH rr
		pendAdd(c, 2);
		getPair(c, 1, op >> 4 & 3);
		emitPush(c, in);
		break;
	case 0xF5: // PUSH AF
		pendAdd(c, 2);
		aDp(e, A_ORR, 1, R_F, R_A, S_LSL, 8);
		emitPush(c, in);
		break;
	case 0xC2:
	case 0xCA:
	case 0xD2:
	case 0xDA: // JP cc,nn
		pendAdd(c, 3);
		skip = beginCond(c, op >> 3 & 3, &pending);
		pendAdd(c, 1);
		emitDirectBranch(c, in->imm);
		elseCond(c, in, skip, pending);
		break;
	case 0xC3: // JP nn
		pendAdd(c, 4);
		emitDirectBranch(c, in->imm);
		break;
	case 0xE9: // JP HL
		pendAdd(c, 1);
		getPair(c, 0, 2);
		emitIndirect(c);
		break;
	case 0xC4:
	case 0xCC:
	case 0xD4:
	case 0xDC: // CALL cc,nn
		pendAdd(c, 3);
		skip = beginCond(c, op >> 3 & 3, &pending);
		pendAdd(c, 1);
		aMovImm(e, 1, next);
		emitPush(c, in);
		emitDirectBranch(c, in->imm);
		elseCond(c, in, skip, pending);
		break;
	case 0xCD: // CALL nn
		pendAdd(c, 4);
		aMovImm(e, 1, next);
		emitPush(c, in);
		emitDirectBranch(c, in->imm);
		break;
	case 0xC7:
	case 0xCF:
	case 0xD7:
	case 0xDF:
	case 0xE7:
	case 0xEF:
	case 0xF7:
	case 0xFF: // RST
		pendAdd(c, 2);
		aMovImm(e, 1, next);
		emitPush(c, in);
		emitDirectBranch(c, op & 0x38);
		break;
	case 0xC6:
	case 0xCE:
	case 0xD6:
	case 0xDE:
	case 0xE6:
	case 0xEE:
	case 0xF6:
	case 0xFE: // ALU A,n
		pendAdd(c, 2);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aLdrb(e, 1, 3, 0);
		} else {
			aMovImm(e, 1, in->imm);
		}
		emitAlu(c, op >> 3 & 7);
		break;
	case 0xCB: {
		int r = in->cb & 7;
		pendAdd(c, 2);
		if (r != 6) {
			emitPrefixed(c, in->cb, guest8[r]);
			break;
		}
		getPair(c, 0, 2);
		emitRead(c, in);
		pendAdd(c, 1);
		aMov(e, 1, 0);
		emitPrefixed(c, in->cb, 1);
		if (in->cb >> 6 != 1) {
			getPair(c, 0, 2);
			emitWrite(c, in);
			pendAdd(c, 1);
		}
		break;
	}
	case 0xE0: // LDH (n),A
		pendAdd(c, 2);
		if (in->patchable) {
			aMov(e, 1, R_A);
			operandAddress(c, in, 0);
			highOperand(c);
			emitWrite(c, in);
		} else if (hramAccess(in)) {
			// A byte compiled code was made from goes to gbWrite, as in the memory routine.
			flushPending(c);
			aLdrX(e, 3, R_TAIL, TAIL(jitCode));
			aAddImmX(e, 3, 3, GB_SIZE_WRAM);
			aLdrb(e, 3, 3, in->imm - 0x80);
			uint8_t* marked = aCbnz(e, 3, NULL);
			aStrb(e, R_A, R_HRAM, in->imm - 0x80);
			uint8_t* done = aB(e, NULL);
			patchHere(e, marked);
			aMov(e, 1, R_A);
			aMovImm(e, 0, 0xFF00 | in->imm);
			callMem(c, in, c->jit->slowRoutines[MEM_WRITE]);
			patchHere(e, done);
		} else {
			aMov(e, 1, R_A);
			aMovImm(e, 0, 0xFF00 | in->imm);
			callMem(c, in, c->jit->slowRoutines[MEM_WRITE]);
		}
		pendAdd(c, 1);
		break;
	case 0xF0: // LDH A,(n)
		pendAdd(c, 2);
		if (in->patchable) {
			operandAddress(c, in, 0);
			highOperand(c);
			emitRead(c, in);
			aMov(e, R_A, 0);
		} else if (hramAccess(in)) {
			aLdrb(e, R_A, R_HRAM, in->imm - 0x80);
		} else if ((in->imm == 0x41 || in->imm == 0x44) && c->gb->cart.mapper != GB_MEGADUCK) {
			callMem(c, in, in->imm == 0x41 ? c->jit->statRoutine : c->jit->lyRoutine);
			aMov(e, R_A, 0);
		} else {
			aMovImm(e, 0, 0xFF00 | in->imm);
			callMem(c, in, c->jit->slowRoutines[MEM_READ]);
			aMov(e, R_A, 0);
		}
		pendAdd(c, 1);
		break;
	case 0xE2: // LD (C),A
		pendAdd(c, 1);
		aMov(e, 1, R_A);
		highAddress(c);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0xF2: // LD A,(C)
		pendAdd(c, 1);
		highAddress(c);
		emitRead(c, in);
		aMov(e, R_A, 0);
		pendAdd(c, 1);
		break;
	case 0xEA: // LD (nn),A
		pendAdd(c, 3);
		aMov(e, 1, R_A);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aLdrh(e, 0, 3, 0);
		} else {
			aMovImm(e, 0, in->imm);
		}
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0xFA: // LD A,(nn)
		pendAdd(c, 3);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aLdrh(e, 0, 3, 0);
		} else {
			aMovImm(e, 0, in->imm);
		}
		emitRead(c, in);
		aMov(e, R_A, 0);
		pendAdd(c, 1);
		break;
	case 0xE8: // ADD SP,e
		pendAdd(c, 2);
		emitSpOffset(c, in->imm);
		aMov(e, R_SP, 0);
		pendAdd(c, 2);
		break;
	case 0xF8: // LD HL,SP+e
		pendAdd(c, 2);
		emitSpOffset(c, in->imm);
		setPair(c, 2, 0);
		pendAdd(c, 1);
		break;
	case 0xF9: // LD SP,HL
		pendAdd(c, 2);
		getPair(c, R_SP, 2);
		break;
	case 0xFB: { // EI, with what comes before the instruction after it (gbJitHelperEi)
		const struct Inst* after = &c->insts[c->cur + 1];
		pendAdd(c, 1);
		flushPending(c);
		aBl(e, c->jit->spillRoutine);
		aMovX(e, 0, R_GB);
		aMovImm(e, 1, instCycles(after) * c->M);
		callAbs(e, gbJitHelperEi);
		aBl(e, c->jit->reloadRoutine);
		skip = aCbz(e, 0, NULL);
		aMovImm(e, 0, after->address);
		aStr(e, 0, R_TAIL, TAIL(exitPc));
		aMovImm(e, 0, EXIT_LOOKUP);
		aStr(e, 0, R_TAIL, TAIL(exitReason));
		aB(e, c->jit->exitRoutine);
		patchHere(e, skip);
		break;
	}
	case 0xF3: // DI
		pendAdd(c, 1);
		aStrb(e, ZR, R_GB, OFF(cpu.ime));
		aStrb(e, ZR, R_GB, OFF(cpu.imePending));
		break;
	default:
		// (jit.c ends a block before anything else.)
		abort();
	}
}

// An instruction the game keeps rewriting: runs the code for the form it holds now, or leaves to
// compile a new form (arqGBA's emitPoly). Forms of other lengths each go on at their own next
// instruction; otherwise they meet again after it.
static void emitPoly(struct Compiler* c, const struct Inst* in) {
	struct Emitter* e = &c->e;
	const struct Poly* poly = in->poly;
	flushPending(c);
	operandAddress(c, in, 1);
	aLdr(e, 2, 3, 0);
	uint8_t* to[MAX_FORMS];
	for (int i = 0; i < poly->count; ++i) {
		aMovImm(e, 4, poly->masks[i]);
		aDp(e, A_AND, 5, 2, 4, S_LSL, 0);
		aMovImm(e, 4, poly->ops[i] & poly->masks[i]);
		aDp(e, A_SUBS, ZR, 5, 4, S_LSL, 0);
		to[i] = aBcond(e, C_EQ, NULL);
	}
	emitLinkTo(c, (c->block->key & ~0xFFFFu) | in->address);
	c->links[c->linkCount - 1].formMiss = true;
	uint8_t* join[MAX_FORMS];
	int joins = 0;
	for (int i = 0; i < poly->count; ++i) {
		const struct Inst* form = &poly->forms[i];
		patchHere(e, to[i]);
		resetPending(c);
		if (jitStepOnly(form)) {
			aMovImm(e, 0, in->address);
			aStr(e, 0, R_TAIL, TAIL(exitPc));
			aMovImm(e, 0, EXIT_STEP);
			aStr(e, 0, R_TAIL, TAIL(exitReason));
			aB(e, c->jit->exitRoutine);
			continue;
		}
		emitBody(c, form);
		if (isTerminator(form)) {
			continue;
		}
		if (!poly->sameLength) {
			emitDirectBranch(c, form->address + form->length);
			continue;
		}
		flushPending(c);
		join[joins++] = aB(e, NULL);
	}
	for (int i = 0; i < joins; ++i) {
		patchHere(e, join[i]);
	}
	resetPending(c);
}

static void emitInst(struct Compiler* c, int index) {
	const struct Inst* in = &c->insts[index];
	c->cur = index;
	if (c->careful) {
		// Enters here between instructions, with nothing pending.
		c->block->entries[index] = c->e.p;
		emitCheck(c, index, 0);
		c->stubs[c->stubCount - 1].resume = c->e.p;
	} else if (c->checkpoint[index]) {
		emitCheck(c, index, ahead(c, index));
	}
	if (in->poly) {
		emitPoly(c, in);
		if (c->careful) {
			flushPending(c);
		}
		return;
	}
	int const before = c->pending;
	emitBody(c, in);
	if (!isTerminator(in) && c->pending - before != instCycles(in) * c->M && !accessesMemory(in) && in->op != 0xFB) {
		// (An instruction that calls a memory routine, or EI's helper, adds its dots before the call.)
		fprintf(stderr, "gb jit: %02X counted %d dots, not %d\n", in->op, c->pending - before, instCycles(in) * c->M);
		abort();
	}
	if (c->careful) {
		flushPending(c);
	}
}

// At a waiting loop's start: when the last time round came back the same way, with no event run, the
// same limit and no DMA, the times round that end before the limit are skipped at once. For a loop
// reading STAT or LY, only those that end before the PPU's next step, if it didn't step last time
// round. As arqGBA's emitIdleSkip.
static void emitIdleSkip(struct Compiler* c) {
	struct Emitter* e = &c->e;
	uint8_t* again[48];
	int count = 0;
	aLdr(e, 2, R_TAIL, TAIL(idleMark));
	aMovImm(e, 3, c->block->key);
	aDp(e, A_SUBS, ZR, 2, 3, S_LSL, 0);
	again[count++] = aBcond(e, C_NE, NULL);
	aLdr(e, 2, R_TAIL, TAIL(eventRuns));
	aLdr(e, 3, R_TAIL, TAIL(idleRuns));
	aDp(e, A_SUBS, ZR, 2, 3, S_LSL, 0);
	again[count++] = aBcond(e, C_NE, NULL);
	aLdr(e, 2, R_TAIL, TAIL(jitLimit));
	aLdr(e, 3, R_TAIL, TAIL(idleNext));
	aDp(e, A_SUBS, ZR, 2, 3, S_LSL, 0);
	again[count++] = aBcond(e, C_NE, NULL);
	aLdrb(e, 2, R_GB, OFF(dma.active));
	again[count++] = aCbnz(e, 2, NULL);
	// w4 = one time round, w5 = the dots before the limit minus one.
	aLdr(e, 2, R_TAIL, TAIL(idleCycles));
	aDp(e, A_SUBS, 4, R_CYC, 2, S_LSL, 0);
	again[count++] = aBcond(e, C_LE, NULL);
	aMvn(e, 5, R_CYC);
	for (int i = 0; i < c->idleLoadCount; ++i) {
		const struct IdleLoad* load = &c->idleLoads[i];
		uint8_t* ram[3];
		int rams = 0;
		if (load->base != IDLE_FIXED) {
			switch (load->base) {
			case IDLE_BC:
				aDp(e, A_ORR, 3, guest8[1], guest8[0], S_LSL, 8);
				break;
			case IDLE_DE:
				aDp(e, A_ORR, 3, guest8[3], guest8[2], S_LSL, 8);
				break;
			case IDLE_HL:
				aDp(e, A_ORR, 3, guest8[5], guest8[4], S_LSL, 8);
				break;
			default:
				aMovImm(e, 3, 0xFF00);
				aDp(e, A_ORR, 3, 3, guest8[1], S_LSL, 0);
				break;
			}
			aMovImm(e, 6, 0xC000);
			aDp(e, A_SUBS, ZR, 3, 6, S_LSL, 0);
			uint8_t* low = aBcond(e, C_LO, NULL);
			aMovImm(e, 6, 0xE000);
			aDp(e, A_SUBS, ZR, 3, 6, S_LSL, 0);
			ram[rams++] = aBcond(e, C_LO, NULL);
			aMovImm(e, 6, 0xFF80);
			aDp(e, A_SUBS, ZR, 3, 6, S_LSL, 0);
			uint8_t* io = aBcond(e, C_LO, NULL);
			aMovImm(e, 6, 0xFFFF);
			aDp(e, A_SUBS, ZR, 3, 6, S_LSL, 0);
			ram[rams++] = aBcond(e, C_LO, NULL);
			patchHere(e, low);
			again[count++] = aB(e, NULL);
			patchHere(e, io);
			aMovImm(e, 6, 0xFF41);
			aDp(e, A_SUBS, ZR, 3, 6, S_LSL, 0);
			uint8_t* stat = aBcond(e, C_EQ, NULL);
			aMovImm(e, 6, 0xFF44);
			aDp(e, A_SUBS, ZR, 3, 6, S_LSL, 0);
			again[count++] = aBcond(e, C_NE, NULL);
			patchHere(e, stat);
		}
		aLdr(e, 3, R_GB, OFF(ppu.nextAt));
		aLdr(e, 2, R_TAIL, TAIL(idleStable));
		aDp(e, A_SUBS, ZR, 3, 2, S_LSL, 0);
		again[count++] = aBcond(e, C_NE, NULL);
		aLdrb(e, 2, R_GB, OFF(ppu.lcdc));
		ram[rams++] = aTbz(e, 2, 7, NULL);
		aLdr(e, 2, R_TAIL, TAIL(jitLimit));
		aDp(e, A_SUB, 3, 3, 2, S_LSL, 0);
		aDp(e, A_SUB, 3, 3, R_CYC, S_LSL, 0);
		aDpImm(e, A_SUB_IMM, 3, 3, 1);
		aDp(e, A_SUBS, ZR, 3, 5, S_LSL, 0);
		uint8_t* later = aBcond(e, C_GE, NULL);
		aMov(e, 5, 3);
		patchHere(e, later);
		for (int r = 0; r < rams; ++r) {
			patchHere(e, ram[r]);
		}
	}
	aDpImm(e, A_SUBS_IMM, ZR, 5, 0);
	again[count++] = aBcond(e, C_MI, NULL);
	aUdiv(e, 2, 5, 4);
	aMadd(e, 2, 2, 4, ZR);
	aDp(e, A_ADD, R_CYC, R_CYC, 2, S_LSL, 0);
	for (int i = 0; i < count; ++i) {
		patchHere(e, again[i]);
	}
	aStr(e, ZR, R_TAIL, TAIL(idleMark));
	aStr(e, R_CYC, R_TAIL, TAIL(idleCycles));
	aLdr(e, 2, R_TAIL, TAIL(eventRuns));
	aStr(e, 2, R_TAIL, TAIL(idleRuns));
	aLdr(e, 2, R_TAIL, TAIL(jitLimit));
	aStr(e, 2, R_TAIL, TAIL(idleNext));
	if (c->idleLoadCount) {
		aLdr(e, 2, R_GB, OFF(ppu.nextAt));
		aStr(e, 2, R_TAIL, TAIL(idleStable));
	}
}

// An idle loop's head (gbJitIsIdleHead): once events have run since the run loop last looked at it,
// it leaves for the run loop to look again. As arqGBA's emitIdleHead.
static void emitIdleHead(struct Compiler* c) {
	struct Emitter* e = &c->e;
	aLdr(e, 2, R_TAIL, TAIL(eventRuns));
	aLdr(e, 3, R_TAIL, TAIL(idleHeadRuns));
	aDp(e, A_SUBS, ZR, 2, 3, S_LSL, 0);
	uint8_t* same = aBcond(e, C_EQ, NULL);
	aMovImm(e, 0, c->insts[0].address);
	aStr(e, 0, R_TAIL, TAIL(exitPc));
	aMovImm(e, 0, EXIT_LOOKUP);
	aStr(e, 0, R_TAIL, TAIL(exitReason));
	aB(e, c->jit->exitRoutine);
	patchHere(e, same);
}

static bool compileInStretch(struct Jit* jit, struct Block* block, struct Inst* insts, int count) {
	struct Compiler c = {
		.jit = jit,
		.gb = jit->gb,
		.block = block,
		.insts = insts,
		.count = count,
		.M = keyFast(block->key) ? 2 : 4,
		.careful = block->careful,
	};
	if (block->careful) {
		c.e = (struct Emitter) { .start = jit->coldNext, .p = jit->coldNext, .end = jit->coldEnd };
	} else {
		c.e = (struct Emitter) { .start = jit->codeNext, .p = jit->codeNext, .end = jit->hotEnd };
	}
	resetPending(&c);
	analyze(&c);
	c.idleExit = idleExit(&c);

	block->entry = c.e.p;
	if (block->idleHead) {
		emitIdleHead(&c);
	}
	if (c.idleExit) {
		emitIdleSkip(&c);
	}
	for (int i = 0; i < count; ++i) {
		emitInst(&c, i);
	}
	const struct Inst* last = &insts[count - 1];
	// A rewritten instruction's other forms go on past the one it held when compiled, unless each
	// went on by itself.
	if ((!isTerminator(last) || last->poly) && !(last->poly && !last->poly->sameLength)) {
		// The block ended before an instruction that is the interpreter's, at the end of the ROM's
		// 4 KiB, or at its longest.
		uint16_t next = last->address + last->length;
		struct Inst after;
		uint32_t key = gbJitLinkKey(jit, block, next);
		bool step = false;
		if (key != ~0u && (next & 0xFFF)) {
			decodeInst(&after, next, gbJitCodeAt(jit->gb, key));
			step = jitStepOnly(&after);
		}
		if (step) {
			flushPending(&c);
			aMovImm(&c.e, 0, next);
			aStr(&c.e, 0, R_TAIL, TAIL(exitPc));
			aMovImm(&c.e, 0, EXIT_STEP);
			aStr(&c.e, 0, R_TAIL, TAIL(exitReason));
			aB(&c.e, jit->exitRoutine);
		} else {
			emitDirectBranch(&c, next);
		}
	}

	// Cold code: the checks' ways out, and unlinked branches.
	struct Emitter* e = &c.e;
	uint8_t* bodyEnd = e->p;
	if (e->p > e->end) {
		abandon(&c);
		return false;
	}
	if (!c.careful) {
		e->p = jit->coldNext;
		e->end = jit->coldEnd;
	}
	uint8_t* cold = e->p;
	block->cold = c.careful ? block->entry : cold;
	for (int i = 0; i < c.stubCount; ++i) {
		struct Stub* stub = &c.stubs[i];
		patchHere(e, stub->site);
		if (stub->pending) {
			aDpImm(e, A_ADD_IMM, R_CYC, R_CYC, stub->pending);
		}
		if (!block->careful) {
			// Continues in the careful copy from the same instruction, once there is one.
			struct Link* link = &c.links[c.linkCount];
			c.linkSites[c.linkCount++] = aB(e, NULL);
			*link = (struct Link) { .targetKey = block->key + (uint32_t) (stub->pc - block->pc), .careful = true, .index = stub->index, .from = block };
			continue;
		}
		// What comes before an instruction runs (events, an interrupt taken), and the copy goes on if
		// the CPU is still to run this instruction.
		aBl(e, jit->spillRoutine);
		aMovX(e, 0, R_GB);
		aMovImm64(e, 1, (uint64_t) (uintptr_t) block);
		aMovImm(e, 2, stub->pc);
		callAbs(e, gbJitHelperCareful);
		aBl(e, jit->reloadRoutine);
		aCbz(e, 0, stub->resume);
		aDpImm(e, A_SUBS_IMM, ZR, 0, CAREFUL_GOTO);
		uint8_t* leave = aBcond(e, C_NE, NULL);
		aLdrh(e, 0, R_GB, OFF(cpu.pc));
		aB(e, jit->dispatchPc);
		patchHere(e, leave);
		aMovImm(e, 0, EXIT_EXACT);
		aStr(e, 0, R_TAIL, TAIL(exitReason));
		aB(e, jit->exitRoutine);
	}
	block->outCount = c.linkCount;
	block->out = malloc((size_t) (c.linkCount ? c.linkCount : 1) * sizeof(*block->out));
	memcpy(block->out, c.links, (size_t) c.linkCount * sizeof(*block->out));
	for (int i = 0; i < block->outCount; ++i) {
		struct Link* link = &block->out[i];
		link->site = c.linkSites[i];
		link->stub = e->p;
		aMovImm64(e, 0, (uint64_t) (uintptr_t) link);
		aB(e, jit->exitLinkRoutine);
	}
	if (e->p > e->end) {
		abandon(&c);
		return false;
	}
	for (int i = 0; i < block->outCount; ++i) {
		patchBranch(block->out[i].site, block->out[i].stub);
	}
	if (!c.careful) {
		jit->codeNext = bodyEnd;
		flushCode(block->entry, bodyEnd);
	}
	// A careful copy's body is in the cold code, before its stubs.
	flushCode(block->cold, e->p);
	gbJitNameBlock(block, bodyEnd, cold, e->p);
	jit->coldNext = e->p;
	return true;
}

const struct GbJitBackend gbNativeBackend = { backendInit, backendCompile, backendPatchJump, backendReset };

#endif
