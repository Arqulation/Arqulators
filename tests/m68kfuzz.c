/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// m68kfuzz seed instructions: the 68000 (cpu/m68k) run on random memory (m68kbus.h), printing its
// registers and a hash of everything it did: every read, write and clock. ctest checks the last line
// of a run (tests/CMakeLists.txt), so a change to the core that wasn't meant to change what it does
// shows; arqGEN's tools/ref/m68kref.cpp is ares's 68000 doing the same, to compare with.
// TRACE=from prints every instruction from that one on.
//
// m68kfuzz table: the decode table as "opcode handler a b" lines, which tools/m68kfast.py makes
// m68k-fast.inc from.
#include "m68k.h"
#include "m68kbus.h"

#include <string.h>

static struct M68000 cpu;
#define m68k cpu
#define M68K_IDLE(clocks) fuzzStep(0, clocks)
#define M68K_WAIT(clocks) fuzzStep(1, clocks)
#define M68K_READ(upper, lower, address, data) fuzzRead((upper), (lower), (address))
#define M68K_WRITE(upper, lower, address, data) fuzzWrite((upper), (lower), (address), (data))
#define M68K_LOCKABLE true
#include "m68k.inc"

static void print(uint64_t n) {
	printf("%llu pc=%08x sr=%04x sp=%08x irc=%04x ir=%04x stop=%d", (unsigned long long) n, cpu.r.pc, m_readSR(), cpu.r.sp, cpu.r.irc, cpu.r.ir, cpu.r.stop);
	for (int i = 0; i < 8; ++i) {
		printf(" d%d=%08x", i, cpu.r.d[i]);
	}
	for (int i = 0; i < 8; ++i) {
		printf(" a%d=%08x", i, cpu.r.a[i]);
	}
	printf(" clock=%llu hash=%016llx\n", (unsigned long long) fuzzClock, (unsigned long long) fuzzHash);
}

int main(int argc, char** argv) {
	if (argc == 2 && !strcmp(argv[1], "table")) {
		m68kPower();
		for (unsigned opcode = 0; opcode < 65536; ++opcode) {
			if (m68kOps[opcode].handler) {
				printf("%u %u %u %u\n", opcode, m68kOps[opcode].handler, m68kOps[opcode].a, m68kOps[opcode].b);
			}
		}
		return 0;
	}
	if (argc != 3) {
		return 2;
	}
	uint64_t seed = strtoull(argv[1], NULL, 10), count = strtoull(argv[2], NULL, 10);
	uint64_t trace = getenv("TRACE") ? strtoull(getenv("TRACE"), NULL, 10) : ~0ull;
	fuzzSeed(seed);
	m68kPower();
	for (uint64_t n = 0; n < count; ++n) {
		uint32_t r = fuzzNext();
		// Somewhere else every so often, and an interrupt above the mask now and then.
		if ((r >> 20) % 40 == 0) {
			// A fresh status too (any mode and mask), and now and then fresh memory, so the run doesn't settle.
			cpu.r.stop = false;
			m_writeSR(fuzzNext());
			if (fuzzNext() % 64 == 0) {
				for (int i = 0; i < 32768; ++i) {
					fuzzRam[i] = (uint16_t) fuzzNext();
				}
			}
			cpu.r.pc = fuzzNext() & ~1u;
			m_prefetch();
			m_prefetch();
		}
		if (r % 53 == 0) {
			uint32_t level = 1 + (r >> 8) % 7;
			if (level > cpu.r.i) {
				m68kInterrupt(Vector_Level1 + level - 1, level);
			}
		}
		m68kInstruction();
		if (n >= trace || (n + 1) % 100000 == 0) {
			print(n);
		}
	}
	print(count);
	return 0;
}
