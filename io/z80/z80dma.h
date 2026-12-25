/* Copyright (c) Couriersud
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/machine/z80dma.cpp (BSD-3-Clause) and Zilog's data sheet. */

// Zilog's Z80 DMA, which moves a block of bytes while the processor stands still. All of a block is moved at once here, and the board holds the
// processor for as long as that took. Its searches and interrupts, which no board here uses, are left out.

#ifndef ARQCADE_Z80DMA_H
#define ARQCADE_Z80DMA_H

#include <stdbool.h>
#include <stdint.h>

enum { Z80DMA_GROUPS = 7, Z80DMA_GROUP = 6 };
struct Z80Dma {           // part of a board's state
	uint8_t registers[Z80DMA_GROUPS * Z80DMA_GROUP];  // each of the seven, with those that follow it
	uint8_t follow[8];    // which are to be written next
	uint8_t follows, followed;
	uint8_t status, enabled, ready, forced;
	uint8_t reading;      // which of the seven bytes that it can be asked for is next
	uint8_t spare;
	uint16_t a, b;        // where both sides are
	uint16_t length, moved;
};
struct Z80DmaWiring {
	uint8_t (*read)(uint16_t address);               // memory
	void (*write)(uint16_t address, uint8_t data);
	uint8_t (*in)(uint16_t port);                    // may be NULL, where nothing is moved to or from a port
	void (*out)(uint16_t port, uint8_t data);
};

void z80DmaPower(struct Z80Dma* d);
uint8_t z80DmaRead(struct Z80Dma* d);
// These give how long the block took that they set off, in cycles, or 0
unsigned z80DmaWrite(struct Z80Dma* d, const struct Z80DmaWiring* w, uint8_t data);
unsigned z80DmaReady(struct Z80Dma* d, const struct Z80DmaWiring* w, bool ready);
void z80DmaLoaded(struct Z80Dma* d);

#endif
