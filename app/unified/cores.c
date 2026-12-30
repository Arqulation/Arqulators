/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// The cores the app knows, the one loaded, and choosing one for a game. The rest of the app calls
// libretro's functions as an emulator's own app does; here they go to the core's file.

#define _GNU_SOURCE
#include "app-hooks.h"
#include "libretro.h"
#include "ui.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

// The names app.cmake gives controller bindings, as settings.c has them.
enum {
	PADB_NONE = PAD_NONE,
	PADB_SOUTH = SDL_CONTROLLER_BUTTON_A,
	PADB_EAST = SDL_CONTROLLER_BUTTON_B,
	PADB_WEST = SDL_CONTROLLER_BUTTON_X,
	PADB_NORTH = SDL_CONTROLLER_BUTTON_Y,
	PADB_SELECT = SDL_CONTROLLER_BUTTON_BACK,
	PADB_HOME = SDL_CONTROLLER_BUTTON_GUIDE,
	PADB_START = SDL_CONTROLLER_BUTTON_START,
	PADB_L3 = SDL_CONTROLLER_BUTTON_LEFTSTICK,
	PADB_R3 = SDL_CONTROLLER_BUTTON_RIGHTSTICK,
	PADB_L1 = SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
	PADB_R1 = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
	PADB_UP = SDL_CONTROLLER_BUTTON_DPAD_UP,
	PADB_DOWN = SDL_CONTROLLER_BUTTON_DPAD_DOWN,
	PADB_LEFT = SDL_CONTROLLER_BUTTON_DPAD_LEFT,
	PADB_RIGHT = SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
	PADB_L2 = PAD_LEFT_TRIGGER,
	PADB_R2 = PAD_RIGHT_TRIGGER,
	PADB_LS_UP = PAD_STICK + 2,
	PADB_LS_DOWN = PAD_STICK + 3,
	PADB_LS_LEFT = PAD_STICK,
	PADB_LS_RIGHT = PAD_STICK + 1,
	PADB_RS_UP = PAD_STICK + 6,
	PADB_RS_DOWN = PAD_STICK + 7,
	PADB_RS_LEFT = PAD_STICK + 4,
	PADB_RS_RIGHT = PAD_STICK + 5,
};

// cores[], coreCount and none, from the emulators' app.cmake (unified/app.cmake).
#include "cores.inc"

const struct Core* coreNow = &none;

// Libretro's functions, in the core's file.
static struct {
	void* library;
	// The file as it was loaded: a newer download is another.
	struct stat file;
#define CORE_FUNCTIONS(F) \
	F(void, set_environment, (retro_environment_t f), (f)) \
	F(void, set_video_refresh, (retro_video_refresh_t f), (f)) \
	F(void, set_audio_sample, (retro_audio_sample_t f), (f)) \
	F(void, set_audio_sample_batch, (retro_audio_sample_batch_t f), (f)) \
	F(void, set_input_poll, (retro_input_poll_t f), (f)) \
	F(void, set_input_state, (retro_input_state_t f), (f)) \
	F(void, init, (void), ()) \
	F(void, deinit, (void), ()) \
	F(void, set_controller_port_device, (unsigned port, unsigned device), (port, device)) \
	F(void, reset, (void), ()) \
	F(void, run, (void), ()) \
	F(size_t, serialize_size, (void), ()) \
	F(bool, serialize, (void* data, size_t size), (data, size)) \
	F(bool, unserialize, (const void* data, size_t size), (data, size)) \
	F(void, cheat_reset, (void), ()) \
	F(void, cheat_set, (unsigned index, bool enabled, const char* code), (index, enabled, code)) \
	F(bool, load_game, (const struct retro_game_info* game), (game)) \
	F(bool, load_game_special, (unsigned type, const struct retro_game_info* info, size_t count), (type, info, count)) \
	F(void, unload_game, (void), ()) \
	F(void*, get_memory_data, (unsigned id), (id)) \
	F(size_t, get_memory_size, (unsigned id), (id))
#define POINTER(type, name, parameters, arguments) type (*name) parameters;
	CORE_FUNCTIONS(POINTER)
	void (*get_system_info)(struct retro_system_info* info);
	void (*get_system_av_info)(struct retro_system_av_info* info);
	unsigned (*api_version)(void);
} core;

#define FORWARD(type, name, parameters, arguments) \
	type retro_##name parameters { \
		return core.library ? core.name arguments : (type) 0; \
	}
CORE_FUNCTIONS(FORWARD)

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof(*info));
	if (core.library) {
		core.get_system_info(info);
	} else {
		info->library_name = APP_NAME;
		info->library_version = APP_UNIFIED;
		info->valid_extensions = "";
	}
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	if (core.library) {
		core.get_system_av_info(info);
	}
}

const char* coreKey(const char* name) {
	static struct {
		char* key;
		const char* name;
	} keys[64];
	int i = 0;
	while (i < 63 && keys[i].key && strcmp(keys[i].name, name)) {
		++i;
	}
	if (!keys[i].key) {
		keys[i].name = name;
		if (asprintf(&keys[i].key, "%s%s", CORE_ID, name) < 0) {
			keys[i].key = NULL;
			return "";
		}
	}
	return keys[i].key;
}

void coreFolder(char* out, size_t size) {
#ifdef __ANDROID__
	// Android runs code only from the app's own storage.
	const char* const own = SDL_AndroidGetInternalStoragePath();
	snprintf(out, size, "%s/cores", own ? own : ".");
#else
	const char* const data = getenv("XDG_DATA_HOME");
	if (data && *data) {
		snprintf(out, size, "%s/" APP_ID "/cores", data);
	} else {
		snprintf(out, size, "%s/.local/share/" APP_ID "/cores", getenv("HOME") ? getenv("HOME") : ".");
	}
#endif
}

void corePath(char* out, size_t size, const struct Core* which, const char* extension) {
	char folder[PATH_SIZE];
	coreFolder(folder, sizeof(folder));
	snprintf(out, size, "%s/%s_libretro%s", folder, which->id, extension);
}

bool coreInstalled(const struct Core* which) {
	char path[FILE_SIZE];
	corePath(path, sizeof(path), which, ".so");
	return !access(path, R_OK);
}

static bool coreOpen(const struct Core* which) {
	char path[FILE_SIZE];
	corePath(path, sizeof(path), which, ".so");
	if (stat(path, &core.file)) {
		return false;
	}
	void* const library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (!library) {
		fprintf(stderr, APP_ID ": %s\n", dlerror());
		return false;
	}
	bool all = true;
#define FIND(type, name, parameters, arguments) all &= (core.name = (type (*) parameters) dlsym(library, "retro_" #name)) != NULL;
	CORE_FUNCTIONS(FIND)
	FIND(void, get_system_info, (struct retro_system_info*), )
	FIND(void, get_system_av_info, (struct retro_system_av_info*), )
	FIND(unsigned, api_version, (void), )
	if (!all || core.api_version() != RETRO_API_VERSION) {
		fprintf(stderr, APP_ID ": %s isn't a libretro core this app can use\n", path);
		dlclose(library);
		return false;
	}
	core.library = library;
	coreNow = which;
	return true;
}

// Whether list ("gba|gb") has extension.
static bool lists(const char* list, const char* extension) {
	size_t const length = strlen(extension);
	for (const char* at = list; *at; at += strcspn(at, "|"), at += *at == '|') {
		if (length && strcspn(at, "|") == length && !strncasecmp(at, extension, length)) {
			return true;
		}
	}
	return false;
}

static const char* extensionOf(const char* path) {
	const char* const slash = strrchr(path, '/');
	const char* const dot = strrchr(slash ? slash : path, '.');
	return dot ? dot + 1 : "";
}

// Whether the core opens the game: by its extension, or an archive's first file that any core does.
static bool opens(const struct Core* which, const char* extension, const char* inside) {
	return inside[0] ? lists(which->archived, inside) : lists(which->extensions, extension);
}

// The core for a game: the one whose system the nearest folder is named for, if it opens such files,
// else the first that does. NULL when none does.
static const struct Core* coreOf(const char* path) {
	const char* const extension = extensionOf(path);
	char inside[32] = "";
	if (path_is_compressed_file(path)) {
		struct string_list* const list = file_archive_get_file_list(path, NULL);
		for (size_t i = 0; list && i < list->size && !inside[0]; ++i) {
			const char* const kind = extensionOf(list->elems[i].data);
			for (int c = 0; c < coreCount && !inside[0]; ++c) {
				if (strcasecmp(kind, "zip") && strcasecmp(kind, "7z") && lists(cores[c].archived, kind)) {
					snprintf(inside, sizeof(inside), "%s", kind);
				}
			}
		}
		if (list) {
			string_list_free(list);
		}
	}
	char folder[PATH_SIZE];
	snprintf(folder, sizeof(folder), "%s", path);
	char* slash;
	while ((slash = strrchr(folder, '/'))) {
		*slash = '\0';
		const char* const name = strrchr(folder, '/') ? strrchr(folder, '/') + 1 : folder;
		for (int c = 0; c < coreCount; ++c) {
			for (const char* const* own = cores[c].folders; *own; ++own) {
				if (!strcasecmp(name, *own) && opens(&cores[c], extension, inside)) {
					return &cores[c];
				}
			}
		}
	}
	for (int c = 0; c < coreCount; ++c) {
		if (opens(&cores[c], extension, inside)) {
			return &cores[c];
		}
	}
	return NULL;
}

// The files open as the app started stay open when it starts again: an AppImage's own keeps it mounted.
static bool openAtStart[1024];

void coreStart(int argc, char** argv) {
	for (int i = 0; i < 1024; ++i) {
		openAtStart[i] = fcntl(i, F_GETFD) != -1;
	}
	const struct Core* which = NULL;
	for (int i = 1; i < argc; ++i) {
		if (!strcmp(argv[i], "--core") && i + 1 < argc) {
			++i;
			for (int c = 0; c < coreCount; ++c) {
				if (!strcmp(argv[i], cores[c].id)) {
					which = &cores[c];
				}
			}
			break;
		}
	}
	struct stat info;
	if (!which && argc > 1 && argv[argc - 1][0] != '-' && !stat(argv[argc - 1], &info) && S_ISREG(info.st_mode)) {
		which = coreOf(argv[argc - 1]);
	}
	if (which && coreOpen(which)) {
		unsetenv("ARQULATORS_TRIED");
	}
}

// The app again, with the core and its game.
static void startAgain(const struct Core* which, const char* path) {
	char self[PATH_SIZE], game[PATH_SIZE];
	ssize_t const length = readlink("/proc/self/exe", self, sizeof(self) - 1);
	if (length <= 0) {
		osd("Can't start %s", which->name);
		return;
	}
	self[length] = '\0';
	snprintf(game, sizeof(game), "%s", path);
	appStop();
	for (int i = 3; i < 1024; ++i) {
		if (!openAtStart[i]) {
			fcntl(i, F_SETFD, FD_CLOEXEC);
		}
	}
	execl(self, self, "--core", which->id, game, (char*) NULL);
	fprintf(stderr, APP_ID ": %s: %s\n", self, strerror(errno));
	exit(1);
}

bool coreForGame(const char* path) {
	const struct Core* const which = coreOf(path);
	if (!which) {
		osd("No emulator here opens that file");
		return false;
	}
	char file[FILE_SIZE];
	corePath(file, sizeof(file), which, ".so");
	struct stat now;
	bool const there = !stat(file, &now);
	if (which == coreNow && core.library &&
	    (!there || (now.st_ino == core.file.st_ino && now.st_mtime == core.file.st_mtime && now.st_size == core.file.st_size))) {
		return true;
	}
	if (!there) {
		coreOffer(which, path);
		return false;
	}
	// One that didn't load as the app started won't by starting again.
	static bool tried;
	const char* const last = getenv("ARQULATORS_TRIED");
	if (!core.library && last && !strcmp(last, which->id) && !tried) {
		tried = true;
		unsetenv("ARQULATORS_TRIED");
		coreOffer(which, path);
		osd("%s didn't start. Try downloading it again", which->name);
		return false;
	}
	setenv("ARQULATORS_TRIED", which->id, 1);
	startAgain(which, path);
	return false;
}
