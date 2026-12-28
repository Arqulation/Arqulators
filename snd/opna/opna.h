/* Copyright (c) Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * Its status and interrupts, drums and samples are after ymfm's model of it (ymfm_opn.cpp and ymfm_adpcm.cpp, BSD-3-Clause). */

// Yamaha's YM2608 without its PSG, which is General Instrument's and the machine's to run (snd/ay8910): six FM channels and two timers of the OPN
// family, six drums out of a ROM of its own, and a channel of samples of any pitch out of the machine's memory. From arqCADE.

#ifndef ARQULATORS_OPNA_H
#define ARQULATORS_OPNA_H

#include "deltat.h"
#include "opn.h"

#include <stdbool.h>
#include <stdint.h>

enum { OPNA_DRUMS = 0x2000 };
struct OpnaMemory {
	const uint8_t* drums;        // its own ROM, or NULL
	struct DeltaTMemory samples;
};
struct Opna {                  // part of a machine's state
	struct Opn fm;
	struct DeltaT samples;
	struct {
		uint32_t place;
		int32_t level, step;
		uint8_t playing, nibble, byte, spare;
	} drums[6];
	uint8_t drumRegister[16];
	uint16_t address;
	uint8_t divider;             // how its clock is divided for the FM and the PSG: 0 by 6 and 4, as after a reset, 1 by 3 and 2, 2 by 2 and 1
	uint8_t asks, hides;         // which of its flags ask for an interrupt, and whether all six FM channels play (bit 7); those that never show
	uint8_t half;                // the last two drums don't step with this envelope
	uint8_t spare[2];
};

void opnaPower(struct Opna* y);
// One sample, left and right in 16 bits: every 144 of its clocks, or that by divider + 1.
void opnaClock(struct Opna* y, const struct OpnaMemory* m, int32_t out[2]);
// Its four ports. False for a byte that's for the PSG's register y->address, which the machine writes. (After each byte it's busy for 192 clocks, or
// that by divider + 1, which is the machine's to count.)
bool opnaWrite(struct Opna* y, const struct OpnaMemory* m, unsigned port, uint8_t data);
// -1 for the PSG's register y->address. Bit 7 of ports 0 and 2, busy, is 0 here.
int opnaRead(struct Opna* y, const struct OpnaMemory* m, unsigned port);
bool opnaIrq(const struct Opna* y);
void opnaLoaded(struct Opna* y);

#endif
