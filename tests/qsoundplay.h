/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What QSound's tests play (qsoundtest.c, qsoundlock.c, chipstatefuzz.c): a made-up sample ROM and a made-up
// program ROM for the DSP (its own isn't here), whose tables have values like a real one's, and registers
// as a sound program writes them. Or, wild, any values at all in both.
#ifndef ARQULATORS_TESTS_QSOUNDPLAY_H
#define ARQULATORS_TESTS_QSOUNDPLAY_H

#include <stdbool.h>
#include <stdint.h>

static uint8_t qsoundRom[0x100000];  // (mirrored through the chip's 16 MiB)
static uint16_t qsoundDsp[0x1000];
static uint64_t playRandom;

static uint32_t playNext(void) {
	playRandom = playRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (playRandom >> 33);
}

// Any 16 bits, often the ends of a range
static uint16_t playAny(void) {
	static const uint16_t ends[8] = { 0, 1, 0x7FFF, 0x8000, 0x8001, 0xFFFF, 0x4000, 0xC000 };
	uint32_t const r = playNext();
	return r % 4 ? (uint16_t) (r >> 8) : ends[r >> 8 & 7];
}

static void makeQsoundRoms(bool wild) {
	// Tones with some noise on them, each 256 bytes with its own period and loudness
	for (uint32_t a = 0; a < sizeof qsoundRom; a++) {
		uint32_t const block = a >> 8, period = 8 + block * 7 % 120, loudness = 1 + block % 100, at = a % period;
		int32_t const wave = (int32_t) (at < period / 2 ? at : period - at) * 4 - (int32_t) period;
		qsoundRom[a] = wild ? (uint8_t) (playAny() >> 8)
		                    : (uint8_t) (wave * (int32_t) loudness / (int32_t) period + (int32_t) (playNext() % 9) - 4);
	}
	for (unsigned a = 0; a < 0x1000; a++) {
		qsoundDsp[a] = wild ? playAny() : (uint16_t) (playNext() % 321 - 160);  // (the filters' taps are among these)
	}
	if (wild) {
		return;
	}
	// Each side's volumes by place, a curve down from one side to the other, the dry side louder than the wet
	for (unsigned place = 0; place < 98; place++) {
		unsigned const left = place < 33 ? 32 - place : place % 33, right = 32 - left;
		qsoundDsp[0x110 + place] = (uint16_t) (8 * left * (64 - left));
		qsoundDsp[0x110 + 98 + place] = (uint16_t) (3 * left * (64 - left));
		qsoundDsp[0x110 + 196 + place] = (uint16_t) (8 * right * (64 - right));
		qsoundDsp[0x110 + 294 + place] = (uint16_t) (3 * right * (64 - right));
	}
	static const uint8_t steps[16] = { 153, 153, 128, 102, 77, 58, 58, 58, 58, 58, 58, 58, 77, 102, 128, 153 };
	for (unsigned n = 0; n < 16; n++) {
		qsoundDsp[0x9DC + n] = steps[n];
	}
}

struct QsoundCommand {
	uint8_t address;
	uint16_t data;
};

// The next few registers a sound program writes into c, and how many there are
static unsigned qsoundCommands(struct QsoundCommand c[8], bool wild) {
	uint32_t const r = playNext(), v = playNext();
	if (wild && r % 4) {
		c[0].address = (uint8_t) (r >> 8);
		c[0].data = playAny();
		// The state, now and then one the program has
		static const uint16_t states[6] = { 0x288, 0x61A, 0x039, 0x04F, 0x314, 0x6B2 };
		if (c[0].address == 0xE3 && r >> 16 & 7) {
			c[0].data = states[(r >> 20) % 6];
		}
		return 1;
	}
	unsigned const n = r >> 8 & 15;
	if (r % 64 < 24) {
		// A new note: a sample of up to 4 KiB, looped in its last part or stopped on its last byte
		uint32_t const start = v & 0x7FFF, length = 16 + (v >> 15 & 0xFFF), end = start + length < 0x7FFF ? start + length : 0x7FFF;
		c[0] = (struct QsoundCommand) { (uint8_t) (((n + 15) & 15) << 3), (uint16_t) (0x8000 | (playNext() & 0x7F)) };
		c[1] = (struct QsoundCommand) { (uint8_t) (n << 3 | 1), (uint16_t) start };
		c[2] = (struct QsoundCommand) { (uint8_t) (n << 3 | 3), 0x8000 };
		c[3] = (struct QsoundCommand) { (uint8_t) (n << 3 | 4), (uint16_t) (r >> 12 & 1 ? 1 + (playNext() & 0x3FF) % length : 0) };
		c[4] = (struct QsoundCommand) { (uint8_t) (n << 3 | 5), (uint16_t) end };
		c[5] = (struct QsoundCommand) { (uint8_t) (n << 3 | 2), (uint16_t) (playNext() % 0x2800) };
		c[6] = (struct QsoundCommand) { (uint8_t) (0x80 | n), (uint16_t) (0x110 + playNext() % 33) };
		c[7] = (struct QsoundCommand) { (uint8_t) (n << 3 | 6), (uint16_t) (playNext() % 0x1800) };
		return 8;
	}
	if (r % 64 < 40) {
		c[0] = (struct QsoundCommand) { (uint8_t) (n << 3 | 6), (uint16_t) (r >> 12 & 3 ? v % 0x1800 : 0) };  // a volume, or silence
	} else if (r % 64 < 46) {
		c[0] = (struct QsoundCommand) { (uint8_t) (n << 3 | 2), (uint16_t) (v % 0x2800) };
	} else if (r % 64 < 50) {
		c[0] = (struct QsoundCommand) { (uint8_t) (0xBA + n), (uint16_t) (r >> 12 & 1 ? v % 0x1000 : 0) };
	} else if (r % 64 < 56) {
		// An ADPCM voice
		unsigned const voice = n % 3;
		c[0] = (struct QsoundCommand) { (uint8_t) (0xCA + 4 * voice), (uint16_t) v };
		c[1] = (struct QsoundCommand) { (uint8_t) (0xCB + 4 * voice), (uint16_t) (v + 1 + playNext() % 2000) };
		c[2] = (struct QsoundCommand) { (uint8_t) (0xCC + 4 * voice), (uint16_t) (playNext() & 0x7F) };
		c[3] = (struct QsoundCommand) { (uint8_t) (0xCD + 4 * voice), (uint16_t) (playNext() % 0x4000) };
		c[4] = (struct QsoundCommand) { (uint8_t) (0x90 + voice), (uint16_t) (0x110 + playNext() % 33) };
		c[5] = (struct QsoundCommand) { (uint8_t) (0xD6 + voice), 1 };
		return 6;
	} else if (r % 64 < 58) {
		c[0] = (struct QsoundCommand) { 0x93, (uint16_t) (v % 0x1C00) };
		c[1] = (struct QsoundCommand) { 0xD9, (uint16_t) (0x554 + (v >> 16) % 1025) };
		return 2;
	} else if (r % 64 < 60) {
		c[0] = (struct QsoundCommand) { (uint8_t) (0xDE + n % 4), (uint16_t) (v % 51) };
		c[1] = (struct QsoundCommand) { 0xE2, 1 };
		return 2;
	} else if (r % 64 < 62) {
		c[0] = (struct QsoundCommand) { (uint8_t) (0xE4 + n % 4), (uint16_t) (v % 0x4000) };
	} else if (r % 64 == 62) {
		// Another filter, and its taps read again, sometimes as the other mode's
		c[0] = (struct QsoundCommand) { (uint8_t) (n & 1 ? 0xDA : 0xDC), (uint16_t) (0xD53 + 95 * (v % 5)) };
		c[1] = (struct QsoundCommand) { 0xE3, v >> 8 & 1 ? 0x04F : 0x039 };
		return 2;
	} else if (r >> 12 & 7) {
		c[0] = (struct QsoundCommand) { (uint8_t) (0xE4 + n % 4), 0x3FFF };
	} else {
		// The program started again, in either mode, seldom
		c[0] = (struct QsoundCommand) { 0xE3, r >> 15 & 1 ? 0x61A : 0x288 };
	}
	return 1;
}

#endif
