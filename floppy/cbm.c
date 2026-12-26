/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "cbm.h"

#include <stdlib.h>
#include <string.h>

// --- The layout of a disk

unsigned cbmSectors(unsigned track) { return track < 18 ? 21 : track < 25 ? 19 : track < 31 ? 18 : 17; }
static unsigned speedOf(unsigned track) { return track < 18 ? 3 : track < 25 ? 2 : track < 31 ? 1 : 0; }

// A cell is four counts of a 16 MHz clock divided by 13 to 16, and a turn is 200 milliseconds
unsigned cbmTurn(unsigned speed) { return 3200000 / (4 * (16 - (speed & 3))) / 8; }

static size_t sectorsBefore(unsigned track) {
	size_t n = 0;
	for (unsigned t = 1; t < track; t++) {
		n += cbmSectors(t);
	}
	return n;
}

// How many tracks a .d64 of this size has, 0 when it isn't one's, and whether it has the bytes for errors
static unsigned d64Tracks(size_t size, bool* errors) {
	for (unsigned tracks = 35; tracks <= 42; tracks++) {
		size_t const sectors = sectorsBefore(tracks + 1);
		if (size == sectors * 256 || size == sectors * 257) {
			*errors = size == sectors * 257;
			return tracks;
		}
	}
	return 0;
}

enum { G64_HEAD = 12, NIB_HEAD = 0x100, NIB_TRACK = 0x2000 };

enum CbmKind cbmIs(const uint8_t* file, size_t size) {
	bool errors;
	if (size > G64_HEAD && !memcmp(file, "GCR-1541", 8)) {
		return size >= G64_HEAD + (size_t) file[9] * 8 ? CBM_G64 : CBM_NONE;
	}
	if (size >= NIB_HEAD + NIB_TRACK && !memcmp(file, "MNIB-1541-RAW", 13)) {
		return CBM_NIB;
	}
	return d64Tracks(size, &errors) ? CBM_D64 : CBM_NONE;
}

// --- Making a track

static void setWeak(struct ArqDiskTrack* t, uint32_t from, uint32_t to) {
	t->weak = t->weak ? t->weak : calloc(1, (t->count + 7) / 8);
	for (uint32_t n = from; t->weak && n < to; n++) {
		t->weak[n >> 3] |= (uint8_t) (0x80 >> (n & 7));
	}
}

// Its cells from whole bytes. Where nothing turns over for longer than any code has it, the drive hears noise. An image can hold what a
// drive heard in such a place: runs of 0s longer than data has, close to each other, and all from the first to the last of them is noise.
static bool finish(struct ArqDiskTrack* t, const uint8_t* bytes, uint32_t size) {
	enum { QUIET = 12, ODD = 5, CLOSE = 24 };
	uint32_t const count = size * 8;
	t->cells = malloc(size);
	t->zones = calloc(1, sizeof(*t->zones));
	t->weak = NULL;
	if (!t->cells || !t->zones) {
		free(t->cells);
		free(t->zones);
		t->cells = NULL, t->zones = NULL;
		return false;
	}
	memcpy(t->cells, bytes, size);
	t->count = count;
	t->zoneCount = 1;
	uint32_t odd = UINT32_MAX;  // where the last run of 0s that data doesn't have ended
	for (uint32_t n = 0, zeros = 0; n < count; n++) {
		if (!(bytes[n >> 3] >> (~n & 7) & 1)) {
			zeros++;
			if (zeros > QUIET) {
				setWeak(t, n, n + 1);
			}
			continue;
		}
		if (zeros >= ODD) {
			if (odd != UINT32_MAX && n - zeros - odd <= CLOSE) {
				setWeak(t, odd, n);
			}
			odd = n;
		}
		zeros = 0;
	}
	return true;
}

// Four bytes as five, each half byte as five cells with never more than two 0s in a row
static void gcr(uint8_t* out, const uint8_t* in) {
	static const uint8_t codes[16] = { 0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17, 0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15 };
	uint64_t bits = 0;
	for (unsigned n = 0; n < 4; n++) {
		bits = bits << 10 | (uint64_t) codes[in[n] >> 4] << 5 | codes[in[n] & 15];
	}
	for (unsigned n = 0; n < 5; n++) {
		out[n] = (uint8_t) (bits >> (32 - 8 * n));
	}
}

// What a .d64's byte for a sector says is wrong with it: the job codes DOS gives
enum { NO_HEADER = 2, NO_SYNC, NO_DATA, BAD_DATA, BAD_HEADER = 9, OTHER_ID = 11 };

static bool d64Track(const uint8_t* file, size_t size, unsigned half, struct ArqDiskTrack* out) {
	enum { SYNC = 5, HEADER = 10, GAP = 9, DATA = 325, SECTOR = SYNC + HEADER + GAP + SYNC + DATA };
	bool errors;
	unsigned const tracks = d64Tracks(size, &errors), track = half / 2 + 1;
	if (half & 1 || track > tracks) {
		return false;
	}
	size_t const first = sectorsBefore(track), all = sectorsBefore(tracks + 1);
	const uint8_t* const id = file + sectorsBefore(18) * 256 + 0xA2;
	unsigned const sectors = cbmSectors(track), turn = cbmTurn(speedOf(track)), between = turn / sectors;
	static const uint8_t sync[SYNC] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	uint8_t* const line = malloc(2 * turn);
	if (!line) {
		return false;
	}
	memset(line, 0x55, turn);
	for (unsigned s = 0; s < sectors; s++) {
		const uint8_t* const data = file + (first + s) * 256;
		unsigned const wrong = errors ? file[all * 256 + first + s] : 0;
		uint8_t* p = line + s * between;
		uint8_t const id1 = (uint8_t) (id[0] ^ (wrong == OTHER_ID ? 0xFF : 0)), id2 = id[1];
		uint8_t const sum = (uint8_t) (s ^ track ^ id1 ^ id2 ^ (wrong == BAD_HEADER ? 0xFF : 0));
		uint8_t const header[8] = { wrong == NO_HEADER ? 0 : 8, sum, (uint8_t) s, (uint8_t) track, id2, id1, 15, 15 };
		if (wrong != NO_SYNC) {
			memcpy(p, sync, SYNC);
		}
		gcr(p + SYNC, header);
		gcr(p + SYNC + 5, header + 4);
		p += SYNC + HEADER + GAP;
		if (wrong != NO_SYNC) {
			memcpy(p, sync, SYNC);
		}
		p += SYNC;
		uint8_t block[260] = { wrong == NO_DATA ? 0 : 7 }, check = wrong == BAD_DATA ? 0xFF : 0;
		for (unsigned n = 0; n < 256; n++) {
			block[n + 1] = data[n];
			check ^= data[n];
		}
		block[257] = check;
		for (unsigned n = 0; n < 260; n += 4) {
			gcr(p + n / 4 * 5, block + n);
		}
	}
	// (A drive that formats a disk steps between tracks, so their first sectors don't lie side by side)
	unsigned const shift = track * (turn / 9 + 41) % turn;
	memmove(line + turn, line, turn);
	bool const made = finish(out, line + turn - shift, turn);
	free(line);
	return made;
}

static bool g64Track(const uint8_t* file, size_t size, unsigned half, struct ArqDiskTrack* out) {
	if (half >= file[9]) {
		return false;
	}
	const uint8_t* const e = file + G64_HEAD + half * 4;
	size_t const at = e[0] | (size_t) e[1] << 8 | (size_t) e[2] << 16 | (size_t) e[3] << 24;
	if (!at || at > size - 2 || size < 2) {
		return false;
	}
	size_t const length = file[at] | (size_t) file[at + 1] << 8;
	return length && length <= CBM_CELLS_MOST / 8 && length <= size - 2 - at && finish(out, file + at + 2, (uint32_t) length);
}

// A .nib has 8 KB of each track, which is more than a turn: how long the turn is shows where the bytes come again. The drive took them in
// a byte at a time from the last sync, so a sync can be a byte longer the second time, and only the bytes up to a few syncs on are the same.
static uint32_t nibTurn(const uint8_t* b, unsigned speed, uint32_t* start) {
	uint32_t const usual = cbmTurn(speed), least = usual - usual / 20;
	uint32_t const most = usual + usual / 20 < NIB_TRACK - 64 ? usual + usual / 20 : NIB_TRACK - 64;
	uint32_t from = 0;
	while (from < 1000 && !(b[from] == 0xFF && b[from + 1] != 0xFF)) {
		from++;
	}
	from = from == 1000 ? 0 : from + 1;
	uint32_t best = 0, bestSame = 0;
	for (uint32_t length = least; length <= most && from + length + 32 < NIB_TRACK; length++) {
		uint32_t same = 0;
		uint32_t const room = NIB_TRACK - from - length < 400 ? NIB_TRACK - from - length : 400;
		for (uint32_t n = 0; n < room; n++) {
			same += b[from + n] == b[from + n + length];
			if (n == 24 && same < 12) {
				break;
			}
		}
		if (same > bestSame) {
			bestSame = same, best = length;
		}
	}
	*start = from;
	return bestSame >= 24 ? best : usual < NIB_TRACK - from ? usual : NIB_TRACK - from;
}

// The bytes from one sync to the next, from a place on: where they start, and how many there are before the next sync's
static uint32_t nibBlock(const uint8_t* b, uint32_t* at, uint32_t end) {
	uint32_t n = *at;
	while (n < end && b[n] != 0xFF) {
		n++;
	}
	while (n < end && b[n] == 0xFF) {
		n++;
	}
	*at = n;
	// (Noise can have two FFs in a row too. A sync as short as that is missed both times, which does no harm.)
	while (n + 2 < end && !(b[n] == 0xFF && b[n + 1] == 0xFF && b[n + 2] == 0xFF)) {
		n++;
	}
	return n + 2 < end ? n - *at : 0;
}

// Whether a block is one of DOS's sectors, and its sum is right
static bool nibGood(const uint8_t* b, uint32_t size) {
	static const uint8_t values[32] = { 16, 16, 16, 16, 16, 16, 16, 16, 16, 8, 0, 1, 16, 12, 4, 5, 16, 16, 2, 3, 16, 15, 6, 7, 16, 9, 10, 11, 16, 13, 14, 16 };
	uint8_t sum = 0;
	for (unsigned n = 0; size >= 325 && n < 258; n++) {
		unsigned const at = n * 10, pair = (unsigned) (b[at >> 3] << 8 | b[(at >> 3) + 1]) >> (6 - (at & 7)) & 0x3FF;
		unsigned const high = values[pair >> 5], low = values[pair & 31];
		if (high > 15 || low > 15 || (!n && (high << 4 | low) != 7)) {
			return false;
		}
		sum ^= (uint8_t) (n ? high << 4 | low : 0);
	}
	return size >= 325 && !sum;
}

static unsigned bitOf(const uint8_t* b, uint32_t n) { return b[n >> 3] >> (~n & 7) & 1; }

// Whether most of the fluxes in some cells come evenly, three cells apart or more: a gap that a drive's clock slips in now and then
static bool even(const uint8_t* b, uint32_t from, uint32_t to) {
	uint32_t ones = 0, same = 0, last = from, apart = 0;
	for (uint32_t n = from; n < to; n++) {
		if (bitOf(b, n)) {
			same += n - last == apart && apart >= 3;
			apart = n - last, last = n, ones++;
		}
	}
	return same * 2 >= ones;
}

// The turn's start comes again at the end of a .nib's track. What a drive heard differently the second time, between two syncs, is weak:
// that isn't so of a sector with the right sum, a cell or two that were heard wrong once, nor a gap that's even both times.
static void nibWeak(struct ArqDiskTrack* t, const uint8_t* b, uint32_t start, uint32_t length) {
	enum { SAME = 64, FEW = 8, SUMMED = 258 * 10 };
	if (!start) {
		return;
	}
	uint32_t one = start - 1, two = one + length;  // (the turn starts after a sync)
	for (unsigned blocks = 0; blocks < 64; blocks++) {
		uint32_t const sizeOne = nibBlock(b, &one, start + length), sizeTwo = nibBlock(b, &two, NIB_TRACK);
		if (!sizeOne || !sizeTwo) {
			return;
		}
		uint32_t const bitsOne = sizeOne * 8, bitsTwo = sizeTwo * 8, least = bitsOne < bitsTwo ? bitsOne : bitsTwo;
		uint32_t before = 0, after = 0;
		while (before < least && bitOf(b + one, before) == bitOf(b + two, before)) {
			before++;
		}
		while (after < least - before && bitOf(b + one, bitsOne - 1 - after) == bitOf(b + two, bitsTwo - 1 - after)) {
			after++;
		}
		uint32_t from = before, to = bitsOne - after;
		if (nibGood(b + one, sizeOne) && from < SUMMED) {
			from = to;
		}
		if (before >= SAME && to > from + FEW && !(even(b + one, from, to) && even(b + two, before, bitsTwo - after))) {
			setWeak(t, (one - start) * 8 + from, (one - start) * 8 + to);
		}
		one += sizeOne, two += sizeTwo;
	}
}

static bool nibTrack(const uint8_t* file, size_t size, unsigned half, struct ArqDiskTrack* out) {
	for (unsigned n = 0; 0x11 + n * 2 < NIB_HEAD && NIB_HEAD + (size_t) (n + 1) * NIB_TRACK <= size; n++) {
		if (file[0x10 + n * 2] == half + 2) {
			const uint8_t* const b = file + NIB_HEAD + n * NIB_TRACK;
			uint32_t start;
			uint32_t const length = nibTurn(b, file[0x11 + n * 2] & 3, &start);
			if (!finish(out, b + start, length)) {
				return false;
			}
			nibWeak(out, b, start, length);
			return true;
		}
	}
	return false;
}

bool cbmTrack(enum CbmKind kind, const uint8_t* file, size_t size, unsigned half, struct ArqDiskTrack* out) {
	return kind == CBM_D64 ? d64Track(file, size, half, out) : kind == CBM_G64 ? g64Track(file, size, half, out) :
		kind == CBM_NIB && nibTrack(file, size, half, out);
}
