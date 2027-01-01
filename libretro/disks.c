/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "disks.h"

#include "files.h"

#include <compat/strl.h>
#include <ctype.h>
#include <dirent.h>
#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

enum { PATH = 4096, HEAD = 16 };

// What can be chosen: two of them may be the sides of one disk
struct Image {
	struct ArqDisk* disk;
	unsigned side;
	char path[PATH];
	char label[256];
};

static retro_environment_t environ_cb;
static retro_log_printf_t log_cb;
static struct DisksGame how;
static struct Image images[DISKS_MOST];
static unsigned count, ofGame, inserted;
static unsigned starter;   // the one of the game's that starts it
static bool out, turned;
static struct ArqDisk* beside[DISKS_MORE_MOST];   // what's in the drives after the first
static unsigned chosen[DISKS_MORE_MOST];         // and what disksBeside asked for
static size_t room;
static char changesPath[PATH];
static uint32_t keptCrc;

static const char stateMagic[] = "ARQDISKS";

static void put32(uint8_t* p, uint32_t v) {
	for (int i = 0; i < 4; i++) {
		p[i] = (uint8_t) (v >> 8 * i);
	}
}

static uint32_t get32(const uint8_t* p) {
	return p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

static struct ArqDisk* openFloppy(const uint8_t* data, size_t size, const char* name) {
	(void) name;
	return arqDiskOpen(data, size);
}

static const struct DisksKind floppies = {
	openFloppy, arqDiskClose, arqDiskChanged, arqDiskChangesSize, arqDiskChangesMost, arqDiskChangesSave, arqDiskChangesLoad,
};

// Whether a choice is the first of its disk's, which stands for it where each disk counts once
static bool owns(unsigned index) {
	for (unsigned i = 0; i < index; i++) {
		if (images[i].disk == images[index].disk) {
			return false;
		}
	}
	return images[index].disk != NULL;
}

// --- Finding them

static bool hasOne(const char* path, const char* extensions) {
	while (*extensions) {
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

bool disksIs(const char* path, const char* extensions) {
	return path && (arqHasExtension(path, "m3u") || hasOne(path, extensions));
}

static bool formatted(struct ArqDisk* disk, unsigned head) {
	for (unsigned c = 0; head < arqDiskHeads(disk) && c < arqDiskCylinders(disk); c++) {
		const struct ArqDiskTrack* const t = arqDiskTrack(disk, c, head);
		for (uint32_t i = 0; i < t->count / 8; i++) {
			if (!t->weak || t->weak[i] != 0xFF) {
				return true;
			}
		}
	}
	return false;
}

static bool addImage(const uint8_t* data, size_t size, const char* path, const char* label) {
	struct ArqDisk* const disk = data && count < DISKS_MOST ? how.kind->open(data, size, path) : NULL;
	if (!disk) {
		return false;
	}
	struct Image* const image = &images[count++];
	image->disk = disk;
	snprintf(image->path, sizeof(image->path), "%s", path);
	const char* const hash = path_get_archive_delim(path);
	snprintf(image->label, sizeof(image->label), "%s", label ? label : path_basename(hash ? hash + 1 : path));
	char* const dot = label ? NULL : strrchr(image->label, '.');
	if (dot) {
		*dot = 0;
	}
	if (how.turns && count < DISKS_MOST && formatted(disk, 1)) {
		struct Image* const other = &images[count++];
		*other = *image;
		other->side = 1;
		size_t const end = strlen(image->label), most = sizeof(image->label) - 10;
		strcpy(image->label + (end < most ? end : most), " - side A");
		strcpy(other->label + (end < most ? end : most), " - side B");
	}
	return true;
}

static void addBlanks(void) {
	for (unsigned i = 0; i < (how.blanks ? how.blanks : 1); i++) {
		addImage(how.blank, how.blankSize, "", i ? "Another blank disk" : "Blank disk to save on");
	}
}

static int byName(const void* a, const void* b) {
	return strcmp(((const struct string_list_elem*) a)->data, ((const struct string_list_elem*) b)->data);
}

// --- A folder as a disk

// A file's name as the disk has it, 8 and 3 capitals: what doesn't fit is cut, what it can't have is _
static void shortName(const char* name, uint8_t to[11]) {
	const char* const dot = strrchr(name, '.');
	memset(to, ' ', 11);
	for (int part = 0; part < 2; part++) {
		const char* from = !part ? name : dot ? dot + 1 : "";
		for (int n = 0; n < (part ? 3 : 8) && *from && (part || from != dot); from++) {
			unsigned char const c = (unsigned char) *from;
			if (c == ' ' || (c & 0xC0) == 0x80) {
				continue;  // (a letter of more than one byte is one _)
			}
			to[8 * part + n++] = isalnum(c) || strchr("!#$%&'()-@^_`{}~", c) ? (uint8_t) toupper(c) : '_';
		}
	}
}

struct FolderFile {
	char name[256];
};

static int byFileName(const void* a, const void* b) {
	return strcmp(((const struct FolderFile*) a)->name, ((const struct FolderFile*) b)->name);
}

static void fatPut(uint8_t* fat, unsigned cluster, unsigned value) {
	uint8_t* const p = fat + cluster * 3 / 2;
	unsigned const both = p[0] | (unsigned) p[1] << 8;
	unsigned const now = cluster & 1 ? (both & 0x00F) | value << 4 : (both & 0xF000) | value;
	p[0] = (uint8_t) now, p[1] = (uint8_t) (now >> 8);
}

// The folder's files on a copy of the blank disk, in their names' order; those that don't fit are left out
static uint8_t* folderDisk(const char* path) {
	const uint8_t* const b = how.blank;
	unsigned const sector = b[11] | (unsigned) b[12] << 8, each = b[13] * sector, fats = b[16], entries = b[17] | (unsigned) b[18] << 8;
	unsigned const reserved = (b[14] | (unsigned) b[15] << 8) * sector, table = (b[22] | (unsigned) b[23] << 8) * sector;
	size_t const root = reserved + (size_t) fats * table, data = root + entries * 32u;
	DIR* const dir = each && data < how.blankSize ? opendir(path) : NULL;
	uint8_t* const disk = dir ? malloc(how.blankSize) : NULL;
	struct FolderFile* const files = disk ? calloc(entries, sizeof(*files)) : NULL;
	unsigned found = 0, used = 0;
	for (struct dirent* e; files && (e = readdir(dir));) {
		if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(files->name)) {
			continue;
		}
		if (found < entries) {
			strcpy(files[found++].name, e->d_name);
		} else if (log_cb) {
			log_cb(RETRO_LOG_WARN, "there's no room on the folder's disk for %s\n", e->d_name);
		}
	}
	if (dir) {
		closedir(dir);
	}
	if (!files) {
		free(disk);
		return NULL;
	}
	memcpy(disk, b, how.blankSize);
	// MSX-DOS 2 tells disks from each other by a number in the boot sector, so each folder has its own
	if (!memcmp(disk + 0x20, "VOL_ID", 6)) {
		uint32_t hash = 2166136261u;
		for (const char* c = path_basename(path); *c; c++) {
			hash = (hash ^ (uint8_t) *c) * 16777619u;
		}
		put32(disk + 0x27, hash & 0x7F7F7F7F);
	}
	qsort(files, found, sizeof(*files), byFileName);
	unsigned const last = (unsigned) ((how.blankSize - data) / each) + 2;
	unsigned next = 2;
	for (unsigned i = 0; i < found; i++) {
		char whole[PATH];
		struct stat about;
		int const length = snprintf(whole, sizeof(whole), "%s/%s", path, files[i].name);
		if (length <= 0 || length >= PATH || stat(whole, &about) || !S_ISREG(about.st_mode)) {
			continue;
		}
		size_t size = 0;
		uint8_t* const from = about.st_size > 0 && (size_t) about.st_size <= (last - next) * (size_t) each ? arqReadFile(whole, &size) : NULL;
		if ((about.st_size && !from) || size > (last - next) * (size_t) each) {
			if (log_cb) {
				log_cb(RETRO_LOG_WARN, "there's no room on the folder's disk for %s\n", files[i].name);
			}
			free(from);
			continue;
		}
		uint8_t* const entry = disk + root + used * 32;
		uint8_t name[11];
		shortName(files[i].name, name);
		// The second of two that come out the same ends in ~1, and so on
		for (unsigned n = 1, at = 0; at < used && n < 100; at++) {
			if (!memcmp(disk + root + at * 32, name, 11)) {
				char tail[8];
				int const long_ = snprintf(tail, sizeof(tail), "~%u", n++);
				int start = 8 - long_;
				while (start > 0 && name[start - 1] == ' ') {
					start--;
				}
				memcpy(name + start, tail, (size_t) long_);
				at = (unsigned) -1;
			}
		}
		memset(entry, 0, 32);
		memcpy(entry, name, 11);
		entry[24] = 0x21;  // (1 January 1980)
		unsigned const clusters = (unsigned) ((size + each - 1) / each);
		entry[26] = (uint8_t) (clusters ? next : 0), entry[27] = (uint8_t) (clusters ? next >> 8 : 0);
		put32(entry + 28, (uint32_t) size);
		if (clusters) {
			memcpy(disk + data + (size_t) (next - 2) * each, from, size);
		}
		for (unsigned c = 0; c < clusters; c++) {
			for (unsigned f = 0; f < fats; f++) {
				fatPut(disk + reserved + f * table, next + c, c + 1 < clusters ? next + c + 1 : 0xFFF);
			}
		}
		next += clusters;
		used++;
		free(from);
	}
	free(files);
	return disk;
}

static unsigned addFolder(const char* path, const char* label) {
	uint8_t* const disk = folderDisk(path);
	bool const good = disk && addImage(disk, how.blankSize, path, label ? label : path_basename(path));
	free(disk);
	return good;
}

// A file, or every disk in an archive (or just the one after #); how many were added
static unsigned addFile(const char* path, const char* label, bool every) {
	unsigned const before = count;
	const char* const hash = path_get_archive_delim(path);
	char archive[PATH];
	snprintf(archive, sizeof(archive), "%.*s", hash ? (int) (hash - path) : (int) strlen(path), path);
	if (!path_is_compressed_file(archive)) {
		size_t size = 0;
		uint8_t* const data = arqReadFile(path, &size);
		addImage(data, size, path, label);
		free(data);
		return count - before;
	}
	struct string_list* const list = file_archive_get_file_list(archive, how.extensions);
	if (list && list->size) {
		qsort(list->elems, list->size, sizeof(*list->elems), byName);
	}
	for (size_t i = 0; list && i < list->size && (every || count == before); i++) {
		if (hash && !every && strcmp(hash + 1, list->elems[i].data)) {
			continue;
		}
		char inner[PATH + 512];
		snprintf(inner, sizeof(inner), "%s#%s", archive, list->elems[i].data);
		void* data = NULL;
		int64_t size = 0;
		if (strlen(inner) < PATH && file_archive_compressed_read(inner, &data, NULL, &size) && size > 0) {
			addImage(data, (size_t) size, inner, label);
		}
		free(data);
	}
	if (list) {
		string_list_free(list);
	}
	return count - before;
}

// An .m3u: a file a line, from the playlist's own folder, with a name for it after a | if it has one
static void addPlaylist(const char* path) {
	size_t size = 0;
	char* const text = (char*) arqReadFile(path, &size);
	char* line = text;
	while (line && *line) {
		size_t const n = strcspn(line, "\r\n");
		char* const next = line + n + (line[n] != 0);
		line[n] = 0;
		line += !strncmp(line, "\xEF\xBB\xBF", 3) ? 3 : 0;
		if (*line && *line != '#' && !(how.others && hasOne(line, how.others))) {
			char* const bar = strchr(line, '|');
			if (bar) {
				*bar = 0;
			}
			char whole[PATH];
			size_t const folder = path_is_absolute(line) ? 0 : (size_t) (path_basename(path) - path);
			int const length = snprintf(whole, sizeof(whole), "%.*s%s", (int) folder, path, line);
			const char* const label = bar && bar[1] ? bar + 1 : NULL;
			size_t const end = strlen(whole);
			if (end > 1 && whole[end - 1] == '/') {
				whole[end - 1] = 0;
			}
			struct stat about;
			bool const isFolder = how.folders && how.blank && !stat(whole, &about) && S_ISDIR(about.st_mode);
			if (length <= 0 || length >= PATH || !(isFolder ? addFolder(whole, label) : addFile(whole, label, false))) {
				if (log_cb) {
					log_cb(RETRO_LOG_WARN, "the playlist's %s isn't a disk\n", line);
				}
			}
		}
		line = next;
	}
	free(text);
}

// Where the number or letter after a word is in a file's name, when it's the first: "(Disk 1", "Side A"
static const char* firstAfter(const char* name, const char* const* words) {
	for (; *words; words++) {
		const char* const found = strstr(name, *words);
		const char* const number = found ? found + strlen(*words) : NULL;
		if (number && (*number == '1' || *number == 'A' || *number == 'a') && !(number[1] >= '0' && number[1] <= '9') &&
			!(number[1] >= 'a' && number[1] <= 'z')) {
			return number;
		}
	}
	return NULL;
}

// The others of a set, beside a file whose name says it's the first disk, or the first side, or both
static void addOthers(const char* path) {
	static const char* const disks[] = { "(Disk ", "(disk ", "(Disc ", "(DISK ", NULL };
	static const char* const sides[] = { "Side ", "side ", "SIDE ", NULL };
	const char* const disk = firstAfter(path_basename(path), disks);
	const char* const side = firstAfter(path_basename(path), sides);
	for (int n = 0; n < (disk ? 9 : 1); n++) {
		bool any = !n;
		for (int s = n ? 0 : 1; s < (side ? 2 : 1); s++) {
			char other[PATH];
			snprintf(other, sizeof(other), "%s", path);
			if (disk) {
				other[disk - path] = (char) (*disk + n);
			}
			if (side) {
				other[side - path] = (char) (*side + s);
			}
			any |= addFile(other, NULL, false) != 0;
		}
		if (!any) {
			break;
		}
	}
}

// --- The state, and the file of what was written

static size_t usedSize(void) {
	size_t used = HEAD;
	for (unsigned i = 0; i < count; i++) {
		used += 4 + (owns(i) ? how.kind->changesSize(images[i].disk) : 0);
	}
	return used;
}

size_t disksStateSize(void) {
	return count ? room : 0;
}

static bool save(uint8_t* p, size_t size) {
	size_t const used = usedSize();
	if (used > size) {
		return false;
	}
	memcpy(p, stateMagic, 8);
	put32(p + 8, inserted | chosen[0] << 8 | chosen[1] << 15 | chosen[2] << 22 | (out ? 0x80000000u : 0));
	put32(p + 12, count);
	uint8_t* at = p + HEAD;
	for (unsigned i = 0; i < count; i++) {
		size_t const one = owns(i) ? how.kind->changesSize(images[i].disk) : 0;
		put32(at, (uint32_t) one);
		if (one && !how.kind->changesSave(images[i].disk, at + 4, one)) {
			return false;
		}
		at += 4 + one;
	}
	memset(at, 0, size - used);
	return true;
}

bool disksSave(void* to) {
	return !count || save(to, room);
}

static bool putBack(const uint8_t* p, size_t size) {
	size_t at = HEAD;
	for (unsigned i = 0; i < count; i++) {
		size_t const one = size - at >= 4 ? get32(p + at) : SIZE_MAX;
		if (one > size - at - 4 || (owns(i) ? !how.kind->changesLoad(images[i].disk, p + at + 4, one) : one != 0)) {
			return false;
		}
		at += 4 + one;
	}
	return true;
}

static void putBeside(unsigned drive, struct ArqDisk* disk) {
	if (beside[drive] != disk) {
		beside[drive] = disk;
		how.insertMore(drive + 1, disk);
	}
}

static void insertNow(void) {
	bool const in = !out && inserted < count;
	struct ArqDisk* const first = in ? images[inserted].disk : NULL;
	// (Out of the others before it's in the first, and into them after it has left)
	for (unsigned d = 0; d < DISKS_MORE_MOST; d++) {
		if (beside[d] && beside[d] == first) {
			putBeside(d, NULL);
		}
	}
	how.insert(first, in ? images[inserted].side : 0);
	unsigned disks = 0;
	struct ArqDisk* now[DISKS_MORE_MOST] = { NULL };
	struct ArqDisk* after = NULL;   // the game's disk after those
	for (unsigned n = 0; n < count; n++) {
		unsigned const i = n < ofGame ? (n + starter) % ofGame : n;
		if (owns(i) && disks++ && disks <= how.more + 1 && !chosen[disks - 2]) {
			now[disks - 2] = images[i].disk;
		} else if (n < ofGame && owns(i) && disks == how.more + 2) {
			after = images[i].disk;
		}
	}
	// (Where the disk that starts gives way to the one that was beside it, the one after that goes there)
	for (unsigned d = 0; d < how.more && how.starts && first; d++) {
		now[d] = now[d] == first ? after : now[d];
	}
	for (unsigned d = 0; d < how.more; d++) {
		now[d] = !chosen[d] ? now[d] : chosen[d] <= count ? images[chosen[d] - 1].disk : NULL;
	}
	for (unsigned d = 0; d < DISKS_MORE_MOST; d++) {
		bool elsewhere = now[d] == first;
		for (unsigned e = 0; e < DISKS_MORE_MOST; e++) {
			// (What's chosen goes before what a drive has by itself)
			elsewhere |= e != d && now[e] == now[d] && (e < d ? !chosen[d] || chosen[e] : !chosen[d] && chosen[e]);
		}
		now[d] = elsewhere ? NULL : now[d];
		if (!now[d] || now[d] != beside[d]) {
			putBeside(d, NULL);
		}
	}
	for (unsigned d = 0; d < DISKS_MORE_MOST; d++) {
		putBeside(d, now[d]);
	}
}

void disksBeside(unsigned drive, unsigned which) {
	if (drive - 1 < DISKS_MORE_MOST && chosen[drive - 1] != (which & 127)) {
		chosen[drive - 1] = which & 127;
		if (count) {
			insertNow();
		}
	}
}

void disksDrives(unsigned more) {
	how.more = !how.insertMore ? 0 : more < DISKS_MORE_MOST ? more : DISKS_MORE_MOST;
	if (count) {
		insertNow();
	}
}

bool disksLoad(const void* from, size_t size) {
	if (!count) {
		return true;
	}
	const uint8_t* const p = from;
	if (size < HEAD || memcmp(p, stateMagic, 8) || get32(p + 12) != count) {
		return false;
	}
	// One that turns out spoilt part of the way leaves them as they were
	size_t const used = usedSize();
	uint8_t* const before = malloc(used);
	if (!before || !save(before, used)) {
		free(before);
		return false;
	}
	bool const good = putBack(p, size);
	if (good) {
		out = get32(p + 8) >> 31;
		inserted = get32(p + 8) & 0xFF;
		for (unsigned d = 0; d < DISKS_MORE_MOST; d++) {
			chosen[d] = how.insertMore ? get32(p + 8) >> (8 + 7 * d) & 127 : 0;
		}
		inserted = inserted <= count ? inserted : 0;
		insertNow();
	} else {
		putBack(before, used);
	}
	free(before);
	return good;
}

static bool anyChanged(void) {
	for (unsigned i = 0; i < count; i++) {
		if (images[i].disk && how.kind->changed(images[i].disk)) {
			return true;
		}
	}
	return false;
}

static void keep(void) {
	if (!changesPath[0] || (!keptCrc && !anyChanged())) {
		return;
	}
	size_t const used = usedSize();
	uint8_t* const p = malloc(used);
	if (p && save(p, used)) {
		put32(p + 8, 0);
		uint32_t const crc = (uint32_t) crc32(0, p, (uInt) used) | 1;
		char part[PATH + 8];
		snprintf(part, sizeof(part), "%s.part", changesPath);
		FILE* const f = crc != keptCrc ? fopen(part, "wb") : NULL;
		if (f) {
			bool good = fwrite(p, 1, used, f) == used;
			good = !fclose(f) && good;
#ifdef _WIN32
			remove(changesPath);
#endif
			if (good && !rename(part, changesPath)) {
				keptCrc = crc;
			} else {
				remove(part);
			}
		}
		if (crc != keptCrc && log_cb) {
			log_cb(RETRO_LOG_WARN, "what was written on the disks couldn't be kept in %s\n", changesPath);
		}
	}
	free(p);
}

// Each disk takes back its own, by its image: a playlist with more of them than before keeps what there was
static void bringBack(void) {
	size_t size = 0;
	uint8_t* const p = changesPath[0] ? arqReadFile(changesPath, &size) : NULL;
	if (p && size >= HEAD && !memcmp(p, stateMagic, 8)) {
		size_t at = HEAD;
		for (uint32_t i = get32(p + 12); i && size - at >= 4; i--) {
			size_t const one = get32(p + at);
			if (one > size - at - 4) {
				break;
			}
			for (unsigned n = 0; one && n < count; n++) {
				if (owns(n) && !how.kind->changed(images[n].disk) && how.kind->changesLoad(images[n].disk, p + at + 4, one)) {
					break;
				}
			}
			at += 4 + one;
		}
		keptCrc = (uint32_t) crc32(0, p, (uInt) size) | 1;
	}
	free(p);
}

void disksFrame(bool turning) {
	if (turned && !turning) {
		keep();
	}
	turned = turning;
}

// --- Disk control

static bool setEject(bool ejected) {
	out = ejected;
	insertNow();
	return true;
}

static bool getEject(void) {
	return out;
}

static unsigned getIndex(void) {
	return inserted;
}

struct ArqDisk* disksGet(unsigned index) {
	return index < count ? images[index].disk : NULL;
}

static bool setIndex(unsigned index) {
	inserted = index < count ? index : count;
	insertNow();
	return true;
}

static unsigned getCount(void) {
	return count;
}

static void dropImage(unsigned index) {
	struct ArqDisk* const disk = images[index].disk;
	memset(&images[index], 0, sizeof(images[index]));
	if (disk && index == inserted) {
		how.insert(NULL, 0);
	}
	for (unsigned i = 0; i < count; i++) {
		if (images[i].disk == disk) {
			return;  // its other side is still there to choose
		}
	}
	for (unsigned d = 0; disk && d < DISKS_MORE_MOST; d++) {
		if (beside[d] == disk) {
			putBeside(d, NULL);
		}
	}
	how.kind->close(disk);
}

static bool replace(unsigned index, const struct retro_game_info* info) {
	if (index >= count) {
		return false;
	}
	keep();
	if (!info) {
		dropImage(index);
		memmove(&images[index], &images[index + 1], (count - index - 1) * sizeof(*images));
		memset(&images[--count], 0, sizeof(*images));
		inserted -= inserted > index;
		starter -= starter > index;
		insertNow();
		return true;
	}
	// The new one is opened after the last, and then put in its place
	unsigned const last = count;
	if (last == DISKS_MOST) {
		return false;
	}
	bool const added = info->path && info->path[0] ? addFile(info->path, NULL, false) : addImage(info->data, info->size, "", "Disk");
	if (!added) {
		return false;
	}
	// (Of an archive's several, or a disk's two sides, the first takes the place and the rest stay at the end)
	unsigned const all = count;
	count = last;
	dropImage(index);
	images[index] = images[last];
	memmove(&images[last], &images[last + 1], (all - last - 1) * sizeof(*images));
	memset(&images[all - 1], 0, sizeof(*images));
	count = all - 1;
	insertNow();
	return true;
}

static bool add(void) {
	if (count == DISKS_MOST) {
		return false;
	}
	memset(&images[count++], 0, sizeof(*images));
	return true;
}

static bool setInitial(unsigned index, const char* path) {
	// (It's asked for before the disks are open, and the game's first disk is what starts it)
	(void) index, (void) path;
	return true;
}

static bool getPath(unsigned index, char* path, size_t length) {
	if (index >= count || !images[index].path[0] || !length) {
		return false;
	}
	strlcpy(path, images[index].path, length);
	return true;
}

static bool getLabel(unsigned index, char* label, size_t length) {
	if (index >= count || !images[index].label[0] || !length) {
		return false;
	}
	strlcpy(label, images[index].label, length);
	return true;
}

static void offer(void) {
	static struct retro_disk_control_ext_callback ext = { setEject, getEject, getIndex, setIndex, getCount, replace, add, setInitial, getPath, getLabel };
	static struct retro_disk_control_callback basic = { setEject, getEject, getIndex, setIndex, getCount, replace, add };
	unsigned version = 0;
	if (environ_cb(RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION, &version) && version >= 1) {
		environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, &ext);
	} else {
		environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE, &basic);
	}
}

// --- Opening and closing

bool disksOpen(retro_environment_t environment, retro_log_printf_t log, const struct retro_game_info* game, const struct DisksGame* with) {
	disksClose();
	environ_cb = environment;
	log_cb = log;
	how = *with;
	if (!how.kind) {
		how.kind = &floppies;
	} else {
		how.turns = false;
	}
	disksDrives(how.more);
	const char* const path = game->path ? game->path : "";
	const char* const hash = path_get_archive_delim(path);
	bool byItself = false;   // (an archive's first file, named by a frontend that wasn't asked for it)
	bool const picked = hash && !(environ_cb(ARQ_ENVIRONMENT_GET_ARCHIVE_UNPICKED, &byItself) && byItself);
	char first[PATH] = "";
	if (how.blankAlone) {
		addBlanks();
		how.blank = NULL;
	} else if (arqHasExtension(path, "m3u")) {
		addPlaylist(path);
	} else if (path[0] && addFile(path, NULL, true)) {
		// The one picked in an archive is put in first, and the next after it in the next drive
		for (unsigned i = 0; picked && i < count; i++) {
			const char* const inner = path_get_archive_delim(images[i].path);
			if (inner && !strcmp(inner, hash)) {
				inserted = starter = i;
				break;
			}
		}
		unsigned most = 0;
		for (unsigned i = 0; !picked && how.starts && i < count; i++) {
			unsigned const good = owns(i) ? how.starts(images[i].disk, images[i].label) : 0;
			if (good > most) {
				most = good;
				inserted = starter = i;
			}
		}
		if (count == 1 || (count == 2 && !owns(1))) {
			snprintf(first, sizeof(first), "%.*s", hash ? (int) (hash - path) : (int) strlen(path), path);
			addOthers(first);
		}
	} else if (game->data && game->size) {
		addImage(game->data, game->size, path, NULL);
	}
	if (!count) {
		return false;
	}
	ofGame = how.blankAlone ? 0 : count;
	if (how.blank) {
		addBlanks();
	}
	// Room in a state for everything on one disk written over, or as much on several
	for (unsigned i = 0; i < count; i++) {
		size_t const most = !owns(i) ? 0 : how.kind->changesMost(images[i].disk, how.cylinders, how.turns ? 2 : how.heads);
		room = most > room ? most : room;
	}
	// (and on each of several blank ones, which a game may fill at once)
	room *= how.blanks > 1 ? how.blanks : 1;
	room += HEAD + DISKS_MOST * 64;
	const char* folder = NULL;
	changesPath[0] = 0;
	if (path[0] && environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &folder) && folder && *folder) {
		char name[PATH];
		snprintf(name, sizeof(name), "%.*s", hash ? (int) (hash - path) : (int) strlen(path), path);
		char* const base = (char*) path_basename(name);
		char* const dot = strrchr(base, '.');
		if (dot) {
			*dot = 0;
		}
		int const length = snprintf(changesPath, sizeof(changesPath), "%s/%s.disks", folder, base);
		changesPath[0] = length > 0 && length < PATH ? changesPath[0] : 0;
	}
	bringBack();
	insertNow();
	offer();
	return true;
}

void disksClose(void) {
	if (count) {
		keep();
		disksForget();
	}
}

void disksForget(void) {
	if (!count) {
		return;
	}
	how.insert(NULL, 0);
	for (unsigned d = 0; d < DISKS_MORE_MOST; d++) {
		putBeside(d, NULL);
		chosen[d] = 0;
	}
	for (unsigned i = count; i--;) {
		if (owns(i)) {
			how.kind->close(images[i].disk);
		}
	}
	memset(images, 0, sizeof(images));
	count = ofGame = inserted = starter = 0;
	out = turned = false;
	room = 0;
	keptCrc = 0;
	changesPath[0] = 0;
}

unsigned disksCount(void) {
	return ofGame;
}
