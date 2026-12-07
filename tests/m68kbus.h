/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The machine tests/m68kfuzz.c and arqGEN's tools/ref/m68kref.cpp both run a 68000 in: 64 KiB of RAM
// filled from a seed and mirrored through the address space. Every access and clock goes into one hash.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint16_t fuzzRam[32768];
static uint64_t fuzzHash = 14695981039346656037ull, fuzzRandom, fuzzClock;

static inline void fuzzMix(uint64_t value) {
	fuzzHash = (fuzzHash ^ value) * 1099511628211ull;
}

static inline uint32_t fuzzNext(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static inline void fuzzSeed(uint64_t seed) {
	fuzzRandom = seed;
	for (int i = 0; i < 32768; ++i) {
		fuzzRam[i] = (uint16_t) fuzzNext();
	}
}

static inline void fuzzStep(int kind, uint32_t clocks) {
	fuzzClock += clocks;
	fuzzMix((uint64_t) (1 + kind) << 40 | clocks);
}

static inline uint16_t fuzzRead(int upper, int lower, uint32_t address) {
	fuzzMix(0x300000000000ull | (uint64_t) upper << 33 | (uint64_t) lower << 32 | address);
	return fuzzRam[address >> 1 & 32767];
}

static inline void fuzzWrite(int upper, int lower, uint32_t address, uint16_t data) {
	fuzzMix(0x400000000000ull | (uint64_t) data << 24 | (uint64_t) upper << 41 | (uint64_t) lower << 40 | address);
	uint16_t* word = &fuzzRam[address >> 1 & 32767];
	if (upper) *word = (uint16_t) ((*word & 0x00ff) | (data & 0xff00));
	if (lower) *word = (uint16_t) ((*word & 0xff00) | (data & 0x00ff));
}
