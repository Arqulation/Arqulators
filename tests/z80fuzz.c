/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// z80fuzz seed instructions: the Z80 (cpu/z80) run on random memory (z80bus.h), printing its registers
// and a hash of everything it did: every read, write, port access and clock. ctest checks the last line
// of a run (tests/CMakeLists.txt), so a change to the core that wasn't meant to change what it does
// shows; arqGEN's tools/ref/z80ref.cpp is ares's Z80 doing the same, to compare with.
// TRACE=from prints every instruction from that one on.
#include "z80.h"
#include "z80bus.h"

static struct Z80 cpu;
#define z80 cpu
#define Z80_STEP(clocks) fuzzStep(clocks)
#define Z80_READ(address) fuzzRead((address), 0)
#define Z80_FETCH(address) fuzzRead((address), 1)
#define Z80_WRITE(address, data) fuzzWrite((address), (data))
#define Z80_IN(address) fuzzIn(address)
#define Z80_OUT(address, data) fuzzOut((address), (data))
#include "z80.inc"

static void print(uint64_t n) {
	z80PackFlags();
	printf("%llu pc=%04x sp=%04x af=%04x bc=%04x de=%04x hl=%04x ix=%04x iy=%04x ir=%04x wz=%04x af'=%04x bc'=%04x de'=%04x hl'=%04x "
	       "ei=%d p=%d q=%d halt=%d iff=%d%d im=%d clock=%llu hash=%016llx\n", (unsigned long long) n, cpu.pc, cpu.sp, cpu.af.word, cpu.bc.word,
	       cpu.de.word, cpu.hl.word, cpu.ix.word, cpu.iy.word, cpu.ir.word, cpu.wz.word, cpu.af_.word, cpu.bc_.word, cpu.de_.word, cpu.hl_.word,
	       cpu.ei, cpu.p, cpu.q, cpu.halt, cpu.iff1, cpu.iff2, cpu.im, (unsigned long long) fuzzClock, (unsigned long long) fuzzHash);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	uint64_t seed = strtoull(argv[1], NULL, 10), count = strtoull(argv[2], NULL, 10);
	uint64_t trace = getenv("TRACE") ? strtoull(getenv("TRACE"), NULL, 10) : ~0ull;
	fuzzSeed(seed);
	z80Power(seed & 1 ? MOSFET_CMOS : MOSFET_NMOS);
	for (uint64_t n = 0; n < count; ++n) {
		uint32_t r = fuzzNext();
		if (r % 97 == 0) {
			z80Nmi();
		} else if (r % 13 == 0) {
			z80Irq((u8) (r >> 8));
		}
		// Somewhere else every so often, so the run doesn't settle into one loop.
		if ((r >> 20) % 40 == 0) {
			cpu.pc = (u16) fuzzNext();
		}
		z80Instruction();
		if (n >= trace || (n + 1) % 100000 == 0) {
			print(n);
		}
	}
	print(count);
	return 0;
}
