/* Copyright (c) Bryan McPhail, Alex W. Jackson
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 * Ported from MAME 0.289's devices/cpu/nec (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// The state of an NEC V25 or V35, 8086 family processors with their registers in RAM of their own and timers, ports, DMA and an
// interrupt controller on the chip: its instructions are nec.inc's.

#ifndef ARQULATORS_NEC_H
#define ARQULATORS_NEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { NEC_TIMERS = 4 };

struct Nec {               // no pointers: a save state is a copy of it
	int64_t clock;         // the clocks (the chip's own, before its divider) since the machine last took any away
	int64_t at[NEC_TIMERS], period[NEC_TIMERS];  // when each timer asks, INT64_MAX for never, and how long until it does again (0: not)
	uint16_t ram[128];     // eight banks of sixteen words, the registers of the bank in use among them
	uint16_t ip, before, again;   // before: where this instruction starts; again: where a repeated one goes on
	uint16_t repeat;       // a repeated instruction that isn't finished: its opcode, segment and kind; 0 for none
	uint32_t base;         // of its segment prefix
	int32_t carry, aux, over, sign, zero, parity;  // the flags as the results they come from
	uint8_t bank;
	uint8_t tf, ie, df, md, ibrk, f0, f1;          // the other flags
	uint8_t prefixed;      // a segment prefix counts
	uint8_t halted, hold;  // hold: no interrupt before the next instruction
	int8_t queue;          // the bytes fetched ahead
	uint8_t emptied;
	uint8_t nmi, intp[3], poll;  // lines
	uint32_t pending, enabled, macro, banked;      // interrupts by source
	uint8_t priority[5];   // of the timers, the DMA, the pins and the two serial channels
	uint8_t vector, inService;
	uint8_t registers[256];      // the special ones that only keep what is written to them
	uint16_t count[2], modulo[2], refresh;         // TM0 and TM1, MD0 and MD1, WTC
	uint8_t dmaMode[2];
	int8_t dma;            // the channel that is transferring, -1 for none
	uint8_t dmaLast;
	uint8_t ramOn, timeBase, divider;
	uint8_t spare[3];
	uint32_t internal;     // where the internal RAM and registers are
};

#endif
