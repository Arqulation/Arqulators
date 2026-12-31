/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// neclock [seed] [cases]: one of NEC's processors (cpu/nec, NEC_KIND says which) beside MAME's own (tests/mame/nec), from the same random
// registers in the same random memory, which is all the program there is. Each case runs a few instructions, one at a time or, in every
// fourth, in slices of some clocks with interrupts in between. After each the registers, the flags, the instruction queue, the clocks
// and what was written to memory and I/O must be the same; where nec.inc means to differ from MAME (its head says where), MAME's
// registers are taken over. TRACE=1 prints every step, ONLY=n those of case n.
#include "nec.h"
#include "neclock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SIZE = 1 << 20, WRITES = 4096 };
struct Write { uint32_t at; uint8_t data, old; };
static uint8_t memory[2][SIZE];
static struct Write writes[2][WRITES];
static unsigned count[2], inputs[2];
static uint32_t salt;

static void put(unsigned who, uint32_t at, uint8_t data) {  // (ports are above the memory)
	if (count[who] < WRITES) {
		writes[who][count[who]++] = (struct Write) { at, data, at < SIZE ? memory[who][at] : 0 };
	}
	if (at < SIZE) {
		memory[who][at] = data;
	}
}

static uint8_t input(unsigned who, uint32_t port) {
	return (uint8_t) ((port * 0x9E37 + inputs[who]++ * 0x3D + salt) >> 3);
}

uint8_t theirIn(uint16_t port) { return input(1, port); }
void theirOut(uint16_t port, uint8_t data) { put(1, SIZE + port, data); }
uint8_t theirVector(void) { return (uint8_t) salt; }

static struct Nec core;
static const uint8_t* table;
#define nec core
#define NEC_READ(a) memory[0][a]
#define NEC_WRITE(a, data) put(0, (a), (uint8_t) (data))
#define NEC_FETCH16(a) ((uint16_t) (memory[0][a] | memory[0][((a) + 1) & 0xFFFFF] << 8))
#define NEC_IN(port) input(0, (port))
#define NEC_OUT(port, data) put(0, SIZE + (port), (uint8_t) (data))
#define NEC_VECTOR() ((uint8_t) salt)
#define NEC_OPCODES table
#define NEC_SECURE (table != NULL)
#include "nec.inc"
#undef nec

#define ON_CHIP (NEC_KIND == NEC_V25 || NEC_KIND == NEC_V35)

// (With the chip's own registers at the end of memory, MAME has the lower byte of a word at FFFFE outside, which it says it isn't sure of.
// NEC's manual has that address as reserved.)
static bool unsure(uint32_t at) {
	return ON_CHIP && at == 0xFFFFE && core.internal == 0xFFE00;
}

uint8_t theirRead(uint32_t at) {
	#if NEC_KIND == NEC_V25 || NEC_KIND == NEC_V35
	if (unsure(at)) {
		return necRegister(at & 0xFF);
	}
	#endif
	return memory[1][at];
}

void theirWrite(uint32_t at, uint8_t data) {
	if (!unsure(at)) {
		put(1, at, data);
	}
}

static uint64_t state;

static uint32_t draw(void) {
	state ^= state << 13, state ^= state >> 7, state ^= state << 17;
	return (uint32_t) (state >> 16);
}

static void see(struct Seen* s) {
	static const uint8_t general[8] = { 15, 14, 13, 12, 11, 10, 9, 8 }, segments[4] = { 7, 6, 5, 4 };
	memset(s, 0, sizeof(*s));
	const uint16_t* const bank = core.ram + core.bank * 16;
	for (unsigned i = 0; i < 8; i++) {
		s->r[i] = bank[general[i]];
	}
	for (unsigned i = 0; i < 4; i++) {
		s->s[i] = bank[segments[i]];
	}
	s->ip = core.ip, s->repeat = core.repeat, s->again = core.again, s->halted = core.halted, s->hold = core.hold, s->emptied = core.emptied;
	s->queue = core.queue, s->pending = core.pending, s->psw = necPsw();
	if (ON_CHIP) {
		memcpy(s->ram, core.ram, sizeof(s->ram));
		s->bank = core.bank, s->enabled = core.enabled, s->macro = core.macro, s->banked = core.banked, s->internal = core.internal;
		s->inService = core.inService, s->vector = core.vector, s->ramOn = core.ramOn, s->divider = core.divider;
		memcpy(s->priority, core.priority, sizeof(s->priority));
		for (unsigned i = 0; i < 4; i++) {
			s->next[i] = core.at[i] == INT64_MAX ? -1 : core.at[i] - core.clock;
			s->counters[i] = (i & 1 ? core.modulo : core.count)[i >> 1];
		}
	}
}

static void take(const struct Seen* s) {
	static const uint8_t general[8] = { 15, 14, 13, 12, 11, 10, 9, 8 }, segments[4] = { 7, 6, 5, 4 };
	if (ON_CHIP) {
		memcpy(core.ram, s->ram, sizeof(core.ram));
		core.bank = s->bank;
	}
	uint16_t* const bank = core.ram + core.bank * 16;
	for (unsigned i = 0; i < 8; i++) {
		bank[general[i]] = s->r[i];
	}
	for (unsigned i = 0; i < 4; i++) {
		bank[segments[i]] = s->s[i];
	}
	necPswSet(s->psw);
	core.ip = s->ip, core.repeat = s->repeat, core.again = s->again, core.halted = s->halted, core.hold = s->hold, core.emptied = s->emptied;
	core.queue = s->queue, core.pending = s->pending;
}

static uint16_t word(uint32_t a) {
	return (uint16_t) (memory[1][a & 0xFFFFF] | memory[1][(a + 1) & 0xFFFFF] << 8);
}

// Whether the flags that an instruction is about to take from so far up the stack have the bit for single steps (or may have)
static bool traces(const struct Seen* s, unsigned up) {
	uint32_t const a = (((uint32_t) s->s[2] << 4) + (uint16_t) (s->r[4] + up)) & 0xFFFFF;
	if (ON_CHIP && ((a & 0xFFE00) == s->internal || a >= 0xFFFFE)) {
		return (a & 0x101) || s->ram[a >> 1 & 127] & 0x100;
	}
	return word(a) & 0x100;
}

// Whether an interrupt from outside is taken before the next instruction
static bool interrupted(const struct Seen* s) {
	return !s->hold && ((s->pending & 2) || ((s->pending & 1) && s->psw & 0x200));
}

// The next instruction, which is the handler's first after an interrupt: its first byte that isn't a prefix, and the two after; and
// where it begins
static uint32_t peek(const struct Seen* s, uint8_t* op, uint8_t* next, uint8_t* third) {
	uint32_t segment = (uint32_t) s->s[1] << 4;
	uint16_t ip = s->ip;
	uint8_t code = 0;
	bool secure = table && !(s->psw & 0x8000);
	if (interrupted(s)) {
		uint32_t const vector = s->pending & 2 ? 2 : (uint8_t) salt;
		ip = word(vector * 4), segment = (uint32_t) word(vector * 4 + 2) << 4;
		secure = table != NULL;
	}
	uint32_t const first = (segment + ip) & 0xFFFFF;
	for (unsigned i = 0; i < 16; i++) {
		code = memory[1][(segment + ip++) & 0xFFFFF];
		code = secure ? table[code] : code;
		if ((code & 0xE7) != 0x26 && code != 0xF2 && code != 0xF3 && code != 0x64 && code != 0x65) {
			break;
		}
	}
	*op = code, *next = memory[1][(segment + ip) & 0xFFFFF], *third = memory[1][(segment + (uint16_t) (ip + 1)) & 0xFFFFF];
	return first;
}

enum { SAME, FLAGS, ALL, LAST };  // what may differ: nothing, the flags, everything; and the case ends there

// Where nec.inc isn't meant to do as MAME, and where one step is several instructions, the later ones of which may be such
static unsigned differs(const struct Seen* s, uint8_t op, uint8_t m, uint8_t third) {
	unsigned const how = m >> 3 & 7;
	if (ON_CHIP && s->pending & s->enabled & ~3u) {  // (one of the chip's own interrupts comes first)
		return ALL;
	}
	if (NEC_KIND == NEC_V35 && core.dma >= 0 && (core.dmaMode[core.dma & 1] & 0x10) && (core.dmaMode[core.dma & 1] & 0x60)) {
		return ALL;  // (words between memory and I/O: cpu/nec asks for their two bytes one after the other, MAME for both at once)
	}
	switch (op) {
	case 0x0F:
		if (m == 0x31 || m == 0x33 || m == 0x39 || m == 0x3B) {
			return ON_CHIP || third < 0xC0 ? ALL : SAME;
		}
		if (ON_CHIP ? m == 0x9E : m == 0xE0 || m == 0xF0 || m == 0xFF) {  // (what nec.inc leaves out)
			return LAST;
		}
		if ((m == 0x20 || m == 0x22 || m == 0x26) && (s->r[6] > 0xFF80 || s->r[7] > 0xFF80)) {  // (past the end of the segment)
			return LAST;
		}
		if (ON_CHIP && (m == 0x25 || m == 0x2D || m == 0x91 || m == 0x92 || m == 0x94 || m == 0x95)) {
			return SAME;
		}
		return (m >= 0x10 && m < 0x20) || m == 0x20 || m == 0x22 || m == 0x26 || m == 0x28 || m == 0x2A ? SAME : ALL;  // (no instruction takes no time)
	case 0x37: case 0x3F: return ALL;
	case 0x8C: return how < 4 ? SAME : ALL;
	case 0x9D: return interrupted(s) || traces(s, 0) ? ALL : SAME;  // (single steps: an instruction more)
	case 0xCF: return interrupted(s) || traces(s, 4) ? ALL : SAME;
	case 0xFE: return how < 2 ? SAME : ALL;
	case 0x62: case 0x7C: case 0x7D: case 0xC4: case 0xC5: case 0xC8: return ALL;
	case 0x69: case 0x6B: case 0xD4: return FLAGS;
	case 0xC0: case 0xC1: case 0xD2: case 0xD3: return how >= 4 ? ALL : SAME;  // (by 32 and more)
	case 0xF4: return LAST;
	case 0xF6: case 0xF7: return how == 1 ? ALL : how == 3 || how == 5 ? FLAGS : SAME;
	case 0xFF: return how == 3 || how == 5 || how == 7 ? ALL : SAME;
	default: return SAME;
	}
}

static void show(const char* who, const struct Seen* s, int64_t clocks, unsigned side) {
	printf("%6s AW %04x CW %04x DW %04x BW %04x SP %04x BP %04x IX %04x IY %04x DS1 %04x PS %04x SS %04x DS0 %04x IP %04x PSW %04x", who,
		s->r[0], s->r[1], s->r[2], s->r[3], s->r[4], s->r[5], s->r[6], s->r[7], s->s[0], s->s[1], s->s[2], s->s[3], s->ip, s->psw);
	printf(" rep %04x halt %u hold %u queue %d%s pending %x enabled %x service %x clocks %lld\n", s->repeat, s->halted, s->hold, s->queue, s->emptied ? "e" : "",
		s->pending, s->enabled, s->inService, (long long) clocks);
	for (unsigned i = count[side] > 8 ? count[side] - 8 : 0; i < count[side]; i++) {
		printf("  %05x = %02x%s", writes[side][i].at, writes[side][i].data, i + 1 == count[side] ? "\n" : "");
	}
}

static void name(const struct Seen* a, const struct Seen* b) {  // what differs besides what show() has
	#define NAME(field) if (memcmp(&a->field, &b->field, sizeof(a->field))) printf(" " #field " %lld / %lld", (long long) *(const uint8_t*) &a->field, (long long) *(const uint8_t*) &b->field)
	NAME(again); NAME(enabled); NAME(macro); NAME(banked); NAME(internal); NAME(bank); NAME(inService); NAME(vector); NAME(ramOn); NAME(divider); NAME(priority);
	#undef NAME
	for (unsigned i = 0; i < 4; i++) {
		if (a->next[i] != b->next[i]) {
			printf(" timer %u in %lld / %lld", i, (long long) a->next[i], (long long) b->next[i]);
		}
	}
	for (unsigned i = 0; i < 128; i++) {
		if (a->ram[i] != b->ram[i]) {
			printf(" ram %02x %04x / %04x", i * 2, a->ram[i], b->ram[i]);
		}
	}
	printf("\n");
}

static bool same(const struct Seen* a, const struct Seen* b, unsigned may) {
	if (may == FLAGS) {
		struct Seen c = *a, d = *b;
		c.psw &= 0xF700 & ~0x800, d.psw &= 0xF700 & ~0x800;
		return !memcmp(&c, &d, sizeof(c));
	}
	return !memcmp(a, b, sizeof(*a));
}

static bool sameWrites(void) {
	if (count[0] != count[1]) {
		return false;
	}
	for (unsigned i = 0; i < count[0]; i++) {
		if (writes[0][i].at != writes[1][i].at || writes[0][i].data != writes[1][i].data) {
			return false;
		}
	}
	return true;
}

static void undo(unsigned down) {  // both memories as they were before all but the first so many writes
	for (unsigned who = 0; who < 2; who++) {
		while (count[who] > down) {
			const struct Write* const w = &writes[who][--count[who]];
			if (w->at < SIZE) {
				memory[who][w->at] = w->old;
			}
		}
	}
}

int main(int argc, char** argv) {
	state = argc > 1 ? strtoull(argv[1], NULL, 0) : 1;
	state = state * 0x9E3779B97F4A7C15 | 1;
	long const cases = argc > 2 ? atol(argv[2]) : 1000000;
	bool const secure = ON_CHIP && getenv("SECURE");
	long const only = getenv("ONLY") ? atol(getenv("ONLY")) : -1;
	uint8_t opcodes[256];
	for (unsigned i = 0; i < 256; i++) {
		opcodes[i] = (uint8_t) (i * 7 + 13);
	}
	table = secure ? opcodes : NULL;
	for (size_t i = 0; i < SIZE; i++) {
		memory[0][i] = memory[1][i] = (uint8_t) draw();
	}
	theirsPower(NEC_KIND, table);
	necPower();
	struct Seen a, b;
	see(&a), theirsGet(&b);
	if (!same(&a, &b, SAME)) {
		printf("not the same after power\n"), show("ours", &a, 0, 0), show("MAME's", &b, 0, 1);
		return 1;
	}
	long failures = 0, steps = 0, halves = 0, each[256] = { 0 };
	for (long n = 0; n < cases && failures < 20; n++) {
		bool const slices = (n & 3) == 3, trace = getenv("TRACE") || n == only;
		salt = draw();
		inputs[0] = inputs[1] = 0;
		// the registers, some of them small and some at the chip's own memory
		see(&a);
		for (unsigned i = 0; i < 8; i++) {
			a.r[i] = (uint16_t) (draw() & (draw() & 3 ? 0xFFFF : 0x1F));
		}
		for (unsigned i = 0; i < 4; i++) {
			a.s[i] = (uint16_t) (ON_CHIP && !(draw() & 7) ? 0xFFE0 : draw());
		}
		a.psw = (uint16_t) ((draw() & 0x0ED5) | (ON_CHIP ? (draw() & 0x2A) | (draw() & 7) << 12 | (secure ? draw() & 0x8000 : 0x8000) : 0xF002));
		a.ip = (uint16_t) draw(), a.repeat = 0, a.halted = 0, a.hold = 0, a.queue = (int8_t) (draw() % 5), a.emptied = 0, a.pending = 0;
		if (ON_CHIP) {
			static const uint8_t general[8] = { 15, 14, 13, 12, 11, 10, 9, 8 }, segments[4] = { 7, 6, 5, 4 };
			a.bank = a.psw >> 12 & 7;
			for (unsigned i = 0; i < 128; i++) {
				a.ram[i] = (uint16_t) draw();
			}
			for (unsigned i = 0; i < 8; i++) {
				a.ram[a.bank * 16 + general[i]] = a.r[i];
			}
			for (unsigned i = 0; i < 4; i++) {
				a.ram[a.bank * 16 + segments[i]] = a.s[i];
			}
		}
		take(&a), theirsSet(&a);
		unsigned const length = 1 + draw() % 12;
		int doubt = 0;  // the clocks of a slice that came out differently, and is now being gone through one instruction at a time
		bool again = false;
		struct { struct Seen before, ours, theirs; int64_t clocks, took; } whole = { 0 };  // that slice
		for (unsigned i = 0; i < length || doubt > 0; i++) {
			uint8_t op, m, third;
			if (slices && !doubt && !(draw() & 3)) {
				unsigned const line = draw() % (ON_CHIP ? 5 : 2);
				bool const up = draw() & 1;
				theirsLine((int) line, up);
				if (line == LINE_INT) {
					necIrq(up);
				} else if (line == LINE_NMI) {
					necNmi(up);
				#if NEC_KIND == NEC_V25 || NEC_KIND == NEC_V35
				} else {
					necInterrupt(line - LINE_P0, up);
				#endif
				}
			}
			struct Seen before;
			see(&before);
			uint32_t const at = peek(&before, &op, &m, &third);
			unsigned may = differs(&before, op, m, third);
			if (ON_CHIP && at >= 0xFFFE0) {  // (a program at the chip's registers)
				may = LAST;
			}
			int const cycles = slices && !doubt && may == SAME && !ON_CHIP && !(draw() & 3) ? (int) (draw() % 60) + 1 : 1;
			unsigned const written = count[0], read = inputs[0];
			int64_t took;
			may = may != LAST && theirsRun(cycles, &took) ? may : LAST;
			if (may == LAST) {
				again = true;
				break;
			}
			int64_t const start = core.clock;
			unsigned const unit = ON_CHIP ? core.divider : 1;
			necRun(start + cycles * (int) unit);
			see(&a), theirsGet(&b);
			steps++, each[op]++;
			bool good = same(&a, &b, may) && sameWrites() && core.clock - start == took;
			if (a.halted || b.halted) {  // (a HALT that was traced, or in the middle of a slice: MAME's ends the slice there)
				again = true;
				break;
			}
			if (cycles > 1 && !good) {
				undo(written);
				inputs[0] = inputs[1] = read;
				take(&before), theirsSet(&before);
				doubt = cycles;
				whole.before = before, whole.ours = a, whole.theirs = b, whole.clocks = core.clock - start, whole.took = took;
				continue;
			}
			// (Nor is a slice judged that had such an instruction in it: a limit of CHKIND's or an address of CALL's in a register, say, takes
			// its other half from wherever the last operand was, and the slice itself has moved that)
			if ((may != SAME && !good) || (doubt && (may == ALL || (may == FLAGS && !same(&a, &b, SAME))))) {
				again = true;
				break;
			}
			if (memcmp(a.counters, b.counters, sizeof(a.counters))) {  // (half a counter written, which the chip doesn't do: MAME clears the rest)
				halves++, again = true;
				break;
			}
			// (An instruction that writes how long a cycle is, or where the chip's registers are: the rest of its clocks and accesses)
			if (!good && (a.divider != before.divider || a.internal != before.internal)) {
				again = true;
				break;
			}
			if (doubt && good) {
				// (that a repeated instruction is stopped after each time costs clocks which the slice didn't have)
				doubt -= (int) took - (before.repeat && !same(&before, &whole.before, SAME) ? NEC_RESUMED : 0);
				if (doubt <= 0) {
					printf("DIFFERENT slice of %d cycles, case %ld\n", (int) whole.took, n);
					count[0] = count[1] = 0;
					show("before", &whole.before, 0, 0), show("ours", &whole.ours, whole.clocks, 0), show("MAME's", &whole.theirs, whole.took, 1);
					failures++;
					break;
				}
			}
			if (trace || !good) {
				printf("%s case %ld step %u: %02x %02x at %04x:%04x, %d cycles\n", good ? "ok" : "DIFFERENT", n, i, op, m, before.s[1], before.ip, cycles);
				if (!good) {
					show("before", &before, 0, 0), show("ours", &a, core.clock - start, 0), show("MAME's", &b, took, 1), name(&a, &b);
				}
			}
			if (!good) {
				failures++, again = true;
				break;
			}
			if (may == FLAGS) {
				take(&b);
			}
		}
		undo(0);
		if (ON_CHIP && again) {  // (its timers and registers may have parted)
			theirsPower(NEC_KIND, table);
			necPower();
			continue;
		}
		theirsLine(LINE_NMI, false), theirsLine(LINE_INT, false), necNmi(false), necIrq(false);
		#if NEC_KIND == NEC_V25 || NEC_KIND == NEC_V35
		for (unsigned i = 0; i < 3; i++) {
			theirsLine((int) (LINE_P0 + i), false), necInterrupt(i, false);
		}
		#endif
	}
	unsigned seen = 0;
	for (unsigned i = 0; i < 256; i++) {
		seen += each[i] != 0;
	}
	printf("%ld instructions, %u opcodes, %ld failures, %ld cases left at half a counter\n", steps, seen, failures, halves);
	return failures != 0;
}
