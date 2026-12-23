/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// m68020fuzz seed instructions: the 68EC020 (cpu/m68020) run on 64 KiB of random memory, printing its registers and a hash of
// everything it did: every read, write, fetch and clock. ctest checks the last line of a run (tests/CMakeLists.txt), so a change
// to the core that wasn't meant to change what it does shows. TRACE=from prints every instruction from that one on.
#include "m68020.h"

#include <stdio.h>
#include <stdlib.h>

static struct M68020 cpu_;
static uint8_t fuzzRam[65536];
static uint64_t fuzzHash = 14695981039346656037ull, fuzzRandom, fuzzClock;
static unsigned fuzzLevel;

static void fuzzMix(uint64_t value) { fuzzHash = (fuzzHash ^ value) * 1099511628211ull; }

static uint32_t fuzzNext(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static void fuzzFill(void) {
	for (int i = 0; i < 65536; i++) fuzzRam[i] = (uint8_t) (fuzzNext() >> 8);
}

static void fuzzIdle(unsigned clocks) {
	fuzzClock += clocks;
	fuzzMix(1ull << 40 | clocks);
}

static uint32_t fuzzGet(int size, uint32_t address) {
	uint32_t v = 0;
	for (int i = 0; i < size; i++) v = v << 8 | fuzzRam[(address + (uint32_t) i) & 0xFFFF];
	return v;
}

static uint32_t fuzzRead(int kind, int size, uint32_t address) {
	fuzzClock += kind == 2 ? 0 : 3u + 3u * ((address & 3) + (unsigned) size > 4);
	fuzzMix((uint64_t) kind << 40 | (uint64_t) size << 32 | address);
	return fuzzGet(size, address);
}

static void fuzzWrite(int size, uint32_t address, uint32_t data) {
	fuzzClock += 3u + 3u * ((address & 3) + (unsigned) size > 4);
	fuzzMix(4ull << 40 | (uint64_t) size << 32 | address);
	fuzzMix(data);
	for (int i = 0; i < size; i++) fuzzRam[(address + (uint32_t) i) & 0xFFFF] = (uint8_t) (data >> (size - 1 - i) * 8);
}

static unsigned fuzzVector(unsigned level) {
	fuzzMix(5ull << 40 | level);
	fuzzLevel = 0;
	return fuzzNext() & 1 ? 24 + level : fuzzNext() & 0xFF;
}

#define m68020 cpu_
#define M68020_IDLE(clocks) fuzzIdle((unsigned) (clocks))
#define M68020_READ(size, address) fuzzRead(3, (size), (address))
#define M68020_WRITE(size, address, data) fuzzWrite((size), (address), (data))
#define M68020_FETCH(address) fuzzRead(2, 4, (address))
#define M68020_LEVEL() fuzzLevel
#define M68020_ACKNOWLEDGE(level) fuzzVector(level)
#define M68020_READ_SPACE(size, address, fc) (fuzzMix(6ull << 40 | (fc)), fuzzRead(3, (size), (address)))
#define M68020_WRITE_SPACE(size, address, data, fc) (fuzzMix(7ull << 40 | (fc)), fuzzWrite((size), (address), (data)))
#define M68020_CACHE(bits) fuzzMix(8ull << 40 | (bits))
#define M68020_RESETS() fuzzMix(9ull << 40)
#include "m68020.inc"

static void print(uint64_t n) {
	printf("%llu pc=%08x sr=%04x", (unsigned long long) n, cpu_.pc, m68020Status());
	for (int i = 0; i < 16; i++) printf(" %c%d=%08x", i < 8 ? 'd' : 'a', i & 7, cpu_.r[i]);
	printf(" sp=%08x,%08x,%08x vbr=%08x stop=%d halt=%d clock=%llu hash=%016llx\n", cpu_.sp[0], cpu_.sp[1], cpu_.sp[2], cpu_.vbr, cpu_.stopped, cpu_.halted,
		(unsigned long long) fuzzClock, (unsigned long long) fuzzHash);
}

int main(int argc, char** argv) {
	if (argc != 3) return 2;
	uint64_t const count = strtoull(argv[2], NULL, 10), trace = getenv("TRACE") ? strtoull(getenv("TRACE"), NULL, 10) : ~0ull;
	fuzzRandom = strtoull(argv[1], NULL, 10);
	fuzzFill();
	m68020Power();
	m68020Reset();
	for (uint64_t n = 0; n < count; n++) {
		uint32_t const r = fuzzNext();
		// Somewhere else every so often, in any mode, with fresh registers and now and then fresh memory, so that the run doesn't settle
		if ((r >> 20) % 40 == 0) {
			cpu_.stopped = cpu_.halted = cpu_.faulting = 0;
			m20_setStatus(fuzzNext() & (fuzzNext() % 8 ? 0x371F : 0xF71F));
			if (fuzzNext() % 64 == 0) fuzzFill();
			for (int i = 0; i < 3; i++) cpu_.r[fuzzNext() % 16] = fuzzNext() << (fuzzNext() & 1);
			if (fuzzNext() % 4) cpu_.r[15] &= ~3u;
			m20_jump(fuzzNext() & ~1u);
		}
		if (r % 53 == 0) fuzzLevel = (r >> 8) % 8;
		m68020Instruction();
		if (n >= trace || (n + 1) % 100000 == 0) print(n);
	}
	print(count);
	return 0;
}
