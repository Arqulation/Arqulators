/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The MSM6242: that it counts as a calendar does, and is held, set and read as its data sheet has it.
#include "msm6242.h"

#include <stdio.h>

static int checks, failures;

static void check(const char* what, long long got, long long want) {
	checks++;
	if (got != want) {
		printf("%s: %lld, not %lld\n", what, got, want);
		failures++;
	}
}

enum { SECOND = 1000 };
static struct Msm6242 c;

// Years to seconds, two decimal digits of each
static long long now(void) {
	long long all = 0;
	for (int i = 11; i >= 0; i--) {
		all = all * 10 + msm6242Read(&c, (unsigned) i);
	}
	return all;
}

static void run(int seconds) {
	for (int i = 0; i < seconds; i++) {
		msm6242Run(&c, SECOND, SECOND);
	}
}

int main(void) {
	msm6242Power(&c, 0);
	check("2000", now(), 101000000);
	check("a Saturday", msm6242Read(&c, 12), 6);
	msm6242Power(&c, INT64_C(9854) * 86400 + 86399);
	check("the last second of 2026-12-24", now(), 261224235959);
	check("a Thursday", msm6242Read(&c, 12), 4);
	run(1);
	check("and the next", now(), 261225000000);
	check("a Friday", msm6242Read(&c, 12), 5);
	msm6242Power(&c, INT64_C(58) * 86400 + 86399);
	run(1);
	check("a leap day", now(), 229000000);
	msm6242Power(&c, INT64_C(366) * 86400 - 1);
	run(1);
	check("a new year", now(), 10101000000);

	// Held, it goes on by the one second it missed
	msm6242Write(&c, 13, 1);
	run(1);
	check("held", now(), 10101000000);
	msm6242Write(&c, 13, 0);
	check("let go", now(), 10101000001);

	// Stopped and set
	msm6242Write(&c, 15, 4 | 2);
	run(5);
	check("stopped", now(), 10101000001);
	static const uint8_t date[12] = { 8, 5, 9, 5, 3, 2, 1, 3, 2, 1, 9, 9 };
	for (unsigned i = 0; i < 12; i++) {
		msm6242Write(&c, i, date[i]);
	}
	msm6242Write(&c, 15, 4);
	check("set", now(), 991231235958);
	run(2);
	check("the century", now(), 101000000);

	// Twelve hours, which only a reset changes
	msm6242Power(&c, 13 * 3600);
	msm6242Write(&c, 15, 0);
	check("still 24 hours", msm6242Read(&c, 5) * 10 + msm6242Read(&c, 4), 13);
	msm6242Write(&c, 15, 1);
	msm6242Write(&c, 15, 0);
	check("one in the afternoon", msm6242Read(&c, 5) << 4 | msm6242Read(&c, 4), 0x41);

	// To the nearest minute
	msm6242Power(&c, 89);
	msm6242Write(&c, 13, 8);
	check("30 seconds adjusted, down", now(), 101000100);
	msm6242Power(&c, 90);
	msm6242Write(&c, 13, 8);
	check("and up", now(), 101000200);
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
