/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The uPD765 driven as a CPU drives it, on disks made here: reads, writes and formats, and what it says of a disk's
// faults.

#include "upd765.h"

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

// An extended CPC disk of two tracks: nine sectors of 512, their data the sector's number and the byte's place
enum { TRACK = 0x100 + 9 * 512 };
static uint8_t image[0x100 + 2 * TRACK];

static uint8_t content(unsigned track, unsigned sector, unsigned i) {
	return (uint8_t) (i ^ i >> 8 ^ sector * 17 ^ track * 85);
}

static void build(void) {
	memset(image, 0, sizeof(image));
	memcpy(image, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
	image[0x30] = 2;
	image[0x31] = 1;
	for (unsigned t = 0; t < 2; t++) {
		image[0x34 + t] = TRACK >> 8;
		uint8_t* const h = image + 0x100 + t * TRACK;
		memcpy(h, "Track-Info\r\n", 12);
		h[0x10] = (uint8_t) t, h[0x14] = 2, h[0x15] = 9, h[0x16] = 0x4E, h[0x17] = 0xE5;
		for (unsigned s = 0; s < 9; s++) {
			uint8_t* const i = h + 0x18 + 8 * s;
			i[0] = (uint8_t) t, i[2] = (uint8_t) (0xC1 + s), i[3] = 2, i[7] = 2;
			for (unsigned b = 0; b < 512; b++) {
				h[0x100 + s * 512 + b] = content(t, s, b);
			}
		}
	}
}

static struct Upd765 f;
static struct Upd765Drives d = { .heads = { 1, 0 }, .cylinders = 42, .clock = 4000000 };
static uint8_t result[8], got[20000];
static unsigned results, count;
static const uint8_t* give;   // what the CPU writes
static unsigned stop;         // terminal count comes with its nth byte written (0 for never)
static unsigned slow;         // it stops answering after so many bytes (0 for never)

// Whatever it's doing, a state of it loads as it was saved
static unsigned spoilt;

static void reload(void) {
	struct Upd765 const saved = f;
	upd765Loaded(&f, &d);
	spoilt += memcmp(&saved, &f, sizeof(f)) != 0;
	f = saved;
}

static uint8_t wait(void) {
	uint8_t s = 0;
	for (int i = 0; i < 400000; i++) {
		reload();
		s = upd765Status(&f);
		if (s & 0x80) {
			return s;
		}
		upd765Run(&f, &d, 4000);
	}
	return s;
}

static void command(unsigned n, const uint8_t* bytes) {
	for (unsigned i = 0; i < n; i++) {
		check("takes a command", wait() & 0xC0, 0x80);
		upd765Write(&f, &d, bytes[i]);
	}
	count = results = 0;
	for (;;) {
		uint8_t const s = wait();
		if (!(s & 0x80)) {
			printf("nothing comes\n");
			failures++;
			return;
		}
		if (s & 0x20) {
			if (slow && count == slow) {
				upd765Run(&f, &d, 100000);
				slow = 0;
				continue;
			}
			if (s & 0x40) {
				got[count++ % sizeof(got)] = upd765Read(&f);
			} else {
				upd765Write(&f, &d, give[count++]);
				if (count == stop) {
					upd765Tc(&f);
				}
			}
		} else if (s & 0x40) {
			result[results++ & 7] = upd765Read(&f);
		} else {
			return;
		}
	}
}
#define COMMAND(...) do { \
	static const uint8_t bytes[] = { __VA_ARGS__ }; \
	command(sizeof(bytes), bytes); \
} while (0)

static void results7(const char* what, unsigned st0, unsigned st1, unsigned st2, unsigned r) {
	char name[80];
	check(what, results, 7);
	snprintf(name, sizeof(name), "%s: ST0", what), check(name, result[0], st0);
	snprintf(name, sizeof(name), "%s: ST1", what), check(name, result[1], st1);
	snprintf(name, sizeof(name), "%s: ST2", what), check(name, result[2], st2);
	snprintf(name, sizeof(name), "%s: R", what), check(name, result[5], r);
}

static bool sector(unsigned from, unsigned track, unsigned number) {
	for (unsigned i = 0; i < 512; i++) {
		if (got[from + i] != content(track, number, i)) {
			return false;
		}
	}
	return true;
}

static void open(void) {
	arqDiskClose(d.disk[0]);
	d.disk[0] = arqDiskOpen(image, sizeof(image));
	check("the disk opens", d.disk[0] != NULL, 1);
	memset(&f, 0, sizeof(f));
	upd765Reset(&f);
	upd765Motor(&f, true);
	for (int i = 0; i < 500; i++) {
		upd765Run(&f, &d, 1000000);
	}
	COMMAND(0x08);
	check("the drive became ready", result[0], 0xC0);
	COMMAND(0x08);
	check("no interrupt", result[0], 0x80);
	COMMAND(0x03, 0xC1, 0x03);
}

// A .d88 of a protected track, five sectors of 2 KB, and an 80-track drive's image of a 40-track disk
static void others(void) {
	enum { TABLE = 0x2B0, SIZE = 0x800, TRACK = 5 * (16 + SIZE), ALL = TABLE + 2 * TRACK };
	static uint8_t image[ALL];
	image[0x1C] = (uint8_t) ALL, image[0x1D] = (uint8_t) (ALL >> 8), image[0x1E] = ALL >> 16;
	for (unsigned c = 0; c < 2; c++) {
		uint32_t const at = TABLE + c * TRACK;
		for (unsigned i = 0; i < 4; i++) {
			image[0x20 + c * 16 + i] = (uint8_t) (at >> (8 * i));   // (cylinders 0 and 2)
		}
		for (unsigned i = 0; i < 5; i++) {
			uint8_t* const s = image + at + i * (16 + SIZE);
			s[0] = (uint8_t) c, s[2] = (uint8_t) (i + 1), s[3] = 4, s[4] = 5, s[15] = SIZE >> 8;
			memset(s + 16, (int) (c * 16 + i), SIZE);
		}
	}
	struct ArqDisk* const was = d.disk[0], * const disk = arqDiskOpen(image, sizeof(image));
	check("opens", disk != NULL, 1);
	d.disk[0] = disk;
	d.apart[0] = 2;
	upd765Changed(&f, &d);
	COMMAND(0x07, 0);
	COMMAND(0x08);
	COMMAND(0x0F, 0, 1);
	for (int i = 0; i < 40; i++) {
		upd765Run(&f, &d, 1000000);
	}
	COMMAND(0x08);
	COMMAND(0x4A, 0);
	results7("two cylinders to a step", 0, 0, 0, result[5]);
	check("the image's cylinder 2", result[3], 1);
	static const uint8_t read[] = { 0x46, 0, 1, 0, 3, 4, 3, 0x2A, 0xFF };
	for (unsigned i = 0; i < sizeof(read); i++) {
		wait();
		upd765Write(&f, &d, read[i]);
	}
	uint32_t taken = 0;
	unsigned bytes = 0, right = 0;
	while (bytes < SIZE && taken < 2000000000) {
		if ((upd765Status(&f) & 0xE0) == 0xE0) {
			right += upd765Read(&f) == 0x12;
			taken = bytes++ ? taken : 0;
		}
		upd765Run(&f, &d, 4000);
		taken += 4000;
	}
	check("a long track's bytes", right, SIZE);
	check("at their own pace", taken / SIZE >= 30000 && taken / SIZE <= 34000, 1);
	upd765Tc(&f);
	wait();
	while (upd765Status(&f) & 0x40) {
		upd765Read(&f);
	}
	// Both sides' sectors asked for, and stopped at the end of the first: only the ID it tells is the other side's
	static const uint8_t both[] = { 0xC6, 0, 1, 0, 5, 4, 5, 0x2A, 0xFF };
	for (unsigned i = 0; i < sizeof(both); i++) {
		wait();
		upd765Write(&f, &d, both[i]);
	}
	for (bytes = 0; bytes < SIZE && (wait() & 0x20); bytes++) {
		upd765Read(&f);
	}
	upd765Tc(&f);
	uint8_t told[7] = { 0 };
	for (unsigned i = 0; i < 7 && (wait() & 0x40); i++) {
		told[i] = upd765Read(&f);
	}
	check("both sides, stopped at the first: ST0", told[0], 0);
	check("both sides, stopped at the first: H and R", told[4] << 8 | told[5], 0x101);
	d.disk[0] = was;
	d.apart[0] = 0;
	upd765Changed(&f, &d);
	arqDiskClose(disk);
}

// A high-density .d88 of 2 cylinders, 26 sectors of 256 bytes a track: read, written and formatted, neither density at the other's rate,
// and an ordinary disk in a drive of 80 tracks
static void highDensity(void) {
	enum { FIRST = 0x2B0, SECTORS = 26, SIDE = SECTORS * 272, SIZE = FIRST + 4 * SIDE };
	static uint8_t file[SIZE];
	file[0x1B] = 0x20;
	for (unsigned b = 0; b < 4; b++) {
		file[0x1C + b] = (uint8_t) (SIZE >> 8 * b);
		for (unsigned n = 0; n < 4; n++) {
			file[0x20 + n * 4 + b] = (uint8_t) ((FIRST + n * SIDE) >> 8 * b);
		}
	}
	for (unsigned n = 0; n < 4 * SECTORS; n++) {
		uint8_t const header[16] = { (uint8_t) (n / SECTORS / 2), n / SECTORS & 1, (uint8_t) (n % SECTORS + 1), 1, SECTORS, [15] = 1 };
		memcpy(file + FIRST + n * 272, header, 16);
		for (unsigned b = 0; b < 256; b++) {
			file[FIRST + n * 272 + 16 + b] = (uint8_t) (b * 7 ^ n * 29);
		}
	}
	open();
	COMMAND(0x03, 0xDF, 0x03);
	upd765Density(&f, true);
	COMMAND(0x4A, 0);
	check("an ordinary disk at high density", result[0] & 0xC0, 0x40);
	upd765Density(&f, false);
	d.between[0] = 2;
	f.drives[0].cylinder = 2;
	COMMAND(0x4A, 0);
	check("its cylinder 1 under an 80-track drive's 2", result[3], 1);
	f.drives[0].cylinder = 0;
	d.between[0] = 0;
	arqDiskClose(d.disk[0]);
	d.disk[0] = arqDiskOpenHigh(file, SIZE);
	check("a high-density disk", d.disk[0] != NULL, 1);
	d.heads[0] = 2;
	upd765Changed(&f, &d);
	COMMAND(0x4A, 0);
	check("it, at double density", result[0] & 0xC0, 0x40);
	upd765Density(&f, true);
	for (unsigned s = 0; s < 4; s++) {
		static uint8_t read[9] = { 0x46, 0, 0, 0, 1, 1, SECTORS, 14, 0xFF };
		read[1] = (uint8_t) (s << 2 & 4), read[2] = (uint8_t) (s >> 1), read[3] = s & 1;
		f.drives[0].cylinder = f.drives[0].present = (uint8_t) (s >> 1);
		upd765Changed(&f, &d);
		command(9, read);
		check("a track of it", count, SECTORS * 256);
		unsigned wrong = 0;
		for (unsigned b = 0; b < SECTORS * 256; b++) {
			wrong += got[b] != file[FIRST + (s * SECTORS + b / 256) * 272 + 16 + b % 256];
		}
		check("wrong bytes of it", wrong, 0);
	}
	static uint8_t mine[256 + SECTORS * 4];
	for (unsigned b = 0; b < 256; b++) {
		mine[b] = (uint8_t) (b * 13 + 5);
	}
	give = mine;
	COMMAND(0x45, 4, 1, 1, 5, 1, 5, 14, 0xFF);
	check("a sector written", count, 256);
	COMMAND(0x46, 4, 1, 1, 4, 1, 6, 14, 0xFF);
	check("read back", !memcmp(got + 256, mine, 256) && got[0] == file[FIRST + (3 * SECTORS + 3) * 272 + 16] && got[512] == file[FIRST + (3 * SECTORS + 5) * 272 + 16], 1);
	// Both sides asked for, and stopped at the second's last sector: the next is on the next cylinder's first side. One side: on the same
	stop = 256;
	COMMAND(0xC5, 4, 1, 1, 5, 1, 5, 14, 0xFF);
	check("both sides, stopped at the second: ST0", result[0], 4);
	check("both sides, stopped at the second: C, H and R", result[3] << 16 | result[4] << 8 | result[5], 0x20001);
	COMMAND(0x45, 4, 1, 1, 5, 1, 5, 14, 0xFF);
	check("one side, stopped at its last: C, H and R", result[3] << 16 | result[4] << 8 | result[5], 0x20101);
	stop = 0;
	for (unsigned n = 0; n < SECTORS; n++) {
		mine[n * 4] = 1, mine[n * 4 + 1] = 0, mine[n * 4 + 2] = (uint8_t) (n + 1), mine[n * 4 + 3] = 1;
	}
	COMMAND(0x4D, 0, 1, SECTORS, 54, 0x40);
	check("a track formatted", count, SECTORS * 4);
	COMMAND(0x46, 0, 1, 0, 1, 1, SECTORS, 14, 0xFF);
	check("and read", count == SECTORS * 256 && got[0] == 0x40 && got[SECTORS * 256 - 1] == 0x40, 1);
	upd765Density(&f, false);
	arqDiskClose(d.disk[0]);
	// A new one, with places for its tracks and nothing there: nothing's found until it's formatted
	file[0x1B] = 0;
	memset(file + FIRST, 0, SIZE - FIRST);
	d.disk[0] = arqDiskOpen(file, SIZE);
	check("a new disk", d.disk[0] != NULL && arqDiskCylinders(d.disk[0]) == 2, 1);
	upd765Changed(&f, &d);
	COMMAND(0x4A, 0);
	check("nothing on it", result[0] & 0xC0, 0x40);
	COMMAND(0x4D, 0, 1, 16, 54, 0x40);
	COMMAND(0x46, 0, 1, 0, 1, 1, 16, 14, 0xFF);
	check("formatted, and read", count == 16 * 256 && got[0] == 0x40 && got[16 * 256 - 1] == 0x40, 1);
	d.heads[0] = 1;
	arqDiskClose(d.disk[0]);
	d.disk[0] = NULL;
}

// Single density on a .d88's first track, 26 sectors of 128 bytes with its fourth a deleted one, at either rate: read, written and formatted
static void singleDensity(bool high) {
	enum { FIRST = 0x2B0, SECTORS = 26, SIDE = SECTORS * 144, SIZE = FIRST + SIDE };
	static uint8_t file[SIZE];
	unsigned const sectors = high ? SECTORS : 16;
	file[0x1B] = high ? 0x20 : 0;
	for (unsigned b = 0; b < 4; b++) {
		file[0x1C + b] = (uint8_t) (SIZE >> 8 * b);
		file[0x20 + b] = (uint8_t) (FIRST >> 8 * b);
	}
	for (unsigned n = 0; n < sectors; n++) {
		uint8_t const header[16] = { 0, 0, (uint8_t) (n + 1), 0, (uint8_t) sectors, 0, 0x40, n == 3 ? 0x10 : 0, [14] = 128 };
		memcpy(file + FIRST + n * 144, header, 16);
		for (unsigned b = 0; b < 128; b++) {
			file[FIRST + n * 144 + 16 + b] = (uint8_t) (b * 5 ^ n * 31);
		}
	}
	open();
	COMMAND(0x03, 0xDF, 0x03);
	COMMAND(0x0A, 0);
	check("double density isn't read as single", result[0] & 0xC0, 0x40);
	arqDiskClose(d.disk[0]);
	d.disk[0] = arqDiskOpenHigh(file, SIZE);
	check("a disk with single density", d.disk[0] != NULL, 1);
	upd765Density(&f, high);
	upd765Changed(&f, &d);
	COMMAND(0x4A, 0);
	check("single density isn't read as double", result[0] & 0xC0, 0x40);
	COMMAND(0x0A, 0);
	check("its ID", (result[0] & 0xC0) == 0 && result[3] == 0 && result[6] == 0 && result[5] >= 1 && result[5] <= sectors, 1);
	static uint8_t read[9] = { 0x26, 0, 0, 0, 1, 0, 0, 7, 0x80 };
	read[0] = 0x26, read[6] = (uint8_t) sectors;
	command(9, read);
	check("a track of it but its deleted sector", count, (sectors - 1) * 128);
	unsigned wrong = 0;
	for (unsigned b = 0; b < count; b++) {
		unsigned const n = b / 128 + (b / 128 >= 3);
		wrong += got[b] != file[FIRST + n * 144 + 16 + b % 128];
	}
	check("wrong bytes of it", wrong, 0);
	COMMAND(0x0C, 0, 0, 0, 4, 0, 4, 7, 0x80);
	check("the deleted one", count == 128 && !(result[2] & 0x40) && !memcmp(got, file + FIRST + 3 * 144 + 16, 128), 1);
	static uint8_t mine[SECTORS * 4 + 128];
	for (unsigned b = 0; b < 128; b++) {
		mine[b] = (uint8_t) (b * 11 + 3);
	}
	give = mine;
	COMMAND(0x05, 0, 0, 0, 6, 0, 6, 7, 0x80);
	check("a sector written", count, 128);
	COMMAND(0x06, 0, 0, 0, 5, 0, 7, 7, 0x80);
	check("read back", count == 384 && !memcmp(got + 128, mine, 128) && !memcmp(got, file + FIRST + 4 * 144 + 16, 128) &&
		!memcmp(got + 256, file + FIRST + 6 * 144 + 16, 128), 1);
	for (unsigned n = 0; n < sectors; n++) {
		mine[n * 4] = mine[n * 4 + 1] = mine[n * 4 + 3] = 0, mine[n * 4 + 2] = (uint8_t) (n + 1);
	}
	static uint8_t format[6] = { 0x0D, 0, 0, 0, 27, 0xE5 };
	format[3] = (uint8_t) sectors;
	command(6, format);
	check("formatted", count, sectors * 4);
	read[0] = 0x06;
	command(9, read);
	check("and read", count == sectors * 128 && got[0] == 0xE5 && got[count - 1] == 0xE5, 1);
	upd765Density(&f, false);
	arqDiskClose(d.disk[0]);
	d.disk[0] = NULL;
}

// A sector is written in pieces, and each goes on where the one before ended, on a track whose cells aren't quite as long as the
// chip's: a 1.2 MB disk of 8 sectors of 1024 a side, every run of sectors written on a track that wasn't before, and read again
static void highPieces(void) {
	enum { TRACKS = 72, SECTORS = 8, SIZE = 1024, EACH = SECTORS * (16 + SIZE), FIRST = 0x2b0, WHOLE = FIRST + TRACKS * EACH };
	static uint8_t high[WHOLE], data[SECTORS * SIZE];
	memset(high, 0, sizeof(high));
	high[0x1b] = 0x20;
	for (unsigned n = 0; n < 4; n++) {
		high[0x1c + n] = (uint8_t) (WHOLE >> 8 * n);
	}
	for (unsigned t = 0; t < TRACKS; t++) {
		uint32_t const at = FIRST + t * EACH;
		for (unsigned n = 0; n < 4; n++) {
			high[0x20 + 4 * t + n] = (uint8_t) (at >> 8 * n);
		}
		for (unsigned n = 0; n < SECTORS; n++) {
			uint8_t* const h = high + at + n * (16 + SIZE);
			h[0] = (uint8_t) (t / 2), h[1] = t & 1, h[2] = (uint8_t) (n + 1), h[3] = 3, h[4] = SECTORS, h[0x0f] = SIZE >> 8;
		}
	}
	for (unsigned i = 0; i < sizeof(data); i++) {
		data[i] = (uint8_t) (i * 37 ^ i >> 7);
	}
	struct Upd765Drives const was = d;
	d = (struct Upd765Drives) { .heads = { 2, 0 }, .cylinders = 77, .clock = 4000000, .disk = { arqDiskOpenHigh(high, sizeof(high)) } };
	check("the 1.2 MB disk opens", d.disk[0] != NULL, 1);
	upd765Reset(&f);
	upd765Density(&f, true);
	upd765Motor(&f, true);
	upd765Run(&f, &d, 0);
	for (unsigned n = 0; n < 200; n++) {
		upd765Run(&f, &d, 5000000);
	}
	unsigned track = 0, wrong = 0;
	for (unsigned from = 0; from < SECTORS; from++) {
		for (unsigned many = 1; many <= SECTORS - from; many++, track++) {
			uint8_t const seek[] = { 0x0f, 0, (uint8_t) (track / 2) }, sense[] = { 8 };
			command(3, seek);
			for (unsigned n = 0; n < 100000 && !upd765Interrupt(&f); n++) {
				upd765Run(&f, &d, 8000);
			}
			command(1, sense);
			uint8_t bytes[] = { 0x45, (uint8_t) (track % 2 * 4), (uint8_t) (track / 2), track & 1, (uint8_t) (from + 1), 3, SECTORS, 0x35, 0xff };
			give = data;
			stop = many * SIZE;
			command(9, bytes);
			wrong += (result[0] & 0xc0) != 0;
			stop = 0;
			bytes[0] = 0x46;
			for (unsigned n = 0; n < many; n++) {
				bytes[4] = bytes[6] = (uint8_t) (from + n + 1);
				command(9, bytes);
				wrong += count != SIZE || (result[2] & 0x20) || memcmp(got, data + n * SIZE, SIZE) != 0;
			}
		}
	}
	check("sectors of a 1.2 MB disk that aren't as they were written", wrong, 0);
	arqDiskClose(d.disk[0]);
	d = was;
	upd765Density(&f, false);
	upd765Reset(&f);
}

int main(void) {
	build();
	open();
	COMMAND(0x04, 0);
	check("ST3 at track 0", result[0], 0x30);
	COMMAND(0x04, 2);
	check("ST3 of drive 2, which is drive 0", result[0], 0x32);
	d.four = true;
	COMMAND(0x04, 2);
	check("ST3 of a drive 2 that isn't there", result[0], 0x02);
	COMMAND(0x07, 2);
	COMMAND(0x08);
	check("recalibrating it", result[0], 0x6A);
	COMMAND(0x46, 2, 0, 0, 0xC1, 2, 0xC1, 0x2A, 0xFF);
	check("reading from it", result[0], 0x4A);
	COMMAND(0x04, 0);
	check("drive 0 is as it was", result[0], 0x30);
	// All four at once: each has its own answer
	COMMAND(0x07, 0);
	COMMAND(0x07, 1);
	COMMAND(0x07, 2);
	COMMAND(0x07, 3);
	check("four seek", upd765Status(&f) & 15, 15);
	for (unsigned n = 0; n < 4; n++) {
		static uint8_t const answers[4] = { 0x20, 0x69, 0x6A, 0x6B };
		COMMAND(0x08);
		check("one of four", result[0], answers[n]);
	}
	check("none seeks", upd765Status(&f) & 15, 0);
	d.four = false;
	COMMAND(0x07, 0);
	COMMAND(0x08);
	check("recalibrated", result[0] << 8 | result[1], 0x2000);
	COMMAND(0x46, 0, 0, 0, 0xC1, 2, 0xC1, 0x2A, 0xFF);
	results7("a sector", 0x40, 0x80, 0, 0xC1);
	check("its size", count, 512);
	check("its bytes", sector(0, 0, 0), 1);
	COMMAND(0x46, 0, 0, 0, 0xC1, 2, 0xC9, 0x2A, 0xFF);
	results7("nine sectors", 0x40, 0x80, 0, 0xC9);
	check("their size", count, 9 * 512);
	check("the last one's bytes", sector(8 * 512, 0, 8), 1);
	COMMAND(0x4A, 0);
	results7("an ID", 0, 0, 0, result[5]);
	check("is a sector's", result[5] >= 0xC1 && result[5] <= 0xC9 && result[6] == 2, 1);
	unsigned const before = result[5];
	COMMAND(0x4A, 0);
	check("the next ID", result[5], before == 0xC9 ? 0xC1 : before + 1);

	// The motor stopped and started: a drive that stops being ready is told of, unless the chip has no way to know
	for (int unpolled = 0; unpolled < 2; unpolled++) {
		d.unpolled = unpolled;
		for (int on = 0; on < 2; on++) {
			upd765Motor(&f, on);
			for (int i = 0; i < 3000; i++) {
				upd765Run(&f, &d, 1000000);
			}
			COMMAND(0x08);
			check(on ? "ready again" : "ready no more", result[0], unpolled ? 0x80 : on ? 0xC0 : 0xC8);
		}
	}
	d.unpolled = false;

	// A seek takes its time, and says when it's done
	COMMAND(0x0F, 0, 1);
	check("busy seeking", upd765Status(&f), 0x81);
	COMMAND(0x08);
	check("not there yet", result[0], 0x80);
	for (int i = 0; i < 10; i++) {
		upd765Run(&f, &d, 1000000);
	}
	COMMAND(0x08);
	check("there", result[0] << 8 | result[1], 0x2001);
	COMMAND(0x0F, 4, 1);
	COMMAND(0x08);
	check("there with the other head asked for, which it doesn't tell", result[0] << 8 | result[1], 0x2001);
	// Sent again each millisecond until it has ended, it takes no longer than sent once
	unsigned took[2];
	for (unsigned again = 0; again < 2; again++) {
		COMMAND(0x0F, 0, 5);
		for (took[again] = 0; took[again] < 200; took[again]++) {
			upd765Run(&f, &d, 1000000);
			COMMAND(0x08);
			if (result[0] == 0x20) {
				break;
			}
			if (again) {
				COMMAND(0x0F, 0, 5);
			}
		}
		check("a seek sent again and again gets there", result[1], 5);
		COMMAND(0x0F, 0, 1);
		for (int i = 0; i < 100; i++) {
			upd765Run(&f, &d, 1000000);
		}
		COMMAND(0x08);
	}
	check("in the same time", took[1] >= took[0] && took[1] <= took[0] + 1, 1);
	COMMAND(0x46, 0, 1, 0, 0xC3, 2, 0xC3, 0x2A, 0xFF);
	check("the other track's sector", sector(0, 1, 2), 1);
	COMMAND(0x46, 0, 0, 0, 0xC3, 2, 0xC3, 0x2A, 0xFF);
	results7("the wrong cylinder", 0x40, 0x04, 0x10, 0xC3);
	COMMAND(0x46, 0, 1, 0, 0x01, 2, 0x01, 0x2A, 0xFF);
	results7("no such sector", 0x40, 0x04, 0, 1);
	slow = 100;
	COMMAND(0x46, 0, 1, 0, 0xC3, 2, 0xC3, 0x2A, 0xFF);
	results7("a slow CPU", 0x40, 0x10, 0, 0xC3);
	check("its bytes still come to the sector's end", count >= 507 && count < 512, 1);
	COMMAND(0x42, 0, 1, 0, 0xC1, 2, 9, 0x2A, 0xFF);
	check("a whole track's size", count, 9 * 512);
	check("its first sector", sector(0, 1, 0), 1);
	check("its last sector", sector(8 * 512, 1, 8), 1);
	COMMAND(0x1F);
	check("no such command", result[0], 0x80);

	// Written, and read back with the sectors round it whole
	static uint8_t data[8192];
	for (unsigned i = 0; i < sizeof(data); i++) {
		data[i] = (uint8_t) (i * 7 + 3);
	}
	give = data;
	COMMAND(0x45, 0, 1, 0, 0xC4, 2, 0xC5, 0x2A, 0xFF);
	results7("two sectors written", 0x40, 0x80, 0, 0xC5);
	check("bytes taken", count, 1024);
	COMMAND(0x46, 0, 1, 0, 0xC4, 2, 0xC5, 0x2A, 0xFF);
	results7("read back", 0x40, 0x80, 0, 0xC5);
	check("as written", memcmp(got, data, 1024), 0);
	// Stopped with the last byte, which the disk hasn't come to yet: it's written, and zeros after it
	for (unsigned n = 1024; n; n = n == 1024 ? 700 : 0) {
		stop = n;
		COMMAND(0x45, 0, 1, 0, 0xC4, 2, 0xC9, 0x2A, 0xFF);
		stop = 0;
		check("a write that's stopped", results == 7 && count == n && !result[0] && !result[1], 1);
		COMMAND(0x46, 0, 1, 0, 0xC4, 2, 0xC5, 0x2A, 0xFF);
		check("its last byte", memcmp(got, data, n), 0);
		check("and zeros", n == 1024 || (!got[n] && !got[1023]), 1);
	}
	COMMAND(0x45, 0, 1, 0, 0xC4, 2, 0xC5, 0x2A, 0xFF);
	COMMAND(0x46, 0, 1, 0, 0xC1, 2, 0xC9, 0x2A, 0xFF);
	results7("the track still reads", 0x40, 0x80, 0, 0xC9);
	check("the one before", sector(2 * 512, 1, 2), 1);
	check("the one after", sector(5 * 512, 1, 5), 1);
	COMMAND(0x51, 0, 1, 0, 0xC4, 2, 0xC4, 0x2A, 1);
	results7("a scan that's equal", 0, 0, 0x08, 0xC4);
	give = data + 1;
	COMMAND(0x51, 0, 1, 0, 0xC4, 2, 0xC4, 0x2A, 1);
	results7("a scan that isn't", 0, 0, 0x04, 0xC4);
	// And without the waits between
	d.quick = true;
	COMMAND(0x0F, 0, 0);
	for (int i = 0; i < 3; i++) {
		upd765Run(&f, &d, 1000000);
	}
	COMMAND(0x08);
	check("there sooner", result[0] << 8 | result[1], 0x2000);
	COMMAND(0x46, 0, 0, 0, 0xC1, 2, 0xC9, 0x2A, 0xFF);
	results7("nine sectors, quick", 0x40, 0x80, 0, 0xC9);
	check("the first's bytes", sector(0, 0, 0), 1);
	check("the last's bytes", sector(8 * 512, 0, 8), 1);
	COMMAND(0x0F, 0, 1);
	for (int i = 0; i < 3; i++) {
		upd765Run(&f, &d, 1000000);
	}
	COMMAND(0x08);
	give = data;
	COMMAND(0x45, 0, 1, 0, 0xC4, 2, 0xC5, 0x2A, 0xFF);
	results7("two sectors written, quick", 0x40, 0x80, 0, 0xC5);
	COMMAND(0x46, 0, 1, 0, 0xC3, 2, 0xC5, 0x2A, 0xFF);
	results7("read back, quick", 0x40, 0x80, 0, 0xC5);
	check("as written, quick", memcmp(got + 512, data, 1024), 0);
	d.quick = false;
	give = data;
	COMMAND(0x49, 0, 1, 0, 0xC7, 2, 0xC7, 0x2A, 0xFF);
	COMMAND(0x46, 0, 1, 0, 0xC7, 2, 0xC7, 0x2A, 0xFF);
	results7("deleted data", 0x40, 0x80, 0x40, 0xC7);
	check("is read all the same", memcmp(got, data, 512), 0);
	COMMAND(0x4C, 0, 1, 0, 0xC7, 2, 0xC7, 0x2A, 0xFF);
	results7("deleted data asked for", 0x40, 0x80, 0, 0xC7);
	COMMAND(0x66, 0, 1, 0, 0xC6, 2, 0xC8, 0x2A, 0xFF);
	check("deleted data passed over", count, 1024);
	d.protect[0] = true;
	COMMAND(0x45, 0, 1, 0, 0xC4, 2, 0xC4, 0x2A, 0xFF);
	results7("a protected disk", 0x40, 0x02, 0, 0xC4);
	d.protect[0] = false;

	// Formatted with other sectors; a state taken midway goes on the same
	static const uint8_t ids[] = { 1, 0, 3, 3, 1, 0, 1, 3, 1, 0, 2, 3 };
	give = ids;
	COMMAND(0x4D, 0, 3, 3, 0x20, 0x77);
	check("formatted", results << 16 | result[0] << 8 | result[1], 0x70000);
	give = data;
	COMMAND(0x45, 0, 1, 0, 1, 3, 1, 0x20, 0xFF);
	COMMAND(0x46, 0, 1, 0, 1, 3, 3, 0x20, 0xFF);
	results7("the new sectors", 0x40, 0x80, 0, 3);
	check("their size", count, 3072);
	check("the one written", memcmp(got, data, 1024), 0);
	check("one that wasn't", got[1024] == 0x77 && got[3071] == 0x77, 1);
	COMMAND(0x46, 0, 1, 0, 0xC1, 2, 0xC1, 0x2A, 0xFF);
	check("the old ones are gone", result[1], 4);

	// A disk's faults, from its image: C2 has bad data, C3 a bad ID, C4 no data
	uint8_t* const info = image + 0x100 + 0x18;
	info[8 * 1 + 4] = 0x20, info[8 * 1 + 5] = 0x20;
	info[8 * 2 + 4] = 0x20;
	info[8 * 3 + 4] = 0x01, info[8 * 3 + 5] = 0x01;
	open();
	COMMAND(0x46, 0, 0, 0, 0xC2, 2, 0xC2, 0x2A, 0xFF);
	results7("bad data", 0x40, 0x20, 0x20, 0xC2);
	check("is given", count, 512);
	COMMAND(0x46, 0, 0, 0, 0xC3, 2, 0xC3, 0x2A, 0xFF);
	results7("a bad ID", 0x40, 0x20, 0, 0xC3);
	COMMAND(0x46, 0, 0, 0, 0xC4, 2, 0xC4, 0x2A, 0xFF);
	results7("no data", 0x40, 0x01, 0x01, 0xC4);
	COMMAND(0x0F, 0, 20);
	for (int i = 0; i < 300; i++) {
		upd765Run(&f, &d, 1000000);
	}
	COMMAND(0x08);
	COMMAND(0x4A, 0);
	check("an unformatted track", result[0] << 8 | result[1], 0x4001);
	check("its cylinder is the seek's", result[3], 20);

	// The motor off for a moment, and for longer
	upd765Motor(&f, false);
	upd765Run(&f, &d, 50000000);
	upd765Motor(&f, true);
	COMMAND(0x04, 0);
	check("still ready", result[0] & 0x20, 0x20);
	upd765Motor(&f, false);
	for (int i = 0; i < 5; i++) {
		upd765Run(&f, &d, 90000000);
	}
	COMMAND(0x04, 0);
	check("no longer", result[0] & 0x20, 0);
	// A seek it can't do leaves READ ID with the cylinder last told, not the one asked for
	uint8_t const lastId = result[3];
	COMMAND(0x0F, 0, 33);
	COMMAND(0x03, 0xD1, 0x02);
	COMMAND(0x08);
	check("a seek without the drive", result[0], 0x68);
	COMMAND(0x4A, 0);
	check("an ID without the drive", result[0], 0x48);
	check("the last cylinder told", result[3], lastId);

	// However the time is cut up, and from a state, the same
	uint8_t first[512];
	open();
	static const uint8_t read[] = { 0x46, 0, 0, 0, 0xC8, 2, 0xC8, 0x2A, 0xFF };
	for (int pass = 0; pass < 2; pass++) {
		struct Upd765 const saved = f;
		unsigned n = 0, turn = 0;
		for (unsigned i = 0; i < sizeof(read); i++) {
			upd765Write(&f, &d, read[i]);
		}
		while (n < 512 && turn < 4000000) {
			upd765Run(&f, &d, 1 + (pass ? turn % 13000 : 700));
			turn++;
			if (upd765Status(&f) == 0xF0) {
				uint8_t const byte = upd765Read(&f);
				check("the same byte", pass ? first[n] : 0, pass ? byte : 0);
				first[n++] = byte;
			}
		}
		check("all of it", n, 512);
		f = saved;
		upd765Loaded(&f, &d);
	}

	open();
	others();

	// A read's execution shows in the status a little after the command, and well before the first byte
	open();
	static const uint8_t readOne[] = { 0x46, 0, 0, 0, 0xC1, 2, 0xC1, 0x2A, 0xFF };
	for (unsigned i = 0; i < sizeof(readOne); i++) {
		wait();
		upd765Write(&f, &d, readOne[i]);
	}
	upd765Run(&f, &d, 52000);
	check("not at once", upd765Status(&f), 0x50);
	upd765Run(&f, &d, 48000);
	check("but before the first byte", upd765Status(&f), 0x70);
	uint8_t const wanted = wait();
	upd765Read(&f);
	check("the first byte, and between it and the next", wanted << 8 | upd765Status(&f), 0xF070);

	// A machine with READY wired on: an empty drive still seeks, and what reads it waits until it has a disk
	open();
	d.wired = true;
	d.heads[1] = 2;
	d.disk[1] = NULL;
	COMMAND(0x03, 0xD1, 0x02);
	COMMAND(0x07, 1);
	for (unsigned i = 0; i < 100; i++) {
		upd765Run(&f, &d, 1000000);
	}
	COMMAND(0x08);
	check("an empty drive wired ready seeks", result[0], 0x21);
	COMMAND(0x04, 1);
	check("and is ready, with no disk that has two sides", result[0] & 0x28, 0x20);
	static const uint8_t emptyId[] = { 0x4A, 1 };
	for (unsigned i = 0; i < sizeof(emptyId); i++) {
		upd765Write(&f, &d, emptyId[i]);
	}
	for (unsigned i = 0; i < 20; i++) {
		upd765Run(&f, &d, ARQ_DISK_TURN / 2);
	}
	check("an ID from it is waited for", upd765Status(&f) & 0xD0, 0x50);
	d.disk[1] = arqDiskOpen(image, sizeof(image));
	upd765Changed(&f, &d);
	for (unsigned i = 0; i < 4; i++) {
		upd765Run(&f, &d, ARQ_DISK_TURN / 2);
	}
	check("until there's a disk", upd765Status(&f) & 0xD0, 0xD0);
	arqDiskClose(d.disk[1]);
	d.disk[1] = NULL;
	d.wired = false;
	arqDiskClose(d.disk[0]);
	d.disk[0] = NULL;
	// A spoilt state, its head far behind the disk: what ends there takes no time, and the other drive's seek goes on
	// at its own pace
	open();
	d.heads[1] = 1;
	d.disk[1] = arqDiskOpen(image, sizeof(image));
	COMMAND(0x03, 0xD1, 0x02);
	static const uint8_t seekAndId[] = { 0x0F, 1, 40, 0x4A, 0 };
	for (unsigned i = 0; i < sizeof(seekAndId); i++) {
		upd765Write(&f, &d, seekAndId[i]);
	}
	while (f.wait || f.at.cell == UINT32_MAX) {
		upd765Run(&f, &d, 1000);
	}
	unsigned const steps = f.drives[1].steps;
	f.at.cell = f.at.zone = 0;
	f.angle = ARQ_DISK_TURN - 1000000;
	upd765Loaded(&f, &d);
	upd765Run(&f, &d, 100000);
	check("the ID is found", upd765Status(&f) & 0xD0, 0xD0);
	check("still seeking", steps && steps - f.drives[1].steps <= 1, 1);
	arqDiskClose(d.disk[1]);
	arqDiskClose(d.disk[0]);
	d.disk[0] = d.disk[1] = NULL;
	highDensity();
	singleDensity(false);
	singleDensity(true);
	check("states loaded otherwise than saved", spoilt, 0);
	highPieces();
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
