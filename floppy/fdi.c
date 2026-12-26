/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "fdi.h"

#include <stdlib.h>
#include <string.h>

enum { TRACKS = ARQ_DISK_CYLINDERS * ARQ_DISK_HEADS };
// The file's header: its name, version, last cylinder and head, then each track's kind and size in 256 bytes
enum { VERSION = 0x8C, LAST_CYLINDER = 0x8E, LAST_HEAD = 0x90, TABLE = 0x98, HEADER = 0x200, TABLE_TRACKS = (HEADER - TABLE) / 2 };
// A track: how many pulses, and how long each of its four streams is and how it's packed
enum { TRACK_HEADER = 16, PULSES_MOST = 1 << 19 };
enum { AVERAGE, LEAST, MOST_TIME, INDEX, STREAMS };
enum { PLAIN, HUFFMAN };

static const char magic[] = "Formatted Disk Image file";

static uint32_t big(const uint8_t* p, int bytes) {
	uint32_t v = 0;
	for (int i = 0; i < bytes; i++) {
		v = v << 8 | p[i];
	}
	return v;
}

// --- The streams: a number for each pulse, some of its bits at a time, each in a Huffman tree of its own

struct Bits {
	const uint8_t* at;
	const uint8_t* end;
	unsigned left;  // of the byte
	bool over;      // read past the end
};

static unsigned bit(struct Bits* b) {
	if (b->at >= b->end) {
		b->over = true;
		return 0;
	}
	unsigned const v = *b->at >> --b->left & 1;
	if (!b->left) {
		b->left = 8;
		b->at++;
	}
	return v;
}

static void wholeByte(struct Bits* b) {
	if (b->left != 8) {
		b->left = 8;
		b->at++;
	}
}

enum { LEAVES = 1 << 12, DEPTH = 256 };

struct Tree {
	int32_t child[LEAVES][2];  // a branch's two: another branch, or below 0 a leaf, ~n
	int32_t value[LEAVES];
	int32_t branches, leaves;
};

// A branch is a 0 and then its two; a leaf a 1
static int32_t readTree(struct Tree* t, struct Bits* b, int depth) {
	if (bit(b)) {
		if (t->leaves >= LEAVES) {
			b->over = true;
			return ~0;
		}
		return ~t->leaves++;
	}
	if (b->over || depth >= DEPTH || t->branches >= LEAVES) {
		b->over = true;
		return ~0;
	}
	int32_t const n = t->branches++;
	t->child[n][0] = readTree(t, b, depth + 1);
	t->child[n][1] = readTree(t, b, depth + 1);
	return n;
}

static bool readHuffman(struct Tree* t, const uint8_t* data, uint32_t size, uint32_t* out, uint32_t count) {
	struct Bits b = { data, data + size, 8, false };
	memset(out, 0, count * sizeof(*out));
	unsigned shift;
	do {
		if (b.end - b.at < 2) {
			return false;
		}
		shift = b.at[0] & 0x7F;
		bool const negative = b.at[0] & 0x80;
		int const bytes = b.at[1] & 0x80 ? 2 : 1;
		b.at += 2;
		if (shift > 31) {
			return false;
		}
		t->branches = t->leaves = 0;
		int32_t const root = readTree(t, &b, 0);
		wholeByte(&b);
		if (b.over || b.end - b.at < (ptrdiff_t) t->leaves * bytes) {
			return false;
		}
		for (int32_t i = 0; i < t->leaves; i++, b.at += bytes) {
			int32_t const v = (int32_t) big(b.at, bytes);
			t->value[i] = negative && v >> (8 * bytes - 1) ? v - (1 << 8 * bytes) : v;
		}
		for (uint32_t i = 0; i < count; i++) {
			int32_t n = root;
			while (n >= 0 && !b.over) {
				n = t->child[n][bit(&b)];
			}
			out[i] += n < 0 ? (uint32_t) t->value[~n] << shift : 0;
		}
		wholeByte(&b);
		if (b.over) {
			return false;
		}
	} while (shift);
	return true;
}

static bool readStream(struct Tree* t, const uint8_t* data, uint32_t size, unsigned packing, int bytes, uint32_t* out, uint32_t count) {
	if (packing == HUFFMAN) {
		return readHuffman(t, data, size, out, count);
	}
	if (packing != PLAIN || size / (unsigned) bytes < count) {
		return false;
	}
	for (uint32_t i = 0; i < count; i++) {
		out[i] = big(data + i * (unsigned) bytes, bytes);
	}
	return true;
}

// ---

bool fdiIs(const uint8_t* file, size_t size) { return size > HEADER && !memcmp(file, magic, sizeof(magic) - 1); }

bool fdiOpen(struct Fdi* fdi, const uint8_t* file, size_t size) {
	*fdi = (struct Fdi) { 0 };
	unsigned const cylinders = big(file + LAST_CYLINDER, 2) + 1, heads = file[LAST_HEAD] + 1u;
	if (file[VERSION] != 2 || heads > ARQ_DISK_HEADS || cylinders * heads > TABLE_TRACKS) {
		return false;
	}
	fdi->cylinders = cylinders < ARQ_DISK_CYLINDERS ? cylinders : ARQ_DISK_CYLINDERS;
	fdi->heads = heads;
	uint32_t at = HEADER;
	bool any = false;
	for (unsigned i = 0; i < cylinders * heads; i++) {
		const uint8_t* const e = file + TABLE + i * 2;
		// (Tracks of pulses have a longer size. Any other kind, for a computer's own format, is left unformatted)
		bool const pulses = (e[0] & 0xC0) == 0x80;
		uint32_t const length = ((pulses ? (e[0] & 0x3Fu) << 8 : 0) | e[1]) * 256;
		if (length > size - at) {
			break;
		}
		unsigned const track = i / heads * ARQ_DISK_HEADS + i % heads;
		if (pulses && length > TRACK_HEADER && track < TRACKS) {
			fdi->at[track] = at;
			fdi->size[track] = length;
			any = true;
		}
		at += length;
	}
	return any;
}

// The cells: 2 microseconds each, or as near as the drive that wrote them was, which is followed as a controller would.
// Each run of ZONE_CELLS gets the time it took.
static bool makeCells(const uint32_t* times, uint32_t count, uint32_t from, struct ArqDiskTrack* out) {
	enum { NOMINAL = 100000, ZONE_CELLS = 1024, FOLLOW = 32 };
	uint64_t whole = 0;
	for (uint32_t i = 0; i < count; i++) {
		whole += times[i];
	}
	if (!whole) {
		return false;
	}
	double const nominal = (double) whole / NOMINAL;
	uint32_t const room = NOMINAL * 5 / 4 + count;
	*out = (struct ArqDiskTrack) { .cells = calloc(1, (room + 7) / 8), .zones = malloc((room / ZONE_CELLS + 1) * sizeof(*out->zones)) };
	bool fits = out->cells && out->zones;
	double length = nominal, late = 0;
	uint64_t gone = 0;
	uint32_t zoneAt = 0;
	if (fits) {
		out->zones[out->zoneCount++] = (struct ArqDiskZone) { 0, 0 };
	}
	for (uint32_t k = 0; fits && k < count; k++) {
		uint32_t const time = times[(from + k) % count];
		// (One that came late leaves the next closer, and the other way about: part of that is made up for)
		double const since = time + late;
		uint32_t const n = since > length ? (uint32_t) (since / length + 0.5) : 1;
		if (n > room - out->count) {
			fits = false;
			break;
		}
		out->count += n;
		out->cells[(out->count - 1) >> 3] |= (uint8_t) (0x80 >> ((out->count - 1) & 7));
		gone += time;
		// (Only what MFM and FM can have says how fast it's going)
		late = 0;
		if (n >= 2 && n <= 4) {
			late = (since - n * length) / 2;
			length += (since / n - length) / FOLLOW;
			length = length < nominal * 0.85 ? nominal * 0.85 : length > nominal * 1.15 ? nominal * 1.15 : length;
		}
		if (out->count - zoneAt >= ZONE_CELLS && k + 1 < count) {
			zoneAt = out->count;
			uint32_t const at = (uint32_t) (gone * ARQ_DISK_TURN / whole);
			if (at > out->zones[out->zoneCount - 1].time && at < ARQ_DISK_TURN) {
				out->zones[out->zoneCount++] = (struct ArqDiskZone) { zoneAt, at };
			}
		}
	}
	if (!fits) {
		free(out->cells);
		free(out->zones);
		*out = (struct ArqDiskTrack) { 0 };
	}
	return fits;
}

bool fdiTrack(const struct Fdi* fdi, const uint8_t* file, unsigned track, struct ArqDiskTrack* out) {
	if (track >= TRACKS || !fdi->at[track]) {
		return false;
	}
	const uint8_t* const t = file + fdi->at[track];
	uint32_t const count = big(t, 4), size = fdi->size[track];
	if (!count || count > PULSES_MOST) {
		return false;
	}
	uint32_t starts[STREAMS], sizes[STREAMS], at = TRACK_HEADER;
	unsigned packings[STREAMS];
	for (int i = 0; i < STREAMS; i++) {
		uint32_t const v = big(t + 4 + 3 * i, 3);
		starts[i] = at;
		sizes[i] = v & 0x3FFFFF;
		packings[i] = v >> 22;
		if (sizes[i] > size - at) {
			return false;
		}
		at += sizes[i];
	}
	struct Tree* const tree = malloc(sizeof(*tree));
	uint32_t* const times = malloc(2 * count * sizeof(*times));
	bool made = false;
	if (tree && times && readStream(tree, t + starts[AVERAGE], sizes[AVERAGE], packings[AVERAGE], 4, times, count)) {
		// Of how many reads each pulse was in, how many had it over the index hole: the turn starts where most first do
		uint32_t* const holes = times + count;
		uint32_t from = 0;
		if (sizes[INDEX] && readStream(tree, t + starts[INDEX], sizes[INDEX], packings[INDEX], 2, holes, count)) {
			for (uint32_t i = 0; i < count; i++) {
				uint32_t const before = holes[i ? i - 1 : count - 1], now = holes[i];
				if ((now & 0xFF) > (now >> 8) && (before & 0xFF) <= (before >> 8)) {
					from = i;
					break;
				}
			}
		}
		made = makeCells(times, count, from, out);
	}
	free(tree);
	free(times);
	return made;
}
