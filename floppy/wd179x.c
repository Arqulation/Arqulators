/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "wd179x.h"

#include <string.h>

// What a command is doing: turning the disk up to speed, stepping, settling the head, looking for an ID, for
// the data mark after it, in a field's bytes, waiting for the index hole, or writing
enum { STEP_IDLE, STEP_SPIN, STEP_SEEK, STEP_SETTLE, STEP_ID, STEP_MARK, STEP_DATA, STEP_INDEX, STEP_TRACK, STEP_WRITE };
enum { BYTE_TIME = 32000, CELL_TIME = 2000, FULL_SPEED = 3 * ARQ_DISK_TURN / 2 };
// (Not in the data sheets: a disk is taken to be readable, and its drive ready, a turn after its motor starts, and
// to run on for half of one after it stops)
enum { USABLE = ARQ_DISK_TURN, QUICK = 16 };
enum { ERROR_TYPE = 0x20, ERROR_NOT_FOUND = 0x10, ERROR_CRC = 0x08, ERROR_LOST = 0x04 };
enum { NOWHERE = UINT32_MAX };
// (Not in the data sheets, which end a RESTORE at track 0 at once: games send one and then wait to see the controller busy. So a
// RESTORE or a SEEK takes this long before its first step, or its end.)
enum { SEEK_BEGINS = 32000 };

// Single density's marks: a byte's cells, a clock and a bit by turns, without some of the clocks
enum { FM_CLOCKS = 0xAAAA, FM_MARK = 0xA02A, FM_INDEX = 0xA22A };

// At high density its clock is twice as fast, and the disk turns 6 times where it did 5: by the disk's time, all takes 3/5 as long
static inline uint32_t chipTime(const struct Wd179x* f, uint32_t time) {
	return f->high ? time / 5 * 3 : time;
}

// (Single density's bytes take twice as long)
static inline uint32_t byteTime(const struct Wd179x* f) {
	return chipTime(f, f->single ? 2 * BYTE_TIME : BYTE_TIME);
}

static bool ownMotor(const struct Wd179xDrives* d) {
	return d->kind == WD179X_1770 || d->kind == WD179X_1772;
}

static bool hasDisk(const struct Wd179x* f, const struct Wd179xDrives* d) {
	return f->drive < 2 && d->heads[f->drive] && d->disk[f->drive];
}

// Whether there's a disk going by under the head
static bool turning(const struct Wd179x* f, const struct Wd179xDrives* d) {
	return hasDisk(f, d) && f->spinning >= USABLE;
}

static bool ready(const struct Wd179x* f, const struct Wd179xDrives* d) {
	return d->alwaysReady || turning(f, d);
}

static unsigned side(const struct Wd179x* f, const struct Wd179xDrives* d) {
	return d->heads[f->drive] > 1 ? f->side : 0;
}

static bool protected(const struct Wd179x* f, const struct Wd179xDrives* d) {
	return hasDisk(f, d) && d->protect[f->drive];
}

static bool atZero(const struct Wd179x* f, const struct Wd179xDrives* d) {
	return f->drive < 2 && d->heads[f->drive] && !f->cylinder[f->drive];
}

static uint16_t crcOf(uint16_t crc, uint8_t byte) {
	crc ^= (uint16_t) (byte << 8);
	for (int i = 0; i < 8; i++) {
		crc = (uint16_t) (crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1);
	}
	return crc;
}

static void finish(struct Wd179x* f) {
	f->busy = 0;
	f->step = STEP_IDLE;
	f->irq = 1;
	f->idle = 0;
	f->fields = 0;
}

// --- Reading

static void findId(struct Wd179x* f) {
	f->step = STEP_ID;
	f->synced = f->bits = f->fields = 0;
	f->at.cell = NOWHERE;
}

// A byte for the CPU: one it hasn't taken is lost
static void give(struct Wd179x* f, uint8_t byte) {
	if (f->drq) {
		f->errors |= ERROR_LOST;
	}
	f->data = byte;
	f->drq = 1;
}

static void beginWriting(struct Wd179x* f, unsigned segment) {
	f->step = STEP_WRITE;
	f->segment = (uint8_t) segment;
	f->segmentLeft = 0;
	f->chunkBytes = 0;
	f->wait = byteTime(f);
	f->last = 0;
}

static void idRead(struct Wd179x* f, const struct Wd179xDrives* d) {
	const uint8_t* const id = f->field;
	bool const good = !f->crc;
	unsigned const kind = f->command >> 4;
	if (kind == 0xC) {
		// READ ADDRESS: its bytes have been given as they came
		f->sector = id[0];
		f->errors |= good ? 0 : ERROR_CRC;
		finish(f);
		return;
	}
	bool wanted = id[0] == f->track;
	if (kind >= 8) {
		wanted = wanted && id[2] == f->sector;
		// (The side compare, which the two with a motor don't have)
		if (f->command & 2 && !ownMotor(d)) {
			wanted = wanted && (id[1] & 1) == (f->command >> 3 & 1);
		}
	}
	if (!wanted) {
		return;
	}
	if (!good) {
		f->errors |= ERROR_CRC;
		return;
	}
	f->errors &= (uint8_t) ~ERROR_CRC;
	if (kind < 8) {
		finish(f);  // a type I command's track is right
		return;
	}
	f->left = (uint16_t) (128u << (id[3] & 3));
	if (kind & 2) {
		f->drq = 1;
		beginWriting(f, 0);
		return;
	}
	f->step = STEP_MARK;
	f->cells = 0;
}

static void dataByte(struct Wd179x* f, uint8_t byte) {
	f->crc = crcOf(f->crc, byte);
	f->left--;
	if (f->left >= 2) {
		give(f, byte);
		return;
	}
	if (f->left) {
		return;
	}
	if (f->crc) {
		f->errors |= ERROR_CRC;
		finish(f);
	} else if (f->command & 0x10) {
		f->sector++;
		f->holes = 0;
		findId(f);
	} else {
		finish(f);
	}
}

static uint8_t shifted(const struct Wd179x* f) {
	uint8_t byte = 0;
	for (int i = 0; i < 8; i++) {
		byte |= (uint8_t) ((f->shift >> 2 * i & 1) << i);
	}
	return byte;
}

// An ID's six bytes. READ ADDRESS ends a byte after its last: a CPU that takes bytes until the interrupt still takes that one.
static unsigned idFields(const struct Wd179x* f) {
	return f->command >> 4 == 0xC ? 7 : 6;
}

// The byte of an address mark, its CRC begun
static void addressMark(struct Wd179x* f, uint8_t byte) {
	if (f->step == STEP_ID && byte == 0xFE) {
		f->fields = (uint8_t) idFields(f);
	} else if (f->step == STEP_MARK && (byte & 0xFC) == 0xF8) {
		f->errors = (uint8_t) ((f->errors & ~ERROR_TYPE) | (byte & 2 ? 0 : ERROR_TYPE));
		f->left += 2;
		f->step = STEP_DATA;
	}
}

// Single density's marks: a byte with clocks missing, after a 0
static void singleMark(struct Wd179x* f) {
	unsigned const clocks = f->shift & FM_CLOCKS;
	bool const mark = f->crc == FM_CLOCKS && (clocks == FM_MARK || clocks == FM_INDEX);
	if (f->step == STEP_TRACK) {
		if (mark || ++f->bits >= 16) {
			f->bits = 0;
			give(f, shifted(f));
		}
	} else if (mark && clocks == FM_MARK) {
		f->bits = 0;
		f->crc = crcOf(0xFFFF, shifted(f));
		addressMark(f, shifted(f));
	}
}

static void readCell(struct Wd179x* f, const struct Wd179xDrives* d, unsigned bit) {
	bool const inField = f->step == STEP_DATA || f->fields;
	if (f->single) {
		// A pulse is as long as two of the disk's cells, so it takes them in pairs, wherever in a pair one is
		if (!(f->at.cell & 1)) {
			f->half = (uint8_t) bit;
			return;
		}
		bit |= f->half;
		if (!inField) {
			f->crc = (uint16_t) (f->crc << 1 | f->shift >> 15);   // (the byte before, until a mark is found)
		}
	}
	f->shift = (uint16_t) (f->shift << 1 | bit);
	if (f->step == STEP_TRACK && !f->single) {
		// Everything that passes, the bytes counted afresh from each mark. One that comes before half a byte has passed gives
		// none: the end of a gap of zeros and an A1's start look like a C2, two cells before the A1, so three A1s are C2 A1 A1
		bool const mark = f->shift == 0x4489 || f->shift == 0x5224;
		if (++f->bits >= 16 || mark) {
			bool const enough = f->bits > 8;
			f->bits = 0;
			if (enough) {
				give(f, shifted(f));
			}
		}
		return;
	}
	if (f->step == STEP_MARK && !f->synced && ++f->cells > (f->single ? 30 * 16 : 43 * 16)) {
		f->step = STEP_ID;  // no data mark: on to another ID
		f->bits = 0;
	}
	if (f->single && !inField) {
		singleMark(f);
		return;
	}
	if (!inField && f->shift == 0x4489) {
		f->synced = 1;
		f->bits = 0;
		return;
	}
	if ((!inField && !f->synced) || ++f->bits < 16) {
		return;
	}
	f->bits = 0;
	uint8_t const byte = shifted(f);
	if (f->step == STEP_DATA) {
		dataByte(f, byte);
	} else if (f->fields) {
		unsigned const nth = idFields(f) - f->fields;
		if (nth < 6) {
			f->field[nth] = byte;
			f->crc = crcOf(f->crc, byte);
			if (f->command >> 4 == 0xC) {
				give(f, byte);
			}
		}
		if (!--f->fields) {
			idRead(f, d);
		}
	} else {
		// The byte after the sync marks; the CRC takes in the three before it
		f->synced = 0;
		f->crc = crcOf(0xCDB4, byte);
		addressMark(f, byte);
	}
}

// --- Writing

static void flush(struct Wd179x* f, const struct Wd179xDrives* d) {
	if (!f->chunkBytes) {
		return;
	}
	uint32_t const cells = f->chunkBytes * 8u, time = chipTime(f, cells * CELL_TIME);
	if (hasDisk(f, d)) {
		arqDiskWrite(d->disk[f->drive], f->cylinder[f->drive], side(f, d), f->written, f->chunk, cells, time);
	}
	f->written = (f->written + time) % ARQ_DISK_TURN;
	f->chunkBytes = 0;
	f->at.cell = NOWHERE;
}

// A byte in single density, with these of its clocks. Each of its cells is two of the disk's
static void putSingle(struct Wd179x* f, const struct Wd179xDrives* d, uint8_t byte, unsigned clocks) {
	if (f->chunkBytes + 4u > sizeof(f->chunk)) {
		flush(f, d);
	}
	f->crc = crcOf(f->crc, byte);
	for (int n = 6; n >= 0; n -= 2) {
		unsigned const two = byte >> n;
		unsigned const clock = clocks >> 2 * n;
		f->chunk[f->chunkBytes++] = (uint8_t) ((clock >> 3 & 1) << 7 | (two >> 1 & 1) << 5 | (clock >> 1 & 1) << 3 | (two & 1) << 1);
	}
}

static void putByte(struct Wd179x* f, const struct Wd179xDrives* d, uint8_t byte, uint16_t mark) {
	if (f->single) {
		putSingle(f, d, byte, FM_CLOCKS);
		return;
	}
	unsigned cells = mark;
	if (!mark) {
		unsigned last = f->last;
		for (int i = 7; i >= 0; i--) {
			unsigned const bit = byte >> i & 1;
			cells = cells << 2 | (!last && !bit ? 2u : 0u) | bit;
			last = bit;
		}
	}
	f->last = byte & 1;
	f->crc = crcOf(f->crc, byte);
	f->chunk[f->chunkBytes++] = (uint8_t) (cells >> 8);
	f->chunk[f->chunkBytes++] = (uint8_t) cells;
	if (f->chunkBytes == sizeof(f->chunk)) {
		flush(f, d);
	}
}

// The CPU's next byte, or zeros when it's late
static uint8_t take(struct Wd179x* f) {
	uint8_t const byte = f->drq ? 0 : f->data;
	f->errors |= f->drq ? ERROR_LOST : 0;
	f->drq = 1;
	return byte;
}

// A sector's parts: the gap after its ID, twelve zeros, the mark, its bytes, the CRC and one byte more
enum { PART_GAP, PART_ZEROS, PART_SYNC, PART_MARK, PART_DATA, PART_CRC, PART_AFTER, PART_FORMAT };

static void sectorByte(struct Wd179x* f, const struct Wd179xDrives* d, uint32_t now) {
	static const uint8_t lengths[2][7] = { { 22, 12, 3, 1, 0, 2, 1 }, { 11, 6, 1, 1, 0, 2, 1 } };
	if (!f->segmentLeft) {
		f->segment += f->single && f->segment == PART_SYNC;   // (its marks have none before them)
		f->segmentLeft = f->segment == PART_DATA ? f->left : lengths[f->single][f->segment];
	}
	switch (f->segment) {
	case PART_GAP:
		if (f->segmentLeft == 1) {
			if (f->drq) {
				f->errors |= ERROR_LOST;
				f->drq = 0;
				finish(f);
				return;
			}
			f->written = now;
		}
		break;
	case PART_ZEROS:
		putByte(f, d, 0, 0);
		break;
	case PART_SYNC:
		f->crc = f->segmentLeft == 3 ? 0xFFFF : f->crc;
		putByte(f, d, 0xA1, 0x4489);
		break;
	case PART_MARK:
		if (f->single) {
			f->crc = 0xFFFF;
			putSingle(f, d, f->command & 1 ? 0xF8 : 0xFB, FM_MARK);
		} else {
			putByte(f, d, f->command & 1 ? 0xF8 : 0xFB, 0);
		}
		break;
	case PART_DATA:
		putByte(f, d, take(f), 0);
		f->drq = f->segmentLeft > 1;
		break;
	case PART_CRC:
		putByte(f, d, (uint8_t) (f->crc >> 8), 0);
		break;
	default:
		putByte(f, d, 0xFF, 0);
		break;
	}
	if (--f->segmentLeft) {
		return;
	}
	if (f->segment++ < PART_AFTER) {
		return;
	}
	flush(f, d);
	if (f->command & 0x10) {
		f->sector++;
		f->holes = 0;
		findId(f);
	} else {
		finish(f);
	}
}

// WRITE TRACK's: most bytes as they are, and F5 to F7 the marks and the CRC. In single density F8 to FC and FE are marks
static void trackByte(struct Wd179x* f, const struct Wd179xDrives* d) {
	if (f->segmentLeft) {
		f->segmentLeft = 0;
		putByte(f, d, (uint8_t) (f->crc >> 8), 0);
		return;
	}
	uint8_t const byte = take(f);
	if (f->single && byte >= 0xF8 && byte != 0xFD && byte != 0xFF) {
		f->crc = 0xFFFF;
		putSingle(f, d, byte, byte == 0xFC ? FM_INDEX : FM_MARK);
	} else if (byte == 0xF5) {
		// (Set at the first of the three; the CRC of A1 A1 A1 is what it has after them)
		putByte(f, d, 0xA1, 0x4489);
		f->crc = 0xCDB4;
	} else if (byte == 0xF6) {
		putByte(f, d, 0xC2, 0x5224);
	} else if (byte == 0xF7) {
		putByte(f, d, (uint8_t) (f->crc >> 8), 0);
		f->segmentLeft = 1;
	} else {
		putByte(f, d, byte, 0);
	}
}

// --- Commands

static uint32_t stepTime(const struct Wd179x* f, const struct Wd179xDrives* d) {
	static const uint8_t rates[2][4] = { { 6, 12, 20, 30 }, { 6, 12, 2, 3 } };  // milliseconds
	return chipTime(f, rates[d->kind == WD179X_1772][f->command & 3] * 1000000u);
}

static void settled(struct Wd179x* f) {
	unsigned const kind = f->command >> 4;
	f->holes = 0;
	if (kind >= 0xE) {
		f->step = STEP_INDEX;
	} else {
		findId(f);
	}
}

// The end of a type I command's steps
static void stepped(struct Wd179x* f) {
	if (f->command & 4) {
		f->head = 1;
		f->step = STEP_SETTLE;
		f->wait = 30000000;
	} else {
		finish(f);
	}
}

static void pulse(struct Wd179x* f, const struct Wd179xDrives* d) {
	if (f->drive < 2 && d->heads[f->drive]) {
		uint8_t* const at = &f->cylinder[f->drive];
		if (f->inward) {
			*at = (uint8_t) (*at + (*at + 1 < d->cylinders));
		} else {
			*at = (uint8_t) (*at - (*at > 0));
		}
	}
	f->at.cell = NOWHERE;
	f->step = STEP_SEEK;
	f->wait = stepTime(f, d);
}

// RESTORE's and SEEK's next step, or the end of them
static void seekOn(struct Wd179x* f, const struct Wd179xDrives* d) {
	bool const restore = f->command < 0x10;
	if (restore ? atZero(f, d) : f->track == f->data) {
		f->track = restore ? 0 : f->track;
		stepped(f);
		return;
	}
	if (restore && ++f->steps == 0) {
		f->errors |= ERROR_NOT_FOUND;
		finish(f);
		return;
	}
	f->inward = !restore && f->data > f->track;
	if (!f->inward && atZero(f, d)) {
		f->track = 0;
		stepped(f);
		return;
	}
	f->track = (uint8_t) (f->track + (restore ? 0 : f->inward ? 1 : -1));
	pulse(f, d);
}

// A command under way, once the disk is up to speed
static void begin(struct Wd179x* f, const struct Wd179xDrives* d) {
	unsigned const kind = f->command >> 4;
	if (kind < 8) {
		f->steps = 0;
		if (kind < 2) {
			f->step = STEP_SEEK;
			f->wait = SEEK_BEGINS;
			return;
		}
		f->inward = kind < 4 ? f->inward : kind < 6;
		if (f->command & 0x10) {
			f->track = (uint8_t) (f->track + (f->inward ? 1 : -1));
		}
		if (!f->inward && atZero(f, d)) {
			f->track = 0;
		}
		pulse(f, d);
		return;
	}
	bool const writes = kind == 0xA || kind == 0xB || kind == 0xF;
	if (writes && protected(f, d)) {
		finish(f);
		return;
	}
	if (kind == 0xF) {
		f->drq = 1;
	}
	f->head = 1;
	if (f->command & 4) {
		f->step = STEP_SETTLE;
		f->wait = 30000000;
	} else {
		settled(f);
	}
}

static void force(struct Wd179x* f, const struct Wd179xDrives* d, uint8_t value) {
	// The WD1772's motor starts for this one too, with no wait: the SAM Coupé's DOS then looks for index pulses, to
	// see that there's a disk
	f->motor = f->motor || d->kind == WD179X_1772;
	if (!f->busy) {
		f->typeOne = 1;
		f->errors = 0;
	}
	f->busy = 0;
	f->drq = 0;
	f->step = STEP_IDLE;
	f->idle = 0;
	f->fields = 0;
	f->held = value >> 3 & 1;
	f->irq = f->held;
	f->onIndex = value >> 2 & 1;
}

static void execute(struct Wd179x* f, const struct Wd179xDrives* d, uint8_t value) {
	if (value >> 4 == 0xD) {
		flush(f, d);
		force(f, d, value);
		return;
	}
	if (f->busy) {
		return;
	}
	// The data sheets have only $D0 end an immediate interrupt. Atari ST programs that never send one, and start their next
	// command at once, show that a command does it on the WD1772
	f->held = f->held && !ownMotor(d);
	f->irq = f->held;
	f->command = value;
	f->busy = 1;
	f->drq = 0;
	f->errors = 0;
	f->onIndex = 0;
	f->idle = 0;
	f->typeOne = value < 0x80;
	if (ownMotor(d)) {
		bool const spins = !f->motor && !(value & 8);
		f->motor = 1;
		if (spins) {
			f->step = STEP_SPIN;
			f->holes = 0;
			return;
		}
	} else if (value < 0x80) {
		f->head = value >> 3 & 1;
	} else if (!ready(f, d)) {
		finish(f);
		return;
	}
	begin(f, d);
}

// --- The registers

uint8_t wd179xRead(struct Wd179x* f, const struct Wd179xDrives* d, unsigned r) {
	switch (r & 3) {
	case 1: return f->track;
	case 2: return f->sector;
	case 3:
		f->drq = 0;
		return f->data;
	default: break;
	}
	f->irq = f->held;
	uint8_t status = (uint8_t) (f->busy | f->errors);
	status |= (ownMotor(d) ? f->motor : !ready(f, d)) ? 0x80 : 0;
	if (f->typeOne) {
		status |= protected(f, d) ? 0x40 : 0;
		status |= ownMotor(d) ? (f->motor && f->step != STEP_SPIN ? 0x20 : 0) : f->head ? 0x20 : 0;
		status |= atZero(f, d) ? 4 : 0;
		status |= turning(f, d) && f->angle < 4000000 ? 2 : 0;  // (a drive's index pulse is some 4 ms)
	} else {
		bool const writes = (f->command & 0xE0) == 0xA0 || f->command >= 0xF0;
		status |= writes && protected(f, d) ? 0x40 : 0;
		status |= f->drq ? 2 : 0;
	}
	return status;
}

void wd179xWrite(struct Wd179x* f, const struct Wd179xDrives* d, unsigned r, uint8_t value) {
	switch (r & 3) {
	case 0:
		execute(f, d, value);
		break;
	case 1:
		f->track = value;
		break;
	case 2:
		f->sector = value;
		break;
	default:
		f->data = value;
		f->drq = 0;
		break;
	}
}

void wd179xSelect(struct Wd179x* f, unsigned drive, unsigned side) {
	drive = drive < 2 ? drive : WD179X_NO_DRIVE;
	if (drive != f->drive || (side & 1) != f->side) {
		f->drive = (uint8_t) drive;
		f->side = side & 1;
		f->at.cell = NOWHERE;
	}
}

void wd179xMotor(struct Wd179x* f, bool on) {
	f->motor = on;
}

void wd179xDensity(struct Wd179x* f, bool high) {
	f->high = high;
}

void wd179xSingle(struct Wd179x* f, bool single) {
	f->single = single;
}

void wd179xChanged(struct Wd179x* f) {
	f->at.cell = NOWHERE;
}

void wd179xReset(struct Wd179x* f, const struct Wd179xDrives* d) {
	struct Wd179x const was = *f;
	memset(f, 0, sizeof(*f));
	f->drive = was.drive < 2 ? was.drive : WD179X_NO_DRIVE;
	f->side = was.side & 1;
	f->motor = ownMotor(d) ? 0 : was.motor;
	f->high = was.high;
	f->single = was.single;
	memcpy(f->cylinder, was.cylinder, sizeof(f->cylinder));
	f->angle = was.angle % ARQ_DISK_TURN;
	f->spinning = was.spinning;
	f->at.random = was.at.random ? was.at.random : 1;
	f->at.cell = NOWHERE;
	f->sector = 1;
	// It comes up with a RESTORE at the slowest rate
	f->typeOne = 1;
	if (!ownMotor(d)) {
		execute(f, d, 0x03);
	}
}

// --- Time

static void hole(struct Wd179x* f) {
	f->irq |= f->onIndex;
	if (!f->busy) {
		f->idle += f->idle < 255;
		return;
	}
	if (f->step == STEP_SPIN) {
		f->holes++;
	} else if (f->step == STEP_TRACK) {
		finish(f);
	} else if (f->step == STEP_ID || f->step == STEP_MARK) {
		if (++f->holes >= 5) {
			f->errors |= ERROR_NOT_FOUND;
			finish(f);
		}
	}
}

// How long a command goes on before it needs looking at again, up to time (which doesn't pass the hole)
static uint32_t runCommand(struct Wd179x* f, const struct Wd179xDrives* d, uint32_t time) {
	switch (f->step) {
	case STEP_SEEK:
	case STEP_SETTLE:
	case STEP_WRITE:
		if (f->step == STEP_WRITE && f->segment != PART_FORMAT && !turning(f, d)) {
			return time;
		}
		if (f->wait > time) {
			f->wait -= time;
			return time;
		}
		time = f->wait;
		f->wait = 0;
		if (f->step == STEP_SETTLE) {
			settled(f);
		} else if (f->step == STEP_WRITE) {
			f->wait = byteTime(f);
			if (f->segment == PART_FORMAT) {
				trackByte(f, d);
			} else {
				sectorByte(f, d, (f->angle + time) % ARQ_DISK_TURN);
			}
		} else if (f->command < 0x20) {
			seekOn(f, d);
		} else {
			stepped(f);
		}
		return time;
	case STEP_ID:
	case STEP_MARK:
	case STEP_DATA:
	case STEP_TRACK:
		break;
	default:
		return time;
	}
	if (!turning(f, d)) {
		return time;
	}
	const struct ArqDiskTrack* const t = arqDiskTrack(d->disk[f->drive], f->cylinder[f->drive], side(f, d));
	if (f->at.cell == NOWHERE) {
		arqDiskSeek(t, &f->at, f->angle);
	}
	uint32_t at = f->angle;
	unsigned const step = f->step, same = arqDiskHigh(d->disk[f->drive]) == (bool) f->high;
	while (f->at.cell != NOWHERE) {
		uint32_t ends = arqDiskTime(t, f->at.zone, f->at.cell + 1);
		if (ends > f->angle + time) {
			return time;
		}
		// (Cells of the other density don't look like any)
		unsigned const bit = arqDiskNext(t, &f->at, &ends) & same;
		at = ends;
		readCell(f, d, bit);
		if (ends == ARQ_DISK_TURN || (f->step != step && (d->quick || f->step == STEP_IDLE || f->step == STEP_WRITE))) {
			break;
		}
	}
	// (A spoilt state's head may be behind the disk: it takes no time to catch up)
	return at > f->angle ? at - f->angle : 0;
}

// Whether it only waits: for the motor, the head or a sector's ID. (A seek's beginning is short already, and is to be seen.)
static bool waits(const struct Wd179x* f) {
	return f->busy && (f->step == STEP_SPIN || (f->step == STEP_SEEK && f->wait > SEEK_BEGINS) || f->step == STEP_SETTLE || f->step == STEP_ID);
}

void wd179xRun(struct Wd179x* f, const struct Wd179xDrives* d, uint32_t time) {
	time += f->high ? time / 5 : 0;
	while (time) {
		uint32_t const toHole = ARQ_DISK_TURN - f->angle, speed = d->quick && waits(f) ? QUICK : 1;
		uint32_t part = time < toHole / speed ? time * speed : toHole;
		if (f->busy) {
			part = runCommand(f, d, part);
		} else if (!f->motor && !f->spinning) {
			return;
		}
		uint32_t const passed = (part + speed - 1) / speed;
		time -= passed < time ? passed : time;
		if (f->motor) {
			uint32_t const faster = d->quick && f->spinning < USABLE ? passed * QUICK : part;
			f->spinning = f->spinning + faster < FULL_SPEED ? f->spinning + faster : FULL_SPEED;
		} else {
			f->spinning -= f->spinning < part ? f->spinning : part;
		}
		if (!f->motor && !f->spinning) {
			continue;
		}
		f->angle += part;
		if (f->angle < ARQ_DISK_TURN) {
			continue;
		}
		f->angle = 0;
		if (!hasDisk(f, d)) {
			continue;  // no disk, no holes
		}
		unsigned const step = f->step;
		hole(f);
		if (step == STEP_SPIN && f->holes >= 6) {
			begin(f, d);
		} else if (step == STEP_WRITE && f->segment == PART_FORMAT) {
			// The track ends at the hole, whatever is being written
			flush(f, d);
			f->drq = 0;
			finish(f);
		} else if (step == STEP_INDEX) {
			if (f->command < 0xF0) {
				f->step = STEP_TRACK;
				f->bits = 0;
				f->at.cell = NOWHERE;
			} else if (f->drq) {
				f->errors |= ERROR_LOST;
				f->drq = 0;
				finish(f);
			} else {
				beginWriting(f, PART_FORMAT);
				f->written = 0;
			}
		} else if (step == STEP_IDLE) {
			if (ownMotor(d)) {
				f->motor = f->motor && f->idle < 9;
			} else if (f->idle >= 15) {
				f->head = 0;
			}
		}
	}
}

void wd179xLoaded(struct Wd179x* f, const struct Wd179xDrives* d) {
	#define WD_BOOL(x) ((x) = (x) ? 1 : 0)
	WD_BOOL(f->motor), WD_BOOL(f->busy), WD_BOOL(f->drq), WD_BOOL(f->irq), WD_BOOL(f->held), WD_BOOL(f->typeOne), WD_BOOL(f->onIndex);
	WD_BOOL(f->inward), WD_BOOL(f->head), WD_BOOL(f->synced), WD_BOOL(f->high), WD_BOOL(f->single), WD_BOOL(f->half);
	#undef WD_BOOL
	f->side &= 1;
	f->drive = f->drive < 2 ? f->drive : WD179X_NO_DRIVE;
	f->errors &= ERROR_TYPE | ERROR_NOT_FOUND | ERROR_CRC | ERROR_LOST;
	f->angle %= ARQ_DISK_TURN;
	f->written %= ARQ_DISK_TURN;
	f->spinning = f->spinning < FULL_SPEED ? f->spinning : FULL_SPEED;
	f->wait = f->wait < 30000000 ? f->wait : 30000000;
	f->at.random = f->at.random ? f->at.random : 1;
	for (int i = 0; i < 2; i++) {
		f->cylinder[i] = f->cylinder[i] < d->cylinders ? f->cylinder[i] : 0;
	}
	bool good = f->step <= STEP_WRITE && !f->busy == (f->step == STEP_IDLE) && f->fields <= idFields(f) && f->bits < 16 && f->segment <= PART_FORMAT &&
		f->chunkBytes < sizeof(f->chunk) && !(f->chunkBytes & 1) && f->left <= 1026 && (f->step != STEP_DATA || f->left) &&
		(f->step != STEP_WRITE || f->segment == PART_FORMAT || (f->left && f->segmentLeft <= 1024));
	if (!good) {
		f->busy = f->drq = f->fields = f->bits = 0;
		f->step = STEP_IDLE;
		f->chunkBytes = f->left = f->segmentLeft = 0;
		f->segment = 0;
	}
	if (f->at.cell != NOWHERE) {
		if (hasDisk(f, d)) {
			arqDiskLoaded(arqDiskTrack(d->disk[f->drive], f->cylinder[f->drive], side(f, d)), &f->at);
		} else {
			f->at.cell = NOWHERE;
		}
	}
}
