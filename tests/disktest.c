/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// disktest: floppy images (floppy/) made here, their sectors found again in the cells as a controller finds
// them; writes, across the index hole too; changes saved and loaded; then thousands of spoilt images and
// changes, which must not read or write outside their memory (build with -fsanitize=address,undefined to see).
#include "disk.h"
#include "crc32.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

static void check(const char* what, long long got, long long want) {
	checks++;
	if (got != want) {
		printf("%s: %lld, not %lld\n", what, got, want);
		failures++;
	}
}

static uint32_t seed = 1;

static uint32_t dice(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

// A turn and a bit of a track's bits, so what goes over the index hole is found whole
static uint8_t* readBits(const struct ArqDiskTrack* t, uint32_t random, uint32_t* count) {
	struct ArqDiskAt at = { 0, 0, random };
	*count = t->count + 80000;
	uint8_t* const bits = malloc(*count);
	uint32_t before = 0, ends = 0;
	for (uint32_t i = 0; i < *count; i++) {
		bits[i] = (uint8_t) arqDiskNext(t, &at, &ends);
		if (ends <= before && i % t->count) {
			check("cells' times go up", 0, 1);
		}
		before = ends == ARQ_DISK_TURN ? 0 : ends;
	}
	return bits;
}

static uint32_t cells(const uint8_t* bits, uint32_t n) {
	uint32_t v = 0;
	for (int i = 0; i < 16; i++) {
		v = v << 1 | bits[n + (uint32_t) i];
	}
	return v;
}

static uint8_t byteAt(const uint8_t* bits, uint32_t n) {
	uint8_t v = 0;
	for (uint32_t i = 1; i < 16; i += 2) {
		v = (uint8_t) (v << 1 | bits[n + i]);
	}
	return v;
}

static uint16_t crcOf(const uint8_t* bits, uint32_t n, uint32_t bytes) {
	uint16_t crc = 0xFFFF;
	for (uint32_t i = 0; i < bytes; i++) {
		crc ^= (uint16_t) (byteAt(bits, n + i * 16) << 8);
		for (int b = 0; b < 8; b++) {
			crc = (uint16_t) (crc << 1 ^ (crc & 0x8000 ? 0x1021 : 0));
		}
	}
	return crc;
}

struct Found {
	bool id, idGood, data, dataGood, deleted;
	uint8_t bytes[8192];
};

// The first sector with a number, as a controller finds it
static struct Found find(const struct ArqDiskTrack* t, uint8_t number, uint32_t size, uint32_t random) {
	uint32_t count;
	uint8_t* const bits = readBits(t, random, &count);
	struct Found f = { 0 };
	for (uint32_t n = 0; n < t->count && !f.id; n++) {
		if (cells(bits, n) != 0x4489 || cells(bits, n + 16) != 0x4489 || cells(bits, n + 32) != 0x4489 || byteAt(bits, n + 48) != 0xFE ||
			byteAt(bits, n + 96) != number) {
			continue;
		}
		f.id = true;
		f.idGood = !crcOf(bits, n, 10);
		for (uint32_t m = n + 160; m < n + 160 + 16 * 60; m++) {
			if (cells(bits, m) == 0x4489 && cells(bits, m + 16) == 0x4489 && cells(bits, m + 32) == 0x4489) {
				uint8_t const mark = byteAt(bits, m + 48);
				f.data = mark == 0xFB || mark == 0xF8;
				f.deleted = mark == 0xF8;
				f.dataGood = f.data && !crcOf(bits, m, 4 + size + 2);
				for (uint32_t i = 0; f.data && i < size; i++) {
					f.bytes[i] = byteAt(bits, m + 64 + i * 16);
				}
				break;
			}
		}
	}
	free(bits);
	return f;
}

static uint8_t* noise(size_t size) {
	uint8_t* const p = malloc(size);
	for (size_t i = 0; i < size; i++) {
		p[i] = (uint8_t) (dice() >> 11);
	}
	return p;
}

static void sectorImage(unsigned cylinders, unsigned heads, unsigned sectors) {
	size_t const size = (size_t) cylinders * heads * sectors * 512;
	uint8_t* const image = noise(size);
	image[0x0B] = 0;
	struct ArqDisk* const d = arqDiskOpen(image, size);
	check("a sector image opens", d != NULL, 1);
	check("its cylinders", arqDiskCylinders(d), cylinders);
	check("its heads", arqDiskHeads(d), heads);
	int good = 0;
	for (unsigned c = 0; c < cylinders; c += 13) {
		for (unsigned h = 0; h < heads; h++) {
			for (unsigned s = 0; s < sectors; s++) {
				struct Found const f = find(arqDiskTrack(d, c, h), (uint8_t) (s + 1), 512, 1);
				good += f.idGood && f.dataGood && !memcmp(f.bytes, image + ((size_t) (c * heads + h) * sectors + s) * 512, 512) ? 0 : 1;
			}
		}
	}
	check("sectors not read back", good, 0);
	arqDiskClose(d);
	free(image);
}

// A disk whose empty end was left out of its file, but for what its boot sector says
static void shortImage(void) {
	uint8_t* const image = noise(100000);
	static const uint8_t numbers[] = { 0x00, 0x02, 2, 1, 0, 2, 112, 0, 0xA0, 0x05, 0xF9, 3, 0, 9, 0, 2, 0 };
	memcpy(image + 0x0B, numbers, sizeof(numbers));
	struct ArqDisk* const d = arqDiskOpen(image, 100000);
	check("a short image opens", d != NULL, 1);
	check("with all its cylinders", arqDiskCylinders(d), 80);
	struct Found const f = find(arqDiskTrack(d, 79, 1), 9, 512, 1);
	check("the rest is formatted", f.dataGood && f.bytes[0] == 0xE5 && f.bytes[511] == 0xE5, 1);
	arqDiskClose(d);
	image[0x0C] = 0;
	check("not without them", arqDiskOpen(image, 100000) == NULL, 1);
	free(image);
}

// Sectors an MSX image marks as unreadable: one with a wrong CRC and one that isn't there
static void unreadSectors(void) {
	uint8_t* const image = noise(737280);
	image[0x0B] = 0;
	memcpy(image + 4 * 512, "_ErrSec_\x04", 9);
	memcpy(image + 6 * 512, "_ErrSec_\x08", 9);
	struct ArqDisk* const d = arqDiskOpen(image, 737280);
	const struct ArqDiskTrack* const t = arqDiskTrack(d, 0, 0);
	struct Found const bad = find(t, 5, 512, 1), next = find(t, 6, 512, 1);
	check("a sector marked for its CRC is found", bad.idGood && bad.data, 1);
	check("and its CRC is wrong", bad.dataGood, 0);
	check("one marked as not found isn't there", find(t, 7, 512, 1).id, 0);
	check("the one between is good", next.idGood && next.dataGood && !memcmp(next.bytes, image + 5 * 512, 512), 1);
	arqDiskClose(d);
	free(image);
}

// A one-sided disk in a file filled out to a two-sided one's size: with anything after it, it's what the size says
static void filledImage(void) {
	uint8_t* const image = calloc(1, 737280);
	uint8_t* const some = noise(360 * 512);
	memcpy(image, some, 360 * 512);
	static const uint8_t numbers[] = { 0x00, 0x02, 1, 1, 0, 2, 64, 0, 0x68, 0x01, 0xFC, 2, 0, 9, 0, 1, 0 };
	memcpy(image + 0x0B, numbers, sizeof(numbers));
	struct ArqDisk* d = arqDiskOpen(image, 737280);
	check("a filled out image's heads", arqDiskHeads(d), 1);
	check("and its cylinders", arqDiskCylinders(d), 40);
	struct Found const f = find(arqDiskTrack(d, 3, 0), 2, 512, 1);
	check("its sectors are where they were", f.dataGood && !memcmp(f.bytes, image + (3 * 9 + 1) * 512, 512), 1);
	arqDiskClose(d);
	image[737279] = 1;
	d = arqDiskOpen(image, 737280);
	check("one with more has both sides", arqDiskHeads(d), 2);
	arqDiskClose(d);
	free(some);
	free(image);
}

static uint32_t half(const uint8_t* bits, uint32_t n) {
	uint32_t v = 0;
	for (uint32_t i = 0; i < 32; i++) {
		v = v << 1 | (i & 1 ? bits[n + i] : 0);
	}
	return v;
}

static uint32_t joined(const uint8_t* bits, uint32_t n, uint32_t apart) { return half(bits, n) << 1 | half(bits, n + apart); }

static void amigaImage(void) {
	uint8_t* const image = noise(901120);
	struct ArqDisk* const d = arqDiskOpen(image, 901120);
	check("an .adf's kind", arqDiskKind(d), ARQ_DISK_ADF);
	unsigned seen = 0, bad = 0;
	uint32_t count;
	const struct ArqDiskTrack* const t = arqDiskTrack(d, 39, 1);
	uint8_t* const bits = readBits(t, 1, &count);
	for (uint32_t n = 0; n < t->count; n++) {
		if (cells(bits, n) != 0x4489 || cells(bits, n + 16) != 0x4489) {
			continue;
		}
		uint32_t const at = n + 32, header = joined(bits, at, 32), s = header >> 8 & 0xFF;
		uint32_t sum = 0;
		for (uint32_t i = 0; i < 10; i++) {
			sum ^= half(bits, at + i * 32);
		}
		bad += header >> 16 != (0xFF00 | 79) || (header & 0xFF) != 11 - s || s > 10 || sum != joined(bits, at + 320, 32);
		sum = 0;
		for (uint32_t i = 0; i < 256; i++) {
			sum ^= half(bits, at + 448 + i * 32);
		}
		bad += sum != joined(bits, at + 384, 32);
		for (uint32_t i = 0; i < 128 && s < 11; i++) {
			uint32_t const v = joined(bits, at + 448 + i * 32, 4096);
			const uint8_t* const p = image + (79 * 11 + s) * 512 + i * 4;
			bad += v != ((uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3]);
		}
		seen |= 1u << (s & 31);
		n += 31;
	}
	check("an .adf's sectors", seen, 0x7FF);
	check("an .adf's errors", bad, 0);
	free(bits);
	arqDiskClose(d);
	free(image);
}

// An extended .dsk of a cylinder: each sector's number, size, status, stored bytes
static const struct {
	uint8_t number, size, st1, st2;
	uint16_t stored;
} cpcSectors[] = {
	{ 0xC1, 2, 0, 0, 512 }, { 0xC6, 2, 0x20, 0x20, 512 }, { 0xC2, 2, 0, 0x40, 512 }, { 0xC7, 2, 0x20, 0x20, 1536 },
	{ 0xC3, 2, 0x20, 0, 512 }, { 0xC8, 1, 0, 0, 256 }, { 0xC4, 2, 0x01, 0x01, 0 },
};
enum { CPC_SECTORS = sizeof(cpcSectors) / sizeof(*cpcSectors), CPC_SIZE = 0x100 + 0x1100 };

static uint8_t* cpcImage(void) {
	uint8_t* const p = noise(CPC_SIZE);
	memset(p, 0, 0x200);
	memcpy(p, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
	p[0x30] = 1, p[0x31] = 1, p[0x34] = 0x11;
	uint8_t* const t = p + 0x100;
	memcpy(t, "Track-Info\r\n", 12);
	t[0x14] = 2, t[0x15] = CPC_SECTORS, t[0x16] = 0x20, t[0x17] = 0xE5;
	for (int i = 0; i < CPC_SECTORS; i++) {
		uint8_t* const e = t + 0x18 + 8 * i;
		e[2] = cpcSectors[i].number, e[3] = cpcSectors[i].size, e[4] = cpcSectors[i].st1, e[5] = cpcSectors[i].st2;
		e[6] = (uint8_t) cpcSectors[i].stored, e[7] = (uint8_t) (cpcSectors[i].stored >> 8);
	}
	// The weak one's copies: alike but for ten bytes
	uint8_t* const weak = t + 0x100 + 3 * 512;
	memcpy(weak + 512, weak, 512);
	memcpy(weak + 1024, weak, 512);
	for (int i = 100; i < 110; i++) {
		weak[512 + i] ^= 0xFF;
	}
	return p;
}

static void cpcDisk(void) {
	uint8_t* const image = cpcImage();
	struct ArqDisk* const d = arqDiskOpen(image, CPC_SIZE);
	check("a .dsk's kind", arqDiskKind(d), ARQ_DISK_CPC);
	const struct ArqDiskTrack* const t = arqDiskTrack(d, 0, 0);
	size_t at = 0x200;
	for (int i = 0; i < CPC_SECTORS; i++) {
		uint32_t const size = 128u << cpcSectors[i].size;
		struct Found const f = find(t, cpcSectors[i].number, size, 1);
		check("a .dsk's ID", f.id, 1);
		check("its ID's CRC", f.idGood, i != 4);
		check("its data field", f.data, i != 6);
		check("its data's CRC", f.dataGood, i != 1 && i != 3 && i != 6);
		check("deleted", f.deleted, i == 2);
		if (i == 3) {
			struct Found const again = find(t, cpcSectors[i].number, size, 77);
			check("weak bytes differ", memcmp(f.bytes + 100, again.bytes + 100, 10) != 0, 1);
			check("the rest don't", !memcmp(f.bytes, image + at, 100) && !memcmp(f.bytes + 110, image + at + 110, 402), 1);
			struct Found const same = find(t, cpcSectors[i].number, size, 1);
			check("the same seed reads the same", !memcmp(f.bytes, same.bytes, 512), 1);
		} else if (f.data) {
			check("its bytes", memcmp(f.bytes, image + at, size), 0);
		}
		at += cpcSectors[i].stored;
	}
	check("a track that isn't there is weak", arqDiskTrack(d, 5, 1)->weak != NULL, 1);
	// A write over part of a weak sector's track, and of an unformatted one, saved and loaded
	uint8_t const zeros[100] = { 0 };
	for (unsigned c = 0; c <= 5; c += 5) {
		arqDiskWrite(d, c, 0, 1000000, zeros, 800, 1600000);
	}
	size_t const size = arqDiskChangesSize(d);
	uint8_t* const saved = malloc(2 * size);
	arqDiskChangesSave(d, saved, size);
	struct ArqDisk* const other = arqDiskOpen(image, CPC_SIZE);
	check("weak changes load", arqDiskChangesLoad(other, saved, size), 1);
	check("and are the same", arqDiskChangesSave(other, saved + size, size) && !memcmp(saved, saved + size, size), 1);
	check("and still weak", arqDiskTrack(other, 0, 0)->weak && arqDiskTrack(other, 5, 0)->weak, 1);
	arqDiskClose(other);
	free(saved);
	arqDiskClose(d);
	free(image);
}

// A track of one 8 KB sector, and one whose 8 KB sector has another inside it
static void manySectors(void) {
	enum { COUNT = 40, SIZE = 0x100 + 0x200 + COUNT * 128 };
	uint8_t* const image = noise(SIZE);
	memset(image, 0, 0x300);
	memcpy(image, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
	image[0x30] = 1, image[0x31] = 1, image[0x34] = 0x16;
	uint8_t* const t = image + 0x100;
	memcpy(t, "Track-Info\r\n", 12);
	t[0x15] = COUNT, t[0x16] = 10;
	for (int i = 0; i < COUNT; i++) {
		t[0x18 + 8 * i + 2] = (uint8_t) (i + 1);
		t[0x18 + 8 * i + 6] = 128;
	}
	struct ArqDisk* const d = arqDiskOpen(image, SIZE);
	int good = 0;
	for (int i = 0; i < COUNT; i += 13) {
		struct Found const f = find(arqDiskTrack(d, 0, 0), (uint8_t) (i + 1), 128, 1);
		good += f.idGood && f.dataGood && !memcmp(f.bytes, t + 0x200 + i * 128, 128);
	}
	check("forty sectors on a track", good, 4);
	arqDiskClose(d);
	free(image);
}

// A sector with a wrong CRC and one reading: weak on track 0 where most are deleted, and otherwise the same each time
static void speedlock(void) {
	enum { SECTORS = 9, TRACK = 0x100 + SECTORS * 512, SIZE = 0x100 + 2 * TRACK };
	for (int marked = 0; marked < 2; marked++) {
		uint8_t* const image = noise(SIZE);
		memset(image, 0, 0x100);
		memcpy(image, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
		image[0x30] = 2, image[0x31] = 1, image[0x34] = image[0x35] = TRACK >> 8;
		for (int t = 0; t < 2; t++) {
			uint8_t* const b = image + 0x100 + t * TRACK;
			memset(b, 0, 0x100);
			memcpy(b, "Track-Info\r\n", 12);
			b[0x10] = (uint8_t) t, b[0x14] = 2, b[0x15] = SECTORS, b[0x16] = 82;
			for (int i = 0; i < SECTORS; i++) {
				uint8_t* const e = b + 0x18 + 8 * i;
				e[0] = (uint8_t) t, e[2] = (uint8_t) (i + 1), e[3] = 2, e[7] = 2;
				e[4] = i == 1 ? 0x20 : 0;
				e[5] = i == 1 ? 0x20 : i > 2 && marked ? 0x40 : 0;
			}
		}
		struct ArqDisk* const d = arqDiskOpen(image, SIZE);
		for (unsigned t = 0; t < 2; t++) {
			const struct ArqDiskTrack* const track = arqDiskTrack(d, t, 0);
			struct Found const one = find(track, 2, 512, 1), two = find(track, 2, 512, 99);
			check("a Speedlock sector differs", one.id && two.id && memcmp(one.bytes, two.bytes, 512) != 0, !t && marked);
			check("the one before it doesn't", find(track, 1, 512, 1).dataGood && find(track, 1, 512, 99).dataGood, 1);
			check("nor the one after", find(track, 3, 512, 1).dataGood && find(track, 3, 512, 99).dataGood, 1);
		}
		arqDiskClose(d);
		free(image);
	}
}

// The older kind of .dsk with one track size in its header, that of its first track alone: the next is longer, the last like the first
static void oldSizes(void) {
	enum { SMALL = 0x100 + 9 * 512, LARGE = 0x100 + 5 * 1024, SIZE = 0x100 + SMALL + 2 * LARGE + SMALL };
	uint8_t* const image = noise(SIZE);
	memset(image, 0, 0x100);
	memcpy(image, "MV - CPCEMU Disk-File\r\nDisk-Info\r\n", 34);
	image[0x30] = 4, image[0x31] = 1, image[0x33] = SMALL >> 8;
	uint8_t* b = image + 0x100;
	const uint8_t* firsts[4];
	for (unsigned t = 0; t < 4; t++) {
		bool const large = t == 1 || t == 2;
		memset(b, 0, 0x100);
		memcpy(b, "Track-Info\r\n", 12);
		b[0x10] = (uint8_t) t, b[0x14] = large ? 3 : 2, b[0x15] = large ? 5 : 9, b[0x16] = 0x4E;
		for (unsigned i = 0; i < b[0x15]; i++) {
			uint8_t* const e = b + 0x18 + 8 * i;
			e[0] = (uint8_t) t, e[2] = (uint8_t) (i + 1), e[3] = b[0x14];
		}
		firsts[t] = b + 0x100;
		b += large ? LARGE : SMALL;
	}
	struct ArqDisk* const d = arqDiskOpen(image, SIZE);
	for (unsigned t = 0; t < 4; t++) {
		uint32_t const size = t == 1 || t == 2 ? 1024 : 512, last = t == 1 || t == 2 ? 5 : 9;
		struct Found const f = find(arqDiskTrack(d, t, 0), (uint8_t) last, size, 1);
		check("a track of its own size", f.idGood && f.dataGood && !memcmp(f.bytes, firsts[t] + (last - 1) * size, size), 1);
	}
	arqDiskClose(d);
	free(image);
}

static void longSectors(void) {
	enum { SIZE = 0x100 + 0x2400 };
	for (int inside = 0; inside < 2; inside++) {
		uint8_t* const image = noise(SIZE);
		memset(image, 0, 0x200);
		memcpy(image, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
		image[0x30] = 1, image[0x31] = 1, image[0x34] = 0x24;
		uint8_t* const t = image + 0x100;
		memcpy(t, "Track-Info\r\n", 12);
		t[0x15] = (uint8_t) (1 + inside), t[0x16] = 0x20;
		static const uint8_t entries[16] = { 0, 0, 0xC1, 6, 0x20, 0x20, 0, 0x20, 0, 0, 7, 2, 0, 0, 0, 2 };
		memcpy(t + 0x18, entries, inside ? 16 : 8);
		static const uint8_t id[8] = { 0xA1, 0xA1, 0xA1, 0xFE, 0, 0, 7, 2 };
		if (inside) {
			memcpy(t + 0x100 + 1000, id, 8);
		}
		struct ArqDisk* const d = arqDiskOpen(image, SIZE);
		const struct ArqDiskTrack* const track = arqDiskTrack(d, 0, 0);
		check("a long sector's track is a turn long", track->count <= 100000, 1);
		struct Found const big = find(track, 0xC1, 512, 1);
		check("its long sector", big.idGood && big.data && !memcmp(big.bytes, t + 0x100, 512), 1);
		if (inside) {
			struct Found const small = find(track, 7, 512, 1);
			check("the one inside it", small.idGood && small.dataGood && !memcmp(small.bytes, t + 0x2100, 512), 1);
		}
		arqDiskClose(d);
		free(image);
	}
}

static uint32_t putCrc(uint8_t* p, uint32_t n, const uint8_t* from, uint32_t size);

// A .d88 whose long sector was read on through two whole ones and the third's start: they're as far apart as they were
static void sectorsInside(void) {
	enum { LONG = 1024, SHORT = 256, GAP = 31, HEADER = 0x2B0, COUNT = 20, SIZE = HEADER + 4 * (16 + LONG) + COUNT * (16 + SHORT) };
	uint8_t* const image = calloc(1, SIZE);
	static uint8_t turn[LONG + 1024];
	memset(turn, 0x4E, sizeof(turn));
	uint32_t n = 20;
	for (int i = 1; i <= 3; i++) {
		static const uint8_t id[4] = { 0xA1, 0xA1, 0xA1, 0xFE }, data[4] = { 0xA1, 0xA1, 0xA1, 0xFB };
		uint8_t const number[4] = { 0, 0, (uint8_t) i, 1 };
		memset(turn + n, 0, 12);
		memcpy(turn + n + 12, id, 4);
		memcpy(turn + n + 16, number, 4);
		putCrc(turn, n + 20, turn + n + 15, 5);
		memset(turn + n + 44, 0, 12);
		memcpy(turn + n + 56, data, 4);
		memset(turn + n + 60, 0x50 + i, SHORT);
		n = putCrc(turn, n + 60 + SHORT, turn + n + 59, 1 + SHORT) + GAP;
	}
	uint32_t const whole = SIZE;
	memcpy(image + 0x1C, &whole, 4);
	image[0x20] = HEADER & 0xFF, image[0x21] = HEADER >> 8;
	uint8_t* to = image + HEADER;
	for (int i = 0; i < COUNT + 4; i++) {
		bool const isLong = !i || i > COUNT;
		uint8_t const head[16] = { 0, 0, (uint8_t) (isLong ? 0xF0 + i : i), isLong ? 3 : 1, COUNT + 4, 0, 0, 0, isLong ? 0xB0 : 0, 0, 0, 0, 0, 0, 0, isLong ? LONG >> 8 : SHORT >> 8 };
		memcpy(to, head, 16);
		if (i) {
			memset(to + 16, 0x50 + i, isLong ? LONG : SHORT);
		} else {
			memcpy(to + 16, turn, LONG);
		}
		to += 16 + (isLong ? LONG : SHORT);
	}
	struct ArqDisk* const d = arqDiskOpen(image, SIZE);
	struct Found const through = d ? find(arqDiskTrack(d, 0, 0), 0xF0, LONG, 1) : (struct Found) { 0 };
	check("a long sector reads on through whole ones as it did", through.data && !memcmp(through.bytes, turn, LONG), 1);
	if (d) {
		arqDiskClose(d);
	}
	free(image);
}

// A .dsk with one sector that fills a track written longer than usual: it's whole if
// the image says how long, or a gap's bytes after it show its end, and is cut if not
static void longTurn(bool told, bool shown) {
	enum { LENGTH = 6453, STORED = 6500, BLOCK = 0x100 + 0x1A00, SIZE = 0x100 + 2 * BLOCK + 15 + 8 };
	uint8_t* const image = calloc(1, SIZE);
	memcpy(image, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
	image[0x30] = 2, image[0x31] = 1, image[0x34] = image[0x35] = BLOCK >> 8;
	for (int track = 0; track < 2; track++) {
		uint8_t* const at = image + 0x100 + track * BLOCK;
		memcpy(at, "Track-Info\r\n", 12);
		uint8_t const head[16] = { (uint8_t) track, 0, 0, 0, 6, 1, 0x4E, 0xE5, (uint8_t) track, 0, 1, 6, 0x20, 0x20, STORED & 0xFF, STORED >> 8 };
		memcpy(at + 0x10, head, 16);
		for (int b = 0; b < STORED; b++) {
			at[0x100 + b] = shown && b >= 6306 ? 0x4E : (uint8_t) (b * 7 + (b >> 8));
		}
	}
	uint8_t* const table = image + 0x100 + 2 * BLOCK;
	if (told) {
		memcpy(table, "Offset-Info\r\n", 13);
		for (int track = 0; track < 2; track++) {
			table[15 + 4 * track] = LENGTH & 0xFF, table[16 + 4 * track] = LENGTH >> 8, table[17 + 4 * track] = 53;
		}
	}
	struct ArqDisk* const d = arqDiskOpen(image, SIZE);
	const struct ArqDiskTrack* const t = d ? arqDiskTrack(d, 1, 0) : NULL;
	struct Found const f = t ? find(t, 1, 6304, 1) : (struct Found) { 0 };
	check("a long track's cells", t && (told ? t->count == LENGTH * 16 : shown ? t->count > 100000 : t->count == 100000), 1);
	check("its one sector's bytes", f.data && !memcmp(f.bytes, image + 0x100 + BLOCK + 0x100, 6304), told || shown);
	if (d) {
		arqDiskClose(d);
	}
	free(image);
}

// A .d88 whose track has a sector in single density before (or after) those in double: both kinds are read
static void bothDensities(bool last) {
	enum { HEADER = 0x2B0, SIZE = HEADER + 16 + 128 + 16 * (16 + 256) };
	uint8_t* const image = calloc(1, SIZE);
	uint32_t const whole = SIZE;
	memcpy(image + 0x1C, &whole, 4);
	image[0x20] = HEADER & 0xFF, image[0x21] = HEADER >> 8;
	uint8_t* to = image + HEADER;
	for (int i = 0; i < 17; i++) {
		bool const single = i == (last ? 16 : 0);
		int const number = last ? i + 1 : i, size = single ? 128 : 256;
		uint8_t const head[16] = { 0, 0, (uint8_t) (single ? 0x40 : number), single ? 0 : 1, 17, 0, single ? 0x40 : 0, 0, 0, 0, 0, 0, 0, 0, (uint8_t) size, (uint8_t) (size >> 8) };
		memcpy(to, head, 16);
		memset(to + 16, single ? 0x3C : 0x60 + number, (size_t) size);
		to += 16 + size;
	}
	struct ArqDisk* const d = arqDiskOpen(image, SIZE);
	const struct ArqDiskTrack* const t = d ? arqDiskTrack(d, 0, 0) : NULL;
	int good = 0;
	for (int i = 1; t && i <= 16; i++) {
		struct Found const f = find(t, (uint8_t) i, 256, 1);
		good += f.idGood && f.dataGood && f.bytes[0] == 0x60 + i && f.bytes[255] == 0x60 + i;
	}
	check("double-density sectors beside a single-density one", good, 16);
	// Single density's: every other cell, with its marks' own clocks
	uint32_t count = 0;
	uint8_t* const bits = t ? readBits(t, 1, &count) : NULL;
	int ids = 0, data = 0;
	for (uint32_t n = 0; t && n < t->count; n++) {
		uint32_t v = 0;
		for (uint32_t i = 0; i < 32; i++) {
			v = i & 1 ? (bits[n + i] ? 0x10000 : v) : v << 1 | bits[n + i];
		}
		ids += v == 0xF57E;
		if (v == 0xF56F) {
			data++;
			for (uint32_t b = 1; b <= 128; b++) {
				uint8_t byte = 0;
				for (uint32_t i = 0; i < 8; i++) {
					byte = (uint8_t) (byte << 1 | bits[n + b * 32 + i * 4 + 2]);
				}
				data += byte == 0x3C;
			}
		}
	}
	check("the single-density one's ID", ids, 1);
	check("and its data", data, 129);
	free(bits);
	if (d) {
		arqDiskClose(d);
	}
	free(image);
}

// Sixteen short sectors whose IDs give longer and longer sizes, each read on through the next ones: their IDs are as far apart on
// the track as they were
static void nestedSectors(void) {
	enum { APART = 390, DATA = 128 * 63, SIZE = 0x100 + 0x100 + DATA + 10 * 128 };
	uint8_t* const image = calloc(1, SIZE);
	uint8_t* const turn = malloc(16 * APART + 4096);
	memset(turn, 0x4E, 16 * APART + 4096);
	for (int i = 0; i < 16; i++) {
		uint8_t const id[8] = { 0xA1, 0xA1, 0xA1, 0xFE, (uint8_t) i, (uint8_t) i, (uint8_t) i, (uint8_t) i };
		memcpy(turn + i * APART, id, 8);
		// (with a name in the gap after it)
		uint32_t n = putCrc(turn, (uint32_t) (i * APART + 8), id + 3, 5);
		memcpy(turn + n + 8, " GAP  ", 6);
		memset(turn + n + 22, 0, 12);
		memset(turn + n + 34, 0xA1, 3);
		turn[n + 37] = 0xFB;
	}
	memcpy(image, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
	image[0x30] = 1, image[0x31] = 1, image[0x34] = (SIZE - 0x100 + 0xFF) >> 8;
	uint8_t* const t = image + 0x100;
	memcpy(t, "Track-Info\r\n", 12);
	t[0x15] = 16, t[0x16] = 78;
	uint8_t* to = t + 0x100;
	for (int i = 0; i < 16; i++) {
		uint32_t const size = i < 6 ? 128u << i : 128;
		uint8_t* const e = t + 0x18 + 8 * i;
		e[0] = e[1] = e[2] = e[3] = (uint8_t) i;
		e[4] = e[5] = i ? 0x20 : 0;
		e[6] = (uint8_t) size, e[7] = (uint8_t) (size >> 8);
		memcpy(to, turn + i * APART + 48, size);
		to += size;
	}
	struct ArqDisk* const d = arqDiskOpen(image, SIZE);
	const struct ArqDiskTrack* const track = arqDiskTrack(d, 0, 0);
	check("nested sectors' track is a turn long", track->count <= 100000, 1);
	uint32_t count, last = 0;
	uint8_t* const bits = readBits(track, 1, &count);
	int ids = 0, apart = 0, close = 0;
	for (uint32_t n = 0; n < track->count; n++) {
		if (cells(bits, n) == 0x4489 && cells(bits, n + 16) == 0x4489 && cells(bits, n + 32) == 0x4489 && byteAt(bits, n + 48) == 0xFE) {
			check("the next ID", byteAt(bits, n + 96), ids);
			apart += ids > 2 && ids < 7 && n - last == APART * 16;
			close += ids && n - last < 16 * 200;
			last = n;
			ids++;
		}
	}
	check("sixteen IDs", ids, 16);
	check("those inside another's data are where they were", apart, 4);
	check("none is too near the one before", close, 0);
	// 512 bytes, through the next one's ID, gap and data
	struct Found const through = find(track, 2, 512, 1);
	int differ = 0;
	for (int i = 0; i < 512; i++) {
		differ += through.bytes[i] != turn[2 * APART + 48 + i] && (i < APART - 60 || i >= APART - 48);
	}
	check("one reads on through the next as it did", through.idGood && through.data ? differ : -1, 0);
	free(bits);
	arqDiskClose(d);
	free(turn);
	free(image);
}

// An .ipf of two tracks, made as the format's description has them: a track of blocks with a sector each, and one
// of a block with weak bytes. fix puts its CRC-32s right.
static void big(uint8_t* p, uint32_t v) {
	for (int i = 0; i < 4; i++) {
		p[i] = (uint8_t) (v >> (24 - 8 * i));
	}
}

enum { IPF_BLOCKS = 3, IPF_DATA = 1200, IPF_SIZE = 12 + 96 + 2 * 80 + 2 * (28 + IPF_DATA) };

static void fix(uint8_t* f) {
	size_t at = 0;
	while (at < IPF_SIZE) {
		uint32_t const length = at == 0 ? 12 : at == 12 ? 96 : at < 268 ? 80 : 28;
		big(f + at + 8, 0);
		if (length == 28) {
			big(f + at + 20, arqCrc32(f + at + 28, IPF_DATA));
		}
		big(f + at + 8, arqCrc32(f + at, length));
		at += length + (length == 28 ? IPF_DATA : 0);
	}
}

static uint32_t putCrc(uint8_t* p, uint32_t n, const uint8_t* from, uint32_t size) {
	uint16_t crc = 0xCDB4;  // (after three A1s)
	for (uint32_t i = 0; i < size; i++) {
		crc ^= (uint16_t) (from[i] << 8);
		for (int b = 0; b < 8; b++) {
			crc = (uint16_t) (crc << 1 ^ (crc & 0x8000 ? 0x1021 : 0));
		}
	}
	p[n] = (uint8_t) (crc >> 8), p[n + 1] = (uint8_t) crc;
	return n + 2;
}

static uint8_t* ipfImage(uint32_t density, uint32_t start) {
	uint8_t* const f = calloc(1, IPF_SIZE);
	memcpy(f, "CAPS", 4), big(f + 4, 12);
	uint8_t* p = f + 12;
	memcpy(p, "INFO", 4), big(p + 4, 96), big(p + 12, 1), big(p + 16, 2), big(p + 40, 83), big(p + 48, 1), big(p + 60, 4), big(p + 64, 5);
	static const uint8_t sync[] = { 0x44, 0x89, 0x44, 0x89, 0x44, 0x89 };
	for (uint32_t t = 0; t < 2; t++) {
		uint8_t* const im = f + 108 + 80 * t;
		uint8_t* const d = f + 268 + (28 + IPF_DATA) * t;
		uint8_t* const area = d + 28;
		uint32_t const blocks = t ? 1 : IPF_BLOCKS;
		memcpy(im, "IMGE", 4), big(im + 4, 80), big(im + 12, t), big(im + 20, t ? 2 : density), big(im + 24, 1);
		big(im + 36, start), big(im + 52, blocks), big(im + 64, t + 1);
		memcpy(d, "DATA", 4), big(d + 4, 28), big(d + 12, IPF_DATA), big(d + 24, t + 1);
		uint32_t n = blocks * 32, cells = 0;
		for (uint32_t b = 0; b < blocks; b++) {
			uint8_t* const h = area + b * 32;
			// The gap: 24 bytes of 4E forward, and 8 of 00 backward
			static const uint8_t gap[] = { 0x21, 192, 0x22, 8, 0x4E, 0, 0x21, 64, 0x22, 8, 0x00, 0 };
			uint32_t const gapCells = 40000 + b;
			big(h + 8, n), big(h + 12, 1), big(h + 16, 1), big(h + 20, 3);
			memcpy(area + n, gap, sizeof(gap));
			n += sizeof(gap);
			big(h + 28, n);
			area[n] = 0x21, area[n + 1] = 6;
			memcpy(area + n + 2, sync, 6);
			n += 8;
			uint8_t const id[5] = { 0xFE, (uint8_t) t, 0, (uint8_t) (b + 1), 0 };
			area[n] = 0x22, area[n + 1] = 7;
			memcpy(area + n + 2, id, 5);
			n = putCrc(area, n + 7, id, 5);
			area[n] = 0x23, area[n + 1] = 34;
			memset(area + n + 2, 0x4E, 22);
			n += 36;
			area[n] = 0x21, area[n + 1] = 6;
			memcpy(area + n + 2, sync, 6);
			n += 8;
			area[n] = 0x22, area[n + 1] = 131;
			uint8_t* const data = area + n + 2;
			data[0] = 0xFB;
			for (int i = 1; i <= 128; i++) {
				data[i] = (uint8_t) (i * 7 + (int) b);
			}
			n = putCrc(area, n + 131, data, 129);
			uint32_t bytes = 3 + 7 + 34 + 3 + 131;
			if (t) {
				area[n++] = 0x25, area[n++] = 20;  // weak bytes
				bytes += 20;
			}
			area[n++] = 0;
			big(h, bytes * 16), big(h + 4, gapCells);
			cells += bytes * 16 + gapCells;
		}
		big(im + 48, cells);
	}
	fix(f);
	return f;
}

static void ipfDisk(void) {
	for (uint32_t start = 0; start < 130000; start += 30011) {
		for (uint32_t density = 2; density <= 9; density++) {
			uint8_t* const image = ipfImage(density, start);
			struct ArqDisk* const d = arqDiskOpen(image, IPF_SIZE);
			check("an .ipf opens", d && arqDiskKind(d) == ARQ_DISK_IPF, 1);
			check("the machines it's for", arqDiskPlatforms(d), 1 << ARQ_DISK_AMSTRAD_CPC | 1 << ARQ_DISK_SPECTRUM);
			const struct ArqDiskTrack* const t = arqDiskTrack(d, 0, 0);
			check("its cells", t->count, 3 * (178 * 16 + 40000) + 3);
			int good = 0;
			for (uint8_t b = 1; b <= 3; b++) {
				struct Found const f = find(t, b, 128, 1);
				good += f.idGood && f.dataGood && f.bytes[1] == (uint8_t) (14 + b - 1);
			}
			check("its sectors", good, 3);
			check("cells of uneven length", t->zoneCount > 1, density > 3 && density != 5);  // (3 and 5 are for later blocks)
			// The first sync starts where the file says, and just before it is the backward gap's 00
			uint32_t count;
			uint8_t* const bits = readBits(t, 1, &count);
			uint32_t const at = start % t->count;
			check("where it starts", cells(bits, at), 0x4489);
			if (at >= 128) {
				check("the gap before", cells(bits, at - 16) == 0xAAAA && cells(bits, at - 128) == 0xAAAA, 1);
			}
			check("the gap after", byteAt(bits, at + 178 * 16) == 0x4E || at + 178 * 16 >= count, 1);
			free(bits);
			check("weak bytes", arqDiskTrack(d, 1, 0)->weak != NULL && find(arqDiskTrack(d, 1, 0), 1, 128, 1).dataGood, 1);
			arqDiskClose(d);
			free(image);
		}
	}
	uint8_t* const image = ipfImage(3, 5000);
	uint8_t* const copy = malloc(IPF_SIZE);
	for (int i = 0; i < 4000; i++) {
		memcpy(copy, image, IPF_SIZE);
		for (uint32_t n = 1 + dice() % 6; n; n--) {
			// In the records' numbers mostly
			uint32_t const at = dice() % 3 ? 108 + dice() % 420 : 24 + dice() % (IPF_SIZE - 24);
			copy[at] = dice() & 1 ? (uint8_t) dice() : copy[at] ^ (uint8_t) (1 << dice() % 8);
		}
		if (i & 7) {
			// (Keeping the records findable)
			for (uint32_t t = 0; t < 2; t++) {
				memcpy(copy + 108 + 80 * t, image + 108 + 80 * t, 8);
				memcpy(copy + 268 + (28 + IPF_DATA) * t, image + 268 + (28 + IPF_DATA) * t, 16);
			}
			fix(copy);
		}
		struct ArqDisk* const d = arqDiskOpen(copy, i & 7 ? IPF_SIZE : dice() % IPF_SIZE);
		for (unsigned c = 0; d && c < 3; c++) {
			const struct ArqDiskTrack* const t = arqDiskTrack(d, c, 0);
			struct ArqDiskAt at = { 0, 0, 1 };
			uint32_t ends = 0;
			for (uint32_t z = 0; z < t->zoneCount; z++) {
				arqDiskSeek(t, &at, t->zones[z].time);
				arqDiskNext(t, &at, &ends);
			}
			arqDiskSeek(t, &at, ARQ_DISK_TURN - 1);
			arqDiskNext(t, &at, &ends);
		}
		if (d) {
			arqDiskWrite(d, 0, 0, dice(), copy, 2000, 4000000);
		}
		arqDiskClose(d);
	}
	free(copy);
	free(image);
}

static void writes(void) {
	uint8_t* const image = noise(737280);
	image[0x0B] = 0;
	struct ArqDisk* const d = arqDiskOpen(image, 737280);
	check("nothing's changed yet", arqDiskChanged(d), 0);
	uint8_t pattern[2000];
	for (size_t i = 0; i < sizeof(pattern); i++) {
		pattern[i] = (uint8_t) (dice() >> 7);
	}
	static const uint32_t starts[] = { 0, 1000, 57000001, 199990000, 168000000, 199999999 };
	for (size_t s = 0; s < sizeof(starts) / sizeof(*starts); s++) {
		for (uint32_t cellTime = 1900; cellTime <= 2100; cellTime += 100) {
			uint32_t const count = 16000, length = count * cellTime;
			check("a write", arqDiskWrite(d, 3, 1, starts[s], pattern, count, length), 1);
			const struct ArqDiskTrack* const t = arqDiskTrack(d, 3, 1);
			struct ArqDiskAt at = { 0, 0, 1 };
			arqDiskSeek(t, &at, starts[s]);
			// (Found within a cell of where it went)
			int best = 99999;
			for (int slip = 0; slip < 3; slip++) {
				struct ArqDiskAt from = at;
				uint32_t ends;
				for (int i = 0; i < slip; i++) {
					arqDiskNext(t, &from, &ends);
				}
				int wrong = 0;
				for (uint32_t n = 0; n < count; n++) {
					wrong += arqDiskNext(t, &from, &ends) != (pattern[n >> 3] >> (~n & 7) & 1u);
				}
				best = wrong < best ? wrong : best;
			}
			check("written cells read back wrong", best, 0);
			check("the turn's cells", t->count > 95000 && t->count < 106000, 1);
		}
	}
	for (int i = 0; i < 2000; i++) {
		arqDiskWrite(d, 9, 0, 50000000 + dice() % 1000, pattern, 8000, 16000000);
	}
	check("zones don't pile up", arqDiskTrack(d, 9, 0)->zoneCount < 40, 1);
	check("nor cells", arqDiskTrack(d, 9, 0)->count > 99000 && arqDiskTrack(d, 9, 0)->count < 101000, 1);
	check("more than a turn", arqDiskWrite(d, 9, 1, 5, pattern, 16000, 230000000), 1);

	size_t const size = arqDiskChangesSize(d);
	uint8_t* const saved = malloc(size);
	check("changes save", arqDiskChangesSave(d, saved, size), 1);
	check("within their most", size <= arqDiskChangesMost(d, 80, 2), 1);
	struct ArqDisk* const other = arqDiskOpen(image, 737280);
	arqDiskWrite(other, 20, 0, 0, pattern, 16000, 32000000);
	check("changes load", arqDiskChangesLoad(other, saved, size), 1);
	check("and are the same size", (long long) arqDiskChangesSize(other), (long long) size);
	uint8_t* const again = malloc(size);
	arqDiskChangesSave(other, again, size);
	check("and the same", memcmp(saved, again, size), 0);
	const uint8_t* const cellsNow = arqDiskTrack(other, 3, 1)->cells;
	size_t const most = arqDiskChangesMost(d, 80, 2);
	uint8_t* const padded = malloc(most);
	memset(padded, 0xAA, most);
	check("a fixed size saves", arqDiskChangesSave(d, padded, most), 1);
	check("its end is zeroed", padded[most - 1] | padded[size], 0);
	check("it loads", arqDiskChangesLoad(other, padded, most), 1);
	check("a track that's the same is left alone", arqDiskTrack(other, 3, 1)->cells == cellsNow, 1);
	check("too little room", arqDiskChangesSave(d, padded, size - 1), 0);
	free(padded);
	check("cells too close together", arqDiskWrite(d, 9, 1, 5, pattern, 16000, 1000000), 1);
	uint8_t* const close = calloc(1, 20000);
	check("a turn of them", arqDiskWrite(d, 9, 1, 5, close, 160000, 200000000), 0);
	free(close);
	check("a track changed since is the image's", find(arqDiskTrack(other, 20, 0), 1, 512, 1).dataGood, 1);
	image[5000] ^= 1;
	struct ArqDisk* const wrong = arqDiskOpen(image, 737280);
	check("another disk's don't", arqDiskChangesLoad(wrong, saved, size), 0);
	for (int i = 0; i < 3000; i++) {
		memcpy(again, saved, size);
		for (uint32_t n = 1 + dice() % 4; n; n--) {
			again[dice() % (n & 1 ? 64 : size)] = (uint8_t) dice();
		}
		if (arqDiskChangesLoad(other, again, i & 1 ? size : dice() % size)) {
			uint32_t count;
			free(readBits(arqDiskTrack(other, 3, 1), 1, &count));
		}
	}
	arqDiskClose(wrong);
	arqDiskClose(other);
	arqDiskClose(d);
	free(saved);
	free(again);
	free(image);
}

// A .dmk of one head: a sector, one with a bad CRC, one with no data, A1s in a sector's data that aren't marks, and
// a track the file ends before
static uint16_t dmkCrc(const uint8_t* p, uint32_t n) {
	uint16_t crc = 0xFFFF;
	while (n--) {
		crc ^= (uint16_t) (*p++ << 8);
		for (int i = 0; i < 8; i++) {
			crc = (uint16_t) (crc << 1 ^ (crc & 0x8000 ? 0x1021 : 0));
		}
	}
	return crc;
}

static void dmkDisk(void) {
	enum { LENGTH = 0x1900, TRACK_AT = 16 };
	static uint8_t f[TRACK_AT + LENGTH];
	memset(f, 0x4E, sizeof(f));
	memset(f, 0, TRACK_AT + 128);
	f[1] = 2, f[2] = LENGTH & 0xFF, f[3] = LENGTH >> 8, f[4] = 0x10;
	uint8_t* const t = f + TRACK_AT;
	uint32_t n = 300;
	for (uint8_t b = 1; b <= 3; b++) {
		memset(t + n, 0xA1, 3);
		t[n + 3] = 0xFE, t[n + 4] = 0, t[n + 5] = 0, t[n + 6] = b, t[n + 7] = 0;
		uint16_t const id = dmkCrc(t + n, 8);
		t[n + 8] = (uint8_t) (id >> 8), t[n + 9] = (uint8_t) id;
		t[b * 2 - 2] = (uint8_t) (n + 3), t[b * 2 - 1] = (uint8_t) ((n + 3) >> 8 | 0x80);
		n += 32;
		if (b < 3) {
			memset(t + n, 0xA1, 3);
			t[n + 3] = 0xFB;
			memset(t + n + 4, 0xA1, 128);
			t[n + 40] = 0xFE;
			uint16_t const sum = (uint16_t) (dmkCrc(t + n, 132) ^ (b == 2));
			t[n + 132] = (uint8_t) (sum >> 8), t[n + 133] = (uint8_t) sum;
			n += 200;
		}
	}
	struct ArqDisk* d = arqDiskOpen(f, sizeof(f));
	check("a .dmk opens", d && arqDiskKind(d) == ARQ_DISK_DMK && arqDiskHeads(d) == 1 && arqDiskCylinders(d) == 2, 1);
	const struct ArqDiskTrack* const track = arqDiskTrack(d, 0, 0);
	check("its cells", track->count, (LENGTH - 128) * 16);
	struct Found const one = find(track, 1, 128, 1), two = find(track, 2, 128, 1), three = find(track, 3, 128, 1);
	check("its sector", one.idGood && one.dataGood && one.bytes[0] == 0xA1 && one.bytes[36] == 0xFE, 1);
	check("its bad sector", two.idGood && !two.dataGood, 1);
	check("its ID alone", three.idGood && !three.dataGood, 1);
	check("a track past its end", arqDiskTrack(d, 1, 0)->weak != NULL, 1);
	arqDiskClose(d);
	for (int r = 0; r < 200; r++) {
		static uint8_t g[sizeof(f)];
		memcpy(g, f, sizeof(f));
		for (int k = 0; k < 20; k++) {
			g[dice() % (k & 1 ? sizeof(g) : 160)] = (uint8_t) dice();
		}
		d = arqDiskOpen(g, sizeof(g) - dice() % 300);
		if (d) {
			for (unsigned c = 0; c < arqDiskCylinders(d); c++) {
				arqDiskTrack(d, c, 0), arqDiskTrack(d, c, 1);
			}
			arqDiskClose(d);
		}
	}
}

static void d88Disk(void) {
	// Two tracks: 16 sectors of 256 bytes on cylinder 0's second head, and on cylinder 2's first ones that went wrong
	enum { FIRST = 0x2B0, TRACK = 16 * (16 + 256), SECOND = FIRST + TRACK, BAD = 5, SIZE = SECOND + BAD * (16 + 256) };
	uint8_t* const f = noise(SIZE);
	memset(f, 0, FIRST);
	uint32_t const places[2][2] = { { 1, FIRST }, { 4, SECOND } };
	for (int i = 0; i < 4; i++) {
		f[0x1C + i] = (uint8_t) ((uint32_t) SIZE >> 8 * i);
		for (int n = 0; n < 2; n++) {
			f[0x20 + places[n][0] * 4 + (uint32_t) i] = (uint8_t) (places[n][1] >> 8 * i);
		}
	}
	static const uint8_t ended[BAD] = { 0x00, 0xB0, 0xA0, 0xF0, 0x10 };
	for (int n = 0; n < 16 + BAD; n++) {
		bool const second = n >= 16;
		uint8_t const header[16] = { second ? 2 : 0, second ? 0 : 1, (uint8_t) (second ? n - 15 : n + 1), 1, second ? BAD : 16, 0, 0,
			second && n == 20 ? 0x10 : 0, second ? ended[n - 16] : 0, 0, 0, 0, 0, 0, 0, 1 };
		memcpy(f + FIRST + n * 272, header, 16);
	}
	struct ArqDisk* d = arqDiskOpen(f, SIZE);
	check("a .d88 opens", d && arqDiskKind(d) == ARQ_DISK_D88 && arqDiskHeads(d) == 2 && arqDiskCylinders(d) == 3, 1);
	// A name too long for its place goes on after it
	f[0x11] = 'x';
	struct ArqDisk* const named = arqDiskOpen(f, SIZE);
	check("a .d88 with a long name opens", named && arqDiskKind(named) == ARQ_DISK_D88, 1);
	arqDiskClose(named);
	f[0x11] = 0;
	int bad = 0;
	for (unsigned s = 0; d && s < 16; s++) {
		struct Found const a = find(arqDiskTrack(d, 0, 1), (uint8_t) (s + 1), 256, 1);
		bad += !a.idGood || !a.dataGood || memcmp(a.bytes, f + FIRST + s * 272 + 16, 256);
	}
	check("its sectors not read back", bad, 0);
	if (d) {
		const struct ArqDiskTrack* const t = arqDiskTrack(d, 2, 0);
		struct Found const good = find(t, 1, 256, 1), data = find(t, 2, 256, 1), id = find(t, 3, 256, 1), deleted = find(t, 5, 256, 1);
		check("a good sector beside bad ones", good.idGood && good.dataGood, 1);
		check("a sector with a wrong CRC", data.idGood && !data.dataGood, 1);
		check("an ID with a wrong CRC", id.idGood, 0);
		check("a deleted sector", deleted.idGood && deleted.dataGood, 1);
	}
	arqDiskClose(d);
	for (int r = 0; r < 300; r++) {
		size_t const size = 1 + dice() % SIZE;
		uint8_t* const exact = malloc(size);
		memcpy(exact, f, size);
		if (size > 0x20 + 164 * 4) {
			for (int i = 0; i < 4; i++) {
				exact[0x1C + i] = (uint8_t) (size >> 8 * i);
			}
		}
		for (int k = 0; k < 6; k++) {
			exact[(r & 1 ? 0x1C : 0) + dice() % (size > 0x1C ? size - 0x1C : 1)] = (uint8_t) dice();
		}
		struct ArqDisk* const x = (r & 2 ? arqDiskOpenHigh : arqDiskOpen)(exact, size);
		for (unsigned c = 0; x && c < arqDiskCylinders(x); c++) {
			arqDiskTrack(x, c, 0);
			arqDiskTrack(x, c, 1);
		}
		arqDiskClose(x);
		free(exact);
	}
	// Sectors alone, laid out as the machine says
	uint8_t* const alone = noise(40 * 2 * 16 * 256);
	d = arqDiskOpenSectors(alone, 40 * 2 * 16 * 256, 2, 16, 1);
	check("sectors alone open", d && arqDiskCylinders(d) == 40 && arqDiskHeads(d) == 2, 1);
	bad = 0;
	for (unsigned s = 0; d && s < 16; s++) {
		struct Found const a = find(arqDiskTrack(d, 39, 1), (uint8_t) (s + 1), 256, 1);
		bad += !a.idGood || !a.dataGood || memcmp(a.bytes, alone + (79 * 16 + s) * 256, 256);
	}
	check("their last track not read back", bad, 0);
	arqDiskClose(d);
	check("no odd size of them opens", arqDiskOpenSectors(alone, 1000, 2, 16, 1) != NULL, 0);
	free(alone);
	free(f);
}

static void trdDisk(void) {
	enum { TRACK = 4096, INFO = 0x800, CUT = TRACK * 5 + 700 };
	uint8_t* const f = noise(TRACK * 160);
	f[INFO + 0xE3] = 0x16;
	f[INFO + 0xE7] = 16;
	f[INFO + 0xE1] = f[INFO + 0xE2] = 1;
	f[INFO + 0xE4] = 128;
	f[INFO + 0xE6] = 2;
	uint8_t* const cut = malloc(CUT);  // (a buffer no longer than it is)
	memcpy(cut, f, CUT);
	struct ArqDisk* d = arqDiskOpen(cut, CUT);
	check("a .trd cut short opens", d && arqDiskKind(d) == ARQ_DISK_TRD && arqDiskHeads(d) == 2 && arqDiskCylinders(d) == 80, 1);
	int bad = 0;
	for (unsigned s = 0; d && s < 16; s++) {
		struct Found const a = find(arqDiskTrack(d, 1, 1), (uint8_t) (s + 1), 256, 1), b = find(arqDiskTrack(d, 79, 1), (uint8_t) (s + 1), 256, 1);
		bad += !a.idGood || !a.dataGood || memcmp(a.bytes, f + TRACK * 3 + s * 256, 256) || !b.dataGood || b.bytes[0];
	}
	check("its sectors not read back", bad, 0);
	arqDiskClose(d);
	f[INFO + 0xE3] = 0x19;
	d = arqDiskOpen(f, TRACK * 40);
	check("a small .trd opens", d && arqDiskKind(d) == ARQ_DISK_TRD && arqDiskHeads(d) == 1 && arqDiskCylinders(d) == 40, 1);
	arqDiskClose(d);
	// Two files, of 3 sectors and of 20
	enum { SCL = 9 + 2 * 14 + 23 * 256 + 4 };
	uint8_t* const scl = noise(SCL);
	memcpy(scl, "SINCLAIR\2", 9);
	scl[9 + 13] = 3, scl[9 + 14 + 13] = 20;
	d = arqDiskOpen(scl, SCL);
	check("a .scl opens", d && arqDiskKind(d) == ARQ_DISK_TRD && arqDiskHeads(d) == 2, 1);
	struct Found const names = find(arqDiskTrack(d, 0, 0), 1, 256, 1), info = find(arqDiskTrack(d, 0, 0), 9, 256, 1);
	check("its second file's entry", !memcmp(names.bytes + 16, scl + 9 + 14, 14) && names.bytes[30] == 3 && names.bytes[31] == 1, 1);
	check("its first free sector", info.bytes[0xE1] | info.bytes[0xE2] << 8, 7 | 2 << 8);
	check("its free sectors", info.bytes[0xE5] | info.bytes[0xE6] << 8, 2544 - 23);
	struct Found const last = find(arqDiskTrack(d, 1, 0), 7, 256, 1);
	check("its last sector", last.dataGood && !memcmp(last.bytes, scl + SCL - 4 - 256, 256), 1);
	arqDiskClose(d);
	for (int r = 0; r < 300; r++) {
		size_t const size = 9 + dice() % (SCL - 9);
		uint8_t* const exact = malloc(size);
		memcpy(exact, scl, size);
		for (int k = 0; k < 6; k++) {
			exact[8 + dice() % (size - 8 < 40 ? size - 8 : 40)] = (uint8_t) dice();
		}
		d = arqDiskOpen(exact, size);
		for (unsigned c = 0; d && c < 80; c += 20) {
			arqDiskTrack(d, c, 0), arqDiskTrack(d, c, 1);
		}
		arqDiskClose(d);
		free(exact);
	}
	free(scl);
	free(cut);
	free(f);
}

// --- .mfm

// The cells of a disk's tracks as they are, the last cylinder's missing, and spoilt ones
static void mfmDisk(void) {
	enum { SECTORS = 9, CYLINDERS = 3, HEADS = 2, HEADER = 19, ENTRY = 11, ROOM = 1 << 17 };
	uint8_t* const image = noise(80 * SECTORS * 512);
	image[0x0B] = 0;
	struct ArqDisk* const from = arqDiskOpen(image, 80 * SECTORS * 512);
	uint8_t* const f = calloc(1, ROOM);
	memcpy(f, "HXCMFM", 7);
	f[7] = CYLINDERS;
	f[9] = HEADS;
	f[15] = HEADER;
	size_t size = 1024;
	// (Each side is another of the disk's cylinders)
	for (unsigned i = 0; i < CYLINDERS * HEADS; i++) {
		unsigned const c = i / HEADS;
		const struct ArqDiskTrack* const t = arqDiskTrack(from, i, 0);
		uint32_t const bytes = c < 2 ? t->count / 8 : 0;
		uint8_t* const e = f + HEADER + i * ENTRY;
		e[0] = (uint8_t) c;
		e[2] = i % HEADS;
		for (int k = 0; k < 4; k++) {
			e[3 + k] = (uint8_t) (bytes >> 8 * k);
			e[7 + k] = (uint8_t) (size >> 8 * k);
		}
		memcpy(f + size, t->cells, bytes);
		size += bytes;
	}
	struct ArqDisk* const d = arqDiskOpen(f, size);
	check("a .mfm opens", d && arqDiskKind(d) == ARQ_DISK_MFM && arqDiskCylinders(d) == CYLINDERS && arqDiskHeads(d) == HEADS, 1);
	int bad = 0;
	for (unsigned i = 0; d && i < 2 * HEADS; i++) {
		for (unsigned s = 0; s < SECTORS; s++) {
			struct Found const a = find(arqDiskTrack(d, i / HEADS, i % HEADS), (uint8_t) (s + 1), 512, 1);
			bad += !a.idGood || !a.dataGood || memcmp(a.bytes, image + (i * SECTORS + s) * 512, 512);
		}
	}
	check("its sectors not read back", bad, 0);
	check("a track it hasn't is unformatted", d && arqDiskTrack(d, 2, 1)->weak, 1);
	arqDiskClose(d);
	for (int r = 0; r < 300; r++) {
		size_t const cut = r & 1 ? size : 1 + dice() % size;
		uint8_t* const exact = malloc(cut);
		memcpy(exact, f, cut);
		for (int k = 0; k < 3; k++) {
			size_t const at = 7 + dice() % (HEADER - 7 + CYLINDERS * HEADS * ENTRY);
			if (at < cut) {
				exact[at] = (uint8_t) dice();
			}
		}
		struct ArqDisk* const x = arqDiskOpen(exact, cut);
		for (unsigned c = 0; x && c < arqDiskCylinders(x); c++) {
			arqDiskTrack(x, c, 0);
			arqDiskTrack(x, c, 1);
		}
		arqDiskClose(x);
		free(exact);
	}
	arqDiskClose(from);
	free(f);
	free(image);
}

// --- .fdi

// A stream packed as Disk2FDI does, the high byte of each number and then the low, each in a tree with all 256
static uint8_t* packBytes(uint8_t* p, const uint32_t* v, uint32_t count) {
	for (int shift = 8; shift >= 0; shift -= 8) {
		*p++ = (uint8_t) shift;
		*p++ = 0;
		uint32_t bits = 0;
		memset(p, 0, 64);
		// (Before each leaf, a 0 for each branch that starts there)
		for (unsigned n = 0; n < 256; n++) {
			unsigned branches = 8;
			while (branches && n & ((1u << branches) - 1)) {
				branches--;
			}
			bits += branches;
			p[bits >> 3] |= (uint8_t) (0x80 >> (bits & 7));
			bits++;
		}
		p += (bits + 7) / 8;
		for (unsigned n = 0; n < 256; n++) {
			*p++ = (uint8_t) n;
		}
		for (uint32_t i = 0; i < count; i++) {
			*p++ = (uint8_t) (v[i] >> shift);
		}
	}
	return p;
}

static void put3(uint8_t* p, uint32_t v) {
	p[0] = (uint8_t) (v >> 16);
	p[1] = (uint8_t) (v >> 8);
	p[2] = (uint8_t) v;
}

// Two tracks and an unformatted one between, as a drive would read them: no two pulses quite where they should be, the
// speed going up and down, and started half way round, so the index hole is in the middle
static void fdiDisk(void) {
	enum { SECTORS = 9, ROOM = 1 << 19 };
	uint8_t* const image = noise(80 * SECTORS * 512);
	image[0x0B] = 0;
	struct ArqDisk* const from = arqDiskOpen(image, 80 * SECTORS * 512);
	uint8_t* const f = calloc(1, ROOM);
	memcpy(f, "Formatted Disk Image file", 25);
	f[0x8C] = 2;
	f[0x8F] = 2;
	uint8_t* p = f + 0x200;
	for (unsigned track = 0; track < 3; track += 2) {
		const struct ArqDiskTrack* const t = arqDiskTrack(from, track, 0);
		uint32_t* const times = calloc(2 * t->count, sizeof(*times));
		uint32_t* const holes = times + t->count;
		uint32_t count = 0, gone = 0;
		int32_t moved = 0;
		for (uint32_t i = 0; i < t->count; i++) {
			uint32_t const n = (i + t->count / 2) % t->count;
			gone += 134 + (i / 20000 & 1 ? 4 : 0);
			if (t->cells[n >> 3] >> (~n & 7) & 1) {
				int32_t const by = (int32_t) (dice() % 41) - 20;
				times[count] = (uint32_t) ((int32_t) gone + by - moved);
				holes[count++] = n < 2500 ? 50 : 50 << 8;
				moved = by;
				gone = 0;
			}
		}
		times[0] += gone;
		uint8_t* const start = p;
		big(p, count);
		uint8_t* const end = track ? packBytes(p + 16, times, count) : p + 16 + 4 * count;
		for (uint32_t i = 0; i < count; i++) {
			if (!track) {
				big(p + 16 + 4 * i, times[i]);
			}
			end[2 * i] = (uint8_t) (holes[i] >> 8);
			end[2 * i + 1] = (uint8_t) holes[i];
		}
		put3(p + 4, (uint32_t) (end - p - 16) | (track ? 1u << 22 : 0));
		put3(p + 13, 2 * count);
		uint32_t const size = (uint32_t) (end + 2 * count - start + 255) / 256;
		f[0x98 + track * 2] = (uint8_t) (0x80 | size >> 8);
		f[0x99 + track * 2] = (uint8_t) size;
		p += size * 256;
		free(times);
	}
	size_t const size = (size_t) (p - f);
	check("the .fdi has room", size < ROOM, 1);
	struct ArqDisk* const d = arqDiskOpen(f, size);
	check("a .fdi opens", d && arqDiskKind(d) == ARQ_DISK_FDI && arqDiskCylinders(d) == 3 && arqDiskHeads(d) == 1, 1);
	int bad = 0;
	for (unsigned c = 0; d && c < 3; c += 2) {
		const struct ArqDiskTrack* const t = arqDiskTrack(d, c, 0);
		const struct ArqDiskTrack* const was = arqDiskTrack(from, c, 0);
		check("its cells are as many", t->count, was->count);
		// (A turn starts after the last pulse before the hole)
		uint32_t early = 0, same = 0;
		for (; early < 4 && same < 20000; early++) {
			for (same = 0; same < 20000 && (t->cells[(same + early) >> 3] >> (~(same + early) & 7) & 1) == (was->cells[same >> 3] >> (~same & 7) & 1); same++) {}
		}
		check("from the index hole", same, 20000);
		for (unsigned s = 0; s < SECTORS; s++) {
			struct Found const a = find(t, (uint8_t) (s + 1), 512, 1);
			bad += !a.idGood || !a.dataGood || memcmp(a.bytes, image + (c * SECTORS + s) * 512, 512);
		}
	}
	check("its sectors not read back", bad, 0);
	check("the one between is unformatted", d && arqDiskTrack(d, 1, 0)->weak, 1);
	arqDiskClose(d);
	for (int r = 0; r < 300; r++) {
		size_t const cut = r & 1 ? size : 1 + dice() % size;
		uint8_t* const exact = malloc(cut);
		memcpy(exact, f, cut);
		for (int k = 0; k < 6; k++) {
			// (The header, the second track's trees, or anywhere)
			size_t const at = r % 3 == 0 ? 0x8C + dice() % 24 : r % 3 == 1 ? size - (size_t) f[0x9C] % 64 * 65536 - f[0x9D] * 256u + dice() % 400 : dice() % size;
			if (at < cut) {
				exact[at] = (uint8_t) dice();
			}
		}
		struct ArqDisk* const x = arqDiskOpen(exact, cut);
		for (unsigned c = 0; x && c < arqDiskCylinders(x) && c < 4; c++) {
			arqDiskTrack(x, c, 0);
			arqDiskTrack(x, c, 1);
		}
		arqDiskClose(x);
		free(exact);
	}
	arqDiskClose(from);
	free(f);
	free(image);
}

static void spoilt(void) {
	uint8_t* const image = cpcImage();
	uint8_t* const copy = malloc(CPC_SIZE);
	for (int i = 0; i < 4000; i++) {
		memcpy(copy, image, CPC_SIZE);
		for (uint32_t n = 1 + dice() % 8; n; n--) {
			copy[0x14 + dice() % 0x1EC] = (uint8_t) dice();
		}
		size_t const size = i & 1 ? CPC_SIZE : dice() % CPC_SIZE;
		uint8_t* const exact = malloc(size + !size);
		memcpy(exact, copy, size);
		struct ArqDisk* const d = arqDiskOpen(exact, size);
		for (unsigned c = 0; d && c < 3; c++) {
			const struct ArqDiskTrack* const t = arqDiskTrack(d, c, c & 1);
			struct ArqDiskAt at = { dice(), dice() % 3, 0 };
			uint32_t ends;
			arqDiskLoaded(t, &at);
			arqDiskNext(t, &at, &ends);
			arqDiskSeek(t, &at, dice());
			arqDiskNext(t, &at, &ends);
		}
		arqDiskClose(d);
		free(exact);
	}
	free(copy);
	free(image);
}

// Tracks written in pieces of any length one after another, over more than a turn, read back bit for bit: old cells, of another
// length, neither stay between two pieces nor take one's last
static void pieces(void) {
	static uint8_t wrote[200000 / 8 + 1], empty[368640];
	unsigned wrong = 0;
	for (unsigned round = 0; round < 200; round++) {
		struct ArqDisk* const d = arqDiskOpen(empty, sizeof(empty));
		uint32_t random = round * 0x9E3779B1u | 1;
		uint32_t const cell = 1900 + round * 11, turn = ARQ_DISK_TURN / cell, total = turn + turn / 3;
		uint32_t at = round * 997003u % ARQ_DISK_TURN;
		for (uint32_t n = 0; n < sizeof(wrote); n++) {
			random ^= random << 13, random ^= random >> 17, random ^= random << 5;
			wrote[n] = (uint8_t) random;
		}
		for (uint32_t n = 0; n < total;) {
			random ^= random << 13, random ^= random >> 17, random ^= random << 5;
			uint32_t const left = total - n, some = 8 * (1 + random % 512), count = some < left ? some : left;
			arqDiskWrite(d, 3, 0, at, wrote + n / 8, count, count * cell);
			at = (at + count * cell) % ARQ_DISK_TURN;
			n += count;
		}
		// The last turn but a few cells, back from where it ended
		uint32_t const back = turn - 40;
		const struct ArqDiskTrack* const t = arqDiskTrack(d, 3, 0);
		// (A head put there may be a cell to either side, where the old cells round it were cut)
		unsigned least = total;
		for (uint32_t to = 0; to < 3; to++) {
			struct ArqDiskAt head = { .random = 1 };
			arqDiskSeek(t, &head, (at + ARQ_DISK_TURN - back * cell + to * cell - cell / 2) % ARQ_DISK_TURN);
			unsigned bad = 0;
			for (uint32_t n = total - back, ends; n < total; n++) {
				bad += arqDiskNext(t, &head, &ends) != (wrote[n / 8] >> (~n & 7) & 1u);
			}
			least = bad < least ? bad : least;
		}
		wrong += least;
		arqDiskClose(d);
	}
	check("bits wrong in tracks written in pieces", wrong, 0);
}

// How many data blocks a drive finds in a turn: a sync, and the byte after it is the code for 7, and lines up with it
static unsigned nibSectors(const struct ArqDiskTrack* t) {
	unsigned ones = 0, found = 0;
	for (uint32_t n = 0; n < t->count + 40; n++) {
		uint32_t const at = n % t->count;
		if (t->cells[at >> 3] >> (~at & 7) & 1) {
			ones++;
			continue;
		}
		unsigned byte = 0;
		for (uint32_t k = 0; ones >= 10 && k < 10; k++) {
			uint32_t const p = (n + k) % t->count;
			byte = byte << 1 | (t->cells[p >> 3] >> (~p & 7) & 1);
		}
		found += n >= 40 && byte == (0x0A << 5 | 0x17);
		ones = 0;
	}
	return found;
}

// A byte from ten cells of a 1541's or 1571's track
static unsigned gcrByte(const struct ArqDiskTrack* t, uint32_t at) {
	static const uint8_t codes[16] = { 10, 11, 18, 19, 14, 15, 22, 23, 9, 25, 26, 27, 13, 29, 30, 21 };
	unsigned byte = 0;
	for (unsigned half = 0; half < 2; half++) {
		unsigned code = 0, v = 0;
		for (unsigned k = 0; k < 5; k++) {
			uint32_t const p = (at + half * 5 + k) % t->count;
			code = code << 1 | (t->cells[p >> 3] >> (~p & 7) & 1);
		}
		while (v < 16 && codes[v] != code) {
			v++;
		}
		byte = byte << 4 | v;
	}
	return byte;
}

// A .d71: the second side's tracks go on from 36, with its sectors after all of the first's
// A .nbz made by hand: a .nib of one track whose bytes are all 0x55 but for one that's the packer's own
static void packed(void) {
	enum { MARK = 0x07, SIZE = 0x100 + 0x2000, LEFT = SIZE - 16 };  // (the last run is one shorter: 17 bytes come before it)
	static const uint8_t file[] = { MARK, 'M', 'N', 'I', 'B', '-', '1', '5', '4', '1', '-', 'R', 'A', 'W', 3, 0x55, MARK, 0, 0x55, MARK,
		0x80 | (LEFT - 1) >> 7, (LEFT - 1) & 0x7F, 1 };
	struct ArqDisk* const disk = arqDiskOpenCommodore(file, sizeof(file));
	size_t size = 0;
	const uint8_t* const nib = disk ? arqDiskFile(disk, &size) : NULL;
	check("a .nbz unpacks to a .nib's size", (unsigned) size, SIZE);
	check("its own byte", nib ? nib[15] : 0, MARK);
	check("its last byte", nib ? nib[size - 1] : 0, 0x55);
	arqDiskClose(disk);
	for (unsigned cut = 1; cut < 8; cut++) {
		struct ArqDisk* const broken = arqDiskOpenCommodore(file, sizeof(file) - cut);
		check("a broken .nbz isn't a disk", broken != NULL, 0);
		arqDiskClose(broken);
	}
}

static void twoSides(void) {
	enum { SIDE = 683, SECTORS = 21 };
	static uint8_t image[2 * SIDE * 256];
	for (unsigned n = 0; n < 2 * SIDE; n++) {
		image[n * 256] = (uint8_t) n, image[n * 256 + 1] = (uint8_t) (n >> 8);
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(image, sizeof(image));
	check("a .d71 has two sides", disk ? arqDiskHeads(disk) : 0, 2);
	for (unsigned head = 0; disk && head < 2; head++) {
		const struct ArqDiskTrack* const t = arqDiskTrack(disk, 2, head);  // (track 2)
		// (They begin anywhere in the turn)
		unsigned headers = 0, sectors = 0, number = 0, ones = 0;
		for (uint32_t n = 0; n < t->count; n++) {
			if (t->cells[n >> 3] >> (~n & 7) & 1) {
				ones++;
				continue;
			}
			unsigned const kind = ones >= 10 ? gcrByte(t, n) : 0;
			ones = 0;
			if (kind == 8) {
				number = gcrByte(t, n + 20);
				headers += gcrByte(t, n + 30) == 2 + head * 35 && number < SECTORS;
			} else if (kind == 7) {
				unsigned const block = gcrByte(t, n + 10) | gcrByte(t, n + 20) << 8;
				sectors += block == head * SIDE + SECTORS + number;
			}
		}
		check("the side's headers", headers, SECTORS);
		check("the side's sectors", sectors, SECTORS);
	}
	arqDiskClose(disk);
}

// A .nib of tracks whose sectors are all alike but for their headers, longer than a drive's own: none is lost. One track is as wide as two,
// and has the half between; and one reads differently the second time round, which is noise there and nowhere else.
static void nibs(void) {
	enum { LONGER = 7840, TRACK = 8192, NOISY = 3 };
	static uint8_t sectors[174848], nib[256 + 5 * TRACK];
	memset(nib, 0, sizeof(nib));
	struct ArqDisk* const plain = arqDiskOpenCommodore(sectors, sizeof(sectors));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	for (unsigned n = 0; plain && n < 5; n++) {
		unsigned const track = n < 4 ? n + 1 : 4;  // (the fifth is the fourth again)
		const struct ArqDiskTrack* const t = arqDiskTrack(plain, (track - 1) * 2, 0);
		uint32_t const size = t->count / 8;
		uint8_t turn[LONGER];
		uint32_t from = 0, at = 0;
		while (!(t->cells[from] == 0xFF && t->cells[from + 1] == 0x52)) {
			from++;
		}
		from++;
		// (The gap that makes it longer goes before the sync at its end)
		for (uint32_t k = 0; k < size - 5; k++) {
			turn[at++] = t->cells[(from + k) % size];
		}
		while (at < LONGER - 5) {
			turn[at++] = 0x55;
		}
		memset(turn + at, 0xFF, 5);
		uint8_t* const out = nib + 256 + n * TRACK;
		for (uint32_t k = 0; k < TRACK; k++) {
			out[k] = turn[k % LONGER];
		}
		nib[16 + 2 * n] = (uint8_t) (2 * (n + 1)), nib[17 + 2 * n] = 3;
		if (track == 2) {
			// (Its first sync, which is the file's too, is two bytes longer the second time)
			uint32_t const sync = 10 + 9;
			memmove(out + LONGER + sync + 2, out + LONGER + sync, TRACK - LONGER - sync - 2);
			memset(out + LONGER + sync, 0xFF, 2);
		}
		if (track == NOISY) {
			// (in the gap after the first sector's header)
			uint32_t const gap = 12;
			static const uint8_t heard[2][3] = { { 0x33, 0xE7, 0x35 }, { 0x2C, 0xB9, 0xF3 } };
			memcpy(out + gap, heard[0], 3);
			memcpy(out + LONGER + gap, heard[1], 3);
		}
	}
	arqDiskClose(plain);
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	check("a .nib opens", disk != NULL, 1);
	for (unsigned track = 1; disk && track <= 5; track++) {
		const struct ArqDiskTrack* const t = arqDiskTrack(disk, (track - 1) * 2, 0);
		unsigned weak = 0;
		for (uint32_t n = 0; t->weak && n < t->count; n++) {
			weak += t->weak[n >> 3] >> (~n & 7) & 1;
		}
		check("a .nib's turn is whole", t->count, (LONGER + (track == 2 ? 2 : 0)) * 8);
		check("every sector is there, round the join", nibSectors(t), 21);
		check("noise only where it is", weak > 8 && weak <= 24, track == NOISY);
		check("and nowhere else", weak != 0, track == NOISY);
	}
	if (disk) {
		check("a wide track has its half", arqDiskTrack(disk, 7, 0)->count, LONGER * 8);
		check("two tracks have none", arqDiskTrack(disk, 1, 0)->count == LONGER * 8, 0);
	}
	arqDiskClose(disk);
}

// A track with a single sync, so short that a drive has no byte of it to give: the file starts after it, and the second time there's only
// a gap in what was read. The disk has it all the same.
static void nibShortSync(void) {
	enum { TURN = 7700, TRACK = 8192 };
	static uint8_t nib[256 + TRACK];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 3;
	uint32_t seed = 1;
	for (uint32_t k = 0; k < TRACK; k++) {
		static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
		seed = k == TURN ? 1 : seed;
		seed = seed * 1103515245 + 12345;
		nib[256 + k] = k % TURN < 6 ? 0x49 : bytes[seed >> 16 & 7];
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	unsigned syncs = 0, ones = 0;
	for (uint32_t n = 0; t && n < t->count; n++) {
		ones = t->cells[n >> 3] >> (~n & 7) & 1 ? ones + 1 : 0;
		syncs += ones == 10;
	}
	check("a sync that the file can't show is there", syncs, 1);
	check("and only makes its turn longer by itself", t && t->count > TURN * 8 && t->count <= (TURN + 2) * 8, 1);
	arqDiskClose(disk);
}

// A turn so long that from the file's first sync there isn't a whole one, though there is from its start. The last sync of the one from there may
// be cut off by the file's end, or just fit
static void nibLongTurn(void) {
	enum { TURN = 7900, TRACK = 8192, BLOCK = 360 };
	static const uint32_t firsts[] = { 345, TRACK - TURN - 1, TRACK - TURN - 4, TRACK - TURN - 5 };
	for (unsigned c = 0; c < sizeof(firsts) / sizeof(*firsts); c++) {
		uint32_t const first = firsts[c];
		static uint8_t nib[256 + TRACK], turn[TURN];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 3;
		uint32_t seed = 5;
		for (uint32_t k = 0; k < TURN; k++) {
			static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
			seed = seed * 1103515245 + 12345;
			uint32_t const in = k < first ? k : (k - first) % BLOCK;
			bool const sync = k >= TURN - 5 || (k >= first && k < first + 20 * BLOCK && in < 5);
			turn[k] = sync ? 0xFF : k == 0 || (k > first && in == 5) ? 0x55 : bytes[seed >> 16 & 7];
		}
		for (uint32_t k = 0; k < TRACK; k++) {
			nib[256 + k] = turn[k % TURN];
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		check("a long turn is as long as it is", t ? t->count : 0, TURN * 8);
		check("and has the same in it", t && t->count == TURN * 8 && !memcmp(t->cells, turn, TURN), 1);
		arqDiskClose(disk);
	}
}

// A few bytes nobody wrote in the middle of a track are weak; the same all round a track are some loader's own
static void nibPatch(void) {
	enum { TURN = 7700, TRACK = 8192, AT = 3000 };
	static const uint8_t noise[2][12] = { { 0x11, 0x11, 0x11, 0x18, 0x89, 0x11, 0xC4, 0x44, 0x45, 0x11, 0x11, 0x12 }, { 0xE8, 0xA3, 0xC3, 0x0F, 0x53, 0x02, 0x39, 0x80, 0x88, 0x91, 0x23, 0x88 } };
	for (unsigned c = 0; c < 5; c++) {
		static uint8_t nib[256 + TRACK];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 3;
		uint32_t seed = 3;
		for (uint32_t k = 0; k < TRACK; k++) {
			static const uint8_t bytes[8] = { 0x55, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
			seed = (k == TURN ? 3 : seed) * 1103515245 + 12345;
			uint32_t const in = k % TURN;
			nib[256 + k] = in >= TURN - 5 ? 0xFF : in == 0 ? 0x55 : bytes[seed >> 16 & 7];
			if (c < 2 && in >= AT && in < AT + 12) {
				nib[256 + k] = noise[c][in - AT];
			} else if (c == 2 && in % 400 >= 100 && in % 400 < 112) {
				nib[256 + k] = noise[0][in % 400 - 100];
			} else if (c == 3 && in >= AT && in < AT + 45) {
				nib[256 + k] = 0x88;
			} else if (c == 4 && in >= AT && in < AT + 27) {
				nib[256 + k] = 0x22;
			}
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		unsigned weak = 0;
		for (uint32_t n = 0; t && t->weak && n < t->count; n++) {
			weak += t->weak[n >> 3] >> (~n & 7) & 1;
		}
		check("only a patch that nobody wrote is weak", weak >= 40 && weak <= 100, c < 2);
		check("and nothing else", weak == 0, c >= 2);
		arqDiskClose(disk);
	}
}

// Two long fillers that meet out of step are joined by weak cells; the same filler on both sides of an odd byte isn't, nor fillers with a sync
// between them
static void nibJoin(void) {
	enum { TURN = 7700, TRACK = 8192, AT = 3000 };
	for (unsigned kind = 0; kind < 5; kind++) {
		bool const same = kind == 1, sync = kind == 2, slip = kind >= 3, plain = kind == 4;
		static uint8_t nib[256 + TRACK];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 3;
		uint32_t seed = 9;
		for (uint32_t k = 0; k < TRACK; k++) {
			static const uint8_t bytes[8] = { 0x55, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
			seed = (k == TURN ? 9 : seed) * 1103515245 + 12345;
			uint32_t const in = k % TURN;
			nib[256 + k] = in >= TURN - 5 ? 0xFF : in == 0 ? 0x55 : bytes[seed >> 16 & 7];
			if (in >= AT && in < AT + 401) {
				nib[256 + k] = sync && in == AT + 199 ? 0x3F : in == AT + 200 ? sync ? 0xFF : slip ? 0xA9 : 0x2C : in < AT + 200 || same ? slip ? 0xAA : 0x33 : slip ? 0x55 : 0xCC;
			} else if (plain) {
				nib[256 + k] = in < AT ? 0xAA : 0x55;
			} else if (in == AT + 430 || in == AT + 431) {
				nib[256 + k] = in == AT + 430 ? 0x7F : 0x55;
			}
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		unsigned weak = 0;
		for (uint32_t n = 0; t && t->weak && n < t->count; n++) {
			weak += t->weak[n >> 3] >> (~n & 7) & 1;
		}
		check("fillers out of step have weak cells between them alone", weak, kind == 0 || kind == 3 ? 17 * 8 : 0);
		if (!plain) {
			check("the sync after them that the file has cut short is whole", t ? t->count : 0, (TURN + !same) * 8);
		}
		arqDiskClose(disk);
	}
}

// A long gap that was heard another way the second time doesn't hide how long the turn is
static void nibNoisyGap(void) {
	enum { TURN = 7668, TRACK = 8192, BLOCK = 380, FIRST = 25, GAP = 400, GAP_ENDS = 490 };
	static uint8_t nib[256 + TRACK], turn[TURN];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 3;
	uint32_t seed = 11;
	for (uint32_t k = 0; k < TURN; k++) {
		static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
		seed = seed * 1103515245 + 12345;
		uint32_t const in = k < FIRST ? BLOCK - FIRST + k : (k - FIRST) % BLOCK;
		turn[k] = in >= BLOCK - 5 && (k < FIRST || k > GAP_ENDS + 100) ? 0xFF : bytes[seed >> 16 & 7];
	}
	for (uint32_t k = 0; k < TRACK; k++) {
		nib[256 + k] = turn[k % TURN];
		if (k >= TURN + GAP && k < TURN + GAP_ENDS) {
			nib[256 + k] ^= 0x18;
		}
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	check("a gap heard otherwise doesn't change the turn's length", t ? t->count : 0, TURN * 8);
	arqDiskClose(disk);
}

// A file that begins in the middle of a sector, on a track with syncs, has nothing put into that sector where the start comes again
static void nibMidSector(void) {
	enum { TURN = 7210, TRACK = 8192, BLOCK = 360, FIRST = 123 };
	static uint8_t nib[256 + TRACK], turn[TURN];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 2;
	uint32_t seed = 13;
	for (uint32_t k = 0; k < TURN; k++) {
		static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
		seed = seed * 1103515245 + 12345;
		uint32_t const in = k < FIRST ? BLOCK - FIRST + k : (k - FIRST) % BLOCK;
		turn[k] = k && in >= BLOCK - 5 ? 0xFF : k ? bytes[seed >> 16 & 7] : 0x5A;
	}
	for (uint32_t k = 0; k < TRACK; k++) {
		nib[256 + k] = turn[k % TURN];
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	check("nothing is put into a sector that the file begins in", t ? t->count : 0, TURN * 8);
	arqDiskClose(disk);
}

// Sectors that are alike but for their headers, on a long turn of which little comes twice: a turn that's a sector short has more that's the
// same, and is wrong
static void nibAlike(void) {
	enum { TURN = 7797, TRACK = 8192, BLOCK = 361, FIRST = 25, GAP = FIRST + 17 * BLOCK, GAP_LONG = TURN - 21 * BLOCK, HEADER = 340, HEADER_ENDS = 354 };
	static uint8_t nib[256 + TRACK], turn[TURN];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 3;
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	for (uint32_t k = 0; k < TURN; k++) {
		bool const gap = k >= GAP && k < GAP + GAP_LONG;
		uint32_t const at = (k < GAP ? k : k - GAP_LONG) + BLOCK - FIRST, in = at % BLOCK, number = at / BLOCK % 21;
		uint32_t const mixed = ((in + 1) * 2654435761u >> 16) + (in >= HEADER && in < HEADER_ENDS ? number : 0);
		turn[k] = gap ? 0x55 : in >= BLOCK - 5 || (in >= HEADER - 6 && in < HEADER - 1) ? 0xFF : bytes[mixed & 7];
	}
	for (uint32_t k = 0; k < TRACK; k++) {
		nib[256 + k] = turn[k % TURN];
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	check("sectors that are alike don't make a turn one short", t ? t->count : 0, TURN * 8);
	arqDiskClose(disk);
}

// On a track without syncs, a first byte that was heard wrong is taken from where it comes again
static void nibFirstByte(void) {
	enum { TURN = 7212, TRACK = 8192 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static uint8_t nib[256 + TRACK];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 2;
	uint32_t seed = 17;
	for (uint32_t k = 0; k < TRACK; k++) {
		seed = (k % TURN ? seed : 17) * 1103515245 + 12345;
		nib[256 + k] = bytes[seed >> 16 & 7];
	}
	uint8_t const first = nib[256];
	nib[256] = 0xE9;
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	check("a turn without syncs is as long as it is", t ? t->count : 0, TURN * 8);
	check("and has its first byte as it's heard the second time", t ? t->cells[0] : 0, first);
	arqDiskClose(disk);
}

// A sync that cuts off the byte before it, where that ends in the sync's first 1s, is as long as it was written: 40 cells here, whether the
// file has five bytes of it or four. A single 1 before a sync belongs to the gap, and stays.
static void nibSyncLength(void) {
	enum { TURN = 7168, TRACK = 8192, BLOCK = 512, SYNC = 5 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static const struct { uint8_t before; uint32_t sync; int more; } cases[] = {
		{ 0x57, 5, -3 }, { 0x4B, 5, -2 }, { 0xAF, 5, -4 }, { 0x55, 5, 0 }, { 0x4A, 5, 0 }, { 0xAF, 4, 4 }, { 0xBF, 4, 2 },
	};
	for (unsigned c = 0; c < sizeof(cases) / sizeof(*cases); c++) {
		static uint8_t nib[256 + TRACK];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 2;
		uint32_t seed = 5;
		for (uint32_t k = 0; k < TRACK; k++) {
			seed = (k % TURN ? seed : 5) * 1103515245 + 12345;
			uint32_t const in = k % TURN % BLOCK;
			nib[256 + k] = in >= BLOCK - cases[c].sync ? 0xFF : in == BLOCK - cases[c].sync - 1 ? cases[c].before : in ? bytes[seed >> 16 & 7] : 0x52;
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		check("a sync's first 1s aren't there twice", t ? t->count : 0, (uint32_t) (TURN * 8 + TURN / BLOCK * cases[c].more));
		uint32_t longest = 0;
		for (uint32_t i = 0, run = 0; t && i < t->count; i++) {
			run = t->cells[i >> 3] >> (7 - (i & 7)) & 1 ? run + 1 : 0;
			longest = run > longest ? run : longest;
		}
		check("and it's as long as it was written", longest, SYNC * 8 + (cases[c].before == 0x55));
		arqDiskClose(disk);
	}
}

// Where most headers' syncs have two bytes, one that has a single one gets the other back. Where most have one, that's how they were written.
static void nibHeaderSync(void) {
	enum { TURN = 7168, TRACK = 8192, BLOCK = 512, BLOCKS = TURN / BLOCK };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static const struct { unsigned single; uint8_t header; unsigned added; } cases[] = { { 0, 0x52, 0 }, { 3, 0x52, 3 }, { 3, 0x55, 0 }, { BLOCKS - 3, 0x52, 0 } };
	for (unsigned c = 0; c < sizeof(cases) / sizeof(*cases); c++) {
		static uint8_t nib[256 + TRACK];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 2;
		uint32_t seed = 5;
		for (uint32_t k = 0; k < TRACK; k++) {
			seed = (k % TURN ? seed : 5) * 1103515245 + 12345;
			uint32_t const in = k % TURN % BLOCK, sync = k % TURN / BLOCK < cases[c].single ? 1 : 2;
			nib[256 + k] = in >= BLOCK - sync ? 0xFF : in == BLOCK - sync - 1 ? 0x4A : in ? bytes[seed >> 16 & 7] : cases[c].header;
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		check("only a header's sync that lost a byte gets it back", t ? t->count : 0, (TURN + cases[c].added) * 8);
		arqDiskClose(disk);
	}
}

// Without syncs, the second time around begins anywhere in a byte: a turn is as many cells as it is, not whole bytes. Filler has no length
// that can be told.
static void nibTurnInCells(void) {
	enum { TURN = 62543, TRACK = 8192 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static uint8_t nib[256 + TRACK], line[TURN / 8 + 2];
	for (unsigned filler = 0; filler < 2; filler++) {
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 0x43;
		uint32_t seed = 29;
		for (uint32_t k = 0; k < sizeof(line); k++) {
			seed = seed * 1103515245 + 12345;
			line[k] = filler ? 0x55 : bytes[seed >> 16 & 7];
		}
		for (uint32_t n = 0; n < TRACK * 8; n++) {
			uint32_t const at = n % TURN;
			nib[256 + (n >> 3)] |= (uint8_t) ((line[at >> 3] >> (~at & 7) & 1) << (~n & 7));
		}
		uint8_t const first = nib[256];
		nib[256] ^= filler ? 0 : 0x30;
		uint8_t const third = nib[258];
		nib[258] ^= filler ? 0 : 0x18;
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		if (filler) {
			check("filler isn't given a length in cells", t ? t->count % 8 : 1, 0);
		} else {
			check("a turn without syncs is as many cells as it is", t ? t->count : 0, TURN);
			check("and begins with a whole byte", t ? t->cells[0] : 0, first);
			check("and with the ones after it right", t ? t->cells[2] : 0, third);
		}
		arqDiskClose(disk);
	}
}

// The same with filler of two bytes all round but for a few places, and a cell too many on the way the second time around: what tells the length
// is how far it fits until then
static void nibTurnPastFiller(void) {
	enum { TURN = 52936, BLOCK = TURN / 4, MARK = 8192, BEGIN = 1744, TRACK = 8192, EXTRA = TURN + 7000 };
	static const uint8_t mark[12] = { 0x55, 0xAE, 0x9B, 0x55, 0xAD, 0x55, 0xCB, 0xAE, 0x6B, 0xAB, 0xAD, 0xAF };
	static uint8_t nib[256 + TRACK];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 0x41;
	for (uint32_t n = 0; n < TRACK * 8; n++) {
		// (The file begins within filler. One block of the four is longer than the others)
		uint32_t const at = (n - (n >= EXTRA) + BEGIN) % TURN, in = at < BLOCK * 2 + 800 ? at % (BLOCK + 400) : (at - 800) % BLOCK;
		uint8_t const byte = in >= MARK && in < MARK + sizeof(mark) * 8 ? mark[(in - MARK) / 8] : in < MARK ? in / 8 % 2 ? 0xAD : 0xCC : 0xD7;
		nib[256 + (n >> 3)] |= (uint8_t) ((byte >> (~in & 7) & 1) << (~n & 7));
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	check("a turn is told by what comes after its filler", t ? t->count : 0, TURN);
	arqDiskClose(disk);
}

// A sync nearly all the way round, with a little data between its end and its beginning: the turn begins where the file does
static void nibAllSync(void) {
	enum { TRACK = 8192, DATA = 254, SYNC = 7195 };
	static uint8_t nib[256 + TRACK];
	memset(nib, 0xFF, sizeof(nib));
	memset(nib + 16, 0, 240);
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 0;
	uint32_t seed = 3;
	for (uint32_t k = 0; k < DATA; k++) {
		static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB4, 0x96, 0xAC };
		seed = seed * 1103515245 + 12345;
		nib[256 + k] = nib[256 + DATA + SYNC + k] = k ? bytes[seed >> 16 & 7] : 0x52;
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	check("a track with a sync nearly all round begins with its data", t && !memcmp(t->cells, nib + 256, DATA), 1);
	arqDiskClose(disk);
}

// A long sync was counted in FFs a little shorter than a byte is at speed 2
static void nibLongSync(void) {
	enum { TRACK = 8192, AT = 3000 };
	static const struct { uint8_t speed; uint32_t ones, wanted; } cases[] = {
		{ 2, 121, 117 }, { 2, 132, 127 }, { 2, 133, 128 }, { 2, 40, 40 }, { 2, 62, 62 }, { 2, 600, 600 }, { 1, 132, 132 }, { 3, 132, 132 },
	};
	for (unsigned c = 0; c < sizeof(cases) / sizeof(*cases); c++) {
		static uint8_t nib[256 + TRACK];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = cases[c].speed;
		uint32_t seed = 3;
		for (uint32_t k = 0; k < TRACK; k++) {
			static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB4, 0x96, 0xAC };
			seed = seed * 1103515245 + 12345;
			nib[256 + k] = k >= AT && k < AT + cases[c].ones ? 0xFF : k == AT - 1 ? 0x4A : k == AT + cases[c].ones ? 0x52 : bytes[seed >> 16 & 7];
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		uint32_t longest = 0;
		for (uint32_t i = 0, run = 0; t && i < 2 * t->count; i++) {
			uint32_t const n = i % t->count;
			run = t->cells[n >> 3] >> (7 - (n & 7)) & 1 ? run + 1 : 0;
			longest = run > longest ? run : longest;
		}
		check("a long sync is as long as it was on the disk", longest, cases[c].wanted * 8);
		arqDiskClose(disk);
	}
}

// Blocks with no syncs between them, where the drive gained or lost a byte from one to the next the second time: the turn is as long as the
// blocks say, to a byte either way. Blocks that are all alike don't say.
static void nibBlockTurn(void) {
	enum { TURN = 7152, TRACK = 8192, BLOCK = 298, USUAL = 7142 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	for (int slip = -1; slip <= 1; slip++) {
		for (unsigned alike = 0; alike < 2; alike++) {
			static uint8_t nib[256 + TRACK + 8], once[TURN];
			memset(nib, 0, sizeof(nib));
			memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
			nib[16] = 2, nib[17] = 2;
			uint32_t seed = 5;
			for (uint32_t k = 0; k < TURN; k++) {
				seed = (alike && k % BLOCK == 0 ? 5 : seed) * 1103515245 + 12345;
				// (Ten 1s in a row at the start of each, across bytes)
				once[k] = k % BLOCK == 0 ? 0x3F : k % BLOCK == 1 ? 0xFF : bytes[seed >> 16 & 7];
			}
			uint32_t to = 0;
			for (uint32_t k = 0; to < TRACK; k++) {
				bool const edge = k > TURN && (k - TURN) % BLOCK == 0;
				if (edge && slip < 0) {
					continue;
				}
				if (edge && slip > 0) {
					nib[256 + to++] = 0x55;
				}
				nib[256 + to++] = once[k % TURN];
			}
			struct ArqDisk* const disk = arqDiskOpenCommodore(nib, 256 + TRACK);
			const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
			if (!alike) {
				check("a turn without syncs is as long as its blocks say", t && t->count >= (TURN - 2) * 8 && t->count <= (TURN + 2) * 8, 1);
			} else if (slip) {
				check("and as long as usual where all are alike", t ? t->count : 0, USUAL * 8);
			}
			arqDiskClose(disk);
		}
	}
}

// Filler all round with a single sync that comes later than a usual turn is long: the turn has it all the same
static void nibLateSync(void) {
	enum { TRACK = 8192, USUAL = 6250, SYNC = 7 };
	static const uint32_t places[] = { 3000, USUAL - 3, USUAL + 42, 7000, 0 };
	for (unsigned c = 0; c < sizeof(places) / sizeof(*places); c++) {
		static uint8_t nib[256 + TRACK];
		memset(nib, 0xAA, sizeof(nib));
		memset(nib + 16, 0, 240);
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 0;
		for (uint32_t k = 0; places[c] && k < SYNC; k++) {
			nib[256 + places[c] + k] = 0xFF;
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		unsigned syncs = 0;
		for (uint32_t i = 0, run = 0; t && i < t->count; i++) {
			run = t->cells[i >> 3] >> (7 - (i & 7)) & 1 ? run + 1 : 0;
			syncs += run == SYNC * 8;
		}
		check("the only sync of a track is in its turn", syncs, places[c] != 0);
		check("which is about as long as any", t && t->count > (USUAL - 2) * 8 && t->count < (USUAL + 2) * 8, 1);
		arqDiskClose(disk);
	}
}

// A 1 every fourth cell is what a drive makes of disk that nothing was written to: there's nothing there. Where data follows with no sync
// between, or it's only for a few bytes, it stays. The
// 1s go on a cell off where the drive heard something, here every few bytes the second time.
static void nibBlanksOf(bool slips) {
	enum { TURN = 7142, TRACK = 8192, FROM = 3000, BYTES = 200, SHORT = 5000, FEW = 4, NO_SYNC = 1000, SYNC = 5 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static uint8_t nib[256 + TRACK];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 2;
	uint32_t seed = 3;
	for (uint32_t k = 0; k < TRACK; k++) {
		seed = (k % TURN ? seed : 3) * 1103515245 + 12345;
		uint32_t const at = k % TURN;
		bool const sync = at < SYNC || (at >= FROM + BYTES && at < FROM + BYTES + SYNC) || (at >= SHORT + FEW && at < SHORT + FEW + SYNC);
		bool const blank = (at >= FROM && at < FROM + BYTES) || (at >= SHORT && at < SHORT + FEW) || (at >= NO_SYNC && at < NO_SYNC + BYTES);
		nib[256 + k] = sync ? 0xFF : blank ? (slips && at >= FROM && at < FROM + BYTES - 10 && at >> 2 & 1 ? 0x22 : 0x44) : bytes[seed >> 16 & 7];
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	// (The track begins after its first sync)
	unsigned ones = 0, few = 0, weak = 0, stay = 0;
	for (uint32_t k = 0; t && k < BYTES; k++) {
		ones += k && k < BYTES - 1 && t->cells[FROM - SYNC + k] != 0;
		weak += t->weak && t->weak[FROM - SYNC + k];
		stay += t->cells[NO_SYNC - SYNC + k] == 0x44;
	}
	for (uint32_t k = 0; t && k < FEW; k++) {
		few += t->cells[SHORT - SYNC + k] == 0x44;
	}
	check("disk that nothing was written to has nothing on it", ones, 0);
	check("and isn't noise either", weak, 0);
	check("a few such bytes stay", few, FEW);
	check("and so do those with no sync after them", stay, BYTES);
	arqDiskClose(disk);
}

static void nibBlanks(void) {
	nibBlanksOf(false);
	nibBlanksOf(true);
}

// The same with data after it and no sync between is weak where the 1s go on a cell off now and then. Filler of the same byte all along isn't.
static void nibUnwritten(void) {
	enum { TURN = 7142, TRACK = 8192, FROM = 3000, BYTES = 200, FILLER = 1000, SYNC = 5 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static uint8_t nib[256 + TRACK];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 2;
	uint32_t seed = 3;
	for (uint32_t k = 0; k < TRACK; k++) {
		seed = (k % TURN ? seed : 3) * 1103515245 + 12345;
		uint32_t const at = k % TURN;
		bool const blank = at >= FROM && at < FROM + BYTES, filler = at >= FILLER && at < FILLER + BYTES;
		nib[256 + k] = at < SYNC ? 0xFF : blank ? (at >> 4 & 1 ? 0x22 : 0x44) : filler ? 0x44 : bytes[seed >> 16 & 7];
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	unsigned weak = 0, steady = 0;
	for (uint32_t k = 1; t && k < BYTES - 1; k++) {
		weak += t->weak && t->weak[FROM - SYNC + k] == 0xFF;
		steady += !t->weak || !t->weak[FILLER - SYNC + k];
	}
	check("blank disk with data right after it is weak", weak, BYTES - 2);
	check("filler isn't", steady, BYTES - 2);
	arqDiskClose(disk);
}

// Tracks of ordinary sectors begin with the sync before their sector 0's header, wherever in the file it is: also across the turn's end.
// Without a sector 0 (or with another track's) they begin as they did.
static void nibFromFirst(void) {
	enum { TURN = 7692, TRACK = 8192, SECTORS = 21, BLOCK = 366, SYNC = 5, HEADER = 10, TRACKS = 4 };
	static const uint8_t codes[16] = { 0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17, 0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static const uint32_t places[TRACKS] = { 1300, 4000, 2, 7000 };
	static uint8_t nib[256 + TRACKS * TRACK], line[TURN];
	for (unsigned wrong = 0; wrong < 2; wrong++) {
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		uint32_t seed = 43;
		for (unsigned i = 0; i < TRACKS; i++) {
			for (uint32_t k = 0; k < TURN; k++) {
				seed = seed * 1103515245 + 12345;
				line[k] = k == TURN - 1 || k % BLOCK == BLOCK - 1 ? 0x96 : bytes[seed >> 16 & 7];  // (a 0 last, so the sync begins with a byte)
			}
			for (unsigned n = 0; n < SECTORS; n++) {
				uint8_t* const at = line + n * BLOCK;
				uint8_t const track = (uint8_t) (i + 1 + wrong), sum = (uint8_t) (n ^ track);
				uint8_t const plain[8] = { 8, sum, (uint8_t) n, track, 0, 0, 15, 15 };
				memset(at, 0xFF, SYNC);
				memset(at + SYNC, 0, HEADER);
				for (unsigned b = 0; b < 80; b++) {
					unsigned const half = plain[b / 10] >> (b % 10 < 5 ? 4 : 0) & 15;
					at[SYNC + b / 8] |= (uint8_t) ((codes[half] >> (4 - b % 5) & 1) << (~b & 7));
				}
			}
			nib[16 + 2 * i] = (uint8_t) (2 + 2 * i), nib[17 + 2 * i] = 3;
			for (uint32_t k = 0; k < TRACK; k++) {
				nib[256 + i * TRACK + k] = line[(k + places[i]) % TURN];
			}
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		unsigned aligned = 0;
		for (unsigned i = 0; disk && i < TRACKS; i++) {
			const struct ArqDiskTrack* const t = arqDiskTrack(disk, 2 * i, 0);
			// (08 begins 52, and the third byte's last cells with the next's say sector 0)
			aligned += t && t->count == TURN * 8 && t->cells[0] == 0xFF && t->cells[SYNC - 1] == 0xFF && t->cells[SYNC] == 0x52 &&
				(t->cells[SYNC + 2] & 15) == 5 && t->cells[SYNC + 3] >> 2 == 0x0A;
		}
		check("tracks of sectors begin with their first", aligned, wrong ? 0 : TRACKS);
		arqDiskClose(disk);
	}
}

// Tracks that each have one very long sync begin after it, wherever in the file it is. Where no sync is so long they begin as they did.
static void nibAligned(void) {
	enum { TURN = 7142, TRACK = 8192, LONG = 60, SYNC = 5, BLOCK = 649 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static const uint32_t places[3] = { 1300, 4000, 6400 };
	static uint8_t nib[256 + 3 * TRACK], line[TURN];
	for (unsigned without = 0; without < 2; without++) {
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		uint32_t seed = 41;
		for (uint32_t k = 0; k < TURN; k++) {
			seed = seed * 1103515245 + 12345;
			line[k] = (k >= TURN - LONG && !without) || k % BLOCK >= BLOCK - SYNC ? 0xFF : bytes[seed >> 16 & 7];
		}
		// (what comes after the long one, and nowhere else)
		line[0] = 0x52, line[1] = 0x4B;
		for (unsigned i = 0; i < 3; i++) {
			nib[16 + 2 * i] = (uint8_t) (2 + 2 * i), nib[17 + 2 * i] = 2;
			for (uint32_t k = 0; k < TRACK; k++) {
				nib[256 + i * TRACK + k] = line[(k + places[i]) % TURN];
			}
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		unsigned aligned = 0;
		for (unsigned i = 0; disk && i < 3; i++) {
			const struct ArqDiskTrack* const t = arqDiskTrack(disk, 2 * i, 0);
			aligned += t && t->count == TURN * 8 && t->cells[0] == 0x52 && t->cells[1] == 0x4B;
		}
		check("tracks with one long sync begin after it", aligned, without ? 0 : 3);
		arqDiskClose(disk);
	}
}

// Filler up to a long sync is no place where two fillers meet: nothing of it is weak
static void nibFillerSync(void) {
	enum { TURN = 7142, TRACK = 8192, FROM = 3000, FILLER = 200, LONG = 128 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static uint8_t nib[256 + TRACK];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 2, nib[17] = 2;
	uint32_t seed = 7;
	for (uint32_t k = 0; k < TRACK; k++) {
		seed = (k % TURN ? seed : 7) * 1103515245 + 12345;
		uint32_t const at = k % TURN;
		nib[256 + k] = at >= FROM && at < FROM + FILLER ? 0x55 : at >= FROM + FILLER && at < FROM + FILLER + LONG ? 0xFF : bytes[seed >> 16 & 7];
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
	unsigned weak = 0;
	for (uint32_t k = 0; t && t->weak && k < t->count / 8; k++) {
		weak += t->weak[k] != 0;
	}
	check("filler up to a sync has a track", t != NULL, 1);
	check("and nothing of it is weak", weak, 0);
	arqDiskClose(disk);
}

// Writing stopped right after a sector: what a drive hears there is weak, and only after a sector whose sum is right
static void nibSectorEnd(void) {
	enum { TURN = 7142, TRACK = 8192, BLOCK = 361 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD }, codes[16] = { 10, 11, 18, 19, 14, 15, 22, 23, 9, 25, 26, 27, 13, 29, 30, 21 };
	// (what was heard has long runs of 0s, or none; ten 1s in a row; or it's the end of a sector of zeros that was there before)
	enum { ENDS = 4 };
	static const uint8_t ends[ENDS][14] = {
		{ 0xA0, 0xE1, 0xD2, 0xD2, 0xCC, 0xCA, 0xCD, 0x40, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55 },
		{ 0xAD, 0xB5, 0xF9, 0xFF, 0x3C, 0xFC, 0xF1, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55 },
		{ 0xAD, 0xB5, 0xE4, 0xFE, 0xFB, 0xFF, 0x0A, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA },
		{ 0xAD, 0xB5, 0x4A, 0x52, 0x94, 0xA5, 0x29, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55 } };
	for (unsigned test = 0; test < ENDS * 2; test++) {
		unsigned const good = test & 1;
		const uint8_t* const end = ends[test / 2];
		static uint8_t turn[TURN], nib[256 + TRACK];
		uint32_t seed = 7;
		for (uint32_t k = 0; k < TURN; k++) {
			seed = seed * 1103515245 + 12345;
			turn[k] = k % BLOCK < 5 && k < TURN - 20 ? 0xFF : bytes[seed >> 16 & 7];
		}
		// The third block is a sector, with the end of its 325 bytes and more than that lost
		uint8_t* const at = turn + 2 * BLOCK + 5;
		uint8_t sector[260] = { 7 };
		for (unsigned k = 1; k < 257; k++) {
			sector[k] = (uint8_t) (k * 29);
			sector[257] ^= sector[k];
		}
		sector[257] ^= good ? 0 : 1;
		memset(at, 0, 325);
		for (unsigned k = 0; k < 2600; k++) {
			unsigned const nibble = k / 5, value = nibble & 1 ? sector[nibble / 2] & 15 : sector[nibble / 2] >> 4;
			at[k / 8] |= (uint8_t) ((codes[value] >> (4 - k % 5) & 1) << (7 - k % 8));
		}
		memcpy(at + 323, end, sizeof(ends[0]));
		memset(at + 336, 0xFF, BLOCK - 5 - 336);
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 2;
		for (uint32_t k = 0; k < TRACK; k++) {
			nib[256 + k] = turn[(k + 5) % TURN];
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		unsigned weak = 0;
		for (uint32_t k = 0; t && t->weak && k < t->count; k++) {
			weak += t->weak[k >> 3] >> (~k & 7) & 1;
		}
		check("a sector's end has a track", t != NULL, 1);
		check(good ? "and what follows a good sector is weak" : "and what follows a bad one isn't", test / 2 == ENDS - 1 ? weak > 0 : weak >= 34 && weak <= 64, good && test / 2 < ENDS - 1);
		arqDiskClose(disk);
	}
}

// A sector's data can be two long fillers with a few bytes between them. That's no join, so none of it is weak: unless its sum is wrong.
static void nibGoodFillers(void) {
	enum { TURN = 7142, TRACK = 8192, BLOCK = 361 };
	static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD }, codes[16] = { 10, 11, 18, 19, 14, 15, 22, 23, 9, 25, 26, 27, 13, 29, 30, 21 };
	for (unsigned good = 0; good < 2; good++) {
		static uint8_t turn[TURN], nib[256 + TRACK];
		uint32_t seed = 7;
		for (uint32_t k = 0; k < TURN; k++) {
			seed = seed * 1103515245 + 12345;
			turn[k] = k % BLOCK < 5 && k < TURN - 20 ? 0xFF : bytes[seed >> 16 & 7];
		}
		uint8_t* const at = turn + 2 * BLOCK + 5;
		uint8_t sector[260] = { 7 };
		for (unsigned k = 1; k < 257; k++) {
			sector[k] = k < 120 ? 0x0F : k < 123 ? (uint8_t) (k * 29) : 0xF0;  // (55 and AA on the disk)
			sector[257] ^= sector[k];
		}
		sector[257] ^= good ? 0 : 1;
		memset(at, 0, 325);
		for (unsigned k = 0; k < 2600; k++) {
			unsigned const nibble = k / 5, value = nibble & 1 ? sector[nibble / 2] & 15 : sector[nibble / 2] >> 4;
			at[k / 8] |= (uint8_t) ((codes[value] >> (4 - k % 5) & 1) << (7 - k % 8));
		}
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 2, nib[17] = 2;
		for (uint32_t k = 0; k < TRACK; k++) {
			nib[256 + k] = turn[(k + 5) % TURN];
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 0, 0) : NULL;
		check("a sector of two fillers has a track", t != NULL, 1);
		check("and is weak only with a wrong sum", t && t->weak != NULL, !good);
		arqDiskClose(disk);
	}
}

// Puts one of the DOS's sectors at a place: a sync, its header, a gap, a sync and its data, all alike
static void dosSector(uint8_t* at, unsigned track, unsigned number, unsigned sync) {
	static const uint8_t codes[16] = { 10, 11, 18, 19, 14, 15, 22, 23, 9, 25, 26, 27, 13, 29, 30, 21 };
	uint8_t const header[8] = { 8, (uint8_t) (number ^ track ^ 0x41 ^ 0x42), (uint8_t) number, (uint8_t) track, 0x42, 0x41, 0x0F, 0x0F };
	uint8_t data[260] = { 7 };
	memset(at, 0x55, 5 + 10 + 9 + 5 + 325);
	memset(at + 5 - sync, 0xFF, sync);
	memset(at + 29 - sync, 0xFF, sync);
	for (unsigned part = 0; part < 2; part++) {
		uint8_t* const to = at + (part ? 29 : 5);
		unsigned const size = part ? 325 : 10;
		memset(to, 0, size);
		for (unsigned k = 0; k < size * 8; k++) {
			unsigned const nibble = k / 5, byte = part ? data[nibble / 2] : header[nibble / 2];
			to[k / 8] |= (uint8_t) ((codes[nibble & 1 ? byte & 15 : byte >> 4] >> (4 - k % 5) & 1) << (7 - k % 8));
		}
	}
}

// Tracks of the DOS's sectors that are alike but for their headers
static void nibHeaders(void) {
	enum { TRACK = 8192, SECTORS = 19, SECTOR = 5 + 10 + 9 + 5 + 325 + 8 };
	enum { ALIKE, WRONG_SPEED, OTHER_AFTER, HOLE, SHORT_SYNCS, AFTER_SYNC, TESTS };
	for (unsigned test = 0; test < TESTS; test++) {
		static uint8_t turn[TRACK], nib[256 + TRACK];
		uint32_t const length = SECTORS * SECTOR + (test == ALIKE ? 60 : test == OTHER_AFTER ? 264 : 200);
		uint32_t const first = test == OTHER_AFTER ? 2 : 5;  // (the file starts within a sync, or after it)
		memset(turn, 0x55, sizeof(turn));
		for (unsigned k = 0; k < SECTORS; k++) {
			dosSector(turn + k * SECTOR, 18, k, test == SHORT_SYNCS ? 1 : 5);
		}
		for (unsigned k = 0; test == SHORT_SYNCS && k < SECTORS * 2; k++) {
			turn[k / 2 * SECTOR + (k & 1 ? 27 : 3)] = 0x7F;
		}
		if (test == HOLE) {
			static const uint8_t hole[] = { 0x55, 0xD5, 0xAA, 0x22, 0x3D, 0x12, 0xAA, 0xD4 };
			memcpy(turn + 3 * SECTOR + 29, hole, sizeof(hole));
		}
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 36, nib[17] = test == WRONG_SPEED ? 1 : 2;
		for (uint32_t k = 0; k < TRACK; k++) {
			nib[256 + k] = turn[(k + first) % length];
		}
		if (test == AFTER_SYNC) {
			memset(nib + 256 + length - first - 40, 0, TRACK - (length - first - 40));  // (nothing of the second turn, nor of the sync at its start)
		}
		if (test == OTHER_AFTER) {
			// (the file has just a turn, and then what was left of another track)
			for (unsigned k = 0; k * SECTOR + length + 60 < TRACK; k++) {
				static uint8_t other[SECTOR];
				memset(other, 0x55, sizeof(other));
				dosSector(other, 17, k + 7, 5);
				uint32_t const at = length - first + 60 + k * SECTOR, room = TRACK - at;
				memcpy(nib + 256 + at, other, room < SECTOR ? room : SECTOR);
			}
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 34, 0) : NULL;
		check("alike sectors have a track", t != NULL, 1);
		uint32_t found = 0, ones = 0, shortest = 1000, weak = 0;
		for (uint32_t k = 0; t && k < t->count + 200; k++) {
			uint32_t const at = k % t->count;
			weak += k < t->count && t->weak && t->weak[at >> 3] >> (~at & 7) & 1;
			if (t->cells[at >> 3] >> (~at & 7) & 1) {
				ones++;
				continue;
			}
			if (ones >= 10 && k - ones < t->count) {
				shortest = ones < shortest ? ones : shortest;
				uint32_t mark = 0;
				for (uint32_t i = 0; i < 10; i++) {
					uint32_t const next = (at + i) % t->count;
					mark = mark << 1 | (t->cells[next >> 3] >> (~next & 7) & 1);
				}
				found += mark == 0x149;
			}
			ones = 0;
		}
		check("with every sector", found, SECTORS);
		check("as long as it is", t && test != OTHER_AFTER && test != SHORT_SYNCS && test != AFTER_SYNC ? t->count / 8 : length, length);
		check("weak only where nothing is written", test == AFTER_SYNC || weak == (test == HOLE ? 24 : 0), 1);
		check("and no sync too short to see", shortest >= 18, 1);
		arqDiskClose(disk);
	}
}

// A header with a number no sector has is another format's, which times the sync before it: that stays as short as it is
static void nibOwnHeader(void) {
	enum { TRACK = 8192, TURN = 7142, AT = 3000 };
	for (unsigned own = 0; own < 2; own++) {
		static uint8_t turn[TRACK], nib[256 + TRACK];
		for (uint32_t k = 0, seed = 5; k < TURN; k++) {
			static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB4, 0x96, 0xAC };
			seed = seed * 1103515245 + 12345;
			turn[k] = bytes[seed >> 16 & 7];
		}
		dosSector(turn + AT - 400, 18, 3, 5);
		dosSector(turn + AT, 18, own ? 255 : 4, 1);
		turn[AT + 3] = 0x7F;
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 36, nib[17] = 2;
		for (uint32_t k = 0; k < TRACK; k++) {
			nib[256 + k] = turn[k % TURN];
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 34, 0) : NULL;
		uint32_t ones = 0, shortest = 1000;
		for (uint32_t k = 0; t && k < t->count; k++) {
			if (t->cells[k >> 3] >> (~k & 7) & 1) {
				ones++;
				continue;
			}
			shortest = ones >= 10 && ones < shortest ? ones : shortest;
			ones = 0;
		}
		check("only a real sector's short sync gets longer", t ? shortest < 18 : 2, own);
		arqDiskClose(disk);
	}
}

// A track of one byte all round, with a join in it: no sync comes from nowhere, and a turn is no whole number of bytes, so a drive that
// goes on reading finds the byte in the end. And one with a single long sync, whose turn ends there though it's longer than most.
static void nibFillers(void) {
	enum { TRACK = 8192, TURN = 6942, SYNC = 124 };
	for (unsigned test = 0; test < 4; test++) {
		bool const sync = test == 1 || test == 2, usual = test == 2, slip = test == 3;  // (at speed 2 the turn is the usual one, as the sync is made right for that)
		static uint8_t nib[256 + TRACK];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 72, nib[17] = usual ? 2 : 1;
		for (uint32_t k = 0; k < TRACK; k++) {
			uint32_t const at = k % TURN;
			nib[256 + k] = sync ? (at >= TURN - SYNC ? 0xFF : at ? 0x55 : 0x52) : k == 3305 ? 0xAD : k == 3306 ? 0x94 : k ? slip && k > 1211 ? 0xB2 : 0xAC : 0;
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 70, 0) : NULL;
		check("a filler track is there", t != NULL, 1);
		uint32_t weak = 0;
		for (uint32_t k = 0; t && t->weak && k < t->count; k++) {
			weak += t->weak[k >> 3] >> (~k & 7) & 1;
		}
		check("and none of it is weak", sync ? 0 : weak, 0);
		uint32_t ones = 0, longest = 0;
		for (uint32_t k = 0; t && k < t->count * 2; k++) {
			uint32_t const at = k % t->count;
			ones = t->cells[at >> 3] >> (~at & 7) & 1 ? ones + 1 : 0;
			longest = ones > longest ? ones : longest;
		}
		check("its sync is as long as it was, or there's none", usual ? longest > SYNC * 7 && longest <= SYNC * 8 + 1 : sync ? longest == SYNC * 8 + 1 : longest < 10, 1);
		check("its turn is as long as it was, or no whole bytes", t ? usual ? t->count > 57000 && t->count < 57200 : sync ? t->count == TURN * 8 : t->count % 8 != 0 : 0, 1);
		arqDiskClose(disk);
	}
}

// Makes the last four bytes fit, so that all of them have this CRC
static void fitCrc(uint8_t* b, uint32_t size, uint32_t wanted) {
	uint8_t* const end = b + size - 4;
	memset(end, 0, 4);
	uint32_t const was = arqCrc32(b, size);
	uint32_t changes[32], bits[32], last = 0;
	for (unsigned i = 0; i < 32; i++) {
		end[i / 8] = (uint8_t) (1u << i % 8);
		changes[i] = arqCrc32(b, size) ^ was, bits[i] = 1u << i;
		end[i / 8] = 0;
	}
	for (unsigned c = 0; c < 32; c++) {
		unsigned p = c;
		while (!(changes[p] >> c & 1)) {
			p++;
		}
		uint32_t const change = changes[p], bit = bits[p];
		changes[p] = changes[c], bits[p] = bits[c], changes[c] = change, bits[c] = bit;
		for (unsigned r = 0; r < 32; r++) {
			if (r != c && changes[r] >> c & 1) {
				changes[r] ^= change, bits[r] ^= bit;
			}
		}
	}
	for (unsigned c = 0; c < 32; c++) {
		last ^= (was ^ wanted) >> c & 1 ? bits[c] : 0;
	}
	for (unsigned i = 0; i < 4; i++) {
		end[i] = (uint8_t) (last >> i * 8);
	}
}

// A track known by its CRC to have a pair of bytes misread amid a pattern of 512 has them as the others are. One cell more or less in it, and
// it stays what the file has
static void nibMisreadTrack(void) {
	enum { TRACK = 8192, WRONG = 700 };
	static uint8_t nib[256 + TRACK];
	for (unsigned test = 0; test < 2; test++) {
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 4, nib[17] = 1;
		uint8_t* const b = nib + 256;
		for (unsigned n = 0; n < TRACK; n++) {
			b[n] = n % 1654 < 600 ? 0xD7 : n & 1 ? 0xAD : 0xCC;
		}
		b[WRONG] = 0xFC;
		fitCrc(b, TRACK, 0x45F0DEEB);
		check("the misread track is the one that's known", arqCrc32(b, TRACK), 0x45F0DEEB);
		b[TRACK - 1] ^= (uint8_t) test;
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 2, 0) : NULL;
		uint32_t wrong = 0, last = 0;
		for (uint32_t n = 0; t && n < t->count; n++) {
			last = last << 1 | (t->cells[n >> 3] >> (~n & 7) & 1);
			wrong += last == 0xCCADFCAD;
		}
		check(test ? "a misread pair nobody knows of stays" : "a misread pair is as the others are", t ? wrong : 99, test);
		arqDiskClose(disk);
	}
}

// A track known by its CRC to have lost one cell has it again, and what follows is a cell later. One cell more or less in it, and it stays
static void nibLostCell(void) {
	enum { TRACK = 8192, WHERE = 53380 / 8 };
	static uint8_t nib[256 + TRACK];
	for (unsigned test = 0; test < 2; test++) {
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 8, nib[17] = 3;
		uint8_t* const b = nib + 256;
		for (unsigned n = 0; n < TRACK; n++) {
			b[n] = n % 500 < 5 ? 0xFF : n & 1 ? 0xAD : 0xCC;
		}
		b[WHERE] = b[WHERE + 1] = 0xB5;
		fitCrc(b, TRACK, 0x9CD89C98);
		check("the track that lost a cell is the one that's known", arqCrc32(b, TRACK), 0x9CD89C98);
		b[TRACK - 1] ^= (uint8_t) test;
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 6, 0) : NULL;
		uint32_t whole = 0, last = 0;
		for (uint32_t n = 0; t && n < t->count; n++) {
			last = (last << 1 | (t->cells[n >> 3] >> (~n & 7) & 1)) & 0x1FFFF;
			whole += last == 0x165B5;  // (B5 B5 with a 0 after the first four cells)
		}
		check(test ? "a lost cell nobody knows of stays lost" : "a lost cell is back", t ? whole : 99, !test);
		arqDiskClose(disk);
	}
}

// A track known by its CRC to have nothing after its first sectors has all of them again: with data and what a loader wants behind the last if
// those it has are as formatting leaves them, and else with a header only. One cell more or less in it, and it stays what the file has
static void nibCutOffTrack(void) {
	enum { TRACK = 8192, SECTORS = 17, BEHIND = 332 * 8 };
	static uint8_t nib[256 + TRACK];
	for (unsigned test = 0; test < 3; test++) {
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 80, nib[17] = 2;
		uint8_t* const b = nib + 256;
		dosSector(b + 100, 40, 11, 3);
		b[300] ^= test == 2 ? 0xF0 : 0;
		fitCrc(b, TRACK, 0x239E3201);
		check("the cut track is the one that's known", arqCrc32(b, TRACK), 0x239E3201);
		b[TRACK - 1] ^= test == 1;
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 78, 0) : NULL;
		uint32_t headers = 0, blocks = 0, marks = 0;
		for (uint32_t k = 0, ones = 0; t && k < t->count + 60; k++) {
			uint32_t const at = k % t->count, bit = t->cells[at >> 3] >> (~at & 7) & 1;
			if (!bit && ones >= 10 && k >= 40) {
				uint32_t first = 0, last = 0;
				for (unsigned i = 0; i < BEHIND + 24; i++) {
					uint32_t const next = (at + i) % t->count, cell = t->cells[next >> 3] >> (~next & 7) & 1;
					first = i < 10 ? first << 1 | cell : first;
					last = last << 1 | cell;
				}
				headers += first == 0x149, blocks += first == 0x157;
				marks += first == 0x157 && (last & 0xFFFFFF) == 0x565656;
			}
			ones = bit ? ones + 1 : 0;
		}
		check("a cut track has all of its sectors again", test != 1 ? headers >= SECTORS && headers <= SECTORS + 1 : headers < 3, 1);
		check("with their data if that's known", !test ? blocks == SECTORS : blocks < 3, 1);
		check("and one has the maker's bytes behind it", marks, !test);
		arqDiskClose(disk);
	}
}

// A track that's one block and sync: the file begins with the rest of the block, which is whole the second time only. That's the one that counts,
// unless it isn't longer
static void nibCutKeyTrack(void) {
	enum { TRACK = 8192, TURN = 7400, KEY = 250, LEFT = 170 };
	static uint8_t nib[256 + TRACK];
	for (unsigned test = 0; test < 4; test++) {
		// (At speed 1 a byte takes 30 cycles, and the file has one of a sync every 29)
		unsigned const slow = test >> 1, real = slow ? 30 : 28, turn = slow ? 6890 : TURN;
		memset(nib, 0, 256);
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 72, nib[17] = (uint8_t) (2 - slow);
		uint8_t* const b = nib + 256;
		memset(b, 0xFF, TRACK);
		for (unsigned n = 0; n < KEY; n++) {
			uint8_t const byte = !n ? 0x6B : (uint8_t) (n % 7 & 1 ? 0xB5 : 0xD2 + n % 3);
			b[turn + n] = byte;
			if (n < (test & 1 ? KEY : LEFT)) {
				b[n] = n < 3 || test & 1 ? byte : 0x6D;
			}
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 70, 0) : NULL;
		uint32_t longest = 0, ones = 0, same = 0;
		for (uint32_t k = 0; t && k < t->count * 2; k++) {
			uint32_t const at = k % t->count, bit = t->cells[at >> 3] >> (~at & 7) & 1;
			if (!bit && ones > 1000) {
				for (same = 0; same < KEY * 8 && (t->cells[(at + same) % t->count >> 3] >> (~((at + same) % t->count) & 7) & 1) == (b[turn + same / 8] >> (~same & 7) & 1); same++) {
				}
			}
			ones = bit ? ones + 1 : 0, longest = ones > longest ? ones : longest;
		}
		check("the whole key is the one on the track", same, KEY * 8);
		check("and the rest is sync", longest > (slow ? 48000 : 50000), 1);
		// (The file has 28 bytes of a sync where there are 27)
		uint32_t const sync = turn - (test & 1 ? KEY : LEFT);
		check("and the sync's as long as it was", t ? t->count : 0, (KEY + (sync * (real - 1) + real / 2) / real) * 8);
		arqDiskClose(disk);
	}
}

// The dump program lost its place: sectors 8, 1 to 7, then all from 0 on as far as the file goes. The turn is that last run and room for those it lacks.
// With the 8 a whole turn before its next it's a turn like any other, and stays
static void nibBeganAgain(void) {
	enum { TRACK = 8192, EACH = 360, FROM = 2820, TURN = 7142 };
	static uint8_t nib[256 + TRACK + EACH * 2];
	for (unsigned test = 0; test < 2; test++) {
		memset(nib, 0x55, sizeof(nib));
		memset(nib, 0, 256);
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 36, nib[17] = 2;
		uint8_t* const b = nib + 256;
		if (!test) {
			dosSector(b, 18, 8, 3);
			for (unsigned n = 1; n < 8; n++) {
				dosSector(b + 300 + (n - 1) * EACH, 18, n, 3);
			}
			for (unsigned n = 0; FROM + n * EACH < TRACK; n++) {
				dosSector(b + FROM + n * EACH, 18, n, 3);
			}
		} else {
			for (unsigned n = 0; n * 375 < TRACK; n++) {
				dosSector(b + n * 375, 18, (n + 8) % 19, 3);
			}
		}
		memset(b + TRACK, 0, EACH * 2);
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, 256 + TRACK);
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 34, 0) : NULL;
		uint32_t seen = 0, twice = 0, since = 0, longest = 0;
		for (uint32_t k = 0, ones = 0; t && k < t->count; k++) {
			uint32_t const bit = t->cells[k >> 3] >> (~k & 7) & 1;
			if (!bit && ones >= 10) {
				uint32_t first = 0, number = 0;
				for (uint32_t i = 0; i < 40; i++) {
					uint32_t const at = (k + i) % t->count, c = t->cells[at >> 3] >> (~at & 7) & 1;
					first = i < 10 ? first << 1 | c : first, number = i >= 20 && i < 30 ? number << 1 | c : number;
				}
				static const uint8_t codes[16] = { 10, 11, 18, 19, 14, 15, 22, 23, 9, 25, 26, 27, 13, 29, 30, 21 };
				for (uint32_t n = 0; first == (10 << 5 | 9) && n < 21; n++) {
					if (number == (uint32_t) (codes[n >> 4] << 5 | codes[n & 15])) {
						twice += seen >> n & 1, seen |= 1u << n;
					}
				}
			}
			ones = bit ? ones + 1 : 0;
			since = ones >= 10 ? 0 : since + 1, longest = since > longest ? since : longest;
		}
		check("a track begun again has each sector once", twice, 0);
		check("and is nowhere long without a sync", longest < EACH * 2 * 8, 1);
		check("and those of the last run, or all", seen, test ? 0x7FFFF : 0x7FFF);
		check("and is a turn long", t && t->count > (TURN - 60) * 8 && t->count < (TURN + 60) * 8, 1);
		arqDiskClose(disk);
	}
}

// A track known by its CRC to have lost most of its sectors has all of them again, with the ones it still had and a weak patch behind sector 1.
// One cell more or less in it, or the same on another track, and it stays what the file has. (Its last four bytes are made to fit.)
static void nibLostTrack(void) {
	enum { TRACK = 8192, SECTORS = 17 };
	static uint8_t nib[256 + TRACK];
	for (unsigned test = 0; test < 2; test++) {
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 64, nib[17] = 0;
		uint8_t* const b = nib + 256;
		memset(b, 0x55, TRACK - 4);
		dosSector(b + 100, 32, 14, 3);
		dosSector(b + 500, 32, 15, 4);
		memset(b + 900, 0xFF, 5);
		fitCrc(b, TRACK, 0x6883FBA4);
		check("the track is the one that's known", arqCrc32(b, TRACK), 0x6883FBA4);
		b[TRACK - 1] ^= (uint8_t) test;
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 62, 0) : NULL;
		uint32_t cells = 0, headers = 0, blocks = 0, weak = 0;
		for (uint32_t k = 0, ones = 0; t && k < t->count + 60; k++) {
			uint32_t const at = k % t->count, bit = t->cells[at >> 3] >> (~at & 7) & 1;
			// (a header's or a block's first byte, after a sync)
			if (!bit && ones >= 10 && k >= 40) {
				uint32_t first = 0;
				for (unsigned i = 0; i < 10; i++) {
					uint32_t const next = (at + i) % t->count;
					first = first << 1 | (t->cells[next >> 3] >> (~next & 7) & 1);
				}
				headers += first == 0x149, blocks += first == 0x157;
			}
			ones = bit ? ones + 1 : 0;
			cells += k < t->count && t->weak && t->weak[at >> 3] >> (~at & 7) & 1;
		}
		weak = cells;
		check("a lost track has all of its sectors again", !test ? headers >= SECTORS && headers <= SECTORS + 1 : headers == 2, 1);
		// (what was in the others isn't known, as the two that are left aren't as formatting leaves them)
		check("the ones it had and sector 1 have data", !test ? blocks >= 3 && blocks <= 4 : blocks == 2, 1);
		check("and there's a patch behind sector 1", weak >= 20 && weak <= 100, !test);
		arqDiskClose(disk);
	}
}

// At speed 2 a track that's nearly all sync has some 27 bytes in the file for 28 cycles each: its turn is that much shorter than where its start
// comes again, but never shorter than a usual one
static void nibHugeSync(void) {
	enum { TRACK = 8192 };
	for (unsigned test = 0; test < 2; test++) {
		uint32_t const data = test ? 252 : 813, turn = test ? 7300 : 7425, wanted = test ? 7142 : 7189;
		static uint8_t nib[256 + TRACK];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 72, nib[17] = 2;
		for (uint32_t k = 0; k < TRACK; k++) {
			static const uint8_t bytes[8] = { 0x55, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
			uint32_t const at = k % turn, seed = (at + 1) * 1103515245 + 12345;
			nib[256 + k] = at >= data ? 0xFF : at ? bytes[(seed >> 16 ^ at) & 7] : 0x52;
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 70, 0) : NULL;
		check("a turn that's nearly all sync is as long as it was", t && t->count > wanted * 8 - 24 && t->count < wanted * 8 + 24, 1);
		arqDiskClose(disk);
	}
}

// A track without syncs is as long as it was where that's a whole number of bytes too; and where D6 all along meets 55, nothing is weak
static void nibOwnMarks(void) {
	enum { TRACK = 8192, TURN = 7817, AT = 3000 };
	for (unsigned test = 0; test < 2; test++) {
		static uint8_t nib[256 + TRACK];
		memset(nib, 0, sizeof(nib));
		memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
		nib[16] = 8, nib[17] = 3;
		for (uint32_t k = 0, seed = 7; k < TRACK; k++) {
			static const uint8_t bytes[8] = { 0x55, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
			seed = (k == TURN ? 7 : seed) * 1103515245 + 12345;
			uint32_t const at = k % TURN;
			nib[256 + k] = at >= AT && at < AT + 120 ? 0xD6 : at == AT + 120 ? 0xD5 : at > AT + 120 && at < AT + 185 ? 0x55 : at == AT + 185 ? 0x54 : at == AT + 186 ? 0xCC : at == AT + 187 ? 0xFF : at == AT + 188 ? 0x54 : bytes[seed >> 16 & 7];
			if (test && at >= TURN - 5) {
				nib[256 + k] = 0xFF;
			} else if (test && !at) {
				nib[256 + k] = 0x55;
			} else if (!k) {
				nib[256] = 0x6A;  // (half of another)
			}
		}
		struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
		const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 6, 0) : NULL;
		uint32_t weak = 0;
		for (uint32_t k = 0; t && t->weak && k < t->count; k++) {
			weak += t->weak[k >> 3] >> (~k & 7) & 1;
		}
		check("a loader's own marks: the turn", t ? test ? t->count / 16 : t->count : 0, test ? TURN / 2 : TURN * 8);
		check("a loader's own marks: nothing is weak", weak, 0);
		uint32_t longest = 0;
		for (uint32_t k = 0, ones = 0; t && k < t->count; k++) {
			ones = t->cells[k >> 3] >> (~k & 7) & 1 ? ones + 1 : 0;
			longest = ones > longest && k > AT * 8 && k < (AT + 250) * 8 ? ones : longest;
		}
		check("a loader's own marks: they're no syncs", longest < 10, 1);
		arqDiskClose(disk);
	}
}

// A sector with a wrong sum and some 30 bytes of blank disk in it, as a drive heard them: those are weak
static void nibBlankInside(void) {
	enum { TURN = 7700, TRACK = 8192, AT = 2000, SECTOR = 325 };
	static const uint8_t heard[33] = { 0x22, 0x22, 0x22, 0x23, 0x11, 0x11, 0x11, 0x11, 0x18, 0xA2, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22,
		0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x31, 0x44, 0x44, 0x88, 0xD5 };
	static uint8_t nib[256 + TRACK];
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 36, nib[17] = 2;
	uint32_t seed = 1;
	for (uint32_t k = 0; k < TRACK; k++) {
		static const uint8_t bytes[8] = { 0x49, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
		seed = (k % TURN ? seed : 1) * 1103515245 + 12345;
		uint32_t const at = k % TURN;
		nib[256 + k] = at >= AT && at < AT + 5 ? 0xFF : at == AT + 5 ? 0x55 : at > AT + 5 && at < AT + 38 ? 0xCE :
			at >= AT + 38 && at < AT + 71 ? heard[at - AT - 38] : at >= AT + 71 && at < AT + 5 + SECTOR ? 0x55 :
			at >= AT + 5 + SECTOR && at < AT + 10 + SECTOR ? 0xFF : bytes[seed >> 16 & 7];
	}
	struct ArqDisk* const disk = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = disk ? arqDiskTrack(disk, 34, 0) : NULL;
	uint32_t weak = 0;
	for (uint32_t k = 0; t && t->weak && k < t->count; k++) {
		weak += t->weak[k >> 3] >> (~k & 7) & 1;
	}
	check("blank disk inside a sector is weak", weak > 190 && weak < 264, 1);
	arqDiskClose(disk);
}

// Sectors that begin with 49 four times and EE after a sync of 15 cells, whose FF the file has on one turn and lacks on the other: they all
// have it on the track, which is as long as with every one of them
static void nibMissed(void) {
	enum { TRACK = 8192, SECTORS = 22, SIZE = 325, TURN = SECTORS * SIZE };
	static uint8_t disk[TURN], nib[256 + TRACK];
	uint32_t seed = 5;
	for (uint32_t k = 0; k < TURN; k++) {
		static const uint8_t bytes[8] = { 0xD7, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD }, head[7] = { 0x7F, 0xFF, 0x49, 0x49, 0x49, 0x49, 0xEE };
		seed = seed * 1103515245 + 12345;
		disk[k] = k % SIZE < 7 ? head[k % SIZE] : bytes[seed >> 16 & 7];
	}
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 42, nib[17] = 2;
	for (uint32_t k = 200, to = 0; to < TRACK; k++) {
		bool const missed = k % SIZE == 1 && k / SIZE % 3 == 1;
		if (!missed) {
			nib[256 + to++] = disk[k % TURN];
		}
	}
	struct ArqDisk* const opened = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = opened ? arqDiskTrack(opened, 40, 0) : NULL;
	unsigned syncs = 0, ones = 0;
	for (uint32_t n = 0; t && n < t->count; n++) {
		ones = t->cells[n >> 3] >> (~n & 7) & 1 ? ones + 1 : 0;
		syncs += ones == 15;
	}
	check("syncs the file missed: every sector has one", syncs, SECTORS);
	check("syncs the file missed: the turn", t ? t->count : 0, TURN * 8);
	arqDiskClose(opened);
}

// A track with a single sync of 13 cells at its start, of which the file has nine on one turn: with a byte more it's a sync again
static void nibStart(void) {
	enum { TRACK = 8192, TURN = 7130, AT = 300 };
	static uint8_t disk[TURN], nib[256 + TRACK];
	static const uint8_t bytes[8] = { 0xD7, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static const uint8_t start[12] = { 0xFB, 0x4A, 0xF6, 0x95, 0xFF, 0x49, 0x49, 0x49, 0x49, 0x49, 0x49, 0x49 };
	uint32_t seed = 9;
	for (uint32_t k = 0; k < TURN; k++) {
		seed = seed * 1103515245 + 12345;
		disk[k] = bytes[seed >> 16 & 7];
	}
	memcpy(disk + AT, start, sizeof(start)), disk[AT + sizeof(start)] = 0xEE;
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 42, nib[17] = 2;
	for (uint32_t k = 0; k < TRACK; k++) {
		nib[256 + k] = disk[k % TURN];
	}
	struct ArqDisk* const opened = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = opened ? arqDiskTrack(opened, 40, 0) : NULL;
	unsigned syncs = 0, ones = 0;
	for (uint32_t n = 0; t && n < t->count; n++) {
		ones = t->cells[n >> 3] >> (~n & 7) & 1 ? ones + 1 : 0;
		syncs += ones == 10;
	}
	check("a start cut short: it has its sync", syncs, 1);
	check("a start cut short: the turn", t ? t->count : 0, (TURN + 1) * 8);
	arqDiskClose(opened);
}

// Two tracks whose first sector is known by its mark: wherever the file happens to begin, they start side by side
static void nibFirstSector(void) {
	enum { TRACK = 8192, SECTORS = 22, SIZE = 325, TURN = SECTORS * SIZE };
	static uint8_t disk[TURN], nib[256 + 2 * TRACK];
	static const uint8_t bytes[8] = { 0xD7, 0x65, 0xA9, 0xD6, 0x5A, 0xB5, 0x96, 0xAD };
	static const uint8_t names[SECTORS] = { 0xF3, 0xF2, 0xEF, 0xEE, 0xED, 0xEC, 0xEB, 0xEA, 0xE9, 0xE7, 0xE6,
		0xE5, 0xE4, 0xDF, 0xDE, 0xDD, 0xDC, 0xDB, 0xDA, 0xD9, 0xD7, 0xD6 };
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	uint32_t seed = 3;
	for (unsigned track = 0; track < 2; track++) {
		uint8_t const head[7] = { 0x7F, 0xFF, 0x49, 0x49, 0x49, 0x49, 0xEE };
		for (uint32_t k = 0; k < TURN; k++) {
			seed = seed * 1103515245 + 12345;
			uint32_t const at = k % SIZE;
			disk[k] = at < 7 ? head[at] : at == 7 ? track ? 0xF6 : 0xBC : at == 8 ? names[k / SIZE] : bytes[seed >> 16 & 7];
		}
		nib[16 + 2 * track] = (uint8_t) (42 + 2 * track), nib[17 + 2 * track] = 2;
		for (uint32_t k = 0; k < TRACK; k++) {
			nib[256 + track * TRACK + k] = disk[(k + (track ? 5 : 13) * SIZE + 2) % TURN];
		}
	}
	struct ArqDisk* const opened = arqDiskOpenCommodore(nib, sizeof(nib));
	for (unsigned track = 0; track < 2; track++) {
		const struct ArqDiskTrack* const t = opened ? arqDiskTrack(opened, 40 + 2 * track, 0) : NULL;
		static const uint8_t mark[4] = { 0x49, 0x49, 0x49, 0x49 };
		check("tracks side by side: starts at a mark", t && !memcmp(t->cells, mark, sizeof(mark)), 1);
		check("tracks side by side: the first sector's", t ? t->cells[6] : 0, 0xF3);
	}
	arqDiskClose(opened);
}

// Two syncs of a track have lost their fifth byte. Only on a track known by its CRC they get it back, over the gap before them, so the turn
// stays as long as it was
static void nibFifth(bool known) {
	enum { TRACK = 8192, BLOCKS = 42, HEADER = 5 + 10 + 9, SECTOR = 5 + 325 + 20, TURN = 21 * (HEADER + SECTOR) - 2 };
	static uint8_t disk[TURN + 400], nib[256 + TRACK];
	static const uint8_t bytes[8] = { 0xD7, 0x65, 0xA9, 0x52, 0x5A, 0x55, 0x96, 0xAD };
	uint32_t seed = 11, to = 0;
	memset(disk, 0, sizeof(disk));
	for (unsigned block = 0; block < BLOCKS; block++) {
		bool const sector = block & 1;
		for (unsigned k = 0; k < (block == 12 || block == 25 ? 4 : 5); k++) {
			disk[to++] = 0xFF;
		}
		for (unsigned k = 5; k < (sector ? SECTOR : HEADER); k++) {
			seed = seed * 1103515245 + 12345;
			bool const gap = k >= (sector ? 330 : 15);
			disk[to++] = k == 5 ? sector ? 0x55 : 0x52 : gap ? 0x4A : bytes[seed >> 16 & 7];
		}
	}
	memset(nib, 0, sizeof(nib));
	memcpy(nib, "MNIB-1541-RAW\1\0\0", 16);
	nib[16] = 24, nib[17] = 3;
	for (uint32_t k = 0; k < TRACK; k++) {
		nib[256 + k] = disk[(k + 5) % to];
	}
	if (known) {
		fitCrc(nib + 256, TRACK, 0x33C0F77E);
	}
	struct ArqDisk* const opened = arqDiskOpenCommodore(nib, sizeof(nib));
	const struct ArqDiskTrack* const t = opened ? arqDiskTrack(opened, 22, 0) : NULL;
	unsigned whole = 0, shorter = 0, ones = 0;
	for (uint32_t n = 0; t && n < t->count * 2; n++) {
		uint32_t const cell = n % t->count;
		if (t->cells[cell >> 3] >> (7 - (cell & 7)) & 1) {
			ones++;
		} else {
			whole += n >= t->count && ones >= 40 && ones <= 41, shorter += n >= t->count && ones >= 30 && ones < 40, ones = 0;
		}
	}
	check("a sync's fifth byte: every block has it, on a known track only", whole, known ? BLOCKS : BLOCKS - 2);
	check("a sync's fifth byte: the others stay as they are", shorter, known ? 0 : 2);
	check("a sync's fifth byte: the turn stays", t ? t->count : 0, to * 8);
	arqDiskClose(opened);
}

// A .g64 made of a .nib, with a track that's nearly all sync: too long by the bytes that were counted too many, which go from the sync
static void g64HugeSync(void) {
	enum { SYNC = 7168, REST = 260, LENGTH = SYNC + REST, AT = 12 + 84 * 8, HALF = 70 };
	static uint8_t g64[AT + 2 + LENGTH];
	for (unsigned speed = 2; speed < 4; speed++) {
		memset(g64, 0, sizeof(g64));
		memcpy(g64, "GCR-1541", 8);
		g64[9] = 84, g64[10] = LENGTH & 0xFF, g64[11] = LENGTH >> 8;
		g64[12 + HALF * 4] = AT & 0xFF, g64[13 + HALF * 4] = AT >> 8;
		g64[12 + 84 * 4 + HALF * 4] = (uint8_t) speed;
		g64[AT] = LENGTH & 0xFF, g64[AT + 1] = LENGTH >> 8;
		memset(g64 + AT + 2, 0x6B, LENGTH);
		memset(g64 + AT + 2, 0x11, 80);
		memset(g64 + AT + 2 + 80, 0xFF, SYNC);
		struct ArqDisk* const opened = arqDiskOpenCommodore(g64, sizeof(g64));
		const struct ArqDiskTrack* const t = opened ? arqDiskTrack(opened, HALF, 0) : NULL;
		check("a .g64's huge sync: the turn", t ? t->count : 0, (LENGTH - (speed == 2 ? SYNC / 28 : 0)) * 8);
		check("a .g64's huge sync: what's after it", t ? t->cells[80 + SYNC - (speed == 2 ? SYNC / 28 : 0)] : 0, 0x6B);
		check("a .g64's huge sync: nothing where nothing was written", t ? t->cells[40] : 1, speed == 2 ? 0 : 0x11);
		arqDiskClose(opened);
	}
}

int main(void) {
	sectorImage(80, 2, 9);
	sectorImage(80, 1, 9);
	sectorImage(80, 2, 8);
	sectorImage(82, 2, 10);
	twoSides();
	packed();
	shortImage();
	unreadSectors();
	filledImage();
	amigaImage();
	cpcDisk();
	manySectors();
	speedlock();
	oldSizes();
	longSectors();
	nestedSectors();
	sectorsInside();
	longTurn(true, false);
	longTurn(false, true);
	longTurn(false, false);
	bothDensities(false);
	bothDensities(true);
	ipfDisk();
	writes();
	pieces();
	nibs();
	nibShortSync();
	nibLongTurn();
	nibPatch();
	nibJoin();
	nibGoodFillers();
	nibHeaders();
	nibOwnHeader();
	nibFillers();
	nibLostTrack();
	nibMisreadTrack();
	nibLostCell();
	nibCutOffTrack();
	nibCutKeyTrack();
	nibBeganAgain();
	nibHugeSync();
	nibOwnMarks();
	nibBlankInside();
	nibMissed();
	nibStart();
	nibFirstSector();
	nibFifth(false);
	nibFifth(true);
	g64HugeSync();
	nibNoisyGap();
	nibMidSector();
	nibAlike();
	nibFirstByte();
	nibSyncLength();
	nibHeaderSync();
	nibTurnInCells();
	nibTurnPastFiller();
	nibLateSync();
	nibBlockTurn();
	nibLongSync();
	nibAllSync();
	nibBlanks();
	nibUnwritten();
	nibAligned();
	nibFromFirst();
	nibFillerSync();
	nibSectorEnd();
	dmkDisk();
	trdDisk();
	d88Disk();
	fdiDisk();
	mfmDisk();
	spoilt();
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
