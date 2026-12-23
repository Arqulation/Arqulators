/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 68EC020's clocks (cpu/m68020) beside the cache case of the MC68020 User's Manual's tables (8.2), written out here again: every
// row that says what an instruction takes, with every addressing mode. Says what is different, and how many.
#include "m68020.h"
#include <stdio.h>
#include <string.h>

static struct M68020 cpu_;
static uint8_t memory[1 << 16];
static int64_t now;
static uint32_t at(int size, uint32_t a) {
	uint32_t v = 0;
	for (int i = 0; i < size; i++) v = v << 8 | memory[(a + (unsigned) i) & 0xFFFF];
	return v;
}
static uint32_t get(int size, uint32_t a) {
	now += 3 + 3 * ((a & 3) + (unsigned) size > 4);
	return at(size, a);
}
static void put(int size, uint32_t a, uint32_t v) {
	now += 3 + 3 * ((a & 3) + (unsigned) size > 4);
	for (int i = 0; i < size; i++) memory[(a + (unsigned) i) & 0xFFFF] = (uint8_t) (v >> (size - 1 - i) * 8);
}
#define m68020 cpu_
#define M68020_IDLE(clocks) (now += (clocks))
#define M68020_READ(size, a) get(size, a)
#define M68020_WRITE(size, a, v) put(size, a, v)
#define M68020_FETCH(a) at(4, a)
#define M68020_LEVEL() 0
#define M68020_ACKNOWLEDGE(n) (now += 3, 24 + (n))
#include "m68020.inc"

static int tried, wrong;
// Runs one instruction of these words. Operands: A0-A6 and the absolute addresses are at longwords; every longword of data points at one
static void check(const char* what, const uint16_t* words, int count, int expected) {
	for (unsigned i = 0; i < sizeof(memory); i += 4) memory[i] = memory[i + 1] = 0, memory[i + 2] = 0x40, memory[i + 3] = 0;
	memset(&cpu_, 0, sizeof(cpu_));
	cpu_.z = 1, cpu_.s = true, cpu_.i = 7, cpu_.held = 1, cpu_.pc = 0x1000;
	for (unsigned i = 0; i < 8; i++) cpu_.r[i] = 4 * i, cpu_.r[8 + i] = 0x2000 + 0x400 * i;
	cpu_.r[1] = 1, cpu_.r[7] = 0x4000;
	for (int i = 0; i < count; i++) memory[0x1000 + i * 2] = (uint8_t) (words[i] >> 8), memory[0x1001 + i * 2] = (uint8_t) words[i];
	now = 0;
	m68020Instruction();
	tried++;
	if (now != expected) wrong++, printf("%-40s ours %d, the manual %d\n", what, (int) now, expected);
}
#define CHECK(what, expected, ...) check(what, (const uint16_t[]) { __VA_ARGS__ }, (int) (sizeof((uint16_t[]) { __VA_ARGS__ }) / 2), expected)

// Addressing modes: a name, its six bits with A1 (sources) or A2 (destinations), extension words, and what each table has for it
struct Mode { const char* name; int mode, reg, words; uint16_t word[5]; int source[8], add, fetch, calculate, jump; };
#define FULL(bd, i) (uint16_t) (0x0900 | (bd) << 4 | (i))  // D0.L, a base, a base displacement (1 none, 2 word, 3 long), indirect preindexed (1 none, 2 word, 3 long)
static const struct Mode modes[] = {
	{ "Dn", 0, 1, 0, { 0 }, { 2, 2, 4, 4, 5, 5, 4, 6 }, 0, 0, 0, -1 },
	{ "(An)", 2, 1, 0, { 0 }, { 6, 6, 7, 7, 7, 7, 7, 9 }, 2, 4, 2, 2 },
	{ "(An)+", 3, 1, 0, { 0 }, { 6, 6, 7, 7, 7, 7, 7, 9 }, 2, 4, 2, -1 },
	{ "-(An)", 4, 1, 0, { 0 }, { 7, 7, 8, 8, 8, 8, 8, 10 }, 3, 5, 2, -1 },
	{ "(d16,An)", 5, 1, 1, { 0x10 }, { 7, 7, 8, 8, 8, 8, 8, 10 }, 3, 5, 2, 4 },
	{ "(d16,PC)", 7, 2, 1, { 0x102 }, { 7, 7, 8, 8, 8, 8, 8, 10 }, 3, 5, 2, 4 },
	{ "xxx.W", 7, 0, 1, { 0x2000 }, { 6, 6, 7, 7, 7, 7, 7, 9 }, 2, 4, 2, 2 },
	{ "xxx.L", 7, 1, 2, { 0, 0x2000 }, { 6, 6, 7, 7, 7, 7, 7, 9 }, 2, 4, 4, 2 },
	{ "(d8,An,Xn)", 6, 1, 1, { 0x0800 }, { 9, 9, 10, 10, 10, 10, 10, 12 }, 5, 7, 4, 6 },
	{ "(B)", 6, 1, 1, { FULL(1, 0) }, { 9, 9, 10, 10, 10, 10, 10, 12 }, 5, 7, 6, 6 },
	{ "(d16,B)", 6, 1, 2, { FULL(2, 0), 4 }, { 11, 11, 12, 12, 12, 12, 12, 14 }, 7, 9, 8, 8 },
	{ "(d32,B)", 6, 1, 3, { FULL(3, 0), 0, 4 }, { 15, 15, 16, 16, 16, 16, 16, 18 }, 11, 13, 12, 12 },
	{ "([B],I)", 6, 1, 1, { FULL(1, 1) }, { 14, 14, 15, 15, 15, 15, 15, 17 }, 10, 12, 11, 11 },
	{ "([B],I,d16)", 6, 1, 2, { FULL(1, 2), 4 }, { 16, 16, 17, 17, 17, 17, 17, 19 }, 12, 14, 13, 13 },
	{ "([B],I,d32)", 6, 1, 3, { FULL(1, 3), 0, 4 }, { 16, 16, 17, 17, 17, 17, 17, 19 }, 12, 14, 13, 13 },
	{ "([d16,B],I)", 6, 1, 2, { FULL(2, 1), 4 }, { 16, 16, 17, 17, 17, 17, 17, 19 }, 12, 14, 13, 13 },
	{ "([d16,B],I,d16)", 6, 1, 3, { FULL(2, 2), 4, 4 }, { 18, 18, 19, 19, 19, 19, 19, 21 }, 14, 16, 15, 15 },
	{ "([d16,B],I,d32)", 6, 1, 4, { FULL(2, 3), 4, 0, 4 }, { 18, 18, 19, 19, 19, 19, 19, 21 }, 14, 16, 15, 15 },
	{ "([d32,B],I)", 6, 1, 3, { FULL(3, 1), 0, 4 }, { 20, 20, 21, 21, 21, 21, 21, 23 }, 16, 18, 17, 17 },
	{ "([d32,B],I,d16)", 6, 1, 4, { FULL(3, 2), 0, 4, 4 }, { 22, 22, 23, 23, 23, 23, 23, 25 }, 18, 20, 19, 19 },
	{ "([d32,B],I,d32)", 6, 1, 5, { FULL(3, 3), 0, 4, 0, 4 }, { 22, 22, 23, 23, 23, 23, 23, 25 }, 18, 20, 19, 19 },
};
// The second half of the table's destinations: each is what Rn takes there, and a source adds its own `add`
static const struct { const char* name; int mode, reg, words; uint16_t word[5]; int clocks; } far[] = {
	{ "(d8,An,Xn)", 6, 2, 1, { 0x0800 }, 7 }, { "(B)", 6, 2, 1, { FULL(1, 0) }, 8 }, { "(d16,B)", 6, 2, 2, { FULL(2, 0), 4 }, 10 }, { "(d32,B)", 6, 2, 3, { FULL(3, 0), 0, 4 }, 14 },
	{ "([B],I)", 6, 2, 1, { FULL(1, 1) }, 12 }, { "([B],I,d16)", 6, 2, 2, { FULL(1, 2), 4 }, 14 }, { "([B],I,d32)", 6, 2, 3, { FULL(1, 3), 0, 4 }, 15 },
	{ "([d16,B],I)", 6, 2, 2, { FULL(2, 1), 4 }, 14 }, { "([d16,B],I,d16)", 6, 2, 3, { FULL(2, 2), 4, 4 }, 16 }, { "([d16,B],I,d32)", 6, 2, 4, { FULL(2, 3), 4, 0, 4 }, 17 },
	{ "([d32,B],I)", 6, 2, 3, { FULL(3, 1), 0, 4 }, 18 }, { "([d32,B],I,d16)", 6, 2, 4, { FULL(3, 2), 0, 4, 4 }, 20 },
};

int main(void) {
	m20_lists();
	char name[80];
	// 8.2.6, MOVE
	static const struct { const char* name; int mode, reg, words; uint16_t word[2]; } near[8] = { { "An", 1, 2, 0, { 0 } }, { "Dn", 0, 2, 0, { 0 } }, { "(An)", 2, 2, 0, { 0 } }, { "(An)+", 3, 2, 0, { 0 } },
		{ "-(An)", 4, 2, 0, { 0 } }, { "(d16,An)", 5, 2, 1, { 4 } }, { "xxx.W", 7, 0, 1, { 0x2400 } }, { "xxx.L", 7, 1, 2, { 0, 0x2400 } } };
	static const int word[8] = { 4, 4, 6, 6, 7, 7, 6, 8 }, whole[8] = { 6, 6, 8, 8, 9, 9, 8, 10 };
	for (unsigned s = 0; s < sizeof(modes) / sizeof(modes[0]) + 2; s++) {
		unsigned const known = sizeof(modes) / sizeof(modes[0]);
		static const struct Mode immediate[2] = { { "#.W", 7, 4, 1, { 1 }, { 0 }, 0, 2, 0, -1 }, { "#.L", 7, 4, 2, { 0, 1 }, { 0 }, 2, 4, 0, -1 } };
		struct Mode const* const m = s < known ? &modes[s] : &immediate[s - known];
		int const* const clocks = s < known ? m->source : s == known ? word : whole;
		uint16_t const size = s == known ? 0x3000 : 0x2000;
		for (int d = 0; d < 8 + (int) (sizeof(far) / sizeof(far[0])); d++) {
			uint16_t w[12];
			int n = 1;
			for (int i = 0; i < m->words; i++) w[n++] = m->word[i];
			int const dm = d < 8 ? near[d].mode : far[d - 8].mode, dr = d < 8 ? near[d].reg : far[d - 8].reg, dn = d < 8 ? near[d].words : far[d - 8].words;
			for (int i = 0; i < dn; i++) w[n++] = d < 8 ? near[d].word[i] : far[d - 8].word[i];
			w[0] = (uint16_t) (size | dr << 9 | dm << 6 | m->mode << 3 | m->reg);
			snprintf(name, sizeof(name), "MOVE %s,%s", m->name, d < 8 ? near[d].name : far[d - 8].name);
			check(name, w, n, d < 8 ? clocks[d] : far[d - 8].clocks + m->add);
		}
	}
	// What adds an operand's time to its own: 8.2.1 with ADD <ea>,Dn (2), ADD Dn,<ea> (4) and NEG; 8.2.3 with LEA (2), CLR (4), PEA (5); 8.2.5 with JMP (4) and JSR (5)
	for (unsigned s = 0; s < sizeof(modes) / sizeof(modes[0]); s++) {
		const struct Mode* m = &modes[s];
		uint16_t w[6];
		int n = 1;
		for (int i = 0; i < m->words; i++) w[n++] = m->word[i];
		uint16_t const ea = (uint16_t) (m->mode << 3 | m->reg);
#define ONE(what, op, clocks) (w[0] = (uint16_t) ((op) | ea), snprintf(name, sizeof(name), what " %s", m->name), check(name, w, n, clocks))
		ONE("ADD.L ,Dn", 0xD680, 2 + m->fetch);
		ONE("CMPA.L ,An", 0xB7C0, 4 + m->fetch);
		ONE("TST.L", 0x4A80, 2 + m->fetch);
		ONE("MULU.W", 0xC6C0, 27 + m->fetch);
		ONE("CHK.W ,Dn", 0x4180, 8 + m->fetch);  // (D0 = 0, never above the bound)
		bool const relative = m->mode == 7 && m->reg >= 2;
		if (m->mode && !relative) {
			ONE("ADD.L Dn,", 0xD780, 4 + m->fetch);
			ONE("NEG.L", 0x4480, 4 + m->fetch);
			ONE("ADDQ.L #,", 0x5280, 4 + m->fetch);
			ONE("BSET Dn,", 0x03C0, 4 + m->fetch);
			ONE("LSR.W", 0xE2C0, 5 + m->fetch);
			ONE("ASL.W", 0xE1C0, 6 + m->fetch);
			ONE("ROL.W", 0xE7C0, 7 + m->fetch);
			ONE("ROXL.W", 0xE5C0, 5 + m->fetch);
			ONE("CLR.L", 0x4280, 4 + m->calculate);
			ONE("ST", 0x50C0, 6 + m->calculate);
			ONE("TAS", 0x4AC0, 12 + m->calculate);
			ONE("MOVE SR,", 0x40C0, 5 + m->calculate);
		}
		if (m->jump >= 0) {
			ONE("LEA", 0x47C0, 2 + m->calculate);
			ONE("PEA", 0x4840, 5 + m->calculate);
			ONE("JMP", 0x4EC0, 4 + m->jump);
			ONE("JSR", 0x4E80, 5 + m->jump);
		}
	}
	// 8.2.2, fetched after an immediate, with ADDI (2 to a register, 4 to memory) and CMPI
	static const struct { const char* name; uint16_t ea; int words; uint16_t word[5]; int w, l; } after[] = {
		{ "Dn", 1, 0, { 0 }, 2, 4 }, { "(An)", 0x11, 0, { 0 }, 4, 4 }, { "(An)+", 0x19, 0, { 0 }, 6, 8 }, { "-(An)", 0x21, 0, { 0 }, 5, 7 }, { "(bd,An)", 0x29, 1, { 4 }, 5, 7 }, { "xxx.W", 0x38, 1, { 0x2000 }, 5, 7 },
		{ "xxx.L", 0x39, 2, { 0, 0x2000 }, 6, 8 }, { "(d8,An,Xn)", 0x31, 1, { 0x0800 }, 9, 11 }, { "(B)", 0x31, 1, { FULL(1, 0) }, 9, 11 }, { "(d16,B)", 0x31, 2, { FULL(2, 0), 4 }, 11, 13 },
		{ "(d32,B)", 0x31, 3, { FULL(3, 0), 0, 4 }, 15, 17 }, { "([B],I)", 0x31, 1, { FULL(1, 1) }, 14, 16 }, { "([B],I,d16)", 0x31, 2, { FULL(1, 2), 4 }, 16, 18 }, { "([B],I,d32)", 0x31, 3, { FULL(1, 3), 0, 4 }, 16, 18 },
		{ "([d16,B],I)", 0x31, 2, { FULL(2, 1), 4 }, 16, 18 }, { "([d16,B],I,d16)", 0x31, 3, { FULL(2, 2), 4, 4 }, 18, 20 }, { "([d32,B],I)", 0x31, 3, { FULL(3, 1), 0, 4 }, 20, 22 },
		{ "([d32,B],I,d16)", 0x31, 4, { FULL(3, 2), 0, 4, 4 }, 22, 24 }, { "([d32,B],I,d32)", 0x31, 5, { FULL(3, 3), 0, 4, 0, 4 }, 22, 24 } };
	for (unsigned s = 0; s < sizeof(after) / sizeof(after[0]); s++) {
		for (int size = 0; size < 2; size++) {
			uint16_t w[8] = { (uint16_t) ((size ? 0x0680 : 0x0640) | after[s].ea), (uint16_t) !size, 1 };
			int n = 2 + size;
			for (int i = 0; i < after[s].words; i++) w[n++] = after[s].word[i];
			snprintf(name, sizeof(name), "ADDI.%c #,%s", size ? 'L' : 'W', after[s].name);
			check(name, w, n, (s ? 4 : 2) + (size ? after[s].l : after[s].w));
			w[0] ^= 0x0A00;
			snprintf(name, sizeof(name), "CMPI.%c #,%s", size ? 'L' : 'W', after[s].name);
			check(name, w, n, 2 + (size ? after[s].l : after[s].w));
		}
	}
	// 8.2.4, calculated after a word: MOVEM (8 + 4n, 4 + 3n), MOVES (7, 5), CAS (15, 12), bit fields
	static const struct { const char* name; uint16_t ea; int words; uint16_t word[5]; int clocks; } then[] = {
		{ "(An)", 0x11, 0, { 0 }, 2 }, { "(bd,An)", 0x29, 1, { 4 }, 4 }, { "xxx.W", 0x38, 1, { 0x2000 }, 4 }, { "xxx.L", 0x39, 2, { 0, 0x2000 }, 4 }, { "(d8,An,Xn)", 0x31, 1, { 0x0800 }, 6 },
		{ "(B)", 0x31, 1, { FULL(1, 0) }, 8 }, { "(d16,B)", 0x31, 2, { FULL(2, 0), 4 }, 10 }, { "(d32,B)", 0x31, 3, { FULL(3, 0), 0, 4 }, 14 }, { "([B],I)", 0x31, 1, { FULL(1, 1) }, 13 },
		{ "([B],I,d16)", 0x31, 2, { FULL(1, 2), 4 }, 15 }, { "([d16,B],I)", 0x31, 2, { FULL(2, 1), 4 }, 15 }, { "([d32,B],I,d32)", 0x31, 5, { FULL(3, 3), 0, 4, 0, 4 }, 21 } };
	static const struct { const char* name; uint16_t op, word; int clocks; } uses[] = {
		{ "MOVEM.L ,3 registers", 0x4CC0, 0x0070, 8 + 4 * 3 }, { "MOVEM.L 3 registers,", 0x48C0, 0x0070, 4 + 3 * 3 }, { "MOVES.L ,Dn", 0x0E80, 0x4000, 7 }, { "MOVES.L Dn,", 0x0E80, 0x4800, 5 },
		{ "CAS.L, the same", 0x0EC0, 0x0147, 15 }, { "CAS.L, another", 0x0EC0, 0x0141, 12 }, { "BFTST", 0xE8C0, 0x0008, 11 }, { "BFCHG", 0xEAC0, 0x0008, 16 }, { "BFEXTU", 0xE9C0, 0x4008, 13 }, { "BFEXTS", 0xEBC0, 0x4008, 13 },
		{ "BFINS", 0xEFC0, 0x4008, 14 }, { "BFFFO", 0xEDC0, 0x4008, 24 }, { "BFTST, 5 bytes", 0xE8C0, 0x0100, 15 }, { "BFSET, 5 bytes", 0xEEC0, 0x0100, 24 }, { "BFEXTU, 5 bytes", 0xE9C0, 0x4100, 18 },
		{ "BFINS, 5 bytes", 0xEFC0, 0x4100, 20 }, { "BFFFO, 5 bytes", 0xEDC0, 0x4100, 32 } };
	for (unsigned s = 0; s < sizeof(then) / sizeof(then[0]); s++) {
		for (unsigned u = 0; u < sizeof(uses) / sizeof(uses[0]); u++) {
			uint16_t w[8] = { (uint16_t) (uses[u].op | then[s].ea), uses[u].word };
			int n = 2;
			for (int i = 0; i < then[s].words; i++) w[n++] = then[s].word[i];
			snprintf(name, sizeof(name), "%s %s", uses[u].name, then[s].name);
			check(name, w, n, uses[u].clocks + then[s].clocks);
		}
	}
	// The rest: 8.2.7 to 8.2.18
	CHECK("EXG", 2, 0xC342); CHECK("MOVEC Cr,Rn", 6, 0x4E7A, 0x0801); CHECK("MOVEC Rn,Cr", 12, 0x4E7B, 0x0801); CHECK("MOVE SR,Dn", 4, 0x40C1); CHECK("MOVE Dn,CCR", 4, 0x44C1);
	CHECK("MOVE Dn,SR", 8, 0x46FC - 0x3C + 1); CHECK("MOVEP.W Dn,", 11, 0x0389, 0); CHECK("MOVEP.L Dn,", 17, 0x03C9, 0); CHECK("MOVEP.W ,Dn", 12, 0x0309, 0); CHECK("MOVEP.L ,Dn", 18, 0x0349, 0);
	CHECK("MOVE USP", 2, 0x4E61); CHECK("SWAP", 4, 0x4841);
	CHECK("ADDA.L", 2, 0xD3C1); CHECK("CMPA.L", 4, 0xB3C1); CHECK("CMP2.L (An)", 18 + 4, 0x04D1, 0x1000); CHECK("MULS.L Dn", 43 + 2, 0x4C01, 0x2800); CHECK("DIVU.W Dn", 44, 0x86C1); CHECK("DIVS.W Dn", 56, 0x87C1);
	CHECK("DIVU.L Dn", 78 + 2, 0x4C41, 0x3003); CHECK("DIVS.L Dn", 90 + 2, 0x4C41, 0x3803); CHECK("MOVEQ", 2, 0x7001); CHECK("ADDQ Dn", 2, 0x5281); CHECK("ADDQ An", 2, 0x5289);
	CHECK("ABCD Dn", 4, 0xC302); CHECK("ABCD -(An)", 16, 0xC30A); CHECK("SBCD Dn", 4, 0x8302); CHECK("SBCD -(An)", 16, 0x830A); CHECK("ADDX.L Dn", 2, 0xD382); CHECK("ADDX.L -(An)", 12, 0xD38A);
	CHECK("SUBX.L Dn", 2, 0x9382); CHECK("SUBX.L -(An)", 12, 0x938A); CHECK("CMPM.L", 9, 0xB38A); CHECK("PACK Dn", 6, 0x8342, 0); CHECK("UNPK Dn", 8, 0x8382, 0);
	CHECK("CLR Dn", 2, 0x4281); CHECK("NEG Dn", 2, 0x4481); CHECK("NEGX Dn", 2, 0x4081); CHECK("NOT Dn", 2, 0x4681); CHECK("EXT.W", 4, 0x4881); CHECK("EXTB.L", 4, 0x49C1); CHECK("NBCD Dn", 6, 0x4801); CHECK("ST Dn", 4, 0x50C1); CHECK("TAS Dn", 4, 0x4AC1);
	CHECK("LSL #", 4, 0xE389); CHECK("LSR #", 4, 0xE289); CHECK("LSL Dn", 6, 0xE3A9); CHECK("LSR Dn", 6, 0xE2A9); CHECK("ASL #", 8, 0xE381); CHECK("ASR #", 6, 0xE281); CHECK("ROL #", 8, 0xE399); CHECK("ROR #", 8, 0xE299); CHECK("ROXL #", 12, 0xE391); CHECK("ROXR #", 12, 0xE291);
	CHECK("BTST #,Dn", 4, 0x0801, 1); CHECK("BTST Dn,Dn", 4, 0x0301); CHECK("BSET #,Dn", 4, 0x08C1, 1); CHECK("BSET Dn,Dn", 4, 0x03C1); CHECK("BTST #,(An)", 4 + 4, 0x0811, 1); CHECK("BSET #,(An)", 4 + 4, 0x08D1, 1); CHECK("BCLR #,(d16,An)", 4 + 5, 0x08A9, 1, 4);
	CHECK("BFTST Dn", 6, 0xE8C1, 8); CHECK("BFCHG Dn", 12, 0xEAC1, 8); CHECK("BFEXTU Dn", 8, 0xE9C1, 0x4008); CHECK("BFINS Dn", 10, 0xEFC1, 0x4008); CHECK("BFFFO Dn", 18, 0xEDC1, 0x4008);
	CHECK("BRA.B", 6, 0x6010); CHECK("BRA.W", 6, 0x6000, 0x10); CHECK("BRA.L", 6, 0x60FF, 0, 0x10); CHECK("BNE.B taken", 6, 0x6610); CHECK("BEQ.B not taken", 4, 0x6710); CHECK("BEQ.W not taken", 6, 0x6700, 0x10); CHECK("BEQ.L not taken", 6, 0x67FF, 0, 0x10);
	CHECK("DBF", 6, 0x51CF, 0x10); CHECK("DBF, the last", 10, 0x51C8, 0x10); CHECK("DBNE, true", 6, 0x56CF, 0x10);
	CHECK("ANDI #,SR", 12, 0x027C, 0x2700); CHECK("ORI #,CCR", 12, 0x003C, 0); CHECK("BSR.B", 7, 0x6110); CHECK("BSR.W", 7, 0x6100, 0x10); CHECK("CHK2.L (An)", 18 + 4, 0x04D1, 0x1000);
	CHECK("LINK.W", 5, 0x4E51, 0xFFF0); CHECK("LINK.L", 6, 0x4809, 0xFFFF, 0xFFF0); CHECK("NOP", 2, 0x4E71); CHECK("RTD", 10, 0x4E74, 4); CHECK("RTR", 14, 0x4E77); CHECK("RTS", 10, 0x4E75); CHECK("UNLK", 6, 0x4E59);
	CHECK("STOP", 8, 0x4E72, 0x2700); CHECK("TRAP", 20, 0x4E41); CHECK("ILLEGAL", 20, 0x4AFC); CHECK("line A", 20, 0xA000); CHECK("line F", 20, 0xF000); CHECK("TRAPNE", 25, 0x56FC); CHECK("TRAPF", 4, 0x51FC); CHECK("TRAPF.W", 6, 0x51FA, 0); CHECK("TRAPF.L", 8, 0x51FB, 0, 0);
	CHECK("TRAPV", 4, 0x4E76); CHECK("RESET", 518, 0x4E70);
	printf("%d tried, %d not the manual's\n", tried, wrong);
	return wrong != 0;
}
