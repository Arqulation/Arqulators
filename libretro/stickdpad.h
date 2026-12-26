/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_STICKDPAD_H
#define ARQULATORS_STICKDPAD_H

// Left Stick as D-Pad (docs/OPTIONS.md): the left stick as the D-pad's four directions. It keeps nothing
// between calls, so run-ahead, rewind and netplay see the same presses each time.

#include <stdint.h>

#include "libretro.h"

#ifdef __cplusplus
extern "C" {
#endif

// The directions a stick at x and y (-32768 to 32767, down positive) presses, one bit for each at its
// RETRO_DEVICE_ID_JOYPAD_* number (1 << RETRO_DEVICE_ID_JOYPAD_UP and so on).
//
// An axis past half way presses its direction, so a full push gives a diagonal in the middle third of
// each quarter turn and a straight direction in the rest: a stick held a little off straight stays
// straight. A push past half way at a slant gives its diagonal too, though neither axis is half way.
static inline unsigned stickToDpad(int x, int y) {
	int64_t const half = 0x4000, full = 0x8000;
	int64_t const xx = (int64_t) x * x, yy = (int64_t) y * y, push = xx + yy;
	if (push <= half * half) {
		return 0;
	}
	// An axis counts from half of the push (sin 30 degrees), a push past the full circle as a full one.
	int64_t const least = push < full * full ? push : full * full;
	unsigned pressed = 0;
	if (4 * xx > least) {
		pressed |= 1u << (x < 0 ? RETRO_DEVICE_ID_JOYPAD_LEFT : RETRO_DEVICE_ID_JOYPAD_RIGHT);
	}
	if (4 * yy > least) {
		pressed |= 1u << (y < 0 ? RETRO_DEVICE_ID_JOYPAD_UP : RETRO_DEVICE_ID_JOYPAD_DOWN);
	}
	return pressed;
}

// The same for a port's left stick, read from the frontend.
static inline unsigned stickDpadHeld(retro_input_state_t state, unsigned port) {
	return stickToDpad(state(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X),
	                   state(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y));
}

#ifdef __cplusplus
}
#endif

#endif
