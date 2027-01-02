/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "cbm.h"

#include "crc32.h"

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

// A .d71's sectors, and whether it has the bytes for errors
enum { D71_SIDE = 683, D71_TRACKS = 35 };
static bool isD71(size_t size) { return size == 2 * D71_SIDE * 256 || size == 2 * D71_SIDE * 257; }

enum { G64_HEAD = 12, NIB_HEAD = 0x100, NIB_TRACK = 0x2000 };

enum CbmKind cbmIs(const uint8_t* file, size_t size) {
	bool errors;
	if (size > G64_HEAD && !memcmp(file, "GCR-1541", 8)) {
		return size >= G64_HEAD + (size_t) file[9] * 8 ? CBM_G64 : CBM_NONE;
	}
	if (size > G64_HEAD && !memcmp(file, "GCR-1571", 8)) {
		return size >= G64_HEAD + (size_t) file[9] * 8 ? CBM_G71 : CBM_NONE;
	}
	if (isD71(size)) {
		return CBM_D71;
	}
	if (size >= NIB_HEAD + NIB_TRACK && !memcmp(file, "MNIB-1541-RAW", 13)) {
		return CBM_NIB;
	}
	return d64Tracks(size, &errors) ? CBM_D64 : CBM_NONE;
}

// A number in sevens of bits, the highest first; the last byte has its top bit clear
static size_t packedNumber(const uint8_t* file, size_t size, size_t* at) {
	size_t number = 0;
	for (unsigned n = 0; n < 4 && *at < size; n++) {
		uint8_t const byte = file[(*at)++];
		number = number << 7 | (byte & 0x7F);
		if (!(byte & 0x80)) {
			return number;
		}
	}
	return 0;
}

// The first byte is one that's rare in the .nib. Where it comes up again there's either a 0, for that byte itself, or how many bytes come once more
// and how far back they are; any other byte is itself
uint8_t* cbmUnpack(const uint8_t* file, size_t size, size_t* unpacked) {
	enum { MOST = NIB_HEAD + CBM_HALF_TRACKS * NIB_TRACK };
	if (size < 1 + 13 || memcmp(file + 1, "MNIB-1541-RAW", 13) != 0) {
		return NULL;
	}
	uint8_t* const out = malloc(MOST);
	size_t count = 0, at = 1;
	while (out && at < size) {
		uint8_t const byte = file[at++];
		size_t length = 1, back = 0;
		if (byte == file[0] && at < size && file[at]) {
			length = packedNumber(file, size, &at);
			back = packedNumber(file, size, &at);
			if (!length || !back || back > count) {
				break;
			}
		} else if (byte == file[0] && at++ >= size) {
			break;
		}
		if (length > MOST - count) {
			break;
		}
		if (!back) {
			out[count++] = byte;
		}
		for (; back && length; length--, count++) {
			out[count] = out[count - back];
		}
		if (at == size) {
			*unpacked = count;
			return out;
		}
	}
	free(out);
	return NULL;
}

unsigned cbmHeads(enum CbmKind kind) { return kind == CBM_D71 || kind == CBM_G71 ? 2 : 1; }

// --- Making a track

static void setWeak(struct ArqDiskTrack* t, uint32_t from, uint32_t to) {
	t->weak = t->weak ? t->weak : calloc(1, (t->count + 7) / 8);
	for (uint32_t n = from; t->weak && n < to && n < t->count; n++) {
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

static bool d64Track(const uint8_t* file, size_t size, unsigned half, unsigned head, struct ArqDiskTrack* out) {
	enum { SYNC = 5, HEADER = 10, GAP = 9, DATA = 325, SECTOR = SYNC + HEADER + GAP + SYNC + DATA };
	bool const both = isD71(size);
	bool errors = size == 2 * D71_SIDE * 257;
	unsigned const tracks = both ? D71_TRACKS : d64Tracks(size, &errors), track = half / 2 + 1, number = track + head * D71_TRACKS;
	if (half & 1 || track > tracks) {
		return false;
	}
	size_t const first = sectorsBefore(track) + head * D71_SIDE, all = both ? 2 * D71_SIDE : sectorsBefore(tracks + 1);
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
		uint8_t const sum = (uint8_t) (s ^ number ^ id1 ^ id2 ^ (wrong == BAD_HEADER ? 0xFF : 0));
		uint8_t const header[8] = { wrong == NO_HEADER ? 0 : 8, sum, (uint8_t) s, (uint8_t) number, id2, id1, 15, 15 };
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

// A .g64 can be made of a .nib, whose bytes in a long sync are 27 cycles apart where one takes 28 at speed 2 (nibLongSyncs below). In a track
// that is nearly all sync that makes the turn too long, and everything else on it too short: how many bytes to leave out, and where.
static uint32_t g64Excess(const uint8_t* b, uint32_t length, unsigned speed, uint32_t* at) {
	enum { HUGE_SYNC = 2048, REAL = 28, OVER = 50 };
	uint32_t longest = 0;
	for (uint32_t n = 0, ones = 0; n < length; n++) {
		ones = b[n] == 0xFF ? ones + 1 : 0;
		if (ones > longest) {
			longest = ones, *at = n + 1 - ones;
		}
	}
	uint32_t const turn = cbmTurn(speed);
	return speed == 2 && longest >= HUGE_SYNC && length > turn + turn / OVER ? longest / REAL : 0;
}

static void nibBlank(struct ArqDiskTrack* t);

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
	if (!length || length > CBM_CELLS_MOST / 8 || length > size - 2 - at) {
		return false;
	}
	const uint8_t* const b = file + at + 2;
	const uint8_t* const s = file + G64_HEAD + file[9] * 4 + half * 4;
	bool const whole = !(s[1] | s[2] | s[3]) && s[0] < 4;  // (one speed all round)
	uint32_t const bytes = (uint32_t) length;
	uint32_t from = 0;
	uint32_t const excess = whole ? g64Excess(b, bytes, s[0], &from) : 0;
	if (!excess) {
		return finish(out, b, bytes);
	}
	uint8_t* const cut = malloc(bytes);
	if (!cut) {
		return false;
	}
	memcpy(cut, b, from);
	memcpy(cut + from, b + from + excess, bytes - from - excess);
	bool const made = finish(out, cut, bytes - excess);
	free(cut);
	if (made) {
		nibBlank(out);  // (it has what the drive made up where nothing was written, as a .nib does)
	}
	return made;
}

// Where the first sync of a track ends that has none before a place, 0 without one. (A short one: some have a sync nearly all the way round,
// and any turn has that)
static uint32_t nibOnlySync(const uint8_t* b, uint32_t after) {
	enum { SYNC = 2, MOST = 64 };
	for (uint32_t n = 0, ones = 0; n < NIB_TRACK; n++) {
		if (b[n] == 0xFF) {
			ones++;
			continue;
		}
		if (ones >= SYNC) {
			return n > after && ones <= MOST ? n : 0;
		}
		ones = 0;
	}
	return 0;
}

// The length of a turn that has one sync only, with little but filler after it: the file starts after that, and what comes after it in the
// file is that start again. 0 for any other. (A protection times how long the sync is, so the length has to be right. What wrote the file put
// too many bytes in it, as nibLongSyncs has it: one every 27 cycles at speed 2 where a byte takes 28, and one cycle early at the others too. On
// a track that's nearly all sync that makes the turn 200 milliseconds: huge asks for only those)
static uint32_t nibTurnOneSync(const uint8_t* b, unsigned speed, uint32_t least, uint32_t most, bool huge) {
	enum { SYNC = 2, ALIKE = 32, HUGE_SYNC = 2048 };  // (not all of them the same byte: that's found anywhere in filler)
	uint32_t end = 0, sync = 0;
	for (uint32_t n = 0, ones = 0; n < NIB_TRACK; n++) {
		if (b[n] == 0xFF) {
			ones++;
			continue;
		}
		if (ones >= SYNC) {
			if (end) {
				return 0;
			}
			end = n, sync = ones;
		}
		ones = 0;
	}
	if (!end || end + ALIKE > NIB_TRACK || memcmp(b, b + end, ALIKE) || !memcmp(b, b + 1, ALIKE) || (huge && sync < HUGE_SYNC)) {
		return 0;
	}
	uint32_t turn = end;
	if (sync >= HUGE_SYNC) {
		// (That's a byte or two too short for some, which take a usual turn or a longer one)
		uint32_t const real = 32 - 2 * (speed & 3);
		turn -= sync - (sync * (real - 1) + real / 2) / real;
		turn = turn < cbmTurn(speed) ? cbmTurn(speed) : turn;
	}
	return turn >= least && turn <= most ? turn : 0;
}

// Where blocks have no syncs between them, the drive can gain or lose a byte from one to the next, another time the second time around. So a
// block tells how long the turn is only as far as it goes. This is the length at which the longest stretch comes again, whose start at gets,
// 0 where none is long, or where one that isn't just a few bytes longer or shorter has one half as long as is enough: blocks can be alike.
// (Filler tells nothing here either.) Only for a track that has hardly any syncs, and short ones.
static uint32_t nibTurnBlock(const uint8_t* b, uint32_t least, uint32_t most, uint32_t* at) {
	enum { ENOUGH = 80, SLIPS = 8, SYNC = 2, LONGEST = 4, MOST = 4 };
	for (uint32_t n = 0, ones = 0, syncs = 0; n < NIB_TRACK; n++) {
		ones = b[n] == 0xFF ? ones + 1 : 0;
		syncs += ones == SYNC;
		if (ones > LONGEST || syncs > MOST) {
			return 0;
		}
	}
	uint16_t all[NIB_TRACK];
	uint32_t best = 0, bestSame = 0;
	for (uint32_t length = least; length <= most; length++) {
		uint32_t longest = 0, same = 0, from = 0, start = 0;
		for (uint32_t one = 0; one + length < NIB_TRACK; one++) {
			if (b[one] != b[one + length]) {
				same = 0, from = one + 1;
				continue;
			}
			same += one > from + 4 && b[one] != b[one - 5] && b[one] != b[one - 1];
			if (same > longest) {
				longest = same, start = from;
			}
		}
		all[length] = (uint16_t) longest;
		if (longest > bestSame) {
			bestSame = longest, best = length, *at = start;
		}
	}
	for (uint32_t length = least; length <= most; length++) {
		if ((length + SLIPS < best || length > best + SLIPS) && all[length] >= ENOUGH / 2) {
			return 0;
		}
	}
	return bestSame >= ENOUGH ? best : 0;
}

// What five cells of GCR stand for: 16 is none of its codes
static const uint8_t NIBBLES[32] = { 16, 16, 16, 16, 16, 16, 16, 16, 16, 8, 0, 1, 16, 12, 4, 5, 16, 16, 2, 3, 16, 15, 6, 7, 16, 9, 10, 11, 16, 13, 14, 16 };

// A sector's header from its first five bytes: 8, a sum, its number and track. 0 where it isn't one
static uint32_t nibHeader(const uint8_t* b) {
	uint64_t cells = 0;
	uint32_t header = 0;
	for (unsigned i = 0; i < 5; i++) {
		cells = cells << 8 | b[i];
	}
	for (unsigned i = 0; i < 8; i++) {
		uint8_t const nibble = NIBBLES[cells >> (35 - i * 5) & 31];
		if (nibble > 15) {
			return 0;
		}
		header = header << 4 | nibble;
	}
	return header >> 24 == 8 ? header : 0;
}

// Whether that's the header of a sector there can be: other formats have some with numbers of their own
static bool nibSector(const uint8_t* b) {
	enum { SECTORS = 24, TRACKS = 42 };
	uint32_t const header = nibHeader(b), track = header & 0xFF;
	bool const filler = b[1] == 0x55 && b[2] == 0x55 && b[3] == 0x55;  // (it reads as sector 15 of track 15)
	return !filler && header && (header >> 8 & 0xFF) < SECTORS && track && track <= TRACKS;
}

// Whether two places have the headers of two sectors (their sums differ from what they're of by the disk's name, the same all over it)
static bool nibOthers(const uint8_t* one, const uint8_t* two) {
	uint32_t const a = nibHeader(one), b = nibHeader(two), both = a ^ b;
	return a && b && both && !((both >> 16 ^ both >> 8 ^ both) & 0xFF);
}

// The length of a turn by its sectors' headers: how far it is from the first to where it comes again, with only others of its track between
// them. 0 where it doesn't, or that's no length a turn has at any speed (a file can have a track's speed wrong). at gets where the first is
static uint32_t nibTurnHeaders(const uint8_t* b, uint32_t* at) {
	enum { FEWEST = 10, SECTORS = 32 };
	uint32_t const least = cbmTurn(0) - cbmTurn(0) / 20, most = cbmTurn(3) + cbmTurn(3) / 20;
	uint32_t first = 0, seen = 0;
	unsigned count = 0;
	for (uint32_t n = 1; n + 5 <= NIB_TRACK; n++) {
		uint32_t const header = b[n - 1] == 0xFF && b[n] != 0xFF ? nibHeader(b + n) : 0;
		if (!header) {
			continue;
		}
		uint32_t const sector = header >> 8 & 0xFF;
		if (count && header == first) {
			return count >= FEWEST && n - *at >= least && n - *at <= most ? n - *at : 0;
		}
		if (sector >= SECTORS || seen >> sector & 1 || (count && (header ^ first) & 0xFF)) {
			return 0;
		}
		if (!count) {
			first = header, *at = n;
		}
		seen |= 1u << sector, count++;
	}
	return 0;
}

// The dump program lost its place on a track of the DOS's sectors and began it again: they go 8, 1 to 7, then from 0 on. No turn has that, and a
// drive sent round it can miss those the DOS waits for. The last run of them is as the disk had it, when just the sectors it lacks have
// room in what's left of a turn: that run, and filler for them.
static bool nibBeganAgain(const uint8_t* b, unsigned speed, uint8_t* mended) {
	enum { FEWEST = 10, FILLER = 0x55, GAP = 8, SYNC = 5 };
	static const uint8_t sectors[4] = { 17, 18, 19, 21 };
	uint32_t const all = sectors[speed & 3], turn = cbmTurn(speed), shortest = cbmTurn(0) - cbmTurn(0) / 20;
	uint32_t at = 0, last = 0, first = 0, breaks = 0, run = 0, track = 0, was[21] = { 0 };
	bool soon = false;  // whether a sector came again long before a turn was over
	for (uint32_t n = 1; n + 5 <= NIB_TRACK; n++) {
		uint32_t const header = b[n - 1] == 0xFF && b[n] != 0xFF ? nibHeader(b + n) : 0;
		if (!header) {
			continue;
		}
		uint32_t const sector = header >> 8 & 0xFF;
		if (sector >= all || (track && track != (header & 0xFF))) {
			return false;
		}
		track = header & 0xFF;
		if (was[sector] && n - was[sector] >= shortest) {
			return false;  // (that's a turn, at some speed, and it may have an odd sector at its end)
		}
		soon = soon || was[sector];
		was[sector] = n;
		if (!run || sector != (last + 1) % all) {
			breaks += run != 0;
			run = 0, at = n, first = sector;
		}
		last = sector, run++;
	}
	if (!soon || breaks > 2 || run < FEWEST || run >= all || first) {
		return false;
	}
	while (at && b[at - 1] == 0xFF) {
		at--;
	}
	uint32_t const got = NIB_TRACK - at, each = turn / all, lacks = all - run;
	if (got >= turn || turn - got < lacks * each - each / 2 || turn - got > lacks * each + each) {
		return false;
	}
	memcpy(mended, b + at, got);
	memset(mended + got, FILLER, at);
	// (Each of those had a sync, and the DOS gives up where it's without one for longer than two sectors)
	for (uint32_t n = 0; n < lacks; n++) {
		memset(mended + got + GAP + n * ((turn - got) / lacks), 0xFF, SYNC);
	}
	return true;
}

// A .nib has 8 KB of each track, which is more than a turn: how long the turn is shows where its start comes again. The drive took the bytes
// in from the last sync, so they are the same until the next, and that can be a byte longer the second time. Sectors are often alike but for
// their headers: a length that has those wrong is wrong, however much else is the same, and filler (GCR's comes again every five bytes) tells
// nothing. Two headers of different sectors are never the same place. The gaps can be heard otherwise the second time, so the length that is clearly the best will do. start is after the first
// sync and the turn goes on to the end of that sync the second time; again is where the file's first byte comes again.
static uint32_t nibTurn(const uint8_t* b, unsigned speed, uint32_t* start, uint32_t* again) {
	enum { COMPARED = 800, WRONG = 8, TOGETHER = 5, HOPELESS = -400, ENOUGH = 8, CLEAR = 24 };
	uint32_t const usual = cbmTurn(speed), least = usual - usual / 20;
	uint32_t const most = usual + usual / 20 < NIB_TRACK - 32 ? usual + usual / 20 : NIB_TRACK - 32;
	uint32_t from = 0;
	while (from < 1000 && !(b[from] == 0xFF && b[from + 1] != 0xFF)) {
		from++;
	}
	from = from == 1000 ? 0 : from + 1;
	uint32_t best = 0, bestEnd = 0;
	int32_t bestScore = HOPELESS, nextScore = HOPELESS;
	bool known = false;
	// (A gap where writing stopped is heard another way all along, which looks like a hundred things wrong. Taking it as a few shows more
	// lengths, wrong ones too when sectors are alike: so only where there's no telling without)
	for (unsigned lenient = 0; lenient < 2 && !known; lenient++) {
		best = bestEnd = 0, bestScore = nextScore = HOPELESS;
		for (uint32_t length = least; length <= most; length++) {
			int32_t score = 0;
			uint32_t end = from + length, wrong = 0;
			for (uint32_t one = 0, two = length; one < COMPARED && two < NIB_TRACK; one++, two++) {
				if ((!one || (b[one - 1] == 0xFF && b[two - 1] == 0xFF)) && two + 5 <= NIB_TRACK && nibOthers(b + one, b + two)) {
					score = HOPELESS;
					break;
				}
				if (b[one] == 0xFF && b[two] == 0xFF) {
					while (one + 1 < COMPARED && b[one + 1] == 0xFF) {
						one++;
					}
					while (two + 1 < NIB_TRACK && b[two + 1] == 0xFF) {
						two++;
					}
					if (one + 1 == from) {
						end = two + 1;
					}
				} else if (b[one] != b[two]) {
					score -= !lenient || wrong++ < TOGETHER ? WRONG : 0;
					if (score <= HOPELESS) {
						break;
					}
				} else {
					score += one > 4 && b[one] != b[one - 5] && b[one] != b[one - 1];
					wrong = 0;
				}
			}
			if (score > bestScore) {
				nextScore = bestScore, bestScore = score, best = length, bestEnd = end;
			} else if (score > nextScore) {
				nextScore = score;
			}
		}
		known = bestScore >= ENOUGH || (!lenient && bestScore - nextScore >= CLEAR);
	}
	uint32_t at = 0;
	// (Where the start comes again isn't how long the turn is after such a sync, however well it fits)
	uint32_t const only = nibTurnOneSync(b, speed, least, most, known || speed == 2);
	uint32_t const headers = known || only ? 0 : nibTurnHeaders(b, &at);
	uint32_t const block = only ? only : known ? 0 : headers ? headers : nibTurnBlock(b, least, most, &at);
	if (block) {
		known = true, from = at, best = block, bestEnd = from + block;
	}
	*start = from;
	if (known && bestEnd >= NIB_TRACK) {
		// (A long turn from there isn't all in the file, or the file ends within its last sync. From the file's own start it is.)
		*start = from = 0, bestEnd = best;
	} else if (!known || bestEnd > NIB_TRACK) {
		// (Nothing says the turn ends with the sync that's before its start. A sector is lost without, so then it starts with that)
		// (Or the file starts with a sector's header: then its sync was just before)
		from = nibSector(b) ? 0 : from;
		for (bool const sector = from && nibHeader(b + from); sector && from && b[from - 1] == 0xFF;) {
			from--;
		}
		*start = from;
		best = usual < NIB_TRACK - from ? usual : NIB_TRACK - from;
		// (Filler all round with a single sync: where the first turn hasn't got it, it's the turn that ends with it. A loader waits for that)
		uint32_t const sync = from ? 0 : nibOnlySync(b, best);
		if (sync) {
			*start = from = sync - best;
		}
		bestEnd = from + best;
	}
	*again = best;
	return bestEnd - from;
}

// How many bytes there are from a place to the next sync; 0 when that isn't there. (A sync's first cells may be the end of the byte before
// it. Noise can have two FFs in a row too. A sync as short as that is missed both times, which does no harm.)
static uint32_t nibSize(const uint8_t* b, uint32_t at, uint32_t end) {
	uint32_t n = at;
	while (n + 2 < end && !(b[n] == 0xFF && b[n + 1] == 0xFF && b[n + 2] == 0xFF)) {
		n++;
	}
	return n + 2 < end ? n - at : 0;
}

// The same of what follows the next sync from a place on, which moves there
static uint32_t nibBlock(const uint8_t* b, uint32_t* at, uint32_t end) {
	uint32_t n = *at;
	while (n < end && b[n] != 0xFF) {
		n++;
	}
	while (n < end && b[n] == 0xFF) {
		n++;
	}
	*at = n;
	return nibSize(b, n, end);
}

// Whether a block is one of DOS's sectors, and its sum is right
static bool nibGood(const uint8_t* b, uint32_t size) {
	uint8_t sum = 0;
	for (unsigned n = 0; size >= 325 && n < 258; n++) {
		unsigned const at = n * 10, pair = (unsigned) (b[at >> 3] << 8 | b[(at >> 3) + 1]) >> (6 - (at & 7)) & 0x3FF;
		unsigned const high = NIBBLES[pair >> 5], low = NIBBLES[pair & 31];
		if (high > 15 || low > 15 || (!n && (high << 4 | low) != 7)) {
			return false;
		}
		sum ^= (uint8_t) (n ? high << 4 | low : 0);
	}
	return size >= 325 && !sum;
}

static unsigned bitOf(const uint8_t* b, uint32_t n) { return b[n >> 3] >> (~n & 7) & 1; }

// Whether a sector with the right sum begins at a cell
static bool goodAt(const struct ArqDiskTrack* t, uint32_t from) {
	enum { SECTOR = 325 };
	uint8_t block[SECTOR];
	if (from + SECTOR * 8 >= t->count) {
		return false;
	}
	for (unsigned i = 0; i < SECTOR; i++) {
		unsigned const at = from + i * 8, shift = at & 7;
		block[i] = (uint8_t) ((t->cells[at >> 3] << 8 | (shift ? t->cells[(at >> 3) + 1] : 0)) >> (8 - shift));
	}
	return nibGood(block, SECTOR);
}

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
static void nibWeak(struct ArqDiskTrack* t, const uint8_t* b, uint32_t start, uint32_t length, uint32_t lost, uint32_t cut) {
	enum { SAME = 64, FEW = 8, SUMMED = 258 * 10 };
	if (!start) {
		return;
	}
	// (What comes before the first sync is in the turn as it was heard the second time)
	uint32_t one = 0, two = length;
	uint32_t sizeOne = nibSize(b, one, start + length), sizeTwo = nibSize(b, two, NIB_TRACK);
	for (unsigned blocks = 0; blocks < 64 && sizeOne && sizeTwo; blocks++) {
		uint32_t const bitsOne = sizeOne * 8, bitsTwo = sizeTwo * 8, least = bitsOne < bitsTwo ? bitsOne : bitsTwo;
		uint32_t before = 0, after = 0;
		while (before < least && bitOf(b + one, before) == bitOf(b + two, before)) {
			before++;
		}
		while (after < least - before && bitOf(b + one, bitsOne - 1 - after) == bitOf(b + two, bitsTwo - 1 - after)) {
			after++;
		}
		bool const second = one < start;
		uint32_t const in = second ? two : one, from = before, to = (second ? bitsTwo : bitsOne) - after;
		bool const summed = from < SUMMED && nibGood(b + in, second ? sizeTwo : sizeOne);
		if (before >= SAME && to > from + FEW && !summed && !(even(b + one, before, bitsOne - after) && even(b + two, before, bitsTwo - after))) {
			// (in the turn, what's from the second time comes after a sync that was put back, and one that was cut short is a byte longer)
			uint32_t const byte = in - start + (second ? lost : 0), at = (byte + (cut && byte >= cut)) * 8;
			setWeak(t, at + from, at + to);
		}
		one += sizeOne, two += sizeTwo;
		sizeOne = nibBlock(b, &one, start + length), sizeTwo = nibBlock(b, &two, NIB_TRACK);
	}
}

// Whether one byte comes again and again somewhere between two cells, which someone wrote then
static bool nibFiller(const uint8_t* cells, uint32_t from, uint32_t to) {
	enum { AGAIN = 7 * 8 };
	uint32_t same = 0;
	for (uint32_t n = from + 8; n < to && same < AGAIN; n++) {
		same = bitOf(cells, n) == bitOf(cells, n - 8) ? same + 1 : 0;
	}
	return same >= AGAIN;
}

// A loader's own sector has three bytes with nothing in them between 55 D5 AA and AA D4: it wants them to be others each time it looks. A dump
// has what the drive heard once
static void nibHole(struct ArqDiskTrack* t) {
	enum { SYNC = 10, BEFORE = 24, HOLE = 24, AFTER = 16 };
	uint32_t ones = 0;
	for (uint32_t n = 0; n + BEFORE + HOLE + AFTER <= t->count; n++) {
		if (bitOf(t->cells, n)) {
			ones++;
			continue;
		}
		uint32_t before = 0, after = 0;
		for (uint32_t i = 0; ones >= SYNC && i < BEFORE; i++) {
			before = before << 1 | bitOf(t->cells, n + i);
		}
		for (uint32_t i = 0; before == 0x55D5AA && i < AFTER; i++) {
			after = after << 1 | bitOf(t->cells, n + BEFORE + HOLE + i);
		}
		if (after == 0xAAD4) {
			setWeak(t, n + BEFORE, n + BEFORE + HOLE);
		}
		ones = 0;
	}
}

// Where writing stopped, once or twice on a track, there may be a few bytes that hold nothing anyone wrote, and a drive hears them another way
// each time. A protection asks for that. They're runs of three 0s or more, which data never has, one after the other: some of them longer
// still, or hardly anything else. (Filler of 22 or 88 has them too. Longer stretches, and ones all round a track, are gaps and codes of a loader's own: those stay.)
static void nibPatches(struct ArqDiskTrack* t) {
	enum { NEAR = 48, RUNS = 5, LONGEST = 32 * 8, MOST = 2, LONG = 5 };
	uint32_t found[MOST][2] = { { 0 } }, from = 0, last = 0, runs = 0, zeros = 0, longest = 0;
	unsigned count = 0;
	for (uint32_t n = 0; n <= t->count; n++) {
		if (n < t->count && !bitOf(t->cells, n)) {
			zeros++;
			continue;
		}
		bool const run = zeros >= 3 && n < t->count;
		if (runs && (n == t->count || (run && n - zeros - last > NEAR))) {
			// (Three of them in two bytes or so are close to all there can be)
			if (runs >= RUNS && last - from <= LONGEST && (longest >= LONG || runs * 16 >= (last - from) * 3) &&
				!nibFiller(t->cells, from, last)) {
				if (count == MOST) {
					return;
				}
				found[count][0] = from, found[count++][1] = last;
			}
			runs = 0;
		}
		if (run) {
			from = runs ? from : n - zeros;
			longest = !runs || zeros > longest ? zeros : longest;
			runs++, last = n;
		}
		zeros = 0;
	}
	for (unsigned i = 0; i < count; i++) {
		setWeak(t, found[i][0], found[i][1]);
	}
}

// Where a few bytes after a sector's end stop, when they're like nothing anyone writes (no pattern comes again in them) and six bytes of
// steady filler follow them up to the next sync: or 0
static uint32_t nibGarbled(const struct ArqDiskTrack* t, uint32_t from) {
	enum { SYNC = 20, LEAST = 34, MOST = 72, FILLER = 48, FILLED = 56, FAR = 160 };  // (the noise can have ten 1s in it)
	uint32_t sync = from, ones = 0;
	while (sync < t->count && sync < from + FAR && ones < SYNC) {
		ones = bitOf(t->cells, sync++) ? ones + 1 : 0;
	}
	if (ones < SYNC) {
		return 0;
	}
	sync -= SYNC;
	uint32_t to = sync;
	while (to > from + 8 && bitOf(t->cells, to - 1) == bitOf(t->cells, to - 9)) {
		to--;
	}
	to -= 8;
	if (to < from + LEAST || to > from + MOST || sync - to < FILLER || sync - to > FILLED) {
		return 0;
	}
	static const uint8_t EVERY[] = { 2, 3, 4, 5, 8 };
	for (unsigned i = 0; i < sizeof EVERY; i++) {
		uint32_t same = 0, all = to - from - EVERY[i];
		for (uint32_t n = from + EVERY[i]; n < to; n++) {
			same += bitOf(t->cells, n) == bitOf(t->cells, n - EVERY[i]);
		}
		if (same * 4 >= all * 3) {
			return 0;
		}
	}
	return to;
}

// The same right after a sector of DOS's whose sum is right, where writing stopped: there two such runs are enough. They can begin in the two
// bytes after the sum already, which say nothing. A protection reads on past the sector, and wants the bytes there to change.
static void nibEnds(struct ArqDiskTrack* t) {
	enum { SYNC = 10, SECTOR = 325, SUMMED = 258 * 10, FAR = 24 * 8, LONG = 5 };
	for (uint32_t n = 0, ones = 0; n + SECTOR * 8 < t->count; n++) {
		if (bitOf(t->cells, n)) {
			ones++;
			continue;
		}
		bool const sync = ones >= SYNC;
		ones = 0;
		if (!sync) {
			continue;
		}
		if (!goodAt(t, n)) {
			continue;
		}
		uint32_t from = 0, last = 0, runs = 0, zeros = 0, longest = 0;
		for (uint32_t k = n + SUMMED, high = 0; k < t->count && k < n + SUMMED + FAR && high < SYNC; k++) {
			if (!bitOf(t->cells, k)) {
				zeros++, high = 0;
				continue;
			}
			if (zeros >= 3) {
				from = runs++ ? from : k - zeros;
				longest = zeros > longest ? zeros : longest;
				last = k;
			}
			zeros = 0, high++;
		}
		if (runs >= 2 && longest >= LONG && !nibFiller(t->cells, from, last)) {
			setWeak(t, from, last);
			continue;
		}
		uint32_t const end = n + SECTOR * 8, stop = nibGarbled(t, end);
		if (stop) {
			setWeak(t, end, stop);
		}
	}
}

static bool hasSync(const uint8_t* cells, uint32_t from, uint32_t to) {
	enum { SYNC = 10 };
	unsigned ones = 0;
	for (uint32_t n = from; n < to && ones < SYNC; n++) {
		ones = bitOf(cells, n) ? ones + 1 : 0;
	}
	return ones >= SYNC;
}

// Whether a cell is in a sector with the right sum
static bool inGood(const struct ArqDiskTrack* t, uint32_t cell) {
	enum { SYNC = 10, SECTOR = 325 * 8 };
	uint32_t ones = 0;
	for (uint32_t n = cell; n-- && cell - n <= SECTOR + SYNC;) {
		ones = bitOf(t->cells, n) ? ones + 1 : 0;
		if (ones == SYNC) {
			uint32_t from = n + SYNC;
			while (from < cell && bitOf(t->cells, from)) {
				from++;
			}
			return goodAt(t, from);
		}
	}
	return false;
}

// Whether a byte over and over is another over and over, from another cell on
static bool sameTurned(uint8_t one, uint8_t two) {
	bool same = false;
	for (unsigned n = 0; n < 8; n++) {
		same |= one == (uint8_t) (two << n | two >> (8 - n));
	}
	return same;
}

// Filler of one byte for long, a few odd ones, then filler of another: writing stopped there and began again. A drive comes out of such a
// place some cells early or late, not the same each time, and what follows, up to a sync, is in step with its bytes only now and then. A
// protection without syncs waits for the turn when it is. (Where the odd ones have a sync themselves, what follows is in step again at once. The DOS
// needs that one where the way to the next is longer than it waits. And 55 and AA are the same cells one apart:
// on a track without any sync nothing is out of step after them, and a protection may count the odd bytes. Nor is it a join
// where it's all the data of a sector with the right sum. One maker's format has a gap of D6, then 55 up to a run of eight 1s that its loader
// takes its step from: noise between them would look like more of those.)
static void nibJoins(struct ArqDiskTrack* t) {
	enum { FILLER = 64, ODD = 8, AROUND = 8 };
	const uint8_t* const b = t->cells;
	uint32_t const size = t->count / 8;
	bool const plain = !hasSync(b, 0, t->count);
	uint32_t ended = 0;  // where the last filler did, 0 before any
	uint8_t was = 0;
	for (uint32_t n = 0; n < size;) {
		uint32_t end = n + 1;
		while (end < size && b[end] == b[n]) {
			end++;
		}
		bool const alike = b[n] + was == 0xFF && (was == 0x55 || was == 0xAA);
		// (A sync is no filler: where one begins is where it was written)
		if (end - n >= FILLER && b[n] != 0xFF) {
			if (ended && n - ended <= ODD && b[n] != was && !(alike && plain) &&
				!(sameTurned(was, 0xD6) && sameTurned(b[n], 0x55)) && !hasSync(b, ended * 8, n * 8) && !inGood(t, ended * 8)) {
				setWeak(t, (ended - AROUND) * 8, (n + AROUND) * 8);
			}
			ended = end, was = b[n];
		}
		n = end;
	}
}

// Where fillers met out of step, the drive that made the file was out of step as well up to the next sync. That sync began in the middle of a
// byte, which was never taken in: it looks too short to be one, but the byte after it begins with the 0 that ended it. The place in a turn
// where the 1s it lost go; 0 when there's none.
static uint32_t nibCutSync(const uint8_t* b, uint32_t size) {
	enum { FILLER = 64, ODD = 8, NEAR = 400, CUT = 7, SYNC = 10 };
	uint32_t ended = 0, joined = 0;
	uint8_t was = 0;
	for (uint32_t n = 0, end; n < size; n = end) {
		for (end = n + 1; end < size && b[end] == b[n]; end++) {}
		if (end - n >= FILLER) {
			// (Not the format whose marks are eight 1s: see nibJoins)
			joined = joined || (ended && n - ended <= ODD && b[n] != was && !(sameTurned(was, 0xD6) && sameTurned(b[n], 0x55))) ? end : 0;
			ended = end, was = b[n];
		}
	}
	unsigned ones = 0;
	for (uint32_t n = joined * 8; joined && n < size * 8 && n < (joined + NEAR) * 8; n++) {
		if (bitOf(b, n)) {
			ones++;
			continue;
		}
		if (ones >= SYNC) {
			return 0;
		}
		if (ones >= CUT && !(n & 7)) {
			return n / 8;
		}
		ones = 0;
	}
	return 0;
}

// A file has a sync's length in whole bytes only. Where the byte before was cut off by the sync, and ends in its first 1s, those come on top,
// and a protection that times syncs finds them too long or too short. A sync is written as whole bytes, so it's made the nearest number of
// them, and in the middle between two the one closer to the DOS's five. (Not where it's a single 1, which the gaps before syncs end in, nor a
// sync of one or two bytes: it may be no longer than it has to be.)
// A sync before one of the DOS's headers that has a single byte, on a track where most have more, lost one: they were written alike. The DOS
// looks for a sync every 13 cycles or so, and would miss it. So it gets one byte back.
// Where the file is known to have lost a fifth byte (lost), a sync of four before one of the DOS's blocks gets longer, over the last byte of the
// gap before it. Not on other tracks: some protections count the bytes in a gap, and others time how far apart the blocks are.
static void nibSyncs(struct ArqDiskTrack* t, bool lost) {
	enum { FEWEST = 3, USUAL = 5, HALF = 4, HEADER = 0x52, DATA = 0x55 };
	uint32_t const size = t->count / 8, room = size + size / 2 + 1;  // (a sync gets longer by a byte at most, and is two apart from the next)
	uint8_t* const cells = calloc(1, room);
	uint8_t* const weak = t->weak ? calloc(1, room) : NULL;
	if (!cells || (t->weak && !weak)) {
		free(cells);
		free(weak);
		return;
	}
	uint32_t single = 0, longer = 0;
	for (uint32_t n = 0, sync = 0; n < size; n++) {
		if (t->cells[n] == HEADER && sync) {
			single += sync == 1, longer += sync > 1;
		}
		sync = t->cells[n] == 0xFF ? sync + 1 : 0;
	}
	uint32_t count = 0;
	for (uint32_t n = 0; n < size; n++) {
		uint8_t const byte = t->cells[n];
		uint32_t bits = 8, more = 0, sync = 0, ones = 0;
		bool over = false;
		while (byte != 0xFF && n + 1 + sync < size && t->cells[n + 1 + sync] == 0xFF) {
			sync++;
		}
		if (sync >= FEWEST) {
			while (byte >> ones & 1) {
				ones++;
			}
			if (ones > HALF || (ones == HALF && sync < USUAL)) {
				more = 8 - ones;
			} else if (ones > 1) {
				bits -= ones;
			}
			uint8_t const next = n + 1 + sync < size ? t->cells[n + 1 + sync] : 0;
			over = lost && sync == USUAL - 1 && ones < HALF && (next == HEADER || next == DATA);
		} else if (byte != 0xFF && longer > single && t->cells[(n + 1) % size] == 0xFF && t->cells[(n + 2) % size] == HEADER) {
			more = 8;
		}
		for (uint32_t i = 0; i < bits + more; i++, count++) {
			uint8_t const mask = (uint8_t) (0x80 >> (count & 7));
			cells[count >> 3] |= over || i >= bits || byte << i & 0x80 ? mask : 0;
			if (weak) {
				weak[count >> 3] |= i < bits && t->weak[n] << i & 0x80 ? mask : 0;
			}
		}
	}
	free(t->cells);
	free(t->weak);
	t->cells = cells, t->weak = weak, t->count = count;
}

// Some dumps have syncs of hardly more than ten 1s, which are over before a loader that looks every 13 cycles sees them. In front of the DOS's
// blocks they get longer, over the gap before them: that's at its place after a header or a sector, and nobody reads it
static void nibShortSyncs(struct ArqDiskTrack* t) {
	enum { SYNC = 10, SHORT = 18, LONGER = 24, HEAD = 5, HEADER = 0x149, DATA = 0x157, HEADER_CELLS = 80, DATA_CELLS = 325 * 8 };
	uint32_t ones = 0, last = 0, taken = 0;
	for (uint32_t n = 0; n < t->count * 2; n++) {  // (twice, for the first one)
		if (bitOf(t->cells, n % t->count)) {
			ones++;
			continue;
		}
		if (ones >= SYNC) {
			uint8_t head[HEAD] = { 0 };
			for (uint32_t i = 0; i < HEAD * 8; i++) {
				head[i >> 3] |= (uint8_t) (bitOf(t->cells, (n + i) % t->count) << (~i & 7));
			}
			// (Other formats have a header of no real sector, and time what's around it)
			uint32_t const mark = (uint32_t) (head[0] << 2 | head[1] >> 6), first = mark != HEADER || nibSector(head) ? mark : 0;
			if (ones < SHORT && (first == HEADER || first == DATA) && taken && n - last >= taken + LONGER) {
				for (uint32_t i = n - LONGER; i < n; i++) {
					t->cells[i % t->count >> 3] |= (uint8_t) (0x80 >> (i % t->count & 7));
				}
			}
			// (Filler after a join has as many 1s before it now and then)
			last = n, taken = first == HEADER ? HEADER_CELLS : first == DATA ? DATA_CELLS : 0;
		}
		ones = 0;
	}
}

// Where nothing was ever written, a 1541 reads a 1 every fourth cell, of its own making. A file has them as if they were on the disk, but how many
// go by depends on the speed the drive is set to, and a protection can count them. So they're taken out again, and the drive puts in its own:
// but only before a sync, where its bytes begin anew. Without one, those after would begin a cell off. Now and then the drive heard something
// after all, and its 1s went on a cell or two off. No code has 1s that far apart even a few times over, so short stretches count as well,
// where there's a long one among them.
static void nibBlank(struct ArqDiskTrack* t) {
	enum { EVERY = 4, SHORT = 5, LEAST = 12, KEPT = 128, NEAR = 24, SYNC = 10 };
	uint32_t from[KEPT], to[KEPT], kept = 0;  // the first and last 1 of each stretch since the last sync
	uint32_t last = 0, first = 0, ones = 0;
	for (uint32_t n = 0; n < t->count; n++) {
		if (!bitOf(t->cells, n)) {
			ones = 0;
			continue;
		}
		ones++;
		if (n - last != EVERY) {
			first = n;
		} else if (n - first >= SHORT * EVERY) {
			kept += n - first == SHORT * EVERY;
			from[(kept - 1) % KEPT] = first, to[(kept - 1) % KEPT] = n;
		}
		last = n;
		if (ones < SYNC) {
			continue;
		}
		uint32_t edge = n + 1 - ones, end = 0;
		bool blank = false;
		for (uint32_t k = kept; ones == SYNC && k && kept - k < KEPT && to[(k - 1) % KEPT] + NEAR >= edge; k--) {
			edge = from[(k - 1) % KEPT], end = end ? end : to[(k - 1) % KEPT];
			blank = blank || to[(k - 1) % KEPT] - edge >= LEAST * EVERY;
		}
		// (The first 1 may be the end of what was written, and the last the beginning)
		for (uint32_t one = edge + 1; blank && one < end; one++) {
			t->cells[one >> 3] &= (uint8_t) ~(0x80 >> (one & 7));
		}
		kept = 0;
	}
}

// Whether a cell is in a sector's data, by the mark after the last sync before it, and that has a wrong sum
static bool inBad(const struct ArqDiskTrack* t, uint32_t at) {
	enum { SYNC = 10, SECTOR = 325 * 8, DATA = 0x55 };
	for (uint32_t n = at, ones = 0; n && at - n < SECTOR + SYNC; n--) {
		ones = bitOf(t->cells, n - 1) ? ones + 1 : 0;
		if (ones < SYNC) {
			continue;
		}
		uint32_t start = n - 1 + SYNC;
		uint8_t mark = 0;
		while (start < at && bitOf(t->cells, start)) {
			start++;
		}
		for (uint32_t i = 0; i < 8 && start + i < t->count; i++) {
			mark = (uint8_t) (mark << 1 | bitOf(t->cells, start + i));
		}
		return mark == DATA && start + SECTOR <= t->count && !goodAt(t, start);
	}
	return false;
}

// Blank disk with data after it and no sync between is what a drive makes of it, another time every time: a protection reads such a sector twice
// and wants it to change. What gives it away is that its 1s, every fourth cell, go on a cell or two off now and then. Filler never does.
// In a sector's data with a wrong sum, less of it will do.
static void nibNoise(struct ArqDiskTrack* t) {
	enum { EVERY = 4, SHORT = 5, NEAR = 24, STRETCHES = 4, LEAST = 256, FEW = 3, LESS = 192 };
	uint32_t from = 0, to = 0, stretches = 0, last = 0, first = 0;
	for (uint32_t n = 0; n <= t->count; n++) {
		if (n < t->count && !bitOf(t->cells, n)) {
			continue;
		}
		if (n < t->count && n - last == EVERY) {
			last = n;
			continue;
		}
		if (last - first >= SHORT * EVERY) {
			if (stretches && first - to > NEAR) {
				stretches = 0;
			}
			from = stretches++ ? from : first, to = last;
		}
		if (stretches >= FEW && to - from >= LESS && (n == t->count || n - to > NEAR) &&
				((stretches >= STRETCHES && to - from >= LEAST) || inBad(t, from))) {
			setWeak(t, from + 1, to);
			stretches = 0;
		}
		first = last = n;
	}
}

// Makes the track begin at this cell of it
static void begin(struct ArqDiskTrack* t, uint32_t at) {
	uint8_t* const old[2] = { t->cells, t->weak };
	uint8_t* now[2] = { NULL, NULL };
	for (unsigned i = 0; i < 2 && old[i]; i++) {
		now[i] = calloc((t->count + 7) / 8, 1);
		if (!now[i]) {
			free(now[0]);
			return;
		}
		for (uint32_t n = 0, from = at; n < t->count; n++, from = from + 1 < t->count ? from + 1 : 0) {
			now[i][n >> 3] |= (uint8_t) (bitOf(old[i], from) << (~n & 7));
		}
	}
	free(old[0]);
	free(old[1]);
	t->cells = now[0], t->weak = now[1];
}

// Where the sync before the header of sector 0 begins, or the track's count without one
static uint32_t nibSector0(const struct ArqDiskTrack* t, unsigned track) {
	enum { SYNC = 10, HEADER = 40 };
	uint8_t const plain[4] = { 0x08, 0, 0, (uint8_t) track };  // (its second is a sum, that could be any)
	uint8_t code[5];
	gcr(code, plain);
	// (Twice around, for one that goes on over the end)
	for (uint32_t n = 0, ones = 0; n < 2 * t->count; n++) {
		if (bitOf(t->cells, n % t->count)) {
			ones++;
			continue;
		}
		unsigned same = 0;
		while (ones >= SYNC && ones < t->count && same < HEADER && ((same >= 10 && same < 20) || bitOf(t->cells, (n + same) % t->count) == bitOf(code, same))) {
			same++;
		}
		if (same == HEADER) {
			return (n + t->count - ones) % t->count;
		}
		ones = 0;
	}
	return t->count;
}

// One protection's tracks each have a sync that stands out, and it's always the same sector that follows: the first. Its loader passes over the
// next file's sectors while it's still busy with one, so it depends on where a track begins beside the one before. Gives where that sector's
// mark is (49 four times and EE, then a byte that says whether the track is odd, then F3), or the track's length where there's none.
static uint32_t nibFirst(const struct ArqDiskTrack* t) {
	enum { CELLS = 56, AFTER = 8 };
	uint64_t const mark = 0x49494949EE, odd = 0xBC, even = 0xF6, first = 0xF3, all = (1ull << CELLS) - 1;
	uint64_t cells = 0;
	for (uint32_t n = 0; n < t->count + CELLS; n++) {
		cells = (cells << 1 | bitOf(t->cells, n % t->count)) & all;
		uint64_t const side = cells >> AFTER & 0xFF;
		if (n >= CELLS && cells >> 2 * AFTER == mark && (side == odd || side == even) && (cells & 0xFF) == first) {
			return (n + 1 - CELLS) % t->count;
		}
	}
	return t->count;
}

// A file doesn't tell where on the disk a track of it began. A disk that was made with all of them side by side can have a sync much longer
// than its others at the beginning of each, and a protection that steps across them finds whether they still are: so that's where they begin.
// Others count which sector is the first to come by after a step: without such a sync, a track of ordinary sectors begins with the first.
static void nibAlign(struct ArqDiskTrack* t, unsigned track) {
	enum { LONG = 200, MOST = 2 };
	uint32_t longest = 0, at = 0;
	unsigned others = 0;
	for (unsigned again = 0; again < 2; again++) {
		// (twice around, as one can go across the end: its first part is known by the second time)
		for (uint32_t n = 0, ones = 0; n < 2 * t->count; n++) {
			uint32_t const cell = n % t->count;
			if (bitOf(t->cells, cell)) {
				ones++;
				continue;
			}
			if (n >= t->count && !again && ones > longest) {
				longest = ones, at = cell;
			}
			others += n >= t->count && again && ones * 2 >= longest;
			ones = 0;
		}
	}
	if (longest < LONG || others > MOST) {
		at = nibSector0(t, track);
		at = at < t->count ? at : nibFirst(t);
	}
	if (at && at < t->count) {
		begin(t, at);
	}
}

static const uint8_t* nibFind(const uint8_t* file, size_t size, unsigned half, unsigned* speed) {
	for (unsigned n = 0; 0x11 + n * 2 < NIB_HEAD && NIB_HEAD + (size_t) (n + 1) * NIB_TRACK <= size; n++) {
		if (file[0x10 + n * 2] == half + 2) {
			*speed = file[0x11 + n * 2] & 3;
			return file + NIB_HEAD + n * NIB_TRACK;
		}
	}
	return NULL;
}

// Whether two tracks are the same one, written as wide as both: nearly all the blocks on one are on the other, those with its number too
static bool nibWide(const uint8_t* one, const uint8_t* two) {
	enum { START = 9, FEWEST = 8 };
	unsigned blocks = 0, same = 0;
	uint32_t at = 0, size;
	while ((size = nibBlock(one, &at, NIB_TRACK)) != 0) {
		if (size >= START) {
			uint32_t other = 0, length;
			bool found = false;
			while (!found && (length = nibBlock(two, &other, NIB_TRACK)) != 0) {
				uint32_t const most = size < length ? size : length, part = most < 64 ? START : 64;
				found = length >= START && !memcmp(one + at, two + other, part);
				other += length;
			}
			blocks++, same += found;
		}
		at += size;
	}
	return blocks >= FEWEST && same * 8 >= blocks * 7;
}

// A file's first byte comes after a sync, as the program that made it waited for one. A drive gives no bytes during a sync, so one of
// little more than its ten cells isn't in the file where the start comes again: how many bytes of it to put back there. Some protections have
// a single one like that on a track, and a loader that never finds its place without.
static uint32_t nibLostSync(const uint8_t* b, uint32_t again) {
	enum { WHOLE = 5 };
	unsigned ones = 0;
	while (ones < 10 && again * 8 > ones && bitOf(b, again * 8 - 1 - ones)) {
		ones++;
	}
	if (ones < 10 && nibSector(b)) {
		return WHOLE;  // (a sector's header is sure to have had one)
	}
	ones = 0;
	// (Where the file has syncs of its own, a start that isn't after one is just where the program happened to begin: inside a sector, even)
	for (uint32_t n = 0; n < NIB_TRACK * 8; n++) {
		ones = bitOf(b, n) ? ones + 1 : 0;
		if (ones == 10) {
			return 0;
		}
	}
	ones = 0;
	while (ones < 10 && again * 8 > ones && bitOf(b, again * 8 - 1 - ones)) {
		ones++;
	}
	// (A byte after a sync starts with a 0, and is the same the second time. On a track with none at all, the program started anywhere.)
	return b[0] & 0x80 || (again < NIB_TRACK && b[0] != b[again]) || ones >= 10 ? 0 : ones >= 2 ? 1 : 2;
}

// A track of one byte all round has no sync, so nothing says where that begins. A protection looks at it turn after turn until a drive's bytes
// happen to begin there too, which they do in the end: a turn is no whole number of bytes. So this one's a cell longer than one. (Where the
// drive lost or gained a cell on the way, it's the same byte from another cell on.) (0 for other tracks, and for 55 and AA, which are each other a cell further on)
static uint32_t nibOneByte(const uint8_t* b, unsigned speed) {
	enum { OTHERS = 8 };
	uint8_t const byte = b[NIB_TRACK / 2];
	uint32_t others = 0;
	bool const turned = byte >> 4 != (byte & 15);  // (11, 22, 44 and 88 are what a drive hears where nothing was written)
	for (uint32_t n = 0; n < NIB_TRACK; n++) {
		others += b[n] != byte && !(turned && sameTurned(b[n], byte));
	}
	return others <= OTHERS && byte != 0xFF && byte != 0x55 && byte != 0xAA ? cbmTurn(speed) * 8 + 1 : 0;
}

// Where a track has no syncs, the bytes of the second time around needn't begin where those of the first do: how many cells its turn has, found
// cell by cell, or 0 where that can't be told (all of it filler, or nothing that comes again). Where the drive lost or gained a cell on the
// way, what follows never fits. Then it's the turn that fits clearly the longest before: past filler, that is, which fits in many places.
static uint32_t nibTurnCells(const uint8_t* b, unsigned speed) {
	enum { CELLS = NIB_TRACK * 8, FIRST = 16, FEWEST = 1024, NEAR = 8, BAD = 4, CLEAR = 8 };
	uint32_t const usual = cbmTurn(speed) * 8, least = usual - usual / 20, room = CELLS - FIRST - FEWEST;
	uint32_t const most = usual + usual / 20 < room ? usual + usual / 20 : room;
	for (uint32_t n = 0, ones = 0; n < CELLS; n++) {
		ones = bitOf(b, n) ? ones + 1 : 0;
		if (ones == 10) {
			return 0;
		}
	}
	uint32_t best = 0, others = UINT32_MAX, bestWrong = UINT32_MAX;  // wrong cells in 4096
	uint32_t farthest = 0, fits = 0, next = 0;  // (in bytes)
	for (uint32_t turn = least; turn <= most; turn++) {
		uint32_t const bytes = (CELLS - FIRST - turn) / 8, shift = turn & 7;
		uint32_t wrong = 0, fit = bytes;
		uint8_t bad = 0;  // which of the last eight bytes were
		for (uint32_t k = 0; k < bytes; k++) {
			const uint8_t* const two = b + ((FIRST + turn) >> 3) + k;
			uint8_t const second = (uint8_t) (two[0] << shift | (shift ? two[1] >> (8 - shift) : 0));
			bad = (uint8_t) (bad << 1 | (b[FIRST / 8 + k] != second));
			unsigned count = 0;
			for (uint8_t x = bad; x; x &= (uint8_t) (x - 1)) {
				count++;
			}
			fit = fit == bytes && count >= BAD ? k + 1 - NEAR : fit;
			for (uint8_t x = b[FIRST / 8 + k] ^ second; x; x &= (uint8_t) (x - 1)) {
				wrong++;
			}
		}
		fit = fit > bytes ? 0 : fit;
		if (fit > fits) {
			next = fits, fits = fit, farthest = turn;
		} else if (fit > next) {
			next = fit;
		}
		wrong = wrong * 4096 / (bytes * 8);
		if (wrong < bestWrong) {
			others = bestWrong, bestWrong = wrong, best = turn;
		} else if (wrong < others) {
			others = wrong;
		}
	}
	return bestWrong <= 4096 / 50 && others >= 4096 / 20 ? best : fits >= FEWEST / 8 && fits >= next + CLEAR ? farthest : 0;
}

// A drive hands over no bytes within a sync, so what wrote the file put an FF there every 27 cycles or so for as long as it lasted. At speed
// 2 a byte takes 28, and long syncs came out too long: 132 or 133 bytes where a protection takes 1004 to 1039 cells, which 128 are in the
// middle of, and 121 where another takes 114 to 117. (Only syncs about as long as those: what is known of shorter ones and of tracks that are
// nearly all sync is that they work as they are.)
static void nibLongSyncs(const uint8_t* b, uint8_t* out) {
	enum { LONG = 100, LONGEST = 200, TAKEN = 27, REAL = 28 };
	uint32_t to = 0;
	for (uint32_t n = 0; n < NIB_TRACK;) {
		uint32_t end = n;
		while (end < NIB_TRACK && b[end] == 0xFF) {
			end++;
		}
		uint32_t const ones = end - n, real = ones < LONG || ones > LONGEST ? ones : (ones * TAKEN + REAL / 2) / REAL;
		memset(out + to, 0xFF, real);
		to += real, n = end;
		if (n < NIB_TRACK) {
			out[to++] = b[n++];
		}
	}
	// (What is left at the end is as much as the track had there)
	memset(out + to, b[NIB_TRACK - 1], NIB_TRACK - to);
}

// One protection has a sync of 15 cells before each of its sectors, which begin with 49 four times and EE. What wrote the file got a byte of
// FF from most of those and missed it at others, so the turns differ and the loader finds fewer sectors. Where some have it, they all do.
static bool nibMissedSyncs(const uint8_t* b, uint8_t* out) {
	enum { BEFORE = 0x7F, SOME = 4 };
	static const uint8_t head[] = { 0x49, 0x49, 0x49, 0x49, 0xEE };
	uint32_t with = 0, without = 0;
	for (uint32_t n = 1; n + sizeof(head) <= NIB_TRACK; n++) {
		bool const here = !memcmp(b + n, head, sizeof(head));
		with += here && b[n - 1] == 0xFF, without += here && b[n - 1] == BEFORE;
	}
	if (with < SOME || !without) {
		return false;
	}
	for (uint32_t n = 0, to = 0; to < NIB_TRACK; n++) {
		if (n && n + sizeof(head) <= NIB_TRACK && b[n - 1] == BEFORE && !memcmp(b + n, head, sizeof(head))) {
			out[to++] = 0xFF;
		}
		if (to < NIB_TRACK) {
			out[to++] = b[n];
		}
	}
	return true;
}

// An older version of it has 49 seven times and EE, and a sync only where each track begins, after the same few cells everywhere. That has 13
// cells, and what wrote the file dropped as many as it had of the byte that the sync cut off: with fewer than ten left it's no sync, and the
// loader waits for one for good. Then it gets a byte more, on both turns.
static bool nibCutStart(const uint8_t* b, uint8_t* out) {
	enum { SYNC = 10, FEWEST = 6, BEFORE = 0x34A, BEFORE_CELLS = 10 };
	static const uint8_t head[] = { 0x49, 0x49, 0x49, 0x49, 0x49, 0x49, 0x49, 0xEE };
	uint32_t at[4], found = 0;
	bool cut = false;
	for (uint32_t n = 4; n + sizeof(head) <= NIB_TRACK && found < 4; n++) {
		if (memcmp(b + n, head, sizeof(head))) {
			continue;
		}
		uint32_t cells = (uint32_t) b[n - 4] << 24 | (uint32_t) b[n - 3] << 16 | (uint32_t) b[n - 2] << 8 | b[n - 1], ones = 0;
		for (; cells & 1; cells >>= 1) {
			ones++;
		}
		if (ones >= FEWEST && (cells & ((1u << BEFORE_CELLS) - 1)) == BEFORE) {
			at[found++] = n, cut = cut || ones < SYNC;
		}
	}
	if (!cut) {
		return false;
	}
	for (uint32_t n = 0, to = 0, k = 0; to < NIB_TRACK; n++) {
		if (k < found && n == at[k]) {
			out[to++] = 0xFF, k++;
		}
		if (to < NIB_TRACK) {
			out[to++] = b[n];
		}
	}
	return true;
}

// Dumps known to have lost most of track 32 by the CRC of what the file has there: it goes on with track 31 after some sectors, or with
// nothing. One maker's loader reads sector 1 twice and wants what's behind it to differ, as there's a patch that nobody wrote
static const uint32_t nibLost[] = { 0xC02D5D60, 0x390133E7, 0x6883FBA4, 0xEDDB82C8, 0x7B92D1AD, 0xF448354E };

// And of track 40: the dump stopped after a few sectors, and has nothing or an earlier track from there. In the first two all sectors are as
// formatting leaves them, and one maker's loader wants what's behind the last
static const uint32_t nibStopped[] = { 0x25F84F00, 0x239E3201, 0x6B9D98F9 };

// Tracks known to have lost the fifth byte of some syncs, the same way: one maker's loader times 40 syncs in a row there, and wants all of them
// as long as the DOS makes them
static const uint32_t nibShortened[] = { 0x33C0F77E, 0xB1613E20 };

// A track that's one block and sync all round has the block twice in the file, and what wrote the file started in the middle of hearing the
// first: where the second begins with the same byte and is longer, that's the whole one. A protection reads all of it, and times it
static bool nibCutKey(const uint8_t* b, uint8_t* out) {
	enum { SYNC = 2048, MORE = 4 };  // (the last few bytes can be heard another way each time)
	uint32_t first = 0, second = 0, end = 0;
	while (first + 1 < NIB_TRACK && !(b[first] == 0xFF && b[first + 1] == 0xFF)) {
		first++;
	}
	for (second = first; second < NIB_TRACK && b[second] == 0xFF; second++) {
	}
	for (end = second; end + 1 < NIB_TRACK && !(b[end] == 0xFF && b[end + 1] == 0xFF); end++) {
	}
	if (!first || second - first < SYNC || end + 1 >= NIB_TRACK || b[0] != b[second] || b[0] == b[1] || end - second <= first + MORE) {
		return false;
	}
	// (The sync between them stays as long as it was)
	uint32_t const length = end - second, again = second + length - first;
	memset(out, 0xFF, NIB_TRACK);
	memcpy(out, b + second, length);
	memcpy(out + again, b + second, again + length < NIB_TRACK ? length : NIB_TRACK - again);
	return true;
}

// So many bytes, a multiple of four, as GCR
static void nibWrite(uint8_t* to, const uint8_t* from, uint32_t bytes) {
	static const uint8_t codes[16] = { 10, 11, 18, 19, 14, 15, 22, 23, 9, 25, 26, 27, 13, 29, 30, 21 };
	for (; bytes; bytes -= 4) {
		uint64_t cells = 0;
		for (unsigned i = 0; i < 4; i++, from++) {
			cells = cells << 10 | (uint64_t) (codes[*from >> 4] << 5 | codes[*from & 15]);
		}
		for (unsigned i = 5; i--;) {
			*to++ = (uint8_t) (cells >> i * 8);
		}
	}
}

static bool nibKnown(const uint8_t* b, const uint32_t* list, size_t size) {
	uint32_t const crc = arqCrc32(b, NIB_TRACK);
	bool known = false;
	for (size_t n = 0; n < size / sizeof(*list); n++) {
		known |= list[n] == crc;
	}
	return known;
}

// A track known to have a cell or two misread in three of its four copies of one pattern, 512 times CC AD. A protection wants a whole one, with
// no sync to begin at, and gives up after a few turns
static const uint32_t nibMisread[] = { 0x45F0DEEB };

// Such a track with each pair of bytes amid that pattern as the others there are
static bool nibReread(const uint8_t* b, uint8_t* mended) {
	enum { PAIR = 16, BESIDE = 64 };
	uint64_t const pattern = 0xCCADCCADCCADCCADu;
	if (!nibKnown(b, nibMisread, sizeof(nibMisread))) {
		return false;
	}
	memcpy(mended, b, NIB_TRACK);
	uint64_t before = 0, after = 0;
	for (uint32_t n = 0; n < NIB_TRACK * 8; n++) {
		after = after << 1 | bitOf(b, n);
		if (n >= BESIDE + PAIR) {
			before = before << 1 | bitOf(b, n - BESIDE - PAIR);
		}
		if (n >= 2 * BESIDE + PAIR && before == pattern && after == pattern) {
			for (uint32_t i = 0; i < PAIR; i++) {
				uint32_t const at = n - BESIDE - PAIR + 1 + i;
				uint8_t const bit = (uint8_t) (0x80 >> (at & 7));
				mended[at / 8] = (uint8_t) (pattern >> (PAIR - 1 - i) & 1 ? mended[at / 8] | bit : mended[at / 8] & ~bit);
			}
		}
	}
	return true;
}

// A track that lost one cell in the middle of a sector, by the CRC of its bytes: that's put back. (Its format has a sum over each sector's codes,
// which all its other ones have right, and of all the places where a 0 or a 1 can go this is the only one that makes it right here too)
static bool nibLostCell(const uint8_t* b, uint8_t* mended) {
	enum { CELL = 53380 };
	static const uint32_t known[] = { 0x9CD89C98 };
	if (!nibKnown(b, known, sizeof(known))) {
		return false;
	}
	memcpy(mended, b, NIB_TRACK);
	for (uint32_t n = CELL; n < NIB_TRACK * 8; n++) {
		uint8_t const bit = (uint8_t) (0x80 >> (n & 7));
		mended[n >> 3] = (uint8_t) (n > CELL && bitOf(b, n - 1) ? mended[n >> 3] | bit : mended[n >> 3] & ~bit);
	}
	return true;
}

static bool nibIsLost(const uint8_t* b) { return nibKnown(b, nibLost, sizeof(nibLost)); }

// Such a track with its sectors in place again: those the file still has, sector 1 of track 32 as formatting leaves it with the patch behind it,
// and the others the same way if that's what all the rest are. If they aren't, what was in them isn't known: they've a header only
static bool nibMend(const uint8_t* b, uint8_t* mended) {
	enum { SECTORS = 17, HEADER = 10, DATA = 325, SYNC = 5, GAP = 9 };
	static const uint8_t patch[] = { 0x08, 0x03, 0x60, 0x11, 0x41, 0x81, 0x80, 0x10 };
	static const uint8_t last[] = { 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x56, 0x56, 0x56, 0x56, 0x56, 0x56, 0x56, 0x57 };
	bool const stopped = nibKnown(b, nibStopped, sizeof(nibStopped));
	if (!stopped && !nibIsLost(b)) {
		return false;
	}
	unsigned const track = stopped ? 40 : 32, turn = stopped ? 7142 : 6253, each = SYNC + HEADER + GAP + SYNC + DATA + (stopped ? GAP : 13);
	uint8_t plain[260] = { 7 }, empty[DATA];
	if (!stopped) {
		memset(plain + 1, 1, 256);
		plain[1] = 0x4B, plain[257] = 0x4B ^ 1;
	}
	nibWrite(empty, plain, sizeof(plain));
	const uint8_t* has[SECTORS] = { NULL };
	uint8_t name[2] = { 0, 0 };
	unsigned kept = 0, plains = 0;
	for (uint32_t n = 0; n + HEADER + GAP + SYNC * 2 + DATA < NIB_TRACK; n++) {
		uint32_t const header = !n || (b[n - 1] == 0xFF && b[n] != 0xFF) ? nibHeader(b + n) : 0;
		unsigned const sector = header >> 8 & 0xFF;
		if (!header || sector >= SECTORS) {
			continue;
		}
		uint32_t at = n + HEADER;
		for (unsigned i = 0; i < 2; i++) {
			// (the disk's name, which all of its headers have)
			uint32_t const pair = (uint32_t) (b[n + 5] << 16 | b[n + 6] << 8 | b[n + 7]) >> (14 - i * 10);
			name[i] = (uint8_t) (NIBBLES[pair >> 5 & 31] << 4 | NIBBLES[pair & 31]);
		}
		// (nothing may follow the last one before the dump stopped)
		if ((header & 0xFF) == track && !has[sector] && (nibBlock(b, &at, NIB_TRACK) >= DATA || stopped) && at + DATA < NIB_TRACK && nibGood(b + at, DATA)) {
			has[sector] = b + at;
			kept++, plains += !memcmp(b + at, empty, DATA - 4);
		}
	}
	memset(mended, 0x55, turn);
	for (unsigned n = 0; n < SECTORS; n++) {
		uint8_t* const to = mended + n * each;
		uint8_t const header[8] = { 8, (uint8_t) (n ^ track ^ name[0] ^ name[1]), (uint8_t) n, (uint8_t) track, name[0], name[1], 0x0F, 0x0F };
		nibWrite(to, header, sizeof(header));
		memset(to + HEADER + GAP, 0xFF, SYNC);
		const uint8_t* const data = (n == 1 && !stopped) || (!has[n] && kept && plains == kept) ? empty : has[n];
		uint8_t* const block = to + HEADER + GAP + SYNC;
		if (data) {
			memcpy(block, data, DATA);
		}
		if (n == 1 && !stopped) {
			memcpy(block + DATA, patch, sizeof(patch));
		}
		if (n + 1 == SECTORS && stopped && kept && plains == kept) {
			memcpy(block + DATA, last, sizeof(last));
		}
		memset(n + 1 < SECTORS ? to + each - SYNC : mended + turn - SYNC, 0xFF, SYNC);
	}
	memcpy(mended + turn, mended, NIB_TRACK - turn);
	return true;
}

static bool nibTrack(const uint8_t* file, size_t size, unsigned half, struct ArqDiskTrack* out) {
	unsigned speed, above;
	const uint8_t* b = nibFind(file, size, half, &speed);
	if (!b && half & 1) {
		// (Most have no half tracks. A protection steps over a wide one, and finds the same all the way.)
		const uint8_t* const next = nibFind(file, size, half + 1, &above);
		b = nibFind(file, size, half - 1, &speed);
		b = b && next && speed == above && !nibIsLost(b) && !nibIsLost(next) && nibWide(b, next) ? b : NULL;
	}
	if (!b) {
		return false;
	}
	uint8_t real[NIB_TRACK], mended[NIB_TRACK], synced[NIB_TRACK];
	bool const shortened = nibKnown(b, nibShortened, sizeof(nibShortened));
	b = nibMend(b, mended) || nibReread(b, mended) || nibLostCell(b, mended) ? mended : b;
	b = nibMissedSyncs(b, synced) || nibCutStart(b, synced) || nibCutKey(b, synced) || nibBeganAgain(b, speed, synced) ? synced : b;
	if (speed == 2) {
		nibLongSyncs(b, real);
		b = real;
	}
	uint32_t start, again;
	uint32_t const length = nibTurn(b, speed, &start, &again);
	uint8_t turn[NIB_TRACK + 3];
	uint32_t const filler = nibOneByte(b, speed), cells = filler ? filler : nibTurnCells(b, speed);
	if (cells && cells != length * 8) {
		// (Its first byte is often half of another, and the next ones can be a cell off: the second time they're whole)
		enum { UNSURE = 4 };
		memcpy(turn, b, (cells + 7) / 8);
		for (uint32_t n = 0; !filler && n < UNSURE * 8; n++) {
			turn[n / 8] = (uint8_t) (turn[n / 8] << 1 | bitOf(b, cells + n));
		}
		if (!finish(out, turn, (cells + 7) / 8)) {
			return false;
		}
		out->count = cells;
		if (!filler) {  // (each time around such a track has to be a cell further on, and weak cells would make that any number)
			nibPatches(out);
			nibJoins(out);
		}
		nibBlank(out);
		nibNoise(out);
		return true;
	}
	uint32_t const before = again - start, lost = nibLostSync(b, again);
	memcpy(turn, b + start, before);
	// (On a track without syncs the program began anywhere, and its first byte is often half of another. The second time it's whole)
	enum { ALIKE = 32 };
	if (!start && again + ALIKE < NIB_TRACK && !memcmp(b + 1, b + again + 1, ALIKE)) {
		turn[0] = b[again];
	}
	memset(turn + before, 0xFF, lost);
	memcpy(turn + before + lost, b + again, length - before);
	uint32_t whole = length + lost;
	uint32_t const cut = nibCutSync(turn, whole);
	if (cut) {
		memmove(turn + cut + 1, turn + cut, whole - cut);
		turn[cut] = 0xFF, whole++;
	}
	if (!finish(out, turn, whole)) {
		return false;
	}
	nibWeak(out, b, start, again, lost, cut);
	nibPatches(out);
	nibHole(out);
	nibEnds(out);
	nibJoins(out);
	nibSyncs(out, shortened);
	nibShortSyncs(out);
	nibBlank(out);
	nibNoise(out);
	nibAlign(out, half / 2 + 1);
	return true;
}

bool cbmTrack(enum CbmKind kind, const uint8_t* file, size_t size, unsigned half, unsigned head, struct ArqDiskTrack* out) {
	if (head >= cbmHeads(kind)) {
		return false;
	}
	// (A .g71 has the other side's half tracks after the first's)
	return kind == CBM_D64 || kind == CBM_D71 ? d64Track(file, size, half, head, out) :
		kind == CBM_G64 || kind == CBM_G71 ? g64Track(file, size, half + head * CBM_HALF_TRACKS, out) : kind == CBM_NIB && nibTrack(file, size, half, out);
}
