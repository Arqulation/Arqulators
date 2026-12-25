/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_I8271_H
#define ARQULATORS_I8271_H

// Intel's 8271 floppy disk controller, single density only, for the BBC Micro and any other machine with one. It has
// no DMA here: each byte is asked for with the interrupt pin, as Acorn wired it. It reads and writes a disk's cells
// (disk.h), so a protected track is as it is on the disk.
//
// struct I8271 is a save state's: nothing in it points outside. Not here: the scan commands, which find nothing.

#include "disk.h"

struct I8271Drives {
	struct ArqDisk* disk[2];    // NULL with no disk in
	bool protect[2];            // the disk's write-protect notch is covered
};

struct I8271 {
	uint8_t command, params[5], wanted, got;   // a command, and how many parameters it takes and has
	uint8_t busy, irq, drq, full, result, data;
	uint8_t output;             // the drive control output: bit 7 selects drive 1, bit 6 drive 0, bit 5 the side, bit 3 the head
	uint8_t mode, scan[3];
	uint8_t stepTime, settleTime, loadTime;    // SPECIFY's, in 2 ms, 2 ms and 8 ms
	uint8_t track[2], bad[2][2];               // where it thinks each drive's head is, and each side's bad tracks
	uint8_t cylinder[2];                       // and where it is
	uint8_t step, holes, sector, count, deleted, off, bits, fields, mark;
	uint8_t field[6];
	uint32_t shift;
	uint16_t crc, left, segmentLeft, chunkBytes;
	uint8_t segment;
	uint32_t angle, wait, written;
	uint8_t chunk[1024];
	struct ArqDiskAt at;
};

void i8271Reset(struct I8271* f);
// Runs it, and the disks, for some nanoseconds.
void i8271Run(struct I8271* f, const struct I8271Drives* d, uint32_t time);
// Its registers: 0 status and command, 1 result and parameter, 2 (written) reset; and the data, read or written with DACK.
uint8_t i8271Read(struct I8271* f, unsigned r);
void i8271Write(struct I8271* f, const struct I8271Drives* d, unsigned r, uint8_t value);
uint8_t i8271ReadData(struct I8271* f);
void i8271WriteData(struct I8271* f, uint8_t value);
static inline bool i8271Irq(const struct I8271* f) {
	return f->irq;
}
// After a disk is changed, and after a save state is put back.
void i8271Changed(struct I8271* f);
void i8271Loaded(struct I8271* f, const struct I8271Drives* d);

#endif
