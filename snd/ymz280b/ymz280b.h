/* Copyright (c) Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/sound/ymz280b.cpp (BSD-3-Clause). */

// Yamaha's YMZ280B: eight voices that play samples of 4 bits (ADPCM), 8 or 16 from a memory of up to 16 MB, once or in a loop. Each has
// its pitch, its volume and its place from left to right. It puts out 88,200 pairs of samples a second at its usual clock of 16.9344 MHz,
// and goes from one sample of a voice to the next in a straight line. Times are in its clocks from the frame's start. From arqCADE.

#ifndef ARQULATORS_YMZ280B_H
#define ARQULATORS_YMZ280B_H

#include <stdbool.h>
#include <stdint.h>

enum { YMZ280B_SAMPLE = 192 };         // clocks to a sample
// What its samples are to be multiplied by for the level at which it is as loud as MAME has it: a voice at its loudest, in the middle, is half of a full scale on each side
#define YMZ280B_GAIN (1.0 / 256)
struct Ymz280bRom {
	const uint8_t* data;
	uint32_t size;
	uint8_t* ram;                      // the same memory where the program can write to it, or NULL
};
struct Ymz280bVoice {
	uint32_t start, stop, loopStart, loopEnd, place;  // in half bytes
	int32_t signal, step;              // the ADPCM decoder's level and step size
	int32_t loopSignal, loopStep;      // and what they were where the loop starts
	int32_t before, now;               // the two samples that the output is between
	uint16_t part;                     // how far it is from the one to the other, of 512; 512 for a voice that is silent
	uint16_t pitch;                    // what is added to that for each sample put out, less one
	uint8_t mode;                      // the samples' kind: 1 for 4 bits, 2 for 8, 3 for 16
	uint8_t keyed, loops, playing;
	uint8_t fades;                     // it has come to its end, and its level goes to 0
	uint8_t looped;                    // it has been through its loop
	uint8_t level, pan;
};
struct Ymz280b {                       // part of a machine's state
	struct Ymz280bVoice voice[8];
	int64_t at;                        // how far it has run
	uint32_t shares[4];                // where in the ROM each 4 MiB of its memory begin: in order, unless a board has banks and says so
	uint32_t memoryAt;                 // where the program reads or writes the samples' memory
	uint8_t memoryPart[2];             // the upper bytes of the next such place
	uint8_t memoryByte;                // the byte read ahead
	uint8_t address, status, mask;     // the register it is at; which voices came to their ends; and which of those ask for an interrupt
	uint8_t control;                   // the last register: keys on, the samples' memory, interrupts
	uint8_t spare[5];
};

void ymz280bPower(struct Ymz280b* y);
// Brings it to a time, or as far as `most` samples go: how many it put into out, left and right. Called until it gives 0, it is there.
unsigned ymz280bTo(struct Ymz280b* y, const struct Ymz280bRom* rom, int64_t clock, int32_t (*out)[2], unsigned most);
void ymz280bWrite(struct Ymz280b* y, const struct Ymz280bRom* rom, unsigned port, uint8_t data);  // after ymz280bTo, as the one below
uint8_t ymz280bRead(struct Ymz280b* y, const struct Ymz280bRom* rom, unsigned port);
static inline bool ymz280bIrq(const struct Ymz280b* y) {
	return (y->control & 0x10) && (y->status & y->mask);
}
// The first time that a voice can come to its end and ask for an interrupt, or an earlier one; INT64_MAX for none
int64_t ymz280bNext(const struct Ymz280b* y);
static inline void ymz280bFrame(struct Ymz280b* y, int64_t cycles) {
	y->at -= cycles;
}
void ymz280bLoaded(struct Ymz280b* y);

#endif
