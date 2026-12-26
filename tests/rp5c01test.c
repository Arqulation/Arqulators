/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Ricoh's RP5C01 (io/rp5c01): its seconds carried up to the year, its two ways to count hours, its blocks

#include "rp5c01.h"

#include <stdio.h>

static int checks, failures;

static void check(const char* what, int got, int want) {
	checks++;
	if (got != want) {
		failures++;
		printf("%s: %d, not %d\n", what, got, want);
	}
}

static struct Rp5c01 c;

static int two(int at) { return c.block[0][at + 1] * 10 + c.block[0][at]; }

static uint8_t get(int address) {
	c.address = (uint8_t) address;
	return rp5c01Read(&c) & 15;
}

static void put(int address, int v) {
	c.address = (uint8_t) address;
	rp5c01Write(&c, (uint8_t) v);
}

int main(void) {
	enum { SECOND = 1000 };
	rp5c01Set(&c, 1900, 2026, 12, 31, 4, 23, 59, 59);
	c.left = SECOND;
	check("the year from 1900", two(11), 26);
	rp5c01Run(&c, SECOND - 1, SECOND);
	check("not yet", two(0), 59);
	rp5c01Run(&c, 1, SECOND);
	check("the second", two(0), 0);
	check("the hour", two(4), 0);
	check("the day", two(7), 1);
	check("the month", two(9), 1);
	check("the year", two(11), 27);
	check("the weekday", get(6), 5);
	rp5c01Set(&c, 1980, 2028, 2, 28, 1, 23, 59, 59);
	check("the year from 1980", two(11), 48);
	rp5c01Second(&c);
	check("a leap year's day", two(7), 29);
	put(13, 9);
	check("the mode", get(13), 9);
	check("24 hours", get(10), 1);
	put(10, 0);
	put(13, 8);
	put(4, 1), put(5, 3), put(2, 9), put(3, 5), put(0, 9), put(1, 5);
	rp5c01Second(&c);
	check("midnight in 12 hours", get(5) << 4 | get(4), 0);
	put(13, 0);
	rp5c01Run(&c, 5 * SECOND, SECOND);
	check("stopped", two(0), 0);
	put(13, 10);
	put(3, 12);
	check("its memory", get(3), 12);
	put(13, 8);
	check("isn't the time", get(3), 0);
	c.mode = 0xFF, c.block[0][1] = 0xFF, c.left = -5;
	rp5c01Loaded(&c, SECOND);
	check("a wrong state's digit", c.block[0][1], 7);
	check("and its part of a second", c.left, SECOND);
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
