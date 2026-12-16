/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// tlcs900test: the TLCS-900/H (cpu/tlcs900) against Toshiba's TLCS-900/H CPU manual (CPU900H, 2001-03-16),
// Appendix B's instruction lists.
// - Clocks: every form the lists time, both counts for those that branch, at 2 clocks a state.
// - Flags: what the lists give each flag (0, 1, unchanged, or what the operation does), on chosen values.
//
// A count is the clocks from the instruction's start to the next one's, the queue full (4 bytes) before
// it and the clocks it leaves to pass counted as passed: the instruction and the NOP after it, less the
// NOP's 4. The bus is 16 bits wide everywhere and each access takes 1 state (2 clocks), as ares's Neo
// Geo Pocket bus has it with no waits: a byte, or a word at an even address, is one access; a word at an
// odd address two; a long two, or three at an odd address. A branch lands on an even address, and its
// count takes in the first fetch there. Memory operands are (XIX) (at 0x2000, holding 3), unless the
// form is about another mode.
//
// Where the core times a form differently from Toshiba, the form is listed with the core's count and the
// number of its entry in arqPCKT's docs/OPEN.md, and checked against that count; where a result or flag
// differs, the number of cases it differs in is (knowns, below). The difference is known and not yet
// settled, and a change to either shows. The run prints how many there are.
#include "tlcs900.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Tlcs900 cpu;
static uint8_t ram[1 << 20];
static uint64_t elapsed;
static int failures, checks, open;

static uint32_t accesses(uint32_t size, uint32_t address) {
	if (size == 1) {
		return 1;
	}
	if (size == 2) {
		return address & 1 ? 2 : 1;
	}
	return address & 1 ? 3 : 2;
}

static uint32_t testRead(uint32_t size, uint32_t address) {
	elapsed += 2 * accesses(size, address);
	uint32_t data = 0;
	for (uint32_t n = 0; n < size; ++n) {
		data |= (uint32_t) ram[(address + n) & 0xfffff] << 8 * n;
	}
	return data;
}

static void testWrite(uint32_t size, uint32_t address, uint32_t data) {
	elapsed += 2 * accesses(size, address);
	for (uint32_t n = 0; n < size; ++n) {
		ram[(address + n) & 0xfffff] = (uint8_t) (data >> 8 * n);
	}
}

#define tlcs cpu
#define TLCS_STEP(clocks) (elapsed += (clocks))
#define TLCS_WIDTH(address) ((void) (address), 2u)
#define TLCS_SPEED(size, address) (2 * accesses((size), (address)))
#define TLCS_READ(size, address) testRead((size), (address))
#define TLCS_WRITE(size, address, data) testWrite((size), (address), (data))
#include "tlcs900.inc"

static void check(const char* what, long got, long want) {
	checks++;
	if (got != want) {
		printf("%s: %ld, not %ld\n", what, got, want);
		failures++;
	}
}

// The registers, current bank 0: XWA XBC XDE XHL, then XIX XIY XIZ XSP.
#define XWA cpu.bank[0][0]
#define XBC cpu.bank[0][1]
#define XDE cpu.bank[0][2]
#define XHL cpu.bank[0][3]
#define XIX cpu.x[0]
#define XIY cpu.x[1]
#define XIZ cpu.x[2]
#define XSP_ cpu.x[3]

enum Setup { NONE, C1 };

// A fresh chip with its program at 0x1000 and NOPs (0) everywhere else but: 3 at (XIX), the stack at
// 0x8000 holding 0x00001100 (and, as RETI reads it, SR 0x1100 and PC 0); the interrupt vectors (0xffff00,
// seen at 0xfff00) all 0x00001200. XWA 1 (A 1), XBC 3 (B 0, C 3: BC counts 3), XDE 0x4000, XHL 0x5000, XIX
// 0x2000, XIY 0x3000, XIZ 0x6000, XSP 0x8000 (C1: XBC 1); the flags clear, interrupts masked; the queue
// full.
static void start(const uint8_t* code, size_t length, enum Setup setup) {
	memset(ram, 0, sizeof ram);
	ram[0x2000] = 3;
	static const uint8_t stack[] = { 0x00, 0x11, 0x00, 0x00 };
	memcpy(ram + 0x8000, stack, sizeof stack);
	for (unsigned n = 0; n < 64; ++n) {
		ram[0xfff00 + n * 4 + 1] = 0x12;
	}
	if (length) {
		memcpy(ram + 0x1000, code, length);
	}
	tlcsPower();
	XWA = 1;
	XBC = setup == C1 ? 1 : 3;
	XDE = 0x4000;
	XHL = 0x5000;
	XIX = 0x2000;
	XIY = 0x3000;
	XIZ = 0x6000;
	XSP_ = 0x8000;
	tlcsJump(0x1000);
	tlcsPrefetch_(4);
	tlcs.pic = 0;
	elapsed = 0;
}

static long clocksOf(const uint8_t* code, size_t length, enum Setup setup) {
	start(code, length, setup);
	tlcsInstruction();
	tlcsInstruction(); // the NOP after it
	return (long) (elapsed + cpu.pic) - 4;
}

struct Timing {
	const char* name;
	uint8_t code[8];
	uint8_t length;
	enum Setup setup;
	int states; // Toshiba's
	int core;   // when the core's differs: its clocks, and its entry in arqPCKT's docs/OPEN.md
	int entry;
};

// T(name, states, setup, bytes...): a form and Toshiba's states; O(name, states, core, entry, setup,
// bytes...): one the core times differently, with the core's clocks. Sizes are .b, .w and .l.
#define T(name, states, setup, ...) { name, { __VA_ARGS__ }, sizeof((uint8_t[]) { __VA_ARGS__ }), setup, states, 0, 0 }
#define O(name, states, core, entry, setup, ...) \
	{ name, { __VA_ARGS__ }, sizeof((uint8_t[]) { __VA_ARGS__ }), setup, states, core, entry }
// A difference the core settles Toshiba's way (Not ares's, provisionally): checked at Toshiba's count,
// or with TLCS_ARES (ares's way, for checks against it) at the core's.
#ifdef TLCS_ARES
#define A O
#else
#define A(name, states, core, entry, setup, ...) T(name, states, setup, __VA_ARGS__)
#endif
static const struct Timing timings[] = {
	// (1) Load: r is C, HL or XHL; R is A, WA or XWA
	T("ld R,r.b", 2, NONE, 0xcb, 0x89),
	T("ld R,r.w", 2, NONE, 0xdb, 0x89),
	T("ld R,r.l", 2, NONE, 0xeb, 0x89),
	T("ld r,R.b", 2, NONE, 0xcb, 0x99),
	T("ld r,R.w", 2, NONE, 0xdb, 0x99),
	T("ld r,R.l", 2, NONE, 0xeb, 0x99),
	T("ld r,#3.b", 2, NONE, 0xcb, 0xa9),
	T("ld r,#3.w", 2, NONE, 0xdb, 0xa9),
	T("ld r,#3.l", 2, NONE, 0xeb, 0xa9),
	T("ld R,#.b", 2, NONE, 0x21, 0x12),
	T("ld R,#.w", 3, NONE, 0x31, 0x34, 0x12),
	O("ld R,#.l", 5, 12, 39, NONE, 0x41, 0x78, 0x56, 0x34, 0x12),
	T("ld r,#.b", 3, NONE, 0xcb, 0x03, 0x12),
	T("ld r,#.w", 4, NONE, 0xdb, 0x03, 0x34, 0x12),
	O("ld r,#.l", 6, 14, 39, NONE, 0xeb, 0x03, 0x78, 0x56, 0x34, 0x12),
	T("ld R,(mem).b", 4, NONE, 0x84, 0x21),
	T("ld R,(mem).w", 4, NONE, 0x94, 0x21),
	T("ld R,(mem).l", 6, NONE, 0xa4, 0x21),
	T("ld (mem),R.b", 4, NONE, 0xb4, 0x41),
	T("ld (mem),R.w", 4, NONE, 0xb4, 0x51),
	T("ld (mem),R.l", 6, NONE, 0xb4, 0x61),
	T("ld (#8),#.b", 5, NONE, 0x08, 0x40, 0x12),
	T("ld (#8),#.w", 6, NONE, 0x0a, 0x40, 0x34, 0x12),
	T("ld (mem),#.b", 5, NONE, 0xb4, 0x00, 0x12),
	T("ld (mem),#.w", 6, NONE, 0xb4, 0x02, 0x34, 0x12),
	T("ld (#16),(mem).b", 8, NONE, 0x84, 0x19, 0x00, 0x30),
	T("ld (#16),(mem).w", 8, NONE, 0x94, 0x19, 0x00, 0x30),
	T("ld (mem),(#16).b", 8, NONE, 0xb4, 0x14, 0x00, 0x30),
	T("ld (mem),(#16).w", 8, NONE, 0xb4, 0x16, 0x00, 0x30),
	T("push F", 3, NONE, 0x18),
	T("push A", 3, NONE, 0x14),
	T("push R.w", 3, NONE, 0x29),
	T("push R.l", 5, NONE, 0x39),
	T("push r.b", 4, NONE, 0xcb, 0x04),
	T("push r.w", 4, NONE, 0xdb, 0x04),
	T("push r.l", 6, NONE, 0xeb, 0x04),
	T("push #.b", 4, NONE, 0x09, 0x12),
	T("push #.w", 5, NONE, 0x0b, 0x34, 0x12),
	T("push (mem).b", 6, NONE, 0x84, 0x04),
	T("push (mem).w", 6, NONE, 0x94, 0x04),
	T("pop F", 4, NONE, 0x19),
	T("pop A", 4, NONE, 0x15),
	T("pop R.w", 4, NONE, 0x49),
	T("pop R.l", 6, NONE, 0x59),
	T("pop r.b", 5, NONE, 0xcb, 0x05),
	T("pop r.w", 5, NONE, 0xdb, 0x05),
	A("pop r.l", 7, 16, 43, NONE, 0xeb, 0x05),
	T("pop (mem).b", 7, NONE, 0xb4, 0x04),
	T("pop (mem).w", 7, NONE, 0xb4, 0x06),
	T("lda R,mem.w", 4, NONE, 0xb4, 0x21),
	T("lda R,mem.l", 4, NONE, 0xb4, 0x31),
	O("ldar.w", 7, 16, 39, NONE, 0xf3, 0x13, 0x10, 0x00, 0x21),
	O("ldar.l", 7, 16, 39, NONE, 0xf3, 0x13, 0x10, 0x00, 0x31),
	// (2) Exchange
	T("ex F,F'", 2, NONE, 0x16),
	T("ex R,r.b", 3, NONE, 0xcb, 0xb9),
	T("ex R,r.w", 3, NONE, 0xdb, 0xb9),
	T("ex (mem),R.b", 6, NONE, 0x84, 0x31),
	T("ex (mem),R.w", 6, NONE, 0x94, 0x31),
	T("mirr", 3, NONE, 0xdb, 0x16),
	// (3) Load, increment and decrement, and compare: BC 3; CPIR and CPDR find no match
	T("ldi.b", 8, NONE, 0x83, 0x10),
	T("ldi.w", 8, NONE, 0x93, 0x10),
	T("ldi (xix+),(xiy+).b", 8, NONE, 0x85, 0x10),
	O("ldir.b, BC 3", 22, 56, 40, NONE, 0x83, 0x11),
	O("ldir.w, BC 3", 22, 56, 40, NONE, 0x93, 0x11),
	O("ldir.b, BC 1", 8, 20, 40, C1, 0x83, 0x11),
	T("ldd.b", 8, NONE, 0x83, 0x12),
	T("ldd.w", 8, NONE, 0x93, 0x12),
	O("lddr.b, BC 3", 22, 56, 40, NONE, 0x83, 0x13),
	O("lddr.w, BC 3", 22, 56, 40, NONE, 0x93, 0x13),
	T("cpi.b", 6, NONE, 0x83, 0x14),
	T("cpi.w", 6, NONE, 0x93, 0x14),
	O("cpir.b, BC 3", 19, 50, 40, NONE, 0x83, 0x15),
	O("cpir.w, BC 3", 19, 50, 40, NONE, 0x93, 0x15),
	O("cpir.b, BC 1", 7, 18, 40, C1, 0x83, 0x15),
	T("cpd.b", 6, NONE, 0x83, 0x16),
	T("cpd.w", 6, NONE, 0x93, 0x16),
	O("cpdr.b, BC 3", 19, 52, 40, NONE, 0x83, 0x17),
	O("cpdr.w, BC 3", 19, 52, 40, NONE, 0x93, 0x17),
	// (4) Arithmetic beyond the eight operations (alu, below)
	T("inc #3,r.b", 2, NONE, 0xcb, 0x61),
	T("inc #3,r.w", 2, NONE, 0xdb, 0x61),
	T("inc #3,r.l", 2, NONE, 0xeb, 0x61),
	T("inc #3,(mem).b", 6, NONE, 0x84, 0x61),
	T("inc #3,(mem).w", 6, NONE, 0x94, 0x61),
	T("dec #3,r.b", 2, NONE, 0xcb, 0x69),
	T("dec #3,r.w", 2, NONE, 0xdb, 0x69),
	T("dec #3,r.l", 2, NONE, 0xeb, 0x69),
	T("dec #3,(mem).b", 6, NONE, 0x84, 0x69),
	T("dec #3,(mem).w", 6, NONE, 0x94, 0x69),
	T("neg.b", 2, NONE, 0xcb, 0x07),
	T("neg.w", 2, NONE, 0xdb, 0x07),
	T("extz.w", 3, NONE, 0xdb, 0x12),
	T("extz.l", 3, NONE, 0xeb, 0x12),
	T("exts.w", 3, NONE, 0xdb, 0x13),
	T("exts.l", 3, NONE, 0xeb, 0x13),
	T("daa", 4, NONE, 0xcb, 0x10),
	T("paa.w", 4, NONE, 0xdb, 0x14),
	T("paa.l", 4, NONE, 0xeb, 0x14),
	// Multiplies and divides: RR is WA (a byte's) or XDE (a word's); r is C or BC (3); (mem) 3
	T("mul RR,r.b", 11, NONE, 0xcb, 0x41),
	T("mul RR,r.w", 14, NONE, 0xdb, 0x42),
	T("mul rr,#.b", 12, NONE, 0xcb, 0x08, 0x12),
	T("mul rr,#.w", 15, NONE, 0xdb, 0x08, 0x34, 0x12),
	T("mul RR,(mem).b", 13, NONE, 0x84, 0x41),
	T("mul RR,(mem).w", 16, NONE, 0x94, 0x42),
	T("muls RR,r.b", 9, NONE, 0xcb, 0x49),
	T("muls RR,r.w", 12, NONE, 0xdb, 0x4a),
	T("muls rr,#.b", 10, NONE, 0xcb, 0x09, 0x12),
	T("muls rr,#.w", 13, NONE, 0xdb, 0x09, 0x34, 0x12),
	T("muls RR,(mem).b", 11, NONE, 0x84, 0x49),
	T("muls RR,(mem).w", 14, NONE, 0x94, 0x4a),
	T("div RR,r.b", 15, NONE, 0xcb, 0x51),
	T("div RR,r.w", 23, NONE, 0xdb, 0x52),
	T("div rr,#.b", 15, NONE, 0xcb, 0x0a, 0x03),
	T("div rr,#.w", 23, NONE, 0xdb, 0x0a, 0x03, 0x00),
	T("div RR,(mem).b", 16, NONE, 0x84, 0x51),
	T("div RR,(mem).w", 24, NONE, 0x94, 0x52),
	T("divs RR,r.b", 18, NONE, 0xcb, 0x59),
	T("divs RR,r.w", 26, NONE, 0xdb, 0x5a),
	T("divs rr,#.b", 18, NONE, 0xcb, 0x0b, 0x03),
	T("divs rr,#.w", 26, NONE, 0xdb, 0x0b, 0x03, 0x00),
	T("divs RR,(mem).b", 19, NONE, 0x84, 0x59),
	T("divs RR,(mem).w", 27, NONE, 0x94, 0x5a),
	A("mula", 19, 42, 43, NONE, 0xd9, 0x19),
	T("minc1", 5, NONE, 0xd9, 0x38, 0x07, 0x00),
	T("minc2", 5, NONE, 0xd9, 0x39, 0x06, 0x00),
	T("minc4", 5, NONE, 0xd9, 0x3a, 0x04, 0x00),
	T("mdec1", 4, NONE, 0xd9, 0x3c, 0x07, 0x00),
	T("mdec2", 4, NONE, 0xd9, 0x3d, 0x06, 0x00),
	T("mdec4", 4, NONE, 0xd9, 0x3e, 0x04, 0x00),
	// (5) CPL (the logical operations are with the arithmetic ones, in alu)
	T("cpl.b", 2, NONE, 0xcb, 0x06),
	T("cpl.w", 2, NONE, 0xdb, 0x06),
	// (6) Bit operations: bit 3, or bit A (1)
	T("ldcf #4,r.b", 3, NONE, 0xcb, 0x23, 0x03),
	T("ldcf #4,r.w", 3, NONE, 0xdb, 0x23, 0x03),
	T("ldcf A,r.b", 3, NONE, 0xcb, 0x2b),
	T("ldcf A,r.w", 3, NONE, 0xdb, 0x2b),
	T("ldcf #3,(mem)", 6, NONE, 0xb4, 0x9b),
	T("ldcf A,(mem)", 6, NONE, 0xb4, 0x2b),
	T("stcf #4,r.b", 3, NONE, 0xcb, 0x24, 0x03),
	T("stcf #4,r.w", 3, NONE, 0xdb, 0x24, 0x03),
	T("stcf A,r.b", 3, NONE, 0xcb, 0x2c),
	T("stcf A,r.w", 3, NONE, 0xdb, 0x2c),
	T("stcf #3,(mem)", 7, NONE, 0xb4, 0xa3),
	A("stcf A,(mem)", 7, 16, 43, NONE, 0xb4, 0x2c),
	T("andcf #4,r.b", 3, NONE, 0xcb, 0x20, 0x03),
	T("andcf #4,r.w", 3, NONE, 0xdb, 0x20, 0x03),
	T("andcf A,r.b", 3, NONE, 0xcb, 0x28),
	T("andcf A,r.w", 3, NONE, 0xdb, 0x28),
	T("andcf #3,(mem)", 6, NONE, 0xb4, 0x83),
	T("andcf A,(mem)", 6, NONE, 0xb4, 0x28),
	T("orcf #4,r.b", 3, NONE, 0xcb, 0x21, 0x03),
	T("orcf #4,r.w", 3, NONE, 0xdb, 0x21, 0x03),
	T("orcf A,r.b", 3, NONE, 0xcb, 0x29),
	T("orcf A,r.w", 3, NONE, 0xdb, 0x29),
	T("orcf #3,(mem)", 6, NONE, 0xb4, 0x8b),
	T("orcf A,(mem)", 6, NONE, 0xb4, 0x29),
	T("xorcf #4,r.b", 3, NONE, 0xcb, 0x22, 0x03),
	T("xorcf #4,r.w", 3, NONE, 0xdb, 0x22, 0x03),
	T("xorcf A,r.b", 3, NONE, 0xcb, 0x2a),
	T("xorcf A,r.w", 3, NONE, 0xdb, 0x2a),
	T("xorcf #3,(mem)", 6, NONE, 0xb4, 0x93),
	T("xorcf A,(mem)", 6, NONE, 0xb4, 0x2a),
	T("rcf", 2, NONE, 0x10),
	T("scf", 2, NONE, 0x11),
	T("ccf", 2, NONE, 0x12),
	T("zcf", 2, NONE, 0x13),
	T("bit #4,r.b", 3, NONE, 0xcb, 0x33, 0x03),
	T("bit #4,r.w", 3, NONE, 0xdb, 0x33, 0x03),
	T("bit #3,(mem)", 6, NONE, 0xb4, 0xcb),
	T("res #4,r.b", 3, NONE, 0xcb, 0x30, 0x03),
	T("res #4,r.w", 3, NONE, 0xdb, 0x30, 0x03),
	T("res #3,(mem)", 7, NONE, 0xb4, 0xb3),
	T("set #4,r.b", 3, NONE, 0xcb, 0x31, 0x03),
	T("set #4,r.w", 3, NONE, 0xdb, 0x31, 0x03),
	T("set #3,(mem)", 7, NONE, 0xb4, 0xbb),
	T("chg #4,r.b", 3, NONE, 0xcb, 0x32, 0x03),
	T("chg #4,r.w", 3, NONE, 0xdb, 0x32, 0x03),
	T("chg #3,(mem)", 7, NONE, 0xb4, 0xc3),
	T("tset #4,r.b", 4, NONE, 0xcb, 0x34, 0x03),
	T("tset #4,r.w", 4, NONE, 0xdb, 0x34, 0x03),
	T("tset #3,(mem)", 7, NONE, 0xb4, 0xab),
	T("bs1f", 3, NONE, 0xd9, 0x0e),
	T("bs1b", 3, NONE, 0xd9, 0x0f),
	// (7) Special operations and CPU control: cr is DMAM0, DMAC0 or DMAS0
	T("nop", 2, NONE, 0x00),
	T("ei", 3, NONE, 0x06, 0x00),
	T("di", 4, NONE, 0x06, 0x07),
	T("push SR", 3, NONE, 0x02),
	T("pop SR", 4, NONE, 0x03),
	O("swi", 19, 46, 44, NONE, 0xf9),
	T("halt", 6, NONE, 0x05),
	T("ldc cr,r.b", 3, NONE, 0xcb, 0x2e, 0x22),
	T("ldc cr,r.w", 3, NONE, 0xdb, 0x2e, 0x20),
	T("ldc cr,r.l", 3, NONE, 0xeb, 0x2e, 0x00),
	T("ldc r,cr.b", 3, NONE, 0xcb, 0x2f, 0x22),
	T("ldc r,cr.w", 3, NONE, 0xdb, 0x2f, 0x20),
	T("ldc r,cr.l", 3, NONE, 0xeb, 0x2f, 0x00),
	O("ldx", 8, 18, 39, NONE, 0xf7, 0x00, 0x40, 0x00, 0x12, 0x00),
	T("link", 8, NONE, 0xeb, 0x0c, 0x10, 0x00),
	T("unlk", 7, NONE, 0xeb, 0x0d),
	T("ldf", 2, NONE, 0x17, 0x01),
	T("incf", 2, NONE, 0x0c),
	T("decf", 2, NONE, 0x0d),
	T("scc.b", 2, NONE, 0xcb, 0x78),
	T("scc.w", 2, NONE, 0xdb, 0x78),
	// (8) RLD and RRD (the rotates and shifts are in shifts, below)
	T("rld", 14, NONE, 0x84, 0x06),
	T("rrd", 14, NONE, 0x84, 0x07),
	// (9) Jumps, calls and returns: to 0x1100 or 0x1012, (XIY) for mem; cc T or F
	T("jp #16", 5, NONE, 0x1a, 0x00, 0x11),
	A("jp #24", 6, 10, 42, NONE, 0x1b, 0x00, 0x11, 0x00),
	T("jr taken", 5, NONE, 0x68, 0x10),
	T("jr not taken", 2, NONE, 0x60, 0x10),
	T("jrl taken", 5, NONE, 0x78, 0x0f, 0x00),
	T("jrl not taken", 2, NONE, 0x70, 0x0f, 0x00),
	T("jp cc,mem taken", 7, NONE, 0xb5, 0xd8),
	T("jp cc,mem not taken", 4, NONE, 0xb5, 0xd0),
	A("call #16", 9, 20, 41, NONE, 0x1c, 0x00, 0x11),
	A("call #24", 10, 22, 41, NONE, 0x1d, 0x00, 0x11, 0x00),
	A("calr", 10, 22, 41, NONE, 0x1e, 0x0f, 0x00),
	A("call cc,mem taken", 12, 26, 41, NONE, 0xb5, 0xe8),
	T("call cc,mem not taken", 4, NONE, 0xb5, 0xe0),
	T("djnz taken.b", 6, NONE, 0xcb, 0x1c, 0x0f),
	T("djnz not taken.b", 4, C1, 0xcb, 0x1c, 0x0f),
	T("djnz taken.w", 6, NONE, 0xd9, 0x1c, 0x0f),
	T("djnz not taken.w", 4, C1, 0xd9, 0x1c, 0x0f),
	A("ret", 9, 20, 41, NONE, 0x0e),
	A("ret cc taken", 12, 26, 41, NONE, 0xb0, 0xf8),
	T("ret cc not taken", 4, NONE, 0xb0, 0xf0),
	A("retd", 11, 24, 41, NONE, 0x0f, 0x04, 0x00),
	A("reti", 12, 26, 41, NONE, 0x07),
	// (10) Addressing modes, on LD A,(mem).b (4): (R) + 0, (R+d8) + 1, (#8) + 1, (#16) + 2, (#24) + 3,
	// (r) + 1, (r+d16) + 3, (r+r8) + 3, (r+r16) + 3, (-r) + 1, (r+) + 1
	T("(R+d8)", 5, NONE, 0x8c, 0x10, 0x21),
	T("(#8)", 5, NONE, 0xc0, 0x40, 0x21),
	T("(#16)", 6, NONE, 0xc1, 0x00, 0x20, 0x21),
	T("(#24)", 7, NONE, 0xc2, 0x00, 0x20, 0x00, 0x21),
	T("(r)", 5, NONE, 0xc3, 0xf0, 0x21),
	T("(r+d16)", 7, NONE, 0xc3, 0xf1, 0x10, 0x00, 0x21),
	T("(r+r8)", 7, NONE, 0xc3, 0x03, 0xf0, 0xe4, 0x21),
	T("(r+r16)", 7, NONE, 0xc3, 0x07, 0xf0, 0xe4, 0x21),
	T("(-r)", 5, NONE, 0xc4, 0xf0, 0x21),
	T("(r+)", 5, NONE, 0xc5, 0xf0, 0x21),
};

// The eight operations of (4) and (5), each in its five forms, all three sizes where Toshiba has them.
struct Alu {
	const char* name;
	uint8_t rr, imm, rmem, memr, memimm; // R,r; r,#; R,(mem); (mem),R; (mem),#
	int states[5][3];                    // Toshiba's, by form and size (0: none)
	int core[5][3], entry[5][3];         // where the core differs
};

#define ALU_STATES { { 2, 2, 2 }, { 3, 4, 6 }, { 4, 4, 6 }, { 6, 6, 10 }, { 7, 8, 0 } }
// r,# in longs: 6 bytes, more than the queue holds (entry 39)
#define ALU_OPEN { [1] = { [2] = 14 } }, { [1] = { [2] = 39 } }
static const struct Alu alus[] = {
	{ "add", 0x80, 0xc8, 0x80, 0x88, 0x38, ALU_STATES, ALU_OPEN },
	{ "adc", 0x90, 0xc9, 0x90, 0x98, 0x39, ALU_STATES, ALU_OPEN },
	{ "sub", 0xa0, 0xca, 0xa0, 0xa8, 0x3a, ALU_STATES, ALU_OPEN },
	{ "sbc", 0xb0, 0xcb, 0xb0, 0xb8, 0x3b, ALU_STATES, ALU_OPEN },
	{ "and", 0xc0, 0xcc, 0xc0, 0xc8, 0x3c, ALU_STATES, ALU_OPEN },
	{ "xor", 0xd0, 0xcd, 0xd0, 0xd8, 0x3d, ALU_STATES, ALU_OPEN },
	{ "or", 0xe0, 0xce, 0xe0, 0xe8, 0x3e, ALU_STATES, ALU_OPEN },
	{ "cp", 0xf0, 0xcf, 0xf0, 0xf8, 0x3f, { { 2, 2, 2 }, { 3, 4, 6 }, { 4, 4, 6 }, { 4, 4, 6 }, { 5, 6, 0 } },
		ALU_OPEN },
};

// The rotates and shifts of (8): by #4 (4, 8 and 16), by A (1), and in memory (by 1); 3 + n / 4 states.
static const struct Shift {
	const char* name;
	uint8_t code; // #4,r; A,r is 0x10 more, (mem) 0x90 less
} shifts[] = {
	{ "rlc", 0xe8 }, { "rrc", 0xe9 }, { "rl", 0xea }, { "rr", 0xeb },
	{ "sla", 0xec }, { "sra", 0xed }, { "sll", 0xee }, { "srl", 0xef },
};

static const char* const sizeNames[3] = { ".b", ".w", ".l" };

static void timed(const char* name, const uint8_t* code, size_t length, enum Setup setup, int states, int core,
	int entry, bool print) {
	long const got = clocksOf(code, length, setup);
	if (print) {
		printf("%-24s Toshiba %3d core %3ld%s\n", name, states * 2, got, got != states * 2 ? "  differs" : "");
	}
	char what[96];
	if (core) {
		snprintf(what, sizeof what, "%s (Toshiba %d, OPEN.md entry %d)", name, states * 2, entry);
		check(what, got, core);
		open++;
	} else {
		check(name, got, states * 2);
	}
}

static void timingTests(bool print) {
	for (size_t n = 0; n < sizeof timings / sizeof timings[0]; ++n) {
		struct Timing const* t = &timings[n];
		timed(t->name, t->code, t->length, t->setup, t->states, t->core, t->entry, print);
	}
	for (size_t n = 0; n < sizeof alus / sizeof alus[0]; ++n) {
		struct Alu const* a = &alus[n];
		for (unsigned form = 0; form < 5; ++form) {
			for (unsigned size = 0; size < 3; ++size) {
				if (!a->states[form][size]) {
					continue;
				}
				uint8_t code[8];
				size_t length = 0;
				static const char* const forms[5] = { " R,r", " r,#", " R,(mem)", " (mem),R", " (mem),#" };
				uint8_t const prefix = (uint8_t) (0xcb + 0x10 * size), memory = (uint8_t) (0x84 + 0x10 * size);
				switch (form) {
				case 0:
					code[length++] = prefix;
					code[length++] = (uint8_t) (a->rr + 1);
					break;
				case 1:
					code[length++] = prefix;
					code[length++] = a->imm;
					for (unsigned b = 0; b < 1u << size; ++b) {
						code[length++] = (uint8_t) (0x12 + b);
					}
					break;
				case 2:
					code[length++] = memory;
					code[length++] = (uint8_t) (a->rmem + 1);
					break;
				case 3:
					code[length++] = memory;
					code[length++] = (uint8_t) (a->memr + 1);
					break;
				default:
					code[length++] = memory;
					code[length++] = a->memimm;
					for (unsigned b = 0; b < 1u << size; ++b) {
						code[length++] = (uint8_t) (0x12 + b);
					}
					break;
				}
				char name[48];
				snprintf(name, sizeof name, "%s%s%s", a->name, forms[form], sizeNames[size]);
				timed(name, code, length, NONE, a->states[form][size], a->core[form][size], a->entry[form][size],
					print);
			}
		}
	}
	for (size_t n = 0; n < sizeof shifts / sizeof shifts[0]; ++n) {
		struct Shift const* s = &shifts[n];
		for (unsigned size = 0; size < 3; ++size) {
			uint8_t const prefix = (uint8_t) (0xcb + 0x10 * size);
			static const unsigned counts[] = { 4, 8, 16 };
			for (unsigned c = 0; c < 3; ++c) {
				uint8_t const code[] = { prefix, s->code, (uint8_t) (counts[c] & 15) };
				char name[48];
				snprintf(name, sizeof name, "%s #%u,r%s", s->name, counts[c], sizeNames[size]);
				timed(name, code, sizeof code, NONE, 3 + (int) counts[c] / 4, 0, 0, print);
			}
			uint8_t const byA[] = { prefix, (uint8_t) (s->code + 0x10) };
			char name[48];
			snprintf(name, sizeof name, "%s A,r%s (A 1)", s->name, sizeNames[size]);
			timed(name, byA, sizeof byA, NONE, 3, 0, 0, print);
			if (size < 2) {
				uint8_t const inMemory[] = { (uint8_t) (0x84 + 0x10 * size), (uint8_t) (s->code - 0x70) };
				snprintf(name, sizeof name, "%s (mem)%s", s->name, sizeNames[size]);
				timed(name, inMemory, sizeof inMemory, NONE, 6, 0, 0, print);
			}
		}
	}
	// (11) Interrupts: one taken (18 states), and micro DMA's transfers (8, 8 and 12) and counter (5)
	start(NULL, 0, NONE);
	tlcsInterrupt(0x40);
	tlcsInstruction();
	long const interrupt = (long) (elapsed + cpu.pic) - 4;
	if (print) {
		printf("%-24s Toshiba %3d core %3ld\n", "interrupt", 36, interrupt);
	}
	check("interrupt (Toshiba 36, OPEN.md entry 44)", interrupt, 46);
	open++;
	static const int transfers[4] = { 8, 8, 12, 5 };
	static const char* const dmaNames[4] = { "dma.b", "dma.w", "dma.l", "dma counter" };
	for (unsigned kind = 0; kind < 4; ++kind) {
		start(NULL, 0, NONE);
		cpu.dma[0][0] = 0x3000;
		cpu.dma[1][0] = 0x4000;
		cpu.dma[2][0] = (kind < 3 ? kind : 5u << 2) << 16 | 2;
		tlcsDma(0);
		tlcsInstruction();
		long const got = (long) (elapsed + cpu.pic) - 4;
		if (print) {
			printf("%-24s Toshiba %3d core %3ld\n", dmaNames[kind], transfers[kind] * 2, got);
		}
#ifdef TLCS_ARES
		if (kind == 2) { // a long's transfer (Toshiba 24, entry 45)
			check("dma.l (Toshiba 24, OPEN.md entry 45)", got, 20);
			open++;
		} else {
			check(dmaNames[kind], got, transfers[kind] * 2);
		}
#else
		check(dmaNames[kind], got, transfers[kind] * 2);
#endif
	}
}

// ---- Flags. Each family runs its forms over values (every byte; for words and longs, edge values and a
// few dozen random ones) from flags set beforehand, and counts the cases where the result or a flag isn't
// what Toshiba defines (Appendix A's page for the instruction). A flag Toshiba leaves undefined isn't
// checked. Where the core differs, the count of cases is known and listed with its entry in arqPCKT's
// docs/OPEN.md.

enum { RESULT, FS, FZ, FH, FV, FN, FC, ITEMS };
static const char* const itemNames[ITEMS] = { "result", "S", "Z", "H", "V", "N", "C" };

struct Want {
	uint32_t result;
	bool checkResult;
	int8_t f[ITEMS]; // FS..FC: 0 or 1, or -1 when undefined
};

static struct Tally {
	const char* name;
	unsigned long cases, wrong[ITEMS];
	char first[ITEMS][120];
} tally;

// Known differences: the family, the item, how many of its cases, and the entry.
static const struct Known {
	const char* family;
	int item;
	unsigned long count;
	int entry;
} knowns[] = {
#ifdef TLCS_ARES
	{ "tset #4,r.b", FZ, 4096, 46 },
	{ "tset #4,r.w", FZ, 2752, 46 },
	{ "div.b", FV, 3124, 47 },
	{ "div.w", FV, 3101, 47 },
	{ "divs.b", FV, 3485, 47 },
	{ "divs.w", FV, 3522, 47 },
	{ "stcf A,r.b", RESULT, 24576, 48 },
	{ "stcf A,r.w", RESULT, 16512, 48 },
#endif
	{ "daa after a subtraction", FH, 380, 49 },
#ifdef TLCS_ARES
	{ "mdec1", RESULT, 1502, 50 },
	{ "mdec2", RESULT, 814, 50 },
	{ "mdec4", RESULT, 470, 50 },
	{ "ldc DMAMn,r.b", RESULT, 51, 51 },
#endif
};

static void begin(const char* name) {
	memset(&tally, 0, sizeof tally);
	tally.name = name;
}

static void end(void) {
	for (int item = 0; item < ITEMS; ++item) {
		char what[160];
		snprintf(what, sizeof what, "%s: %s wrong in %lu of %lu cases%s%s", tally.name, itemNames[item],
			tally.wrong[item], tally.cases, tally.wrong[item] ? ", first " : "", tally.first[item]);
		unsigned long want = 0;
		for (size_t k = 0; k < sizeof knowns / sizeof knowns[0]; ++k) {
			if (knowns[k].family && !strcmp(knowns[k].family, tally.name) && knowns[k].item == item) {
				want = knowns[k].count;
				snprintf(what + strlen(what), sizeof what - strlen(what), " (OPEN.md entry %d)", knowns[k].entry);
				open++;
			}
		}
		check(what, (long) tally.wrong[item], (long) want);
	}
}

static uint8_t flagsNow(int index) {
	switch (index) {
	case FS:
		return cpu.sf;
	case FZ:
		return cpu.zf;
	case FH:
		return cpu.hf;
	case FV:
		return cpu.vf;
	case FN:
		return cpu.nf;
	default:
		return cpu.cf;
	}
}

static void compare(struct Want const* w, uint32_t got, uint64_t a, uint64_t b, uint64_t c) {
	tally.cases++;
	for (int item = 0; item < ITEMS; ++item) {
		bool bad;
		if (item == RESULT) {
			bad = w->checkResult && got != w->result;
		} else {
			bad = w->f[item] >= 0 && flagsNow(item) != w->f[item];
		}
		if (bad && !tally.wrong[item]++) {
			snprintf(tally.first[item], sizeof tally.first[item], "%llx %llx %llx: %x, not %x",
				(unsigned long long) a, (unsigned long long) b, (unsigned long long) c,
				item == RESULT ? got : flagsNow(item), item == RESULT ? w->result : (uint32_t) w->f[item]);
		}
	}
}

// F as SZ-H-VNC.
static void preset(uint8_t f) {
	cpu.sf = f >> 7 & 1;
	cpu.zf = f >> 6 & 1;
	cpu.hf = f >> 4 & 1;
	cpu.vf = f >> 2 & 1;
	cpu.nf = f >> 1 & 1;
	cpu.cf = f & 1;
}

// Flags unchanged from f, the result to check.
static struct Want kept(uint8_t f, uint32_t result) {
	struct Want w = { result, true, { 0, f >> 7 & 1, f >> 6 & 1, f >> 4 & 1, f >> 2 & 1, f >> 1 & 1, f & 1 } };
	return w;
}

static void run(const uint8_t* code, size_t length) {
	memcpy(ram + 0x1000, code, length);
	tlcsJump(0x1000);
	tlcsInstruction();
}

static uint32_t maskOf(unsigned size) {
	return size == 4 ? 0xffffffffu : (1u << 8 * size) - 1;
}

static uint32_t signOf(unsigned size) {
	return 1u << (8 * size - 1);
}

static int parity(uint32_t value) {
	return !__builtin_parity(value);
}

static uint64_t random_ = 0x9e3779b97f4a7c15ull;
static uint32_t nextRandom(void) {
	random_ = random_ * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (random_ >> 32);
}

// The values a family runs over at a size: every byte, or edges and random ones.
static size_t valuesOf(unsigned size, uint32_t* values) {
	size_t n = 0;
	if (size == 1) {
		for (unsigned v = 0; v < 256; ++v) {
			values[n++] = v;
		}
		return n;
	}
	static const uint32_t edges[] = { 0, 1, 2, 0x0f, 0x10, 0x7f, 0x80, 0x81, 0xff, 0x100, 0x7fff, 0x8000, 0x8001,
		0xffff, 0x10000, 0x7fffffff, 0x80000000, 0x80000001, 0xfffffffe, 0xffffffff, 0x12345678, 0xfedcba98 };
	for (size_t e = 0; e < sizeof edges / sizeof edges[0]; ++e) {
		values[n++] = edges[e] & maskOf(size);
	}
	for (unsigned r = 0; r < 64; ++r) {
		values[n++] = nextRandom() & maskOf(size);
	}
	return n;
}

static const char* const sizeLetters[3] = { "b", "w", "l" };

// C8+zz+r for C, BC or XBC (the byte, word or long register r is in these families).
static uint8_t prefixC(unsigned z) {
	return (uint8_t) (z ? 0xc9 + 0x10 * z : 0xcb);
}

// The eight operations on r,# (ADD ADC SUB SBC AND XOR OR CP): S and Z of the result; H a carry (or
// borrow) between bits 3 and 4 (AND 1, XOR and OR 0; undefined for longs); V the overflow (the parity,
// even 1, for AND XOR OR; undefined for longs); N 1 for SUB SBC CP; C the carry or borrow (0 for AND XOR
// OR).
static void aluFlags(void) {
	static const char* const names[8] = { "add", "adc", "sub", "sbc", "and", "xor", "or", "cp" };
	static uint32_t values[256];
	for (unsigned op = 0; op < 8; ++op) {
		for (unsigned z = 0; z < 3; ++z) {
			unsigned const size = 1u << z;
			char name[32];
			snprintf(name, sizeof name, "%s r,#.%s", names[op], sizeLetters[z]);
			begin(name);
			size_t const count = valuesOf(size, values);
			for (size_t i = 0; i < count; ++i) {
				for (size_t j = 0; j < count; ++j) {
					for (unsigned carry = 0; carry < 2; ++carry) {
						uint32_t const t = values[i], v = values[j], mask = maskOf(size), sign = signOf(size);
						uint8_t code[8] = { prefixC(z), (uint8_t) (0xc8 + op) };
						for (unsigned b = 0; b < size; ++b) {
							code[2 + b] = (uint8_t) (v >> 8 * b);
						}
						uint8_t const f = (uint8_t) ((t * 37 + v * 11) & 0xd6) | (uint8_t) carry;
						preset(f);
						XBC = (0x5a5a5a5au & ~mask) | t;
						run(code, 2 + size);
						uint64_t const c = (op == 1 || op == 3) ? carry : 0;
						uint64_t result;
						struct Want w = { 0, true, { 0 } };
						if (op == 0 || op == 1) {
							result = (uint64_t) t + v + c;
							w.f[FH] = size == 4 ? -1 : (int8_t) (((t & 15) + (v & 15) + c) > 15);
							w.f[FV] = (int8_t) ((~(t ^ v) & (t ^ (uint32_t) result) & sign) != 0);
							w.f[FN] = 0;
							w.f[FC] = (int8_t) (result >> 8 * size & 1);
						} else if (op == 2 || op == 3 || op == 7) {
							result = (uint64_t) t - v - c;
							w.f[FH] = size == 4 ? -1 : (int8_t) ((t & 15) < (v & 15) + c);
							w.f[FV] = (int8_t) (((t ^ v) & (t ^ (uint32_t) result) & sign) != 0);
							w.f[FN] = 1;
							w.f[FC] = (int8_t) ((uint64_t) t < (uint64_t) v + c);
						} else {
							result = op == 4 ? (t & v) : op == 5 ? (t ^ v) : (t | v);
							w.f[FH] = op == 4;
							w.f[FV] = size == 4 ? -1 : (int8_t) parity((uint32_t) result & mask);
							w.f[FN] = 0;
							w.f[FC] = 0;
						}
						uint32_t const r = (uint32_t) result & mask;
						w.f[FS] = (r & sign) != 0;
						w.f[FZ] = r == 0;
						w.result = op == 7 ? t : r;
						compare(&w, XBC & mask, t, v, carry);
					}
				}
			}
			end();
		}
	}
}

// INC and DEC #3,r: in bytes, S Z H V and N (0 or 1), C kept; in words and longs, no flag changes. In
// memory (words), as bytes, at the word's size. #3 0 is 8.
static void incDecFlags(void) {
	static uint32_t values[256];
	for (unsigned dec = 0; dec < 2; ++dec) {
		for (unsigned z = 0; z < 4; ++z) {
			unsigned const size = z == 3 ? 2 : 1u << z;
			char name[32];
			snprintf(name, sizeof name, "%s #3,%s.%s", dec ? "dec" : "inc", z == 3 ? "(mem)" : "r",
				sizeLetters[z == 3 ? 1 : z]);
			begin(name);
			size_t const count = valuesOf(size, values);
			for (size_t i = 0; i < count; ++i) {
				for (unsigned n = 0; n < 8; ++n) {
					for (unsigned carry = 0; carry < 2; ++carry) {
						uint32_t const t = values[i], amount = n ? n : 8, mask = maskOf(size), sign = signOf(size);
						uint8_t const f = (uint8_t) ((t * 13 + n * 7) & 0xd6) | (uint8_t) carry;
						uint8_t const code[2] = { (uint8_t) (z == 3 ? 0x94 : prefixC(z)), (uint8_t) (0x60 + 8 * dec + n) };
						preset(f);
						XBC = (0x5a5a5a5au & ~mask) | t;
						ram[0x2000] = (uint8_t) t;
						ram[0x2001] = (uint8_t) (t >> 8);
						run(code, 2);
						uint32_t const r = (dec ? t - amount : t + amount) & mask;
						uint32_t const got = z == 3 ? (uint32_t) (ram[0x2000] | ram[0x2001] << 8) : XBC & mask;
						struct Want w = kept(f, r);
						if (z == 0 || z == 3) {
							w.f[FS] = (r & sign) != 0;
							w.f[FZ] = r == 0;
							w.f[FH] = dec ? (int8_t) ((t & 15) < amount) : (int8_t) ((t & 15) + amount > 15);
							w.f[FV] = dec ? (int8_t) ((t & sign) && !(r & sign)) : (int8_t) (!(t & sign) && (r & sign));
							w.f[FN] = (int8_t) dec;
						}
						compare(&w, got, t, amount, carry);
					}
				}
			}
			end();
		}
	}
}

// NEG (0 - r, as SUB) and CPL (H and N 1, the rest kept).
static void negCplFlags(void) {
	static uint32_t values[256];
	for (unsigned cpl = 0; cpl < 2; ++cpl) {
		for (unsigned z = 0; z < 2; ++z) {
			unsigned const size = 1u << z;
			char name[32];
			snprintf(name, sizeof name, "%s.%s", cpl ? "cpl" : "neg", sizeLetters[z]);
			begin(name);
			size_t const count = valuesOf(size, values);
			for (size_t i = 0; i < count; ++i) {
				for (unsigned f0 = 0; f0 < 2; ++f0) {
					uint32_t const t = values[i], mask = maskOf(size), sign = signOf(size);
					uint8_t const f = f0 ? 0xd7 : 0x00;
					uint8_t const code[2] = { prefixC(z), (uint8_t) (cpl ? 0x06 : 0x07) };
					preset(f);
					XBC = (0x5a5a5a5au & ~mask) | t;
					run(code, 2);
					struct Want w;
					if (cpl) {
						w = kept(f, ~t & mask);
						w.f[FH] = 1;
						w.f[FN] = 1;
					} else {
						uint32_t const r = (0 - t) & mask;
						w = kept(f, r);
						w.f[FS] = (r & sign) != 0;
						w.f[FZ] = r == 0;
						w.f[FH] = (t & 15) != 0;
						w.f[FV] = t == sign;
						w.f[FN] = 1;
						w.f[FC] = t != 0;
					}
					compare(&w, XBC & mask, t, f, 0);
				}
			}
			end();
		}
	}
}

// DAA, on the inputs Toshiba's table has (after ADD or ADC, and after SUB SBC or NEG): the value added and
// C as the table says; S, Z, V the parity; H a carry from bit 3 to bit 4 in the addition; N kept.
static void daaFlags(void) {
	static const struct Row {
		uint8_t n, c, upperLow, upperHigh, h, lowerLow, lowerHigh, added, carry;
	} rows[] = {
		{ 0, 0, 0, 9, 0, 0, 9, 0x00, 0 }, { 0, 0, 0, 8, 0, 10, 15, 0x06, 0 }, { 0, 0, 0, 9, 1, 0, 3, 0x06, 0 },
		{ 0, 0, 10, 15, 0, 0, 9, 0x60, 1 }, { 0, 0, 9, 15, 0, 10, 15, 0x66, 1 }, { 0, 0, 10, 15, 1, 0, 3, 0x66, 1 },
		{ 0, 1, 0, 2, 0, 0, 9, 0x60, 1 }, { 0, 1, 0, 2, 0, 10, 15, 0x66, 1 }, { 0, 1, 0, 3, 1, 0, 3, 0x66, 1 },
		{ 1, 0, 0, 9, 0, 0, 9, 0x00, 0 }, { 1, 0, 0, 8, 1, 6, 15, 0xfa, 0 }, { 1, 1, 7, 15, 0, 0, 9, 0xa0, 1 },
		{ 1, 1, 6, 15, 1, 6, 15, 0x9a, 1 },
	};
	for (unsigned sub = 0; sub < 2; ++sub) {
		begin(sub ? "daa after a subtraction" : "daa after an addition");
		for (size_t k = 0; k < sizeof rows / sizeof rows[0]; ++k) {
			struct Row const* row = &rows[k];
			if (row->n != sub) {
				continue;
			}
			for (unsigned upper = row->upperLow; upper <= row->upperHigh; ++upper) {
				for (unsigned lower = row->lowerLow; lower <= row->lowerHigh; ++lower) {
					for (unsigned others = 0; others < 2; ++others) {
						uint32_t const a = upper << 4 | lower;
						uint8_t const f = (uint8_t) ((others ? 0xc4 : 0) | row->h << 4 | row->n << 1 | row->c);
						static const uint8_t code[2] = { 0xcb, 0x10 };
						preset(f);
						XBC = 0x5a5a5a00u | a;
						run(code, 2);
						uint32_t const r = (a + row->added) & 0xff;
						struct Want w = kept(f, r);
						w.f[FS] = r >> 7;
						w.f[FZ] = r == 0;
						w.f[FH] = (int8_t) ((lower + (row->added & 15u)) > 15);
						w.f[FV] = (int8_t) parity(r);
						w.f[FC] = (int8_t) row->carry;
						compare(&w, XBC & 0xff, a, f, row->added);
					}
				}
			}
		}
		end();
	}
}

// The rotates and shifts by #4 (1 to 16), on r: S Z of the result, H 0, V the parity (undefined for longs),
// N 0, C the last bit out. By A: A's low 4 bits, 0 for 16.
static uint32_t shiftReference(unsigned kind, unsigned size, uint32_t value, unsigned count, unsigned* carry) {
	uint32_t const mask = maskOf(size), sign = signOf(size);
	for (unsigned n = 0; n < count; ++n) {
		uint32_t const top = (value & sign) != 0, bottom = value & 1;
		switch (kind) {
		case 0: // RLC
			value = (value << 1 | top) & mask;
			*carry = top;
			break;
		case 1: // RRC
			value = value >> 1 | (bottom ? sign : 0);
			*carry = bottom;
			break;
		case 2: // RL
			value = (value << 1 | *carry) & mask;
			*carry = top;
			break;
		case 3: // RR
			value = value >> 1 | (*carry ? sign : 0);
			*carry = bottom;
			break;
		case 4: // SLA
		case 6: // SLL
			value = value << 1 & mask;
			*carry = top;
			break;
		case 5: // SRA
			value = value >> 1 | (value & sign);
			*carry = bottom;
			break;
		default: // SRL
			value >>= 1;
			*carry = bottom;
			break;
		}
	}
	return value;
}

static void shiftFlags(void) {
	static const char* const names[8] = { "rlc", "rrc", "rl", "rr", "sla", "sra", "sll", "srl" };
	static uint32_t values[256];
	for (unsigned kind = 0; kind < 8; ++kind) {
		for (unsigned z = 0; z < 3; ++z) {
			unsigned const size = 1u << z;
			for (unsigned byA = 0; byA < 2; ++byA) {
				char name[32];
				snprintf(name, sizeof name, "%s %s,r.%s", names[kind], byA ? "A" : "#4", sizeLetters[z]);
				begin(name);
				size_t const count = valuesOf(size, values);
				for (size_t i = 0; i < count; ++i) {
					for (unsigned n = 0; n < (byA ? 256u : 16u); n += byA ? 7 : 1) {
						for (unsigned carry = 0; carry < 2; ++carry) {
							uint32_t const t = values[i], mask = maskOf(size), sign = signOf(size);
							unsigned const shifts = (n & 15) ? (n & 15) : 16;
							uint8_t const f = (uint8_t) ((t * 7 + n) & 0xd6) | (uint8_t) carry;
							uint8_t const code[3] = { prefixC(z), (uint8_t) (0xe8 + kind + 0x10 * byA), (uint8_t) n };
							preset(f);
							XBC = (0x5a5a5a5au & ~mask) | t;
							XWA = byA ? n : 1;
							run(code, byA ? 2 : 3);
							unsigned out = carry;
							uint32_t const r = shiftReference(kind, size, t, shifts, &out);
							struct Want w = kept(f, r);
							w.f[FS] = (r & sign) != 0;
							w.f[FZ] = r == 0;
							w.f[FH] = 0;
							w.f[FV] = size == 4 ? -1 : (int8_t) parity(r);
							w.f[FN] = 0;
							w.f[FC] = (int8_t) out;
							compare(&w, XBC & mask, t, n, carry);
						}
					}
				}
				end();
			}
		}
	}
}

// The bit operations on r: BIT (Z the bit inverted, H 1, N 0, C kept; S and V undefined), TSET (as BIT,
// and the bit set), RES SET CHG (no flags), LDCF ANDCF ORCF XORCF (C only), STCF (no flags). By #4, or by A's
// low 4 bits; a byte's bit 8 to 15 is undefined for LDCF ANDCF ORCF XORCF, and leaves the byte as it is
// for STCF.
static void bitFlags(void) {
	static const char* const names[] = { "andcf", "orcf", "xorcf", "ldcf", "stcf", "res", "set", "chg", "bit", "tset" };
	static const uint8_t codes[] = { 0x20, 0x21, 0x22, 0x23, 0x24, 0x30, 0x31, 0x32, 0x33, 0x34 };
	static uint32_t values[256];
	for (unsigned op = 0; op < sizeof codes; ++op) {
		for (unsigned z = 0; z < 2; ++z) {
			unsigned const size = 1u << z;
			for (unsigned byA = 0; byA < (op < 5 ? 2u : 1u); ++byA) {
				char name[32];
				snprintf(name, sizeof name, "%s %s,r.%s", names[op], byA ? "A" : "#4", sizeLetters[z]);
				begin(name);
				size_t const count = valuesOf(size, values);
				for (size_t i = 0; i < count; ++i) {
					for (unsigned n = 0; n < (byA ? 256u : 8u * size); ++n) {
						for (unsigned carry = 0; carry < 2; ++carry) {
							uint32_t const t = values[i], mask = maskOf(size);
							unsigned const index = n & 15;
							bool const undefinedIndex = index >= 8 * size;
							if (undefinedIndex && op != 4) {
								continue; // undefined
							}
							uint8_t const f = (uint8_t) ((t * 5 + n * 3) & 0xd6) | (uint8_t) carry;
							uint8_t const code[3] = { prefixC(z), (uint8_t) (byA ? codes[op] + 8 : codes[op]), (uint8_t) n };
							preset(f);
							XBC = (0x5a5a5a5au & ~mask) | t;
							XWA = byA ? n : 1;
							run(code, byA ? 2 : 3);
							unsigned const bit = undefinedIndex ? 0 : t >> index & 1;
							struct Want w = kept(f, t);
							switch (op) {
							case 0:
								w.f[FC] = (int8_t) (carry & bit);
								break;
							case 1:
								w.f[FC] = (int8_t) (carry | bit);
								break;
							case 2:
								w.f[FC] = (int8_t) (carry ^ bit);
								break;
							case 3:
								w.f[FC] = (int8_t) bit;
								break;
							case 4:
								w.result = undefinedIndex ? t : (t & ~(1u << index)) | carry << index;
								break;
							case 5:
								w.result = t & ~(1u << index);
								break;
							case 6:
								w.result = t | 1u << index;
								break;
							case 7:
								w.result = t ^ 1u << index;
								break;
							default:
								w.f[FS] = -1;
								w.f[FZ] = (int8_t) !bit;
								w.f[FH] = 1;
								w.f[FV] = -1;
								w.f[FN] = 0;
								if (op == 9) {
									w.result = t | 1u << index;
								}
								break;
							}
							compare(&w, XBC & mask, t, n, carry);
						}
					}
				}
				end();
			}
		}
	}
	// BS1F and BS1B A,r: A the first 1's place from bit 0 or bit 15, V 0; none, V 1 and A undefined.
	static uint32_t words[256];
	size_t const count = valuesOf(2, words);
	for (unsigned backward = 0; backward < 2; ++backward) {
		begin(backward ? "bs1b" : "bs1f");
		for (size_t i = 0; i < count; ++i) {
			for (unsigned f0 = 0; f0 < 2; ++f0) {
				uint32_t const t = words[i];
				uint8_t const f = f0 ? 0xd7 : 0x00;
				uint8_t const code[2] = { 0xd9, (uint8_t) (0x0e + backward) };
				preset(f);
				XBC = 0x5a5a0000u | t;
				XWA = 0x12345678;
				run(code, 2);
				struct Want w = kept(f, 0);
				w.checkResult = t != 0;
				w.result = t ? (uint32_t) (backward ? 31 - __builtin_clz(t) : __builtin_ctz(t)) : 0;
				w.f[FV] = t == 0;
				compare(&w, XWA & 0xff, t, f, 0);
			}
		}
		end();
	}
}

// RCF (H 0 N 0 C 0), SCF (H 0 N 0 C 1), CCF (N 0, C inverted, H undefined), ZCF (N 0, C the inverse of Z,
// H undefined); S Z V kept.
static void carryFlags(void) {
	static const char* const names[4] = { "rcf", "scf", "ccf", "zcf" };
	for (unsigned op = 0; op < 4; ++op) {
		begin(names[op]);
		for (unsigned f6 = 0; f6 < 64; ++f6) {
			uint8_t const f = (uint8_t) ((f6 & 3) << 6 | (f6 >> 2 & 1) << 4 | (f6 >> 3 & 7));
			uint8_t const code[1] = { (uint8_t) (0x10 + op) };
			preset(f);
			run(code, 1);
			struct Want w = kept(f, 0);
			w.checkResult = false;
			w.f[FN] = 0;
			w.f[FH] = op < 2 ? 0 : -1;
			w.f[FC] = op == 0 ? 0 : op == 1 ? 1 : op == 2 ? !(f & 1) : !(f >> 6 & 1);
			compare(&w, 0, f, 0, 0);
		}
		end();
	}
}

// CPI and CPD (A or WA against (XHL), which moves on), from BC 1 and 5: S Z H as a subtraction, V BC not 0
// after, N 1, C kept. LDI and LDD ((XDE) from (XHL)): H 0, V BC not 0 after, N 0, the rest kept; LDIR from
// BC 3: H V N 0.
static void blockFlags(void) {
	static uint32_t values[256];
	for (unsigned op = 0; op < 5; ++op) {
		for (unsigned z = 0; z < 2; ++z) {
			unsigned const size = 1u << z;
			static const char* const names[5] = { "cpi", "cpd", "ldi", "ldd", "ldir" };
			if (op == 4 && z) {
				continue;
			}
			char name[32];
			snprintf(name, sizeof name, "%s.%s", names[op], sizeLetters[z]);
			begin(name);
			size_t const count = valuesOf(size, values);
			for (size_t i = 0; i < count; ++i) {
				for (size_t j = 0; j < count; j += size == 1 ? 1 : 3) {
					for (unsigned bc = 1; bc <= 5; bc += 4) {
						uint32_t const a = values[i], m = values[j], mask = maskOf(size), sign = signOf(size);
						static const uint8_t opcodes[5] = { 0x14, 0x16, 0x10, 0x12, 0x11 };
						uint8_t const f = (uint8_t) ((a * 3 + m) & 0xd7);
						uint8_t const code[2] = { (uint8_t) (0x83 + 0x10 * z), opcodes[op] };
						preset(f);
						XWA = (0x5a5a5a5au & ~mask) | a;
						XBC = op == 4 ? 3 : bc;
						XDE = 0x4000;
						XHL = 0x5000;
						for (unsigned k = 0; k < 4 * size; ++k) {
							ram[0x5000 - 2 * size + k] = (uint8_t) (m >> 8 * (k % size));
						}
						run(code, 2);
						struct Want w = kept(f, 0);
						w.checkResult = false;
						if (op < 2) {
							uint32_t const r = (a - m) & mask;
							w.f[FS] = (r & sign) != 0;
							w.f[FZ] = r == 0;
							w.f[FH] = (a & 15) < (m & 15);
							w.f[FV] = bc != 1;
							w.f[FN] = 1;
						} else {
							w.f[FH] = 0;
							w.f[FV] = op == 4 ? 0 : bc != 1;
							w.f[FN] = 0;
						}
						compare(&w, 0, a, m, bc);
					}
				}
			}
			end();
		}
	}
}

// MUL MULS (RR = R times r, no flags), DIV DIVS (R's low half the quotient, its high half the remainder,
// with the dividend's sign; V 1 for a divisor of 0 or a quotient too wide for the half, when the result is
// undefined; the rest kept). Bytes: WA from A and C, or WA by C; words: XDE from DE and BC, or XDE by BC.
static void multiplyDivideFlags(void) {
	static uint32_t values[256], wides[256];
	static const char* const names[4] = { "mul", "muls", "div", "divs" };
	for (unsigned op = 0; op < 4; ++op) {
		for (unsigned z = 0; z < 2; ++z) {
			unsigned const size = 1u << z, bits = 8 * size;
			char name[32];
			snprintf(name, sizeof name, "%s.%s", names[op], sizeLetters[z]);
			begin(name);
			size_t const count = valuesOf(size, values);
			size_t const wideCount = valuesOf(2 * size, wides);
			for (size_t i = 0; i < (op < 2 ? count : wideCount); ++i) {
				for (size_t j = 0; j < count; j += size == 1 ? 3 : 1) {
					uint32_t const mask = maskOf(size), wideMask = maskOf(2 * size);
					uint32_t const t = op < 2 ? values[i] : wides[i], v = values[j];
					uint8_t const f = (uint8_t) ((t * 3 + v) & 0xd7);
					uint8_t const code[2] = { (uint8_t) (z ? 0xd9 : 0xcb), (uint8_t) (0x41 + z + 8 * op) };
					preset(f);
					XBC = (0x5a5a5a5au & ~mask) | v;
					if (z) {
						XDE = t;
					} else {
						XWA = 0x5a5a0000u | t;
					}
					run(code, 2);
					uint32_t const got = (z ? XDE : XWA) & wideMask;
					struct Want w = kept(f, 0);
					if (op == 0) {
						w.result = (uint32_t) ((uint64_t) (t & mask) * v) & wideMask;
					} else if (op == 1) {
						int64_t const a = (int64_t) (t & mask) - ((t & signOf(size)) ? (int64_t) 1 << bits : 0);
						int64_t const b = (int64_t) v - ((v & signOf(size)) ? (int64_t) 1 << bits : 0);
						w.result = (uint32_t) (a * b) & wideMask;
					} else if (op == 2) {
						bool const bad = !v || t / v > mask;
						w.f[FV] = bad;
						w.checkResult = !bad;
						if (!bad) {
							w.result = (t % v) << bits | t / v;
						}
					} else {
						int64_t const a = (int64_t) t - ((t & signOf(2 * size)) ? (int64_t) 1 << (2 * bits) : 0);
						int64_t const b = (int64_t) v - ((v & signOf(size)) ? (int64_t) 1 << bits : 0);
						int64_t const q = b ? a / b : 0, r = b ? a % b : 0;
						bool const bad = !b || q > (int64_t) (mask >> 1) || q < -(int64_t) (mask >> 1) - 1;
						w.f[FV] = bad;
						w.checkResult = !bad;
						if (!bad) {
							w.result = ((uint32_t) r & mask) << bits | ((uint32_t) q & mask);
						}
					}
					compare(&w, got, t, v, 0);
				}
			}
			end();
		}
	}
}

// MULA: XBC plus the signed words at (XDE) and (XHL), XHL down by 2; S Z of the long, V its overflow; H N C
// kept.
static void mulaFlags(void) {
	static uint32_t longs[256], words[256];
	size_t const longCount = valuesOf(4, longs), wordCount = valuesOf(2, words);
	begin("mula");
	for (size_t i = 0; i < longCount; ++i) {
		for (size_t j = 0; j < wordCount; ++j) {
			for (size_t k = 0; k < wordCount; k += 7) {
				uint32_t const t = longs[i], a = words[j], b = words[k];
				uint8_t const f = (uint8_t) ((t + a * 3 + b) & 0xd7);
				static const uint8_t code[2] = { 0xd9, 0x19 };
				preset(f);
				XBC = t;
				XDE = 0x4000;
				XHL = 0x5000;
				ram[0x4000] = (uint8_t) a;
				ram[0x4001] = (uint8_t) (a >> 8);
				ram[0x5000] = (uint8_t) b;
				ram[0x5001] = (uint8_t) (b >> 8);
				run(code, 2);
				uint32_t const product = (uint32_t) ((int32_t) (int16_t) a * (int32_t) (int16_t) b);
				uint32_t const r = t + product;
				struct Want w = kept(f, r);
				w.f[FS] = r >> 31;
				w.f[FZ] = r == 0;
				w.f[FV] = (int8_t) ((~(t ^ product) & (t ^ r)) >> 31);
				compare(&w, XBC, t, a, b);
			}
		}
	}
	end();
}

// RLD and RRD, A and (XIX): S Z of A after, H 0, V A's parity, N 0, C kept.
static void digitFlags(void) {
	for (unsigned right = 0; right < 2; ++right) {
		begin(right ? "rrd" : "rld");
		for (unsigned a = 0; a < 256; ++a) {
			for (unsigned m = 0; m < 256; ++m) {
				uint8_t const f = (uint8_t) ((a * 3 + m) & 0xd7);
				uint8_t const code[2] = { 0x84, (uint8_t) (0x06 + right) };
				preset(f);
				XWA = 0x5a5a5a00u | a;
				ram[0x2000] = (uint8_t) m;
				run(code, 2);
				uint32_t const newA = right ? (a & 0xf0) | (m & 15) : (a & 0xf0) | m >> 4;
				uint32_t const newM = right ? ((a & 15) << 4 | m >> 4) : ((m & 15) << 4 | (a & 15));
				struct Want w = kept(f, newA | newM << 8);
				w.f[FS] = newA >> 7;
				w.f[FZ] = newA == 0;
				w.f[FH] = 0;
				w.f[FV] = (int8_t) parity(newA);
				w.f[FN] = 0;
				compare(&w, (XWA & 0xff) | (uint32_t) ram[0x2000] << 8, a, m, 0);
			}
		}
		end();
	}
}

// MINCk and MDECk #,r (words), # a power of two 2^n above k (n from 1, 2 or 3), r a multiple of k as the
// instructions are meant for: MINCk: r mod # = # - k, r - (# - k); else r + k. MDECk: r mod # = 0,
// r + (# - k); else r - k. No flags.
static void moduloFlags(void) {
	static uint32_t values[256];
	static const char* const names[6] = { "minc1", "minc2", "minc4", "mdec1", "mdec2", "mdec4" };
	static const uint8_t codes[6] = { 0x38, 0x39, 0x3a, 0x3c, 0x3d, 0x3e };
	size_t const count = valuesOf(2, values);
	for (unsigned op = 0; op < 6; ++op) {
		unsigned const shift = op % 3, k = 1u << shift;
		begin(names[op]);
		for (size_t i = 0; i < count; ++i) {
			for (unsigned power = shift + 1; power < 16; ++power) {
				for (unsigned low = 0; low < 8; low += k) {
					uint32_t const number = 1u << power, t = (values[i] & ~7u) | low;
					uint32_t const encoded = number - k;
					uint8_t const f = (uint8_t) ((t + power) & 0xd7);
					uint8_t const code[4] = { 0xd9, codes[op], (uint8_t) encoded, (uint8_t) (encoded >> 8) };
					preset(f);
					XBC = 0x5a5a0000u | t;
					run(code, 4);
					uint32_t r;
					if (op < 3) {
						r = t % number == number - k ? t - (number - k) : t + k;
					} else {
						r = t % number == 0 ? t + (number - k) : t - k;
					}
					struct Want w = kept(f, r & 0xffff);
					compare(&w, XBC & 0xffff, t, number, 0);
				}
			}
		}
		end();
	}
}

// LDC to DMAM0-3 in bytes (control registers 0x22, 0x26, 0x2A and 0x2E, Toshiba's map): the channel's mode
// as micro DMA reads it, DMAM's bits 16-23.
static void controlRegisterTests(void) {
	begin("ldc DMAMn,r.b");
	for (unsigned channel = 0; channel < 4; ++channel) {
		for (unsigned value = 0; value < 256; value += 5) {
			uint8_t const code[3] = { 0xcb, 0x2e, (uint8_t) (0x22 + 4 * channel) };
			preset(0);
			XBC = 0x5a5a5a00u | value;
			cpu.dma[2][channel] = 0;
			run(code, 3);
			struct Want w = kept(0, value);
			compare(&w, cpu.dma[2][channel] >> 16 & 0xff, channel, value, 0);
		}
	}
	end();
}

// Instructions Toshiba gives no flag changes: each from all six flags clear and all set.
static void keptFlags(void) {
	static const struct Form {
		const char* name;
		uint8_t code[6];
		uint8_t length;
	} forms[] = {
#define K(name, ...) { name, { __VA_ARGS__ }, sizeof((uint8_t[]) { __VA_ARGS__ }) }
		K("ld R,r", 0xdb, 0x89), K("ld r,#", 0xdb, 0x03, 0x34, 0x12), K("ld R,(mem)", 0x94, 0x21),
		K("ld (mem),R", 0xb4, 0x51), K("push r", 0xdb, 0x04), K("pop r", 0xdb, 0x05), K("lda", 0xb4, 0x31),
		K("ldar", 0xf3, 0x13, 0x10, 0x00, 0x31), K("ex R,r", 0xdb, 0xb9), K("mirr", 0xdb, 0x16),
		K("inc #3,r.w", 0xdb, 0x61), K("dec #3,r.l", 0xeb, 0x69), K("extz", 0xdb, 0x12), K("exts", 0xeb, 0x13),
		K("paa", 0xeb, 0x14), K("minc1", 0xd9, 0x38, 0x07, 0x00), K("mdec4", 0xd9, 0x3e, 0x04, 0x00),
		K("ei", 0x06, 0x05), K("ldc cr,r", 0xdb, 0x2e, 0x20), K("ldc r,cr", 0xeb, 0x2f, 0x00),
		K("ldx", 0xf7, 0x00, 0x40, 0x00, 0x12, 0x00), K("link", 0xeb, 0x0c, 0x10, 0x00), K("unlk", 0xeb, 0x0d),
		K("ldf", 0x17, 0x00), K("incf", 0x0c), K("decf", 0x0d), K("scc", 0xdb, 0x76), K("jp", 0x1a, 0x00, 0x11),
		K("jr", 0x68, 0x10), K("call", 0x1c, 0x00, 0x11), K("djnz", 0xd9, 0x1c, 0x10), K("res (mem)", 0xb4, 0xb3),
		K("set (mem)", 0xb4, 0xbb), K("chg (mem)", 0xb4, 0xc3), K("stcf (mem)", 0xb4, 0xa3),
		K("push #", 0x0b, 0x34, 0x12), K("ld (mem),#", 0xb4, 0x02, 0x34, 0x12), K("ex (mem),R", 0x94, 0x31),
#undef K
	};
	begin("no flags");
	for (size_t n = 0; n < sizeof forms / sizeof forms[0]; ++n) {
		for (unsigned all = 0; all < 2; ++all) {
			uint8_t const f = all ? 0xd7 : 0x00;
			tlcsPower();
			XWA = 1;
			XBC = 3;
			XDE = 0x4000;
			XHL = 0x5000;
			XIX = 0x2000;
			XSP_ = 0x8000;
			preset(f);
			run(forms[n].code, forms[n].length);
			struct Want w = kept(f, 0);
			w.checkResult = false;
			compare(&w, 0, n, f, 0);
		}
	}
	end();
}

static void flagTests(void) {
	memset(ram, 0, sizeof ram);
	tlcsPower();
	XIX = 0x2000;
	XIY = 0x3000;
	XSP_ = 0x8000;
	aluFlags();
	incDecFlags();
	negCplFlags();
	daaFlags();
	shiftFlags();
	bitFlags();
	carryFlags();
	blockFlags();
	multiplyDivideFlags();
	mulaFlags();
	digitFlags();
	moduloFlags();
	controlRegisterTests();
	keptFlags();
}

int main(void) {
	timingTests(getenv("TLCS900TEST_PRINT") != NULL);
	flagTests();
	printf("%d checks, %d failed; %d where Toshiba differs, as the core has them (arqPCKT docs/OPEN.md)\n",
		checks, failures, open);
	return failures ? 1 : 0;
}
