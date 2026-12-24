/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// r800test: the R800 (cpu/z80/r800.h) on the programs openMSX's doc/internal/r800test.txt timed on an MSX turbo R
// GT: an instruction or a few over and over from 0100h, against the counts its timer (28 cycles each) gave there.
#include "r800.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t ram[65536];
static struct Z80 cpu;
static struct R800 chip;
static uint64_t clocks;
#define z80 cpu
#define r800 chip
#define Z80_R800
#define Z80_STEP(n) (clocks += (n))
#define Z80_READ(address) ram[(uint16_t) (address)]
#define Z80_FETCH(address) ram[(uint16_t) (address)]
#define Z80_WRITE(address, data) (ram[(uint16_t) (address)] = (uint8_t) (data))
#define Z80_IN(address) ((void) (address), 0)
#define Z80_OUT(address, data) ((void) (address), (void) (data))
#define R800_ACCESS(address, fresh) (1 + (fresh))
#define R800_IO(address) (6 + (clocks & 1))
#include "z80.inc"

static int failures;

struct Timed {
	const char* name;
	uint8_t size, code[12];
	int count, low, high;           // how many times over, and the timer's counts on the real one
	uint16_t bc, de, hl, sp;        // before it
	uint8_t a;
};

static const struct Timed timed[] = {
	{ "nop", 1, { 0x00 }, 40000, 1629, 1645, 0, 0, 0, 0xD080, 0 },
	{ "add hl,bc", 1, { 0x09 }, 40000, 1633, 1645, 0, 0, 0, 0xD080, 0 },
	{ "neg", 2, { 0xED, 0x44 }, 20000, 1637, 1638, 0, 0, 0, 0xD080, 0 },
	{ "im 1", 2, { 0xED, 0x56 }, 20000, 2453, 2460, 0, 0, 0, 0xD080, 0 },
	{ "di", 1, { 0xF3 }, 40000, 3267, 3267, 0, 0, 0, 0xD080, 0 },
	{ "ei", 1, { 0xFB }, 40000, 1435, 1435, 0, 0, 0, 0xD080, 0 },
	{ "muluw hl,bc", 2, { 0xED, 0xC3 }, 20000, 29354, 29354, 0, 0, 0, 0xD080, 0 },
	{ "mulub a,b", 2, { 0xED, 0xC1 }, 20000, 11419, 11419, 0, 0, 0, 0xD080, 0 },
	{ "ld (nn),a", 3, { 0x32, 0x00, 0xD0 }, 10000, 2449, 2449, 0, 0, 0, 0xD080, 0 },
	{ "ld a,(hl)", 1, { 0x7E }, 40000, 6522, 6522, 0, 0, 0xD000, 0xD080, 0 },
	{ "ld a,(hl); add hl,bc", 2, { 0x7E, 0x09 }, 20000, 4054, 4055, 0, 0, 0xD000, 0xD080, 0 },
	{ "ld a,(ix+0)", 3, { 0xDD, 0x7E, 0x00 }, 10000, 2854, 2854, 0, 0, 0, 0xD080, 0 },
	{ "ld (ix+0),0", 4, { 0xDD, 0x36, 0x00, 0x00 }, 10000, 2861, 2861, 0, 0, 0, 0xD080, 0 },
	{ "bit 0,(hl)", 2, { 0xCB, 0x46 }, 20000, 4055, 4055, 0, 0, 0xD000, 0xD080, 0 },
	{ "bit 0,(ix+0)", 4, { 0xDD, 0xCB, 0x00, 0x46 }, 10000, 2861, 2861, 0, 0, 0, 0xD080, 0 },
	{ "ld (nn),hl", 3, { 0x22, 0x00, 0xD0 }, 10000, 2854, 2854, 0, 0, 0, 0xD080, 0 },
	{ "ld (nn),hl over a page", 3, { 0x22, 0xFF, 0xD0 }, 10000, 3264, 3264, 0, 0, 0, 0xD080, 0 },
	{ "push hl; pop hl", 2, { 0xE5, 0xE1 }, 20000, 8956, 8956, 0, 0, 0, 0xD080, 0 },
	{ "inc (hl)", 1, { 0x34 }, 40000, 11393, 11393, 0, 0, 0xD000, 0xD080, 0 },
	{ "inc (ix+0)", 3, { 0xDD, 0x34, 0x00 }, 10000, 4080, 4080, 0, 0, 0, 0xD080, 0 },
	{ "res 0,(hl)", 2, { 0xCB, 0x86 }, 20000, 6523, 6523, 0, 0, 0xD000, 0xD080, 0 },
	{ "res 0,(ix+0)", 4, { 0xDD, 0xCB, 0x00, 0x86 }, 10000, 4083, 4083, 0, 0, 0, 0xD080, 0 },
	{ "rld", 2, { 0xED, 0x6F }, 20000, 6529, 6529, 0, 0, 0xD000, 0xD080, 0 },
	{ "ex (sp),hl", 1, { 0xE3 }, 40000, 11393, 11393, 0, 0, 0, 0xD080, 0 },
	{ "ex (sp),hl over a page", 1, { 0xE3 }, 40000, 14660, 14660, 0, 0, 0, 0xD0FF, 0 },
	{ "ex (sp),ix", 2, { 0xDD, 0xE3 }, 20000, 6529, 6529, 0, 0, 0, 0xD080, 0 },
	{ "jr $+2", 2, { 0x18, 0x00 }, 20000, 2455, 2455, 0, 0, 0, 0xD080, 0 },
	{ "jr $+3; nop", 3, { 0x18, 0x01, 0x00 }, 10000, 1229, 1229, 0, 0, 0, 0xD080, 0 },
	{ "jr nz,$+2 not taken", 2, { 0x20, 0x00 }, 20000, 1637, 1637, 0, 0, 0, 0xD080, 0 },
	{ "djnz $+2", 2, { 0x10, 0x00 }, 20000, 2454, 2454, 0, 0, 0, 0xD080, 0 },
	{ "jp nz,nn not taken", 3, { 0xC2, 0x00, 0x00 }, 10000, 1229, 1229, 0, 0, 0, 0xD080, 0 },
	{ "add hl,bc; jp (hl)", 2, { 0x09, 0xE9 }, 20000, 3260, 3260, 2, 0, 0x0100, 0xD080, 0 },
	{ "add hl,bc; push hl; ret", 3, { 0x09, 0xE5, 0xC9 }, 10000, 4884, 4887, 3, 0, 0x0100, 0xD080, 0 },
	{ "ret nz not taken", 1, { 0xC0 }, 40000, 1644, 1644, 0, 0, 0, 0xD080, 0 },
	{ "in a,(0)", 2, { 0xDB, 0x00 }, 20000, 8066, 8066, 0, 0, 0, 0xD080, 0 },
	{ "out (0),a", 2, { 0xD3, 0x00 }, 20000, 8065, 8065, 0, 0, 0, 0xD080, 0 },
	{ "in a,(0); nop", 3, { 0xDB, 0x00, 0x00 }, 8000, 3274, 3274, 0, 0, 0, 0xD080, 0 },
	{ "in a,(0); nop x 2", 4, { 0xDB, 0x00, 0x00, 0x00 }, 8000, 3872, 3872, 0, 0, 0, 0xD080, 0 },
};

static double run(const struct Timed* t) {
	memset(ram, 0, sizeof(ram));
	for (int i = 0; i < t->count; i++) {
		memcpy(ram + 0x100 + i * t->size, t->code, t->size);
	}
	clocks = 0;
	z80Power(MOSFET_CMOS);
	r800Power();
	cpu.pc = 0x100, cpu.ix.word = 0xD000;
	cpu.bc.word = t->bc, cpu.de.word = t->de, cpu.hl.word = t->hl, cpu.sp = t->sp;
	cpu.af.byte.hi = t->a;
	cpu.zf = 1;
	unsigned const end = 0x100u + (unsigned) (t->count * t->size);
	while (cpu.pc < end) {
		z80Instruction();
	}
	return (double) clocks / 28;
}

static void check(bool good, const char* what) {
	if (!good) {
		printf("%s\n", what);
		failures++;
	}
}

int main(int argc, char** argv) {
	(void) argv;
	for (size_t i = 0; i < sizeof(timed) / sizeof(*timed); i++) {
		const struct Timed* const t = &timed[i];
		double const got = run(t);
		// (Ports: r800.h)
		double const apart = t->code[0] == 0xDB || t->code[0] == 0xD3 ? 0.011 : 0.007;
		bool const good = got >= t->low * (1 - apart) && got <= t->high * (1 + apart);
		failures += !good;
		if (!good || argc > 1) {
			printf("%-26s %9.1f, on a turbo R %d-%d%s\n", t->name, got, t->low, t->high, good ? "" : "  WRONG");
		}
	}
	// A block copy, a call and its return, and a call whose next instruction isn't one (r800-call.txt)
	static const struct { uint8_t code[8]; int instructions, cycles; const char* name; } few[] = {
		{ { 0xCD, 0x05, 0x01, 0x00, 0x00, 0xC9 }, 2, 12, "call, ret" },
		{ { 0xCD, 0x05, 0x01, 0x00, 0x00, 0x00, 0xC9 }, 3, 14, "call, nop, ret" },
		{ { 0xCD, 0x05, 0x01, 0x00, 0x00, 0xED, 0x4D }, 2, 15, "call, reti" },
	};
	for (size_t i = 0; i < sizeof(few) / sizeof(*few); i++) {
		memset(ram, 0, sizeof(ram));
		memcpy(ram + 0x100, few[i].code, 8);
		clocks = 0;
		z80Power(MOSFET_CMOS);
		r800Power();
		cpu.pc = 0x100, cpu.sp = 0xD080;
		for (int k = 0; k < few[i].instructions; k++) {
			z80Instruction();
		}
		if (clocks != (uint64_t) few[i].cycles) {
			printf("%s: %d cycles, not %d\n", few[i].name, (int) clocks, few[i].cycles);
			failures++;
		}
	}
	memset(ram, 0, sizeof(ram));
	ram[0x100] = 0xED, ram[0x101] = 0xB0;
	clocks = 0;
	z80Power(MOSFET_CMOS);
	r800Power();
	cpu.pc = 0x100, cpu.hl.word = 0x0200, cpu.de.word = 0x0200, cpu.bc.word = 40000;
	while (cpu.pc == 0x100) {
		z80Instruction();
	}
	check(clocks / 28 > 11393 * 0.99 && clocks / 28 < 11393 * 1.01, "ldir's time");
	// The products and their flags
	static const uint8_t products[] = { 0xED, 0xC1, 0xED, 0xF3, 0xED, 0xE9 };
	memcpy(ram, products, sizeof(products));
	z80Power(MOSFET_CMOS);
	r800Power();
	cpu.af.byte.hi = 0x80, cpu.bc.byte.hi = 0x03, cpu.sf = 1, cpu.nf = 1, cpu.hf = 0;
	z80Instruction();
	check(cpu.hl.word == 0x180 && cpu.cf && !cpu.zf && !cpu.sf && cpu.nf && !cpu.hf, "mulub a,b");
	cpu.sp = 0x1234, cpu.hl.word = 0xFEDC;
	z80Instruction();
	check(cpu.de.word == (0x1234u * 0xFEDC) >> 16 && cpu.hl.word == (uint16_t) (0x1234u * 0xFEDC) && cpu.cf, "muluw hl,sp");
	cpu.af.byte.hi = 0;
	z80Instruction();
	check(!cpu.hl.word && cpu.zf && !cpu.cf, "mulub a,l");
	printf(failures ? "%d failures\n" : "r800test: all passed\n", failures);
	return failures != 0;
}
