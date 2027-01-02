/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_CBM_H
#define ARQULATORS_CBM_H

// Commodore's 5.25-inch disks as the 1541 writes them, for disk.c: .d64 (sectors alone, with or without a byte for each that says
// what's wrong with it), .g64 (each track's cells) and .nib (what a real 1541 read of each track, a turn and a bit of it). Their
// "cylinders" are half tracks: track 1 is 0, track 1.5 is 1, track 2 is 2.
//
// And the 1571's, which has both sides: .d71 (the first side's sectors, then the other's, as tracks 36 to 70) and .g71.

#include "disk.h"

enum CbmKind { CBM_NONE, CBM_D64, CBM_G64, CBM_NIB, CBM_D71, CBM_G71 };
enum { CBM_HALF_TRACKS = 84, CBM_CELLS_MOST = 0x2000 * 8 };

enum CbmKind cbmIs(const uint8_t* file, size_t size);
unsigned cbmHeads(enum CbmKind kind);
// A .nbz is a .nib packed: the .nib, which the caller frees, or NULL if it isn't one or is broken
uint8_t* cbmUnpack(const uint8_t* file, size_t size, size_t* unpacked);
// A half track of a side; false for one that isn't in the image
bool cbmTrack(enum CbmKind kind, const uint8_t* file, size_t size, unsigned half, unsigned head, struct ArqDiskTrack* out);
// The sectors on a track (from 1), and the bytes in a turn at a speed of the drive (0 to 3, the fastest)
unsigned cbmSectors(unsigned track);
unsigned cbmTurn(unsigned speed);

#endif
