/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_IPF_H
#define ARQULATORS_IPF_H

// .ipf images, for disk.c: which records a file has, and a track's cells made from them.

#include "disk.h"

struct Ipf {
	// Where each track's IMGE record is in the file, and its data; 0 for none
	uint32_t image[ARQ_DISK_CYLINDERS * ARQ_DISK_HEADS], data[ARQ_DISK_CYLINDERS * ARQ_DISK_HEADS], size[ARQ_DISK_CYLINDERS * ARQ_DISK_HEADS];
	unsigned cylinders, heads, platforms;
	bool streams;       // its encoder describes the gaps in streams of their own (SPS), rather than by a byte (CAPS)
	uint32_t longest;   // the most cells on a track
};

bool ipfIs(const uint8_t* file, size_t size);
// Reads the records, checking their CRC-32s
bool ipfOpen(struct Ipf* ipf, const uint8_t* file, size_t size);
// A track; false for one that's unformatted, or that doesn't make sense
bool ipfTrack(const struct Ipf* ipf, const uint8_t* file, unsigned track, struct ArqDiskTrack* out);

#endif
