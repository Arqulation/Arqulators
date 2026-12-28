/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// discfuzz folder: disc images made to break the readers in disc/, written into folder (which must
// exist) and opened there, each read through if it opens. Built with the address and undefined
// behaviour sanitizers, a write past a buffer, a division by zero or a stack that never ends stops it;
// otherwise it prints each case and whether it opened, and checks that a good image of each kind still
// opens and reads back what was written.
#include "disc.h"
#include "inplace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* folder;
static unsigned failures;

static void path(char* out, size_t size, const char* name) {
	snprintf(out, size, "%s/%s", folder, name);
}

static void writeFile(const char* name, const void* data, size_t size) {
	char p[1024];
	path(p, sizeof p, name);
	FILE* f = fopen(p, "wb");
	if (!f || fwrite(data, 1, size, f) != size) {
		printf("can't write %s\n", p);
		exit(2);
	}
	fclose(f);
}

static void writeText(const char* name, const char* text) {
	writeFile(name, text, strlen(text));
}

// Opens name, reads every sector it says it has (and some it doesn't), and says whether it opened as
// it should have. (raw: an image of whole 2352-byte sectors, else 2048-byte ones the reader fills out)
static void tryOpen(const char* name, bool shouldOpen, bool raw) {
	// (DISCFUZZ_ONLY=name: just that case)
	char const* const only = getenv("DISCFUZZ_ONLY");
	if (only && strcmp(only, name)) {
		return;
	}
	char p[1024];
	path(p, sizeof p, name);
	int const count = discCount(p);
	struct Disc* d = discOpen(p);
	bool good = !d == !shouldOpen;
	if (d) {
		struct Toc toc;
		discToc(d, &toc);
		uint8_t buf[2352 + 96], pw[96];
		for (int32_t lba = -160; lba < 200; lba++) {
			discReadRaw(d, lba, buf);
			discReadPw(d, lba, pw);
		}
		// A good image's first sector is what it was made with
		if (shouldOpen) {
			discReadRaw(d, 0, buf);
			good = good && buf[0x10] == 0x5A && (!raw || buf[2351] == 0xA5);
		}
		discClose(d);
	}
	printf("%-12s %s (%d)%s\n", name, d ? "opened" : "not opened", count, good ? "" : "  WRONG");
	failures += !good;
}

static void put32be(uint8_t* p, uint32_t v) {
	for (int i = 0; i < 4; i++) {
		p[i] = (uint8_t) (v >> (24 - 8 * i));
	}
}

static void put64be(uint8_t* p, uint64_t v) {
	put32be(p, (uint32_t) (v >> 32));
	put32be(p + 4, (uint32_t) v);
}

static void put16le(uint8_t* p, uint32_t v) {
	p[0] = (uint8_t) v;
	p[1] = (uint8_t) (v >> 8);
}

static void put32le(uint8_t* p, uint32_t v) {
	put16le(p, v);
	put16le(p + 2, v >> 16);
}

// A .pbp whose sectors name some other place, as a ripped image's may: each is read naming its own, so
// that a seek to it ends, and one with no sync pattern is read as it is
static void tryPbpMoved(void) {
	static uint8_t pbp[0x28 + 0x100000 + 16 * 2352];
	memcpy(pbp, "\0PBP", 4);
	put32le(pbp + 0x24, 0x28);
	uint8_t* psar = pbp + 0x28;
	memcpy(psar, "PSISOIMG0000", 12);
	uint8_t* toc = psar + 0x800;
	toc[17] = 0x01;  // one track,
	toc[28] = 0x02;  // of 16 sectors (the lead-out at 00:02:16),
	toc[29] = 0x16;
	toc[30] = 0x41;
	toc[32] = 0x01;
	toc[38] = 0x02;  // from 00:02:00
	put16le(psar + 0x4004, 16 * 2352);
	// (all but the last have a header, and it says 00:30:00)
	for (int i = 0; i < 16; i++) {
		uint8_t* s = psar + 0x100000 + i * 2352;
		if (i < 15) {
			memset(s + 1, 0xFF, 10);
			s[13] = 0x30;
			s[15] = 2;
		}
		s[0x10] = 0x5A;
		s[2351] = 0xA5;
	}
	writeFile("moved.pbp", pbp, sizeof pbp);
	tryOpen("moved.pbp", true, true);
	char p[1024];
	path(p, sizeof p, "moved.pbp");
	struct Disc* d = discOpen(p);
	if (!d) {
		return;
	}
	bool good = true;
	for (int lba = 0; lba < 16; lba++) {
		uint8_t buf[2352 + 96], want[2352];
		memcpy(want, psar + 0x100000 + lba * 2352, 2352);
		if (lba < 15) {
			want[13] = 0x02;
			want[14] = (uint8_t) (lba / 10 << 4 | lba % 10);
		}
		discReadRaw(d, lba, buf);
		good = good && !memcmp(buf, want, 2352);
	}
	printf("%-12s headers %s\n", "moved.pbp", good ? "good" : "WRONG");
	failures += !good;
	discClose(d);
}

// A version 5 CHD with no compression: hunks of hunkBytes, all of them 0x5A..0xA5 sectors (or zeros if
// they aren't whole frames), and one data track's metadata.
static void writeChd(const char* name, uint32_t hunkBytes, uint32_t hunks) {
	char meta[256];
	int const metaLen = snprintf(meta, sizeof meta,
		"TRACK:1 TYPE:MODE1_RAW SUBTYPE:NONE FRAMES:%u PREGAP:0 PGTYPE:MODE1 PGSUB:RW POSTGAP:0",
		hunkBytes * hunks / 2448) + 1;
	size_t const mapOffset = 124, metaOffset = mapOffset + 4 * (size_t) hunks;
	size_t const dataOffset = (metaOffset + 16 + (size_t) metaLen + hunkBytes - 1) / hunkBytes * hunkBytes;
	size_t const size = dataOffset + (size_t) hunks * hunkBytes;
	uint8_t* f = calloc(1, size);
	memcpy(f, "MComprHD", 8);
	put32be(f + 8, 124);
	put32be(f + 12, 5);
	put64be(f + 32, (uint64_t) hunkBytes * hunks);
	put64be(f + 40, mapOffset);
	put64be(f + 48, metaOffset);
	put32be(f + 56, hunkBytes);
	put32be(f + 60, hunkBytes % 2448 ? hunkBytes : 2448);
	for (uint32_t h = 0; h < hunks; h++) {
		put32be(f + mapOffset + 4 * h, (uint32_t) (dataOffset / hunkBytes + h));
	}
	put32be(f + metaOffset, 0x43485432);  // CHT2
	put32be(f + metaOffset + 4, (uint32_t) metaLen);
	memcpy(f + metaOffset + 16, meta, (size_t) metaLen);
	for (size_t at = dataOffset; at + 2448 <= size; at += 2448) {
		f[at + 0x10] = 0x5A;
		f[at + 2351] = 0xA5;
	}
	writeFile(name, f, size);
	free(f);
}

// A zip with one member stored, its sizes as given in the central directory (0xFFFFFFFF there and the
// real ones in a Zip64 field when zip64 is set)
static void writeZip(const char* zipName, const char* member, const void* data, uint32_t size, bool zip64,
	uint64_t zip64Size) {
	size_t const nameLen = strlen(member);
	uint8_t* z = calloc(1, 30 + nameLen + size + 46 + nameLen + 20 + 22);
	size_t at = 0;
	put32le(z, 0x04034B50);
	put16le(z + 8, 0);
	put32le(z + 18, size);
	put32le(z + 22, size);
	put16le(z + 26, (uint32_t) nameLen);
	memcpy(z + 30, member, nameLen);
	memcpy(z + 30 + nameLen, data, size);
	at = 30 + nameLen + size;
	size_t const dir = at;
	put32le(z + at, 0x02014B50);
	put32le(z + at + 20, zip64 ? 0xFFFFFFFF : size);
	put32le(z + at + 24, zip64 ? 0xFFFFFFFF : size);
	put16le(z + at + 28, (uint32_t) nameLen);
	put16le(z + at + 30, zip64 ? 20 : 0);
	put32le(z + at + 42, 0);
	memcpy(z + at + 46, member, nameLen);
	at += 46 + nameLen;
	if (zip64) {
		put16le(z + at, 1);
		put16le(z + at + 2, 16);
		put32le(z + at + 4, (uint32_t) zip64Size);
		put32le(z + at + 8, (uint32_t) (zip64Size >> 32));
		put32le(z + at + 12, (uint32_t) zip64Size);
		put32le(z + at + 16, (uint32_t) (zip64Size >> 32));
		at += 20;
	}
	put32le(z + at, 0x06054B50);
	put16le(z + at + 8, 1);
	put16le(z + at + 10, 1);
	put32le(z + at + 12, (uint32_t) (at - dir));
	put32le(z + at + 16, (uint32_t) dir);
	writeFile(zipName, z, at + 22);
	free(z);
}

static uint8_t bcd(int v) {
	return (uint8_t) (v / 10 << 4 | v % 10);
}

static void putMsf(uint8_t* p, int32_t sectors) {
	p[0] = bcd(sectors / 75 / 60);
	p[1] = bcd(sectors / 75 % 60);
	p[2] = bcd(sectors % 75);
}

// A .pbp of one disc: a data track of one uncompressed block (a.bin's first sector over and over), and
// audio tracks listed at starts, with the table's image length. The table's tracks must come out in
// order and end before the lead-out, those in the image where the table has them.
static void tryPbp(const char* name, int tracks, const int32_t* starts, int32_t length, const uint8_t* sector, bool shouldOpen) {
	static uint8_t pbp[0x28 + 0x100000 + 16 * 2352];
	memset(pbp, 0, sizeof pbp);
	memcpy(pbp, "\0PBP", 4);
	put32le(pbp + 0x24, 0x28);
	uint8_t* psar = pbp + 0x28;
	memcpy(psar, "PSISOIMG0000", 12);
	uint8_t* toc = psar + 0x800;
	toc[2] = 0xA0;
	toc[12] = 0xA1;
	toc[17] = bcd(tracks);
	toc[22] = 0xA2;
	putMsf(toc + 27, length + 150);
	for (int i = 0; i < tracks; i++) {
		uint8_t* e = toc + 30 + i * 10;
		e[0] = i ? 0x01 : 0x41;
		e[2] = bcd(i + 1);
		putMsf(e + 7, starts[i] + 150);
	}
	put32le(psar + 0x4000, 0);
	put16le(psar + 0x4004, 16 * 2352);
	for (int i = 0; i < 16; i++) {
		memcpy(psar + 0x100000 + i * 2352, sector, 2352);
	}
	writeFile(name, pbp, sizeof pbp);
	tryOpen(name, shouldOpen, true);
	char p[1024];
	path(p, sizeof p, name);
	struct Disc* d = discOpen(p);
	if (!d) {
		return;
	}
	struct Toc t;
	discToc(d, &t);
	bool good = t.last_track == tracks;
	for (int x = 2; x <= tracks; x++) {
		good = good && t.tracks[x].lba > t.tracks[x - 1].lba;
	}
	good = good && t.tracks[100].lba > t.tracks[tracks].lba;
	// The lead-out where the table has it, when its tracks are in order and in the image
	bool sound = starts[tracks - 1] < length;
	for (int x = 1; x < tracks; x++) {
		sound = sound && starts[x] > starts[x - 1];
	}
	if (sound) {
		good = good && (int32_t) t.tracks[100].lba == length;
	}
	// A track the table places soundly stays there
	if (tracks > 1 && starts[1] > starts[0] && (tracks == 2 || starts[2] > starts[1])) {
		good = good && (int32_t) t.tracks[2].lba == starts[1];
	}
	uint8_t buf[2352 + 96];
	discReadRaw(d, 0, buf);
	good = good && buf[2351] == 0xA5;
	// A track the image doesn't hold is silent
	if (tracks > 1) {
		discReadRaw(d, t.tracks[tracks].lba + 10, buf);
		for (int i = 0; i < 2352; i++) {
			good = good && !buf[i];
		}
	}
	printf("%-12s table %s\n", name, good ? "good" : "WRONG");
	failures += !good;
	discClose(d);
}

int main(int argc, char** argv) {
	if (argc != 2) {
		return 2;
	}
	folder = argv[1];
	// Ten sectors: each starts 0x5A at 0x10 and ends 0xA5
	static uint8_t bin[10 * 2352];
	for (int s = 0; s < 10; s++) {
		bin[s * 2352 + 0x10] = 0x5A;
		bin[s * 2352 + 2351] = 0xA5;
	}
	writeFile("a.bin", bin, sizeof bin);
	writeFile("b.img", bin, sizeof bin);
	tryPbpMoved();

	// Cue sheets: a good one; more FILE lines than a disc has tracks; a track before any file
	writeText("good.cue", "FILE \"a.bin\" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n");
	tryOpen("good.cue", true, true);
	static char many[200 * 32];
	size_t n = 0;
	for (int i = 0; i < 150; i++) {
		n += (size_t) snprintf(many + n, sizeof many - n, "FILE \"a.bin\" BINARY\n");
	}
	snprintf(many + n, sizeof many - n, "  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n");
	writeText("files.cue", many);
	tryOpen("files.cue", false, true);
	writeText("nofile.cue", "  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n  TRACK 02 AUDIO\n    INDEX 01 00:02:00\n");
	tryOpen("nofile.cue", false, true);

	// A .ccd with no .sub: a good one, and one that names its track again and again
	writeText("b.ccd", "[TRACK 1]\nMODE=1\nINDEX 1=0\n");
	tryOpen("b.ccd", true, true);
	writeFile("c.img", bin, sizeof bin);
	static char ccd[500 * 40];
	n = 0;
	for (int i = 0; i < 400; i++) {
		n += (size_t) snprintf(ccd + n, sizeof ccd - n, "[TRACK 1]\nMODE=1\nINDEX 1=%d\n", i ? 99999999 : 0);
	}
	writeText("c.ccd", ccd);
	tryOpen("c.ccd", true, true);

	// A list that names itself, and two that name each other
	writeText("self.m3u", "self.m3u\n");
	tryOpen("self.m3u", false, true);
	writeText("x.m3u", "y.m3u\n");
	writeText("y.m3u", "x.m3u\n");
	tryOpen("x.m3u", false, true);

	// A list that names a .bin: by its sheet when it has one beside it, else as one data track of whole
	// sectors, which start with their sync pattern. A .bin by itself stays refused.
	static uint8_t raw[10 * 2352];
	for (int s = 0; s < 10; s++) {
		memset(raw + s * 2352 + 1, 0xFF, 10);
		raw[s * 2352 + 15] = 2;
		raw[s * 2352 + 0x10] = 0x5A;
		raw[s * 2352 + 2351] = 0xA5;
	}
	writeFile("alone.bin", raw, sizeof raw);
	writeText("alone.m3u", "alone.bin\n");
	tryOpen("alone.m3u", true, true);
	tryOpen("alone.bin", false, true);
	writeFile("sheet.bin", bin, sizeof bin);
	writeText("sheet.cue", "FILE \"sheet.bin\" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n");
	writeText("sheet.m3u", "sheet.bin\n");
	tryOpen("sheet.m3u", true, true);
	writeText("notdisc.m3u", "a.bin\n");
	tryOpen("notdisc.m3u", false, true);

	// CHDs: a good one; one whose hunks don't hold whole frames
	writeChd("good.chd", 8 * 2448, 4);
	tryOpen("good.chd", true, true);
	writeChd("small.chd", 2048, 16);
	tryOpen("small.chd", false, true);

	// Zips: a good one (with its size in a Zip64 field), holding an .iso; one holding a cue sheet whose
	// Zip64 size is past what an int64_t holds
	static uint8_t iso[10 * 2048];
	for (int s = 0; s < 10; s++) {
		iso[s * 2048] = 0x5A;
	}
	writeZip("good.zip", "good.iso", iso, sizeof iso, true, sizeof iso);
	char const* const sheet = "FILE \"a.bin\" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n";
	tryOpen("good.zip", true, false);
	writeZip("huge.zip", "huge.cue", sheet, (uint32_t) strlen(sheet), true, UINT64_MAX);
	tryOpen("huge.zip", false, true);
	// The same member's text read straight from the archive, as a core reading a sheet of its own does
	if (!getenv("DISCFUZZ_ONLY") || !strcmp(getenv("DISCFUZZ_ONLY"), "huge.zip text")) {
		char p[1024];
		path(p, sizeof p, "huge.zip");
		struct InPlace* a = inPlaceOpen(p);
		char* text = a ? inPlaceText(a, 0) : NULL;
		printf("%-12s %s\n", "huge.zip text", text ? "read  WRONG" : "not read");
		failures += !a || text;
		free(text);
		if (a) {
			inPlaceClose(a);
		}
	}

	// .pbp tables as converters that leave the audio out write them: tracks past the image's end, or all
	// with the same start
	int32_t const inside[] = { 0, 4, 8 };
	tryPbp("good.pbp", 3, inside, 16, bin, true);
	int32_t const past[] = { 0, 126490, 133049 };
	tryPbp("past.pbp", 3, past, 16, bin, true);
	int32_t same[60] = { 0 };
	for (int i = 1; i < 60; i++) {
		same[i] = 8;
	}
	tryPbp("same.pbp", 60, same, 16, bin, true);
	int32_t const back[] = { 0, 9, 5 };
	tryPbp("back.pbp", 3, back, 16, bin, true);
	tryPbp("empty.pbp", 1, inside, 0, bin, false);

	printf("%u wrong\n", failures);
	return failures ? 1 : 0;
}
