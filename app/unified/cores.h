/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// The app for every emulator (unified/): one app that downloads the emulators' libretro cores and
// opens each game with the core for it. Only one core is ever loaded; a game for another starts the
// app again with that one, so nothing of a core or its settings is left for the next.

#ifndef ARQULATORS_APP_UNIFIED_CORES_H
#define ARQULATORS_APP_UNIFIED_CORES_H

#include <SDL.h>
#include <stdbool.h>
#include <stddef.h>

// A core the app knows, from its emulator's app.cmake.
struct Core {
	const char* id;
	const char* name;
	// What it emulates, for its page.
	const char* about;
	// The files it opens, and the ones looked for in an archive ("gba|gb").
	const char* extensions;
	const char* archived;
	// The folder names of its systems, NULL at the end.
	const char* const* folders;
	SDL_Scancode keys[24];
	bool stickKeys;
	// Whether the keys work while the keyboard types too.
	bool keysTyping;
	const char* buttons[24];
	int buttonOrder[16];
	// Bindings that aren't the usual ones, from the first button.
	int padCount, pad[24];
	int padAltCount, padAlt[24];
	const char* helpSwap;
	int width, height;
};

enum { CORES_MAX = 64 };
extern const struct Core cores[];
extern const int coreCount;
// The core loaded, or one that stands for none.
extern const struct Core* coreNow;

// app-info.h's values that are the core's.
#undef APP_ARCHIVED
#undef APP_STICK_KEYS
#undef APP_KEYS_TYPING
#undef APP_HELP_SWAP
#undef APP_WINDOW_WIDTH
#undef APP_WINDOW_HEIGHT
#define APP_ARCHIVED (coreNow->archived)
#define APP_STICK_KEYS (coreNow->stickKeys)
#define APP_KEYS_TYPING (coreNow->keysTyping)
#define APP_HELP_SWAP (coreNow->helpSwap)
#define APP_WINDOW_WIDTH (coreNow->width)
#define APP_WINDOW_HEIGHT (coreNow->height)
#define buttonNames (coreNow->buttons)

#define CORE_ID (coreNow->id)
#define CORE_NAME (coreNow->name)
// A core option's key: name after the core's id. Each lasts as long as the app.
#define CORE_KEY(name) coreKey(name)
// Not yet: an emulator's own app tells its core about a session (app-hooks.h), which a libretro core
// has no call for.
#define CORE_NETPLAY false

// What the core's own app would tell the shared one (hooks.c), filled in once the core is known.
#define appHooks (*coreHooks)
void coreHooksStart(void);

const char* coreKey(const char* name);

// Loads the core named by --core or the one for the game given, before the settings are read.
void coreStart(int argc, char** argv);
// Whether the core loaded is the one for the game. If it's another's, the app starts again with it;
// if that isn't downloaded, its page is shown. No return when it starts again.
bool coreForGame(const char* path);

// Whether the game list shows a file of a folder: one its emulator opens, when the folder is named for a
// system of it.
bool coreLists(const char* folder, const char* name);
// A game that several cores open, in no system's folder, is asked about once: the answer is kept.
void coreRemember(const struct Core* core, const char* game);
bool coreRemembers(void);
void coreForget(void);

// The folder the cores are in, and a core's file there.
void coreFolder(char* out, size_t size);
void corePath(char* out, size_t size, const struct Core* core, const char* extension);
bool coreInstalled(const struct Core* core);

// corepage.c: the General tab's row for them; a core's page, for a game waiting for it (or NULL).
void addCores(void);
// Between frames: a game whose core has come starts.
void coreIdle(void);
void coreOffer(const struct Core* core, const char* game);
// Asks which of these cores is for the game, which then loads.
void coreChoose(const struct Core* const* which, int count, const char* game);

#endif
