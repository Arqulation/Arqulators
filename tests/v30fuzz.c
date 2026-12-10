/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// v30fuzz seed instructions: the V30MZ (cpu/v30) run on random memory (v30bus.h), printing its registers
// and a hash of everything it did: every read, write, port access and clock. ctest checks the last line
// of a run (tests/CMakeLists.txt), so a change to the core that wasn't meant to change what it does
// shows. The same run of ares's V30MZ (C++, kept outside the repositories) gave the same lines, which is
// how the port was checked, until the core took the chip's flags and NEC's clocks where they differ from
// ares's (v30.inc lists where); each was checked, instruction by instruction against the port as it was,
// to change nothing else.
// TRACE=from prints every instruction from that one on.
#include "v30.h"
#include "v30bus.h"

static struct V30 cpu;
#define v30 cpu
#define V30_STEP(clocks) fuzzStep(clocks)
#define V30_WIDTH(address) fuzzWidth(address)
#define V30_SPEED(address) fuzzSpeed(address)
#define V30_READ(address) fuzzRead(address)
#define V30_WRITE(address, data) fuzzWrite((address), (data))
#define V30_IOWIDTH(port) fuzzIoWidth(port)
#define V30_IOSPEED(port) fuzzIoSpeed(port)
#define V30_IN(port) fuzzIn(port)
#define V30_OUT(port, data) fuzzOut((port), (data))
#include "v30.inc"

static void print(uint64_t n) {
	printf("%llu aw=%04x cw=%04x dw=%04x bw=%04x sp=%04x bp=%04x ix=%04x iy=%04x ds1=%04x ps=%04x ss=%04x ds0=%04x "
	       "pc=%04x pfp=%04x psw=%04x halt=%d clock=%llu hash=%016llx\n", (unsigned long long) n, cpu.r[0], cpu.r[1],
	       cpu.r[2], cpu.r[3], cpu.r[4], cpu.r[5], cpu.r[6], cpu.r[7], cpu.s[0], cpu.s[1], cpu.s[2], cpu.s[3], cpu.pc,
	       cpu.pfp, v30Psw(), cpu.halt, (unsigned long long) fuzzClock, (unsigned long long) fuzzHash);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	uint64_t seed = strtoull(argv[1], NULL, 10), count = strtoull(argv[2], NULL, 10);
	uint64_t trace = getenv("TRACE") ? strtoull(getenv("TRACE"), NULL, 10) : ~0ull;
	fuzzSeed(seed);
	v30Power();
	for (uint64_t n = 0; n < count; ++n) {
		uint32_t r = fuzzNext();
		// The NMI line held for one instruction now and then; a maskable interrupt asked for more often,
		// as a machine asks: only when the CPU polls for one.
		v30Nmi(r % 97 == 0);
		if (r % 13 == 0 && cpu.poll) {
			v30Irq((u8) (r >> 8));
		}
		// Somewhere else every so often, so the run doesn't settle into one loop.
		if ((r >> 20) % 40 == 0) {
			cpu.pc = (u16) fuzzNext();
			v30Flush_();
		}
		v30Instruction();
		if (n >= trace || (n + 1) % 100000 == 0) {
			print(n);
		}
	}
	print(count);
	return 0;
}
