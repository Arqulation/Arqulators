/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "upd765.h"

#include <string.h>

enum { PHASE_COMMAND, PHASE_EXECUTION, PHASE_RESULT };
enum { STEP_HEAD, STEP_ID, STEP_MARK, STEP_DATA, STEP_INDEX, STEP_WRITE };
enum { MODE_READ, MODE_READ_TRACK, MODE_READ_ID, MODE_WRITE, MODE_FORMAT, MODE_SCAN };
enum { REQUEST_NONE, REQUEST_READ, REQUEST_WRITE };
enum { BYTE_TIME = 32000, CELL_TIME = 2000, READY_TIME = 2 * ARQ_DISK_TURN, TRACK_CELLS = ARQ_DISK_TURN / CELL_TIME, TRACK_MOST = TRACK_CELLS + TRACK_CELLS / 8,
	FULL_SPEED = 3 * ARQ_DISK_TURN, QUICK = 16 };
// A drive is ready two turns after its motor starts, and stays so for a turn after it stops, while the disk runs on:
// some of the +3's games turn it off and on again and read at once.

// Single density's marks: a byte's cells, a clock and a bit by turns, without some of the clocks
enum { FM_INDEX = 0xF77A, FM_ID = 0xF57E, FM_DATA = 0xF56F, FM_DELETED = 0xF56A };

enum { ST0_ABNORMAL = 0x40, ST0_INVALID = 0x80, ST0_READY_CHANGED = 0xC0, ST0_SEEK_END = 0x20, ST0_CHECK = 0x10, ST0_NOT_READY = 0x08 };
enum { ST1_END = 0x80, ST1_DATA_ERROR = 0x20, ST1_OVERRUN = 0x10, ST1_NO_DATA = 0x04, ST1_PROTECTED = 0x02, ST1_NO_MARK = 0x01 };
enum { ST2_DELETED = 0x40, ST2_DATA_ERROR = 0x20, ST2_WRONG_CYLINDER = 0x10, ST2_SCAN_EQUAL = 0x08, ST2_SCAN_FAILED = 0x04,
	ST2_BAD_CYLINDER = 0x02, ST2_NO_DATA_MARK = 0x01 };

// In a drive's ended and seeking, bit 0 is its own, and this is that of the drive two on, which isn't there (struct Upd765Drives' four)
enum { ABSENT = 2 };

// What each command has after its first byte
static const uint8_t lengths[32] = {
	[0x02] = 8, [0x03] = 2, [0x04] = 1, [0x05] = 8, [0x06] = 8, [0x07] = 1, [0x08] = 0, [0x09] = 8, [0x0A] = 1, [0x0C] = 8,
	[0x0D] = 5, [0x0F] = 2, [0x11] = 8, [0x19] = 8, [0x1D] = 8,
};
// The command's bytes: 1 the drive and head, then the sector's ID, the last sector, gap 3 and DTL
enum { ID_C = 2, ID_H, ID_R, ID_N, LAST_R, GAP, DTL };

static unsigned unit(const struct Upd765* f) {
	return f->command[1] & 1;
}

// A command without its MF bit is in single density, whose bytes take twice as long
static bool isSingle(const struct Upd765* f) {
	return !(f->command[0] & 0x40);
}

static unsigned head(const struct Upd765* f) {
	return f->command[1] >> 2 & 1;
}

// The command is for a drive past the two there can be
static bool absent(const struct Upd765* f, const struct Upd765Drives* d) {
	return d->four && (f->command[1] & 2);
}

// A disk turns in the drive, at its speed
static bool turns(const struct Upd765* f, const struct Upd765Drives* d, unsigned drive) {
	return f->spinning >= READY_TIME && d->heads[drive] && d->disk[drive];
}

static bool ready(const struct Upd765* f, const struct Upd765Drives* d, unsigned drive) {
	return d->wired ? d->heads[drive] != 0 : turns(f, d, drive);
}

// A drive with one head has it whatever the chip asks for
static unsigned side(const struct Upd765* f, const struct Upd765Drives* d) {
	unsigned const drive = unit(f);
	return d->heads[drive] > 1 ? head(f) : d->side[drive] & 1u;
}

// The image's cylinder that its head is over
static unsigned under(const struct Upd765* f, const struct Upd765Drives* d, unsigned drive) {
	return f->drives[drive].cylinder * (d->apart[drive] ? d->apart[drive] : 1u) / (d->between[drive] ? d->between[drive] : 1u);
}

static const struct ArqDiskTrack* track(const struct Upd765* f, const struct Upd765Drives* d) {
	unsigned const drive = unit(f);
	if (!d->disk[drive]) {
		return NULL;
	}
	return arqDiskTrack(d->disk[drive], under(f, d, drive), side(f, d));
}

// At high density its clock is twice as fast, and the disk turns 6 times where it did 5: by the disk's time, all takes 3/5 as long
static inline uint32_t chipTime(const struct Upd765* f, uint32_t time) {
	return f->high ? time / 5 * 3 : time;
}

static uint32_t byteTime(const struct Upd765* f) {
	return chipTime(f, isSingle(f) ? 2 * BYTE_TIME : BYTE_TIME);
}

static uint32_t ticks(const struct Upd765* f, const struct Upd765Drives* d, uint32_t milliseconds) {
	return chipTime(f, (uint32_t) ((uint64_t) milliseconds * 1000000 * 8000000 / (d->clock ? d->clock : 4000000)));
}

static uint16_t crcOf(uint16_t crc, uint8_t byte) {
	crc ^= (uint16_t) (byte << 8);
	for (int i = 0; i < 8; i++) {
		crc = (uint16_t) (crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1);
	}
	return crc;
}

static uint32_t sizeOf(unsigned n) {
	return 128u << (n < 8 ? n : 8);
}

void upd765Density(struct Upd765* f, bool high) {
	f->high = high;
}

void upd765Reset(struct Upd765* f) {
	uint8_t const motor = f->motor, high = f->high;
	uint32_t const angle = f->angle, spinning = f->spinning, random = f->at.random;
	uint8_t const cylinders[2] = { f->drives[0].cylinder, f->drives[1].cylinder };
	memset(f, 0, sizeof(*f));
	f->motor = motor;
	f->high = high;
	f->angle = angle;
	f->spinning = spinning;
	f->at.random = random ? random : 1;
	f->drives[0].cylinder = cylinders[0];
	f->drives[1].cylinder = cylinders[1];
}

void upd765Motor(struct Upd765* f, bool on) {
	f->motor = on;
}

static void tell(struct Upd765* f, unsigned count) {
	f->phase = PHASE_RESULT;
	f->results = (uint8_t) count;
	f->told = 0;
	f->request = REQUEST_NONE;
}

static void finish(struct Upd765* f, uint8_t st0) {
	f->st0 = (uint8_t) (st0 | (f->command[1] & 7));
	f->result[0] = f->st0;
	f->result[1] = f->st1;
	f->result[2] = f->st2;
	memcpy(f->result + 3, f->command + ID_C, 4);
	tell(f, 7);
}

static void fail(struct Upd765* f) {
	finish(f, ST0_ABNORMAL);
}

// What is written of a sector or a track, in order: writeByte has what each is
enum { SEGMENT_START = 5, SEGMENT_ID = 8, SEGMENT_GAP_2 = 10, SEGMENT_MARK = 13, SEGMENT_DATA = 14, SEGMENT_GAP_3 = 16, SEGMENT_GAP_4 = 17 };

// --- Reading ---

static void findId(struct Upd765* f) {
	f->step = STEP_ID;
	f->synced = 0;
	f->bits = 0;
	f->fields = 0;
}

// A sector is done: the next, the other side, or the end
static void nextSector(struct Upd765* f) {
	uint8_t* const c = f->command;
	bool const last = c[ID_R] == c[LAST_R];
	if (f->mode == MODE_READ_TRACK) {
		if (f->ending || f->sectorsLeft <= 1) {
			f->st1 |= f->ending ? 0 : ST1_END;
			finish(f, f->ending ? 0 : ST0_ABNORMAL);
			return;
		}
		f->sectorsLeft--;
		c[ID_R]++;
		findId(f);
		return;
	}
	bool const otherSide = last && (c[0] & 0x80) && !head(f);
	bool const stop = f->ending;
	if (otherSide) {
		// (A read that's stopped here hasn't gone there: only the ID it tells is of that side)
		c[1] |= stop ? 0 : 4;
		c[ID_H] ^= 1;
		c[ID_R] = 1;
	} else if (last && stop) {
		// (Reading both sides, what comes after the second is the next cylinder's first)
		c[ID_H] ^= c[0] >> 7;
		c[ID_C]++;
		c[ID_R] = 1;
	} else if (!last) {
		c[ID_R] = (uint8_t) (c[ID_R] + (f->mode == MODE_SCAN && c[DTL] == 2 ? 2 : 1));
	}
	if (stop) {
		finish(f, 0);
	} else if (last && !otherSide) {
		if (f->mode == MODE_SCAN) {
			f->st2 |= ST2_SCAN_FAILED;
			finish(f, 0);
		} else {
			f->st1 |= ST1_END;
			fail(f);
		}
	} else {
		f->holes = 0;
		f->sawId = 0;
		f->at.cell = UINT32_MAX;  // the head may be another
		findId(f);
	}
}

static void idRead(struct Upd765* f) {
	uint8_t* const c = f->command;
	const uint8_t* const id = f->field;
	bool const good = !f->crc;
	if (f->mode == MODE_READ_ID) {
		if (good) {
			memcpy(c + ID_C, id, 4);
			finish(f, 0);
		} else {
			f->sawId = 1;
			findId(f);
		}
		return;
	}
	f->sawId = 1;
	bool const same = !memcmp(id, c + ID_C, 4);
	if (f->mode == MODE_READ_TRACK) {
		f->st1 |= (same ? 0 : ST1_NO_DATA) | (good ? 0 : ST1_DATA_ERROR);
	} else if (!same) {
		if (id[0] != c[ID_C]) {
			f->st2 |= id[0] == 0xFF ? ST2_BAD_CYLINDER : ST2_WRONG_CYLINDER;
		}
		findId(f);
		return;
	} else if (!good) {
		f->st1 |= ST1_DATA_ERROR;
		fail(f);
		return;
	}
	f->st2 &= (uint8_t) ~(ST2_WRONG_CYLINDER | ST2_BAD_CYLINDER);
	if (f->mode == MODE_WRITE) {
		f->step = STEP_WRITE;
		f->segment = SEGMENT_GAP_2;
		f->segmentLeft = 0;
		f->chunkBytes = 0;
		f->wait = byteTime(f);
		f->moved = 0;
		f->request = REQUEST_WRITE;
		return;
	}
	f->step = STEP_MARK;
	f->synced = 0;
	f->cells = 0;
}

static void noDataMark(struct Upd765* f) {
	f->st1 |= ST1_NO_MARK;
	f->st2 |= ST2_NO_DATA_MARK;
	fail(f);
}

static uint32_t wantedBytes(const struct Upd765* f) {
	uint8_t const n = f->command[ID_N];
	return n ? sizeOf(n) : f->command[DTL] < 128 ? f->command[DTL] : 128;
}

static void markRead(struct Upd765* f, uint8_t mark) {
	bool const deleted = mark == 0xF8, wanted = (f->command[0] & 0x1F) == 0x0C;
	f->left = sizeOf(f->command[ID_N]) + 2;
	f->moved = 0;
	f->step = STEP_DATA;
	f->deleted = deleted != wanted;
	f->scanMet = ST2_SCAN_EQUAL;
	if (f->deleted) {
		f->st2 |= ST2_DELETED;
		if ((f->command[0] & 0x20) && f->mode != MODE_READ_TRACK) {
			f->deleted = 2;  // passed over
		}
	}
	if (f->mode == MODE_SCAN && f->deleted != 2) {
		f->request = REQUEST_WRITE;
	}
}

static void overrun(struct Upd765* f) {
	f->st1 |= ST1_OVERRUN;
	fail(f);
}

static void dataEnded(struct Upd765* f) {
	if ((f->request == REQUEST_READ && !f->ending) || (f->st1 & ST1_OVERRUN)) {
		overrun(f);
		return;
	}
	f->request = REQUEST_NONE;
	if (f->deleted == 2) {
		f->st2 &= (uint8_t) ~ST2_DELETED;
		nextSector(f);
		return;
	}
	if (f->crc) {
		f->st1 |= ST1_DATA_ERROR;
		f->st2 |= ST2_DATA_ERROR;
		if (f->mode != MODE_READ_TRACK) {
			fail(f);
			return;
		}
	}
	if (f->mode == MODE_SCAN && f->scanMet) {
		f->st2 |= f->scanMet & ST2_SCAN_EQUAL;
		finish(f, 0);
	} else if (f->deleted && f->mode != MODE_READ_TRACK) {
		// The sector after it isn't read
		if (f->ending) {
			nextSector(f);
		} else {
			bool const last = f->command[ID_R] == f->command[LAST_R];
			f->st1 |= last ? ST1_END : 0;
			finish(f, last ? ST0_ABNORMAL : 0);
		}
	} else {
		nextSector(f);
	}
}

static void dataByte(struct Upd765* f, uint8_t byte) {
	f->crc = crcOf(f->crc, byte);
	if (--f->left == 0) {
		dataEnded(f);
		return;
	}
	if (f->left < 2 || f->deleted == 2 || f->ending || f->moved >= wantedBytes(f)) {
		return;
	}
	if (f->mode == MODE_SCAN) {
		if (f->request) {
			overrun(f);
			return;
		}
		if (byte != f->data && byte != 0xFF && f->data != 0xFF && f->scanMet == ST2_SCAN_EQUAL) {
			unsigned const kind = f->command[0] & 0x1F;
			bool const met = (kind == 0x19 && byte < f->data) || (kind == 0x1D && byte > f->data);
			// The first byte that differs settles which is more
			f->scanMet = met ? 1 : 0;
		}
		if (++f->moved < wantedBytes(f)) {
			f->request = REQUEST_WRITE;
		}
		return;
	}
	f->moved++;
	if (f->request) {
		// The one before it still waits, so this one is lost, and the command ends for it, but only with the sector: the
		// rest of its bytes still come. (A CPC disk's check depends on both: it reads on into a long gap with interrupts
		// on, each longer than a few bytes, and must still be in it at the end.)
		f->st1 |= ST1_OVERRUN;
		return;
	}
	f->data = byte;
	f->request = REQUEST_READ;
}

static void addressMark(struct Upd765* f, uint8_t byte) {
	if (f->step == STEP_ID && byte == 0xFE) {
		f->fields = 6;
	} else if (f->step == STEP_MARK) {
		if (byte == 0xFB || byte == 0xF8) {
			markRead(f, byte);
		} else if (byte == 0xFE) {
			noDataMark(f);
		}
	}
}

// Single density: a pulse is as long as two of the disk's cells, so it takes them in pairs, wherever in a pair one is
static void readCell(struct Upd765* f, unsigned bit) {
	bool const single = isSingle(f), inField = f->step == STEP_DATA || f->fields;
	if (single) {
		if (!(f->at.cell & 1)) {
			f->half = (uint8_t) bit;
			return;
		}
		bit |= f->half;
	}
	f->crc = single && !inField ? (uint16_t) (f->crc << 1 | f->shift >> 15) : f->crc;   // (the byte before, until a mark is found)
	f->shift = (uint16_t) (f->shift << 1 | bit);
	if (f->step == STEP_MARK && !f->synced && ++f->cells > (single ? 30 * 16 : 43 * 16)) {
		noDataMark(f);
		return;
	}
	if (single && !inField) {
		// A mark is a byte with clocks missing, after a 0
		uint8_t const mark = f->crc != 0xAAAA ? 0 : f->shift == FM_ID ? 0xFE : f->shift == FM_DATA ? 0xFB : f->shift == FM_DELETED ? 0xF8 : 0;
		if (mark) {
			f->bits = 0;
			f->crc = crcOf(0xFFFF, mark);
			addressMark(f, mark);
		}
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
	uint8_t byte = 0;
	for (int i = 0; i < 8; i++) {
		byte |= (uint8_t) ((f->shift >> 2 * i & 1) << i);
	}
	if (f->step == STEP_DATA) {
		dataByte(f, byte);
	} else if (f->fields) {
		f->field[6 - f->fields] = byte;
		f->crc = crcOf(f->crc, byte);
		if (!--f->fields) {
			f->synced = 0;
			idRead(f);
		}
	} else {
		// The byte after the sync marks; the CRC takes in the three before it
		f->synced = 0;
		f->crc = crcOf(0xCDB4, byte);
		addressMark(f, byte);
	}
}

// The index hole passed
static void hole(struct Upd765* f) {
	if (f->step == STEP_ID && f->mode != MODE_FORMAT && ++f->holes >= 2) {
		f->st1 |= f->sawId ? ST1_NO_DATA : ST1_NO_MARK;
		fail(f);
	}
}

// --- Writing ---


static void flush(struct Upd765* f, const struct Upd765Drives* d) {
	if (!f->chunkBytes) {
		return;
	}
	unsigned const drive = unit(f);
	uint32_t const cells = f->chunkBytes * 8u, time = chipTime(f, cells * CELL_TIME);
	if (d->disk[drive]) {
		arqDiskWrite(d->disk[drive], under(f, d, drive), side(f, d), f->written, f->chunk, cells, time);
		f->at.cell = UINT32_MAX;
	}
	f->written = (f->written + time) % ARQ_DISK_TURN;
	f->chunkBytes = 0;
}

static void putSingle(struct Upd765* f, uint8_t byte, uint16_t mark) {
	unsigned half = mark;
	for (int i = 7; !mark && i >= 0; i--) {
		half |= (2u | (byte >> i & 1)) << 2 * i;
	}
	uint32_t cells = 0;
	for (int i = 15; i >= 0; i--) {
		cells = cells << 2 | (half >> i & 1) << 1;
	}
	for (int i = 24; i >= 0; i -= 8) {
		f->chunk[f->chunkBytes++] = (uint8_t) (cells >> i);
	}
}

static void putByte(struct Upd765* f, const struct Upd765Drives* d, uint8_t byte, uint16_t mark) {
	unsigned cells = mark;
	if (isSingle(f)) {
		f->crc = crcOf(f->crc, byte);
		putSingle(f, byte, mark);
		if (f->chunkBytes > sizeof(f->chunk) - 4) {
			flush(f, d);
		}
		return;
	}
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

static unsigned segmentLength(const struct Upd765* f) {
	bool const format = f->mode == MODE_FORMAT, single = isSingle(f);
	switch (f->segment) {
	case 0: return single ? 40 : 80;
	case 2: case 6: case 12: return 3;
	case 3: case 7: case SEGMENT_MARK: return 1;
	case 4: return single ? 26 : 50;
	case SEGMENT_ID: return 4;
	case 9: case 15: return 2;
	case SEGMENT_GAP_2: return single ? 11 : 22;
	case SEGMENT_DATA: return sizeOf(format ? f->command[2] : f->command[ID_N]);
	case SEGMENT_GAP_3: return format ? f->command[4] : 1;
	case SEGMENT_GAP_4: return UINT16_MAX;
	default: return single ? 6 : 12;
	}
}

// The byte the CPU gave, for the disk
static bool take(struct Upd765* f, const struct Upd765Drives* d, uint8_t* byte) {
	if (f->request == REQUEST_WRITE) {
		flush(f, d);
		overrun(f);
		return false;
	}
	*byte = f->data;
	return true;
}

// The byte that ends after some time from now
static void writeByte(struct Upd765* f, const struct Upd765Drives* d, uint32_t time) {
	bool const format = f->mode == MODE_FORMAT, single = isSingle(f);
	if (!f->segmentLeft) {
		f->segmentLeft = (uint16_t) segmentLength(f);
	}
	uint8_t byte = single ? 0xFF : 0x4E;
	uint16_t mark = 0;
	bool open = true;
	switch (f->segment) {
	case 1: case 5: case 11: byte = 0; break;
	case 2: byte = 0xC2, mark = 0x5224; break;
	case 3: byte = 0xFC, mark = single ? FM_INDEX : 0; break;
	case 6: case 12:
		byte = 0xA1, mark = 0x4489;
		f->crc = f->segmentLeft == 3 ? 0xFFFF : f->crc;
		break;
	case 7:
		byte = 0xFE, mark = single ? FM_ID : 0;
		f->crc = single ? 0xFFFF : f->crc;
		break;
	case SEGMENT_ID:
		if (!take(f, d, &byte)) {
			return;
		}
		f->request = f->segmentLeft > 1 || f->sectorsLeft > 1 ? REQUEST_WRITE : REQUEST_NONE;
		break;
	case 9: case 15: byte = (uint8_t) (f->crc >> 8); break;
	case SEGMENT_GAP_2: open = format; break;
	case SEGMENT_MARK:
		byte = f->deleted ? 0xF8 : 0xFB, mark = !single ? 0 : f->deleted ? FM_DELETED : FM_DATA;
		f->crc = single ? 0xFFFF : f->crc;
		break;
	case SEGMENT_DATA:
		if (format) {
			byte = f->command[5];
		} else if (f->ending == 2) {
			byte = f->data;
			f->ending = 1;
		} else if (f->ending || f->moved >= wantedBytes(f)) {
			byte = 0;
		} else {
			if (!take(f, d, &byte)) {
				return;
			}
			f->request = ++f->moved < wantedBytes(f) ? REQUEST_WRITE : REQUEST_NONE;
		}
		break;
	default: break;
	}
	if (open) {
		putByte(f, d, byte, mark);
	} else {
		f->written = (f->angle + time) % ARQ_DISK_TURN;
		f->last = 0;
	}
	if (--f->segmentLeft) {
		return;
	}
	f->segment++;
	f->segment += single && (f->segment == 2 || f->segment == 6 || f->segment == 12);   // (its marks have none before them)
	if (f->segment == SEGMENT_GAP_3 && !format) {
		f->segmentLeft = 1;
	} else if (f->segment == SEGMENT_GAP_4 && !format) {
		flush(f, d);
		nextSector(f);
	} else if ((f->segment == SEGMENT_GAP_4 || (f->segment == SEGMENT_GAP_3 && !f->command[4])) && --f->sectorsLeft) {
		f->segment = SEGMENT_START;
	} else if (f->segment == SEGMENT_GAP_3 && !f->command[4]) {
		f->segment = SEGMENT_GAP_4;
	}
}

// --- Commands ---

static void beginWrite(struct Upd765* f) {
	f->step = STEP_WRITE;
	f->segment = 0;
	f->segmentLeft = 0;
	f->chunkBytes = 0;
	f->written = 0;
	f->last = 0;
	f->wait = byteTime(f);
}

static void headDown(struct Upd765* f, const struct Upd765Drives* d) {
	if ((f->mode == MODE_WRITE || f->mode == MODE_FORMAT) && d->protect[unit(f)]) {
		f->st1 |= ST1_PROTECTED;
		fail(f);
	} else if (f->mode == MODE_FORMAT || f->mode == MODE_READ_TRACK) {
		f->step = STEP_INDEX;
	} else {
		findId(f);
	}
	f->at.cell = UINT32_MAX;
}

static void transfer(struct Upd765* f, const struct Upd765Drives* d, unsigned mode) {
	f->mode = (uint8_t) mode;
	f->phase = PHASE_EXECUTION;
	f->step = STEP_HEAD;
	f->wait = f->loaded ? 0 : ticks(f, d, 2u * (f->load ? f->load : 128));
	f->holes = f->sawId = f->ending = f->deleted = 0;
	f->request = REQUEST_NONE;
	f->at.cell = UINT32_MAX;
	if (mode == MODE_WRITE) {
		f->deleted = (f->command[0] & 0x1F) == 0x09;
	} else if (mode == MODE_READ_TRACK) {
		f->sectorsLeft = f->command[LAST_R];
	} else if (mode == MODE_FORMAT) {
		f->sectorsLeft = f->command[3];
	}
}

static void seek(struct Upd765* f, const struct Upd765Drives* d, bool recalibrate) {
	unsigned const n = unit(f);
	struct Upd765Drive* const drive = &f->drives[n];
	bool const moving = drive->steps;
	f->phase = PHASE_COMMAND;
	if (absent(f, d)) {
		drive->seeking |= ABSENT;
		drive->ended |= ABSENT;
		return;
	}
	drive->seeking |= 1;
	drive->recalibrating = recalibrate;
	drive->ended &= ABSENT;
	if (!ready(f, d, n)) {
		drive->steps = 0;
		drive->ended |= 1;
		drive->st0 = (uint8_t) (ST0_ABNORMAL | ST0_SEEK_END | ST0_NOT_READY | (f->command[1] & 3));   // (the head's bit is always 0 after a seek)
		return;
	}
	drive->st0 = (uint8_t) (ST0_SEEK_END | (f->command[1] & 3));
	drive->target = recalibrate ? 0 : f->command[2];
	if (!recalibrate) {
		f->result[3] = drive->target;   // (for a READ ID that reads none)
	}
	drive->steps = recalibrate ? 77 : (uint8_t) (drive->target > drive->present ? drive->target - drive->present : drive->present - drive->target);
	if (recalibrate) {
		drive->present = 77;
	}
	// The time to the next step runs on through a seek sent during one: a CPC loader sends its seek again and again until it has ended
	if (!moving) {
		drive->stepIn = ticks(f, d, 16u - f->stepRate);
	}
	if (!drive->steps || (recalibrate && !drive->cylinder)) {
		drive->steps = 0;
		drive->present = drive->target;
		drive->ended |= 1;
	}
}

static void senseInterrupt(struct Upd765* f) {
	for (unsigned i = 0; i < 2; i++) {
		struct Upd765Drive* const drive = &f->drives[i];
		if (drive->ended & 1) {
			f->result[0] = drive->st0;
			f->result[1] = drive->present;
			drive->ended &= ABSENT;
			drive->seeking &= ABSENT;
			tell(f, 2);
			return;
		}
	}
	for (unsigned i = 0; i < 2; i++) {
		struct Upd765Drive* const drive = &f->drives[i];
		if (drive->ended & ABSENT) {
			f->result[0] = (uint8_t) (ST0_ABNORMAL | ST0_SEEK_END | ST0_NOT_READY | 2 | i);
			f->result[1] = 0;
			drive->ended &= 1;
			drive->seeking &= 1;
			tell(f, 2);
			return;
		}
	}
	f->result[0] = ST0_INVALID;
	tell(f, 1);
}

// How long after a command the status tells of its execution. NEC gives no figure. A CPC loader first looks 51 microseconds after
// its read command and waits for the bit to be off, and some +3 ones wait for it to be on, with time to spare before the first byte.
enum { SETUP_CLOCKS = 256 };

static void execute(struct Upd765* f, const struct Upd765Drives* d) {
	static const uint8_t modes[32] = {
		[0x02] = MODE_READ_TRACK, [0x05] = MODE_WRITE, [0x06] = MODE_READ, [0x09] = MODE_WRITE, [0x0A] = MODE_READ_ID, [0x0C] = MODE_READ,
		[0x0D] = MODE_FORMAT, [0x11] = MODE_SCAN, [0x19] = MODE_SCAN, [0x1D] = MODE_SCAN,
	};
	unsigned const code = f->command[0] & 0x1F, n = unit(f);
	f->given = 0;
	switch (code) {
	case 0x03:
		f->stepRate = f->command[1] >> 4;
		f->unload = f->command[1] & 15;
		f->load = f->command[2] >> 1;
		return;
	case 0x04:
		f->st3 = absent(f, d) ? f->command[1] & 7 : (uint8_t) ((f->command[1] & 7) | (d->heads[n] > 1 && (d->disk[n] || !d->wired) ? 0x08 : 0) |
			(d->heads[n] && !f->drives[n].cylinder ? 0x10 : 0) | (ready(f, d, n) ? 0x20 : 0) | (d->heads[n] && (d->protect[n] || !d->disk[n]) ? 0x40 : 0));
		f->result[0] = f->st3;
		tell(f, 1);
		return;
	case 0x07: seek(f, d, true); return;
	case 0x0F: seek(f, d, false); return;
	case 0x08: senseInterrupt(f); return;
	default: break;
	}
	f->st1 = f->st2 = 0;
	f->left = (uint32_t) (SETUP_CLOCKS * 1000000000ull / (d->clock ? d->clock : 4000000));
	if (code == 0x0A) {
		// It names no sector, so when it reads no ID it tells the last one told, with the cylinder of any seek done since. Not of
		// a seek the drive wasn't ready for: some CPC loaders seek and read IDs until one has the cylinder they want, to wait for it
		memcpy(f->command + ID_C, f->result + 3, 4);
	}
	transfer(f, d, modes[code]);
	if (absent(f, d) || !ready(f, d, n)) {
		finish(f, ST0_ABNORMAL | ST0_NOT_READY);
	}
}

void upd765Write(struct Upd765* f, const struct Upd765Drives* d, uint8_t value) {
	if (f->phase == PHASE_EXECUTION) {
		if (f->request == REQUEST_WRITE) {
			f->data = value;
			f->request = REQUEST_NONE;
		}
		return;
	}
	if (f->phase == PHASE_RESULT) {
		return;
	}
	if (!f->given) {
		unsigned const code = value & 0x1F;
		f->wanted = lengths[code];
		if (!f->wanted && code != 0x08) {
			f->result[0] = ST0_INVALID;
			tell(f, 1);
			return;
		}
	}
	f->command[f->given++] = value;
	if (f->given > f->wanted) {
		execute(f, d);
	}
}

uint8_t upd765Read(struct Upd765* f) {
	if (f->phase == PHASE_RESULT) {
		uint8_t const value = f->result[f->told++];
		if (f->told >= f->results) {
			f->phase = PHASE_COMMAND;
			f->given = 0;
		}
		return value;
	}
	if (f->phase == PHASE_EXECUTION && f->request == REQUEST_READ) {
		f->request = REQUEST_NONE;
	}
	return f->data;
}

uint8_t upd765Status(const struct Upd765* f) {
	uint8_t const a = f->drives[0].seeking, b = f->drives[1].seeking;
	uint8_t const seeking = (uint8_t) ((a & 1) | (b & 1) << 1 | (a & ABSENT) << 1 | (b & ABSENT) << 2);
	switch (f->phase) {
	case PHASE_COMMAND: return (uint8_t) (0x80 | (f->given ? 0x10 : 0) | seeking);
	case PHASE_RESULT: return (uint8_t) (0xD0 | seeking);
	// The bit for execution comes on a little after the command, once the chip has set itself up
	default: return (uint8_t) (0x10 | (f->given ? 0x20 : 0) | (f->request ? 0x80 : 0) | (f->request == REQUEST_WRITE ? 0 : 0x40) | seeking);
	}
}

void upd765Tc(struct Upd765* f) {
	if (f->phase == PHASE_EXECUTION) {
		// A byte that the CPU has given and the disk hasn't come to yet is still written
		f->ending = f->step == STEP_WRITE && f->mode == MODE_WRITE && f->request == REQUEST_NONE && f->moved < wantedBytes(f) ? 2 : 1;
		f->request = REQUEST_NONE;
	}
}

bool upd765Interrupt(const struct Upd765* f) {
	return (f->phase == PHASE_EXECUTION && f->request) || (f->phase == PHASE_RESULT && !f->told && f->results == 7) ||
		f->drives[0].ended || f->drives[1].ended;
}

// --- Time ---

static void runSeek(struct Upd765* f, const struct Upd765Drives* d, struct Upd765Drive* drive, uint32_t time) {
	while (drive->steps) {
		if (drive->stepIn > time) {
			drive->stepIn -= time;
			return;
		}
		time -= drive->stepIn;
		drive->stepIn = ticks(f, d, 16u - f->stepRate);
		drive->steps--;
		if (drive->target > drive->present) {
			drive->present++;
			drive->cylinder = (uint8_t) (drive->cylinder + (drive->cylinder + 1 < d->cylinders));
		} else {
			drive->present--;
			drive->cylinder = (uint8_t) (drive->cylinder - (drive->cylinder > 0));
		}
		if (drive->recalibrating && !drive->cylinder) {
			drive->steps = 0;
			drive->present = 0;
		} else if (drive->recalibrating && !drive->steps) {
			drive->st0 |= ST0_ABNORMAL | ST0_CHECK;
			drive->present = 0;
		}
		drive->ended = (uint8_t) ((drive->ended & ABSENT) | !drive->steps);
	}
}

// How long a command goes on before it needs looking at again, up to time
static uint32_t runTransfer(struct Upd765* f, const struct Upd765Drives* d, uint32_t time) {
	switch (f->step) {
	case STEP_HEAD:
		if (f->wait > time) {
			f->wait -= time;
			return time;
		}
		time = f->wait;
		f->wait = 0;
		headDown(f, d);
		return time;
	case STEP_INDEX: {
		uint32_t const toHole = ARQ_DISK_TURN - f->angle;
		if (toHole > time) {
			return time;
		}
		if (f->mode == MODE_FORMAT) {
			beginWrite(f);
			f->request = REQUEST_WRITE;
		} else {
			f->at.cell = UINT32_MAX;
			findId(f);
		}
		return toHole;
	}
	case STEP_WRITE: {
		uint32_t const toHole = ARQ_DISK_TURN - f->angle;
		if (f->mode == MODE_FORMAT && toHole <= time && toHole <= f->wait) {
			// The track ends at the hole, whatever is being written
			flush(f, d);
			finish(f, 0);
			return toHole;
		}
		if (f->wait > time) {
			f->wait -= time;
			return time;
		}
		time = f->wait;
		f->wait = byteTime(f);
		writeByte(f, d, time);
		return time;
	}
	default: break;
	}
	const struct ArqDiskTrack* const t = track(f, d);
	if (f->at.cell == UINT32_MAX) {
		arqDiskSeek(t, &f->at, f->angle);
	}
	unsigned const same = arqDiskHigh(d->disk[unit(f)]) == (bool) f->high;
	uint32_t at = f->angle;
	while (f->phase == PHASE_EXECUTION && f->step != STEP_WRITE && f->at.cell != UINT32_MAX) {
		uint32_t ends = arqDiskTime(t, f->at.zone, f->at.cell + 1);
		if (ends > f->angle + time) {
			return time;
		}
		unsigned const bit = arqDiskNext(t, &f->at, &ends) & same;   // (cells of the other density don't look like any)
		at = ends;
		readCell(f, bit);
		if (ends == ARQ_DISK_TURN) {
			if (f->phase == PHASE_EXECUTION) {
				hole(f);
			}
			break;
		}
		if (d->quick && f->step == STEP_MARK) {
			break;  // (the ID's found: at the disk's own pace from here)
		}
	}
	// (a spoilt state can have the head behind the disk)
	return at > f->angle ? at - f->angle : 0;
}

// A protected track's image can have several sectors longer than a turn, which leaves its cells closer together than a drive
// has them. Such a track turns more slowly instead, for its bytes to come at their own pace.
static uint32_t cellsFor(const struct Upd765* f, const struct Upd765Drives* d) {
	const struct ArqDiskTrack* const t = f->phase == PHASE_EXECUTION && f->step != STEP_WRITE ? track(f, d) : NULL;
	return t && t->count > TRACK_MOST && !arqDiskHigh(d->disk[unit(f)]) ? t->count : TRACK_CELLS;
}

void upd765Run(struct Upd765* f, const struct Upd765Drives* d, uint32_t time) {
	if (f->phase == PHASE_EXECUTION && !f->given) {
		if (f->step == STEP_DATA) {
			f->given = 1;  // (a state from before this was kept, whose left is bytes)
		} else {
			f->left -= f->left < time ? f->left : time;
			f->given = !f->left;
		}
	}
	time += f->high ? time / 5 : 0;
	while (time) {
		// Never past more than one index hole at once
		bool const waits = f->phase == PHASE_EXECUTION && (f->step == STEP_HEAD || f->step == STEP_ID || f->step == STEP_INDEX);
		uint32_t const speed = d->quick && waits ? QUICK : 1;
		uint32_t const cells = speed > 1 ? TRACK_CELLS : cellsFor(f, d);
		uint32_t part = time < ARQ_DISK_TURN / 2 / speed ? time * speed : ARQ_DISK_TURN / 2;
		part = cells > TRACK_CELLS ? (uint32_t) (((uint64_t) part * TRACK_CELLS + cells - 1) / cells) : part;
		if (f->phase == PHASE_EXECUTION) {
			if (!ready(f, d, unit(f))) {
				finish(f, ST0_ABNORMAL | ST0_NOT_READY);
			} else if (turns(f, d, unit(f))) {
				part = runTransfer(f, d, part);
				f->given |= f->request != REQUEST_NONE;
				f->loaded = ticks(f, d, 16u * (f->unload ? f->unload : 16));
			}
		} else {
			f->loaded -= f->loaded < part ? f->loaded : part;
		}
		uint32_t const passed = cells > TRACK_CELLS ? (uint32_t) ((uint64_t) part * cells / TRACK_CELLS) : (part + speed - 1) / speed;
		runSeek(f, d, &f->drives[0], d->quick ? passed * QUICK : part);
		runSeek(f, d, &f->drives[1], d->quick ? passed * QUICK : part);
		if (f->motor) {
			f->angle = (f->angle + part) % ARQ_DISK_TURN;
			uint32_t const faster = d->quick && f->spinning < READY_TIME ? passed * QUICK : part;
			f->spinning = f->spinning + faster < FULL_SPEED ? f->spinning + faster : FULL_SPEED;
		} else if (f->spinning) {
			f->angle = (f->angle + part) % ARQ_DISK_TURN;
			f->spinning -= f->spinning < part ? f->spinning : part;
		}
		time -= passed < time ? passed : time;
		for (unsigned i = 0; i < 2; i++) {
			// Between commands the chip polls the drives, and tells of one that became ready or stopped being
			struct Upd765Drive* const drive = &f->drives[i];
			uint8_t const now = ready(f, d, i);
			if (!d->unpolled && f->phase == PHASE_COMMAND && !f->given && now != drive->ready && !(drive->seeking & 1)) {
				drive->ready = now;
				drive->ended |= 1;
				drive->st0 = (uint8_t) (ST0_READY_CHANGED | (now ? 0 : ST0_NOT_READY) | i);
			}
		}
	}
}

void upd765Changed(struct Upd765* f, const struct Upd765Drives* d) {
	(void) d;
	f->at.cell = UINT32_MAX;
}

void upd765Loaded(struct Upd765* f, const struct Upd765Drives* d) {
	f->high &= 1;
	f->half &= 1;
	f->angle %= ARQ_DISK_TURN;
	f->written %= ARQ_DISK_TURN;
	f->spinning = f->spinning < FULL_SPEED ? f->spinning : FULL_SPEED;
	f->at.random = f->at.random ? f->at.random : 1;
	bool good = f->phase <= PHASE_RESULT && f->step <= STEP_WRITE && f->mode <= MODE_SCAN && f->given <= 8 && f->wanted <= 8 &&
		(f->phase != PHASE_RESULT || (f->results <= 7 && f->told < f->results)) && f->fields <= 6 && f->bits < 16 &&
		f->segment <= SEGMENT_GAP_4 && f->chunkBytes < sizeof(f->chunk) && !(f->chunkBytes & 1) &&
		(f->phase != PHASE_EXECUTION || f->step != STEP_DATA || f->left) && f->stepRate < 16;
	for (unsigned i = 0; i < 2; i++) {
		f->drives[i].cylinder = (uint8_t) (f->drives[i].cylinder < ARQ_DISK_CYLINDERS ? f->drives[i].cylinder : 0);
	}
	if (!good) {
		upd765Reset(f);
	} else if (f->phase == PHASE_EXECUTION && f->at.cell != UINT32_MAX) {   // (each command finds it anew)
		const struct ArqDiskTrack* const t = track(f, d);
		if (t) {
			arqDiskLoaded(t, &f->at);
		}
	}
}
