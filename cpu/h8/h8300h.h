/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/cpu/h8/h8.cpp, h83006.cpp, h8_intc.cpp, h8_port.cpp, h8_sci.cpp, h8_timer16.cpp, h8_watchdog.cpp, h83002.cpp, h8_adc.cpp (BSD-3-Clause). */

// Hitachi's H8/300H in two of its chips, each with its memory, interrupt controller, ports, 16-bit timers, two serial lines and watchdog:
//   H8/3007  4 KB, three timers. Its third serial line, other timers, converter, interrupt pins and DMA aren't here.
//   H8/3002  512 bytes, five timers, the converter and the interrupt pins. Its DMA, and its timers' buffers, aren't here.
// The board gives it its bus, and owns its state: h8Power says which of the two it is.

#ifndef ARQULATORS_H8300H_H
#define ARQULATORS_H8300H_H

#include <stdbool.h>
#include <stdint.h>

enum { H8_RAM = 0x1000, H8_TIMERS = 5, H8_SERIALS = 2 };
enum H8Kind { H8_3007, H8_3002, H8_3007_SMALL };  // (small: the H8/3007 in its modes with 20 address lines, its RAM and registers at the top of 1 MB)
enum H8Port { H8_P4, H8_P6, H8_P7, H8_P8, H8_P9, H8_PA, H8_PB, H8_PORTS };

struct H8Timer {
	int64_t counted, due;               // up to when it has counted, and when it asks next (0: it doesn't)
	uint32_t circle;                    // how far it counts
	uint16_t count, match[2];
	uint8_t control, asks, flags;       // bits: match A, match B, end
	bool on;
	uint8_t io;                         // TIOR: what each match does to its pin, or which of the pin's edges it takes the count at
	uint8_t level;                      // what its matches have put on their pins, a bit each
	uint8_t pin;                        // what comes in on those pins, a bit each
	uint8_t spare;
};
struct H8Serial {
	int64_t due;                        // its next clock, 16 of which are a bit; 0: it rests
	int32_t step;
	uint8_t mode, rate, control, status, seen, in, out;  // its registers; `seen`: the status that was read last
	uint8_t shiftIn, shiftOut, stateIn, stateOut, bitIn, bitOut, countIn, countOut, clocks;
	bool parityIn, parityOut, line;     // line: what comes in
	bool ticks;                         // its clocks come from outside, at the bus's rate
};
struct H8 {                         // part of a board's state
	int64_t clock;                      // since the power came
	int64_t due;                        // when a part of it does something next; 0: none will
	int64_t dogCounted;
	uint64_t asked;                     // the interrupts, a bit for each vector
	struct H8Timer timer[H8_TIMERS];
	struct H8Serial serial[H8_SERIALS];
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
	uint8_t direction[H8_PORTS], data[H8_PORTS];
	uint16_t shown[H8_PORTS];       // what the ports put out last
	uint8_t other[0x200];               // registers that only keep what is written: EE000-EE0FF, FFF00-FFFFF
	uint8_t ram[H8_RAM];                // from FFEF20 on, or the H8/3002's 512 bytes from FFFD10
	int64_t converted;                  // when the converter has its next value; 0: it rests
	uint16_t values[4], sample;
	uint8_t kind, timers;               // which chip, and how many timers it has
	uint8_t converter, trigger;         // ADCSR, ADCR
	uint8_t channel, firstChannel, lastChannel, turns;  // turns: it goes on by itself, from channel to channel
	bool triggerLine;
	uint8_t pins, latched, enabled, edges;  // the interrupt pins (1: asked), ISR, IER, ISCR
	uint8_t spare[7];
};
struct H8Bus {
	const uint8_t* rom;                 // from 0 on, a power of two long
	uint32_t romMask;
	uint8_t (*read)(uint32_t at);       // what isn't ROM or the chip's own
	void (*write)(uint32_t at, uint8_t data);
	uint8_t (*in)(enum H8Port port);
	void (*out)(enum H8Port port, uint8_t data);
	// The rest may be left out:
	bool written;                       // `rom` is RAM: what is written there goes to write() too
	void (*writeWord)(uint32_t at, uint16_t data);  // (left out, a word goes as two bytes, the upper one first)
	uint16_t (*analog)(unsigned channel);          // the converter's inputs, 10 bits
	void (*sent)(unsigned serial, bool level);     // a serial line's output, and the clock beside it
	void (*clocked)(unsigned serial, bool level);
	void (*timerOut)(unsigned timer, unsigned which, bool level);  // a timer's pin, A or B, as a match changes it
	uint32_t clockUp[H8_SERIALS], clockDown[H8_SERIALS];  // a clock from outside: this many of the chip's cycles for that many of its own
	// Given, the program's waiting loops are skipped, whole rounds only (h8Run): steady says whether what read() gives at an
	// address stays the same while the chip's clock goes on (and reading it changes nothing), until h8Run returns. The ports'
	// inputs are taken to be steady then too.
	bool (*steady)(uint32_t at);
};

void h8Power(struct H8* c, enum H8Kind kind);
void h8Loaded(struct H8* c, enum H8Kind kind);  // after a state is put back: what could lead out of it is put right
void h8Run(struct H8* c, const struct H8Bus* bus, int64_t until);  // `until` as clock counts
void h8Line(struct H8* c, unsigned serial, bool level);                 // a serial line's input, at `clock`
void h8Interrupt(struct H8* c, unsigned pin, bool on);                      // an interrupt pin, 0 to 7
void h8Trigger(struct H8* c, bool level);                                   // the pin that starts the converter as it falls
void h8TimerPin(struct H8* c, const struct H8Bus* bus, unsigned timer, unsigned which, bool level);  // a timer's pin, A or B, from outside, at `clock`

#endif
