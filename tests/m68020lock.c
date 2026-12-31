/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 68EC020 (cpu/m68020) beside MAME's: every opcode on random registers, memory and extension words, an instruction at a time from
// the same start. What each writes, and every register, has to be the same, but where known() says why ours is something else.
//   m68020lock [seed] [rounds over all opcodes] [one opcode, to be shown] [which differences: 1 registers, 2 pc, 4 sr, 8 the rest, 16 memory, 32 its order, 64 reads]
// TRACE=1 keeps the trace bits, PROGRAMS=n runs n programs of random words with interrupts instead (the second argument is their
// length), SHOW=opcode shows its differences on the way, ALL=1 lists every instruction.
#include "m68020.h"
#include "m68020lock.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE (1u << 24)
enum { MOST = 4096 };
static struct M68020 cpu_;
static uint8_t ourMemory[SIZE];
uint8_t theirMemory[SIZE];
struct Log {
	int count, reads;
	uint32_t address[MOST];
	uint8_t data[MOST], was[MOST];
	uint32_t read;  // of the addresses' bytes that were read, summed
};
static struct Log ours, theirs;
static int64_t now;
static unsigned asked, given;
static bool fault, strange;  // ours took an address error; a word at an odd address relative to the program counter, which MAME's core gets wrong
static uint32_t vectorsAt, bound[2];
static bool badFormat, trapped, traced;

static void wrote(struct Log* log, uint8_t* memory, uint32_t address, uint8_t data) {
	if (log->count < MOST) {
		log->address[log->count] = address, log->data[log->count] = data, log->was[log->count++] = memory[address];
	}
	memory[address] = data;
}
void theirWrote(uint32_t address, uint8_t data) { wrote(&theirs, theirMemory, address, data); }
void theirRead(uint32_t address, int size) {
	for (int i = 0; i < size; i++) theirs.read += ((address + (uint32_t) i) & (SIZE - 1)) * 0x9E3779B1u, theirs.reads++;
}
int theirVector(int level) { return (void) level, (int) given; }
void theirEnd(const char* why) {
	printf("MAME's stopped: %s\n", why);
	exit(2);
}

static uint32_t ourRead(int size, uint32_t a) {
	uint32_t v = 0;
	now += 3 + 3 * ((a & 3) + (unsigned) size > 4);
	fault |= size == 4 && a == vectorsAt + 12, badFormat |= size == 4 && a == vectorsAt + 56, strange |= size == 2 && (a & 1);
	unsigned const vector = size == 4 && a - vectorsAt < 1024 ? (a - vectorsAt) >> 2 : 0;
	trapped |= (vector >= 5 && vector <= 7) || (vector >= 32 && vector < 48), traced |= vector == 9;
	bool const plain = vector != 6 && vector != 9;
	if (plain) bound[0] = bound[1];
	for (int k = 0; k < size; k++) {
		v = v << 8 | ourMemory[(a + (unsigned) k) & (SIZE - 1)];
		ours.read += ((a + (unsigned) k) & (SIZE - 1)) * 0x9E3779B1u, ours.reads++;
	}
	if (plain) bound[1] = v;
	return v;
}
static void ourWrite(int size, uint32_t a, uint32_t v) {
	now += 3 + 3 * ((a & 3) + (unsigned) size > 4);
	for (int k = 0; k < size; k++) wrote(&ours, ourMemory, (a + (unsigned) k) & (SIZE - 1), (uint8_t) (v >> (size - 1 - k) * 8));
}
static uint32_t ourFetch(uint32_t a) {
	a &= SIZE - 1;
	return (uint32_t) ourMemory[a] << 24 | ourMemory[a + 1] << 16 | ourMemory[a + 2] << 8 | ourMemory[a + 3];
}
#define m68020 cpu_
#define M68020_IDLE(clocks) (now += (clocks))
#define M68020_READ(size, a) ourRead(size, a)
#define M68020_WRITE(size, a, v) ourWrite(size, a, v)
#define M68020_FETCH(a) ourFetch(a)
#define M68020_LEVEL() asked
#define M68020_ACKNOWLEDGE(level) ((void) (level), given)
#include "m68020.inc"

static uint32_t seed = 1;
static uint32_t chance(void) {
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed * 0x2545F491u;
}
static uint32_t number(void) {
	static const uint32_t corners[] = { 0, 1, 2, 0x7F, 0x80, 0xFF, 0x7FFF, 0x8000, 0xFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x99999999, 0x10000, 0xFFFF8000, 0xFFFFFF80 };
	switch (chance() >> 28) {
	case 0: case 1: case 2: case 3: return corners[chance() >> 28];
	case 4: case 5: return chance() >> 24;
	case 6: return (uint32_t) (int8_t) (chance() >> 24);
	case 7: return chance() >> 16;
	default: return chance();
	}
}

static void ourSet(const struct Theirs* t) {
	memcpy(cpu_.r, t->r, sizeof(cpu_.r));
	memcpy(cpu_.sp, t->sp, sizeof(cpu_.sp));
	unsigned const sr = t->sr;
	cpu_.s = sr >> 13 & 1, cpu_.m = sr >> 12 & 1;
	uint32_t const top = cpu_.r[15];
	cpu_.sp[!cpu_.s ? 0 : cpu_.m ? 2 : 1] = top;
	m20_setStatus(sr);
	cpu_.pc = t->pc, cpu_.held = 1, cpu_.vbr = t->vbr, cpu_.caar = t->caar, cpu_.cacr = (uint8_t) t->cacr, cpu_.sfc = (uint8_t) t->sfc, cpu_.dfc = (uint8_t) t->dfc;
	cpu_.stopped = cpu_.halted = cpu_.faulting = false, cpu_.level = 0;
	m20_settle();
}

static void ourGet(struct Theirs* t) {
	memcpy(t->r, cpu_.r, sizeof(cpu_.r));
	memcpy(t->sp, cpu_.sp, sizeof(cpu_.sp));
	t->sp[!cpu_.s ? 0 : cpu_.m ? 2 : 1] = cpu_.r[15];
	t->pc = cpu_.pc, t->sr = m68020Status(), t->vbr = cpu_.vbr, t->cacr = cpu_.cacr, t->caar = cpu_.caar, t->sfc = cpu_.sfc, t->dfc = cpu_.dfc, t->stopped = cpu_.stopped;
}

static void undo(struct Log* log, uint8_t* memory) {
	for (int i = log->count; i-- > 0;) memory[log->address[i]] = log->was[i];
	log->count = log->reads = 0, log->read = 0;
}

static struct Theirs start(void) {
	struct Theirs t;
	memset(&t, 0, sizeof(t));
	for (int i = 0; i < 16; i++) t.r[i] = i < 8 || !(chance() >> 28) ? number() : chance();
	for (int i = 0; i < 3; i++) t.sp[i] = chance() & ~(chance() >> 30 ? 3u : 0u);
	t.sr = (chance() & 0x371F) | (chance() >> 29 ? 0 : chance() & 0xC000);
	t.r[15] = t.sp[!(t.sr & 0x2000) ? 0 : t.sr & 0x1000 ? 2 : 1];
	t.pc = chance() & 0xFFFFFE;
	t.vbr = chance() & 0xFFFFFC, t.sfc = chance() >> 29, t.dfc = chance() >> 29, t.caar = chance();
	return t;
}

static void show(const char* who, const struct Theirs* t, const struct Log* log, int64_t clocks) {
	printf("  %s", who);
	for (int i = 0; i < 16; i++) printf(" %c%d=%08X", i < 8 ? 'D' : 'A', i & 7, t->r[i]);
	printf("\n    sp %08X %08X %08X pc %08X sr %04X vbr %08X cacr %X caar %08X fc %u %u%s, %d clocks, %d bytes read (%08X); wrote", t->sp[0], t->sp[1], t->sp[2], t->pc, t->sr, t->vbr,
		t->cacr, t->caar, t->sfc, t->dfc, t->stopped ? " stopped" : "", (int) clocks, log->reads, log->read);
	for (int i = 0; i < log->count && i < 24; i++) printf(" %06X:%02X", log->address[i], log->data[i]);
	printf("\n");
}

// What is different: a bit each for the registers, the program counter, the status, the rest, the writes, their order, the reads
static unsigned differs(const struct Theirs* a, const struct Theirs* b) {
	unsigned d = memcmp(a->r, b->r, sizeof(a->r)) || memcmp(a->sp, b->sp, sizeof(a->sp)) ? 1 : 0;
	d |= a->pc != b->pc ? 2 : 0;
	d |= a->sr != b->sr ? 4 : 0;
	d |= a->vbr != b->vbr || a->caar != b->caar || a->sfc != b->sfc || a->dfc != b->dfc || a->cacr != b->cacr || !a->stopped != !b->stopped ? 8 : 0;
	bool const same = ours.count == theirs.count && !memcmp(ours.address, theirs.address, (size_t) ours.count * 4) && !memcmp(ours.data, theirs.data, (size_t) ours.count);
	if (!same) {
		bool all = true;
		for (int i = 0; i < ours.count; i++) all = all && ourMemory[ours.address[i]] == theirMemory[ours.address[i]];
		for (int i = 0; i < theirs.count; i++) all = all && ourMemory[theirs.address[i]] == theirMemory[theirs.address[i]];
		d |= all ? 32 : 16;
	}
	return d | (ours.read != theirs.read ? 64 : 0);
}

// Where MAME's core is known to do something else, and why ours stays as it is
static bool known(unsigned op, unsigned sr, unsigned word, const uint32_t* r) {
	unsigned const mode = op >> 3 & 7, reg = op & 7;
	if ((op & 0xF180) == 0xF100 && !(sr & 0x2000)) {                            // cpSAVE and cpRESTORE are privileged, when their operand is one they can have (the manual's 7.5.2)
		return mode == 2 || mode == (op & 0x40 ? 3 : 4) || mode == 5 || mode == 6 || (mode == 7 && reg < (op & 0x40 ? 4 : 2));
	}
	if ((op & 0xFFC0) == 0x06C0) return true;                                   // CALLM and RTM, which it hasn't
	if (trapped && traced) return true;                                         // a trap that was traced: the trace comes after it (6.1.7), which MAME's forgets
	if (strange && (op & 0x3E) == 0x3A) return true;                            // a word at an odd address relative to the program counter: its upper bits aren't clear
	if ((op & 0xF9C0) == 0x00C0 && (op & 0x0600) != 0x0600) {                   // CMP2 and CHK2, by the Programmer's Reference Manual's table 3-18 and text:
		int const size = 1 << (op >> 9 & 3), up = 32 - size * 8;
		uint32_t const low = bound[0] << up, high = bound[1] << up;
		if (!((low ^ high) >> 31) && high < low) return true;                   // an upper bound below the lower: the range goes past the top of the numbers
		return word >> 15 && size < 4 && !(low >> 31) && high >> 31;            // an address register: both bounds are extended
	}
	if ((op & 0xFFB8) == 0x48A0) return word >> (7 - reg) & 1;                  // MOVEM to -(An) with An in the list: it is stored less the size (the Programmer's Reference Manual)
	if (op == 0x4E73) return badFormat;                                         // RTE's format error saves the address of the RTE (6.1.8)
	if ((op & 0xF1F8) == 0x8148) return (op >> 9 & 7) == 7;                     // PACK to -(A7): its two digits are the other way around there
	if ((op & 0xF8C0) == 0xE8C0 && mode >= 2) {                                 // bit fields in memory: an offset in the instruction isn't taken down to its byte
		if ((op & 0xFFC0) == 0xEDC0 && word & 0x800) return r[word >> 6 & 7] >> 31;  // (and BFFFO reads too little when the offset is negative)
		return !(word & 0x800) && (word >> 6 & 31) >= 8;
	}
	if ((op & 0xF1C0) == 0x81C0) return r[op >> 9 & 7] == 0x80000000;           // DIVS.W of 0x80000000 by -1 overflows
	if ((op & 0xFFC0) == 0x4C40 && word & 0x800) return r[word >> 12 & 7] == 0x80000000;  // and DIVS.L
	return false;
}

// Programs: random words that both go through together, an instruction at a time, with interrupts. Every so many instructions, or when
// one of the known differences comes, both start again from the same place.
static int programs(int const runs, int const length) {
	int wrong = 0;
	int64_t steps = 0, taken = 0;
	for (int n = 0; n < runs; n++) {
		struct Theirs t = start();
		t.sr &= ~0xC000u;
		ourSet(&t);
		theirsLevel(0);
		theirsSet(&t);
		for (int i = 0; i < length; i++) {
			struct Theirs a, b;
			uint32_t const at = cpu_.pc & (SIZE - 1);
			unsigned const op = (unsigned) ourMemory[at] << 8 | ourMemory[(at + 1) & (SIZE - 1)], sr = m68020Status(), mask = cpu_.i;
			unsigned const word = (unsigned) ourMemory[(at + 2) & (SIZE - 1)] << 8 | ourMemory[(at + 3) & (SIZE - 1)];
			ourGet(&t);
			asked = chance() >> 26 ? 0 : chance() >> 29, given = 24 + asked;
			fault = strange = badFormat = trapped = traced = false, vectorsAt = cpu_.vbr;
			theirsLevel((int) asked);
			m68020Instruction();
			if (asked > cpu_.i && asked <= mask && !fault) m68020Instruction();
			theirsStep();
			ourGet(&a);
			theirsGet(&b);
			steps++, taken += asked > mask;
			// (a vector of 0 is one that MAME takes the uninitialized interrupt's for)
			if ((b.pc & 1) || cpu_.halted || cpu_.stopped || fault || (a.sr & 0xC000) || known(op, sr, word, t.r) || ((asked > mask || asked == 7) && !(a.pc & (SIZE - 1)))) break;
			unsigned const d = differs(&a, &b);
			// (a program that writes over words both have read already sees them at different times)
			bool own = false;
			for (int k = 0; k < ours.count; k++) own |= ((ours.address[k] - cpu_.pc + 8) & (SIZE - 1)) < 24;
			if (own) break;
			if (d & 0x1F) {
				if (wrong++ < 10) {
					printf("program %d, instruction %d: %04X %04X differs in %02X, level %u\n", n, i, op, word, d, asked);
					struct Log const none = { 0 };
					show("start ", &t, &none, 0);
					show("ours  ", &a, &ours, 0);
					show("MAME's", &b, &theirs, 0);
				}
				break;
			}
			ours.count = ours.reads = theirs.count = theirs.reads = 0, ours.read = theirs.read = 0;
		}
		for (int k = 0; k < ours.count; k++) theirMemory[ours.address[k]] = ourMemory[ours.address[k]];
		for (int k = 0; k < theirs.count; k++) theirMemory[theirs.address[k]] = ourMemory[theirs.address[k]];
		ours.count = ours.reads = theirs.count = theirs.reads = 0, ours.read = theirs.read = 0;
	}
	printf("%d programs, %lld instructions, %lld interrupts, %d differences\n", runs, (long long) steps, (long long) taken, wrong);
	return wrong != 0;
}

static struct { uint32_t tried, odd, known, bad[8]; int64_t ourClocks, theirClocks; } tally[65536];

int main(int argc, char** argv) {
	seed = argc > 1 ? (uint32_t) strtoul(argv[1], NULL, 0) : 1;
	seed += !seed;
	int const rounds = argc > 2 ? atoi(argv[2]) : 20;
	int const only = argc > 3 ? (int) strtol(argv[3], NULL, 16) : -1;
	unsigned const care = argc > 4 ? (unsigned) strtoul(argv[4], NULL, 0) : 0x1F;
	for (uint32_t i = 0; i < SIZE; i += 4) {
		uint32_t const v = chance();
		memcpy(ourMemory + i, &v, 4);
	}
	memcpy(theirMemory, ourMemory, SIZE);
	m68020Power();
	theirsPower();
	undo(&ours, ourMemory);
	undo(&theirs, theirMemory);
	if (getenv("PROGRAMS")) return programs(atoi(getenv("PROGRAMS")), rounds);
	int shown = 0;
	bool const tracing = getenv("TRACE");
	unsigned const look = getenv("SHOW") ? (unsigned) strtoul(getenv("SHOW"), NULL, 16) : 65536;
	for (int n = 0; n < rounds; n++) {
		for (unsigned op = 0; op < 65536; op++) {
			if (only >= 0 && op != (unsigned) only) continue;
			struct Theirs first = start();
			if (!tracing) first.sr &= ~0xC000u;
			bool const status = op == 0x007C || op == 0x027C || op == 0x0A7C || op == 0x4E73 || (op & 0xFFC0) == 0x46C0 || op == 0x4E72;
			if (status || op == 0x4E71 || op == 0x4E7A || op == 0x4E7B || (op & 0xFFF0) == 0x4E60 || (op & 0xF9C0) == 0x08C0 || (op & 0xFF00) == 0x0E00) {
				first.sr &= ~0x4000u;  // (with T0 alone MAME's traces these, as the 68040 does; and of the status register's it asks the new T0)
			}
			uint32_t const at = first.pc;
			uint8_t const was[2] = { ourMemory[at], ourMemory[at + 1] };
			ourMemory[at] = theirMemory[at] = (uint8_t) (op >> 8), ourMemory[at + 1] = theirMemory[at + 1] = (uint8_t) op;
			asked = chance() >> 28 ? 0 : chance() >> 29, given = chance() >> 30 ? 24 + asked : chance() >> 24;
			struct Theirs a, b;
			ourSet(&first);
			theirsLevel(0);
			theirsSet(&first);
			theirsLevel((int) asked);
			now = 0, fault = strange = badFormat = trapped = traced = false, vectorsAt = first.vbr;
			unsigned const mask = cpu_.i;
			m68020Instruction();
			if (asked > cpu_.i && asked <= mask && !fault) m68020Instruction();  // the instruction let it in: MAME's takes it at once, ours before the next
			int64_t const clocks = now;
			int const others = theirsStep();
			ourGet(&a);
			theirsGet(&b);
			unsigned const d = differs(&a, &b);
			tally[op].tried++;
			tally[op].ourClocks += clocks, tally[op].theirClocks += others;
			if ((b.pc & 1) || cpu_.halted || fault) {  // (an odd address: MAME's goes on from there)
				tally[op].odd++;
			} else if (known(op, first.sr, (unsigned) ourMemory[(at + 2) & (SIZE - 1)] << 8 | ourMemory[(at + 3) & (SIZE - 1)], first.r)) {
				tally[op].known++;
			} else {
				for (int i = 0; i < 7; i++) tally[op].bad[i] += d >> i & 1;
				if (((only >= 0 && shown < 12) || op == look) && (d & care)) {
					shown++;
					printf("%04X, level %u, vector %u: differs in %02X; %02X%02X %02X%02X %02X%02X %02X%02X\n", op, asked, given, d, ourMemory[(at + 2) & (SIZE - 1)], ourMemory[(at + 3) & (SIZE - 1)],
						ourMemory[(at + 4) & (SIZE - 1)], ourMemory[(at + 5) & (SIZE - 1)], ourMemory[(at + 6) & (SIZE - 1)], ourMemory[(at + 7) & (SIZE - 1)],
						ourMemory[(at + 8) & (SIZE - 1)], ourMemory[(at + 9) & (SIZE - 1)]);
					struct Log const none = { 0 };
					show("start ", &first, &none, 0);
					show("ours  ", &a, &ours, clocks);
					show("MAME's", &b, &theirs, others);
				}
			}
			undo(&ours, ourMemory);
			undo(&theirs, theirMemory);
			ourMemory[at] = theirMemory[at] = was[0], ourMemory[at + 1] = theirMemory[at + 1] = was[1];
		}
	}
	if (only >= 0) return 0;
	// By our instruction: how many of its opcodes, tries and differences of each kind
	printf("%-6s %-6s %8s %7s | %7s %7s %7s %7s %7s %7s %7s | clocks: ours, MAME's\n", "match", "mask", "tried", "odd", "regs", "pc", "sr", "rest", "writes", "order", "reads");
	int64_t all = 0, wrong = 0, left = 0;
	for (unsigned row = 0; row < sizeof(m20Rows) / sizeof(m20Rows[0]); row++) {
		uint64_t tried = 0, odd = 0, bad[7] = { 0 };
		int64_t c = 0, o = 0;
		unsigned example = 0, most = 0;
		for (unsigned op = 0; op < 65536; op++) {
			if (m20Which[op] != row) continue;
			tried += tally[op].tried, odd += tally[op].odd, c += tally[op].ourClocks, o += tally[op].theirClocks;
			for (int i = 0; i < 7; i++) {
				bad[i] += tally[op].bad[i];
				if (i < 5 && tally[op].bad[i] > most) most = tally[op].bad[i], example = op;
			}
		}
		all += (int64_t) tried;
		for (unsigned op = 0; op < 65536; op++) left += m20Which[op] == row ? tally[op].known + tally[op].odd : 0;
		uint64_t const sum = bad[0] + bad[1] + bad[2] + bad[3] + bad[4];
		wrong += (int64_t) sum;
		if (!tried || (!sum && !(getenv("ALL") || (getenv("READS") && bad[6])))) continue;
		printf("%04X   %04X   %8llu %7llu | %7llu %7llu %7llu %7llu %7llu %7llu %7llu | %6.1f %6.1f  %04X\n", m20Rows[row].match, m20Rows[row].mask, (unsigned long long) tried, (unsigned long long) odd,
			(unsigned long long) bad[0], (unsigned long long) bad[1], (unsigned long long) bad[2], (unsigned long long) bad[3], (unsigned long long) bad[4], (unsigned long long) bad[5],
			(unsigned long long) bad[6], (double) c / (double) tried, (double) o / (double) tried, example);
	}
	printf("%lld tried, %lld of them left out, %lld differences\n", (long long) all, (long long) left, (long long) wrong);
	return wrong != 0;
}
