/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "../jit-internal.h"

#if GB_JIT_NATIVE && defined(__x86_64__)

#include "x64/emit.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

// The recompiler's x86-64 backend, laid out as arqGBA's (its src/cpu/x64/backend.c).
//
// Register use in generated code:
//   rbp  the console            r14d  dots counted from the time to stop at (now - jitLimit)
//   al   A                      ah    Z, H and C as LAHF leaves them: Z bit 6, H bit 4, C bit 0
//   r13d N, as 0 or 0x40        r12d  SP
//   ebx  BC (bh B, bl C)        ecx   DE (ch D, cl E)        edx  HL (dh H, dl L)
//   rsi rdi r8-r11  scratch; memory routines take an address in esi (a pushed word in edi) and
//   return a pointer to the byte read, or the word popped, in rsi; they keep rax, rbx, rcx and rdx.
// The console is in rbp because the registers' high bytes (ah, bh, ch, dh) can't be used in an
// instruction with a REX prefix, which r8-r15 as a base would need.

#define OFF(field) ((int32_t) offsetof(struct GB, field))

enum {
	R_GB = RBP,
	R_CYC = R14,
	R_SP = R12,
	R_N = R13,
};

// The 8-bit registers by their encoding without a REX prefix.
enum {
	AL,
	CL,
	DL,
	BL,
	AH,
	CH,
	DH,
	BH,
};

// A byte register in an instruction: one of the eight above, or dil (with a REX prefix).
struct Reg8 {
	uint8_t code;
	bool rex;
};

// The SM83's B, C, D, E, H, L, (HL), A.
static const struct Reg8 guest8[8] = { { BH, false }, { BL, false }, { CH, false }, { CL, false }, { DH, false }, { DL, false }, { 0xFF, false }, { AL, false } };
static const struct Reg8 scratch8 = { 7, true };
// BC, DE, HL, SP.
static const int pairReg[4] = { RBX, RCX, RDX, R_SP };

// A byte instruction whose register operand is a Reg8: op /r.
static void b8(struct Emitter* e, uint8_t op, struct Reg8 reg, struct Opnd rm) {
	if (reg.rex) {
		e8(e, 0x40);
	}
	e8(e, op);
	emitModrm(e, reg.code, rm);
}

// The same with the Reg8 as the instruction's r/m operand and ext in its reg field.
static void b8ext(struct Emitter* e, uint8_t op, int ext, struct Reg8 reg) {
	if (reg.rex) {
		e8(e, 0x40);
	}
	e8(e, op);
	e8(e, 0xC0 | ext << 3 | reg.code);
}

// Calls a C function anywhere in the address space.
static void callAbs(struct Emitter* e, const void* fn) {
	xMovI64(e, RAX, (uint64_t) (uintptr_t) fn);
	xCallR(e, RAX);
}

// Points the branch at site somewhere else. This is how blocks are linked.
static void backendPatchJump(uint8_t* site, const void* target) {
	patchRel32(site, target);
}

// Shared routines.

// Leaves the F register as the SM83 has it in edi, from ah and r13d; uses r11.
static void emitPackFlags(struct Emitter* e) {
	xMovRR(e, 4, RDI, RAX);
	xShiftI(e, X_SHR, 4, R(RDI), 7);
	xAluI(e, X_AND, 4, R(RDI), 0xA0);
	xMovRR(e, 4, R11, RAX);
	xShiftI(e, X_SHR, 4, R(R11), 4);
	xAluI(e, X_AND, 4, R(R11), 0x10);
	xAluRR(e, X_OR, 4, R(RDI), R11);
	xAluRR(e, X_OR, 4, R(RDI), R_N);
}

// Takes the F register in edi: N to r13d, and the rest left in edi where ah has them (bits 14, 12
// and 8); uses r11.
static void emitUnpackFlags(struct Emitter* e) {
	xMovRR(e, 4, R_N, RDI);
	xAluI(e, X_AND, 4, R(R_N), 0x40);
	xMovRR(e, 4, R11, RDI);
	xAluI(e, X_AND, 4, R(R11), 0xA0);
	xShiftI(e, X_SHL, 4, R(R11), 7);
	xAluI(e, X_AND, 4, R(RDI), 0x10);
	xShiftI(e, X_SHL, 4, R(RDI), 4);
	xAluRR(e, X_OR, 4, R(RDI), R11);
}

// The routine that stores the registers held in host registers, and the time, to the console.
// Keeps rsi and r8-r10.
static void emitSpill(struct Emitter* e) {
	xStore(e, 1, M(R_GB, OFF(cpu.a)), RAX);
	xMovRR(e, 4, R10, RDI);
	emitPackFlags(e);
	xStore(e, 1, M(R_GB, OFF(cpu.f)), RDI);
	xMovRR(e, 4, RDI, R10);
	b8(e, 0x88, guest8[0], M(R_GB, OFF(cpu.b)));
	b8(e, 0x88, guest8[1], M(R_GB, OFF(cpu.c)));
	b8(e, 0x88, guest8[2], M(R_GB, OFF(cpu.d)));
	b8(e, 0x88, guest8[3], M(R_GB, OFF(cpu.e)));
	b8(e, 0x88, guest8[4], M(R_GB, OFF(cpu.h)));
	b8(e, 0x88, guest8[5], M(R_GB, OFF(cpu.l)));
	xStore(e, 2, M(R_GB, OFF(cpu.sp)), R_SP);
	xLoad(e, 4, R11, M(R_GB, OFF(jitLimit)));
	xAluRR(e, X_ADD, 4, R(R11), R_CYC);
	xStore(e, 4, M(R_GB, OFF(now)), R11);
	xRet(e);
}

// The other way. Keeps rsi and r8-r10.
static void emitReload(struct Emitter* e) {
	xMovRR(e, 4, R10, RDI);
	xMovzx(e, RDI, 1, M(R_GB, OFF(cpu.f)));
	emitUnpackFlags(e);
	xMovzx(e, RAX, 1, M(R_GB, OFF(cpu.a)));
	xAluRR(e, X_OR, 4, R(RAX), RDI);
	xMovRR(e, 4, RDI, R10);
	for (int rr = 0; rr < 3; ++rr) {
		xMovzx(e, pairReg[rr], 1, M(R_GB, OFF(cpu.b) + 2 * rr));
		xShiftI(e, X_SHL, 4, R(pairReg[rr]), 8);
		xLoad(e, 1, pairReg[rr], M(R_GB, OFF(cpu.c) + 2 * rr));
	}
	xMovzx(e, R_SP, 2, M(R_GB, OFF(cpu.sp)));
	xLoad(e, 4, R_CYC, M(R_GB, OFF(now)));
	xAluRM(e, X_SUB, 4, R_CYC, M(R_GB, OFF(jitLimit)));
	xRet(e);
}

// The routine C calls to run compiled code: saves the host's registers, loads the console's, and
// jumps to the given block.
static void emitEnter(struct Jit* jit, struct Emitter* e) {
	xPush(e, RBX);
	xPush(e, RBP);
	xPush(e, R12);
	xPush(e, R13);
	xPush(e, R14);
	xPush(e, R15);
	xAluI(e, X_SUB, 8, R(RSP), 8);
	xMovRR(e, 8, R_GB, RDI);
	xStore(e, 8, M(R_GB, OFF(hostStack)), RSP);
	xCall(e, jit->reloadRoutine);
	xJmpR(e, RSI);
}

// The way back out: stores the console's registers, restores the host's, and returns the reason.
static void emitExit(struct Jit* jit, struct Emitter* e) {
	xLoad(e, 8, RSP, M(R_GB, OFF(hostStack)));
	xCall(e, jit->spillRoutine);
	xLoad(e, 4, RAX, M(R_GB, OFF(exitReason)));
	xAluI(e, X_ADD, 8, R(RSP), 8);
	xPop(e, R15);
	xPop(e, R14);
	xPop(e, R13);
	xPop(e, R12);
	xPop(e, RBP);
	xPop(e, RBX);
	xRet(e);
}

// The shared tail of the exit stubs of unlinked branches; rsi holds the link.
static void emitExitLink(struct Jit* jit, struct Emitter* e) {
	xLoad(e, 4, RDI, M(RSI, offsetof(struct Link, targetKey)));
	xStore(e, 4, M(R_GB, OFF(exitPc)), RDI);
	xStore(e, 8, M(R_GB, OFF(exitLink)), RSI);
	xStoreI(e, 4, M(R_GB, OFF(exitReason)), EXIT_LINK);
	xJmp(e, jit->exitRoutine);
}

// Goes on at the PC in esi: works out the key of the block there as memory is mapped now (its 4 KiB's
// part from gb->jitPageKey, and the speed), looks it up and jumps to it. Anything not compiled, or not
// in the table, leaves for the run loop.
static void emitDispatchPc(struct Jit* jit, struct Emitter* e) {
	xMovRR(e, 4, RDI, RSI);
	xShiftI(e, X_SHR, 4, R(RDI), 12);
	xLoad(e, 4, RDI, MI(R_GB, RDI, 4, OFF(jitPageKey)));
	xAluI(e, X_CMP, 4, R(RDI), -1);
	uint8_t* outside = xJcc(e, CC_E, NULL);
	xAluRR(e, X_OR, 4, R(RDI), RSI);
	xMovzx(e, R8, 1, M(R_GB, OFF(mcycle)));
	xAluI(e, X_AND, 4, R(R8), 2);
	xShiftI(e, X_SHL, 4, R(R8), 15);
	xAluRR(e, X_OR, 4, R(RDI), R8);
	jit->dispatchKey = e->p;
	xMovRR(e, 4, R8, RDI);
	xShiftI(e, X_SHR, 4, R(R8), 13);
	xAluRR(e, X_XOR, 4, R(R8), RDI);
	xAluI(e, X_AND, 4, R(R8), LOOKUP_SIZE - 1);
	xShiftI(e, X_SHL, 4, R(R8), 4);
	xLoad(e, 8, R9, M(R_GB, OFF(jitLookup)));
	xAluRM(e, X_CMP, 4, RDI, MI(R9, R8, 1, 0));
	uint8_t* miss = xJcc(e, CC_NE, NULL);
	xJmpM(e, MI(R9, R8, 1, 8));
	patchHere(e, outside);
	patchHere(e, miss);
	jit->lookupMiss = e->p;
	xStore(e, 4, M(R_GB, OFF(exitPc)), RSI);
	xStoreI(e, 4, M(R_GB, OFF(exitReason)), EXIT_LOOKUP);
	xJmp(e, jit->exitRoutine);
}

// A memory routine's way out to C: the console's state stored, the access made by one of jit.c's
// gbJitSlow functions (the address or pushed word as its argument), the state loaded again, since
// the access may have changed the time compiled code counts up to. The return address is kept for
// anything that asks for the PC.
static void emitSlowPath(struct Jit* jit, struct Emitter* e, int kind) {
	static void (*const slow[6])(struct GB*, uint32_t) = { gbJitSlowRead, gbJitSlowWrite, gbJitSlowPush, gbJitSlowPop, gbJitSlowReadStep, gbJitSlowStep };
	xLoad(e, 8, R10, M(RSP, 0));
	xStore(e, 8, M(R_GB, OFF(siteReturn)), R10);
	if (kind == MEM_PUSH) {
		xMovRR(e, 4, RSI, RDI);
	}
	xCall(e, jit->spillRoutine);
	xAluI(e, X_SUB, 8, R(RSP), 8);
	xMovRR(e, 8, RDI, R_GB);
	callAbs(e, slow[kind]);
	xAluI(e, X_ADD, 8, R(RSP), 8);
	xCall(e, jit->reloadRoutine);
	if (kind == MEM_READ || kind == MEM_READ_STEP) {
		xLea(e, 8, RSI, M(R_GB, OFF(jitByte)));
	} else if (kind == MEM_POP) {
		xMovzx(e, RSI, 2, M(R_GB, OFF(jitWord)));
	}
	xRet(e);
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
		xMovRR(e, 4, RDI, RSI);
		xShiftI(e, X_SHR, 4, R(RDI), 12);
		if (write) {
			// A byte compiled code was made from goes to gbWrite, which takes its blocks away.
			xLoad(e, 8, R9, MI(R_GB, RDI, 8, OFF(jitCodeMap)));
		}
		xLoad(e, 8, RDI, MI(R_GB, RDI, 8, write ? OFF(jitWriteMap) : OFF(readMap)));
		xTest(e, 8, R(RDI), RDI);
		uint8_t* noPage = xJcc(e, CC_E, NULL);
		if (write) {
			xMovRR(e, 4, R10, RSI);
			xAluI(e, X_AND, 4, R(R10), 0xFFF);
			xAluI(e, X_CMP, 1, MI(R9, R10, 1, 0), 0);
			slow[slowCount++] = xJcc(e, CC_NE, NULL);
			xMovzx(e, R8, 1, M(R_GB, OFF(jitByte)));
			xStore(e, 1, MI(RDI, R10, 1, 0), R8);
		} else {
			xAluI(e, X_AND, 4, R(RSI), 0xFFF);
			xAluRR(e, X_ADD, 8, R(RSI), RDI);
		}
		xRet(e);
		patchHere(e, noPage);
		xAluI(e, X_CMP, 4, R(RSI), 0xFF80);
		slow[slowCount++] = xJcc(e, CC_B, NULL);
		xAluI(e, X_CMP, 4, R(RSI), 0xFFFF);
		slow[slowCount++] = xJcc(e, CC_E, NULL);
		if (write) {
			// High RAM's marks follow work RAM's.
			xLoad(e, 8, R9, M(R_GB, OFF(jitCode)));
			xAluI(e, X_CMP, 1, MI(R9, RSI, 1, GB_SIZE_WRAM - 0xFF80), 0);
			slow[slowCount++] = xJcc(e, CC_NE, NULL);
			xMovzx(e, R8, 1, M(R_GB, OFF(jitByte)));
			xStore(e, 1, MI(R_GB, RSI, 1, OFF(hram) - 0xFF80), R8);
		} else {
			xLea(e, 8, RSI, MI(R_GB, RSI, 1, OFF(hram) - 0xFF80));
		}
		xRet(e);
		break;
	}
	case MEM_PUSH:
	case MEM_POP: {
		bool const push = kind == MEM_PUSH;
		// The lower of the two addresses in r9d: SP after a push, SP before a pop.
		if (push) {
			xLea(e, 4, R9, M(R_SP, -2));
			xMovzx(e, R9, 2, R(R9));
		} else {
			xMovRR(e, 4, R9, R_SP);
		}
		xMovRR(e, 4, R8, R9);
		xShiftI(e, X_SHR, 4, R(R8), 12);
		if (push) {
			xLoad(e, 8, R11, MI(R_GB, R8, 8, OFF(jitCodeMap)));
		}
		xLoad(e, 8, R8, MI(R_GB, R8, 8, push ? OFF(jitWriteMap) : OFF(readMap)));
		xTest(e, 8, R(R8), R8);
		uint8_t* noPage = xJcc(e, CC_E, NULL);
		xMovRR(e, 4, R10, R9);
		xAluI(e, X_AND, 4, R(R10), 0xFFF);
		xAluI(e, X_CMP, 4, R(R10), 0xFFF);
		slow[slowCount++] = xJcc(e, CC_E, NULL);
		if (push) {
			xAluI(e, X_CMP, 2, MI(R11, R10, 1, 0), 0);
			slow[slowCount++] = xJcc(e, CC_NE, NULL);
		}
		if (push) {
			xStore(e, 2, MI(R8, R10, 1, 0), RDI);
			xMovRR(e, 4, R_SP, R9);
		} else {
			xMovzx(e, RSI, 2, MI(R8, R10, 1, 0));
			xLea(e, 4, R_SP, M(R_SP, 2));
			xMovzx(e, R_SP, 2, R(R_SP));
		}
		xRet(e);
		patchHere(e, noPage);
		xAluI(e, X_CMP, 4, R(R9), 0xFF80);
		slow[slowCount++] = xJcc(e, CC_B, NULL);
		xAluI(e, X_CMP, 4, R(R9), 0xFFFD);
		slow[slowCount++] = xJcc(e, CC_A, NULL);
		if (push) {
			xLoad(e, 8, R11, M(R_GB, OFF(jitCode)));
			xAluI(e, X_CMP, 2, MI(R11, R9, 1, GB_SIZE_WRAM - 0xFF80), 0);
			slow[slowCount++] = xJcc(e, CC_NE, NULL);
			xStore(e, 2, MI(R_GB, R9, 1, OFF(hram) - 0xFF80), RDI);
			xMovRR(e, 4, R_SP, R9);
		} else {
			xMovzx(e, RSI, 2, MI(R_GB, R9, 1, OFF(hram) - 0xFF80));
			xLea(e, 4, R_SP, M(R_SP, 2));
			xMovzx(e, R_SP, 2, R(R_SP));
		}
		xRet(e);
		break;
	}
	}
	for (int i = 0; i < slowCount; ++i) {
		patchHere(e, slow[i]);
	}
	emitSlowPath(jit, e, kind);
	return start;
}

// LDH A,(41) and LDH A,(44), STAT and LY, which games read over and over waiting for the PPU: with
// the time short of the next event (gbIoRead would run it) and the LCD off or the time short of the
// PPU's next step, gbPpuRead would find nothing to catch up and give back its fields as they are,
// so they're read here, as it would make them. Otherwise, or with OAM DMA under way, the slow path.
// A pointer to the byte is left in rsi.
static void emitPpuRead(struct Jit* jit, struct Emitter* e, uint8_t reg) {
	xTestI(e, 1, M(R_GB, OFF(dma.active)), 0xFF);
	uint8_t* dma = xJcc(e, CC_NE, NULL);
	xLoad(e, 4, R8, M(R_GB, OFF(jitLimit)));
	xAluRR(e, X_ADD, 4, R(R8), R_CYC);
	xMovRR(e, 4, R9, R8);
	xAluRM(e, X_SUB, 4, R9, M(R_GB, OFF(nextEvent)));
	uint8_t* event = xJcc(e, CC_NS, NULL);
	xTestI(e, 1, M(R_GB, OFF(ppu.lcdc)), 0x80);
	uint8_t* off = xJcc(e, CC_E, NULL);
	xAluRM(e, X_SUB, 4, R8, M(R_GB, OFF(ppu.nextAt)));
	uint8_t* due = xJcc(e, CC_NS, NULL);
	patchHere(e, off);
	if (reg == 0x44) {
		xLea(e, 8, RSI, M(R_GB, OFF(ppu.ly)));
		xRet(e);
	} else {
		xMovzx(e, R8, 1, M(R_GB, OFF(ppu.stat)));
		xAluI(e, X_AND, 4, R(R8), 0x78);
		xAluI(e, X_OR, 4, R(R8), 0x80);
		xMovzx(e, R9, 1, M(R_GB, OFF(ppu.coincidence)));
		xShiftI(e, X_SHL, 4, R(R9), 2);
		xAluRR(e, X_OR, 4, R(R8), R9);
		xTestI(e, 1, M(R_GB, OFF(ppu.lcdc)), 0x80);
		uint8_t* dark = xJcc(e, CC_E, NULL);
		xMovzx(e, R9, 1, M(R_GB, OFF(ppu.mode)));
		xAluRR(e, X_OR, 4, R(R8), R9);
		patchHere(e, dark);
		xStore(e, 1, M(R_GB, OFF(jitByte)), R8);
		xLea(e, 8, RSI, M(R_GB, OFF(jitByte)));
		xRet(e);
	}
	patchHere(e, dma);
	patchHere(e, event);
	patchHere(e, due);
	xMovI(e, RSI, 0xFF00 | reg);
	xJmp(e, jit->slowRoutines[MEM_READ]);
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
	uint8_t* end = e.p;
	jit->statRoutine = e.p;
	emitPpuRead(jit, &e, 0x41);
	jit->lyRoutine = e.p;
	emitPpuRead(jit, &e, 0x44);
	gbJitNameCode(jit->statRoutine, e.p, "ppu.read");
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
	// The guest flags the host's flags hold too, as the last instruction left them (F_Z, F_C).
	uint8_t hostFlags;
	uint8_t liveAfter[MAX_BLOCK_INSTS];
	bool checkpoint[MAX_BLOCK_INSTS + 1];
	int cur;
	// Dots counted but not yet added to r14d.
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


// Adds the dots counted so far to the cycle counter. Leaves the host's flags alone.
static void flushPending(struct Compiler* c) {
	if (c->pending) {
		xLea(&c->e, 4, R_CYC, M(R_CYC, c->pending));
	}
	resetPending(c);
}

static void emitCheck(struct Compiler* c, int index, int ahead) {
	struct Emitter* e = &c->e;
	c->hostFlags = 0;
	xAluI(e, X_CMP, 4, R(R_CYC), -(c->pending + ahead));
	struct Stub* stub = &c->stubs[c->stubCount++];
	stub->site = xJcc(e, CC_GE, NULL);
	stub->pc = c->insts[index].address;
	stub->pending = c->pending;
	stub->index = index;
}

// Jumps to the block with a key. It is emitted as a jump to a stub that leaves for the run loop,
// and is patched to go straight there once the block exists.
static void emitLinkTo(struct Compiler* c, uint32_t key) {
	struct Link* link = &c->links[c->linkCount];
	c->linkSites[c->linkCount++] = xJmp(&c->e, NULL);
	*link = (struct Link) { .targetKey = key, .from = c->block };
}

// Goes on at a PC known when compiling: by a link where the block there is the same one whenever
// this block runs, otherwise looked up as it runs. The dots counted are added first.
static void emitDirectBranch(struct Compiler* c, uint16_t target) {
	flushPending(c);
	if (c->idleExit && c->cur == c->count - 1 && target == c->idleExit) {
		xStoreI(&c->e, 4, M(R_GB, OFF(idleMark)), c->block->key);
	}
	uint32_t key = gbJitLinkKey(c->jit, c->block, target);
	if (key != ~0u) {
		emitLinkTo(c, key);
		return;
	}
	xMovIKeepFlags(&c->e, RSI, target);
	xJmp(&c->e, c->jit->dispatchPc);
}

// Goes on at the PC in esi.
static void emitIndirect(struct Compiler* c) {
	flushPending(c);
	xJmp(&c->e, c->jit->dispatchPc);
}

// Flags.

// The flags the instruction being compiled has to leave right.
static uint8_t live(const struct Compiler* c) {
	return c->liveAfter[c->cur];
}

// After an instruction that left Z, H and C in the host's flags as the SM83 would have them: keeps
// them in ah, and N in r13d. Neither changes the host's flags.
static void captureFlags(struct Compiler* c, bool n) {
	if (live(c) & (F_Z | F_H | F_C)) {
		xLahf(&c->e);
	}
	if (live(c) & F_N) {
		xMovIKeepFlags(&c->e, R_N, n ? 0x40 : 0);
	}
	c->hostFlags = F_Z | F_C;
}

// Sets N alone.
static void setN(struct Compiler* c, bool n) {
	if (live(c) & F_N) {
		xMovIKeepFlags(&c->e, R_N, n ? 0x40 : 0);
	}
}

// and ah, imm / or ah, imm / xor ah, imm
static void ahOp(struct Compiler* c, int alu, uint8_t imm) {
	e8(&c->e, 0x80);
	e8(&c->e, 0xC0 | alu << 3 | AH);
	e8(&c->e, imm);
	c->hostFlags = 0;
}

// The host's carry flag from the guest's.
static void carryToHost(struct Compiler* c) {
	xBtI(&c->e, 4, R(RAX), 8);
}

// Jumps when the condition (NZ, Z, NC, C) holds, or with negate when it doesn't.
static uint8_t* emitCondJump(struct Compiler* c, int cc, bool negate) {
	struct Emitter* e = &c->e;
	bool const carry = cc & 2;
	bool const set = (cc & 1) != negate;
	if (c->hostFlags & (carry ? F_C : F_Z)) {
		return xJcc(e, carry ? (set ? CC_B : CC_AE) : (set ? CC_E : CC_NE), NULL);
	}
	// test ah, mask
	e8(e, 0xF6);
	e8(e, 0xC0 | AH);
	e8(e, carry ? 0x01 : 0x40);
	return xJcc(e, set ? CC_NE : CC_E, NULL);
}

// Memory.

// Calls a memory routine with the dots counted so far added, so that an access that goes to C sees
// the time it is made at, and notes where the call came from.
static void callMem(struct Compiler* c, const struct Inst* in, uint8_t* routine) {
	flushPending(c);
	xCall(&c->e, routine);
	gbJitRecordSite(c->jit, c->e.p, in->address + in->length);
	c->hostFlags = 0;
}

// Leaves a pointer to the byte at the address in esi in rsi.
static void emitRead(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_READ]);
}

// Writes jitByte to the address in esi.
static void emitWrite(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_WRITE]);
}

static void storeByte(struct Compiler* c, struct Reg8 reg) {
	b8(&c->e, 0x88, reg, M(R_GB, OFF(jitByte)));
}

// The address in a register pair, to esi.
static void pairAddress(struct Compiler* c, int rr) {
	xMovRR(&c->e, 4, RSI, pairReg[rr]);
}

// FF00 plus C.
static void highAddress(struct Compiler* c) {
	xMovzx(&c->e, RSI, 1, R(RBX));
	xAluI(&c->e, X_OR, 4, R(RSI), 0xFF00);
	c->hostFlags = 0;
}

// Instructions.

// The eight ALU operations on A, with x86's own encodings for them.
static const uint8_t aluX[8] = { X_ADD, X_ADC, X_SUB, X_SBB, X_AND, X_XOR, X_OR, X_CMP };

// After the operation itself: the flags it left.
static void aluFlags(struct Compiler* c, int op) {
	switch (op) {
	case 4:
		if (live(c) & (F_Z | F_H | F_C)) {
			xLahf(&c->e);
			ahOp(c, X_AND, 0x40);
			ahOp(c, X_OR, 0x10);
		}
		setN(c, false);
		c->hostFlags = 0;
		break;
	case 5:
	case 6:
		if (live(c) & (F_Z | F_H | F_C)) {
			xLahf(&c->e);
			ahOp(c, X_AND, 0x40);
		}
		setN(c, false);
		c->hostFlags = 0;
		break;
	default:
		captureFlags(c, op == 2 || op == 3 || op == 7);
		break;
	}
}

static void emitAlu(struct Compiler* c, int op, struct Opnd src) {
	if (op == 1 || op == 3) {
		carryToHost(c);
	}
	b8(&c->e, aluX[op] << 3 | 2, guest8[7], src);
	aluFlags(c, op);
}

static void emitAluImm(struct Compiler* c, int op, uint8_t imm) {
	if (op == 1 || op == 3) {
		carryToHost(c);
	}
	b8ext(&c->e, 0x80, aluX[op], guest8[7]);
	e8(&c->e, imm);
	aluFlags(c, op);
}

// INC or DEC of a byte register: Z and H as x86's own leave them, C kept.
static void emitIncDec(struct Compiler* c, struct Reg8 reg, bool dec) {
	if (live(c) & F_C) {
		carryToHost(c);
	}
	b8ext(&c->e, 0xFE, dec, reg);
	captureFlags(c, dec);
	if (!(live(c) & F_C)) {
		c->hostFlags = F_Z;
	}
}

// The CB-prefixed operations on a byte register.
static void emitPrefixed(struct Compiler* c, uint8_t cb, struct Reg8 reg) {
	struct Emitter* e = &c->e;
	int bit = cb >> 3 & 7;
	bool const flags = live(c) & (F_Z | F_H | F_C);
	c->hostFlags = 0;
	switch (cb >> 6) {
	case 0:
		switch (bit) {
		case 0: // RLC
		case 1: // RRC: a rotate leaves the zero flag the test set
			b8ext(e, 0x84, reg.code, reg);
			b8ext(e, 0xD0, bit, reg);
			break;
		case 2: // RL
		case 3: // RR: INC and DEC set the zero flag and keep the carry
			carryToHost(c);
			b8ext(e, 0xD0, bit, reg);
			if (flags) {
				b8ext(e, 0xFE, 0, reg);
				b8ext(e, 0xFE, 1, reg);
			}
			break;
		case 4: // SLA
			b8ext(e, 0xD0, 4, reg);
			break;
		case 5: // SRA
			b8ext(e, 0xD0, 7, reg);
			break;
		case 6: // SWAP
			b8ext(e, 0xC0, 0, reg);
			e8(e, 4);
			b8ext(e, 0x84, reg.code, reg);
			break;
		default: // SRL
			b8ext(e, 0xD0, 5, reg);
			break;
		}
		if (flags) {
			xLahf(e);
			ahOp(c, X_AND, bit == 6 ? 0x40 : 0x41);
		}
		setN(c, false);
		break;
	case 1: // BIT: Z from the bit, H set, C kept
		if (flags) {
			xMovRR(e, 4, R8, RAX);
			xAluI(e, X_AND, 4, R(R8), 0x100);
			b8ext(e, 0xF6, 0, reg);
			e8(e, 1 << bit);
			xLahf(e);
			xAluI(e, X_AND, 4, R(RAX), 0x40FF);
			xAluRR(e, X_OR, 4, R(RAX), R8);
			ahOp(c, X_OR, 0x10);
		}
		setN(c, false);
		break;
	case 2: // RES
		b8ext(e, 0x80, X_AND, reg);
		e8(e, (uint8_t) ~(1 << bit));
		break;
	default: // SET
		b8ext(e, 0x80, X_OR, reg);
		e8(e, 1 << bit);
		break;
	}
}

// Pushes the word in edi.
static void emitPush(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_PUSH]);
	pendAdd(c, 2);
}

// Pops a word to esi.
static void emitPop(struct Compiler* c, const struct Inst* in) {
	callMem(c, in, c->jit->memRoutines[MEM_POP]);
	pendAdd(c, 2);
}

// SP plus a signed byte to dst, for ADD SP,e and LD HL,SP+e: H and C from the low byte's unsigned
// addition, Z and N clear.
static void emitSpOffset(struct Compiler* c, int dst, uint8_t offset) {
	struct Emitter* e = &c->e;
	if (live(c) & (F_Z | F_H | F_C)) {
		xMovRR(e, 4, RDI, R_SP);
		xAluI(e, X_ADD, 1, R(RDI), (int8_t) offset);
		xLahf(e);
		ahOp(c, X_AND, 0x11);
	}
	setN(c, false);
	xLea(e, 4, dst, M(R_SP, (int8_t) offset));
	xMovzx(e, dst, 2, R(dst));
	c->hostFlags = 0;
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

// Where in the console's state a work RAM instruction's operand is, for a patchable instruction to
// read as it runs (arqGBA's patchable loads and constants).
static int32_t operandAt(const struct Compiler* c, const struct Inst* in) {
	uint32_t const offset = c->block->ramOffset + (in->address - c->block->pc) + 1;
	return (int32_t) (offset >= GB_SIZE_WRAM ? OFF(hram) + (offset - GB_SIZE_WRAM) : OFF(wram) + offset);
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
			pairAddress(c, 2);
			emitRead(c, in);
			b8(e, 0x8A, guest8[dst], M(RSI, 0));
			pendAdd(c, 1);
		} else if (dst == 6) {
			storeByte(c, guest8[src]);
			pairAddress(c, 2);
			emitWrite(c, in);
			pendAdd(c, 1);
		} else if (dst != src) {
			b8(e, 0x8A, guest8[dst], R(guest8[src].code));
		}
		return;
	}
	if (op >= 0x80 && op < 0xC0) { // ALU A,r
		int src = op & 7;
		pendAdd(c, 1);
		if (src == 6) {
			pairAddress(c, 2);
			emitRead(c, in);
			pendAdd(c, 1);
			emitAlu(c, op >> 3 & 7, M(RSI, 0));
		} else {
			emitAlu(c, op >> 3 & 7, R(guest8[src].code));
		}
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
			xMovzx(e, pairReg[op >> 4], 2, M(R_GB, operandAt(c, in)));
		} else {
			xMovIKeepFlags(e, pairReg[op >> 4], in->imm);
		}
		break;
	case 0x02:
	case 0x12: // LD (BC),A and LD (DE),A
		pendAdd(c, 1);
		storeByte(c, guest8[7]);
		pairAddress(c, op >> 4);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x22:
	case 0x32: // LD (HL+),A and LD (HL-),A
		pendAdd(c, 1);
		storeByte(c, guest8[7]);
		pairAddress(c, 2);
		emitWrite(c, in);
		xAluI(e, op == 0x22 ? X_ADD : X_SUB, 2, R(RDX), 1);
		pendAdd(c, 1);
		break;
	case 0x0A:
	case 0x1A: // LD A,(BC) and LD A,(DE)
		pendAdd(c, 1);
		pairAddress(c, op >> 4);
		emitRead(c, in);
		b8(e, 0x8A, guest8[7], M(RSI, 0));
		pendAdd(c, 1);
		break;
	case 0x2A:
	case 0x3A: // LD A,(HL+) and LD A,(HL-)
		pendAdd(c, 1);
		pairAddress(c, 2);
		callMem(c, in, c->jit->memRoutines[gbColor(c->gb) ? MEM_READ : MEM_READ_STEP]);
		b8(e, 0x8A, guest8[7], M(RSI, 0));
		xAluI(e, op == 0x2A ? X_ADD : X_SUB, 2, R(RDX), 1);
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
			xMovRR(e, 4, RSI, pairReg[op >> 4]);
			xShiftI(e, X_SHR, 4, R(RSI), 8);
			xAluI(e, X_CMP, 4, R(RSI), 0xFE);
			uint8_t* skip = xJcc(e, CC_NE, NULL);
			xMovRR(e, 4, RSI, pairReg[op >> 4]);
			if (c->pending) {
				xLea(e, 4, R_CYC, M(R_CYC, c->pending));
			}
			xCall(e, c->jit->memRoutines[MEM_STEP]);
			gbJitRecordSite(c->jit, c->e.p, in->address + in->length);
			if (c->pending) {
				xLea(e, 4, R_CYC, M(R_CYC, -c->pending));
			}
			patchHere(e, skip);
			pendAdd(c, 1);
		}
		xAluI(e, op & 8 ? X_SUB : X_ADD, 2, R(pairReg[op >> 4]), 1);
		c->hostFlags = 0;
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
		pairAddress(c, 2);
		emitRead(c, in);
		xMovzx(e, RDI, 1, M(RSI, 0));
		pendAdd(c, 1);
		emitIncDec(c, scratch8, op & 1);
		storeByte(c, scratch8);
		pairAddress(c, 2);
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
			b8(e, 0x8A, guest8[op >> 3 & 7], M(R_GB, operandAt(c, in)));
		} else {
			e8(e, 0xB0 | guest8[op >> 3 & 7].code);
			e8(e, in->imm);
		}
		break;
	case 0x36: // LD (HL),n
		pendAdd(c, 2);
		if (in->patchable) {
			xMovzx(e, RDI, 1, M(R_GB, operandAt(c, in)));
			storeByte(c, scratch8);
		} else {
			xStoreI(e, 1, M(R_GB, OFF(jitByte)), in->imm);
		}
		pairAddress(c, 2);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x07: // RLCA
	case 0x0F: // RRCA
	case 0x17: // RLA
	case 0x1F: // RRA
		pendAdd(c, 1);
		if (op & 0x10) {
			carryToHost(c);
		}
		b8ext(e, 0xD0, op >> 3 & 3, guest8[7]);
		if (live(c) & (F_Z | F_H | F_C)) {
			// setc ah: C, with Z and H clear
			e8(e, 0x0F);
			e8(e, 0x92);
			e8(e, 0xC0 | AH);
		}
		setN(c, false);
		c->hostFlags = 0;
		break;
	case 0x08: // LD (nn),SP
		pendAdd(c, 3);
		xStore(e, 1, M(R_GB, OFF(jitByte)), R_SP);
		xMovIKeepFlags(e, RSI, in->imm);
		emitWrite(c, in);
		pendAdd(c, 1);
		xMovRR(e, 4, RDI, R_SP);
		xShiftI(e, X_SHR, 4, R(RDI), 8);
		storeByte(c, scratch8);
		xMovIKeepFlags(e, RSI, (uint16_t) (in->imm + 1));
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0x09:
	case 0x19:
	case 0x29:
	case 0x39: // ADD HL,rr: Z kept, H from bit 11, C from bit 15
		pendAdd(c, 2);
		xMovRR(e, 4, RSI, pairReg[op >> 4]);
		if (live(c) & (F_H | F_C)) {
			xMovRR(e, 4, RDI, RDX);
			xAluI(e, X_AND, 4, R(RDI), 0xFFF);
			xMovRR(e, 4, R8, RSI);
			xAluI(e, X_AND, 4, R(R8), 0xFFF);
			xAluRR(e, X_ADD, 4, R(RDI), R8);
			xAluI(e, X_AND, 4, R(RDI), 0x1000);
			xAluRR(e, X_ADD, 4, R(RDX), RSI);
			xMovRR(e, 4, R8, RDX);
			xShiftI(e, X_SHR, 4, R(R8), 8);
			xAluI(e, X_AND, 4, R(R8), 0x100);
			xAluI(e, X_AND, 4, R(RAX), 0x40FF);
			xAluRR(e, X_OR, 4, R(RAX), RDI);
			xAluRR(e, X_OR, 4, R(RAX), R8);
		} else {
			xAluRR(e, X_ADD, 4, R(RDX), RSI);
		}
		xMovzx(e, RDX, 2, R(RDX));
		setN(c, false);
		c->hostFlags = 0;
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
		xCall(e, c->jit->spillRoutine);
		xMovRR(e, 8, RDI, R_GB);
		callAbs(e, gbJitHelperDaa);
		xCall(e, c->jit->reloadRoutine);
		c->hostFlags = 0;
		break;
	case 0x2F: // CPL
		pendAdd(c, 1);
		b8ext(e, 0xF6, 2, guest8[7]);
		if (live(c) & F_H) {
			ahOp(c, X_OR, 0x10);
		}
		setN(c, true);
		c->hostFlags = 0;
		break;
	case 0x37: // SCF
		pendAdd(c, 1);
		ahOp(c, X_AND, 0x40);
		ahOp(c, X_OR, 0x01);
		setN(c, false);
		break;
	case 0x3F: // CCF
		pendAdd(c, 1);
		ahOp(c, X_AND, 0x41);
		ahOp(c, X_XOR, 0x01);
		setN(c, false);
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
		// taken by the run loop (attention).
		pendAdd(c, 1);
		emitPop(c, in);
		pendAdd(c, 1);
		flushPending(c);
		xStoreI(e, 1, M(R_GB, OFF(cpu.ime)), 1);
		xMovzx(e, R8, 1, M(R_GB, OFF(ie)));
		xMovzx(e, R9, 1, M(R_GB, OFF(ifl)));
		xAluRR(e, X_AND, 4, R(R8), R9);
		xTestI(e, 4, R(R8), 0x1F);
		c->hostFlags = 0;
		uint8_t* waiting = xJcc(e, CC_NE, NULL);
		xJmp(e, c->jit->dispatchPc);
		patchHere(e, waiting);
		xStoreI(e, 1, M(R_GB, OFF(attention)), 1);
		xJmp(e, c->jit->lookupMiss);
		break;
	}
	case 0xC1:
	case 0xD1:
	case 0xE1: // POP rr
		pendAdd(c, 1);
		emitPop(c, in);
		xMovRR(e, 4, pairReg[op >> 4 & 3], RSI);
		break;
	case 0xF1: // POP AF
		pendAdd(c, 1);
		emitPop(c, in);
		xMovRR(e, 4, RDI, RSI);
		xAluI(e, X_AND, 4, R(RDI), 0xF0);
		emitUnpackFlags(e);
		xShiftI(e, X_SHR, 4, R(RSI), 8);
		xMovRR(e, 4, RAX, RSI);
		xAluRR(e, X_OR, 4, R(RAX), RDI);
		c->hostFlags = 0;
		break;
	case 0xC5:
	case 0xD5:
	case 0xE5: // PUSH rr
		pendAdd(c, 2);
		xMovRR(e, 4, RDI, pairReg[op >> 4 & 3]);
		emitPush(c, in);
		break;
	case 0xF5: // PUSH AF
		pendAdd(c, 2);
		emitPackFlags(e);
		xMovzx(e, R8, 1, R(RAX));
		xShiftI(e, X_SHL, 4, R(R8), 8);
		xAluRR(e, X_OR, 4, R(RDI), R8);
		c->hostFlags = 0;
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
		xMovRR(e, 4, RSI, RDX);
		emitIndirect(c);
		break;
	case 0xC4:
	case 0xCC:
	case 0xD4:
	case 0xDC: // CALL cc,nn
		pendAdd(c, 3);
		skip = beginCond(c, op >> 3 & 3, &pending);
		pendAdd(c, 1);
		xMovIKeepFlags(e, RDI, next);
		emitPush(c, in);
		emitDirectBranch(c, in->imm);
		elseCond(c, in, skip, pending);
		break;
	case 0xCD: // CALL nn
		pendAdd(c, 4);
		xMovIKeepFlags(e, RDI, next);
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
		xMovIKeepFlags(e, RDI, next);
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
			emitAlu(c, op >> 3 & 7, M(R_GB, operandAt(c, in)));
		} else {
			emitAluImm(c, op >> 3 & 7, in->imm);
		}
		break;
	case 0xCB: {
		int r = in->cb & 7;
		pendAdd(c, 2);
		if (r != 6) {
			emitPrefixed(c, in->cb, guest8[r]);
			break;
		}
		pairAddress(c, 2);
		emitRead(c, in);
		xMovzx(e, RDI, 1, M(RSI, 0));
		pendAdd(c, 1);
		emitPrefixed(c, in->cb, scratch8);
		if (in->cb >> 6 != 1) {
			storeByte(c, scratch8);
			pairAddress(c, 2);
			emitWrite(c, in);
			pendAdd(c, 1);
		}
		break;
	}
	case 0xE0: // LDH (n),A
		pendAdd(c, 2);
		if (in->patchable) {
			storeByte(c, guest8[7]);
			xMovzx(e, RSI, 1, M(R_GB, operandAt(c, in)));
			xAluI(e, X_OR, 4, R(RSI), 0xFF00);
			c->hostFlags = 0;
			emitWrite(c, in);
		} else if (hramAccess(in)) {
			// A byte compiled code was made from goes to gbWrite, as in the memory routine.
			flushPending(c);
			xLoad(e, 8, R8, M(R_GB, OFF(jitCode)));
			xAluI(e, X_CMP, 1, M(R8, GB_SIZE_WRAM + in->imm - 0x80), 0);
			uint8_t* marked = xJcc(e, CC_NE, NULL);
			xStore(e, 1, M(R_GB, OFF(hram) + in->imm - 0x80), RAX);
			uint8_t* done = xJmp(e, NULL);
			patchHere(e, marked);
			storeByte(c, guest8[7]);
			xMovI(e, RSI, 0xFF00 | in->imm);
			callMem(c, in, c->jit->slowRoutines[MEM_WRITE]);
			patchHere(e, done);
			c->hostFlags = 0;
		} else {
			storeByte(c, guest8[7]);
			xMovIKeepFlags(e, RSI, 0xFF00 | in->imm);
			callMem(c, in, c->jit->slowRoutines[MEM_WRITE]);
		}
		pendAdd(c, 1);
		break;
	case 0xF0: // LDH A,(n)
		pendAdd(c, 2);
		if (in->patchable) {
			xMovzx(e, RSI, 1, M(R_GB, operandAt(c, in)));
			xAluI(e, X_OR, 4, R(RSI), 0xFF00);
			c->hostFlags = 0;
			emitRead(c, in);
			b8(e, 0x8A, guest8[7], M(RSI, 0));
		} else if (hramAccess(in)) {
			xLoad(e, 1, RAX, M(R_GB, OFF(hram) + in->imm - 0x80));
		} else if ((in->imm == 0x41 || in->imm == 0x44) && c->gb->cart.mapper != GB_MEGADUCK) {
			callMem(c, in, in->imm == 0x41 ? c->jit->statRoutine : c->jit->lyRoutine);
			b8(e, 0x8A, guest8[7], M(RSI, 0));
		} else {
			xMovIKeepFlags(e, RSI, 0xFF00 | in->imm);
			callMem(c, in, c->jit->slowRoutines[MEM_READ]);
			b8(e, 0x8A, guest8[7], M(RSI, 0));
		}
		pendAdd(c, 1);
		break;
	case 0xE2: // LD (C),A
		pendAdd(c, 1);
		storeByte(c, guest8[7]);
		highAddress(c);
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0xF2: // LD A,(C)
		pendAdd(c, 1);
		highAddress(c);
		emitRead(c, in);
		b8(e, 0x8A, guest8[7], M(RSI, 0));
		pendAdd(c, 1);
		break;
	case 0xEA: // LD (nn),A
		pendAdd(c, 3);
		storeByte(c, guest8[7]);
		if (in->patchable) {
			xMovzx(e, RSI, 2, M(R_GB, operandAt(c, in)));
		} else {
			xMovIKeepFlags(e, RSI, in->imm);
		}
		emitWrite(c, in);
		pendAdd(c, 1);
		break;
	case 0xFA: // LD A,(nn)
		pendAdd(c, 3);
		if (in->patchable) {
			xMovzx(e, RSI, 2, M(R_GB, operandAt(c, in)));
		} else {
			xMovIKeepFlags(e, RSI, in->imm);
		}
		emitRead(c, in);
		b8(e, 0x8A, guest8[7], M(RSI, 0));
		pendAdd(c, 1);
		break;
	case 0xE8: // ADD SP,e
		pendAdd(c, 2);
		emitSpOffset(c, R_SP, in->imm);
		pendAdd(c, 2);
		break;
	case 0xF8: // LD HL,SP+e
		pendAdd(c, 2);
		emitSpOffset(c, RDX, in->imm);
		pendAdd(c, 1);
		break;
	case 0xF9: // LD SP,HL
		pendAdd(c, 2);
		xMovRR(e, 4, R_SP, RDX);
		break;
	case 0xFB: { // EI, with what comes before the instruction after it (gbJitHelperEi)
		const struct Inst* after = &c->insts[c->cur + 1];
		pendAdd(c, 1);
		flushPending(c);
		xCall(e, c->jit->spillRoutine);
		xMovRR(e, 8, RDI, R_GB);
		xMovI(e, RSI, instCycles(after) * c->M);
		callAbs(e, gbJitHelperEi);
		xMovRR(e, 4, R9, RAX);
		xCall(e, c->jit->reloadRoutine);
		xTest(e, 4, R(R9), R9);
		skip = xJcc(e, CC_E, NULL);
		xStoreI(e, 4, M(R_GB, OFF(exitPc)), after->address);
		xStoreI(e, 4, M(R_GB, OFF(exitReason)), EXIT_LOOKUP);
		xJmp(e, c->jit->exitRoutine);
		patchHere(e, skip);
		c->hostFlags = 0;
		break;
	}
	case 0xF3: // DI
		pendAdd(c, 1);
		xStoreI(e, 1, M(R_GB, OFF(cpu.ime)), 0);
		xStoreI(e, 1, M(R_GB, OFF(cpu.imePending)), 0);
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
	c->hostFlags = 0;
	xLoad(e, 4, RSI, M(R_GB, operandAt(c, in) - 1));
	uint8_t* to[MAX_FORMS];
	for (int i = 0; i < poly->count; ++i) {
		xMovRR(e, 4, RDI, RSI);
		xAluI(e, X_AND, 4, R(RDI), (int32_t) poly->masks[i]);
		xAluI(e, X_CMP, 4, R(RDI), (int32_t) (poly->ops[i] & poly->masks[i]));
		to[i] = xJcc(e, CC_E, NULL);
	}
	emitLinkTo(c, (c->block->key & ~0xFFFFu) | in->address);
	c->links[c->linkCount - 1].formMiss = true;
	uint8_t* join[MAX_FORMS];
	int joins = 0;
	for (int i = 0; i < poly->count; ++i) {
		const struct Inst* form = &poly->forms[i];
		patchHere(e, to[i]);
		resetPending(c);
		c->hostFlags = 0;
		if (jitStepOnly(form)) {
			xStoreI(e, 4, M(R_GB, OFF(exitPc)), in->address);
			xStoreI(e, 4, M(R_GB, OFF(exitReason)), EXIT_STEP);
			xJmp(e, c->jit->exitRoutine);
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
		join[joins++] = xJmp(e, NULL);
	}
	for (int i = 0; i < joins; ++i) {
		patchHere(e, join[i]);
	}
	resetPending(c);
	c->hostFlags = 0;
}

static void emitInst(struct Compiler* c, int index) {
	const struct Inst* in = &c->insts[index];
	c->cur = index;
	if (c->careful) {
		// Enters here between instructions, with the flags in ah and r13d and nothing pending.
		c->block->entries[index] = c->e.p;
		emitCheck(c, index, 0);
		c->stubs[c->stubCount - 1].resume = c->e.p;
	} else if (c->checkpoint[index]) {
		emitCheck(c, index, ahead(c, index));
	}
	if (!isTerminator(in)) {
		c->hostFlags = 0;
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
	xAluI(e, X_CMP, 4, M(R_GB, OFF(idleMark)), (int32_t) c->block->key);
	again[count++] = xJcc(e, CC_NE, NULL);
	xLoad(e, 4, RSI, M(R_GB, OFF(eventRuns)));
	xAluRM(e, X_CMP, 4, RSI, M(R_GB, OFF(idleRuns)));
	again[count++] = xJcc(e, CC_NE, NULL);
	xLoad(e, 4, RSI, M(R_GB, OFF(jitLimit)));
	xAluRM(e, X_CMP, 4, RSI, M(R_GB, OFF(idleNext)));
	again[count++] = xJcc(e, CC_NE, NULL);
	xTestI(e, 1, M(R_GB, OFF(dma.active)), 0xFF);
	again[count++] = xJcc(e, CC_NE, NULL);
	// r8d = one time round, edi = the dots before the limit minus one.
	xMovRR(e, 4, R8, R_CYC);
	xAluRM(e, X_SUB, 4, R8, M(R_GB, OFF(idleCycles)));
	again[count++] = xJcc(e, CC_LE, NULL);
	xMovRR(e, 4, RDI, R_CYC);
	xNot(e, 4, R(RDI));
	for (int i = 0; i < c->idleLoadCount; ++i) {
		const struct IdleLoad* load = &c->idleLoads[i];
		uint8_t* ram[3];
		int rams = 0;
		if (load->base != IDLE_FIXED) {
			switch (load->base) {
			case IDLE_BC:
				xMovRR(e, 4, RSI, RBX);
				break;
			case IDLE_DE:
				xMovRR(e, 4, RSI, RCX);
				break;
			case IDLE_HL:
				xMovRR(e, 4, RSI, RDX);
				break;
			default:
				xMovzx(e, RSI, 1, R(RBX));
				xAluI(e, X_OR, 4, R(RSI), 0xFF00);
				break;
			}
			xAluI(e, X_CMP, 4, R(RSI), 0xC000);
			uint8_t* low = xJcc(e, CC_B, NULL);
			xAluI(e, X_CMP, 4, R(RSI), 0xE000);
			ram[rams++] = xJcc(e, CC_B, NULL);
			xAluI(e, X_CMP, 4, R(RSI), 0xFF80);
			uint8_t* io = xJcc(e, CC_B, NULL);
			xAluI(e, X_CMP, 4, R(RSI), 0xFFFF);
			ram[rams++] = xJcc(e, CC_B, NULL);
			patchHere(e, low);
			again[count++] = xJmp(e, NULL);
			patchHere(e, io);
			xAluI(e, X_CMP, 4, R(RSI), 0xFF41);
			uint8_t* stat = xJcc(e, CC_E, NULL);
			xAluI(e, X_CMP, 4, R(RSI), 0xFF44);
			again[count++] = xJcc(e, CC_NE, NULL);
			patchHere(e, stat);
		}
		xLoad(e, 4, RSI, M(R_GB, OFF(ppu.nextAt)));
		xAluRM(e, X_CMP, 4, RSI, M(R_GB, OFF(idleStable)));
		again[count++] = xJcc(e, CC_NE, NULL);
		xTestI(e, 1, M(R_GB, OFF(ppu.lcdc)), 0x80);
		ram[rams++] = xJcc(e, CC_E, NULL);
		xAluRM(e, X_SUB, 4, RSI, M(R_GB, OFF(jitLimit)));
		xAluRR(e, X_SUB, 4, R(RSI), R_CYC);
		xAluI(e, X_SUB, 4, R(RSI), 1);
		xAluRR(e, X_CMP, 4, R(RSI), RDI);
		uint8_t* later = xJcc(e, CC_GE, NULL);
		xMovRR(e, 4, RDI, RSI);
		patchHere(e, later);
		for (int r = 0; r < rams; ++r) {
			patchHere(e, ram[r]);
		}
	}
	xTest(e, 4, R(RDI), RDI);
	again[count++] = xJcc(e, CC_S, NULL);
	// eax and edx hold A, the flags and HL.
	xMovRR(e, 4, R9, RAX);
	xMovRR(e, 4, R10, RDX);
	xMovRR(e, 4, RAX, RDI);
	xAluRR(e, X_XOR, 4, R(RDX), RDX);
	xDiv(e, 4, R(R8));
	xImul(e, 4, RAX, R(R8));
	xAluRR(e, X_ADD, 4, R(R_CYC), RAX);
	xMovRR(e, 4, RAX, R9);
	xMovRR(e, 4, RDX, R10);
	for (int i = 0; i < count; ++i) {
		patchHere(e, again[i]);
	}
	xStoreI(e, 4, M(R_GB, OFF(idleMark)), 0);
	xStore(e, 4, M(R_GB, OFF(idleCycles)), R_CYC);
	xLoad(e, 4, RSI, M(R_GB, OFF(eventRuns)));
	xStore(e, 4, M(R_GB, OFF(idleRuns)), RSI);
	xLoad(e, 4, RSI, M(R_GB, OFF(jitLimit)));
	xStore(e, 4, M(R_GB, OFF(idleNext)), RSI);
	if (c->idleLoadCount) {
		xLoad(e, 4, RSI, M(R_GB, OFF(ppu.nextAt)));
		xStore(e, 4, M(R_GB, OFF(idleStable)), RSI);
	}
}

// An idle loop's head (gbJitIsIdleHead): once events have run since the run loop last looked at it,
// it leaves for the run loop to look again. As arqGBA's emitIdleHead.
static void emitIdleHead(struct Compiler* c) {
	struct Emitter* e = &c->e;
	xLoad(e, 4, RSI, M(R_GB, OFF(eventRuns)));
	xAluRM(e, X_CMP, 4, RSI, M(R_GB, OFF(idleHeadRuns)));
	uint8_t* same = xJcc(e, CC_E, NULL);
	xStoreI(e, 4, M(R_GB, OFF(exitPc)), c->insts[0].address);
	xStoreI(e, 4, M(R_GB, OFF(exitReason)), EXIT_LOOKUP);
	xJmp(e, c->jit->exitRoutine);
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
			xStoreI(&c.e, 4, M(R_GB, OFF(exitPc)), next);
			xStoreI(&c.e, 4, M(R_GB, OFF(exitReason)), EXIT_STEP);
			xJmp(&c.e, jit->exitRoutine);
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
			xLea(e, 4, R_CYC, M(R_CYC, stub->pending));
		}
		if (!block->careful) {
			// Continues in the careful copy from the same instruction, once there is one.
			struct Link* link = &c.links[c.linkCount];
			c.linkSites[c.linkCount++] = xJmp(e, NULL);
			*link = (struct Link) { .targetKey = block->key + (uint32_t) (stub->pc - block->pc), .careful = true, .index = stub->index, .from = block };
			continue;
		}
		// What comes before an instruction runs (events, an interrupt taken), and the copy goes on if
		// the CPU is still to run this instruction.
		xCall(e, jit->spillRoutine);
		xMovRR(e, 8, RDI, R_GB);
		xMovI64(e, RSI, (uint64_t) (uintptr_t) block);
		xMovI(e, RDX, stub->pc);
		callAbs(e, gbJitHelperCareful);
		xMovRR(e, 4, R9, RAX);
		xCall(e, jit->reloadRoutine);
		xTest(e, 4, R(R9), R9);
		xJcc(e, CC_E, stub->resume);
		xAluI(e, X_CMP, 4, R(R9), CAREFUL_GOTO);
		uint8_t* leave = xJcc(e, CC_NE, NULL);
		xMovzx(e, RSI, 2, M(R_GB, OFF(cpu.pc)));
		xJmp(e, jit->dispatchPc);
		patchHere(e, leave);
		xStoreI(e, 4, M(R_GB, OFF(exitReason)), EXIT_EXACT);
		xJmp(e, jit->exitRoutine);
	}
	block->outCount = c.linkCount;
	block->out = malloc((size_t) (c.linkCount ? c.linkCount : 1) * sizeof(*block->out));
	memcpy(block->out, c.links, (size_t) c.linkCount * sizeof(*block->out));
	for (int i = 0; i < block->outCount; ++i) {
		struct Link* link = &block->out[i];
		link->site = c.linkSites[i];
		link->stub = e->p;
		xMovI64(e, RSI, (uint64_t) (uintptr_t) link);
		xJmp(e, jit->exitLinkRoutine);
	}
	if (e->p > e->end) {
		abandon(&c);
		return false;
	}
	for (int i = 0; i < block->outCount; ++i) {
		patchRel32(block->out[i].site, block->out[i].stub);
	}
	if (!c.careful) {
		jit->codeNext = bodyEnd;
	}
	gbJitNameBlock(block, bodyEnd, cold, e->p);
	jit->coldNext = e->p;
	return true;
}

const struct GbJitBackend gbNativeBackend = { backendInit, backendCompile, backendPatchJump, backendReset };

#endif
