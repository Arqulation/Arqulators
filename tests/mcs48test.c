/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// mcs48test: the MCS-48 (cpu/mcs48) against Intel's MCS-48 Family of Single Chip Microcomputers User's
// Manual (September 1980): each instruction's cycles as its summary gives them, what each does to A, the
// flags, registers, RAM and ports, and what the manual says about the program counter (11 bits count,
// bit 11 from SEL MB at a JMP or CALL, held low in an interrupt), conditional jumps and MOVP within a
// page, the stack's eight pairs in RAM 8-23 with PSW bits 4-7, the interrupts (location 3 or 7, INT
// first, locked out until RETR, the timer's request cleared by its call or DIS TCNTI), the timer (every
// 32 cycles, prescaler cleared by STRT T, the flag cleared by JTF), the event counter on T1's falls, and
// reset. It prints each failure and fails if there is one.
#include "mcs48.h"

#include <stdio.h>
#include <string.h>

struct Pins {
	uint8_t rom[4096];
	uint8_t xram[256];
	uint8_t in[3];
	uint8_t out[3];
	int outs;
	uint8_t expander[8];
	int expanderOp, expanderPort;
	int t0, t1, intPin;
};

static struct Pins pins;
static struct Mcs48 cpu;
static int failures, checks;

#define MCS48_NAME(x) test##x
#define MCS48_BUS struct Pins
#define MCS48_ROM(m, a) ((m)->rom[(a)])
#define MCS48_XRD(m, a) ((m)->xram[(a)])
#define MCS48_XWR(m, a, v) ((m)->xram[(a)] = (v))
#define MCS48_IN(m, p) ((m)->in[(p)])
#define MCS48_OUT(m, p, v) ((m)->out[(p)] = (v), (m)->outs++)
#define MCS48_T0(m) ((m)->t0)
#define MCS48_T1(m) ((m)->t1)
#define MCS48_INT(m) ((m)->intPin)
#define MCS48_EXPANDER(m, op, p, v) testExpander((m), (op), (p), (v))
#define MCS48_RAM_MASK 0x3F

static uint8_t testExpander(struct Pins* m, int op, int port, uint8_t v) {
	m->expanderOp = op;
	m->expanderPort = port;
	switch (op) {
	case 0:
		return m->expander[port];
	case 1:
		m->expander[port] = v;
		break;
	case 2:
		m->expander[port] |= v;
		break;
	default:
		m->expander[port] &= v;
		break;
	}
	return 0x0F;
}

#include "mcs48.inc"

static void check(const char* what, long got, long want) {
	checks++;
	if (got != want) {
		printf("%s: %lx, not %lx\n", what, got, want);
		failures++;
	}
}

// A chip just reset, its program at 0x100 (or where given), with nothing pulling a line low, T0, T1 low
// and INT high (no interrupt)
static void start(uint16_t at, const uint8_t* code, size_t length) {
	memset(&pins, 0, sizeof(pins));
	memset(&cpu, 0, sizeof(cpu));
	memset(pins.in, 0xFF, sizeof(pins.in));
	pins.intPin = 1;
	testReset(&cpu);
	memcpy(pins.rom + at, code, length);
	cpu.pc = at;
}

static int run(int instructions) {
	int cycles = 0;
	for (int i = 0; i < instructions; i++) {
		cycles += testStep(&pins, &cpu);
	}
	return cycles;
}

// Each opcode's cycles: the manual's summary has two for every instruction with a second byte, every
// jump, call and return, the port, BUS, MOVX, MOVD, ANLD, ORLD, MOVP, MOVP3 and JMPP; one for the rest
static void cycles(void) {
	static const uint8_t two[] = {
		0x02, 0x03, 0x04, 0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E, 0x0F, 0x12, 0x13, 0x14, 0x16, 0x23, 0x24, 0x26,
		0x32, 0x34, 0x36, 0x39, 0x3A, 0x3C, 0x3D, 0x3E, 0x3F, 0x43, 0x44, 0x46, 0x52, 0x53, 0x54, 0x56, 0x64,
		0x72, 0x74, 0x76, 0x80, 0x81, 0x83, 0x84, 0x86, 0x88, 0x89, 0x8A, 0x8C, 0x8D, 0x8E, 0x8F, 0x90, 0x91,
		0x92, 0x93, 0x94, 0x96, 0x98, 0x99, 0x9A, 0x9C, 0x9D, 0x9E, 0x9F, 0xA3, 0xA4, 0xB0, 0xB1, 0xB2, 0xB3,
		0xB4, 0xB6, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xC4, 0xC6, 0xD2, 0xD3, 0xD4, 0xE3, 0xE4,
		0xE6, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEE, 0xEF, 0xF2, 0xF4, 0xF6,
	};
	for (int op = 0; op < 256; op++) {
		int want = 1;
		for (size_t i = 0; i < sizeof(two); i++) {
			want = two[i] == op ? 2 : want;
		}
		uint8_t code[2] = { (uint8_t) op, 0x10 };
		start(0x100, code, 2);
		char what[32];
		snprintf(what, sizeof(what), "cycles of %02X", op);
		check(what, run(1), want);
	}
}

static void arithmetic(void) {
	// ADD: carry out of bit 7 to C, out of bit 3 to AC
	start(0x100, (const uint8_t[]) { 0x23, 0x2E, 0x03, 0x74 }, 4);
	run(2);
	check("ADD 2E+74", cpu.a, 0xA2);
	check("ADD 2E+74 C", (cpu.psw & MCS48_CY) != 0, 0);
	check("ADD 2E+74 AC", (cpu.psw & MCS48_AC) != 0, 1);
	start(0x100, (const uint8_t[]) { 0x23, 0xF0, 0x03, 0x20 }, 4);
	run(2);
	check("ADD F0+20", cpu.a, 0x10);
	check("ADD F0+20 C", (cpu.psw & MCS48_CY) != 0, 1);
	check("ADD F0+20 AC", (cpu.psw & MCS48_AC) != 0, 0);
	// ADDC adds the carry
	start(0x100, (const uint8_t[]) { 0x97, 0xA7, 0x23, 0xFF, 0x13, 0x00 }, 6);
	run(4);
	check("ADDC FF+0+C", cpu.a, 0x00);
	check("ADDC FF+0+C C", (cpu.psw & MCS48_CY) != 0, 1);
	check("ADDC FF+0+C AC", (cpu.psw & MCS48_AC) != 0, 1);
	// The manual's DA A example: 9BH becomes 01H with C set
	start(0x100, (const uint8_t[]) { 0x97, 0x23, 0x9B, 0x57 }, 4);
	run(3);
	check("DA 9B", cpu.a, 0x01);
	check("DA 9B C", (cpu.psw & MCS48_CY) != 0, 1);
	// Decimal 99 + 99 = 198
	start(0x100, (const uint8_t[]) { 0x23, 0x99, 0x03, 0x99, 0x57 }, 5);
	run(3);
	check("DA 99+99", cpu.a, 0x98);
	check("DA 99+99 C", (cpu.psw & MCS48_CY) != 0, 1);
	// Decimal 99 + 61 = 160 (the first six carries out of bit 7)
	start(0x100, (const uint8_t[]) { 0x23, 0x99, 0x03, 0x61, 0x57 }, 5);
	run(3);
	check("DA 99+61", cpu.a, 0x60);
	check("DA 99+61 C", (cpu.psw & MCS48_CY) != 0, 1);
	// INC, DEC, CLR, CPL leave the flags alone
	start(0x100, (const uint8_t[]) { 0x97, 0x23, 0xFF, 0x17, 0x07, 0x07, 0x37, 0x27 }, 8);
	run(5);
	check("INC DEC DEC", cpu.a, 0xFE);
	check("INC DEC C", (cpu.psw & MCS48_CY) != 0, 0);
	run(1);
	check("CPL", cpu.a, 0x01);
	run(1);
	check("CLR", cpu.a, 0);
	// The manual's examples for the rotates: RR 10110001 is 11011000; RRC with C clear sets C
	start(0x100, (const uint8_t[]) { 0x23, 0xB1, 0x77, 0x97, 0x23, 0xB1, 0x67, 0x23, 0x81, 0xE7, 0xF7 }, 11);
	run(2);
	check("RR", cpu.a, 0xD8);
	run(3);
	check("RRC", cpu.a, 0x58);
	check("RRC C", (cpu.psw & MCS48_CY) != 0, 1);
	run(2);
	check("RL", cpu.a, 0x03);
	run(1);
	check("RLC", cpu.a, 0x07);
	check("RLC C", (cpu.psw & MCS48_CY) != 0, 0);
	// SWAP, XCHD, logic
	start(0x100, (const uint8_t[]) {
		0x23, 0x3C, 0x47, 0xB8, 0x20, 0xB0, 0xAB, 0x30, 0x53, 0x0F, 0x43, 0x50, 0xD3, 0xFF }, 14);
	run(2);
	check("SWAP", cpu.a, 0xC3);
	run(3);
	check("XCHD A", cpu.a, 0xCB);
	check("XCHD @R0", cpu.ram[0x20], 0xA3);
	run(1);
	check("ANL #", cpu.a, 0x0B);
	run(1);
	check("ORL #", cpu.a, 0x5B);
	run(1);
	check("XRL #", cpu.a, 0xA4);
}

static void registersAndMemory(void) {
	// Bank 1's registers are RAM 24-31; @R uses six bits of R in the 8048
	start(0x100, (const uint8_t[]) { 0xBF, 0x11, 0xD5, 0xBF, 0x22, 0xB8, 0x45, 0x23, 0x77, 0xA0, 0xC5 }, 11);
	run(7);
	check("R7 bank 0", cpu.ram[7], 0x11);
	check("R7 bank 1", cpu.ram[31], 0x22);
	check("@R0 six bits", cpu.ram[0x05], 0x77);
	check("BS back", cpu.psw & MCS48_BS, 0);
	// DJNZ, INC Rr, MOV @R,#
	start(0x100, (const uint8_t[]) { 0xBB, 0x03, 0x1A, 0xEB, 0x02 }, 5);
	run(1 + 3 * 2);
	check("DJNZ count", cpu.ram[2], 3);
	check("DJNZ falls through", cpu.pc, 0x105);
	// MOV A,PSW reads bit 3 as 1; MOV PSW,A sets every bit, the stack pointer too
	start(0x100, (const uint8_t[]) { 0x23, 0xF5, 0xD7, 0x27, 0xC7 }, 5);
	run(4);
	check("MOV PSW", cpu.a, 0xFD);
	check("MOV PSW SP", cpu.psw & MCS48_SP, 5);
	// MOVX and the BUS
	start(0x100, (const uint8_t[]) { 0xB9, 0x40, 0x23, 0x5A, 0x91, 0x27, 0x81 }, 7);
	run(5);
	check("MOVX write", pins.xram[0x40], 0x5A);
	check("MOVX read", cpu.a, 0x5A);
}

static void ports(void) {
	// IN reads the lines: those the latch holds low read low; ANL and ORL work on the latch
	start(0x100, (const uint8_t[]) { 0x23, 0xF0, 0x39, 0x09, 0x99, 0x7F, 0x89, 0x01, 0x0A }, 9);
	pins.in[1] = 0xCF;
	run(3);
	check("OUTL P1", pins.out[1], 0xF0);
	check("IN P1", cpu.a, 0xC0);
	run(1);
	check("ANL P1", cpu.p1, 0x70);
	run(1);
	check("ORL P1", cpu.p1, 0x71);
	check("ORL P1 out", pins.out[1], 0x71);
	run(1);
	check("IN P2 after reset", cpu.a, 0xFF);
	// The BUS: OUTL, ORL, ANL, INS
	start(0x100, (const uint8_t[]) { 0x23, 0x0F, 0x02, 0x88, 0x30, 0x98, 0x3C, 0x08 }, 8);
	pins.in[0] = 0x99;
	run(4);
	check("BUS ops", cpu.bus, 0x3C);
	check("BUS out", pins.out[0], 0x3C);
	run(1);
	check("INS", cpu.a, 0x99);
	// The 8243: MOVD writes, ORLD and ANLD combine, MOVD A reads into A's low bits with the high ones 0;
	// P2's low bits keep the data after an output and float after an input
	start(0x100, (const uint8_t[]) {
		0x23, 0xA5, 0x3D, 0x23, 0x03, 0x8D, 0x23, 0x0E, 0x9D, 0x23, 0xF0, 0x0D }, 12);
	run(2);
	check("MOVD P5", pins.expander[5], 0x05);
	check("MOVD P2", cpu.p2 & 0x0F, 0x05);
	run(2);
	check("ORLD P5", pins.expander[5], 0x07);
	run(2);
	check("ANLD P5", pins.expander[5], 0x06);
	run(2);
	check("MOVD A", cpu.a, 0x06);
	check("MOVD A P2", cpu.p2 & 0x0F, 0x0F);
	// The tests: T0, T1, INT (as JNI, active low), F0, F1, the accumulator bits
	start(0x100, (const uint8_t[]) { 0x36, 0x80, 0x26, 0x10 }, 4);
	run(1);
	check("JT0 low", cpu.pc, 0x102);
	run(1);
	check("JNT0 low", cpu.pc, 0x110);
	start(0x100, (const uint8_t[]) { 0x86, 0x80 }, 2);
	pins.intPin = 0;
	run(1);
	check("JNI", cpu.pc, 0x180);
	start(0x100, (const uint8_t[]) { 0x95, 0xB6, 0x40, 0xB5 }, 4);
	run(2);
	check("JF0", cpu.pc, 0x140);
	start(0x100, (const uint8_t[]) { 0x23, 0x20, 0xB2, 0x50, 0x32, 0x60 }, 6);
	run(2);
	check("JB5", cpu.pc, 0x150);
}

static void flow(void) {
	// JMP takes bit 11 from SEL MB; the counter's 11 bits wrap from 7FF to 000 within the bank
	start(0x100, (const uint8_t[]) { 0xF5, 0x24, 0x56 }, 3);
	run(2);
	check("SEL MB1 JMP", cpu.pc, 0x956);
	start(0xFFF, (const uint8_t[]) { 0x00 }, 1);
	run(1);
	check("PC wraps in bank 1", cpu.pc, 0x800);
	// A conditional jump in a page's last byte jumps within the next page; MOVP there reads the next page
	start(0x1FF, (const uint8_t[]) { 0x96, 0x40 }, 2);
	cpu.a = 1;
	run(1);
	check("JNZ in the next page", cpu.pc, 0x240);
	start(0x1FF, (const uint8_t[]) { 0xA3 }, 1);
	pins.rom[0x210] = 0x77;
	pins.rom[0x110] = 0x66;
	cpu.a = 0x10;
	run(1);
	check("MOVP next page", cpu.a, 0x77);
	// MOVP3 reads page 3; JMPP jumps to the byte at A in the page
	start(0x100, (const uint8_t[]) { 0x23, 0x08, 0xE3, 0x23, 0x09, 0xB3 }, 6);
	pins.rom[0x308] = 0x44;
	pins.rom[0x109] = 0x20;
	run(2);
	check("MOVP3", cpu.a, 0x44);
	run(2);
	check("JMPP", cpu.pc, 0x120);
	// CALL keeps the return address and PSW bits 4-7 in RAM 8 and 9 and moves the stack pointer; RET gives
	// the address back and leaves the PSW, RETR gives back its bits 4-7
	start(0x100, (const uint8_t[]) { 0x95, 0x74, 0x50 }, 3);
	pins.rom[0x350] = 0x85; // CLR F0
	pins.rom[0x351] = 0x83; // RET
	run(2);
	check("CALL pc", cpu.pc, 0x350);
	check("CALL stack low", cpu.ram[8], 0x03);
	check("CALL stack high", cpu.ram[9], 0x21);
	check("CALL sp", cpu.psw & MCS48_SP, 1);
	run(2);
	check("RET pc", cpu.pc, 0x103);
	check("RET keeps F0 clear", cpu.psw & MCS48_F0, 0);
	check("RET sp", cpu.psw & MCS48_SP, 0);
	start(0x100, (const uint8_t[]) { 0x95, 0x74, 0x50 }, 3);
	pins.rom[0x350] = 0x85; // CLR F0
	pins.rom[0x351] = 0x93; // RETR
	run(4);
	check("RETR restores F0", (cpu.psw & MCS48_F0) != 0, 1);
	// The stack pointer goes from 7 back to 0, so a ninth call overwrites RAM 8 and 9
	start(0x100, (const uint8_t[]) { 0x23, 0x07, 0xD7, 0x14, 0x40 }, 5);
	run(3);
	check("SP overflow", cpu.psw & MCS48_SP, 0);
	check("SP overflow pair", cpu.ram[22], 0x05);
}

static void interrupts(void) {
	// INT low with EN I: a call to 3, locked out until RETR, which reopens it
	start(0x100, (const uint8_t[]) { 0x05, 0x00, 0x00 }, 3);
	pins.rom[3] = 0x00;
	pins.rom[4] = 0x93;
	run(1);
	pins.intPin = 0;
	int c = run(1);
	check("INT call cycles", c, 2);
	check("INT to 3", cpu.pc, 3);
	check("INT stack", cpu.ram[8], 0x01);
	run(1);
	check("locked out", cpu.pc, 4);
	pins.intPin = 1;
	run(1);
	check("RETR returns", cpu.pc, 0x101);
	check("RETR clears in progress", cpu.inInterrupt, 0);
	// Disabled: INT does nothing
	start(0x100, (const uint8_t[]) { 0x00, 0x00 }, 2);
	pins.intPin = 0;
	run(1);
	check("INT disabled", cpu.pc, 0x101);
	// A11 is held low in the interrupt: an interrupt in bank 1 runs location 3 of bank 0 and returns to bank 1
	start(0x900, (const uint8_t[]) { 0x05, 0x00 }, 2);
	pins.rom[3] = 0x24; // JMP 120H
	pins.rom[4] = 0x20;
	pins.rom[0x120] = 0x93;
	pins.rom[0x920] = 0x00;
	run(1);
	pins.intPin = 0;
	run(2);
	check("A11 low in interrupt", cpu.pc & 0x7FF, 0x120);
	pins.intPin = 1;
	run(1);
	check("back to bank 1", cpu.pc, 0x901);
	// The timer: a step every 32 cycles after STRT T's own; FF to 00 sets the flag, and with EN TCNTI a
	// call to 7; JTF clears the flag. The two programs MAME's mcs48.cpp quotes from a real 8048: STOP
	// TCNT, FFH into the timer, STRT T, then MOV A,T after 31 NOPs reads FFH and after 32 reads 00H
	for (int nops = 31; nops <= 32; nops++) {
		uint8_t code[64] = { 0x65, 0x23, 0xFF, 0x62, 0x55 };
		code[5 + nops] = 0x42;
		start(0x100, code, sizeof(code));
		int const elapsed = run(4 + nops + 1);
		check(nops == 31 ? "MOV A,T after 31 NOPs" : "MOV A,T after 32 NOPs", cpu.a, nops == 31 ? 0xFF : 0x00);
		check("its cycles", elapsed, 1 + 2 + 1 + 1 + nops + 1);
		check("no request when disabled", cpu.timerRequest, 0);
	}
	// and with the timer's interrupt enabled and INC A after STRT T, the call to 7 comes with A 22H
	{
		uint8_t code[64] = { 0x65, 0x23, 0xFF, 0x62, 0x17, 0x25, 0x55 };
		memset(code + 7, 0x17, sizeof(code) - 7);
		start(0x100, code, sizeof(code));
		pins.rom[7] = 0x00;
		int steps = 0;
		while (!cpu.inInterrupt && steps < 64) {
			run(1);
			steps++;
		}
		check("timer interrupt after the 34th INC", cpu.a, 0x22);
		check("timer interrupt to 7", cpu.pc, 7);
	}
	start(0x100, (const uint8_t[]) { 0x16, 0x10 }, 2);
	cpu.timerFlag = true;
	run(1);
	check("JTF", cpu.pc, 0x110);
	check("JTF clears", cpu.timerFlag, 0);
	start(0x100, (const uint8_t[]) { 0x23, 0xFF, 0x62, 0x25, 0x05, 0x55 }, 6);
	pins.rom[7] = 0x93;
	run(5);
	int elapsed = 0;
	while (cpu.pc != 7 && elapsed < 100) {
		elapsed += run(1);
	}
	check("timer interrupt to 7", cpu.pc, 7);
	check("timer request cleared by the call", cpu.timerRequest, 0);
	// INT wins over the timer
	start(0x100, (const uint8_t[]) { 0x00 }, 1);
	cpu.intEnabled = cpu.timerIntEnabled = true;
	cpu.timerRequest = true;
	pins.intPin = 0;
	run(1);
	check("INT first", cpu.pc, 3);
	check("timer still waits", cpu.timerRequest, 1);
	// DIS TCNTI clears a waiting request
	start(0x100, (const uint8_t[]) { 0x35 }, 1);
	cpu.timerRequest = cpu.timerIntEnabled = true;
	cpu.inInterrupt = true;
	run(1);
	check("DIS TCNTI clears", cpu.timerRequest, 0);
	// STRT T clears the prescaler, not the timer
	start(0x100, (const uint8_t[]) { 0x55, 0x00 }, 2);
	cpu.prescaler = 20;
	cpu.timer = 9;
	run(1);
	check("STRT T prescaler", cpu.prescaler, 0);
	check("STRT T timer", cpu.timer, 9);
	// The event counter counts T1's falls
	start(0x100, (const uint8_t[]) { 0x45, 0x00, 0x00, 0x00, 0x00 }, 5);
	pins.t1 = 1;
	run(1);
	pins.t1 = 0;
	run(1);
	check("counter on a fall", cpu.timer, 1);
	run(1);
	pins.t1 = 1;
	run(1);
	check("not on a rise", cpu.timer, 1);
	// Reset: PC, SP, banks, ports, interrupts, timer stopped and its flag, F0, F1; the count is kept
	cpu.psw = 0xFF;
	cpu.f1 = cpu.dbf = cpu.timerFlag = cpu.intEnabled = true;
	cpu.p1 = 0;
	cpu.timer = 0x42;
	testReset(&cpu);
	check("reset pc", cpu.pc, 0);
	check("reset psw", cpu.psw & (MCS48_SP | MCS48_BS | MCS48_F0), 0);
	check("reset ports", cpu.p1, 0xFF);
	check("reset flags", cpu.f1 + cpu.dbf + cpu.timerFlag + cpu.intEnabled, 0);
	check("reset keeps the timer", cpu.timer, 0x42);
	check("reset stops it", cpu.timerMode, MCS48_STOPPED);
}

int main(void) {
	cycles();
	arithmetic();
	registersAndMemory();
	ports();
	flow();
	interrupts();
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
