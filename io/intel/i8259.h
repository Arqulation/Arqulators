/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_I8259_H
#define ARQULATORS_I8259_H

#include <stdbool.h>
#include <stdint.h>

// Intel's 8259A interrupt controller, for an 8086 (its vectors are single bytes; the 8080's CALLs aren't here).
// Two in cascade are the machine's to join: the second's i8259Output to one of the first's lines, and an acknowledge
// passed on when i8259Acknowledge gives a level that has a slave (icw3).

struct I8259 {
	uint8_t lines;        // IR0 to IR7 as they are
	uint8_t edges;        // those that rose and haven't been acknowledged
	uint8_t imr, isr;     // masked, in service
	uint8_t icw1, icw2, icw3, icw4;
	uint8_t expected;     // the initialization word that comes next, 2 to 4, or 0
	uint8_t lowest;       // the level with the lowest priority
	uint8_t readIsr;      // a read gives the ISR, not the IRR
	uint8_t poll;         // the next read is a poll
	uint8_t special;      // special mask mode
	uint8_t rotating;     // automatic EOIs rotate
};

void i8259Power(struct I8259* pic);
// One line's level; true when the INT output may have changed
void i8259Line(struct I8259* pic, unsigned line, bool high);
bool i8259Output(const struct I8259* pic);
// The processor's acknowledge: the level taken, 7 when the request has gone away. Its vector is i8259Vector's.
unsigned i8259Acknowledge(struct I8259* pic);
static inline uint8_t i8259Vector(const struct I8259* pic, unsigned level) { return (uint8_t) ((pic->icw2 & 0xf8) | level); }
uint8_t i8259Read(struct I8259* pic, unsigned a0);
void i8259Write(struct I8259* pic, unsigned a0, uint8_t data);
void i8259Loaded(struct I8259* pic);

#endif
