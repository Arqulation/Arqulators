/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A CD-ROM drive on an ATA bus by itself, over a disc of disc/: the registers, the packet commands with their data by programmed input and an
// interrupt for each part (no DMA), what it says of itself and of its errors, the times of its arm and its buffer, and the music it plays.
// From the SFF Committee's SFF-8020, ATA Packet Interface for CD-ROMs, revision 1.2 of 1994, with the later numbers of the commands that got others. From arqDOS.

#ifndef ARQULATORS_ATAPI_H
#define ARQULATORS_ATAPI_H

#include "disc.h"

enum { ATAPI_DATA, ATAPI_ERROR, ATAPI_REASON, ATAPI_TAG, ATAPI_COUNT_LOW, ATAPI_COUNT_HIGH, ATAPI_DRIVE, ATAPI_STATUS };  // its registers; written, 1 is the feature and 7 the command
enum { ATAPI_BUFFER = 2352 + 296 + 96 + 8 };

struct AtapiDrive {                   // the host's side, in no state
	struct Disc* disc;                // what is in it, or NULL (atapiInsert)
	struct Toc toc;
	int64_t second;                   // units of time in one
	unsigned speed;                   // times 75 sectors a second
	const char* name;                 // the maker in 8 characters, the drive in 16 and its version in 4, or NULL: some drivers take only their maker's
	uint8_t bcd;                      // 1 for NEC's first ones, and their driver: minutes, seconds and frames are in BCD both ways, and so is a track to play;
	                                  // and what a drive can do, mode page 2Ah, is page 0Fh too
	uint8_t spare[3];
	int32_t heard;                    // the sector whose samples are here
	uint8_t samples[2352];
};
struct Atapi {                        // part of a board's state
	int64_t due;                      // when it is done with what it does; INT64_MAX for nothing
	int64_t arrives;                  // when sector `next` is in its buffer
	int32_t next;                     // the sector the arm comes to by itself, or -1
	int32_t sector, left;             // what a read has still to give
	int32_t play, playEnd;            // the music's next sector, and the one it ends before
	uint16_t at, end, size;           // in the buffer: the next byte, this part's end and the whole's
	uint16_t limit;                   // the most in a part that was asked for
	uint16_t sample;                  // of the music's sector
	uint8_t doing, status, error, reason, low, high, drive, feature, control, irq;
	uint8_t isResetting, isIdentity;
	uint8_t packetAt, packet[12];
	uint8_t reading, flags, sub;      // what of a sector a read gives
	uint8_t key, code, qualifier;     // the sense data
	uint8_t attention;                // what it has to tell first: bit 0 a reset, bit 1 another disc
	uint8_t audio;                    // the music's state, by READ SUB-CHANNEL's codes
	uint8_t stopsAtTrack, locked, hasDisc;
	uint8_t ports[4][2];              // the outputs' channels and volumes
	uint8_t buffer[ATAPI_BUFFER];
	uint8_t spare[6];
};

void atapiPower(struct AtapiDrive* d, struct Atapi* a);
void atapiInsert(struct AtapiDrive* d, struct Atapi* a, struct Disc* disc);  // or NULL to take it out; the disc stays the caller's
uint16_t atapiRead(struct AtapiDrive* d, struct Atapi* a, unsigned reg, int64_t now);
void atapiWrite(struct AtapiDrive* d, struct Atapi* a, unsigned reg, uint16_t data, int64_t now);
uint8_t atapiState(const struct Atapi* a);  // the status, with the interrupt left as it is
void atapiControl(struct AtapiDrive* d, struct Atapi* a, uint8_t data, int64_t now);
static inline bool atapiIrq(const struct Atapi* a) { return a->irq && !(a->control & 2) && !(a->drive & 0x10); }
void atapiHappen(struct AtapiDrive* d, struct Atapi* a, int64_t now);
static inline bool atapiPlays(const struct Atapi* a) { return a->audio == 0x11; }
void atapiSample(struct AtapiDrive* d, struct Atapi* a, int16_t out[2]);  // the next of 44100 a second, while it plays
void atapiLoaded(struct AtapiDrive* d, struct Atapi* a, struct Disc* disc);  // after a state came, with the disc it had in it

#endif
