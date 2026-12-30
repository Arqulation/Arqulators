/* Copyright (c) Wilbert Pol
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/machine/z80ctc.cpp (BSD-3-Clause) and Zilog's data sheet. */

#include "z80ctc.h"

#include <string.h>

#define NEVER INT64_MAX
enum { IS_CONTROL = 0x01, STOPS = 0x02, CONSTANT_FOLLOWS = 0x04, BY_PULSE = 0x08, RISING = 0x10, BY_256 = 0x20, COUNTS_PULSES = 0x40, INTERRUPTS = 0x80 };

static void starts(struct Z80CtcChannel* c, int64_t now) {
	c->period = (uint32_t) c->constant * (c->mode & BY_256 ? 256 : 16);
	c->due = now + c->period;
}

static void nothing(struct Z80Ctc* c, unsigned channel, int64_t now, Z80CtcOut* out) {
	struct Z80CtcChannel* const p = &c->channels[channel];
	// One that comes while the last is being served is lost. It's inferred: a program whose routine takes longer than the timer it's for
	// would never get on otherwise. Zilog's data sheet doesn't say, and MAME keeps it
	if ((p->mode & INTERRUPTS) && !p->served) {
		p->asks = 1;
	}
	p->count = p->constant;
	if (out && channel < Z80CTC_CHANNELS - 1) {
		p->falls = now + 1;
		out(channel, true, now);
	}
}

void z80CtcPower(struct Z80Ctc* c) {
	memset(c, 0, sizeof(*c));
	z80CtcReset(c);
}

void z80CtcReset(struct Z80Ctc* c) {
	for (unsigned i = 0; i < Z80CTC_CHANNELS; i++) {
		struct Z80CtcChannel* const p = &c->channels[i];
		p->mode = STOPS, p->constant = 0x100;
		p->due = p->falls = NEVER;
		p->waits = p->asks = p->served = 0;
	}
}

int64_t z80CtcNext(const struct Z80Ctc* c) {
	int64_t next = NEVER;
	for (unsigned i = 0; i < Z80CTC_CHANNELS; i++) {
		next = c->channels[i].due < next ? c->channels[i].due : next;
		next = c->channels[i].falls < next ? c->channels[i].falls : next;
	}
	return next;
}

void z80CtcTo(struct Z80Ctc* c, int64_t now, Z80CtcOut* out) {
	for (int64_t at = z80CtcNext(c); at <= now; at = z80CtcNext(c)) {
		for (unsigned i = 0; i < Z80CTC_CHANNELS; i++) {
			struct Z80CtcChannel* const p = &c->channels[i];
			if (p->falls == at) {
				p->falls = NEVER;
				if (out) {
					out(i, false, at);
				}
			}
			if (p->due == at) {
				p->due += p->period;
				nothing(c, i, at, out);
			}
		}
	}
}

uint8_t z80CtcRead(const struct Z80Ctc* c, unsigned channel, int64_t now) {
	const struct Z80CtcChannel* const p = &c->channels[channel & 3];
	if (p->due == NEVER || p->waits) {
		return (uint8_t) p->count;
	}
	return (uint8_t) ((p->due - now) / (p->mode & BY_256 ? 256 : 16) + 1);
}

void z80CtcWrite(struct Z80Ctc* c, unsigned channel, uint8_t data, int64_t now) {
	struct Z80CtcChannel* const p = &c->channels[channel & 3];
	if (p->mode & CONSTANT_FOLLOWS) {
		p->constant = data ? data : 0x100;
		p->mode &= (uint8_t) ~(CONSTANT_FOLLOWS | STOPS);
		if (!(p->mode & COUNTS_PULSES)) {
			if (p->mode & BY_PULSE) {
				p->waits = 1, p->due = NEVER;
			} else {
				starts(p, now);
			}
		}
		p->count = p->constant;
	} else if (data & IS_CONTROL) {
		if (data & STOPS) {
			p->count = z80CtcRead(c, channel, now);
			p->due = NEVER;
		} else if (!(p->mode & COUNTS_PULSES) && data & COUNTS_PULSES) {
			p->due = NEVER;
		}
		p->mode = data, p->waits = 0;
		if (!(data & INTERRUPTS)) {
			p->asks = 0;
		}
	} else if (!(channel & 3)) {
		c->vector = data & 0xF8;
	}
}

void z80CtcLine(struct Z80Ctc* c, unsigned channel, bool high, int64_t now, Z80CtcOut* out) {
	struct Z80CtcChannel* const p = &c->channels[channel & 3];
	if (p->line == high) {
		return;
	}
	p->line = high;
	if (high != !!(p->mode & RISING)) {
		return;
	}
	if (p->waits && !(p->mode & COUNTS_PULSES)) {
		starts(p, now);
	}
	p->waits = 0;
	if (p->mode & COUNTS_PULSES && !--p->count) {
		nothing(c, channel & 3, now, out);
	}
}

int z80CtcAsks(const struct Z80Ctc* c) {
	for (unsigned i = 0; i < Z80CTC_CHANNELS && !c->channels[i].served; i++) {
		if (c->channels[i].asks) {
			return c->vector + 2 * (int) i;
		}
	}
	return -1;
}

void z80CtcTaken(struct Z80Ctc* c) {
	for (unsigned i = 0; i < Z80CTC_CHANNELS; i++) {
		if (c->channels[i].asks) {
			c->channels[i].asks = 0, c->channels[i].served = 1;
			return;
		}
	}
}

void z80CtcReturned(struct Z80Ctc* c) {
	for (unsigned i = 0; i < Z80CTC_CHANNELS; i++) {
		if (c->channels[i].served) {
			c->channels[i].served = 0;
			return;
		}
	}
}

void z80CtcFrame(struct Z80Ctc* c, int64_t clocks) {
	for (unsigned i = 0; i < Z80CTC_CHANNELS; i++) {
		struct Z80CtcChannel* const p = &c->channels[i];
		p->due -= p->due == NEVER ? 0 : clocks;
		p->falls -= p->falls == NEVER ? 0 : clocks;
	}
}

void z80CtcLoaded(struct Z80Ctc* c) {
	for (unsigned i = 0; i < Z80CTC_CHANNELS; i++) {
		struct Z80CtcChannel* const p = &c->channels[i];
		p->waits &= 1, p->line &= 1, p->asks &= 1, p->served &= 1;
		p->constant = !p->constant || p->constant > 0x100 ? 0x100 : p->constant;
		// (its times: neither long past nor without a pace)
		p->period = (p->due != NEVER && p->period < 16) || p->period > 0x10000 ? 0x10000 : p->period;
		p->due = p->due < -0x10000 ? 0 : p->due;
		p->falls = p->falls < -0x10000 ? 0 : p->falls;
		memset(p->spare, 0, sizeof(p->spare));
	}
	memset(c->spare, 0, sizeof(c->spare));
}
