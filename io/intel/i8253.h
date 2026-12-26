/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_I8253_H
#define ARQULATORS_I8253_H

#include <stdbool.h>
#include <stdint.h>

// Intel's 8253 interval timer, and the 8254, which can also read its counters' states back. The machine runs it up to
// each access and each change of a gate; i8253Next says how far it can be run at most without missing an output's change.

struct I8253Counter {
	uint16_t count;       // the counting element
	uint16_t reload;      // the count written
	uint16_t held;        // latched for a read
	uint8_t control;      // bits 5-0 of its control word: how it's read and written, the mode, BCD
	uint8_t status;       // the 8254's, latched
	uint8_t latched;      // bit 0 the count, bit 1 the status
	uint8_t second;       // bit 0 the next read, bit 1 the next write is of the high byte
	uint8_t written;      // a count is complete and not yet in the counting element
	uint8_t running;      // it has had a count since its control word
	uint8_t halted;       // only the first of two bytes has come in mode 0
	uint8_t trigger;      // the gate rose: acted on at the next clock
	uint8_t strobe;       // the output has a one-shot or a strobe to do
	uint8_t gate, out;
	uint8_t first;        // mode 3's next clock is the first of a half
};

struct I8253 {
	struct I8253Counter counters[3];
	uint8_t is8254;
	uint8_t reserved;
};

void i8253Power(struct I8253* pit, bool is8254);
void i8253Run(struct I8253* pit, unsigned counter, uint32_t clocks);
// The clocks until a counter's output can change next, UINT32_MAX when it can't
uint32_t i8253Next(const struct I8253* pit, unsigned counter);
void i8253Gate(struct I8253* pit, unsigned counter, bool high);
uint8_t i8253Read(struct I8253* pit, unsigned address);
void i8253Write(struct I8253* pit, unsigned address, uint8_t data);
void i8253Loaded(struct I8253* pit);

#endif
