/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The shared ARM CPU as an ARM60 (ARM_V3) with a FIQ line: what it has to do differently from the
// ARM7TDMI. Each case is a few instructions run from address 0x100, after ARM's data sheet.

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
	bool irq, fiq, refused;
	int idle;
};

// Data accesses from 0x1000 up are refused
static uint32_t ramRead(struct Machine* m, uint32_t address) { return m->ram[address >> 2 & 1023]; }
static uint32_t dataRead(struct Machine* m, uint32_t address) {
	m->refused |= address >= 0x1000;
	return ramRead(m, address);
}
static void ramWrite(struct Machine* m, uint32_t address, uint32_t value) {
	if (address >= 0x1000) {
		m->refused = true;
		return;
	}
	m->ram[address >> 2 & 1023] = value;
}
static bool takeAbort(struct Machine* m) {
	bool const was = m->refused;
	m->refused = false;
	return was;
}

#define ARM(name) v3_##name
#define ARM_V3 1
#define ARM_FIQ 1
#define ARM_CTX struct Machine*
#define ARM_CPU_TYPE struct Cpu
#define ARM_CPU(m) (&(m)->cpu)
#define ARM_READ(m, address, size, seq) dataRead(m, address)
#define ARM_WRITE(m, address, value, size, seq) ramWrite(m, address, value)
#define ARM_FETCH(m, address, thumb) ramRead(m, address)
#define ARM_ABORTED(m) takeAbort(m)
#define ARM_IDLE(m) ((void) (m)->idle++)
#define ARM_CODE16(m, address) 0
#define ARM_CODE32(m, address) ramRead(m, address)
#define ARM_JUMPED(m, pc) ((void) (pc))
#define ARM_FETCH_NEEDED(m, pc, thumb) true
#define ARM_BLOCK_ADDRESS(m, address) (address)
#define ARM_IRQ_TAKEN(m, pc) ((void) 0)
#define ARM_IRQ_LINE(m) ((m)->irq)
#define ARM_FIQ_LINE(m) ((m)->fiq)
#define ARM_STEP_HOOK(m) ((void) 0)
#define ARM_STEP_TRAP(m, pc) ((void) 0)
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
static void start(uint32_t cpsr, const uint32_t* code, int count) {
	memset(&m, 0, sizeof(m));
	memcpy(m.ram + 0x40, code, count * sizeof(*code));
	m.cpu.cpsr = cpsr;
	m.cpu.mode = cpsr & 0x1F;
	m.cpu.r[15] = 0x104;
	v3_stepReset(&m);
}
#define START(cpsr, ...) start(cpsr, (const uint32_t[]) { __VA_ARGS__ }, sizeof((const uint32_t[]) { __VA_ARGS__ }) / 4)

int main(void) {
	// MUL r0, r1, r2 takes m internal cycles for a multiplier from 2^(2m-3) up to 2^(2m-1), 1 for 0 and 1
	static const struct { uint32_t multiplier; int cycles; } times[] = {
		{ 0, 1 }, { 1, 1 }, { 2, 2 }, { 7, 2 }, { 8, 3 }, { 31, 3 }, { 32, 4 }, { 0x07FFFFFF, 14 }, { 0x08000000, 15 },
		{ 0x1FFFFFFF, 15 }, { 0x20000000, 16 }, { 0xFFFFFFFF, 16 },
	};
	for (unsigned i = 0; i < sizeof(times) / sizeof(*times); i++) {
		for (int accumulate = 0; accumulate < 2; accumulate++) {
			START(0x13, accumulate ? 0xE0203291 : 0xE0000291);
			m.cpu.r[1] = 3;
			m.cpu.r[2] = times[i].multiplier;
			m.cpu.r[3] = 5;
			v3_stepInstruction(&m);
			check("product", m.cpu.r[0], times[i].multiplier * 3 + (accumulate ? 5 : 0));
			check("multiply cycles", m.idle, times[i].cycles);
		}
	}
	// A FIQ comes before an IRQ, banks r8 to r14, masks both, and returns with SUBS pc, lr, #4
	START(0x13, 0xE1A00000, 0xE3A08001, 0xE3A08002);
	m.ram[0x1C / 4] = 0xE3A08055;       // mov r8, #0x55
	m.ram[0x20 / 4] = 0xE25EF004;       // subs pc, lr, #4
	m.cpu.r[8] = 7;
	v3_stepInstruction(&m);
	m.fiq = m.irq = true;
	v3_stepInstruction(&m);
	check("FIQ mode", m.cpu.cpsr, 0xD1);
	check("FIQ saved status", m.cpu.spsr, 0x13);
	check("FIQ return address", m.cpu.r[14], 0x108);
	check("FIQ r8", m.cpu.r[8], 0x55);
	m.fiq = m.irq = false;
	v3_stepInstruction(&m);
	check("mode after a FIQ", m.cpu.cpsr, 0x13);
	check("r8 after a FIQ", m.cpu.r[8], 7);
	v3_stepInstruction(&m);
	check("the instruction the FIQ came before", m.cpu.r[8], 1);
	// Masked by F, not by I
	START(0x53, 0xE1A00000, 0xE1A00000);
	m.fiq = true;
	v3_stepInstruction(&m);
	check("a masked FIQ", m.cpu.cpsr, 0x53);
	START(0x93, 0xE1A00000, 0xE1A00000);
	m.fiq = true;
	v3_stepInstruction(&m);
	check("a FIQ with IRQs masked", m.cpu.cpsr & 0x1F, 0x11);
	// No Thumb: BX and the T bit do nothing of the kind, a long multiply and a halfword load are undefined
	START(0x13, 0xE3A00033, 0xE129F000);  // mov r0, #0x33; msr cpsr, r0
	v3_stepInstruction(&m);
	v3_stepInstruction(&m);
	check("the T bit", m.cpu.cpsr & 0x20, 0);
	static const uint32_t undefined[] = { 0xE12FFF11, 0xE0810392, 0xE1D100B0, 0xE1D100D0 };
	for (unsigned i = 0; i < sizeof(undefined) / 4; i++) {
		START(0x13, undefined[i]);
		v3_stepInstruction(&m);
		check("undefined on an ARM6", m.cpu.cpsr & 0x1F, 0x1B);
	}
	// MSR writes the whole mode, bit 4 too, in both status registers
	for (uint32_t mode = 0x03; mode <= 0x13; mode += 0x10) {
		START(0x13, 0xE129F001);          // msr cpsr, r1
		m.cpu.r[1] = 0xC0 | mode;
		v3_stepInstruction(&m);
		check("the mode MSR wrote", m.cpu.cpsr & 0xFF, 0xC0 | mode);
		START(0x13, 0xE169F001);          // msr spsr, r1
		m.cpu.r[1] = 0xC0 | mode;
		v3_stepInstruction(&m);
		check("the saved mode MSR wrote", m.cpu.spsr & 0xFF, 0xC0 | mode);
	}
	// A refused load, store and LDM: abort mode, r14 8 past, what would be loaded left as it was
	static const struct { uint32_t code, base; } refused[] = {
		{ 0xE4912004, 0x1004 }, { 0xE4812004, 0x1004 }, { 0xE1012093, 0x1000 }, { 0xE8B1003C, 0x1010 }, { 0xE8A1003C, 0x1010 },
	};
	for (unsigned i = 0; i < sizeof(refused) / sizeof(*refused); i++) {
		START(0x13, refused[i].code);     // ldr, str r2, [r1], #4; swp r2, r3, [r1]; ldmia, stmia r1!, {r2-r5}
		m.cpu.r[1] = 0x1000;
		m.cpu.r[2] = 7;
		m.cpu.r[3] = 8;
		v3_stepInstruction(&m);
		check("abort mode", m.cpu.cpsr, 0x97);
		check("an abort's return address", m.cpu.r[14], 0x108);
		check("an abort's vector", m.cpu.r[15], 0x14);
		check("the base after an abort", m.cpu.r[1], refused[i].base);
		check("a register not loaded", m.cpu.r[2], 7);
		check("another", m.cpu.r[3], 8);
	}
	// One refused halfway: the registers before it are loaded
	START(0x13, 0xE891003C);
	m.cpu.r[1] = 0xFF8;
	m.ram[0xFF8 / 4] = 1;
	m.ram[0xFFC / 4] = 2;
	m.cpu.r[4] = 9;
	v3_stepInstruction(&m);
	check("loaded before an abort", m.cpu.r[3], 2);
	check("not loaded after it", m.cpu.r[4], 9);
	// The 26-bit modes have the banks of the 32-bit ones, and user's can't change the mode
	START(0x13, 0xE3A00002, 0xE129F000, 0xE3A0D009, 0xE3A00012, 0xE129F000);
	for (int i = 0; i < 5; i++) {
		v3_stepInstruction(&m);
	}
	check("26-bit IRQ mode's r13", m.cpu.r[13], 9);
	START(0x10, 0xE3A00013, 0xE129F000);
	v3_stepInstruction(&m);
	v3_stepInstruction(&m);
	check("a mode change in user mode", m.cpu.cpsr, 0x10);
	printf(failures ? "%d failures\n" : "all good\n", failures);
	return failures != 0;
}
