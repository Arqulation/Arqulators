/* Copyright (c) Olivier Galibert, R. Belmont, hap
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/cpu/mn10200/mn10200.cpp (BSD-3-Clause). */

// Panasonic's MN10200 (the MN1020012A and MN1020819), a 24-bit processor, with its interrupts, 8-bit timers and ports: its state. Its instructions
// are in mn10200.inc, which each board includes with its bus defined. Its DMA, serial lines, converter and 16-bit timers aren't here.

#ifndef ARQULATORS_MN10200_H
#define ARQULATORS_MN10200_H

#include <stdbool.h>
#include <stdint.h>

enum { MN10200_TIMERS = 10, MN10200_GROUPS = 11 };
struct Mn10200Timer {
	uint8_t mode, base, count;
};
struct Mn10200 {                       // part of a board's state
	int64_t clock;                     // in its cycles, each two of the clock's
	int64_t due[MN10200_TIMERS], next;  // when each timer ends, and the first of them; INT64_MAX: never
	uint32_t pc, d[4], a[4];
	uint16_t psw, mdr;
	struct Mn10200Timer timers[MN10200_TIMERS], prescalers[2];
	uint8_t asked[MN10200_GROUPS], allowed[MN10200_GROUPS];  // each group's interrupts, and its level and which may ask
	uint8_t nmi, group;                // what a wrong instruction asks for, and the group that is served
	uint8_t edges, edgesHigh, pins;    // how the four pins ask, and what's on them
	uint8_t out[4], direction[4];      // the ports
	uint8_t other[0x400];              // registers that only keep what is written: 0xFC00 to 0xFFFF
	bool check;                        // whether an interrupt may be taken has changed
};

#endif
