/* Copyright (c) Olivier Galibert, R. Belmont, hap
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's ymf271.cpp (BSD-3-Clause). */

// Yamaha's YMF271-F (OPX): 48 slots in 12 groups of four. A group's slots are the operators of one FM voice, of two, of a smaller one with a
// sample beside it, or play four samples. It puts out 44,100 samples a second for four outputs. Times are in its clocks (16.9344 MHz) from the
// frame's start. From arqCADE.

#ifndef ARQULATORS_YMF271_H
#define ARQULATORS_YMF271_H

#include <stdbool.h>
#include <stdint.h>

enum { YMF271_SAMPLE = 384, YMF271_SLOTS = 48, YMF271_GROUPS = 12 };  // clocks to a sample
struct Ymf271Bus {  // its own memory, of 8 MiB
	const uint8_t* data;
	uint32_t size;
	uint8_t (*read)(uint32_t address);              // or this instead
	void (*write)(uint32_t address, uint8_t data);  // for a board that writes to it through the chip; or NULL
	uint32_t open;                                  // the address lines that aren't connected: the memory is there again and again
};
struct Ymf271Slot {
	uint64_t place;               // in its wave of 1,024 steps or its sample, in 1/65536
	uint32_t start, loop, end;    // a sample's; the last two counted from its start
	int32_t volume;               // 0 to 255 (steps of 3/8 dB, 255 the loudest), in 1/65536
	int32_t steps[4];             // the volume's, by its state: worked out when the note begins
	int32_t back[2];              // the first operator's last two, to modulate itself with
	uint32_t wobble;              // where its LFO is: 32 bits to a turn
	uint16_t pitch;               // 12 bits, and the octave above them
	uint8_t regs[15];             // as they were written
	uint8_t kind;                 // of a sample: bits 0-1 its rate, bit 2 for 12 bits instead of 8
	uint8_t state, active;
	uint8_t spare[4];
};
struct Ymf271 {                   // part of a machine's state
	struct Ymf271Slot slot[YMF271_SLOTS];
	int64_t at, now;              // how far it has run, and the time it was brought to
	int64_t ends[2];              // when its timers run out, INT64_MAX for never
	uint32_t address;             // where its processor is in the memory
	uint16_t periods[2];
	uint16_t ended;               // which samples have come to their end, a bit for each fourth slot
	uint8_t status, asks, enable; // the timers' (bits 0 and 1): run out, asking for an interrupt; and what was written last to start them
	uint8_t reads, latch;         // the memory is read, not written; the byte read ahead
	uint8_t groups[YMF271_GROUPS];
	uint8_t ports[16];
	uint8_t spare[5];
};

void ymf271Power(struct Ymf271* y);
void ymf271Reset(struct Ymf271* y);
// Brings it to a time, or as far as `most` samples go: how many it put into out, each of its four outputs (a quarter of a value is as loud as MAME has
// it). Called until it gives 0, it is there.
unsigned ymf271To(struct Ymf271* y, const struct Ymf271Bus* bus, int64_t clock, int32_t (*out)[4], unsigned most);
void ymf271Write(struct Ymf271* y, const struct Ymf271Bus* bus, unsigned port, uint8_t data);  // after ymf271To, as the next two
uint8_t ymf271Read(struct Ymf271* y, const struct Ymf271Bus* bus, unsigned port);
static inline bool ymf271Irq(const struct Ymf271* y) {
	return y->asks;
}
static inline int64_t ymf271Next(const struct Ymf271* y) {  // when a timer runs out next, INT64_MAX for never
	return y->ends[0] < y->ends[1] ? y->ends[0] : y->ends[1];
}
void ymf271Frame(struct Ymf271* y, int64_t cycles);  // its times count from this much later
void ymf271Loaded(struct Ymf271* y);

#endif
