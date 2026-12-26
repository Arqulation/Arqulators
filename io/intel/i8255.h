/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_I8255_H
#define ARQULATORS_I8255_H

#include <stdint.h>

// Intel's 8255A parallel interface in mode 0, plain inputs and outputs, from its data sheet. The handshakes of modes 1
// and 2 aren't here: a port set to one is as in mode 0.

struct I8255 {
	uint8_t out[3];       // what was written to A, B and C
	uint8_t control;
};

// A port's lines that are inputs
static inline uint8_t i8255Inputs(const struct I8255* ppi, unsigned port) {
	return port == 0 ? (ppi->control & 0x10 ? 0xff : 0) : port == 1 ? (ppi->control & 0x02 ? 0xff : 0) :
		(uint8_t) ((ppi->control & 0x08 ? 0xf0 : 0) | (ppi->control & 0x01 ? 0x0f : 0));
}
// A port's lines as the chip drives them, its inputs high
static inline uint8_t i8255Output(const struct I8255* ppi, unsigned port) { return ppi->out[port] | i8255Inputs(ppi, port); }

static inline void i8255Power(struct I8255* ppi) { *ppi = (struct I8255) { .control = 0x9b }; }

// pins: what is on the port's lines from outside
static inline uint8_t i8255Read(const struct I8255* ppi, unsigned address, uint8_t pins) {
	if (address == 3) {
		return 0xff;      // (nothing drives the bus)
	}
	uint8_t const in = i8255Inputs(ppi, address);
	return (uint8_t) ((ppi->out[address] & ~in) | (pins & in));
}

static inline void i8255Write(struct I8255* ppi, unsigned address, uint8_t data) {
	if (address < 3) {
		ppi->out[address] = data;
	} else if (data & 0x80) {
		*ppi = (struct I8255) { .control = data };   // (setting the mode clears the outputs)
	} else {
		uint8_t const bit = (uint8_t) (1u << (data >> 1 & 7));
		ppi->out[2] = (uint8_t) (data & 1 ? ppi->out[2] | bit : ppi->out[2] & ~bit);
	}
}

static inline void i8255Loaded(struct I8255* ppi) { ppi->control |= 0x80; }

#endif
