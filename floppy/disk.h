/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_DISK_H
#define ARQULATORS_DISK_H

// Floppy disk images as what a drive's head reads: each track a ring of cells, a bit each (1 where the
// magnetism turns over), from the index hole round to it again. A machine with a disk controller, or the
// Amiga's Paula which has none, reads and writes the cells; what they mean (MFM, sync marks, sectors) is the
// controller's.
//
// Opens .ipf (the Software Preservation Society's, for any machine), .fdi (Disk2FDI's, of what a drive read), .mfm (the HxC
// Floppy Emulator's: each track's cells), .adf (the Amiga's sectors), .st and the MSX's and PC's .dsk (sectors alone), and the Amstrad CPC's
// and Spectrum +3's .dsk, standard and extended, .trd and .scl (the Spectrum's TR-DOS: its sectors, and its files alone, which are put on
// a disk as TR-DOS would), .dmk (a track's bytes and where its sectors' marks are, for double density) and .d88 (Japanese computers':
// each track's sectors, as a controller read them), Acorn's .adf, .adm and .adl (ADFS's sectors), and in single density its .ssd,
// .dsd and .fsd. The kind is found from the contents, whatever the name; an image of sectors alone
// that says nothing of itself (the Sharp X1's .2d) opens with arqDiskOpenSectors.
//
// Times are in nanoseconds from the index hole on a drive turning at exactly 300 a minute, so a turn is
// ARQ_DISK_TURN and a double-density cell about 2000. A track's cells needn't all be as long: zones say where
// each run of even ones starts. A drive at another speed scales the time.
//
// A .dsk's track whose sectors and gaps don't fit a turn of 2-microsecond cells has its gaps after the sectors
// (gap 3) made shorter, and if that isn't enough its cells. A sector stored several times over has weak cells
// where its copies differ; an 8 KB one, longer than a turn, runs on over the sectors after it as it does on a disk; one with no data field's mark is its ID alone; bytes stored past a sector's end follow
// its CRC.
//
// The image is never changed. What a machine writes is kept as changed tracks, which go in the save states
// and in a file beside the saves (arqDiskChangesSave).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { ARQ_DISK_TURN = 200000000, ARQ_DISK_CYLINDERS = 84, ARQ_DISK_HEADS = 2 };

// From cell on, the cells are even up to the next zone, or the index hole.
struct ArqDiskZone {
	uint32_t cell, time;
};

// A stretch of a track that the image has whole readings of, which have steady runs where they differ: each time it
// passes it reads as one of them, and not the one before.
struct ArqDiskReadings {
	uint32_t start, from, to;    // from: its first weak cell, where the next reading is picked
	uint32_t count;
	uint8_t* cells;              // one reading after another, each from a byte of its own
};

struct ArqDiskTrack {
	uint8_t* cells;              // the first in bit 7 of the first byte
	uint8_t* weak;               // the same way, 1 for a cell that reads differently each time; NULL without any
	uint32_t count;              // how many cells (always some)
	uint32_t zoneCount;
	struct ArqDiskZone* zones;   // the first starts at cell 0 and time 0
	bool changed;                // a machine has written on it (and its weak cells are all random)
	uint32_t readingsCount;
	struct ArqDiskReadings* readings;
};

enum ArqDiskKind { ARQ_DISK_ADF, ARQ_DISK_SECTORS, ARQ_DISK_CPC, ARQ_DISK_IPF, ARQ_DISK_DMK, ARQ_DISK_TRD, ARQ_DISK_D88, ARQ_DISK_DFS, ARQ_DISK_FSD, ARQ_DISK_ADFS, ARQ_DISK_FDI, ARQ_DISK_MFM };

// The machines an image says it's for, each a bit (1 << ARQ_DISK_AMIGA), by .ipf's numbers
enum ArqDiskPlatform {
	ARQ_DISK_AMIGA = 1, ARQ_DISK_ATARI_ST, ARQ_DISK_PC, ARQ_DISK_AMSTRAD_CPC, ARQ_DISK_SPECTRUM, ARQ_DISK_SAM_COUPE, ARQ_DISK_ARCHIMEDES,
	ARQ_DISK_C64, ARQ_DISK_ATARI_8BIT,
};

struct ArqDisk;

// Where a head is on a track, for a save state: nothing in it points outside. random picks what weak cells
// read as: any number but 0 to start with.
struct ArqDiskAt {
	uint32_t cell, zone, random;
};

// A disk from an image's bytes (copied); NULL when they aren't one.
struct ArqDisk* arqDiskOpen(const uint8_t* data, size_t size);
// The same, and a .d88's high-density disks too, for a machine whose drives read them; and whether it's one.
struct ArqDisk* arqDiskOpenHigh(const uint8_t* data, size_t size);
bool arqDiskHigh(const struct ArqDisk* disk);
// The same, and Acorn's .ssd and .dsd, and ADFS's disks, for their machines: only a likely catalogue tells the first two, and
// other computers' disks can look as if they had one.
struct ArqDisk* arqDiskOpenAcorn(const uint8_t* data, size_t size);
// The same from sectors alone, in order of cylinder, head and number (from 1), 128 bytes << code each. NULL when it isn't
// a whole number of cylinders.
struct ArqDisk* arqDiskOpenSectors(const uint8_t* data, size_t size, unsigned heads, unsigned sectors, unsigned code);
void arqDiskClose(struct ArqDisk* disk);
enum ArqDiskKind arqDiskKind(const struct ArqDisk* disk);
// The CRC-32 of the image as it came, to know a disk by.
uint32_t arqDiskCrc(const struct ArqDisk* disk);
// Which machines it says it's for, 0 when it doesn't (only .ipf files say, and an .adf is the Amiga's).
unsigned arqDiskPlatforms(const struct ArqDisk* disk);
// How many cylinders and heads the image has (the rest are unformatted).
unsigned arqDiskCylinders(const struct ArqDisk* disk);
unsigned arqDiskHeads(const struct ArqDisk* disk);

// A track, made from the image when first asked for. Never NULL: one the image hasn't got is unformatted (all
// weak). It holds until the track is written, changes are loaded or the disk is closed.
const struct ArqDiskTrack* arqDiskTrack(struct ArqDisk* disk, unsigned cylinder, unsigned head);

// When a cell starts (ARQ_DISK_TURN for the cell after the last), given its zone.
static inline uint32_t arqDiskTime(const struct ArqDiskTrack* t, uint32_t zone, uint32_t cell) {
	bool const last = zone + 1 == t->zoneCount;
	uint32_t const toCell = last ? t->count : t->zones[zone + 1].cell, toTime = last ? ARQ_DISK_TURN : t->zones[zone + 1].time;
	return t->zones[zone].time + (uint32_t) ((uint64_t) (cell - t->zones[zone].cell) * (toTime - t->zones[zone].time) / (toCell - t->zones[zone].cell));
}

// Puts a head over the cell passing at a time (below ARQ_DISK_TURN): after a step, a change of side, or a write.
void arqDiskSeek(const struct ArqDiskTrack* track, struct ArqDiskAt* at, uint32_t time);

// What a weak cell reads as this time.
unsigned arqDiskWeak(const struct ArqDiskTrack* track, struct ArqDiskAt* at, uint32_t cell);

// The cell under a head, moving on past it; *ends is when it ends (ARQ_DISK_TURN for the last, and the head
// is then at the first).
static inline unsigned arqDiskNext(const struct ArqDiskTrack* t, struct ArqDiskAt* at, uint32_t* ends) {
	uint32_t const n = at->cell++;
	unsigned bit = t->cells[n >> 3] >> (~n & 7) & 1;
	if (t->weak && t->weak[n >> 3] >> (~n & 7) & 1) {
		bit = arqDiskWeak(t, at, n);
	}
	*ends = arqDiskTime(t, at->zone, at->cell);
	if (at->cell == t->count) {
		at->cell = at->zone = 0;
	} else if (at->zone + 1 < t->zoneCount && at->cell == t->zones[at->zone + 1].cell) {
		at->zone++;
	}
	return bit;
}

// Writes count cells (as a track's are packed) from a time on, evenly over length nanoseconds, past the index
// hole too. More than a turn of them leaves the last turn. They replace the cells that were at those times and
// aren't weak: cells of another length than the old ones change the track's count, and get a zone of their own.
// Heads on the track are put back with arqDiskSeek. False, and nothing written, when the track would have more
// cells than a drive could tell apart (112,000 on a double-density disk, or an eighth more than the longest of
// the image's), or there's no memory.
bool arqDiskWrite(struct ArqDisk* disk, unsigned cylinder, unsigned head, uint32_t time, const uint8_t* cells, uint32_t count, uint32_t length);

// The changed tracks: whether there are any, and how many bytes they take.
bool arqDiskChanged(const struct ArqDisk* disk);
size_t arqDiskChangesSize(const struct ArqDisk* disk);
// The most they can ever take on a drive with so many cylinders and heads: the same from open to close, for a
// save state of a fixed size (the machine then writes nowhere else).
size_t arqDiskChangesMost(const struct ArqDisk* disk, unsigned cylinders, unsigned heads);
// Puts them in size bytes, zeroing what they don't fill; false when they don't fit.
bool arqDiskChangesSave(const struct ArqDisk* disk, uint8_t* out, size_t size);
// Takes them back in place of those there are now: false, and nothing done, when they aren't this disk's (or
// there's no memory). Tracks that are the same already are left alone.
bool arqDiskChangesLoad(struct ArqDisk* disk, const uint8_t* in, size_t size);

// After a save state is put back: a head somewhere its track hasn't got goes to the index hole.
void arqDiskLoaded(const struct ArqDiskTrack* track, struct ArqDiskAt* at);

#endif
