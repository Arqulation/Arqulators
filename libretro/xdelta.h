/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_XDELTA_H
#define ARQULATORS_XDELTA_H

// xdelta patches: VCDIFF (RFC 3284) as xdelta3 writes it, with its checksums of each window and its
// sections compressed with LZMA or DJW, or not at all.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Applies the patch to source. True with the patched game in *out, for the caller to free, of *outSize
// bytes and at most `most`; false if the patch is damaged, is for another source (which only a patch
// with checksums, xdelta3's default, tells for certain) or needs something this doesn't read: a code
// table of its own, or FGK compression.
bool xdeltaApply(const uint8_t* patch, size_t patchSize, const uint8_t* source, size_t sourceSize, size_t most, uint8_t** out,
	size_t* outSize);

#ifdef __cplusplus
}
#endif

#endif
