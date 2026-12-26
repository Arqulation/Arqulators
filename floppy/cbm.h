/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_CBM_H
#define ARQULATORS_CBM_H

// Commodore's 5.25-inch disks as the 1541 writes them, for disk.c: .d64 (sectors alone, with or without a byte for each that says
// what's wrong with it), .g64 (each track's cells) and .nib (what a real 1541 read of each track, a turn and a bit of it). Their
// "cylinders" are half tracks: track 1 is 0, track 1.5 is 1, track 2 is 2.

#include "disk.h"

enum CbmKind { CBM_NONE, CBM_D64, CBM_G64, CBM_NIB };
enum { CBM_HALF_TRACKS = 84, CBM_CELLS_MOST = 0x2000 * 8 };

enum CbmKind cbmIs(const uint8_t* file, size_t size);
// A half track; false for one that isn't in the image
bool cbmTrack(enum CbmKind kind, const uint8_t* file, size_t size, unsigned half, struct ArqDiskTrack* out);
// The sectors on a track (from 1), and the bytes in a turn at a speed of the drive (0 to 3, the fastest)
unsigned cbmSectors(unsigned track);
unsigned cbmTurn(unsigned speed);

#endif
