/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Whether a file out of a .zip is what was put in. RetroArch's reading of a .zip doesn't look at the
// checksum the .zip has for it (its reading of a .7z does), so a damaged one came out as a game that
// starts and then goes wrong, without a word.

#include "zipcheck.h"

#include <string.h>
#include <strings.h>
#include <zlib.h>

#include <file/archive_file.h>
#include <file/file_path.h>

bool zipDamaged(const char* path, const void* data, size_t size) {
	const char* const inside = path_get_archive_delim(path);
	char archive[4096];
	if (!inside || (size_t) (inside - path) >= sizeof(archive)) {
		return false;
	}
	memcpy(archive, path, (size_t) (inside - path));
	archive[inside - path] = '\0';
	if (strcasecmp(path_get_extension(archive), "zip")) {
		return false;
	}
	file_archive_transfer_t state = { .type = ARCHIVE_TRANSFER_INIT };
	struct archive_extract_userdata entry = { 0 };
	bool damaged = false, fine = true;
	while (!file_archive_parse_file_iterate(&state, &fine, archive, NULL, NULL, &entry)) {
		// The entry that was read: the first with this in its name, a folder aside
		size_t const length = strlen(entry.current_file_path);
		if (state.type == ARCHIVE_TRANSFER_ITERATE && length && entry.current_file_path[length - 1] != '/' &&
		    entry.current_file_path[length - 1] != '\\' && strstr(entry.current_file_path, inside + 1)) {
			damaged = entry.size != size || crc32(0, data, (uInt) size) != entry.crc;   // (Android has no crc32_z)
			break;
		}
	}
	file_archive_parse_file_iterate_stop(&state);
	return damaged;
}
