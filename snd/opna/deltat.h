/* Copyright (c) Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After ymfm's model of it (ymfm_adpcm.cpp, BSD-3-Clause). */

// The channel of samples of any pitch inside Yamaha's YM2608 and Y8950, with a memory of its own that the processor reads and writes through it.

#ifndef ARQULATORS_DELTAT_H
#define ARQULATORS_DELTAT_H

#include <stdbool.h>
#include <stdint.h>

enum { DELTAT_ENDED = 1, DELTAT_READY = 2, DELTAT_PLAYS = 4 };  // its status, each chip has the bits elsewhere
struct DeltaT {            // part of its chip's state
	uint8_t registers[16];
	uint32_t place;        // of the next byte in its memory
	uint32_t waiting;      // the halves of bytes that it has fetched, the next one highest
	int32_t level, now, before, step;
	uint16_t position;     // between the last two levels
	uint8_t halves;        // how many of them wait
	uint8_t status;
	uint8_t spare[4];
};
struct DeltaTMemory {
	const uint8_t* read;
	uint8_t* write;        // NULL for a ROM
	uint32_t size;
};

void deltaTPower(struct DeltaT* d);
void deltaTStep(struct DeltaT* d, const struct DeltaTMemory* m);  // one of the chip's samples
int32_t deltaTLevel(const struct DeltaT* d);                      // 17 bits, by its volume
uint8_t deltaTRead(struct DeltaT* d, const struct DeltaTMemory* m, unsigned n);
void deltaTWrite(struct DeltaT* d, const struct DeltaTMemory* m, unsigned n, uint8_t data);
void deltaTLoaded(struct DeltaT* d);

#endif
