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
	for (int marked = 0; marked < 3; marked++) {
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
			b[0x18 + 8 * 8 + 4] |= 0x20, b[0x18 + 8 * 8 + 5] |= 0x20;
			if (marked == 2) {
				memset(b + 0x100 + 512, 0xE5, 256);
				memset(b + 0x100 + 512 + 290, 0x80, 40);
			}
		}
		struct ArqDisk* const d = arqDiskOpen(image, SIZE);
		for (unsigned t = 0; t < 2; t++) {
			const struct ArqDiskTrack* const track = arqDiskTrack(d, t, 0);
			struct Found const one = find(track, 2, 512, 1), two = find(track, 2, 512, 99);
			check("a Speedlock sector differs", one.id && two.id && memcmp(one.bytes, two.bytes, 512) != 0, !t && marked);
			if (marked == 2) {
				check("but not in its runs of one byte", one.id && two.id && !memcmp(one.bytes, two.bytes, 256) && !memcmp(one.bytes + 290, two.bytes + 290, 40), 1);
			}
			check("the one before it doesn't", find(track, 1, 512, 1).dataGood && find(track, 1, 512, 99).dataGood, 1);
			struct Found const last = find(track, 9, 512, 1), again = find(track, 9, 512, 99);
			check("nor a deleted one with a wrong CRC", last.id && again.id && (!marked || !memcmp(last.bytes, again.bytes, 512)), 1);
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

// A gap filled with a byte for a game to check, which the file has only the start of: it's its whole 80 bytes on the track. Not so one
// that's the usual 4E, that ends with something else, or that starts with it.
static void gapCut(void) {
	enum { COUNT = 9, KEPT = 47, SIZE = 0x200 + COUNT * 512 + KEPT };
	for (int kind = 0; kind < 4; kind++) {
		uint8_t* const image = calloc(1, SIZE);
		memcpy(image, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
		image[0x30] = 1, image[0x31] = 1, image[0x34] = (SIZE - 0x100 + 0xFF) >> 8;
		uint8_t* const t = image + 0x100;
		memcpy(t, "Track-Info\r\n", 12);
		t[0x14] = 2, t[0x15] = COUNT, t[0x16] = 78;
		uint8_t* to = t + 0x100;
		for (int i = 0; i < COUNT; i++) {
			uint32_t const size = i ? 512 : 512 + KEPT;
			uint8_t* const e = t + 0x18 + 8 * i;
			e[2] = (uint8_t) (0x41 + i), e[3] = 2;
			e[6] = (uint8_t) size, e[7] = (uint8_t) (size >> 8);
			memset(to, 0xE5, 512);
			if (!i) {
				uint8_t whole[1 + 514] = { 0xFB };
				memset(whole + 1, 0xE5, 512);
				putCrc(whole, 513, whole, 513);
				memcpy(to + 512, whole + 513, 2);
				memset(to + 514, kind == 1 ? 0x4E : 0xF7, KEPT - 2);
				to[512 + KEPT - 1] = kind == 2 ? 0x12 : to[514];
				to[514] = kind == 3 ? 0xFE : to[514];   // (an ordinary gap, out of step)
			}
			to += size;
		}
		struct ArqDisk* const d = arqDiskOpen(image, SIZE);
		const struct ArqDiskTrack* const track = arqDiskTrack(d, 0, 0);
		uint32_t count, at = 0;
		uint8_t* const bits = readBits(track, 1, &count);
		while (at + 16 * 700 < count && !(cells(bits, at) == 0x4489 && cells(bits, at + 16) == 0x4489 && byteAt(bits, at + 48) == 0xFB)) {
			at++;
		}
		at += kind == 3 ? 16 : 0;
		unsigned same = 0;
		while (same < 200 && byteAt(bits, at + (4 + 514 + same) * 16) == (kind == 1 ? 0x4E : 0xF7)) {
			same++;
		}
		check("a gap's bytes of its own", same, kind == 0 ? 80 : kind == 1 ? KEPT - 2 : KEPT - 3);
		check("the track is still a turn long", track->count <= 100000, 1);
		int found = 0;
		for (int i = 0; i < COUNT; i++) {
			struct Found const f = find(track, (uint8_t) (0x41 + i), 512, 1);
			found += f.idGood && f.data && f.dataGood;
		}
		check("every sector after it", found, COUNT);
		free(bits);
		arqDiskClose(d);
		free(image);
	}
}

// A sector with three readings whose ends are steady, each with a byte of its own: every turn it reads as one of them from
// end to end, and not as the turn before.
static void wholeReadings(void) {
	enum { SIZE = 0x200 + 3 * 256 };
	uint8_t* const image = calloc(1, SIZE);
	memcpy(image, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
	image[0x30] = 1, image[0x31] = 1, image[0x34] = (SIZE - 0x100) >> 8;
	uint8_t* const t = image + 0x100;
	memcpy(t, "Track-Info\r\n", 12);
	t[0x14] = 1, t[0x15] = 1, t[0x16] = 78;
	uint8_t* const e = t + 0x18;
	e[2] = 0xCA, e[3] = 1, e[4] = 0x20, e[5] = 0x20, e[7] = 3;
	uint8_t* const data = t + 0x100;
	static const uint8_t ends[3] = { 0xE5, 0x10, 0x08 };
	for (int c = 0; c < 3; c++) {
		uint8_t* const one = data + c * 256;
		memset(one, ends[c], 256);
		memcpy(one, "ABCD", 4);
		for (int b = 4; b < 8; b++) {
			one[b] = (uint8_t) (b * 31 + c * 77);
		}
	}
	struct ArqDisk* const d = arqDiskOpen(image, SIZE);
	const struct ArqDiskTrack* const track = arqDiskTrack(d, 0, 0);
	struct ArqDiskAt at = { .random = 1 };
	uint8_t* const bits = calloc(1, track->count);
	int seen[3] = { 0 }, last = -1, again = 0, whole = 0;
	for (int turn = 0; turn < 60; turn++) {
		for (uint32_t n = 0, until; n < track->count; n++) {
			bits[n] = (uint8_t) arqDiskNext(track, &at, &until);
		}
		uint32_t from = 0;
		while (from + 16 * 300 < track->count && !(cells(bits, from) == 0x4489 && cells(bits, from + 16) == 0x4489 && byteAt(bits, from + 48) == 0xFB)) {
			from++;
		}
		uint8_t got[256];
		for (uint32_t b = 0; b < 256; b++) {
			got[b] = byteAt(bits, from + (4 + b) * 16);
		}
		int which = -1;
		for (int c = 0; c < 3; c++) {
			which = memcmp(got, data + c * 256, 256) ? which : c;
		}
		whole += which >= 0;
		again += which == last;
		seen[which < 0 ? 0 : which]++;
		last = which;
	}
	check("each turn is one of the readings", whole, 60);
	check("and not the one before", again, 0);
	check("all three are met", seen[0] > 5 && seen[1] > 5 && seen[2] > 5, 1);
	free(bits);
	arqDiskClose(d);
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

int main(void) {
	sectorImage(80, 2, 9);
	sectorImage(80, 1, 9);
	sectorImage(80, 2, 8);
	sectorImage(82, 2, 10);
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
	gapCut();
	wholeReadings();
	sectorsInside();
	longTurn(true, false);
	longTurn(false, true);
	longTurn(false, false);
	bothDensities(false);
	bothDensities(true);
	ipfDisk();
	writes();
	dmkDisk();
	trdDisk();
	d88Disk();
	fdiDisk();
	mfmDisk();
	spoilt();
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
