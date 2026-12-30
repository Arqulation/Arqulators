/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// A GD-ROM's table of contents (gdimage.h), as the Dreamcast's drive gives it.

#pragma once

#include <stdint.h>

// The disc's format (REQ_STAT's, and the sector number register's bits 4-7)
enum { GDROM_FORMAT_CDDA = 0, GDROM_FORMAT_CDROM = 1, GDROM_FORMAT_XA = 2, GDROM_FORMAT_CDI = 3, GDROM_FORMAT_GDROM = 8 };

// Frame addresses (FAD): a sector's absolute time in frames, LBA + 150. A GD-ROM's single-density area
// starts at 150 and its high-density area at 45150.
enum { GDROM_FAD_START = 150, GDROM_FAD_HIGH_DENSITY = 45150 };

// The disc's table of contents, as an image gives it: tracks 1-99 by the frame address of their INDEX
// 01 (0 for a track the disc hasn't), each in a session. A GD-ROM's single-density area is its first
// session and its high-density area its second; a CD has as many as it was written in.
enum { GDROM_SESSIONS = 8 };
struct GDROMTrack {
	uint32_t fad;
	uint8_t control;  // subchannel Q's control: 4 for data, 0 for audio (bit 0 pre-emphasis, 1 copy allowed)
	uint8_t session;  // from 1
};
struct GDROMToc {
	uint8_t format;  // GDROM_FORMAT_*
	uint8_t first, last;
	uint8_t sessions;
	uint8_t sessionFirst[GDROM_SESSIONS];  // each session's first track
	uint32_t leadOut[GDROM_SESSIONS];      // and where it ends
	struct GDROMTrack track[100];
};
