/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// v30test: the V30MZ (cpu/v30) against NEC's V30MZ manual (A13761EJ1V1UM00), the WSdev wiki's V30MZ
// pages (ws.nesdev.org, CC0: "NEC V30MZ instruction set", "flags" and "interrupts") and what FluBBa's
// WSCpuTest 0.7.6, which passes on the chip, finds of the flags the manual leaves undefined.
// - Clocks: every form the wiki times, both counts for those that branch, against NEC's Appendix A (which
//   the wiki gives too, but where it marks a count measured otherwise), and the repeats' for a CW of 0 and
//   3, against NEC's and FluBBa's WSTimingTest 0.4.0 (measured on the chip).
// - The PSW's bits that are always 1 or 0.
// - When interrupts are taken: after an instruction, not between a prefix and its instruction, not
//   after a load of SS, not after an STI or POPF that sets IE (or BRK) until one more instruction has
//   run; INT 1 with BRK clear while it runs, INT 0 from a divide, INT 4 from BRKV, INT 5 from CHKIND, and
//   the coprocessor's escapes (D8-DF) as instructions that do nothing.
// - The divides', AAM's and the unsigned multiplies' flags, the divides' edge cases, and 0x82 as 0x80.
//
// A count is the clocks from the instruction's start to the next one's, the queue full before it and
// refilled after a branch (to an even address), on a 16-bit bus of 1 clock: the instruction and the NOP
// after it, less the NOP's clock.
//
// Where the core times a form differently from NEC, the form is listed with the core's count and the
// number of its entry in arqPCKT's docs/OPEN.md, and checked against that count: the difference is known
// and not yet settled (the wiki's marked counts, which the core keeps, and the interrupts' clocks), and a
// change to either shows. The run prints how many there are.
#include "v30.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct V30 cpu;
static uint8_t ram[1 << 20];
static uint64_t elapsed;
static int failures, checks, open;
static int aswan; // the mono WonderSwan's SoC

#define v30 cpu
#define V30_ASWAN aswan
#define V30_STEP(clocks) (elapsed += (clocks))
#define V30_WIDTH(address) ((void) (address), 2u)
#define V30_SPEED(address) ((void) (address), 1u)
#define V30_READ(address) ram[(address) & 0xfffff]
#define V30_WRITE(address, data) (ram[(address) & 0xfffff] = (data))
#define V30_IOWIDTH(port) ((void) (port), 2u)
#define V30_IOSPEED(port) ((void) (port), 1u)
#define V30_IN(port) ((void) (port), (u8) 0x5a)
#define V30_OUT(port, data) ((void) (port), (void) (data))
#include "v30.inc"

static void check(const char* what, long got, long want) {
	checks++;
	if (got != want) {
		printf("%s: %ld, not %ld\n", what, got, want);
		failures++;
	}
}

// Where each vector goes: 0000:5000 plus 16 times its number, NOPs like the rest of memory
#define VECTOR(n) (0x5000 + (n) * 16)

// A fresh chip with its program at 0000:1000 and NOPs everywhere else; the stack at 0000:8000, holding
// 0000:5000 and a PSW of 0x0002 to return to; BW 0x2000 (where a memory operand is), IX 0x3000, IY
// 0x4000, BP 0x7000, AW 0x5000 (a register to jump to), CW 1, DW 0; the flags clear.
static void start(const uint8_t* code, size_t length) {
	memset(ram, 0x90, sizeof ram);
	for (unsigned n = 0; n < 256; ++n) {
		ram[n * 4 + 0] = (uint8_t) VECTOR(n);
		ram[n * 4 + 1] = (uint8_t) (VECTOR(n) >> 8);
		ram[n * 4 + 2] = 0;
		ram[n * 4 + 3] = 0;
	}
	static const uint8_t stack[] = { 0x00, 0x50, 0x00, 0x00, 0x02, 0x00 };
	memcpy(ram + 0x8000, stack, sizeof stack);
	memcpy(ram + 0x1000, code, length);
	v30Power();
	cpu.s[0] = cpu.s[1] = cpu.s[2] = cpu.s[3] = 0;
	cpu.r[0] = 0x5000; // AW
	cpu.r[1] = 1;      // CW
	cpu.r[2] = 0;      // DW
	cpu.r[3] = 0x2000; // BW
	cpu.r[4] = 0x8000; // SP
	cpu.r[5] = 0x7000; // BP
	cpu.r[6] = 0x3000; // IX
	cpu.r[7] = 0x4000; // IY
	cpu.psw = 0;
	cpu.pc = 0x1000;
	v30Flush_();
	v30Wait_(8); // the queue full
	elapsed = 0;
}

enum Setup { NONE, Z, CY, V, CW2, ZCW2, CW0, CW3, DIFFER3, DIV8, DIV16, DIVM8, DIVM16, BOUNDS, OUTSIDE };

struct Timing {
	const char* name;
	uint8_t code[6];
	uint8_t length;
	enum Setup setup;
	int clocks; // NEC's
	int core;   // when the core's differs: its count, and its entry in arqPCKT's docs/OPEN.md
	int entry;
};

// T(name, clocks, setup, bytes...): a form and NEC's count; O(name, clocks, core, entry, setup,
// bytes...): one the core times differently. Memory operands are [BW] (mod 0, mem 7); a branch lands on
// an even address.
#define T(name, clocks, setup, ...) { name, { __VA_ARGS__ }, sizeof((uint8_t[]) { __VA_ARGS__ }), setup, clocks, 0, 0 }
#define O(name, clocks, core, entry, setup, ...) \
	{ name, { __VA_ARGS__ }, sizeof((uint8_t[]) { __VA_ARGS__ }), setup, clocks, core, entry }
static const struct Timing timings[] = {
	// ALU
	T("add r8,r8", 1, NONE, 0x00, 0xc0),
	T("add r16,r16", 1, NONE, 0x01, 0xc0),
	T("add r8,m8", 2, NONE, 0x02, 0x07),
	T("add m8,r8", 3, NONE, 0x00, 0x07),
	T("cmp m8,r8", 2, NONE, 0x38, 0x07),
	T("add al,imm8", 1, NONE, 0x04, 0x11),
	T("add r16,imm16", 1, NONE, 0x81, 0xc0, 0x34, 0x12),
	T("add m16,imm16", 3, NONE, 0x81, 0x07, 0x34, 0x12),
	T("cmp m16,imm16", 2, NONE, 0x81, 0x3f, 0x34, 0x12),
	T("test r8,r8", 1, NONE, 0x84, 0xc0),
	T("test m8,r8", 2, NONE, 0x84, 0x07),
	T("test m8,imm8", 2, NONE, 0xf6, 0x07, 0x55),
	T("inc r16", 1, NONE, 0x40),
	T("inc r8", 1, NONE, 0xfe, 0xc0),
	T("inc m8", 3, NONE, 0xfe, 0x07),
	T("neg r8", 1, NONE, 0xf6, 0xd8),
	T("neg m8", 3, NONE, 0xf6, 0x1f),
	T("not r8", 1, NONE, 0xf6, 0xd0),
	T("not m8", 3, NONE, 0xf6, 0x17),
	// Moves
	T("mov r8,r8", 1, NONE, 0x88, 0xc0),
	T("mov r8,m8", 1, NONE, 0x8a, 0x07),
	T("mov m8,r8", 1, NONE, 0x88, 0x07),
	T("mov r8,imm8", 1, NONE, 0xb0, 0x12),
	T("mov r16,imm16", 1, NONE, 0xb8, 0x12, 0x34),
	T("mov m8,imm8", 1, NONE, 0xc6, 0x07, 0x12),
	T("mov al,[imm16]", 1, NONE, 0xa0, 0x00, 0x20),
	T("mov [imm16],al", 1, NONE, 0xa2, 0x00, 0x20),
	T("mov m16,sreg", 3, NONE, 0x8c, 0x07),
	T("mov r16,sreg", 1, NONE, 0x8c, 0xc0),
	T("mov sreg,m16", 3, NONE, 0x8e, 0x1f),
	T("mov sreg,r16", 2, NONE, 0x8e, 0xd8),
	T("xchg aw,r16", 3, NONE, 0x91),
	T("xchg r8,m8", 5, NONE, 0x86, 0x07),
	T("xchg r8,r8", 3, NONE, 0x86, 0xc1),
	T("lea", 1, NONE, 0x8d, 0x07),
	T("lds", 6, NONE, 0xc5, 0x07),
	T("les", 6, NONE, 0xc4, 0x07),
	T("cbw", 1, NONE, 0x98),
	T("cwd", 1, NONE, 0x99),
	T("xlat", 5, NONE, 0xd7),
	T("sahf", 4, NONE, 0x9e),
	T("lahf", 2, NONE, 0x9f),
	// The stack
	T("push r16", 1, NONE, 0x50),
	T("push imm8", 1, NONE, 0x6a, 0x12),
	T("push imm16", 1, NONE, 0x68, 0x12, 0x34),
	T("push m16", 2, NONE, 0xff, 0x37),
	T("push r16 (ff /6)", 1, NONE, 0xff, 0xf0),
	T("push sreg", 2, NONE, 0x1e),
	T("pop r16", 1, NONE, 0x58),
	T("pop r16 (8f /0)", 1, NONE, 0x8f, 0xc0),
	T("pop m16", 3, NONE, 0x8f, 0x07),
	T("pop sreg", 3, NONE, 0x1f),
	T("pusha", 9, NONE, 0x60),
	T("popa", 8, NONE, 0x61),
	T("pushf", 2, NONE, 0x9c),
	T("popf", 3, NONE, 0x9d),
	T("enter imm16,0", 8, NONE, 0xc8, 0x04, 0x00, 0x00),
	T("enter imm16,1", 14, NONE, 0xc8, 0x04, 0x00, 0x01),
	T("enter imm16,2", 23, NONE, 0xc8, 0x04, 0x00, 0x02),
	T("enter imm16,3", 27, NONE, 0xc8, 0x04, 0x00, 0x03),
	T("enter imm16,31", 139, NONE, 0xc8, 0x04, 0x00, 0x1f),
	T("leave", 2, NONE, 0xc9),
	// Branches
	T("jz not taken", 1, NONE, 0x74, 0x10),
	T("jz taken", 4, Z, 0x74, 0x10),
	T("jcxz not taken", 1, NONE, 0xe3, 0x10),
	T("jcxz taken", 4, CW0, 0xe3, 0x10),
	T("jmp rel8", 4, NONE, 0xeb, 0x10),
	T("jmp rel16", 4, NONE, 0xe9, 0x0f, 0x00),
	T("jmp r16", 4, NONE, 0xff, 0xe0),
	T("jmp m16", 5, NONE, 0xff, 0x27),
	T("jmp ptr16:16", 7, NONE, 0xea, 0x00, 0x20, 0x00, 0x00),
	T("jmp m16:16", 10, NONE, 0xff, 0x2f),
	T("call rel16", 5, NONE, 0xe8, 0x0f, 0x00),
	T("call r16", 5, NONE, 0xff, 0xd0),
	T("call m16", 6, NONE, 0xff, 0x17),
	T("call ptr16:16", 10, NONE, 0x9a, 0x00, 0x20, 0x00, 0x00),
	T("call m16:16", 12, NONE, 0xff, 0x1f),
	T("ret", 6, NONE, 0xc3),
	T("ret imm16", 6, NONE, 0xc2, 0x02, 0x00),
	T("retf", 8, NONE, 0xcb),
	T("retf imm16", 9, NONE, 0xca, 0x02, 0x00),
	T("iret", 10, NONE, 0xcf),
	T("loop not taken", 2, NONE, 0xe2, 0x10),
	T("loop taken", 5, CW2, 0xe2, 0x10),
	T("loope not taken", 3, NONE, 0xe1, 0x10),
	T("loope taken", 6, ZCW2, 0xe1, 0x10),
	T("loopne not taken", 3, NONE, 0xe0, 0x10),
	T("loopne taken", 6, CW2, 0xe0, 0x10),
	// Interrupts: NEC's count, then its Table 5-1's 25 clocks to the branch into the routine; whether those
	// take in the vector's reads and the pushes, as the core doesn't, is entry 9
	O("int 3", 9, 40, 9, NONE, 0xcc),
	O("int imm8", 10, 41, 9, NONE, 0xcd, 0x10),
	T("into not taken", 6, NONE, 0xce),
	O("into taken", 13, 44, 9, V, 0xce),
	T("bound, in range", 13, BOUNDS, 0x62, 0x17),
	O("bound, out of range", 20, 51, 9, OUTSIDE, 0x62, 0x17),
	// Multiplies and divides
	T("mul r8", 3, NONE, 0xf6, 0xe0),
	T("mul m8", 4, NONE, 0xf6, 0x27),
	T("mul r16", 3, NONE, 0xf7, 0xe0),
	T("mul m16", 4, NONE, 0xf7, 0x27),
	T("imul r8", 3, NONE, 0xf6, 0xe8),
	T("imul m8", 4, NONE, 0xf6, 0x2f),
	T("imul r16", 3, NONE, 0xf7, 0xe8),
	T("imul m16", 4, NONE, 0xf7, 0x2f),
	T("imul r16,m16,imm16", 4, NONE, 0x69, 0x07, 0x01, 0x00),
	T("imul r16,m16,imm8", 4, NONE, 0x6b, 0x07, 0x01),
	T("imul r16,r16,imm16", 3, NONE, 0x69, 0xc0, 0x01, 0x00),
	T("imul r16,r16,imm8", 3, NONE, 0x6b, 0xc0, 0x01),
	T("div r8", 15, DIV8, 0xf6, 0xf3),
	T("div m8", 16, DIVM8, 0xf6, 0x37),
	T("div r16", 23, DIV16, 0xf7, 0xf3),
	T("div m16", 24, DIVM16, 0xf7, 0x37),
	T("idiv r8", 17, DIV8, 0xf6, 0xfb),
	T("idiv m8", 18, DIVM8, 0xf6, 0x3f),
	T("idiv r16", 24, DIV16, 0xf7, 0xfb),
	T("idiv m16", 25, DIVM16, 0xf7, 0x3f),
	// Decimal and ASCII adjusts
	O("aam", 17, 16, 13, NONE, 0xd4, 0x0a),
	T("aad", 6, NONE, 0xd5, 0x0a),
	T("daa", 10, NONE, 0x27),
	O("das", 10, 11, 14, NONE, 0x2f),
	T("aaa", 9, NONE, 0x37),
	T("aas", 9, NONE, 0x3f),
	// Shifts (CL 1)
	T("shl r8,1", 1, NONE, 0xd0, 0xe0),
	T("shl m8,1", 3, NONE, 0xd0, 0x27),
	T("shl r8,cl", 3, NONE, 0xd2, 0xe0),
	T("shl m8,cl", 5, NONE, 0xd2, 0x27),
	T("shl r8,imm8", 3, NONE, 0xc0, 0xe0, 0x03),
	T("shl m8,imm8", 5, NONE, 0xc0, 0x27, 0x03),
	// Ports (DW 0)
	T("in al,dw", 6, NONE, 0xec),
	T("in aw,dw", 6, NONE, 0xed),
	O("in al,imm8", 6, 7, 11, NONE, 0xe4, 0x10),
	T("out dw,al", 6, NONE, 0xee),
	O("out imm8,al", 6, 7, 11, NONE, 0xe6, 0x10),
	// Strings, once each
	T("movsb", 5, NONE, 0xa4),
	T("movsw", 5, NONE, 0xa5),
	T("cmpsb", 6, NONE, 0xa6),
	T("scasb", 4, NONE, 0xae),
	T("lodsb", 3, NONE, 0xac),
	T("stosb", 3, NONE, 0xaa),
	O("insb", 6, 5, 15, NONE, 0x6c),
	O("outsb", 7, 5, 15, NONE, 0x6e),
	// Repeated: 5, and each step's
	T("rep insb, 0", 5, CW0, 0xf3, 0x6c),
	T("rep insb, 3", 5 + 3 * 6, CW3, 0xf3, 0x6c),
	T("rep insw, 3", 5 + 3 * 6, CW3, 0xf3, 0x6d),
	T("rep outsb, 0", 5, CW0, 0xf3, 0x6e),
	T("rep outsb, 3", 5 + 3 * 6, CW3, 0xf3, 0x6e),
	T("rep movsb, 0", 5, CW0, 0xf3, 0xa4),
	T("rep movsb, 3", 5 + 3 * 7, CW3, 0xf3, 0xa4),
	T("rep movsw, 3", 5 + 3 * 7, CW3, 0xf3, 0xa5),
	T("rep ds1: movsb, 3", 5 + 3 * 7, CW3, 0xf3, 0x26, 0xa4),
	T("ds1: rep movsb, 3", 5 + 3 * 7, CW3, 0x26, 0xf3, 0xa4),
	T("repz cmpsb, 0", 5, CW0, 0xf3, 0xa6),
	T("repz cmpsb, 3", 5 + 3 * 10, CW3, 0xf3, 0xa6),
	T("repz cmpsb, different at once", 5 + 10, DIFFER3, 0xf3, 0xa6),
	T("repnz cmpsb, 3", 5 + 3 * 10, DIFFER3, 0xf2, 0xa6), // (NEC: 5 + 9n; FluBBa's test measures 10)
	T("repnz cmpsb, equal at once", 5 + 10, CW3, 0xf2, 0xa6),
	T("rep stosb, 0", 5, CW0, 0xf3, 0xaa),
	T("rep stosb, 3", 5 + 3 * 6, CW3, 0xf3, 0xaa),
	T("rep lodsb, 0", 5, CW0, 0xf3, 0xac),
	T("rep lodsb, 3", 5 + 3 * 6, CW3, 0xf3, 0xac),
	T("repnz scasb, 0", 5, CW0, 0xf2, 0xae),
	T("repnz scasb, 3", 5 + 3 * 9, CW3, 0xf2, 0xae),
	T("repz scasb, different at once", 5 + 9, CW3, 0xf3, 0xae),
	T("rep nop", 1, NONE, 0xf3, 0x90),
	T("repnz inc r16", 1, NONE, 0xf2, 0x40),
	// The flags and the rest
	T("clc", 4, NONE, 0xf8),
	T("stc", 4, NONE, 0xf9),
	T("cmc", 4, NONE, 0xf5),
	T("cli", 4, NONE, 0xfa),
	T("sti", 4, NONE, 0xfb),
	T("cld", 4, NONE, 0xfc),
	T("std", 4, NONE, 0xfd),
	T("nop", 1, NONE, 0x90),
	O("wait", 9, 10, 16, NONE, 0x9b), // NEC: 9 + 9 x the POLL pin's samplings
	T("hlt", 9, NONE, 0xf4),
	T("ds0: nop", 1, NONE, 0x3e, 0x90),
};

static void setUp(enum Setup setup) {
	switch (setup) {
	case NONE: break;
	case Z: cpu.psw |= 1 << V30_Z; break;
	case CY: cpu.psw |= 1 << V30_CY; break;
	case V: cpu.psw |= 1 << V30_V; break;
	case CW2: cpu.r[1] = 2; break;
	case ZCW2: cpu.psw |= 1 << V30_Z; cpu.r[1] = 2; break;
	case CW0: cpu.r[1] = 0; break;
	case CW3: cpu.r[1] = 3; break;
	// What's at IX and at IY differs
	case DIFFER3: cpu.r[1] = 3; memset(ram + 0x4000, 0, 8); break;
	// 256 / 3: the divisor BL, or [BW] (at an even address)
	case DIV8: cpu.r[0] = 0x0100; cpu.r[3] = 0x0003; break;
	case DIV16: cpu.r[0] = 0x0100; cpu.r[2] = 0; cpu.r[3] = 0x0003; break;
	case DIVM8: cpu.r[0] = 0x0100; ram[0x2000] = 3; break;
	case DIVM16: cpu.r[0] = 0x0100; cpu.r[2] = 0; ram[0x2000] = 3; ram[0x2001] = 0; break;
	// DW (0) between 0 and 0x10, or below 1 to 0x10
	case BOUNDS: ram[0x2000] = 0; ram[0x2001] = 0; ram[0x2002] = 0x10; ram[0x2003] = 0; break;
	case OUTSIDE: ram[0x2000] = 1; ram[0x2001] = 0; ram[0x2002] = 0x10; ram[0x2003] = 0; break;
	}
}

static void timingTests(bool print) {
	for (size_t i = 0; i < sizeof timings / sizeof *timings; ++i) {
		const struct Timing* t = &timings[i];
		start(t->code, t->length);
		setUp(t->setup);
		// A prefix and its instruction are two steps here, and each of a repeat's is one
		do {
			v30Instruction();
		} while (cpu.prefix);
		bool const halted = cpu.halt;
		uint64_t const alone = elapsed;
		if (!halted) {
			v30Instruction();
		}
		long const clocks = halted ? (long) alone : (long) elapsed - 1;
		if (!halted && cpu.opcode != 0x90) {
			printf("%s: what follows isn't the NOP at the branch's end\n", t->name);
			failures++;
		}
		if (print) {
			printf("%-22s nec %3d  here %3ld%s\n", t->name, t->clocks, clocks, clocks == t->clocks ? "" : "  (differs)");
		}
		check(t->name, clocks, t->core ? t->core : t->clocks);
		open += t->core != 0;
	}
}

// PUSHF after POPF of all 0s, then of all 1s: bits 14 to 12 and 1 always read 1, bits 5 and 3 always 0
static void pswTests(void) {
	static const uint8_t code[] = { 0x9d, 0x9c, 0x9d, 0x9c };
	start(code, sizeof code);
	ram[0x8000] = 0x00; ram[0x8001] = 0x00;
	ram[0x8002] = 0xff; ram[0x8003] = 0xff;
	v30Instruction(); // POPF 0x0000
	v30Instruction(); // PUSHF
	check("psw after popf 0x0000", ram[0x8000] | ram[0x8001] << 8, 0x7002);
	cpu.r[4] = 0x8002;
	v30Instruction(); // POPF 0xffff
	cpu.psw &= (u16) ~(1u << V30_BRK); // (no trap after the next instruction)
	v30Instruction(); // PUSHF
	check("psw after popf 0xffff, brk cleared", ram[0x8002] | ram[0x8003] << 8, 0xfed7);
}

// The vector the chip went to, if it took an interrupt: PS 0 and PC on one of VECTOR's
static int vectorTaken(void) {
	return cpu.s[1] == 0 && cpu.pc >= VECTOR(0) && cpu.pc < VECTOR(256) && (cpu.pc - VECTOR(0)) % 16 == 0
		? (cpu.pc - VECTOR(0)) / 16 : -1;
}

static void interruptTests(void) {
	// An NMI is taken after an instruction ends
	static const uint8_t nops[] = { 0x90, 0x90 };
	start(nops, sizeof nops);
	v30Nmi(true);
	v30Instruction();
	check("nmi after an instruction", vectorTaken(), 2);
	v30Nmi(false);

	// Not between a prefix and its instruction
	static const uint8_t prefixed[] = { 0x3e, 0x90, 0x90 };
	start(prefixed, sizeof prefixed);
	v30Nmi(true);
	v30Instruction();
	check("nmi after a prefix", cpu.pc, 0x1001);
	v30Instruction();
	check("nmi after the prefixed instruction", vectorTaken(), 2);
	v30Nmi(false);

	// Not after POP SS or MOV SS, but after the instruction that follows
	static const uint8_t popSs[] = { 0x17, 0x90, 0x90 };
	start(popSs, sizeof popSs);
	ram[0x8000] = 0; ram[0x8001] = 0;
	v30Nmi(true);
	v30Instruction();
	check("nmi after pop ss", cpu.pc, 0x1001);
	v30Instruction();
	check("nmi one instruction after pop ss", vectorTaken(), 2);
	v30Nmi(false);
	static const uint8_t movSs[] = { 0x8e, 0xd2, 0x90, 0x90 }; // MOV SS,DW
	start(movSs, sizeof movSs);
	v30Nmi(true);
	v30Instruction();
	check("nmi after mov ss", cpu.pc, 0x1002);
	v30Instruction();
	check("nmi one instruction after mov ss", vectorTaken(), 2);
	v30Nmi(false);

	// A maskable interrupt isn't taken after an STI that set IE, but after the next instruction; nor
	// after a POPF that set it
	static const uint8_t sti[] = { 0xfb, 0x90, 0x90 };
	start(sti, sizeof sti);
	v30Instruction();
	check("irq after sti", v30Irq(0x20), false);
	v30Instruction();
	check("irq one instruction after sti", v30Irq(0x20), true);
	check("irq one instruction after sti: vector", vectorTaken(), 0x20);
	static const uint8_t popf[] = { 0x9d, 0x90, 0x90 };
	start(popf, sizeof popf);
	ram[0x8000] = 0x00; ram[0x8001] = 0x02; // IE
	v30Instruction();
	check("irq after popf", v30Irq(0x20), false);
	v30Instruction();
	check("irq one instruction after popf", v30Irq(0x20), true);
	// Taken while IE was set already, refused while it's clear
	start(nops, sizeof nops);
	cpu.psw |= 1 << V30_IE;
	v30Instruction();
	check("irq with ie set", v30Irq(0x21), true);
	start(nops, sizeof nops);
	v30Instruction();
	check("irq with ie clear", v30Irq(0x21), false);

	// A POPF that sets BRK: the trap (INT 1) after the next instruction, not after the POPF. INT 1 runs
	// with BRK clear, and the PSW it pushed has BRK set, for IRET to give back.
	start(popf, sizeof popf);
	ram[0x8000] = 0x00; ram[0x8001] = 0x01; // BRK
	v30Instruction();
	check("brk after the popf that set it", cpu.pc, 0x1001);
	v30Instruction();
	check("brk one instruction after popf", vectorTaken(), 1);
	check("brk clear in int 1", cpu.psw >> V30_BRK & 1, 0);
	check("int 1 pushed brk", ram[0x8001] & 1, 1);

	// INT 0 from a divide by 0, INT 4 from BRKV with V set, INT 5 from CHKIND out of range
	static const uint8_t divide[] = { 0xf6, 0xf3 }; // DIV BL
	start(divide, sizeof divide);
	cpu.r[3] = 0x2000; // BL 0
	v30Instruction();
	check("divide by 0", vectorTaken(), 0);
	static const uint8_t brkv[] = { 0xce };
	start(brkv, sizeof brkv);
	cpu.psw |= 1 << V30_V;
	v30Instruction();
	check("brkv with v set", vectorTaken(), 4);
	start(brkv, sizeof brkv);
	v30Instruction();
	check("brkv with v clear", cpu.pc, 0x1001);
	static const uint8_t chkind[] = { 0x62, 0x07 }; // CHKIND AW,[BW]
	start(chkind, sizeof chkind);
	ram[0x2000] = 0; ram[0x2001] = 0; ram[0x2002] = 0x10; ram[0x2003] = 0; // AW 0x5000 above 0x10
	v30Instruction();
	check("chkind out of range", vectorTaken(), 5);

	// Where a maskable interrupt comes in, as asie's ws-test-suite (MIT) has it on the WonderSwan
	// ("interrupt_timing"): the address it returns to, the machine asking after each instruction that
	// allows one. IRET's stack goes back to the next byte with IE set.
	static const struct {
		const char* name;
		uint8_t code[4];
		uint8_t stack[6];
		int returnTo;
	} irqs[] = {
		{ "irq after iret that set ie: after the next", { 0xcf, 0x90, 0x90 }, { 0x01, 0x10, 0, 0, 0x02, 0x02 }, 0x1002 },
		{ "irq after sti, sti: after the second", { 0xfb, 0xfb, 0x90 }, { 0 }, 0x1002 },
		{ "irq after sti, popf (ie): after the popf", { 0xfb, 0x9d, 0x90 }, { 0x00, 0x02 }, 0x1002 },
		{ "irq after iret (ie), sti: after the sti", { 0xcf, 0xfb, 0x90 }, { 0x01, 0x10, 0, 0, 0x02, 0x02 }, 0x1002 },
		{ "irq after sti, mov aw,ss: after the mov", { 0xfb, 0x8c, 0xd0, 0x90 }, { 0 }, 0x1003 },
		{ "irq after sti, ds0: lodsb: after the lodsb", { 0xfb, 0x3e, 0xac, 0x90 }, { 0 }, 0x1003 },
		{ "irq after sti, lock lodsb: after the lodsb", { 0xfb, 0xf0, 0xac, 0x90 }, { 0 }, 0x1003 },
	};
	for (size_t n = 0; n < sizeof irqs / sizeof irqs[0]; ++n) {
		start(irqs[n].code, sizeof irqs[n].code);
		memcpy(ram + 0x8000, irqs[n].stack, sizeof irqs[n].stack);
		int returnTo = -1;
		for (int step = 0; step < 4 && returnTo < 0; ++step) {
			v30Instruction();
			if (cpu.poll && v30Irq(0x20)) {
				returnTo = ram[cpu.r[4]] | ram[cpu.r[4] + 1] << 8;
			}
		}
		check(irqs[n].name, returnTo, irqs[n].returnTo);
	}
	// A POPF that sets BRK, then STI: the trap after the STI
	static const uint8_t popfSti[] = { 0x9d, 0xfb, 0x90, 0x90 };
	start(popfSti, sizeof popfSti);
	ram[0x8000] = 0x00; ram[0x8001] = 0x01; // BRK
	v30Instruction();
	v30Instruction();
	check("brk after popf (brk), sti: after the sti", vectorTaken(), 1);
	check("brk after popf (brk), sti: returns to", ram[cpu.r[4]] | ram[cpu.r[4] + 1] << 8, 0x1002);
	// A divide by 0 returns after the divide, a REP before it too
	start(divide, sizeof divide);
	v30Instruction();
	check("divide by 0 returns after it", ram[cpu.r[4]] | ram[cpu.r[4] + 1] << 8, 0x1002);
	static const uint8_t repDivide[] = { 0xf3, 0xf6, 0xf3 };
	start(repDivide, sizeof repDivide);
	v30Instruction();
	v30Instruction();
	check("rep, divide by 0 returns after it", ram[cpu.r[4]] | ram[cpu.r[4] + 1] << 8, 0x1003);

	// The coprocessor's escapes do nothing: no INT 7, no register changed. (ares takes the ModRM byte
	// and no displacement; whether the chip takes a displacement is entry 12.)
	for (uint8_t op = 0xd8; op <= 0xdf; ++op) {
		const uint8_t escape[] = { op, 0x90, 0x90 };
		start(escape, sizeof escape);
		uint16_t const before[8] = { cpu.r[0], cpu.r[1], cpu.r[2], cpu.r[3], cpu.r[4], cpu.r[5], cpu.r[6], cpu.r[7] };
		v30Instruction();
		char what[40];
		snprintf(what, sizeof what, "escape %02x: no interrupt", op);
		check(what, vectorTaken(), -1);
		snprintf(what, sizeof what, "escape %02x: registers", op);
		check(what, memcmp(before, cpu.r, sizeof before) == 0, 1);
	}
}

// The flags the manuals leave undefined, as FluBBa's WSCpuTest 0.7.6 finds them on the chip (its README
// and source), each case worked by hand; and 0x82 as 0x80. Arithmetic flags only (0x08d5: V, S, Z, AC, P
// and CY); a divide error's are the ones it pushed.
#define ARITHMETIC 0x08d5
#define F_CY 0x0001
#define F_P 0x0004
#define F_AC 0x0010
#define F_Z 0x0040
#define F_S 0x0080
#define F_V 0x0800

struct Divide {
	const char* name;
	uint8_t code[2];
	uint16_t aw, dw, bw, psw;
	uint8_t mulCarry;           // 1 the 8 x 8 bit multiply's, 2 the 16 x 16's
	int vector;                 // 0 for a divide error, -1 for none
	uint16_t wantAw, wantDw, wantFlags;
};

static void flagTests(void) {
	static const struct Divide divides[] = {
		// DIV BL (16/8): CY and V are the last 8 x 8 multiply's; Z with remainder 0 and an odd quotient
		{ "divu 16/8, 9 / 3", { 0xf6, 0xf3 }, 0x0009, 0, 0x0003, 0x08d5, 1, -1, 0x0003, 0, F_CY | F_V | F_Z },
		{ "divu 16/8, 8 / 4", { 0xf6, 0xf3 }, 0x0008, 0, 0x0004, 0x08d5, 0, -1, 0x0002, 0, 0 },
		{ "divu 16/8, 7 / 2", { 0xf6, 0xf3 }, 0x0007, 0, 0x0002, 0x08d5, 0, -1, 0x0103, 0, 0 },
		{ "divu 16/8, 9 / 3, 16 x 16 carried", { 0xf6, 0xf3 }, 0x0009, 0, 0x0003, 0x08d5, 2, -1, 0x0003, 0, F_Z },
		// ...a divide error keeps AW, and Z depends on AW's top 10 bits: set for 0x300 + 3 and 0x100 + 3 x 3
		{ "divu 16/8, 0x300 / 3", { 0xf6, 0xf3 }, 0x0300, 0, 0x0003, F_Z | F_S | F_AC | F_P, 1, 0, 0x0300, 0,
			F_CY | F_V },
		{ "divu 16/8, 0xc0ff / 3", { 0xf6, 0xf3 }, 0xc0ff, 0, 0x0003, 0x0000, 2, 0, 0xc0ff, 0, F_Z },
		{ "divu 16/8, 0x4240 / 3", { 0xf6, 0xf3 }, 0x4240, 0, 0x0003, 0x0000, 0, 0, 0x4240, 0, F_Z },
		{ "divu 16/8, 0xc03f / 0", { 0xf6, 0xf3 }, 0xc03f, 0, 0x0000, 0x0000, 0, 0, 0xc03f, 0, F_Z },
		{ "divu 16/8, 0x0040 / 0", { 0xf6, 0xf3 }, 0x0040, 0, 0x0000, 0x08d5, 0, 0, 0x0040, 0, 0 },
		// IDIV BL (16/8): P, Z and S from the quotient; CY, V and AC cleared
		{ "divi 16/8, -7 / 2", { 0xf6, 0xfb }, 0xfff9, 0, 0x0002, 0x08d5, 1, -1, 0xfffd, 0, F_S },
		{ "divi 16/8, 0 / 5", { 0xf6, 0xfb }, 0x0000, 0, 0x0005, 0x0000, 1, -1, 0x0000, 0, F_Z | F_P },
		{ "divi 16/8, -127 / 1", { 0xf6, 0xfb }, 0xff81, 0, 0x0001, 0x0000, 0, -1, 0x0081, 0, F_S | F_P },
		// ...-128 is a divide error, whose CY and V are the last 8 x 8 multiply's; 0x8000 / 0 isn't
		{ "divi 16/8, -128 / 1", { 0xf6, 0xfb }, 0xff80, 0, 0x0001, 0x0000, 1, 0, 0xff80, 0, F_CY | F_V },
		{ "divi 16/8, 0x8000 / 0", { 0xf6, 0xfb }, 0x8000, 0, 0x0000, 0x08d5, 1, -1, 0x0081, 0, F_S | F_P },
		{ "divi 16/8, 0x7fff / 0", { 0xf6, 0xfb }, 0x7fff, 0, 0x0000, 0x0000, 0, 0, 0x7fff, 0, 0 },
		// ...where Z is set for the size of the number divided at 9, 11, 13 or 15 times the divisor's (16ths)
		{ "divi 16/8, 9 x 0x50 / 5", { 0xf6, 0xfb }, 0x02d0, 0, 0x0005, 0x0000, 0, 0, 0x02d0, 0, F_Z },
		{ "divi 16/8, 9 x 0x50 / -5", { 0xf6, 0xfb }, 0x02d0, 0, 0x00fb, 0x0000, 2, 0, 0x02d0, 0, F_Z },
		{ "divi 16/8, 10 x 0x50 / 5", { 0xf6, 0xfb }, 0x0320, 0, 0x0005, 0x08d5, 0, 0, 0x0320, 0, 0 },
		{ "divi 16/8, -0x700f / 0", { 0xf6, 0xfb }, 0x8ff1, 0, 0x0000, 0x0000, 0, 0, 0x8ff1, 0, F_Z },
		// DIV BW (32/16): CY and V are the last 16 x 16 multiply's
		{ "divu 32/16, 9 / 3", { 0xf7, 0xf3 }, 0x0009, 0, 0x0003, 0x08d5, 1, -1, 0x0003, 0, F_Z },
		{ "divu 32/16, 8 / 3, 16 x 16 carried", { 0xf7, 0xf3 }, 0x0008, 0, 0x0003, 0x0000, 2, -1, 0x0002, 2, F_CY | F_V },
		{ "divu 32/16, 0x10000 / 1", { 0xf7, 0xf3 }, 0x0000, 1, 0x0001, 0x08d5, 1, 0, 0x0000, 1, 0 },
		{ "divu 32/16, 0xc0004000 / 1", { 0xf7, 0xf3 }, 0x4000, 0xc000, 0x0001, 0x0000, 2, 0, 0x4000, 0xc000,
			F_Z | F_CY | F_V },
		{ "divu 32/16, 0x40003fff / 0", { 0xf7, 0xf3 }, 0x3fff, 0x4000, 0x0000, 0x0000, 0, 0, 0x3fff, 0x4000, F_Z },
		// IDIV BW (32/16): Z as DIVU's; -32768 a divide error; 0x80000000 / 0 isn't; CY and V
		// are the last 16 x 16 multiply's
		{ "divi 32/16, -9 / 3", { 0xf7, 0xfb }, 0xfff7, 0xffff, 0x0003, 0x08d5, 1, -1, 0xfffd, 0, F_Z },
		{ "divi 32/16, -8 / 3", { 0xf7, 0xfb }, 0xfff8, 0xffff, 0x0003, 0x0000, 1, -1, 0xfffe, 0xfffe, 0 },
		{ "divi 32/16, -32768 / 1", { 0xf7, 0xfb }, 0x8000, 0xffff, 0x0001, 0x0000, 1, 0, 0x8000, 0xffff, 0 },
		{ "divi 32/16, 0x80000000 / 0", { 0xf7, 0xfb }, 0x0000, 0x8000, 0x0000, 0x08d5, 1, -1, 0x8001, 0, F_Z },
		{ "divi 32/16, -9 / 3, 16 x 16 carried", { 0xf7, 0xfb }, 0xfff7, 0xffff, 0x0003, 0x0000, 2, -1, 0xfffd, 0,
			F_Z | F_CY | F_V },
		{ "divi 32/16, -0x9000 / 1", { 0xf7, 0xfb }, 0x7000, 0xffff, 0x0001, 0x0000, 2, 0, 0x7000, 0xffff,
			F_Z | F_CY | F_V },
		{ "divi 32/16, 0x70000fff / 0", { 0xf7, 0xfb }, 0x0fff, 0x7000, 0x0000, 0x0000, 0, 0, 0x0fff, 0x7000, F_Z },
		// AAM: P, Z and S from AL; divided by 0, Z when AL is below 0x40, CY and V the last 8 x 8 multiply's
		{ "aam 10, 37", { 0xd4, 0x0a }, 0x0025, 0, 0, 0x08d5, 1, -1, 0x0307, 0, 0 },
		{ "aam 0xff, 0x80", { 0xd4, 0xff }, 0x0080, 0, 0, 0x0000, 0, -1, 0x0080, 0, F_S },
		{ "aam 1, 0x8f", { 0xd4, 0x01 }, 0x008f, 0, 0, 0x08d5, 0, -1, 0x8f00, 0, F_Z | F_P },
		{ "aam 0, 0x3f", { 0xd4, 0x00 }, 0x123f, 0, 0, 0x08d5, 1, 0, 0x123f, 0, F_Z | F_CY | F_V },
		{ "aam 0, 0x40", { 0xd4, 0x00 }, 0x1240, 0, 0, 0x08d5, 0, 0, 0x1240, 0, 0 },
	};
	for (size_t n = 0; n < sizeof divides / sizeof divides[0]; ++n) {
		const struct Divide* d = &divides[n];
		start(d->code, sizeof d->code);
		cpu.r[0] = d->aw;
		cpu.r[2] = d->dw;
		cpu.r[3] = d->bw;
		cpu.psw = (uint16_t) (d->psw | 1 << V30_IE);
		cpu.mulCarry = d->mulCarry;
		v30Instruction();
		char what[80];
		snprintf(what, sizeof what, "%s: interrupt", d->name);
		check(what, vectorTaken() == 0 ? 0 : -1, d->vector);
		snprintf(what, sizeof what, "%s: aw", d->name);
		check(what, cpu.r[0], d->wantAw);
		snprintf(what, sizeof what, "%s: dw", d->name);
		check(what, cpu.r[2], d->wantDw);
		uint16_t const psw = d->vector == 0 ? (uint16_t) (ram[cpu.r[4] + 4] | ram[cpu.r[4] + 5] << 8) : v30Psw();
		snprintf(what, sizeof what, "%s: flags", d->name);
		check(what, psw & ARITHMETIC, d->wantFlags);
	}

	// An unsigned multiply clears Z on the mono WonderSwan and sets it on the Color; a signed one sets it on
	// both. A multiply's CY and V come back from the 16/8 divide after it.
	static const uint8_t mul[] = { 0xf6, 0xe3, 0xf6, 0xf3 }; // MUL BL, DIV BL
	static const uint8_t imul[] = { 0xf6, 0xeb };            // IMUL BL
	for (aswan = 0; aswan < 2; ++aswan) {
		char what[80];
		start(mul, sizeof mul);
		cpu.r[0] = 0x0010;
		cpu.r[3] = 0x0010;
		v30Instruction();
		snprintf(what, sizeof what, "mulu on the %s: flags", aswan ? "mono" : "color");
		check(what, v30Psw() & ARITHMETIC, F_CY | F_V | (aswan ? 0 : F_Z));
		cpu.psw &= (uint16_t) ~(F_CY | F_V);
		v30Instruction();
		snprintf(what, sizeof what, "divu 16/8 after mulu on the %s: flags", aswan ? "mono" : "color");
		check(what, v30Psw() & ARITHMETIC, F_CY | F_V);
		start(imul, sizeof imul);
		cpu.r[0] = 0x0002;
		cpu.r[3] = 0x0003;
		v30Instruction();
		snprintf(what, sizeof what, "muli on the %s: flags", aswan ? "mono" : "color");
		check(what, v30Psw() & ARITHMETIC, F_Z);
	}
	aswan = 0;

	// What each multiply keeps: its own size's CY, the other's left alone; AAD's is a 16 x 16 one's
	static const struct { const char* name; uint8_t code[4]; uint8_t length; uint16_t aw, bw; uint8_t before, after; } kept[] = {
		{ "mulu 8 x 8", { 0xf6, 0xe3 }, 2, 0x0010, 0x0010, 0, 1 },
		{ "mulu 8 x 8, small", { 0xf6, 0xe3 }, 2, 0x0002, 0x0010, 3, 2 },
		{ "muli 8 x 8", { 0xf6, 0xeb }, 2, 0x0040, 0x0002, 2, 3 },
		{ "mulu 16 x 16", { 0xf7, 0xe3 }, 2, 0x0100, 0x0100, 1, 3 },
		{ "muli 16 x 16, small", { 0xf7, 0xeb }, 2, 0x0100, 0x0010, 3, 1 },
		{ "muli reg,reg,imm8", { 0x6b, 0xc3, 0x40 }, 3, 0x0000, 0x0200, 0, 2 },
		{ "aad, 0x80 x 0xff", { 0xd5, 0x80 }, 2, 0xff00, 0, 1, 1 },
		{ "aad, 0x81 x 0xff", { 0xd5, 0x81 }, 2, 0xff00, 0, 1, 3 },
	};
	for (size_t n = 0; n < sizeof kept / sizeof kept[0]; ++n) {
		start(kept[n].code, kept[n].length);
		cpu.r[0] = kept[n].aw;
		cpu.r[3] = kept[n].bw;
		cpu.mulCarry = kept[n].before;
		v30Instruction();
		check(kept[n].name, cpu.mulCarry, kept[n].after);
	}

	// 0x82 as 0x80: each operation on AL with every immediate, from AL and CY of a few kinds
	static const uint8_t als[] = { 0x00, 0x01, 0x7f, 0x80, 0xff, 0x5a };
	int differ = 0;
	for (unsigned op = 0; op < 8; ++op) {
		for (unsigned imm = 0; imm < 256; ++imm) {
			for (size_t a = 0; a < sizeof als; ++a) {
				for (unsigned carry = 0; carry < 2; ++carry) {
					uint16_t got[2][2];
					for (unsigned form = 0; form < 2; ++form) {
						const uint8_t code[] = { (uint8_t) (0x80 + form * 2), (uint8_t) (0xc0 | op << 3), (uint8_t) imm };
						memcpy(ram + 0x1000, code, sizeof code);
						cpu.r[0] = (uint16_t) (0x3300 | als[a]);
						cpu.psw = (uint16_t) carry;
						cpu.pc = 0x1000;
						v30Flush_();
						v30Instruction();
						got[form][0] = cpu.r[0];
						got[form][1] = v30Psw();
					}
					differ += got[0][0] != got[1][0] || got[0][1] != got[1][1];
				}
			}
		}
	}
	check("0x82 and 0x80: results and flags that differ", differ, 0);
}

int main(void) {
	timingTests(getenv("V30TEST_PRINT") != NULL);
	pswTests();
	interruptTests();
	flagTests();
	printf("%d checks, %d failed; %d forms NEC times otherwise, as the core has them (arqPCKT docs/OPEN.md)\n",
		checks, failures, open);
	return failures ? 1 : 0;
}
