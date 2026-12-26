/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Intel 8271 driven as a CPU drives it, on a disk made here: reads, writes and formats, what it says of a disk's
// faults, and states of it loaded as it goes.

#include "i8271.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

static void check(const char* what, long long got, long long want) {
	checks++;
	if (got != want) {
		printf("%s: %llX, not %llX\n", what, got, want);
		failures++;
	}
}

// An Acorn disk of 40 tracks of ten sectors of 256: an empty catalogue, then each sector's own bytes
enum { SECTORS = 400 };
static uint8_t image[SECTORS * 256];

static uint8_t content(unsigned sector, unsigned i) {
	return (uint8_t) (i * 7 ^ sector * 29 ^ sector >> 3);
}

static void build(void) {
	memset(image, 0, sizeof(image));
	image[0x106] = SECTORS >> 8;
	image[0x107] = SECTORS & 0xFF;
	for (unsigned s = 2; s < SECTORS; s++) {
		for (unsigned i = 0; i < 256; i++) {
			image[s * 256 + i] = content(s, i);
		}
	}
}

static struct I8271 f;
static struct I8271Drives d;
static uint8_t got[8192], give[8192];
static unsigned count, spoilt;
static bool deaf;  // the CPU doesn't answer

// Runs a command to its end, giving or taking each byte it asks for, and returns its result. Whatever it's doing, a state
// of it loads as it was saved
static int command(unsigned n, const uint8_t* bytes) {
	i8271Write(&f, &d, 0, bytes[0]);
	for (unsigned i = 1; i < n; i++) {
		i8271Write(&f, &d, 1, bytes[i]);
	}
	unsigned const kind = bytes[0] & 0x3F;
	bool const writes = kind == 0x0A || kind == 0x0B || kind == 0x0E || kind == 0x0F || kind == 0x23;
	count = 0;
	for (int i = 0; i < 3000000; i++) {
		struct I8271 const saved = f;
		i8271Loaded(&f, &d);
		spoilt += memcmp(&saved, &f, sizeof(f)) != 0;
		f = saved;
		uint8_t const s = i8271Read(&f, 0);
		if (s & 4 && !deaf) {
			if (writes) {
				i8271WriteData(&f, give[count++ % sizeof(give)]);
			} else {
				got[count++ % sizeof(got)] = i8271ReadData(&f);
			}
		} else if (!(s & 0x80)) {
			return s & 0x10 ? i8271Read(&f, 1) : -1;
		}
		i8271Run(&f, &d, 4000);
	}
	printf("command %X never ends\n", bytes[0]);
	failures++;
	i8271Reset(&f);
	return -2;
}
#define COMMAND(...) command(sizeof((uint8_t[]) { __VA_ARGS__ }), (const uint8_t[]) { __VA_ARGS__ })

static bool same(unsigned sector, unsigned n) {
	for (unsigned i = 0; i < n * 256; i++) {
		if (got[i] != content(sector + i / 256, i % 256)) {
			return false;
		}
	}
	return count == n * 256;
}

static void start(void) {
	arqDiskClose(d.disk[0]);
	d.disk[0] = arqDiskOpenAcorn(image, sizeof(image));
	d.protect[0] = false;
	check("the disk opens", d.disk[0] != NULL, 1);
	struct ArqDisk* const plain = arqDiskOpen(image, sizeof(image));
	check("but as Acorn's only when asked", plain && arqDiskKind(plain) == ARQ_DISK_DFS, 0);
	arqDiskClose(plain);
	memset(&f, 0, sizeof(f));
	i8271Reset(&f);
	check("SPECIFY has no result", COMMAND(0x35, 0x0D, 4, 10, 0xC8), -1);
	check("nor for a drive's bad tracks", COMMAND(0x35, 0x10, 0xFF, 0xFF, 0), -1);
}

int main(void) {
	build();
	start();

	check("status: ready, at track 0", COMMAND(0x6C) & 0xCE, 0x86);
	check("status: no second drive", COMMAND(0xAC) & 0x44, 0);
	check("no disk in drive 1", COMMAND(0x93, 0, 0, 0x21), 0x10);

	check("seek", COMMAND(0x69, 20), 0);
	check("the track it's at", COMMAND(0x7D, 0x12), 20);
	check("status: off track 0", COMMAND(0x6C) & 0x02, 0);
	check("read a sector", COMMAND(0x53, 5, 3, 0x21), 0);
	check("its data", same(53, 1), 1);
	check("read a track", COMMAND(0x53, 39, 0, 0x2A), 0);
	check("its data", same(390, 10), 1);
	check("verify", COMMAND(0x5F, 39, 0, 0x2A), 0);
	check("nothing given for one", count, 0);
	check("a sector that isn't there", COMMAND(0x53, 5, 10, 0x21), 0x18);
	check("past the last track", COMMAND(0x53, 45, 0, 0x21), 0x18);
	check("back to track 0", COMMAND(0x69, 0), 0);
	check("status: at it", COMMAND(0x6C) & 0x02, 0x02);

	check("read IDs", COMMAND(0x5B, 0, 0, 10), 0);
	check("four bytes each", count, 40);
	for (unsigned i = 0; i < 10; i++) {
		check("an ID", got[4 * i] << 24 | got[4 * i + 1] << 16 | got[4 * i + 2] << 8 | got[4 * i + 3], i << 8 | 1);
	}

	deaf = true;
	check("a byte not taken in time", COMMAND(0x53, 5, 3, 0x21), 0x0A);
	check("or not given", COMMAND(0x4B, 5, 3, 0x21), 0x0A);
	deaf = false;

	start();
	for (unsigned i = 0; i < sizeof(give); i++) {
		give[i] = (uint8_t) (i * 13 ^ i >> 5);
	}
	check("write two sectors", COMMAND(0x4B, 7, 4, 0x22), 0);
	check("all of them asked for", count, 512);
	check("read them", COMMAND(0x53, 7, 4, 0x22), 0);
	check("as written", memcmp(got, give, 512), 0);
	check("the one before", COMMAND(0x53, 7, 3, 0x21), 0);
	check("isn't touched", same(73, 1), 1);
	check("nor the one after", COMMAND(0x53, 7, 6, 0x21), 0);
	check("isn't touched", same(76, 1), 1);

	check("write deleted data", COMMAND(0x4F, 7, 6, 0x21), 0);
	check("read it", COMMAND(0x57, 7, 6, 0x21), 0x20);
	check("as written", memcmp(got, give, 256), 0);
	check("passed over by a plain read", COMMAND(0x53, 7, 6, 0x21), 0x20);
	check("which gives nothing", count, 0);

	d.protect[0] = true;
	check("a protected disk", COMMAND(0x4B, 7, 4, 0x21), 0x12);
	check("isn't formatted", COMMAND(0x63, 7, 21, 0x2A, 0, 16), 0x12);
	check("status: protected", COMMAND(0x6C) & 0x08, 0x08);
	check("and read", COMMAND(0x53, 7, 4, 0x21), 0);
	d.protect[0] = false;

	// Its own numbers for the sectors, backwards
	for (unsigned i = 0; i < 10; i++) {
		give[4 * i] = 9, give[4 * i + 1] = 0, give[4 * i + 2] = (uint8_t) (9 - i), give[4 * i + 3] = 1;
	}
	check("format", COMMAND(0x63, 9, 21, 0x2A, 0, 16), 0);
	check("the IDs asked for", count, 40);
	check("read them", COMMAND(0x5B, 9, 0, 10), 0);
	check("as given", memcmp(got, give, 40), 0);
	check("read a sector", COMMAND(0x53, 9, 5, 0x21), 0);
	unsigned filled = 0;
	for (unsigned i = 0; i < 256; i++) {
		filled += got[i] == 0xE5;
	}
	check("filled with E5", filled, 256);

	check("write a register", COMMAND(0x7A, 0x12, 33), -1);
	check("read it", COMMAND(0x7D, 0x12), 33);
	check("a state is loaded as it was saved", spoilt, 0);

	// A state that holds anything: it's run for what a sanitizer or a crash says
	uint32_t random = 1;
	for (int round = 0; round < 20000; round++) {
		for (unsigned i = 0; i < sizeof(f); i++) {
			random ^= random << 13, random ^= random >> 17, random ^= random << 5;
			((uint8_t*) &f)[i] = (uint8_t) random;
		}
		i8271Loaded(&f, &d);
		struct I8271 const once = f;
		i8271Loaded(&f, &d);
		check("loaded twice is as once", memcmp(&once, &f, sizeof(f)), 0);
		f.wait %= 100000;
		i8271Run(&f, &d, 400000);
		i8271Read(&f, 1);
	}
	arqDiskClose(d.disk[0]);
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
