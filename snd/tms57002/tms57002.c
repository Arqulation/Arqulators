/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/cpu/tms57002 (BSD-3-Clause). */

#include "tms57002.h"

#include <string.h>

enum {  // status
	LOADS_PROGRAM = 1, LOADS_C = 2, HAS_PLACE = 4, STAGE = 0x18, STAGE_ST0 = 0, STAGE_ST1 = 8, STAGE_PROGRAM = 0x10,
	IDLE = 0x20, READS = 0x40, WRITES = 0x80, BRANCHED = 0x100, HOST = 0x200, UPDATES = 0x400,
};
enum { INCS = 1, SHIFTED_IN = 8, WORD = 0x4000, BYTES = 0x8000, SIZE = 0x30000 };                     // st0
enum {
	AOV = 1, SFAI = 2, SFAO = 4, AOVM = 8, MOVM = 0x20, MOV = 0x40, SFMA = 0x180, SFMO = 0x1800, RND = 0x38000, CRM = 0xC0000, DBP = 0x100000,
};                                                                                 // st1
enum { NEXT_C = 1, NEXT_D = 2 };

// --- What an instruction works on. Of the two memories, one is at a place in the instruction or at its counter, the other at its counter.

struct Step {
	struct Tms57002* t;
	uint32_t code;
	unsigned next;       // which counters go on after it
};

static uint8_t* counter(struct Step* s, bool d) {
	return d ? &s->t->id : &s->t->ca;
}
static uint8_t place(struct Step* s, bool d) {
	bool const own = !(s->code & 0x400) == d;
	if (own && s->code & 0x100) {
		return (uint8_t) s->code;
	}
	if (s->code & (own ? 0x80 : 0x200)) {
		s->next |= d ? NEXT_D : NEXT_C;
	}
	return *counter(s, d);
}

static uint32_t* dAt(struct Step* s) {
	struct Tms57002* const t = s->t;
	uint8_t const at = place(s, true);
	return t->st1 & DBP ? &t->d1[(at + t->ba1) & 0x1F] : &t->d0[(at + t->ba0) & 0xFF];
}
static uint32_t d24(struct Step* s) {
	return *dAt(s);
}
static int32_t d32(struct Step* s) {
	return (int32_t) (*dAt(s) << 8);
}
static int32_t d32In(struct Step* s) {
	return s->t->st1 & SFAI ? d32(s) >> 1 : d32(s);
}
static int32_t d24Signed(struct Step* s) {
	return (int32_t) (d24(s) << 8) >> 8;
}
static void dWrite(struct Step* s, uint32_t v) {
	*dAt(s) = v;
}

static int32_t c32(struct Step* s) {
	struct Tms57002* const t = s->t;
	uint8_t const at = place(s, false);
	if (t->updateAt == at && t->updateHead != t->updateTail) {
		t->status |= UPDATES;
	}
	if (t->status & UPDATES) {
		t->c[at] = t->updates[t->updateTail];
		t->updateTail = (t->updateTail + 1) & 15;
		if (t->updateHead == t->updateTail) {
			t->status &= ~(uint32_t) UPDATES;
		}
		return (int32_t) t->c[at];
	}
	uint32_t const halves = t->st1 & CRM;
	return (int32_t) (halves == 0x40000 ? t->c[at] & 0xFFFF0000 : halves == 0x80000 ? t->c[at] << 16 : t->c[at]);
}
static void cWrite(struct Step* s, uint32_t v) {
	s->t->c[place(s, false)] = v;
}

static uint32_t aOut(const struct Tms57002* t) {
	return t->st1 & SFAO ? t->a << 7 : t->a;
}
static void aWrite(struct Tms57002* t, int64_t v) {
	if (v < INT32_MIN || v > INT32_MAX) {
		t->st1 |= AOV;
		if (t->st1 & AOVM) {
			v = v < 0 ? INT32_MIN : INT32_MAX;
		}
	}
	t->a = (uint32_t) v;
}

static int64_t up(int64_t v, unsigned n) {
	return (int64_t) ((uint64_t) v << n);
}
static int64_t maccIn(const struct Tms57002* t) {
	unsigned const n = (t->st1 & SFMA) / 0x80;
	return n == 3 ? t->macc >> 16 : up(t->macc, 2 * n);
}
static bool beyond(int64_t m, uint64_t bits) {
	uint64_t const x = (uint64_t) m & bits;
	return x && x != bits;
}
static int64_t overflowed(struct Tms57002* t, int64_t m) {
	t->st1 |= MOV;
	return !(t->st1 & MOVM) ? m : m & 0x8000000000000 ? -0x800000000000 : 0x7FFFFFFFFFFF;
}
static bool tooBig(const struct Tms57002* t) {  // for the shift that it goes out with
	static const uint64_t bits[4] = { 0xF800000000000, 0xFE00000000000, 0xFF80000000000, 0 };
	return beyond(t->maccRead, bits[(t->st1 & SFMO) / 0x800]);
}
static int64_t maccWhole(struct Tms57002* t) {
	return tooBig(t) ? overflowed(t, t->maccRead) : t->maccRead;
}
static int64_t maccOut(struct Tms57002* t) {
	static const uint8_t kept[8] = { 0, 32, 24, 30, 16, 0, 0, 0 };  // to how many bits it's rounded
	unsigned const shift = (t->st1 & SFMO) / 0x800, bits = kept[(t->st1 & RND) / 0x8000];
	bool const before = tooBig(t);
	int64_t m = shift == 3 ? t->maccRead >> 8 : up(t->maccRead, 2 * shift);
	if (bits) {
		m = (int64_t) (((uint64_t) m + ((uint64_t) 1 << (47 - bits))) & ~(((uint64_t) 1 << (48 - bits)) - 1));
	}
	return before || beyond(m, 0xF800000000000) ? overflowed(t, m) : m;
}

// --- The RAM outside, a digit or a byte with each instruction

static void outsideStart(struct Tms57002* t, uint32_t at, uint32_t what) {
	static const uint32_t masks[4] = { 0xFFFF, 0x3FFFF, 0xFFFFF, 0 };
	t->outsideAt = at;
	uint32_t const place = (at + t->outsideBase) << (t->st0 & WORD ? 2 : 1) << !(t->st0 & BYTES);
	t->outsidePlace = place & masks[(t->st0 & SIZE) / 0x10000];
	t->status |= what;
}
static void outsideStep(struct Tms57002* t, const struct Tms57002Memory* m) {
	bool const bytes = t->st0 & BYTES, word = t->st0 & WORD;
	unsigned const size = bytes ? 8 : 4, count = (word ? 4 : 2) * (bytes ? 1 : 2);
	unsigned const shift = (24 - size - size * (t->outsidePlace & (count - 1))) & 31;
	uint32_t const mask = bytes ? 0xFF : 15;
	uint8_t* const at = &m->data[t->outsidePlace & (m->size - 1)];
	bool const done = shift == (word ? 0 : 8);
	if (t->status & READS) {
		t->outsideShift = (t->outsideShift & ~(mask << shift)) | (*at & mask) << shift;
		if (done) {
			t->outsideRead = t->outsideShift &= word ? 0xFFFFFF : 0xFFFF00;
		}
	} else {
		*at = (uint8_t) (t->outsideWrite >> shift & mask);
	}
	t->outsidePlace = done ? 0 : t->outsidePlace + 1;
	t->status &= done ? ~(uint32_t) (READS | WRITES) : ~(uint32_t) 0;
}

// --- The instructions: one that jumps or takes a number, or up to two at once, an arithmetic one and one that moves

static void multiply(struct Tms57002* t, int64_t sum, int32_t c, int64_t by, unsigned down) {
	t->creg = (uint32_t) c;
	t->macc = sum + ((c * by) >> down);
}

static void arithmetic(struct Step* s) {
	struct Tms57002* const t = s->t;
	int64_t const a = (int32_t) aOut(t);
	switch (s->code >> 18) {
	case 0x01:
		t->a = (uint32_t) a;
		if (a < 0) {
			t->a = 0 - t->a;
			t->st1 |= t->a >> 31 ? AOV : 0;
		}
		break;
	case 0x02: aWrite(t, -(int64_t) aOut(t)); break;
	case 0x03: aWrite(t, d32(s) + a); break;
	case 0x04: aWrite(t, c32(s) + a); break;
	case 0x05: aWrite(t, d32In(s) + (maccOut(t) >> 16)); break;
	case 0x06: aWrite(t, c32(s) + (maccOut(t) >> 16)); break;
	case 0x07: aWrite(t, (int64_t) d32(s) + c32(s)); break;
	case 0x09: aWrite(t, d32(s) - a); break;
	case 0x0A: aWrite(t, c32(s) - a); break;
	case 0x0B: aWrite(t, d32In(s) - (maccOut(t) >> 16)); break;
	case 0x0C: aWrite(t, c32(s) - (maccOut(t) >> 16)); break;
	case 0x0D: aWrite(t, (int64_t) d32(s) - c32(s)); break;
	case 0x11: t->a = (uint32_t) d32In(s); break;
	case 0x12: t->a = (uint32_t) c32(s); break;
	case 0x14: t->a &= (uint32_t) d32In(s); break;
	case 0x15: t->a &= (uint32_t) c32(s); break;
	case 0x16: t->a = (uint32_t) d32In(s) & (uint32_t) c32(s); break;
	case 0x17: t->a |= (uint32_t) d32In(s); break;
	case 0x18: t->a |= (uint32_t) c32(s); break;
	case 0x19: t->a = (uint32_t) d32In(s) | (uint32_t) c32(s); break;
	case 0x21: multiply(t, 0, c32(s), d24Signed(s), 7); break;
	case 0x22: multiply(t, 0, c32(s), a, 15); break;
	case 0x24: multiply(t, maccIn(t), c32(s), d24Signed(s), 7); break;
	case 0x25: multiply(t, maccIn(t), (int32_t) a, d24Signed(s), 7); break;
	case 0x26: multiply(t, maccIn(t), c32(s), a, 15); break;
	case 0x28: multiply(t, 0, c32(s), d24(s), 7); break;
	case 0x29: multiply(t, maccIn(t), c32(s), d24(s), 7); break;
	case 0x2A: multiply(t, maccIn(t), (int32_t) a, d24(s), 7); break;
	case 0x2E: multiply(t, maccIn(t), c32(s), a, 14); break;
	case 0x31: t->maccWrite = t->macc = up(d32(s), 16); break;
	case 0x32: t->maccWrite = t->macc = (int64_t) (((uint64_t) t->macc & ~(uint64_t) 0xFFFFFF) | d24(s)); break;
	case 0x33: t->maccWrite = t->macc = up(c32(s), 16); break;
	case 0x34: t->macc = (int64_t) (((uint64_t) t->macc & 0x8000000000000) | (((uint64_t) t->macc << 1) & 0x7FFFFFFFFFFFF)); break;
	case 0x35: t->macc = (int64_t) (((uint64_t) t->macc & 0x8000000000000) | (((uint64_t) t->macc >> 1) & 0x7FFFFFFFFFFFF)); break;
	case 0x38: case 0x39: {
		bool const writes = s->code >> 18 == 0x38;
		uint32_t const v = writes ? d24(s) : 0;
		if (t->status & (READS | WRITES)) {
			place(s, false);
			break;
		}
		if (writes) {
			t->outsideWrite = v;
		}
		outsideStart(t, (uint32_t) c32(s), writes ? WRITES : READS);
		break;
	}
	}
}

static unsigned moves(const struct Step* s) {
	return s->code >> 11 & 0x7F;
}
static void moveBefore(struct Step* s) {
	struct Tms57002* const t = s->t;
	unsigned const n = moves(s);
	switch (n) {
	case 0x01: cWrite(s, aOut(t)); break;
	case 0x02: dWrite(s, aOut(t) >> 8); break;
	case 0x03: dWrite(s, (uint32_t) (maccOut(t) >> 24) & 0xFFFFFF); break;
	case 0x05: cWrite(s, (uint32_t) (maccOut(t) >> 16)); break;
	case 0x06: dWrite(s, (uint32_t) (maccWhole(t) >> 24) & 0xFFFF00); break;
	case 0x07: dWrite(s, (uint32_t) (maccWhole(t) >> 8) & 0xFFFFFF); break;
	case 0x08: t->ca = (uint8_t) (aOut(t) >> 24); break;
	case 0x09: t->id = (uint8_t) (aOut(t) >> 24); break;
	case 0x0F: dWrite(s, t->outsideRead); break;
	case 0x10: case 0x11: case 0x12: case 0x13: dWrite(s, t->in[n - 0x10]); break;
	case 0x20: case 0x21: case 0x22: case 0x23: t->out[n - 0x20] = (uint32_t) (maccOut(t) >> 24) & 0xFFFFFF; break;
	case 0x31:
		if (t->status & HOST) {
			place(s, false);
		} else {
			uint32_t const v = (uint32_t) c32(s);
			for (int i = 0; i < 4; i++) {
				t->host[i] = (uint8_t) (v >> (24 - 8 * i));
			}
			t->hosts = 0;
			t->status |= HOST;
		}
		break;
	}
}
static void moveAfter(struct Step* s) {
	struct Tms57002* const t = s->t;
	unsigned const n = moves(s);
	#define FIELD(field, unit, v) (t->st1 = (t->st1 & ~(uint32_t) (field)) | (v) * (uint32_t) (unit))
	switch (n) {
	case 0x3A: FIELD(MOV, MOV, 0); break;
	case 0x3C: case 0x3D: FIELD(AOVM, AOVM, n & 1); break;
	case 0x40: case 0x41: FIELD(MOVM, MOVM, n & 1); break;
	case 0x44: case 0x45: FIELD(DBP, DBP, n & 1); break;
	case 0x48: case 0x49: case 0x4A: case 0x4B: FIELD(CRM, 0x40000, n & 3); break;
	case 0x50: case 0x51: FIELD(SFAO, SFAO, n & 1); break;
	case 0x54: case 0x55: FIELD(SFAI, SFAI, n & 1); break;
	case 0x58: case 0x59: case 0x5A: case 0x5B: FIELD(SFMA, 0x80, n & 3); break;
	case 0x60: case 0x61: case 0x62: case 0x63: FIELD(SFMO, 0x800, n & 3); break;
	case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E: case 0x6F: FIELD(RND, 0x8000, n & 7); break;
	}
	#undef FIELD
}

static void jumps(struct Step* s) {
	struct Tms57002* const t = s->t;
	uint8_t const v = (uint8_t) s->code;
	bool taken = false;
	switch (moves(s)) {
	case 0x08: t->status |= IDLE; break;
	case 0x10: t->repeatNext = v; break;
	case 0x18: t->ca = v; break;
	case 0x20: t->id = v; break;
	case 0x40: t->ca = (int32_t) t->a >= 0 ? v : t->ca; break;
	case 0x48: taken = true; break;
	case 0x50: taken = (int32_t) t->a > 0; break;
	case 0x58: taken = (int32_t) t->a < 0; break;
	case 0x60: taken = t->a != 0; break;
	case 0x78:
		taken = t->st1 & AOV;
		t->st1 &= ~(uint32_t) AOV;
		break;
	}
	if (taken) {
		t->pc = v;
		t->status |= BRANCHED;
	}
}

void tms57002Sample(struct Tms57002* t, const struct Tms57002Memory* m, unsigned instructions) {
	if (t->status & LOADS_PROGRAM) {
		return;
	}
	t->pc = t->ca = t->id = 0;
	if (!(t->st0 & INCS)) {
		t->ba0--, t->ba1++;
	}
	t->outsideBase = (t->outsideBase - 1) & 0x7FFFF;
	t->st1 &= ~(uint32_t) (AOV | MOV);
	t->status &= ~(uint32_t) IDLE;
	for (; instructions && !(t->status & IDLE); instructions--) {
		struct Step s = { t, t->program[t->pc], 0 };
		if (t->status & (READS | WRITES)) {
			outsideStep(t, m);
		}
		t->maccRead = t->maccWrite, t->maccWrite = t->macc;
		if ((s.code & 0xFC0000) == 0xFC0000) {
			jumps(&s);
		} else {  // (each part only where it does something: the switches' other cases are empty)
			unsigned const n = moves(&s);
			if (n && n < 0x32) {
				moveBefore(&s);
			}
			if (s.code >> 18) {
				arithmetic(&s);
			}
			if (n >= 0x3A) {
				moveAfter(&s);
			}
			t->ca = (uint8_t) (t->ca + (s.next & NEXT_C ? 1 : 0)), t->id = (uint8_t) (t->id + (s.next & NEXT_D ? 1 : 0));
		}
		if (t->repeat) {
			t->repeat--;
		} else if (t->status & BRANCHED) {
			t->status &= ~(uint32_t) BRANCHED;
		} else {
			t->pc++;
		}
		if (t->repeatNext) {
			t->repeat = t->repeatNext, t->repeatNext = 0;
		}
	}
}

// --- The program that runs the board

void tms57002LoadProgram(struct Tms57002* t, bool on) {
	if (on && !(t->status & LOADS_PROGRAM)) {
		t->hosts = t->pc = t->ca = 0;
		t->status &= ~(uint32_t) STAGE;
	}
	t->status = on ? t->status | LOADS_PROGRAM : t->status & ~(uint32_t) LOADS_PROGRAM;
}
void tms57002LoadC(struct Tms57002* t, bool on) {
	if (on && !(t->status & LOADS_C)) {
		t->hosts = 0;
	}
	t->status = on ? t->status | LOADS_C : t->status & ~(uint32_t) LOADS_C;
}

void tms57002Write(struct Tms57002* t, uint8_t data) {
	uint32_t const what = t->status & (LOADS_PROGRAM | LOADS_C);
	if (!what) {
		t->hosts = 0;
		t->status &= ~(uint32_t) HAS_PLACE;
		return;
	}
	if (what == LOADS_C && !(t->status & HAS_PLACE)) {
		t->updateAt = data;
		t->hosts = 0;
		t->status |= HAS_PLACE;
		return;
	}
	t->host[t->hosts++ & 3] = data;
	if (t->hosts < (what == LOADS_PROGRAM ? 3 : 4)) {
		return;
	}
	uint32_t const v = (uint32_t) t->host[0] << 24 | (uint32_t) t->host[1] << 16 | (uint32_t) t->host[2] << 8 | t->host[3];
	t->hosts = 0;
	if (what == LOADS_C) {
		t->status &= ~(uint32_t) HAS_PLACE;
		t->updates[t->updateHead] = v;
		t->updateHead = (t->updateHead + 1) & 15;
	} else if (what == LOADS_PROGRAM) {
		uint32_t const stage = t->status & STAGE;
		if (stage == STAGE_ST0) {
			t->st0 = v >> 8;
		} else if (stage == STAGE_ST1) {
			t->st1 = v >> 8;
		} else {
			t->program[t->pc++] = v >> 8;
			return;
		}
		t->status = (t->status & ~(uint32_t) STAGE) | (stage == STAGE_ST0 ? STAGE_ST1 : STAGE_PROGRAM);
	} else {
		t->c[t->ca++] = v;
	}
}

uint8_t tms57002Read(struct Tms57002* t) {
	if (!(t->status & HOST)) {
		return 0xFF;
	}
	uint8_t const v = t->host[t->hosts & 3];
	if (++t->hosts >= 4) {
		t->hosts = 0;
		t->status &= ~(uint32_t) HOST;
	}
	return v;
}

void tms57002In(struct Tms57002* t, unsigned n, int32_t v) {
	t->in[n & 3] = (t->st0 & SHIFTED_IN ? (uint32_t) v << 8 : (uint32_t) v) & 0xFFFFFF;
}
int32_t tms57002Out(const struct Tms57002* t, unsigned n) {
	return (int32_t) (t->out[n & 3] << 8) >> 16;
}

bool tms57002Empty(const struct Tms57002* t) {
	return t->updateHead == t->updateTail;
}
bool tms57002Ready(const struct Tms57002* t) {
	return !(t->status & HOST);
}
bool tms57002Runs(const struct Tms57002* t) {
	return t->pc != 0;
}

void tms57002Reset(struct Tms57002* t) {
	t->status = (t->status & (LOADS_PROGRAM | LOADS_C | HAS_PLACE)) | IDLE;
	t->pc = t->ca = t->id = t->ba0 = t->ba1 = t->hosts = 0;
	t->repeat = t->repeatNext = t->updateAt = t->updateHead = t->updateTail = 0;
	t->st0 &= ~(uint32_t) 0x3FEF;
	t->st1 &= ~(uint32_t) (AOV | SFAI | SFAO | AOVM | MOVM | MOV | SFMA | SFMO | RND | CRM | DBP);
	t->outsideBase = t->outsideAt = 0;
}
void tms57002Power(struct Tms57002* t) {
	memset(t, 0, sizeof(*t));
	t->status = IDLE;
}
void tms57002Loaded(struct Tms57002* t) {
	t->hosts &= 3, t->updateHead &= 15, t->updateTail &= 15;
	t->outsideBase &= 0x7FFFF, t->outsidePlace &= 0xFFFFF;
	int64_t const most = (int64_t) 1 << 62;
	t->macc = t->macc < -most || t->macc > most ? 0 : t->macc;
}
