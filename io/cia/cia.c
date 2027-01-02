/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Written from MOS's 6526 data sheet and Commodore's 8520 specification (drawing 318029). What those leave out,
// how many cycles a count or a load takes to reach a timer, is as the hardware tests of both machines have it.
#include "cia.h"

#include <string.h>

enum { START = 1, PB_ON = 2, TOGGLE = 4, ONE_SHOT = 8, LOAD = 16, A_CNT = 0x20, A_OUTPUT = 0x40, A_50HZ = 0x80, B_INPUT = 0x60, B_ALARM = 0x80 };
// A pulse enters the way at the top and counts when it leaves at the bottom; the bit above that, with the counter
// at 0, is what makes an underflow.
enum { WAY_COUNT = 1, WAY_NEAR = 2, WAY_FAR = 4, WAY_ENTER = 8, WAY_ALL = 15 };
enum { LOAD_NOW = 1, LOAD_SOON = 2 };
enum { SENT_DELAY = 4 };     // the cycles from a byte's last bit until the 6526 tells that it has gone out
enum { SERIAL_DELAY = 4 };   // the cycles from a byte's last pulse until it's in the register, and asks
enum { ALARM_DELAY = 5 };    // and from the 8520's count until the alarm it has got to asks: vAmigaTS's
                              // todirqA1 and todirqB1. A register written asks at once (0alarm)

static uint32_t todMask(const struct Cia* c, unsigned n) {
	static const uint8_t clock[] = { 0x0F, 0x7F, 0x7F, 0x9F };
	return c->kind == CIA_8520 ? n < 3 ? 0xFF : 0 : clock[n];
}

void ciaReset(struct Cia* c) {
	uint8_t const kind = c->kind, inA = c->inA, inB = c->inB, cnt = c->cnt, sp = c->sp;
	memset(c, 0, sizeof(*c));
	c->kind = kind, c->inA = inA, c->inB = inB, c->cnt = cnt, c->sp = sp;
	c->a.latch = c->b.latch = c->a.counter = c->b.counter = 0xFFFF;
	c->cntOut = 1;
	c->cntPast = 0xFF;
	if (kind != CIA_8520) {
		c->tod = 0x01000000;
		c->todStopped = 1;
	}
}

void ciaPower(struct Cia* c, enum CiaKind kind) {
	*c = (struct Cia) { .kind = (uint8_t) kind, .inA = 0xFF, .inB = 0xFF, .cnt = 1, .sp = 1 };
	ciaReset(c);
}

static void interrupt(struct Cia* c, uint8_t which) {
	c->flags |= which;
	if (c->flags & c->mask && !c->irq) {
		// The older 6526's pin follows a cycle later
		if (c->kind == CIA_6526) {
			c->irqSoon = 1;
		} else {
			c->irq = 1;
		}
	}
}

// --- The serial port

// Whether the 6526's clock pin counts as low when its port is turned to an input: it does from three cycles after it
// has fallen until five after it has risen, and for a moment two cycles before that, but not with a byte's last bit
static bool turnedLow(const struct Cia* c) {
	unsigned const past = c->cntPast;
	return (past & 0x18) != 0x18 || ((past & 6) == 4 && c->shifts != 1);
}

static void serialClock(struct Cia* c) {
	// Timer A has run out with the port an output: half of a bit
	if (!c->shifts) {
		if (!c->full) {
			return;
		}
		c->shift = c->sdr;
		c->full = 0;
		c->shifts = 16;
	}
	c->shifts--;
	if (c->shifts & 1) {
		c->cntOut = 0;
		c->spOut = c->shift >> 7;
		c->shift = (uint8_t) (c->shift << 1);
		if (c->shifts == 1 && c->kind != CIA_8520) {
			c->sentSoon = SENT_DELAY;  // (told of with its last bit, not after it)
		}
	} else {
		c->cntOut = 1;
		if (!c->shifts && c->kind == CIA_8520) {
			interrupt(c, CIA_INT_SERIAL);
		}
	}
}

static void enter(struct CiaTimer* t, uint8_t at) { t->way |= at; }

void ciaCnt(struct Cia* c, bool level) {
	bool const rises = level && !c->cnt;
	c->cnt = level;
	if (!rises) {
		return;
	}
	if ((c->cra & (START | A_CNT)) == (START | A_CNT)) {
		enter(&c->a, WAY_ENTER);
	}
	if ((c->crb & (START | B_INPUT)) == (START | 0x20)) {
		enter(&c->b, WAY_ENTER);
	}
	if (!(c->cra & A_OUTPUT)) {
		c->shift = (uint8_t) (c->shift << 1 | (c->sp & 1));
		if (++c->shifts >= 8) {
			c->shifts = 0;
			c->serialSoon = SERIAL_DELAY;
		}
	}
}

// --- The timers

// A cycle of one; true when it underflows
static bool timerStep(struct CiaTimer* t, uint8_t* control, bool clocked) {
	bool under = false;
	bool const once = (*control | t->shot) & ONE_SHOT;
	t->pulse = t->loaded = 0;
	if (t->way & WAY_COUNT) {
		t->counter--;
	}
	if (!t->counter && t->way & WAY_NEAR) {
		under = true;
		t->toggle ^= 1;
		t->pulse = 1;
		t->load |= LOAD_NOW;
		if (once) {
			*control &= (uint8_t) ~START;
			t->way = 0;
			clocked = false;
		}
	}
	if (t->load & LOAD_NOW) {
		t->counter = t->latch;
		t->loaded = 1;
		t->way &= (uint8_t) ~WAY_NEAR;  // the load takes the next count's place
	}
	t->load >>= 1;
	t->shot = 0;
	t->way = (uint8_t) ((t->way >> 1) | (clocked && *control & START ? WAY_ENTER : 0));
	return under;
}

static bool clockedA(const struct Cia* c) { return !(c->cra & A_CNT); }
static bool clockedB(const struct Cia* c) { return !(c->crb & B_INPUT); }

static void step(struct Cia* c) {
	if (c->irqSoon && !--c->irqSoon) {
		c->irq = 1;
	}
	if (c->serialSoon && !--c->serialSoon) {
		// (Turned to an output meanwhile, the port still asks, but the byte is lost)
		c->sdr = c->cra & A_OUTPUT ? c->sdr : c->shift;
		interrupt(c, CIA_INT_SERIAL);
	}
	if (c->sentSoon && !--c->sentSoon) {
		interrupt(c, CIA_INT_SERIAL);
	}
	if (c->alarmSoon && !--c->alarmSoon) {
		interrupt(c, CIA_INT_ALARM);
	}
	bool const under = timerStep(&c->a, &c->cra, clockedA(c));
	if (under) {
		interrupt(c, CIA_INT_TA);
		if (c->crb & START && c->crb & 0x40 && (!(c->crb & 0x20) || c->cnt)) {
			enter(&c->b, WAY_FAR);
		}
		// (Run out in two cycles together, the timer's signal to the 6526's port stays up: that's one)
		if (c->cra & A_OUTPUT && !(c->ranOut && c->kind != CIA_8520)) {
			c->ranOut = c->shifts || c->full;
			serialClock(c);
		}
	}
	c->ranOut &= under;
	if (timerStep(&c->b, &c->crb, clockedB(c))) {
		if (!c->lately) {
			interrupt(c, CIA_INT_TB);
		} else if (c->mask & CIA_INT_TB) {
			c->irqSoon = 1;  // (the pin still goes)
		}
	}
	c->lately = 0;
	c->cntPast = (uint8_t) (c->cntPast << 1 | c->cntOut);
	if (c->maskSoon) {
		c->maskSoon = 0;
		c->mask = c->maskNext;
		interrupt(c, 0);
	}
}

// Whether something is about to happen besides the timers' counting
static bool busy(const struct Cia* c) { return c->irqSoon || c->serialSoon || c->alarmSoon || c->maskSoon || c->lately || c->sentSoon ||
	c->cntPast != (c->cntOut ? 0xFF : 0); }

// How many cycles a timer goes on for with nothing but its count changing
static uint32_t quiet(const struct CiaTimer* t, uint8_t control, bool clocked) {
	if (t->load || t->pulse || t->shot || t->loaded) {
		return 0;
	}
	if (!(clocked && control & START)) {
		return t->way ? 0 : UINT32_MAX;
	}
	return t->way == WAY_ALL && t->counter ? t->counter - 1u : 0;
}

// A short timer A that nothing is done with comes back to the same state at each of its rounds. Where one round has shown that, the whole
// ones after it are taken at once. Returns the cycles that went by.
static uint32_t rounds(struct Cia* c, uint32_t cycles) {
	uint32_t const round = c->a.latch + 1u;
	struct Cia const was = *c;
	for (uint32_t n = 0; n < round; n++) {
		step(c);
	}
	struct Cia same = was;
	same.a.toggle = c->a.toggle;
	same.b.counter = c->b.counter;
	uint32_t const b = quiet(&c->b, c->crb, clockedB(c));
	uint32_t const room = cycles - round < b ? cycles - round : b, n = room / round;
	if (memcmp(&same, c, sizeof(same)) || !n) {
		return round;
	}
	c->a.toggle ^= n & 1;
	c->b.counter -= c->b.way ? (uint16_t) (n * round) : 0;
	return round + n * round;
}

void ciaRun(struct Cia* c, uint32_t cycles) {
	enum { SHORT = 64, WORTH = 4 };
	while (cycles) {
		if (c->a.latch < SHORT && cycles > WORTH * (c->a.latch + 1u) && c->cra & START && clockedA(c) && !busy(c) &&
				(c->crb & (START | A_OUTPUT)) != (START | A_OUTPUT)) {  // (timer B doesn't count them)
			cycles -= rounds(c, cycles);
			continue;
		}
		uint32_t const a = quiet(&c->a, c->cra, clockedA(c)), b = quiet(&c->b, c->crb, clockedB(c));
		uint32_t n = busy(c) ? 0 : a < b ? a : b;
		if (!n) {
			step(c);
			cycles--;
			continue;
		}
		n = n < cycles ? n : cycles;
		c->a.counter -= c->a.way ? (uint16_t) n : 0;
		c->b.counter -= c->b.way ? (uint16_t) n : 0;
		cycles -= n;
	}
}

uint32_t ciaNext(const struct Cia* c) {
	// (A timer that runs out moves the pin only if it's asked to, or through what counts it: timer B, or the serial port with a byte to send)
	bool const counted = (c->crb & (START | A_OUTPUT)) == (START | A_OUTPUT) && c->mask & CIA_INT_TB, sends = c->cra & A_OUTPUT && (c->shifts || c->full);
	uint32_t const a = c->mask & CIA_INT_TA || counted || sends ? quiet(&c->a, c->cra, clockedA(c)) : UINT32_MAX;
	uint32_t const b = c->mask & CIA_INT_TB ? quiet(&c->b, c->crb, clockedB(c)) : UINT32_MAX;
	uint32_t const n = busy(c) ? 0 : a < b ? a : b;
	return n == UINT32_MAX ? n : n + 1;
}

// --- The clock

static void alarm(struct Cia* c, uint8_t delay) {
	bool const match = c->tod == c->alarm;
	// (The 8520's comes once as the clock gets there, and not again while it stays)
	if (match && !(c->kind == CIA_8520 && c->todMatched)) {
		if (delay) {
			c->alarmSoon = delay;
		} else {
			interrupt(c, CIA_INT_ALARM);
		}
	}
	c->todMatched = match;
}

// A BCD byte's next value, back to 0 after the last
static bool next(uint32_t* tod, int shift, uint8_t mask, uint8_t last) {
	uint8_t v = (uint8_t) (*tod >> shift) & mask;
	bool const over = v == last;
	v = over ? 0 : (v & 15) == 9 ? (uint8_t) ((v & 0xF0) + 0x10) : (uint8_t) ((v & 0xF0) | ((v + 1) & 15));
	*tod = (*tod & ~((uint32_t) mask << shift)) | (uint32_t) (v & mask) << shift;
	return over;
}

void ciaTod(struct Cia* c) {
	if (c->todStopped) {
		return;
	}
	if (c->kind == CIA_8520) {
		// The carry into the upper half comes late, and the alarm sees the count without it
		bool const carry = (c->tod & 0xFFF) == 0xFFF;
		c->tod = (c->tod & 0xFFF000) | ((c->tod + 1) & 0xFFF);
		alarm(c, ALARM_DELAY);
		if (carry) {
			c->tod = (c->tod + 0x1000) & 0xFFFFFF;
			alarm(c, ALARM_DELAY);
		}
		return;
	}
	if (++c->todTicks < (c->cra & A_50HZ ? 5 : 6)) {
		return;
	}
	c->todTicks = 0;
	if (next(&c->tod, 0, 0x0F, 9) && next(&c->tod, 8, 0x7F, 0x59) && next(&c->tod, 16, 0x7F, 0x59)) {
		uint8_t const hour = c->tod >> 24 & 0x1F;
		uint8_t pm = c->tod >> 24 & 0x80;
		uint8_t const after = hour == 0x12 ? 1 : hour == 9 ? 0x10 : (uint8_t) ((hour & 0x10) | ((hour + 1) & 15));
		pm ^= hour == 0x11 ? 0x80 : 0;
		c->tod = (c->tod & 0xFFFFFF) | (uint32_t) (after | pm) << 24;
	}
	alarm(c, 0);
}

static uint8_t todRead(struct Cia* c, unsigned n) {
	unsigned const top = c->kind == CIA_8520 ? 2 : 3;
	if (n > top) {
		return 0xFF;
	}
	if (n == top && !c->todLatched) {
		c->todLatched = 1;
		c->todLatch = c->tod;
	}
	uint8_t const v = (uint8_t) ((c->todLatched ? c->todLatch : c->tod) >> (8 * n));
	c->todLatched = n ? c->todLatched : 0;
	return v;
}

static void todWrite(struct Cia* c, unsigned n, uint8_t data) {
	uint32_t const mask = todMask(c, n);
	if (!mask) {
		return;
	}
	uint32_t* const to = c->crb & B_ALARM ? &c->alarm : &c->tod;
	// (The 6526 turns AM and PM over when 12 is written to the clock)
	data ^= c->kind != CIA_8520 && n == 3 && to == &c->tod && (data & 0x1F) == 0x12 ? 0x80 : 0;
	uint32_t const was = *to;
	*to = (was & ~(0xFFu << (8 * n))) | (data & mask) << (8 * n);
	if (to == &c->tod) {
		if (!n) {
			c->todTicks = c->todStopped ? 0 : c->todTicks;
			c->todStopped = 0;
		} else if (n == (c->kind == CIA_8520 ? 2 : 3)) {
			c->todStopped = 1;
		}
	}
	// (The 8520 looks for the alarm as an upper byte is written, the same or not, and leaves the low one for the next look)
	if (c->kind == CIA_8520 ? n != 0 : *to != was) {
		alarm(c, 0);
	}
}

// --- The registers

uint8_t ciaPortA(const struct Cia* c) { return (uint8_t) ((c->pra & c->ddra) | (c->inA & ~c->ddra)); }

uint8_t ciaPortB(const struct Cia* c) {
	uint8_t v = (uint8_t) ((c->prb & c->ddrb) | (c->inB & ~c->ddrb));
	if (c->cra & PB_ON) {
		v = (uint8_t) ((v & ~0x40) | ((c->cra & TOGGLE ? c->a.toggle : c->a.pulse) & 1) << 6);
	}
	if (c->crb & PB_ON) {
		v = (uint8_t) ((v & ~0x80) | ((c->crb & TOGGLE ? c->b.toggle : c->b.pulse) & 1) << 7);
	}
	return v;
}

uint8_t ciaRead(struct Cia* c, unsigned reg) {
	switch (reg & 15) {
	case CIA_PRA: return ciaPortA(c);
	case CIA_PRB: c->pc = 1; return ciaPortB(c);
	case CIA_DDRA: return c->ddra;
	case CIA_DDRB: return c->ddrb;
	case CIA_TALO: return (uint8_t) c->a.counter;
	case CIA_TAHI: return (uint8_t) (c->a.counter >> 8);
	case CIA_TBLO: return (uint8_t) c->b.counter;
	case CIA_TBHI: return (uint8_t) (c->b.counter >> 8);
	case CIA_TOD0: case CIA_TOD1: case CIA_TOD2: case CIA_TOD3: return todRead(c, (reg & 15) - CIA_TOD0);
	case CIA_SDR: return c->sdr;
	case CIA_ICR: {
		// (The top bit is the pin, which the 6526's flags are a cycle ahead of)
		uint8_t const v = (uint8_t) ((c->flags & 31) | (c->irq ? 0x80 : 0));
		c->flags = c->irq = c->irqSoon = 0;
		c->lately = c->kind == CIA_6526;
		return v;
	}
	case CIA_CRA: return c->cra;
	default: return c->crb;
	}
}

static void go(struct CiaTimer* t, bool clocked) {
	t->toggle = 1;
	if (clocked) {
		enter(t, WAY_FAR | WAY_ENTER);
	}
}

// A byte for the latch, and for the counter when it's loading
static void latch(const struct Cia* c, struct CiaTimer* t, unsigned shift, uint8_t data) {
	unsigned const others = 0xFF00u >> shift;
	t->latch = (uint16_t) ((t->latch & others) | (unsigned) data << shift);
	if (t->loaded && c->kind != CIA_8520) {
		t->counter = (uint16_t) ((t->counter & others) | (unsigned) data << shift);
	}
}

static void timerHigh(struct Cia* c, struct CiaTimer* t, uint8_t* control, bool clocked, uint8_t data) {
	latch(c, t, 8, data);
	bool const starts = c->kind == CIA_8520 && *control & ONE_SHOT;
	if (starts || !(*control & START)) {
		t->load |= LOAD_SOON;
	}
	if (starts && !(*control & START)) {
		*control |= START;
		go(t, clocked);
	}
}

static void control(struct CiaTimer* t, uint8_t* to, uint8_t data, bool wasClocked, bool clocked) {
	bool const was = *to & START;
	*to = data & (uint8_t) ~LOAD;
	if (data & LOAD) {
		t->load |= LOAD_SOON;
	}
	if (data & START && !was) {
		go(t, clocked);
	} else if (was && wasClocked && !(data & START && clocked)) {
		t->way &= WAY_COUNT | WAY_NEAR;  // those that are near still count
	} else if (was && data & START && clocked && !wasClocked) {
		enter(t, WAY_FAR | WAY_ENTER);
	}
}

void ciaWrite(struct Cia* c, unsigned reg, uint8_t data) {
	switch (reg & 15) {
	case CIA_PRA: c->pra = data; break;
	case CIA_PRB: c->prb = data; c->pc = 1; break;
	case CIA_DDRA: c->ddra = data; break;
	case CIA_DDRB: c->ddrb = data; break;
	case CIA_TALO: latch(c, &c->a, 0, data); break;
	case CIA_TAHI: timerHigh(c, &c->a, &c->cra, clockedA(c), data); break;
	case CIA_TBLO: latch(c, &c->b, 0, data); break;
	case CIA_TBHI: timerHigh(c, &c->b, &c->crb, clockedB(c), data); break;
	case CIA_TOD0: case CIA_TOD1: case CIA_TOD2: case CIA_TOD3: todWrite(c, (reg & 15) - CIA_TOD0, data); break;
	case CIA_SDR:
		c->sdr = data;
		if (c->kind != CIA_8520 && c->cra & A_OUTPUT && (!c->shifts || (c->shifts == 1 && !c->sentSoon))) {
			// With nothing on its way out it goes into the shift register at once, and leaves this one free
			c->shift = data;
			c->shifts = 16;
			c->cntOut = 1;
		} else {
			c->full = c->cra & A_OUTPUT ? 1 : c->full;
		}
		break;
	case CIA_ICR: {
		uint8_t const was = c->maskSoon ? c->maskNext : c->mask;
		uint8_t const mask = data & 0x80 ? was | (data & 31) : was & (uint8_t) ~data;
		if (c->kind != CIA_8520) {
			c->maskNext = mask;
			c->maskSoon = 1;
			c->mask &= mask;  // (a bit cleared counts at once)
		} else {
			c->mask = mask;
			interrupt(c, 0);  // one that has happened already asks now
		}
	}
		break;
	case CIA_CRA: {
		if ((data ^ c->cra) & A_OUTPUT) {
			if (c->kind != CIA_8520) {
				// Turned to an input with its clock low, the port tells of a byte when it's next an output
				if (!(data & A_OUTPUT)) {
					c->turned = turnedLow(c);
				} else if (c->turned) {
					c->turned = 0;
					interrupt(c, CIA_INT_SERIAL);
				}
			}
			c->shifts = c->full = 0;
			c->cntOut = 1;
		}
		bool const was = clockedA(c);
		// (The 8520's top bit does nothing)
		c->a.shot = c->kind != CIA_8520 ? c->cra & ONE_SHOT : 0;
		control(&c->a, &c->cra, data, was, !(data & A_CNT));
		break;
	}
	default: {
		bool const was = clockedB(c);
		c->b.shot = c->kind != CIA_8520 ? c->crb & ONE_SHOT : 0;
		control(&c->b, &c->crb, data, was, !(data & B_INPUT));
	}
	}
}

void ciaFlag(struct Cia* c) { interrupt(c, CIA_INT_FLAG); }
