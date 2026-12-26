/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Programs made at random, run by the V810's instructions and by its recompiler in a small machine made up for this: it
// must end every stretch of time the same to the byte. The machine has what arqPCE's PC-FX, whose jittest does the same,
// doesn't: RAM that isn't at 0 and makes the processor wait, on a bus that takes words in halves; addresses whose top
// five bits aren't looked at; program memories of different speeds; and instructions of its own.
// v810jittest [first seed] [seeds] [stretches]

#include "v810jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAM 0x05000000u
#define ROM 0x07000000u
#define SIZE 0x10000u // each

struct Jit;
struct State {
	struct V810 cpu;
	int32_t timerAt, period;
	uint32_t port, asked;
	uint8_t ram[SIZE];
};
struct Machine {
	struct State s;
	uint8_t rom[SIZE];
	int32_t limit;
	struct Jit* jit;
	unsigned programmed; // stores over what was compiled
};

#if V810JIT_HERE
bool testInit(struct Machine* m);
void testFree(struct Machine* m);
bool testRun(struct Machine* m);
void testStepped(struct Machine* m, uint32_t from);
void testWritten(struct Machine* m, uint32_t address, unsigned size);
void testStateLoaded(struct Machine* m);
const uint8_t* testMap(const struct Machine* m);
#endif

static uint32_t load(struct Machine* m, uint32_t a, unsigned size) {
	uint32_t v = 0;
	a &= 0x07FFFFFF;
	m->s.cpu.clock += size == 4 ? 3 : 1;
	if (a >> 24 == 5 || a >> 24 == 7) {
		memcpy(&v, (a >> 24 == 5 ? m->s.ram : m->rom) + (a & (SIZE - 1)), size);
	} else if (a >> 24 == 2) {
		m->s.cpu.clock += 2;
		v = m->s.port + (uint32_t) m->s.cpu.clock; // the time shows
	}
	return v;
}

static void store(struct Machine* m, uint32_t a, uint32_t v, unsigned size) {
	a &= 0x07FFFFFF;
	m->s.cpu.clock += size == 4 ? 3 : 1;
	if (a >> 24 == 5) {
		a &= SIZE - 1;
		memcpy(m->s.ram + a, &v, size);
#if V810JIT_HERE
		if (m->jit && testMap(m)[a >> V810JIT_PAGE]) {
			m->programmed++;
			testWritten(m, RAM + a, size);
		}
#endif
	} else if (a >> 24 == 2) {
		m->s.port = m->s.port * 31 + v;
		m->s.cpu.level = -1; // the interrupt answered
	}
}

static uint32_t fetch(const struct Machine* m, uint32_t a) {
	uint16_t v = 0;
	a &= 0x07FFFFFF;
	if (a >> 24 == 5 || a >> 24 == 7) {
		memcpy(&v, (a >> 24 == 5 ? m->s.ram : m->rom) + (a & (SIZE - 1)), 2);
	}
	return v;
}

static unsigned miss(uint32_t a) {
	return (a & 0x07FFFFFF) >> 24 == 7 ? 6 : 4;
}

// Two that let interrupts in and keep them out, and one that multiplies halfwords (their times are made up)
static bool more(struct V810* c, uint32_t op, uint32_t low) {
	switch (op >> 10) {
	case 0x16: c->psw &= ~(uint32_t) V810_ID; break;
	case 0x1E: c->psw |= V810_ID; break;
	case 0x3E:
		if (low >> 10 != 0x0C) {
			return false;
		}
		c->r[op >> 5 & 31] = (uint32_t) ((int32_t) (int16_t) c->r[op >> 5 & 31] * (int16_t) c->r[op & 31]);
		c->clock += 9;
		c->pc += 4;
		return true;
	default: return false;
	}
	c->clock += 12;
	c->pc += 2;
	return true;
}

#define V810_NAME(x) cpu##x
#define V810_BUS struct Machine
#define V810_FETCH(m, c, a) fetch(m, a)
#define V810_LD8(m, c, a) load(m, a, 1)
#define V810_LD16(m, c, a) load(m, a, 2)
#define V810_LD32(m, c, a) load(m, a, 4)
#define V810_ST8(m, c, a, v) store(m, a, v, 1)
#define V810_ST16(m, c, a, v) store(m, a, v, 2)
#define V810_ST32(m, c, a, v) store(m, a, v, 4)
#define V810_IN8(m, c, a) load(m, a, 1)
#define V810_IN16(m, c, a) load(m, a, 2)
#define V810_IN32(m, c, a) load(m, a, 4)
#define V810_OUT8(m, c, a, v) store(m, a, v, 1)
#define V810_OUT16(m, c, a, v) store(m, a, v, 2)
#define V810_OUT32(m, c, a, v) store(m, a, v, 4)
#define V810_MISS(m, c, a) miss(a)
#define V810_MORE(m, c, op, low) more(c, op, low)
#include "v810.inc"

#if V810JIT_HERE
static uint32_t slowLoad(struct Machine* m, unsigned kind, uint32_t a) {
	switch (kind) {
	case V810JIT_S8: return (uint32_t) (int32_t) (int8_t) load(m, a, 1);
	case V810JIT_S16: return (uint32_t) (int32_t) (int16_t) load(m, a & ~1u, 2);
	case V810JIT_IN8: return load(m, a, 1);
	case V810JIT_IN16: return load(m, a & ~1u, 2);
	default: return load(m, a & ~3u, 4);
	}
}

static void slowStore(struct Machine* m, unsigned kind, uint32_t a, uint32_t v) {
	switch (kind) {
	case V810JIT_8: case V810JIT_IN8: store(m, a, (uint8_t) v, 1); break;
	case V810JIT_16: case V810JIT_IN16: store(m, a & ~1u, (uint16_t) v, 2); break;
	default: store(m, a & ~3u, v, 4); break;
	}
}

// Programs are looked for at three places. Others that lead to the same memory run without the recompiler
static const uint8_t* source(const struct Machine* m, uint32_t a) {
	return a - RAM < SIZE ? m->s.ram + (a - RAM) : a - ROM < SIZE || a >= 0u - SIZE ? m->rom + (a & (SIZE - 1)) : NULL;
}

#define V810JIT_NAME(x) test##x
#define V810JIT_BUS struct Machine
#define V810JIT_ENV "V810TEST_JIT"
#define V810JIT_CPU(m) (&(m)->s.cpu)
#define V810JIT_SLOT(m) ((m)->jit)
#define V810JIT_LIMIT(m) ((m)->limit)
#define V810JIT_RAM(m) ((m)->s.ram)
#define V810JIT_RAM_AT RAM
#define V810JIT_RAM_SIZE SIZE
#define V810JIT_RAM_WAITS(kind) ((kind) == V810JIT_32 ? 3 : 1)
#define V810JIT_SOURCE(m, a) source(m, a)
#define V810JIT_SPACE(m, a) (source(m, a) ? SIZE - ((a) & (SIZE - 1)) : 0)
#define V810JIT_PC_OF(k) (((k) & 0x0FFFFFFF) >= 0x10000000 - SIZE ? (k) | 0xF0000000 : (k) & 0x0FFFFFFF)
#define V810JIT_MISS(m, a) miss(a)
#define V810JIT_LOAD(m, kind, a) slowLoad(m, kind, a)
#define V810JIT_STORE(m, kind, a, v) slowStore(m, kind, a, v)
#define V810JIT_STEP(m) cpuStep(m, &(m)->s.cpu)
#define V810JIT_WANTED(m) cpuWanted(&(m)->s.cpu)
#define V810JIT_AGAIN(m, from) ((void) (from))
#define V810JIT_WROTE(m, w) ((void) (w))
#include "v810jit.inc"
#endif

static void run(struct Machine* m, int32_t until) {
	struct V810* const c = &m->s.cpu;
	while (c->clock < until) {
		if (m->s.timerAt <= c->clock) {
			m->s.timerAt += m->s.period * ((c->clock - m->s.timerAt) / m->s.period + 1);
			c->level = 3;
			m->s.asked++;
		}
		m->limit = m->s.timerAt < until ? m->s.timerAt : until;
		while (c->clock < m->limit) {
#if V810JIT_HERE
			if (m->jit) {
				if (testRun(m)) {
					continue;
				}
				uint32_t const from = c->pc;
				cpuStep(m, c);
				testStepped(m, from);
			} else
#endif
			{
				cpuStep(m, c);
			}
			if (c->dead || (c->halted && !cpuWanted(c) && c->clock < m->limit)) {
				c->clock = m->limit;
			}
		}
	}
}

// --- Programs ---

#define BLOCKS 64
#define BLOCK 128
#define PROGRAM 0x2000u
#define NEXT 0x1000u // the program that picks the next block
#define DATA 0x8000u // in the RAM

static uint32_t seed;

static uint32_t any(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static uint32_t below(uint32_t n) {
	return any() % n;
}

static uint8_t* at;

static void put(uint32_t v) {
	at[0] = (uint8_t) v;
	at[1] = (uint8_t) (v >> 8);
	at += 2;
}

static void op(unsigned code, unsigned r2, unsigned r1) {
	put(code << 10 | r2 << 5 | r1);
}

// r2 picks the next block, r3 to r6 hold addresses, and r28 counts rounds: they are left alone
static unsigned to(void) {
	unsigned const n = below(32);
	return (n >= 2 && n <= 6) || n == 28 ? n / 2 + 8 : n;
}

static void instruction(void) {
	static const uint8_t simple[] = { 0x00, 0x01, 0x01, 0x02, 0x03, 0x04, 0x05, 0x07, 0x08, 0x0A, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x17 };
	static const uint8_t wide[] = { 0x28, 0x29, 0x2C, 0x2D, 0x2E, 0x2F };
	static const uint8_t loads[] = { 0x30, 0x31, 0x33, 0x38, 0x39, 0x3B }, stores[] = { 0x34, 0x35, 0x37, 0x3C, 0x3D, 0x3F };
	unsigned const kind = below(100);
	if (kind < 42) {
		op(simple[below(sizeof simple)], to(), below(32));
	} else if (kind < 52) {
		op(wide[below(sizeof wide)], to(), below(32));
		put(any());
	} else if (kind < 67) {
		op(loads[below(8) ? below(3) : below(6)], to(), below(5) ? 3 : 6); // (r6 has the same memory by another address)
		put(below(0x400));
	} else if (kind < 80) {
		op(stores[below(8) ? below(3) : below(6)], below(32), below(5) ? 3 : 6);
		put(below(0x400));
	} else if (kind < 81) {
		op(stores[below(3)], below(32), 4); // over the program, if that's in the RAM
		put(below(BLOCKS * BLOCK));
	} else if (kind < 83) {
		op(loads[below(6)], to(), below(32)); // from anywhere
		put(any());
	} else if (kind < 86) {
		op(below(2) ? loads[below(6)] : stores[below(6)], to(), 5); // the port
		put(below(64));
	} else if (kind < 88) {
		op(below(2) ? 0x09 : 0x0B, to(), below(32));
	} else if (kind < 90) {
		op(below(2) ? 0x16 : 0x1E, 0, 0);
	} else if (kind < 93) {
		op(0x3E, to(), below(32));
		put((uint32_t[]) { 0, 2, 3, 4, 7, 12, 12, 12 }[below(8)] << 10);
	} else {
		put(0x8000 | below(16) << 9 | (2 + 2 * below(12))); // a branch on, not always taken
	}
}

static void program(struct Machine* m, bool inRom) {
	for (unsigned n = DATA; n < DATA + 0x800; n++) {
		m->s.ram[n] = (uint8_t) any();
	}
	uint8_t* const memory = inRom ? m->rom : m->s.ram;
	at = memory + NEXT;
	op(0x2F, 1, 0); // a number at random from the last one
	put(0x41C6);
	op(0x2C, 1, 1);
	put(0x4E6D);
	op(0x08, 2, 1);
	op(0x29, 2, 2);
	put(0x3039);
	op(0x00, 1, 2);
	op(0x15, 1, 16);
	op(0x2D, 1, 1);
	put(BLOCKS - 1);
	op(0x14, 1, 7);
	op(0x01, 1, 4);
	op(0x06, 0, 1);
	for (unsigned b = 0; b < BLOCKS; b++) {
		uint8_t* const start = memory + PROGRAM + b * BLOCK;
		uint8_t* back = start;
		at = start;
		bool const rounds = !below(3);
		if (rounds) {
			op(0x10, 28, 1 + below(15));
			back += 2;
		}
		for (unsigned n = 2 + below(20); n; n--) {
			instruction();
		}
		if (rounds) {
			op(0x11, 28, 31);
			put(0x8000 | 10 << 9 | ((uint32_t) (back - at) & 0x1FE));
		}
		uint32_t const by = (uint32_t) (memory + NEXT - at);
		put((below(4) ? 0x2A : 0x2B) << 10 | (by >> 16 & 0x3FF));
		put(by);
	}
	for (unsigned n = 0; n < 0x20; n++) { // the handlers, at the top of the addresses
		at = m->rom + SIZE - 0x200 + 16 * n;
		if (n < 0x10) {
			op(0x3D, 20, 5); // the interrupt answered, at the port
			put(0);
		} else {
			op(0x1D, 20, 0); // past an instruction that couldn't be done, of two bytes or (floating point) four
			op(0x11, 20, n == 0x16 ? 4 : 2);
			op(0x1C, 20, 0);
		}
		op(0x19, 0, 0);
	}
}

int main(int argc, char** argv) {
#if V810JIT_HERE
	uint32_t const first = argc > 1 ? (uint32_t) atoi(argv[1]) : 1, seeds = argc > 2 ? (uint32_t) atoi(argv[2]) : 400;
	int const stretches = argc > 3 ? atoi(argv[3]) : 6;
	struct Machine* const m[2] = { calloc(1, sizeof(struct Machine)), calloc(1, sizeof(struct Machine)) };
	struct State* const kept = malloc(sizeof *kept);
	unsigned wrong = 0, asked = 0, programmed = 0;
	for (uint32_t n = first; n < first + seeds && wrong < 10; n++) {
		for (unsigned k = 0; k < 2; k++) {
			testFree(m[k]);
			memset(m[k], 0, sizeof *m[k]);
			setenv("V810TEST_JITSMALL", n % 2 ? "1" : "0", 1); // so that code memory is used again and again
			struct V810* const c = &m[k]->s.cpu;
			cpuReset(c);
			if (k && !testInit(m[k])) {
				printf("no recompiler here\n");
				return 0;
			}
			seed = n * 2654435761u | 1;
			bool const inRom = n % 3 == 0;
			program(m[k], inRom);
			for (unsigned r = 1; r < 32; r++) {
				c->r[r] = below(4) ? any() : below(64);
			}
			c->r[3] = RAM + DATA;
			c->r[4] = (inRom ? n % 2 ? 0u - SIZE : ROM : RAM) + PROGRAM;
			c->r[5] = 0x02000000;
			c->r[6] = (n % 2 ? 0x0D000000 : 0x05010000) + DATA;
			c->pc = c->r[4] + BLOCK * below(BLOCKS);
			c->chcw = n % 5 == 0 ? 0 : 2;
			c->psw = n % 2 ? 0 : V810_ID;
			m[k]->s.period = (int32_t) (100 + below(3000));
			m[k]->s.timerAt = m[k]->s.period;
		}
		for (int stretch = 1; stretch <= stretches; stretch++) {
			for (unsigned k = 0; k < 2; k++) {
				run(m[k], stretch * 60000);
			}
			if (memcmp(&m[0]->s, &m[1]->s, sizeof m[0]->s)) {
				const struct V810* const a = &m[0]->s.cpu;
				const struct V810* const b = &m[1]->s.cpu;
				printf("seed %u stretch %d: pc %08X %08X, psw %X %X, clock %d %d\n", n, stretch, a->pc, b->pc, a->psw, b->psw, a->clock, b->clock);
				wrong++;
				break;
			}
			if (stretch == 2) {
				*kept = m[1]->s;
			} else if (stretch == 4 && n % 4 == 0) { // back to a state, both
				for (unsigned k = 0; k < 2; k++) {
					m[k]->s = *kept;
					cpuLoaded(&m[k]->s.cpu);
				}
				testStateLoaded(m[1]);
			}
		}
		asked += m[1]->s.asked;
		programmed += m[1]->programmed;
	}
	printf("%u programs went another way; %u interrupts, %u stores over programs\n", wrong, asked, programmed);
	for (unsigned k = 0; k < 2; k++) {
		testFree(m[k]);
		free(m[k]);
	}
	free(kept);
	return wrong != 0 || !asked || !programmed;
#else
	(void) argc, (void) argv;
	printf("no recompiler here\n");
	return 0;
#endif
}
