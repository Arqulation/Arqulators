/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Oki's MSM6242: a clock whose digits are registers of four bits (its data sheet). A year is counted up to 99, and
// every fourth has a day more.

#ifndef ARQULATORS_MSM6242_H
#define ARQULATORS_MSM6242_H

#include <stdbool.h>
#include <stdint.h>

enum { MSM6242_DIGITS = 13, MSM6242_CONTROLS = 3 };
struct Msm6242 {
	uint32_t part;                       // of a second, in the unit its owner counts in
	uint8_t digits[MSM6242_DIGITS];      // from the seconds up to the years, two of each, hours up to 23; and the weekday
	uint8_t control[MSM6242_CONTROLS];   // registers D, E and F
	uint8_t late;                        // a second went by while the program held the digits
	uint8_t asks;                        // it is to raise its flag at times
	uint8_t spare[2];
};

void msm6242Power(struct Msm6242* c, int64_t secondsSince2000);
void msm6242Loaded(struct Msm6242* c);
void msm6242Run(struct Msm6242* c, uint32_t passed, uint32_t second);  // second: a second in the owner's unit
uint8_t msm6242Read(const struct Msm6242* c, unsigned n);
void msm6242Write(struct Msm6242* c, unsigned n, uint8_t data);
static inline bool msm6242Irq(const struct Msm6242* c) {
	return c->control[0] & 4;
}

#endif
