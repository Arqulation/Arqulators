/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "../jit-internal.h"

#if GB_JIT_BACKEND && defined(ARQ_GB_IR)

#include "../../ir/ir.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// An experiment: the recompiler's backend through the IR (arqulators/ir). The front end here turns
// SM83 instructions into IR, with the same cycle counting, checks, links and careful copies as the
// x86-64 backend (x64/backend.c), whose layout this follows; ir.c cleans the IR up; and it then runs
// on the IR interpreter (ir/interp.c) or, with ARQ_GB_IR_X64, is turned into x86-64 (ir/x64.c).
//
// The SM83's registers are the console's own fields (cpu.a and the rest); its flags are four bytes,
// irFlags (Z, N, H, C), unpacked from cpu.f on the way in and packed on the way out, so that the IR's
// passes can drop a flag nothing reads.

#define OFF(field) ((int32_t) offsetof(struct GB, field))

enum {
	FZ,
	FN,
	FH,
	FC,
};

// The guest ops.
enum GbOp {
	// d = the byte at the address in a; imm2 the PC after the instruction
	GB_READ = IR_GUEST,
	// The byte in b to the address in a
	GB_WRITE,
	// d = the I/O register imm, and a to it: straight to gbRead and gbWrite
	GB_READIO,
	GB_WRITEIO,
	// a to high RAM's byte imm (FF80 up), unless compiled code was made from it
	GB_WRITEHRAM,
	// d = STAT or LY (imm), read as the PPU has them while it has nothing to catch up
	GB_PPUREAD,
	// The word in a pushed below the SP in b; d = the word popped at the SP in a
	GB_PUSH,
	GB_POP,
	GB_DAA,
	// EI with the instruction after it: imm its dots, imm2 its address
	GB_EI,
	// RETI to the address in a
	GB_RETI,
	// Goes on at the address in a
	GB_DISPATCH,
	// Leaves with reason imm at PC imm2
	GB_EXIT,
	// An unlinked branch's way out: the link is ptr (d its number while compiling)
	GB_EXITLINK,
	// A careful copy's check: the helper at PC d in the block ptr
	GB_CAREFUL,
	// A waiting loop's skip (ptr: struct IdleSkip), and an idle loop head's check (PC imm2)
	GB_IDLESKIP,
	GB_IDLEHEAD,
	GB_OPS_END,
};

static const uint16_t gbOpFlags[GB_OPS_END - IR_GUEST] = {
	[GB_READ - IR_GUEST] = IR_DEF | IR_USE_A | IR_EFFECT,
	[GB_WRITE - IR_GUEST] = IR_USE_A | IR_USE_B | IR_EFFECT | IR_WRITES_MEM,
	[GB_READIO - IR_GUEST] = IR_DEF | IR_EFFECT,
	[GB_WRITEIO - IR_GUEST] = IR_USE_A | IR_EFFECT | IR_WRITES_MEM,
	[GB_WRITEHRAM - IR_GUEST] = IR_USE_A | IR_EFFECT | IR_WRITES_MEM,
	[GB_PPUREAD - IR_GUEST] = IR_DEF | IR_EFFECT,
	[GB_PUSH - IR_GUEST] = IR_USE_A | IR_USE_B | IR_EFFECT | IR_WRITES_MEM,
	[GB_POP - IR_GUEST] = IR_DEF | IR_USE_A | IR_EFFECT,
	[GB_DAA - IR_GUEST] = IR_BARRIER | IR_EFFECT,
	[GB_EI - IR_GUEST] = IR_BARRIER | IR_EXITS | IR_EFFECT,
	[GB_RETI - IR_GUEST] = IR_USE_A | IR_EXITS | IR_ENDS | IR_EFFECT,
	[GB_DISPATCH - IR_GUEST] = IR_USE_A | IR_EXITS | IR_ENDS | IR_EFFECT,
	[GB_EXIT - IR_GUEST] = IR_EXITS | IR_ENDS | IR_EFFECT,
	[GB_EXITLINK - IR_GUEST] = IR_EXITS | IR_ENDS | IR_EFFECT,
	[GB_CAREFUL - IR_GUEST] = IR_BARRIER | IR_EXITS | IR_EFFECT,
	[GB_IDLESKIP - IR_GUEST] = IR_BARRIER | IR_EFFECT,
	[GB_IDLEHEAD - IR_GUEST] = IR_EXITS | IR_EFFECT,
};

static const char* const gbOpNames[GB_OPS_END - IR_GUEST] = {
	"read", "write", "readio", "writeio", "writehram", "ppuread", "push", "pop", "daa", "ei", "reti",
	"dispatch", "exit", "exitlink", "careful", "idleskip", "idlehead",
};

static bool gbIsReg(int32_t offset, int size) {
	return (offset >= OFF(cpu) && offset + size <= OFF(cpu) + (int32_t) sizeof(struct GBCpu)) ||
	       (offset >= OFF(irFlags) && offset + size <= OFF(irFlags) + 4);
}

static const uint8_t gbOpBits[GB_OPS_END - IR_GUEST] = {
	[GB_READ - IR_GUEST] = 8,
	[GB_READIO - IR_GUEST] = 8,
	[GB_PPUREAD - IR_GUEST] = 8,
	[GB_POP - IR_GUEST] = 16,
};

static const struct IrGuestInfo gbGuest = { gbOpFlags, GB_OPS_END - IR_GUEST, gbOpNames, gbIsReg, gbOpBits };

// The SM83's B, C, D, E, H, L, (HL), A.
static const int32_t regOff[8] = {
	OFF(cpu.b), OFF(cpu.c), OFF(cpu.d), OFF(cpu.e), OFF(cpu.h), OFF(cpu.l), -1, OFF(cpu.a),
};

struct IdleSkip {
	uint32_t key;
	int count;
	struct IdleLoad loads[4];
};

// Block compiler.

struct Stub {
	int label;
	int resume;
	uint16_t pc;
	int pending;
	int index;
};

struct Compiler {
	struct Jit* jit;
	struct GB* gb;
	struct Block* block;
	struct IrBlock* ir;
	struct Inst* insts;
	int count;
	int M;
	bool careful;
	uint8_t liveAfter[MAX_BLOCK_INSTS];
	bool checkpoint[MAX_BLOCK_INSTS + 1];
	int cur;
	int pending;
	struct Stub stubs[MAX_BLOCK_INSTS + 2];
	int stubCount;
	struct Link links[3 * MAX_BLOCK_INSTS + 16];
	int linkCount;
	uint32_t idleExit;
	struct IdleLoad idleLoads[4];
	int idleLoadCount;
};

#include "../jit-compile.h"
#include "../jit-layout.h"

// Diagnostics: ARQ_IR_DUMP prints each block's IR; ARQ_IR_STATS the IR's sizes when let go.
static struct {
	bool read;
	bool dump;
	bool stats;
} irDebug;

// Running.

static void packFlags(struct GB* gb) {
	gb->cpu.f = (uint8_t) (gb->irFlags[FZ] << 7 | gb->irFlags[FN] << 6 | gb->irFlags[FH] << 5 | gb->irFlags[FC] << 4);
}

static void unpackFlags(struct GB* gb) {
	uint8_t f = gb->cpu.f;
	gb->irFlags[FZ] = f >> 7 & 1;
	gb->irFlags[FN] = f >> 6 & 1;
	gb->irFlags[FH] = f >> 5 & 1;
	gb->irFlags[FC] = f >> 4 & 1;
}

static inline void spill(struct GB* gb, const struct IrRun* r) {
	gb->now = gb->jitLimit + (uint32_t) r->cyc;
}

static inline void reload(struct GB* gb, struct IrRun* r) {
	r->cyc = (int32_t) (gb->now - gb->jitLimit);
}

static const struct IrInst* irLeave(struct GB* gb, struct IrRun* r, int reason, uint32_t pc, bool setPc) {
	if (setPc) {
		gb->exitPc = pc;
	}
	gb->exitReason = reason;
	spill(gb, r);
	packFlags(gb);
	r->exitCode = reason;
	return NULL;
}

static const struct IrInst* dispatch(struct GB* gb, struct IrRun* r, uint32_t pc) {
	pc &= 0xFFFF;
	uint32_t key = gb->jitPageKey[pc >> 12];
	if (key != ~0u) {
		key |= pc | (uint32_t) (gb->mcycle & 2) << 15;
		const struct LookupEntry* entry = &gb->jitLookup[lookupHash(key)];
		if (entry->key == key) {
			return entry->entry;
		}
	}
	return irLeave(gb, r, EXIT_LOOKUP, pc, true);
}

static uint8_t slowRead(struct GB* gb, struct IrRun* r, uint32_t address, uint32_t pc) {
	spill(gb, r);
	gb->cpu.pc = (uint16_t) pc;
	gbJitSlowRead(gb, address);
	reload(gb, r);
	return gb->jitByte;
}

static void slowWrite(struct GB* gb, struct IrRun* r, uint32_t address, uint8_t value, uint32_t pc) {
	spill(gb, r);
	gb->cpu.pc = (uint16_t) pc;
	gb->jitByte = value;
	gbJitSlowWrite(gb, address);
	reload(gb, r);
}

static inline uint8_t readByte(struct GB* gb, struct IrRun* r, uint32_t address, uint32_t pc) {
	const uint8_t* page = gb->readMap[address >> 12];
	if (page) {
		return page[address & 0xFFF];
	}
	if (address >= 0xFF80 && address != 0xFFFF) {
		return gb->hram[address - 0xFF80];
	}
	return slowRead(gb, r, address, pc);
}

static inline void writeByte(struct GB* gb, struct IrRun* r, uint32_t address, uint8_t value, uint32_t pc) {
	uint8_t* page = gb->jitWriteMap[address >> 12];
	if (page) {
		if (!gb->jitCodeMap[address >> 12][address & 0xFFF]) {
			page[address & 0xFFF] = value;
			return;
		}
	} else if (address >= 0xFF80 && address != 0xFFFF && !gb->jitCode[GB_SIZE_WRAM + address - 0xFF80]) {
		gb->hram[address - 0xFF80] = value;
		return;
	}
	slowWrite(gb, r, address, value, pc);
}

static uint16_t load16(const uint8_t* p) {
	return (uint16_t) (p[0] | p[1] << 8);
}

static void push(struct GB* gb, struct IrRun* r, uint32_t value, uint32_t sp, uint32_t pc) {
	uint32_t const lower = (sp - 2) & 0xFFFF;
	uint8_t* page = gb->jitWriteMap[lower >> 12];
	uint32_t const off = lower & 0xFFF;
	if (page) {
		const uint8_t* marks = gb->jitCodeMap[lower >> 12];
		if (off != 0xFFF && !load16(marks + off)) {
			page[off] = (uint8_t) value;
			page[off + 1] = (uint8_t) (value >> 8);
			return;
		}
	} else if (lower >= 0xFF80 && lower <= 0xFFFD && !load16(gb->jitCode + GB_SIZE_WRAM + lower - 0xFF80)) {
		gb->hram[lower - 0xFF80] = (uint8_t) value;
		gb->hram[lower - 0xFF80 + 1] = (uint8_t) (value >> 8);
		return;
	}
	spill(gb, r);
	gb->cpu.pc = (uint16_t) pc;
	gb->cpu.sp = (uint16_t) sp;
	gbJitSlowPush(gb, value & 0xFFFF);
	reload(gb, r);
}

static uint32_t pop(struct GB* gb, struct IrRun* r, uint32_t sp, uint32_t pc) {
	sp &= 0xFFFF;
	const uint8_t* page = gb->readMap[sp >> 12];
	uint32_t const off = sp & 0xFFF;
	if (page) {
		if (off != 0xFFF) {
			return load16(page + off);
		}
	} else if (sp >= 0xFF80 && sp <= 0xFFFD) {
		return load16(gb->hram + sp - 0xFF80);
	}
	spill(gb, r);
	gb->cpu.pc = (uint16_t) pc;
	gb->cpu.sp = (uint16_t) sp;
	gbJitSlowPop(gb, 0);
	reload(gb, r);
	return gb->jitWord;
}

// STAT and LY as x64/backend.c's emitPpuRead reads them.
static uint8_t ppuRead(struct GB* gb, struct IrRun* r, uint8_t reg, uint32_t pc) {
	uint32_t const now = gb->jitLimit + (uint32_t) r->cyc;
	if (!gb->dma.active && (int32_t) (now - gb->nextEvent) < 0) {
		bool const on = gb->ppu.lcdc & 0x80;
		if (!on || (int32_t) (now - gb->ppu.nextAt) < 0) {
			if (reg == 0x44) {
				return gb->ppu.ly;
			}
			uint8_t stat = (uint8_t) ((gb->ppu.stat & 0x78) | 0x80 | gb->ppu.coincidence << 2);
			if (on) {
				stat |= gb->ppu.mode;
			}
			return stat;
		}
	}
	return slowRead(gb, r, 0xFF00 | reg, pc);
}

// x64/backend.c's emitIdleSkip, in C.
static void idleSkip(struct GB* gb, struct IrRun* r, const struct IdleSkip* skip) {
	int32_t cyc = r->cyc;
	if (gb->idleMark != skip->key || gb->eventRuns != gb->idleRuns || gb->jitLimit != gb->idleNext || gb->dma.active) {
		goto again;
	}
	if (cyc <= gb->idleCycles) {
		goto again;
	}
	int32_t const round = cyc - gb->idleCycles;
	int32_t room = ~cyc;
	for (int i = 0; i < skip->count; ++i) {
		const struct IdleLoad* load = &skip->loads[i];
		if (load->base != IDLE_FIXED) {
			uint32_t address;
			switch (load->base) {
			case IDLE_BC:
				address = (uint32_t) gb->cpu.b << 8 | gb->cpu.c;
				break;
			case IDLE_DE:
				address = (uint32_t) gb->cpu.d << 8 | gb->cpu.e;
				break;
			case IDLE_HL:
				address = (uint32_t) gb->cpu.h << 8 | gb->cpu.l;
				break;
			default:
				address = 0xFF00 | gb->cpu.c;
				break;
			}
			if (address < 0xC000) {
				goto again;
			}
			if (address < 0xE000) {
				continue;
			}
			if (address >= 0xFF80) {
				if (address < 0xFFFF) {
					continue;
				}
				goto again;
			}
			if (address != 0xFF41 && address != 0xFF44) {
				goto again;
			}
		}
		if (gb->ppu.nextAt != gb->idleStable) {
			goto again;
		}
		if (!(gb->ppu.lcdc & 0x80)) {
			continue;
		}
		int32_t const before = (int32_t) (gb->ppu.nextAt - gb->jitLimit) - cyc - 1;
		if (before < room) {
			room = before;
		}
	}
	if (room < 0) {
		goto again;
	}
	cyc += (int32_t) ((uint32_t) room / (uint32_t) round * (uint32_t) round);
again:
	r->cyc = cyc;
	gb->idleMark = 0;
	gb->idleCycles = cyc;
	gb->idleRuns = gb->eventRuns;
	gb->idleNext = gb->jitLimit;
	if (skip->count) {
		gb->idleStable = gb->ppu.nextAt;
	}
}

static const struct IrInst* gbGuestOp(struct IrRun* r, const struct IrInst* in) {
	struct GB* gb = r->guest;
	uint32_t* t = r->t;
	switch (in->op) {
	case GB_READ:
		t[in->d] = readByte(gb, r, t[in->a] & 0xFFFF, (uint32_t) in->imm2);
		return in + 1;
	case GB_WRITE:
		writeByte(gb, r, t[in->a] & 0xFFFF, (uint8_t) t[in->b], (uint32_t) in->imm2);
		return in + 1;
	case GB_READIO:
		t[in->d] = slowRead(gb, r, (uint32_t) in->imm, (uint32_t) in->imm2);
		return in + 1;
	case GB_WRITEIO:
		slowWrite(gb, r, (uint32_t) in->imm, (uint8_t) t[in->a], (uint32_t) in->imm2);
		return in + 1;
	case GB_WRITEHRAM:
		if (gb->jitCode[GB_SIZE_WRAM + in->imm - 0x80]) {
			slowWrite(gb, r, 0xFF00 | (uint32_t) in->imm, (uint8_t) t[in->a], (uint32_t) in->imm2);
		} else {
			gb->hram[in->imm - 0x80] = (uint8_t) t[in->a];
		}
		return in + 1;
	case GB_PPUREAD:
		t[in->d] = ppuRead(gb, r, (uint8_t) in->imm, (uint32_t) in->imm2);
		return in + 1;
	case GB_PUSH:
		push(gb, r, t[in->a], t[in->b] & 0xFFFF, (uint32_t) in->imm2);
		return in + 1;
	case GB_POP:
		t[in->d] = pop(gb, r, t[in->a], (uint32_t) in->imm2);
		return in + 1;
	case GB_DAA:
		spill(gb, r);
		packFlags(gb);
		gbJitHelperDaa(gb);
		unpackFlags(gb);
		reload(gb, r);
		return in + 1;
	case GB_EI: {
		spill(gb, r);
		int const result = gbJitHelperEi(gb, (uint32_t) in->imm);
		reload(gb, r);
		if (result) {
			return irLeave(gb, r, EXIT_LOOKUP, (uint32_t) in->imm2, true);
		}
		return in + 1;
	}
	case GB_RETI: {
		uint32_t const pc = t[in->a] & 0xFFFF;
		gb->cpu.ime = true;
		if (gb->ie & gb->ifl & 0x1F) {
			gb->attention = true;
			return irLeave(gb, r, EXIT_LOOKUP, pc, true);
		}
		return dispatch(gb, r, pc);
	}
	case GB_DISPATCH:
		return dispatch(gb, r, t[in->a]);
	case GB_EXIT:
		return irLeave(gb, r, in->imm, (uint32_t) in->imm2, true);
	case GB_EXITLINK: {
		struct Link* link = in->ptr;
		gb->exitLink = link;
		return irLeave(gb, r, EXIT_LINK, link->targetKey, true);
	}
	case GB_CAREFUL: {
		spill(gb, r);
		packFlags(gb);
		int const result = gbJitHelperCareful(gb, in->ptr, in->d);
		unpackFlags(gb);
		reload(gb, r);
		if (result == CAREFUL_RUN) {
			return in + 1;
		}
		if (result == CAREFUL_GOTO) {
			return dispatch(gb, r, gb->cpu.pc);
		}
		return irLeave(gb, r, EXIT_EXACT, 0, false);
	}
	case GB_IDLESKIP:
		idleSkip(gb, r, in->ptr);
		return in + 1;
	case GB_IDLEHEAD:
		if (gb->eventRuns != gb->idleHeadRuns) {
			return irLeave(gb, r, EXIT_LOOKUP, (uint32_t) in->imm2, true);
		}
		return in + 1;
	default:
		fprintf(stderr, "gb ir: guest op %d\n", in->op);
		abort();
	}
}

static struct IrRun run;

static int irEnter(struct GB* gb, void* entry) {
	run.state = (uint8_t*) gb;
	run.guest = gb;
	run.guestOp = gbGuestOp;
	unpackFlags(gb);
	run.cyc = (int32_t) (gb->now - gb->jitLimit);
	return irRun(&run, entry);
}

static uint64_t lowerFails[8];
static int slotMax;

static void printStats(void) {
	fprintf(stderr, "gb ir: %llu blocks, %llu ops before the passes, %llu after (%.1f%% left); lowering failed: slots %llu, op %llu, memory %llu, label %llu; at most %d slots\n",
	        (unsigned long long) irStats.blocks, (unsigned long long) irStats.before, (unsigned long long) irStats.after,
	        irStats.before ? 100.0 * (double) irStats.after / (double) irStats.before : 0.0, (unsigned long long) lowerFails[1],
	        (unsigned long long) lowerFails[2], (unsigned long long) lowerFails[3], (unsigned long long) lowerFails[4], slotMax);
}

static struct IrInst missInst;

// The x86-64 path (ir/x64.c), the default on x86-64; ARQ_IR_INTERP=1 runs the IR interpreter instead.

static bool useX64;

#if defined(__x86_64__)
#include "../../ir/x64.h"

static struct {
	uint8_t* enter;
	uint8_t* exit;
	uint8_t* exitLink;
	uint8_t* dispatch;
	uint8_t* miss;
	uint8_t* read;
	uint8_t* readSlow;
	uint8_t* write;
	uint8_t* writeSlow;
	uint8_t* push;
	uint8_t* pop;
	uint8_t* stat;
	uint8_t* ly;
	uint8_t* reti;
} rt;

#define S(field) M(IR_X64_STATE, OFF(field))

// now = jitLimit + the cycle counter, and back; r10 their scratch.
static void spillTime(struct Emitter* e) {
	xLoad(e, 4, R10, S(jitLimit));
	xAluRR(e, X_ADD, 4, R(R10), IR_X64_CYC);
	xStore(e, 4, S(now), R10);
}

static void reloadTime(struct Emitter* e) {
	xLoad(e, 4, IR_X64_CYC, S(now));
	xAluRM(e, X_SUB, 4, IR_X64_CYC, S(jitLimit));
}

static void callAbs(struct Emitter* e, const void* fn) {
	xMovI64(e, R11, (uint64_t) (uintptr_t) fn);
	xCallR(e, R11);
}

// A routine's way out to C: the return address kept for gbJitSyncPc, the temps' caller-saved
// registers kept, the time stored and loaded again around fn(gb, esi).
static void slowCall(struct Emitter* e, const void* fn) {
	xLoad(e, 8, R8, M(RSP, 0));
	xStore(e, 8, S(siteReturn), R8);
	xPush(e, RAX);
	xPush(e, RCX);
	xPush(e, RDX);
	spillTime(e);
	xMovRR(e, 8, RDI, IR_X64_STATE);
	callAbs(e, fn);
	xPop(e, RDX);
	xPop(e, RCX);
	xPop(e, RAX);
	reloadTime(e);
}

static void emitRoutines(struct Jit* jit, struct Emitter* e) {
	// enter(gb, entry)
	rt.enter = e->p;
	xPush(e, RBX);
	xPush(e, RBP);
	xPush(e, R12);
	xPush(e, R13);
	xPush(e, R14);
	xPush(e, R15);
	xAluI(e, X_SUB, 8, R(RSP), IR_X64_FRAME + 8);
	xMovRR(e, 8, IR_X64_STATE, RDI);
	xStore(e, 8, S(hostStack), RSP);
	reloadTime(e);
	xJmpR(e, RSI);

	rt.exit = e->p;
	xLoad(e, 8, RSP, S(hostStack));
	spillTime(e);
	xLoad(e, 4, RAX, S(exitReason));
	xAluI(e, X_ADD, 8, R(RSP), IR_X64_FRAME + 8);
	xPop(e, R15);
	xPop(e, R14);
	xPop(e, R13);
	xPop(e, R12);
	xPop(e, RBP);
	xPop(e, RBX);
	xRet(e);

	// rsi: the link
	rt.exitLink = e->p;
	xLoad(e, 4, RDI, M(RSI, offsetof(struct Link, targetKey)));
	xStore(e, 4, S(exitPc), RDI);
	xStore(e, 8, S(exitLink), RSI);
	xStoreI(e, 4, S(exitReason), EXIT_LINK);
	xJmp(e, rt.exit);

	// esi: the PC
	rt.dispatch = e->p;
	xMovzx(e, RSI, 2, R(RSI));
	xMovRR(e, 4, RDI, RSI);
	xShiftI(e, X_SHR, 4, R(RDI), 12);
	xLoad(e, 4, RDI, MI(IR_X64_STATE, RDI, 4, OFF(jitPageKey)));
	xAluI(e, X_CMP, 4, R(RDI), -1);
	uint8_t* outside = xJcc(e, CC_E, NULL);
	xAluRR(e, X_OR, 4, R(RDI), RSI);
	xMovzx(e, R8, 1, S(mcycle));
	xAluI(e, X_AND, 4, R(R8), 2);
	xShiftI(e, X_SHL, 4, R(R8), 15);
	xAluRR(e, X_OR, 4, R(RDI), R8);
	xMovRR(e, 4, R8, RDI);
	xShiftI(e, X_SHR, 4, R(R8), 13);
	xAluRR(e, X_XOR, 4, R(R8), RDI);
	xAluI(e, X_AND, 4, R(R8), LOOKUP_SIZE - 1);
	xShiftI(e, X_SHL, 4, R(R8), 4);
	xLoad(e, 8, R9, S(jitLookup));
	xAluRM(e, X_CMP, 4, RDI, MI(R9, R8, 1, 0));
	uint8_t* miss = xJcc(e, CC_NE, NULL);
	xJmpM(e, MI(R9, R8, 1, 8));
	patchHere(e, outside);
	patchHere(e, miss);
	rt.miss = e->p;
	xStore(e, 4, S(exitPc), RSI);
	xStoreI(e, 4, S(exitReason), EXIT_LOOKUP);
	xJmp(e, rt.exit);

	// esi: the PC RETI goes back to
	rt.reti = e->p;
	xStoreI(e, 1, S(cpu.ime), 1);
	xMovzx(e, R8, 1, S(ie));
	xMovzx(e, R9, 1, S(ifl));
	xAluRR(e, X_AND, 4, R(R8), R9);
	xTestI(e, 4, R(R8), 0x1F);
	uint8_t* waiting = xJcc(e, CC_NE, NULL);
	xJmp(e, rt.dispatch);
	patchHere(e, waiting);
	xStoreI(e, 1, S(attention), 1);
	xJmp(e, rt.miss);

	// read: esi the address, the byte to esi
	uint8_t* slow[8];
	int slows = 0;
	rt.read = e->p;
	xMovRR(e, 4, RDI, RSI);
	xShiftI(e, X_SHR, 4, R(RDI), 12);
	xLoad(e, 8, R8, MI(IR_X64_STATE, RDI, 8, OFF(readMap)));
	xTest(e, 8, R(R8), R8);
	uint8_t* noPage = xJcc(e, CC_E, NULL);
	xAluI(e, X_AND, 4, R(RSI), 0xFFF);
	xMovzx(e, RSI, 1, MI(R8, RSI, 1, 0));
	xRet(e);
	patchHere(e, noPage);
	xAluI(e, X_CMP, 4, R(RSI), 0xFF80);
	slow[slows++] = xJcc(e, CC_B, NULL);
	xAluI(e, X_CMP, 4, R(RSI), 0xFFFF);
	slow[slows++] = xJcc(e, CC_E, NULL);
	xMovzx(e, RSI, 1, MI(IR_X64_STATE, RSI, 1, OFF(hram) - 0xFF80));
	xRet(e);
	for (int i = 0; i < slows; ++i) {
		patchHere(e, slow[i]);
	}
	rt.readSlow = e->p;
	slowCall(e, gbJitSlowRead);
	xMovzx(e, RSI, 1, S(jitByte));
	xRet(e);

	// write: esi the address, edi the byte
	slows = 0;
	rt.write = e->p;
	xMovRR(e, 4, R8, RSI);
	xShiftI(e, X_SHR, 4, R(R8), 12);
	xLoad(e, 8, R9, MI(IR_X64_STATE, R8, 8, OFF(jitWriteMap)));
	xTest(e, 8, R(R9), R9);
	noPage = xJcc(e, CC_E, NULL);
	xLoad(e, 8, R8, MI(IR_X64_STATE, R8, 8, OFF(jitCodeMap)));
	xMovRR(e, 4, R10, RSI);
	xAluI(e, X_AND, 4, R(R10), 0xFFF);
	xAluI(e, X_CMP, 1, MI(R8, R10, 1, 0), 0);
	slow[slows++] = xJcc(e, CC_NE, NULL);
	xStore(e, 1, MI(R9, R10, 1, 0), RDI);
	xRet(e);
	patchHere(e, noPage);
	xAluI(e, X_CMP, 4, R(RSI), 0xFF80);
	slow[slows++] = xJcc(e, CC_B, NULL);
	xAluI(e, X_CMP, 4, R(RSI), 0xFFFF);
	slow[slows++] = xJcc(e, CC_E, NULL);
	xLoad(e, 8, R8, S(jitCode));
	xAluI(e, X_CMP, 1, MI(R8, RSI, 1, GB_SIZE_WRAM - 0xFF80), 0);
	slow[slows++] = xJcc(e, CC_NE, NULL);
	xStore(e, 1, MI(IR_X64_STATE, RSI, 1, OFF(hram) - 0xFF80), RDI);
	xRet(e);
	for (int i = 0; i < slows; ++i) {
		patchHere(e, slow[i]);
	}
	rt.writeSlow = e->p;
	xStore(e, 1, S(jitByte), RDI);
	slowCall(e, gbJitSlowWrite);
	xRet(e);

	// push: edi the word, esi the SP before it
	slows = 0;
	rt.push = e->p;
	xLea(e, 4, R9, M(RSI, -2));
	xMovzx(e, R9, 2, R(R9));
	xMovRR(e, 4, R8, R9);
	xShiftI(e, X_SHR, 4, R(R8), 12);
	xLoad(e, 8, R11, MI(IR_X64_STATE, R8, 8, OFF(jitCodeMap)));
	xLoad(e, 8, R8, MI(IR_X64_STATE, R8, 8, OFF(jitWriteMap)));
	xTest(e, 8, R(R8), R8);
	noPage = xJcc(e, CC_E, NULL);
	xMovRR(e, 4, R10, R9);
	xAluI(e, X_AND, 4, R(R10), 0xFFF);
	xAluI(e, X_CMP, 4, R(R10), 0xFFF);
	slow[slows++] = xJcc(e, CC_E, NULL);
	xAluI(e, X_CMP, 2, MI(R11, R10, 1, 0), 0);
	slow[slows++] = xJcc(e, CC_NE, NULL);
	xStore(e, 2, MI(R8, R10, 1, 0), RDI);
	xRet(e);
	patchHere(e, noPage);
	xAluI(e, X_CMP, 4, R(R9), 0xFF80);
	slow[slows++] = xJcc(e, CC_B, NULL);
	xAluI(e, X_CMP, 4, R(R9), 0xFFFD);
	slow[slows++] = xJcc(e, CC_A, NULL);
	xLoad(e, 8, R11, S(jitCode));
	xAluI(e, X_CMP, 2, MI(R11, R9, 1, GB_SIZE_WRAM - 0xFF80), 0);
	slow[slows++] = xJcc(e, CC_NE, NULL);
	xStore(e, 2, MI(IR_X64_STATE, R9, 1, OFF(hram) - 0xFF80), RDI);
	xRet(e);
	for (int i = 0; i < slows; ++i) {
		patchHere(e, slow[i]);
	}
	xStore(e, 2, S(cpu.sp), RSI);
	xMovRR(e, 4, RSI, RDI);
	slowCall(e, gbJitSlowPush);
	xRet(e);

	// pop: esi the SP, the word to esi
	slows = 0;
	rt.pop = e->p;
	xMovRR(e, 4, R9, RSI);
	xMovRR(e, 4, R8, R9);
	xShiftI(e, X_SHR, 4, R(R8), 12);
	xLoad(e, 8, R8, MI(IR_X64_STATE, R8, 8, OFF(readMap)));
	xTest(e, 8, R(R8), R8);
	noPage = xJcc(e, CC_E, NULL);
	xMovRR(e, 4, R10, R9);
	xAluI(e, X_AND, 4, R(R10), 0xFFF);
	xAluI(e, X_CMP, 4, R(R10), 0xFFF);
	slow[slows++] = xJcc(e, CC_E, NULL);
	xMovzx(e, RSI, 2, MI(R8, R10, 1, 0));
	xRet(e);
	patchHere(e, noPage);
	xAluI(e, X_CMP, 4, R(R9), 0xFF80);
	slow[slows++] = xJcc(e, CC_B, NULL);
	xAluI(e, X_CMP, 4, R(R9), 0xFFFD);
	slow[slows++] = xJcc(e, CC_A, NULL);
	xMovzx(e, RSI, 2, MI(IR_X64_STATE, R9, 1, OFF(hram) - 0xFF80));
	xRet(e);
	for (int i = 0; i < slows; ++i) {
		patchHere(e, slow[i]);
	}
	xStore(e, 2, S(cpu.sp), R9);
	slowCall(e, gbJitSlowPop);
	xMovzx(e, RSI, 2, S(jitWord));
	xRet(e);

	// STAT and LY to esi
	for (int which = 0; which < 2; ++which) {
		uint8_t const reg = which ? 0x44 : 0x41;
		uint8_t* start = e->p;
		xTestI(e, 1, S(dma.active), 0xFF);
		uint8_t* dma = xJcc(e, CC_NE, NULL);
		xLoad(e, 4, R8, S(jitLimit));
		xAluRR(e, X_ADD, 4, R(R8), IR_X64_CYC);
		xMovRR(e, 4, R9, R8);
		xAluRM(e, X_SUB, 4, R9, S(nextEvent));
		uint8_t* event = xJcc(e, CC_NS, NULL);
		xTestI(e, 1, S(ppu.lcdc), 0x80);
		uint8_t* off = xJcc(e, CC_E, NULL);
		xAluRM(e, X_SUB, 4, R8, S(ppu.nextAt));
		uint8_t* due = xJcc(e, CC_NS, NULL);
		patchHere(e, off);
		if (reg == 0x44) {
			xMovzx(e, RSI, 1, S(ppu.ly));
		} else {
			xMovzx(e, RSI, 1, S(ppu.stat));
			xAluI(e, X_AND, 4, R(RSI), 0x78);
			xAluI(e, X_OR, 4, R(RSI), 0x80);
			xMovzx(e, R9, 1, S(ppu.coincidence));
			xShiftI(e, X_SHL, 4, R(R9), 2);
			xAluRR(e, X_OR, 4, R(RSI), R9);
			xTestI(e, 1, S(ppu.lcdc), 0x80);
			uint8_t* dark = xJcc(e, CC_E, NULL);
			xMovzx(e, R9, 1, S(ppu.mode));
			xAluRR(e, X_OR, 4, R(RSI), R9);
			patchHere(e, dark);
		}
		xRet(e);
		patchHere(e, dma);
		patchHere(e, event);
		patchHere(e, due);
		xMovI(e, RSI, 0xFF00 | reg);
		xJmp(e, rt.readSlow);
		if (which) {
			rt.ly = start;
		} else {
			rt.stat = start;
		}
	}
	(void) jit;
}

static int irGbCarefulC(struct GB* gb, const struct Block* block, uint32_t pc) {
	packFlags(gb);
	int result = gbJitHelperCareful(gb, block, pc);
	unpackFlags(gb);
	return result;
}

static int irGbDaaC(struct GB* gb) {
	packFlags(gb);
	gbJitHelperDaa(gb);
	unpackFlags(gb);
	return 0;
}

static int irGbIdleSkipC(struct GB* gb, const struct IdleSkip* skip) {
	struct IrRun r = { .cyc = (int32_t) (gb->now - gb->jitLimit) };
	idleSkip(gb, &r, skip);
	gb->now = gb->jitLimit + (uint32_t) r.cyc;
	return 0;
}

// A call to C from a block: fn(gb, rsi, edx) with the time stored and loaded again; the result to r9d.
static void blockCall(struct Emitter* e, const void* fn, uint64_t rsi, uint32_t edx) {
	spillTime(e);
	xPush(e, RAX);
	xPush(e, RCX);
	xPush(e, RDX);
	xAluI(e, X_SUB, 8, R(RSP), 8);
	xMovRR(e, 8, RDI, IR_X64_STATE);
	xMovI64(e, RSI, rsi);
	xMovI(e, RDX, edx);
	callAbs(e, fn);
	xMovRR(e, 4, R9, RAX);
	xAluI(e, X_ADD, 8, R(RSP), 8);
	xPop(e, RDX);
	xPop(e, RCX);
	xPop(e, RAX);
	reloadTime(e);
}

static void exitWith(struct Emitter* e, int reason, uint32_t pc) {
	xStoreI(e, 4, S(exitPc), pc);
	xStoreI(e, 4, S(exitReason), (uint32_t) reason);
	xJmp(e, rt.exit);
}

static struct Jit* lowerJit;
static struct Block* lowerBlock;

static void callSite(struct IrX64* x, uint8_t* routine, uint32_t pc) {
	xCall(x->e, routine);
	gbJitRecordSite(lowerJit, x->e->p, (uint16_t) pc);
}

static bool gbLowerGuest(struct IrX64* x, const struct IrInst* in, int index) {
	(void) index;
	struct Emitter* e = x->e;
	uint32_t const pc = (uint32_t) in->imm2;
	switch (in->op) {
	case GB_READ: {
		int ra = irX64Use(x, in->a, R10);
		xMovRR(e, 4, RSI, ra);
		callSite(x, rt.read, pc);
		int rd = irX64Def(x, in->d);
		xMovRR(e, 4, rd, RSI);
		irX64DefDone(x, in->d, rd);
		return true;
	}
	case GB_WRITE: {
		int ra = irX64Use(x, in->a, R10);
		xMovRR(e, 4, RSI, ra);
		int rb = irX64Use(x, in->b, R11);
		xMovRR(e, 4, RDI, rb);
		callSite(x, rt.write, pc);
		return true;
	}
	case GB_READIO: {
		xMovI(e, RSI, (uint32_t) in->imm);
		callSite(x, rt.readSlow, pc);
		int rd = irX64Def(x, in->d);
		xMovRR(e, 4, rd, RSI);
		irX64DefDone(x, in->d, rd);
		return true;
	}
	case GB_WRITEIO: {
		int ra = irX64Use(x, in->a, R10);
		xMovRR(e, 4, RDI, ra);
		xMovI(e, RSI, (uint32_t) in->imm);
		callSite(x, rt.writeSlow, pc);
		return true;
	}
	case GB_WRITEHRAM: {
		int ra = irX64Use(x, in->a, R10);
		xMovRR(e, 4, RDI, ra);
		xLoad(e, 8, R8, S(jitCode));
		xAluI(e, X_CMP, 1, M(R8, GB_SIZE_WRAM + in->imm - 0x80), 0);
		uint8_t* marked = xJcc(e, CC_NE, NULL);
		xStore(e, 1, M(IR_X64_STATE, OFF(hram) + in->imm - 0x80), RDI);
		uint8_t* done = xJmp(e, NULL);
		patchHere(e, marked);
		xMovI(e, RSI, 0xFF00 | (uint32_t) in->imm);
		callSite(x, rt.writeSlow, pc);
		patchHere(e, done);
		return true;
	}
	case GB_PPUREAD: {
		callSite(x, in->imm == 0x44 ? rt.ly : rt.stat, pc);
		int rd = irX64Def(x, in->d);
		xMovRR(e, 4, rd, RSI);
		irX64DefDone(x, in->d, rd);
		return true;
	}
	case GB_PUSH: {
		int ra = irX64Use(x, in->a, R10);
		xMovRR(e, 4, RDI, ra);
		int rb = irX64Use(x, in->b, R11);
		xMovzx(e, RSI, 2, R(rb));
		callSite(x, rt.push, pc);
		return true;
	}
	case GB_POP: {
		int ra = irX64Use(x, in->a, R10);
		xMovzx(e, RSI, 2, R(ra));
		callSite(x, rt.pop, pc);
		int rd = irX64Def(x, in->d);
		xMovRR(e, 4, rd, RSI);
		irX64DefDone(x, in->d, rd);
		return true;
	}
	case GB_DAA:
		blockCall(e, (const void*) irGbDaaC, 0, 0);
		return true;
	case GB_EI: {
		blockCall(e, (const void*) gbJitHelperEi, (uint32_t) in->imm, 0);
		xTest(e, 4, R(R9), R9);
		uint8_t* run = xJcc(e, CC_E, NULL);
		exitWith(e, EXIT_LOOKUP, (uint32_t) in->imm2);
		patchHere(e, run);
		return true;
	}
	case GB_RETI: {
		int ra = irX64Use(x, in->a, R10);
		xMovzx(e, RSI, 2, R(ra));
		xJmp(e, rt.reti);
		return true;
	}
	case GB_DISPATCH: {
		int ra = irX64Use(x, in->a, R10);
		xMovRR(e, 4, RSI, ra);
		xJmp(e, rt.dispatch);
		return true;
	}
	case GB_EXIT:
		exitWith(e, in->imm, (uint32_t) in->imm2);
		return true;
	case GB_EXITLINK:
		xMovI64(e, RSI, (uint64_t) (uintptr_t) &lowerBlock->out[in->d]);
		xJmp(e, rt.exitLink);
		return true;
	case GB_CAREFUL: {
		blockCall(e, (const void*) irGbCarefulC, (uint64_t) (uintptr_t) in->ptr, in->d);
		xTest(e, 4, R(R9), R9);
		uint8_t* run = xJcc(e, CC_E, NULL);
		xAluI(e, X_CMP, 4, R(R9), CAREFUL_GOTO);
		uint8_t* leave = xJcc(e, CC_NE, NULL);
		xMovzx(e, RSI, 2, S(cpu.pc));
		xJmp(e, rt.dispatch);
		patchHere(e, leave);
		xStoreI(e, 4, S(exitReason), EXIT_EXACT);
		xJmp(e, rt.exit);
		patchHere(e, run);
		return true;
	}
	case GB_IDLESKIP:
		blockCall(e, (const void*) irGbIdleSkipC, (uint64_t) (uintptr_t) in->ptr, 0);
		return true;
	case GB_IDLEHEAD: {
		xLoad(e, 4, RSI, S(eventRuns));
		xAluRM(e, X_CMP, 4, RSI, S(idleHeadRuns));
		uint8_t* same = xJcc(e, CC_E, NULL);
		exitWith(e, EXIT_LOOKUP, (uint32_t) in->imm2);
		patchHere(e, same);
		return true;
	}
	default:
		return false;
	}
}

static int (*enterX64)(struct GB*, void*);

static int irEnterX64(struct GB* gb, void* entry) {
	unpackFlags(gb);
	int reason = enterX64(gb, entry);
	packFlags(gb);
	return reason;
}

static struct IrX64 lowering;
#endif


void gbBackendPatchJump(uint8_t* site, const void* target) {
#if defined(__x86_64__)
	if (useX64) {
		patchRel32(site, target);
		return;
	}
#endif
	memcpy(site, &target, sizeof(target));
}

bool gbBackendInit(struct Jit* jit) {
	if (!irDebug.read) {
		irDebug.read = true;
		irDebug.dump = getenv("ARQ_IR_DUMP") != NULL;
		irDebug.stats = getenv("ARQ_IR_STATS") != NULL;
		if (irDebug.stats) {
			atexit(printStats);
		}
	}
#if defined(__x86_64__)
	useX64 = !getenv("ARQ_IR_INTERP");
	if (useX64) {
		struct Emitter e = { .start = jit->codeNext, .p = jit->codeNext, .end = jit->codeEnd };
		emitRoutines(jit, &e);
		jit->codeNext = e.p;
		enterX64 = (int (*)(struct GB*, void*)) (void*) rt.enter;
		jit->enter = irEnterX64;
		jit->lookupMiss = rt.miss;
		jit->exitRoutine = rt.exit;
		return true;
	}
#endif
	jit->enter = irEnter;
	missInst = (struct IrInst) { .op = GB_EXIT };
	missInst.imm = EXIT_LOOKUP;
	jit->lookupMiss = (uint8_t*) &missInst;
	jit->exitRoutine = jit->lookupMiss;
	return true;
}


static void flushPending(struct Compiler* c) {
	irCycles(c->ir, c->pending);
	resetPending(c);
}

static uint16_t konst(struct Compiler* c, int32_t v) {
	return irConst(c->ir, v);
}

static uint16_t reg8(struct Compiler* c, int r) {
	return irLoad(c->ir, 1, regOff[r]);
}

static void setReg8(struct Compiler* c, int r, uint16_t v) {
	irStore(c->ir, 1, regOff[r], v);
}

// BC, DE, HL, SP.
static uint16_t pair(struct Compiler* c, int rr) {
	if (rr == 3) {
		return irLoad(c->ir, 2, OFF(cpu.sp));
	}
	uint16_t hi = reg8(c, rr * 2), lo = reg8(c, rr * 2 + 1);
	return irOp(c->ir, IR_OR, irOpI(c->ir, IR_SHLI, hi, 8), lo);
}

static void setPair(struct Compiler* c, int rr, uint16_t v) {
	if (rr == 3) {
		irStore(c->ir, 2, OFF(cpu.sp), v);
		return;
	}
	setReg8(c, rr * 2, irOpI(c->ir, IR_SHRI, irOpI(c->ir, IR_ANDI, v, 0xFFFF), 8));
	setReg8(c, rr * 2 + 1, v);
}

static uint16_t flag(struct Compiler* c, int f) {
	return irLoad(c->ir, 1, OFF(irFlags) + f);
}

static void setFlag(struct Compiler* c, int f, uint16_t v) {
	irStore(c->ir, 1, OFF(irFlags) + f, v);
}

static void setFlagK(struct Compiler* c, int f, int v) {
	setFlag(c, f, konst(c, v));
}

// (v & 0xFF) == 0
static uint16_t zero8(struct Compiler* c, uint16_t v) {
	return irOpI(c->ir, IR_SEQI, irOpI(c->ir, IR_ANDI, v, 0xFF), 0);
}

static uint16_t bit(struct Compiler* c, uint16_t v, int n) {
	return irOpI(c->ir, IR_ANDI, irOpI(c->ir, IR_SHRI, v, n), 1);
}

static uint32_t pcAfter(const struct Inst* in) {
	return (uint32_t) (uint16_t) (in->address + in->length);
}

// Memory.

static uint16_t readMem(struct Compiler* c, const struct Inst* in, uint16_t address) {
	flushPending(c);
	uint16_t d = irTemp(c->ir);
	irEmit(c->ir, GB_READ, d, address, IR_NONE, 0, (int32_t) pcAfter(in));
	return d;
}

static void writeMem(struct Compiler* c, const struct Inst* in, uint16_t address, uint16_t value) {
	flushPending(c);
	irEmit(c->ir, GB_WRITE, IR_NONE, address, value, 0, (int32_t) pcAfter(in));
}

static void pushWord(struct Compiler* c, const struct Inst* in, uint16_t value) {
	flushPending(c);
	uint16_t sp = pair(c, 3);
	irEmit(c->ir, GB_PUSH, IR_NONE, value, sp, 0, (int32_t) pcAfter(in));
	setPair(c, 3, irOpI(c->ir, IR_SUBI, sp, 2));
	pendAdd(c, 2);
}

static uint16_t popWord(struct Compiler* c, const struct Inst* in) {
	flushPending(c);
	uint16_t sp = pair(c, 3);
	uint16_t d = irTemp(c->ir);
	irEmit(c->ir, GB_POP, d, sp, IR_NONE, 0, (int32_t) pcAfter(in));
	setPair(c, 3, irOpI(c->ir, IR_ADDI, sp, 2));
	pendAdd(c, 2);
	return d;
}

// Where in the console's state a work RAM instruction's operand is (x64/backend.c's operandAt).
static int32_t operandAt(const struct Compiler* c, const struct Inst* in) {
	uint32_t const offset = c->block->ramOffset + (in->address - c->block->pc) + 1;
	return (int32_t) (offset >= GB_SIZE_WRAM ? OFF(hram) + (offset - GB_SIZE_WRAM) : OFF(wram) + offset);
}

static uint16_t imm8(struct Compiler* c, const struct Inst* in) {
	return in->patchable ? irLoad(c->ir, 1, operandAt(c, in)) : konst(c, in->imm & 0xFF);
}

static uint16_t imm16(struct Compiler* c, const struct Inst* in) {
	return in->patchable ? irLoad(c->ir, 2, operandAt(c, in)) : konst(c, in->imm);
}

// Branches.

static void emitLinkTo(struct Compiler* c, uint32_t key, bool formMiss) {
	struct Link* link = &c->links[c->linkCount];
	*link = (struct Link) { .targetKey = key, .from = c->block, .formMiss = formMiss };
	irEmit(c->ir, IR_GOTO, (uint16_t) c->linkCount, IR_NONE, IR_NONE, 0, 0);
	++c->linkCount;
}

static void emitDirectBranch(struct Compiler* c, uint16_t target) {
	flushPending(c);
	if (c->idleExit && c->cur == c->count - 1 && target == c->idleExit) {
		irStore(c->ir, 4, OFF(idleMark), konst(c, (int32_t) c->block->key));
	}
	uint32_t key = gbJitLinkKey(c->jit, c->block, target);
	if (key != ~0u) {
		emitLinkTo(c, key, false);
		return;
	}
	irEmit(c->ir, GB_DISPATCH, IR_NONE, konst(c, target), IR_NONE, 0, 0);
}

static void emitIndirect(struct Compiler* c, uint16_t pc) {
	flushPending(c);
	irEmit(c->ir, GB_DISPATCH, IR_NONE, pc, IR_NONE, 0, 0);
}

static void emitExit(struct Compiler* c, int reason, uint32_t pc) {
	irEmit(c->ir, GB_EXIT, IR_NONE, IR_NONE, IR_NONE, reason, (int32_t) pc);
}

// Nonzero when the condition (NZ, Z, NC, C) holds.
static uint16_t condition(struct Compiler* c, int cc) {
	uint16_t f = flag(c, cc & 2 ? FC : FZ);
	return cc & 1 ? f : irOpI(c->ir, IR_XORI, f, 1);
}

static int beginCond(struct Compiler* c, int cc, int* pending) {
	int skip = irNewLabel(c->ir);
	irJump(c->ir, IR_JZ, condition(c, cc), skip);
	*pending = c->pending;
	return skip;
}

static void elseCond(struct Compiler* c, const struct Inst* in, int skip, int pending) {
	irLabel(c->ir, skip);
	c->pending = pending;
	emitDirectBranch(c, (uint16_t) pcAfter(in));
}

// Instructions.

// The eight ALU operations on A.
static void emitAlu(struct Compiler* c, int op, uint16_t v) {
	struct IrBlock* ir = c->ir;
	uint16_t a = reg8(c, 7);
	uint16_t r;
	switch (op) {
	case 0:
	case 1:
	case 2:
	case 3:
	case 7: {
		bool const sub = op >= 2;
		if (op == 1 || op == 3) {
			uint16_t cin = flag(c, FC);
			r = sub ? irOp(ir, IR_SUB, irOp(ir, IR_SUB, a, v), cin) : irOp(ir, IR_ADD, irOp(ir, IR_ADD, a, v), cin);
		} else {
			r = irOp(ir, sub ? IR_SUB : IR_ADD, a, v);
		}
		setFlag(c, FZ, zero8(c, r));
		setFlagK(c, FN, sub);
		setFlag(c, FH, bit(c, irOp(ir, IR_XOR, irOp(ir, IR_XOR, a, v), r), 4));
		setFlag(c, FC, bit(c, r, 8));
		if (op != 7) {
			setReg8(c, 7, r);
		}
		return;
	}
	case 4:
		r = irOp(ir, IR_AND, a, v);
		setFlagK(c, FH, 1);
		break;
	case 5:
		r = irOp(ir, IR_XOR, a, v);
		setFlagK(c, FH, 0);
		break;
	default:
		r = irOp(ir, IR_OR, a, v);
		setFlagK(c, FH, 0);
		break;
	}
	setFlag(c, FZ, irOpI(ir, IR_SEQI, r, 0));
	setFlagK(c, FN, 0);
	setFlagK(c, FC, 0);
	setReg8(c, 7, r);
}

static uint16_t emitIncDec(struct Compiler* c, uint16_t v, bool dec) {
	struct IrBlock* ir = c->ir;
	uint16_t r = irOpI(ir, IR_ANDI, irOpI(ir, dec ? IR_SUBI : IR_ADDI, v, 1), 0xFF);
	setFlag(c, FZ, irOpI(ir, IR_SEQI, r, 0));
	setFlagK(c, FN, dec);
	setFlag(c, FH, irOpI(ir, IR_SEQI, irOpI(ir, IR_ANDI, r, 0xF), dec ? 0xF : 0));
	return r;
}

// The CB-prefixed operations on a byte; returns the result, or IR_NONE for BIT. withZ: Z from the
// result (RLCA and the others clear it).
static uint16_t emitRotate(struct Compiler* c, int kind, uint16_t v, bool withZ) {
	struct IrBlock* ir = c->ir;
	uint16_t carry, r;
	switch (kind) {
	case 0: // RLC
		carry = irOpI(ir, IR_SHRI, v, 7);
		r = irOpI(ir, IR_ANDI, irOp(ir, IR_OR, irOpI(ir, IR_SHLI, v, 1), carry), 0xFF);
		break;
	case 1: // RRC
		carry = irOpI(ir, IR_ANDI, v, 1);
		r = irOp(ir, IR_OR, irOpI(ir, IR_SHRI, v, 1), irOpI(ir, IR_SHLI, carry, 7));
		break;
	case 2: // RL
		carry = irOpI(ir, IR_SHRI, v, 7);
		r = irOpI(ir, IR_ANDI, irOp(ir, IR_OR, irOpI(ir, IR_SHLI, v, 1), flag(c, FC)), 0xFF);
		break;
	case 3: // RR
		carry = irOpI(ir, IR_ANDI, v, 1);
		r = irOp(ir, IR_OR, irOpI(ir, IR_SHRI, v, 1), irOpI(ir, IR_SHLI, flag(c, FC), 7));
		break;
	case 4: // SLA
		carry = irOpI(ir, IR_SHRI, v, 7);
		r = irOpI(ir, IR_ANDI, irOpI(ir, IR_SHLI, v, 1), 0xFF);
		break;
	case 5: // SRA
		carry = irOpI(ir, IR_ANDI, v, 1);
		r = irOp(ir, IR_OR, irOpI(ir, IR_SHRI, v, 1), irOpI(ir, IR_ANDI, v, 0x80));
		break;
	case 6: // SWAP
		carry = konst(c, 0);
		r = irOpI(ir, IR_ANDI, irOp(ir, IR_OR, irOpI(ir, IR_SHRI, v, 4), irOpI(ir, IR_SHLI, v, 4)), 0xFF);
		break;
	default: // SRL
		carry = irOpI(ir, IR_ANDI, v, 1);
		r = irOpI(ir, IR_SHRI, v, 1);
		break;
	}
	setFlag(c, FZ, withZ ? irOpI(ir, IR_SEQI, r, 0) : konst(c, 0));
	setFlagK(c, FN, 0);
	setFlagK(c, FH, 0);
	setFlag(c, FC, carry);
	return r;
}

static uint16_t emitPrefixed(struct Compiler* c, uint8_t cb, uint16_t v) {
	struct IrBlock* ir = c->ir;
	int const n = cb >> 3 & 7;
	switch (cb >> 6) {
	case 0:
		return emitRotate(c, n, v, true);
	case 1:
		setFlag(c, FZ, irOpI(ir, IR_XORI, bit(c, v, n), 1));
		setFlagK(c, FN, 0);
		setFlagK(c, FH, 1);
		return IR_NONE;
	case 2:
		return irOpI(ir, IR_ANDI, v, ~(1 << n) & 0xFF);
	default:
		return irOpI(ir, IR_ORI, v, 1 << n);
	}
}

// SP plus a signed byte: H and C from the low byte's unsigned addition, Z and N clear.
static uint16_t emitSpOffset(struct Compiler* c, uint8_t offset) {
	struct IrBlock* ir = c->ir;
	uint16_t sp = pair(c, 3);
	uint16_t e = konst(c, (int8_t) offset);
	uint16_t r = irOp(ir, IR_ADD, sp, e);
	uint16_t x = irOp(ir, IR_XOR, irOp(ir, IR_XOR, sp, e), r);
	setFlagK(c, FZ, 0);
	setFlagK(c, FN, 0);
	setFlag(c, FH, bit(c, x, 4));
	setFlag(c, FC, bit(c, x, 8));
	return irOpI(ir, IR_ANDI, r, 0xFFFF);
}

static uint16_t packF(struct Compiler* c) {
	struct IrBlock* ir = c->ir;
	uint16_t f = irOpI(ir, IR_SHLI, flag(c, FZ), 7);
	f = irOp(ir, IR_OR, f, irOpI(ir, IR_SHLI, flag(c, FN), 6));
	f = irOp(ir, IR_OR, f, irOpI(ir, IR_SHLI, flag(c, FH), 5));
	return irOp(ir, IR_OR, f, irOpI(ir, IR_SHLI, flag(c, FC), 4));
}

static void emitBody(struct Compiler* c, const struct Inst* in) {
	struct IrBlock* ir = c->ir;
	uint8_t op = in->op;
	uint16_t const next = (uint16_t) pcAfter(in);
	int pending;
	int skip;
	if (op >= 0x40 && op < 0x80) { // LD r,r'
		int dst = op >> 3 & 7;
		int src = op & 7;
		pendAdd(c, 1);
		if (src == 6) {
			setReg8(c, dst, readMem(c, in, pair(c, 2)));
			pendAdd(c, 1);
		} else if (dst == 6) {
			uint16_t v = reg8(c, src);
			writeMem(c, in, pair(c, 2), v);
			pendAdd(c, 1);
		} else if (dst != src) {
			setReg8(c, dst, reg8(c, src));
		}
		return;
	}
	if (op >= 0x80 && op < 0xC0) { // ALU A,r
		int src = op & 7;
		pendAdd(c, 1);
		if (src == 6) {
			uint16_t v = readMem(c, in, pair(c, 2));
			pendAdd(c, 1);
			emitAlu(c, op >> 3 & 7, v);
		} else {
			emitAlu(c, op >> 3 & 7, reg8(c, src));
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
		setPair(c, op >> 4, imm16(c, in));
		break;
	case 0x02:
	case 0x12: { // LD (BC),A and LD (DE),A
		pendAdd(c, 1);
		uint16_t a = reg8(c, 7);
		writeMem(c, in, pair(c, op >> 4), a);
		pendAdd(c, 1);
		break;
	}
	case 0x22:
	case 0x32: { // LD (HL+),A and LD (HL-),A
		pendAdd(c, 1);
		uint16_t a = reg8(c, 7);
		uint16_t hl = pair(c, 2);
		writeMem(c, in, hl, a);
		setPair(c, 2, irOpI(ir, op == 0x22 ? IR_ADDI : IR_SUBI, hl, 1));
		pendAdd(c, 1);
		break;
	}
	case 0x0A:
	case 0x1A: // LD A,(BC) and LD A,(DE)
		pendAdd(c, 1);
		setReg8(c, 7, readMem(c, in, pair(c, op >> 4)));
		pendAdd(c, 1);
		break;
	case 0x2A:
	case 0x3A: { // LD A,(HL+) and LD A,(HL-)
		pendAdd(c, 1);
		uint16_t hl = pair(c, 2);
		setReg8(c, 7, readMem(c, in, hl));
		setPair(c, 2, irOpI(ir, op == 0x2A ? IR_ADDI : IR_SUBI, hl, 1));
		pendAdd(c, 1);
		break;
	}
	case 0x03:
	case 0x13:
	case 0x23:
	case 0x33: // INC rr
	case 0x0B:
	case 0x1B:
	case 0x2B:
	case 0x3B: // DEC rr
		pendAdd(c, 2);
		setPair(c, op >> 4, irOpI(ir, op & 8 ? IR_SUBI : IR_ADDI, pair(c, op >> 4), 1));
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
		setReg8(c, op >> 3 & 7, emitIncDec(c, reg8(c, op >> 3 & 7), op & 1));
		break;
	case 0x34:
	case 0x35: { // INC (HL) and DEC (HL)
		pendAdd(c, 1);
		uint16_t hl = pair(c, 2);
		uint16_t v = readMem(c, in, hl);
		pendAdd(c, 1);
		uint16_t r = emitIncDec(c, v, op & 1);
		writeMem(c, in, hl, r);
		pendAdd(c, 1);
		break;
	}
	case 0x06:
	case 0x0E:
	case 0x16:
	case 0x1E:
	case 0x26:
	case 0x2E:
	case 0x3E: // LD r,n
		pendAdd(c, 2);
		setReg8(c, op >> 3 & 7, imm8(c, in));
		break;
	case 0x36: { // LD (HL),n
		pendAdd(c, 2);
		uint16_t v = imm8(c, in);
		writeMem(c, in, pair(c, 2), v);
		pendAdd(c, 1);
		break;
	}
	case 0x07: // RLCA
	case 0x0F: // RRCA
	case 0x17: // RLA
	case 0x1F: // RRA
		pendAdd(c, 1);
		setReg8(c, 7, emitRotate(c, op >> 3 & 3, reg8(c, 7), false));
		break;
	case 0x08: { // LD (nn),SP
		pendAdd(c, 3);
		uint16_t sp = pair(c, 3);
		writeMem(c, in, konst(c, in->imm), sp);
		pendAdd(c, 1);
		writeMem(c, in, konst(c, (uint16_t) (in->imm + 1)), irOpI(ir, IR_SHRI, sp, 8));
		pendAdd(c, 1);
		break;
	}
	case 0x09:
	case 0x19:
	case 0x29:
	case 0x39: { // ADD HL,rr: Z kept, H from bit 11, C from bit 15
		pendAdd(c, 2);
		uint16_t hl = pair(c, 2);
		uint16_t v = pair(c, op >> 4);
		uint16_t r = irOp(ir, IR_ADD, hl, v);
		setFlagK(c, FN, 0);
		setFlag(c, FH, bit(c, irOp(ir, IR_XOR, irOp(ir, IR_XOR, hl, v), r), 12));
		setFlag(c, FC, bit(c, r, 16));
		setPair(c, 2, r);
		break;
	}
	case 0x18: // JR e
		pendAdd(c, 3);
		emitDirectBranch(c, (uint16_t) (next + (int8_t) in->imm));
		break;
	case 0x20:
	case 0x28:
	case 0x30:
	case 0x38: // JR cc,e
		pendAdd(c, 2);
		skip = beginCond(c, op >> 3 & 3, &pending);
		pendAdd(c, 1);
		emitDirectBranch(c, (uint16_t) (next + (int8_t) in->imm));
		elseCond(c, in, skip, pending);
		break;
	case 0x27: // DAA, by the interpreter's own
		pendAdd(c, 1);
		irEmit(ir, GB_DAA, IR_NONE, IR_NONE, IR_NONE, 0, 0);
		break;
	case 0x2F: // CPL
		pendAdd(c, 1);
		setReg8(c, 7, irOpI(ir, IR_XORI, reg8(c, 7), 0xFF));
		setFlagK(c, FN, 1);
		setFlagK(c, FH, 1);
		break;
	case 0x37: // SCF
		pendAdd(c, 1);
		setFlagK(c, FN, 0);
		setFlagK(c, FH, 0);
		setFlagK(c, FC, 1);
		break;
	case 0x3F: // CCF
		pendAdd(c, 1);
		setFlagK(c, FN, 0);
		setFlagK(c, FH, 0);
		setFlag(c, FC, irOpI(ir, IR_XORI, flag(c, FC), 1));
		break;
	case 0xC0:
	case 0xC8:
	case 0xD0:
	case 0xD8: // RET cc
		pendAdd(c, 2);
		skip = beginCond(c, op >> 3 & 3, &pending);
		{
			uint16_t pc = popWord(c, in);
			pendAdd(c, 1);
			emitIndirect(c, pc);
		}
		elseCond(c, in, skip, pending);
		break;
	case 0xC9: { // RET
		pendAdd(c, 1);
		uint16_t pc = popWord(c, in);
		pendAdd(c, 1);
		emitIndirect(c, pc);
		break;
	}
	case 0xD9: { // RETI
		pendAdd(c, 1);
		uint16_t pc = popWord(c, in);
		pendAdd(c, 1);
		flushPending(c);
		irEmit(ir, GB_RETI, IR_NONE, pc, IR_NONE, 0, 0);
		break;
	}
	case 0xC1:
	case 0xD1:
	case 0xE1: // POP rr
		pendAdd(c, 1);
		setPair(c, op >> 4 & 3, popWord(c, in));
		break;
	case 0xF1: { // POP AF
		pendAdd(c, 1);
		uint16_t v = popWord(c, in);
		setReg8(c, 7, irOpI(ir, IR_SHRI, v, 8));
		setFlag(c, FZ, bit(c, v, 7));
		setFlag(c, FN, bit(c, v, 6));
		setFlag(c, FH, bit(c, v, 5));
		setFlag(c, FC, bit(c, v, 4));
		break;
	}
	case 0xC5:
	case 0xD5:
	case 0xE5: // PUSH rr
		pendAdd(c, 2);
		pushWord(c, in, pair(c, op >> 4 & 3));
		break;
	case 0xF5: // PUSH AF
		pendAdd(c, 2);
		pushWord(c, in, irOp(ir, IR_OR, irOpI(ir, IR_SHLI, reg8(c, 7), 8), packF(c)));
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
		emitIndirect(c, pair(c, 2));
		break;
	case 0xC4:
	case 0xCC:
	case 0xD4:
	case 0xDC: // CALL cc,nn
		pendAdd(c, 3);
		skip = beginCond(c, op >> 3 & 3, &pending);
		pendAdd(c, 1);
		pushWord(c, in, konst(c, next));
		emitDirectBranch(c, in->imm);
		elseCond(c, in, skip, pending);
		break;
	case 0xCD: // CALL nn
		pendAdd(c, 4);
		pushWord(c, in, konst(c, next));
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
		pushWord(c, in, konst(c, next));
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
		emitAlu(c, op >> 3 & 7, imm8(c, in));
		break;
	case 0xCB: {
		int r = in->cb & 7;
		pendAdd(c, 2);
		if (r != 6) {
			uint16_t result = emitPrefixed(c, in->cb, reg8(c, r));
			if (result != IR_NONE) {
				setReg8(c, r, result);
			}
			break;
		}
		uint16_t hl = pair(c, 2);
		uint16_t v = readMem(c, in, hl);
		pendAdd(c, 1);
		uint16_t result = emitPrefixed(c, in->cb, v);
		if (in->cb >> 6 != 1) {
			writeMem(c, in, hl, result);
			pendAdd(c, 1);
		}
		break;
	}
	case 0xE0: { // LDH (n),A
		pendAdd(c, 2);
		uint16_t a = reg8(c, 7);
		if (in->patchable) {
			writeMem(c, in, irOpI(ir, IR_ORI, irLoad(ir, 1, operandAt(c, in)), 0xFF00), a);
		} else if (hramAccess(in)) {
			flushPending(c);
			irEmit(ir, GB_WRITEHRAM, IR_NONE, a, IR_NONE, in->imm, (int32_t) next);
		} else {
			flushPending(c);
			irEmit(ir, GB_WRITEIO, IR_NONE, a, IR_NONE, 0xFF00 | in->imm, (int32_t) next);
		}
		pendAdd(c, 1);
		break;
	}
	case 0xF0: // LDH A,(n)
		pendAdd(c, 2);
		if (in->patchable) {
			setReg8(c, 7, readMem(c, in, irOpI(ir, IR_ORI, irLoad(ir, 1, operandAt(c, in)), 0xFF00)));
		} else if (hramAccess(in)) {
			setReg8(c, 7, irLoad(ir, 1, OFF(hram) + in->imm - 0x80));
		} else {
			flushPending(c);
			uint16_t d = irTemp(ir);
			bool const ppu = (in->imm == 0x41 || in->imm == 0x44) && c->jit->gb->cart.mapper != GB_MEGADUCK;
			irEmit(ir, ppu ? GB_PPUREAD : GB_READIO, d, IR_NONE, IR_NONE, ppu ? in->imm : 0xFF00 | in->imm, (int32_t) next);
			setReg8(c, 7, d);
		}
		pendAdd(c, 1);
		break;
	case 0xE2: { // LD (C),A
		pendAdd(c, 1);
		uint16_t a = reg8(c, 7);
		writeMem(c, in, irOpI(ir, IR_ORI, reg8(c, 1), 0xFF00), a);
		pendAdd(c, 1);
		break;
	}
	case 0xF2: // LD A,(C)
		pendAdd(c, 1);
		setReg8(c, 7, readMem(c, in, irOpI(ir, IR_ORI, reg8(c, 1), 0xFF00)));
		pendAdd(c, 1);
		break;
	case 0xEA: { // LD (nn),A
		pendAdd(c, 3);
		uint16_t a = reg8(c, 7);
		writeMem(c, in, imm16(c, in), a);
		pendAdd(c, 1);
		break;
	}
	case 0xFA: // LD A,(nn)
		pendAdd(c, 3);
		setReg8(c, 7, readMem(c, in, imm16(c, in)));
		pendAdd(c, 1);
		break;
	case 0xE8: // ADD SP,e
		pendAdd(c, 2);
		setPair(c, 3, emitSpOffset(c, (uint8_t) in->imm));
		pendAdd(c, 2);
		break;
	case 0xF8: // LD HL,SP+e
		pendAdd(c, 2);
		setPair(c, 2, emitSpOffset(c, (uint8_t) in->imm));
		pendAdd(c, 1);
		break;
	case 0xF9: // LD SP,HL
		pendAdd(c, 2);
		setPair(c, 3, pair(c, 2));
		break;
	case 0xFB: { // EI, with what comes before the instruction after it (gbJitHelperEi)
		const struct Inst* after = &c->insts[c->cur + 1];
		pendAdd(c, 1);
		flushPending(c);
		irEmit(ir, GB_EI, IR_NONE, IR_NONE, IR_NONE, instCycles(after) * c->M, after->address);
		break;
	}
	case 0xF3: // DI
		pendAdd(c, 1);
		irStore(ir, 1, OFF(cpu.ime), konst(c, 0));
		irStore(ir, 1, OFF(cpu.imePending), konst(c, 0));
		break;
	default:
		abort();
	}
}

// An instruction the game keeps rewriting (x64/backend.c's emitPoly).
static void emitPoly(struct Compiler* c, const struct Inst* in) {
	struct IrBlock* ir = c->ir;
	const struct Poly* poly = in->poly;
	flushPending(c);
	uint16_t ops = irLoad(ir, 4, operandAt(c, in) - 1);
	int to[MAX_FORMS];
	for (int i = 0; i < poly->count; ++i) {
		to[i] = irNewLabel(ir);
		uint16_t masked = irOpI(ir, IR_ANDI, ops, (int32_t) poly->masks[i]);
		irJump(ir, IR_JNZ, irOpI(ir, IR_SEQI, masked, (int32_t) (poly->ops[i] & poly->masks[i])), to[i]);
	}
	emitLinkTo(c, (c->block->key & ~0xFFFFu) | in->address, true);
	int join = irNewLabel(ir);
	bool joined = false;
	for (int i = 0; i < poly->count; ++i) {
		const struct Inst* form = &poly->forms[i];
		irLabel(ir, to[i]);
		resetPending(c);
		if (jitStepOnly(form)) {
			emitExit(c, EXIT_STEP, in->address);
			continue;
		}
		emitBody(c, form);
		if (isTerminator(form)) {
			continue;
		}
		if (!poly->sameLength) {
			emitDirectBranch(c, (uint16_t) pcAfter(form));
			continue;
		}
		flushPending(c);
		irJump(ir, IR_JMP, IR_NONE, join);
		joined = true;
	}
	if (joined) {
		irLabel(ir, join);
	}
	resetPending(c);
}

static void emitInst(struct Compiler* c, int index) {
	const struct Inst* in = &c->insts[index];
	c->cur = index;
	if (c->careful || c->checkpoint[index]) {
		struct Stub* stub = &c->stubs[c->stubCount++];
		stub->label = irNewLabel(c->ir);
		stub->pc = in->address;
		stub->pending = c->pending;
		stub->index = index;
		stub->resume = -1;
		if (c->careful) {
			// Enters here between instructions, with nothing pending.
			irEmit(c->ir, IR_ENTRY, IR_NONE, IR_NONE, IR_NONE, index, 0);
			irCheck(c->ir, -c->pending, stub->label);
			stub->resume = irNewLabel(c->ir);
			irLabel(c->ir, stub->resume);
		} else {
			irCheck(c->ir, -(c->pending + ahead(c, index)), stub->label);
		}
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
	if (!isTerminator(in) && c->pending - before != instCycles(in) * c->M && !accessesMemory(in) && in->op != 0xFB && in->op != 0x08) {
		fprintf(stderr, "gb ir: %02X counted %d dots, not %d\n", in->op, c->pending - before, instCycles(in) * c->M);
		abort();
	}
	if (c->careful) {
		flushPending(c);
	}
}

// The instructions an IR block's part holds, once laid out (labels and entries take no room).
static int partSize(const struct IrBlock* ir, bool cold) {
	int n = 0;
	bool inCold = false;
	for (int i = 0; i < ir->count; ++i) {
		uint8_t op = ir->insts[i].op;
		if (op == IR_COLD) {
			inCold = true;
		} else if (op != IR_LABEL && op != IR_ENTRY && inCold == cold) {
			++n;
		}
	}
	return n;
}

static uint8_t* align16(uint8_t* p) {
	return (uint8_t*) (((uintptr_t) p + 15) & ~(uintptr_t) 15);
}

static struct IrBlock irBlock;
static struct IrInst* where[IR_MAX_INSTS];
static uint8_t dummySite[sizeof(void*)];

static bool compileInStretch(struct Jit* jit, struct Block* block, struct Inst* insts, int count) {
	static struct Compiler c;
	c = (struct Compiler) {
		.jit = jit,
		.gb = jit->gb,
		.block = block,
		.ir = &irBlock,
		.insts = insts,
		.count = count,
		.M = keyFast(block->key) ? 2 : 4,
		.careful = block->careful,
	};
	struct IrBlock* ir = &irBlock;
	irBegin(ir, &gbGuest);
	resetPending(&c);
	analyze(&c);
	c.idleExit = idleExit(&c);
	struct IdleSkip* skip = NULL;
	if (block->idleHead) {
		irEmit(ir, GB_IDLEHEAD, IR_NONE, IR_NONE, IR_NONE, 0, insts[0].address);
	}
	if (c.idleExit) {
		skip = malloc(sizeof(*skip));
		skip->key = block->key;
		skip->count = c.idleLoadCount;
		memcpy(skip->loads, c.idleLoads, sizeof(skip->loads));
		struct IrInst* in = irEmit(ir, GB_IDLESKIP, IR_NONE, IR_NONE, IR_NONE, 0, 0);
		in->ptr = skip;
	}
	for (int i = 0; i < count; ++i) {
		emitInst(&c, i);
	}
	const struct Inst* last = &insts[count - 1];
	if ((!isTerminator(last) || last->poly) && !(last->poly && !last->poly->sameLength)) {
		uint16_t next = (uint16_t) pcAfter(last);
		struct Inst after;
		uint32_t key = gbJitLinkKey(jit, block, next);
		bool step = false;
		if (key != ~0u && (next & 0xFFF)) {
			decodeInst(&after, next, gbJitCodeAt(jit->gb, key));
			step = jitStepOnly(&after);
		}
		if (step) {
			flushPending(&c);
			emitExit(&c, EXIT_STEP, next);
		} else {
			emitDirectBranch(&c, next);
		}
	}

	// Cold code: the checks' ways out, and unlinked branches.
	if (!c.careful) {
		irEmit(ir, IR_COLD, IR_NONE, IR_NONE, IR_NONE, 0, 0);
	}
	for (int i = 0; i < c.stubCount; ++i) {
		struct Stub* stub = &c.stubs[i];
		irLabel(ir, stub->label);
		irCycles(ir, stub->pending);
		if (!block->careful) {
			// Continues in the careful copy from the same instruction, once there is one.
			emitLinkTo(&c, block->key + (uint32_t) (stub->pc - block->pc), false);
			c.links[c.linkCount - 1].careful = true;
			c.links[c.linkCount - 1].index = stub->index;
			continue;
		}
		struct IrInst* in = irEmit(ir, GB_CAREFUL, stub->pc, IR_NONE, IR_NONE, 0, 0);
		in->ptr = block;
		irJump(ir, IR_JMP, IR_NONE, stub->resume);
	}
	for (int i = 0; i < c.linkCount; ++i) {
		irEmit(ir, IR_ENTRY, IR_NONE, IR_NONE, IR_NONE, -1, 0);
		irEmit(ir, GB_EXITLINK, (uint16_t) i, IR_NONE, IR_NONE, 0, 0);
	}
	if (ir->overflow) {
		fprintf(stderr, "gb ir: a block too large for the IR\n");
		abort();
	}
	irOptimize(ir);
	if (irDebug.stats && !(irStats.blocks & (irStats.blocks - 1)) && irStats.blocks >= 256) {
		printStats();
	}
	if (irDebug.dump) {
		char title[64];
		snprintf(title, sizeof(title), "block %05X%s", block->key, block->careful ? " careful" : "");
		irDump(ir, title);
	}

	block->outCount = c.linkCount;
	block->out = malloc((size_t) (c.linkCount ? c.linkCount : 1) * sizeof(*block->out));
	memcpy(block->out, c.links, (size_t) c.linkCount * sizeof(*block->out));
	for (int i = 0; i < c.linkCount; ++i) {
		block->out[i].site = dummySite;
		block->out[i].stub = NULL;
	}
#if defined(__x86_64__)
	if (useX64) {
		struct Emitter hotE, coldE;
		if (c.careful) {
			hotE = (struct Emitter) { .start = jit->coldNext, .p = jit->coldNext, .end = jit->coldEnd };
			coldE = hotE;
		} else {
			hotE = (struct Emitter) { .start = jit->codeNext, .p = jit->codeNext, .end = jit->hotEnd };
			coldE = (struct Emitter) { .start = jit->coldNext, .p = jit->coldNext, .end = jit->coldEnd };
		}
		lowerJit = jit;
		lowerBlock = block;
		lowering.lowerGuest = gbLowerGuest;
		bool const lowered = irLowerX64(&lowering, ir, hotE, coldE);
		slotMax = lowering.slotsUsed;
		if (!lowered) {
			++lowerFails[lowering.why & 7];
			free(skip);
			abandon(&c);
			return false;
		}
		block->entry = lowering.hot.start;
		block->cold = c.careful ? block->entry : lowering.cold.start;
		for (int i = 0; i < ir->count; ++i) {
			const struct IrInst* in = &ir->insts[i];
			if (in->op == IR_ENTRY && in->imm >= 0 && block->careful) {
				block->entries[in->imm] = lowering.at[i];
			} else if (in->op == GB_EXITLINK) {
				block->out[in->d].stub = lowering.at[i];
			} else if (in->op == IR_GOTO && lowering.gotoSite[i]) {
				block->out[in->d].site = lowering.gotoSite[i];
			}
		}
		for (int i = 0; i < c.linkCount; ++i) {
			if (block->out[i].site != dummySite) {
				gbBackendPatchJump(block->out[i].site, block->out[i].stub);
			}
		}
		if (c.careful) {
			jit->coldNext = lowering.hot.p;
		} else {
			jit->codeNext = lowering.hot.p;
			jit->coldNext = lowering.cold.p;
		}
		gbJitNameBlock(block, lowering.hot.p, lowering.cold.start, lowering.cold.p);
		return true;
	}
#endif
	struct IrInst *hot, *cold, *hotEnd, *coldEnd;
	const struct IrInst *hotLimit, *coldLimit;
	if (c.careful) {
		hot = (struct IrInst*) align16(jit->coldNext);
		hotLimit = (const struct IrInst*) jit->coldEnd;
		cold = hot + partSize(ir, false);
		coldLimit = hotLimit;
	} else {
		hot = (struct IrInst*) align16(jit->codeNext);
		hotLimit = (const struct IrInst*) jit->hotEnd;
		cold = (struct IrInst*) align16(jit->coldNext);
		coldLimit = (const struct IrInst*) jit->coldEnd;
	}
	if (!irLayout(ir, hot, hotLimit, cold, coldLimit, &hotEnd, &coldEnd, where)) {
		free(skip);
		abandon(&c);
		return false;
	}
	block->entry = (uint8_t*) hot;
	block->cold = c.careful ? block->entry : (uint8_t*) cold;
	for (int i = 0; i < ir->count; ++i) {
		const struct IrInst* in = &ir->insts[i];
		struct IrInst* out = where[i];
		if (in->op == IR_ENTRY && in->imm >= 0 && block->careful) {
			block->entries[in->imm] = (uint8_t*) out;
		} else if (in->op == GB_EXITLINK) {
			block->out[in->d].stub = (uint8_t*) out;
			out->ptr = &block->out[in->d];
		} else if (in->op == IR_GOTO) {
			block->out[in->d].site = (uint8_t*) &out->ptr;
		}
	}
	for (int i = 0; i < c.linkCount; ++i) {
		gbBackendPatchJump(block->out[i].site, block->out[i].stub);
	}
	if (c.careful) {
		jit->coldNext = (uint8_t*) (coldEnd > hotEnd ? coldEnd : hotEnd);
	} else {
		jit->codeNext = (uint8_t*) hotEnd;
		jit->coldNext = (uint8_t*) coldEnd;
	}
	return true;
}

#endif
