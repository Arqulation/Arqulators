/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// What an emulator's own app tells the shared app about its games (app-hooks.h), as far as a game's
// file shows it: which console's achievements and cheats it has, how its hash is made, and what its
// discs are called.

#include "app-hooks.h"
#include "rc_consoles.h"
#include "rc_hash.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// The game's kind: its file's extension, or in an archive that of the file the core takes, and that
// file's name there. Asked each frame a menu shows, so an archive is opened once a game.
static struct {
	char path[PATH_SIZE];
	char kind[16];
	char inside[PATH_SIZE];
	bool archived;
	bool pcfx;
} game;

static bool oneOf(const char* list, const char* extension) {
	size_t const length = strlen(extension);
	for (const char* at = list; *at; at += strcspn(at, "|"), at += *at == '|') {
		if (length && strcspn(at, "|") == length && !strncasecmp(at, extension, length)) {
			return true;
		}
	}
	return false;
}

#define DISCS "cue|chd|ccd|iso|m3u|gdi|cdi|pbp|mds|ecm"

// Whether the disc is a PC-FX's: its first data track starts by saying so.
static bool discIsPcfx(void) {
	void* const track = appDiscReader.open_track(app.gamePath, RC_HASH_CDTRACK_FIRST_DATA);
	char start[2048] = "";
	if (track) {
		appDiscReader.read_sector(track, appDiscReader.first_track_sector(track), start, sizeof(start));
		appDiscReader.close_track(track);
	}
	return !memcmp(start, "PC-FX:Hu_CD-ROM", 15);
}

static const char* kind(void) {
	if (!strcmp(game.path, app.gamePath)) {
		return game.kind;
	}
	memset(&game, 0, sizeof(game));
	snprintf(game.path, sizeof(game.path), "%s", app.gamePath);
	snprintf(game.kind, sizeof(game.kind), "%s", path_get_extension(game.path));
	struct string_list* const list = APP_ARCHIVED[0] && path_is_compressed_file(game.path) ? file_archive_get_file_list(game.path, APP_ARCHIVED) : NULL;
	size_t which = 0;
	// A disc's sheet before its tracks
	for (size_t i = 0; list && i < list->size; ++i) {
		if (oneOf(DISCS, path_get_extension(list->elems[i].data))) {
			which = i;
			break;
		}
	}
	if (list && list->size) {
		snprintf(game.kind, sizeof(game.kind), "%s", path_get_extension(list->elems[which].data));
		snprintf(game.inside, sizeof(game.inside), "%s", list->elems[which].data);
		game.archived = true;
	}
	if (list) {
		string_list_free(list);
	}
	if (!strcmp(CORE_ID, "arq_pce") && oneOf(DISCS, game.kind)) {
		game.pcfx = discIsPcfx();
	}
	return game.kind;
}

// Whether the game is in a folder with one of these names ("intellivision|intv").
static bool inFolder(const char* names) {
	const char* at = app.gamePath;
	for (const char* slash; (slash = strchr(at, '/')); at = slash + 1) {
		char folder[NAME_SIZE];
		snprintf(folder, sizeof(folder), "%.*s", (int) (slash - at), at);
		if (oneOf(names, folder)) {
			return true;
		}
	}
	return false;
}

// Each core's consoles by the game's kind (NULL for all it has); the first that fits. Those not here
// have no achievements, or tell their consoles apart below.
static const struct {
	const char* core;
	const char* kinds;
	uint32_t console;
} consoles[] = {
	{ "arq_3do", NULL, RC_CONSOLE_3DO },
	{ "arq_cade", NULL, RC_CONSOLE_ARCADE },
	{ "arq_cmdr", NULL, RC_CONSOLE_COMMODORE_64 },
	{ "arq_dc", NULL, RC_CONSOLE_DREAMCAST },
	{ "arq_dos", NULL, RC_CONSOLE_MS_DOS },
	{ "arq_gba", "gba|gba2", RC_CONSOLE_GAMEBOY_ADVANCE },
	{ "arq_gba", "gb|gbc|gb2", RC_CONSOLE_GAMEBOY },
	{ "arq_gba", "duck", RC_CONSOLE_MEGADUCK },
	{ "arq_gen", "md|gen|smd|bin", RC_CONSOLE_MEGA_DRIVE },
	{ "arq_gen", "32x", RC_CONSOLE_SEGA_32X },
	{ "arq_gen", "cue|chd|iso|m3u", RC_CONSOLE_SEGA_CD },
	{ "arq_gen", "sms", RC_CONSOLE_MASTER_SYSTEM },
	{ "arq_gen", "gg", RC_CONSOLE_GAME_GEAR },
	{ "arq_gen", "sg|sc", RC_CONSOLE_SG1000 },
	{ "arq_gen", "col", RC_CONSOLE_COLECOVISION },
	{ "arq_jag", "cue|chd", RC_CONSOLE_ATARI_JAGUAR_CD },
	{ "arq_jag", NULL, RC_CONSOLE_ATARI_JAGUAR },
	{ "arq_mdl", NULL, RC_CONSOLE_ARCADE },
	{ "arq_msx", NULL, RC_CONSOLE_MSX },
	{ "arq_n64", NULL, RC_CONSOLE_NINTENDO_64 },
	{ "arq_neo", NULL, RC_CONSOLE_ARCADE },
	{ "arq_nes", "nes|unf|unif", RC_CONSOLE_NINTENDO },
	{ "arq_nes", "fds", RC_CONSOLE_FAMICOM_DISK_SYSTEM },
	{ "arq_pce", "pce|sgx|hes", RC_CONSOLE_PC_ENGINE },
	{ "arq_pce", DISCS, RC_CONSOLE_PC_ENGINE_CD },
	{ "arq_psx", NULL, RC_CONSOLE_PLAYSTATION },
	{ "arq_sat", NULL, RC_CONSOLE_SATURN },
	// In the Super Game Boy the core gives the Super Nintendo's memory, which a Game Boy game's
	// achievements don't read.
	{ "arq_snes", "sfc|smc|bs|st", RC_CONSOLE_SUPER_NINTENDO },
	{ "arq_vb", NULL, RC_CONSOLE_VIRTUAL_BOY },
	{ "arq_wasm", NULL, RC_CONSOLE_WASM4 },
	{ "arq_z80", NULL, RC_CONSOLE_ZX_SPECTRUM },
};

// arqATR's: by the game's header, else its kind. The 8-bit computers have none.
static uint32_t atari(const uint8_t* data, size_t size) {
	if (data && size >= 10 && !memcmp(data + 1, "ATARI7800", 9)) {
		return RC_CONSOLE_ATARI_7800;
	}
	if ((data && size >= 4 && !memcmp(data, "LYNX", 4)) || oneOf("lnx|lyx|o|bll", kind())) {
		return RC_CONSOLE_ATARI_LYNX;
	}
	return oneOf("a78", kind()) ? RC_CONSOLE_ATARI_7800
		: oneOf("a52", kind()) ? RC_CONSOLE_ATARI_5200
		: oneOf("a26|bin", kind()) && size <= 64 * 1024 ? RC_CONSOLE_ATARI_2600 : RC_CONSOLE_UNKNOWN;
}

// arqMOS's: the Apple II's disks by their kinds, and a Supervision's cartridge by its kind or folder.
// The rest of its systems have none.
static uint32_t mos(void) {
	if (oneOf("do|po|nib|woz|2mg", kind()) || (oneOf("dsk|m3u", kind()) && inFolder("apple2|appleii|apple ii|apple iie|apple - ii|apple2gs|appleiigs|apple iigs|apple - iigs"))) {
		return RC_CONSOLE_APPLE_II;
	}
	return oneOf("sv", kind()) || (oneOf("bin|ws", kind()) && inFolder("supervision|svision|watara supervision")) ? RC_CONSOLE_SUPERVISION : RC_CONSOLE_UNKNOWN;
}

// arqCLSC's: most of its systems' cartridges are .bin files, so the folder says whose.
static uint32_t classic(void) {
	static const struct {
		const char* kinds;
		const char* folders;
		uint32_t console;
	} systems[] = {
		{ "int|luigi", "intellivision|intv|mattel intellivision", RC_CONSOLE_INTELLIVISION },
		{ "chf", "channelf|fairchild channel f|channel f", RC_CONSOLE_FAIRCHILD_CHANNEL_F },
		{ "vec|gam", "vectrex|gce vectrex|milton bradley vectrex", RC_CONSOLE_VECTREX },
		{ "", "odyssey2|o2|videopac|magnavox odyssey2|philips videopac|odyssey 2|videopac+", RC_CONSOLE_MAGNAVOX_ODYSSEY2 },
		{ "", "arcadia|emerson arcadia 2001|arcadia 2001", RC_CONSOLE_ARCADIA_2001 },
		{ "", "vc4000|interton vc 4000|vc 4000", RC_CONSOLE_INTERTON_VC_4000 },
		{ "", "elektor|elektor tv games computer", RC_CONSOLE_ELEKTOR_TV_GAMES_COMPUTER },
		{ "", "cassvisn|epoch cassette vision|cassette vision|cassettevision", RC_CONSOLE_CASSETTEVISION },
		{ "", "scv|scv_pal|epoch super cassette vision|super cassette vision", RC_CONSOLE_SUPER_CASSETTEVISION },
	};
	for (int byFolder = 0; byFolder < 2; ++byFolder) {
		for (size_t i = 0; i < sizeof(systems) / sizeof(*systems); ++i) {
			if (byFolder ? inFolder(systems[i].folders) : oneOf(systems[i].kinds, kind())) {
				return systems[i].console;
			}
		}
	}
	return RC_CONSOLE_UNKNOWN;
}

// A cartridge in an archive that the core opens itself is hashed as its own file, unpacked.
struct Unpacked {
	uint8_t* data;
	size_t size, at;
};

static void* unpackedOpen(const char* path) {
	(void) path;
	char named[PATH_SIZE * 2];
	struct Unpacked* const u = calloc(1, sizeof(*u));
	snprintf(named, sizeof(named), "%s#%s", game.path, game.inside);
	if (u && !(u->data = readGame(named, &u->size))) {
		free(u);
		return NULL;
	}
	return u;
}

static void unpackedSeek(void* file, int64_t offset, int origin) {
	struct Unpacked* const u = file;
	int64_t const at = offset + (origin == SEEK_CUR ? (int64_t) u->at : origin == SEEK_END ? (int64_t) u->size : 0);
	u->at = at < 0 ? 0 : (uint64_t) at > u->size ? u->size : (size_t) at;
}

static int64_t unpackedTell(void* file) {
	return (int64_t) ((struct Unpacked*) file)->at;
}

static size_t unpackedRead(void* file, void* out, size_t bytes) {
	struct Unpacked* const u = file;
	size_t const n = bytes < u->size - u->at ? bytes : u->size - u->at;
	memcpy(out, u->data + u->at, n);
	u->at += n;
	return n;
}

static void unpackedClose(void* file) {
	free(((struct Unpacked*) file)->data);
	free(file);
}

static struct rc_hash_filereader unpackedReader = { unpackedOpen, unpackedSeek, unpackedTell, unpackedRead, unpackedClose };

static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	const char* const now = kind();
	rc_hash_init_custom_filereader(!data && game.archived && !oneOf(DISCS, now) ? &unpackedReader : NULL);
	if (!strcmp(CORE_ID, "arq_atr")) {
		return atari(data, size);
	}
	if (!strcmp(CORE_ID, "arq_avr")) {
		return data && size > 6 && !memcmp(data, "UZEBOX", 6) ? RC_CONSOLE_UZEBOX : RC_CONSOLE_ARDUBOY;
	}
	if (!strcmp(CORE_ID, "arq_clsc")) {
		return classic();
	}
	if (!strcmp(CORE_ID, "arq_mos")) {
		return mos();
	}
	if (!strcmp(CORE_ID, "arq_nds")) {
		return data && size > 0x12 && data[0x12] == 3 ? RC_CONSOLE_NINTENDO_DSI : RC_CONSOLE_NINTENDO_DS;
	}
	if (game.pcfx) {
		return RC_CONSOLE_PCFX;
	}
	for (size_t i = 0; i < sizeof(consoles) / sizeof(*consoles); ++i) {
		if (strcmp(CORE_ID, consoles[i].core) || (consoles[i].kinds && !oneOf(consoles[i].kinds, now))) {
			continue;
		}
		if (consoles[i].console == RC_CONSOLE_GAMEBOY && data && size > 0x143 && data[0x143] & 0x80) {
			return RC_CONSOLE_GAMEBOY_COLOR;
		}
		return consoles[i].console;
	}
	return RC_CONSOLE_UNKNOWN;
}

// An .arduboy package is a zip, and RetroAchievements hashes the files in it. rcheevos reads one only
// from a file, so this gives it the data as one.
static struct Unpacked package;

static void* packageOpen(const char* path) {
	(void) path;
	package.at = 0;
	return &package;
}

static void packageClose(void* file) {
	(void) file;
}

static bool cheevosHash(char hash[33], const uint8_t* data, size_t size) {
	if (strcmp(CORE_ID, "arq_avr") || size < 4 || memcmp(data, "PK\3\4", 4)) {
		return false;
	}
	package = (struct Unpacked) { (uint8_t*) data, size, 0 };
	rc_hash_iterator_t iterator;
	rc_hash_initialize_iterator(&iterator, "game.arduboy", NULL, 0);
	iterator.callbacks.filereader = (rc_hash_filereader_t) { packageOpen, unpackedSeek, unpackedTell, unpackedRead, packageClose };
	bool const made = rc_hash_generate(hash, RC_CONSOLE_ARDUBOY, &iterator);
	rc_hash_destroy_iterator(&iterator);
	return made;
}

static struct AppHooks hooks = {
	.cheevosConsole = cheevosConsole,
	.cheevosHash = cheevosHash,
	.cheevosCdreader = &appDiscReader,
};
const struct AppHooks* coreHooks = &hooks;

void coreHooksStart(void) {
	static const char* const tapes[] = { ".wav", NULL };
	static const char* const gdroms[] = { ".chd", ".gdi", ".cdi", ".cue", ".m3u", ".zip", NULL };
	if (!strcmp(CORE_ID, "arq_atr")) {
		hooks.discMenu = "Disks";
		hooks.disc = "Disk";
	} else if (!strcmp(CORE_ID, "arq_clsc")) {
		hooks.discMenu = "Tapes";
		hooks.disc = "Tape";
		hooks.discFiles = tapes;
	} else if (!strcmp(CORE_ID, "arq_palm")) {
		hooks.discMenu = "Memory Cards";
		hooks.disc = "Memory Card";
	} else if (!strcmp(CORE_ID, "arq_dc")) {
		hooks.cheevosCdreader = &appGdReader;
		hooks.discFiles = gdroms;
	}
}
