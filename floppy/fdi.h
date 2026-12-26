/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_FDI_H
#define ARQULATORS_FDI_H

// .fdi images (Disk2FDI's, version 2), for disk.c: each track a turn of a disk as a drive read it, by how long there
// is between one turning-over of the magnetism and the next. A track's cells are made from those.

#include "disk.h"

struct Fdi {
	uint32_t at[ARQ_DISK_CYLINDERS * ARQ_DISK_HEADS], size[ARQ_DISK_CYLINDERS * ARQ_DISK_HEADS];  // each track in the file; 0 for none
	unsigned cylinders, heads;
};

bool fdiIs(const uint8_t* file, size_t size);
bool fdiOpen(struct Fdi* fdi, const uint8_t* file, size_t size);
// A track; false for one that's unformatted, or that doesn't make sense
bool fdiTrack(const struct Fdi* fdi, const uint8_t* file, unsigned track, struct ArqDiskTrack* out);

#endif
