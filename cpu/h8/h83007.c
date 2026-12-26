/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/cpu/h8/h8.cpp, h83006.cpp, h8_intc.cpp, h8_port.cpp, h8_sci.cpp, h8_timer16.cpp, h8_watchdog.cpp (BSD-3-Clause). */

#include "h83007.h"

#include <stdlib.h>
#include <string.h>

enum { F_I = 0x80, F_UI = 0x40, F_H = 0x20, F_U = 0x10, F_N = 0x08, F_Z = 0x04, F_V = 0x02, F_C = 0x01, EXR_I = 0x07, EXR_NC = 0x78 };
enum { NEXT_ONE, NEXT_IRQ, NEXT_RESET };
enum { RAM_AT = 0xFFEF20, RAM_END = 0xFFFF20, OWN_LOW = 0xFEE000, OWN_HIGH = 0xFFFF00 };
enum { ON_A = 1, ON_B = 2, ON_END = 4 };                               // a timer's interrupts
enum { MODE_SEVEN = 0x40, MODE_PARITY = 0x20, MODE_ODD = 0x10, MODE_TWO = 0x08 };
enum { ASK_OUT = 0x80, ASK_IN = 0x40, OUT_ON = 0x20, IN_ON = 0x10, ASK_DONE = 0x04 };
enum { EMPTY = 0x80, FULL = 0x40, OVERRUN = 0x20, FRAMING = 0x10, PARITY = 0x08, DONE = 0x04, MULTI = 0x02, MULTI_OUT = 0x01 };
enum { REST, START, BIT, CHECK, STOP, LAST };                          // what a serial line is at
enum { SENDS = 1, RECEIVES = 2 };
enum { DOG_ON = 0x20, DOG_RESETS = 0x40, DOG_OVER = 0x80 };
static const struct H83007Bus* bus;

// --- Interrupts ---

static unsigned slotOf(unsigned vector) {
	static const uint8_t early[24] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4 };
	return vector < 24 ? early[vector] : vector / 4 - 1;
}
static void choose(struct H83007* c) {
	unsigned const least = !(c->CCR & F_I) ? 0 : (c->system & 8) || (c->CCR & F_UI) ? 2 : 1;
	int best = -1;
	c->irq_vector = 0;
	for (uint64_t left = c->asked; left; left &= left - 1) {
		unsigned const vector = (unsigned) __builtin_ctzll(left);
		int const level = c->priority >> (slotOf(vector) ^ 7) & 1;
		if (level >= (int) least && level > best) {
			c->irq_vector = (uint8_t) vector, best = level;
		}
	}
}
static void ask(struct H83007* c, unsigned vector) {
	c->asked |= UINT64_C(1) << vector;
	choose(c);
}

// --- Timers ---

static bool timerShift(const struct H83007Timer* t, unsigned* shift, unsigned* phase) {  // false: something outside counts
	*shift = t->control & 7, *phase = 0;
	if (*shift >= 4) {
		return false;
	}
	if (*shift >= 2) {
		if ((t->control & 0x18) == 8) {
			*phase = 1U << (*shift - 1);
		} else if (t->control & 0x10) {
			--*shift;
		}
	}
	return true;
}
static void timerTo(struct H83007* c, unsigned n, int64_t now) {
	struct H83007Timer* const t = &c->timer[n];
	unsigned shift, phase;
	if (!timerShift(t, &shift, &phase)) {
		return;
	}
	int64_t const before = (t->counted + phase) >> shift, after = (now + phase) >> shift;
	t->counted = now;
	if (!t->on || before == after) {
		return;
	}
	uint32_t const from = t->count;
	int64_t const steps = after - before, far = from + steps;
	if (from >= t->circle && far < 0x10000) {
		t->count = (uint16_t) far;
	} else {
		t->count = (uint16_t) ((from >= t->circle ? far - 0x10000 : far) % t->circle);
	}
	for (unsigned k = 0; k < 2; k++) {
		uint16_t const at = (uint16_t) (t->match[k] + 1);
		bool is = t->count == at || (far == at && far == t->circle);
		if (!is) {
			if (from >= t->circle) {
				is = (at > from && far >= at) || (at <= t->circle && t->count < t->circle && steps - (0x10000 - from) >= at);
			} else if (at <= t->circle) {
				is = steps >= t->circle || (from < at && far >= at) || (t->count <= from && t->count >= at);
			}
		}
		if (is) {
			t->flags |= (uint8_t) (1U << k);
			if (t->asks >> k & 1) {
				ask(c, 24 + 4 * n + k);
			}
		}
	}
	if (far >= 0x10000 && (t->circle == 0x10000 || from >= t->circle)) {
		t->flags |= ON_END;
		if (t->asks & ON_END) {
			ask(c, 26 + 4 * n);
		}
	}
}
static void timerPlan(struct H83007* c, unsigned n, int64_t now) {
	struct H83007Timer* const t = &c->timer[n];
	unsigned shift, phase;
	t->due = 0;
	if (!t->on || !timerShift(t, &shift, &phase)) {
		return;
	}
	unsigned const clears = t->control >> 5 & 3;
	t->circle = clears == 1 ? t->match[0] + 1U : clears == 2 ? t->match[1] + 1U : 0x10000;
	uint32_t const count = t->count;
	uint32_t wait = UINT32_MAX;
	if ((t->asks & ON_END) && (t->circle == 0x10000 || count >= t->circle)) {
		wait = 0x10000 - count;
	}
	for (unsigned k = 0; k < 2; k++) {
		if (t->asks >> k & 1) {
			uint32_t const at = (uint16_t) (t->match[k] + 1);
			uint32_t to = UINT32_MAX;
			if (at > count) {
				if (count >= t->circle || at <= t->circle) {
					to = at - count;
				}
			} else if (at <= t->circle) {
				to = (count < t->circle ? t->circle : 0x10000) - count + at;
			}
			wait = to < wait ? to : wait;
		}
	}
	if (wait != UINT32_MAX) {
		t->due = ((((now + (INT64_C(1) << shift) - phase) >> shift) + wait - 1) << shift) + phase;
	}
}

// --- The watchdog ---

static void restart(struct H83007* c);
static unsigned dogShift(const struct H83007* c) {
	static const uint8_t shifts[8] = { 1, 5, 6, 7, 8, 9, 11, 12 };
	return shifts[c->dog & 7];
}
static void dogTo(struct H83007* c, int64_t now) {
	if (!(c->dog & DOG_ON)) {
		c->dogCount = 0;
		return;
	}
	int64_t const count = c->dogCount + (now >> dogShift(c)) - (c->dogCounted >> dogShift(c));
	c->dogCount = (uint8_t) count, c->dogCounted = now;
	if (count >= 0x100) {
		if (c->dog & DOG_RESETS) {
			restart(c);
		} else if (!(c->dog & DOG_OVER)) {
			c->dog |= DOG_OVER;
			ask(c, 20);
		}
	}
}

// --- Serial lines ---

static bool failed(const struct H83007Serial* s) {
	return s->status & (OVERRUN | PARITY | FRAMING);
}
static void clockOn(struct H83007* c, struct H83007Serial* s, unsigned which) {
	if (s->clocks & which) {
		return;
	}
	*(which == SENDS ? &s->countOut : &s->countIn) = 15;
	s->clocks |= (uint8_t) which;
	if (s->clocks == which) {
		s->step = (2 << 2 * (s->mode & 3)) * (s->rate + 1);
		s->due = (c->clock / s->step + 1) * s->step;
	}
}
static void clockOff(struct H83007Serial* s, unsigned which) {
	s->clocks &= (uint8_t) ~which;
	if (!s->clocks) {
		s->due = 0, s->step = 0;
	}
}
static void send(struct H83007* c, unsigned n) {
	struct H83007Serial* const s = &c->serial[n];
	s->status |= EMPTY;
	s->shiftOut = s->out;
	s->parityOut = !(s->mode & MODE_ODD);
	if (s->control & ASK_OUT) {
		ask(c, 54 + 4 * n);
	}
	s->stateOut = START, s->bitOut = 1;
	clockOn(c, s, SENDS);
}
static void sendBit(struct H83007* c, unsigned n) {  // (nothing listens)
	struct H83007Serial* const s = &c->serial[n];
	switch (s->stateOut) {
	case START:
		s->stateOut = BIT, s->bitOut = s->mode & MODE_SEVEN ? 7 : 8;
		break;
	case BIT:
		s->parityOut ^= s->shiftOut & 1;
		s->shiftOut >>= 1;
		if (!--s->bitOut) {
			s->stateOut = s->mode & MODE_PARITY ? CHECK : STOP;
			s->bitOut = s->stateOut == STOP && (s->mode & MODE_TWO) ? 2 : 1;
		}
		break;
	case CHECK:
		s->stateOut = STOP, s->bitOut = s->mode & MODE_TWO ? 2 : 1;
		break;
	case STOP:
		if (!--s->bitOut) {
			if (!(s->status & EMPTY)) {
				send(c, n);
			} else {
				s->stateOut = LAST;
			}
		}
		break;
	default:
		s->stateOut = REST, s->bitOut = 0;
		clockOff(s, SENDS);
		if (s->control & ASK_DONE) {
			ask(c, 55 + 4 * n);
		}
		if ((s->control & OUT_ON) && !(s->status & EMPTY)) {
			send(c, n);
		} else {
			s->status |= DONE;
		}
	}
}
static void receiveBit(struct H83007* c, unsigned n) {
	struct H83007Serial* const s = &c->serial[n];
	switch (s->stateIn) {
	case START:
		if (s->line) {
			s->stateIn = REST;
			clockOff(s, RECEIVES);
		} else {
			s->stateIn = BIT, s->bitIn = s->mode & MODE_SEVEN ? 7 : 8;
		}
		break;
	case BIT:
		s->shiftIn >>= 1;
		if (s->line) {
			s->parityIn = !s->parityIn;
			s->shiftIn |= s->mode & MODE_SEVEN ? 0x40 : 0x80;
		}
		if (!--s->bitIn) {
			s->stateIn = s->mode & MODE_PARITY ? CHECK : STOP;
		}
		break;
	case CHECK:
		s->parityIn ^= s->line;
		s->stateIn = STOP;
		break;
	case STOP:
		if (!s->line) {
			s->status |= FRAMING;
		} else if ((s->mode & MODE_PARITY) && s->parityIn) {
			s->status |= PARITY;
		} else if (s->status & FULL) {
			s->status |= OVERRUN;
		} else if (!(s->status & FRAMING)) {
			s->status |= FULL;
			s->in = s->shiftIn;
		}
		if (s->control & ASK_IN) {
			ask(c, (failed(s) ? 52 : 53) + 4 * n);
		}
		s->stateIn = REST;
		clockOff(s, RECEIVES);
	}
}
static void serialTo(struct H83007* c, unsigned n, int64_t now) {
	struct H83007Serial* const s = &c->serial[n];
	if (!s->due || now < s->due) {
		return;
	}
	if (s->clocks & SENDS) {
		s->countOut = (s->countOut + 1) & 15;
		if (!s->countOut) {
			sendBit(c, n);
		}
	}
	if (s->clocks & RECEIVES) {
		s->countIn = (s->countIn + 1) & 15;
		if (s->countIn == 8) {
			receiveBit(c, n);
		}
	}
	if (s->clocks) {
		s->due += s->step;
	}
}
void h83007Line(struct H83007* c, unsigned serial, bool level) {
	struct H83007Serial* const s = &c->serial[serial];
	if (level != s->line && (s->clocks & RECEIVES) && (s->countIn == 1 || s->countIn == 15)) {
		s->countIn = 0;
	}
	if (s->stateIn == REST && (s->control & IN_ON) && s->line && !level) {
		s->parityIn = !(s->mode & MODE_ODD);
		s->shiftIn = 0;
		s->stateIn = START, s->bitIn = 1;
		clockOn(c, s, RECEIVES);
		if (!c->due || s->due < c->due) {
			c->due = s->due;
		}
	}
	s->line = level;
}
static uint8_t serialRead(struct H83007Serial* s, unsigned reg) {
	switch (reg) {
	case 0: return s->mode;
	case 1: return s->rate;
	case 2: return s->control;
	case 3: return s->out;
	case 4: return s->seen = s->status;
	case 5: return s->in;
	}
	return 0;
}
static void serialWrite(struct H83007* c, unsigned n, unsigned reg, uint8_t data) {
	struct H83007Serial* const s = &c->serial[n];
	switch (reg) {
	case 0: s->mode = data; break;
	case 1: s->rate = data; break;
	case 2: {
		uint8_t const on = (uint8_t) (~s->control & data);
		if (s->control & ~data & IN_ON) {
			s->stateIn = REST;
			clockOff(s, RECEIVES);
		}
		s->control = data;
		if ((on & ASK_OUT) && (s->status & EMPTY)) {
			ask(c, 54 + 4 * n);
		}
		if ((on & ASK_DONE) && (s->status & DONE)) {
			ask(c, 55 + 4 * n);
		}
		if ((on & ASK_IN) && (s->status & FULL)) {
			ask(c, 53 + 4 * n);
		}
		if ((on & ASK_IN) && failed(s)) {
			ask(c, 52 + 4 * n);
		}
		break;
	}
	case 3: s->out = data; break;
	case 4:
		if ((s->control & OUT_ON) && (s->status & s->seen & EMPTY) && !(data & EMPTY)) {
			s->status &= (uint8_t) ~(EMPTY | DONE);
		}
		s->status = (uint8_t) ((s->status & (~s->seen | data | EMPTY | DONE | MULTI) & ~MULTI_OUT) | (data & MULTI_OUT));
		s->seen &= s->status;
		if (s->stateOut == REST && !(s->status & EMPTY)) {
			send(c, n);
		}
		break;
	}
}

// --- All of them together ---

static void plan(struct H83007* c) {
	int64_t due = c->dog & DOG_ON ? ((c->dogCounted >> dogShift(c)) + 0x100 - c->dogCount) << dogShift(c) : INT64_MAX;
	for (unsigned n = 0; n < H83007_TIMERS; n++) {
		due = c->timer[n].due && c->timer[n].due < due ? c->timer[n].due : due;
	}
	for (unsigned n = 0; n < H83007_SERIALS; n++) {
		due = c->serial[n].due && c->serial[n].due < due ? c->serial[n].due : due;
	}
	c->due = due == INT64_MAX ? 0 : due;
}
static void catchUp(struct H83007* c) {
	while (c->due && c->clock >= c->due) {
		int64_t const now = c->due;
		for (unsigned n = 0; n < H83007_SERIALS; n++) {
			serialTo(c, n, now);
		}
		for (unsigned n = 0; n < H83007_TIMERS; n++) {
			if (c->timer[n].due && now >= c->timer[n].due) {
				timerTo(c, n, now);
				timerPlan(c, n, now);
			}
		}
		dogTo(c, now);
		plan(c);
	}
}

// --- Ports and registers ---

static const uint8_t portFixed[H83007_PORTS] = { 0x00, 0x80, 0x00, 0xE0, 0xC0, 0x00, 0x00 };
static uint8_t portRead(struct H83007* c, enum H83007Port n) {
	uint8_t const ways = c->direction[n];
	uint8_t value = (uint8_t) (portFixed[n] | (c->data[n] & ways));
	if ((ways | portFixed[n]) != 0xFF) {
		value |= (uint8_t) (bus->in(n) & ~ways);
	}
	return value;
}
static void portShow(struct H83007* c, enum H83007Port n) {
	uint8_t const data = (uint8_t) ((c->data[n] | ~c->direction[n]) & ~portFixed[n]);
	uint16_t const all = (uint16_t) ((c->direction[n] & ~portFixed[n]) << 8 | data);
	if (all != c->shown[n]) {
		c->shown[n] = all;
		bus->out(n, data);
	}
}
static int portOf(uint32_t at) {
	static const int8_t data[8] = { H83007_P4, -1, H83007_P6, H83007_P7, H83007_P8, H83007_P9, H83007_PA, H83007_PB };
	static const int8_t ways[8] = { H83007_P4, -1, H83007_P6, -1, H83007_P8, H83007_P9, H83007_PA, H83007_PB };
	return at >= 0xFFFFD3 && at <= 0xFFFFDA ? data[at - 0xFFFFD3] : at >= 0xFEE003 && at <= 0xFEE00A ? ways[at - 0xFEE003] : -1;
}
static uint8_t* kept(struct H83007* c, uint32_t at) {
	return &c->other[at >= OWN_HIGH ? 0x100 | (at & 0xFF) : at & 0xFF];
}
static uint8_t ownRead(struct H83007* c, uint32_t at) {
	int const port = portOf(at);
	if (port >= 0) {
		return at < OWN_HIGH ? 0xFF : portRead(c, (enum H83007Port) port);
	}
	if (at >= 0xFFFFB0 && at < 0xFFFFC0) {
		return serialRead(&c->serial[at >> 3 & 1], at & 7);
	}
	if (at >= 0xFFFF68 && at < 0xFFFF80) {
		unsigned const n = (at - 0xFFFF68) >> 3;
		struct H83007Timer* const t = &c->timer[n];
		switch (at & 7) {
		case 0: return t->control;
		case 1: return 0;
		case 2: case 3:
			timerTo(c, n, c->clock);
			return (uint8_t) (t->count >> (at & 1 ? 0 : 8));
		default: return (uint8_t) (t->match[at >> 1 & 1] >> (at & 1 ? 0 : 8));
		}
	}
	switch (at) {
	case 0xFEE012: return c->system;
	case 0xFEE018: return (uint8_t) c->priority;
	case 0xFEE019: return (uint8_t) (c->priority >> 8);
	case 0xFFFF60: return c->started;
	case 0xFFFF64: case 0xFFFF65: case 0xFFFF66: {
		unsigned const which = at & 3;
		uint8_t value = 0x88;
		for (unsigned n = 0; n < H83007_TIMERS; n++) {
			value |= (uint8_t) (((c->timer[n].asks >> which & 1) << 4 | (c->timer[n].flags >> which & 1)) << n);
		}
		return value;
	}
	case 0xFFFF8C:
		dogTo(c, c->clock);
		return c->dog | 0x18;
	case 0xFFFF8D:
		dogTo(c, c->clock);
		return c->dogCount;
	}
	return *kept(c, at);
}
static void timerWrite(struct H83007* c, uint32_t at, uint16_t data, uint16_t mask) {  // at: a word's address
	unsigned const n = (at - 0xFFFF68) >> 3;
	struct H83007Timer* const t = &c->timer[n];
	timerTo(c, n, c->clock);
	switch (at & 6) {
	case 0:
		if (mask & 0xFF00) {
			t->control = (uint8_t) (data >> 8);
		}
		break;
	case 2: t->count = (uint16_t) ((t->count & ~mask) | (data & mask)); break;
	default: t->match[at >> 1 & 1] = (uint16_t) ((t->match[at >> 1 & 1] & ~mask) | (data & mask));
	}
	timerPlan(c, n, c->clock);
	plan(c);
}
static void ownWrite(struct H83007* c, uint32_t at, uint8_t data) {
	int const port = portOf(at);
	if (port >= 0) {
		*(at < OWN_HIGH ? &c->direction[port] : &c->data[port]) = data;
		portShow(c, (enum H83007Port) port);
		return;
	}
	if (at >= 0xFFFFB0 && at < 0xFFFFC0) {
		serialWrite(c, at >> 3 & 1, at & 7, data);
		plan(c);
		return;
	}
	if (at >= 0xFFFF68 && at < 0xFFFF80) {
		timerWrite(c, at & ~1U, (uint16_t) (data << 8 | data), at & 1 ? 0x00FF : 0xFF00);
		return;
	}
	*kept(c, at) = data;
	switch (at) {
	case 0xFEE012:
		c->system = data;
		choose(c);
		break;
	case 0xFEE018: c->priority = (uint16_t) ((c->priority & 0xFF00) | data); break;
	case 0xFEE019: c->priority = (uint16_t) ((c->priority & 0x00FF) | data << 8); break;
	case 0xFFFF60:
		c->started = data;
		for (unsigned n = 0; n < H83007_TIMERS; n++) {
			timerTo(c, n, c->clock);
			c->timer[n].on = data >> n & 1;
			timerPlan(c, n, c->clock);
		}
		plan(c);
		break;
	case 0xFFFF64: case 0xFFFF65: case 0xFFFF66: {
		uint8_t const bit = (uint8_t) (1U << (at & 3));
		for (unsigned n = 0; n < H83007_TIMERS; n++) {
			struct H83007Timer* const t = &c->timer[n];
			timerTo(c, n, c->clock);
			if (!(data >> n & 1)) {
				t->flags &= (uint8_t) ~bit;
			}
			t->asks = (uint8_t) ((t->asks & ~bit) | (data >> n & 0x10 ? bit : 0));
			timerPlan(c, n, c->clock);
		}
		plan(c);
		break;
	}
	}
}
static void dogWrite(struct H83007* c, uint16_t data) {
	if (data >> 8 == 0xA5) {
		dogTo(c, c->clock);
		if (!(c->dog & DOG_ON) && (data & DOG_ON)) {
			c->dogCounted = c->clock;
		}
		c->dog = (uint8_t) ((c->dog & data & DOG_OVER) | (data & 0x7F));
	} else if (data >> 8 == 0x5A && (c->dog & DOG_ON)) {
		c->dogCount = (uint8_t) data;
		c->dogCounted = c->clock;
	}
	plan(c);
}

// --- Memory ---

static bool own(uint32_t at) {
	return at >= OWN_HIGH || (at & ~0xFFU) == OWN_LOW;
}
static uint8_t load(struct H83007* c, uint32_t at) {
	if (at <= bus->romMask) {
		return bus->rom[at];
	}
	return at >= RAM_AT && at < RAM_END ? c->ram[at - RAM_AT] : own(at) ? ownRead(c, at) : bus->read(at);
}
static void store(struct H83007* c, uint32_t at, uint8_t data) {
	if (at >= RAM_AT && at < RAM_END) {
		c->ram[at - RAM_AT] = data;
	} else if (own(at)) {
		ownWrite(c, at, data);
	} else if (at > bus->romMask) {
		bus->write(at, data);
	}
}
static uint8_t read8(struct H83007* c, uint32_t at) {
	c->clock += 2;
	uint8_t const data = load(c, at & 0xFFFFFF);
	catchUp(c);
	return data;
}
static uint16_t read16(struct H83007* c, uint32_t at) {
	c->clock += 2;
	at &= 0xFFFFFE;
	uint16_t const data = (uint16_t) (load(c, at) << 8);
	uint16_t const all = data | load(c, at + 1);
	catchUp(c);
	return all;
}
#define read16i read16
static void write8(struct H83007* c, uint32_t at, uint8_t data) {
	c->clock += 2;
	store(c, at & 0xFFFFFF, data);
	catchUp(c);
}
static void write16(struct H83007* c, uint32_t at, uint16_t data) {
	c->clock += 2;
	at &= 0xFFFFFE;
	if (at >= 0xFFFF68 && at < 0xFFFF80) {
		timerWrite(c, at, data, 0xFFFF);
	} else if (at == 0xFFFF8C) {
		dogWrite(c, data);
	} else {
		store(c, at, (uint8_t) (data >> 8));
		store(c, at + 1, (uint8_t) data);
	}
	catchUp(c);
}

// --- The processor ---

static uint8_t r8_r(const struct H83007* c, unsigned reg) {
	return (uint8_t) (c->R[reg & 7] >> (reg & 8 ? 0 : 8));
}
static void r8_w(struct H83007* c, unsigned reg, uint8_t data) {
	uint16_t* const r = &c->R[reg & 7];
	*r = (uint16_t) (reg & 8 ? (*r & 0xFF00) | data : (*r & 0xFF) | data << 8);
}
static uint16_t r16_r(const struct H83007* c, unsigned reg) {
	return c->R[reg & 15];
}
static void r16_w(struct H83007* c, unsigned reg, uint16_t data) {
	c->R[reg & 15] = data;
}
static uint32_t r32_r(const struct H83007* c, unsigned reg) {
	return (uint32_t) c->R[(reg & 7) | 8] << 16 | c->R[reg & 7];
}
static void r32_w(struct H83007* c, unsigned reg, uint32_t data) {
	c->R[reg & 7] = (uint16_t) data;
	c->R[(reg & 7) | 8] = (uint16_t) (data >> 16);
}
static void internal(struct H83007* c, int cycles) {
	c->clock += cycles + 1;
}
static void prefetch_switch(struct H83007* c, uint32_t pc, uint16_t word) {
	c->NPC = pc & 0xFFFFFF;
	c->PC = pc + 2;
	c->PIR = word;
}
static void prefetch_done_noirq(struct H83007* c) {
	if (c->next != NEXT_RESET) {
		c->next = NEXT_ONE;
	}
	c->IR[0] = c->PIR;
}
static void prefetch_done(struct H83007* c) {
	prefetch_done_noirq(c);
	if (c->next == NEXT_ONE && c->irq_vector) {
		c->next = NEXT_IRQ;
		c->taken_irq_vector = c->irq_vector;
	}
}
#define prefetch_done_notrace prefetch_done
#define exr_in_stack() false
#define update_irq_filter choose
static void irq_setup(struct H83007* c) {
	c->CCR |= c->system & 8 ? F_I : F_I | F_UI;
}
static unsigned trapa_setup(struct H83007* c) {
	irq_setup(c);
	return 8;
}
static void interrupt_taken(struct H83007* c) {
	c->asked &= ~(UINT64_C(1) << c->taken_irq_vector);
	choose(c);
}

#define H8_OP(name, words, skip, v0, m0, v1, m1, v2, m2, ...) static void name(struct H83007* c) __VA_ARGS__
#define H8_STATE(name, ...) static void state_##name(struct H83007* c) __VA_ARGS__
#include "h8.inc"
#undef H8_OP
#undef H8_STATE

struct Op {
	void (*does)(struct H83007* c);
	uint16_t value[3], mask[3];
	uint8_t words, skip;
};
static const struct Op ops[] = {
#define H8_OP(name, words, skip, v0, m0, v1, m1, v2, m2, ...) { name, { v0, v1, v2 }, { m0, m1, m2 }, words, skip },
#define H8_STATE(name, ...)
#include "h8.inc"
#undef H8_OP
#undef H8_STATE
};
enum { OPS = sizeof(ops) / sizeof(*ops) };
static uint16_t firstOf[0x10000];  // by an instruction's first word the first of `ops` that it may be; OPS: none

static void makeTable(void) {
	for (unsigned word = 0; word < 0x10000; word++) {
		unsigned k = 0;
		while (k < OPS && (word & ops[k].mask[0]) != ops[k].value[0]) {
			k++;
		}
		firstOf[word] = (uint16_t) k;
	}
}

static uint16_t fetch(struct H83007* c) {
	uint16_t const word = read16(c, c->PC);
	c->PC += 2;
	return word;
}
static void step(struct H83007* c) {
	uint16_t const word = (uint16_t) c->IR[0];
	unsigned const first = firstOf[word];
	if (first < OPS && ops[first].words == 1) {
		ops[first].does(c);
		return;
	}
	unsigned have = 1;  // words that the instruction is told by
	for (unsigned k = first; k < OPS; k++) {
		const struct Op* const op = &ops[k];
		if ((word & op->mask[0]) != op->value[0]) {
			continue;
		}
		if (have == 1) {
			for (unsigned w = 1; w <= op->skip + 1U; w++) {
				c->IR[w] = fetch(c);
			}
			have = 2;
		}
		if ((c->IR[1 + op->skip] & op->mask[1]) != op->value[1]) {
			continue;
		}
		if (op->words == 3) {
			if (have == 2) {
				c->IR[2 + op->skip] = fetch(c);
				have = 3;
			}
			if ((c->IR[2 + op->skip] & op->mask[2]) != op->value[2]) {
				continue;
			}
		}
		op->does(c);
		return;
	}
	c->NPC = c->PC & 0xFFFFFF;  // there is no such instruction
	c->PIR = fetch(c);
	prefetch_done(c);
}

static void restart(struct H83007* c) {
	c->asked = 0, c->irq_vector = c->taken_irq_vector = 0;
	c->priority = 0;
	c->system = 0x09;
	c->started = 0xF8;
	c->asleep = false;
	c->next = NEXT_RESET;
	for (unsigned n = 0; n < H83007_TIMERS; n++) {
		c->timer[n] = (struct H83007Timer) { .circle = 0x10000, .match = { 0xFFFF, 0xFFFF } };
	}
	for (unsigned n = 0; n < H83007_SERIALS; n++) {
		c->serial[n] = (struct H83007Serial) { .rate = 0xFF, .status = 0x84, .out = 0xFF, .shiftOut = 0xFF, .line = c->serial[n].line };
	}
	c->dog = c->dogCount = 0, c->dogCounted = c->clock;
	c->due = 0;
}
void h83007Power(struct H83007* c) {
	if (!firstOf[0xFFFF]) {
		makeTable();
	}
	memset(c, 0, sizeof(*c));
	c->serial[0].line = c->serial[1].line = true;
	memset(c->shown, 0xFF, sizeof(c->shown));
	c->direction[H83007_P8] = 0xF0, c->direction[H83007_P6] = 0x80, c->direction[H83007_P9] = 0xC0, c->direction[H83007_PA] = 0x80;
	restart(c);
}
void h83007Run(struct H83007* c, const struct H83007Bus* with, int64_t until) {
	bus = with;
	if (!firstOf[0xFFFF]) {
		makeTable();
	}
	catchUp(c);
	while (c->clock < until) {
		if (c->next == NEXT_RESET) {
			c->next = NEXT_ONE;
			for (unsigned n = 0; n < H83007_PORTS; n++) {
				portShow(c, (enum H83007Port) n);
			}
			state_reset(c);
		} else if (c->asleep) {
			if (c->irq_vector) {
				c->asleep = false;
				prefetch_done(c);
			} else {
				c->clock = c->due && c->due < until ? c->due : until;
				catchUp(c);
			}
		} else if (c->next == NEXT_IRQ) {
			c->next = NEXT_ONE;
			state_irq(c);
		} else {
			step(c);
		}
	}
}
