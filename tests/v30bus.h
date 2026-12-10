/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The machine tests/v30fuzz.c runs a V30MZ in (and a C++ copy of it outside the repositories ran ares's
// V30MZ in, to check the port): 1 MiB of RAM filled from a seed, buses of both widths and speeds by
// address, ports that answer from the address and a count. Every access and clock goes into one hash,
// so two V30MZs that differ anywhere differ in it.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t fuzzRam[1 << 20];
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
	for (uint32_t i = 0; i < sizeof fuzzRam; ++i) {
		fuzzRam[i] = (uint8_t) fuzzNext();
	}
}

static inline void fuzzStep(uint32_t clocks) {
	fuzzClock += clocks;
	fuzzMix(0x100000000ull | clocks);
}

// Each 64 KiB: odd ones byte-wide, and every other pair a clock slower; the first word-wide and fast.
static inline uint32_t fuzzWidth(uint32_t address) {
	return address >> 16 == 0 ? 2 : address >> 16 & 1 ? 1 : 2;
}

static inline uint32_t fuzzSpeed(uint32_t address) {
	return address >> 16 == 0 ? 1 : 1 + (address >> 17 & 1);
}

static inline uint8_t fuzzRead(uint32_t address) {
	fuzzMix(0x200000000ull | address);
	return fuzzRam[address & 0xfffff];
}

static inline void fuzzWrite(uint32_t address, uint8_t data) {
	fuzzMix(0x300000000ull | (uint64_t) data << 20 | address);
	fuzzRam[address & 0xfffff] = data;
}

// Ports 0xc0-0xff are byte-wide and slow, as the WonderSwan's cartridge ports can be.
static inline uint32_t fuzzIoWidth(uint16_t port) {
	return port >= 0xc0 && port <= 0xff ? 1 : 2;
}

static inline uint32_t fuzzIoSpeed(uint16_t port) {
	return port >= 0xc0 && port <= 0xff ? 2 : 1;
}

static inline uint8_t fuzzIn(uint16_t port) {
	fuzzMix(0x400000000ull | port);
	return (uint8_t) ((port * 31u) ^ (port >> 8) ^ ++fuzzIo * 7u);
}

static inline void fuzzOut(uint16_t port, uint8_t data) {
	fuzzMix(0x500000000ull | (uint64_t) data << 16 | port);
}
