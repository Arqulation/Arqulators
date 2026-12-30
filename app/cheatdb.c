/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Cheats > RetroArch Cheats: the cheats RetroArch's database has for the game, to add to its list. The
// app downloads the database as RetroArch's Online Updater does, libretro's cheats.zip, and keeps it as
// it came, beside the cheats folder (~/.local/share/<app>/cheat-database.zip): only the game's own files
// are read out of it. The console, by which the database is sorted, is the one RetroAchievements files
// the game under (appHooks.cheevosConsole). A core whose app has cheat rows of its own (arqGBA) keeps
// those instead.

#include "app-hooks.h"
#include "ui.h"

#include <file/archive_file.h>
#include <rc_consoles.h>
#include <file/file_path.h>
#include <lists/string_list.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DATABASE_URL "https://buildbot.libretro.com/assets/frontend/cheats.zip"

// The database's folders for each console.
static const struct {
	uint32_t console;
	const char* folders[3];
} systems[] = {
	{ RC_CONSOLE_MEGA_DRIVE, { "Sega - Mega Drive - Genesis" } },
	{ RC_CONSOLE_SEGA_CD, { "Sega - Mega-CD - Sega CD" } },
	{ RC_CONSOLE_SEGA_32X, { "Sega - 32X" } },
	{ RC_CONSOLE_MASTER_SYSTEM, { "Sega - Master System - Mark III" } },
	{ RC_CONSOLE_GAME_GEAR, { "Sega - Game Gear" } },
	{ RC_CONSOLE_SG1000, { "Sega - SG-1000" } },
	{ RC_CONSOLE_SATURN, { "Sega - Saturn" } },
	{ RC_CONSOLE_DREAMCAST, { "Sega - Dreamcast" } },
	{ RC_CONSOLE_NINTENDO, { "Nintendo - Nintendo Entertainment System" } },
	{ RC_CONSOLE_FAMICOM_DISK_SYSTEM, { "Nintendo - Family Computer Disk System" } },
	{ RC_CONSOLE_SUPER_NINTENDO, { "Nintendo - Super Nintendo Entertainment System", "Nintendo - Satellaview" } },
	{ RC_CONSOLE_NINTENDO_64, { "Nintendo - Nintendo 64" } },
	{ RC_CONSOLE_GAMEBOY, { "Nintendo - Game Boy", "Nintendo - Game Boy Color" } },
	{ RC_CONSOLE_GAMEBOY_COLOR, { "Nintendo - Game Boy Color", "Nintendo - Game Boy" } },
	{ RC_CONSOLE_GAMEBOY_ADVANCE, { "Nintendo - Game Boy Advance" } },
	{ RC_CONSOLE_NINTENDO_DS, { "Nintendo - Nintendo DS" } },
	{ RC_CONSOLE_VIRTUAL_BOY, { "Nintendo - Virtual Boy" } },
	{ RC_CONSOLE_PLAYSTATION, { "Sony - PlayStation" } },
	{ RC_CONSOLE_PSP, { "Sony - PlayStation Portable" } },
	{ RC_CONSOLE_PC_ENGINE, { "NEC - PC Engine - TurboGrafx 16", "NEC - PC Engine SuperGrafx" } },
	{ RC_CONSOLE_PC_ENGINE_CD, { "NEC - PC Engine CD - TurboGrafx-CD" } },
	{ RC_CONSOLE_PCFX, { "NEC - PC-FX" } },
	{ RC_CONSOLE_ATARI_2600, { "Atari - 2600" } },
	{ RC_CONSOLE_ATARI_5200, { "Atari - 5200" } },
	{ RC_CONSOLE_ATARI_7800, { "Atari - 7800" } },
	{ RC_CONSOLE_ATARI_LYNX, { "Atari - Lynx" } },
	{ RC_CONSOLE_ATARI_JAGUAR, { "Atari - Jaguar" } },
	{ RC_CONSOLE_COLECOVISION, { "Coleco - ColecoVision" } },
	{ RC_CONSOLE_INTELLIVISION, { "Mattel - Intellivision" } },
	{ RC_CONSOLE_WONDERSWAN, { "Bandai - WonderSwan", "Bandai - WonderSwan Color" } },
	{ RC_CONSOLE_NEOGEO_POCKET, { "SNK - Neo Geo Pocket", "SNK - Neo Geo Pocket Color" } },
	{ RC_CONSOLE_MSX, { "Microsoft - MSX", "Microsoft - MSX2" } },
};

// A game in an archive that the core opens itself, whose console the app's hook can't tell from the
// archive's name: by the file in it.
static const struct {
	const char* extension;
	uint32_t console;
} kinds[] = {
	{ "md", RC_CONSOLE_MEGA_DRIVE },     { "gen", RC_CONSOLE_MEGA_DRIVE },   { "smd", RC_CONSOLE_MEGA_DRIVE },
	{ "bin", RC_CONSOLE_MEGA_DRIVE },    { "32x", RC_CONSOLE_SEGA_32X },     { "sms", RC_CONSOLE_MASTER_SYSTEM },
	{ "gg", RC_CONSOLE_GAME_GEAR },      { "sg", RC_CONSOLE_SG1000 },        { "col", RC_CONSOLE_COLECOVISION },
	{ "nes", RC_CONSOLE_NINTENDO },      { "fds", RC_CONSOLE_FAMICOM_DISK_SYSTEM }, { "sfc", RC_CONSOLE_SUPER_NINTENDO },
	{ "smc", RC_CONSOLE_SUPER_NINTENDO }, { "z64", RC_CONSOLE_NINTENDO_64 }, { "n64", RC_CONSOLE_NINTENDO_64 },
	{ "v64", RC_CONSOLE_NINTENDO_64 },
};

// The download: none, running, or done.
enum { IDLE, RUNNING, DONE };
static SDL_atomic_t state;
static bool downloaded;

// The database's files for the game: each file's name, and its cheats', as the page opens.
struct ChtFile {
	char name[256];
	char path[PATH_SIZE + 64];
	int count;
	char (*names)[128];
};
static struct ChtFile* files;
static int fileCount;
static bool listed;
static const char* const* folders;

// A file or folder beside the app's cheats folder.
static void dataPath(char* out, size_t size, const char* name) {
#ifdef APP_UNIFIED
	// One for every core
	snprintf(out, size, "%s/%s", configDirectory, name);
	return;
#endif
	snprintf(out, size, "%s", cheatDirectory);
	char* const slash = strrchr(out, '/');
	size_t const length = slash ? (size_t) (slash - out) : strlen(out);
	snprintf(out + length, size - length, "/%s", name);
}

static bool hasDatabase(time_t* when) {
	char path[PATH_SIZE];
	dataPath(path, sizeof(path), "cheat-database.zip");
	struct stat info;
	bool const have = !stat(path, &info) && info.st_size > 0;
	*when = have ? info.st_mtime : 0;
	return have;
}

static uint32_t kindOf(const char* name) {
	const char* const dot = strrchr(name, '.');
	for (size_t i = 0; dot && i < sizeof(kinds) / sizeof(*kinds); ++i) {
		if (!strcasecmp(dot + 1, kinds[i].extension)) {
			return kinds[i].console;
		}
	}
	return RC_CONSOLE_UNKNOWN;
}

// The game's console. Asked each frame the menu shows, so an archive is only opened once a game.
uint32_t cheatConsole(void) {
	static char asked[PATH_SIZE];
	static uint32_t inside;
	uint32_t const console = appHooks.cheevosConsole ? appHooks.cheevosConsole(app.gameData, app.gameSize) : RC_CONSOLE_UNKNOWN;
	if (console != RC_CONSOLE_UNKNOWN || !app.loaded) {
		return console;
	}
	if (strcmp(asked, app.gamePath)) {
		snprintf(asked, sizeof(asked), "%s", app.gamePath);
		inside = RC_CONSOLE_UNKNOWN;
		struct string_list* const list = path_is_compressed_file(asked) ? file_archive_get_file_list(asked, NULL) : NULL;
		for (size_t i = 0; list && i < list->size && inside == RC_CONSOLE_UNKNOWN; ++i) {
			inside = kindOf(list->elems[i].data);
		}
		if (list) {
			string_list_free(list);
		}
	}
	return inside;
}

// The console's folders in the database, or NULL.
static const char* const* foldersNow(void) {
	uint32_t const console = cheatConsole();
	for (size_t i = 0; i < sizeof(systems) / sizeof(*systems); ++i) {
		if (systems[i].console == console) {
			return systems[i].folders;
		}
	}
	return NULL;
}

// The regions a name can have, and the letters older names have for them.
static const struct {
	const char* name;
	unsigned bit;
} regions[] = {
	{ "USA", 1 }, { "Europe", 2 }, { "Japan", 4 }, { "World", ~0u }, { "U", 1 }, { "E", 2 }, { "J", 4 }, { "W", ~0u },
	{ "UE", 3 }, { "JU", 5 }, { "JUE", 7 }, { "Australia", 8 }, { "Brazil", 16 }, { "Korea", 32 }, { "France", 64 },
	{ "Germany", 128 }, { "Spain", 256 }, { "Italy", 512 }, { "Asia", 1024 }, { "China", 2048 }, { "Taiwan", 4096 },
	{ "Sweden", 8192 }, { "Canada", 16384 }, { "Netherlands", 32768 },
};

// A name's title, before the first " (", as only its letters and digits in lower case, since the database
// has _ for & and older names place "The" and punctuation differently; and the regions in its first
// group: 0 when that holds none, as in a name with only (Action Replay).
struct Name {
	char title[256];
	unsigned regions;
};

static void nameOf(const char* text, struct Name* name) {
	static const char* const articles[] = { "The", "An", "A" };
	const char* const group = strstr(text, " (");
	const char* const end = group ? group : text + strlen(text);
	// "Name, The" and "Name, The - More" are "The Name" and "The Name - More"
	const char* article = NULL;
	size_t articleLength = 0;
	for (const char* p = strstr(text, ", "); p && p < end && !article; p = strstr(p + 2, ", ")) {
		for (size_t i = 0; i < sizeof(articles) / sizeof(*articles) && !article; ++i) {
			size_t const n = strlen(articles[i]);
			const char* const after = p + 2 + n;
			if (!strncmp(p + 2, articles[i], n) && (after == end || !strncmp(after, " - ", 3))) {
				article = p + 2;
				articleLength = n;
			}
		}
	}
	size_t length = 0;
	for (size_t i = 0; i < articleLength; ++i) {
		name->title[length++] = (char) tolower((unsigned char) article[i]);
	}
	for (const char* p = text; p < end && length + 1 < sizeof(name->title); ++p) {
		if (p == article) {
			p += articleLength - 1;
		} else if (isalnum((unsigned char) *p) || (unsigned char) *p >= 0x80) {
			name->title[length++] = (char) tolower((unsigned char) *p);
		}
	}
	name->title[length] = '\0';
	name->regions = 0;
	if (!group) {
		return;
	}
	for (const char* p = group + 2; *p && *p != ')';) {
		p += strspn(p, ", ");
		size_t const n = strcspn(p, ",)");
		for (size_t i = 0; i < sizeof(regions) / sizeof(*regions); ++i) {
			if (strlen(regions[i].name) == n && !strncmp(p, regions[i].name, n)) {
				name->regions |= regions[i].bit;
			}
		}
		p += n;
	}
}

// Whether two names' regions share one; a name without any fits all.
static bool regionsMeet(unsigned a, unsigned b) {
	return !a || !b || (a & b);
}

static void forget(void) {
	for (int i = 0; i < fileCount; ++i) {
		unlink(files[i].path);
		free(files[i].names);
	}
	free(files);
	files = NULL;
	fileCount = 0;
	listed = false;
}

// The names of a file's cheats that have a code: those that only poke memory through RetroArch have none.
static void readNames(struct ChtFile* file) {
	FILE* const f = fopen(file->path, "r");
	char *line = NULL, name[128] = "";
	size_t room = 0;
	int named = -1;
	while (f && getline(&line, &room, f) >= 0) {
		int index;
		char field[16];
		char* const equals = strchr(line, '=');
		if (!equals || sscanf(line, "cheat%d_%15[a-z]", &index, field) != 2) {
			continue;
		}
		char* const value = equals + 1 + strspn(equals + 1, " \t\"");
		value[strcspn(value, "\"\r\n")] = '\0';
		if (!strcmp(field, "desc")) {
			cheatPlainText(value);
			snprintf(name, sizeof(name), "%s", value);
			named = index;
		} else if (!strcmp(field, "code") && *value) {
			// Room for 1024 more at a time
			if (file->count % 1024 == 0) {
				char (*const grown)[128] = realloc(file->names, (size_t) (file->count + 1024) * sizeof(*grown));
				if (!grown) {
					break;
				}
				file->names = grown;
			}
			snprintf(file->names[file->count++], sizeof(*file->names), "%s", named == index && *name ? name : "(no name)");
		}
	}
	free(line);
	if (f) {
		fclose(f);
	}
}

// Each file of the database: the game's are written out, to be read as any .cht file is.
static int each(const char* name, const char* extensions, const uint8_t* data, unsigned mode, uint32_t packed, uint32_t size, uint32_t crc,
                struct archive_extract_userdata* user) {
	(void) extensions;
	size_t const length = strlen(name);
	const struct Name* const game = user->cb_data;
	if (length < 5 || strcasecmp(name + length - 4, ".cht")) {
		return 1;
	}
	for (int i = 0; i < 3 && folders[i]; ++i) {
		size_t const n = strlen(folders[i]);
		if (strncmp(name, folders[i], n) || name[n] != '/' || strchr(name + n + 1, '/')) {
			continue;
		}
		char own[256];
		struct Name cht;
		snprintf(own, sizeof(own), "%.*s", (int) (length - 4 - n - 1), name + n + 1);
		nameOf(own, &cht);
		if (strcmp(cht.title, game->title) || !regionsMeet(cht.regions, game->regions)) {
			return 1;
		}
		struct ChtFile* const grown = realloc(files, (size_t) (fileCount + 1) * sizeof(*grown));
		if (!grown) {
			return 1;
		}
		files = grown;
		struct ChtFile* const file = &files[fileCount];
		memset(file, 0, sizeof(*file));
		snprintf(file->name, sizeof(file->name), "%s", own);
		char leaf[32];
		snprintf(leaf, sizeof(leaf), "cheat-database-%d.cht", fileCount);
		dataPath(file->path, sizeof(file->path), leaf);
		if (file_archive_perform_mode(file->path, NULL, data, mode, packed, size, crc, user)) {
			readNames(file);
			// Those that only write to memory, as the rumble ones, are nothing to this app
			if (file->count) {
				++fileCount;
			} else {
				unlink(file->path);
			}
		}
	}
	return 1;
}

// The file with the game's own name first, then by name.
static int byName(const void* a, const void* b) {
	const char* const one = ((const struct ChtFile*) a)->name;
	const char* const two = ((const struct ChtFile*) b)->name;
	int const own = !strcmp(two, app.gameName) - !strcmp(one, app.gameName);
	return own ? own : strcmp(one, two);
}

static void list(void) {
	forget();
	char zip[PATH_SIZE];
	dataPath(zip, sizeof(zip), "cheat-database.zip");
	struct Name game;
	nameOf(app.gameName, &game);
	file_archive_transfer_t transfer = { .type = ARCHIVE_TRANSFER_INIT };
	struct archive_extract_userdata user = { .cb_data = &game };
	bool fine = true;
	while (!file_archive_parse_file_iterate(&transfer, &fine, zip, NULL, each, &user)) {
	}
	if (fileCount) {
		qsort(files, (size_t) fileCount, sizeof(*files), byName);
	}
	listed = true;
}

static int count(const char* name, const char* extensions, const uint8_t* data, unsigned mode, uint32_t packed, uint32_t size, uint32_t crc,
                 struct archive_extract_userdata* user) {
	(void) name, (void) extensions, (void) data, (void) mode, (void) packed, (void) size, (void) crc;
	++*(int*) user->cb_data;
	return 1;
}

// On a worker thread. The copy there is stays unless a whole one came.
static int download(void* unused) {
	(void) unused;
	char zip[PATH_SIZE], fresh[PATH_SIZE];
	dataPath(zip, sizeof(zip), "cheat-database.zip");
	dataPath(fresh, sizeof(fresh), "cheat-database-new.zip");
	downloaded = httpDownload(DATABASE_URL, fresh) == 200;
	if (downloaded) {
		int entries = 0;
		file_archive_transfer_t transfer = { .type = ARCHIVE_TRANSFER_INIT };
		struct archive_extract_userdata user = { .cb_data = &entries };
		bool fine = true;
		while (!file_archive_parse_file_iterate(&transfer, &fine, fresh, NULL, count, &user)) {
		}
		downloaded = fine && entries && !rename(fresh, zip);
	}
	if (!downloaded) {
		unlink(fresh);
	}
	SDL_AtomicSet(&state, DONE);
	return 0;
}

static void downloadRow(int argument, int delta) {
	(void) argument;
	if (delta || SDL_AtomicGet(&state) != IDLE) {
		return;
	}
	if (!httpPrepare()) {
		osd("Can't download: libcurl isn't there");
		return;
	}
	SDL_AtomicSet(&state, RUNNING);
	SDL_Thread* const thread = SDL_CreateThread(download, "cheat database", NULL);
	if (!thread) {
		SDL_AtomicSet(&state, IDLE);
		osd("Can't download the cheat database");
		return;
	}
	SDL_DetachThread(thread);
}

// While it downloads, a row saying so and its progress. True while it does.
static bool showDownload(void) {
	int const now = SDL_AtomicGet(&state);
	if (now == DONE) {
		SDL_AtomicSet(&state, IDLE);
		time_t when;
		listed = false;
		osd(downloaded ? "Cheat database downloaded"
		               : hasDatabase(&when) ? "Couldn't download the cheat database; the copy there is kept" : "Couldn't download the cheat database");
	}
	if (now != RUNNING) {
		return false;
	}
	int done, all;
	httpProgress(&done, &all);
	char text[100];
	if (all > 0) {
		snprintf(text, sizeof(text), "Downloading Cheats: %.1f of %.1f MB", done / 1024.0, all / 1024.0);
	} else {
		snprintf(text, sizeof(text), "Downloading Cheats: %.1f MB", done / 1024.0);
	}
	osdProgress(text, all > 0 ? (int) ((long long) done * 100 / all) : 0);
	addInfo("Downloading the cheat database...", "");
	return true;
}

// A file's cheats go into the game's own list, switched off.
static void addFile(int which, int delta) {
	if (delta || which >= fileCount) {
		return;
	}
	int const before = cheatCount;
	int const added = cheatListImport(files[which].path);
	if (added < 0) {
		osd("Can't read %s", files[which].name);
		return;
	}
	for (int i = before; i < cheatCount; ++i) {
		cheats[i].enabled = false;
	}
	cheatListApply();
	cheatListSave();
	osd(added == 1 ? "Added 1 cheat" : "Added %d cheats", added);
	popMenu();
}

// A row that only shows a cheat, so a list longer than the screen scrolls to it.
static void cheatRow(int argument, int delta) {
	(void) argument, (void) delta;
}

static void databasePage(void) {
	folders = foldersNow();
	if (!folders || showDownload()) {
		return;
	}
	time_t when;
	bool const have = hasDatabase(&when);
	if (!have) {
		addItem("Download Cheat Database", downloadRow, 0);
		helpFor("Downloads RetroArch's cheats for every game, as its Online Updater does: about 40 MB.");
		return;
	}
	if (!listed) {
		list();
	}
	if (!fileCount) {
		addInfo("RetroArch has no cheats for this game", "");
	}
	static char labels[64][48];
	for (int i = 0; i < fileCount && i < 64; ++i) {
		addHeader(files[i].name);
		snprintf(labels[i], sizeof(labels[i]), files[i].count == 1 ? "Add This Cheat" : "Add These %d Cheats", files[i].count);
		addItem(labels[i], addFile, i);
		helpFor("Adds them to this game's cheats, switched off, for you to switch on.");
		for (int c = 0; c < files[i].count; ++c) {
			addChoice(files[i].names[c], "", cheatRow, 0);
		}
	}
	addHeader("Cheat Database");
	static char day[32];
	struct tm local;
	if (!localtime_r(&when, &local) || !strftime(day, sizeof(day), "%d %b %Y", &local)) {
		day[0] = '\0';
	}
	addChoice("Download Again", day, downloadRow, 0);
	helpFor("Downloads RetroArch's newest cheats, about 40 MB. The copy there is stays if that fails.");
}

static void openDatabase(int argument, int delta) {
	(void) argument;
	if (!delta) {
		listed = false;
		pushMenu(databasePage, "RetroArch Cheats");
	}
}

void cheatDatabaseRow(void) {
	if (appHooks.cheatRows || !foldersNow()) {
		return;
	}
	addItem("RetroArch Cheats...", openDatabase, 0);
	helpFor("The cheats RetroArch's database has for this game, to download and add to its list.");
}

void cheatDatabaseForget(void) {
	forget();
}
