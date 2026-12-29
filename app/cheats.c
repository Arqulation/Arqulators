/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Cheats, a file for each game in ~/.local/share/arq_gba/cheats, in RetroArch's .cht form, so its
// cheat files work here too: cheats = N, then cheatI_desc, cheatI_code and cheatI_enable, and for a
// code with XX or ?? in it, cheatI_fill, the hex digits that go there (which RetroArch passes over).

#include "frontend.h"

#include <rc_consoles.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// The most cheats a file gives: RetroArch's longest list has 30,911.
enum { CHEATS_MOST = 65536 };

struct Cheat* cheats;
int cheatCount;
static int cheatRoom;

// The game's cheat file, by its name, as RetroArch names it.
static void cheatPath(char out[FILE_SIZE]) {
	snprintf(out, FILE_SIZE, "%s/%s.cht", cheatDirectory, app.gameName);
}

// A cheat's code, a copy of the one given.
void cheatSetCode(struct Cheat* c, const char* code) {
	char* const copy = strdup(code);
	if (copy) {
		free(c->code);
		c->code = copy;
	}
}

void cheatListFree(void) {
	for (int i = 0; i < cheatCount; ++i) {
		free(cheats[i].code);
	}
	free(cheats);
	cheats = NULL;
	cheatCount = cheatRoom = 0;
}

// Room for count cheats, the new ones empty; returns the last, or NULL without the memory.
static struct Cheat* growTo(int count) {
	if (count > cheatRoom) {
		int const room = count + count / 2 + 16;
		struct Cheat* grown = realloc(cheats, room * sizeof(*cheats));
		if (!grown) {
			return NULL;
		}
		cheats = grown;
		cheatRoom = room;
	}
	if (count > cheatCount) {
		memset(&cheats[cheatCount], 0, (count - cheatCount) * sizeof(*cheats));
		cheatCount = count;
	}
	return &cheats[count - 1];
}

// RetroArch's database has some descriptions as a web page had them, &amp; for &.
void cheatPlainText(char* text) {
	for (char* p = text; (p = strstr(p, "&amp;")); ++p) {
		memmove(p + 1, p + 5, strlen(p + 5) + 1);
	}
}

// Reads a .cht file's cheats into the list after the first base. Returns false if it can't be read.
static bool readCheats(const char* path, int base) {
	FILE* f = fopen(path, "r");
	if (!f) {
		return false;
	}
	char* line = NULL;
	size_t room = 0;
	while (getline(&line, &room, f) >= 0) {
		int index;
		char field[16];
		char* equals = strchr(line, '=');
		if (!equals || sscanf(line, "cheat%d_%15[a-z]", &index, field) != 2 || index < 0 || index >= CHEATS_MOST) {
			continue;
		}
		char* value = equals + 1 + strspn(equals + 1, " \t\"");
		value[strcspn(value, "\"\r\n")] = '\0';
		struct Cheat* const c = growTo(base + index + 1);
		if (!c) {
			break;
		}
		if (!strcmp(field, "desc")) {
			cheatPlainText(value);
			snprintf(c->description, sizeof(c->description), "%s", value);
		} else if (!strcmp(field, "code")) {
			cheatSetCode(c, value);
		} else if (!strcmp(field, "enable")) {
			c->enabled = !strcmp(value, "true");
		} else if (!strcmp(field, "fill")) {
			snprintf(c->fill, sizeof(c->fill), "%s", value);
		}
	}
	free(line);
	fclose(f);
	return true;
}

// The game's cheats, from its file, as it loads.
void cheatListLoad(void) {
	cheatListFree();
	char path[FILE_SIZE];
	cheatPath(path);
	readCheats(path, 0);
}

// A .cht file's cheats added after the game's; how many, or -1 if it can't be read. The game's own file is
// read again instead, or its cheats would be there twice.
int cheatListImport(const char* path) {
	char own[FILE_SIZE];
	cheatPath(own);
	struct stat a, b;
	if (!stat(path, &a) && !stat(own, &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino) {
		cheatListLoad();
		return cheatCount;
	}
	int const before = cheatCount;
	if (!readCheats(path, before)) {
		return -1;
	}
	// Without a code (RetroArch's own way of writing to memory) there's nothing to give the core
	int kept = before;
	for (int i = before; i < cheatCount; ++i) {
		if (cheats[i].code && cheats[i].code[0]) {
			cheats[kept++] = cheats[i];
		} else {
			free(cheats[i].code);
		}
	}
	cheatCount = kept;
	return cheatCount - before;
}

// The game's cheats to its file; with none, the file goes.
void cheatListSave(void) {
	char path[FILE_SIZE];
	cheatPath(path);
	if (!cheatCount) {
		remove(path);
		return;
	}
	FILE* f = fopen(path, "w");
	if (!f) {
		osd("Can't write %s", path);
		return;
	}
	fprintf(f, "cheats = %d\n\n", cheatCount);
	for (int i = 0; i < cheatCount; ++i) {
		fprintf(f, "cheat%d_desc = \"%s\"\ncheat%d_code = \"%s\"\ncheat%d_enable = %s\n", i, cheats[i].description, i, cheats[i].code ? cheats[i].code : "", i,
		        cheats[i].enabled ? "true" : "false");
		if (cheats[i].fill[0]) {
			fprintf(f, "cheat%d_fill = \"%s\"\n", i, cheats[i].fill);
		}
		fputc('\n', f);
	}
	fclose(f);
}

static bool isFillMark(char c) {
	return c == 'X' || c == 'x' || c == 'Y' || c == 'y' || c == 'Z' || c == 'z' || c == '?';
}

// A run of one mark: XX, YY, ZZ or ??, as long as it is.
static int fillRun(const char* p) {
	int run = 0;
	while (isFillMark(p[run]) && (p[run] | 0x20) == (p[0] | 0x20)) {
		++run;
	}
	return run;
}

// A Mega Drive or 32X Game Genie code (ABCD-EFGH) at the start of one of a cheat's codes, or 0. X, Y and Z
// are letters of it, so nothing in it is to be filled in. Other systems' codes of that shape have only hex
// digits, and there they are marks.
static int genieCode(const char* code, const char* p) {
	if (p != code && !strchr("+; ", p[-1])) {
		return 0;
	}
	for (int i = 0; i < 9; ++i) {
		if (i == 4 ? p[i] != '-' : !isalnum((unsigned char) p[i])) {
			return 0;
		}
	}
	if (p[9] && !strchr("+; ", p[9])) {
		return 0;
	}
	uint32_t const console = cheatConsole();
	return console == RC_CONSOLE_MEGA_DRIVE || console == RC_CONSOLE_SEGA_32X ? 9 : 0;
}

// A template is a hex code (it has a digit or a colon, as no NES Game Genie code does, where X, Y and Z
// are letters of the code) whose only other characters are runs of one mark and separators. Returns its
// longest run, 0 for a code that isn't one.
int cheatFillDigits(const char* code) {
	int longest = 0;
	bool digit = false;
	for (const char* p = code; p && *p;) {
		int const genie = genieCode(code, p);
		if (genie) {
			p += genie;
			continue;
		}
		int const run = fillRun(p);
		if (run) {
			longest = run > longest ? run : longest;
			p += run;
			continue;
		}
		if (isdigit((unsigned char) *p) || *p == ':') {
			digit = true;
		} else if (!isxdigit((unsigned char) *p) && !strchr("+-:;. ", *p)) {
			return 0;
		}
		++p;
	}
	return digit ? longest : 0;
}

// The code with its XX or ?? filled in, to be freed: each run takes the fill's last digits, as many as it has,
// the fill padded with zeros. NULL while it has no fill.
char* cheatFilledCode(const struct Cheat* c) {
	int const digits = cheatFillDigits(c->code);
	if (digits && (!c->fill[0] || digits > 64)) {
		return NULL;
	}
	char* const out = strdup(c->code);
	if (!digits || !out) {
		return out;
	}
	// The fill, zeros before it up to the longest run
	char fill[sizeof(c->fill) + 64];
	size_t const given = strlen(c->fill);
	size_t const pad = (size_t) digits > given ? (size_t) digits - given : 0;
	memset(fill, '0', pad);
	memcpy(fill + pad, c->fill, given + 1);
	size_t const length = pad + given;
	for (char* p = out; *p;) {
		int const genie = genieCode(out, p);
		if (genie) {
			p += genie;
			continue;
		}
		int const run = fillRun(p);
		for (int k = 0; k < run; ++k) {
			p[k] = fill[length - run + k];
		}
		p += run ? run : 1;
	}
	return out;
}

// The core takes the enabled ones, their XX or ?? filled in (one without its fill waits); none in
// hardcore mode.
void cheatListApply(void) {
	if (!app.loaded) {
		return;
	}
	retro_cheat_reset();
	for (int i = 0; i < cheatCount && !cheevosHardcore(); ++i) {
		char* const code = cheats[i].enabled && cheats[i].code && cheats[i].code[0] ? cheatFilledCode(&cheats[i]) : NULL;
		if (code) {
			retro_cheat_set(i, true, code);
			free(code);
		}
	}
}

// A new cheat, turned on.
void cheatListAdd(const char* description, const char* code) {
	struct Cheat* c = growTo(cheatCount + 1);
	if (c) {
		snprintf(c->description, sizeof(c->description), "%s", description);
		cheatSetCode(c, code);
		c->enabled = true;
	}
}

void cheatListRemove(int index) {
	if (index >= 0 && index < cheatCount) {
		free(cheats[index].code);
		memmove(&cheats[index], &cheats[index + 1], (cheatCount - index - 1) * sizeof(*cheats));
		--cheatCount;
	}
}
