/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// What an emulator's own app tells the shared app about its games (app-hooks.h), as far as a game's
// file shows it.

#include "app-hooks.h"
#include "rc_consoles.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>
#include <string.h>
#include <strings.h>

static const struct {
	const char* extension;
	uint32_t console;
} kinds[] = {
	{ "gba", RC_CONSOLE_GAMEBOY_ADVANCE }, { "gba2", RC_CONSOLE_GAMEBOY_ADVANCE }, { "gb", RC_CONSOLE_GAMEBOY },
	{ "gbc", RC_CONSOLE_GAMEBOY }, { "gb2", RC_CONSOLE_GAMEBOY }, { "duck", RC_CONSOLE_MEGADUCK },
	{ "nes", RC_CONSOLE_NINTENDO }, { "unf", RC_CONSOLE_NINTENDO }, { "unif", RC_CONSOLE_NINTENDO },
	{ "fds", RC_CONSOLE_FAMICOM_DISK_SYSTEM }, { "sfc", RC_CONSOLE_SUPER_NINTENDO }, { "smc", RC_CONSOLE_SUPER_NINTENDO },
	{ "bs", RC_CONSOLE_SUPER_NINTENDO }, { "st", RC_CONSOLE_SUPER_NINTENDO },
};

// The game's console, by its file's extension, or that of the archive's file the core has. Asked each
// frame a menu shows, so an archive is opened once a game.
static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	static char asked[PATH_SIZE];
	static char extension[16];
	if (strcmp(asked, app.gamePath)) {
		snprintf(asked, sizeof(asked), "%s", app.gamePath);
		snprintf(extension, sizeof(extension), "%s", path_get_extension(asked));
		struct string_list* const list = path_is_compressed_file(asked) ? file_archive_get_file_list(asked, APP_ARCHIVED) : NULL;
		if (list && list->size) {
			snprintf(extension, sizeof(extension), "%s", path_get_extension(list->elems[0].data));
		}
		if (list) {
			string_list_free(list);
		}
	}
	for (size_t i = 0; i < sizeof(kinds) / sizeof(*kinds); ++i) {
		if (strcasecmp(extension, kinds[i].extension)) {
			continue;
		}
		if (kinds[i].console != RC_CONSOLE_GAMEBOY) {
			return kinds[i].console;
		}
		// In the Super Game Boy the core gives the Super Nintendo's memory, which its achievements don't read.
		if (!strcmp(CORE_ID, "arq_snes")) {
			return RC_CONSOLE_UNKNOWN;
		}
		return size > 0x143 && data[0x143] & 0x80 ? RC_CONSOLE_GAMEBOY_COLOR : RC_CONSOLE_GAMEBOY;
	}
	return RC_CONSOLE_UNKNOWN;
}

const struct AppHooks appHooks = {
	.cheevosConsole = cheevosConsole,
};
