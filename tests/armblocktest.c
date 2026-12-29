/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Block loads with the base register in the list, on the shared ARM CPU as an ARM7TDMI and, built with
// ARM_V5TE=1, as an ARM946E-S. Thumb's LDMIA leaves the loaded value in the base on both; ARM state's
// LDMIA on ARMv5 writes the base back over it unless the base is the last of several registers.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct Cpu {
	uint32_t r[16], cpsr, spsr, bank[6][7], bankSpsr[6], prefetch[2], mode;
	bool irqMasked, fiqMasked, fetchSeq;
};
struct Machine {
	struct Cpu cpu;
	uint32_t ram[1024];
};

static uint32_t ramRead(struct Machine* m, uint32_t address) { return m->ram[address >> 2 & 1023]; }
static uint32_t fetch(struct Machine* m, uint32_t address, bool thumb) {
	return thumb ? ramRead(m, address) >> ((address & 2) * 8) & 0xFFFF : ramRead(m, address);
}

#define ARM(name) t_##name
#define ARM_CTX struct Machine*
#define ARM_CPU_TYPE struct Cpu
#define ARM_CPU(m) (&(m)->cpu)
#define ARM_READ(m, address, size, seq) ramRead(m, address)
#define ARM_WRITE(m, address, value, size, seq) ((m)->ram[(address) >> 2 & 1023] = (value))
#define ARM_FETCH(m, address, thumb) fetch(m, address, thumb)
#define ARM_ABORTED(m) false
#define ARM_IDLE(m) ((void) (m))
#define ARM_CODE16(m, address) ((uint16_t) fetch(m, address, true))
#define ARM_CODE32(m, address) ramRead(m, address)
#define ARM_JUMPED(m, pc) ((void) (pc))
#define ARM_FETCH_NEEDED(m, pc, thumb) true
#define ARM_BLOCK_ADDRESS(m, address) (address)
#define ARM_IRQ_TAKEN(m, pc) ((void) 0)
#define ARM_IRQ_LINE(m) false
#define ARM_STEP_HOOK(m) ((void) 0)
#define ARM_STEP_TRAP(m, pc) ((void) 0)
#if ARM_V5TE
#define ARM_CP15_READ(m, op1, cn, cm, op2) 0u
#define ARM_CP15_WRITE(m, op1, cn, cm, op2, value) ((void) (value))
#endif
#include "arm-psr.inc"
#include "arm-flags.inc"
#include "arm-decode.inc"
#include "arm-step.inc"
#include "arm-run.inc"

static int failures;
static void check(const char* what, uint32_t got, uint32_t wanted) {
	if (got != wanted) {
		printf("%s: %08x, not %08x\n", what, got, wanted);
		failures++;
	}
}

static struct Machine m;
// One instruction at 0x100 with rBase at 0x200, where the words are 0x11, 0x22, 0x33.
static void run(bool thumb, uint32_t opcode, int rBase) {
	memset(&m, 0, sizeof(m));
	m.ram[0x40] = opcode;
	m.ram[0x80] = 0x11;
	m.ram[0x81] = 0x22;
	m.ram[0x82] = 0x33;
	m.cpu.cpsr = thumb ? 0x3F : 0x1F;
	m.cpu.mode = 0x1F;
	m.cpu.r[15] = thumb ? 0x102 : 0x104;
	m.cpu.r[rBase] = 0x200;
	t_stepReset(&m);
	t_stepInstruction(&m);
}

int main(void) {
	// Thumb, ldmia r2, {r2, r3}: the base first of two
	run(true, 0xCA0C, 2);
	check("Thumb base first, base", m.cpu.r[2], 0x11);
	check("Thumb base first, other", m.cpu.r[3], 0x22);
	// Thumb, ldmia r1, {r0, r1}: the base last
	run(true, 0xC903, 1);
	check("Thumb base last, base", m.cpu.r[1], 0x22);
	// Thumb, ldmia r1, {r0, r1, r2}: the base in the middle
	run(true, 0xC907, 1);
	check("Thumb base between, base", m.cpu.r[1], 0x22);
	check("Thumb base between, after", m.cpu.r[2], 0x33);
	// Thumb, ldmia r0, {r0}
	run(true, 0xC801, 0);
	check("Thumb base alone", m.cpu.r[0], 0x11);
	// Thumb, ldmia r2!, {r3, r4}: the base moves
	run(true, 0xCA18, 2);
	check("Thumb base apart", m.cpu.r[2], 0x208);
	// ARM, ldmia r3!, {r2, r3}: the base last
	run(false, 0xE8B3000C, 3);
	check("ARM base last", m.cpu.r[3], 0x22);
	// ARM, ldmia r2!, {r2, r3}: the base first
	run(false, 0xE8B2000C, 2);
#if ARM_V5TE
	check("ARM base first", m.cpu.r[2], 0x208);
#else
	check("ARM base first", m.cpu.r[2], 0x11);
#endif
	if (!failures) {
		puts("block loads: all passed");
	}
	return failures != 0;
}
