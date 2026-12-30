/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// The options kept between a frontend's changes (libretro/options.c): each has its own value when the
// core writes their names in one buffer, and a value is asked for again only after a change.
#include "options.h"

#include <stdio.h>
#include <string.h>

static const char* values[4] = { "a", "b", "c", NULL };
static bool changed;
static int asked;

static bool environment(unsigned command, void* data) {
	if (command == RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE) {
		*(bool*) data = changed;
		changed = false;
		return true;
	}
	if (command == RETRO_ENVIRONMENT_GET_VARIABLE) {
		struct retro_variable* const variable = data;
		int const port = variable->key[strlen(variable->key) - 1] - '1';
		++asked;
		variable->value = port >= 0 && port < 4 ? values[port] : NULL;
		return variable->value != NULL;
	}
	return false;
}

// Reads the four ports' options, their names all written in one buffer. Returns the number that are wrong.
static int readPorts(const char* prefix) {
	int wrong = 0;
	for (int port = 0; port < 4; ++port) {
		char key[128];
		snprintf(key, sizeof(key), "%s%d", prefix, port + 1);
		const char* const value = optionValue(environment, key);
		if (values[port] ? !value || strcmp(value, values[port]) : value != NULL) {
			printf("%s: %s, not %s\n", key, value ? value : "none", values[port] ? values[port] : "none");
			++wrong;
		}
	}
	return wrong;
}

static int expectAsked(const char* when, int count) {
	int const wrong = asked != count;
	if (wrong) {
		printf("%s: the frontend was asked %d times, not %d\n", when, asked, count);
	}
	asked = 0;
	return wrong;
}

int main(void) {
	int wrong = 0;
	// A core that never calls optionsRefresh asks every time
	wrong += readPorts("arq_port") + readPorts("arq_port") + expectAsked("without a refresh", 8);
	optionsRefresh(environment);
	wrong += readPorts("arq_port") + expectAsked("first read", 4);
	optionsRefresh(environment);
	wrong += readPorts("arq_port") + expectAsked("nothing changed", 0);
	values[0] = "d", values[3] = "e", changed = true;
	optionsRefresh(environment);
	wrong += readPorts("arq_port") + expectAsked("after a change", 4);
	optionsForget();
	wrong += readPorts("arq_port") + expectAsked("after optionsForget", 4);
	// Names too long to keep that differ only at their end
	const char* const length = "arq_a_name_that_is_much_longer_than_any_option_has_but_still_gets_its_value_";
	wrong += readPorts(length) + readPorts(length) + expectAsked("long names", 8);
	printf("%d wrong\n", wrong);
	return wrong != 0;
}
