/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_CABLE_H
#define ARQULATORS_CABLE_H

#include <stdbool.h>
#include <stdint.h>

// What a console's link port is plugged into: another console's, by a cable (or an infrared beam), or
// nothing (NULL). The libretro core gives it to the console: libretro/linkmode.h makes one for Link Mode
// Together and one for Separate (docs/LINK.md). Times are the console's link ticks since it started,
// which both consoles count alike (a bit's time, CPU states, clocks): the console chooses.
//
// What a console puts on the cable reaches the other at a tick it names (when the last bit is in), never
// sooner than the lookahead after it was sent; so a console can run on alone as long as the other has
// got far enough that nothing more can reach it before then.
enum ArqCableKind {
	ARQ_CABLE_BYTE,  // a byte that came in whole on the other's receive line (extra: its bit rate setting)
	ARQ_CABLE_LINE,  // a line's new level, or several lines' levels as bits
	ARQ_CABLE_OWN,   // the console's own kinds from here
};

struct ArqCableEvent {
	uint64_t arrive;
	uint8_t kind, value, extra;
};

struct ArqCable {
	void* context;
	// The other console's ticks that a byte or level takes at the least, from being sent to arriving
	uint64_t (*lookahead)(void* context);
	// Something this console put on the cable at a tick, arriving at the other's event.arrive
	void (*send)(void* context, uint64_t tick, const struct ArqCableEvent* event);
	// The next thing that arrived by the tick, if any, in order. Listening, it waits until the other has
	// got far enough to know; not listening (the port off), it gives only what's already come, which
	// the console drops.
	bool (*receive)(void* context, uint64_t tick, bool listening, struct ArqCableEvent* event);
	// How far this console has got, given now and then (each tick it counts)
	void (*progress)(void* context, uint64_t tick);
	// NULL, or for a console that can go back (Exact at even intervals, libretro/linkmode.h): given at each
	// interval's end. True: go back to how it was at the interval's start and run it again, which now
	// takes what the other sent in it at the tick it arrives; false: go on.
	bool (*again)(void* context, uint64_t tick);
};

#endif
