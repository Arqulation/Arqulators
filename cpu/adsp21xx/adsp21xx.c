/* Copyright (c) Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After Analog Devices' ADSP-2100 Family User's Manual, with MAME's devices/cpu/adsp2100 (BSD-3-Clause) beside it. */

// Where this follows the manual and not MAME: -1 times -1 as fractions is +1 in the 40 bits and an overflow in 32; two numbers without signs give one
// without; rounding looks at the sum, not at the product alone, for the half that goes to the even number; and IDLE waits for an interrupt.

#include "adsp21xx.h"

#include <stddef.h>
#include <string.h>

enum { Z = 1, N = 2, V = 4, C = 8, S = 16, Q = 32, MV = 64, SS = 128 };  // ASTAT
enum { BANK = 1, REVERSE = 2, STICKY = 4, SATURATE = 8, INTEGER = 16, TIMER = 32, GO = 64 };  // MSTAT
enum { PC_EMPTY = 1, PC_OVER = 2, COUNT_EMPTY = 4, COUNT_OVER = 8, STATUS_EMPTY = 16, STATUS_OVER = 32, LOOP_EMPTY = 64, LOOP_OVER = 128 };  // SSTAT
enum { ALWAYS = 15, NOT_CE = 14, NO_LOOP = 0xFFFF, WORDS = 0x3FFF };

// A program that waits goes round a short loop that only reads memory. Nothing else runs meanwhile, so once a round has left everything as it was,
// without a write and without asking the board, all further ones up to the next event do too: they are skipped.
bool adsp21WaitsRun;
enum { WAIT_NEAR = 64, WAIT_CPU = sizeof(struct Adsp21) - sizeof(int64_t) };
static struct {
	uint32_t at;                                       // where the loop starts
	bool whole;                                        // cpu and clock are of this loop
	bool busy;                                         // something was written or asked since
	int64_t clock;                                     // when the last round started, and the registers then
	uint8_t cpu[WAIT_CPU];
} wait_;

static int64_t waitTurn(uint32_t at, const void* now, int64_t clock, int64_t end) {
	if (wait_.at != at || wait_.busy) {
		wait_.at = at, wait_.whole = wait_.busy = false;
		return 0;
	}
	if (wait_.whole && !memcmp(wait_.cpu, now, WAIT_CPU)) {
		int64_t const length = clock - wait_.clock;
		wait_.whole = false;
		return end - 1 > clock && length > 0 && !adsp21WaitsRun ? (end - 1 - clock) / length * length : 0;
	}
	memcpy(wait_.cpu, now, WAIT_CPU);
	wait_.clock = clock, wait_.whole = true;
	return 0;
}

static struct Adsp21* cpu;
static const struct Adsp21Bus* bus;
static int64_t until_;
static uint16_t holdsOf[256];                          // which of the 16 conditions hold with each ASTAT

static void tableMake(void) {
	for (unsigned a = 0; a < 256; a++) {
		bool const z = a & Z, n = a & N, v = a & V, c = a & C, s = a & S, mv = a & MV;
		bool const less = n != v;
		bool const all[16] = { z, !z, !(less || z), less || z, less, !less, v, !v, c, !c, s, !s, mv, !mv, false, true };
		uint16_t bits = 0;
		for (unsigned i = 0; i < 16; i++) {
			bits |= (uint16_t) (all[i] << i);
		}
		holdsOf[a] = bits;
	}
}

// --- Its stacks ---

static void pcPush(unsigned at) {
	if (cpu->pcDepth < 16) {
		cpu->pcs[cpu->pcDepth++] = (uint16_t) at;
		cpu->sstat &= (uint8_t) ~PC_EMPTY;
	} else {
		cpu->sstat |= PC_OVER;
	}
}

static unsigned pcPop(void) {
	if (cpu->pcDepth && !--cpu->pcDepth) {
		cpu->sstat |= PC_EMPTY;
	}
	return cpu->pcs[cpu->pcDepth & 15];
}

static void counterPush(void) {
	if (cpu->counterDepth < 4) {
		cpu->counters[cpu->counterDepth++] = cpu->counter;
		cpu->sstat &= (uint8_t) ~COUNT_EMPTY;
	} else {
		cpu->sstat |= COUNT_OVER;
	}
}

static void counterPop(void) {
	if (cpu->counterDepth && !--cpu->counterDepth) {
		cpu->sstat |= COUNT_EMPTY;
	}
	cpu->counter = cpu->counters[cpu->counterDepth & 3];
}

static void loopPush(uint32_t what) {
	if (cpu->loopDepth < 4) {
		cpu->loops[cpu->loopDepth++] = what;
		cpu->loop = (uint16_t) (what >> 4);
		cpu->sstat &= (uint8_t) ~LOOP_EMPTY;
	} else {
		cpu->sstat |= LOOP_OVER;
	}
}

static void loopPop(void) {
	if (cpu->loopDepth) {
		cpu->loopDepth--;
		cpu->sstat |= cpu->loopDepth ? 0 : LOOP_EMPTY;
		cpu->loop = cpu->loopDepth ? (uint16_t) (cpu->loops[cpu->loopDepth - 1] >> 4) : NO_LOOP;
	}
}

static bool goesBack;  // by a jump, not by a loop of its own: those count

static void modeSet(unsigned mode) {
	unsigned const changed = cpu->mstat ^ mode;
	cpu->mstat = (uint8_t) mode;
	if (changed & BANK) {
		struct Adsp21Set const set = cpu->own;
		cpu->own = cpu->other, cpu->other = set;
	}
	if (changed & TIMER && bus->timer) {
		bus->timer(mode & TIMER);
		wait_.busy = true;
	}
}

static void statusPush(void) {
	if (cpu->statusDepth < 4) {
		uint16_t* const to = cpu->statuses[cpu->statusDepth++];
		to[0] = cpu->mstat, to[1] = cpu->imask, to[2] = cpu->astat;
		cpu->sstat &= (uint8_t) ~STATUS_EMPTY;
	} else {
		cpu->sstat |= STATUS_OVER;
	}
}

static void interruptsLook(void);

static void statusPop(void) {
	if (cpu->statusDepth && !--cpu->statusDepth) {
		cpu->sstat |= STATUS_EMPTY;
	}
	const uint16_t* const from = cpu->statuses[cpu->statusDepth & 3];
	modeSet(from[0]);
	cpu->imask = from[1], cpu->astat = (uint8_t) from[2];
	interruptsLook();
}

static void interruptsLook(void) {
	enum { EDGES = 0xFF };
	static const struct { uint8_t line, edge; } orders[2][10] = { {  // the first comes before the others; edge: the bit of ICNTL that makes it act on edges
		{ ADSP21_IRQ2, 4 }, { ADSP21_SPORT0_OUT, 0xFF }, { ADSP21_SPORT0_IN, 0xFF }, { ADSP21_IRQ1, 2 }, { ADSP21_IRQ0, 1 }, { ADSP21_TIMER, 0xFF },
	}, {
		{ ADSP21_IRQ2, 4 }, { ADSP21_IRQL1, 0 }, { ADSP21_IRQL0, 0 }, { ADSP21_SPORT0_OUT, 0xFF }, { ADSP21_SPORT0_IN, 0xFF }, { ADSP21_IRQE, 0xFF },
		{ ADSP21_BDMA, 0xFF }, { ADSP21_IRQ1, 2 }, { ADSP21_IRQ0, 1 }, { ADSP21_TIMER, 0xFF },
	} };
	if (!cpu->imask || cpu->masked || !(cpu->lines | cpu->latched)) {
		return;
	}
	unsigned const count = cpu->is2181 ? 10 : 6, all = (1u << count) - 1;
	for (unsigned i = 0; i < count; i++) {
		unsigned const line = orders[cpu->is2181][i].line, edge = orders[cpu->is2181][i].edge, bit = 1u << line;
		bool const byEdge = edge == EDGES || cpu->icntl & edge || (cpu->isSerial && line < ADSP21_IRQ2);
		if (cpu->imask & 1u << (count - 1) >> i && (byEdge ? cpu->latched : cpu->lines) & bit) {
			cpu->latched &= (uint16_t) ~bit;
			pcPush(cpu->pc);
			statusPush();
			cpu->pc = (uint16_t) (4 + 4 * i), cpu->idle = 0;
			cpu->imask &= (uint16_t) ~(cpu->icntl & 0x10 ? all >> i : all);
			return;
		}
	}
}

static inline bool holds(unsigned what) {
	if (what != NOT_CE) {
		return holdsOf[cpu->astat] >> what & 1;
	}
	int const left = cpu->counter - 1;
	cpu->counter = (uint16_t) (left & WORDS);
	if (left > 0) {
		return true;
	}
	counterPop();
	return false;
}

// --- Memory ---

static uint16_t otherRead(unsigned at) {
	uint16_t const data = bus->readOther((uint16_t) at);
	wait_.busy = true;
	return data;
}

static uint32_t otherProgram(unsigned at) {
	uint32_t const data = bus->programRead ? bus->programRead((uint16_t) at) : 0;
	wait_.busy = true;
	return data;
}

static inline uint16_t dataRead(unsigned at) {
	unsigned const page = at >> ADSP21_PAGE, n = at & ((1 << ADSP21_PAGE) - 1);
	return bus->shared[page] ? (uint16_t) (bus->shared[page][n] >> 8) : bus->read[page] ? bus->read[page][n] : otherRead(at);
}

static inline void dataWrite(unsigned at, uint16_t data) {
	unsigned const page = at >> ADSP21_PAGE, n = at & ((1 << ADSP21_PAGE) - 1);
	if (bus->shared[page]) {
		uint32_t* const to = &bus->shared[page][n];
		*to = (*to & 0xFF) | (uint32_t) data << 8;
	} else if (bus->write[page]) {
		bus->write[page][n] = data;
	} else {
		bus->writeOther((uint16_t) at, data);
	}
	wait_.busy = true;
}

static inline uint32_t programRead(unsigned at) {
	const uint32_t* const page = bus->program[at >> ADSP21_PAGE];
	return page ? page[at & ((1 << ADSP21_PAGE) - 1)] : otherProgram(at);
}

static void programWrite(unsigned at, uint32_t data) {
	uint32_t* const page = bus->program[at >> ADSP21_PAGE];
	if (page) {
		page[at & ((1 << ADSP21_PAGE) - 1)] = data;
	} else if (bus->programWrite) {
		bus->programWrite((uint16_t) at, data);
	}
	wait_.busy = true;
}

static inline void indexStep(unsigned n, unsigned by) {
	int i = (cpu->i[n] + cpu->m[by]) & WORDS, length = cpu->l[n];
	if (length) {
		int const base = cpu->base[n];
		i += i < base ? length : i >= base + length ? -length : 0;
	}
	cpu->i[n] = (uint16_t) (i & WORDS);
}

static void baseSet(struct Adsp21* p, unsigned n) {   // a ring begins at a multiple of the power of two that it fits into
	unsigned size = 1;
	while (size < p->l[n]) {
		size <<= 1;
	}
	p->base[n] = (uint16_t) (p->i[n] & ~(size - 1) & WORDS);
}

static inline unsigned reversed(unsigned at) {
	unsigned back = 0;
	for (unsigned i = 0; i < 14; i++) {
		back |= (at >> i & 1) << (13 - i);
	}
	return back;
}

// The four bits of an instruction that choose an address register and its step; `second`: the second address generator
static inline unsigned placeOf(uint32_t op, bool second) {
	unsigned const at = cpu->i[(op >> 2 & 3) | (second ? 4 : 0)];
	return !second && cpu->mstat & REVERSE ? reversed(at) : at;
}

static inline void placeStep(uint32_t op, bool second) {
	unsigned const half = second ? 4 : 0;
	indexStep((op >> 2 & 3) | half, (op & 3) | half);
}

static inline uint16_t byIndexRead(uint32_t op, bool second) {
	uint16_t const data = dataRead(placeOf(op, second));
	placeStep(op, second);
	return data;
}

static inline void byIndexWrite(uint32_t op, bool second, uint16_t data) {
	dataWrite(placeOf(op, second), data);
	placeStep(op, second);
}

static inline uint16_t byIndexProgram(uint32_t op) {
	uint32_t const word = programRead(placeOf(op, true));
	placeStep(op, true);
	cpu->px = (uint8_t) word;
	return (uint16_t) (word >> 8);
}

static inline void byIndexProgramWrite(uint32_t op, uint16_t data) {
	programWrite(placeOf(op, true), (uint32_t) data << 8 | cpu->px);
	placeStep(op, true);
}

// --- Registers by their numbers ---

static inline uint16_t dataReg(unsigned n) {
	const struct Adsp21Set* const r = &cpu->own;
	switch (n) {
	case 0: case 1: return r->ax[n];
	case 2: case 3: return r->mx[n & 1];
	case 4: case 5: return r->ay[n & 1];
	case 6: case 7: return r->my[n & 1];
	case 8: return r->si;
	case 9: return (uint16_t) r->se;
	case 10: return r->ar;
	case 11: return (uint16_t) r->mr;
	case 12: return (uint16_t) (r->mr >> 16);
	case 13: return (uint16_t) (r->mr >> 32);
	case 14: return (uint16_t) r->sr;
	default: return (uint16_t) (r->sr >> 16);
	}
}

static inline void dataRegSet(unsigned n, uint16_t data) {
	struct Adsp21Set* const r = &cpu->own;
	switch (n) {
	case 0: case 1: r->ax[n] = data; break;
	case 2: case 3: r->mx[n & 1] = data; break;
	case 4: case 5: r->ay[n & 1] = data; break;
	case 6: case 7: r->my[n & 1] = data; break;
	case 8: r->si = data; break;
	case 9: r->se = (int8_t) data; break;
	case 10: r->ar = data; break;
	case 11: r->mr = (r->mr & ~(int64_t) 0xFFFF) | data; break;
	case 12: r->mr = (int64_t) (int16_t) data * 65536 + (r->mr & 0xFFFF); break;
	case 13: r->mr = (int64_t) (int8_t) data * 4294967296 + (r->mr & 0xFFFFFFFF); break;
	case 14: r->sr = (r->sr & 0xFFFF0000) | data; break;
	default: r->sr = (r->sr & 0xFFFF) | (uint32_t) data << 16; break;
	}
}

static uint16_t reg(unsigned group, unsigned n) {
	if (!group) {
		return dataReg(n);
	}
	if (group < 3) {
		unsigned const at = (n & 3) | (group == 2 ? 4 : 0);
		return n >> 2 == 0 ? cpu->i[at] : n >> 2 == 1 ? (uint16_t) cpu->m[at] : n >> 2 == 2 ? cpu->l[at]
			: cpu->is2181 && group == 1 && n >= 14 ? cpu->overlays[n & 1] : 0;
	}
	switch (n) {
	case 0: return cpu->astat;
	case 1: return cpu->mstat;
	case 2: return cpu->sstat;
	case 3: return cpu->imask;
	case 4: return cpu->icntl;
	case 5: return cpu->counter;
	case 6: return (uint16_t) cpu->own.sb;
	case 7: return cpu->px;
	case 15: return (uint16_t) pcPop();
	default: return 0;                                 // (nothing is ever sent to it)
	}
}

static void regSet(unsigned group, unsigned n, uint16_t data) {
	if (!group) {
		dataRegSet(n, data);
		return;
	}
	if (group < 3) {
		unsigned const at = (n & 3) | (group == 2 ? 4 : 0);
		switch (n >> 2) {
		case 0:
			cpu->i[at] = data & WORDS;
			baseSet(cpu, at);
			break;
		case 1: cpu->m[at] = (int16_t) ((data & WORDS) - (data & 0x2000 ? 0x4000 : 0)); break;
		case 2:
			cpu->l[at] = data & WORDS;
			baseSet(cpu, at);
			break;
		default:
			if (cpu->is2181 && group == 1 && n >= 14) {
				cpu->overlays[n & 1] = (uint8_t) (data & 15);
				if (bus->overlaid) {
					bus->overlaid();
				}
				wait_.busy = true;
			}
			break;
		}
		return;
	}
	switch (n) {
	case 0: cpu->astat = (uint8_t) data; break;
	case 1: modeSet(data & 0x7F); break;
	case 3:
		cpu->imask = data & (cpu->is2181 ? 0x3FF : 0x3F);
		interruptsLook();
		break;
	case 4:
		cpu->icntl = data & 0x1F;
		interruptsLook();
		break;
	case 5:
		counterPush();
		cpu->counter = data & WORDS;
		break;
	case 6: cpu->own.sb = (int8_t) ((data & 0x1F) - (data & 0x10 ? 0x20 : 0)); break;
	case 7: cpu->px = (uint8_t) data; break;
	case 9: case 11:
		if (bus->sent) {
			bus->sent(n == 11, data);
			wait_.busy = true;
		}
		break;
	case 12: {                                         // interrupts taken back, and made
		static const uint8_t lines[2][8] = {
			{ ADSP21_TIMER, ADSP21_IRQ0, ADSP21_IRQ1, ADSP21_SPORT0_IN, ADSP21_SPORT0_OUT, ADSP21_IRQ2 },
			{ ADSP21_TIMER, ADSP21_IRQ0, ADSP21_IRQ1, ADSP21_BDMA, ADSP21_IRQE, ADSP21_SPORT0_IN, ADSP21_SPORT0_OUT, ADSP21_IRQ2 },
		};
		unsigned const count = cpu->is2181 ? 8 : 6;
		for (unsigned i = cpu->is2181 ? 0 : 1; i < count; i++) {
			unsigned const line = lines[cpu->is2181][i];
			cpu->latched &= (uint16_t) ~((data >> i & 1) << line);
			cpu->latched |= (uint16_t) ((data >> (count + i) & 1) << line);
		}
		interruptsLook();
		break;
	}
	case 13: cpu->counter = data & WORDS; break;
	case 15: pcPush(data & WORDS); break;
	default: break;
	}
}

// --- What it works out ---

static inline uint16_t firstOf(unsigned n, bool forMac) {  // the first number of the adder or the multiplier
	return n < 2 ? (forMac ? cpu->own.mx[n] : cpu->own.ax[n]) : dataReg(n == 2 ? 10 : n + 8);
}

static inline uint16_t secondOf(unsigned n, bool forMac) {
	const struct Adsp21Set* const r = &cpu->own;
	return n < 2 ? (forMac ? r->my[n] : r->ay[n]) : n == 2 ? (forMac ? r->mf : r->af) : 0;
}

static uint16_t aluOf(uint32_t op, unsigned y) {
	unsigned const x = firstOf(op >> 8 & 7, false), carry = cpu->astat >> 3 & 1;
	unsigned flags = cpu->astat & (cpu->mstat & STICKY ? ~(unsigned) (C | N | Z) : ~(unsigned) (C | V | N | Z));
	unsigned a = x, b = y, more = 0, result;
	bool adds = true;
	switch (op >> 13 & 15) {
	case 0: result = y, adds = false; break;
	case 1: a = y, b = 0, more = 1; break;
	case 2: more = carry; break;
	case 3: break;
	case 4: result = y ^ 0xFFFF, adds = false; break;
	case 5: a = 0, b = y ^ 0xFFFF, more = 1; break;
	case 6: b = y ^ 0xFFFF, more = carry; break;
	case 7: b = y ^ 0xFFFF, more = 1; break;
	case 8:                                            // Y - 1: its carry is a borrow
		a = y, b = 0xFFFF;
		break;
	case 9: a = y, b = x ^ 0xFFFF, more = 1; break;
	case 10: a = y, b = x ^ 0xFFFF, more = carry; break;
	case 11: result = x ^ 0xFFFF, adds = false; break;
	case 12: result = x & y, adds = false; break;
	case 13: result = x | y, adds = false; break;
	case 14: result = x ^ y, adds = false; break;
	default:                                           // ABS
		flags &= ~(unsigned) S;
		flags |= x & 0x8000 ? S : 0;
		flags |= !x ? Z : x == 0x8000 ? N | V : 0;
		cpu->astat = (uint8_t) flags;
		return (uint16_t) (x & 0x8000 ? 0x10000 - x : x);
	}
	if (adds) {
		result = a + b + more;
		flags |= result >> 16 ? C : 0;
		flags |= ~(a ^ b) & (a ^ result) & 0x8000 ? V : 0;
	}
	flags |= result & 0x8000 ? N : 0;
	flags |= result & 0xFFFF ? 0 : Z;
	cpu->astat = (uint8_t) flags;
	return (uint16_t) result;
}

static uint16_t alu(uint32_t op) {
	return aluOf(op, secondOf(op >> 11 & 3, false));
}

static void arSet(uint16_t result) {
	cpu->own.ar = cpu->mstat & SATURATE && cpu->astat & V ? cpu->astat & C ? 0x8000 : 0x7FFF : result;
}

static void aluToAr(uint32_t op) {
	arSet(alu(op));
}

static bool mac(uint32_t op, bool squares, int64_t* result) {  // false: it is a NOP
	unsigned const how = op >> 13 & 15;
	if (!how) {
		return false;
	}
	uint16_t const x = firstOf(op >> 8 & 7, true), y = squares ? x : secondOf(op >> 11 & 3, true);
	bool const rounds = how < 4, plainX = !rounds && how & 2, plainY = !rounds && how & 1;
	unsigned const kind = rounds ? how : how >> 2;     // 1 the product alone, 2 added, 3 taken away
	int64_t const product = (int64_t) (plainX ? x : (int16_t) x) * (plainY ? y : (int16_t) y) * (cpu->mstat & INTEGER ? 1 : 2);
	int64_t sum = kind == 1 ? product : kind == 2 ? cpu->own.mr + product : cpu->own.mr - product;
	if (rounds) {
		bool const half = (sum & 0xFFFF) == 0x8000;
		sum += 0x8000;
		sum &= half ? ~(int64_t) 0x10000 : -1;
	}
	*result = (int64_t) ((uint64_t) sum << 24) >> 24;
	return true;
}

static void macToMr(uint32_t op, bool squares) {
	int64_t sum;
	if (mac(op, squares, &sum)) {
		int64_t const top = sum >> 31;
		cpu->own.mr = sum;
		cpu->astat = (uint8_t) ((cpu->astat & ~MV) | (top && top != -1 ? MV : 0));
	}
}

static void macToMf(uint32_t op, bool squares) {
	int64_t sum;
	if (mac(op, squares, &sum)) {
		cpu->own.mf = (uint16_t) (sum >> 16);
	}
}

static inline void compute(uint32_t op, bool toFeedback) {  // the adder or the multiplier, as bit 17 says
	if (op & 0x20000) {
		if (toFeedback) {
			cpu->own.af = alu(op);
		} else {
			aluToAr(op);
		}
	} else if (toFeedback) {
		macToMf(op, false);
	} else {
		macToMr(op, false);
	}
}

// What only the 2181 has: a number with one bit set, or all but one, for the adder, and squares for the multiplier
static void computeAlone(uint32_t op) {
	if (!cpu->is2181 || !(op & 0x10)) {
		compute(op, op & 0x40000);
	} else if (op & 0x20000) {
		uint16_t const bit = (uint16_t) (1u << ((op >> 6 & 3) | (op >> 9 & 12)));
		uint16_t const result = aluOf(op, op & 0x20 ? (uint16_t) ~bit : bit);
		if (op & 0x40000) {
			cpu->own.af = result;
		} else {
			arSet(result);
		}
	} else {
		bool const squares = !(op & 0x18E0);
		if (op & 0x40000) {
			macToMf(op, squares);
		} else {
			macToMr(op, squares);
		}
	}
}

static inline int signs(int32_t of) {                  // how many bits after the first are like it
	uint32_t const n = (uint32_t) (of < 0 ? ~of : of);
	return n ? __builtin_clz(n) - 1 : 31;
}

static void shift(uint32_t op, int by) {
	struct Adsp21Set* const r = &cpu->own;
	unsigned const n = op >> 8 & 7, how = op >> 11 & 15;
	uint16_t const x = n < 2 ? r->si : dataReg(n == 2 ? 10 : n + 8);
	uint32_t result;
	if (how < 12) {
		bool const isHigh = !(how & 2), isSigned = how >> 2 == 1;
		uint32_t const from = isHigh ? (uint32_t) x << 16 : isSigned ? (uint32_t) (int16_t) x : x;
		if (how >= 8) {                                // NORM: by as much as EXP has found, the other way
			if (isHigh && by > 0) {                    // (after an overflow the carry is the sign)
				int32_t const carried = (int32_t) (from >> 1 | (uint32_t) (cpu->astat & C) << 28);
				result = (uint32_t) (carried >> (by > 32 ? 31 : by - 1));
			} else {
				result = by > 0 ? by < 32 ? from >> by : 0 : by > -32 ? from << -by : 0;
			}
		} else if (by > 0) {
			result = by < 32 ? from << by : 0;
		} else if (isSigned) {
			result = (uint32_t) ((int32_t) from >> (by > -32 ? -by : 31));
		} else {
			result = by > -32 ? from >> -by : 0;
		}
		r->sr = how & 1 ? r->sr | result : result;
		return;
	}
	int32_t const number = (int16_t) x;
	switch (how) {
	case 13:                                           // EXP (HIX)
		if (cpu->astat & V) {
			r->se = 1;
			cpu->astat = (uint8_t) (number < 0 ? cpu->astat & ~SS : cpu->astat | SS);
			break;
		}
		// fall through
	case 12:                                           // EXP (HI)
		cpu->astat = (uint8_t) (number < 0 ? cpu->astat | SS : cpu->astat & ~SS);
		r->se = (int8_t) (16 - signs(number));
		break;
	case 14:                                           // EXP (LO): goes on where the high word was nothing but signs
		if (r->se == -15) {
			uint32_t const rest = (cpu->astat & SS ? ~(uint32_t) x : x) & 0xFFFF;
			r->se = (int8_t) -(rest ? __builtin_clz(rest) - 1 : 31);
		}
		break;
	default: {                                         // EXPADJ: the greatest of a block
		int const exponent = 16 - signs(number);
		r->sb = (int8_t) (exponent > r->sb ? exponent : r->sb);
		break;
	}
	}
}

// --- The program ---

static void divide(uint32_t op, bool isFirst) {
	struct Adsp21Set* const r = &cpu->own;
	unsigned const x = firstOf(op >> 8 & 7, false);
	unsigned sign, high;
	if (isFirst) {                                     // DIVS
		high = secondOf(op >> 11 & 3, false);
		sign = x ^ high;
	} else {
		high = cpu->astat & Q ? r->af + x : r->af - x;
		sign = x ^ high;
	}
	cpu->astat = (uint8_t) ((cpu->astat & ~Q) | (sign & 0x8000 ? Q : 0));
	r->af = (uint16_t) (high << 1 | r->ay[0] >> 15);
	r->ay[0] = (uint16_t) (r->ay[0] << 1 | (isFirst ? sign >> 15 & 1 : ~sign >> 15 & 1));
}

static void modesChange(uint32_t op) {
	static const uint8_t modes[8] = { 0, GO, BANK, REVERSE, STICKY, SATURATE, INTEGER, TIMER };  // two bits each: the upper one to change it, the lower one to what
	unsigned mode = cpu->mstat;
	for (unsigned i = 1; i < 8; i++) {
		unsigned const how = op >> 2 * i & 3;
		mode = how & 2 ? how & 1 ? mode | modes[i] : mode & ~(unsigned) modes[i] : mode;
	}
	modeSet(mode);
}

static void one(void) {
	unsigned const at = cpu->pc;
	uint32_t const op = programRead(at);
	cpu->pc = (at + 1) & WORDS;
	if (at == cpu->loop) {                             // the last one of a loop
		if (holds(cpu->loops[(cpu->loopDepth - 1) & 3] & 15)) {
			cpu->pc = cpu->pcs[(cpu->pcDepth ? cpu->pcDepth - 1 : 0) & 15];
		} else {
			loopPop();
			pcPop();
		}
	}
	unsigned const to = op >> 4 & 15, from = op & 15;
	switch (op >> 20) {
	case 0x0:
		switch (op >> 16 & 15) {
		case 0x1:                                      // the 2181's ports
			if (cpu->is2181) {
				wait_.busy = true;
				if (op & 0x8000) {
					if (bus->portWrite) {
						bus->portWrite(op >> 4 & 0x7FF, dataReg(from));
					}
				} else {
					dataRegSet(from, bus->portRead ? bus->portRead(op >> 4 & 0x7FF) : 0xFFFF);
				}
			}
			break;
		case 0x2:                                      // (its flags go nowhere on these boards)
			if (op & 0x8000) {
				cpu->idle = 1;
				interruptsLook();
			} else {
				holds(from);
			}
			break;
		case 0x3:                                      // by the flag that comes in, which is 0
			if (!(op & 2)) {
				if (op & 1) {
					pcPush(cpu->pc);
				}
				cpu->pc = (uint16_t) ((op >> 4 & 0xFFF) | (op >> 2 & 3) << 12);
			}
			break;
		case 0x4:
			if (op & 16) {
				pcPop();
			}
			if (op & 8) {
				loopPop();
			}
			if (op & 4) {
				counterPop();
			}
			if (op & 2) {
				op & 1 ? statusPop() : statusPush();
			}
			if (cpu->is2181 && op & 0x40) {            // DIS INTS and ENA INTS
				cpu->masked = !(op & 0x20);
				interruptsLook();
			}
			break;
		case 0x5:                                      // MR kept within 32 bits
			if (cpu->astat & MV) {
				cpu->own.mr = cpu->own.mr < 0 ? -2147483648ll : 2147483647ll;
			}
			break;
		case 0x6: divide(op, true); break;
		case 0x7: divide(op, false); break;
		case 0x9: placeStep(op, op & 16); break;
		case 0xA:
			if (holds(from)) {
				cpu->pc = (uint16_t) pcPop();
				if (op & 16) {
					statusPop();
				}
			}
			break;
		case 0xB:
			if (holds(from)) {
				if (op & 16) {
					pcPush(cpu->pc);
				}
				cpu->pc = cpu->i[4 + (op >> 6 & 3)];
			}
			break;
		case 0xC: modesChange(op); break;
		case 0xD: regSet(op >> 10 & 3, to, reg(op >> 8 & 3, from)); break;
		case 0xE:
			if (holds(from)) {
				shift(op, cpu->own.se);
			}
			break;
		case 0xF: shift(op, (int8_t) op); break;
		default: break;
		}
		break;
	case 0x1:
		switch (op >> 18 & 3) {
		case 0:                                        // the shifter and a move
			if (!(op & 0x30000)) {
				uint16_t const data = dataReg(from);   // (MAME moves what the shifter has just worked out)
				shift(op, cpu->own.se);
				dataRegSet(to, data);
			} else if (op & 0x8000) {
				uint16_t const data = dataReg(to);
				if ((op >> 16 & 3) == 1) {
					byIndexProgramWrite(op, data);
				} else {
					byIndexWrite(op, op >> 16 & 1, data);
				}
				shift(op, cpu->own.se);
			} else {
				shift(op, cpu->own.se);
				dataRegSet(to, (op >> 16 & 3) == 1 ? byIndexProgram(op) : byIndexRead(op, op >> 16 & 1));
			}
			break;
		case 1:                                        // DO UNTIL
			loopPush(op & 0x3FFFF);
			pcPush(cpu->pc);
			break;
		default:                                       // JUMP and CALL
			if (holds(from)) {
				if (op & 0x40000) {
					pcPush(cpu->pc);
				}
				cpu->pc = op >> 4 & WORDS;
				goesBack = at - cpu->pc <= WAIT_NEAR;
				if (cpu->pc == at && !(op & 0x40000) && from != NOT_CE) {  // it waits for an interrupt
					cpu->clock = until_ - 1;
				}
			}
			break;
		}
		break;
	case 0x2:
		if (cpu->is2181 && (op & 0xE00FF) == 0xA00AA) {
			alu(op);                                   // for its flags alone
		} else if (op & 0x80000) {
			uint16_t const data = dataReg(from);
			compute(op, op & 0x40000);
			dataRegSet(to, data);
		} else if (holds(from)) {
			computeAlone(op);
		}
		break;
	case 0x3: regSet(op >> 18 & 3, from, (uint16_t) ((op >> 4 & WORDS) | (op & 0x20000 ? 0xC000 : 0))); break;
	case 0x4: dataRegSet(from, (uint16_t) (op >> 4)); break;
	case 0x5:
		if (op & 0x80000) {
			byIndexProgramWrite(op, dataReg(to));
			compute(op, op & 0x40000);
		} else {
			compute(op, op & 0x40000);
			dataRegSet(to, byIndexProgram(op));
		}
		break;
	case 0x6: case 0x7:
		if (op & 0x80000) {
			byIndexWrite(op, op & 0x100000, dataReg(to));
			compute(op, op & 0x40000);
		} else {
			compute(op, op & 0x40000);
			dataRegSet(to, byIndexRead(op, op & 0x100000));
		}
		break;
	case 0x8: regSet(op >> 18 & 3, from, dataRead(op >> 4 & WORDS)); break;
	case 0x9: dataWrite(op >> 4 & WORDS, reg(op >> 18 & 3, from)); break;
	case 0xA: byIndexWrite(op, false, (uint16_t) (op >> 4)); break;
	case 0xB: byIndexWrite(op, true, (uint16_t) (op >> 4)); break;
	default: {                                         // both memories at once
		compute(op, false);
		uint16_t const data = byIndexRead(op, false), number = byIndexProgram(op >> 4);
		struct Adsp21Set* const r = &cpu->own;
		*(op & 0x80000 ? &r->mx[op >> 18 & 1] : &r->ax[op >> 18 & 1]) = data;
		*(op & 0x200000 ? &r->my[op >> 20 & 1] : &r->ay[op >> 20 & 1]) = number;
		break;
	}
	}
}

void adsp21Power(struct Adsp21* p) {
	memset(p, 0, sizeof(*p));
	p->loop = NO_LOOP, p->sstat = PC_EMPTY | COUNT_EMPTY | STATUS_EMPTY | LOOP_EMPTY;
	if (!holdsOf[0]) {
		tableMake();
	}
}

void adsp21Reset(struct Adsp21* p) {
	if (p->mstat & BANK) {
		struct Adsp21Set const set = p->own;
		p->own = p->other, p->other = set;
	}
	p->pc = 0, p->loop = NO_LOOP;
	p->mstat = 0, p->sstat = PC_EMPTY | COUNT_EMPTY | STATUS_EMPTY | LOOP_EMPTY;
	p->pcDepth = p->loopDepth = p->counterDepth = p->statusDepth = 0;
	p->imask = 0, p->idle = 0, p->lines = 0, p->latched = 0, p->isSerial = 0;
	p->masked = 0, p->overlays[0] = p->overlays[1] = 0;
}

void adsp21Boot(uint32_t* program, const uint8_t* rom) {
	unsigned const words = (rom[3] + 1u) * 8;
	for (unsigned i = 0; i < words; i++) {
		program[i] = (uint32_t) rom[4 * i] << 16 | (uint32_t) rom[4 * i + 1] << 8 | rom[4 * i + 2];
	}
}

void adsp21Run(struct Adsp21* p, const struct Adsp21Bus* b, int64_t until) {
	if (p->clock >= until) {
		return;
	}
	cpu = p, bus = b, until_ = until;
	wait_.whole = false, wait_.busy = true, goesBack = false;
	interruptsLook();
	while (cpu->clock < until_) {
		if (cpu->idle) {
			cpu->clock = until_;
			break;
		}
		one();
		cpu->clock++;
		if (goesBack) {
			size_t const clock = sizeof(cpu->clock);
			_Static_assert(offsetof(struct Adsp21, clock) == 0, "the clock comes first");
			goesBack = false;
			cpu->clock += waitTurn(cpu->pc, (const char*) cpu + clock, cpu->clock, until_);
		}
	}
}

void adsp21Stop(void) {
	until_ = 0;
}

void adsp21Irq(struct Adsp21* p, enum Adsp21Line line, bool on) {
	uint16_t const bit = (uint16_t) (1u << line);
	p->latched |= on && !(p->lines & bit) ? bit : 0;
	p->lines = (uint16_t) (on ? p->lines | bit : p->lines & ~bit);
}

void adsp21Index(struct Adsp21* p, unsigned n, unsigned at) {
	p->i[n & 7] = at & WORDS;
	baseSet(p, n & 7);
}

bool adsp21Auto(struct Adsp21* p, unsigned n, unsigned m, uint16_t* at) {
	n &= 7, m &= 7;
	*at = p->i[n];
	int const next = p->i[n] + p->m[m], length = p->l[n], base = p->base[n];
	bool const again = length && (next < base || next >= base + length);
	p->i[n] = (uint16_t) ((again ? next < base ? next + length : next - length : next) & WORDS);
	return again;
}

void adsp21Frame(struct Adsp21* p, int64_t cycles) {
	p->clock -= cycles;
}

void adsp21Loaded(struct Adsp21* p) {
	if (!holdsOf[0]) {
		tableMake();
	}
	p->pc &= WORDS, p->counter &= WORDS;
	for (unsigned i = 0; i < 8; i++) {
		p->i[i] &= WORDS, p->l[i] &= WORDS, p->base[i] &= WORDS;
	}
	for (unsigned i = 0; i < 16; i++) {
		p->pcs[i] &= WORDS;
	}
	p->pcDepth = p->pcDepth > 16 ? 16 : p->pcDepth, p->loopDepth = p->loopDepth > 4 ? 4 : p->loopDepth;
	p->counterDepth = p->counterDepth > 4 ? 4 : p->counterDepth, p->statusDepth = p->statusDepth > 4 ? 4 : p->statusDepth;
	p->loop = p->loopDepth ? p->loop : NO_LOOP;
	p->is2181 &= 1, p->masked &= 1, p->overlays[0] &= 15, p->overlays[1] &= 15;
	unsigned const lines = p->is2181 ? 0x3FF : 0x3F;
	p->imask &= lines, p->lines &= lines, p->latched &= lines;
	p->mstat &= 0x7F, p->icntl &= 0x1F, p->idle &= 1, p->isSerial &= 1;
}
