/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// tapestest <folder>: libretro/tapes.h with a pretend frontend: a playlist, a set's others found beside its first,
// changing tapes, and save states.
#include "tapes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(x) do { if (!(x)) { failures++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static const char* folder;
static struct retro_disk_control_ext_callback control;
static struct ArqTape* in;
static unsigned inserts;
static struct ArqTapeRecord* recorder;
static struct ArqTape* recorded;
static bool grown;

static bool RETRO_CALLCONV environment(unsigned command, void* data) {
	switch (command) {
	case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION: *(unsigned*) data = 1; return true;
	case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE: control = *(struct retro_disk_control_ext_callback*) data; return true;
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**) data = folder; return true;
	default: return false;
	}
}

static void insert(struct ArqTape* tape) {
	in = tape;
	inserts++;
}

static void insertBlank(struct ArqTapeRecord* record, struct ArqTape* tape, bool grew) {
	recorder = record;
	recorded = tape;
	grown = grew;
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
	struct TapesGame const how = { "tap|tzx|cmt", NULL, insert, insertBlank, 0 };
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

static bool insertAt(unsigned index) {
	return control.set_eject_state(true) && control.set_image_index(index) && control.set_eject_state(false);
}

// What a machine records is on the blank tape, in a state and in the file
static void records(void) {
	uint8_t game[32] = "$$$a tape";
	put("n.cmt", game, sizeof(game));
	drop("n.saved.t88");
	CHECK(start("n.cmt") && tapesCount() == 1 && in && !recorder && control.get_num_images && control.get_num_images() == 2);
	char text[64] = "";
	CHECK(control.get_image_label(1, text, sizeof(text)) && !strcmp(text, "Blank tape to save on"));
	size_t const size = tapesRecordSize();
	uint8_t* const empty = malloc(size);
	uint8_t* const full = malloc(size);
	tapesRecordSave(empty);
	uint8_t const before = tapesSave();
	CHECK(size && insertAt(1) && recorder && !recorded && !grown && !in == !tapesIn());
	arqRecordTone(recorder, 1000);
	for (int i = 0; i < 300; i++) {
		arqRecordByte(recorder, (uint8_t) i, 44);
	}
	tapesFrame(true);
	CHECK(!recorded);
	tapesFrame(false);
	CHECK(grown && recorded && recorded->count == 2 && recorded->blocks[1].size == 300 && recorded->blocks[1].number == 44 && recorded->file[recorded->blocks[1].at + 299] == 299 - 256);
	tapesRecordSave(full);
	uint8_t const after = tapesSave();
	CHECK(tapesRecordLoad(empty) && !recorded && tapesLoad(before) && !recorder && in);
	CHECK(tapesRecordLoad(full) && tapesLoad(after) && recorder && recorded && recorded->count == 2);
	memset(full, 0xFF, 8);
	CHECK(!tapesRecordLoad(full) && recorded && recorded->count == 2);
	// Over the end of what's there, and what's after it
	arqRecordCut(recorder, 1, 100);
	arqRecordByte(recorder, 7, 88);
	tapesFrame(false);
	CHECK(recorded && recorded->count == 3 && recorded->blocks[1].size == 100 && recorded->blocks[2].size == 1 && recorded->blocks[2].number == 88);
	arqRecordCut(recorder, 3, 0);
	arqRecordCut(recorder, 2, 0);
	tapesClose();
	CHECK(!recorder);
	CHECK(start("n.cmt") && insertAt(1) && recorded && recorded->count == 2 && recorded->blocks[1].size == 100);
	arqRecordCut(recorder, 0, 0);
	CHECK(arqRecordEmpty(recorder));
	for (int i = 0; i < 200000; i++) {
		arqRecordByte(recorder, (uint8_t) i, 44);
	}
	CHECK(recorder->size == recorder->room);
	tapesClose();
	CHECK(start("n.cmt") && insertAt(1) && recorded && recorded->count > 3);
	tapesClose();
	// A file that isn't a tape is left alone
	put("n.saved.t88", "mine", 4);
	CHECK(start("n.cmt") && insertAt(1) && !recorded);
	arqRecordByte(recorder, 1, 44);
	tapesClose();
	char path[4096];
	name(path, "n.saved.t88");
	FILE* const f = fopen(path, "rb");
	CHECK(f && fread(text, 1, 5, f) == 4 && !memcmp(text, "mine", 4));
	if (f) {
		fclose(f);
	}
	drop("n.saved.t88");
	drop("n.cmt");
	free(empty);
	free(full);
}

// And one of samples, for a machine that asks for it: one that doesn't gets the tape as pulses
static void samples(void) {
	uint8_t game[4 + 1000] = { 0x40, 0x1F };   // 8000 a second
	memset(game + 4, 0xCC, sizeof(game) - 4);
	put("s.tap", game, sizeof(game));
	drop("s.saved.tap");
	static struct TapesGame const without = { "tap", NULL, insert, insertBlank, 0 }, with = { "tap", NULL, insert, insertBlank, 16000 };
	char path[4096];
	name(path, "s.tap");
	struct retro_game_info const info = { .path = path };
	CHECK(tapesOpen(environment, &info, &without) && in && !in->samples && in->pulseCount && !tapesRecordSize());
	CHECK(tapesOpen(environment, &info, &with) && tapesRecordSize() && insertAt(1) && recorder && !recorded && arqRecordHz(recorder) == 16000 && arqRecordEmpty(recorder));
	size_t const size = tapesRecordSize();
	uint8_t* const state = malloc(size);
	uint32_t const most = arqRecordMost(recorder);
	for (uint32_t i = 100; i < 1000; i++) {
		arqRecordLevel(recorder, i, i % 3 == 0);
	}
	CHECK(arqRecordSamples(recorder) == 1000 && !arqRecordSample(recorder, 99) && arqRecordSample(recorder, 102) && !arqRecordSample(recorder, 103) && !arqRecordSample(recorder, 1002));
	tapesRecordSave(state);
	uint8_t const at = tapesSave();
	arqRecordLevel(recorder, 102, false);
	arqRecordLevel(recorder, 103, true);
	arqRecordLevel(recorder, most, true);
	CHECK(arqRecordSamples(recorder) == 1000 && !arqRecordSample(recorder, 102) && arqRecordSample(recorder, 103) && arqRecordSample(recorder, 105));
	tapesClose();
	CHECK(tapesOpen(environment, &info, &with) && insertAt(1) && recorded && recorded->samples && recorded->hz == 16000 && arqTapeSamples(recorded) == 1000 &&
		!arqTapeSample(recorded, 102) && arqTapeSample(recorded, 103) && arqRecordSamples(recorder) == 1000);
	CHECK(tapesRecordLoad(state) && tapesLoad(at) && arqRecordSample(recorder, 102) && !arqRecordSample(recorder, 103));
	arqRecordLevel(recorder, most - 1, true);
	CHECK(recorder->size == recorder->room && arqRecordSample(recorder, most - 1) && !arqRecordSample(recorder, most - 2));
	state[4 + 34] = 1;   // more samples than bytes
	CHECK(!tapesRecordLoad(state) && arqRecordSample(recorder, most - 1));
	tapesClose();
	drop("s.saved.tap");
	drop("s.tap");
	free(state);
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
	records();
	samples();
	printf("%d failed\n", failures);
	return failures != 0;
}
