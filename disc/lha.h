/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The files of an .lha archive that's in memory: header levels 0 to 2, stored (-lh0-) or packed with -lh4-, -lh5-, -lh6-
// or -lh7-. An archive that's cut short or damaged gives the files before the damage.
#ifndef ARQULATORS_LHA_H
#define ARQULATORS_LHA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { ARQ_LHA_PATH = 512 };

struct ArqLha {
	const uint8_t* data;
	size_t size, at;                 // at: the next header

	// The file arqLhaNext found
	char path[ARQ_LHA_PATH];         // its folders apart by '/', in the archive's own character set
	bool folder;
	char method[6];
	const uint8_t* packed;
	uint32_t packedSize, unpackedSize;
	uint16_t crc;
};

void arqLhaOpen(struct ArqLha* lha, const uint8_t* data, size_t size);
// False when there are no more
bool arqLhaNext(struct ArqLha* lha);
// Unpacks the file arqLhaNext found into unpackedSize bytes: false when it's damaged or its method isn't known
bool arqLhaUnpack(const struct ArqLha* lha, uint8_t* out);

#endif
