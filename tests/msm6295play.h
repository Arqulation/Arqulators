/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What the MSM6295's tests play (msm6295test.c, msm6295lock.c): a made-up sample ROM of two banks, whose
// tables are like a real one's with some entries that aren't playable, and commands as a sound program
// gives them, with some that none would.
#ifndef ARQULATORS_TESTS_MSM6295PLAY_H
#define ARQULATORS_TESTS_MSM6295PLAY_H

#include <stdint.h>

static uint8_t okiRom[2][0x40000];
static unsigned okiBank;  // the bank the chip reads
static uint64_t playRandom;

static uint32_t next(void) {
	playRandom = playRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (playRandom >> 33);
}

// A nibble as a coder would make it: mostly small steps, so that levels aren't all at the ends
static uint8_t nibble(void) {
	uint32_t const r = next();
	return (uint8_t) ((r & 8) | (r >> 4 & 7 & (r >> 8 & 7 & (r >> 12) ? 3 : 7)));
}

static void makeOkiRom(void) {
	for (unsigned bank = 0; bank < 2; bank++) {
		uint8_t* const rom = okiRom[bank];
		for (uint32_t a = 0; a < 0x40000; a++) {
			rom[a] = (uint8_t) (nibble() << 4 | nibble());
		}
		for (unsigned n = 0; n < 128; n++) {
			uint32_t const first = 0x400 + next() % 0x3F000;
			uint32_t last = first + (next() % 4 ? next() % 300 : next() % 6000);
			last = last > 0x3FFFF ? 0x3FFFF : last;
			uint32_t entry[2] = { first, last };
			if (n % 16 == 5) {
				entry[1] = n & 16 ? first : first - next() % 0x400;  // one that ends where it starts, or before
			} else if (n % 16 == 9) {
				entry[0] = next() & 0xFFFFFF;  // any
				entry[1] = next() & 0xFFFFFF;
			}
			for (unsigned i = 0; i < 2; i++) {
				rom[n * 8 + i * 3] = (uint8_t) (entry[i] >> 16);
				rom[n * 8 + i * 3 + 1] = (uint8_t) (entry[i] >> 8);
				rom[n * 8 + i * 3 + 2] = (uint8_t) entry[i];
			}
		}
	}
}

// The next few commands' bytes into bytes, and how many there are
static unsigned okiCommand(uint8_t bytes[2]) {
	uint32_t const r = next();
	if (r % 16 == 0) {
		bytes[0] = (uint8_t) (r >> 8);  // any byte, perhaps half a command
		return 1;
	}
	if (r % 4 == 0) {
		bytes[0] = (uint8_t) (r >> 8 & 0x78);
		return 1;
	}
	bytes[0] = (uint8_t) (0x80 | r >> 8);
	bytes[1] = (uint8_t) ((r >> 16 & 7 ? 0x10u << (r >> 20 & 3) : r >> 20 & 0xF0) | (r >> 24 & 7 ? (r >> 27) % 5 : r >> 27 & 15));
	return 2;
}

#endif
