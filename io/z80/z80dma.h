/* Copyright (c) Couriersud
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/machine/z80dma.cpp (BSD-3-Clause) and Zilog's data sheet. */

// Zilog's Z80 DMA, which moves a block of bytes while the processor stands still. A machine takes one of two ways:
//   a block at once: z80DmaWrite and z80DmaReady move all of it, and the machine holds the processor for as long as that took. There are no
//     searches or interrupts this way.
//   byByte: nothing moves until z80DmaStep, which moves or searches one byte. A floppy controller feeds it so.

#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { Z80DMA_GROUPS = 7, Z80DMA_GROUP = 6 };
struct Z80Dma {           // part of a board's state
	uint8_t registers[Z80DMA_GROUPS * Z80DMA_GROUP];  // each of the seven, with those that follow it
	uint8_t follow[8];    // which are to be written next
	uint8_t follows, followed;
	uint8_t status, enabled, ready, forced;
	uint8_t reading;      // which of the seven bytes that it can be asked for is next
	uint8_t behind;       // byByte: the address written to, read back, is still the last byte's
	uint16_t a, b;        // where both sides go on
	uint16_t length, moved;
	uint8_t interrupts;   // it may ask for them (byByte only, as are the rest)
	uint8_t asks, served, cause;  // cause: 1 a byte it searched for, 2 the end of a block, 3 both
};
struct Z80DmaWiring {
	uint8_t (*read)(uint16_t address);               // memory
	void (*write)(uint16_t address, uint8_t data);
	uint8_t (*in)(uint16_t port);                    // may be NULL, where nothing is moved to or from a port
	void (*out)(uint16_t port, uint8_t data);
	bool byByte;
	bool fourCycles;                                 // an access whose length no program set takes four cycles, as MAME has it, not three for memory
};

void z80DmaPower(struct Z80Dma* d);
uint8_t z80DmaRead(struct Z80Dma* d);
// These give how long the block took that they set off, in cycles, or 0
unsigned z80DmaWrite(struct Z80Dma* d, const struct Z80DmaWiring* w, uint8_t data);
unsigned z80DmaReady(struct Z80Dma* d, const struct Z80DmaWiring* w, bool ready);
// byByte: one byte, when it's enabled and what feeds it is ready. How long that took, or 0 when there was nothing to do.
unsigned z80DmaStep(struct Z80Dma* d, const struct Z80DmaWiring* w);
bool z80DmaLetsGo(const struct Z80Dma* d);           // the processor goes on between its bytes
int z80DmaAsks(const struct Z80Dma* d);              // the vector for the Z80 while it asks for an interrupt, or -1
void z80DmaTaken(struct Z80Dma* d);                  // it is taken
void z80DmaReturned(struct Z80Dma* d);               // RETI
void z80DmaLoaded(struct Z80Dma* d);
