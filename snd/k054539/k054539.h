/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/sound/k054539.cpp (BSD-3-Clause). */

// Konami's 054539: eight voices that play samples of 8 or 16 bits or packed ones of 4 bits, forwards or backwards, each with a volume, a place
// between left and right and a share of an echo, for which the chip has RAM beside its ROM. A timer gives the sound processor its time.
// It puts out 48,000 pairs of samples a second at its usual clock of 18.432 MHz. Times are in the chip's clocks from the frame's start. From arqCADE.

#ifndef ARQULATORS_K054539_H
#define ARQULATORS_K054539_H

#include <stdbool.h>
#include <stdint.h>

enum { K054539_CLOCKS = 384, K054539_VOICES = 8, K054539_REGISTERS = 0x230, K054539_RAM = 0x8000 };

struct K054539 {              // part of a machine's state
	int64_t at;               // how far it has run
	int64_t fires;            // when its timer does next, if it was ever set
	uint32_t period, rest;    // that timer's, in fractions of a clock; 0 for never
	struct K054539Voice {
		uint32_t position;
		int32_t part;         // of the way to the next sample, in 1/65536
		int16_t before, now;
	} voices[K054539_VOICES];
	uint8_t registers[K054539_REGISTERS];
	uint8_t starts[K054539_VOICES][3];  // where voices are to begin once they are told to
	uint8_t pin;              // the timer's
	uint8_t bank;             // for reading and writing the memories
	uint16_t echoAt;
	uint32_t pointer;
	int16_t ram[K054539_RAM / 2];
};
struct K054539Wiring {
	const uint8_t* rom;       // (or RAM, where a board has that in its place)
	uint32_t size, mask;
	bool mameLike;            // the echo's delay counted as MAME does, to compare with it
	float gain[K054539_VOICES];
};

void k054539Rom(struct K054539Wiring* w, const uint8_t* rom, uint32_t size);  // its ROM, and all voices as loud as they are
void k054539Power(struct K054539* k);
// Brings it to a time, or as far as `most` samples go: how many it put into out, left and right, 32768 for a full scale. Called until it gives 0, it is there.
unsigned k054539To(struct K054539* k, const struct K054539Wiring* w, int64_t clock, int32_t (*out)[2], unsigned most);
void k054539Write(struct K054539* k, int64_t clock, unsigned n, uint8_t data);  // after k054539To, as the next
uint8_t k054539Read(struct K054539* k, const struct K054539Wiring* w, unsigned n);
int64_t k054539Next(const struct K054539* k);    // when its timer's pin may next change, INT64_MAX for never
bool k054539Timer(struct K054539* k, int64_t clock);  // the timer up to then: whether the pin has risen
void k054539Input(const struct K054539* k, float* left, float* right);  // how it places what comes in from outside
void k054539Frame(struct K054539* k, int64_t clocks);
void k054539Loaded(struct K054539* k);

#endif
