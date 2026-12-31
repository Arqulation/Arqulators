/* Copyright (c) 2026 Knifethrower
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 68000 (cpu/m68k) as the SCC68070 (M68K_SCC68070): what an exception stacks and what RTE takes back.
// Its machine: 64 KiB of memory at 0, and nothing anywhere else, where an access is a bus error.
#define M68K_SCC68070
#define M68K_FAULTS
#include "m68k.h"

#include <setjmp.h>
#include <stdio.h>

static uint16_t ram[32768];
static struct M68000 cpu;
static jmp_buf faulted;
static unsigned clocks;
static void m68kBusError070(u32 address, bool read, u32 data);

static uint16_t busRead(uint32_t address) {
	if (address >= 0x10000) m68kBusError070(address, true, 0);
	return ram[address >> 1];
}

static void busWrite(bool upper, bool lower, uint32_t address, uint16_t data) {
	if (address >= 0x10000) m68kBusError070(address, false, data);
	uint16_t mask = (uint16_t) ((upper ? 0xff00 : 0) | (lower ? 0x00ff : 0));
	ram[address >> 1] = (uint16_t) ((ram[address >> 1] & ~mask) | (data & mask));
}

#define m68k cpu
#define M68K_IDLE(n) (clocks += (n))
#define M68K_WAIT(n) (clocks += 1000000)  // the SCC68070 counts by the instruction, never by the bus cycle
#define M68K_READ(upper, lower, address, data) busRead(address)
#define M68K_WRITE(upper, lower, address, data) busWrite((upper), (lower), (address), (data))
#define M68K_LOCKABLE true
#define M68K_ADDRESS_ERROR() longjmp(faulted, 1)
#include "m68k.inc"

static void step(void) {
	if (!setjmp(faulted)) m68kInstruction();
}

static int failed;

static void check(const char* what, uint32_t got, uint32_t want) {
	if (got != want) {
		printf("%s: %x, not %x\n", what, (unsigned) got, (unsigned) want);
		failed = 1;
	}
}

static void vector(int number, uint32_t address) {
	ram[number * 2] = (uint16_t) (address >> 16);
	ram[number * 2 + 1] = (uint16_t) address;
}

static void start(uint32_t pc, uint32_t sp) {
	m68kPower();
	cpu.r.a[7] = sp;
	cpu.r.pc = pc;
	m_prefetch();
	m_prefetch();
}

int main(void) {
	enum { TRAP0 = 0x4e40, RTE = 0x4e73, NOP = 0x4e71 };
	vector(32, 0x500);
	vector(14, 0x600);
	ram[0x400 >> 1] = TRAP0;
	ram[0x402 >> 1] = NOP;
	ram[0x500 >> 1] = RTE;
	ram[0x600 >> 1] = NOP;

	// A trap stacks four words: the status, the address after the trap, and the format with the vector's offset
	start(0x400, 0x8000);
	m_writeSR(0x2015);
	step();
	check("trap: stack pointer", cpu.r.a[7], 0x7ff8);
	check("trap: status", ram[0x7ff8 >> 1], 0x2015);
	check("trap: program counter", (uint32_t) ram[0x7ffa >> 1] << 16 | ram[0x7ffc >> 1], 0x402);
	check("trap: format and vector", ram[0x7ffe >> 1], 32 << 2);
	check("trap: handler", cpu.r.pc - 4, 0x500);
	// and RTE takes the four back
	step();
	check("rte: stack pointer", cpu.r.a[7], 0x8000);
	check("rte: program counter", cpu.r.pc - 4, 0x402);
	check("rte: status", m_readSR(), 0x2015);

	// A format that is neither frame's is a format error, with the frame left where it was
	start(0x500, 0x7000);
	ram[0x7000 >> 1] = 0x2000;
	ram[0x7002 >> 1] = 0;
	ram[0x7004 >> 1] = 0x402;
	ram[0x7006 >> 1] = 0x7000 | 32 << 2;
	step();
	check("format error: handler", cpu.r.pc - 4, 0x600);
	check("format error: stack pointer", cpu.r.a[7], 0x6ff8);
	check("format error: format and vector", ram[0x6ffe >> 1], 14 << 2);
	check("format error: the old frame", ram[0x7006 >> 1], 0x7000 | 32 << 2);

	// The long frame is 17 words
	start(0x500, 0x7000);
	ram[0x7000 >> 1] = 0x2000;
	ram[0x7002 >> 1] = 0;
	ram[0x7004 >> 1] = 0x402;
	ram[0x7006 >> 1] = 0xf000 | 2 << 2;
	step();
	check("long frame: stack pointer", cpu.r.a[7], 0x7000 + 34);
	check("long frame: program counter", cpu.r.pc - 4, 0x402);

	// RTE is privileged
	vector(8, 0x600);
	start(0x500, 0x7000);
	cpu.r.sp = 0x3000;
	m_writeSR(0);
	step();
	check("user's rte: handler", cpu.r.pc - 4, 0x600);
	check("user's rte: format and vector", ram[(cpu.r.a[7] + 6) >> 1], 8 << 2);

	// A write nothing answers is a bus error: 17 words, with the address and the data of the write, and the
	// instruction's own address, so that RTE runs it again
	vector(2, 0x600);
	ram[0x400 >> 1] = 0x33fc;  // move.w #$1234,$80002000
	ram[0x402 >> 1] = 0x1234;
	ram[0x404 >> 1] = 0x8000;
	ram[0x406 >> 1] = 0x2000;
	ram[0x600 >> 1] = RTE;
	start(0x400, 0x8000);
	m_writeSR(0x2700);
	step();  // the write fails
	step();  // the exception
	check("bus error: stack pointer", cpu.r.a[7], 0x8000 - 34);
	check("bus error: status", ram[(0x8000 - 34) >> 1], 0x2700);
	check("bus error: program counter", (uint32_t) ram[(0x8000 - 32) >> 1] << 16 | ram[(0x8000 - 30) >> 1], 0x400);
	check("bus error: format and vector", ram[(0x8000 - 28) >> 1], 0xf000 | 2 << 2);
	check("bus error: special status word", ram[(0x8000 - 26) >> 1], 1 << 12 | 5);
	check("bus error: data", ram[(0x8000 - 16) >> 1], 0x1234);
	check("bus error: address", (uint32_t) ram[(0x8000 - 14) >> 1] << 16 | ram[(0x8000 - 12) >> 1], 0x80002000);
	check("bus error: instruction", ram[(0x8000 - 6) >> 1], 0x33fc);
	check("bus error: handler", cpu.r.pc - 4, 0x600);
	step();  // RTE
	check("bus error's rte: stack pointer", cpu.r.a[7], 0x8000);
	check("bus error's rte: program counter", cpu.r.pc - 4, 0x400);

	// A word at an odd address is an address error, in the same frame
	vector(3, 0x600);
	ram[0x400 >> 1] = 0x3039;  // move.w $00001001,d0
	ram[0x402 >> 1] = 0;
	ram[0x404 >> 1] = 0x1001;
	start(0x400, 0x8000);
	step();
	step();
	check("address error: format and vector", ram[(0x8000 - 28) >> 1], 0xf000 | 3 << 2);
	check("address error: special status word", ram[(0x8000 - 26) >> 1], 1 << 12 | 1 << 8 | 5);
	check("address error: address", (uint32_t) ram[(0x8000 - 14) >> 1] << 16 | ram[(0x8000 - 12) >> 1], 0x1001);

	// The data sheet's times (Tables 7 to 19), a few from each table: the instruction, the word after it
	// (MOVEM's mask) and the clock periods
	static const struct { uint16_t op, next; unsigned clocks; const char* name; } times[] = {
		{ 0x4e71, 0, 7, "nop" },
		{ 0x3200, 0, 7, "move.w d0,d1" },
		{ 0x3290, 0, 15, "move.w (a0),(a1)" },
		{ 0x33fc, 0, 23, "move.w #n,xxx.l" },
		{ 0x2290, 0, 23, "move.l (a0),(a1)" },
		{ 0x23f9, 0, 39, "move.l xxx.l,xxx.l" },
		{ 0x2f28, 0, 33, "move.l d(a0),-(a7)" },
		{ 0xd0a8, 0, 22, "add.l d(a0),d0" },
		{ 0xd150, 0, 15, "add.w d0,(a0)" },
		{ 0x80d0, 0, 134, "divu (a0),d0" },
		{ 0xc1c0, 0, 76, "muls d0,d0" },
		{ 0x0640, 0, 14, "addi.w #n,d0" },
		{ 0x06a8, 0, 41, "addi.l #n,d(a0)" },
		{ 0x0c50, 0, 18, "cmpi.w #n,(a0)" },
		{ 0x5280, 0, 7, "addq.l #1,d0" },
		{ 0x4290, 0, 15, "clr.l (a0)" },
		{ 0x4a50, 0, 11, "tst.w (a0)" },
		{ 0xe748, 0, 22, "lsl.w #3,d0" },
		{ 0xe1d0, 0, 18, "asl.w (a0)" },
		{ 0x0800, 0, 14, "btst #n,d0" },
		{ 0x01d0, 0, 18, "bset d0,(a0)" },
		{ 0x6002, 0, 13, "bra.s" },
		{ 0x6100, 0, 22, "bsr.w" },
		{ 0x4eb9, 0, 29, "jsr xxx.l" },
		{ 0x41e8, 0, 14, "lea d(a0),a0" },
		{ 0x4cd8, 0x0007, 26 + 33, "movem.l (a0)+,d0-d2" },
		{ 0x48a7, 0xc000, 23 + 14, "movem.w d0-d1,-(a7)" },
		{ 0xd188, 0, 40, "addx.l -(a0),-(a0)" },
		{ 0xb308, 0, 18, "cmpm.b (a0)+,(a1)+" },
		{ 0xc140, 0, 13, "exg d0,d0" },
		{ 0x4e50, 0, 25, "link a0" },
		{ 0x4e75, 0, 15, "rts" },
	};
	m68kPower();
	for (unsigned n = 0; n < sizeof(times) / sizeof(times[0]); ++n) {
		cpu.r.irc = times[n].next;
		check(times[n].name, m_clocks070(times[n].op), times[n].clocks);
	}
	// and as instructions run: a trap and its RTE, with nothing counted by the bus cycle
	ram[0x400 >> 1] = TRAP0;
	ram[0x500 >> 1] = RTE;
	start(0x400, 0x8000);
	clocks = 0;
	step();
	check("trap: clocks", clocks, 55);
	step();
	check("rte: clocks", clocks, 55 + 39);

	if (!failed) printf("m68070test: passed\n");
	return failed;
}
