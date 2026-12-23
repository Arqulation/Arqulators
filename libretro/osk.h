/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef ARQULATORS_OSK_H
#define ARQULATORS_OSK_H

// The on-screen keyboard, from arqCLSC's keypads: a machine's keyboard or keypads drawn over the bottom of
// its picture, for a player with only a pad. Its keys are laid out on pages, which the core makes; the core
// gives it those the machine has and the pad's buttons each frame, and presses each key it reports held.
// Everything it keeps between frames is in OSK_STATE_SIZE bytes of the save states, so run-ahead, rewind and
// netplay replay it.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A key: its label (capitals, digits and signs; ^ ~ { } are the arrows up, down, left and right), its row, where it
// is across the row and how wide, in half keys (or any unit the page keeps to), and what it presses: a target
// (which keyboard or keypad) and its code there, both the core's own
struct OskKey {
	const char* label;
	uint8_t row, x, width;
	uint8_t target;
	uint32_t code;
};

struct OskPage {
	const char* title;
	const struct OskKey* keys;
	unsigned count;
};

// The pad's buttons as the keypad reads them
enum {
	OSK_UP = 1 << 0, OSK_DOWN = 1 << 1, OSK_LEFT = 1 << 2, OSK_RIGHT = 1 << 3, OSK_PRESS = 1 << 4,
	OSK_LATCH = 1 << 5, OSK_PREVIOUS = 1 << 6, OSK_NEXT = 1 << 7, OSK_TOGGLE = 1 << 8,
	// A button of the toggle held (one of the two of a chord): pad 1 isn't the game's again until it's let go
	OSK_HOLDING = 1 << 9,
};

enum { OSK_PAGES_MOST = 8, OSK_KEYS_MOST = 128, OSK_STATE_SIZE = 40 };

// The console's pages (none for a console without a keypad); the keypad starts closed unless the pages
// are the ones it already has
void oskUse(const struct OskPage* const* pages, unsigned count);
bool oskHas(void);
// A frame's buttons (OSK_*): opens or closes the keypad, moves its highlight, presses and latches keys
void oskUpdate(unsigned buttons);
// Whether the keypad is open, or closed but waiting for its buttons to be let go (the game gets no
// pad 1 then)
bool oskOpen(void);
bool oskTakesPad(void);
// Calls press for each key held (the one pressed and those latched)
void oskForEachDown(void (*press)(const struct OskKey*));
// Draws the keypad over the bottom of a frame (RGB565, its rows stride pixels apart)
void oskDraw(uint16_t* frame, unsigned stride, unsigned width, unsigned height);
// The state, OSK_STATE_SIZE bytes; loading from fewer (an older state) leaves the keypad closed
void oskSave(uint8_t* out);
void oskLoad(const uint8_t* in, size_t size);

#endif
