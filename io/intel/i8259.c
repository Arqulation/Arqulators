/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "i8259.h"

// From Intel's 8259A data sheet, as the 8086 Family User's Manual has it

enum { ICW1_IC4 = 0x01, ICW1_SINGLE = 0x02, ICW1_LEVEL = 0x08, ICW4_AUTO = 0x02, ICW4_NESTED = 0x10 };

void i8259Power(struct I8259* pic) { *pic = (struct I8259) { .imr = 0xff, .lowest = 7 }; }

// A request stands only while its line is high; an edge is needed too, unless levels are what's sensed
static uint8_t requests(const struct I8259* pic) { return pic->icw1 & ICW1_LEVEL ? pic->lines : pic->lines & pic->edges; }

void i8259Line(struct I8259* pic, unsigned line, bool high) {
	uint8_t const bit = (uint8_t) (1u << line);
	if (!high) {
		pic->lines &= (uint8_t) ~bit;
		pic->edges &= (uint8_t) ~bit;
	} else if (!(pic->lines & bit)) {
		pic->lines |= bit;
		pic->edges |= bit;
	}
}

// The first of some levels by priority, or -1
static int first(const struct I8259* pic, uint8_t of) {
	for (unsigned n = 1; n <= 8; n++) {
		unsigned const level = (pic->lowest + n) & 7;
		if (of >> level & 1) {
			return (int) level;
		}
	}
	return -1;
}

static unsigned rank(const struct I8259* pic, int level) { return level < 0 ? 8 : ((unsigned) level - pic->lowest - 1) & 7; }

// The level that would be acknowledged now, or -1
static int waiting(const struct I8259* pic) {
	int const level = first(pic, requests(pic) & (uint8_t) ~pic->imr);
	if (level < 0 || pic->expected) {
		return -1;
	}
	if (pic->special) {
		// (Only the level's own service keeps it back)
		return pic->isr >> level & 1 ? -1 : level;
	}
	unsigned const serving = rank(pic, first(pic, pic->isr)), asking = rank(pic, level);
	// A slave may interrupt its own service in special fully nested mode
	bool const again = pic->icw4 & ICW4_NESTED && !(pic->icw1 & ICW1_SINGLE) && pic->icw3 >> level & 1;
	return asking < serving || (again && asking == serving) ? level : -1;
}

bool i8259Output(const struct I8259* pic) { return waiting(pic) >= 0; }

unsigned i8259Acknowledge(struct I8259* pic) {
	int const level = waiting(pic);
	if (level < 0) {
		return 7;   // (and nothing is in service)
	}
	pic->edges &= (uint8_t) ~(1u << level);
	if (!(pic->icw4 & ICW4_AUTO)) {
		pic->isr |= (uint8_t) (1u << level);
	} else if (pic->rotating) {
		pic->lowest = (uint8_t) level;
	}
	return (unsigned) level;
}

uint8_t i8259Read(struct I8259* pic, unsigned a0) {
	if (pic->poll) {
		pic->poll = 0;
		return waiting(pic) < 0 ? 0 : (uint8_t) (0x80 | i8259Acknowledge(pic));
	}
	return a0 ? pic->imr : pic->readIsr ? pic->isr : requests(pic);
}

void i8259Write(struct I8259* pic, unsigned a0, uint8_t data) {
	if (!a0 && data & 0x10) {
		// ICW1 starts over: the edges are forgotten, nothing is masked and level 7 comes last
		uint8_t const lines = pic->lines, icw3 = pic->icw3;
		*pic = (struct I8259) { .lines = lines, .icw1 = data, .icw3 = icw3, .expected = 2, .lowest = 7 };
	} else if (!a0 && data & 0x08) {
		if (data & 0x40) {
			pic->special = data >> 5 & 1;
		}
		if (data & 0x02) {
			pic->readIsr = data & 1;
		}
		pic->poll = data >> 2 & 1;
	} else if (!a0) {
		int level = data & 7;
		if (data & 0x20) {
			if (!(data & 0x40)) {
				// (One that's masked in special mask mode isn't found)
				level = first(pic, pic->special ? pic->isr & (uint8_t) ~pic->imr : pic->isr);
			}
			if (level >= 0) {
				pic->isr &= (uint8_t) ~(1u << level);
				if (data & 0x80) {
					pic->lowest = (uint8_t) level;
				}
			}
		} else if ((data & 0xc0) == 0xc0) {
			pic->lowest = (uint8_t) level;
		} else if (!(data & 0x40)) {
			pic->rotating = data >> 7;
		}
	} else if (pic->expected == 2) {
		pic->icw2 = data;
		pic->expected = !(pic->icw1 & ICW1_SINGLE) ? 3 : pic->icw1 & ICW1_IC4 ? 4 : 0;
	} else if (pic->expected == 3) {
		pic->icw3 = data;
		pic->expected = pic->icw1 & ICW1_IC4 ? 4 : 0;
	} else if (pic->expected == 4) {
		pic->icw4 = data;
		pic->expected = 0;
	} else {
		pic->imr = data;
	}
}

void i8259Loaded(struct I8259* pic) {
	pic->edges &= pic->lines;
	pic->expected = pic->expected >= 2 && pic->expected <= 4 ? pic->expected : 0;
	pic->lowest &= 7;
	pic->readIsr = pic->readIsr != 0;
	pic->poll = pic->poll != 0;
	pic->special = pic->special != 0;
	pic->rotating = pic->rotating != 0;
}
