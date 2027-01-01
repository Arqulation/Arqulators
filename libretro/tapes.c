/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "tapes.h"

#include "files.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PATH = 4096, RECORD_ROOM = 128 << 10, SAMPLES_ROOM = 1 << 20 };

static struct {
	struct ArqTape* tape;
	char name[256];
} tapes[TAPES_MOST];
static unsigned count, current;
static bool out;
static struct TapesGame how;

// The blank tape: which it is of all (0 for none), its file, and the changes that its tape and its file have
static struct ArqTapeRecord record;
static struct ArqTape* recorded;
static unsigned blank;
static uint32_t openedAt, keptAt;
static char keptPath[PATH];

static bool hasOne(const char* path, const char* extensions) {
	while (extensions && *extensions) {
		size_t const n = strcspn(extensions, "|");
		char one[16];
		snprintf(one, sizeof(one), "%.*s", (int) n, extensions);
		if (arqHasExtension(path, one)) {
			return true;
		}
		extensions += n + (extensions[n] != 0);
	}
	return false;
}

static void add(const char* path, const uint8_t* data, size_t size) {
	struct ArqTape* tape = data && count < TAPES_MOST ? arqTapeOpen(data, size) : NULL;
	if (tape && !how.sampleHz && !arqTapeToPulses(tape)) {
		arqTapeClose(tape);
		tape = NULL;
	}
	if (tape) {
		const char* const inner = path_get_archive_delim(path);
		snprintf(tapes[count].name, sizeof(tapes[count].name), "%s", path_basename(inner ? inner + 1 : path));
		tapes[count++].tape = tape;
	}
}

static int byName(const void* a, const void* b) {
	return strcmp(((const struct string_list_elem*) a)->data, ((const struct string_list_elem*) b)->data);
}

// An archive's tapes, by their names
static void addArchive(const char* path) {
	struct string_list* const files = file_archive_get_file_list(path, NULL);
	bool other = !files;
	for (size_t i = 0; files && i < files->size; i++) {
		other |= hasOne(files->elems[i].data, how.others);
	}
	if (files && files->size) {
		qsort(files->elems, files->size, sizeof(*files->elems), byName);
	}
	for (size_t i = 0; !other && i < files->size; i++) {
		char inner[PATH + 512];
		snprintf(inner, sizeof(inner), "%s#%s", path, files->elems[i].data);
		void* data = NULL;
		int64_t size = 0;
		if (hasOne(files->elems[i].data, how.extensions) && file_archive_compressed_read(inner, &data, NULL, &size) && size > 0) {
			add(inner, data, (size_t) size);
		}
		free(data);
	}
	if (files) {
		string_list_free(files);
	}
}

// How many were added
static unsigned addFile(const char* path) {
	unsigned const before = count;
	if (path_is_compressed_file(path) && !path_get_archive_delim(path)) {
		addArchive(path);
	} else if (hasOne(path, how.extensions)) {
		size_t size = 0;
		uint8_t* const data = arqReadFile(path, &size);
		add(path, data, size);
		free(data);
	}
	return count - before;
}

// An .m3u: a file a line, from the playlist's own folder (a name for it after a | isn't used)
static void addPlaylist(const char* path) {
	size_t size = 0;
	char* const text = (char*) arqReadFile(path, &size);
	char* line = text;
	while (line && *line) {
		size_t const n = strcspn(line, "\r\n");
		char* const next = line + n + (line[n] != 0);
		line[n] = 0;
		line += !strncmp(line, "\xEF\xBB\xBF", 3) ? 3 : 0;
		if (*line && *line != '#') {
			line[strcspn(line, "|")] = 0;
			char whole[PATH];
			size_t const folder = path_is_absolute(line) ? 0 : (size_t) (path_basename(path) - path);
			int const length = snprintf(whole, sizeof(whole), "%.*s%s", (int) folder, path, line);
			if (length > 0 && length < PATH) {
				addFile(whole);
			}
		}
		line = next;
	}
	free(text);
}

// The others of a set, beside a file whose name says it's the first: "Side A", "(Part 1 of 2)", "Tape1"
static void addOthers(const char* path) {
	static const char* const words[] = { "Side", "side", "SIDE", "Part", "part", "PART", "Tape", "tape", "TAPE" };
	const char* const name = path_basename(path);
	for (size_t w = 0; w < sizeof(words) / sizeof(*words); w++) {
		for (const char* found = strstr(name, words[w]); found; found = strstr(found + 1, words[w])) {
			const char* number = found + strlen(words[w]);
			bool const starts = found == name || !((found[-1] >= 'a' && found[-1] <= 'z') || (found[-1] >= 'A' && found[-1] <= 'Z'));
			bool const spaced = *number == ' ' || *number == '_';
			number += spaced;
			bool const letter = spaced && (*number == 'A' || *number == 'a');
			char const after = *number ? number[1] : 0;
			if (!starts || (*number != '1' && !letter) || (after >= '0' && after <= '9') || (after >= 'a' && after <= 'z') || (after >= 'A' && after <= 'Z')) {
				continue;
			}
			for (int n = 1; n < 9; n++) {
				char other[PATH];
				snprintf(other, sizeof(other), "%s", path);
				other[number - path] = (char) (*number + n);
				if (!addFile(other)) {
					break;
				}
			}
			return;
		}
	}
}

// --- Disk control

static bool blankIn(void) {
	return blank && !out && current == blank;
}

static void reopen(void) {
	struct ArqTape* const before = recorded;
	recorded = arqTapeOpen(record.image, record.size);
	openedAt = record.changes;
	if (blankIn()) {
		how.insertBlank(&record, recorded, true);
	}
	arqTapeClose(before);
}

static void insertNow(void) {
	if (blank && record.changes != openedAt) {
		reopen();
	}
	if (blankIn()) {
		how.insertBlank(&record, recorded, false);
		return;
	}
	if (blank) {
		how.insertBlank(NULL, NULL, false);
	}
	how.insert(tapesIn());
}

static void keep(void) {
	if (!blank || !keptPath[0] || record.changes == keptAt) {
		return;
	}
	size_t size = 0;
	uint8_t* const file = arqRecordFile(&record, &size);
	char part[PATH + 8];
	snprintf(part, sizeof(part), "%s.part", keptPath);
	FILE* const f = file ? fopen(part, "wb") : NULL;
	if (f) {
		bool good = fwrite(file, 1, size, f) == size;
		good = !fclose(f) && good;
#ifdef _WIN32
		if (good) {
			remove(keptPath);
		}
#endif
		if (!good || rename(part, keptPath)) {
			remove(part);
		}
	}
	free(file);
	keptAt = record.changes;   // (a folder that can't be written isn't tried every frame)
}

// After the game's tapes, with what was recorded before
static void addBlank(retro_environment_t environment, const char* path) {
	const char* folder = NULL;
	keptPath[0] = 0;
	bool const samples = tapes[0].tape->samples;
	record = (struct ArqTapeRecord) { .image = malloc(samples ? SAMPLES_ROOM : RECORD_ROOM), .room = samples ? SAMPLES_ROOM : RECORD_ROOM };
	if (!record.image) {
		return;
	}
	if (samples) {
		arqRecordClearSamples(&record, how.sampleHz);
	} else {
		arqRecordClear(&record);
	}
	if (path[0] && environment(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &folder) && folder && *folder) {
		const char* const hash = path_get_archive_delim(path);
		char name[PATH];
		snprintf(name, sizeof(name), "%.*s", hash ? (int) (hash - path) : (int) strlen(path), path);
		char* const base = (char*) path_basename(name);
		char* const dot = strrchr(base, '.');
		if (dot) {
			*dot = 0;
		}
		int const length = snprintf(keptPath, sizeof(keptPath), "%s/%s.saved.%s", folder, base, samples ? "tap" : "t88");
		keptPath[0] = length > 0 && length < PATH ? keptPath[0] : 0;
	}
	size_t size = 0;
	uint8_t* const file = keptPath[0] ? arqReadFile(keptPath, &size) : NULL;
	if (file && !arqRecordOpen(&record, file, size)) {
		keptPath[0] = 0;   // (something else, which isn't to be written over)
	}
	free(file);
	recorded = arqTapeOpen(record.image, record.size);
	openedAt = keptAt = record.changes;
	blank = count;
}

void tapesFrame(bool turning) {
	if (blank && !turning && record.changes != openedAt) {
		reopen();
		keep();
	}
}

static bool setEject(bool ejected) {
	if (out != ejected) {
		out = ejected;
		insertNow();
	}
	return true;
}

static bool getEject(void) {
	return out;
}

static unsigned getIndex(void) {
	return current;
}

static bool setIndex(unsigned index) {
	if (!out || index > count + (blank != 0)) {
		return false;
	}
	current = index;  // (one past the last is none)
	return true;
}

static unsigned getCount(void) {
	return count + (blank != 0);
}

static bool replace(unsigned index, const struct retro_game_info* info) {
	(void) index, (void) info;
	return false;
}

static bool append(void) {
	return false;
}

static bool getName(unsigned index, char* to, size_t size) {
	if (blank && index == blank && size) {
		snprintf(to, size, "Blank tape to save on");
		return true;
	}
	if (index >= count || !size) {
		return false;
	}
	snprintf(to, size, "%s", tapes[index].name);
	return true;
}

static bool getLabel(unsigned index, char* to, size_t size) {
	if (!getName(index, to, size)) {
		return false;
	}
	char* const dot = strrchr(to, '.');
	if (dot) {
		*dot = 0;
	}
	return true;
}

static void offer(retro_environment_t environment) {
	static struct retro_disk_control_ext_callback ext = { .set_eject_state = setEject, .get_eject_state = getEject,
		.get_image_index = getIndex, .set_image_index = setIndex, .get_num_images = getCount, .replace_image_index = replace,
		.add_image_index = append, .get_image_path = getName, .get_image_label = getLabel };
	static struct retro_disk_control_callback basic = { setEject, getEject, getIndex, setIndex, getCount, replace, append };
	unsigned version = 0;
	if (environment(RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION, &version) && version >= 1) {
		environment(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, &ext);
	} else {
		environment(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE, &basic);
	}
}

// --- Opening and closing

bool tapesOpen(retro_environment_t environment, const struct retro_game_info* game, const struct TapesGame* with) {
	tapesClose();
	how = *with;
	const char* const path = game->path ? game->path : "";
	const char* const hash = path_get_archive_delim(path);
	if (arqHasExtension(path, "m3u")) {
		addPlaylist(path);
	} else {
		if (game->data && game->size && hasOne(path, how.extensions)) {
			add(path, game->data, game->size);
		} else if (path[0]) {
			addFile(path);
		}
		if (count == 1) {
			char file[PATH];
			snprintf(file, sizeof(file), "%.*s", hash ? (int) (hash - path) : (int) strlen(path), path);
			addOthers(file);
		}
	}
	if (!count) {
		return false;
	}
	if (how.insertBlank && (tapes[0].tape->serial || (tapes[0].tape->samples && how.sampleHz)) && count < TAPES_MOST) {
		addBlank(environment, path);
	}
	insertNow();
	if (count > 1 || blank) {
		offer(environment);
	}
	return true;
}

void tapesClose(void) {
	if (count) {
		keep();
		if (blank) {
			how.insertBlank(NULL, NULL, false);
		}
		how.insert(NULL);
	}
	arqTapeClose(recorded);
	free(record.image);
	recorded = NULL;
	record.image = NULL;
	blank = 0;
	for (unsigned i = 0; i < count; i++) {
		arqTapeClose(tapes[i].tape);
		tapes[i].tape = NULL;
	}
	count = current = 0;
	out = false;
}

unsigned tapesCount(void) {
	return count;
}

const char* tapesName(unsigned index) {
	return index < count ? tapes[index].name : "";
}

struct ArqTape* tapesIn(void) {
	return blankIn() ? recorded : !out && current < count ? tapes[current].tape : NULL;
}

uint8_t tapesSave(void) {
	return (uint8_t) (current | (out ? 0x80 : 0));
}

bool tapesLoad(uint8_t in) {
	if ((in & 0x7F) > count + (blank != 0)) {
		return false;
	}
	if (in != tapesSave()) {
		current = in & 0x7F;
		out = in >> 7;
		insertNow();
	}
	return true;
}

size_t tapesRecordSize(void) {
	return blank ? sizeof(record.size) + record.room : 0;
}

void tapesRecordSave(void* to) {
	if (blank) {
		memcpy(to, &record.size, sizeof(record.size));
		memcpy((uint8_t*) to + sizeof(record.size), record.image, record.size);
		memset((uint8_t*) to + sizeof(record.size) + record.size, 0, record.room - record.size);
	}
}

bool tapesRecordLoad(const void* from) {
	if (!blank) {
		return true;
	}
	struct ArqTapeRecord in = { .image = (uint8_t*) from + sizeof(in.size), .room = record.room };
	memcpy(&in.size, from, sizeof(in.size));
	if (!arqRecordGood(&in) || !arqRecordHz(&in) != !arqRecordHz(&record)) {
		return false;
	}
	if (in.size != record.size || memcmp(in.image, record.image, in.size)) {
		memcpy(record.image, in.image, in.size);
		record.size = in.size;
		record.changes++;
		reopen();
	}
	return true;
}
