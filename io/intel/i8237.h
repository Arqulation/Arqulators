/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_I8237_H
#define ARQULATORS_I8237_H

#include <stdbool.h>
#include <stdint.h>

// Intel's 8237A DMA controller. The machine asks i8237Next which channel has the bus, moves the byte itself and lets
// i8237Transfer count it. Memory-to-memory transfers and cascaded channels' masters aren't here.

enum I8237Kind { I8237_VERIFY, I8237_TO_MEMORY, I8237_FROM_MEMORY };

struct I8237Channel { uint16_t address, count, baseAddress, baseCount; };

struct I8237 {
	struct I8237Channel channels[4];
	uint8_t modes[4];     // bits 7-2 of each one's mode register
	uint8_t command;
	uint8_t lines;        // the DREQs, asserted
	uint8_t requests;     // the software's
	uint8_t mask;
	uint8_t ended;        // the channels that reached their terminal count since the status was read
	uint8_t second;       // the next register byte is the high one
	uint8_t lowest;       // the channel with the lowest priority
	uint8_t reserved;
};

void i8237Power(struct I8237* dma);
static inline void i8237Line(struct I8237* dma, unsigned channel, bool asked) {
	dma->lines = (uint8_t) ((dma->lines & ~(1u << channel)) | (unsigned) asked << channel);
}
// The channel to serve now, or -1
int i8237Next(const struct I8237* dma);
struct I8237Transfer { uint16_t address; uint8_t kind; bool last; };
struct I8237Transfer i8237Transfer(struct I8237* dma, unsigned channel);
uint8_t i8237Read(struct I8237* dma, unsigned address);
void i8237Write(struct I8237* dma, unsigned address, uint8_t data);
void i8237Loaded(struct I8237* dma);

#endif
