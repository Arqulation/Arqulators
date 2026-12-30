/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/cpu/h8/h8.cpp, h83006.cpp, h8_intc.cpp, h8_port.cpp, h8_sci.cpp, h8_timer16.cpp, h8_watchdog.cpp, h83002.cpp, h8_adc.cpp (BSD-3-Clause). */

#include "h8300h.h"

#include <stdlib.h>
#include <string.h>

enum { F_I = 0x80, F_UI = 0x40, F_H = 0x20, F_U = 0x10, F_N = 0x08, F_Z = 0x04, F_V = 0x02, F_C = 0x01, EXR_I = 0x07, EXR_NC = 0x78 };
enum { NEXT_ONE, NEXT_IRQ, NEXT_RESET };
enum { RAM_AT = 0xFFEF20, RAM_END = 0xFFFF20, OWN_LOW = 0xFEE000, OWN_HIGH = 0xFFFF00 };
enum { SMALL_RAM_AT = 0xFFFD10, SMALL_RAM_END = 0xFFFF10 };              // the H8/3002's, whose registers come after it
enum { ON_A = 1, ON_B = 2, ON_END = 4 };                               // a timer's interrupts
enum { MODE_SEVEN = 0x40, MODE_PARITY = 0x20, MODE_ODD = 0x10, MODE_TWO = 0x08, MODE_CLOCKED = 0x80 };
enum { ASK_OUT = 0x80, ASK_IN = 0x40, OUT_ON = 0x20, IN_ON = 0x10, ASK_DONE = 0x04, CLOCK_IN = 0x02, CLOCK_OUT = 0x01 };
enum { EMPTY = 0x80, FULL = 0x40, OVERRUN = 0x20, FRAMING = 0x10, PARITY = 0x08, DONE = 0x04, MULTI = 0x02, MULTI_OUT = 0x01 };
enum { REST, START, BIT, CHECK, STOP, LAST };                          // what a serial line is at
enum { SENDS = 1, RECEIVES = 2 };
enum { DOG_ON = 0x20, DOG_RESETS = 0x40, DOG_OVER = 0x80 };
enum { CONVERTED = 0x80, ASK_VALUE = 0x40, CONVERTS = 0x20, SCANS = 0x10, QUICK = 0x08 };
enum { IRQ_AT = 12, VALUE_AT = 60 };                                       // vectors
static const struct H8Bus* bus;

// What a round of the program's waiting loop looks like (with bus->steady): when its registers and all it has written are
// again as they were at a backward jump, the rounds after it go the same way until a part of the chip does something
// (`due`) or h8Run's end. They're skipped, whole ones only, so that the clock comes out the same.
static struct {
	uint16_t R[16];
	uint32_t PC, NPC, PIR, IR0;
	uint8_t CCR, EXR;
	int64_t clock;
	uint64_t written;
	unsigned tries;
	bool set;
} round_;
static uint64_t written;  // changes with each byte that changes, and is as before when the bytes are
static bool acted;        // a register was read or written, or an unsteady address read or written
static bool portOnly;     // the register read was a port's
static bool tracks;        // the board has its waiting loops skipped (bus->steady): nothing above is kept otherwise
static inline void wrote(uint32_t at, uint8_t was, uint8_t now) {
	if (tracks && was != now) {
		written ^= ((uint64_t) at << 8 | was) * UINT64_C(0x9E3779B97F4A7C15) ^ ((uint64_t) at << 8 | now) * UINT64_C(0x9E3779B97F4A7C15);
	}
}

// --- Interrupts ---

static unsigned slotOf(unsigned vector) {
	static const uint8_t early[24] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4 };
	return vector < 24 ? early[vector] : vector / 4 - 1;
}
static void choose(struct H8* c) {
	unsigned const least = !(c->CCR & F_I) ? 0 : (c->system & 8) || (c->CCR & F_UI) ? 2 : 1;
	int best = -1;
	c->irq_vector = 0;
	for (uint64_t left = c->asked | (uint64_t) (c->latched & c->enabled) << IRQ_AT; left; left &= left - 1) {
		unsigned const vector = (unsigned) __builtin_ctzll(left);
		int const level = c->priority >> (slotOf(vector) ^ 7) & 1;
		if (level >= (int) least && level > best) {
			c->irq_vector = (uint8_t) vector, best = level;
		}
	}
}
static void ask(struct H8* c, unsigned vector) {
	c->asked |= UINT64_C(1) << vector;
	choose(c);
}

// A pin asks while it's low, or when it falls if ISCR says so
static void pinsHeld(struct H8* c) {
	c->latched |= c->pins & (uint8_t) ~c->edges;
}
void h8Interrupt(struct H8* c, unsigned pin, bool on) {
	uint8_t const bit = (uint8_t) (1U << pin);
	if (on && (!(c->edges & bit) || !(c->pins & bit))) {
		c->latched |= bit;
	}
	c->pins = (uint8_t) (on ? c->pins | bit : c->pins & ~bit);
	choose(c);
}

// --- Timers ---

static bool timerShift(const struct H8Timer* t, unsigned* shift, unsigned* phase) {  // false: something outside counts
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
static unsigned timerMode(const struct H8Timer* t, unsigned k) {  // what match k does: 0 nothing to its pin, 1 a 0, 2 a 1, 3 the other; 4 and up, it takes the count at the pin's edges instead
	return t->io >> 4 * k & 7;
}
static void timerMatched(struct H8* c, unsigned n, unsigned k) {
	struct H8Timer* const t = &c->timer[n];
	unsigned const mode = timerMode(t, k);
	if (!mode || mode >= 4) {
		return;
	}
	uint8_t const bit = (uint8_t) (1U << k), was = t->level;
	t->level = (uint8_t) (mode == 1 ? t->level & ~bit : mode == 2 ? t->level | bit : t->level ^ bit);
	if (t->level != was && bus && bus->timerOut) {
		bus->timerOut(n, k, t->level & bit);
	}
}
static void timerTo(struct H8* c, unsigned n, int64_t now) {
	struct H8Timer* const t = &c->timer[n];
	unsigned shift, phase;
	if (!timerShift(t, &shift, &phase) || now <= t->counted) {  // (a pin from outside may have brought it further already)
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
		if (timerMode(t, k) >= 4) {
			continue;
		}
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
			timerMatched(c, n, k);
		}
	}
	if (far >= 0x10000 && (t->circle == 0x10000 || from >= t->circle)) {
		t->flags |= ON_END;
		if (t->asks & ON_END) {
			ask(c, 26 + 4 * n);
		}
	}
}
static void timerPlan(struct H8* c, unsigned n, int64_t now) {
	struct H8Timer* const t = &c->timer[n];
	if (now < t->counted) {  // (its count is as of then)
		now = t->counted;
	}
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
		unsigned const mode = timerMode(t, k);
		if (mode < 4 && ((t->asks >> k & 1) || mode)) {  // (a pin that a match changes is followed match by match)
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

static void restart(struct H8* c);
static unsigned dogShift(const struct H8* c) {
	static const uint8_t shifts[8] = { 1, 5, 6, 7, 8, 9, 11, 12 };
	return shifts[c->dog & 7];
}
static void dogTo(struct H8* c, int64_t now) {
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

static bool failed(const struct H8Serial* s) {
	return s->status & (OVERRUN | PARITY | FRAMING);
}
static bool clocked(const struct H8Serial* s) {
	return s->mode & MODE_CLOCKED;
}
static unsigned numberOf(const struct H8* c, const struct H8Serial* s) {
	return (unsigned) (s - c->serial);
}
static bool ownClock(const struct H8Serial* s) {  // it puts its clock out beside the data
	return clocked(s) && !(s->control & CLOCK_IN);
}
static int64_t tickAfter(const struct H8* c, const struct H8Serial* s, int64_t now) {  // a clock from outside
	unsigned const n = numberOf(c, s);
	int64_t const up = bus->clockUp[n], down = bus->clockDown[n];
	return (now * down / up + 1) * up / down + 1;
}
static void clockOn(struct H8* c, struct H8Serial* s, unsigned which) {
	if (s->clocks & which) {
		return;
	}
	*(which == SENDS ? &s->countOut : &s->countIn) = 15;
	s->clocks |= (uint8_t) which;
	if (s->clocks == which) {
		s->ticks = s->control & CLOCK_IN && bus->clockUp[numberOf(c, s)];
		if (s->ticks) {
			s->step = 0;
			s->due = tickAfter(c, s, c->clock);
			return;
		}
		s->step = (2 << 2 * (s->mode & 3)) * (s->rate + 1);
		s->due = (c->clock / s->step + 1) * s->step;
	}
}
static void clockOff(struct H8Serial* s, unsigned which) {
	s->clocks &= (uint8_t) ~which;
	if (!s->clocks) {
		s->due = 0, s->step = 0;
	}
}
static void receive(struct H8* c, struct H8Serial* s) {
	s->parityIn = !(s->mode & MODE_ODD);
	s->shiftIn = 0;
	if (clocked(s)) {
		s->stateIn = BIT, s->bitIn = 8;
	} else {
		s->stateIn = START, s->bitIn = 1;
	}
	clockOn(c, s, RECEIVES);
}
static void receiveAlone(struct H8* c, struct H8Serial* s) {  // with a clock, and nothing being sent, it starts by itself
	if (s->stateIn == REST && clocked(s) && (s->control & IN_ON) && !(s->control & OUT_ON) && !failed(s)) {
		receive(c, s);
	}
}
static void putOut(unsigned n, bool level) {
	if (bus->sent) {
		bus->sent(n, level);
	}
}
static void putClock(unsigned n, bool level) {
	if (bus->clocked) {
		bus->clocked(n, level);
	}
}
static void send(struct H8* c, unsigned n) {
	struct H8Serial* const s = &c->serial[n];
	s->status |= EMPTY;
	s->shiftOut = s->out;
	s->parityOut = !(s->mode & MODE_ODD);
	if (s->control & ASK_OUT) {
		ask(c, 54 + 4 * n);
	}
	if (clocked(s)) {
		s->stateOut = BIT, s->bitOut = 8;
	} else {
		s->stateOut = START, s->bitOut = 1;
	}
	clockOn(c, s, SENDS);
	if (s->stateIn == REST && clocked(s) && (s->control & OUT_ON) && (s->control & IN_ON) && !failed(s)) {
		receive(c, s);
	}
}
static void sendClocked(struct H8* c, unsigned n) {
	struct H8Serial* const s = &c->serial[n];
	if (s->bitOut) {
		putOut(n, s->shiftOut & 1);
		s->shiftOut >>= 1;
		s->bitOut--;
		return;
	}
	s->stateOut = REST;
	clockOff(s, SENDS);
	putOut(n, true);
	if (s->control & ASK_DONE) {
		ask(c, 55 + 4 * n);
	}
	if ((s->control & OUT_ON) && !(s->status & EMPTY)) {
		send(c, n);
	} else {
		s->status |= DONE;
	}
}
static void received(struct H8* c, unsigned n) {
	struct H8Serial* const s = &c->serial[n];
	if (s->status & FULL) {
		s->status |= OVERRUN;
	} else {
		s->status |= FULL;
		s->in = s->shiftIn;
	}
	if (s->control & ASK_IN) {
		ask(c, (failed(s) ? 52 : 53) + 4 * n);
	}
	s->stateIn = REST;
	clockOff(s, RECEIVES);
	receiveAlone(c, s);
}
static void sendBit(struct H8* c, unsigned n) {
	struct H8Serial* const s = &c->serial[n];
	switch (s->stateOut) {
	case START:
		putOut(n, false);
		s->stateOut = BIT, s->bitOut = s->mode & MODE_SEVEN ? 7 : 8;
		break;
	case BIT:
		putOut(n, s->shiftOut & 1);
		s->parityOut ^= s->shiftOut & 1;
		s->shiftOut >>= 1;
		if (!--s->bitOut) {
			s->stateOut = s->mode & MODE_PARITY ? CHECK : STOP;
			s->bitOut = s->stateOut == STOP && (s->mode & MODE_TWO) ? 2 : 1;
		}
		break;
	case CHECK:
		putOut(n, s->parityOut);
		s->stateOut = STOP, s->bitOut = s->mode & MODE_TWO ? 2 : 1;
		break;
	case STOP:
		putOut(n, true);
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
static void receiveBit(struct H8* c, unsigned n) {
	struct H8Serial* const s = &c->serial[n];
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
static void serialTo(struct H8* c, unsigned n, int64_t now) {
	struct H8Serial* const s = &c->serial[n];
	if (!s->due || now < s->due) {
		return;
	}
	if (clocked(s)) {  // two of its clocks are a bit: it changes at the first and is taken at the second
		bool const own = ownClock(s);
		if (s->clocks & SENDS) {
			s->countOut = (s->countOut + 1) & 1;
			if (!s->countOut) {
				sendClocked(c, n);
			}
			if (own && (s->countOut || s->stateOut != REST)) {
				putClock(n, s->countOut);
			}
		}
		if (s->clocks & RECEIVES) {
			s->countIn = (s->countIn + 1) & 1;
			if (own) {
				putClock(n, s->countIn);
			}
			if (s->countIn) {
				s->shiftIn = (uint8_t) (s->shiftIn >> 1 | (s->line ? 0x80 : 0));
				if (!--s->bitIn) {
					received(c, n);
				}
			}
		}
		if (!s->clocks && own) {
			putClock(n, true);
		}
		if (s->clocks) {
			s->due = s->ticks ? tickAfter(c, s, s->due) : s->due + s->step;
		}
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
		s->due = s->ticks ? tickAfter(c, s, s->due) : s->due + s->step;
	}
}
void h8Line(struct H8* c, unsigned serial, bool level) {
	struct H8Serial* const s = &c->serial[serial];
	if (level != s->line && (s->clocks & RECEIVES) && (s->countIn == 1 || s->countIn == 15)) {
		s->countIn = 0;
	}
	if (s->stateIn == REST && !clocked(s) && (s->control & IN_ON) && s->line && !level) {
		receive(c, s);
		if (!c->due || s->due < c->due) {
			c->due = s->due;
		}
	}
	s->line = level;
}
static uint8_t serialRead(struct H8Serial* s, unsigned reg) {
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
static void serialWrite(struct H8* c, unsigned n, unsigned reg, uint8_t data) {
	struct H8Serial* const s = &c->serial[n];
	switch (reg) {
	case 0:
		s->mode = data;
		receiveAlone(c, s);
		break;
	case 1: s->rate = data; break;
	case 2: {
		uint8_t const on = (uint8_t) (~s->control & data);
		if (s->control & ~data & IN_ON) {
			s->stateIn = REST;
			clockOff(s, RECEIVES);
		}
		uint8_t const changed = (uint8_t) (s->control ^ data);
		s->control = data;
		if (changed & (IN_ON | OUT_ON)) {
			receiveAlone(c, s);
		}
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
		receiveAlone(c, s);
		break;
	}
}

// --- The converter ---

static void convert(struct H8* c, int64_t now, bool first) {
	c->sample = bus && bus->analog ? bus->analog(c->channel) & 0x3FF : 0;
	c->converted = now + (c->converter & QUICK ? 128 : 256) + (first ? c->converter & QUICK ? 6 : 10 : 0);
}
static void converterMode(struct H8* c) {
	c->firstChannel = c->converter & (c->converter & SCANS ? 4 : 7);
	c->lastChannel = c->converter & 7;
}
static void converterStart(struct H8* c) {
	c->turns = c->converter & SCANS;
	c->channel = c->firstChannel;
	convert(c, c->clock, true);
}
static void converterWrite(struct H8* c, uint8_t data) {
	uint8_t const before = c->converter;
	c->converter = (uint8_t) ((data & 0x7F) | (before & data & CONVERTED));
	converterMode(c);
	if (!(before & CONVERTS) && (data & CONVERTS)) {
		converterStart(c);
	}
}
static void converterTo(struct H8* c, int64_t now) {
	if (!c->converted || now < c->converted) {
		return;
	}
	c->converted = 0;
	c->values[c->channel & 3] = c->sample;
	if (c->turns && c->channel != c->lastChannel) {
		c->channel = (c->channel + 1) & 7;
		convert(c, now, false);
		return;
	}
	c->converter |= CONVERTED;
	if (c->converter & ASK_VALUE) {
		ask(c, VALUE_AT);
	}
	if (c->turns && (c->converter & CONVERTS)) {
		c->channel = c->firstChannel;
		convert(c, now, false);
	} else {
		c->converter &= (uint8_t) ~CONVERTS;
	}
}

// --- All of them together ---

static void plan(struct H8* c) {
	int64_t due = c->dog & DOG_ON ? ((c->dogCounted >> dogShift(c)) + 0x100 - c->dogCount) << dogShift(c) : INT64_MAX;
	for (unsigned n = 0; n < c->timers; n++) {
		due = c->timer[n].due && c->timer[n].due < due ? c->timer[n].due : due;
	}
	for (unsigned n = 0; n < H8_SERIALS; n++) {
		due = c->serial[n].due && c->serial[n].due < due ? c->serial[n].due : due;
	}
	due = c->converted && c->converted < due ? c->converted : due;
	c->due = due == INT64_MAX ? 0 : due;
}
static void catchUpDue(struct H8* c) {
	acted = true;  // (a round with a timer's or a line's event in it is longer than the rounds after it)
	while (c->due && c->clock >= c->due) {
		int64_t const now = c->due;
		for (unsigned n = 0; n < H8_SERIALS; n++) {
			serialTo(c, n, now);
		}
		for (unsigned n = 0; n < c->timers; n++) {
			if (c->timer[n].due && now >= c->timer[n].due) {
				timerTo(c, n, now);
				timerPlan(c, n, now);
			}
		}
		dogTo(c, now);
		converterTo(c, now);
		plan(c);
	}
}
static inline void catchUp(struct H8* c) {  // (on every access: the loop only when something is due)
	if (c->due && c->clock >= c->due) {
		catchUpDue(c);
	}
}
void h8Trigger(struct H8* c, bool level) {
	bool const fell = c->triggerLine && !level;
	c->triggerLine = level;
	if (fell && (c->trigger & 0x80) && !(c->converter & CONVERTS)) {
		c->converter |= CONVERTS;
		converterStart(c);
		plan(c);
	}
}

// --- Ports and registers ---

static const uint8_t portFixed[H8_PORTS] = { 0x00, 0x80, 0x00, 0xE0, 0xC0, 0x00, 0x00 };
static uint8_t portRead(struct H8* c, enum H8Port n) {
	portOnly = true;
	uint8_t const ways = c->direction[n];
	uint8_t value = (uint8_t) (portFixed[n] | (c->data[n] & ways));
	if ((ways | portFixed[n]) != 0xFF) {
		value |= (uint8_t) (bus->in(n) & ~ways);
	}
	return value;
}
static void portShow(struct H8* c, enum H8Port n) {
	uint8_t const data = (uint8_t) ((c->data[n] | ~c->direction[n]) & ~portFixed[n]);
	uint16_t const all = (uint16_t) ((c->direction[n] & ~portFixed[n]) << 8 | data);
	if (all != c->shown[n]) {
		c->shown[n] = all;
		bus->out(n, data);
	}
}
static int portOf(uint32_t at) {
	static const int8_t data[8] = { H8_P4, -1, H8_P6, H8_P7, H8_P8, H8_P9, H8_PA, H8_PB };
	static const int8_t ways[8] = { H8_P4, -1, H8_P6, -1, H8_P8, H8_P9, H8_PA, H8_PB };
	return at >= 0xFFFFD3 && at <= 0xFFFFDA ? data[at - 0xFFFFD3] : at >= 0xFEE003 && at <= 0xFEE00A ? ways[at - 0xFEE003] : -1;
}
static uint8_t* kept(struct H8* c, uint32_t at) {
	return &c->other[at >= OWN_HIGH ? 0x100 | (at & 0xFF) : at & 0xFF];
}
static uint8_t ownRead(struct H8* c, uint32_t at) {
	int const port = portOf(at);
	if (port >= 0) {
		return at < OWN_HIGH ? 0xFF : portRead(c, (enum H8Port) port);
	}
	if (at >= 0xFFFFB0 && at < 0xFFFFC0) {
		return serialRead(&c->serial[at >> 3 & 1], at & 7);
	}
	if (at >= 0xFFFF68 && at < 0xFFFF80) {
		unsigned const n = (at - 0xFFFF68) >> 3;
		struct H8Timer* const t = &c->timer[n];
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
	case 0xFEE014: return c->edges;
	case 0xFEE015: return c->enabled;
	case 0xFEE016: return c->latched;
	case 0xFEE018: return (uint8_t) c->priority;
	case 0xFEE019: return (uint8_t) (c->priority >> 8);
	case 0xFFFF60: return c->started;
	case 0xFFFF64: case 0xFFFF65: case 0xFFFF66: {
		unsigned const which = at & 3;
		uint8_t value = 0x88;
		for (unsigned n = 0; n < c->timers; n++) {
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
static void timerSet(struct H8* c, unsigned n, unsigned word, uint16_t data, uint16_t mask) {  // word: 0 its control, 2 its count, 4 and 6 its matches
	struct H8Timer* const t = &c->timer[n];
	timerTo(c, n, c->clock);
	switch (word) {
	case 0:
		if (mask & 0xFF00) {
			t->control = (uint8_t) (data >> 8);
		}
		if (mask & 0x00FF) {
			t->io = (uint8_t) data;
		}
		break;
	case 2: t->count = (uint16_t) ((t->count & ~mask) | (data & mask)); break;
	default: t->match[word >> 1 & 1] = (uint16_t) ((t->match[word >> 1 & 1] & ~mask) | (data & mask));
	}
	timerPlan(c, n, c->clock);
	plan(c);
}
static void timerWrite(struct H8* c, uint32_t at, uint16_t data, uint16_t mask) {  // at: a word's address
	timerSet(c, (at - 0xFFFF68) >> 3, at & 6, data, mask);
}
static void timersOn(struct H8* c, uint8_t data) {
	c->started = data;
	for (unsigned n = 0; n < c->timers; n++) {
		timerTo(c, n, c->clock);
		c->timer[n].on = data >> n & 1;
		timerPlan(c, n, c->clock);
	}
	plan(c);
}
static void ownWrite(struct H8* c, uint32_t at, uint8_t data) {
	int const port = portOf(at);
	if (port >= 0) {
		*(at < OWN_HIGH ? &c->direction[port] : &c->data[port]) = data;
		portShow(c, (enum H8Port) port);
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
	case 0xFEE014: case 0xFEE015: case 0xFEE016:
		if (at == 0xFEE014) {
			c->edges = data;
		} else if (at == 0xFEE015) {
			c->enabled = data;
		} else {
			c->latched &= data;
		}
		pinsHeld(c);
		choose(c);
		break;
	case 0xFEE018: c->priority = (uint16_t) ((c->priority & 0xFF00) | data); break;
	case 0xFEE019: c->priority = (uint16_t) ((c->priority & 0x00FF) | data << 8); break;
	case 0xFFFF60:
		timersOn(c, data);
		break;
	case 0xFFFF64: case 0xFFFF65: case 0xFFFF66: {
		uint8_t const bit = (uint8_t) (1U << (at & 3));
		for (unsigned n = 0; n < c->timers; n++) {
			struct H8Timer* const t = &c->timer[n];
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
static void dogWrite(struct H8* c, uint16_t data) {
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

// --- The H8/3002's registers, all from FFFF10 on ---

static int smallTimer(uint32_t at, unsigned* reg) {  // which timer a register is of, and its place there; -1: none's
	static const uint8_t from[6] = { 0x64, 0x6E, 0x78, 0x82, 0x92, 0xA0 };
	unsigned const low = at & 0xFF;
	if (low < from[0] || low >= from[5] || low == 0x90 || low == 0x91) {
		return -1;
	}
	int n = 4;
	while (low < from[n]) {
		n--;
	}
	*reg = low - from[n];
	return *reg < 10 ? n : -1;
}
static int smallPort(uint32_t at, bool* ways) {
	static const int8_t ports[0x12] = {  // FFFFC5 to FFFFD6: a port's directions (16 more) or its data
		16 + H8_P4, -1, H8_P4, -1, 16 + H8_P6, -1, H8_P6, -1, 16 + H8_P8, H8_P7, H8_P8, 16 + H8_P9, 16 + H8_PA, H8_P9, H8_PA, 16 + H8_PB, -1, H8_PB
	};
	int const port = at >= 0xFFFFC5 && at <= 0xFFFFD6 ? ports[at - 0xFFFFC5] : -1;
	*ways = port >= 16;
	return port >= 16 ? port - 16 : port;
}
static uint8_t smallRead(struct H8* c, uint32_t at) {
	bool ways;
	int const port = smallPort(at, &ways);
	if (port >= 0) {
		return ways ? 0xFF : portRead(c, (enum H8Port) port);
	}
	if (at >= 0xFFFFB0 && at < 0xFFFFC0) {
		return serialRead(&c->serial[at >> 3 & 1], at & 7);
	}
	unsigned reg;
	int const n = smallTimer(at, &reg);
	if (n >= 0) {
		struct H8Timer* const t = &c->timer[n];
		switch (reg) {
		case 0: return t->control;
		case 1: return t->io | 0x88;
		case 2: return t->asks | 0xF8;
		case 3:
			timerTo(c, (unsigned) n, c->clock);
			return t->flags | 0xF8;
		case 4: case 5:
			timerTo(c, (unsigned) n, c->clock);
			return (uint8_t) (t->count >> (reg & 1 ? 0 : 8));
		default: return (uint8_t) (t->match[reg >= 8] >> (reg & 1 ? 0 : 8));
		}
	}
	if (at >= 0xFFFFE0 && at < 0xFFFFE8) {
		uint16_t const value = c->values[at >> 1 & 3];
		return (uint8_t) (at & 1 ? value << 6 : value >> 2);
	}
	switch (at) {
	case 0xFFFF60: return c->started;
	case 0xFFFFA8:
		dogTo(c, c->clock);
		return c->dog | 0x18;
	case 0xFFFFA9:
		dogTo(c, c->clock);
		return c->dogCount;
	case 0xFFFFE8: return c->converter;
	case 0xFFFFE9: return c->trigger;
	case 0xFFFFF2: return c->system;
	case 0xFFFFF4: return c->edges;
	case 0xFFFFF5: return c->enabled;
	case 0xFFFFF6: return c->latched;
	case 0xFFFFF8: return (uint8_t) c->priority;
	case 0xFFFFF9: return (uint8_t) (c->priority >> 8);
	}
	return *kept(c, at);
}
static void smallWrite(struct H8* c, uint32_t at, uint8_t data) {
	bool ways;
	int const port = smallPort(at, &ways);
	if (port >= 0) {
		if (ways || port != H8_P7) {
			*(ways ? &c->direction[port] : &c->data[port]) = data;
			portShow(c, (enum H8Port) port);
		}
		return;
	}
	if (at >= 0xFFFFB0 && at < 0xFFFFC0) {
		serialWrite(c, at >> 3 & 1, at & 7, data);
		plan(c);
		return;
	}
	*kept(c, at) = data;
	unsigned reg;
	int const n = smallTimer(at, &reg);
	if (n >= 0) {
		struct H8Timer* const t = &c->timer[n];
		if (reg == 0 || reg >= 4) {
			timerSet(c, (unsigned) n, reg ? (reg & ~1U) - 2 : 0, (uint16_t) (data << 8 | data), reg & 1 ? 0x00FF : 0xFF00);
		} else if (reg == 1) {
			timerSet(c, (unsigned) n, 0, data, 0x00FF);
		} else {
			timerTo(c, (unsigned) n, c->clock);
			if (reg == 2) {
				t->asks = data & 7;
			} else {
				t->flags &= data;
			}
			timerPlan(c, (unsigned) n, c->clock);
			plan(c);
		}
		return;
	}
	switch (at) {
	case 0xFFFF60: timersOn(c, data); break;
	case 0xFFFFE8:
		converterWrite(c, data);
		plan(c);
		break;
	case 0xFFFFE9: c->trigger = data; break;
	case 0xFFFFF2:
		c->system = data;
		choose(c);
		break;
	case 0xFFFFF4: case 0xFFFFF5: case 0xFFFFF6:
		if (at == 0xFFFFF4) {
			c->edges = data;
		} else if (at == 0xFFFFF5) {
			c->enabled = data;
		} else {
			c->latched &= data;
		}
		pinsHeld(c);
		choose(c);
		break;
	case 0xFFFFF8: c->priority = (uint16_t) ((c->priority & 0xFF00) | data); break;
	case 0xFFFFF9: c->priority = (uint16_t) ((c->priority & 0x00FF) | data << 8); break;
	}
}
static bool smallWrite16(struct H8* c, uint32_t at, uint16_t data) {  // the registers a word goes into at once
	unsigned reg;
	int const n = smallTimer(at, &reg);
	if (n >= 0 && reg >= 4) {
		timerSet(c, (unsigned) n, reg - 2, data, 0xFFFF);
	} else if (at == 0xFFFFA8) {
		dogWrite(c, data);
	} else {
		return at == 0xFFFFAA;  // (the watchdog's reset line, which nothing is on)
	}
	return true;
}

// --- Memory ---

static bool own(uint32_t at) {
	return at >= OWN_HIGH || (at & ~0xFFU) == OWN_LOW;
}
static __attribute__((noinline)) uint8_t outsideRead(uint32_t at) {
	if (tracks && !bus->steady(at)) {
		acted = true;
	}
	return bus->read(at);
}
static __attribute__((noinline)) uint8_t registerRead(struct H8* c, uint32_t at) {
	if (!tracks) {
		return c->kind == H8_3002 ? smallRead(c, at) : ownRead(c, at);
	}
	portOnly = false;
	uint8_t const data = c->kind == H8_3002 ? smallRead(c, at) : ownRead(c, at);
	if (!portOnly) {
		acted = true;
	}
	return data;
}
static inline uint8_t load(struct H8* c, uint32_t at) {
	if (at <= bus->romMask) {
		return bus->rom[at];
	}
	if (c->kind == H8_3002) {
		return at < SMALL_RAM_AT ? outsideRead(at) : at < SMALL_RAM_END ? c->ram[at - SMALL_RAM_AT] : registerRead(c, at);
	}
	return at >= RAM_AT && at < RAM_END ? c->ram[at - RAM_AT] : own(at) ? registerRead(c, at) : outsideRead(at);
}
// A write outside the chip: what it changes goes into `written` where it's steady (and so can be read back)
static __attribute__((noinline)) void outsideWrite(uint32_t at, uint8_t data) {
	if (tracks) {
		if (bus->steady(at)) {
			wrote(at, at <= bus->romMask ? bus->rom[at] : bus->read(at), data);
		} else {
			acted = true;
		}
	}
	bus->write(at, data);
}
static void store(struct H8* c, uint32_t at, uint8_t data) {
	if (c->kind == H8_3002 && at >= SMALL_RAM_AT) {
		if (at < SMALL_RAM_END) {
			wrote(at, c->ram[at - SMALL_RAM_AT], data);
			c->ram[at - SMALL_RAM_AT] = data;
		} else {
			acted = true;
			smallWrite(c, at, data);
		}
	} else if (c->kind == H8_3002) {
		if (at > bus->romMask || bus->written) {
			outsideWrite(at, data);
		}
	} else if (at >= RAM_AT && at < RAM_END) {
		wrote(at, c->ram[at - RAM_AT], data);
		c->ram[at - RAM_AT] = data;
	} else if (own(at)) {
		acted = true;
		ownWrite(c, at, data);
	} else if (at > bus->romMask || bus->written) {
		outsideWrite(at, data);
	}
}
static void storeWord(struct H8* c, uint32_t at, uint16_t data) {
	if (bus->writeWord && (at > bus->romMask || bus->written) && (c->kind == H8_3002 ? at < SMALL_RAM_AT : !own(at) && (at < RAM_AT || at >= RAM_END))) {
		if (tracks) {
			if (bus->steady(at) && bus->steady(at + 1)) {
				wrote(at, at <= bus->romMask ? bus->rom[at] : bus->read(at), (uint8_t) (data >> 8));
				wrote(at + 1, at + 1 <= bus->romMask ? bus->rom[at + 1] : bus->read(at + 1), (uint8_t) data);
			} else {
				acted = true;
			}
		}
		bus->writeWord(at, data);
	} else {
		store(c, at, (uint8_t) (data >> 8));
		store(c, at + 1, (uint8_t) data);
	}
}
// With 20 address lines the chip's own part is at the top of 1 MB: it's taken to where the other modes have it
static inline uint32_t placed(const struct H8* c, uint32_t at) {
	if (c->kind != H8_3007_SMALL) {
		return at & 0xFFFFFF;
	}
	at &= 0xFFFFF;
	return at >= 0xE0000 ? at | 0xF00000 : at;
}
static uint8_t read8(struct H8* c, uint32_t at) {
	c->clock += 2;
	uint8_t const data = load(c, placed(c, at));
	catchUp(c);
	return data;
}
static uint16_t read16(struct H8* c, uint32_t at) {
	c->clock += 2;
	at = placed(c, at) & 0xFFFFFE;
	uint16_t const data = (uint16_t) (load(c, at) << 8);
	uint16_t const all = data | load(c, at + 1);
	catchUp(c);
	return all;
}
#define read16i read16
static void write8(struct H8* c, uint32_t at, uint8_t data) {
	c->clock += 2;
	store(c, placed(c, at), data);
	catchUp(c);
}
static void write16(struct H8* c, uint32_t at, uint16_t data) {
	c->clock += 2;
	at = placed(c, at) & 0xFFFFFE;
	if (c->kind == H8_3002) {
		if (at >= SMALL_RAM_END) {
			acted = true;
		}
		if (at < SMALL_RAM_END || !smallWrite16(c, at, data)) {
			storeWord(c, at, data);
		}
	} else if (at >= 0xFFFF68 && at < 0xFFFF80) {
		acted = true;
		timerWrite(c, at, data, 0xFFFF);
	} else if (at == 0xFFFF8C) {
		acted = true;
		dogWrite(c, data);
	} else {
		storeWord(c, at, data);
	}
	catchUp(c);
}

// --- The processor ---

static uint8_t r8_r(const struct H8* c, unsigned reg) {
	return (uint8_t) (c->R[reg & 7] >> (reg & 8 ? 0 : 8));
}
static void r8_w(struct H8* c, unsigned reg, uint8_t data) {
	uint16_t* const r = &c->R[reg & 7];
	*r = (uint16_t) (reg & 8 ? (*r & 0xFF00) | data : (*r & 0xFF) | data << 8);
}
static uint16_t r16_r(const struct H8* c, unsigned reg) {
	return c->R[reg & 15];
}
static void r16_w(struct H8* c, unsigned reg, uint16_t data) {
	c->R[reg & 15] = data;
}
static uint32_t r32_r(const struct H8* c, unsigned reg) {
	return (uint32_t) c->R[(reg & 7) | 8] << 16 | c->R[reg & 7];
}
static void r32_w(struct H8* c, unsigned reg, uint32_t data) {
	c->R[reg & 7] = (uint16_t) data;
	c->R[(reg & 7) | 8] = (uint16_t) (data >> 16);
}
static void internal(struct H8* c, int cycles) {
	c->clock += cycles + 1;
}
static void prefetch_switch(struct H8* c, uint32_t pc, uint16_t word) {
	c->NPC = pc & 0xFFFFFF;
	c->PC = pc + 2;
	c->PIR = word;
}
static void prefetch_done_noirq(struct H8* c) {
	if (c->next != NEXT_RESET) {
		c->next = NEXT_ONE;
	}
	c->IR[0] = c->PIR;
}
static void prefetch_done(struct H8* c) {
	prefetch_done_noirq(c);
	if (c->next == NEXT_ONE && c->irq_vector) {
		c->next = NEXT_IRQ;
		c->taken_irq_vector = c->irq_vector;
	}
}
#define prefetch_done_notrace prefetch_done
#define exr_in_stack() false
#define update_irq_filter choose
static void irq_setup(struct H8* c) {
	c->CCR |= c->system & 8 ? F_I : F_I | F_UI;
}
static unsigned trapa_setup(struct H8* c) {
	irq_setup(c);
	return 8;
}
static void interrupt_taken(struct H8* c) {
	c->asked &= ~(UINT64_C(1) << c->taken_irq_vector);
	unsigned const pin = c->taken_irq_vector - (unsigned) IRQ_AT;
	if (pin < 8 && ((c->edges | ~c->pins) >> pin & 1)) {
		c->latched &= (uint8_t) ~(1U << pin);
	}
	choose(c);
}

#define H8_OP(name, words, skip, v0, m0, v1, m1, v2, m2, ...) static void name(struct H8* c) __VA_ARGS__
#define H8_STATE(name, ...) static void state_##name(struct H8* c) __VA_ARGS__
#include "h8.inc"
#undef H8_OP
#undef H8_STATE

struct Op {
	void (*does)(struct H8* c);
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

static uint16_t fetch(struct H8* c) {
	uint16_t const word = read16(c, c->PC);
	c->PC += 2;
	return word;
}
static void step(struct H8* c) {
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

static void restart(struct H8* c) {
	c->asked = 0, c->irq_vector = c->taken_irq_vector = 0;
	c->priority = 0;
	c->system = 0x09;
	c->started = c->kind == H8_3002 ? 0xE0 : 0xF8;
	c->latched = c->enabled = c->edges = 0;
	c->converter = c->trigger = c->channel = c->firstChannel = c->lastChannel = c->turns = 0;
	c->converted = 0;
	c->asleep = false;
	c->next = NEXT_RESET;
	for (unsigned n = 0; n < c->timers; n++) {
		c->timer[n] = (struct H8Timer) { .circle = 0x10000, .match = { 0xFFFF, 0xFFFF }, .pin = c->timer[n].pin };
	}
	for (unsigned n = 0; n < H8_SERIALS; n++) {
		c->serial[n] = (struct H8Serial) { .rate = 0xFF, .status = 0x84, .out = 0xFF, .shiftOut = 0xFF, .line = c->serial[n].line };
	}
	c->dog = c->dogCount = 0, c->dogCounted = c->clock;
	c->due = 0;
}
void h8TimerPin(struct H8* c, const struct H8Bus* with, unsigned timer, unsigned which, bool level) {
	bus = with;
	if (timer >= c->timers || which > 1) {
		return;
	}
	struct H8Timer* const t = &c->timer[timer];
	uint8_t const bit = (uint8_t) (1U << which);
	bool const was = t->pin & bit;
	t->pin = (uint8_t) (level ? t->pin | bit : t->pin & ~bit);
	unsigned const mode = timerMode(t, which);
	if (mode < 4 || was == level || (mode == 4 && !level) || (mode == 5 && level)) {
		return;
	}
	timerTo(c, timer, c->clock);
	t->match[which] = t->count;
	t->flags |= bit;
	if (t->asks & bit) {
		ask(c, 24 + 4 * timer + which);
	}
	if ((t->control >> 5 & 3) == which + 1) {  // (and it clears the count, if this register is the one that does)
		t->count = 0;
	}
	timerPlan(c, timer, c->clock);
	plan(c);
}
void h8Power(struct H8* c, enum H8Kind kind) {
	if (!firstOf[0xFFFF]) {
		makeTable();
	}
	memset(c, 0, sizeof(*c));
	c->kind = (uint8_t) kind;
	c->timers = kind == H8_3002 ? 5 : 3;
	c->triggerLine = true;
	c->serial[0].line = c->serial[1].line = true;
	memset(c->shown, 0xFF, sizeof(c->shown));
	c->direction[H8_P8] = 0xF0, c->direction[H8_P6] = 0x80, c->direction[H8_P9] = 0xC0, c->direction[H8_PA] = 0x80;
	restart(c);
}
void h8Loaded(struct H8* c, enum H8Kind kind) {
	c->kind = (uint8_t) kind;
	c->timers = kind == H8_3002 ? 5 : 3;
	c->channel &= 7, c->firstChannel &= 7, c->lastChannel &= 7;
	c->PC &= 0xFFFFFF, c->NPC &= 0xFFFFFF;
	c->taken_irq_vector &= 63;
	for (unsigned n = 0; n < H8_TIMERS; n++) {
		struct H8Timer* const t = &c->timer[n];
		if (!t->circle || t->circle > 0x10000) {
			t->circle = 0x10000;
		}
	}
	for (unsigned n = 0; n < H8_SERIALS; n++) {  // (one whose clock would stand still, or be too far off, stops)
		struct H8Serial* const s = &c->serial[n];
		if (s->due && ((!s->ticks && s->step <= 0) || s->due < c->clock - (1 << 24) || s->due > c->clock + (1 << 24))) {
			s->due = 0, s->clocks = 0, s->stateIn = s->stateOut = REST;
		}
	}
	for (unsigned n = 0; n < c->timers; n++) {
		if (c->timer[n].counted > c->clock || c->timer[n].counted < c->clock - (INT64_C(1) << 40)) {
			c->timer[n].counted = c->clock;
		}
		timerPlan(c, n, c->timer[n].counted);
	}
	if (c->dogCounted > c->clock) {
		c->dogCounted = c->clock;
	}
	if (c->converted && (c->converted < c->clock - 4096 || c->converted > c->clock + 4096)) {
		c->converted = c->clock + 1;
	}
	plan(c);
}
// At a jump backwards: skips what it can of a waiting loop
static void skipRounds(struct H8* c, int64_t until) {
	bool const same = round_.set && round_.NPC == c->NPC;
	if (!same) {
		if (round_.set && ++round_.tries < 16) {
			return;
		}
	} else if (!acted && round_.written == written && round_.PC == c->PC && round_.PIR == c->PIR && round_.IR0 == c->IR[0] &&
	           round_.CCR == c->CCR && round_.EXR == c->EXR && !memcmp(round_.R, c->R, sizeof c->R) && !c->irq_vector) {
		int64_t const each = c->clock - round_.clock, to = c->due && c->due < until ? c->due : until;
		if (each > 0 && to - 1 > c->clock) {
			c->clock += (to - 1 - c->clock) / each * each;
		}
	}
	memcpy(round_.R, c->R, sizeof c->R);
	round_.PC = c->PC, round_.NPC = c->NPC, round_.PIR = c->PIR, round_.IR0 = c->IR[0];
	round_.CCR = c->CCR, round_.EXR = c->EXR;
	round_.clock = c->clock;
	round_.written = written;
	round_.tries = 0;
	round_.set = true;
	acted = false;
}

void h8Run(struct H8* c, const struct H8Bus* with, int64_t until) {
	bus = with;
	round_.set = false;  // (what's outside may have changed since)
	tracks = bus->steady != NULL;
	if (!firstOf[0xFFFF]) {
		makeTable();
	}
	catchUp(c);
	while (c->clock < until) {
		if (c->next == NEXT_RESET) {
			c->next = NEXT_ONE;
			for (unsigned n = 0; n < H8_PORTS; n++) {
				portShow(c, (enum H8Port) n);
			}
			state_reset(c);
		} else if (c->asleep) {
			acted = true;
			if (c->irq_vector) {
				c->asleep = false;
				prefetch_done(c);
			} else {
				c->clock = c->due && c->due < until ? c->due : until;
				catchUp(c);
			}
		} else if (c->next == NEXT_IRQ) {
			c->next = NEXT_ONE;
			acted = true;
			state_irq(c);
		} else {
			uint32_t const from = c->NPC;
			step(c);
			if (tracks && c->NPC < from && c->next == NEXT_ONE) {
				skipRounds(c, until);
			}
		}
	}
}
