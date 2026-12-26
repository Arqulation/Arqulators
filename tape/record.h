/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_TAPE_RECORD_H
#define ARQULATORS_TAPE_RECORD_H

// A tape a computer records its bytes on, kept as NEC's .t88 image, which arqTapeOpen reads back. What it holds is image's first size
// bytes, which a save state needs, and nothing else.
//
// The library is arqulators-tape.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { ARQ_RECORD_HZ = 4800 };   // its clocks a second

struct ArqTapeRecord {
	uint8_t* image;     // the caller's
	uint32_t room, size;
	uint32_t changes;   // goes on with each change
};

// Nothing on it. The room is for an image of at least 256 bytes.
void arqRecordClear(struct ArqTapeRecord* r);
// What a .t88 has; false when it isn't one or there's no room for it, and then it's as it was.
bool arqRecordOpen(struct ArqTapeRecord* r, const uint8_t* data, size_t size);
// Whether an image's size and header are right, after a save state has put them back.
bool arqRecordGood(const struct ArqTapeRecord* r);
bool arqRecordEmpty(const struct ArqTapeRecord* r);
// Takes off all from a place on: a block of the tape arqTapeOpen makes of it, and a byte in that. Past the last it takes nothing.
void arqRecordCut(struct ArqTapeRecord* r, uint32_t block, uint32_t byte);
// At its end: the tone between bytes, so many clocks of it, and a byte, 44 clocks long (1200 baud) or 88 (600). Full, it takes no more.
void arqRecordTone(struct ArqTapeRecord* r, uint32_t clocks);
void arqRecordByte(struct ArqTapeRecord* r, uint8_t byte, unsigned clocks);
// The image as a file, which ends with a mark; *size is its size. The caller frees it.
uint8_t* arqRecordFile(const struct ArqTapeRecord* r, size_t* size);

#endif
