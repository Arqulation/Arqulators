/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_TAPES_H
#define ARQULATORS_TAPES_H

// A game's cassettes for a libretro core: the image it's given, or every one of an .m3u playlist's or an archive's, or
// the others beside a "Side A", "Part 1" or "Tape 1"; the frontend's disk control to change them; and which is in, for
// the save states.
//
// The library is arqulators-tapes.

#include "libretro.h"
#include "record.h"
#include "tape.h"

enum { TAPES_MOST = 40 };

struct TapesGame {
	const char* extensions;     // the images', as "tap|tzx"
	const char* others;         // an archive with one of these in it isn't on tape (NULL for none)
	// Puts a tape in from its start, or takes it out (NULL). It stays this module's.
	void (*insert)(struct ArqTape* tape);
	// For a machine that records: after the game's, when they're NEC's (tape->serial), or samples and sampleHz isn't 0, a blank tape is
	// offered, and kept in the save folder as <game>.saved.t88, or .tap with that many samples a second. This puts it in instead of insert, from its start; tape is what's on it so far, NULL for nothing. When
	// more has been recorded it's called again with grew, and the deck stays where it is, at the end. NULL for none.
	void (*insertBlank)(struct ArqTapeRecord* record, struct ArqTape* tape, bool grew);
	// 0 also makes pulses of a tape of samples, a .wav or Sharp's .tap (arqTapeToPulses); any other number leaves them as they are.
	uint32_t sampleHz;
};

// Opens the game's tapes, puts the first in and offers disk control when there are more. False when it's not on tape.
bool tapesOpen(retro_environment_t environment, const struct retro_game_info* game, const struct TapesGame* how);
void tapesClose(void);
unsigned tapesCount(void);   // (the blank one isn't counted)
// One's file's name, "" without it; and the tape that's in, or NULL
const char* tapesName(unsigned index);
struct ArqTape* tapesIn(void);
// With a blank tape, every frame, with whether the deck is turning: what was recorded is kept when it stops.
void tapesFrame(bool turning);

// A byte of a save state: the tape that's in. Load it before the machine's part, which has a place on it.
uint8_t tapesSave(void);
bool tapesLoad(uint8_t in);
// And what's on the blank tape, to be loaded before that: 0 bytes without one.
size_t tapesRecordSize(void);
void tapesRecordSave(void* to);
bool tapesRecordLoad(const void* from);

#endif
