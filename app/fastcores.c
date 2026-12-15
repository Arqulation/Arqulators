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

void fastCoresUse(void) {
	if (getenv("ARQ_ANY_CORE")) {
		return;
	}
	enum { MOST = 64 };
	long fastest[MOST];
	long top = 0;
	int count = 0;
	for (; count < MOST; ++count) {
		char path[96];
		snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", count);
		FILE* f = fopen(path, "r");
		if (!f) {
			break;
		}
		if (fscanf(f, "%ld", &fastest[count]) != 1) {
			fastest[count] = 0;
		}
		fclose(f);
		top = fastest[count] > top ? fastest[count] : top;
	}
	// The cores within a tenth of the fastest's clock, if some aren't: all alike, nothing to choose.
	cpu_set_t set;
	CPU_ZERO(&set);
	int chosen = 0;
	for (int i = 0; i < count; ++i) {
		if (top && fastest[i] * 10 >= top * 9) {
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
