/* Copyright (c) R. Belmont, Karl Stenerud
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 * After MAME 0.289's src/devices/cpu/m37710 (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// The M37702's steps (m37702.h has its state and says how this is included).

#include "m37702.h"

#include <stddef.h>
#include <string.h>

enum { C = 1, Z = 2, I = 4, D = 8, X = 16, M = 32, V = 64, N = 128 };
enum { RAM = 0x80, RAM_SIZE = 0x200, TIMERS = 8, CONVERTER = 8, ASKS = 16, SPACE = 0xFFFFFF };
enum { VECTOR_ASKS = 0xFFD6, VECTOR_BREAK = 0xFFFA, VECTOR_DIVISION = 0xFFFC, VECTOR_RESET = 0xFFFE };

#ifndef M37702_LIKE_MAME
#define M37702_LIKE_MAME false
#endif

static bool stopped;
static bool touched;                      // it has written, or read what isn't memory, since its round of a loop began (roundEnds)

// --- What is inside ---

static void soonest(struct M37702* p) {
	p->next = INT64_MAX;
	for (unsigned n = 0; n <= CONVERTER; n++) {
		p->next = p->due[n] < p->next ? p->due[n] : p->next;
	}
}
static void timerStart(struct M37702* p, unsigned n) {
	static const uint16_t scales[4] = { 1, 8, 32, 256 };
	uint8_t const mode = p->modes[n];
	if ((mode & 3) == 0 && (p->count[n] || mode & 0xC0)) {  // (one that would interrupt it all the time is left out, as in MAME)
		p->period[n] = scales[mode >> 6] * (p->count[n] + 1u);
		p->due[n] = p->clock + p->period[n];
	}
}
static int64_t conversion(uint8_t control) {
	return 57 * (control & 0x80 ? 2 : 4);
}
static void timersEnd(struct M37702* p, const struct M37702Bus* b) {
	int64_t const now = p->clock + p->likeMame;
	for (unsigned n = 0; n < TIMERS; n++) {
		if (p->due[n] <= now) {
			p->due[n] += ((now - p->due[n]) / p->period[n] + 1) * p->period[n];
			M37702_NAME(Ask)(p, (enum M37702Ask) (M37702_A0 - n));
		}
	}
	while (p->due[CONVERTER] <= now) {
		unsigned const input = p->converter & 7;
		p->levels[input] = b->level ? b->level(input) : 0;
		if (p->converter & 0x10) {
			p->converter = (uint8_t) ((p->converter & 0xF8) | ((input + 1) & 7));
		}
		if (p->converter & 8 || (p->converter & 0x10 && input != (p->sweep & 3) * 2u + 1)) {
			p->due[CONVERTER] += conversion(p->converter);
		} else {
			p->due[CONVERTER] = INT64_MAX;
			p->converter &= 0xBF;
			M37702_NAME(Ask)(p, M37702_CONVERTED);
		}
	}
	soonest(p);
}
void M37702_NAME(Tick)(struct M37702* p, unsigned timer) {
	if (p->runs >> timer & 1 && (p->modes[timer] & 3) == 1) {
		bool const up = timer < 5 && (p->modes[timer] & 0x10 ? p->pins : p->up) >> timer & 1;
		p->count[timer] = (uint16_t) (p->count[timer] + (up ? 1 : -1));
	}
}

static const uint8_t askOf[16] = {        // by the registers from 70 on
	M37702_CONVERTED, M37702_SENT0, M37702_GOT0, M37702_SENT1, M37702_GOT1, M37702_A0, M37702_A1, M37702_A2,
	M37702_A3, M37702_A4, M37702_B0, M37702_B1, M37702_B2, M37702_INT0, M37702_INT1, M37702_INT2,
};
static int portOf(unsigned at) {          // the registers from 2 to 14: two ports' latches, then which way their pins go
	return at < 2 || at > 0x14 || (at & 1 && at > 0x11) ? -1 : (int) ((at - 2) >> 2 << 1 | (at & 1));
}
static uint8_t registerRead(struct M37702* p, const struct M37702Bus* b, unsigned at) {
	int const port = portOf(at);
	if (port >= 0) {
		uint8_t const driven = p->driven[port];
		return (at - 2) & 2 ? driven : driven == 0xFF ? p->latch[port]
			: (uint8_t) ((p->latch[port] & driven) | ((b->in ? b->in((unsigned) port) : 0xFF) & ~driven));
	}
	if (at >= 0x70) {
		return p->lets[askOf[at - 0x70]];
	}
	if (at >= 0x46 && at < 0x5E) {
		return at >= 0x56 ? p->modes[at - 0x56] : (uint8_t) (p->count[(at - 0x46) >> 1] >> (at & 1) * 8);
	}
	if (at >= 0x20 && at < 0x30) {
		return (uint8_t) (p->levels[at >> 1 & 7] >> (at & 1) * 8);
	}
	switch (at) {
	case 0x1E: return p->converter;
	case 0x1F: return p->sweep;
	case 0x30: case 0x38: return p->serial[at >> 3 & 1][0];
	case 0x34: case 0x3C: return p->serial[at >> 3 & 1][1];
	case 0x35: case 0x3D: return p->serial[at >> 3 & 1][2];
	case 0x36: case 0x3E:  // (reading it takes it: its RI falls)
		p->serial[at >> 3 & 1][2] &= 0xF7;
		return p->got[at >> 3 & 1];
	case 0x40: return p->runs;
	case 0x44: return p->up & 0x1F;
	case 0x5E: return p->mode & 0xF7;
	case 0x61: return p->dog;
	default: return 0;
	}
}
static void registerWrite(struct M37702* p, const struct M37702Bus* b, unsigned at, uint8_t data) {
	int const port = portOf(at);
	if (port >= 0) {
		if ((at - 2) & 2) {
			p->driven[port] = data;
			return;
		}
		if (p->driven[port] && b->out) {
			b->out((unsigned) port, data & p->driven[port], p->driven[port]);
		}
		p->latch[port] = data;
		return;
	}
	if (at >= 0x70) {
		p->lets[askOf[at - 0x70]] = data;
		p->looks = 1;
		return;
	}
	if (at >= 0x46 && at < 0x56) {
		uint16_t* const count = &p->count[(at - 0x46) >> 1];
		*count = (uint16_t) (at & 1 ? (*count & 0xFF) | data << 8 : (*count & 0xFF00) | data);
		return;
	}
	if (at >= 0x56 && at < 0x5E) {
		p->modes[at - 0x56] = data;
		return;
	}
	uint8_t* const serial = p->serial[at >> 3 & 1];
	switch (at) {
	case 0x1E:
		if (data & 0x40 && !(p->converter & 0x40)) {
			p->due[CONVERTER] = p->clock + conversion(data);
			data &= data & 0x10 ? 0xF8 : 0xFF;
		} else if (!(data & 0x40)) {
			p->due[CONVERTER] = INT64_MAX;
		}
		p->converter = data;
		soonest(p);
		break;
	case 0x1F: p->sweep = data; break;
	case 0x30: case 0x38: serial[0] = data; break;
	case 0x32: case 0x3A:  // a byte to send, while it may (TE)
		if (serial[2] & 1 && b->send) {
			serial[1] &= 0xF7, serial[2] &= 0xFD;  // (TXEPT and TI fall until it's gone)
			b->send(at >> 3 & 1, data);
		}
		break;
	case 0x34: case 0x3C: serial[1] = (uint8_t) ((data & ~8) | (serial[1] & 8)); break;
	case 0x35: case 0x3D: serial[2] = (uint8_t) ((serial[2] & (data & 4 ? 0xFA : 0x0A)) | (data & 5)); break;
	case 0x40:
		for (unsigned n = 0; n < TIMERS; n++) {
			if (data & ~p->runs & 1u << n) {
				timerStart(p, n);
			} else if (!(data & 1u << n) && !p->likeMame) {
				p->due[n] = INT64_MAX;
			}
		}
		p->runs = data;
		soonest(p);
		break;
	case 0x44: p->up = data; break;
	case 0x5E: p->mode = data; break;
	case 0x61: p->dog = data; break;
	default: break;
	}
}

// --- Its memory ---

static uint16_t readSlowly(struct M37702* p, const struct M37702Bus* b, uint32_t at, uint16_t mask) {
	touched = true;
	if (at < RAM) {
		unsigned const low = mask & 0xFF ? registerRead(p, b, at) : 0, high = mask & 0xFF00 ? registerRead(p, b, at + 1) : 0;
		return (uint16_t) (high << 8 | low);
	}
	return b->readOther ? b->readOther(at, mask) : 0;
}
static void writeSlowly(struct M37702* p, const struct M37702Bus* b, uint32_t at, uint16_t data, uint16_t mask) {
	touched = true;
	if (at >= RAM) {
		if (b->writeOther) {
			b->writeOther(at, data, mask);
		}
		return;
	}
	if (mask & 0xFF) {
		registerWrite(p, b, at, (uint8_t) data);
	}
	if (mask & 0xFF00) {
		registerWrite(p, b, at + 1, (uint8_t) (data >> 8));
	}
}
static const uint8_t* source(const struct M37702* p, const struct M37702Bus* b, uint32_t at) {
	if (at - RAM < RAM_SIZE) {
		return p->ram + (at - RAM);
	}
	const uint8_t* const memory = at < 0x10000 ? b->read[at >> 8] : b->bank[at >> 16];
	return !memory ? NULL : memory + (at < 0x10000 ? at & 0xFF : at & 0xFFFF);
}
static unsigned read8(struct M37702* p, const struct M37702Bus* b, uint32_t at) {
	at &= SPACE;
	const uint8_t* const memory = source(p, b, at);
	unsigned const up = (at & 1) * 8;
	return memory ? *memory : (uint8_t) (readSlowly(p, b, at & ~1u, (uint16_t) (0xFF << up)) >> up);
}
static unsigned read16(struct M37702* p, const struct M37702Bus* b, uint32_t at) {
	at &= SPACE;
	if (at & 1) {
		unsigned const low = read8(p, b, at);
		return read8(p, b, at + 1) << 8 | low;
	}
	const uint8_t* const memory = source(p, b, at);
	return memory ? (unsigned) (memory[1] << 8 | memory[0]) : readSlowly(p, b, at, 0xFFFF);
}
static uint32_t read24(struct M37702* p, const struct M37702Bus* b, uint32_t at) {
	uint32_t const low = read16(p, b, at);
	return (uint32_t) read8(p, b, at + 2) << 16 | low;
}
static void write8(struct M37702* p, const struct M37702Bus* b, uint32_t at, unsigned data) {
	at &= SPACE;
	touched = true;
	if (at - RAM < RAM_SIZE) {
		p->ram[at - RAM] = (uint8_t) data;
	} else if (at < 0x10000 && b->write[at >> 8]) {
		b->write[at >> 8][at & 0xFF] = (uint8_t) data;
	} else {
		unsigned const up = (at & 1) * 8;
		writeSlowly(p, b, at & ~1u, (uint16_t) (data << up), (uint16_t) (0xFF << up));
	}
}
static void write16(struct M37702* p, const struct M37702Bus* b, uint32_t at, unsigned data) {
	at &= SPACE;
	if (!(at & 1) && at - RAM >= RAM_SIZE && !(at < 0x10000 && b->write[at >> 8])) {
		writeSlowly(p, b, at, (uint16_t) data, 0xFFFF);
	} else {
		write8(p, b, at, data & 0xFF);
		write8(p, b, at + 1, data >> 8 & 0xFF);
	}
}
void M37702_NAME(Map)(struct M37702Bus* b, uint32_t start, uint32_t end, const uint8_t* read, uint8_t* write) {
	for (uint32_t at = start; at <= end; at += at < 0x10000 ? 0x100 : 0x10000) {
		if (at < 0x10000) {
			b->read[at >> 8] = read ? read + (at - start) : NULL;
			b->write[at >> 8] = write ? write + (at - start) : NULL;
		} else {
			b->bank[at >> 16 & 0xFF] = read ? read + (at - start) : NULL;
		}
	}
}

static uint32_t here(struct M37702* p, unsigned bytes) {  // the next bytes of the program
	uint32_t const at = (uint32_t) p->pg << 16 | p->pc;
	p->pc = (uint16_t) (p->pc + bytes);
	return at;
}
static unsigned next8(struct M37702* p, const struct M37702Bus* b) {
	return read8(p, b, here(p, 1));
}
static unsigned next16(struct M37702* p, const struct M37702Bus* b) {
	return read16(p, b, here(p, 2));
}
static uint32_t next24(struct M37702* p, const struct M37702Bus* b) {
	return read24(p, b, here(p, 3));
}
static void push(struct M37702* p, const struct M37702Bus* b, unsigned data) {
	write8(p, b, p->s--, data & 0xFF);
}
static void pushWord(struct M37702* p, const struct M37702Bus* b, unsigned data) {
	push(p, b, data >> 8);
	push(p, b, data);
}
static void pushSized(struct M37702* p, const struct M37702Bus* b, unsigned data, bool is8) {
	if (is8) {
		push(p, b, data);
	} else {
		pushWord(p, b, data);
	}
}
static unsigned pull(struct M37702* p, const struct M37702Bus* b) {
	return read8(p, b, ++p->s);
}
static unsigned pullWord(struct M37702* p, const struct M37702Bus* b) {
	unsigned const low = pull(p, b);
	return pull(p, b) << 8 | low;
}
static unsigned pullSized(struct M37702* p, const struct M37702Bus* b, bool is8) {
	return is8 ? pull(p, b) : pullWord(p, b);
}

// --- Interrupts ---

static void enter(struct M37702* p, const struct M37702Bus* b, unsigned vector) {
	p->clock += 13;
	push(p, b, p->pg);
	pushWord(p, b, p->pc);
	push(p, b, p->level);
	push(p, b, p->flags);
	p->flags |= I;
	p->pg = 0;
	p->pc = (uint16_t) read16(p, b, vector);
}
static void look(struct M37702* p, const struct M37702Bus* b) {
	int best = -1;
	unsigned level = p->level;
	p->looks = 0;
	for (int n = ASKS - 1; n >= 0 && !(p->flags & I); n--) {
		if (p->asks >> n & 1 && (p->lets[n] & 7u) > level) {
			best = n;
			level = p->lets[n] & 7;
		}
	}
	if (best >= 0) {
		p->waits &= 2;
		p->asks &= (uint16_t) ~(1u << best);
		p->lets[best] &= 0xF7;
		enter(p, b, VECTOR_ASKS + 2u * (unsigned) best);
		p->level = (uint8_t) level;
	}
}

// --- Its arithmetic ---

static void flagsSet(struct M37702* p, unsigned which, bool on) {
	p->flags = (uint8_t) (on ? p->flags | which : p->flags & ~which);
}
static void signAndZero(struct M37702* p, unsigned value, bool is8) {
	flagsSet(p, N, value & (is8 ? 0x80 : 0x8000));
	flagsSet(p, Z, !(value & (is8 ? 0xFF : 0xFFFF)));
}
static void put(struct M37702* p, uint16_t* where, unsigned value, bool is8) {  // (its upper half stays)
	*where = (uint16_t) (is8 ? (*where & 0xFF00) | (value & 0xFF) : value);
	signAndZero(p, value, is8);
}
static unsigned decimalUp(unsigned v) {
	v += (v & 0xF) > 9 ? 6 : 0;
	return v + ((v & 0xF0) > 0x90 ? 0x60 : 0);
}
static unsigned decimalDown(unsigned v) {
	v -= (v & 0xF) > 9 ? 6 : 0;
	return v - ((v & 0xF0) > 0x90 ? 0x60 : 0);
}
static unsigned add(struct M37702* p, unsigned a, unsigned s, bool is8) {
	unsigned const top = is8 ? 0x80 : 0x8000;
	bool const isDecimal = p->flags & D;
	unsigned r, carry = p->flags & C;
	if (!isDecimal || is8) {
		r = a + s + carry;
		r = isDecimal ? decimalUp(r) : r;
		flagsSet(p, V, (s ^ r) & (a ^ r) & top);
		carry = r >> (is8 ? 8 : 16) & 1;
	} else {
		unsigned const low = decimalUp((a & 0xFF) + (s & 0xFF) + carry), high = decimalUp((a >> 8) + (s >> 8) + (low >> 8 & 1));
		r = (high & 0xFF) << 8 | (low & 0xFF);
		flagsSet(p, V, (s ^ high) & (a ^ high) & top);
		carry = high >> 8 & 1;
	}
	flagsSet(p, C, carry);
	return r;
}
static unsigned subtract(struct M37702* p, unsigned a, unsigned s, bool is8) {
	unsigned const top = is8 ? 0x80 : 0x8000;
	bool const isDecimal = p->flags & D;
	unsigned r, borrow = !(p->flags & C);
	if (!isDecimal || is8) {
		r = a - s - borrow;
		flagsSet(p, V, (s ^ a) & (r ^ a) & top);
		r = isDecimal ? decimalDown(r) : r;
		borrow = r >> (is8 ? 8 : 16) & 1;
	} else {
		unsigned const low = decimalDown((a & 0xFF) - (s & 0xFF) - borrow), high = decimalDown((a >> 8) - (s >> 8) - (low >> 8 & 1));
		r = (high & 0xFF) << 8 | (low & 0xFF);
		flagsSet(p, V, (s ^ a) & (r ^ a) & top);
		borrow = high >> 8 & 1;
	}
	flagsSet(p, C, !borrow);
	return r;
}
static void compare(struct M37702* p, unsigned a, unsigned s, bool is8) {
	flagsSet(p, C, a >= s);
	signAndZero(p, a - s, is8);
}
enum { ASL, ROL, LSR, ROR, DEC = 6, INC };        // an instruction's upper three bits
static unsigned modify(struct M37702* p, unsigned what, unsigned v, bool is8) {
	unsigned const top = is8 ? 0x80 : 0x8000, carry = p->flags & C;
	switch (what) {
	case ASL: flagsSet(p, C, v & top); v <<= 1; break;
	case ROL: flagsSet(p, C, v & top); v = v << 1 | carry; break;
	case LSR: flagsSet(p, C, v & 1); v >>= 1; break;
	case ROR: flagsSet(p, C, v & 1); v = v >> 1 | (carry ? top : 0); break;
	case DEC: v--; break;
	default: v++; break;
	}
	signAndZero(p, v, is8);
	return v & (is8 ? 0xFF : 0xFFFF);
}

// --- Where the operands are ---

enum Way { NUMBER, DIRECT, DIRECT_X, DIRECT_Y, WORD, WORD_X, WORD_Y, LONG, LONG_X, STACK, BY_DIRECT, BY_DIRECT_X, BY_DIRECT_Y, FAR_BY_DIRECT, FAR_BY_DIRECT_Y, BY_STACK_Y };

static unsigned indexOf(const struct M37702* p, uint16_t index) {
	return p->flags & X ? index & 0xFF : index;
}
static uint32_t direct(struct M37702* p, const struct M37702Bus* b) {
	p->clock += (p->dp & 0xFF) != 0;
	return (uint16_t) (p->dp + next8(p, b));
}
static uint32_t indexed(struct M37702* p, uint32_t base, unsigned index) {  // a cycle more if that leads out of the 256 bytes; MAME looks at X always
	p->clock += ((base ^ (base + indexOf(p, p->x))) & 0xFF00) != 0;
	return base + index;
}
static uint32_t where(struct M37702* p, const struct M37702Bus* b, enum Way way, bool isWritten, bool is8) {
	static const uint8_t costs[] = { 0, 1, 2, 2, 2, 2, 2, 3, 3, 2, 3, 4, 3, 4, 4, 5 };
	uint32_t const bank = (uint32_t) p->dt << 16;
	unsigned const x = indexOf(p, p->x), y = indexOf(p, p->y);
	p->clock += costs[way] + (isWritten && (way == WORD_X || way == WORD_Y));
	switch (way) {
	case NUMBER: return here(p, is8 ? 1 : 2);
	case DIRECT: return direct(p, b);
	case DIRECT_X: return (uint16_t) (p->dp + next8(p, b) + x);
	case DIRECT_Y: return (uint16_t) (p->dp + next8(p, b) + y);
	case WORD: return bank | next16(p, b);
	case WORD_X: return indexed(p, bank | next16(p, b), x);
	case WORD_Y: return indexed(p, bank | next16(p, b), y);
	case LONG: return next24(p, b);
	case LONG_X: return next24(p, b) + x;
	case STACK: return (uint16_t) (p->s + next8(p, b));
	case BY_DIRECT: return bank | read16(p, b, direct(p, b));
	case BY_DIRECT_X: return bank | read16(p, b, (uint16_t) (p->dp + next8(p, b) + x));
	case BY_DIRECT_Y: return indexed(p, bank | read16(p, b, direct(p, b)), y);
	case FAR_BY_DIRECT: return read24(p, b, direct(p, b));
	case FAR_BY_DIRECT_Y: return read24(p, b, direct(p, b)) + y;
	default: return bank | (uint16_t) (read16(p, b, p->s + next8(p, b)) + y);
	}
}
static unsigned get(struct M37702* p, const struct M37702Bus* b, enum Way way, bool is8) {
	p->clock += is8 ? 2 : 3;
	uint32_t const at = where(p, b, way, false, is8);
	return is8 ? read8(p, b, at) : read16(p, b, at);
}
static void store(struct M37702* p, const struct M37702Bus* b, enum Way way, unsigned data, bool is8) {
	p->clock += is8 ? 2 : 3;
	uint32_t const at = where(p, b, way, true, is8);
	if (is8) {
		write8(p, b, at, data & 0xFF);
	} else {
		write16(p, b, at, data);
	}
}

// --- The instructions ---

enum { ORA, AND, EOR, ADC, STA, LDA, CMP, SBC };  // the upper three bits of those with an accumulator; MPY and DIV behind 89 are the first two
static const uint8_t ways[32] = {                 // by the lower five; 0 where that is another instruction, but for 9
	[1] = BY_DIRECT_X, [3] = STACK, [5] = DIRECT, [7] = FAR_BY_DIRECT, [9] = NUMBER, [13] = WORD, [15] = LONG,
	[17] = BY_DIRECT_Y, [18] = BY_DIRECT, [19] = BY_STACK_Y, [21] = DIRECT_X, [23] = FAR_BY_DIRECT_Y, [25] = WORD_Y, [29] = WORD_X, [31] = LONG_X,
};
static bool isWithAccumulator(uint8_t code) {
	return ways[code & 31] || (code & 31) == 9;
}
static void accumulate(struct M37702* p, const struct M37702Bus* b, uint8_t code, uint16_t* accumulator) {
	bool const is8 = p->flags & M;
	unsigned const a = is8 ? *accumulator & 0xFF : *accumulator, what = code >> 5;
	enum Way const way = (enum Way) ways[code & 31];
	if (what == STA) {
		store(p, b, way, a, is8);
		return;
	}
	unsigned const s = get(p, b, way, is8);
	switch (what) {
	case ORA: put(p, accumulator, a | s, is8); break;
	case AND: put(p, accumulator, a & s, is8); break;
	case EOR: put(p, accumulator, a ^ s, is8); break;
	case ADC: put(p, accumulator, add(p, a, s, is8), is8); break;
	case LDA: put(p, accumulator, s, is8); break;
	case CMP: compare(p, a, s, is8); break;
	default: put(p, accumulator, subtract(p, a, s, is8), is8); break;
	}
}
static void multiply(struct M37702* p, const struct M37702Bus* b, uint8_t code) {
	bool const is8 = p->flags & M;
	p->clock += is8 ? 14 : 22;
	uint32_t const s = get(p, b, (enum Way) ways[code & 31], is8);
	uint32_t const product = s * (is8 ? p->a & 0xFFu : p->a);
	put(p, &p->a, product, is8);
	put(p, &p->b, product >> (is8 ? 8 : 16), is8);
	flagsSet(p, Z, !product);
	flagsSet(p, N, product & (is8 ? 0x8000 : 0x80000000) && !p->likeMame);
	flagsSet(p, C, false);
}
static void divide(struct M37702* p, const struct M37702Bus* b, uint8_t code) {
	bool const is8 = p->flags & M;
	p->clock += 17;
	uint32_t const whole = is8 ? (p->b & 0xFFu) << 8 | (p->a & 0xFFu) : (uint32_t) p->b << 16 | p->a;
	uint32_t const s = get(p, b, (enum Way) ways[code & 31], is8);
	if (!s) {
		enter(p, b, VECTOR_DIVISION);
		return;
	}
	uint32_t const quotient = whole / s;
	bool const isTooLarge = quotient > (is8 ? 0xFF : 0xFFFF), wasNegative = p->flags & N;
	p->clock += is8 ? 8 : 23;
	put(p, &p->b, whole % s, is8);
	put(p, &p->a, quotient, is8);
	flagsSet(p, V | C, isTooLarge);
	flagsSet(p, N, isTooLarge ? wasNegative : p->flags & N && !p->likeMame);
}
static void behind42(struct M37702* p, const struct M37702Bus* b) {     // the same with the other accumulator
	uint8_t const code = (uint8_t) next8(p, b);
	bool const is8 = p->flags & M;
	unsigned const value = is8 ? p->b & 0xFF : p->b;
	p->clock += 2;
	if (isWithAccumulator(code) && code != 0x89) {
		accumulate(p, b, code, &p->b);
		return;
	}
	switch (code) {
	case 0x0A: case 0x2A: case 0x4A: case 0x6A: p->clock += 2; put(p, &p->b, modify(p, code >> 5, value, is8), is8); break;
	case 0x1A: p->clock += 2; put(p, &p->b, value - 1, is8); break;
	case 0x3A: p->clock += 2; put(p, &p->b, value + 1, is8); break;
	case 0x1B: p->clock += 2; p->s = p->b; break;
	case 0x3B: p->clock += 2; put(p, &p->b, p->s, false); break;
	case 0x5B: p->clock += 2; p->dp = p->b; break;
	case 0x7B: p->clock += 2; put(p, &p->b, p->dp, false); break;
	case 0x48: p->clock += is8 ? 3 : 4; pushSized(p, b, p->b, is8); break;
	case 0x68: p->clock += is8 ? 4 : 5; put(p, &p->b, pullSized(p, b, is8), is8); break;
	case 0x8A: p->clock += 2; put(p, &p->b, indexOf(p, p->x), is8); break;
	case 0x98: p->clock += 2; put(p, &p->b, indexOf(p, p->y), is8); break;
	case 0xA8: p->clock += 2; put(p, &p->y, p->b, p->flags & X); break;
	case 0xAA: p->clock += 2; put(p, &p->x, p->b, p->flags & X); break;
	default: break;
	}
}
static void behind89(struct M37702* p, const struct M37702Bus* b) {
	uint8_t const code = (uint8_t) next8(p, b);
	bool const is8 = p->flags & M;
	if (code < 0x40 && isWithAccumulator(code)) {
		if (code < 0x20) {
			multiply(p, b, code);
		} else {
			divide(p, b, code);
		}
	} else if (code == 0x28) {                                    // XAB
		uint16_t const a = p->a;
		p->clock += 6;
		put(p, &p->a, p->b, is8);
		p->b = (uint16_t) (is8 ? (p->b & 0xFF00) | (a & 0xFF) : a);
	} else if (code == 0x49) {                                    // RLA, which leaves the flags
		for (unsigned n = is8 ? next8(p, b) : next16(p, b); n; n--) {
			p->clock += 6;
			p->a = (uint16_t) (is8 ? (p->a & 0xFF00) | (p->a << 1 & 0xFE) | (p->a >> 7 & 1) : p->a << 1 | p->a >> 15);
		}
	} else if (code == 0xC2) {                                    // LDT
		p->clock += 2;
		p->dt = (uint8_t) next8(p, b);
	}
}
static void change(struct M37702* p, const struct M37702Bus* b, uint8_t code, enum Way way) {  // a place in memory
	bool const is8 = p->flags & M;
	p->clock += is8 ? 4 : 6;
	uint32_t const at = where(p, b, way, true, is8);
	unsigned const old = is8 ? read8(p, b, at) : read16(p, b, at);
	unsigned value;
	if ((code & 7) == 4) {                                        // SEB and CLB: these bits
		unsigned const bits = is8 ? next8(p, b) : next16(p, b);
		value = code & 0x10 ? old & ~bits : old | bits;
	} else {
		value = modify(p, code >> 5, old, is8);
	}
	if (is8) {
		write8(p, b, at, value & 0xFF);
	} else {
		write16(p, b, at, value & 0xFFFF);
	}
}
static void branch(struct M37702* p, unsigned distance, bool isTaken) {
	if (isTaken) {
		p->clock++;
		p->pc = (uint16_t) (p->pc + (int8_t) distance);
	}
}
static void branchOnBits(struct M37702* p, const struct M37702Bus* b, enum Way way, bool areSet) {
	bool const is8 = p->flags & M;
	unsigned const value = get(p, b, way, is8), bits = is8 ? next8(p, b) : next16(p, b), distance = next8(p, b);
	if ((value & bits) == (areSet ? bits : 0)) {
		p->clock += 2;
		branch(p, distance, true);
	}
}
static void blockMove(struct M37702* p, const struct M37702Bus* b, int step) {  // a byte at a time, between which interrupts come
	uint32_t const to = next8(p, b), from = next8(p, b);
	p->dt = (uint8_t) to;
	p->clock += 7;
	if (!p->a) {
		return;
	}
	write8(p, b, to << 16 | indexOf(p, p->y), read8(p, b, from << 16 | indexOf(p, p->x)));
	unsigned const upper = p->flags & X ? 0xFF00 : 0;
	p->x = (uint16_t) ((p->x & upper) | ((unsigned) (p->x + step) & ~upper));
	p->y = (uint16_t) ((p->y & upper) | ((unsigned) (p->y + step) & ~upper));
	if (--p->a) {
		p->pc = (uint16_t) (p->pc - 3);
	} else {
		p->a = 0xFFFF;
	}
}
static void pushMany(struct M37702* p, const struct M37702Bus* b) {
	unsigned const which = next8(p, b);
	bool const m8 = p->flags & M, x8 = p->flags & X;
	p->clock += 12;
	if (which & 0x01) p->clock += 2, pushSized(p, b, p->a, m8);
	if (which & 0x02) p->clock += 2, pushSized(p, b, p->b, m8);
	if (which & 0x04) p->clock += 2, pushSized(p, b, p->x, x8);
	if (which & 0x08) p->clock += 2, pushSized(p, b, p->y, x8);
	if (which & 0x10) p->clock += 2, pushWord(p, b, p->dp);
	if (which & 0x20) p->clock += 1, push(p, b, p->dt);
	if (which & 0x40) p->clock += 1, push(p, b, p->pg);
	if (which & 0x80) p->clock += 2, push(p, b, p->level), push(p, b, p->flags);
}
static void half(uint16_t* where, unsigned value, bool is8) {
	*where = (uint16_t) (is8 ? (*where & 0xFF00) | value : value);
}
static void pullState(struct M37702* p, const struct M37702Bus* b) {
	p->flags = (uint8_t) pull(p, b);
	p->level = pull(p, b) & 7;
	p->looks = 1;
}
static void pullMany(struct M37702* p, const struct M37702Bus* b) {
	unsigned const which = next8(p, b);
	p->clock += 14;
	if (which & 0x80) p->clock += 3, pullState(p, b);
	bool const m8 = p->flags & M, x8 = p->flags & X;
	if (which & 0x20) p->clock += 3, p->dt = (uint8_t) pull(p, b);
	if (which & 0x10) p->clock += 4, p->dp = (uint16_t) pullWord(p, b);
	if (which & 0x08) p->clock += 3, half(&p->y, pullSized(p, b, x8), x8);
	if (which & 0x04) p->clock += 3, half(&p->x, pullSized(p, b, x8), x8);
	if (which & 0x02) p->clock += 3, half(&p->b, pullSized(p, b, m8), m8);
	if (which & 0x01) p->clock += 3, half(&p->a, pullSized(p, b, m8), m8);
	p->looks = 1;
}
static void jump(struct M37702* p, uint32_t to) {
	p->pg = (uint8_t) (to >> 16);
	p->pc = (uint16_t) to;
}

static void step(struct M37702* p, const struct M37702Bus* b) {
	uint8_t const code = (uint8_t) next8(p, b);
	bool const m8 = p->flags & M, x8 = p->flags & X;
	unsigned const a = m8 ? p->a & 0xFF : p->a;
	if (isWithAccumulator(code) && code != 0x89) {
		accumulate(p, b, code, &p->a);
		return;
	}
	switch (code) {
	case 0x00: p->clock += 2; p->pc++; enter(p, b, VECTOR_BREAK); break;
	case 0x42: behind42(p, b); break;
	case 0x89: behind89(p, b); break;

	case 0x04: case 0x06: case 0x14: case 0x26: case 0x46: case 0x66: case 0xC6: case 0xE6: change(p, b, code, DIRECT); break;
	case 0x0C: case 0x0E: case 0x1C: case 0x2E: case 0x4E: case 0x6E: case 0xCE: case 0xEE: change(p, b, code, WORD); break;
	case 0x16: case 0x36: case 0x56: case 0x76: case 0xD6: case 0xF6: change(p, b, code, DIRECT_X); break;
	case 0x1E: case 0x3E: case 0x5E: case 0x7E: case 0xDE: case 0xFE: change(p, b, code, WORD_X); break;
	case 0x0A: case 0x2A: case 0x4A: case 0x6A: p->clock += 2; put(p, &p->a, modify(p, code >> 5, a, m8), m8); break;
	case 0x1A: p->clock += 2; put(p, &p->a, a - 1, m8); break;
	case 0x3A: p->clock += 2; put(p, &p->a, a + 1, m8); break;
	case 0x64: case 0x74: case 0x9C: case 0x9E: {                 // LDM: a number into memory
		p->clock += m8 ? 2 : 3;
		uint32_t const at = where(p, b, code == 0x64 ? DIRECT : code == 0x74 ? DIRECT_X : code == 0x9C ? WORD : WORD_X, false, m8);
		if (m8) {
			write8(p, b, at, next8(p, b));
		} else {
			write16(p, b, at, next16(p, b));
		}
		break;
	}

	case 0x84: store(p, b, DIRECT, p->y, x8); break;
	case 0x86: store(p, b, DIRECT, p->x, x8); break;
	case 0x8C: store(p, b, WORD, p->y, x8); break;
	case 0x8E: store(p, b, WORD, p->x, x8); break;
	case 0x94: store(p, b, DIRECT_X, p->y, x8); break;
	case 0x96: store(p, b, DIRECT_Y, p->x, x8); break;
	case 0xA0: put(p, &p->y, get(p, b, NUMBER, x8), x8); break;
	case 0xA2: put(p, &p->x, get(p, b, NUMBER, x8), x8); break;
	case 0xA4: put(p, &p->y, get(p, b, DIRECT, x8), x8); break;
	case 0xA6: put(p, &p->x, get(p, b, DIRECT, x8), x8); break;
	case 0xAC: put(p, &p->y, get(p, b, WORD, x8), x8); break;
	case 0xAE: put(p, &p->x, get(p, b, WORD, x8), x8); break;
	case 0xB4: put(p, &p->y, get(p, b, DIRECT_X, x8), x8); break;
	case 0xB6: put(p, &p->x, get(p, b, DIRECT_Y, x8), x8); break;
	case 0xBC: put(p, &p->y, get(p, b, WORD_X, x8), x8); break;
	case 0xBE: put(p, &p->x, get(p, b, WORD_Y, x8), x8); break;
	case 0xC0: compare(p, indexOf(p, p->y), get(p, b, NUMBER, x8), x8); break;
	case 0xC4: compare(p, indexOf(p, p->y), get(p, b, DIRECT, x8), x8); break;
	case 0xCC: compare(p, indexOf(p, p->y), get(p, b, WORD, x8), x8); break;
	case 0xE0: compare(p, indexOf(p, p->x), get(p, b, NUMBER, x8), x8); break;
	case 0xE4: compare(p, indexOf(p, p->x), get(p, b, DIRECT, x8), x8); break;
	case 0xEC: compare(p, indexOf(p, p->x), get(p, b, WORD, x8), x8); break;
	case 0x88: p->clock += 2; put(p, &p->y, p->y - 1u, x8); break;
	case 0xC8: p->clock += 2; put(p, &p->y, p->y + 1u, x8); break;
	case 0xCA: p->clock += 2; put(p, &p->x, p->x - 1u, x8); break;
	case 0xE8: p->clock += 2; put(p, &p->x, p->x + 1u, x8); break;

	case 0x8A: p->clock += 2; put(p, &p->a, indexOf(p, p->x), m8); break;
	case 0x98: p->clock += 2; put(p, &p->a, indexOf(p, p->y), m8); break;
	case 0xA8: p->clock += 2; put(p, &p->y, p->a, x8); break;
	case 0xAA: p->clock += 2; put(p, &p->x, p->a, x8); break;
	case 0x9B: p->clock += 2; put(p, &p->y, p->x, x8); break;
	case 0xBB: p->clock += 2; put(p, &p->x, p->y, x8); break;
	case 0x1B: p->clock += 2; p->s = p->a; break;
	case 0x3B: p->clock += 2; put(p, &p->a, p->s, false); break;
	case 0x5B: p->clock += 2; p->dp = p->a; break;
	case 0x7B: p->clock += 2; put(p, &p->a, p->dp, false); break;
	case 0x9A: p->clock += 2; p->s = (uint16_t) indexOf(p, p->x); break;
	case 0xBA: p->clock += 2; put(p, &p->x, p->s, x8); break;

	case 0x08: p->clock += 3; push(p, b, p->level); push(p, b, p->flags); break;
	case 0x0B: p->clock += 4; pushWord(p, b, p->dp); break;
	case 0x48: p->clock += m8 ? 3 : 4; pushSized(p, b, p->a, m8); break;
	case 0x4B: p->clock += 3; push(p, b, p->pg); break;
	case 0x5A: p->clock += x8 ? 3 : 4; pushSized(p, b, p->y, x8); break;
	case 0x8B: p->clock += 3; push(p, b, p->dt); break;
	case 0xDA: p->clock += x8 ? 3 : 4; pushSized(p, b, p->x, x8); break;
	case 0x62: p->clock += 6; { unsigned const distance = next16(p, b); pushWord(p, b, (p->pc + distance) & 0xFFFF); } break;
	case 0xD4: p->clock += 6; pushWord(p, b, read16(p, b, direct(p, b))); break;
	case 0xF4: p->clock += 5; pushWord(p, b, next16(p, b)); break;
	case 0xEB: pushMany(p, b); break;
	case 0x28: p->clock += 4; pullState(p, b); break;
	case 0x2B: p->clock += 5; p->dp = (uint16_t) pullWord(p, b); break;
	case 0x68: p->clock += m8 ? 4 : 5; put(p, &p->a, pullSized(p, b, m8), m8); break;
	case 0x7A: p->clock += x8 ? 4 : 5; put(p, &p->y, pullSized(p, b, x8), x8); break;
	case 0xFA: p->clock += x8 ? 4 : 5; put(p, &p->x, pullSized(p, b, x8), x8); break;
	case 0xAB: p->clock += 4; p->dt = (uint8_t) pull(p, b); signAndZero(p, p->dt, true); break;
	case 0xFB: pullMany(p, b); break;

	case 0x10: p->clock += 2; branch(p, next8(p, b), !(p->flags & N)); break;
	case 0x30: p->clock += 2; branch(p, next8(p, b), p->flags & N); break;
	case 0x50: p->clock += 2; branch(p, next8(p, b), !(p->flags & V)); break;
	case 0x70: p->clock += 2; branch(p, next8(p, b), p->flags & V); break;
	case 0x90: p->clock += 2; branch(p, next8(p, b), !(p->flags & C)); break;
	case 0xB0: p->clock += 2; branch(p, next8(p, b), p->flags & C); break;
	case 0xD0: p->clock += 2; branch(p, next8(p, b), !(p->flags & Z)); break;
	case 0xF0: p->clock += 2; branch(p, next8(p, b), p->flags & Z); break;
	case 0x80: p->clock += 2; branch(p, next8(p, b), true); break;
	case 0x82: p->clock += 4; { unsigned const distance = next16(p, b); p->pc = (uint16_t) (p->pc + distance); } break;
	case 0x24: branchOnBits(p, b, DIRECT, true); break;
	case 0x2C: branchOnBits(p, b, WORD, true); break;
	case 0x34: branchOnBits(p, b, DIRECT, false); break;
	case 0x3C: branchOnBits(p, b, WORD, false); break;

	case 0x20: p->clock += 5; { unsigned const to = next16(p, b); pushWord(p, b, p->pc); p->pc = (uint16_t) to; } break;
	case 0x22: p->clock += 8; { uint32_t const to = next24(p, b); push(p, b, p->pg); pushWord(p, b, p->pc); jump(p, to); } break;
	case 0xFC: {
		p->clock += 7;
		uint32_t const at = (uint32_t) p->pg << 16 | ((next16(p, b) + indexOf(p, p->x)) & 0xFFFF);
		unsigned const to = read16(p, b, at);
		pushWord(p, b, p->pc);
		p->pc = (uint16_t) to;
		break;
	}
	case 0x4C: p->clock += 3; p->pc = (uint16_t) next16(p, b); break;
	case 0x5C: p->clock += 4; jump(p, next24(p, b)); break;
	case 0x6C: p->clock += 5; p->pc = (uint16_t) read16(p, b, next16(p, b)); break;
	case 0x7C: p->clock += 5; p->pc = (uint16_t) read16(p, b, (uint32_t) p->pg << 16 | ((next16(p, b) + indexOf(p, p->x)) & 0xFFFF)); break;
	case 0xDC: p->clock += 6; jump(p, read24(p, b, next16(p, b))); break;
	case 0x40: p->clock += 8; pullState(p, b); p->pc = (uint16_t) pullWord(p, b); p->pg = (uint8_t) pull(p, b); break;
	case 0x60: p->clock += 6; p->pc = (uint16_t) pullWord(p, b); break;
	case 0x6B: p->clock += 6; p->pc = (uint16_t) pullWord(p, b); p->pg = (uint8_t) pull(p, b); break;

	case 0x18: p->clock += 2; flagsSet(p, C, false); break;
	case 0x38: p->clock += 2; flagsSet(p, C, true); break;
	case 0x58: p->clock += 2; flagsSet(p, I, false); p->looks = 1; break;
	case 0x78: p->clock += 2; flagsSet(p, I, true); break;
	case 0xB8: p->clock += 2; flagsSet(p, V, false); break;
	case 0xD8: p->clock += 3; flagsSet(p, M, false); break;
	case 0xF8: p->clock += 3; flagsSet(p, M, true); break;
	case 0xC2: p->clock += 3; flagsSet(p, next8(p, b), false); p->looks = 1; break;
	case 0xE2: p->clock += 3; flagsSet(p, next8(p, b), true); break;

	case 0x44: blockMove(p, b, -1); break;
	case 0x54: blockMove(p, b, 1); break;
	case 0xCB: p->waits |= 1; break;                              // WIT and STP: its clock goes on in M37702Run
	case 0xDB: p->waits |= 2; break;
	default: p->clock += 2; break;                                // NOP
	}
}

void M37702_NAME(Power)(struct M37702* p, const struct M37702Bus* b) {
	memset(p, 0, sizeof(*p));
	p->flags = Z, p->likeMame = (M37702_LIKE_MAME) != 0;
	M37702_NAME(Reset)(p, b);
}
void M37702_NAME(Reset)(struct M37702* p, const struct M37702Bus* b) {
	for (unsigned n = 0; n <= CONVERTER; n++) {
		p->due[n] = INT64_MAX;
	}
	p->next = INT64_MAX;
	memset(p->driven, 0, sizeof(p->driven));
	memset(p->modes, 0, sizeof(p->modes));
	p->converter &= 7;
	p->sweep = (uint8_t) ((p->sweep & ~0xDC) | 3);
	for (unsigned n = 0; n < 2; n++) {
		p->serial[n][0] = 0;
		p->serial[n][1] = (uint8_t) ((p->serial[n][1] & 0xE0) | 8);
		p->serial[n][2] = 2;
	}
	p->runs = p->up = p->mode = p->level = p->waits = p->looks = 0;
	p->dog &= 0xFE;
	p->asks = 0;
	for (unsigned n = 0; n < ASKS; n++) {
		p->lets[n] &= n < M37702_INT2 ? 0xF0 : 0xC0;
	}
	p->flags = (uint8_t) ((p->flags & ~(M | X | D)) | I);
	p->dp = 0;
	p->pg = p->dt = 0;
	p->s = (uint16_t) (0x100 | (p->s & 0xFF));
	p->a &= 0xFF, p->b &= 0xFF, p->x &= 0xFF, p->y &= 0xFF;
	p->pc = (uint16_t) read16(p, b, VECTOR_RESET);
}
void M37702_NAME(Stop)(void) {
	stopped = true;
}

// Its programs wait for their interrupts in a loop that looks at a byte of memory. A round that has left every register as it was, has written nothing and
// has read nothing but memory is followed by others like it, until something is due or somebody else has had a turn: they are done at once.
enum { ROUND = 64 };                                              // the most bytes that such a loop goes back
struct Round {
	int64_t clock;                                                // when it began; -1: none has
	uint8_t was[offsetof(struct M37702, latch) - offsetof(struct M37702, a)];  // the registers then, and what asks
};
static void roundEnds(struct M37702* p, struct Round* round, int64_t until) {
	const uint8_t* const is = (const uint8_t*) p + offsetof(struct M37702, a);
	if (round->clock < 0 || touched || memcmp(round->was, is, sizeof(round->was))) {
		round->clock = p->clock, touched = false;
		memcpy(round->was, is, sizeof(round->was));
		return;
	}
	int64_t const due = p->next == INT64_MAX ? until : p->next - p->likeMame, to = due < until ? due : until, length = p->clock - round->clock;
	if (to > p->clock) {
		p->clock += (to - 1 - p->clock) / length * length;        // (each of its instructions still begins before that)
	}
	round->clock = p->clock;
}

void M37702_NAME(Run)(struct M37702* p, const struct M37702Bus* b, int64_t until) {
	struct Round round;
	round.clock = -1;
	stopped = false;
	while (p->clock < until && !stopped) {
		if (p->next != INT64_MAX && p->clock + p->likeMame >= p->next) {
			timersEnd(p, b);
			round.clock = -1;
		}
		if (p->looks && !p->held) {
			look(p, b);
			round.clock = -1;
		}
		if (!p->waits && !p->held) {
			uint16_t const from = p->pc;
			step(p, b);
#ifndef M37702_EVERY_ROUND
			if ((uint16_t) (from - p->pc) < ROUND && !p->waits && !p->looks && !stopped) {
				roundEnds(p, &round, until);
			}
#endif
			continue;
		}
		int64_t const due = p->next == INT64_MAX ? until : p->next - p->likeMame, to = due < until ? due : until;
		p->clock = to > p->clock ? to : p->clock;
	}
}
void M37702_NAME(Frame)(struct M37702* p, int64_t cycles) {
	p->clock -= cycles;
	p->next -= p->next == INT64_MAX ? 0 : cycles;
	for (unsigned n = 0; n <= CONVERTER; n++) {
		p->due[n] -= p->due[n] == INT64_MAX ? 0 : cycles;
	}
}
void M37702_NAME(Loaded)(struct M37702* p) {
	enum { FAR = 1 << 26 };                                       // (its longest timer is 256 times 65536 cycles)
	p->clock = p->clock < 0 || p->clock > FAR ? 0 : p->clock;
	for (unsigned n = 0; n <= CONVERTER; n++) {
		if (n < TIMERS && (p->period[n] > 1u << 24 || (!p->period[n] && p->due[n] != INT64_MAX))) {  // (0: it never ran)
			p->period[n] = 1 << 24;
		}
		p->due[n] = p->due[n] == INT64_MAX || (p->due[n] >= 0 && p->due[n] <= FAR) ? p->due[n] : INT64_MAX;
	}
	p->level &= 7, p->waits &= 3, p->held = p->held != 0, p->looks = p->looks != 0, p->likeMame = (M37702_LIKE_MAME) != 0;
	soonest(p);
}
void M37702_NAME(Sent)(struct M37702* p, unsigned serial) {
	p->serial[serial & 1][1] |= 8, p->serial[serial & 1][2] |= 2;
	M37702_NAME(Ask)(p, serial & 1 ? M37702_SENT1 : M37702_SENT0);
}
void M37702_NAME(Got)(struct M37702* p, unsigned serial, uint8_t data) {
	uint8_t* const control = &p->serial[serial & 1][2];
	if (!(*control & 4)) return;  // (it doesn't receive: RE)
	if (*control & 8) *control |= 0x10;  // (the last wasn't taken: overrun)
	*control |= 8;
	p->got[serial & 1] = data;
	M37702_NAME(Ask)(p, serial & 1 ? M37702_GOT1 : M37702_GOT0);
}
