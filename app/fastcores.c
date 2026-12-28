/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// The app on the fast cores of a CPU with fast and slow ones. Linux's scheduler puts a thread that's busy
// only part of each frame on a slow core, where a frame's work takes several times as long and can miss
// the screen's refresh: on a handheld with three slow, four fast and one fastest core, the screen held
// a picture for an extra refresh 130 times in 30 seconds, and 80 times with the app on the fast five.
// Threads started later (the core's, the driver's) inherit it.

#define _GNU_SOURCE
#include "frontend.h"

#if defined(__linux__)
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>

// How fast a core is, by the kernel's own measure (work done, not only clock) or else its highest clock:
// 0 past the last core.
static long coreSpeed(const char* from, int core) {
	char path[96];
	snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/%s", core, from);
	FILE* f = fopen(path, "r");
	long speed = 0;
	if (f) {
		if (fscanf(f, "%ld", &speed) != 1 || speed < 0) {
			speed = 0;
		}
		fclose(f);
	}
	return speed;
}

void fastCoresUse(void) {
	if (getenv("ARQ_ANY_CORE")) {
		return;
	}
	enum { MOST = 64 };
	long speed[MOST];
	long top = 0;
	int count = 0;
	const char* const from = coreSpeed("cpu_capacity", 0) ? "cpu_capacity" : "cpufreq/cpuinfo_max_freq";
	for (; count < MOST && (speed[count] = coreSpeed(from, count)); ++count) {
		top = speed[count] > top ? speed[count] : top;
	}
	// The cores with at least half the fastest's speed, if some have less: all alike, nothing to
	// choose. One core is often a little faster than the other fast ones, and isn't to be left alone.
	cpu_set_t set;
	CPU_ZERO(&set);
	int chosen = 0;
	for (int i = 0; i < count; ++i) {
		if (speed[i] * 2 >= top) {
			CPU_SET(i, &set);
			++chosen;
		}
	}
	if (chosen && chosen < count) {
		sched_setaffinity(0, sizeof(set), &set);
	}
}
#else
void fastCoresUse(void) {
}
#endif
