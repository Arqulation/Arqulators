/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_FILES_H
#define ARQULATORS_FILES_H

// What every core does with files and the frontend when it loads a game.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "libretro.h"

#ifdef __cplusplus
extern "C" {
#endif

// The whole file, with a zero after it (so a text file reads as a string), in memory the caller
// frees; NULL when it can't be read whole or is empty.
uint8_t* arqReadFile(const char* path, size_t* size);
// The frontend's file system (libretro's VFS), asked for from retro_set_environment; false without one.
// arqVfsOpen opens a file for reading through it as a FILE*, NULL when it can't; arqReadFile and a
// disc's files (arqSetFopen) use it for paths fopen can't open, as Android's storage-access ones.
bool arqVfsSetup(retro_environment_t environment);
FILE* arqVfsOpen(const char* path);
// A file in the frontend's system folder (BIOS and firmware), read as arqReadFile reads.
uint8_t* arqSystemFile(retro_environment_t environment, const char* name, size_t* size);
// The folder for files a core can always make again, as compiled GPU programs. The arq apps answer
// ARQ_ENVIRONMENT_GET_CACHE_DIRECTORY with a cache folder of their own (kept apart from BIOS files,
// which people back up, sync or keep read-only); other frontends don't know the call, and libretro has
// no cache folder, so there it is <system folder>/<core>/cache. Made if it isn't there; NULL when the
// frontend gives neither folder.
#define ARQ_ENVIRONMENT_GET_CACHE_DIRECTORY (0x20000 | 0x4143)
const char* arqCacheDirectory(retro_environment_t environment, const char* core);
// Whether the game's archive#file only names the archive's first file, which nobody picked: a bool from the
// arq apps, so that a core may start with another that suits better. Other frontends don't know the call.
#define ARQ_ENVIRONMENT_GET_ARCHIVE_UNPICKED (0x20000 | 0x4155)
// Whether path ends in "." and extension, in any case.
bool arqHasExtension(const char* path, const char* extension);
// Why a game didn't load: in the log as "core: text", and on screen for six seconds.
void arqLoadError(retro_environment_t environment, retro_log_printf_t log, const char* core, const char* format, ...)
#ifdef __GNUC__
	__attribute__((format(printf, 4, 5)))
#endif
	;

#ifdef __cplusplus
}
#endif

#endif
