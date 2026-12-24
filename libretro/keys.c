/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "keys.h"
#include "options.h"

#include <string.h>

void keysOptions(struct retro_core_option_v2_definition* definitions, const char* prefix, const struct KeysName* names) {
	for (struct retro_core_option_v2_definition* d = definitions; d->key; d++) {
		if (strncmp(d->key, prefix, strlen(prefix))) {
			continue;
		}
		size_t n = 0;
		d->values[n++] = (struct retro_core_option_value) { "None", NULL };
		for (const struct KeysName* k = names; k->name && n < RETRO_NUM_CORE_OPTION_VALUES_MAX - 1; k++) {
			d->values[n++] = (struct retro_core_option_value) { k->name, NULL };
		}
		d->values[n] = (struct retro_core_option_value) { NULL, NULL };
	}
}

int keysOption(retro_environment_t environment, const char* option, const struct KeysName* names, int fallback) {
	const char* const value = optionValue(environment, option);
	if (!value) {
		return fallback;
	}
	for (const struct KeysName* k = names; k->name; k++) {
		if (!strcmp(value, k->name)) {
			return k->key;
		}
	}
	return -1;
}

void keysRead(retro_input_state_t input, const struct KeysHeld* keys, void (*press)(int key)) {
	for (const struct KeysHeld* k = keys; k->retrok != RETROK_UNKNOWN; k++) {
		if (input(0, RETRO_DEVICE_KEYBOARD, 0, k->retrok)) {
			press(k->key);
			if (k->with >= 0) {
				press(k->with);
			}
		}
	}
}
