/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_UPD765_H
#define ARQULATORS_UPD765_H

// NEC's uPD765A floppy disk controller (Intel's 8272A; Zilog's Z765A) with two drives, as the Amstrad CPC and
// Spectrum +3 have it: polled, without DMA. It reads and writes the cells of disk.h's tracks, so sectors are where
// the disk turns them to, and what a protected disk does wrong comes out as the chip's own errors.
//
// The machine runs it to the present before each access (upd765Run), and gives it the motor and, where it's wired,
// the TC pin. struct Upd765 is a save state's: nothing in it points outside.

#include "disk.h"

struct Upd765Drives {
	struct ArqDisk* disk[2];    // NULL with no disk in
	bool protect[2];            // the disk's write-protect hole is open
	uint8_t heads[2];           // how many the drive has: 0 without a drive
	uint8_t side[2];            // in a drive with one head, the side of the disk that's to it
	uint8_t cylinders;          // how far its head goes
	uint8_t apart[2];           // the image's cylinders to each of its steps: 2 for a 40-track disk's image made by an
	                            // 80-track drive, 0 or 1 for others
	uint8_t between[2];         // its steps to each of the image's cylinders: 2 for a 40-track disk in an 80-track drive, 0 or 1 for others
	bool four;                  // both of the chip's drive-select lines are wired, so units 2 and 3 are drives that aren't
	                            // there. Without it only the first is, and they're drives 0 and 1 again
	bool unpolled;              // the chip isn't told when a drive becomes ready or stops being, so it reports no change of that
	bool wired;                 // the chip's READY pin is wired on, not to the drives: one that's there is always ready, and with
	                            // no disk in it, or its motor stopped, a command waits for the index hole. TWO SIDE is the disk's
	bool quick;                 // not as the machine is: its waits, for the motor, the head and the wanted sector to
	                            // come round, take a sixteenth of their time. A sector's bytes come at their own pace
	uint32_t clock;             // the chip's, in Hz (4 MHz for double density): its step and head times go by it
};

struct Upd765Drive {
	uint8_t cylinder;           // where the head is
	uint8_t present;            // where the chip thinks it is
	uint8_t target, steps;      // of a seek: the steps left, 0 when none is under way
	uint8_t seeking;            // the status register's bit, until SENSE INTERRUPT STATUS
	uint8_t recalibrating;
	uint8_t ended, st0;         // an interrupt to tell of, and its ST0
	uint8_t ready;
	uint32_t stepIn;            // nanoseconds
};

struct Upd765 {
	struct Upd765Drive drives[2];
	uint32_t angle;             // how far the disks have turned from the index hole, in nanoseconds
	uint32_t spinning;          // the disks' speed, as how long the motor takes to bring them to it
	uint32_t wait;              // until the head is down, or the next byte is written
	uint32_t loaded;            // how long the head stays down
	struct ArqDiskAt at;
	uint32_t left;              // bytes of the field to come, and before the first, nanoseconds until the chip has set itself up
	uint32_t moved;             // bytes of it the CPU has had, or given
	uint32_t cells;             // cells since the last ID, looking for its data
	uint32_t written;           // where the cells in chunk go
	uint16_t shift, crc, chunkBytes, segmentLeft;
	uint8_t motor, phase, step, mode;
	uint8_t command[9], given, wanted;  // given: its bytes so far, and while it's carried out, whether the chip has set itself up
	uint8_t result[7], results, told;
	uint8_t st0, st1, st2, st3;
	uint8_t stepRate, unload, load;
	uint8_t data, request;      // the data register, and whether the CPU is to read or write it now
	uint8_t synced, bits, field[6], fields, holes, sawId, deleted, sectorsLeft, last, ending;
	uint8_t scanMet, segment;
	uint8_t chunk[1024];
	uint8_t high;               // upd765Density
	uint8_t half;               // of a cell in single density, which is two of the disk's: the first
};

void upd765Reset(struct Upd765* f);
// Runs it for some nanoseconds.
void upd765Run(struct Upd765* f, const struct Upd765Drives* d, uint32_t time);
void upd765Motor(struct Upd765* f, bool on);
// High density: disks of 1-microsecond cells at 360 turns a minute, and the chip's clock twice as fast as in struct Upd765Drives.
void upd765Density(struct Upd765* f, bool high);
// The main status register, and the data register.
uint8_t upd765Status(const struct Upd765* f);
uint8_t upd765Read(struct Upd765* f);
void upd765Write(struct Upd765* f, const struct Upd765Drives* d, uint8_t value);
// The TC pin, pulsed: the transfer is over.
void upd765Tc(struct Upd765* f);
// The INT pin.
bool upd765Interrupt(const struct Upd765* f);
// After a disk is changed: its head goes over the new one.
void upd765Changed(struct Upd765* f, const struct Upd765Drives* d);
// After a save state is put back: anything it couldn't hold is made safe.
void upd765Loaded(struct Upd765* f, const struct Upd765Drives* d);

#endif
