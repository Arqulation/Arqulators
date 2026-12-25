/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// tapestest <folder>: libretro/tapes.h with a pretend frontend: a playlist, a set's others found beside its first,
// changing tapes, and save states.
#include "tapes.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) do { if (!(x)) { failures++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static const char* folder;
static struct retro_disk_control_ext_callback control;
static struct ArqTape* in;
static unsigned inserts;

static bool RETRO_CALLCONV environment(unsigned command, void* data) {
	switch (command) {
	case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION: *(unsigned*) data = 1; return true;
	case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE: control = *(struct retro_disk_control_ext_callback*) data; return true;
	default: return false;
	}
}

static void insert(struct ArqTape* tape) {
	in = tape;
	inserts++;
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

// A .tap of one block, which holds one byte to know it by
static void tape(const char* file, unsigned char which) {
	unsigned char const tap[5] = { 3, 0, 0xFF, which, (unsigned char) (0xFF ^ which) };
	put(file, tap, sizeof(tap));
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
	struct TapesGame const how = { "tap|tzx", NULL, insert };
	memset(&control, 0, sizeof(control));
	return tapesOpen(environment, &game, &how);
}

static int which(void) {
	return in ? in->file[3] : -1;
}

static void sets(const char* first, const char* second, const char* third, unsigned expected) {
	tape(first, 1);
	tape(second, 2);
	tape(third, 3);
	CHECK(start(first));
	if (tapesCount() != expected) {
		failures++;
		printf("%s: %u tapes, not %u\n", first, tapesCount(), expected);
	}
	CHECK(which() == 1);
	tapesClose();
	CHECK(!in);
	drop(first);
	drop(second);
	drop(third);
}

int main(int argc, char** argv) {
	folder = argc > 1 ? argv[1] : ".";
	sets("G - Side A.tap", "G - Side B.tap", "G - Side C.tap", 3);
	sets("G (Part 1 of 2).tap", "G (Part 2 of 2).tap", "G (Part 3 of 3).tap", 2);
	sets("G Part1 (1990).tap", "G Part2 (1990).tap", "G Part4 (1990).tap", 2);
	sets("G (Tape 1).tap", "G (Tape 2).tap", "G (Tape 3).tap", 3);
	// The second alone, a number of two digits, and words that only look like it
	sets("G - Side B.tap", "G - Side A.tap", "G - Side C.tap", 1);
	sets("G Part 10.tap", "G Part 20.tap", "G Part 11.tap", 1);
	sets("Inside A.tap", "Inside B.tap", "Inside C.tap", 1);
	sets("Side Axle.tap", "Side Bxle.tap", "Side Cxle.tap", 1);
	sets("Party 1.tap", "Party 2.tap", "Party 3.tap", 1);

	tape("one.tap", 1);
	tape("two.tap", 2);
	static const char list[] = "\xEF\xBB\xBF# a comment\r\none.tap\r\nmissing.tap\r\ntwo.tap|its name\n";
	put("set.m3u", list, sizeof(list) - 1);
	CHECK(start("set.m3u") && tapesCount() == 2 && which() == 1);
	char text[64] = "";
	CHECK(control.get_image_label && control.get_image_label(1, text, sizeof(text)) && !strcmp(text, "two"));
	CHECK(!strcmp(tapesName(1), "two.tap") && !strcmp(tapesName(2), ""));
	uint8_t const first = tapesSave();
	CHECK(!control.set_image_index(1));  // only with the recorder open
	CHECK(control.set_eject_state(true) && !in);
	CHECK(control.set_image_index(1) && !in);
	uint8_t const open = tapesSave();
	CHECK(control.set_eject_state(false) && which() == 2);
	uint8_t const second = tapesSave();
	unsigned const before = inserts;
	CHECK(tapesLoad(second) && inserts == before);
	CHECK(tapesLoad(first) && which() == 1 && control.get_image_index() == 0);
	CHECK(tapesLoad(open) && !in && control.get_eject_state());
	CHECK(tapesLoad(second) && which() == 2 && !control.get_eject_state());
	CHECK(!tapesLoad(3) && !tapesLoad(0x7F) && which() == 2);
	CHECK(control.set_eject_state(true) && control.set_image_index(2) && control.set_eject_state(false) && !in);
	tapesClose();
	CHECK(!tapesCount() && !start("missing.tap") && !tapesCount());
	CHECK(start("one.tap") && tapesCount() == 1 && !control.set_eject_state);
	tapesClose();
	drop("one.tap");
	drop("two.tap");
	drop("set.m3u");
	printf("%d failed\n", failures);
	return failures != 0;
}
