/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// z80bus: the address on the bus in every cycle of the Z80's instructions (cpu/z80 with Z80_INTERNAL), as
// "address:clocks" for each access and "address:1xN" for N internal cycles, against the 48K Spectrum's
// documented delays (worldofspectrum.org/faq/reference/48kreference.htm). That page has the cycles after an
// opcode fetch as part of the fetch ("pc:6"); here they are IR's, the refresh address left on the bus. It
// prints each instruction that differs, and fails if one does.
#include "z80.h"

#include <stdio.h>
#include <string.h>

static struct Z80 cpu;
static uint8_t ram[65536];
static char bus[256];

static void saw(const char* format, unsigned address, unsigned clocks) {
	size_t const n = strlen(bus);
	snprintf(bus + n, sizeof(bus) - n, format, n ? " " : "", address, clocks);
}

static uint8_t get(uint16_t address, unsigned clocks) {
	saw("%s%04x:%u", address, clocks);
	return ram[address];
}

#define z80 cpu
#define Z80_STEP(n) ((void) (n))
#define Z80_INTERNAL(n, address) ((n) ? saw("%s%04x:1x%u", (address), (n)) : (void) 0)
#define Z80_READ(address) get((address), 3)
#define Z80_FETCH(address) get((address), 4)
#define Z80_WRITE(address, data) (saw("%s%04x:%u", (address), 3), (void) (data))
#define Z80_IN(address) (saw("%s%04x:%u", (address), 4), (uint8_t) 0x5a)
#define Z80_OUT(address, data) (saw("%s%04x:%u", (address), 4), (void) (data))
#include "z80.inc"

// Every instruction starts at 0100 with BC 2202, DE 5000, HL 4000, IX and IY 6000, SP 8000, I 3f, A ff and
// the flags clear.
static const struct {
	uint8_t code[4];
	const char* name;
	const char* bus;
} cases[] = {
	{{0x00}, "nop", "0100:4"},
	{{0x09}, "add hl,bc", "0100:4 3f01:1x3 3f01:1x4"},
	{{0xdd, 0x09}, "add ix,bc", "0100:4 0101:4 3f02:1x3 3f02:1x4"},
	{{0xed, 0x4a}, "adc hl,bc", "0100:4 0101:4 3f02:1x3 3f02:1x4"},
	{{0xed, 0x42}, "sbc hl,bc", "0100:4 0101:4 3f02:1x3 3f02:1x4"},
	{{0x03}, "inc bc", "0100:4 3f01:1x2"},
	{{0x0b}, "dec bc", "0100:4 3f01:1x2"},
	{{0xf9}, "ld sp,hl", "0100:4 3f01:1x2"},
	{{0xed, 0x57}, "ld a,i", "0100:4 0101:4 3f02:1x1"},
	{{0xed, 0x47}, "ld i,a", "0100:4 0101:4 3f02:1x1"},
	{{0x7e}, "ld a,(hl)", "0100:4 4000:3"},
	{{0x36, 0x12}, "ld (hl),n", "0100:4 0101:3 4000:3"},
	{{0xdd, 0x7e, 0x01}, "ld a,(ix+d)", "0100:4 0101:4 0102:3 0102:1x5 6001:3"},
	{{0xfd, 0x77, 0x01}, "ld (iy+d),a", "0100:4 0101:4 0102:3 0102:1x5 6001:3"},
	{{0xdd, 0x36, 0x01, 0x12}, "ld (ix+d),n", "0100:4 0101:4 0102:3 0103:3 0103:1x2 6001:3"},
	{{0xdd, 0x86, 0x01}, "add a,(ix+d)", "0100:4 0101:4 0102:3 0102:1x5 6001:3"},
	{{0x34}, "inc (hl)", "0100:4 4000:3 4000:1x1 4000:3"},
	{{0xdd, 0x35, 0x01}, "dec (ix+d)", "0100:4 0101:4 0102:3 0102:1x5 6001:3 6001:1x1 6001:3"},
	{{0xcb, 0x46}, "bit 0,(hl)", "0100:4 0101:4 4000:3 4000:1x1"},
	{{0xcb, 0xc6}, "set 0,(hl)", "0100:4 0101:4 4000:3 4000:1x1 4000:3"},
	{{0xcb, 0x06}, "rlc (hl)", "0100:4 0101:4 4000:3 4000:1x1 4000:3"},
	{{0xdd, 0xcb, 0x01, 0x46}, "bit 0,(ix+d)", "0100:4 0101:4 0102:3 0103:3 0103:1x2 6001:3 6001:1x1"},
	{{0xdd, 0xcb, 0x01, 0x86}, "res 0,(ix+d)", "0100:4 0101:4 0102:3 0103:3 0103:1x2 6001:3 6001:1x1 6001:3"},
	{{0xc3, 0x34, 0x12}, "jp nn", "0100:4 0101:3 0102:3"},
	{{0x18, 0x10}, "jr e", "0100:4 0101:3 0101:1x5"},
	{{0x28, 0x10}, "jr z,e (not taken)", "0100:4 0101:3"},
	{{0x10, 0x10}, "djnz e", "0100:4 3f01:1x1 0101:3 0101:1x5"},
	{{0xcd, 0x34, 0x12}, "call nn", "0100:4 0101:3 0102:3 0102:1x1 7fff:3 7ffe:3"},
	{{0xcc, 0x34, 0x12}, "call z,nn (not taken)", "0100:4 0101:3 0102:3"},
	{{0xc9}, "ret", "0100:4 8000:3 8001:3"},
	{{0xc0}, "ret nz", "0100:4 3f01:1x1 8000:3 8001:3"},
	{{0xc8}, "ret z (not taken)", "0100:4 3f01:1x1"},
	{{0xc5}, "push bc", "0100:4 3f01:1x1 7fff:3 7ffe:3"},
	{{0xff}, "rst 38", "0100:4 3f01:1x1 7fff:3 7ffe:3"},
	{{0xed, 0x6f}, "rld", "0100:4 0101:4 4000:3 4000:1x4 4000:3"},
	{{0xed, 0x67}, "rrd", "0100:4 0101:4 4000:3 4000:1x4 4000:3"},
	{{0xed, 0xa0}, "ldi", "0100:4 0101:4 4000:3 5000:3 5000:1x2"},
	{{0xed, 0xb0}, "ldir", "0100:4 0101:4 4000:3 5000:3 5000:1x2 5000:1x5"},
	{{0xed, 0xa8}, "ldd", "0100:4 0101:4 4000:3 5000:3 5000:1x2"},
	{{0xed, 0xb8}, "lddr", "0100:4 0101:4 4000:3 5000:3 5000:1x2 5000:1x5"},
	{{0xed, 0xa1}, "cpi", "0100:4 0101:4 4000:3 4000:1x5"},
	{{0xed, 0xb1}, "cpir", "0100:4 0101:4 4000:3 4000:1x5 4000:1x5"},
	{{0xed, 0xa9}, "cpd", "0100:4 0101:4 4000:3 4000:1x5"},
	{{0xed, 0xb9}, "cpdr", "0100:4 0101:4 4000:3 4000:1x5 4000:1x5"},
	{{0xed, 0xa2}, "ini", "0100:4 0101:4 3f02:1x1 2202:4 4000:3"},
	{{0xed, 0xb2}, "inir", "0100:4 0101:4 3f02:1x1 2202:4 4000:3 4000:1x5"},
	{{0xed, 0xba}, "indr", "0100:4 0101:4 3f02:1x1 2202:4 4000:3 4000:1x5"},
	{{0xed, 0xa3}, "outi", "0100:4 0101:4 3f02:1x1 4000:3 2102:4"},
	{{0xed, 0xb3}, "otir", "0100:4 0101:4 3f02:1x1 4000:3 2102:4 2102:1x5"},
	{{0xed, 0xbb}, "otdr", "0100:4 0101:4 3f02:1x1 4000:3 2102:4 2102:1x5"},
	{{0xdb, 0xfe}, "in a,(n)", "0100:4 0101:3 fffe:4"},
	{{0xd3, 0xfe}, "out (n),a", "0100:4 0101:3 fffe:4"},
	{{0xe3}, "ex (sp),hl", "0100:4 8000:3 8001:3 8001:1x1 8000:3 8001:3 8000:1x2"},
};

int main(void) {
	int failures = 0;
	size_t const count = sizeof(cases) / sizeof(*cases);
	for (size_t i = 0; i < count; i++) {
		memset(ram, 0, sizeof(ram));
		memcpy(ram + 0x100, cases[i].code, sizeof(cases[i].code));
		z80Power(MOSFET_NMOS);
		cpu.pc = 0x100;
		cpu.sp = 0x8000;
		cpu.bc.word = 0x2202;
		cpu.de.word = 0x5000;
		cpu.hl.word = 0x4000;
		cpu.ix.word = cpu.iy.word = 0x6000;
		cpu.ir.word = 0x3f00;
		cpu.af.word = 0xff00;
		z80UnpackFlags();
		bus[0] = '\0';
		z80Instruction();
		if (strcmp(bus, cases[i].bus)) {
			printf("%s: %s, not %s\n", cases[i].name, bus, cases[i].bus);
			failures++;
		}
	}
	// A halted CPU fetches from the address after the HALT.
	memset(ram, 0, sizeof(ram));
	ram[0x100] = 0x76;
	cpu.pc = 0x100;
	z80Instruction();
	bus[0] = '\0';
	z80Instruction();
	if (strcmp(bus, "0101:4")) {
		printf("halted: %s\n", bus);
		failures++;
	}
	printf("%zu instructions, %d differ\n", count + 1, failures);
	return failures != 0;
}
