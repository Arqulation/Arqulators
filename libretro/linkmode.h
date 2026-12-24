/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_LIBRETRO_LINKMODE_H
#define ARQULATORS_LIBRETRO_LINKMODE_H

#include "libretro.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cable.h"

// The cable between two consoles (common/cable.h) for Link Mode, the two ways arqGBA's has
// (docs/LINK.md):
//
// Together: both consoles on every device, the second another copy of the core (libretro/pair.h), each
// running its frame on a thread of its own at the same time. What one sends reaches the other at the tick
// it names, the same every time, so run-ahead, states and RetroArch's netplay work.
//
// Separate: one console on each device, joined through RetroArch's netplay packets, with Standard or
// Exact timing.
//
// Each copy of the core has its own end: these work on the copy they're called in.

// ---- Together ----

// What the two copies share: the first makes it (arqPairStart does) and gives it to both
struct ArqCableShared;
struct ArqCableShared* arqCableSharedNew(uint64_t lookahead);
void arqCableSharedFree(struct ArqCableShared* shared);
// Nothing on the cable, both consoles at their start (after a reset)
void arqCableSharedReset(struct ArqCableShared* shared);
// This copy's end of it, side 0 for the first and 1 for the second; NULL lets go of it
const struct ArqCable* arqCableTogether(struct ArqCableShared* shared, unsigned side);
// What's on the cable, for a state: always the same size
size_t arqCableSharedStateSize(void);
void arqCableSharedSave(struct ArqCableShared* shared, uint8_t* data);
void arqCableSharedLoad(struct ArqCableShared* shared, const uint8_t* data);

// ---- Separate ----

// The cable through RetroArch's netplay (the host and the first player to join), or none. The protocol
// names the core's link and its version; the timing is added to it, so only players who chose the same
// are joined. A name (as "Link cable") has the player told when the cable joins and parts; NULL tells
// nothing. Returns this copy's end while on.
//
// Standard: each console runs at its own pace and takes what came when it next looks; what comes
// together comes in as far apart as it was sent. Exact: whoever last sent leads and the other follows
// just behind it, taking what's sent at the very tick it arrives; it wants a short ping.
const struct ArqCable* arqCableSeparate(retro_environment_t environment, bool on, bool exact, uint64_t lookahead,
	const char* protocol, const char* name);
// Standard: the longest gap between two things sent that's kept as they come in, in ticks, or 0 (the
// default) for any. Past it the second comes in at once, so one that was late on the network doesn't make
// all after it late. For a port either console sends on whenever it likes; given before arqCableSeparate.
void arqCableSeparateLongestGap(uint64_t ticks);
// Exact at even intervals of so many ticks, or 0 (the default) for one console leading: both run an
// interval and swap what they sent in it, and go back to run it again (ArqCable's again) until each has run
// it with just what the other sent, at the tick it arrives. The games can't tell it from a cable; the
// network only slows them, at full speed while a swap takes less than an interval, less a swap or two
// more when something was sent. The console gives again each interval's end. Given before arqCableSeparate.
void arqCableSeparateInterval(uint64_t ticks);

// ---- Both ----

// Each frame of a copy's libretro run is between these (a Together pair's second copy calls them too)
void arqCableFrameBegin(void);
void arqCableFrameEnd(void);

#endif
