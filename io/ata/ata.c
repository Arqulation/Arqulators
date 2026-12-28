/* Copyright (c) smf
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/machine/atahle.cpp, atahle.h, atastorage.cpp, atastorage.h (BSD-3-Clause). */

#include "ata.h"

#include <libchdr/chd.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ERR = 0x01, INDEX = 0x02, DRQ = 0x08, SEEN = 0x10, READY = 0x40, BUSY = 0x80 };  // the status
enum { ABORTED = 0x04, NOT_FOUND = 0x10, PASSED = 0x01 };                              // the error
enum { BY_NUMBER = 0x40, SECOND_DRIVE = 0x10, HEADS = 0x0F, SILENT = 0x02, RESET = 0x04 };
enum Doing { NOTHING, DETECTS, TESTS, HELD, COMMAND };
enum { HUNKS = 8 };                    // read ahead of the game

struct AtaDisk {
	chd_file* chd;                    // NULL with a store
	struct AtaStore store;
	uint8_t* hunks[HUNKS];
	uint32_t held[HUNKS], hunkSize, sectorsAll;
	unsigned next;
	unsigned cylinders, heads, sectors;
	uint16_t identity[256];
	int64_t second;
};

// --- The disk's file ---

void ataClose(struct AtaDisk* d) {
	if (!d) {
		return;
	}
	if (d->chd) {
		chd_close(d->chd);
	}
	for (unsigned i = 0; i < HUNKS; i++) {
		free(d->hunks[i]);
	}
	free(d);
}

static void text(uint16_t* words, const char* from, unsigned count) {
	for (unsigned i = 0; i < count; i++) {
		unsigned const first = *from ? (uint8_t) *from++ : ' ';
		words[i] = (uint16_t) (first << 8 | (*from ? (uint8_t) *from++ : ' '));
	}
}

static void identify(struct AtaDisk* d) {
	uint16_t* const w = d->identity;
	w[0] = 0x045A;
	w[1] = w[54] = (uint16_t) (d->cylinders > 0xFFFF ? 16383 : d->cylinders),  // (a bigger one says the most it can)
		 w[3] = w[55] = (uint16_t) d->heads, w[6] = w[56] = (uint16_t) d->sectors;
	text(w + 10, "00000000000000000000", 10);
	text(w + 23, "1.0", 4);
	text(w + 27, "Hard Disk", 20);
	w[22] = 4, w[47] = 0x8010, w[49] = 0x0F03, w[51] = w[52] = 2, w[53] = 3;
	w[57] = w[60] = w[100] = (uint16_t) d->sectorsAll, w[58] = w[61] = w[101] = (uint16_t) (d->sectorsAll >> 16);
	w[62] = 7, w[63] = 0x0407, w[64] = 3, w[65] = w[66] = w[68] = 0x78, w[67] = 0x014D;
}

uint16_t* ataIdentity(struct AtaDisk* d) {
	return d->identity;
}

size_t ataAbout(struct AtaDisk* d, const char tag[4], void* data, size_t size) {
	uint32_t const code = (uint32_t) (uint8_t) tag[0] << 24 | (uint32_t) (uint8_t) tag[1] << 16 | (uint32_t) (uint8_t) tag[2] << 8 | (uint8_t) tag[3];
	uint32_t length = 0;
	if (!d->chd || chd_get_metadata(d->chd, code, 0, data, (uint32_t) size, &length, NULL, NULL) != CHDERR_NONE) {
		return 0;
	}
	return length < size ? length : size;
}

struct AtaDisk* ataOpen(const char* path, int64_t second, char* problem, size_t size) {
	char shape[256] = "";
	unsigned bytes = 0;
	struct AtaDisk* const d = calloc(1, sizeof(*d));
	if (!d) {
		return NULL;
	}
	if (chd_open(path, CHD_OPEN_READ, NULL, &d->chd) != CHDERR_NONE) {
		d->chd = NULL;
		snprintf(problem, size, "Its hard disk can't be read: %s", path);
		ataClose(d);
		return NULL;
	}
	if (chd_get_metadata(d->chd, HARD_DISK_METADATA_TAG, 0, shape, sizeof(shape) - 1, NULL, NULL, NULL) != CHDERR_NONE
		|| sscanf(shape, "CYLS:%u,HEADS:%u,SECS:%u,BPS:%u", &d->cylinders, &d->heads, &d->sectors, &bytes) != 4 || bytes != ATA_SECTOR
		|| !d->cylinders || d->cylinders > 0xFFFFF || !d->heads || d->heads > 16 || !d->sectors || d->sectors > 255) {
		snprintf(problem, size, "It isn't a hard disk's image: %s", path);
		ataClose(d);
		return NULL;
	}
	d->hunkSize = chd_get_header(d->chd)->hunkbytes;
	d->sectorsAll = d->cylinders * d->heads * d->sectors;
	bool isGood = d->hunkSize >= ATA_SECTOR && d->hunkSize % ATA_SECTOR == 0;
	for (unsigned i = 0; i < HUNKS && isGood; i++) {
		d->held[i] = UINT32_MAX;
		isGood = (d->hunks[i] = malloc(d->hunkSize)) != NULL;
	}
	if (!isGood) {
		snprintf(problem, size, "Its hard disk doesn't fit into memory.");
		ataClose(d);
		return NULL;
	}
	d->second = second;
	identify(d);
	return d;
}

struct AtaDisk* ataOpenStore(const struct AtaStore* store, unsigned cylinders, unsigned heads, unsigned sectors, int64_t second) {
	if (!cylinders || cylinders > 0xFFFFF || !heads || heads > 16 || !sectors || sectors > 255) {
		return NULL;
	}
	struct AtaDisk* const d = calloc(1, sizeof(*d));
	if (d) {
		d->store = *store;
		d->cylinders = cylinders, d->heads = heads, d->sectors = sectors, d->sectorsAll = cylinders * heads * sectors;
		d->second = second;
		identify(d);
	}
	return d;
}

static bool sectorRead(struct AtaDisk* d, const struct AtaKept* k, uint32_t number, uint8_t* data) {
	if (number >= d->sectorsAll) {
		return false;
	}
	if (d->store.read) {
		return d->store.read(d->store.on, number, data);
	}
	for (uint32_t i = 0; i < k->count; i++) {
		if (k->numbers[i] == number) {
			memcpy(data, k->data[i], ATA_SECTOR);
			return true;
		}
	}
	uint32_t const each = d->hunkSize / ATA_SECTOR, hunk = number / each;
	unsigned slot = 0;
	while (slot < HUNKS && d->held[slot] != hunk) {
		slot++;
	}
	if (slot == HUNKS) {
		slot = d->next++ % HUNKS;
		d->held[slot] = UINT32_MAX;
		if (chd_read(d->chd, hunk, d->hunks[slot]) != CHDERR_NONE) {
			return false;
		}
		d->held[slot] = hunk;
	}
	memcpy(data, d->hunks[slot] + (size_t) (number % each) * ATA_SECTOR, ATA_SECTOR);
	return true;
}

static bool sectorWrite(const struct AtaDisk* d, struct AtaKept* k, uint32_t number, const uint8_t* data) {
	if (d->store.write) {
		return number < d->sectorsAll && d->store.write(d->store.on, number, data);
	}
	uint32_t i = 0;
	while (i < k->count && k->numbers[i] != number) {
		i++;
	}
	if (number >= d->sectorsAll || i == ATA_KEPT) {    // (no game here writes to so many places)
		return false;
	}
	k->numbers[i] = number;
	memcpy(k->data[i], data, ATA_SECTOR);
	k->count = i == k->count ? i + 1 : k->count;
	return true;
}

void ataKeptLoaded(struct AtaKept* k) {
	k->count = k->count > ATA_KEPT ? 0 : k->count;
}

// --- Where it is ---

static uint32_t placeOf(const struct Ata* a) {
	unsigned const cylinder = (unsigned) a->high << 8 | a->low, head = a->head & HEADS;
	return a->head & BY_NUMBER ? head << 24 | cylinder << 8 | a->number : (cylinder * a->heads + head) * a->sectors + a->number - 1u;
}

static void onward(struct Ata* a) {
	unsigned head = a->head & HEADS;
	bool carries = false;
	a->number++;
	if (a->head & BY_NUMBER) {
		carries = !a->number;
		if (carries && !++a->low && !++a->high) {
			head++;
		}
	} else if (a->number > a->sectors || !a->number) {
		a->number = 1;
		if (++head >= a->heads) {
			head = 0;
			a->high += !++a->low;
		}
	}
	a->head = (uint8_t) ((a->head & ~HEADS) | (head & HEADS));
	a->arm = placeOf(a);
}

static int64_t nanoseconds(const struct AtaDisk* d, int64_t n) {
	return (n * (d->second / 100000) + 5000) / 10000;
}

static int64_t armTime(const struct AtaDisk* d, struct Ata* a) {
	int64_t const each = (int64_t) a->heads * a->sectors, to = placeOf(a), from = a->arm;
	int64_t const cylinders = to / each > from / each ? to / each - from / each : from / each - to / each;
	a->arm = (uint32_t) to;
	return cylinders ? nanoseconds(d, 13000000 * cylinders / d->cylinders + 1300000) : nanoseconds(d, 400);
}

// --- What it does ---

bool ataIrq(const struct Ata* a) {
	return a->irq && !(a->head & SECOND_DRIVE) && !(a->control & SILENT);
}

static void irq(struct Ata* a, bool on) {
	bool const was = ataIrq(a);
	a->irq = on;
	a->rises += !was && ataIrq(a);
}

static void busy(struct Ata* a, enum Doing what, int64_t until) {
	a->status |= BUSY;
	a->doing = (uint8_t) what, a->due = until;
}

static void refuse(struct Ata* a, uint8_t error) {
	a->status |= ERR;
	a->error = error;
}

static void restart(const struct AtaDisk* d, struct Ata* a, int64_t now) {
	a->at = 0, a->arm = 0;
	a->status = READY | SEEN;
	busy(a, TESTS, now + nanoseconds(d, 2000000));
}

static bool isDma(uint8_t command) {  // reads whose data the board takes by itself: one interrupt, when all of it is gone
	return command == 0xC8 || command == 0xC9;
}

static bool isRead(uint8_t command) {
	return command == 0x20 || command == 0x21 || command == 0x40 || command == 0x41 || command == 0xC4 || command == 0xE4 || isDma(command);
}

static void sectorGone(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, int64_t now);

static void sectorComes(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, int64_t now) {
	bool const isMultiple = a->command == 0xC4, verifies = (a->command & 0xFE) == 0x40;
	if (a->command != 0xE4 && !sectorRead(d, k, placeOf(a), a->buffer)) {
		refuse(a, NOT_FOUND);
		irq(a, true);
		return;
	}
	if (a->count != 1) {
		onward(a);
	}
	if (isDma(a->command)) {
		a->status |= DRQ;
		return;
	}
	a->untilIrq--;
	if (!a->untilIrq || (a->count == 1 && !isMultiple)) {
		a->untilIrq = isMultiple ? a->block : 1;
		irq(a, true);
	}
	if (verifies) {
		sectorGone(d, a, k, now);
	} else {
		a->status |= DRQ;
	}
}

static void sectorGone(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, int64_t now) {  // the game has read all of the buffer
	a->at = 0;
	a->status &= (uint8_t) ~DRQ;
	if (a->command == 0xE4) {
		irq(a, true);
	} else if (isRead(a->command)) {
		a->count -= a->count > 0;
		if (isDma(a->command)) {
			if (a->count) {
				busy(a, COMMAND, now + nanoseconds(d, 40000));
			} else {
				irq(a, true);
			}
		} else if (a->count && a->command == 0xC4) {
			sectorComes(d, a, k, now);
		} else if (a->count) {
			irq(a, false);
			busy(a, COMMAND, now + nanoseconds(d, 400));
		}
	}
}

static void sectorWritten(const struct AtaDisk* d, struct Ata* a, struct AtaKept* k) {
	if (!sectorWrite(d, k, placeOf(a), a->buffer)) {
		refuse(a, NOT_FOUND);
		irq(a, true);
		return;
	}
	if (a->count != 1) {
		onward(a);
	}
	a->untilIrq--;
	if (!a->untilIrq || a->count == 1) {
		a->untilIrq = a->command == 0xC5 ? a->block : 1;
		irq(a, true);
	}
	a->count -= a->count > 0;
	a->status |= a->count ? DRQ : 0;
}

static void sectorFull(const struct AtaDisk* d, struct Ata* a, struct AtaKept* k, int64_t now) {  // the game has filled the buffer
	a->at = 0;
	a->status &= (uint8_t) ~DRQ;
	if (a->command == 0xE8) {
		irq(a, true);
	} else if (a->command == 0xC5 && a->untilIrq != 1) {
		sectorWritten(d, a, k);
	} else {
		busy(a, COMMAND, now + nanoseconds(d, 100000));
	}
}

static void commandStarts(const struct AtaDisk* d, struct Ata* a, int64_t now) {
	a->untilIrq = 1;
	switch (a->command) {
	case 0x20: case 0x21: case 0x40: case 0x41: case 0xC4: case 0xC8: case 0xC9: case 0xE4:  // reads, checks
		if ((a->command & 0xFE) == 0x40) {
			a->untilIrq = a->count;
		}
		busy(a, COMMAND, now + (a->command == 0xE4 ? nanoseconds(d, 400) : armTime(d, a)));
		break;
	case 0x30: case 0x31: case 0xC5: case 0xE8:        // writes
		a->untilIrq = a->command == 0xC5 ? a->block : 1;
		a->status |= DRQ;
		break;
	case 0x90: busy(a, COMMAND, now + nanoseconds(d, 2000000)); break;
	case 0x10: case 0x91: case 0xE7: case 0xEC: case 0xEF: case 0xF8: busy(a, COMMAND, now + nanoseconds(d, 10000)); break;
	case 0xC6:
		a->block = a->count;
		irq(a, true);
		break;
	case 0x70: case 0xE3: case 0xF9: irq(a, true); break;
	default:
		refuse(a, ABORTED);
		irq(a, true);
		break;
	}
}

static void signature(struct Ata* a) {
	a->error = PASSED;
	a->isResetting = false;
	a->count = 1, a->number = 1, a->low = a->high = a->head = 0;
}

static void commandEnds(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, int64_t now) {
	switch (a->command) {
	case 0x20: case 0x21: case 0x40: case 0x41: case 0xC4: case 0xC8: case 0xC9: case 0xE4: sectorComes(d, a, k, now); break;
	case 0x30: case 0x31: case 0xC5: sectorWritten(d, a, k); break;
	case 0x90:
		signature(a);
		irq(a, true);
		break;
	case 0x91:                                         // the shape that the game wants it to have
		a->sectors = a->count & 0xFF ? a->count & 0xFF : (uint16_t) d->sectors, a->heads = (a->head & HEADS) + 1;
		irq(a, true);
		break;
	case 0xE7: a->status |= READY; break;
	case 0xEC:
		for (unsigned i = 0; i < 256; i++) {
			a->buffer[2 * i] = (uint8_t) d->identity[i], a->buffer[2 * i + 1] = (uint8_t) (d->identity[i] >> 8);
		}
		a->status |= DRQ;
		irq(a, true);
		break;
	case 0xEF:                                         // (features: modes of transfer, of which none is told from another here)
		if (a->feature == 0x01) {
			refuse(a, ABORTED);
		}
		irq(a, true);
		break;
	default: irq(a, true); break;
	}
}

void ataHappen(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, int64_t now) {
	if (a->due > now) {
		return;
	}
	enum Doing const did = a->doing;
	now = a->due;
	a->doing = NOTHING, a->due = INT64_MAX;
	a->status &= (uint8_t) ~BUSY;
	if (did == DETECTS) {
		restart(d, a, now);
	} else if (did == TESTS) {
		signature(a);
	} else if (did == COMMAND) {
		commandEnds(d, a, k, now);
	}
}

// --- Its registers ---

uint8_t ataState(const struct AtaDisk* d, struct Ata* a, int64_t now) {
	if (a->head & SECOND_DRIVE) {                      // nobody is there, and this one answers for it
		return 0;
	}
	bool const isMark = now - a->turned > nanoseconds(d, 11111111);
	a->turned = isMark ? now : a->turned;
	return (uint8_t) (a->status | (isMark ? INDEX : 0));
}

uint16_t ataRead(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, unsigned reg, int64_t now) {
	bool const isOurs = !(a->head & SECOND_DRIVE);
	if (reg == ATA_DATA) {
		if (!isOurs || (a->status & (BUSY | DRQ)) != DRQ) {
			return 0xFFFF;
		}
		uint16_t const data = (uint16_t) (a->buffer[a->at] | a->buffer[a->at + 1] << 8);
		a->at += 2;
		if (a->at >= ATA_SECTOR) {
			sectorGone(d, a, k, now);
		}
		return data;
	} else if (a->status & BUSY) {
		return ataState(d, a, now);
	}
	switch (reg) {
	case ATA_ERROR: return a->error;
	case ATA_COUNT: return a->count;
	case ATA_NUMBER: return a->number;
	case ATA_CYLINDER_LOW: return a->low;
	case ATA_CYLINDER_HIGH: return a->high;
	case ATA_HEAD: return a->head;
	default: {
		uint8_t const status = ataState(d, a, now);
		if (isOurs) {
			irq(a, false);
		}
		return status;
	}
	}
}

void ataWrite(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, unsigned reg, uint16_t data, int64_t now) {
	bool const isOurs = !(a->head & SECOND_DRIVE);
	if (a->status & DRQ && reg != ATA_DATA && (reg != ATA_HEAD || data != a->head)) {  // what it was at is given up
		a->status &= (uint8_t) ~(BUSY | DRQ);
		a->doing = NOTHING, a->due = INT64_MAX;
		refuse(a, ABORTED);
	}
	if (a->status & BUSY) {
		return;
	}
	switch (reg) {
	case ATA_DATA:
		if (isOurs && a->status & DRQ) {
			a->buffer[a->at] = (uint8_t) data, a->buffer[a->at + 1] = (uint8_t) (data >> 8);
			a->at += 2;
			if (a->at >= ATA_SECTOR) {
				sectorFull(d, a, k, now);
			}
		}
		break;
	case ATA_ERROR: a->feature = (uint8_t) data; break;
	case ATA_COUNT: a->count = data & 0xFF ? data & 0xFF : 0x100; break;
	case ATA_NUMBER: a->number = (uint8_t) data; break;
	case ATA_CYLINDER_LOW: a->low = (uint8_t) data; break;
	case ATA_CYLINDER_HIGH: a->high = (uint8_t) data; break;
	case ATA_HEAD: {
		bool const was = ataIrq(a);
		a->head = (uint8_t) data;
		a->rises += !was && ataIrq(a);
		break;
	}
	default:
		if (isOurs) {
			a->command = (uint8_t) data;
			a->at = 0, a->error = 0;
			a->status &= (uint8_t) ~ERR;
			irq(a, false);
			commandStarts(d, a, now);
		}
		break;
	}
}

void ataControl(const struct AtaDisk* d, struct Ata* a, uint8_t data, int64_t now) {
	uint8_t const changed = a->control ^ data;
	bool const was = ataIrq(a);
	a->control = data;
	a->rises += !was && ataIrq(a);
	if (changed & RESET && data & RESET) {
		if (!a->isResetting) {
			irq(a, false);
			busy(a, HELD, INT64_MAX);
		}
	} else if (changed & RESET && a->doing == HELD) {
		restart(d, a, now);
	}
}

// --- Its time ---

void ataPower(const struct AtaDisk* d, struct Ata* a) {
	memset(a, 0, sizeof(*a));
	a->heads = (uint16_t) d->heads, a->sectors = (uint16_t) d->sectors;
	a->isResetting = true;
	busy(a, DETECTS, nanoseconds(d, 2000000));
}

void ataFrame(struct Ata* a, int64_t units) {
	a->due -= a->due == INT64_MAX ? 0 : units;
	a->turned -= a->turned > INT64_MIN / 2 ? units : 0;
}

void ataLoaded(const struct AtaDisk* d, struct Ata* a) {
	a->at = a->at >= ATA_SECTOR ? 0 : a->at & ~1u;
	a->heads = a->heads && a->heads <= 16 ? a->heads : (uint16_t) d->heads, a->sectors = a->sectors && a->sectors <= 255 ? a->sectors : (uint16_t) d->sectors;
	a->doing = a->doing > COMMAND ? NOTHING : a->doing;
	a->due = a->doing == NOTHING || a->doing == HELD ? INT64_MAX : a->due < 0 ? 0 : a->due;
	a->irq &= 1, a->isResetting &= 1;
}

bool ataDmaAsks(const struct Ata* a) {
	return isDma(a->command) && (a->status & (BUSY | DRQ)) == DRQ && !(a->head & SECOND_DRIVE);
}

uint32_t ataPlace(const struct Ata* a) {
	return placeOf(a) - (a->count != 1);  // (it has moved on, but for the last)
}

bool ataSector(struct AtaDisk* d, const struct AtaKept* k, uint32_t number, uint8_t* data) {
	return sectorRead(d, k, number, data);
}
bool ataSectorPut(const struct AtaDisk* d, struct AtaKept* k, uint32_t number, const uint8_t* data) {
	return sectorWrite(d, k, number, data);
}
uint32_t ataSectors(const struct AtaDisk* d) {
	return d->sectorsAll;
}
