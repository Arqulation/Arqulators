/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// necfuzz [seed] [instructions]: the V25 (cpu/nec, from MAME) beside the V30MZ (cpu/v30, from ares, and checked against NEC's
// manual and tests that pass on the chip), one random instruction at a time, from the same random registers, flags and memory.
// Both must leave the same registers, the same flags where NEC defines them, and have written the same bytes. Only what the two
// chips share is drawn: not the V25's own instructions (0F, 63-65, F1), nor I/O, HLT, POLL and the coprocessor's.
#include "nec.h"
#include "v30.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t memory[1 << 20];
static struct Write { uint32_t at; uint8_t data; } writes[2][256];
static unsigned count[2];
static unsigned who;

static uint8_t get(uint32_t at) {
	at &= 0xFFFFF;
	for (unsigned i = count[who]; i-- > 0;) {
		if (writes[who][i].at == at) {
			return writes[who][i].data;
		}
	}
	return memory[at];
}

static void put(uint32_t at, uint8_t data) {
	at &= 0xFFFFF;
	unsigned i = 0;
	while (i < count[who] && writes[who][i].at != at) {
		i++;
	}
	if (i < 256) {
		writes[who][i] = (struct Write) { at, data };
		count[who] += i == count[who];
	}
}

static struct V30 v30_;
#define v30 v30_
#define V30_STEP(clocks) ((void) (clocks))
#define V30_WIDTH(address) ((void) (address), 2u)
#define V30_SPEED(address) ((void) (address), 1u)
#define V30_READ(address) get(address)
#define V30_WRITE(address, data) put((address), (uint8_t) (data))
#define V30_IOWIDTH(port) ((void) (port), 2u)
#define V30_IOSPEED(port) ((void) (port), 1u)
#define V30_IN(port) ((void) (port), (u8) 0xFF)
#define V30_OUT(port, data) ((void) (port), (void) (data))
#include "v30.inc"
#undef v30

static struct Nec v25;
#define nec v25
#define NEC_READ(a) get(a)
#define NEC_WRITE(a, data) put((a), (data))
#include "nec.inc"
#undef nec

static uint64_t state;

static uint32_t draw(void) {
	state ^= state << 13, state ^= state >> 7, state ^= state << 17;
	return (uint32_t) (state >> 16);
}

enum { CY = 1, P = 4, AC = 0x10, Z = 0x40, S = 0x80, V = 0x800, ALL = CY | P | AC | Z | S | V, KEPT = 0x700 };

// The flags of an instruction that NEC doesn't define
static unsigned open_(const uint8_t* code) {
	unsigned const op = code[0], how = code[1] >> 3 & 7;
	if ((op & 0xC4) == 0 || (op & 0xC6) == 4 || (op >= 0x80 && op < 0x84)) {  // OR, AND and XOR
		unsigned const which = op < 0x40 ? op >> 3 : how;
		return which == 1 || which == 4 || which == 6 ? AC : 0;
	}
	switch (op) {
	case 0x27: case 0x2F: return V;
	case 0x37: case 0x3F: return P | Z | S | V;
	case 0x69: case 0x6B: return P | AC | Z | S;
	case 0x84: case 0x85: case 0xA8: case 0xA9: return AC;
	case 0xD4: case 0xD5: return CY | AC | V;
	case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
		return (how >= 4 ? AC : 0) | (op == 0xD0 || op == 0xD1 ? 0 : V);
	}
	case 0xF6: case 0xF7: return how < 2 ? AC : how == 4 || how == 5 ? P | AC | Z | S : how >= 6 ? ALL : 0;
	default: return 0;
	}
}

static bool shared(const uint8_t* code) {
	unsigned const op = code[0], m = code[1], how = m >> 3 & 7;
	switch (op) {
	case 0x0F: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67: case 0x6C: case 0x6D: case 0x6E: case 0x6F: case 0x9B: case 0xD6:
	case 0xE4: case 0xE5: case 0xE6: case 0xE7: case 0xEC: case 0xED: case 0xEE: case 0xEF: case 0xF0: case 0xF1: case 0xF4:
	case 0x54: return false;  // (which SP a PUSH SP leaves)
	case 0x26: case 0x2E: case 0x36: case 0x3E: case 0xF2: case 0xF3: return false;  // (put before others below)
	case 0x62: case 0xC4: case 0xC5: case 0x8D: return m < 0xC0;
	case 0x8C: return how < 4;
	case 0x8E: return how < 4 && how != 1;
	case 0x8F: case 0xC6: case 0xC7: return how == 0;
	case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: return how != 6;
	case 0xC8: return (code[3] & 31) == code[3];
	case 0xD4: case 0xD5: return m == 10;
	case 0xF6: case 0xF7: return how != 1;
	case 0xFE: return how < 2;
	case 0xFF: return how < 7 && !((how == 3 || how == 5) && m >= 0xC0);
	default: return op < 0xD8 || op >= 0xE0;
	}
}

static bool string(unsigned op) {
	return op >= 0xA4 && op < 0xB0 && op != 0xA8 && op != 0xA9;
}

int main(int argc, char** argv) {
	state = argc > 1 ? strtoull(argv[1], NULL, 0) : 1;
	state = state * 0x9E3779B97F4A7C15 | 1;
	long const total = argc > 2 ? atol(argv[2]) : 1000000;
	long failures = 0, ran = 0, each[256] = { 0 };
	for (size_t i = 0; i < sizeof(memory); i++) {
		memory[i] = (uint8_t) draw();
	}
	while (ran < total) {
		uint16_t r[8], s[4];
		for (unsigned i = 0; i < 8; i++) {
			r[i] = (uint16_t) (draw() & (draw() & 3 ? 0xFFFF : 0xFF));
		}
		for (unsigned i = 0; i < 4; i++) {
			s[i] = (uint16_t) (draw() % 0xE000 + 0x100);
		}
		r[4] = (uint16_t) (0x400 + draw() % 0xF000), r[6] = (uint16_t) (0x400 + draw() % 0xF000), r[7] = (uint16_t) (0x400 + draw() % 0xF000);  // (away from the ends)
		uint16_t const pc = (uint16_t) (0x100 + draw() % 0xFD00), psw = (uint16_t) (draw() & (ALL | 0x600));
		uint32_t const at = ((uint32_t) s[1] << 4) + pc;
		uint8_t code[12];
		unsigned length = 0;
		unsigned const style = draw() & 15;
		static const uint8_t prefixes[4] = { 0x26, 0x2E, 0x36, 0x3E };
		uint8_t* const rest = code + (style < 3);
		if (style < 3) {
			code[length++] = style ? prefixes[draw() & 3] : draw() & 1 ? 0xF3 : 0xF2;
		}
		for (unsigned i = length; i < sizeof(code); i++) {
			code[i] = (uint8_t) draw();
		}
		if (rest[0] == 0xD4 || rest[0] == 0xD5) {
			rest[1] = 10;
		}
		if ((rest[0] == 0xC0 || rest[0] == 0xC1)) {
			rest[2] &= 31;
			rest[1] |= 0xC0;  // (so that the count is there)
		}
		if (rest[0] == 0xD2 || rest[0] == 0xD3) {
			r[1] &= 0xFF1F;
		}
		if (rest[0] == 0xC8) {
			rest[3] &= 7;
		}
		if ((rest[0] == 0xC0 || rest[0] == 0xC1) && !rest[2]) {
			rest[2] = 1;  // (a count of 0 changes the V30MZ's flags)
		}
		if ((rest[0] == 0xD2 || rest[0] == 0xD3) && !(r[1] & 0xFF)) {
			r[1]++;
		}
		unsigned const al = r[0] & 0xFF;
		if ((rest[0] == 0xFF && rest[1] == 0xD4) || ((rest[0] == 0x27 || rest[0] == 0x2F) && ((al >= 0x9A && al < 0xA6) || al < 6)) || (rest[0] == 0xC8 && r[5] < 16)) {
			continue;  // (a call to where SP points, decimal adjustments of what isn't decimal, on which the two differ, and frames across the segment's end)
		}
		if (!shared(rest) || (!style && !string(rest[0]))) {
			continue;
		}
		if (!style) {
			r[1] &= 31;
		}
		for (unsigned i = 0; i < sizeof(code); i++) {
			memory[(at + i) & 0xFFFFF] = code[i];
		}

		who = 0, count[0] = 0;
		v30Power();
		memcpy(v30_.r, r, sizeof(r));
		memcpy(v30_.s, s, sizeof(s));
		v30_.psw = psw;
		v30_.pc = pc;
		{
			#define v30 v30_
			v30_.pfp = pc, v30_.pfSize = v30_.pfHead = 0;
			do {
				v30Instruction();
			} while (v30_.prefix);
			#undef v30
		}

		who = 1, count[1] = 0;
		necPower();
		v25.ramOn = 0, v25.internal = 0xFFFFFFFF;
		uint16_t* const bank = v25.ram + v25.bank * 16;
		for (unsigned i = 0; i < 8; i++) {
			bank[15 - i] = r[i];
		}
		static const uint8_t segments[4] = { NEC_DS1, NEC_PS, NEC_SS, NEC_DS0 };
		for (unsigned i = 0; i < 4; i++) {
			bank[segments[i]] = s[i];
		}
		#define nec v25
		#define NEC_CF (v25.carry != 0)
		v25.carry = psw & CY, v25.parity = !(psw & P), v25.aux = psw & AC, v25.zero = !(psw & Z), v25.sign = psw & S ? -1 : 0, v25.over = psw & V;
		v25.ie = psw >> 9 & 1, v25.df = psw >> 10 & 1;
		v25.ip = v25.before = pc;
		necUntil = INT64_MAX;
		v25.eo = 0;
		necOp(necFetchOpcode());
		uint16_t const after = necPsw();
		#undef nec
		#undef NEC_CF
		if (v25.eo >= 0xFFFC || (rest[0] >= 0xA0 && rest[0] < 0xA4 && rest[1] == 0xFF && rest[2] == 0xFF)) {
			continue;  // (a word across the segment's end)
		}
		if ((v30_.psw & 0x100) || ((rest[0] == 0x37 || rest[0] == 0x3F) && (uint8_t) (r[0] + 6) < 12)) {
			continue;  // (a trap, which MAME takes an instruction early, and what ADJBA and ADJBS carry into AH, on which sources differ)
		}
		ran++, each[rest[0]]++;

		unsigned const undefined = open_(rest), mask = (ALL | KEPT) & ~undefined;
		bool bad = v30_.pc != v25.ip || ((v30_.psw ^ after) & mask);
		for (unsigned i = 0; i < 8; i++) {
			bad |= v30_.r[i] != bank[15 - i];
		}
		for (unsigned i = 0; i < 4; i++) {
			bad |= v30_.s[i] != bank[segments[i]];
		}
		who = 0;
		for (unsigned i = 0; i < count[1]; i++) {
			uint8_t const theirs = get(writes[1][i].at);
			// (a PSW that was pushed has bits of each chip's own)
			bad |= theirs != writes[1][i].data && !(rest[0] == 0x9C || (rest[0] == 0xF6 && rest[1] >= 0x30) || rest[0] == 0xF7 || rest[0] == 0x62 || (rest[0] >= 0xCC && rest[0] < 0xCF));
		}
		bad |= count[0] != count[1];
		if (bad && failures++ < 40) {
			printf("%02X %02X %02X %02X %02X %02X (cl %02X) psw %04X -> %04X and %04X, pc %04X -> %04X and %04X, %u and %u bytes written\n", code[0], code[1], code[2], code[3], code[4], code[5],
				r[1] & 0xFF, psw, v30_.psw & (ALL | KEPT), after & (ALL | KEPT), pc, v30_.pc, v25.ip, count[0], count[1]);
			for (unsigned i = 0; i < 8; i++) {
				if (v30_.r[i] != bank[15 - i]) {
					printf("  register %u: %04X -> %04X and %04X\n", i, r[i], v30_.r[i], bank[15 - i]);
				}
			}
		}
	}
	unsigned kinds = 0;
	for (unsigned i = 0; i < 256; i++) {
		kinds += each[i] != 0;
	}
	printf("%ld failures, %ld instructions of %u opcodes\n", failures, ran, kinds);
	return failures != 0;
}
