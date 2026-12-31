/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// gdarchive folder: a .gdi and a .cdi in a .7z and a .zip, written into folder (which must exist), opened
// each of archive.h's ways and read through gdimage.h: every track's sectors must be those put in. The
// .gdi has a track named .iso, which must not be taken for the disc. And an .m3u of two .gdi discs, both
// opened by their number.
#include "archive.h"
#include "gdimage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gdarchive.h"

static unsigned failures;

struct Track {
	uint32_t fad;
	int frames, marker, at;  // at: where the sector's data starts
	int first;               // its first sector's number in the file (a .cdi's keeps its pregap before it)
};

static void check(const char* folder, const char* name, const unsigned char* data, size_t size, const struct Track* tracks, int count, int disc,
                  int discs) {
	static const char* const modes[] = { "in place", "RAM", "compressed RAM", "storage" };
	char path[1024];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	FILE* f = fopen(path, "wb");
	if (!f || fwrite(data, 1, size, f) != size || fclose(f)) {
		printf("can't write %s\n", path);
		exit(2);
	}
	for (int mode = ARCHIVE_IN_PLACE; mode <= ARCHIVE_STORAGE; ++mode) {
		char error[512] = "";
		struct Archive* a = archiveOpen(path, (enum ArchiveMode) mode, folder, error, sizeof(error));
		struct GdImage* g = !a ? NULL : discs == 1 ? gdImageOpen(archiveImage(a), error, sizeof(error)) : gdImageOpenIndex(archiveImage(a), disc, error, sizeof(error));
		const int found = a ? gdImageCount(archiveImage(a)) : 0;
		int bad = 0;
		for (int t = 0; g && t < count; ++t) {
			for (int i = 0; i < tracks[t].frames; ++i) {
				uint8_t sector[2352];
				const uint8_t* s = sector + tracks[t].at;
				const int marker = tracks[t].marker, number = tracks[t].first + i;
				bad += !gdImageRead(g, tracks[t].fad + (uint32_t) i, sector) || s[0] != marker || s[1] != number || s[2046] != marker || s[2047] != number;
			}
		}
		const bool good = g && !bad && found == discs;
		printf("%-10s disc %d of %d  %-15s %s", name, disc + 1, found, modes[mode], good ? "ok" : "WRONG");
		if (!g) {
			printf(": %s", error);
		} else if (bad) {
			printf(": %d sectors", bad);
		}
		printf("\n");
		failures += !good;
		gdImageClose(g);
		archiveClose(a);
	}
	remove(path);
}

int main(int argc, char** argv) {
	if (argc != 2) {
		return 2;
	}
	static const struct Track gdi[] = { { 150, 6, 1, 0, 0 }, { 750, 5, 2, 0, 0 }, { 45150, 7, 3, 16, 0 } };
	static const struct Track cdi[] = { { 150, 10, 4, 0, 150 } };
	check(argv[1], "gdi.7z", gdi_7z, sizeof(gdi_7z), gdi, 3, 0, 1);
	check(argv[1], "gdi.zip", gdi_zip, sizeof(gdi_zip), gdi, 3, 0, 1);
	check(argv[1], "cdi.7z", cdi_7z, sizeof(cdi_7z), cdi, 1, 0, 1);
	check(argv[1], "cdi.zip", cdi_zip, sizeof(cdi_zip), cdi, 1, 0, 1);
	static const struct Track listed[2] = { { 150, 6, 5, 0, 0 }, { 150, 7, 6, 0, 0 } };
	for (int i = 0; i < 2; ++i) {
		check(argv[1], "list.7z", list_7z, sizeof(list_7z), &listed[i], 1, i, 2);
		check(argv[1], "list.zip", list_zip, sizeof(list_zip), &listed[i], 1, i, 2);
	}
	printf("%u failures\n", failures);
	return failures != 0;
}
