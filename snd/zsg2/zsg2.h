/* Copyright (c) Olivier Galibert, R. Belmont, hap, superctr
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/sound/zsg2.cpp (BSD-3-Clause). */

// Zoom's ZSG-2: 48 voices of packed samples, each with a filter and a volume that glide, on four outputs. On Taito's Zoom sound boards the first two
// go to the effects' reverb and chorus, and the others are left and right.

#ifndef ARQULATORS_ZSG2_H
#define ARQULATORS_ZSG2_H

#include <stdint.h>

enum { ZSG2_VOICES = 48, ZSG2_CLOCKS = 768 };  // of its clocks to a sample
struct Zsg2Voice {
	uint32_t at, start, end, loop, page;        // in blocks of four bytes, which hold four samples
	uint32_t part, step;                        // how far it is in its block, in 65536ths, and what each sample adds
	int32_t before, filtered;                   // its two filters
	uint16_t registers[16];
	uint16_t status;                            // bit 15: it plays
	uint16_t volume, volumeTo, cutoff, cutoffFirst, cutoffTo;
	int16_t volumeStep, cutoffStep;
	int16_t samples[5];                         // the block's, after the last one of the block before
	uint8_t gain[4];
	uint8_t spare[2];
};
struct Zsg2 {                                   // part of a board's state
	struct Zsg2Voice voices[ZSG2_VOICES];
	uint16_t registers[32];
	uint32_t place;                             // in the ROM, for the program to read it
	uint32_t odd;                               // the glides move every other sample
};
struct Zsg2Rom {
	const uint8_t* data;
	uint32_t size;
};

void zsg2Power(struct Zsg2* z);
void zsg2Clock(struct Zsg2* z, const struct Zsg2Rom* rom, int32_t out[4]);  // one sample of each output, in 16 bits
// Its registers, 0 to 0x3FF, of 16 bits
void zsg2Write(struct Zsg2* z, unsigned n, uint16_t data);
uint16_t zsg2Read(const struct Zsg2* z, const struct Zsg2Rom* rom, unsigned n);
void zsg2Loaded(struct Zsg2* z);

#endif
