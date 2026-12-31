/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "../jit-internal.h"

#if GB_JIT_NATIVE && defined(__arm__)

#include "a32/emit.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

// The recompiler's 32-bit ARM backend, laid out as arqGBA's (its src/cpu/a32/backend.c) and as this
// recompiler's AArch64 one (a64/backend.c), which it follows instruction by instruction where it can.
//
// Register use in generated code:
//   r11  the console            r10  dots counted from the time to stop at (now - jitLimit)
//   r9   the console's fields from rom on (the recompiler's)
//   r8   F, as the SM83 has it  r7   A
//   r4   BC, r5 DE, r6 HL: each pair in one register, high byte in bits 8-15, nothing above
//   r0-r3, r12, lr  scratch; memory routines take an address in r0 and a byte or pushed word in r1,
//   return a byte read or word popped in r0, and keep r4-r11.
// SP stays in the console (cpu.sp), as arqGBA's backend keeps the guest registers it has no host
// register for: there are too few for it with the rest.
// A field of the console is reached from r11 near its start (the CPU, the time, the PPU's), from r9
// near the recompiler's fields, and through r12 otherwise (high RAM, work RAM).

#define OFF(field) ((int32_t) offsetof(struct GB, field))

enum {
	R_BC = R4,
	R_DE = R5,
	R_HL = R6,
	R_A = R7,
	R_F = R8,
	R_TAIL = R9,
	R_CYC = R10,
	R_GB = R11,
};

// BC, DE and HL.
static const int pairReg[3] = { R_BC, R_DE, R_HL };

_Static_assert(offsetof(struct LookupEntry, entry) == 8 && sizeof(struct LookupEntry) == 12, "dispatch's table layout");
_Static_assert(offsetof(struct GB, cpu.c) == offsetof(struct GB, cpu.b) + 1 && offsetof(struct GB, cpu.d) == offsetof(struct GB, cpu.b) + 2 &&
                   offsetof(struct GB, cpu.e) == offsetof(struct GB, cpu.b) + 3 && offsetof(struct GB, cpu.h) == offsetof(struct GB, cpu.b) + 4 &&
                   offsetof(struct GB, cpu.l) == offsetof(struct GB, cpu.b) + 5,
               "the pairs are stored high byte first");

// Tells the host about code that was written or changed; otherwise it may run what was there
// before.
static void flushCode(void* start, void* end) {
	__builtin___clear_cache((char*) start, (char*) end);
}

// Points the branch at site somewhere else. This is how blocks are linked.
static void backendPatchJump(uint8_t* site, const void* target) {
	patchBranch(site, target);
	flushCode(site, site + 4);
}

// Calls a C function anywhere in the address space.
static void callAbs(struct Emitter* e, const void* fn) {
	aMovI(e, R12, (uint32_t) (uintptr_t) fn);
	aBlx(e, R12);
}

static void aRet(struct Emitter* e) {
	aBx(e, LR);
}

// REV16: the two bytes of each halfword swapped, which turns a pair as the console stores it (high
// byte first) into one as a register holds it, and back.
static void aRev16(struct Emitter* e, int rd, int rm) {
	emit32(e, cond(C_AL) | 0x06BF0FB0 | field(rd, 4) << 12 | field(rm, 4));
}

static void opI(struct Emitter* e, int op, int rd, int rn, uint32_t value) {
	aDpI(e, C_AL, op, false, rd, rn, value);
}

static void opR(struct Emitter* e, int op, int rd, int rn, int rm, int type, int amount) {
	aDpR(e, C_AL, op, false, rd, rn, rm, type, amount);
}

static void lsrI(struct Emitter* e, int rd, int rm, int amount) {
	aDpR(e, C_AL, D_MOV, false, rd, 0, rm, S_LSR, amount);
}

static void lslI(struct Emitter* e, int rd, int rm, int amount) {
	aDpR(e, C_AL, D_MOV, false, rd, 0, rm, S_LSL, amount);
}

static void cmpR(struct Emitter* e, int rn, int rm) {
	aDpR(e, C_AL, D_CMP, true, 0, rn, rm, S_LSL, 0);
}

// Compares rn with any constant, through r12 when it doesn't encode.
static void cmpI(struct Emitter* e, int rn, uint32_t value) {
	if (immEncode(value) >= 0) {
		aDpI(e, C_AL, D_CMP, true, 0, rn, value);
	} else if (immEncode(-value) >= 0) {
		aDpI(e, C_AL, D_CMN, true, 0, rn, -value);
	} else {
		aMovI(e, R12, value);
		cmpR(e, rn, R12);
	}
}

static void tstI(struct Emitter* e, int rn, uint32_t value) {
	aDpI(e, C_AL, D_TST, true, 0, rn, value);
}

// Loads or stores a field of the console of 1, 2 or 4 bytes (see the top); a far one goes through
// r12.
static void fieldAccess(struct Emitter* e, bool load, int size, int rt, int32_t offset) {
	int32_t const reach = size == 2 ? 256 : 4096;
	int32_t const tail = offset - OFF(rom);
	int base = R_GB;
	int32_t at = offset;
	if (offset >= reach) {
		if (tail > -reach && tail < reach) {
			base = R_TAIL;
			at = tail;
		} else {
			aMovI(e, R12, (uint32_t) offset);
			if (size == 2) {
				aMemHR(e, load, H_HALF, rt, R_GB, R12);
			} else {
				aMemR(e, load, size == 1, rt, R_GB, R12, 0);
			}
			return;
		}
	}
	if (size == 2) {
		aMemH(e, load, H_HALF, rt, base, at);
	} else {
		aMem(e, C_AL, load, size == 1, rt, base, at);
	}
}

static void ldrF(struct Emitter* e, int rt, int32_t offset) {
	fieldAccess(e, true, 4, rt, offset);
}

static void strF(struct Emitter* e, int rt, int32_t offset) {
	fieldAccess(e, false, 4, rt, offset);
}

static void ldrhF(struct Emitter* e, int rt, int32_t offset) {
	fieldAccess(e, true, 2, rt, offset);
}

static void strhF(struct Emitter* e, int rt, int32_t offset) {
	fieldAccess(e, false, 2, rt, offset);
}

static void ldrbF(struct Emitter* e, int rt, int32_t offset) {
	fieldAccess(e, true, 1, rt, offset);
}

static void strbF(struct Emitter* e, int rt, int32_t offset) {
	fieldAccess(e, false, 1, rt, offset);
}

// rd = where a field of the recompiler's is, from r9.
static void tailAddress(struct Emitter* e, int rd, int32_t offset) {
	aAddI(e, rd, R_TAIL, offset - OFF(rom), R12);
}

// Shared routines.

// The routine that stores the registers held in host registers, and the time, to the console.
// Keeps r0-r3.
static void emitSpill(struct Emitter* e) {
	strbF(e, R_A, OFF(cpu.a));
	strbF(e, R_F, OFF(cpu.f));
	for (int rr = 0; rr < 3; ++rr) {
		aRev16(e, R12, pairReg[rr]);
		strhF(e, R12, OFF(cpu.b) + 2 * rr);
	}
	ldrF(e, R12, OFF(jitLimit));
	opR(e, D_ADD, R12, R12, R_CYC, S_LSL, 0);
	strF(e, R12, OFF(now));
	aRet(e);
}

// The other way; also points r9 where it goes. Keeps r0-r3.
static void emitReload(struct Emitter* e) {
	aMovI(e, R12, (uint32_t) OFF(rom));
	opR(e, D_ADD, R_TAIL, R_GB, R12, S_LSL, 0);
	ldrbF(e, R_A, OFF(cpu.a));
	ldrbF(e, R_F, OFF(cpu.f));
	for (int rr = 0; rr < 3; ++rr) {
		ldrhF(e, pairReg[rr], OFF(cpu.b) + 2 * rr);
		aRev16(e, pairReg[rr], pairReg[rr]);
	}
	ldrF(e, R_CYC, OFF(now));
	ldrF(e, R12, OFF(jitLimit));
	opR(e, D_SUB, R_CYC, R_CYC, R12, S_LSL, 0);
	aRet(e);
}

// The routine C calls to run compiled code: saves the host's registers (ten, keeping the stack's
// 8-byte alignment), loads the console's, and jumps to the given block.
static void emitEnter(struct Jit* jit, struct Emitter* e) {
	aPush(e, 0x4FF8);
	aMov(e, R_GB, R0);
	aBl(e, jit->reloadRoutine);
	aMov(e, R2, SP);
	strF(e, R2, OFF(hostStack));
	aBx(e, R1);
}

// The way back out: stores the console's registers, restores the host's, and returns the reason.
static void emitExit(struct Jit* jit, struct Emitter* e) {
	ldrF(e, R2, OFF(hostStack));
	aMov(e, SP, R2);
	aBl(e, jit->spillRoutine);
	ldrF(e, R0, OFF(exitReason));
	aPop(e, 0x4FF8);
	aRet(e);
}

// The shared tail of the exit stubs of unlinked branches; r0 holds the link.
static void emitExitLink(struct Jit* jit, struct Emitter* e) {
	aLdr(e, R1, R0, offsetof(struct Link, targetKey));
	strF(e, R1, OFF(exitPc));
	strF(e, R0, OFF(exitLink));
	aMovI(e, R1, EXIT_LINK);
	strF(e, R1, OFF(exitReason));
	aB(e, C_AL, jit->exitRoutine);
}

// Goes on at the PC in r0: works out the key of the block there as memory is mapped now (its 4 KiB's
// part from gb->jitPageKey, and the speed), looks it up and jumps to it. Anything not compiled, or not
// in the table, leaves for the run loop.
static void emitDispatchPc(struct Jit* jit, struct Emitter* e) {
	lsrI(e, R1, R0, 12);
	tailAddress(e, R2, OFF(jitPageKey));
	aMemR(e, true, false, R2, R2, R1, 2);
	aDpI(e, C_AL, D_CMN, true, 0, R2, 1);
	uint8_t* outside = aB(e, C_EQ, NULL);
	opR(e, D_ORR, R2, R2, R0, S_LSL, 0);
	ldrbF(e, R3, OFF(mcycle));
	opI(e, D_AND, R3, R3, 2);
	opR(e, D_ORR, R2, R2, R3, S_LSL, 15);
	jit->dispatchKey = e->p;
	opR(e, D_EOR, R3, R2, R2, S_LSR, 13);
	aExtend(e, X_UXTH, R3, R3);
	_Static_assert(LOOKUP_BITS == 16, "the hash is a halfword");
	ldrF(e, R1, OFF(jitLookup));
	opR(e, D_ADD, R1, R1, R3, S_LSL, 3);
	opR(e, D_ADD, R1, R1, R3, S_LSL, 2);
	aLdr(e, R3, R1, 0);
	cmpR(e, R3, R2);
	uint8_t* miss = aB(e, C_NE, NULL);
	aLdr(e, R3, R1, 8);
	aBx(e, R3);
	patchHere(e, outside);
	patchHere(e, miss);
	jit->lookupMiss = e->p;
	strF(e, R0, OFF(exitPc));
	aMovI(e, R1, EXIT_LOOKUP);
	strF(e, R1, OFF(exitReason));
	aB(e, C_AL, jit->exitRoutine);
}

// A memory routine's way out to C: the console's state stored, the access made by one of jit.c's
// gbJitSlow functions (the address or pushed word as its argument), the state loaded again, since
// the access may have changed the time compiled code counts up to. The return address is kept for
// anything that asks for the PC.
static void emitSlowPath(struct Jit* jit, struct Emitter* e, int kind) {
	static void (*const slow[6])(struct GB*, uint32_t) = { gbJitSlowRead, gbJitSlowWrite, gbJitSlowPush, gbJitSlowPop, gbJitSlowReadStep, gbJitSlowStep };
	strF(e, LR, OFF(siteReturn));
	aPush(e, 1 << R2 | 1 << LR);
	if (kind == MEM_WRITE) {
		strbF(e, R1, OFF(jitByte));
	}
	if (kind == MEM_READ || kind == MEM_WRITE || kind == MEM_READ_STEP || kind == MEM_STEP) {
		aMov(e, R1, R0);
	}
	aBl(e, jit->spillRoutine);
	aMov(e, R0, R_GB);
	callAbs(e, slow[kind]);
	aBl(e, jit->reloadRoutine);
	if (kind == MEM_READ || kind == MEM_READ_STEP) {
		ldrbF(e, R0, OFF(jitByte));
	} else if (kind == MEM_POP) {
		ldrhF(e, R0, OFF(jitWord));
	}
	aPop(e, 1 << R2 | 1 << LR);
	aRet(e);
}

// LDH A,(41) and LDH A,(44), STAT and LY, which games read over and over waiting for the PPU: with
// the time short of the next event (gbIoRead would run it) and the LCD off or the time short of the
// PPU's next step, gbPpuRead would find nothing to catch up and give back its fields as they are,
// so they're read here, as it would make them. Otherwise, or with OAM DMA under way, the slow path.
// The byte is left in r0.
static void emitPpuRead(struct Jit* jit, struct Emitter* e, uint8_t reg) {
	ldrbF(e, R2, OFF(dma.active));
	cmpI(e, R2, 0);
	uint8_t* dma = aB(e, C_NE, NULL);
	ldrF(e, R2, OFF(jitLimit));
	opR(e, D_ADD, R2, R2, R_CYC, S_LSL, 0);
	ldrF(e, R3, OFF(nextEvent));
	cmpR(e, R2, R3);
	uint8_t* event = aB(e, C_PL, NULL);
	ldrbF(e, R12, OFF(ppu.lcdc));
	tstI(e, R12, 0x80);
	uint8_t* off = aB(e, C_EQ, NULL);
	ldrF(e, R3, OFF(ppu.nextAt));
	cmpR(e, R2, R3);
	uint8_t* due = aB(e, C_PL, NULL);
	patchHere(e, off);
	if (reg == 0x44) {
		ldrbF(e, R0, OFF(ppu.ly));
	} else {
		ldrbF(e, R0, OFF(ppu.stat));
		opI(e, D_AND, R0, R0, 0x78);
		opI(e, D_ORR, R0, R0, 0x80);
		ldrbF(e, R3, OFF(ppu.coincidence));
		opR(e, D_ORR, R0, R0, R3, S_LSL, 2);
		tstI(e, R12, 0x80);
		uint8_t* dark = aB(e, C_EQ, NULL);
		ldrbF(e, R3, OFF(ppu.mode));
		opR(e, D_ORR, R0, R0, R3, S_LSL, 0);
		patchHere(e, dark);
	}
	aRet(e);
	patchHere(e, dma);
	patchHere(e, event);
	patchHere(e, due);
	aMovI(e, R0, 0xFF00 | reg);
	aB(e, C_AL, jit->slowRoutines[MEM_READ]);
}

// r3 = the address in address's register in high RAM's terms (address - FF80); branches to slow
// unless it is below limit.
static void hramIndex(struct Emitter* e, int address, unsigned limit, uint8_t** slow, int* slowCount) {
	opI(e, D_SUB, R3, address, 0xFF00);
	opI(e, D_SUB, R3, R3, 0x80);
	cmpI(e, R3, limit);
	slow[(*slowCount)++] = aB(e, C_HS, NULL);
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
		lsrI(e, R2, R0, 12);
		if (write) {
			// A byte compiled code was made from goes to gbWrite, which takes its blocks away.
			tailAddress(e, R3, OFF(jitCodeMap));
			aMemR(e, true, false, R3, R3, R2, 2);
		}
		tailAddress(e, R12, write ? OFF(jitWriteMap) : OFF(readMap));
		aMemR(e, true, false, R2, R12, R2, 2);
		cmpI(e, R2, 0);
		uint8_t* noPage = aB(e, C_EQ, NULL);
		aUbfx(e, R12, R0, 0, 12);
		if (write) {
			aMemR(e, true, true, R3, R3, R12, 0);
			cmpI(e, R3, 0);
			slow[slowCount++] = aB(e, C_NE, NULL);
		}
		aMemR(e, !write, true, write ? R1 : R0, R2, R12, 0);
		aRet(e);
		patchHere(e, noPage);
		hramIndex(e, R0, 0x7F, slow, &slowCount);
		if (write) {
			// High RAM's marks follow work RAM's.
			ldrF(e, R2, OFF(jitCode));
			aAddI(e, R2, R2, GB_SIZE_WRAM, R12);
			aMemR(e, true, true, R2, R2, R3, 0);
			cmpI(e, R2, 0);
			slow[slowCount++] = aB(e, C_NE, NULL);
		}
		aMovI(e, R12, (uint32_t) OFF(hram));
		opR(e, D_ADD, R3, R3, R12, S_LSL, 0);
		aMemR(e, !write, true, write ? R1 : R0, R_GB, R3, 0);
		aRet(e);
		break;
	}
	case MEM_PUSH:
	case MEM_POP: {
		bool const push = kind == MEM_PUSH;
		// The lower of the two addresses in r2: SP after a push, SP before a pop. A word across the
		// end of a 4 KiB page (and at FFFF) is the slow path's.
		ldrhF(e, R2, OFF(cpu.sp));
		if (push) {
			opI(e, D_SUB, R2, R2, 2);
			aExtend(e, X_UXTH, R2, R2);
		}
		lslI(e, R3, R2, 20);
		aDpI(e, C_AL, D_CMN, true, 0, R3, 0x100000);
		slow[slowCount++] = aB(e, C_EQ, NULL);
		lsrI(e, R3, R2, 12);
		// The page in r0 for a push (whose r0 is free), r12 for a pop.
		int const page = push ? R0 : R12;
		tailAddress(e, R12, push ? OFF(jitWriteMap) : OFF(readMap));
		aMemR(e, true, false, page, R12, R3, 2);
		cmpI(e, page, 0);
		uint8_t* noPage = aB(e, C_EQ, NULL);
		if (push) {
			tailAddress(e, R12, OFF(jitCodeMap));
			aMemR(e, true, false, R12, R12, R3, 2);
		}
		aUbfx(e, R3, R2, 0, 12);
		if (push) {
			aMemHR(e, true, H_HALF, R12, R12, R3);
			cmpI(e, R12, 0);
			slow[slowCount++] = aB(e, C_NE, NULL);
			aMemHR(e, false, H_HALF, R1, R0, R3);
		} else {
			aMemHR(e, true, H_HALF, R0, R12, R3);
			opI(e, D_ADD, R2, R2, 2);
		}
		strhF(e, R2, OFF(cpu.sp));
		aRet(e);
		patchHere(e, noPage);
		hramIndex(e, R2, 0x7E, slow, &slowCount);
		if (push) {
			ldrF(e, R12, OFF(jitCode));
			aAddI(e, R12, R12, GB_SIZE_WRAM, R0);
			aMemHR(e, true, H_HALF, R12, R12, R3);
			cmpI(e, R12, 0);
			slow[slowCount++] = aB(e, C_NE, NULL);
		}
		aMovI(e, R12, (uint32_t) OFF(hram));
		opR(e, D_ADD, R12, R12, R3, S_LSL, 0);
		if (push) {
			aMemHR(e, false, H_HALF, R1, R_GB, R12);
		} else {
			aMemHR(e, true, H_HALF, R0, R_GB, R12);
			opI(e, D_ADD, R2, R2, 2);
		}
		strhF(e, R2, OFF(cpu.sp));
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
	if (end > e.end) {
		return false;
	}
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
	// Dots counted but not yet added to r10.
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

// The whole times round of lap dots that fit in budget, in dots (emitIdleSkip's division: ARMv7
// doesn't always have one).
static uint32_t wholeLaps(uint32_t budget, uint32_t lap) {
	return budget / lap * lap;
}

// Adds the dots counted so far to the cycle counter.
static void flushPending(struct Compiler* c) {
	if (c->pending) {
		aAddI(&c->e, R_CYC, R_CYC, c->pending, R12);
	}
	resetPending(c);
}

static void emitCheck(struct Compiler* c, int index, int ahead) {
	struct Emitter* e = &c->e;
	uint32_t const dots = (uint32_t) (c->pending + ahead);
	if (immEncode(dots) >= 0) {
		aDpI(e, C_AL, D_CMN, true, 0, R_CYC, dots);
	} else {
		aMovI(e, R12, dots);
		aDpR(e, C_AL, D_CMN, true, 0, R_CYC, R12, S_LSL, 0);
	}
	struct Stub* stub = &c->stubs[c->stubCount++];
	stub->site = aB(e, C_GE, NULL);
	stub->pc = c->insts[index].address;
	stub->pending = c->pending;
	stub->index = index;
}

// Jumps to the block with a key. It is emitted as a jump to a stub that leaves for the run loop,
// and is patched to go straight there once the block exists.
static void emitLinkTo(struct Compiler* c, uint32_t key) {
	struct Link* link = &c->links[c->linkCount];
	c->linkSites[c->linkCount++] = aB(&c->e, C_AL, NULL);
	*link = (struct Link) { .targetKey = key, .from = c->block };
}

// Goes on at a PC known when compiling: by a link where the block there is the same one whenever
// this block runs, otherwise looked up as it runs. The dots counted are added first.
static void emitDirectBranch(struct Compiler* c, uint16_t target) {
	flushPending(c);
	if (c->idleExit && c->cur == c->count - 1 && target == c->idleExit) {
		aMovI(&c->e, R2, c->block->key);
		strF(&c->e, R2, OFF(idleMark));
	}
	uint32_t key = gbJitLinkKey(c->jit, c->block, target);
	if (key != ~0u) {
		emitLinkTo(c, key);
		return;
	}
	aMovI(&c->e, R0, target);
	aB(&c->e, C_AL, c->jit->dispatchPc);
}

// Goes on at the PC in r0.
static void emitIndirect(struct Compiler* c) {
	flushPending(c);
	aB(&c->e, C_AL, c->jit->dispatchPc);
}

// Flags.

static uint8_t live(const struct Compiler* c) {
	return c->liveAfter[c->cur];
}

// F from r2 holding C in bit 0, H in bit 1, and the host's Z from a zero result's test: Z, then N.
static void setFlags(struct Compiler* c, bool n) {
	struct Emitter* e = &c->e;
	aDpI(e, C_EQ, D_ORR, false, R2, R2, 8);
	if (n) {
		opI(e, D_ORR, R2, R2, 4);
	}
	lslI(e, R_F, R2, 4);
}

// Jumps when the condition (NZ, Z, NC, C) holds, or with negate when it doesn't.
static uint8_t* emitCondJump(struct Compiler* c, int cc, bool negate) {
	unsigned const bit = cc & 2 ? 4 : 7;
	bool const set = (cc & 1) != negate;
	tstI(&c->e, R_F, 1u << bit);
	return aB(&c->e, set ? C_NE : C_EQ, NULL);
}

// Registers.

// One of the SM83's B, C, D, E, H, L and A (not (HL)) to rd, as a byte.
static void getReg8(struct Compiler* c, int rd, int r) {
	if (r == 7) {
		aMov(&c->e, rd, R_A);
	} else if (!(r & 1)) {
		lsrI(&c->e, rd, pairReg[r >> 1], 8);
	} else {
		opI(&c->e, D_AND, rd, pairReg[r >> 1], 0xFF);
	}
}

// rs's low byte to one of them; A takes rs whole, which must be a byte.
static void setReg8(struct Compiler* c, int r, int rs) {
	if (r == 7) {
		aMov(&c->e, R_A, rs);
	} else {
		aBfi(&c->e, pairReg[r >> 1], rs, r & 1 ? 0 : 8, 8);
	}
}

// A register pair (BC, DE, HL, SP) to rd.
static void getPair(struct Compiler* c, int rd, int rr) {
	if (rr == 3) {
		ldrhF(&c->e, rd, OFF(cpu.sp));
	} else {
		aMov(&c->e, rd, pairReg[rr]);
	}
}

// rn's low 16 bits to a register pair.
static void setPair(struct Compiler* c, int rr, int rn) {
	if (rr == 3) {
		strhF(&c->e, rn, OFF(cpu.sp));
	} else {
		aExtend(&c->e, X_UXTH, pairReg[rr], rn);
	}
}

// Memory.

// Calls a memory routine with the dots counted so far added, so that an access that goes to C sees
// the time it is made at, and notes where the call came from.
static void callMem(struct Compiler* c, const struct Inst* in, uint8_t* routine) {
	flushPending(c);
	aBl(&c->e, routine);
	gbJitRecordSite(c->jit, c->e.p, in->address + in->length);
}

// Reads the byte at the address in r0 to r0.
static void emitRead(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_READ]);
}

// Writes r1 to the address in r0.
static void emitWrite(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_WRITE]);
}

// FF00 plus C, to r0.
static void highAddress(struct Compiler* c) {
	opI(&c->e, D_AND, R0, R_BC, 0xFF);
	opI(&c->e, D_ORR, R0, R0, 0xFF00);
}

// Instructions.

// The eight ALU operations on A with the value in r1.
static void emitAlu(struct Compiler* c, int op) {
	struct Emitter* e = &c->e;
	bool const flags = live(c) & F_ALL;
	switch (op) {
	case 0: // ADD
	case 1: // ADC
	case 2: // SUB
	case 3: // SBC
	case 7: // CP
		opR(e, op < 2 ? D_ADD : D_SUB, R0, R_A, R1, S_LSL, 0);
		if (op == 1 || op == 3) {
			aUbfx(e, R2, R_F, 4, 1);
			opR(e, op == 1 ? D_ADD : D_SUB, R0, R0, R2, S_LSL, 0);
		}
		if (flags) {
			// H from bit 4 of A ^ value ^ result, C from bit 8.
			opR(e, D_EOR, R3, R_A, R1, S_LSL, 0);
			opR(e, D_EOR, R3, R3, R0, S_LSL, 0);
			aUbfx(e, R3, R3, 4, 1);
			aUbfx(e, R2, R0, 8, 1);
			opR(e, D_ORR, R2, R2, R3, S_LSL, 1);
			tstI(e, R0, 0xFF);
			setFlags(c, op >= 2);
		}
		if (op != 7) {
			opI(e, D_AND, R_A, R0, 0xFF);
		}
		break;
	case 4: // AND
	case 5: // XOR
	case 6: // OR
		opR(e, op == 4 ? D_AND : op == 5 ? D_EOR : D_ORR, R_A, R_A, R1, S_LSL, 0);
		if (flags) {
			aMovI(e, R2, op == 4 ? 2 : 0);
			cmpI(e, R_A, 0);
			setFlags(c, false);
		}
		break;
	}
}

// INC or DEC of the byte in reg: Z, N and H, C kept.
static void emitIncDec(struct Compiler* c, int reg, bool dec) {
	struct Emitter* e = &c->e;
	opI(e, dec ? D_SUB : D_ADD, reg, reg, 1);
	opI(e, D_AND, reg, reg, 0xFF);
	if (!(live(c) & (F_Z | F_N | F_H))) {
		return;
	}
	opI(e, D_AND, R_F, R_F, 0x10);
	opI(e, D_AND, R2, reg, 0xF);
	cmpI(e, R2, dec ? 0xF : 0);
	aDpI(e, C_EQ, D_ORR, false, R_F, R_F, 0x20);
	cmpI(e, reg, 0);
	aDpI(e, C_EQ, D_ORR, false, R_F, R_F, 0x80);
	if (dec) {
		opI(e, D_ORR, R_F, R_F, 0x40);
	}
}

// INC or DEC of one of the SM83's byte registers (not (HL)).
static void emitIncDecReg(struct Compiler* c, int r, bool dec) {
	if (r == 7) {
		emitIncDec(c, R_A, dec);
		return;
	}
	getReg8(c, R1, r);
	emitIncDec(c, R1, dec);
	setReg8(c, r, R1);
}

// The rotates and shifts of the byte in reg (the CB-prefixed ones, and RLCA, RRCA, RLA and RRA with
// clearZ): result in reg, F from it and the bit shifted out.
static void emitShift(struct Compiler* c, int kind, int reg, bool clearZ) {
	struct Emitter* e = &c->e;
	switch (kind) {
	case 0: // RLC
		lsrI(e, R2, reg, 7);
		opR(e, D_ORR, reg, R2, reg, S_LSL, 1);
		break;
	case 1: // RRC
		opI(e, D_AND, R2, reg, 1);
		opR(e, D_ORR, reg, reg, R2, S_LSL, 8);
		lsrI(e, reg, reg, 1);
		break;
	case 2: // RL
		lsrI(e, R2, reg, 7);
		aUbfx(e, R3, R_F, 4, 1);
		opR(e, D_ORR, reg, R3, reg, S_LSL, 1);
		break;
	case 3: // RR
		opI(e, D_AND, R2, reg, 1);
		aUbfx(e, R3, R_F, 4, 1);
		opR(e, D_ORR, reg, reg, R3, S_LSL, 8);
		lsrI(e, reg, reg, 1);
		break;
	case 4: // SLA
		lsrI(e, R2, reg, 7);
		lslI(e, reg, reg, 1);
		break;
	case 5: // SRA
		opI(e, D_AND, R2, reg, 1);
		aExtend(e, X_SXTB, reg, reg);
		aDpR(e, C_AL, D_MOV, false, reg, 0, reg, S_ASR, 1);
		break;
	case 6: // SWAP
		aMovI(e, R2, 0);
		opR(e, D_ORR, reg, reg, reg, S_LSL, 8);
		lsrI(e, reg, reg, 4);
		break;
	default: // SRL
		opI(e, D_AND, R2, reg, 1);
		lsrI(e, reg, reg, 1);
		break;
	}
	opI(e, D_AND, reg, reg, 0xFF);
	if (!(live(c) & F_ALL)) {
		return;
	}
	if (clearZ) {
		lslI(e, R_F, R2, 4);
	} else {
		cmpI(e, reg, 0);
		setFlags(c, false);
	}
}

// BIT, RES and SET (kind 1-3) of a bit of reg, counted from its bit 0: the pairs' high bytes are
// worked on where they are.
static void emitBitOp(struct Compiler* c, int kind, int reg, int bit) {
	struct Emitter* e = &c->e;
	switch (kind) {
	case 1: // BIT: Z from the bit, H set, C kept
		if (live(c) & F_ALL) {
			opI(e, D_AND, R_F, R_F, 0x10);
			opI(e, D_ORR, R_F, R_F, 0x20);
			tstI(e, reg, 1u << bit);
			aDpI(e, C_EQ, D_ORR, false, R_F, R_F, 0x80);
		}
		break;
	case 2: // RES
		opI(e, D_BIC, reg, reg, 1u << bit);
		break;
	default: // SET
		opI(e, D_ORR, reg, reg, 1u << bit);
		break;
	}
}

// The CB-prefixed operations on one of the SM83's byte registers (not (HL)).
static void emitPrefixedReg(struct Compiler* c, uint8_t cb, int r) {
	int const bit = cb >> 3 & 7;
	if (cb >> 6) {
		bool const high = r != 7 && !(r & 1);
		emitBitOp(c, cb >> 6, r == 7 ? R_A : pairReg[r >> 1], bit + (high ? 8 : 0));
	} else if (r == 7) {
		emitShift(c, bit, R_A, false);
	} else {
		getReg8(c, R1, r);
		emitShift(c, bit, R1, false);
		setReg8(c, r, R1);
	}
}

// Pushes the word in r1.
static void emitPush(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_PUSH]);
	pendAdd(c, 2);
}

// Pops a word to r0.
static void emitPop(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_POP]);
	pendAdd(c, 2);
}

// SP plus a signed byte to r0, for ADD SP,e and LD HL,SP+e: H and C from the low byte's unsigned
// addition, Z and N clear.
static void emitSpOffset(struct Compiler* c, uint8_t offset) {
	struct Emitter* e = &c->e;
	ldrhF(e, R1, OFF(cpu.sp));
	if (live(c) & F_ALL) {
		opI(e, D_AND, R2, R1, 0xFF);
		opI(e, D_ADD, R2, R2, offset);
		aUbfx(e, R2, R2, 8, 1);
		opI(e, D_AND, R3, R1, 0xF);
		opI(e, D_ADD, R3, R3, offset & 0xF);
		aUbfx(e, R3, R3, 4, 1);
		opR(e, D_ORR, R2, R2, R3, S_LSL, 1);
		lslI(e, R_F, R2, 4);
	}
	aAddI(e, R0, R1, (int8_t) offset, R12);
	aExtend(e, X_UXTH, R0, R0);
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

// r3 = where in the console's state a work RAM instruction's operand is, for a patchable instruction
// to read as it runs (arqGBA's patchable loads and constants); back is the bytes before it.
static void operandAddress(struct Compiler* c, const struct Inst* in, int back) {
	uint32_t const offset = c->block->ramOffset + (in->address - c->block->pc) + 1 - back;
	aMovI(&c->e, R3, offset >= GB_SIZE_WRAM ? (uint32_t) OFF(hram) + (offset - GB_SIZE_WRAM) : (uint32_t) OFF(wram) + offset);
	opR(&c->e, D_ADD, R3, R_GB, R3, S_LSL, 0);
}

// r0 = FF00 plus the byte at r3.
static void highOperand(struct Compiler* c) {
	aLdrb(&c->e, R0, R3, 0);
	opI(&c->e, D_ORR, R0, R0, 0xFF00);
}

// Leaves for the run loop to go on at pc, for the reason given.
static void emitLeave(struct Compiler* c, uint16_t pc, int reason) {
	aMovI(&c->e, R0, pc);
	strF(&c->e, R0, OFF(exitPc));
	aMovI(&c->e, R0, reason);
	strF(&c->e, R0, OFF(exitReason));
	aB(&c->e, C_AL, c->jit->exitRoutine);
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
			getPair(c, R0, 2);
			emitRead(c, in);
			setReg8(c, dst, R0);
			pendAdd(c, 1);
		} else if (dst == 6) {
			getReg8(c, R1, src);
			getPair(c, R0, 2);
			emitWrite(c, in);
			pendAdd(c, 1);
		} else if (dst != src) {
			if (src == 7) {
				setReg8(c, dst, R_A);
			} else if (dst == 7) {
				getReg8(c, R_A, src);
			} else if ((dst >> 1) == (src >> 1) && !(dst & 1)) {
				// LD B,C and the like: the low byte up into the high.
				setReg8(c, dst, pairReg[src >> 1]);
			} else {
				getReg8(c, R1, src);
				setReg8(c, dst, R1);
			}
		}
		return;
	}
	if (op >= 0x80 && op < 0xC0) { // ALU A,r
		int src = op & 7;
		pendAdd(c, 1);
		if (src == 6) {
			getPair(c, R0, 2);
			emitRead(c, in);
			aMov(e, R1, R0);
			pendAdd(c, 1);
		} else {
			getReg8(c, R1, src);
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
				aMemH(e, true, H_HALF, R0, R3, 0);
				strhF(e, R0, OFF(cpu.sp));
			} else {
				aMemH(e, true, H_HALF, pairReg[op >> 4], R3, 0);
			}
		} else if (op == 0x31) {
			aMovI(e, R0, in->imm);
			strhF(e, R0, OFF(cpu.sp));
		} else {
			aMovI(e, pairReg[op >> 4], in->imm);
		}
		break;
	case 0x02:
	case 0x12: // LD (BC),A and LD (DE),A
		pendAdd(c, 1);
		aMov(e, R1, R_A);
		getPair(c, R0, op >> 4);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x22:
	case 0x32: // LD (HL+),A and LD (HL-),A
		pendAdd(c, 1);
		aMov(e, R1, R_A);
		getPair(c, R0, 2);
		emitWrite(c, in);
		opI(e, op == 0x22 ? D_ADD : D_SUB, R0, R_HL, 1);
		setPair(c, 2, R0);
		pendAdd(c, 1);
		break;
	case 0x0A:
	case 0x1A: // LD A,(BC) and LD A,(DE)
		pendAdd(c, 1);
		getPair(c, R0, op >> 4);
		emitRead(c, in);
		aMov(e, R_A, R0);
		pendAdd(c, 1);
		break;
	case 0x2A:
	case 0x3A: // LD A,(HL+) and LD A,(HL-)
		pendAdd(c, 1);
		getPair(c, R0, 2);
		callMem(c, in, c->jit->memRoutines[gbColor(c->gb) ? MEM_READ : MEM_READ_STEP]);
		aMov(e, R_A, R0);
		opI(e, op == 0x2A ? D_ADD : D_SUB, R0, R_HL, 1);
		setPair(c, 2, R0);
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
			getPair(c, R0, op >> 4);
			lsrI(e, R1, R0, 8);
			cmpI(e, R1, 0xFE);
			uint8_t* skip = aB(e, C_NE, NULL);
			if (c->pending) {
				aAddI(e, R_CYC, R_CYC, c->pending, R12);
			}
			aBl(e, c->jit->memRoutines[MEM_STEP]);
			gbJitRecordSite(c->jit, c->e.p, in->address + in->length);
			if (c->pending) {
				aAddI(e, R_CYC, R_CYC, -c->pending, R12);
			}
			patchHere(e, skip);
			pendAdd(c, 1);
		}
		getPair(c, R0, op >> 4);
		opI(e, op & 8 ? D_SUB : D_ADD, R0, R0, 1);
		setPair(c, op >> 4, R0);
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
		emitIncDecReg(c, op >> 3 & 7, op & 1);
		break;
	case 0x34:
	case 0x35: // INC (HL) and DEC (HL)
		pendAdd(c, 1);
		getPair(c, R0, 2);
		emitRead(c, in);
		pendAdd(c, 1);
		aMov(e, R1, R0);
		emitIncDec(c, R1, op & 1);
		getPair(c, R0, 2);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x06:
	case 0x0E:
	case 0x16:
	case 0x1E:
	case 0x26:
	case 0x2E:
	case 0x3E: { // LD r,n
		int const r = op >> 3 & 7;
		pendAdd(c, 2);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aLdrb(e, r == 7 ? R_A : R1, R3, 0);
		} else {
			aMovI(e, r == 7 ? R_A : R1, in->imm);
		}
		if (r != 7) {
			setReg8(c, r, R1);
		}
		break;
	}
	case 0x36: // LD (HL),n
		pendAdd(c, 2);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aLdrb(e, R1, R3, 0);
		} else {
			aMovI(e, R1, in->imm);
		}
		getPair(c, R0, 2);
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
		ldrhF(e, R1, OFF(cpu.sp));
		opI(e, D_AND, R1, R1, 0xFF);
		aMovI(e, R0, in->imm);
		emitWrite(c, in);
		pendAdd(c, 1);
		ldrhF(e, R1, OFF(cpu.sp));
		lsrI(e, R1, R1, 8);
		aMovI(e, R0, (uint16_t) (in->imm + 1));
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x09:
	case 0x19:
	case 0x29:
	case 0x39: // ADD HL,rr: Z kept, H from bit 11, C from bit 15
		pendAdd(c, 2);
		getPair(c, R0, 2);
		getPair(c, R1, op >> 4);
		if (live(c) & (F_N | F_H | F_C)) {
			aUbfx(e, R2, R0, 0, 12);
			aUbfx(e, R3, R1, 0, 12);
			opR(e, D_ADD, R2, R2, R3, S_LSL, 0);
			aUbfx(e, R2, R2, 12, 1);
			opR(e, D_ADD, R0, R0, R1, S_LSL, 0);
			aUbfx(e, R3, R0, 16, 1);
			opI(e, D_AND, R_F, R_F, 0x80);
			opR(e, D_ORR, R_F, R_F, R2, S_LSL, 5);
			opR(e, D_ORR, R_F, R_F, R3, S_LSL, 4);
		} else {
			opR(e, D_ADD, R0, R0, R1, S_LSL, 0);
		}
		setPair(c, 2, R0);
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
		aMov(e, R0, R_GB);
		callAbs(e, gbJitHelperDaa);
		aBl(e, c->jit->reloadRoutine);
		break;
	case 0x2F: // CPL
		pendAdd(c, 1);
		opI(e, D_EOR, R_A, R_A, 0xFF);
		opI(e, D_ORR, R_F, R_F, 0x60);
		break;
	case 0x37: // SCF
		pendAdd(c, 1);
		opI(e, D_AND, R_F, R_F, 0x80);
		opI(e, D_ORR, R_F, R_F, 0x10);
		break;
	case 0x3F: // CCF: N and H cleared (F's low four bits are always clear)
		pendAdd(c, 1);
		opI(e, D_BIC, R_F, R_F, 0x60);
		opI(e, D_EOR, R_F, R_F, 0x10);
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
		// taken by the run loop (attention). The PC is in r0.
		pendAdd(c, 1);
		emitPop(c, in);
		pendAdd(c, 1);
		flushPending(c);
		aMovI(e, R1, 1);
		strbF(e, R1, OFF(cpu.ime));
		ldrbF(e, R2, OFF(ie));
		ldrbF(e, R3, OFF(ifl));
		opR(e, D_AND, R2, R2, R3, S_LSL, 0);
		aDpI(e, C_AL, D_AND, true, R2, R2, 0x1F);
		uint8_t* waiting = aB(e, C_NE, NULL);
		aB(e, C_AL, c->jit->dispatchPc);
		patchHere(e, waiting);
		strbF(e, R1, OFF(attention));
		aB(e, C_AL, c->jit->lookupMiss);
		break;
	}
	case 0xC1:
	case 0xD1:
	case 0xE1: // POP rr
		pendAdd(c, 1);
		emitPop(c, in);
		setPair(c, op >> 4 & 3, R0);
		break;
	case 0xF1: // POP AF
		pendAdd(c, 1);
		emitPop(c, in);
		aUbfx(e, R_A, R0, 8, 8);
		opI(e, D_AND, R_F, R0, 0xF0);
		break;
	case 0xC5:
	case 0xD5:
	case 0xE5: // PUSH rr
		pendAdd(c, 2);
		getPair(c, R1, op >> 4 & 3);
		emitPush(c, in);
		break;
	case 0xF5: // PUSH AF
		pendAdd(c, 2);
		opR(e, D_ORR, R1, R_F, R_A, S_LSL, 8);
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
		getPair(c, R0, 2);
		emitIndirect(c);
		break;
	case 0xC4:
	case 0xCC:
	case 0xD4:
	case 0xDC: // CALL cc,nn
		pendAdd(c, 3);
		skip = beginCond(c, op >> 3 & 3, &pending);
		pendAdd(c, 1);
		aMovI(e, R1, next);
		emitPush(c, in);
		emitDirectBranch(c, in->imm);
		elseCond(c, in, skip, pending);
		break;
	case 0xCD: // CALL nn
		pendAdd(c, 4);
		aMovI(e, R1, next);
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
		aMovI(e, R1, next);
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
			aLdrb(e, R1, R3, 0);
		} else {
			aMovI(e, R1, in->imm);
		}
		emitAlu(c, op >> 3 & 7);
		break;
	case 0xCB: {
		int r = in->cb & 7;
		pendAdd(c, 2);
		if (r != 6) {
			emitPrefixedReg(c, in->cb, r);
			break;
		}
		getPair(c, R0, 2);
		emitRead(c, in);
		pendAdd(c, 1);
		aMov(e, R1, R0);
		if (in->cb >> 6) {
			emitBitOp(c, in->cb >> 6, R1, in->cb >> 3 & 7);
		} else {
			emitShift(c, in->cb >> 3 & 7, R1, false);
		}
		if (in->cb >> 6 != 1) {
			getPair(c, R0, 2);
			emitWrite(c, in);
			pendAdd(c, 1);
		}
		break;
	}
	case 0xE0: // LDH (n),A
		pendAdd(c, 2);
		if (in->patchable) {
			aMov(e, R1, R_A);
			operandAddress(c, in, 0);
			highOperand(c);
			emitWrite(c, in);
		} else if (hramAccess(in)) {
			// A byte compiled code was made from goes to gbWrite, as in the memory routine.
			flushPending(c);
			ldrF(e, R3, OFF(jitCode));
			aAddI(e, R3, R3, GB_SIZE_WRAM, R12);
			aLdrb(e, R3, R3, in->imm - 0x80);
			cmpI(e, R3, 0);
			uint8_t* marked = aB(e, C_NE, NULL);
			strbF(e, R_A, OFF(hram) + in->imm - 0x80);
			uint8_t* done = aB(e, C_AL, NULL);
			patchHere(e, marked);
			aMov(e, R1, R_A);
			aMovI(e, R0, 0xFF00 | in->imm);
			callMem(c, in, c->jit->slowRoutines[MEM_WRITE]);
			patchHere(e, done);
		} else {
			aMov(e, R1, R_A);
			aMovI(e, R0, 0xFF00 | in->imm);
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
			aMov(e, R_A, R0);
		} else if (hramAccess(in)) {
			ldrbF(e, R_A, OFF(hram) + in->imm - 0x80);
		} else if ((in->imm == 0x41 || in->imm == 0x44) && c->gb->cart.mapper != GB_MEGADUCK) {
			callMem(c, in, in->imm == 0x41 ? c->jit->statRoutine : c->jit->lyRoutine);
			aMov(e, R_A, R0);
		} else {
			aMovI(e, R0, 0xFF00 | in->imm);
			callMem(c, in, c->jit->slowRoutines[MEM_READ]);
			aMov(e, R_A, R0);
		}
		pendAdd(c, 1);
		break;
	case 0xE2: // LD (C),A
		pendAdd(c, 1);
		aMov(e, R1, R_A);
		highAddress(c);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0xF2: // LD A,(C)
		pendAdd(c, 1);
		highAddress(c);
		emitRead(c, in);
		aMov(e, R_A, R0);
		pendAdd(c, 1);
		break;
	case 0xEA: // LD (nn),A
		pendAdd(c, 3);
		aMov(e, R1, R_A);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aMemH(e, true, H_HALF, R0, R3, 0);
		} else {
			aMovI(e, R0, in->imm);
		}
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0xFA: // LD A,(nn)
		pendAdd(c, 3);
		if (in->patchable) {
			operandAddress(c, in, 0);
			aMemH(e, true, H_HALF, R0, R3, 0);
		} else {
			aMovI(e, R0, in->imm);
		}
		emitRead(c, in);
		aMov(e, R_A, R0);
		pendAdd(c, 1);
		break;
	case 0xE8: // ADD SP,e
		pendAdd(c, 2);
		emitSpOffset(c, in->imm);
		strhF(e, R0, OFF(cpu.sp));
		pendAdd(c, 2);
		break;
	case 0xF8: // LD HL,SP+e
		pendAdd(c, 2);
		emitSpOffset(c, in->imm);
		setPair(c, 2, R0);
		pendAdd(c, 1);
		break;
	case 0xF9: // LD SP,HL
		pendAdd(c, 2);
		setPair(c, 3, R_HL);
		break;
	case 0xFB: { // EI, with what comes before the instruction after it (gbJitHelperEi)
		const struct Inst* after = &c->insts[c->cur + 1];
		pendAdd(c, 1);
		flushPending(c);
		aBl(e, c->jit->spillRoutine);
		aMov(e, R0, R_GB);
		aMovI(e, R1, (uint32_t) (instCycles(after) * c->M));
		callAbs(e, gbJitHelperEi);
		aBl(e, c->jit->reloadRoutine);
		cmpI(e, R0, 0);
		skip = aB(e, C_EQ, NULL);
		emitLeave(c, after->address, EXIT_LOOKUP);
		patchHere(e, skip);
		break;
	}
	case 0xF3: // DI
		pendAdd(c, 1);
		aMovI(e, R2, 0);
		strbF(e, R2, OFF(cpu.ime));
		strbF(e, R2, OFF(cpu.imePending));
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
	aLdr(e, R2, R3, 0);
	uint8_t* to[MAX_FORMS];
	for (int i = 0; i < poly->count; ++i) {
		aMovI(e, R1, poly->masks[i]);
		opR(e, D_AND, R0, R2, R1, S_LSL, 0);
		aMovI(e, R1, poly->ops[i] & poly->masks[i]);
		cmpR(e, R0, R1);
		to[i] = aB(e, C_EQ, NULL);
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
			emitLeave(c, in->address, EXIT_STEP);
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
		join[joins++] = aB(e, C_AL, NULL);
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
	ldrF(e, R2, OFF(idleMark));
	aMovI(e, R3, c->block->key);
	cmpR(e, R2, R3);
	again[count++] = aB(e, C_NE, NULL);
	ldrF(e, R2, OFF(eventRuns));
	ldrF(e, R3, OFF(idleRuns));
	cmpR(e, R2, R3);
	again[count++] = aB(e, C_NE, NULL);
	ldrF(e, R2, OFF(jitLimit));
	ldrF(e, R3, OFF(idleNext));
	cmpR(e, R2, R3);
	again[count++] = aB(e, C_NE, NULL);
	ldrbF(e, R2, OFF(dma.active));
	cmpI(e, R2, 0);
	again[count++] = aB(e, C_NE, NULL);
	// r1 = one time round, r0 = the dots before the limit minus one.
	ldrF(e, R2, OFF(idleCycles));
	aDpR(e, C_AL, D_SUB, true, R1, R_CYC, R2, S_LSL, 0);
	again[count++] = aB(e, C_LE, NULL);
	aDpR(e, C_AL, D_MVN, false, R0, 0, R_CYC, S_LSL, 0);
	for (int i = 0; i < c->idleLoadCount; ++i) {
		const struct IdleLoad* load = &c->idleLoads[i];
		uint8_t* ram[3];
		int rams = 0;
		if (load->base != IDLE_FIXED) {
			switch (load->base) {
			case IDLE_BC:
				aMov(e, R3, R_BC);
				break;
			case IDLE_DE:
				aMov(e, R3, R_DE);
				break;
			case IDLE_HL:
				aMov(e, R3, R_HL);
				break;
			default:
				opI(e, D_AND, R3, R_BC, 0xFF);
				opI(e, D_ORR, R3, R3, 0xFF00);
				break;
			}
			cmpI(e, R3, 0xC000);
			uint8_t* low = aB(e, C_LO, NULL);
			cmpI(e, R3, 0xE000);
			ram[rams++] = aB(e, C_LO, NULL);
			cmpI(e, R3, 0xFF80);
			uint8_t* io = aB(e, C_LO, NULL);
			cmpI(e, R3, 0xFFFF);
			ram[rams++] = aB(e, C_LO, NULL);
			patchHere(e, low);
			again[count++] = aB(e, C_AL, NULL);
			patchHere(e, io);
			cmpI(e, R3, 0xFF41);
			uint8_t* stat = aB(e, C_EQ, NULL);
			cmpI(e, R3, 0xFF44);
			again[count++] = aB(e, C_NE, NULL);
			patchHere(e, stat);
		}
		ldrF(e, R3, OFF(ppu.nextAt));
		ldrF(e, R2, OFF(idleStable));
		cmpR(e, R3, R2);
		again[count++] = aB(e, C_NE, NULL);
		ldrbF(e, R2, OFF(ppu.lcdc));
		tstI(e, R2, 0x80);
		ram[rams++] = aB(e, C_EQ, NULL);
		ldrF(e, R2, OFF(jitLimit));
		opR(e, D_SUB, R3, R3, R2, S_LSL, 0);
		opR(e, D_SUB, R3, R3, R_CYC, S_LSL, 0);
		opI(e, D_SUB, R3, R3, 1);
		cmpR(e, R3, R0);
		aDpR(e, C_LT, D_MOV, false, R0, 0, R3, S_LSL, 0);
		for (int r = 0; r < rams; ++r) {
			patchHere(e, ram[r]);
		}
	}
	cmpI(e, R0, 0);
	again[count++] = aB(e, C_MI, NULL);
	callAbs(e, wholeLaps);
	opR(e, D_ADD, R_CYC, R_CYC, R0, S_LSL, 0);
	for (int i = 0; i < count; ++i) {
		patchHere(e, again[i]);
	}
	aMovI(e, R2, 0);
	strF(e, R2, OFF(idleMark));
	strF(e, R_CYC, OFF(idleCycles));
	ldrF(e, R2, OFF(eventRuns));
	strF(e, R2, OFF(idleRuns));
	ldrF(e, R2, OFF(jitLimit));
	strF(e, R2, OFF(idleNext));
	if (c->idleLoadCount) {
		ldrF(e, R2, OFF(ppu.nextAt));
		strF(e, R2, OFF(idleStable));
	}
}

// An idle loop's head (gbJitIsIdleHead): once events have run since the run loop last looked at it,
// it leaves for the run loop to look again. As arqGBA's emitIdleHead.
static void emitIdleHead(struct Compiler* c) {
	struct Emitter* e = &c->e;
	ldrF(e, R2, OFF(eventRuns));
	ldrF(e, R3, OFF(idleHeadRuns));
	cmpR(e, R2, R3);
	uint8_t* same = aB(e, C_EQ, NULL);
	emitLeave(c, c->insts[0].address, EXIT_LOOKUP);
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
			emitLeave(&c, next, EXIT_STEP);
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
			aAddI(e, R_CYC, R_CYC, stub->pending, R12);
		}
		if (!block->careful) {
			// Continues in the careful copy from the same instruction, once there is one.
			struct Link* link = &c.links[c.linkCount];
			c.linkSites[c.linkCount++] = aB(e, C_AL, NULL);
			*link = (struct Link) { .targetKey = block->key + (uint32_t) (stub->pc - block->pc), .careful = true, .index = stub->index, .from = block };
			continue;
		}
		// What comes before an instruction runs (events, an interrupt taken), and the copy goes on if
		// the CPU is still to run this instruction.
		aBl(e, jit->spillRoutine);
		aMov(e, R0, R_GB);
		aMovI(e, R1, (uint32_t) (uintptr_t) block);
		aMovI(e, R2, stub->pc);
		callAbs(e, gbJitHelperCareful);
		aBl(e, jit->reloadRoutine);
		cmpI(e, R0, 0);
		aB(e, C_EQ, stub->resume);
		cmpI(e, R0, CAREFUL_GOTO);
		uint8_t* leave = aB(e, C_NE, NULL);
		ldrhF(e, R0, OFF(cpu.pc));
		aB(e, C_AL, jit->dispatchPc);
		patchHere(e, leave);
		aMovI(e, R0, EXIT_EXACT);
		strF(e, R0, OFF(exitReason));
		aB(e, C_AL, jit->exitRoutine);
	}
	block->outCount = c.linkCount;
	block->out = malloc((size_t) (c.linkCount ? c.linkCount : 1) * sizeof(*block->out));
	memcpy(block->out, c.links, (size_t) c.linkCount * sizeof(*block->out));
	for (int i = 0; i < block->outCount; ++i) {
		struct Link* link = &block->out[i];
		link->site = c.linkSites[i];
		link->stub = e->p;
		aMovI(e, R0, (uint32_t) (uintptr_t) link);
		aB(e, C_AL, jit->exitLinkRoutine);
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
