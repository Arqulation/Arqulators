/* Copyright (c) Aaron Giles
 * Copyright (c) Rupert Carmichael
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * Its channels of samples are after ymfm's model of them (Aaron Giles, BSD-3-Clause) as Geolith's C port has it (Rupert Carmichael, BSD-3-Clause). */

// Yamaha's YM2610 (OPNB) and YM2610B without their PSG, which is General Instrument's and the machine's to run (snd/ay8910): four FM channels, or six
// in a YM2610B, and two timers of the OPN family, six channels of samples at one pitch (A) and one of any pitch (B), out of ROM. From arqCADE.

#ifndef ARQULATORS_OPNB_H
#define ARQULATORS_OPNB_H

#include "opn.h"

#include <stdbool.h>
#include <stdint.h>

enum { OPNB_CLOCKS = 144, OPNB_BUSY = 192 };  // of its clocks: to each sample, and that it's busy for after a byte (the machine's to count)
struct OpnbRom {               // what it plays samples from
	const uint8_t *a, *b;
	uint32_t aSize, bSize;
};
struct Opnb {                  // part of a machine's state
	struct Opn fm;
	struct {
		uint32_t place;
		int32_t level, step;
		uint8_t playing, nibble, byte, spare;
	} a[6];
	struct {
		uint32_t place;
		int32_t level, before, step;
		uint16_t position;
		uint8_t playing, ended, nibble, byte, spare[2];
	} b;
	uint8_t aRegister[0x30], bRegister[0x10];
	uint16_t address;
	uint8_t ends, endMask;     // which channels of samples have come to their ends
	uint8_t six;               // it is a YM2610B
	uint8_t spare[3];
};

void opnbPower(struct Opnb* y, bool six);  // six: a YM2610B
// One sample, left and right in 16 bits
void opnbClock(struct Opnb* y, const struct OpnbRom* rom, int32_t out[2]);
// Its four ports. False for a byte that's for the PSG's register y->address, which the machine writes.
bool opnbWrite(struct Opnb* y, unsigned port, uint8_t data);
// -1 for the PSG's register y->address. Bit 7 of port 0, busy, is 0 here.
int opnbRead(const struct Opnb* y, unsigned port);
bool opnbIrq(const struct Opnb* y);
void opnbLoaded(struct Opnb* y);

#endif
