/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "msm6242.h"

#include <string.h>

enum { SECOND = 0, MINUTE = 2, HOUR = 4, DAY = 6, MONTH = 8, YEAR = 10, WEEKDAY = 12, CONTROL = 13 };
enum { D, E, F };
enum {
	HOLD = 1, FLAG = 4, ADJUST = 8,          // of register D
	MASKED = 1, STAYS = 2,                   // of register E, and its two upper bits: every 64th of a second, second, minute or hour
	RESET = 1, STOP = 2, WHOLE_DAY = 4,      // of register F
};

static unsigned number(const struct Msm6242* c, unsigned at) {
	return c->digits[at + 1] * 10u + c->digits[at];
}

static void set(struct Msm6242* c, unsigned at, unsigned value) {
	c->digits[at] = (uint8_t) (value % 10), c->digits[at + 1] = (uint8_t) (value / 10 % 10);
}

static void dayOver(struct Msm6242* c) {
	static const uint8_t days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	unsigned const month = number(c, MONTH), day = number(c, DAY);
	c->digits[WEEKDAY] = (uint8_t) ((c->digits[WEEKDAY] + 1) % 7);
	if (day < days[(month + 11) % 12] + (month == 2 && number(c, YEAR) % 4 == 0 ? 1u : 0u)) {
		set(c, DAY, day + 1);
		return;
	}
	set(c, DAY, 1);
	set(c, MONTH, month < 12 ? month + 1 : 1);
	if (month >= 12) {
		set(c, YEAR, (number(c, YEAR) + 1) % 100);
	}
}

// Raises the flag if this is what the program asked for
static void raise(struct Msm6242* c, unsigned kind) {
	if (c->asks && (c->control[E] >> 2 & 3) == kind) {
		c->control[D] |= FLAG;
	}
}

static void secondOver(struct Msm6242* c) {
	static const struct {
		uint8_t at, most;
	} counts[] = { { SECOND, 59 }, { MINUTE, 59 }, { HOUR, 23 } };
	for (unsigned i = 0; i < 3; i++) {
		unsigned const now = number(c, counts[i].at);
		raise(c, i + 1);
		if (now < counts[i].most) {
			set(c, counts[i].at, now + 1);
			return;
		}
		set(c, counts[i].at, 0);
	}
	dayOver(c);
}

void msm6242Power(struct Msm6242* c, int64_t seconds) {
	memset(c, 0, sizeof(*c));
	seconds = seconds < 0 ? 0 : seconds % (INT64_C(36525) * 86400);
	unsigned const rest = (unsigned) (seconds % 86400);
	set(c, SECOND, rest % 60), set(c, MINUTE, rest / 60 % 60), set(c, HOUR, rest / 3600);
	set(c, DAY, 1), set(c, MONTH, 1);
	c->digits[WEEKDAY] = 6;  // (2000 began on a Saturday)
	for (int64_t days = seconds / 86400; days > 0; days--) {
		dayOver(c);
	}
	c->control[E] = 1 << 2 | STAYS, c->control[F] = WHOLE_DAY;  // (it has a battery: this is how its programs leave it)
	c->asks = 1;
}

void msm6242Loaded(struct Msm6242* c) {
	for (unsigned i = 0; i < MSM6242_DIGITS; i++) {
		c->digits[i] &= 15;
	}
}

void msm6242Run(struct Msm6242* c, uint32_t passed, uint32_t second) {
	if (c->control[F] & (STOP | RESET)) {
		return;
	}
	uint32_t const before = c->part, piece = second / 64;
	c->part += passed;
	if (c->part / piece != before / piece) {
		raise(c, 0);
	}
	while (c->part >= second) {
		c->part -= second;
		if (c->control[D] & HOLD) {
			c->late = 1;
		} else {
			secondOver(c);
		}
	}
	if (!(c->control[E] & STAYS) && c->part % piece >= piece / 2) {
		c->control[D] &= (uint8_t) ~FLAG;
	}
}

uint8_t msm6242Read(const struct Msm6242* c, unsigned n) {
	n &= 15;
	if (n >= CONTROL) {
		return c->control[n - CONTROL];
	} else if ((n == HOUR || n == HOUR + 1) && !(c->control[F] & WHOLE_DAY)) {
		unsigned const hour = number(c, HOUR), twelve = hour % 12 ? hour % 12 : 12;
		return (uint8_t) (n == HOUR ? twelve % 10 : twelve / 10 | (hour >= 12 ? 4 : 0));
	}
	return c->digits[n];
}

static void digitWrite(struct Msm6242* c, unsigned n, uint8_t data) {
	static const uint8_t bits[MSM6242_DIGITS] = { 15, 7, 15, 7, 15, 3, 15, 3, 15, 1, 15, 15, 7 };
	if (n == HOUR + 1 && !(c->control[F] & WHOLE_DAY)) {
		unsigned const twelve = (data & 1) * 10u + c->digits[HOUR];
		set(c, HOUR, twelve % 12 + (data & 4 ? 12 : 0));
	} else {
		c->digits[n] = data & bits[n];
	}
}

void msm6242Write(struct Msm6242* c, unsigned n, uint8_t data) {
	n &= 15, data &= 15;
	if (n < CONTROL) {
		digitWrite(c, n, data);
	} else if (n == CONTROL + D) {
		c->control[D] = (data & HOLD) | (c->control[D] & data & FLAG);
		if (data & ADJUST) {
			c->part = 0;
			if (number(c, SECOND) >= 30) {
				set(c, SECOND, 59);
				secondOver(c);
			}
			set(c, SECOND, 0);
		}
		if (c->late && !(data & HOLD)) {
			c->late = 0;
			secondOver(c);
		}
	} else if (n == CONTROL + E) {
		c->control[E] = data;
		c->asks = !(data & MASKED);
		c->control[D] &= data & MASKED ? (uint8_t) ~FLAG : 0xFF;
	} else {
		// (The hours' kind only changes in a reset)
		bool const may = (data | c->control[F]) & RESET;
		c->control[F] = (uint8_t) (may ? data : (data & ~WHOLE_DAY) | (c->control[F] & WHOLE_DAY));
		c->part = data & RESET ? 0 : c->part;
	}
}
