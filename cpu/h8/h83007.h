/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/cpu/h8/h8.cpp, h83006.cpp, h8_intc.cpp, h8_port.cpp, h8_sci.cpp, h8_timer16.cpp, h8_watchdog.cpp (BSD-3-Clause). */

// Hitachi's H8/3007: an H8/300H with 4 KB of memory, an interrupt controller, six ports, three 16-bit timers, two of its three serial lines (as they are
// with its own clock and without one beside the data) and its watchdog. Its other timers, its converter and its DMA aren't here.

#ifndef ARQCADE_H83007_H
#define ARQCADE_H83007_H

#include <stdbool.h>
#include <stdint.h>

enum { H83007_RAM = 0x1000, H83007_TIMERS = 3, H83007_SERIALS = 2 };
enum H83007Port { H83007_P4, H83007_P6, H83007_P7, H83007_P8, H83007_P9, H83007_PA, H83007_PB, H83007_PORTS };

struct H83007Timer {
	int64_t counted, due;               // up to when it has counted, and when it asks next (0: it doesn't)
	uint32_t circle;                    // how far it counts
	uint16_t count, match[2];
	uint8_t control, asks, flags;       // bits: match A, match B, end
	bool on;
	uint8_t spare[4];
};
struct H83007Serial {
	int64_t due;                        // its next clock, 16 of which are a bit; 0: it rests
	int32_t step;
	uint8_t mode, rate, control, status, seen, in, out;  // its registers; `seen`: the status that was read last
	uint8_t shiftIn, shiftOut, stateIn, stateOut, bitIn, bitOut, countIn, countOut, clocks;
	bool parityIn, parityOut, line;     // line: what comes in
	uint8_t spare[1];
};
struct H83007 {                         // part of a board's state
	int64_t clock;                      // since the power came
	int64_t due;                        // when a part of it does something next; 0: none will
	int64_t dogCounted;
	uint64_t asked;                     // the interrupts, a bit for each vector
	struct H83007Timer timer[H83007_TIMERS];
	struct H83007Serial serial[H83007_SERIALS];
	uint32_t PC, NPC, TMP1, TMP2;
	uint32_t IR[5], PIR;
	uint16_t R[16];
	uint16_t priority;
	uint8_t CCR, EXR;
	uint8_t irq_vector, taken_irq_vector;  // the one that would be taken, and the one that is
	uint8_t next;                       // what comes after this instruction: another one, an interrupt, the start
	bool asleep;
	uint8_t system, started;            // SYSCR, TSTR
	uint8_t dog, dogCount;
	uint8_t direction[H83007_PORTS], data[H83007_PORTS];
	uint16_t shown[H83007_PORTS];       // what the ports put out last
	uint8_t other[0x200];               // registers that only keep what is written: EE000-EE0FF, FFF00-FFFFF
	uint8_t ram[H83007_RAM];            // from FEF20 on
	uint8_t spare[4];
};
struct H83007Bus {
	const uint8_t* rom;                 // from 0 on, a power of two long
	uint32_t romMask;
	uint8_t (*read)(uint32_t at);       // what isn't ROM or the chip's own
	void (*write)(uint32_t at, uint8_t data);
	uint8_t (*in)(enum H83007Port port);
	void (*out)(enum H83007Port port, uint8_t data);
};

void h83007Power(struct H83007* c);
void h83007Run(struct H83007* c, const struct H83007Bus* bus, int64_t until);  // `until` as clock counts
void h83007Line(struct H83007* c, unsigned serial, bool level);                 // a serial line's input, at `clock`

#endif
