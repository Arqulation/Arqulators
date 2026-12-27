/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_WD179X_H
#define ARQULATORS_WD179X_H

// Western Digital's floppy disk controllers: the FD1793 and WD2793, and their small relations the WD1770,
// WD1772 and WD1773. After the WD279X-02 and WD177X-00 data sheets (Storage Management Products Handbook,
// 1986). They read and write the cells of disk.h's tracks, so a sector is where the disk
// turns it to and a damaged one fails as it does on the chip.
//
// The machine runs it to the present before each access (wd179xRun), chooses the drive and side, and turns
// the motor, which the WD1770 and WD1772 do themselves. struct Wd179x is a save state's: nothing in it points
// outside.

#include "disk.h"

enum Wd179xKind { WD179X_2793, WD179X_1770, WD179X_1772, WD179X_1773 };
enum { WD179X_NO_DRIVE = 2 };

struct Wd179xDrives {
	struct ArqDisk* disk[2];    // NULL with no disk in
	bool protect[2];            // the disk's write-protect hole is open
	uint8_t heads[2];           // how many the drive has: 0 without a drive
	uint8_t cylinders;          // how far its head goes
	uint8_t kind;               // enum Wd179xKind
	bool alwaysReady;           // the board ties the READY pin
	bool quick;                 // not as the machine is: its waits, for the motor, the head and the wanted sector to
	                            // come round, take a sixteenth of their time. A sector's bytes come at their own pace
};

struct Wd179x {
	// The board's
	uint8_t drive, side, motor;
	// The drives'
	uint8_t cylinder[2];
	// (These three are in what was a gap, so states from before them still load)
	uint8_t high;               // wd179xDensity
	uint8_t single;             // wd179xSingle
	uint8_t half;               // of a cell in single density, which is two of the disk's: the first
	uint32_t angle;             // how far the disks have turned from the index hole, in nanoseconds
	uint32_t spinning;          // their speed, as how long the motor takes to bring them to it
	struct ArqDiskAt at;
	// The chip's
	uint8_t command, track, sector, data;
	uint8_t busy, drq, irq, held;   // held: an immediate interrupt, which only another forced one lets go
	uint8_t typeOne;                // the status register is as after a type I command
	uint8_t errors;                 // its record type, record not found or seek error, CRC error and lost data
	uint8_t onIndex;                // an interrupt is wanted at every index pulse
	uint8_t inward, head, idle;     // the last step's direction; the head's down; index pulses since a command
	uint8_t step, holes, steps, target;
	uint8_t synced, bits, field[6], fields;
	uint8_t last, segment;
	uint16_t shift, crc, left, cells, segmentLeft, chunkBytes;
	uint32_t wait, written;
	uint8_t chunk[1024];
};

void wd179xReset(struct Wd179x* f, const struct Wd179xDrives* d);
// Runs it for some nanoseconds.
void wd179xRun(struct Wd179x* f, const struct Wd179xDrives* d, uint32_t time);
// The drive (0, 1 or WD179X_NO_DRIVE) and side the board has chosen, and its motor.
void wd179xSelect(struct Wd179x* f, unsigned drive, unsigned side);
void wd179xMotor(struct Wd179x* f, bool on);
// High density: disks of 1-microsecond cells at 360 turns a minute, and the chip's clock twice as fast.
void wd179xDensity(struct Wd179x* f, bool high);
// Single density, as its DDEN pin has it.
void wd179xSingle(struct Wd179x* f, bool single);
// Its registers: 0 status and command, 1 track, 2 sector, 3 data.
uint8_t wd179xRead(struct Wd179x* f, const struct Wd179xDrives* d, unsigned r);
void wd179xWrite(struct Wd179x* f, const struct Wd179xDrives* d, unsigned r, uint8_t value);
// The DRQ and INTRQ pins.
static inline bool wd179xDrq(const struct Wd179x* f) {
	return f->drq;
}
static inline bool wd179xIntrq(const struct Wd179x* f) {
	return f->irq;
}
// After a disk is changed: its head goes over the new one.
void wd179xChanged(struct Wd179x* f);
// After a save state is put back: anything it couldn't hold is made safe.
void wd179xLoaded(struct Wd179x* f, const struct Wd179xDrives* d);

#endif
