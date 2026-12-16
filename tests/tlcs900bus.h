/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The machine tests/tlcs900fuzz.c runs a TLCS-900/H in (and a C++ copy of it outside the repositories
// ran ares's TLCS-900/H in, to check the port): 1 MiB of RAM, filled from a seed, seen all over the
// 24-bit address space, with buses of both widths and four speeds by address, as the Neo Geo Pocket's
// chip selects can be set. Every access and clock goes into one hash, so two TLCS-900/Hs that differ
// anywhere differ in it.
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t fuzzRam[1 << 20];
static uint64_t fuzzHash = 14695981039346656037ull, fuzzRandom, fuzzClock;

// An instruction that reads or writes memory more than 4 million times is stuck (CPIR with its pointer in
// XBC compares the same byte forever, as BC counts down while XBC counts up), and the driver abandons it:
// it sets fuzzAccesses to 0 and fuzzStuck before each instruction, and fuzzAccesses to 0 again after one
// it abandons (the interrupts and DMA between instructions count too, but never reach the limit).
static jmp_buf fuzzStuck;
static uint32_t fuzzAccesses;

static inline void fuzzCount(void) {
	if (++fuzzAccesses > (1u << 22)) {
		longjmp(fuzzStuck, 1);
	}
}

static inline void fuzzMix(uint64_t value) {
	fuzzHash = (fuzzHash ^ value) * 1099511628211ull;
}

static inline uint32_t fuzzNext(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static inline void fuzzSeed(uint64_t seed) {
	fuzzRandom = seed;
	for (uint32_t i = 0; i < sizeof fuzzRam; ++i) {
		fuzzRam[i] = (uint8_t) fuzzNext();
	}
}

static inline void fuzzStep(uint32_t clocks) {
	fuzzClock += clocks;
	fuzzMix(0x100000000ull | clocks);
}

// Each 64 KiB: odd ones byte-wide, the rest word-wide; each pair of them one of the four wait settings
// of the Neo Geo Pocket's chip selects (2 + 2, 2 + 4, 2 + 2 or 2 + 0 clocks an access).
static inline uint32_t fuzzWidth(uint32_t address) {
	return address >> 16 & 1 ? 1 : 2;
}

static inline uint32_t fuzzSpeed(uint32_t size, uint32_t address) {
	static uint32_t const waits[4] = { 4, 6, 4, 2 };
	uint32_t const wait = waits[address >> 17 & 3];
	if (fuzzWidth(address) == 1) {
		return wait * size;
	}
	if (size == 1) {
		return wait;
	}
	if (size == 2) {
		return wait * (address & 1 ? 2 : 1);
	}
	return wait * (address & 1 ? 3 : 2);
}

// Forms random memory almost never holds, written where the driver jumps: LDAR with a register it takes;
// LDC to or from a control register (the DMA registers among them) in each size; MINC and MDEC by a power
// of two, as Toshiba defines them.
static inline void fuzzPlant(uint32_t address) {
	static const uint8_t modulo[] = { 0x38, 0x39, 0x3a, 0x3c, 0x3d, 0x3e };
	uint8_t code[4];
	uint32_t const r = fuzzNext();
	if (r % 3 == 0) { // LDAR R,PC+dd: F3 13 dd dd 2r/3r
		code[0] = 0xf3;
		code[1] = 0x13;
		code[2] = (uint8_t) (r >> 8);
		code[3] = (uint8_t) ((r >> 16 & 1 ? 0x30 : 0x20) | (r >> 17 & 7));
	} else if (r % 3 == 1) { // LDC cr,r or LDC r,cr: C8+zz+r 2E/2F cr
		code[0] = (uint8_t) (0xc8 + 0x10 * ((r >> 8 & 0xff) % 3) + (r >> 16 & 7));
		code[1] = (uint8_t) (0x2e | (r >> 19 & 1));
		code[2] = (uint8_t) (r >> 20 & 0x3f);
		code[3] = 0;
	} else { // MINCk or MDECk #,r: D8+r op #-k, # a power of two from k to 32768
		uint8_t const op = modulo[(r >> 8 & 0xff) % 6];
		uint32_t const shift = op & 3, power = shift + (r >> 16 & 0xff) % (16 - shift);
		uint32_t const number = (1u << power) - (1u << shift);
		code[0] = (uint8_t) (0xd8 + (r >> 24 & 7));
		code[1] = op;
		code[2] = (uint8_t) number;
		code[3] = (uint8_t) (number >> 8);
	}
	for (uint32_t n = 0; n < 4; ++n) {
		fuzzRam[(address + n) & 0xfffff] = code[n];
	}
}

static inline uint32_t fuzzRead(uint32_t size, uint32_t address) {
	fuzzCount();
	fuzzMix(0x200000000ull | (uint64_t) size << 24 | address);
	uint32_t data = 0;
	for (uint32_t n = 0; n < size; ++n) {
		data |= (uint32_t) fuzzRam[(address + n) & 0xfffff] << 8 * n;
	}
	return data;
}

static inline void fuzzWrite(uint32_t size, uint32_t address, uint32_t data) {
	fuzzCount();
	fuzzMix(0x300000000ull | (uint64_t) size << 24 | address);
	fuzzMix(data);
	for (uint32_t n = 0; n < size; ++n) {
		fuzzRam[(address + n) & 0xfffff] = (uint8_t) (data >> 8 * n);
	}
}
