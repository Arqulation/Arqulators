/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_KEYS_H
#define ARQULATORS_KEYS_H

// A computer's keyboard for a libretro core: the player's own keyboard read as the machine's, and the pad's
// spare buttons as keys the player picks in the options (osk.h is the keyboard on the screen). Keys are the
// core's own codes throughout.

#include <stddef.h>

#include "libretro.h"

// The machine's keys as the options name them ("Space"), for a button to press; the list ends with a NULL name.
struct KeysName {
	const char* name;
	int key;
};

// The player's key (a RETROK_) and what it presses: one of the machine's keys, or two together for a key
// the machine hasn't got (-1 for no second). The list ends with RETROK_UNKNOWN.
struct KeysHeld {
	unsigned retrok;
	int key, with;
};

// Gives every option whose key starts with prefix the names as its values, after "None" (before the options go to
// the frontend; each option's default is one of them, or "None"). libretro has room for 127.
void keysOptions(struct retro_core_option_v2_definition* definitions, const char* prefix, const struct KeysName* names);
// The key an option has, or -1 for none; fallback when the frontend has no value for it.
int keysOption(retro_environment_t environment, const char* option, const struct KeysName* names, int fallback);
// Calls press for each of the machine's keys the player's keyboard holds.
void keysRead(retro_input_state_t input, const struct KeysHeld* keys, void (*press)(int key));

#endif
