/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The machine tests/z80fuzz.c and arqGEN's tools/ref/z80ref.cpp both run a Z80 in: 64 KiB of RAM
// filled from a seed, ports that answer from the address and a count, and interrupts asked for by the
// same sequence. Every access and clock goes into one hash, so two Z80s that differ anywhere differ in
// it.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t fuzzRam[65536];
static uint64_t fuzzHash = 14695981039346656037ull, fuzzRandom, fuzzClock, fuzzIo;

static inline void fuzzMix(uint64_t value) {
	fuzzHash = (fuzzHash ^ value) * 1099511628211ull;
}

static inline uint32_t fuzzNext(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static inline void fuzzSeed(uint64_t seed) {
	fuzzRandom = seed;
	for (int i = 0; i < 65536; ++i) {
		fuzzRam[i] = (uint8_t) fuzzNext();
	}
}

static inline void fuzzStep(uint32_t clocks) {
	fuzzClock += clocks;
	fuzzMix(0x100000000ull | clocks);
}

static inline uint8_t fuzzRead(uint16_t address, int fetch) {
	fuzzMix(0x200000000ull | (uint64_t) fetch << 24 | address);
	return fuzzRam[address];
}

static inline void fuzzWrite(uint16_t address, uint8_t data) {
	fuzzMix(0x300000000ull | (uint64_t) data << 16 | address);
	fuzzRam[address] = data;
}

static inline uint8_t fuzzIn(uint16_t address) {
	fuzzMix(0x400000000ull | address);
	return (uint8_t) ((address * 31u) ^ (address >> 8) ^ ++fuzzIo * 7u);
}

static inline void fuzzOut(uint16_t address, uint8_t data) {
	fuzzMix(0x500000000ull | (uint64_t) data << 16 | address);
}
