/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_DISKS_H
#define ARQULATORS_DISKS_H

// A game's floppy disks for a libretro core: the image it's given, or every one of an .m3u playlist's or an
// archive's, or the others beside a "(Disk 1)" or "Side A"; the frontend's disk control to change them; and what the
// machine writes on them (floppy/disk.h keeps it apart from the images), in the save states and in a file of
// the save folder, <game>.disks. A core with a drive calls these and has the disk put in by insert.
//
// The library is arqulators-disks.

#include "disk.h"
#include "libretro.h"

enum { DISKS_MOST = 32, DISKS_MORE_MOST = 3 };

// Disks that aren't floppy/disk.h's, for a machine whose drive reads another way: the core's own type goes through
// here as a struct ArqDisk*. Each function is as arqDisk's of that name, but open gets the image's file name too.
struct DisksKind {
	struct ArqDisk* (*open)(const uint8_t* data, size_t size, const char* name);
	void (*close)(struct ArqDisk* disk);
	bool (*changed)(const struct ArqDisk* disk);
	size_t (*changesSize)(const struct ArqDisk* disk);
	size_t (*changesMost)(const struct ArqDisk* disk, unsigned cylinders, unsigned heads);
	bool (*changesSave)(const struct ArqDisk* disk, uint8_t* out, size_t size);
	bool (*changesLoad)(struct ArqDisk* disk, const uint8_t* in, size_t size);
};

struct DisksGame {
	const char* extensions;     // the images' in an archive, as "dsk|di1"
	unsigned cylinders, heads;  // the drive's
	// The drive has one head, and the player turns the disk over: an image with both sides formatted is two
	// choices, "side A" and "side B"
	bool turns;
	// Puts a disk in the drive, or takes it out (NULL); and with turns, which side is to the head (else 0)
	void (*insert)(struct ArqDisk* disk, unsigned side);
	// A formatted disk with nothing on it, offered after the game's for it to save on; NULL for none
	const uint8_t* blank;
	size_t blankSize;
	// How many of them, for a game that wants one in each drive; 0 is one
	unsigned blanks;
	// One more after them, of the core's own with something on it, and what it's called; NULL for none
	const uint8_t* extra;
	size_t extraSize;
	const char* extraName;
	// The game isn't on a disk: the blank ones alone, for it to save on
	bool blankAlone;
	// The machine starts from something else: every drive is empty until the player puts a disk in, or chooses one for it
	bool startsOut;
	// What a playlist may name beside the disks that the core opens itself, as "cue|chd"; NULL for nothing
	const char* others;
	// The disks' kind, NULL for floppy/disk.h's. Another kind has no turns.
	const struct DisksKind* kind;
	// A playlist may name a folder: a copy of the blank disk, which is FAT12, with the folder's files on it. What the
	// machine writes stays apart, as with an image, and goes with the files as they are.
	bool folders;
	// For a machine with more drives, how many after the first and what puts a disk in one (from 1), or takes it
	// out. The second has the game's second disk in it and so on, but for the one that's in the first.
	unsigned more;
	void (*insertMore)(unsigned drive, struct ArqDisk* disk);
	// Whether the machine can start from a disk. An archive's are in the order of their names, where a disk to save on may
	// come first: the one that starts goes in, and the drives after it have those that follow it, round to the
	// beginning. The choices stay in their order. NULL for always the first.
	// 0 is one that can't, and the first with the most of the others is it: name is its label, which may say what's on it.
	unsigned (*starts)(struct ArqDisk* disk, const char* name);
};

// Whether a path is a playlist or has one of the extensions, an archive's file being the one after #.
bool disksIs(const char* path, const char* extensions);
// Opens the game's disks, brings back what was written on them, puts the first in, and offers disk control.
// False when there's no disk in it.
bool disksOpen(retro_environment_t environment, retro_log_printf_t log, const struct retro_game_info* game, const struct DisksGame* how);
// Keeps what was written, and closes them.
void disksClose(void);
// Closes them and leaves what was kept as it is: for disks opened only to see what they are, and to be opened again another way (with
// another blank disk, say, whose changes would else be thrown away as no disk's here).
void disksForget(void);
// Changes how many drives there are after the first.
void disksDrives(unsigned more);
// Which disk is in a drive after the first (from 1): 0 for the one it has by itself, one of the choices from 1, or DISKS_NONE. One
// that's in another drive already leaves this one empty. Every game starts with 0, and a save state has them.
enum { DISKS_NONE = 127 };
void disksBeside(unsigned drive, unsigned which);
// How many there are of the game's, without the blank one: 0 when none are open.
unsigned disksCount(void);
// One of them, for a machine with a second drive to put in it; NULL past the last or for one taken away.
struct ArqDisk* disksGet(unsigned index);
// Every frame, with whether the drive is turning: what was written is kept when it stops.
void disksFrame(bool turning);

// Their part of a save state: the disk that's in, and what's written on all of them. The size stays the same
// from open to close. Load it before the machine's own part, which has a place on the disk.
size_t disksStateSize(void);
bool disksSave(void* out);
bool disksLoad(const void* in, size_t size);

#endif
