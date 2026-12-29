/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// wd179xtest [seed]: the WD179x and WD177x. Drives the chip as a program does, by its registers, on a made-up
// 720 KB disk: seeks and their times, every sector read, writes read back, a track formatted, the errors the data
// sheets describe, forced interrupts, the WD1772's motor, and save states filled with random bytes, run on.
#include "wd179x.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Wd179x f;
static struct Wd179xDrives d;
static uint8_t image[720 * 1024], sector[8192];
static uint32_t seed = 1;
static int failures;
static uint64_t now;
#define CHECK(x) do { if (!(x)) { if (failures++ < 40) printf("line %d: %s\n", __LINE__, #x); } } while (0)

static uint32_t rnd(void) {
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed;
}
static void run(uint32_t time) {
	wd179xRun(&f, &d, time);
	now += time;
}
static uint8_t get(unsigned r) {
	return wd179xRead(&f, &d, r);
}
static void put(unsigned r, int v) {
	wd179xWrite(&f, &d, r, (uint8_t) v);
}
// Gives a command and serves it to its end: bytes from in, or to sector, as it asks; how many
static int serve(int command, const uint8_t* in, int limit) {
	int count = 0;
	put(0, command);
	for (long i = 0; i < 400000 && !wd179xIntrq(&f); i++) {
		run(7000);
		if (wd179xDrq(&f) && count < limit) {
			if (in) {
				put(3, in[count]);
			} else {
				sector[count] = get(3);
			}
			count++;
		}
	}
	CHECK(wd179xIntrq(&f));
	return count;
}
static uint8_t* at(int cylinder, int side, int n) {
	return image + ((cylinder * 2 + side) * 9 + n - 1) * 512;
}
static void start(int kind) {
	for (size_t i = 0; i < sizeof(image); i++) {
		image[i] = (uint8_t) rnd();
	}
	// Its boot sector, as MSX-DOS formats 720 KB
	static const uint8_t boot[30] = { 0xEB, 0xFE, 0x90, 'T', 'E', 'S', 'T', ' ', ' ', ' ', ' ', 0, 2, 2, 1, 0, 2, 112, 0, 0xA0, 5, 0xF9, 3, 0, 9, 0, 2, 0, 0, 0 };
	memcpy(image, boot, sizeof(boot));
	if (d.disk[0]) {
		arqDiskClose(d.disk[0]);
	}
	memset(&d, 0, sizeof(d));
	memset(&f, 0, sizeof(f));
	d.disk[0] = arqDiskOpen(image, sizeof(image));
	d.heads[0] = d.heads[1] = 2;
	d.cylinders = 82;
	d.kind = (uint8_t) kind;
	f.cylinder[0] = 7;
	wd179xSelect(&f, 0, 0);
	wd179xMotor(&f, kind == WD179X_2793);
	wd179xReset(&f, &d);
	run(1000000000);
}

// A high-density .d88 of 2 cylinders, 26 sectors of 256 bytes a track: read, written, and neither at the other density
static void highDensity(void) {
	enum { FIRST = 0x2B0, SECTORS = 26, TRACK = SECTORS * 272, SIZE = FIRST + 4 * TRACK };
	static uint8_t file[SIZE];
	start(WD179X_2793);
	memset(file, 0, FIRST);
	file[0x1B] = 0x20;
	for (int b = 0; b < 4; b++) {
		file[0x1C + b] = (uint8_t) (SIZE >> 8 * b);
		for (int n = 0; n < 4; n++) {
			file[0x20 + n * 4 + b] = (uint8_t) ((FIRST + n * TRACK) >> 8 * b);
		}
	}
	for (int n = 0; n < 4 * SECTORS; n++) {
		uint8_t* const s = file + FIRST + n * 272;
		uint8_t const header[16] = { (uint8_t) (n / SECTORS / 2), n / SECTORS & 1, (uint8_t) (n % SECTORS + 1), 1, SECTORS, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
		memcpy(s, header, 16);
		for (int b = 0; b < 256; b++) {
			s[16 + b] = (uint8_t) rnd();
		}
	}
	CHECK(!arqDiskOpen(file, SIZE));
	struct ArqDisk* const high = arqDiskOpenHigh(file, SIZE);
	CHECK(high && arqDiskHigh(high) && !arqDiskHigh(d.disk[0]));
	if (!high) {
		return;
	}
	// The ordinary disk isn't read at high density
	wd179xDensity(&f, true);
	put(0, 0x00);
	run(400000000);
	put(2, 1);
	CHECK(serve(0x80, NULL, 512) == 0 && get(0) & 0x10);
	arqDiskClose(d.disk[0]);
	d.disk[0] = high;
	wd179xChanged(&f);
	for (int n = 0; n < 4 * SECTORS; n++) {
		if (!(n % (2 * SECTORS))) {
			put(3, n / SECTORS / 2);
			uint64_t const from = now;
			serve(0x10, NULL, 0);
			CHECK(!n || (now - from >= 3000000 && now - from < 3200000));   // half of 6 ms
		}
		wd179xSelect(&f, 0, n / SECTORS & 1);
		put(2, n % SECTORS + 1);
		CHECK(serve(0x80, NULL, 256) == 256 && !(get(0) & 0x3C) && !memcmp(sector, file + FIRST + n * 272 + 16, 256));
	}
	// Two reads of one sector are a turn of 166.7 ms apart
	put(2, 5);
	serve(0x80, NULL, 256);
	uint64_t const from = now;
	serve(0x80, NULL, 256);
	CHECK(now - from > 166500000 && now - from < 166800000);
	uint8_t mine[256];
	for (int b = 0; b < 256; b++) {
		mine[b] = (uint8_t) rnd();
	}
	CHECK(serve(0xA0, mine, 256) == 256 && !(get(0) & 0x7C));
	for (int n = 0; n < SECTORS; n++) {
		put(2, n + 1);
		CHECK(serve(0x80, NULL, 256) == 256 && !(get(0) & 0x3C) && !memcmp(sector, n == 4 ? mine : file + FIRST + (3 * SECTORS + n) * 272 + 16, 256));
	}
	wd179xDensity(&f, false);
	CHECK(serve(0x80, NULL, 256) == 0 && get(0) & 0x10);
}

static void seeks(void) {
	start(WD179X_2793);
	CHECK(d.disk[0] && wd179xIntrq(&f) && get(1) == 0 && get(2) == 1 && f.cylinder[0] == 0);
	CHECK((get(0) & ~2) == 4 && !wd179xIntrq(&f));
	put(3, 40);
	uint64_t const from = now;
	serve(0x10, NULL, 0);
	CHECK(f.cylinder[0] == 40 && get(1) == 40 && now - from >= 240000000 && now - from < 240100000);
	CHECK(!(get(0) & ~2));
	serve(0x5B, NULL, 0);
	CHECK(f.cylinder[0] == 41 && get(1) == 41 && (get(0) & ~2) == 0x20);
	serve(0x23, NULL, 0);
	CHECK(f.cylinder[0] == 42 && get(1) == 41);
	serve(0x74, NULL, 0);
	CHECK(f.cylinder[0] == 41 && get(1) == 40 && get(0) & 0x10);  // its verify finds the wrong track
	put(1, 42);
	serve(0x74, NULL, 0);
	CHECK(f.cylinder[0] == 40 && get(1) == 41 && get(0) & 0x10);
	put(1, 40);
	put(3, 40);
	serve(0x14, NULL, 0);
	CHECK(!(get(0) & 0x98));
	serve(0x00, NULL, 0);
	CHECK(f.cylinder[0] == 0 && get(1) == 0 && get(0) & 4);
	wd179xSelect(&f, WD179X_NO_DRIVE, 0);
	serve(0x00, NULL, 0);
	CHECK((get(0) & 0x90) == 0x90);
}

// Acorn's disks: DFS's in single density, 80 cylinders of 10 sectors a side, and ADFS's in double, of 16: read, written and
// formatted, and neither at the other density
static void acorns(void) {
	enum { DFS = 2 * 80 * 10 * 256, ADFS = 80 * 16 * 256 };
	static uint8_t file[DFS], mine[256], track[4000];
	start(WD179X_1770);
	for (int b = 0; b < DFS; b++) {
		file[b] = (uint8_t) rnd();
	}
	for (int side = 0; side < 2; side++) {
		uint8_t* const catalogue = file + side * 2560;
		memset(catalogue, 0, 512);
		catalogue[0x105] = 8, catalogue[0x106] = 3, catalogue[0x107] = 0x20;   // a file, and 800 sectors
		catalogue[0x10C] = 1, catalogue[0x10F] = 2;
		memset(catalogue + 0x18, ' ', 7);       // (a name, and no .d88's kind and size)
	}
	arqDiskClose(d.disk[0]);
	d.disk[0] = arqDiskOpenAcorn(file, DFS);
	CHECK(d.disk[0] && arqDiskKind(d.disk[0]) == ARQ_DISK_DFS && arqDiskHeads(d.disk[0]) == 2 && !arqDiskHigh(d.disk[0]));
	wd179xChanged(&f);
	put(2, 1);
	serve(0x00, NULL, 0);
	CHECK(serve(0x80, NULL, 256) == 0 && get(0) & 0x10);
	wd179xSingle(&f, true);
	for (int n = 0; n < 1600; n++) {
		if (!(n % 20)) {
			put(3, n / 20);
			serve(0x14, NULL, 0);
			CHECK(!(get(0) & 0x18));   // the track's IDs are right
		}
		wd179xSelect(&f, 0, n / 10 & 1);
		put(2, n % 10);
		CHECK(serve(0x80, NULL, 256) == 256 && !(get(0) & 0x3C) && !memcmp(sector, file + n * 256, 256));
	}
	put(2, 0);
	CHECK(serve(0x90, NULL, 8192) == 2560 && get(0) & 0x10 && !memcmp(sector, file + DFS - 2560, 2560));
	CHECK(serve(0xC0, NULL, 99) == 6 && !(get(0) & 0x3C) && sector[0] == 79 && sector[2] < 10 && sector[3] == 1);
	for (int b = 0; b < 256; b++) {
		mine[b] = (uint8_t) rnd();
	}
	for (int round = 0; round < 6; round++) {
		put(2, 4);
		CHECK(serve(0xA0 | (round & 1), mine, 256) == 256 && !(get(0) & 0x7C));
		for (int n = 0; n < 10; n++) {
			put(2, n);
			CHECK(serve(0x80, NULL, 256) == 256 && (get(0) & 0x3C) == (n == 4 && round & 1 ? 0x20 : 0) && !memcmp(sector, n == 4 ? mine : file + DFS - 2560 + n * 256, 256));
		}
	}
	int n = 0;
	#define FILL(count, v) do { memset(track + n, v, count); n += (count); } while (0)
	FILL(16, 0xFF);
	for (int s = 0; s < 10; s++) {
		FILL(6, 0); FILL(1, 0xFE); FILL(1, 79); FILL(1, 0); FILL(1, s); FILL(1, 1); FILL(1, 0xF7); FILL(11, 0xFF);
		FILL(6, 0); FILL(1, 0xFB); FILL(256, 0x20 + s); FILL(1, 0xF7); FILL(16, 0xFF);
	}
	FILL(4000 - n, 0xFF);
	#undef FILL
	int const written = serve(0xF0, track, 4000);
	CHECK(written > 3000 && written < 3200 && !(get(0) & 0x7C));
	for (int s = 9; s >= 0; s--) {
		put(2, s);
		CHECK(serve(0x80, NULL, 256) == 256 && !(get(0) & 0x3C) && sector[0] == 0x20 + s && sector[255] == 0x20 + s);
	}
	CHECK(serve(0xE0, NULL, 8192) > 3000);
	int marks = 0;
	for (int i = 0; i < 3100; i++) {
		marks += sector[i] == 0xFE && sector[i + 1] == 79 && sector[i + 4] == 1;
	}
	CHECK(marks == 10);
	// ADFS's
	memset(file, 0, 0x700);
	memcpy(file + 0x201, "Hugo", 4);
	memcpy(file + 0x6FB, "Hugo", 4);
	file[0xFD] = 5;
	arqDiskClose(d.disk[0]);
	d.disk[0] = arqDiskOpenAcorn(file, ADFS);
	CHECK(d.disk[0] && arqDiskKind(d.disk[0]) == ARQ_DISK_ADFS && arqDiskHeads(d.disk[0]) == 1 && arqDiskCylinders(d.disk[0]) == 80);
	wd179xChanged(&f);
	wd179xSelect(&f, 0, 0);
	serve(0x00, NULL, 0);
	put(2, 0);
	CHECK(serve(0x80, NULL, 256) == 0 && get(0) & 0x10);
	wd179xSingle(&f, false);
	for (n = 0; n < ADFS / 256; n++) {
		if (!(n % 16)) {
			put(3, n / 16);
			serve(0x10, NULL, 0);
		}
		put(2, n % 16);
		CHECK(serve(0x80, NULL, 256) == 256 && !(get(0) & 0x3C) && !memcmp(sector, file + n * 256, 256));
	}
	arqDiskClose(d.disk[0]);
	d.disk[0] = NULL;
}

static void reads(void) {
	start(WD179X_2793);
	for (int c = 0; c < 80; c++) {
		put(3, c);
		serve(0x10, NULL, 0);
		for (int s = 0; s < 2; s++) {
			wd179xSelect(&f, 0, (unsigned) s);
			for (int n = 1; n <= 9; n++) {
				put(2, n);
				CHECK(serve(0x82 | s << 3, NULL, 8192) == 512 && !get(0) && !memcmp(sector, at(c, s, n), 512));
			}
		}
	}
	// Several at once: to the end of the track, and then the one that isn't there
	put(2, 3);
	uint64_t const from = now;
	CHECK(serve(0x90, NULL, 8192) == 7 * 512 && get(0) == 0x10 && get(2) == 10 && !memcmp(sector, at(79, 1, 3), 7 * 512));
	CHECK(now - from > 1000000000 && now - from < 1500000000);
	put(2, 1);
	CHECK(serve(0x82, NULL, 8192) == 0 && get(0) == 0x10);  // the other side's
	CHECK(serve(0xC0, NULL, 99) == 6 && !get(0) && sector[0] == 79 && sector[1] == 1 && sector[3] == 2 && get(2) == 79);
	// The interrupt looked at first, as TR-DOS's loop does: the ID's last byte still has its time
	int taken = 0;
	put(0, 0xC0);
	for (long i = 0; i < 100000 && !wd179xIntrq(&f); i++) {
		run(17000);
		if (!wd179xIntrq(&f) && wd179xDrq(&f)) {
			get(3);
			taken++;
		}
	}
	CHECK(taken == 6 && !get(0));
	// Bytes nobody takes
	put(2, 1);
	CHECK(serve(0x80, NULL, 10) == 10 && (get(0) & 0x1C) == 4);
	CHECK(serve(0xE0, NULL, 8192) > 6000 && !(get(0) & 0x98));
	int marks = 0;
	for (int i = 0; i < 6200; i++) {
		marks += sector[i] == 0xFE && sector[i + 1] == 79 && sector[i + 2] == 1 && sector[i + 4] == 2;
	}
	CHECK(marks == 9);
	// No byte more than the disk has, for all its marks
	int const whole = serve(0xE0, NULL, 8192);
	CHECK(whole > 6240 && whole < 6260);
	for (int i = 3; i < 6200; i++) {
		if (sector[i] == 0xFE && sector[i + 1] == 79 && sector[i + 2] == 1 && sector[i + 4] == 2) {
			CHECK(sector[i - 1] == 0xA1 && sector[i - 2] == 0xA1 && sector[i - 3] != 0xA1);
		}
	}
	d.disk[1] = NULL;
	wd179xSelect(&f, 1, 0);
	CHECK(serve(0x80, NULL, 1) == 0 && get(0) & 0x80);
}

// The same bytes without the waits between
static void quick(void) {
	start(WD179X_2793);
	uint64_t took[2];
	for (int q = 0; q < 2; q++) {
		d.quick = q;
		uint64_t const from = now;
		for (int i = 0; i < 200; i++) {
			int const c = (int) (rnd() % 80), s = rnd() & 1, n = 1 + (int) (rnd() % 9);
			put(3, c);
			serve(0x14, NULL, 0);
			CHECK(!(get(0) & 0x98) && f.cylinder[0] == c);
			wd179xSelect(&f, 0, (unsigned) s);
			put(2, n);
			if (i % 5 == 4) {
				static uint8_t in[512];
				for (int b = 0; b < 512; b++) {
					in[b] = (uint8_t) rnd();
				}
				CHECK(serve(0xA2 | s << 3, in, 512) == 512 && !get(0));
				memcpy(at(c, s, n), in, 512);
			}
			CHECK(serve(0x82 | s << 3, NULL, 8192) == 512 && !get(0) && !memcmp(sector, at(c, s, n), 512));
		}
		took[q] = now - from;
	}
	CHECK(took[1] * 4 < took[0]);
	put(2, 2);
	CHECK(serve(0x90 | f.side << 3, NULL, 8192) == 8 * 512 && get(0) == 0x10 && !memcmp(sector, at(get(1), f.side, 2), 8 * 512));
	d.quick = false;
}

static void writes(void) {
	start(WD179X_2793);
	static uint8_t data[2048], track[8192];
	put(3, 5);
	serve(0x10, NULL, 0);
	for (int i = 0; i < 2048; i++) {
		data[i] = (uint8_t) rnd();
	}
	for (int round = 0; round < 4; round++) {
		put(2, 4);
		CHECK(serve(0xA0 | (round & 1), data, 512) == 512 && !get(0));
		CHECK(arqDiskChanged(d.disk[0]));
		CHECK(serve(0x80, NULL, 8192) == 512 && get(0) == (round & 1 ? 0x20 : 0) && !memcmp(sector, data, 512));
	}
	put(2, 6);
	CHECK(serve(0xB0, data, 2048) == 2048 && get(0) == 0x10);
	put(2, 3);
	CHECK(serve(0x90, NULL, 8192) == 7 * 512 && !memcmp(sector + 3 * 512, data, 2048) && !memcmp(sector, at(5, 0, 3), 512) &&
		!memcmp(sector + 512, data, 512) && !memcmp(sector + 1024, at(5, 0, 5), 512));
	put(2, 1);
	CHECK(serve(0xA0, data, 0) == 0 && get(0) == 4);         // nothing given: nothing written
	CHECK(serve(0x80, NULL, 8192) == 512 && !memcmp(sector, at(5, 0, 1), 512));
	CHECK(serve(0xA0, data, 100) == 100 && get(0) == 4);     // zeros after the hundredth
	CHECK(serve(0x80, NULL, 8192) == 512 && !get(0) && !memcmp(sector, data, 100) && !sector[100] && !sector[511]);
	d.protect[0] = true;
	CHECK(serve(0xA0, data, 512) == 0 && get(0) == 0x40);
	CHECK(serve(0xF0, data, 512) == 0 && get(0) == 0x40);
	d.protect[0] = false;
	// A track of ten sectors of 512
	int n = 0;
	#define FILL(count, v) do { memset(track + n, v, count); n += (count); } while (0)
	FILL(80, 0x4E); FILL(12, 0); FILL(3, 0xF6); FILL(1, 0xFC); FILL(26, 0x4E);
	for (int s = 1; s <= 10; s++) {
		FILL(12, 0); FILL(3, 0xF5); FILL(1, 0xFE); FILL(1, 5); FILL(1, 0); FILL(1, s); FILL(1, 2); FILL(1, 0xF7); FILL(22, 0x4E);
		FILL(12, 0); FILL(3, 0xF5); FILL(1, 0xFB); FILL(512, 0x10 + s); FILL(1, 0xF7); FILL(30, 0x4E);
	}
	FILL(8192 - n, 0x4E);
	#undef FILL
	uint64_t const from = now;
	CHECK(serve(0xF0, track, 8192) > 6000 && !get(0) && now - from < 400100000);
	for (int s = 10; s; s--) {
		put(2, s);
		CHECK(serve(0x80, NULL, 8192) == 512 && !get(0) && sector[0] == 0x10 + s && sector[511] == 0x10 + s);
	}
}

static void forced(void) {
	start(WD179X_2793);
	put(2, 30);
	put(0, 0x80);
	run(50000000);
	CHECK(get(0) & 1);
	put(0, 0xD0);
	CHECK(!wd179xIntrq(&f) && !(get(0) & 1));
	put(0, 0xD0);
	CHECK(get(0) & 4);  // type I's status
	put(0, 0xD8);
	CHECK(wd179xIntrq(&f));
	get(0);
	CHECK(wd179xIntrq(&f));
	put(0, 0xD0);
	CHECK(!wd179xIntrq(&f));
	put(0, 0xD4);
	int pulses = 0;
	for (int i = 0; i < 1000; i++) {
		run(1000000);
		pulses += wd179xIntrq(&f);
		get(0);
	}
	CHECK(pulses == 5);
	// The WD1772's motor starts for a forced interrupt as well, so its index pulses are seen, and stops after nine
	start(WD179X_1772);
	put(0, 0xD0);
	CHECK((get(0) & 0x81) == 0x80);
	pulses = 0;
	for (int i = 0, was = 0; i < 4000; i++) {
		run(1000000);
		int const is = get(0) >> 1 & 1;
		pulses += is && !was;
		was = is;
	}
	CHECK(pulses >= 8 && pulses <= 10 && !(get(0) & 0x80));
	// The WD1772 turns its motor on, waits six turns, and turns it off after nine
	start(WD179X_1772);
	CHECK(!f.motor && !(get(0) & 0x80));
	uint64_t const from = now;
	put(2, 2);
	serve(0x01, NULL, 0);
	CHECK(now - from > 1000000000 && now - from < 1300000000 && (get(0) & 0xA4) == 0xA4);
	CHECK(serve(0x88, NULL, 8192) == 512 && get(0) == 0x80 && !memcmp(sector, at(0, 0, 2), 512));
	run(1500000000);
	CHECK(f.motor);
	run(500000000);
	CHECK(!f.motor);
	// Its next command ends an immediate interrupt, which the status doesn't
	put(0, 0xD8);
	get(0);
	CHECK(wd179xIntrq(&f));
	put(0, 0x80);
	CHECK(!wd179xIntrq(&f) && get(0) & 1);
}

static void states(void) {
	start(WD179X_2793);
	size_t const most = arqDiskChangesMost(d.disk[0], 84, 2);
	(void) most;
	for (int i = 0; i < 1500; i++) {
		if (!(i & 15)) {
			start((int) (rnd() & 3));
		}
		for (int k = 0; k < 20; k++) {
			put(rnd() & 3, (int) rnd());
			run(rnd() % 3000000);
			get(rnd() & 3);
			static struct Wd179x saved;
			saved = f;
			wd179xLoaded(&f, &d);
			CHECK(!memcmp(&saved, &f, sizeof(f)));
		}
		for (size_t k = 0; k < sizeof(f); k++) {
			((uint8_t*) &f)[k] = rnd() & 1 ? (uint8_t) rnd() : (uint8_t) (rnd() & 7);
		}
		if (i & 1) {
			// A read under way, with its head somewhere else on the track
			start(WD179X_2793);
			wd179xSingle(&f, i & 2);
			put(0, i & 4 ? 0xE0 : 0x80);
			run(rnd() % 400000000);
			f.at.cell = rnd() % 100000;
			f.at.zone = 0;
			f.angle = rnd() % ARQ_DISK_TURN;
		}
		wd179xLoaded(&f, &d);
		for (int k = 0; k < 20; k++) {
			run(rnd() % 20000000);
			get(rnd() & 3);
		}
	}
}

int main(int argc, char** argv) {
	seed = argc > 1 ? (uint32_t) strtoul(argv[1], NULL, 0) | 1 : 1;
	highDensity();
	acorns();
	seeks();
	reads();
	quick();
	writes();
	forced();
	states();
	arqDiskClose(d.disk[0]);
	printf(failures ? "wd179xtest: %d failures\n" : "wd179xtest: all passed\n", failures);
	return failures != 0;
}
