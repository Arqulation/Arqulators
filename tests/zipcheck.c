/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// zipcheck folder: .zip files written into folder (which must exist), stored and compressed, whole and
// damaged, read as the app reads a game, and what app/zipcheck.h says of them.
#include "../app/zipcheck.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include <file/archive_file.h>

enum { SIZE = 40000 };
enum Damage { WHOLE, FIRST_BAD, SECOND_BAD, SUM_BAD };

static unsigned failures;

static size_t put(unsigned char* p, unsigned long value, int bytes) {
	for (int i = 0; i < bytes; ++i) {
		p[i] = (unsigned char) (value >> i * 8);
	}
	return (size_t) bytes;
}

// A folder and two files: "disks/", "disks/side b.d88" and "disks/a.d88"
static void writeZip(const char* path, bool compressed, enum Damage damage) {
	static const char* const names[] = { "disks/", "disks/side b.d88", "disks/a.d88" };
	static unsigned char zip[SIZE * 4], directory[1024], data[SIZE], packed[SIZE * 2];
	size_t at = 0, end = 0;
	for (int f = 0; f < 3; ++f) {
		size_t const size = f ? SIZE : 0;
		for (size_t i = 0; i < size; ++i) {
			data[i] = (unsigned char) (i / 100 * (size_t) (f + 6) ^ i % 7);
		}
		unsigned long const sum = crc32(0, data, (uInt) size) ^ (f == 2 && damage == SUM_BAD);
		if ((f == 1 && damage == FIRST_BAD) || (f == 2 && damage == SECOND_BAD)) {
			data[SIZE / 2] ^= 0x10;
		}
		size_t length = size;
		bool const deflated = compressed && f;
		if (deflated) {
			z_stream z = { .next_in = data, .avail_in = (uInt) size, .next_out = packed, .avail_out = sizeof(packed) };
			deflateInit2(&z, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
			deflate(&z, Z_FINISH);
			length = z.total_out;
			deflateEnd(&z);
		}
		size_t const start = at, name = strlen(names[f]);
		at += put(zip + at, 0x04034B50, 4);
		unsigned char common[26];
		size_t c = put(common, 20, 2);
		c += put(common + c, 0, 2);
		c += put(common + c, deflated ? 8 : 0, 2);
		c += put(common + c, 0, 4);
		c += put(common + c, sum, 4);
		c += put(common + c, length, 4);
		c += put(common + c, size, 4);
		c += put(common + c, name, 2);
		c += put(common + c, 0, 2);
		memcpy(zip + at, common, c);
		at += c;
		memcpy(zip + at, names[f], name);
		at += name;
		memcpy(zip + at, deflated ? packed : data, length);
		at += length;
		end += put(directory + end, 0x02014B50, 4);
		end += put(directory + end, 20, 2);
		memcpy(directory + end, common, c);
		end += c;
		end += put(directory + end, 0, 2);
		end += put(directory + end, 0, 2);
		end += put(directory + end, 0, 2);
		end += put(directory + end, 0, 4);
		end += put(directory + end, start, 4);
		memcpy(directory + end, names[f], name);
		end += name;
	}
	size_t const start = at;
	memcpy(zip + at, directory, end);
	at += end;
	at += put(zip + at, 0x06054B50, 4);
	at += put(zip + at, 0, 4);
	at += put(zip + at, 3, 2);
	at += put(zip + at, 3, 2);
	at += put(zip + at, end, 4);
	at += put(zip + at, start, 4);
	at += put(zip + at, 0, 2);
	FILE* const f = fopen(path, "wb");
	if (!f || fwrite(zip, 1, at, f) != at || fclose(f)) {
		printf("can't write %s\n", path);
		exit(2);
	}
}

static void check(const char* archive, const char* inside, bool damaged) {
	char path[2048];
	snprintf(path, sizeof(path), "%s#%s", archive, inside);
	void* data = NULL;
	int64_t size = 0;
	bool const read = file_archive_compressed_read(path, &data, NULL, &size) && size == SIZE;
	bool const said = read && zipDamaged(path, data, (size_t) size);
	bool const good = read && said == damaged;
	printf("%-60s %s%s\n", path, !read ? "not read" : said ? "damaged" : "whole", good ? "" : "  WRONG");
	failures += !good;
	free(data);
}

int main(int argc, char** argv) {
	if (argc < 2) {
		return 2;
	}
	for (int compressed = 0; compressed < 2; ++compressed) {
		for (int damage = WHOLE; damage <= SUM_BAD; ++damage) {
			char archive[1024];
			snprintf(archive, sizeof(archive), "%s/set #%d.%s", argv[1], compressed * 4 + damage, compressed ? "ZIP" : "zip");
			writeZip(archive, compressed, (enum Damage) damage);
			check(archive, "disks/side b.d88", damage == FIRST_BAD);
			check(archive, "disks/a.d88", damage == SECOND_BAD || damage == SUM_BAD);
		}
	}
	// A file by itself, one that isn't there, and an archive that isn't
	char path[1024];
	snprintf(path, sizeof(path), "%s/set #0.zip", argv[1]);
	failures += zipDamaged(path, "", 0);
	snprintf(path, sizeof(path), "%s/set #0.zip#none.d88", argv[1]);
	failures += zipDamaged(path, "", 0);
	snprintf(path, sizeof(path), "%s/none.zip#a.d88", argv[1]);
	failures += zipDamaged(path, "", 0);
	printf("%u failures\n", failures);
	return failures != 0;
}
