/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "i8253.h"

// From Intel's 8253 and 8254 data sheets. A count written gets into the counting element at the next clock, so mode 0's
// output rises N + 1 clocks after the write.

static unsigned modeOf(const struct I8253Counter* c) {
	unsigned const mode = c->control >> 1 & 7;
	return mode > 5 ? mode - 4 : mode;
}

// (0 is the greatest count: 65536, or 10000 in BCD)
static uint32_t binary(const struct I8253Counter* c, uint16_t n) {
	return c->control & 1 ? (n >> 12) * 1000u + (n >> 8 & 15) * 100u + (n >> 4 & 15) * 10u + (n & 15) : n;
}
static uint32_t whole(const struct I8253Counter* c) { return c->control & 1 ? 10000 : 65536; }
static uint32_t length(const struct I8253Counter* c, uint16_t n) {
	uint32_t const b = binary(c, n);
	return b ? b : whole(c);
}
static void take(struct I8253Counter* c, uint32_t by) {
	uint32_t const all = whole(c), n = (binary(c, c->count) % all + all - by % all) % all;
	c->count = (uint16_t) (c->control & 1 ? n / 1000 << 12 | n / 100 % 10 << 8 | n / 10 % 10 << 4 | n % 10 : n);
}

static void load(struct I8253Counter* c) {
	c->count = c->reload;
	c->written = 0;
	c->first = 1;
}

static bool counting(const struct I8253Counter* c) {
	unsigned const mode = modeOf(c);
	return c->running && !c->halted && (mode == 1 || mode == 5 || c->gate);
}

// How much mode 3's next clock takes: twos, but for the first of a half of an odd count
static uint32_t squareStep(const struct I8253Counter* c) { return !c->first || !(c->reload & 1) ? 2 : c->out ? 1 : 3; }

static void step(struct I8253Counter* c) {
	unsigned const mode = modeOf(c);
	bool const trigger = c->trigger;
	c->trigger = 0;
	switch (mode) {
	case 0: case 4:
		if (mode == 4) {
			c->out = 1;
		}
		if (c->written) {
			load(c);
			c->strobe = 1;
			break;
		}
		if (counting(c)) {
			take(c, 1);
			if (!c->count && c->strobe) {
				c->strobe = 0;
				c->out = mode == 0;
			}
		}
		break;
	case 1: case 5:
		if (mode == 5) {
			c->out = 1;
		}
		if (trigger && c->running) {
			load(c);
			c->strobe = 1;
			c->out = mode == 5;
			break;
		}
		if (counting(c)) {
			take(c, 1);
			if (!c->count && c->strobe) {
				c->strobe = 0;
				c->out = mode == 1;
			}
		}
		break;
	case 2:
		if (c->running && (trigger || (c->written && !c->strobe))) {
			load(c);
			c->strobe = 1;
			c->out = 1;
		} else if (counting(c) && c->strobe) {
			if (length(c, c->count) == 1) {
				load(c);
				c->out = 1;
			} else {
				take(c, 1);
				c->out = length(c, c->count) != 1;
			}
		}
		break;
	default:
		if (c->running && (trigger || (c->written && !c->strobe))) {
			load(c);
			c->strobe = 1;
			c->out = 1;
		} else if (counting(c) && c->strobe) {
			uint32_t const by = squareStep(c);
			if (length(c, c->count) <= by) {
				c->out ^= 1;
				load(c);
			} else {
				take(c, by);
				c->first = 0;
			}
		}
		break;
	}
}

// The clocks until one that does more than count down, itself included; UINT32_MAX for never
static uint32_t ahead(const struct I8253Counter* c) {
	unsigned const mode = modeOf(c);
	if (c->trigger || (c->written && (mode == 0 || mode == 4 || ((mode == 2 || mode == 3) && !c->strobe)))) {
		return 1;
	}
	if (mode >= 4 && !c->out) {
		return 1;
	}
	if (!counting(c) || !c->strobe) {
		return UINT32_MAX;
	}
	uint32_t const left = length(c, c->count);
	if (mode == 2) {
		return left > 1 ? left - 1 : 1;
	}
	if (mode == 3) {
		return c->first || left <= 2 ? 1 : (left + 1) / 2;
	}
	return left;
}

void i8253Run(struct I8253* pit, unsigned counter, uint32_t clocks) {
	struct I8253Counter* const c = &pit->counters[counter];
	while (clocks) {
		uint32_t const until = ahead(c), plain = until - 1 < clocks ? until - 1 : clocks;
		if (plain) {
			unsigned const mode = modeOf(c);
			if (counting(c) && (c->strobe || (mode != 2 && mode != 3))) {
				take(c, mode == 3 ? plain * 2 : plain);
			}
			clocks -= plain;
		}
		if (clocks) {
			step(c);
			clocks--;
		}
	}
}

uint32_t i8253Next(const struct I8253* pit, unsigned counter) { return ahead(&pit->counters[counter]); }

void i8253Gate(struct I8253* pit, unsigned counter, bool high) {
	struct I8253Counter* const c = &pit->counters[counter];
	unsigned const mode = modeOf(c);
	if (high && !c->gate && mode != 0 && mode != 4) {
		c->trigger = 1;
	}
	if (!high && (mode == 2 || mode == 3)) {
		c->out = 1;      // (at once, not at a clock)
		c->trigger = 0;
	}
	c->gate = high;
}

static void latch(struct I8253Counter* c) {
	if (!(c->latched & 1)) {
		c->held = c->count;
		c->latched |= 1;
	}
}

uint8_t i8253Read(struct I8253* pit, unsigned address) {
	if (address == 3) {
		return 0xff;     // (nothing drives the bus)
	}
	struct I8253Counter* const c = &pit->counters[address];
	if (c->latched & 2) {
		c->latched &= 1;
		return c->status;
	}
	unsigned const how = c->control >> 4 & 3;
	uint16_t const count = c->latched & 1 ? c->held : c->count;
	bool const high = how == 2 || (how == 3 && c->second & 1);
	if (how == 3) {
		c->second ^= 1;
	}
	if (how != 3 || high) {
		c->latched &= 2;
	}
	return (uint8_t) (high ? count >> 8 : count);
}

void i8253Write(struct I8253* pit, unsigned address, uint8_t data) {
	if (address == 3) {
		if (data >> 6 == 3) {
			for (unsigned n = 0; n < 3 && pit->is8254; n++) {
				struct I8253Counter* const c = &pit->counters[n];
				if (data >> (n + 1) & 1) {
					if (!(data & 0x20)) {
						latch(c);
					}
					if (!(data & 0x10) && !(c->latched & 2)) {
						c->status = (uint8_t) (c->out << 7 | (c->written || !c->running) << 6 | c->control);
						c->latched |= 2;
					}
				}
			}
			return;
		}
		struct I8253Counter* const c = &pit->counters[data >> 6];
		if (!(data & 0x30)) {
			latch(c);
			return;
		}
		uint8_t const gate = c->gate;
		uint16_t const count = c->count;
		*c = (struct I8253Counter) { .count = count, .control = data & 0x3f, .gate = gate };
		c->out = modeOf(c) != 0;
		return;
	}
	struct I8253Counter* const c = &pit->counters[address];
	unsigned const how = c->control >> 4 & 3;
	if (how == 3 && !(c->second & 2)) {
		c->reload = (uint16_t) ((c->reload & 0xff00) | data);
		c->second |= 2;
		if (modeOf(c) == 0) {
			c->halted = 1;
			c->out = 0;
		}
		return;
	}
	c->second &= 1;
	c->reload = (uint16_t) (how == 1 ? data : how == 2 ? data << 8 : (c->reload & 0xff) | data << 8);
	c->written = c->running = 1;
	c->halted = 0;
	if (modeOf(c) == 0) {
		c->out = 0;
	}
}

void i8253Power(struct I8253* pit, bool is8254) {
	*pit = (struct I8253) { .is8254 = is8254 };
	for (unsigned n = 0; n < 3; n++) {
		pit->counters[n].control = 0x30;
	}
}

void i8253Loaded(struct I8253* pit) {
	pit->is8254 = pit->is8254 != 0;
	for (unsigned n = 0; n < 3; n++) {
		struct I8253Counter* const c = &pit->counters[n];
		c->control &= 0x3f;
		if (!(c->control & 0x30)) {
			c->control |= 0x30;
		}
		c->latched &= 3;
		c->second &= 3;
		c->written = c->written != 0;
		c->running = c->running != 0;
		c->halted = c->halted != 0;
		c->trigger = c->trigger != 0;
		c->strobe = c->strobe != 0;
		c->gate = c->gate != 0;
		c->out = c->out != 0;
		c->first = c->first != 0;
	}
}
