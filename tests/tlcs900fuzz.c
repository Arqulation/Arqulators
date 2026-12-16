/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// tlcs900fuzz seed instructions: the TLCS-900/H (cpu/tlcs900) run on random memory (tlcs900bus.h),
// printing its registers and a hash of everything it did: every read, write and clock. ctest checks the
// last line of a run (tests/CMakeLists.txt), so a change to the core that wasn't meant to change what it
// does shows. The same run of ares's TLCS-900/H (C++, kept outside the repositories) gave the same
// lines, which is how the port was checked.
// TRACE=from prints every instruction from that one on.
#include "tlcs900.h"
#include "tlcs900bus.h"

static struct Tlcs900 cpu;
#define tlcs cpu
#define TLCS_STEP(clocks) fuzzStep(clocks)
#define TLCS_WIDTH(address) fuzzWidth(address)
#define TLCS_SPEED(size, address) fuzzSpeed((size), (address))
#define TLCS_READ(size, address) fuzzRead((size), (address))
#define TLCS_WRITE(size, address, data) fuzzWrite((size), (address), (data))
#include "tlcs900.inc"

// The registers not printed: the four banks' and the micro DMA channels'.
static uint64_t registersHash(void) {
	uint64_t hash = 14695981039346656037ull;
	for (unsigned n = 0; n < 4; ++n) {
		for (unsigned r = 0; r < 4; ++r) {
			hash = (hash ^ cpu.bank[n][r]) * 1099511628211ull;
		}
	}
	for (unsigned c = 0; c < 3; ++c) {
		for (unsigned n = 0; n < 4; ++n) {
			hash = (hash ^ cpu.dma[c][n]) * 1099511628211ull;
		}
	}
	return hash;
}

static void print(uint64_t n) {
	u32 const* const bank = cpu.bank[cpu.rfp];
	printf("%llu pc=%08x sr=%04x fp=%02x xwa=%08x xbc=%08x xde=%08x xhl=%08x xix=%08x xiy=%08x xiz=%08x "
	       "xsp=%08x intnest=%04x halt=%d pic=%d regs=%016llx clock=%llu hash=%016llx\n", (unsigned long long) n,
	       cpu.pc, tlcsSr(), tlcsFp_(), bank[0], bank[1], bank[2], bank[3], cpu.x[0], cpu.x[1], cpu.x[2], cpu.x[3],
	       cpu.intnest, cpu.halt, cpu.pic, (unsigned long long) registersHash(), (unsigned long long) fuzzClock,
	       (unsigned long long) fuzzHash);
}

// One instruction, or 16 clocks halted (as the Neo Geo Pocket waits; then on, as an interrupt would); a
// stuck one goes somewhere else. Apart from main, so its loop's variables live outside the setjmp.
static __attribute__((noinline)) void fuzzInstruction(void) {
	fuzzAccesses = 0;
	if (setjmp(fuzzStuck)) {
		fuzzAccesses = 0;
		fuzzMix(0x600000000ull);
		tlcsJump(fuzzNext());
	} else if (cpu.halt) {
		fuzzStep(16);
		cpu.halt = 0;
	} else {
		tlcsInstruction();
	}
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	uint64_t seed = strtoull(argv[1], NULL, 10), count = strtoull(argv[2], NULL, 10);
	uint64_t trace = getenv("TRACE") ? strtoull(getenv("TRACE"), NULL, 10) : ~0ull;
	if (getenv("TRACE")) {
		setvbuf(stdout, NULL, _IOLBF, 0); // a trace stopped part way keeps its lines
	}
	fuzzSeed(seed);
	tlcsPower();
	for (uint64_t n = 0; n < count; ++n) {
		uint32_t r = fuzzNext();
		// An interrupt now and then, at a random vector, with the mask a machine would set after it; a
		// transfer of micro DMA as often, on a random channel, with random registers one time in eight.
		if (r % 23 == 0) {
			tlcsInterrupt((u8) (r >> 8));
			cpu.iff = (u8) (r >> 16 & 7);
			cpu.halt = 0;
		} else if (r % 29 == 0) {
			if ((r >> 12 & 7) == 0) {
				cpu.dma[0][r >> 8 & 3] = fuzzNext();
				cpu.dma[1][r >> 8 & 3] = fuzzNext();
				cpu.dma[2][r >> 8 & 3] = fuzzNext();
			}
			tlcsDma(r >> 8 & 3);
		}
		// Somewhere else every so often, so the run doesn't settle into one loop; one time in four with a
		// rare form there.
		if ((r >> 20) % 40 == 0) {
			uint32_t const address = fuzzNext();
			if ((r & 3) == 0) {
				fuzzPlant(address);
			}
			tlcsJump(address);
		}
		fuzzInstruction();
		if (n >= trace || (n + 1) % 100000 == 0) {
			print(n);
		}
	}
	print(count);
	return 0;
}
