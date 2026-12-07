/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// z80test: the Z80 (cpu/z80) against Zilog's Z80 CPU User Manual (UM0080). Every instruction's T states
// as its tables give them, both counts for those that branch or repeat, the interrupts' (NMI 11, mode 0
// with an RST and mode 1 13, mode 2 19), and what the manual says the chip does around them: R counts
// each opcode fetch and keeps its bit 7, EI holds interrupts off for one instruction, DI refuses them, an
// NMI keeps IFF2 and RETN gives it back to IFF1, LD A,I and LD A,R copy IFF2 to PF, a halted chip runs
// NOPs, and an interrupt ends a HALT with the address after it pushed. ZEXALL (z80zexall.c) checks the results and the flags;
// this checks the rest. It prints each failure and fails if there is one.
#include "z80.h"

#include <stdio.h>
#include <string.h>

static struct Z80 cpu;
static uint8_t ram[65536];
static uint64_t elapsed;
static int failures, checks;

#define z80 cpu
#define Z80_STEP(n) (elapsed += (n))
#define Z80_READ(address) ram[(address)]
#define Z80_FETCH(address) ram[(address)]
#define Z80_WRITE(address, data) (ram[(address)] = (data))
#define Z80_IN(address) ((void) (address), (uint8_t) 0x5a)
#define Z80_OUT(address, data) ((void) (address), (void) (data))
#include "z80.inc"

static void check(const char* what, long got, long want) {
	checks++;
	if (got != want) {
		printf("%s: %ld, not %ld\n", what, got, want);
		failures++;
	}
}

// A fresh chip with its program at 0x0100, the stack at 0x8000, every pointer at 0x4000, A 0xff (so a
// search of the zeroed memory goes on) and the flags clear (a test that wants one sets it).
static void start(const uint8_t* code, size_t length) {
	memset(ram, 0, sizeof(ram));
	memcpy(ram + 0x100, code, length);
	z80Power(MOSFET_NMOS);
	cpu.pc = 0x100;
	cpu.sp = 0x8000;
	cpu.hl.word = cpu.ix.word = cpu.iy.word = 0x4000;
	cpu.de.word = 0x5000;
	cpu.af.word = 0xff00;
	z80UnpackFlags();
	elapsed = 0;
}

struct Timing {
	const char* name;
	uint8_t code[5];
	uint8_t length;
	uint16_t bc;  // B for DJNZ and the I/O blocks, BC for the memory blocks
	uint8_t zf;   // for the conditions
	int clocks;
};

// T(name, clocks, BC, Z flag, bytes...): an instruction and the T states the manual gives it with that BC
// and Z flag.
#define T(name, clocks, bc, zf, ...) {name, {__VA_ARGS__}, sizeof((uint8_t[]) {__VA_ARGS__}), bc, zf, clocks}
#define AGAIN 0x0202  // B and C 2: a block or DJNZ goes round again
static const struct Timing timings[] = {
	// 8-bit loads
	T("ld b,c", 4, AGAIN, 0, 0x41),
	T("ld b,n", 7, AGAIN, 0, 0x06, 0x12),
	T("ld b,(hl)", 7, AGAIN, 0, 0x46),
	T("ld b,(ix+d)", 19, AGAIN, 0, 0xdd, 0x46, 0x01),
	T("ld b,(iy+d)", 19, AGAIN, 0, 0xfd, 0x46, 0x01),
	T("ld (hl),b", 7, AGAIN, 0, 0x70),
	T("ld (ix+d),b", 19, AGAIN, 0, 0xdd, 0x70, 0x01),
	T("ld (hl),n", 10, AGAIN, 0, 0x36, 0x12),
	T("ld (ix+d),n", 19, AGAIN, 0, 0xdd, 0x36, 0x01, 0x12),
	T("ld a,(bc)", 7, AGAIN, 0, 0x0a),
	T("ld a,(de)", 7, AGAIN, 0, 0x1a),
	T("ld a,(nn)", 13, AGAIN, 0, 0x3a, 0x00, 0x60),
	T("ld (bc),a", 7, AGAIN, 0, 0x02),
	T("ld (nn),a", 13, AGAIN, 0, 0x32, 0x00, 0x60),
	T("ld a,i", 9, AGAIN, 0, 0xed, 0x57),
	T("ld a,r", 9, AGAIN, 0, 0xed, 0x5f),
	T("ld i,a", 9, AGAIN, 0, 0xed, 0x47),
	T("ld r,a", 9, AGAIN, 0, 0xed, 0x4f),
	// 16-bit loads
	T("ld bc,nn", 10, AGAIN, 0, 0x01, 0x34, 0x12),
	T("ld ix,nn", 14, AGAIN, 0, 0xdd, 0x21, 0x34, 0x12),
	T("ld hl,(nn)", 16, AGAIN, 0, 0x2a, 0x00, 0x60),
	T("ld bc,(nn)", 20, AGAIN, 0, 0xed, 0x4b, 0x00, 0x60),
	T("ld ix,(nn)", 20, AGAIN, 0, 0xdd, 0x2a, 0x00, 0x60),
	T("ld (nn),hl", 16, AGAIN, 0, 0x22, 0x00, 0x60),
	T("ld (nn),bc", 20, AGAIN, 0, 0xed, 0x43, 0x00, 0x60),
	T("ld (nn),ix", 20, AGAIN, 0, 0xdd, 0x22, 0x00, 0x60),
	T("ld sp,hl", 6, AGAIN, 0, 0xf9),
	T("ld sp,ix", 10, AGAIN, 0, 0xdd, 0xf9),
	T("push bc", 11, AGAIN, 0, 0xc5),
	T("push ix", 15, AGAIN, 0, 0xdd, 0xe5),
	T("pop bc", 10, AGAIN, 0, 0xc1),
	T("pop ix", 14, AGAIN, 0, 0xdd, 0xe1),
	// Exchanges, block transfers and searches
	T("ex de,hl", 4, AGAIN, 0, 0xeb),
	T("ex af,af'", 4, AGAIN, 0, 0x08),
	T("exx", 4, AGAIN, 0, 0xd9),
	T("ex (sp),hl", 19, AGAIN, 0, 0xe3),
	T("ex (sp),ix", 23, AGAIN, 0, 0xdd, 0xe3),
	T("ldi", 16, AGAIN, 0, 0xed, 0xa0),
	T("ldir, again", 21, AGAIN, 0, 0xed, 0xb0),
	T("ldir, done", 16, 0x0001, 0, 0xed, 0xb0),
	T("ldd", 16, AGAIN, 0, 0xed, 0xa8),
	T("lddr, again", 21, AGAIN, 0, 0xed, 0xb8),
	T("lddr, done", 16, 0x0001, 0, 0xed, 0xb8),
	T("cpi", 16, AGAIN, 0, 0xed, 0xa1),
	T("cpir, again", 21, AGAIN, 0, 0xed, 0xb1),
	T("cpir, done", 16, 0x0001, 0, 0xed, 0xb1),
	T("cpd", 16, AGAIN, 0, 0xed, 0xa9),
	T("cpdr, again", 21, AGAIN, 0, 0xed, 0xb9),
	T("cpdr, done", 16, 0x0001, 0, 0xed, 0xb9),
	// 8-bit arithmetic and logic
	T("add a,b", 4, AGAIN, 0, 0x80),
	T("add a,n", 7, AGAIN, 0, 0xc6, 0x12),
	T("add a,(hl)", 7, AGAIN, 0, 0x86),
	T("add a,(ix+d)", 19, AGAIN, 0, 0xdd, 0x86, 0x01),
	T("sbc a,(iy+d)", 19, AGAIN, 0, 0xfd, 0x9e, 0x01),
	T("cp (hl)", 7, AGAIN, 0, 0xbe),
	T("inc b", 4, AGAIN, 0, 0x04),
	T("inc (hl)", 11, AGAIN, 0, 0x34),
	T("inc (ix+d)", 23, AGAIN, 0, 0xdd, 0x34, 0x01),
	T("dec (hl)", 11, AGAIN, 0, 0x35),
	T("dec (iy+d)", 23, AGAIN, 0, 0xfd, 0x35, 0x01),
	// General purpose and CPU control
	T("daa", 4, AGAIN, 0, 0x27),
	T("cpl", 4, AGAIN, 0, 0x2f),
	T("neg", 8, AGAIN, 0, 0xed, 0x44),
	T("ccf", 4, AGAIN, 0, 0x3f),
	T("scf", 4, AGAIN, 0, 0x37),
	T("nop", 4, AGAIN, 0, 0x00),
	T("halt", 4, AGAIN, 0, 0x76),
	T("di", 4, AGAIN, 0, 0xf3),
	T("ei", 4, AGAIN, 0, 0xfb),
	T("im 0", 8, AGAIN, 0, 0xed, 0x46),
	T("im 1", 8, AGAIN, 0, 0xed, 0x56),
	T("im 2", 8, AGAIN, 0, 0xed, 0x5e),
	// 16-bit arithmetic
	T("add hl,bc", 11, AGAIN, 0, 0x09),
	T("adc hl,bc", 15, AGAIN, 0, 0xed, 0x4a),
	T("sbc hl,bc", 15, AGAIN, 0, 0xed, 0x42),
	T("add ix,bc", 15, AGAIN, 0, 0xdd, 0x09),
	T("inc bc", 6, AGAIN, 0, 0x03),
	T("inc ix", 10, AGAIN, 0, 0xdd, 0x23),
	T("dec bc", 6, AGAIN, 0, 0x0b),
	T("dec iy", 10, AGAIN, 0, 0xfd, 0x2b),
	// Rotates and shifts
	T("rlca", 4, AGAIN, 0, 0x07),
	T("rla", 4, AGAIN, 0, 0x17),
	T("rrca", 4, AGAIN, 0, 0x0f),
	T("rra", 4, AGAIN, 0, 0x1f),
	T("rlc b", 8, AGAIN, 0, 0xcb, 0x00),
	T("rlc (hl)", 15, AGAIN, 0, 0xcb, 0x06),
	T("rlc (ix+d)", 23, AGAIN, 0, 0xdd, 0xcb, 0x01, 0x06),
	T("rr (hl)", 15, AGAIN, 0, 0xcb, 0x1e),
	T("sla (iy+d)", 23, AGAIN, 0, 0xfd, 0xcb, 0x01, 0x26),
	T("srl b", 8, AGAIN, 0, 0xcb, 0x38),
	T("rld", 18, AGAIN, 0, 0xed, 0x6f),
	T("rrd", 18, AGAIN, 0, 0xed, 0x67),
	// Bit set, reset and test
	T("bit 0,b", 8, AGAIN, 0, 0xcb, 0x40),
	T("bit 0,(hl)", 12, AGAIN, 0, 0xcb, 0x46),
	T("bit 0,(ix+d)", 20, AGAIN, 0, 0xdd, 0xcb, 0x01, 0x46),
	T("set 0,b", 8, AGAIN, 0, 0xcb, 0xc0),
	T("set 0,(hl)", 15, AGAIN, 0, 0xcb, 0xc6),
	T("set 0,(ix+d)", 23, AGAIN, 0, 0xdd, 0xcb, 0x01, 0xc6),
	T("res 7,(hl)", 15, AGAIN, 0, 0xcb, 0xbe),
	T("res 7,(iy+d)", 23, AGAIN, 0, 0xfd, 0xcb, 0x01, 0xbe),
	// Jumps
	T("jp nn", 10, AGAIN, 0, 0xc3, 0x00, 0x20),
	T("jp nz,nn, taken", 10, AGAIN, 0, 0xc2, 0x00, 0x20),
	T("jp nz,nn, not taken", 10, AGAIN, 1, 0xc2, 0x00, 0x20),
	T("jr e", 12, AGAIN, 0, 0x18, 0x10),
	T("jr nz,e, taken", 12, AGAIN, 0, 0x20, 0x10),
	T("jr nz,e, not taken", 7, AGAIN, 1, 0x20, 0x10),
	T("jr z,e, taken", 12, AGAIN, 1, 0x28, 0x10),
	T("jr z,e, not taken", 7, AGAIN, 0, 0x28, 0x10),
	T("jp (hl)", 4, AGAIN, 0, 0xe9),
	T("jp (ix)", 8, AGAIN, 0, 0xdd, 0xe9),
	T("djnz e, taken", 13, AGAIN, 0, 0x10, 0x10),
	T("djnz e, not taken", 8, 0x0100, 0, 0x10, 0x10),
	// Calls and returns
	T("call nn", 17, AGAIN, 0, 0xcd, 0x00, 0x20),
	T("call nz,nn, taken", 17, AGAIN, 0, 0xc4, 0x00, 0x20),
	T("call nz,nn, not taken", 10, AGAIN, 1, 0xc4, 0x00, 0x20),
	T("ret", 10, AGAIN, 0, 0xc9),
	T("ret nz, taken", 11, AGAIN, 0, 0xc0),
	T("ret nz, not taken", 5, AGAIN, 1, 0xc0),
	T("reti", 14, AGAIN, 0, 0xed, 0x4d),
	T("retn", 14, AGAIN, 0, 0xed, 0x45),
	T("rst 38h", 11, AGAIN, 0, 0xff),
	// Input and output
	T("in a,(n)", 11, AGAIN, 0, 0xdb, 0x12),
	T("in b,(c)", 12, AGAIN, 0, 0xed, 0x40),
	T("ini", 16, AGAIN, 0, 0xed, 0xa2),
	T("inir, again", 21, AGAIN, 0, 0xed, 0xb2),
	T("inir, done", 16, 0x0100, 0, 0xed, 0xb2),
	T("ind", 16, AGAIN, 0, 0xed, 0xaa),
	T("indr, again", 21, AGAIN, 0, 0xed, 0xba),
	T("indr, done", 16, 0x0100, 0, 0xed, 0xba),
	T("out (n),a", 11, AGAIN, 0, 0xd3, 0x12),
	T("out (c),b", 12, AGAIN, 0, 0xed, 0x41),
	T("outi", 16, AGAIN, 0, 0xed, 0xa3),
	T("otir, again", 21, AGAIN, 0, 0xed, 0xb3),
	T("otir, done", 16, 0x0100, 0, 0xed, 0xb3),
	T("outd", 16, AGAIN, 0, 0xed, 0xab),
	T("otdr, again", 21, AGAIN, 0, 0xed, 0xbb),
	T("otdr, done", 16, 0x0100, 0, 0xed, 0xbb),
};

static void timingTests(void) {
	for (size_t i = 0; i < sizeof(timings) / sizeof(timings[0]); i++) {
		const struct Timing* t = &timings[i];
		start(t->code, t->length);
		cpu.bc.word = t->bc;
		cpu.zf = t->zf;
		z80Instruction();
		check(t->name, (long) elapsed, t->clocks);
	}
}

static void interruptTimingTests(void) {
	static const uint8_t nop[] = {0x00};
	start(nop, 1);
	check("nmi: T states", z80Nmi() ? (long) elapsed : -1, 11);
	check("nmi: to 0x66", cpu.pc, 0x0066);
	check("nmi: return address", ram[0x7ffe] | ram[0x7fff] << 8, 0x0100);

	// Mode 0 runs the instruction the device puts on the bus; an RST takes two T states more than it
	// would from memory.
	start(nop, 1);
	cpu.iff1 = cpu.iff2 = 1;
	cpu.im = 0;
	check("mode 0, rst 28h: T states", z80Irq(0xef) ? (long) elapsed : -1, 13);
	check("mode 0, rst 28h: to 0x28", cpu.pc, 0x0028);

	start(nop, 1);
	cpu.iff1 = cpu.iff2 = 1;
	cpu.im = 1;
	check("mode 1: T states", z80Irq(0x00) ? (long) elapsed : -1, 13);
	check("mode 1: to 0x38", cpu.pc, 0x0038);
	check("mode 1: return address", ram[0x7ffe] | ram[0x7fff] << 8, 0x0100);
	check("mode 1: IFF1 cleared", cpu.iff1, 0);
	check("mode 1: IFF2 cleared", cpu.iff2, 0);

	// Mode 2: the vector at I and the device's byte.
	start(nop, 1);
	cpu.iff1 = cpu.iff2 = 1;
	cpu.im = 2;
	cpu.ir.byte.hi = 0x12;
	ram[0x1234] = 0x78;
	ram[0x1235] = 0x56;
	check("mode 2: T states", z80Irq(0x34) ? (long) elapsed : -1, 19);
	check("mode 2: to the vector", cpu.pc, 0x5678);
	check("mode 2: return address", ram[0x7ffe] | ram[0x7fff] << 8, 0x0100);
}

// R's low seven bits count opcode fetches (a prefix is one, and so is CB or ED, but not the opcode after
// DD CB d), and bit 7 stays as LD R,A left it.
static void refreshTests(void) {
	static const struct {
		const char* name;
		uint8_t code[5];
		uint8_t length;
		int fetches;
	} counts[] = {
		{"r: nop", {0x00}, 1, 1},
		{"r: ld b,(ix+d)", {0xdd, 0x46, 0x01}, 3, 2},
		{"r: rlc b", {0xcb, 0x00}, 2, 2},
		{"r: neg", {0xed, 0x44}, 2, 2},
		{"r: rlc (ix+d)", {0xdd, 0xcb, 0x01, 0x06}, 4, 2},
		{"r: dd fd ld iy,nn", {0xdd, 0xfd, 0x21, 0x34, 0x12}, 5, 3},
	};
	for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
		start(counts[i].code, counts[i].length);
		cpu.ir.byte.lo = 0x10;
		z80Instruction();
		check(counts[i].name, cpu.ir.byte.lo, 0x10 + counts[i].fetches);
	}
	static const uint8_t nop[] = {0x00};
	start(nop, 1);
	cpu.ir.byte.lo = 0xff;
	z80Instruction();
	check("r: bit 7 kept, the rest wrapped", cpu.ir.byte.lo, 0x80);

	// LD A,R reads R after its two fetches; it and LD A,I put IFF2 in PF.
	static const uint8_t ldar[] = {0xed, 0x5f};
	start(ldar, sizeof(ldar));
	cpu.ir.byte.lo = 0x10;
	cpu.iff2 = 1;
	z80Instruction();
	check("ld a,r: a", cpu.af.byte.hi, 0x12);
	check("ld a,r: pf from iff2", cpu.pf, 1);
	static const uint8_t ldai[] = {0xed, 0x57};
	start(ldai, sizeof(ldai));
	cpu.ir.byte.hi = 0x80;
	cpu.iff2 = 0;
	cpu.pf = 1;
	z80Instruction();
	check("ld a,i: a", cpu.af.byte.hi, 0x80);
	check("ld a,i: pf from iff2", cpu.pf, 0);
	check("ld a,i: sf", cpu.sf, 1);
}

static void interruptTests(void) {
	// EI enables interrupts after the instruction that follows it.
	static const uint8_t einop[] = {0xfb, 0x00, 0x00};
	start(einop, sizeof(einop));
	cpu.im = 1;
	z80Instruction();
	check("ei: iff1 set", cpu.iff1, 1);
	check("ei: no interrupt right after", z80Irq(0xff), 0);
	z80Instruction();
	check("ei: interrupt after the next instruction", z80Irq(0xff), 1);
	check("ei: return address", ram[0x7ffe] | ram[0x7fff] << 8, 0x0102);

	static const uint8_t di[] = {0xf3, 0x00};
	start(di, sizeof(di));
	cpu.iff1 = cpu.iff2 = 1;
	cpu.im = 1;
	z80Instruction();
	z80Instruction();
	check("di: interrupt refused", z80Irq(0xff), 0);
	check("di: pc where it was", cpu.pc, 0x0102);

	// An NMI clears IFF1 and keeps IFF2; RETN puts IFF2 back in IFF1.
	static const uint8_t nop[] = {0x00};
	start(nop, 1);
	cpu.iff1 = cpu.iff2 = 1;
	ram[0x66] = 0xed;
	ram[0x67] = 0x45;
	z80Instruction();
	z80Nmi();
	check("nmi: iff1 cleared", cpu.iff1, 0);
	check("nmi: iff2 kept", cpu.iff2, 1);
	check("nmi: maskable interrupt refused", z80Irq(0xff), 0);
	z80Instruction();
	check("retn: back", cpu.pc, 0x0101);
	check("retn: iff1 from iff2", cpu.iff1, 1);

	// HALT waits at the address after it; an interrupt pushes that address.
	static const uint8_t halt[] = {0x76, 0x00};
	start(halt, sizeof(halt));
	cpu.iff1 = cpu.iff2 = 1;
	cpu.im = 1;
	z80Instruction();
	check("halt: halted", cpu.halt, 1);
	check("halt: pc after it", cpu.pc, 0x0101);
	cpu.ir.byte.lo = 0x10;
	elapsed = 0;
	for (int i = 0; i < 10; i++) {
		z80Instruction();
	}
	check("halt: still halted", cpu.halt, 1);
	check("halt: pc kept", cpu.pc, 0x0101);
	// Halted, it runs NOPs: 4 T states and an R count each.
	check("halt: 10 NOPs' T states", (long) elapsed, 40);
	check("halt: 10 NOPs' R", cpu.ir.byte.lo, 0x1a);
	z80Irq(0xff);
	check("halt: ended by the interrupt", cpu.halt, 0);
	check("halt: return address", ram[0x7ffe] | ram[0x7fff] << 8, 0x0101);
	check("halt: to 0x38", cpu.pc, 0x0038);

	start(halt, sizeof(halt));
	z80Instruction();
	z80Nmi();
	check("halt: ended by an nmi", cpu.halt, 0);
	check("halt: nmi return address", ram[0x7ffe] | ram[0x7fff] << 8, 0x0101);
}

int main(void) {
	timingTests();
	interruptTimingTests();
	refreshTests();
	interruptTests();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
