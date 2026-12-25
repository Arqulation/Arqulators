/* Copyright (c) Couriersud
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/machine/z80dma.cpp (BSD-3-Clause) and Zilog's data sheet. */

#include "z80dma.h"

#include <string.h>

#define REGISTER(group, n) ((group) * Z80DMA_GROUP + (n))
enum {
	START_A = REGISTER(0, 1), LENGTH = REGISTER(0, 3), TIMING_A = REGISTER(1, 1), TIMING_B = REGISTER(2, 1), MASK = REGISTER(3, 1), MATCH = REGISTER(3, 2),
	START_B = REGISTER(4, 1), INTERRUPT = REGISTER(4, 3), VECTOR = REGISTER(4, 4), PULSE = REGISTER(4, 5), ASKED = REGISTER(6, 1),
	FROM_A = 0x04, IS_PORT = 0x08, COUNTS_UP = 0x10, STAYS = 0x20, HAS_TIMING = 0x40, READY_HIGH = 0x08, RESTARTS = 0x20,
	NOTHING_MOVED = 0x30, MOVED = 0x19, NO_END = 0x20, NO_MATCH = 0x10, NOT_ASKING = 0x08,
	MOVES = 1, SEARCHES = 2, STOPS = 0x04, MAY_ASK = 0x20, AT_MATCH = 1, AT_END = 2, CAUSE_IN_VECTOR = 0x20, MODES = 0x60,
};

void z80DmaPower(struct Z80Dma* d) {
	memset(d, 0, sizeof(*d));
}

static void begin(struct Z80Dma* d, bool addresses) {
	const uint8_t* const r = d->registers;
	if (addresses) {
		d->a = (uint16_t) (r[START_A] | r[START_A + 1] << 8), d->b = (uint16_t) (r[START_B] | r[START_B + 1] << 8);
	}
	d->length = (uint16_t) (r[LENGTH] | r[LENGTH + 1] << 8), d->moved = 0, d->behind = 0;
	d->status |= NOTHING_MOVED;
}

static bool isReady(const struct Z80Dma* d) {
	return d->forced || d->ready == (d->registers[REGISTER(5, 0)] & READY_HIGH ? 1 : 0);
}

static uint16_t next(uint16_t at, uint8_t how) {
	return (uint16_t) (how & STAYS ? at : how & COUNTS_UP ? at + 1 : at - 1);
}

static unsigned cycles(const struct Z80DmaWiring* w, uint8_t how, uint8_t timing) {  // of an access
	return how & HAS_TIMING || w->fourCycles ? 4u - (timing & 3) : how & IS_PORT ? 4 : 3;
}

static unsigned move(struct Z80Dma* d, const struct Z80DmaWiring* w) {
	const uint8_t* const r = d->registers;
	uint8_t const howA = r[REGISTER(1, 0)], howB = r[REGISTER(2, 0)];
	if (w->byByte || !d->enabled || !isReady(d) || !(r[0] & 1)) {
		return 0;
	}
	bool const fromA = r[0] & FROM_A, fromPort = (fromA ? howA : howB) & IS_PORT, toPort = (fromA ? howB : howA) & IS_PORT;
	unsigned count = 0;
	bool last;
	do {
		uint16_t const from = fromA ? d->a : d->b, to = fromA ? d->b : d->a;
		uint8_t const data = !fromPort ? w->read(from) : w->in ? w->in(from) : 0xFF;
		if (!toPort) {
			w->write(to, data);
		} else if (w->out) {
			w->out(to, data);
		}
		last = d->length && d->moved == d->length;
		d->a = next(d->a, howA), d->b = next(d->b, howB), d->moved++, count++;
	} while (!last && count < 0x10000);
	d->enabled = 0, d->status = (uint8_t) (MOVED | !isReady(d) << 1);
	if (r[REGISTER(5, 0)] & RESTARTS) {
		begin(d, true);
		d->enabled = 1;
	}
	return count * (cycles(w, howA, r[TIMING_A]) + cycles(w, howB, r[TIMING_B]));
}

unsigned z80DmaStep(struct Z80Dma* d, const struct Z80DmaWiring* w) {
	const uint8_t* const r = d->registers;
	uint8_t const howA = r[REGISTER(1, 0)], howB = r[REGISTER(2, 0)];
	if (!d->enabled || !isReady(d) || !(r[0] & (MOVES | SEARCHES))) {
		return 0;
	}
	bool const fromA = r[0] & FROM_A, fromPort = (fromA ? howA : howB) & IS_PORT, toPort = (fromA ? howB : howA) & IS_PORT;
	uint16_t const from = fromA ? d->a : d->b, to = fromA ? d->b : d->a;
	uint8_t const data = !fromPort ? w->read(from) : w->in ? w->in(from) : 0xFF;
	unsigned took = fromA ? cycles(w, howA, r[TIMING_A]) : cycles(w, howB, r[TIMING_B]);
	if (r[0] & MOVES) {
		if (!toPort) {
			w->write(to, data);
		} else if (w->out) {
			w->out(to, data);
		}
		took += fromA ? cycles(w, howB, r[TIMING_B]) : cycles(w, howA, r[TIMING_A]);
		d->behind = 1;
	}
	// (The bits that are set in the mask aren't compared)
	bool const found = r[0] & SEARCHES && !((data ^ r[MATCH]) & ~r[MASK]), last = d->length && d->moved == d->length;
	// (A search alone leaves the other side's address)
	if (fromA || r[0] & MOVES) {
		d->a = next(d->a, howA);
	}
	if (!fromA || r[0] & MOVES) {
		d->b = next(d->b, howB);
	}
	d->moved++;
	d->status |= 1;
	d->status &= (uint8_t) ~((found ? NO_MATCH : 0) | (last ? NO_END : 0));
	if (last || (found && r[REGISTER(3, 0)] & STOPS)) {
		d->enabled = 0;
	}
	uint8_t const cause = (uint8_t) ((found ? AT_MATCH : 0) | (last ? AT_END : 0));
	// (What it asks for them at stays when only side B's address is set again)
	if (d->interrupts && cause & r[INTERRUPT]) {
		d->asks = 1, d->cause = cause;
		d->status &= (uint8_t) ~NOT_ASKING;
	}
	if (last && r[REGISTER(5, 0)] & RESTARTS) {
		begin(d, true);
		d->enabled = 1;
	}
	return took;
}

bool z80DmaLetsGo(const struct Z80Dma* d) {
	return !(d->registers[REGISTER(4, 0)] & MODES);
}

int z80DmaAsks(const struct Z80Dma* d) {
	uint8_t const vector = d->registers[VECTOR];
	return !d->asks || d->served ? -1 : d->registers[INTERRUPT] & CAUSE_IN_VECTOR ? (vector & 0xF9) | d->cause << 1 : vector;
}

void z80DmaTaken(struct Z80Dma* d) {
	d->asks = 0, d->served = 1;
}

void z80DmaReturned(struct Z80Dma* d) {
	d->served = 0;
}

static void nextAsked(struct Z80Dma* d, unsigned from) {
	uint8_t const asked = d->registers[ASKED] & 0x7F;
	while (asked && !(asked >> from & 1)) {
		from = (from + 1) & 7;
	}
	d->reading = asked ? (uint8_t) from : d->reading;
}

uint8_t z80DmaRead(struct Z80Dma* d) {
	// The side that is written to counts up only as its next byte comes: a program that loads a disk's sectors one after another adds
	// one to what it reads here
	uint16_t values[] = { d->moved, d->a, d->b };
	unsigned const to = d->registers[0] & FROM_A ? 2 : 1;
	uint8_t const how = d->registers[REGISTER(to, 0)];
	values[to] = (uint16_t) (values[to] - (d->behind && !(how & STAYS) ? (how & COUNTS_UP ? 1 : -1) : 0));
	uint8_t const at = d->reading, data = at ? (uint8_t) (values[(at - 1) / 2] >> (at & 1 ? 0 : 8)) : d->status;
	nextAsked(d, (at + 1u) & 7);
	return data;
}

static void follow(struct Z80Dma* d, unsigned which) {
	d->follow[d->follows++] = (uint8_t) which;
}

static void command(struct Z80Dma* d, uint8_t data) {
	switch (data) {
	case 0xC3:                                     // reset
		memset(d->registers, 0, sizeof(d->registers));
		d->enabled = d->forced = 0, d->status = 0x38;
		d->interrupts = d->asks = d->served = 0;
		break;
	case 0xC7: d->registers[TIMING_A] = 0; break;
	case 0xCB: d->registers[TIMING_B] = 0; break;
	case 0xCF:                                     // load
		d->forced = 0;
		begin(d, true);
		break;
	case 0xD3: begin(d, false); break;             // continue
	case 0xA3:                                     // no interrupts, and none waiting
		d->forced = 0, d->status |= NOT_ASKING;
		d->interrupts = d->asks = d->served = 0;
		break;
	case 0xAB: d->interrupts = 1; break;
	case 0xAF: d->interrupts = 0; break;
	case 0x8B: d->status |= NOTHING_MOVED; break;
	case 0xBF: d->registers[ASKED] = 1, d->reading = 0; break;
	case 0xA7: nextAsked(d, 0); break;
	case 0xBB: follow(d, ASKED); break;
	case 0xB3: d->forced = 1; break;
	case 0x87: d->enabled = 1; break;
	case 0x83: d->enabled = 0; break;
	default: break;
	}
}

unsigned z80DmaWrite(struct Z80Dma* d, const struct Z80DmaWiring* w, uint8_t data) {
	uint8_t* const r = d->registers;
	if (d->follows) {
		unsigned const which = d->follow[d->followed++];
		r[which] = data;
		if (d->followed >= d->follows) {
			d->follows = d->followed = 0;
		}
		if (which == INTERRUPT) {
			d->follows = d->followed = 0;
			if (data & 0x08) {
				follow(d, PULSE);
			}
			if (data & 0x10) {
				follow(d, VECTOR);
			}
		} else if (which == ASKED) {
			nextAsked(d, 0);
		}
		return 0;
	}
	if (!(data & 0x80) && (data & 3)) {
		r[0] = data;
		for (unsigned n = 0; n < 4; n++) {
			if (data >> (3 + n) & 1) {
				follow(d, START_A + n);
			}
		}
	} else if (!(data & 0x80)) {
		unsigned const group = data & 4 ? 1 : 2;
		r[REGISTER(group, 0)] = data;
		if (data & HAS_TIMING) {
			follow(d, group == 1 ? TIMING_A : TIMING_B);
		}
	} else if ((data & 3) == 0) {
		r[REGISTER(3, 0)] = data;
		if (data & 0x08) {
			follow(d, MASK);
		}
		if (data & 0x10) {
			follow(d, MATCH);
		}
		d->enabled |= data >> 6 & 1;
		d->interrupts |= data & MAY_ASK ? 1 : 0;
	} else if ((data & 3) == 1) {
		r[REGISTER(4, 0)] = data;
		for (unsigned n = 0; n < 3; n++) {
			if (data >> (2 + n) & 1) {
				follow(d, START_B + n);
			}
		}
	} else if ((data & 0xC7) == 0x82) {
		r[REGISTER(5, 0)] = data;
	} else if ((data & 3) == 3) {
		command(d, data);
	}
	return d->follows ? 0 : move(d, w);
}

unsigned z80DmaReady(struct Z80Dma* d, const struct Z80DmaWiring* w, bool ready) {
	d->ready = ready;
	d->status = (uint8_t) ((d->status & ~2) | !isReady(d) << 1);
	return move(d, w);
}

void z80DmaLoaded(struct Z80Dma* d) {
	for (unsigned n = 0; n < sizeof(d->follow); n++) {
		d->follow[n] = d->follow[n] < sizeof(d->registers) ? d->follow[n] : 0;
	}
	d->follows = d->follows > sizeof(d->follow) ? 0 : d->follows, d->followed = d->followed >= d->follows ? 0 : d->followed;
	d->enabled &= 1, d->ready &= 1, d->forced &= 1, d->reading = d->reading > 6 ? 0 : d->reading;
	d->behind &= 1, d->interrupts &= 1, d->asks &= 1, d->served &= 1, d->cause &= 3;
}
