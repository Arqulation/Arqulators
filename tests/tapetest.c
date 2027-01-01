/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// tapetest: tape images (tape/) made here and the pulses they must give, by the TZX specification and the
// Spectrum ROM's timings; then thousands of spoilt images and positions, which must neither read past the
// file (build with -fsanitize=address,undefined to see) nor play for ever.
#include "tape.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static int checks, failures;

static void check(const char* what, long long got, long long want) {
	checks++;
	if (got != want) {
		printf("%s: %lld, not %lld\n", what, got, want);
		failures++;
	}
}

// What an image plays: its pulses as "level:clocks" (several alike as "xN", alternating), S where it stops.
static char played[4096];

static void play(const uint8_t* data, size_t size, bool is48k) {
	struct ArqTape* const t = arqTapeOpen(data, size);
	played[0] = '\0';
	if (!t) {
		strcpy(played, "none");
		return;
	}
	struct ArqTapeAt at;
	arqTapeSeek(&at, 0);
	uint32_t clocks = 0, last = 0, times = 0;
	uint8_t level = 0, first = 0, before = 0;
	size_t n = 0;
	for (;;) {
		enum ArqTapeEvent const e = arqTapeNext(t, &at, is48k, &clocks, &level);
		if (times && (e != ARQ_TAPE_PULSE || clocks != last || level == before)) {
			n += (size_t) snprintf(played + n, sizeof(played) - n, times > 1 ? "%u:%ux%u " : "%u:%u ", first, last, times);
			times = 0;
		}
		if (e == ARQ_TAPE_END) {
			break;
		}
		if (e == ARQ_TAPE_STOP) {
			n += (size_t) snprintf(played + n, sizeof(played) - n, "S ");
			continue;
		}
		first = times ? first : level;
		before = level;
		last = clocks;
		times++;
	}
	arqTapeClose(t);
}

#define PLAYS(what, is48k, want, ...) do { \
	static const uint8_t image[] = { __VA_ARGS__ }; \
	play(image, sizeof(image), is48k); \
	checks++; \
	if (strcmp(played, want)) { \
		printf("%s: %s, not %s\n", what, played, want); \
		failures++; \
	} \
} while (0)
#define TZX 'Z', 'X', 'T', 'a', 'p', 'e', '!', 0x1A, 1, 20

static uint32_t seed = 1;

static uint32_t dice(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

int main(void) {
	// A header block (its first byte below 0x80) has the long pilot, a data block the short one
	PLAYS("tap", false, "0:2168x8063 1:667 0:735 1:855x16 1:3500 0:3496500 0:2168x3223 1:667 0:735 1:1710x4 1:855x12 1:3500 0:3496500 ",
		1, 0, 0x00, 1, 0, 0xC0);
	PLAYS("tap cut short", false, "0:2168x3223 1:667 0:735 1:1710x16 1:3500 0:3496500 0:2168x3223 1:667 0:735 1:1710x16 1:3500 0:3496500 ",
		1, 0, 0xFF, 9, 0, 0xFF);
	PLAYS("tap whose first block is cut short", false, "none", 9, 0, 0xFF);
	PLAYS("standard", false, "0:2168x3223 1:667 0:735 1:1710x16 1:3500 ", TZX, 0x10, 0, 0, 1, 0, 0xFF);
	PLAYS("turbo, 2 bits of its last byte", false, "0:1000x3 1:500 0:600 1:200x2 1:300x2 1:3500 ",
		TZX, 0x11, 0xE8, 3, 0xF4, 1, 0x58, 2, 200, 0, 0x2C, 1, 3, 0, 2, 1, 0, 1, 0, 0, 0x40);
	PLAYS("tone", false, "0:7x3 1:3500 ", TZX, 0x12, 7, 0, 3, 0);
	PLAYS("pulses", false, "0:1 1:2 0:515 1:3500 ", TZX, 0x13, 3, 1, 0, 2, 0, 3, 2);
	PLAYS("pure data and its pause", false, "0:100x2 0:200x2 0:3500 0:3500 ", TZX, 0x14, 100, 0, 200, 0, 2, 2, 0, 1, 0, 0, 0x40);
	PLAYS("direct", false, "1:9 1:9x2 ", TZX, 0x15, 9, 0, 0, 0, 3, 1, 0, 0, 0xC0);
	PLAYS("loop", false, "0:7x3 1:3500 ", TZX, 0x24, 3, 0, 0x12, 7, 0, 1, 0, 0x25);
	PLAYS("jump over a tone", false, "0:7 1:9 ", TZX, 0x12, 7, 0, 1, 0, 0x23, 2, 0, 0x12, 8, 0, 1, 0, 0x12, 9, 0, 1, 0);
	// Tones of 8 and 9 called in turn, then 7; the tape jumps over them to its end
	PLAYS("calls", false, "0:9 1:8 0:7 1:3500 ", TZX, 0x26, 2, 0, 6, 0, 4, 0, 0x12, 7, 0, 1, 0, 0x23, 5, 0,
		0x22, 0x12, 8, 0, 1, 0, 0x27, 0x12, 9, 0, 1, 0, 0x27);
	PLAYS("a jump in what's called, and a call in a loop", false, "0:8x2 0:7 1:3500 ", TZX, 0x24, 2, 0, 0x26, 1, 0, 4, 0, 0x25,
		0x12, 7, 0, 1, 0, 0x23, 4, 0, 0x23, 2, 0, 0x12, 9, 0, 1, 0, 0x12, 8, 0, 1, 0, 0x27);
	PLAYS("a call to nowhere", false, "0:7 1:3500 ", TZX, 0x26, 1, 0, 99, 0, 0x12, 7, 0, 1, 0);
	PLAYS("stop", false, "0:7 1:3500 S 0:7 1:3500 ", TZX, 0x12, 7, 0, 1, 0, 0x20, 0, 0, 0x12, 7, 0, 1, 0);
	PLAYS("stop if 48K, on one", true, "0:7 1:3500 S 0:7 1:3500 ", TZX, 0x12, 7, 0, 1, 0, 0x2A, 0, 0, 0, 0, 0x12, 7, 0, 1, 0);
	PLAYS("stop if 48K, on another", false, "0:7x2 ", TZX, 0x12, 7, 0, 1, 0, 0x2A, 0, 0, 0, 0, 0x12, 7, 0, 1, 0);
	PLAYS("level", false, "1:7 ", TZX, 0x2B, 1, 0, 0, 0, 1, 0x12, 7, 0, 1, 0);
	PLAYS("text and a block to come", false, "0:7 1:3500 ", TZX, 0x30, 2, 'h', 'i', 0x7F, 2, 0, 0, 0, 1, 2, 0x12, 7, 0, 1, 0);
#define UEF 'U', 'E', 'F', ' ', 'F', 'i', 'l', 'e', '!', 0, 10, 0
	// Acorn's: a byte is a 0, its bits and a 1; a 0 two pulses of 1458 clocks and a 1 four of 729
	PLAYS("UEF tone and byte", false, "0:729x6 0:1458x2 0:729x4 0:1458x12 0:729x8 ", UEF, 0x10, 1, 2, 0, 0, 0, 3, 0, 0, 1, 1, 0, 0, 0, 0x81);
	PLAYS("UEF 7 bits, even parity", false, "0:1458x2 0:729x4 0:1458x12 0:729x8 ", UEF, 4, 1, 4, 0, 0, 0, 7, 'E', 1, 0x81);
	PLAYS("UEF even parity, made when that meant odd", false, "0:1458x2 0:729x4 0:1458x14 0:729x4 ", UEF, 0, 0, 14, 0, 0, 0, 'M', 'a', 'k', 'e', 'U', 'E', 'F', ' ', 'V', '1', '.', '9', '.', 0,
		4, 1, 4, 0, 0, 0, 7, 'E', 1, 0x81);
	PLAYS("UEF 8 bits, two stops", false, "0:1458x18 0:729x8 ", UEF, 4, 1, 4, 0, 0, 0, 8, 'N', 2, 0);
	PLAYS("UEF gaps", false, "0:3500 0:346500 0:3500 0:1746500 ", UEF, 0x12, 1, 2, 0, 0, 0, 240, 0, 0x16, 1, 4, 0, 0, 0, 0, 0, 0, 0x3F);
	PLAYS("UEF at 600", false, "0:1458x2 ", UEF, 0x13, 1, 4, 0, 0, 0, 0, 0, 0x16, 0x44, 0x10, 1, 2, 0, 0, 0, 1, 0);
	PLAYS("UEF cycles from half of one", false, "0:729 1:1458x2 1:729x2 1:3500 ", UEF, 0x14, 1, 6, 0, 0, 0, 3, 0, 0, 'P', 'W', 0xA0);
	PLAYS("UEF 300 baud", false, "0:1458x72 0:729x16 ", UEF, 0x17, 1, 2, 0, 0, 0, 0x2C, 1, 0, 1, 1, 0, 0, 0, 0);
	PLAYS("UEF cut short", false, "0:729x2 ", UEF, 0x10, 1, 2, 0, 0, 0, 1, 0, 0, 1, 9);
	PLAYS("nothing to play", false, "none", TZX, 0x30, 2, 'h', 'i');

	// CSW: at half of 3.5 MHz a sample is two clocks; a 0 comes before a long run
#define HALF_RATE 0xF0, 0xB3, 0x1A
	PLAYS("CSW", false, "0:6 1:8 0:512 1:3500 ", TZX, 0x18, 17, 0, 0, 0, 0, 0, HALF_RATE, 1, 3, 0, 0, 0, 3, 4, 0, 0, 1, 0, 0);
	PLAYS("CSW whose times add up", false, "0:79x2 0:80 1:79x2 1:80 ", TZX, 0x18, 16, 0, 0, 0, 0, 0, 0x44, 0xAC, 0, 1, 6, 0, 0, 0, 1, 1, 1, 1, 1, 1);
	PLAYS("CSW packed in a way to come", false, "0:7 1:3500 ", TZX, 0x18, 11, 0, 0, 0, 0, 0, HALF_RATE, 3, 1, 0, 0, 0, 3, 0x12, 7, 0, 1, 0);
	// A .uef packed as two gzip files end to end, and cut short
	static const uint8_t uef[] = { UEF, 0x10, 1, 2, 0, 0, 0, 3, 0, 0, 1, 1, 0, 0, 0, 0x81 };
	uint8_t gz[200];
	size_t gzSize = 0;
	for (unsigned from = 0; from < sizeof(uef); from += 15) {
		z_stream z = { .next_in = (uint8_t*) uef + from, .avail_in = sizeof(uef) - from < 15 ? sizeof(uef) - from : 15 };
		deflateInit2(&z, 9, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
		z.next_out = gz + gzSize;
		z.avail_out = (uInt) (sizeof(gz) - gzSize);
		deflate(&z, Z_FINISH);
		gzSize += z.total_out;
		deflateEnd(&z);
	}
	play(gz, gzSize, false);
	check("UEF packed in two", strcmp(played, "0:729x6 0:1458x2 0:729x4 0:1458x12 0:729x8 "), 0);
	play(gz, gzSize - 8, false);
	check("UEF packed and cut short", strcmp(played, "0:729x6 0:1458x2 0:729x4 0:1458x12 0:729x8 "), 0);
	uint8_t packed[200] = { TZX, 0x18, 0, 0, 0, 0, 1, 0, HALF_RATE, 2, 100 }, runs[100];
	memset(runs, 5, sizeof(runs));
	uLongf room = sizeof(packed) - 25;
	compress(packed + 25, &room, runs, sizeof(runs));
	packed[11] = (uint8_t) (room + 10);
	play(packed, 25 + room, false);
	check("CSW packed with zlib", strcmp(played, "0:10x100 0:3500 "), 0);
	PLAYS("generalized", false, "0:100x3 1:50 0:60 1:10x2 1:20x4 1:3500 ", TZX, 0x19, 41, 0, 0, 0, 0, 0, 2, 0, 0, 0, 2, 2, 3, 0, 0, 0, 2, 2,
		0, 100, 0, 0, 0, 0, 50, 0, 60, 0, 0, 3, 0, 1, 1, 0, 0, 10, 0, 10, 0, 0, 20, 0, 20, 0, 0x60);
	PLAYS("generalized, with given levels", false, "1:10 1:8 0:9 1:7 ", TZX, 0x19, 27, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 1, 4,
		0, 7, 0, 1, 8, 0, 2, 9, 0, 3, 10, 0, 0xD8);
	PLAYS("Kansas City, the MSX's", false, "0:729x3 1:1458x2 1:729x4 1:1458x14 1:729x8 1:3500 ",
		TZX, 0x4B, 13, 0, 0, 0, 1, 0, 0xD9, 2, 3, 0, 0xB2, 5, 0xD9, 2, 0x24, 0x54, 0x01);
	PLAYS("Kansas City, another", false, "0:7 1:5x4 1:9x8 1:3500 ", TZX, 0x4B, 13, 0, 0, 0, 0, 0, 7, 0, 1, 0, 9, 0, 5, 0, 0x12, 0x69, 0x80);

	// Commodore's: a wave is low and then high, a byte of 8 clocks or three of one each after a 0
#define COMMODORE(version, computer, video, size) 'C', '6', '4', '-', 'T', 'A', 'P', 'E', '-', 'R', 'A', 'W', version, computer, video, 0, size, 0, 0, 0
	PLAYS("C64 tap", false, "0:4x2 0:188x2 0:1000 1:1001 0:4x2 ", COMMODORE(1, 0, 0, 7), 1, 0x2F, 0, 0xD1, 7, 0, 1);
	PLAYS("C64 tap of the first version", false, "0:1024x2 0:12x2 ", COMMODORE(0, 0, 0, 2), 0, 3);
	PLAYS("C64 tap longer than it says", false, "0:4x2 ", COMMODORE(1, 0, 0, 1), 1, 2, 3);
	PLAYS("C64 tap shorter than it says", false, "0:4x2 0:8x2 ", COMMODORE(1, 0, 0, 200), 1, 2);
	PLAYS("C64 tap that doesn't say", false, "0:4x2 0:8x2 ", COMMODORE(1, 0, 0, 0), 1, 2);
	PLAYS("C64 tap whose last wave is cut short", false, "0:4x2 ", COMMODORE(1, 0, 0, 4), 1, 0, 9, 9);
	PLAYS("C64 tap with a wave of no time", false, "0:4x2 0:8x2 ", COMMODORE(1, 0, 0, 6), 1, 0, 0, 0, 0, 2);
	PLAYS("C64 tap with nothing on it", false, "none", COMMODORE(1, 0, 0, 0));
	PLAYS("C64 tap of a version to come", false, "none", COMMODORE(3, 0, 0, 1), 1);
	PLAYS("C16 tap of half waves", false, "1:8 0:16 1:300 ", 'C', '1', '6', '-', 'T', 'A', 'P', 'E', '-', 'R', 'A', 'W', 2, 2, 0, 0, 6, 0, 0, 0,
		1, 2, 0, 0x2C, 1, 0);
	static const struct {
		uint8_t computer, video;
		uint32_t hz;
	} speeds[] = { { 0, 0, 985248 }, { 0, 1, 1022727 }, { 0, 2, 1022727 }, { 1, 0, 1108405 }, { 1, 1, 1022727 }, { 2, 0, 886724 },
		{ 0, 0x30, 985248 }, { 0x2E, 0x2D, 985248 } };
	for (size_t i = 0; i < sizeof(speeds) / sizeof(*speeds); i++) {
		uint8_t const image[] = { COMMODORE(1, speeds[i].computer, speeds[i].video, 1), 1 };
		struct ArqTape* const c = arqTapeOpen(image, sizeof(image));
		check("a Commodore's clocks a second", c ? c->hz : 0, speeds[i].hz);
		check("where a Commodore's tape plays", c ? arqTapePlays(c, 0) : 9, 0);
		arqTapeClose(c);
	}

	// A tone, a jump over the next to a third, then a jump back to the start and a fourth: the one back is passed over
	{
		static const uint8_t image[] = { TZX, 0x12, 7, 0, 1, 0, 0x23, 2, 0, 0x12, 8, 0, 1, 0, 0x12, 9, 0, 1, 0, 0x23, 0xFC, 0xFF, 0x12, 6, 0, 1, 0 };
		static const uint32_t plays[] = { 0, 3, 2, 3, 5, 5, 6 };
		struct ArqTape* const c = arqTapeOpen(image, sizeof(image));
		for (uint32_t i = 0; i < sizeof(plays) / sizeof(*plays); i++) {
			check("where a tape with jumps plays", c ? arqTapePlays(c, i) : 99, plays[i]);
		}
		arqTapeClose(c);
		static const uint8_t back[] = { TZX, 0x23, 2, 0, 0x12, 7, 0, 1, 0, 0x23, 0xFF, 0xFF };
		struct ArqTape* const d = arqTapeOpen(back, sizeof(back));
		check("a tape whose sound is only jumped back to opens", d != NULL, true);
		arqTapeClose(d);
	}

	// An MSX's: a byte is a 0, its bits from the lowest and two 1s; the mark is found anywhere
#define MARK 0x1F, 0xA6, 0xDE, 0xBA, 0xCC, 0x13, 0x7D, 0x74
	PLAYS("cas", false, "0:729x32000 0:1458x2 0:729x4 0:1458x14 0:729x8 0:3500 0:3496500 0:729x8000 0:1458x2 0:729x40 0:3500 0:3496500 ",
		MARK, 0x01, MARK, 0xFF);
	static const uint8_t files[] = { MARK, 'x', 'y', MARK, 0xD0, 0xD0, 0xD0, 0xD0, 0xD0, 0xD0, 0xD0, 0xD0, 0xD0, 0xD0, 'n', 'a', 'm', 'e', ' ', ' ',
		MARK, 1, 2, 3 };
	struct ArqTape* const cas = arqTapeOpen(files, sizeof(files));
	check("cas blocks", cas->count, 3);
	check("a file's header", cas->blocks[1].id, 0xD0);
	check("its tone", cas->blocks[1].pilotPulses, 32000);
	check("the gap before it", cas->blocks[0].pause, 3000);
	check("and inside it", cas->blocks[1].pause, 1000);
	check("what's in it", cas->blocks[2].id, 0);
	struct ArqTapeAt place;
	uint32_t length;
	uint8_t got = 0, side;
	arqTapeCue(cas, &place, 2, 100);
	int tone = 0;
	while (tone < 1000 && arqTapeNext(cas, &place, false, &length, &side) == ARQ_TAPE_PULSE && length == 729) {
		tone++;
	}
	check("a tone cut short", tone, 100);
	arqTapeCue(cas, &place, 2, 100);
	arqTapeNext(cas, &place, false, &length, &side);
	for (int i = 1; i <= 2; i++) {
		check("a byte is there", arqTapeByte(cas, &place, &got), true);
		check("the byte", got, i);
	}
	// The rest as pulses: its 3 has two 1s and the two after them
	int longs = 0, shorts = 0;
	for (int i = 0; i < 9 * 2 + 4 * 2 - 4; i++) {
		arqTapeNext(cas, &place, false, &length, &side);
		longs += length == 1458, shorts += length == 729;
		check("no byte from inside one", arqTapeByte(cas, &(struct ArqTapeAt) { .block = place.block, .byte = place.byte, .stage = place.stage, .bit = 5 }, &got), false);
	}
	// From a byte's stop bits it's the next one, and there's none after the last
	struct ArqTapeAt stops = { .block = place.block, .byte = 0, .stage = place.stage, .bit = 9, .half = 1 };
	check("a byte is there from the last one's stop bits", arqTapeByte(cas, &stops, &got), true);
	check("the byte after those", got, 2);
	stops = (struct ArqTapeAt) { .block = place.block, .byte = 2, .stage = place.stage, .bit = 10 };
	check("none after the last one's", arqTapeByte(cas, &stops, &got), false);
	check("its 0s", longs, 14);
	check("its 1s", shorts, 8);
	while (place.block == 2) {
		arqTapeNext(cas, &place, false, &length, &side);
	}
	check("none past the end", arqTapeByte(cas, &place, &got), false);
	arqTapeClose(cas);

	// In the pause after a block's data, the tape is at the next block and none of it has been read
	static const uint8_t two[] = { TZX, 0x14, 100, 0, 200, 0, 8, 2, 0, 2, 0, 0, 0x40, 0x40, 0x12, 7, 0, 1, 0 };
	struct ArqTape* const pair = arqTapeOpen(two, sizeof(two));
	struct ArqTapeAt after;
	arqTapeSeek(&after, 0);
	uint32_t clocks;
	uint8_t low;
	for (int i = 0; i < 34; i++) {
		arqTapeNext(pair, &after, false, &clocks, &low);
	}
	check("the block in a pause", after.block, 1);
	check("its bytes read", after.byte, 0);
	arqTapeClose(pair);

	// Sharp's samples, after their rate or a header, and recordings
	uint8_t sharp[60] = { 0x40, 0x1F };
	sharp[4] = 0xA0, sharp[59] = 1;
	struct ArqTape* s = arqTapeOpen(sharp, sizeof(sharp));
	check("samples", s && s->samples && s->hz == 8000, 1);
	check("as many as bits", arqTapeSamples(s), 56 * 8);
	check("their levels", arqTapeSample(s, 0) * 8 + arqTapeSample(s, 1) * 4 + arqTapeSample(s, 2) * 2 + arqTapeSample(s, 447), 11);
	check("none past the end", arqTapeSample(s, 448), 0);
	arqTapeClose(s);
	memcpy(sharp, "TAPEname", 9);
	sharp[28] = 0x40, sharp[29] = 0x1F, sharp[32] = 13, sharp[41] = 8;
	s = arqTapeOpen(sharp, sizeof(sharp));
	check("a header's count", arqTapeSamples(s), 13);
	check("its last sample", arqTapeSample(s, 12), 1);
	uint32_t lasts;
	uint8_t up;
	struct ArqTapeAt spot;
	arqTapeSeek(&spot, 0);
	unsigned pulses = 0;
	while (s && arqTapeNext(s, &spot, false, &lasts, &up) == ARQ_TAPE_PULSE) {
		pulses += lasts;
	}
	check("the same as pulses, and the last edge", pulses, 13 + 8);
	arqTapeClose(s);
	uint8_t wav[64] = { 'R', 'I', 'F', 'F', 56, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0, 0x44, 0xAC, 0, 0,
		0, 0, 0, 0, 4, 0, 16, 0, 'd', 'a', 't', 'a', 20, 0, 0, 0, 0, 0x40, 0, 0, 0xFF, 0xFF, 0, 0x40, 0, 0xC0, 0, 0x40, 1, 0, 0, 0, 0, 0x20 };
	s = arqTapeOpen(wav, sizeof(wav));
	check("a recording", s && s->samples && s->hz == 44100 && arqTapeSamples(s) == 5, 1);
	check("its levels", arqTapeSample(s, 0) * 16 + arqTapeSample(s, 1) * 8 + arqTapeSample(s, 2) * 4 + arqTapeSample(s, 3) * 2 + arqTapeSample(s, 4), 25);
	arqTapeClose(s);

	// The same kind as pulses: two parts with a click between them, silence before, and a file cut short
	enum { RATE = 8000, BEFORE = 3000, PART = 400, GAP = 2000 };
	static uint8_t long_[44 + BEFORE + 2 * PART + 2 * GAP];
	memcpy(long_, (const uint8_t[]) { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0, 0x40, 0x1F, 0, 0,
		0, 0, 0, 0, 1, 0, 8, 0, 'd', 'a', 't', 'a', 0xFF, 0xFF, 0, 0 }, 44);
	memset(long_ + 44, 128, sizeof(long_) - 44);
	for (unsigned i = 0; i < PART; i++) {
		long_[44 + BEFORE + i] = long_[44 + BEFORE + PART + 2 * GAP + i] = i / 2 & 1 ? 40 : 220;
	}
	long_[44 + BEFORE + PART + GAP] = 220;
	s = arqTapeOpen(long_, sizeof(long_));
	check("a recording's parts", s && arqTapeToPulses(s) && !s->samples && s->hz == ARQ_TAPE_HZ && s->count == 2, 1);
	if (s && s->count == 2) {
		check("the silence between them, over a click", s->blocks[0].pause >= 490 && s->blocks[0].pause <= 500, 1);
		arqTapeSeek(&spot, 0);
		check("a pulse of it", arqTapeNext(s, &spot, false, &lasts, &up) == ARQ_TAPE_PULSE && up && lasts == 2 * ARQ_TAPE_HZ / RATE, 1);
		check("and the next", arqTapeNext(s, &spot, false, &lasts, &up) == ARQ_TAPE_PULSE && !up && lasts == 2 * ARQ_TAPE_HZ / RATE, 1);
	}
	arqTapeClose(s);
	memset(long_ + 44, 128, sizeof(long_) - 44);
	s = arqTapeOpen(long_, sizeof(long_));
	check("a silent recording", s && !arqTapeToPulses(s), 1);
	arqTapeClose(s);

	// Spoilt images: an image of every block, some of its bytes changed and its end cut off
	static const uint8_t whole[] = { TZX,
		0x10, 1, 0, 2, 0, 0xFF, 1, 0x11, 9, 0, 9, 0, 9, 0, 5, 0, 6, 0, 4, 0, 8, 1, 0, 2, 0, 0, 3, 4, 0x24, 2, 0,
		0x12, 7, 0, 3, 0, 0x25, 0x13, 2, 1, 0, 2, 0, 0x14, 9, 0, 8, 0, 3, 0, 0, 1, 0, 0, 7, 0x15, 9, 0, 1, 0, 8, 1, 0, 0, 5,
		0x20, 0, 0, 0x21, 1, 'g', 0x22, 0x23, 1, 0, 0x2A, 0, 0, 0, 0, 0x2B, 1, 0, 0, 0, 1, 0x30, 1, 'x', 0x31, 1, 1, 'x',
		0x32, 1, 0, 0, 0x33, 1, 0, 0, 0, 0x5A, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0x18, 13, 0, 0, 0, 1, 0, HALF_RATE, 1, 3, 0, 0, 0, 3, 4, 5, 0x19, 41, 0, 0, 0, 1, 0, 2, 0, 0, 0, 2, 2, 3, 0, 0, 0, 2, 2,
		0, 100, 0, 0, 0, 0, 50, 0, 60, 0, 0, 3, 0, 1, 1, 0, 0, 10, 0, 10, 0, 0, 20, 0, 20, 0, 0x60,
		0x4B, 13, 0, 0, 0, 1, 0, 9, 0, 3, 0, 8, 0, 4, 0, 0x24, 0x54, 1, 0x12, 7, 0, 3, 0 };
	static const uint8_t msx[] = { MARK, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 'a', 'b', 'c', 'd', 'e', 'f', MARK, 1, 2, 3, MARK, 4 };
	unsigned opened = 0;
	for (int round = 0; round < 20000; round++) {
		uint8_t image[sizeof(whole)];
		memcpy(image, whole, sizeof(whole));
		for (unsigned n = dice() % 6; n > 0; n--) {
			image[(round & 1 ? 0 : 10) + dice() % (sizeof(whole) - 10)] = (uint8_t) dice();
		}
		size_t size = dice() % 3 ? sizeof(whole) : dice() % sizeof(whole);
		if (round % 5 == 4) {
			memcpy(image, msx, sizeof(msx));
			image[8 + dice() % (sizeof(msx) - 8)] = (uint8_t) dice();
			size = size > sizeof(msx) ? sizeof(msx) : size;
		}
		if (round % 7 == 6) {
			static const uint8_t c64[] = { COMMODORE(1, 0, 0, 12), 1, 2, 0, 9, 9, 0, 3, 0, 0, 0, 1, 0 };
			memcpy(image, c64, sizeof(c64));
			image[12 + dice() % (sizeof(c64) - 12)] = (uint8_t) dice();
			size = size > sizeof(c64) ? sizeof(c64) : size;
		}
		if (round % 11 == 10) {
			memcpy(image, round & 1 ? wav : sharp, sizeof(wav) < sizeof(sharp) ? sizeof(wav) : sizeof(sharp));
			image[dice() % 60] = (uint8_t) dice();
			size = size > 60 ? 60 : size;
		}
		struct ArqTape* const t = arqTapeOpen(image, size);
		if (!t) {
			continue;
		}
		opened++;
		struct ArqTapeAt at;
		arqTapeSeek(&at, 0);
		if (dice() & 1) {
			for (size_t i = 0; i < sizeof(at); i++) {
				((uint8_t*) &at)[i] = dice() & 1 ? 0 : (uint8_t) dice();
			}
			at.block %= t->count + 1;
			arqTapeLoaded(t, &at);
		}
		uint32_t clocks;
		uint8_t level;
		for (int n = 0; n < 2000 && arqTapeNext(t, &at, false, &clocks, &level) != ARQ_TAPE_END; n++) {
			if (level > 1) {
				check("a level", level, 1);
			}
			if (!(dice() & 15)) {
				arqTapeByte(t, &at, &level);
			}
		}
		arqTapeClose(t);
	}
	// NEC's
	static const uint8_t t88[] = { 'P', 'C', '-', '8', '8', '0', '1', ' ', 'T', 'a', 'p', 'e', ' ', 'I', 'm', 'a', 'g', 'e', '(', 'T', '8', '8', ')', 0,
		1, 0, 2, 0, 0, 1, 0, 1, 8, 0, 0, 0, 0, 0, 100, 0, 0, 0, 3, 1, 8, 0, 100, 0, 0, 0, 0xE0, 1, 0, 0,
		1, 1, 15, 0, 0x44, 2, 0, 0, 132, 0, 0, 0, 3, 0, 0xCC, 1, 0xD3, 0x55, 0xAA, 2, 1, 8, 0, 0, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0 };
	struct ArqTape* nec = arqTapeOpen(t88, sizeof(t88));
	check("a .t88", nec && nec->serial && nec->hz == 4800 ? nec->count : 0, 4);
	if (nec && nec->count == 4) {
		const struct ArqTapeBlock* const b = nec->blocks;
		check("its silence", b[0].kind == ARQ_TAPE_SILENCE ? b[0].pilotPulses : 0, 100);
		check("its tone", b[1].kind == ARQ_TAPE_TONE && b[1].number ? b[1].pilotPulses : 0, 480);
		check("its bytes", b[2].kind == ARQ_TAPE_SERIAL && b[2].size == 3 && b[2].number == 44 ? nec->file[b[2].at + 1] : 0, 0x55);
		check("its other tone", b[3].kind == ARQ_TAPE_TONE && !b[3].number ? b[3].pilotPulses : 0, 7);
		struct ArqTapeAt at;
		uint32_t clocks;
		uint8_t level;
		arqTapeSeek(&at, 0);
		check("it plays no pulses", arqTapeNext(nec, &at, false, &clocks, &level), ARQ_TAPE_END);
	}
	arqTapeClose(nec);
	for (size_t size = 25; size < sizeof(t88); size++) {
		arqTapeClose(arqTapeOpen(t88, size));
	}
	static const uint8_t cmts[3][16] = { { 0xD3, 0xD3, 0xD3, 0xD3, 0xD3, 0xD3, 0xD3, 0xD3, 0xD3, 0xD3, 'A' }, { '$', '$', '$', 'A' }, { 0x3A, 0x90, 0, 0x70, 0x3A } };
	for (int i = 0; i < 3; i++) {
		nec = arqTapeOpen(cmts[i], 16);
		check("a .cmt", nec && nec->serial && nec->count == 1 && !nec->blocks[0].number ? nec->blocks[0].size : 0, 16);
		arqTapeClose(nec);
	}
	uint8_t noisy[300];
	memset(noisy, 0xA7, sizeof(noisy));
	memset(noisy + 254, 0xD3, 10);
	nec = arqTapeOpen(noisy, sizeof(noisy));
	check("a .cmt after noise", nec && nec->serial && nec->count == 1 ? nec->blocks[0].size : 0, sizeof(noisy));
	arqTapeClose(nec);
	noisy[258] = 0;
	nec = arqTapeOpen(noisy, sizeof(noisy));
	check("noise alone is no .cmt", nec && nec->serial, 0);
	arqTapeClose(nec);
	check("some spoilt images open", opened > 5000, 1);
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
