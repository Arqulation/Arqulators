/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// diskstest <folder>: libretro/disks.h with a pretend frontend: a playlist, a set's others found beside its
// first, changing disks, writes that come back after closing, save states, and spoilt ones.
#include "disks.h"
#include "files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static int failures;
#define CHECK(x) do { if (!(x)) { failures++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static const char* folder;
static struct retro_disk_control_ext_callback control;
static struct ArqDisk* in;
static unsigned facing;
static uint8_t image[720 * 1024];

static bool unpicked;

static bool RETRO_CALLCONV environment(unsigned command, void* data) {
	switch (command) {
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**) data = folder; return true;
	case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION: *(unsigned*) data = 1; return true;
	case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE: control = *(struct retro_disk_control_ext_callback*) data; return true;
	case ARQ_ENVIRONMENT_GET_ARCHIVE_UNPICKED: *(bool*) data = unpicked; return unpicked;
	default: return false;
	}
}

static void insert(struct ArqDisk* disk, unsigned side) {
	in = disk;
	facing = side;
}

static struct ArqDisk* more[4];
static int moves;

static void insertMore(unsigned drive, struct ArqDisk* disk) {
	more[drive] = disk;
	moves++;
	CHECK(!disk || disk != in);
}

static void name(char* path, const char* file) {
	snprintf(path, 4096, "%s/%s", folder, file);
}

static void put(const char* file, const void* data, size_t size) {
	char path[4096];
	name(path, file);
	FILE* const f = fopen(path, "wb");
	CHECK(f && fwrite(data, 1, size, f) == size);
	if (f) {
		fclose(f);
	}
}

static void drop(const char* file) {
	char path[4096];
	name(path, file);
	remove(path);
}

static bool start(const char* file) {
	char path[4096];
	name(path, file);
	struct retro_game_info const game = { .path = path };
	struct DisksGame const how = { .extensions = "dsk|di1", .cylinders = 82, .heads = 2, .insert = insert, .blank = image, .blankSize = sizeof(image), .folders = true };
	return disksOpen(environment, NULL, &game, &how);
}

// An archive of three disks, stored as they are
static void putArchive(const char* file, const char* const names[3]) {
	static uint8_t zip[3 * (sizeof(image) + 200)];
	uint8_t ends[600];
	size_t at = 0, end = 0;
	for (int i = 0; i < 3; i++) {
		size_t const length = strlen(names[i]);
		uint32_t const crc = (uint32_t) crc32(0, image, sizeof(image)), size = sizeof(image), start = (uint32_t) at;
		uint8_t h[26] = { 20, 0, 0, 0, 0, 0, 0, 0, 0x21, 0 };
		for (int b = 0; b < 4; b++) {
			h[10 + b] = (uint8_t) (crc >> b * 8);
			h[14 + b] = h[18 + b] = (uint8_t) (size >> b * 8);
		}
		h[22] = (uint8_t) length;
		memcpy(zip + at, "PK\3\4", 4), memcpy(zip + at + 4, h, 26), memcpy(zip + at + 30, names[i], length);
		at += 30 + length;
		memcpy(zip + at, image, sizeof(image));
		at += sizeof(image);
		memset(ends + end, 0, 46);
		memcpy(ends + end, "PK\1\2\24", 5), memcpy(ends + end + 6, h, 26);
		for (int b = 0; b < 4; b++) {
			ends[end + 42 + b] = (uint8_t) (start >> b * 8);
		}
		memcpy(ends + end + 46, names[i], length);
		end += 46 + length;
	}
	uint8_t tail[22] = { 'P', 'K', 5, 6, 0, 0, 0, 0, 3, 0, 3, 0 };
	for (int b = 0; b < 4; b++) {
		tail[12 + b] = (uint8_t) (end >> b * 8);
		tail[16 + b] = (uint8_t) (at >> b * 8);
	}
	memcpy(zip + at, ends, end), memcpy(zip + at + end, tail, sizeof(tail));
	put(file, zip, at + end + sizeof(tail));
}

static int asked, startsAt, startsToo = 9;

static unsigned starts(struct ArqDisk* disk, const char* name) {
	CHECK(disk && strlen(name) == 1);
	int const at = asked++;
	return at == startsAt ? 2 : at == startsToo;
}

static uint8_t firstCell(void) {
	return arqDiskTrack(in, 3, 0)->cells[100];
}

static void writeCell(uint8_t value) {
	CHECK(arqDiskWrite(in, 3, 0, 1600000, &value, 8, 16000));
}

// Every sector of the disk that's in, as a controller finds them: a mark after three 4489s of cells, then bytes
static bool sectors(uint8_t* to) {
	unsigned seen = 0;
	for (unsigned track = 0; track < 160; track++) {
		const struct ArqDiskTrack* const t = arqDiskTrack(in, track / 2, track & 1);
		uint64_t last = 0;
		unsigned sector = 0;
		for (uint32_t i = 0; i < 2 * t->count; i++) {
			#define CELL(n) (t->cells[(n) % t->count / 8] >> (7 - (n) % t->count % 8) & 1u)
			last = last << 1 | CELL(i);
			if ((last & 0xFFFFFFFFFFFFu) != 0x448944894489u) {
				continue;
			}
			uint8_t bytes[513];
			for (unsigned b = 0; b < sizeof(bytes); b++) {
				bytes[b] = 0;
				for (unsigned n = 0; n < 8; n++) {
					bytes[b] = (uint8_t) (bytes[b] << 1 | CELL(i + 2 + 16 * b + 2 * n));
				}
			}
			if (bytes[0] == 0xFE) {
				sector = bytes[3];
			} else if (bytes[0] == 0xFB && sector >= 1 && sector <= 9) {
				memcpy(to + (track * 9 + sector - 1) * 512, bytes + 1, 512);
				seen++;
				sector = 0;
			}
		}
	}
	return seen >= 1440;
}

int main(int argc, char** argv) {
	folder = argc > 1 ? argv[1] : ".";
	static const uint8_t boot[30] = { 0xEB, 0xFE, 0x90, 'T', 'E', 'S', 'T', ' ', ' ', ' ', ' ', 0, 2, 2, 1, 0, 2, 112, 0, 0xA0, 5, 0xF9, 3, 0, 9, 0, 2, 0, 0, 0 };
	memcpy(image, boot, sizeof(boot));
	static const char* const files[] = { "t (Disk 1 of 3).dsk", "t (Disk 2 of 3).dsk", "t (Disk 3 of 3).dsk" };
	for (int i = 0; i < 3; i++) {
		image[5000] = (uint8_t) i;
		put(files[i], image, sizeof(image));
	}
	image[5000] = 99;
	drop("t (Disk 1 of 3).disks"), drop("list.disks");
	static const char list[] = "\xEF\xBB\xBF#EXTM3U\r\nt (Disk 2 of 3).dsk|The second\r\nmissing.dsk\r\nt (Disk 1 of 3).dsk\r\n";
	put("list.m3u", list, sizeof(list) - 1);
	CHECK(disksIs("a/b.M3U", "dsk") && disksIs("a.zip#b.DSK", "di1|dsk") && !disksIs("a.rom", "di1|dsk"));

	CHECK(start("list.m3u") && disksCount() == 2 && control.get_num_images() == 3);
	char label[64];
	CHECK(control.get_image_label(0, label, sizeof(label)) && !strcmp(label, "The second"));
	CHECK(control.get_image_label(1, label, sizeof(label)) && !strcmp(label, "t (Disk 1 of 3)"));
	disksClose();
	CHECK(!in && !disksStateSize());

	CHECK(start(files[0]) && disksCount() == 3 && in && control.get_image_index() == 0);
	struct ArqDisk* const first = in;
	size_t const size = disksStateSize();
	uint8_t* const before = malloc(size);
	uint8_t* const after = malloc(size);
	uint8_t* const again = malloc(size);
	CHECK(before && after && again && disksSave(before));
	uint8_t const was = firstCell(), now = (uint8_t) (was ^ 0x44);
	writeCell(now);
	CHECK(firstCell() == now);
	CHECK(control.set_eject_state(true) && !in && control.set_image_index(2) && control.set_eject_state(false) && in && in != first);
	writeCell((uint8_t) (was ^ 0x11));
	CHECK(disksStateSize() == size && disksSave(after) && disksLoad(before, size) && in == first && firstCell() == was);
	CHECK(disksLoad(after, size) && in != first && firstCell() == (uint8_t) (was ^ 0x11) && disksSave(again) && !memcmp(after, again, size));
	// Spoilt states: refused with nothing changed, or taken whole
	uint32_t seed = 7;
	for (int i = 0; i < 3000; i++) {
		seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
		size_t const at = seed % (i & 1 ? 64 : 30000);
		uint8_t const old = after[at];
		after[at] = (uint8_t) (seed >> 24);
		disksLoad(after, i % 7 ? size : seed % size);
		after[at] = old;
	}
	CHECK(disksLoad(after, size) && disksSave(again) && !memcmp(after, again, size));
	disksFrame(true);
	disksFrame(false);
	CHECK(control.set_image_index(0) && firstCell() == now);
	disksClose();

	// What was written comes back, and by the disk rather than its place
	CHECK(start(files[0]) && firstCell() == now && control.set_image_index(2) && firstCell() == (uint8_t) (was ^ 0x11));
	CHECK(control.set_image_index(1) && firstCell() == was);
	char path[4096];
	name(path, files[1]);
	struct retro_game_info const other = { .path = path };
	CHECK(control.add_image_index() && control.replace_image_index(4, &other) && control.get_num_images() == 5 && control.set_image_index(4) && in);
	CHECK(control.replace_image_index(4, NULL) && control.get_num_images() == 4 && !in);
	disksClose();
	CHECK(!start("missing.dsk"));

	// Three drives: the next disks are in the others, but for the one that's in the first
	name(path, files[0]);
	struct DisksGame const three = { .extensions = "dsk", .cylinders = 82, .heads = 2, .insert = insert, .more = 2, .insertMore = insertMore };
	CHECK(disksOpen(environment, NULL, &other, &three) && in && more[1] && more[2] && more[1] != more[2] && !more[3] && moves == 2);
	struct ArqDisk* const second = more[1];
	struct ArqDisk* const third = more[2];
	CHECK(control.set_eject_state(true) && !in && more[1] == second && control.set_image_index(1) && more[1] == second && moves == 2);
	CHECK(control.set_eject_state(false) && in == second && !more[1] && more[2] == third && moves == 3);
	CHECK(control.set_image_index(2) && in == third && more[1] == second && !more[2]);
	disksDrives(1);
	CHECK(in == third && more[1] == second && !more[2]);
	// And the player's choice for the second
	struct ArqDisk* const one = in;
	CHECK(control.set_image_index(0));
	disksBeside(1, 3);
	CHECK(more[1] == one && in != one);
	uint8_t* const chose = malloc(disksStateSize());
	CHECK(chose && disksSave(chose) && control.set_image_index(2) && in == one && !more[1]);
	disksBeside(1, DISKS_NONE);
	CHECK(control.set_image_index(1) && !more[1] && disksLoad(chose, disksStateSize()) && in != one && more[1] == one);
	free(chose);
	disksBeside(1, 9);
	CHECK(!more[1]);
	disksDrives(2);
	disksBeside(1, 3);
	CHECK(more[1] == third && !more[2]);
	disksBeside(1, 0);
	CHECK(more[1] == second && more[2] == third && control.set_image_index(2));
	disksDrives(9);
	CHECK(control.set_image_index(0) && more[1] == second && more[2] == third && !more[3]);
	CHECK(control.replace_image_index(1, NULL) && more[1] == third && !more[2]);
	disksClose();
	CHECK(!in && !more[1] && !more[2]);

	// A drive with one head: both sides to choose from, one disk; and a file for each side
	struct DisksGame const turned = { .extensions = "dsk", .cylinders = 82, .heads = 1, .turns = true, .insert = insert };
	name(path, files[2]);
	CHECK(disksOpen(environment, NULL, &other, &turned) && disksCount() == 2 && control.get_num_images() == 2 && facing == 0);
	CHECK(control.get_image_label(1, label, sizeof(label)) && !strcmp(label, "t (Disk 3 of 3) - side B"));
	struct ArqDisk* const both = in;
	size_t const turnedSize = disksStateSize();
	CHECK(control.set_image_index(1) && in == both && facing == 1 && turnedSize > arqDiskChangesMost(in, 82, 2));
	uint8_t* const state = malloc(turnedSize);
	uint8_t const back = 0xA5;
	CHECK(arqDiskWrite(in, 3, 1, 1600000, &back, 8, 16000) && state && disksSave(state));
	CHECK(control.set_image_index(0) && facing == 0 && disksLoad(state, turnedSize) && facing == 1);
	CHECK(control.replace_image_index(0, NULL) && in == both && facing == 1 && control.get_num_images() == 1);
	CHECK(control.add_image_index() && control.replace_image_index(1, &other) && control.get_num_images() == 3);
	disksClose();
	free(state);
	drop("t (Disk 3 of 3).disks");
	static const char* const sides[] = { "u (Disk 1 Side A).dsk", "u (Disk 1 Side B).dsk", "u (Disk 2 Side A).dsk", "u (Disk 2 Side B).dsk" };
	for (int i = 0; i < 4; i++) {
		put(sides[i], image, sizeof(image));
	}
	CHECK(start(sides[0]) && disksCount() == 4 && control.get_image_label(3, label, sizeof(label)) && !strcmp(label, "u (Disk 2 Side B)"));
	disksClose();
	for (int i = 0; i < 4; i++) {
		drop(sides[i]);
	}
	name(path, "game.rom");
	struct DisksGame const alone = { .extensions = "dsk", .cylinders = 82, .heads = 2, .insert = insert, .blank = image, .blankSize = sizeof(image), .blankAlone = true };
	CHECK(disksOpen(environment, NULL, &other, &alone) && !disksCount() && control.get_num_images() == 1 && in);
	writeCell(now);
	disksClose();
	CHECK(disksOpen(environment, NULL, &other, &alone) && firstCell() == now);
	size_t const forOne = disksStateSize();
	disksClose();
	// Two of them, one in each drive, each with its own changes, and room in a state for both written over
	struct DisksGame pair = alone;
	pair.blanks = 2;
	pair.more = 1;
	pair.insertMore = insertMore;
	CHECK(disksOpen(environment, NULL, &other, &pair) && !disksCount() && control.get_num_images() == 2 && in && more[1] && more[1] != in && firstCell() == now);
	CHECK(disksStateSize() > forOne * 3 / 2);
	disksClose();
	// Opened with another blank disk only for a look, it keeps the first one's changes
	static uint8_t unlike[sizeof(image)];
	memcpy(unlike, image, sizeof(image));
	unlike[6000] ^= 1;
	struct DisksGame const look = { .extensions = "dsk", .cylinders = 82, .heads = 2, .insert = insert, .blank = unlike, .blankSize = sizeof(unlike), .blankAlone = true };
	CHECK(disksOpen(environment, NULL, &other, &look) && firstCell() != now);
	disksForget();
	CHECK(!in && disksOpen(environment, NULL, &other, &alone) && firstCell() == now);
	disksClose();
	drop("game.disks");
	for (int i = 0; i < 3; i++) {
		drop(files[i]);
	}
	// An archive starts with the first that can, the next goes in the drive after, and the choices stay in order
	static const char* const inside[] = { "b.dsk", "a.dsk", "c.dsk" };
	putArchive("z.zip", inside);
	struct DisksGame able = { .extensions = "dsk", .cylinders = 82, .heads = 2, .insert = insert, .more = 1, .insertMore = insertMore, .starts = starts, .blank = image, .blankSize = sizeof(image) };
	static const unsigned puts[][3] = { { 0, 0, 1 }, { 1, 1, 2 }, { 2, 2, 0 }, { 9, 0, 1 } };
	name(path, "z.zip");
	for (int i = 0; i < 4; i++) {
		asked = 0, startsAt = (int) puts[i][0];
		CHECK(disksOpen(environment, NULL, &other, &able) && disksCount() == 3 && control.get_num_images() == 4);
		CHECK(in && in == disksGet(puts[i][1]) && more[1] == disksGet(puts[i][2]) && control.get_image_index() == puts[i][1]);
		CHECK(control.get_image_label(0, label, sizeof(label)) && !strcmp(label, "a"));
		// Its second goes in the first drive: its third goes where that was, and all's as before when the first is back
		CHECK(control.set_eject_state(true) && control.set_image_index(puts[i][2]) && control.set_eject_state(false));
		CHECK(in == disksGet(puts[i][2]) && more[1] == disksGet(3 - puts[i][1] - puts[i][2]));
		CHECK(control.set_eject_state(true) && control.set_image_index(puts[i][1]) && control.set_eject_state(false));
		CHECK(in == disksGet(puts[i][1]) && more[1] == disksGet(puts[i][2]));
		disksClose();
	}
	// Of two, the one that's more likely
	name(path, "z.zip");
	asked = 0, startsAt = 2, startsToo = 0;
	CHECK(disksOpen(environment, NULL, &other, &able) && in == disksGet(2) && more[1] == disksGet(0));
	disksClose();
	startsToo = 9;
	// One the frontend picked goes before that, and a machine that doesn't say starts with the first
	asked = 0, startsAt = 1;
	name(path, "z.zip#c.dsk");
	CHECK(disksOpen(environment, NULL, &other, &able) && in == disksGet(2) && more[1] == disksGet(0) && !asked);
	disksClose();
	// (its first side, when the player turns the disk over)
	able.turns = true;
	CHECK(disksOpen(environment, NULL, &other, &able) && disksCount() == 6 && in == disksGet(4) && control.get_image_index() == 4 && !facing);
	disksClose();
	able.turns = false;
	// But one that the app only named as the archive's first wasn't picked
	unpicked = true;
	asked = 0, startsAt = 1;
	CHECK(disksOpen(environment, NULL, &other, &able) && in == disksGet(1) && more[1] == disksGet(2) && asked);
	disksClose();
	unpicked = false;
	// A # in the archive's own name isn't where its file starts
	putArchive("z #1.zip", inside);
	name(path, "z #1.zip#b.dsk");
	CHECK(disksOpen(environment, NULL, &other, &able) && disksCount() == 3 && in == disksGet(1) && more[1] == disksGet(2));
	disksClose();
	drop("z #1.zip"), drop("z #1.disks");
	able.starts = NULL;
	name(path, "z.zip");
	CHECK(disksOpen(environment, NULL, &other, &able) && in == disksGet(0) && more[1] == disksGet(1));
	// Taking away one before it leaves it the one that starts
	disksClose();
	able.starts = starts;
	asked = 0;
	CHECK(disksOpen(environment, NULL, &other, &able) && control.replace_image_index(0, NULL) && in == disksGet(0) && more[1] == disksGet(1));
	disksClose();
	drop("z.zip"), drop("z.disks");
	// A playlist's CD is left to the core
	put("list.m3u", "game.cue\nq.dsk\n", 15);
	put("q.dsk", image, sizeof(image));
	name(path, "list.m3u");
	struct DisksGame beside = three;
	beside.others = "cue|chd";
	put("game.cue", image, sizeof(image));
	CHECK(disksOpen(environment, NULL, &other, &three) && disksCount() == 2);
	disksClose();
	CHECK(disksOpen(environment, NULL, &other, &beside) && disksCount() == 1);
	disksClose();
	drop("q.dsk"), drop("game.cue"), drop("list.disks");
	drop("list.m3u"), drop("t (Disk 1 of 3).disks");

	// A folder named by a playlist: a disk with its files on it
	name(path, "files");
	mkdir(path, 0755);
	static uint8_t big[3000];
	for (size_t i = 0; i < sizeof(big); i++) {
		big[i] = (uint8_t) (i * 7);
	}
	put("files/autoexec.bas", big, 10), put("files/A long name.bin", big, sizeof(big)), put("files/A long name too.bin", big, 1025);
	put("files.m3u", "files/|Mine\n", 12);
	memset(image + 512, 0, 13 * 512);
	image[512] = image[4 * 512] = 0xF9, image[513] = image[514] = image[4 * 512 + 1] = image[4 * 512 + 2] = 0xFF;
	drop("files.disks");
	CHECK(start("files.m3u") && disksCount() == 1 && in);
	CHECK(control.get_image_label(0, label, sizeof(label)) && !strcmp(label, "Mine"));
	static uint8_t held[80 * 2 * 9 * 512];
	CHECK(sectors(held));
	const uint8_t* const root = held + 7 * 512;
	CHECK(!memcmp(root, "ALONGNAMBIN", 11) && !memcmp(root + 32, "ALONGN~1BIN", 11) && !memcmp(root + 64, "AUTOEXECBAS", 11) && !root[96]);
	CHECK(root[26] == 2 && root[32 + 26] == 4 && root[64 + 26] == 7 && (root[29] << 8 | root[28]) == 1025);
	// (the order is by the names: "A long name too" is first)
	CHECK(!memcmp(held + (14 + 2 * 2) * 512, big, sizeof(big)) && !memcmp(held + (14 + 5 * 2) * 512, big, 10));
	CHECK(held[512 + 3] == 0x03 && (held[512 + 4] & 0x0F) == 0 && (held[512 + 4] >> 4 | held[512 + 5] << 4) == 0xFFF);
	disksClose();
	drop("files/autoexec.bas"), drop("files/A long name.bin"), drop("files/A long name too.bin"), drop("files.m3u"), drop("files.disks");
	rmdir(path);
	free(before), free(after), free(again);
	printf(failures ? "diskstest: %d failures\n" : "diskstest: all passed\n", failures);
	return failures != 0;
}
