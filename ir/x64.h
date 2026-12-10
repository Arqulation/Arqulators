/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_IR_X64_H
#define ARQULATORS_IR_X64_H

// Turns an optimized IR block into x86-64 (x64.c). The guest's state is at r15 and its cycle counter
// in r14d. Temps get registers by a linear scan over the block: rax, rcx, rdx, rbx, rbp, r12, r13,
// each kept for a temp's whole life, so every path through the block finds a temp in the same place;
// a temp that finds none free lives in the stack frame (struct IrX64Frame). rsi, rdi, r8 and r9 are
// for guest ops (their arguments and results), r10 and r11 the lowering's own scratch.
//
// Guest ops are the guest's to lower (lowerGuest), with irX64Use and irX64Def to find their operands.
// Code a guest op calls must keep rax, rcx, rdx, rbx, rbp, r12 and r13 (the temps' registers).

#include "ir.h"
#include "x64/emit.h"

enum {
	IR_X64_STATE = R15,
	IR_X64_CYC = R14,
	// Spilled temps' slots, 8 bytes each from rsp
	IR_X64_SLOTS = 256,
	IR_X64_FRAME = IR_X64_SLOTS * 8,
};

struct IrX64;
typedef bool (*IrX64GuestLower)(struct IrX64*, const struct IrInst*, int index);

struct IrX64 {
	const struct IrBlock* b;
	struct Emitter* e;
	struct Emitter hot;
	struct Emitter cold;
	IrX64GuestLower lowerGuest;
	void* guest;
	int8_t reg[IR_MAX_TEMPS];
	int16_t slot[IR_MAX_TEMPS];
	int lastUse[IR_MAX_TEMPS];
	uint8_t* labelAt[IR_MAX_LABELS];
	struct {
		uint8_t* site;
		int label;
	} fixups[IR_MAX_INSTS];
	int fixupCount;
	// Where each instruction's code starts (an IR_ENTRY's: the code after it), and each IR_GOTO's
	// jump site, by index in the block
	uint8_t* at[IR_MAX_INSTS];
	uint8_t* gotoSite[IR_MAX_INSTS];
	bool inCold;
	bool failed;
	// Why lowering last failed: 1 spill slots, 2 an op it can't lower, 3 the code memory, 4 a label
	int why;
	// The most temps lowering found needing a spill slot at once
	int slotsUsed;
};

// Lowers the block; false if it didn't fit (or used more than IR_X64_SLOTS slots).
bool irLowerX64(struct IrX64*, const struct IrBlock*, struct Emitter hot, struct Emitter cold);
// A temp's register: its own, or loaded into scratch if it lives in the frame.
int irX64Use(struct IrX64*, uint16_t temp, int scratch);
// The register to set a temp in; irX64DefDone stores it to the frame if the temp lives there.
int irX64Def(struct IrX64*, uint16_t temp);
void irX64DefDone(struct IrX64*, uint16_t temp, int reg);
// A jump to a label, patched once the block is laid out.
void irX64JumpTo(struct IrX64*, uint8_t* site, int label);

#endif
