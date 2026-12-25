/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "i8271.h"

#include <string.h>

enum { STEP_IDLE, STEP_SEEK, STEP_ID, STEP_MARK, STEP_DATA, STEP_INDEX, STEP_WRITE, STEP_FORMAT, STEPS };
// A single-density byte, its cells' length as arqDiskWrite takes them, and cells to a byte
enum { BYTE_TIME = 64000, CELL_TIME = 2000, BYTE_CELLS = 32, MILLISECOND = 1000000 };
enum { NOWHERE = UINT32_MAX };
// The result register's
enum {
	RESULT_GOOD = 0x00, RESULT_LATE = 0x0A, RESULT_ID_CRC = 0x0C, RESULT_DATA_CRC = 0x0E, RESULT_NOT_READY = 0x10,
	RESULT_PROTECTED = 0x12, RESULT_NOT_FOUND = 0x18, RESULT_DELETED = 0x20,
};
enum {
	CMD_WRITE = 0x0A, CMD_READ = 0x12, CMD_READ_ID = 0x1B, CMD_VERIFY = 0x1E, CMD_FORMAT = 0x23, CMD_SEEK = 0x29, CMD_STATUS = 0x2C,
	CMD_SPECIFY = 0x35, CMD_WRITE_REGISTER = 0x3A, CMD_READ_REGISTER = 0x3D,
};
// The marks' cells, each with clock bits missing: FE an ID's, FB data's, F8 deleted data's
// and the end of the zeros before one, without which it's only noise
enum { SYNC = 0xAA };
enum { MARK_ID = 0xF57E, MARK_DATA = 0xF56F, MARK_DELETED = 0xF56A };

static int drive(const struct I8271* f) {
	return f->output & 0x40 ? 0 : f->output & 0x80 ? 1 : -1;
}

static struct ArqDisk* disk(const struct I8271* f, const struct I8271Drives* d) {
	int const n = drive(f);
	return n < 0 ? NULL : d->disk[n];
}

static unsigned side(const struct I8271* f) {
	return f->output >> 5 & 1;
}

static uint16_t crcOf(uint16_t crc, uint8_t byte) {
	crc ^= (uint16_t) (byte << 8);
	for (int i = 0; i < 8; i++) {
		crc = (uint16_t) (crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1);
	}
	return crc;
}

static void finish(struct I8271* f, uint8_t result) {
	f->busy = f->drq = 0;
	f->step = STEP_IDLE;
	f->result = result;
	f->full = f->irq = 1;
}

// An answer there at once, without an interrupt
static void answer(struct I8271* f, uint8_t result) {
	f->busy = 0;
	f->result = result;
	f->full = 1;
}

static unsigned kind(const struct I8271* f) { return f->command & 0x3F; }
static bool writes(const struct I8271* f) { return kind(f) >= 0x0A && kind(f) <= 0x0F; }
static bool verifies(const struct I8271* f) { return kind(f) == 0x1E || kind(f) == 0x1F || kind(f) < 0x0A; }
static bool one(const struct I8271* f) {
	unsigned const k = kind(f);
	return k == 0x0A || k == 0x0E || k == 0x12 || k == 0x16 || k == 0x1E;
}

static void findId(struct I8271* f) {
	f->step = STEP_ID;
	f->fields = f->bits = f->off = 0;
	f->shift = 0;
	f->at.cell = NOWHERE;
}

static void startSeek(struct I8271* f) {
	int const n = drive(f);
	f->step = STEP_SEEK;
	f->wait = f->loadTime && !(f->output & 8) ? f->loadTime * 8u * MILLISECOND : MILLISECOND / 10;
	f->output |= 8;
	f->off = 0;  // no step taken yet
	if (n >= 0 && !f->params[0] && kind(f) == CMD_SEEK) {
		f->track[n] = 0xFF;  // to track 0, wherever it is
	}
}

static void begin(struct I8271* f, const struct I8271Drives* d) {
	unsigned const k = kind(f);
	const uint8_t* const p = f->params;
	switch (k) {
	case CMD_SPECIFY:
		if (p[0] == 0x0D) {
			f->stepTime = p[1];
			f->settleTime = p[2];
			f->loadTime = p[3] & 15;
		} else if (p[0] == 0x10 || p[0] == 0x18) {
			unsigned const n = p[0] >> 3 & 1;
			f->bad[n][0] = p[1];
			f->bad[n][1] = p[2];
			f->track[n] = p[3];
		}
		f->busy = 0;
		return;
	case CMD_WRITE_REGISTER:
		switch (p[0]) {
		case 0x06: f->scan[0] = p[1]; break;
		case 0x13: f->scan[1] = p[1]; break;
		case 0x14: f->scan[2] = p[1]; break;
		case 0x10: case 0x11: f->bad[0][p[0] & 1] = p[1]; break;
		case 0x18: case 0x19: f->bad[1][p[0] & 1] = p[1]; break;
		case 0x12: f->track[0] = p[1]; break;
		case 0x1A: f->track[1] = p[1]; break;
		case 0x17: f->mode = p[1]; break;
		case 0x23: f->output = p[1]; break;
		}
		f->busy = 0;
		return;
	case CMD_READ_REGISTER: {
		uint8_t v = 0;
		switch (p[0]) {
		case 0x06: v = f->scan[0]; break;
		case 0x13: v = f->scan[1]; break;
		case 0x14: v = f->scan[2]; break;
		case 0x10: case 0x11: v = f->bad[0][p[0] & 1]; break;
		case 0x18: case 0x19: v = f->bad[1][p[0] & 1]; break;
		case 0x12: v = f->track[0]; break;
		case 0x1A: v = f->track[1]; break;
		case 0x17: v = f->mode; break;
		case 0x23: v = f->output; break;
		}
		answer(f, v);
		return;
	}
	case CMD_STATUS: {
		int const n = drive(f);
		uint8_t v = 0x80;
		if (n >= 0) {
			v |= d->disk[n] ? n ? 0x40 : 0x04 : 0;
			v |= d->disk[n] && d->protect[n] ? 0x08 : 0;
			v |= !f->cylinder[n] ? 0x02 : 0;
			v |= d->disk[n] && f->angle < 4 * MILLISECOND ? 0x10 : 0;
		}
		answer(f, v);
		return;
	}
	}
	if (k != CMD_SEEK && !disk(f, d)) {
		finish(f, RESULT_NOT_READY);
		return;
	}
	if ((writes(f) || k == CMD_FORMAT) && d->protect[drive(f)]) {
		finish(f, RESULT_PROTECTED);
		return;
	}
	f->sector = p[1];
	f->count = k == CMD_READ_ID ? p[2] : one(f) ? 1 : p[2] & 31;
	f->deleted = f->holes = 0;
	startSeek(f);
}

// --- Reading

static void give(struct I8271* f, uint8_t byte) {
	if (f->drq) {
		finish(f, RESULT_LATE);
		return;
	}
	f->data = byte;
	f->drq = f->irq = 1;
}

static uint16_t length(const struct I8271* f) {
	return (uint16_t) (one(f) ? 128 : 128u << (f->params[2] >> 5));
}

static void beginWriting(struct I8271* f, unsigned step) {
	f->step = (uint8_t) step;
	f->segment = 0;
	f->segmentLeft = 0;
	f->chunkBytes = 0;
	f->wait = BYTE_TIME;
}

static void idRead(struct I8271* f) {
	if (kind(f) == CMD_READ_ID) {
		if (!f->count || !--f->count) {
			finish(f, RESULT_GOOD);
		}
		return;
	}
	if (f->field[0] != f->params[0] || f->field[2] != f->sector) {
		return;
	}
	if (f->crc) {
		finish(f, RESULT_ID_CRC);
		return;
	}
	f->left = length(f);
	if (writes(f)) {
		f->drq = f->irq = 1;
		beginWriting(f, STEP_WRITE);
		return;
	}
	f->step = STEP_MARK;
	f->mark = 0;
}

static void sectorDone(struct I8271* f) {
	f->sector++;
	f->holes = 0;
	if (--f->count) {
		findId(f);
	} else {
		finish(f, f->deleted ? RESULT_DELETED : RESULT_GOOD);
	}
}

static void readByte(struct I8271* f, uint8_t byte) {
	f->crc = crcOf(f->crc, byte);
	if (f->step == STEP_DATA) {
		if (f->left > 2) {
			// (Deleted data is passed over, unless it was asked for)
			bool const skip = verifies(f) || (f->mark == 0xF8 && kind(f) < 0x16);
			if (!skip) {
				give(f, byte);
			}
		}
		if (f->step == STEP_DATA && !--f->left) {
			if (f->crc) {
				finish(f, RESULT_DATA_CRC | (f->deleted ? RESULT_DELETED : 0));
			} else {
				sectorDone(f);
			}
		}
		return;
	}
	unsigned const nth = 6u - f->fields;
	f->field[nth] = byte;
	if (kind(f) == CMD_READ_ID && nth < 4) {
		give(f, byte);
	}
	if (f->step == STEP_ID && !--f->fields) {
		idRead(f);
	}
}

// Each of a byte's sixteen cells of 4 microseconds, a clock and a bit by turns, is two of the disk's
static void readCell(struct I8271* f, unsigned bit) {
	f->off = bit ? 0 : f->off ^ 1;
	if (f->off) {
		return;
	}
	f->shift = f->shift << 1 | bit;
	if (f->step == STEP_DATA || f->fields) {
		if (++f->bits == 16) {
			f->bits = 0;
			uint8_t byte = 0;
			for (int i = 0; i < 8; i++) {
				byte |= (uint8_t) ((f->shift >> 2 * i & 1) << i);
			}
			readByte(f, byte);
		}
	} else if ((f->shift & 0xFFFFFF) == (SYNC << 16 | MARK_ID)) {
		// (One where a data mark should be starts the search again)
		f->step = STEP_ID;
		f->fields = 6;
		f->bits = 0;
		f->crc = crcOf(0xFFFF, 0xFE);
	} else if (f->step == STEP_MARK && ((f->shift & 0xFFFFFF) == (SYNC << 16 | MARK_DATA) || (f->shift & 0xFFFFFF) == (SYNC << 16 | MARK_DELETED))) {
		f->mark = (uint16_t) f->shift == MARK_DATA ? 0xFB : 0xF8;
		f->deleted |= f->mark == 0xF8;
		f->crc = crcOf(0xFFFF, f->mark);
		f->bits = 0;
		f->left += 2;
		f->step = STEP_DATA;
	}
}

// --- Writing

static void flush(struct I8271* f, const struct I8271Drives* d) {
	if (!f->chunkBytes) {
		return;
	}
	uint32_t const cells = f->chunkBytes * 8u, time = cells * CELL_TIME;
	if (disk(f, d)) {
		arqDiskWrite(disk(f, d), f->cylinder[drive(f)], side(f), f->written, f->chunk, cells, time);
	}
	f->written = (f->written + time) % ARQ_DISK_TURN;
	f->chunkBytes = 0;
	f->at.cell = NOWHERE;
}

static void putByte(struct I8271* f, const struct I8271Drives* d, uint8_t byte, uint16_t mark) {
	unsigned half = mark;
	for (int i = 7; !mark && i >= 0; i--) {
		half = half << 2 | 2 | (byte >> i & 1);
	}
	f->crc = crcOf(f->crc, byte);
	uint32_t cells = 0;
	for (int i = 15; i >= 0; i--) {
		cells = cells << 2 | (half >> i & 1) << 1;
	}
	for (int i = 24; i >= 0; i -= 8) {
		f->chunk[f->chunkBytes++] = (uint8_t) (cells >> i);
	}
	if (f->chunkBytes == sizeof(f->chunk)) {
		flush(f, d);
	}
}

enum { PART_GAP, PART_ZEROS, PART_MARK, PART_DATA, PART_CRC, PART_AFTER };

static void sectorByte(struct I8271* f, const struct I8271Drives* d) {
	static const uint8_t lengths[] = { 11, 6, 1, 0, 2, 1 };
	if (!f->segmentLeft) {
		f->segmentLeft = f->segment == PART_DATA ? f->left : lengths[f->segment];
	}
	switch (f->segment) {
	case PART_GAP:
		f->written = f->angle;
		break;
	case PART_ZEROS:
		putByte(f, d, 0, 0);
		break;
	case PART_MARK: {
		bool const deleted = kind(f) >= 0x0E;
		f->crc = 0xFFFF;
		putByte(f, d, deleted ? 0xF8 : 0xFB, deleted ? MARK_DELETED : MARK_DATA);
		break;
	}
	case PART_DATA:
		if (f->drq) {
			flush(f, d);
			finish(f, RESULT_LATE);
			return;
		}
		putByte(f, d, f->data, 0);
		if (f->segmentLeft > 1) {
			f->drq = f->irq = 1;
		}
		break;
	case PART_CRC:
		putByte(f, d, (uint8_t) (f->crc >> 8), 0);
		break;
	default:
		putByte(f, d, 0xFF, 0);
		break;
	}
	if (--f->segmentLeft || f->segment++ < PART_AFTER) {
		return;
	}
	flush(f, d);
	sectorDone(f);
}

// FORMAT: gap 1, then for each sector its ID's four bytes, asked for in the gap before, and a field of E5s; then to the hole
enum { TRACK_GAP1, TRACK_ZEROS, TRACK_ID, TRACK_FIELD, TRACK_ID_CRC, TRACK_GAP2, TRACK_ZEROS2, TRACK_MARK, TRACK_DATA, TRACK_CRC, TRACK_GAP3, TRACK_REST };

static void trackByte(struct I8271* f, const struct I8271Drives* d) {
	const uint8_t* const p = f->params;
	if (!f->segmentLeft) {
		uint16_t const lengths[] = { p[4], 6, 1, 4, 2, 11, 6, 1, length(f), 2, p[1], UINT16_MAX };
		while (!(f->segmentLeft = lengths[f->segment])) {
			f->segment++;
		}
	}
	switch (f->segment) {
	case TRACK_ZEROS:
		if (f->segmentLeft == 1) {
			f->drq = f->irq = 1;
		}
		// fall through
	case TRACK_ZEROS2:
		putByte(f, d, 0, 0);
		break;
	case TRACK_ID:
		f->crc = 0xFFFF;
		putByte(f, d, 0xFE, MARK_ID);
		break;
	case TRACK_FIELD:
		if (f->drq) {
			flush(f, d);
			finish(f, RESULT_LATE);
			return;
		}
		putByte(f, d, f->data, 0);
		if (f->segmentLeft > 1) {
			f->drq = f->irq = 1;
		}
		break;
	case TRACK_MARK:
		f->crc = 0xFFFF;
		putByte(f, d, 0xFB, MARK_DATA);
		break;
	case TRACK_DATA:
		putByte(f, d, 0xE5, 0);
		break;
	case TRACK_ID_CRC: case TRACK_CRC:
		putByte(f, d, (uint8_t) (f->crc >> 8), 0);
		break;
	default:
		putByte(f, d, 0xFF, 0);
		break;
	}
	if (--f->segmentLeft) {
		return;
	}
	if (f->segment == TRACK_GAP3 || (f->segment == TRACK_CRC && !p[1])) {
		f->segment = f->count && --f->count ? TRACK_ZEROS : TRACK_REST;
	} else if (f->segment < TRACK_REST) {
		f->segment++;
	}
}

// --- Time

static void seekStep(struct I8271* f, const struct I8271Drives* d) {
	int const n = drive(f);
	uint8_t const to = f->params[0];
	if (n < 0) {
		finish(f, RESULT_NOT_READY);
		return;
	}
	if (f->track[n] == 0xFF && !f->cylinder[n]) {
		f->track[n] = 0;
	}
	if (f->track[n] != to) {
		if (f->track[n] != 0xFF && f->track[n] < to) {
			f->track[n]++;
			f->cylinder[n] += f->cylinder[n] < ARQ_DISK_CYLINDERS - 1;
		} else {
			f->track[n] -= f->track[n] != 0xFF;
			f->cylinder[n] -= f->cylinder[n] > 0;
		}
		f->off = 1;
		f->wait = (f->stepTime ? f->stepTime : 1) * 2u * MILLISECOND;
		return;
	}
	if (f->off) {
		f->off = 0;
		f->wait = f->settleTime * 2u * MILLISECOND + 1;
		return;
	}
	unsigned const k = kind(f);
	if (k == CMD_SEEK) {
		finish(f, RESULT_GOOD);
	} else if (!disk(f, d)) {
		finish(f, RESULT_NOT_READY);
	} else if (k == CMD_FORMAT || k == CMD_READ_ID) {
		f->step = STEP_INDEX;
	} else {
		findId(f);
	}
}

static void hole(struct I8271* f, const struct I8271Drives* d) {
	switch (f->step) {
	case STEP_INDEX:
		if (kind(f) == CMD_FORMAT) {
			f->written = 0;
			beginWriting(f, STEP_FORMAT);
		} else {
			f->holes = 0;
			findId(f);
		}
		break;
	case STEP_FORMAT:
		flush(f, d);
		finish(f, RESULT_GOOD);
		break;
	case STEP_ID: case STEP_MARK:
		if (++f->holes >= 3) {
			finish(f, RESULT_NOT_FOUND);
		}
		break;
	}
}

void i8271Run(struct I8271* f, const struct I8271Drives* d, uint32_t time) {
	while (time) {
		uint32_t part = ARQ_DISK_TURN - f->angle;
		part = time < part ? time : part;
		bool const waits = f->step == STEP_SEEK || f->step == STEP_WRITE || f->step == STEP_FORMAT;
		bool due = false;
		if (waits) {
			due = f->wait <= part;
			part = due ? f->wait : part;
			f->wait -= part;
		} else if (f->step == STEP_ID || f->step == STEP_MARK || f->step == STEP_DATA) {
			struct ArqDisk* const in = disk(f, d);
			if (!in) {
				finish(f, RESULT_NOT_READY);
				continue;
			}
			const struct ArqDiskTrack* const t = arqDiskTrack(in, f->cylinder[drive(f)], side(f));
			if (f->at.cell == NOWHERE) {
				arqDiskSeek(t, &f->at, f->angle);
			}
			uint32_t const until = f->angle + part;
			while ((f->step == STEP_ID || f->step == STEP_MARK || f->step == STEP_DATA) && f->at.cell != NOWHERE) {
				uint32_t ends = arqDiskTime(t, f->at.zone, f->at.cell + 1);
				if (ends > until) {
					break;
				}
				readCell(f, arqDiskNext(t, &f->at, &ends));
				if (ends >= ARQ_DISK_TURN) {
					break;
				}
			}
		}
		time -= part;
		f->angle += part;
		if (due) {
			if (f->step == STEP_SEEK) {
				seekStep(f, d);
			} else {
				f->wait = BYTE_TIME;
				if (f->step == STEP_WRITE) {
					sectorByte(f, d);
				} else {
					trackByte(f, d);
				}
			}
		}
		if (f->angle >= ARQ_DISK_TURN) {
			f->angle = 0;
			hole(f, d);
		}
	}
}

// --- The registers

void i8271Reset(struct I8271* f) {
	struct I8271 const old = *f;
	memset(f, 0, sizeof(*f));
	// The heads, and the disks going round, stay where they are
	memcpy(f->cylinder, old.cylinder, sizeof(f->cylinder));
	f->angle = old.angle;
	f->at.cell = NOWHERE;
	f->at.random = old.at.random ? old.at.random : 1;
	f->mode = 0xC0;
	memset(f->bad, 0xFF, sizeof(f->bad));
}

uint8_t i8271Read(struct I8271* f, unsigned r) {
	if (r & 1) {
		uint8_t const v = f->full ? f->result : 0;
		f->irq = f->full = 0;
		return v;
	}
	return f->busy << 7 | f->full << 4 | f->irq << 3 | f->drq << 2;
}

void i8271Write(struct I8271* f, const struct I8271Drives* d, unsigned r, uint8_t v) {
	if (r == 2) {
		if (v & 1) {
			i8271Reset(f);
		}
		return;
	}
	if (!r) {
		if (f->busy) {
			return;
		}
		f->command = v;
		f->busy = 1;
		f->irq = f->full = f->got = 0;
		switch (kind(f)) {
		case CMD_STATUS: f->wanted = 0; break;
		case CMD_SEEK: case CMD_READ_REGISTER: f->wanted = 1; break;
		case CMD_WRITE_REGISTER: case 0x0A: case 0x0E: case 0x12: case 0x16: case 0x1E: f->wanted = 2; break;
		case CMD_SPECIFY: f->wanted = 4; break;
		case CMD_FORMAT: case 0x00: case 0x04: f->wanted = 5; break;
		default: f->wanted = 3; break;
		}
		// (A command to neither drive leaves them as they were)
		if (v & 0xC0 && kind(f) != CMD_SPECIFY && kind(f) != CMD_WRITE_REGISTER && kind(f) != CMD_READ_REGISTER) {
			if ((f->output ^ v) & 0xC0) {
				f->output &= (uint8_t) ~8;
			}
			f->output = (uint8_t) ((f->output & 0x3F) | (v & 0xC0));
		}
	} else if (f->busy && f->got < f->wanted) {
		f->params[f->got++] = v;
	} else {
		return;
	}
	if (f->got == f->wanted) {
		begin(f, d);
	}
}

uint8_t i8271ReadData(struct I8271* f) {
	if (f->drq) {
		f->drq = f->irq = 0;
	}
	return f->data;
}

void i8271WriteData(struct I8271* f, uint8_t v) {
	f->data = v;
	if (f->drq) {
		f->drq = f->irq = 0;
	}
}

void i8271Changed(struct I8271* f) {
	f->at.cell = NOWHERE;
}

void i8271Loaded(struct I8271* f, const struct I8271Drives* d) {
	f->wanted = f->wanted < 5 ? f->wanted : 5;
	f->got = f->got < f->wanted ? f->got : f->wanted;
	f->step = f->step < STEPS ? f->step : STEP_IDLE;
	f->fields = f->fields < 6 ? f->fields : 6;
	f->bits &= 15;
	f->off &= 1;
	f->busy = !!f->busy;
	f->irq = !!f->irq;
	f->drq = !!f->drq;
	f->full = !!f->full;
	// (What's left of a command that's over stays as it is: the next begins these again)
	unsigned const parts = f->step == STEP_FORMAT ? TRACK_REST : f->step == STEP_WRITE ? PART_AFTER : UINT8_MAX;
	f->segment = f->segment < parts ? f->segment : (uint8_t) parts;
	f->chunkBytes = f->chunkBytes < sizeof(f->chunk) ? f->chunkBytes & ~3u : 0;
	f->angle %= ARQ_DISK_TURN;
	f->written %= ARQ_DISK_TURN;
	f->left += f->step == STEP_DATA && !f->left;
	for (int i = 0; i < 2; i++) {
		f->cylinder[i] = f->cylinder[i] < ARQ_DISK_CYLINDERS ? f->cylinder[i] : ARQ_DISK_CYLINDERS - 1;
	}
	f->at.random = f->at.random ? f->at.random : 1;
	if (f->at.cell != NOWHERE && (f->step == STEP_ID || f->step == STEP_MARK || f->step == STEP_DATA)) {
		if (disk(f, d)) {
			arqDiskLoaded(arqDiskTrack(disk(f, d), f->cylinder[drive(f)], side(f)), &f->at);
		} else {
			f->at.cell = NOWHERE;
		}
	}
}
