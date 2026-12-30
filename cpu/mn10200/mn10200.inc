/* Copyright (c) Olivier Galibert, R. Belmont, hap
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/cpu/mn10200/mn10200.cpp (BSD-3-Clause). */

// The MN10200's steps (mn10200.h has its state). Included by each board after it defines:
//   MN10200_NAME(x)              a prefix for the functions made here
//   MN10200_BUS                  the type that the board's side is, given to each of these as m
//   MN10200_READ8(m, a), MN10200_READ16(m, a), MN10200_WRITE8(m, a, v), MN10200_WRITE16(m, a, v)
//                                its bus, with 24-bit addresses, even ones for 16 bits
//   MN10200_FETCH(m, a)          a byte of the program
//   MN10200_IN(m, port), MN10200_OUT(m, port, v)  its ports 0 to 3
// and gets MN10200_NAME(Power)(c), MN10200_NAME(Run)(c, m, until), MN10200_NAME(Pin)(c, n, high) for its four interrupt pins, and
// MN10200_NAME(Loaded)(c) for after a save state is put back.

#include <string.h>

#define MN(x) MN10200_NAME(x)

enum {
	MN(ZF) = 1, MN(NF) = 2, MN(CF) = 4, MN(VF) = 8,  // of 16 bits; the same four times 16 are of 24
	MN(IE) = 0x800,
};

// --- The interrupts and timers

static void MN(Pin)(struct Mn10200* c, unsigned n, bool high) {
	bool const was = c->pins >> n & 1;
	unsigned const how = c->edges >> (n * 2) & 3;
	c->pins = (uint8_t) ((c->pins & ~(1u << n)) | (unsigned) high << n);
	if (how & 2 ? high == (how & 1) && was != high : high == (how & 1)) {
		c->asked[8] |= (uint8_t) (0x10 << n);
		c->check = true;
	}
}
static void MN(Levels)(struct Mn10200* c) {
	for (unsigned n = 0; n < 4; n++) {
		if ((c->pins >> n & 1u) == (c->edges >> (n * 2) & 3u)) {
			c->asked[8] |= (uint8_t) (0x10 << n);
		}
	}
	c->check = true;
}

static void MN(FindNext)(struct Mn10200* c) {
	c->next = INT64_MAX;
	for (unsigned n = 0; n < MN10200_TIMERS; n++) {
		c->next = c->due[n] < c->next ? c->due[n] : c->next;
	}
}
static void MN(Start)(struct Mn10200* c, unsigned n) {
	const struct Mn10200Timer *t = &c->timers[n], *by = &c->prescalers[t->mode & 1];
	bool const on = (t->mode & 0x82) == 0x82 && by->mode & 0x80;
	c->due[n] = on ? c->clock + (int64_t) (by->base + 1) * (t->count + 1) : INT64_MAX;
}
// Whether the timer goes on from its top, as one that has others after it does until they end too
static bool MN(Ends)(struct Mn10200* c, unsigned n) {
	struct Mn10200Timer* const after = n + 1 < MN10200_TIMERS ? &c->timers[n + 1] : NULL;
	if (!after || (after->mode & 0x83) != 0x81) {
		c->asked[1 + (n >> 2)] |= (uint8_t) (0x10 << (n & 3));
		c->check = true;
		return false;
	}
	if (--after->count == 0xFF && !MN(Ends)(c, n + 1)) {
		after->count = after->base;
		return false;
	}
	return true;
}
static void MN(Timers)(struct Mn10200* c) {
	for (unsigned n = 0; n < MN10200_TIMERS; n++) {
		if (c->due[n] <= c->clock) {
			c->timers[n].count = MN(Ends)(c, n) ? 0xFF : c->timers[n].base;
			int64_t const was = c->due[n], now = c->clock;
			c->clock = was;
			MN(Start)(c, n);
			c->clock = now;
		}
	}
	MN(FindNext)(c);
}

// --- Its own registers, 0xFC00 to 0xFFFF

static uint8_t MN(PortMask)(unsigned n) {
	return n == 2 ? 0x0F : n == 3 ? 0x1F : 0xFF;
}
static void MN(RegisterWrite)(struct Mn10200* c, MN10200_BUS* m, unsigned n, uint8_t v) {
	c->other[n] = n == 0x3B1 ? v & 0x3F : n == 0x3B0 || n == 0x3F3 ? v & 0x7F : n >= 0x280 && n < 0x300 ? v & 7 : v;
	if (n == 0x40) {
		c->nmi &= v;
	} else if (n >= 0x42 && n < 0x56) {
		unsigned const group = (n & 0x3F) >> 1;
		if (n & 1) {
			c->allowed[group] = v;
			c->check = true;
		} else {
			c->asked[group] &= v;
			if (group == 8) {
				MN(Levels)(c);
			}
		}
	} else if (n == 0x56) {
		c->edges = v;
		MN(Levels)(c);
	} else if (n == 0x57) {
		c->edgesHigh = v & 3;
	} else if (n >= 0x210 && n < 0x21A) {
		c->timers[n & 15].base = v;
	} else if (n == 0x21A || n == 0x21B) {
		c->prescalers[n & 1].base = v;
	} else if (n >= 0x220 && n < 0x22A) {
		struct Mn10200Timer* const t = &c->timers[n & 15];
		t->mode = v & 0xC3;
		t->count = v & 0x40 ? t->base : t->count;
		MN(Start)(c, n & 15);
		MN(FindNext)(c);
	} else if (n == 0x22A || n == 0x22B) {
		struct Mn10200Timer* const t = &c->prescalers[n & 1];
		t->mode = v & 0xC0;
		t->count = v & 0x40 ? t->base : t->count;
		for (unsigned i = 0; i < MN10200_TIMERS; i++) {
			MN(Start)(c, i);
		}
		MN(FindNext)(c);
	} else if (n == 0x264 || (n >= 0x3C0 && n < 0x3C4 && n != 0x3C1)) {
		unsigned const port = n == 0x264 ? 1 : n & 3;
		c->out[port] = v & MN(PortMask)(port);
		MN10200_OUT(m, port, (uint8_t) (c->out[port] | (c->direction[port] ^ MN(PortMask)(port))));
	} else if (n >= 0x3E0 && n < 0x3E4) {
		c->direction[n & 3] = v & MN(PortMask)(n & 3);
	}
}
static uint8_t MN(RegisterRead)(struct Mn10200* c, MN10200_BUS* m, unsigned n) {
	if (n == 0x0E) {
		return (uint8_t) (c->group << 1);
	}
	if (n == 0x40) {
		return c->nmi;
	}
	if (n >= 0x42 && n < 0x56) {
		unsigned const group = (n & 0x3F) >> 1;
		return n & 1 ? c->allowed[group] : (uint8_t) ((c->asked[group] & 0xF0) | (c->asked[group] >> 4 & c->allowed[group]));
	}
	if (n == 0x57) {
		return (uint8_t) (c->edgesHigh | c->pins << 4);
	}
	if (n == 0x183) {
		return 0x10;
	}
	if (n >= 0x200 && n < 0x20A) {
		return c->timers[n & 15].count;
	}
	if (n == 0x20A || n == 0x20B) {
		return c->prescalers[n & 1].count;
	}
	if (n >= 0x220 && n < 0x22C) {
		return n < 0x22A ? c->timers[n & 15].mode : c->prescalers[n & 1].mode;
	}
	if (n == 0x264 || (n >= 0x3C0 && n < 0x3C4 && n != 0x3C1)) {
		return c->out[n == 0x264 ? 1 : n & 3];
	}
	if (n >= 0x3D0 && n < 0x3D4) {
		return (uint8_t) ((MN10200_IN(m, n & 3) & MN(PortMask)(n & 3)) | c->direction[n & 3]);
	}
	if (n >= 0x3E0 && n < 0x3E4) {
		return c->direction[n & 3];
	}
	bool const kept = n == 0x56 || n == 0x180 || n == 0x181 || n == 0x190 || n == 0x191 || (n >= 0x210 && n < 0x21C) || (n >= 0x28C && n < 0x300 && (n & 15) == 12) ||
		n == 0x3B0 || n == 0x3B1 || n == 0x3F3;
	return kept ? c->other[n] : 0;
}

// --- The bus

static uint8_t MN(Read8)(struct Mn10200* c, MN10200_BUS* m, uint32_t a) {
	a &= 0xFFFFFF;
	return a >> 10 == 0x3F ? MN(RegisterRead)(c, m, a & 0x3FF) : MN10200_READ8(m, a);
}
static uint32_t MN(Read16)(struct Mn10200* c, MN10200_BUS* m, uint32_t a) {
	a &= 0xFFFFFE;
	if (a >> 10 == 0x3F) {
		uint32_t const low = MN(RegisterRead)(c, m, a & 0x3FF);
		return low | (uint32_t) MN(RegisterRead)(c, m, (a & 0x3FF) + 1) << 8;
	}
	return MN10200_READ16(m, a);
}
static uint32_t MN(Read24)(struct Mn10200* c, MN10200_BUS* m, uint32_t a) {
	uint32_t const low = MN(Read16)(c, m, a);
	return low | (uint32_t) MN(Read8)(c, m, (a & ~1u) + 2) << 16;
}
static uint32_t MN(Read16Signed)(struct Mn10200* c, MN10200_BUS* m, uint32_t a) {
	return (uint32_t) (int16_t) MN(Read16)(c, m, a);
}
static void MN(Write8)(struct Mn10200* c, MN10200_BUS* m, uint32_t a, uint32_t v) {
	a &= 0xFFFFFF;
	if (a >> 10 == 0x3F) {
		MN(RegisterWrite)(c, m, a & 0x3FF, (uint8_t) v);
	} else {
		MN10200_WRITE8(m, a, (uint8_t) v);
	}
}
static void MN(Write16)(struct Mn10200* c, MN10200_BUS* m, uint32_t a, uint32_t v) {
	a &= 0xFFFFFE;
	if (a >> 10 == 0x3F) {
		MN(RegisterWrite)(c, m, a & 0x3FF, (uint8_t) v);
		MN(RegisterWrite)(c, m, (a & 0x3FF) + 1, (uint8_t) (v >> 8));
	} else {
		MN10200_WRITE16(m, a, (uint16_t) v);
	}
}
static void MN(Write24)(struct Mn10200* c, MN10200_BUS* m, uint32_t a, uint32_t v) {
	MN(Write16)(c, m, a, v);
	MN(Write8)(c, m, (a & ~1u) + 2, v >> 16);
}

static uint32_t MN(Take)(struct Mn10200* c, MN10200_BUS* m, unsigned bytes) {
	uint32_t v = 0;
	for (unsigned i = 0; i < bytes; i++) {
		v |= (uint32_t) MN10200_FETCH(m, c->pc) << (8 * i);
		c->pc = (c->pc + 1) & 0xFFFFFF;
	}
	return v;
}
static uint32_t MN(Signed)(uint32_t v, unsigned bytes) {
	return bytes == 1 ? (uint32_t) (int8_t) v : bytes == 2 ? (uint32_t) (int16_t) v : v;
}

// --- Arithmetic

static uint32_t MN(Flags)(struct Mn10200* c, uint32_t r, uint32_t over, bool carry) {
	c->psw = (uint16_t) ((c->psw & 0xFF00) | (over >> 23 & 1) << 7 | (r >> 24 & 1) << 6 | (r >> 23 & 1) << 5 | (uint32_t) !(r & 0xFFFFFF) << 4 |
		(over >> 15 & 1) << 3 | (uint32_t) carry << 2 | (r >> 15 & 1) << 1 | (uint32_t) !(r & 0xFFFF));
	return r;
}
static uint32_t MN(Add)(struct Mn10200* c, uint32_t a, uint32_t b, uint32_t more) {
	uint32_t const r = (a & 0xFFFFFF) + (b & 0xFFFFFF) + more;
	return MN(Flags)(c, r, (a ^ r) & (b ^ r), ((a & 0xFFFF) + (b & 0xFFFF) + more) >> 16 & 1);
}
static uint32_t MN(Sub)(struct Mn10200* c, uint32_t a, uint32_t b, uint32_t more) {
	uint32_t const r = (a & 0xFFFFFF) - (b & 0xFFFFFF) - more;
	return MN(Flags)(c, r, (a ^ b) & (a ^ r), ((a & 0xFFFF) - (b & 0xFFFF) - more) >> 16 & 1);
}
static uint32_t MN(Test)(struct Mn10200* c, uint32_t v) {
	c->psw = (uint16_t) ((c->psw & 0xFFF0) | (v >> 15 & 1) << 1 | (uint32_t) !(v & 0xFFFF));
	return v;
}
static uint32_t MN(Shifted)(struct Mn10200* c, uint32_t v, uint32_t r, bool out) {
	MN(Test)(c, r);
	c->psw |= out ? MN(CF) : 0;
	return (v & 0xFF0000) | (r & 0xFFFF);
}

// The sixteen conditions of the branches, by the low bits of their codes, on the 16-bit flags or the 24-bit ones
static bool MN(Holds)(const struct Mn10200* c, unsigned n, bool wide) {
	unsigned const f = wide ? c->psw >> 4 : c->psw;
	bool const z = f & 1, minus = f & 2, carry = f & 4, over = f & 8;
	switch (n) {
	case 0x0: return minus != over;
	case 0x1: return !z && minus == over;
	case 0x2: return minus == over;
	case 0x3: return z || minus != over;
	case 0x4: return carry;
	case 0x5: return !carry && !z;
	case 0x6: return !carry;
	case 0x7: return carry || z;
	case 0x8: return z;
	case 0x9: return !z;
	case 0xA: return true;
	case 0xC: return !over;
	case 0xD: return over;
	case 0xE: return !minus;
	default: return minus;
	}
}

static void MN(Jump)(struct Mn10200* c, uint32_t to) {
	c->pc = to & 0xFFFFFF;
}
static void MN(Call)(struct Mn10200* c, MN10200_BUS* m, uint32_t to) {
	c->a[3] -= 4;
	MN(Write24)(c, m, c->a[3], c->pc);
	MN(Jump)(c, to);
}
static void MN(Branch)(struct Mn10200* c, MN10200_BUS* m, bool taken) {
	uint32_t const by = MN(Signed)(MN(Take)(c, m, 1), 1);
	if (taken) {
		c->clock++;
		MN(Jump)(c, c->pc - 1 + by);  // (from the place of the byte that says how far)
		c->pc = (c->pc + 1) & 0xFFFFFF;
	}
}
static void MN(Wrong)(struct Mn10200* c) {
	c->nmi |= 2;
	c->check = true;
}

// --- The instructions. The codes after F0 to F7 are second bytes, most with an address register in bits 2-3 and another register in bits 0-1.

static void MN(F0)(struct Mn10200* c, MN10200_BUS* m) {
	unsigned const op = MN(Take)(c, m, 1), x = op & 3;
	uint32_t const at = c->a[op >> 2 & 3];
	c->clock++;
	if (op >= 0x40) {
		uint32_t const place = at + c->d[op >> 4 & 3];
		if (op < 0x80) {
			c->d[x] = (uint32_t) (int8_t) MN(Read8)(c, m, place);
		} else if (op < 0xC0) {
			c->d[x] = MN(Read8)(c, m, place);
		} else {
			MN(Write8)(c, m, place, c->d[x]);
		}
	} else if (op >= 0x20) {
		c->clock += 3;
		uint32_t const v = MN(Read8)(c, m, at);
		MN(Test)(c, v & c->d[x]);
		MN(Write8)(c, m, at, op < 0x30 ? v | c->d[x] : v & ~c->d[x]);
	} else if (op < 0x10 && x == 0) {
		c->clock++;
		MN(Jump)(c, at);
	} else if (op < 0x10 && x == 1) {
		c->clock += 3;
		MN(Call)(c, m, at);
	} else {
		MN(Wrong)(c);
	}
}

static void MN(F1)(struct Mn10200* c, MN10200_BUS* m) {
	unsigned const op = MN(Take)(c, m, 1), x = op & 3;
	uint32_t const place = c->a[op >> 2 & 3] + c->d[op >> 4 & 3];
	c->clock++;
	switch (op >> 6) {
	case 0: c->clock++, c->a[x] = MN(Read24)(c, m, place); break;
	case 1: c->d[x] = MN(Read16Signed)(c, m, place); break;
	case 2: c->clock++, MN(Write24)(c, m, place, c->a[x]); break;
	case 3: MN(Write16)(c, m, place, c->d[x]); break;
	}
}

static void MN(F2)(struct Mn10200* c, MN10200_BUS* m) {
	unsigned const op = MN(Take)(c, m, 1), carry = c->psw & MN(CF) ? 1 : 0;
	uint32_t *const a = &c->a[op & 3], *const d = &c->d[op & 3];
	uint32_t const fromA = c->a[op >> 2 & 3], fromD = c->d[op >> 2 & 3];
	uint16_t const zero = (uint16_t) (~(unsigned) MN(ZF) | (c->psw & MN(ZF)));  // with a carry in, only a zero before stays one
	c->clock++;
	switch (op >> 4) {
	case 0x0: *a = MN(Add)(c, *a, fromD, 0); break;
	case 0x1: *a = MN(Sub)(c, *a, fromD, 0); break;
	case 0x2: MN(Sub)(c, *a, fromD, 0); break;
	case 0x3: *a = fromD; break;
	case 0x4: *a = MN(Add)(c, *a, fromA, 0); break;
	case 0x5: *a = MN(Sub)(c, *a, fromA, 0); break;
	case 0x6: MN(Sub)(c, *a, fromA, 0); break;
	case 0x7: *a = fromA; break;
	case 0x8: *d = MN(Add)(c, *d, fromD, carry), c->psw &= zero; break;
	case 0x9: *d = MN(Sub)(c, *d, fromD, carry), c->psw &= zero; break;
	case 0xC: *d = MN(Add)(c, *d, fromA, 0); break;
	case 0xD: *d = MN(Sub)(c, *d, fromA, 0); break;
	case 0xE: MN(Sub)(c, *d, fromA, 0); break;
	case 0xF: *d = fromA; break;
	default: MN(Wrong)(c); break;
	}
}

static void MN(Multiplied)(struct Mn10200* c, uint32_t* d, uint32_t r) {
	c->clock += 10;
	*d = r & 0xFFFFFF;
	c->mdr = (uint16_t) (r >> 16);
	c->psw = (uint16_t) ((c->psw & 0xFF00) | (r >> 31) << 1 | (uint32_t) !r);
}
static void MN(Divide)(struct Mn10200* c, uint32_t* d, uint32_t by) {
	uint32_t const n = (uint32_t) c->mdr << 16 | (*d & 0xFFFF);
	c->clock += 11;
	c->psw &= 0xFF00;
	by &= 0xFFFF;
	if (!by || n / by >= 0x10000) {
		c->psw |= MN(VF);
		return;
	}
	*d = n / by;
	c->mdr = (uint16_t) (n % by);
	c->psw |= (uint16_t) ((*d ? 0 : 0x11) | (*d >> 15 & 1) << 1);
}
static void MN(F3)(struct Mn10200* c, MN10200_BUS* m) {
	unsigned const op = MN(Take)(c, m, 1), carry = c->psw & MN(CF) ? 1 : 0;
	uint32_t *const d = &c->d[op & 3], *const other = &c->d[op >> 2 & 3];
	uint32_t const from = *other, v = *d;
	c->clock++;
	switch (op >> 4) {
	case 0x0: *d = MN(Test)(c, v & (0xFF0000 | from)); break;
	case 0x1: *d = MN(Test)(c, v | (from & 0xFFFF)); break;
	case 0x2: *d = MN(Test)(c, v ^ (from & 0xFFFF)); break;
	case 0x3:
		switch (op >> 2 & 3) {
		case 0: *d = MN(Shifted)(c, v, (v << 1 & 0xFFFE) | carry, v >> 15 & 1); break;
		case 1: *d = MN(Shifted)(c, v, (v >> 1 & 0x7FFF) | carry << 15, v & 1); break;
		case 2: *d = MN(Shifted)(c, v, (v >> 1 & 0x7FFF) | (v & 0x8000), v & 1); break;
		case 3: *d = MN(Shifted)(c, v, v >> 1 & 0x7FFF, v & 1); break;
		}
		break;
	case 0x4: MN(Multiplied)(c, d, (uint32_t) ((int16_t) v * (int16_t) from)); break;
	case 0x5: MN(Multiplied)(c, d, (v & 0xFFFF) * (from & 0xFFFF)); break;
	case 0x6: MN(Divide)(c, d, from); break;
	case 0x9: MN(Sub)(c, v, from, 0); break;
	case 0xC:
		if ((op & 3) == 0) {
			c->mdr = (uint16_t) from;
		} else if ((op & 3) == 1) {
			c->clock++;
			c->mdr = from & 0x8000 ? 0xFFFF : 0;
		} else {
			MN(Wrong)(c);
		}
		break;
	case 0xD:
		if (op & 3) {
			MN(Wrong)(c);
		} else {
			c->clock++;
			c->psw = (uint16_t) from;
			c->check = true;
		}
		break;
	case 0xE:
		if (op < 0xE4) {
			*d = c->mdr;
		} else if (op < 0xE8) {
			*d = MN(Test)(c, v ^ 0xFFFF);
		} else {
			MN(Wrong)(c);
		}
		break;
	case 0xF:
		if (op < 0xF4) {
			*d = c->psw;
		} else {
			MN(Wrong)(c);
		}
		break;
	default: MN(Wrong)(c); break;
	}
}

static void MN(F4)(struct Mn10200* c, MN10200_BUS* m) {
	unsigned const op = MN(Take)(c, m, 1);
	uint32_t const n = MN(Take)(c, m, 3), at = n + c->a[op >> 2 & 3];
	uint32_t *const a = &c->a[op & 3], *const d = &c->d[op & 3];
	c->clock += 2;
	switch (op >> 4) {
	case 0x0: MN(Write16)(c, m, at, *d); return;
	case 0x1: c->clock++, MN(Write24)(c, m, at, *a); return;
	case 0x2: MN(Write8)(c, m, at, *d); return;
	case 0x3: c->clock++, MN(Write24)(c, m, at, *d); return;
	case 0x8: *d = MN(Read16Signed)(c, m, at); return;
	case 0x9: *d = MN(Read8)(c, m, at); return;
	case 0xA: *d = (uint32_t) (int8_t) MN(Read8)(c, m, at); return;
	case 0xB: c->clock++, *d = MN(Read24)(c, m, at); return;
	case 0xF: c->clock++, *a = MN(Read24)(c, m, at); return;
	}
	switch (op >> 2) {
	case 0x40 >> 2: MN(Write16)(c, m, n, *d); return;
	case 0x44 >> 2: MN(Write8)(c, m, n, *d); return;
	case 0x50 >> 2: c->clock++, MN(Write24)(c, m, n, *a); return;
	case 0x60 >> 2: *d = MN(Add)(c, *d, n, 0); return;
	case 0x64 >> 2: *a = MN(Add)(c, *a, n, 0); return;
	case 0x68 >> 2: *d = MN(Sub)(c, *d, n, 0); return;
	case 0x6C >> 2: *a = MN(Sub)(c, *a, n, 0); return;
	case 0x70 >> 2: *d = n; return;
	case 0x74 >> 2: *a = n; return;
	case 0x78 >> 2: MN(Sub)(c, *d, n, 0); return;
	case 0x7C >> 2: MN(Sub)(c, *a, n, 0); return;
	case 0xC0 >> 2: *d = MN(Read16Signed)(c, m, n); return;
	case 0xC4 >> 2: *d = (uint32_t) (int8_t) MN(Read8)(c, m, n); return;
	case 0xC8 >> 2: *d = MN(Read8)(c, m, n); return;
	case 0xD0 >> 2: c->clock++, *a = MN(Read24)(c, m, n); return;
	}
	if (op == 0xE0) {
		c->clock++;
		MN(Jump)(c, c->pc + n);
	} else if (op == 0xE1) {
		c->clock += 2;
		MN(Call)(c, m, c->pc + n);
	} else {
		MN(Wrong)(c);
	}
}

static void MN(F5)(struct Mn10200* c, MN10200_BUS* m) {
	unsigned const op = MN(Take)(c, m, 1);
	c->clock++;
	if (op >= 0xE0) {
		bool const wide = op < 0xF0, there = wide ? op != 0xEA && op != 0xEB : op >= 0xFC;
		MN(Branch)(c, m, there && MN(Holds)(c, op & 15, wide));
		if (!there) {
			MN(Wrong)(c);
		}
		return;
	}
	uint32_t const n = MN(Take)(c, m, 1), at = c->a[op >> 2 & 3] + MN(Signed)(n, 1);
	uint32_t* const d = &c->d[op & 3];
	switch (op >> 4) {
	case 0x0:
		switch (op >> 2 & 3) {
		case 0: *d = MN(Test)(c, *d & (0xFF0000 | n)); break;
		case 1: MN(Test)(c, *d & n); break;
		case 2: *d = MN(Test)(c, *d | n); break;
		case 3: c->a[op & 3] += MN(Signed)(n, 1); break;
		}
		break;
	case 0x1: MN(Write8)(c, m, at, *d); break;
	case 0x2: *d = (uint32_t) (int8_t) MN(Read8)(c, m, at); break;
	case 0x3: *d = MN(Read8)(c, m, at); break;
	case 0x5: c->clock++, MN(Write24)(c, m, at, *d); break;
	case 0x7: c->clock++, *d = MN(Read24)(c, m, at); break;
	default: MN(Wrong)(c); break;
	}
}

static void MN(F7)(struct Mn10200* c, MN10200_BUS* m) {
	unsigned const op = MN(Take)(c, m, 1);
	uint32_t const n = MN(Take)(c, m, 2), by = MN(Signed)(n, 2), at = c->a[op >> 2 & 3] + by;
	uint32_t *const a = &c->a[op & 3], *const d = &c->d[op & 3];
	c->clock++;
	switch (op >> 4) {
	case 0x5: *d = MN(Read8)(c, m, at); return;
	case 0x6: c->clock++, MN(Write24)(c, m, at, *d); return;
	case 0x7: c->clock++, *d = MN(Read24)(c, m, at); return;
	case 0x8: MN(Write16)(c, m, at, *d); return;
	case 0x9: MN(Write8)(c, m, at, *d); return;
	case 0xA: c->clock++, MN(Write24)(c, m, at, *a); return;
	case 0xB: c->clock++, *a = MN(Read24)(c, m, at); return;
	case 0xC: *d = MN(Read16Signed)(c, m, at); return;
	case 0xD: *d = (uint32_t) (int8_t) MN(Read8)(c, m, at); return;
	}
	switch (op >> 2) {
	case 0x00 >> 2: *d = MN(Test)(c, *d & (0xFF0000 | n)); return;
	case 0x04 >> 2: MN(Test)(c, *d & n); return;
	case 0x08 >> 2: *a = MN(Add)(c, *a, by, 0); return;
	case 0x0C >> 2: *a = MN(Sub)(c, *a, by, 0); return;
	case 0x18 >> 2: *d = MN(Add)(c, *d, by, 0); return;
	case 0x1C >> 2: *d = MN(Sub)(c, *d, by, 0); return;
	case 0x20 >> 2: c->clock++, MN(Write24)(c, m, n, *a); return;
	case 0x30 >> 2: c->clock++, *a = MN(Read24)(c, m, n); return;
	case 0x40 >> 2: *d = MN(Test)(c, *d | n); return;
	case 0x48 >> 2: MN(Sub)(c, *d, by, 0); return;
	case 0x4C >> 2: *d = MN(Test)(c, *d ^ n); return;
	}
	if (op == 0x10) {
		c->clock++;
		c->psw &= (uint16_t) n;
	} else if (op == 0x14) {
		c->clock++;
		c->psw |= (uint16_t) n;
		c->check = true;
	} else {
		MN(Wrong)(c);
	}
}

static void MN(One)(struct Mn10200* c, MN10200_BUS* m) {
	unsigned const op = MN(Take)(c, m, 1);
	uint32_t *const a = &c->a[op & 3], *const d = &c->d[op & 3], *const at = &c->a[op >> 2 & 3];
	uint32_t n;
	c->clock++;
	switch (op >> 4) {
	case 0x0: MN(Write16)(c, m, *at, *d); return;
	case 0x1: MN(Write8)(c, m, *at, *d); return;
	case 0x2: *d = MN(Read16Signed)(c, m, *at); return;
	case 0x3: *d = MN(Read8)(c, m, *at); return;
	case 0x4: n = MN(Signed)(MN(Take)(c, m, 1), 1), MN(Write16)(c, m, *at + n, *d); return;
	case 0x5: n = MN(Signed)(MN(Take)(c, m, 1), 1), c->clock++, MN(Write24)(c, m, *at + n, *a); return;
	case 0x6: n = MN(Signed)(MN(Take)(c, m, 1), 1), *d = MN(Read16Signed)(c, m, *at + n); return;
	case 0x7: n = MN(Signed)(MN(Take)(c, m, 1), 1), c->clock++, *a = MN(Read24)(c, m, *at + n); return;
	case 0x8: *d = (op >> 2 & 3) == (op & 3) ? MN(Signed)(MN(Take)(c, m, 1), 1) : c->d[op >> 2 & 3]; return;
	case 0x9: *d = MN(Add)(c, *d, c->d[op >> 2 & 3], 0); return;
	case 0xA: *d = MN(Sub)(c, *d, c->d[op >> 2 & 3], 0); return;
	case 0xE:
		if (op < 0xEB) {
			MN(Branch)(c, m, MN(Holds)(c, op & 15, false));
			return;
		}
		if (op == 0xEB) {
			c->clock += 5;
			c->psw = (uint16_t) MN(Read16)(c, m, c->a[3]);
			MN(Jump)(c, MN(Read24)(c, m, c->a[3] + 2));
			c->a[3] += 6;
			c->check = true;
			return;
		}
		break;
	}
	switch (op >> 2) {
	case 0xB0 >> 2: *d = (uint32_t) (int16_t) *d; return;
	case 0xB4 >> 2: *d = (uint16_t) *d; return;
	case 0xB8 >> 2: *d = (uint32_t) (int8_t) *d; return;
	case 0xBC >> 2: *d = (uint8_t) *d; return;
	case 0xC0 >> 2: n = MN(Take)(c, m, 2), MN(Write16)(c, m, n, *d); return;
	case 0xC4 >> 2: n = MN(Take)(c, m, 2), MN(Write8)(c, m, n, *d); return;
	case 0xC8 >> 2: n = MN(Take)(c, m, 2), *d = MN(Read16Signed)(c, m, n); return;
	case 0xCC >> 2: n = MN(Take)(c, m, 2), *d = MN(Read8)(c, m, n); return;
	case 0xD0 >> 2: *a = MN(Add)(c, *a, MN(Signed)(MN(Take)(c, m, 1), 1), 0); return;
	case 0xD4 >> 2: *d = MN(Add)(c, *d, MN(Signed)(MN(Take)(c, m, 1), 1), 0); return;
	case 0xD8 >> 2: MN(Sub)(c, *d, MN(Signed)(MN(Take)(c, m, 1), 1), 0); return;
	case 0xDC >> 2: *a = MN(Take)(c, m, 2); return;
	case 0xEC >> 2: MN(Sub)(c, *a, MN(Take)(c, m, 2), 0); return;
	case 0xF8 >> 2: *d = MN(Signed)(MN(Take)(c, m, 2), 2); return;
	}
	switch (op) {
	case 0xF0: MN(F0)(c, m); return;
	case 0xF1: MN(F1)(c, m); return;
	case 0xF2: MN(F2)(c, m); return;
	case 0xF3: MN(F3)(c, m); return;
	case 0xF4: MN(F4)(c, m); return;
	case 0xF5: MN(F5)(c, m); return;
	case 0xF6: return;
	case 0xF7: MN(F7)(c, m); return;
	case 0xFC: n = MN(Signed)(MN(Take)(c, m, 2), 2), c->clock++, MN(Jump)(c, c->pc + n); return;
	case 0xFD: n = MN(Signed)(MN(Take)(c, m, 2), 2), c->clock += 3, MN(Call)(c, m, c->pc + n); return;
	case 0xFE:
		c->clock += 4;
		MN(Jump)(c, MN(Read24)(c, m, c->a[3]));
		c->a[3] += 4;
		return;
	default: MN(Wrong)(c); return;
	}
}

static void MN(Interrupts)(struct Mn10200* c, MN10200_BUS* m) {
	c->check = false;
	if (!c->nmi && !(c->psw & MN(IE))) {
		return;
	}
	unsigned level = c->psw >> 8 & 7, group = 0;
	for (unsigned n = 1; n < MN10200_GROUPS; n++) {
		if ((c->asked[n] >> 4 & c->allowed[n] & 15) && (c->allowed[n] >> 4 & 7u) < level) {
			level = c->allowed[n] >> 4 & 7, group = n;
		}
	}
	if (!c->nmi && !group) {
		return;
	}
	level = group ? level : 0;
	c->clock += 7;
	MN(Write24)(c, m, c->a[3] - 4, c->pc);
	MN(Write16)(c, m, c->a[3] - 6, c->psw);
	c->a[3] -= 6;
	c->pc = 0x80008;
	c->psw = (uint16_t) ((c->psw & 0xF0FF) | level << 8);
	c->group = c->nmi ? 0 : (uint8_t) group;
}

static void MN(Run)(struct Mn10200* c, MN10200_BUS* m, int64_t until) {
	while (c->clock < until) {
		if (c->clock >= c->next) {
			MN(Timers)(c);
		}
		if (c->check) {
			MN(Interrupts)(c, m);
		}
		MN(One)(c, m);
	}
}

static void MN(Power)(struct Mn10200* c) {
	memset(c, 0, sizeof(*c));
	c->pc = 0x80000;
	c->pins = 15;
	c->next = INT64_MAX;
	for (unsigned n = 0; n < MN10200_TIMERS; n++) {
		c->due[n] = INT64_MAX;
	}
}

static void MN(Loaded)(struct Mn10200* c) {
	c->pc &= 0xFFFFFF;
	for (unsigned n = 0; n < MN10200_TIMERS; n++) {
		c->due[n] = c->due[n] < c->clock - 100000 ? c->clock : c->due[n];
	}
	MN(FindNext)(c);
}

#undef MN
