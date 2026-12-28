/* Copyright (c) smf
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/machine/atahle.cpp, atahle.h, atastorage.cpp, atastorage.h (BSD-3-Clause). */

// A hard disk on an ATA bus by itself, out of a CHD: its registers, the commands that move sectors through its buffer with an interrupt for each (no
// DMA), and the times its arm and its platters take. What a game writes never goes to the file: the board keeps it, as it does a battery's memory. From arqCADE.

#ifndef ARQULATORS_ATA_H
#define ARQULATORS_ATA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { ATA_SECTOR = 512, ATA_KEPT = 512 };
enum { ATA_DATA, ATA_ERROR, ATA_COUNT, ATA_NUMBER, ATA_CYLINDER_LOW, ATA_CYLINDER_HIGH, ATA_HEAD, ATA_STATUS };  // its registers; written, 1 is the feature and 7 the command

struct AtaKept {                      // the sectors that were written, to be kept without power
	uint32_t count, spare;
	uint32_t numbers[ATA_KEPT];
	uint8_t data[ATA_KEPT][ATA_SECTOR];
};
struct AtaDisk;                       // its file, and how fast it is
struct Ata {                          // part of a board's state
	int64_t due;                      // when it is done with what it does; INT64_MAX for nothing
	int64_t turned;                   // when its index mark was last seen
	uint32_t arm;                     // the sector that its heads are over
	uint16_t at, count, untilIrq, block;
	uint16_t heads, sectors;          // as the game has set them
	uint8_t doing, status, error, feature, number, low, high, head, command, control;
	uint8_t irq, isResetting;
	uint8_t buffer[ATA_SECTOR];
	uint32_t rises;                   // how often its interrupt line has gone up: it can fall and rise within one call
};

struct AtaDisk* ataOpen(const char* path, int64_t second, char* problem, size_t size);  // second: units of time in one; NULL if it can't be, with why
struct AtaStore {                     // or a machine's own place for the sectors, for one that writes all over its disk: AtaKept can be NULL then
	bool (*read)(void* on, uint32_t number, uint8_t* data);
	bool (*write)(void* on, uint32_t number, const uint8_t* data);
	void* on;
};
struct AtaDisk* ataOpenStore(const struct AtaStore* store, unsigned cylinders, unsigned heads, unsigned sectors, int64_t second);  // NULL if it can't be
void ataClose(struct AtaDisk* d);
size_t ataAbout(struct AtaDisk* d, const char tag[4], void* data, size_t size);  // what its image has under a tag besides ("KEY ", "CIS "): how many bytes, 0 for none
uint16_t* ataIdentity(struct AtaDisk* d);          // 256 words, for a board whose game asks for a certain disk
void ataPower(const struct AtaDisk* d, struct Ata* a);
uint16_t ataRead(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, unsigned reg, int64_t now);
void ataWrite(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, unsigned reg, uint16_t data, int64_t now);
uint8_t ataState(const struct AtaDisk* d, struct Ata* a, int64_t now);  // the status, with the interrupt left as it is
void ataControl(const struct AtaDisk* d, struct Ata* a, uint8_t data, int64_t now);
bool ataDmaAsks(const struct Ata* a);  // whether a DMA read has a word to take, with ataRead(ATA_DATA)
uint32_t ataPlace(const struct Ata* a); // while it does, the number of the sector the words are from
bool ataSector(struct AtaDisk* d, const struct AtaKept* k, uint32_t number, uint8_t* data);  // one read at once, for a board that fills its memory again
bool ataSectorPut(const struct AtaDisk* d, struct AtaKept* k, uint32_t number, const uint8_t* data);  // and one written: the two are enough for a disk on another bus
uint32_t ataSectors(const struct AtaDisk* d);  // how many it has
bool ataIrq(const struct Ata* a);     // its interrupt line, after any of these
void ataHappen(struct AtaDisk* d, struct Ata* a, struct AtaKept* k, int64_t now);
void ataFrame(struct Ata* a, int64_t units);
void ataLoaded(const struct AtaDisk* d, struct Ata* a);
void ataKeptLoaded(struct AtaKept* k);

#endif
