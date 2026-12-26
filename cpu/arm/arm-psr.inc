/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// The ARM's modes and banked registers, and CPSR writes. Included by the emulator with ARM_CTX (its machine pointer type), ARM_CPU_TYPE, ARM_CPU(ctx) and
// ARM(name) defined (see arm.h), and ARM_FIQ as 1 where the machine has a FIQ line (the CPU's struct
// then has fiqMasked). ARM(Loaded)(ctx) is for after a save state is put back into the CPU.

#include "arm.h"

#include <string.h>

#ifndef ARM_V3
#define ARM_V3 0
#endif
#ifndef ARM_FIQ
#define ARM_FIQ 0
#endif

enum {
	ARM_BANK_NONE,
	ARM_BANK_FIQ,
	ARM_BANK_IRQ,
	ARM_BANK_SUPERVISOR,
	ARM_BANK_ABORT,
	ARM_BANK_UNDEFINED,
};

// Returns which set of banked r13 and r14 a mode uses.
static int ARM(selectBank)(unsigned mode) {
	switch (mode) {
#if ARM_V3
	// The 26-bit modes, with the same banks
	case MODE_FIQ & 0xF:
		return ARM_BANK_FIQ;
	case MODE_IRQ & 0xF:
		return ARM_BANK_IRQ;
	case MODE_SUPERVISOR & 0xF:
		return ARM_BANK_SUPERVISOR;
#endif
	case MODE_FIQ:
		return ARM_BANK_FIQ;
	case MODE_IRQ:
		return ARM_BANK_IRQ;
	case MODE_SUPERVISOR:
		return ARM_BANK_SUPERVISOR;
	case MODE_ABORT:
		return ARM_BANK_ABORT;
	case MODE_UNDEFINED:
		return ARM_BANK_UNDEFINED;
	default:
		return ARM_BANK_NONE;
	}
}

// User and System mode have no saved status register.
bool ARM(cpuModeHasSpsr)(unsigned mode) {
#if ARM_V3
	if (mode == (MODE_USER & 0xF)) {
		return false;
	}
#endif
	return mode != MODE_SYSTEM && mode != MODE_USER;
}

// Changes mode: the registers the old mode banks are put away and the new mode's are brought in.
// FIQ also banks r8 to r12.
void ARM(cpuSetPrivilegeMode)(ARM_CTX ctx, unsigned mode) {
	ARM_CPU_TYPE* cpu = ARM_CPU(ctx);
	if (mode == cpu->mode) {
		return;
	}
	int newBank = ARM(selectBank)(mode);
	int oldBank = ARM(selectBank)(cpu->mode);
	if (newBank != oldBank) {
#if ARM_V3
		if (newBank == ARM_BANK_FIQ || oldBank == ARM_BANK_FIQ) {
#else
		if (mode == MODE_FIQ || cpu->mode == MODE_FIQ) {
#endif
			int oldFiq = oldBank == ARM_BANK_FIQ;
			int newFiq = newBank == ARM_BANK_FIQ;
			for (int i = 0; i < 5; ++i) {
				cpu->bank[oldFiq][2 + i] = cpu->r[8 + i];
				cpu->r[8 + i] = cpu->bank[newFiq][2 + i];
			}
		}
		cpu->bank[oldBank][0] = cpu->r[13];
		cpu->bank[oldBank][1] = cpu->r[14];
		cpu->r[13] = cpu->bank[newBank][0];
		cpu->r[14] = cpu->bank[newBank][1];
		cpu->bankSpsr[oldBank] = cpu->spsr;
		cpu->spsr = cpu->bankSpsr[newBank];
	}
	cpu->mode = mode;
}

// After the whole CPSR changes, switches the instruction set and register bank.
void ARM(cpuWriteCpsr)(ARM_CTX ctx, uint32_t cpsr) {
	ARM_CPU(ctx)->cpsr = cpsr;
	ARM(cpuSetPrivilegeMode)(ctx, cpsr & 0x1F);
}

// After a state is loaded into the CPU, before the pipeline is refilled (ARM(stepReset)): what a
// crafted state could leave wrong is put right, and a state the CPU saved stays as it was. The two
// bools are read as bytes and made 0 or 1, since a crafted state's 2 to 255 isn't a bool. Between
// instructions the banked registers in r[] are always the CPSR mode's (mode is its mode bits), so a
// state whose mode differs has them swapped to the CPSR's, a mode that doesn't exist being one without
// banked registers, as ARM(selectBank) has it.
_Static_assert(sizeof(bool) == 1, "a bool is a byte");
__attribute__((cold)) void ARM(Loaded)(ARM_CTX ctx) {
	ARM_CPU_TYPE* cpu = ARM_CPU(ctx);
	unsigned char b;
	memcpy(&b, &cpu->irqMasked, 1);
	cpu->irqMasked = b != 0;
#if ARM_FIQ
	memcpy(&b, &cpu->fiqMasked, 1);
	cpu->fiqMasked = b != 0;
#endif
	memcpy(&b, &cpu->fetchSeq, 1);
	cpu->fetchSeq = b != 0;
	ARM(cpuSetPrivilegeMode)(ctx, cpu->cpsr & 0x1F);
}
