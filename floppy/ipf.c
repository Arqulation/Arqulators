/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The Software Preservation Society's .ipf, written from Jean Louis-Guerin's "Interchangeable Preservation
// Format Documentation", version 1.6. A file describes how a disk was mastered: for each track its blocks, each
// some cells of data (sync marks as they are, the rest to be put in MFM) and a gap to fill up to the next block,
// where the first block starts from the index hole, and which known way its cells' lengths vary, if they do.
#include "ipf.h"

#include "crc32.h"

#include <stdlib.h>
#include <string.h>

enum { TRACKS = ARQ_DISK_CYLINDERS * ARQ_DISK_HEADS, CELLS_MOST = 1 << 20, BLOCKS_MOST = 256, BLOCK_SIZE = 32 };
enum { DENSITY_NOISE = 1, DENSITY_AUTO, DENSITY_COPYLOCK, DENSITY_COPYLOCK_NEW, DENSITY_COPYLOCK_ST, DENSITY_SPEEDLOCK, DENSITY_SPEEDLOCK_OLD,
	DENSITY_BRIERLEY, DENSITY_BRIERLEY_KEY };

static uint32_t big32(const uint8_t* p) { return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3]; }

bool ipfIs(const uint8_t* file, size_t size) { return size >= 12 && !memcmp(file, "CAPS\0\0\0\x0C", 8); }

bool ipfOpen(struct Ipf* ipf, const uint8_t* file, size_t size) {
	uint32_t keys[TRACKS] = { 0 };
	bool info = false;
	*ipf = (struct Ipf) { 0 };
	for (size_t at = 0; at + 12 <= size;) {
		const uint8_t* const r = file + at;
		uint32_t const length = big32(r + 4);
		uint8_t record[128];
		if (length < 12 || length > size - at) {
			break;  // (something after the last record)
		}
		bool const isInfo = !memcmp(r, "INFO", 4) && length >= 96, isImage = !memcmp(r, "IMGE", 4) && length >= 80;
		bool const isData = !memcmp(r, "DATA", 4) && length >= 28;
		if ((isInfo || isImage || isData) && length <= sizeof(record)) {
			// The CRC-32 is of the record with that field 0
			memcpy(record, r, length);
			memset(record + 8, 0, 4);
			if (arqCrc32(record, length) != big32(r + 8)) {
				return false;
			}
		}
		if (isInfo) {
			if (big32(r + 12) != 1) {
				return false;  // not a floppy
			}
			info = true;
			ipf->streams = big32(r + 16) == 2;
			for (int i = 0; i < 4; i++) {
				uint32_t const platform = big32(r + 60 + 4 * i);
				ipf->platforms |= platform && platform < 32 ? 1u << platform : 0;
			}
		} else if (isImage) {
			uint32_t const cylinder = big32(r + 12), head = big32(r + 16);
			if (cylinder < ARQ_DISK_CYLINDERS && head < ARQ_DISK_HEADS) {
				uint32_t const n = cylinder * ARQ_DISK_HEADS + head;
				ipf->image[n] = (uint32_t) at;
				keys[n] = big32(r + 64);
				ipf->cylinders = cylinder >= ipf->cylinders ? cylinder + 1 : ipf->cylinders;
				ipf->heads = head >= ipf->heads ? head + 1 : ipf->heads;
			}
		}
		at += length;
		if (isData) {
			uint32_t const bytes = big32(r + 12), key = big32(r + 24);
			if (bytes > size - at || (bytes && arqCrc32(file + at, bytes) != big32(r + 20))) {
				return false;
			}
			for (int n = 0; n < TRACKS; n++) {
				if (ipf->image[n] && keys[n] == key && bytes) {
					ipf->data[n] = (uint32_t) at;
					ipf->size[n] = bytes;
					uint32_t const cells = big32(file + ipf->image[n] + 48);
					ipf->longest = cells > ipf->longest && cells <= CELLS_MOST ? cells : ipf->longest;
				}
			}
			at += bytes;
		}
	}
	return info && ipf->cylinders;
}

// --- Laying the cells down

struct Layer {
	uint8_t* cells;
	uint8_t* weak;
	uint32_t at, room;
	unsigned last;  // the last data bit
};

static void put(struct Layer* l, unsigned bit) {
	if (l->at < l->room) {
		l->cells[l->at >> 3] |= (uint8_t) (bit << (~l->at & 7));
		l->at++;
	}
}

static void mfmBit(struct Layer* l, unsigned bit) {
	put(l, !bit && !l->last);
	put(l, bit);
	l->last = bit;
}

static unsigned bitOf(const uint8_t* p, uint32_t n) { return p[n >> 3] >> (~n & 7) & 1; }

// One element of a data or gap stream: its type (0 at the end) and size
struct Element {
	unsigned type;
	uint32_t size;
};

static bool element(const uint8_t* data, uint32_t size, uint32_t* at, struct Element* e) {
	if (*at >= size) {
		return false;
	}
	uint8_t const head = data[(*at)++];
	unsigned const width = head >> 5;
	*e = (struct Element) { .type = head & 0x1F };
	if (width > 4 || width > size - *at) {
		return false;
	}
	for (unsigned i = 0; i < width; i++) {
		e->size = e->size << 8 | data[(*at)++];
	}
	return true;
}

enum { DATA_SYNC = 1, DATA_DATA, DATA_GAP, DATA_RAW, DATA_FUZZY };

static bool blockData(struct Layer* l, const uint8_t* data, uint32_t size, uint32_t at, bool inBits, bool raw) {
	uint32_t const from = l->at;
	struct Element e;
	while (l->at < l->room) {
		if (!element(data, size, &at, &e) || (!inBits && e.size > UINT32_MAX / 16)) {
			return false;
		}
		if (!e.type) {
			break;
		}
		uint32_t const bits = inBits ? e.size : e.size * 8, bytes = inBits ? e.size / 8 + (e.size % 8 != 0) : e.size;
		if (e.type > DATA_FUZZY || (e.type != DATA_FUZZY && bytes > size - at)) {
			return false;
		}
		if (e.type == DATA_FUZZY) {
			uint32_t const end = bits < (l->room - l->at) / 2 ? l->at + 2 * bits : l->room;
			for (; l->at < end; l->at++) {
				l->weak[l->at >> 3] |= (uint8_t) (0x80 >> (l->at & 7));
			}
			l->last = 0;
			continue;
		}
		bool const asIs = raw || e.type == DATA_SYNC || e.type == DATA_RAW;
		for (uint32_t n = 0; n < bits && l->at < l->room; n++) {
			unsigned const bit = bitOf(data + at, n);
			if (asIs) {
				put(l, bit);
				l->last = bit;
			} else {
				mfmBit(l, bit);
			}
		}
		at += bytes;
	}
	return l->at > from || l->room == from;
}

// A gap's stream: samples each repeated over a length of bits, given or as long as there's room for
struct Fill {
	const uint8_t* sample;
	uint32_t sampleBits, bits;
	bool given;
};
enum { FILLS_MOST = 16 };

static bool gapStream(const uint8_t* data, uint32_t size, uint32_t* at, struct Fill* fills, unsigned* count) {
	struct Element e;
	uint32_t length = 0;
	bool given = false;
	*count = 0;
	for (;;) {
		if (!element(data, size, at, &e)) {
			return false;
		}
		if (!e.type) {
			return true;
		}
		if (e.type == 1) {
			length = e.size;
			given = length;
		} else if (e.type == 2 && e.size) {
			uint32_t const bytes = e.size / 8 + (e.size % 8 != 0);
			if (bytes > size - *at || *count == FILLS_MOST || length > CELLS_MOST) {
				return false;
			}
			fills[(*count)++] = (struct Fill) { data + *at, e.size, length, given };
			*at += bytes;
			length = 0;
			given = false;
		} else {
			return false;
		}
	}
}

static uint32_t fillsBits(const struct Fill* fills, unsigned count) {
	uint32_t bits = 0;
	for (unsigned i = 0; i < count; i++) {
		bits += fills[i].bits;
	}
	return bits;
}

// Makes a stream cover a number of bits. The one to stretch is the first with no length of its own, else the one
// where the two streams meet: a forward stream's last, a backward one's first.
static void fit(struct Fill* fills, unsigned count, uint32_t bits, bool backward) {
	uint32_t const now = fillsBits(fills, count);
	unsigned which = backward ? 0 : count - 1;
	for (unsigned i = 0; i < count; i++) {
		if (!fills[i].given) {
			which = i;
			break;
		}
	}
	if (now <= bits) {
		fills[which].bits += bits - now;
		return;
	}
	// Too long: what's lost is at the meeting place
	uint32_t over = now - bits;
	for (unsigned i = 0; i < count && over; i++) {
		struct Fill* const f = &fills[backward ? i : count - 1 - i];
		uint32_t const lost = f->bits < over ? f->bits : over;
		f->bits -= lost;
		over -= lost;
	}
}

// Whether some of a stream has no length of its own
static bool grows(const struct Fill* fills, unsigned count) {
	for (unsigned i = 0; i < count; i++) {
		if (!fills[i].given) {
			return true;
		}
	}
	return false;
}

static void fillGap(struct Layer* l, const struct Fill* fills, unsigned count, bool backward) {
	for (unsigned i = 0; i < count; i++) {
		const struct Fill* const f = &fills[i];
		// Backward, its samples are whole at the end
		uint32_t n = backward ? (f->sampleBits - f->bits % f->sampleBits) % f->sampleBits : 0;
		for (uint32_t b = 0; b < f->bits; b++) {
			mfmBit(l, bitOf(f->sample, n));
			n = n + 1 == f->sampleBits ? 0 : n + 1;
		}
	}
}

static bool blockGap(struct Layer* l, const uint8_t* data, uint32_t size, const uint8_t* block, uint32_t cells, bool streams) {
	struct Fill forward[FILLS_MOST], backward[FILLS_MOST];
	unsigned forwards = 0, backwards = 0;
	uint32_t const bits = cells / 2, flags = streams ? big32(block + 20) & 3 : 0;
	uint32_t at = big32(block + 8);
	if (cells && ((flags & 1 && !gapStream(data, size, &at, forward, &forwards)) || (flags & 2 && !gapStream(data, size, &at, backward, &backwards)))) {
		return false;
	}
	uint8_t const byte = (uint8_t) big32(block + 24);
	if (!forwards && !backwards) {
		forward[forwards++] = (struct Fill) { &byte, 8, 0, false };
		backward[backwards++] = (struct Fill) { &byte, 8, 0, false };
	}
	// How far the forward one goes: they grow together until they meet, unless one of them has a length to keep
	uint32_t const f = fillsBits(forward, forwards), b = fillsBits(backward, backwards), spare = f + b < bits ? bits - f - b : 0;
	bool const fg = grows(forward, forwards), bg = grows(backward, backwards);
	uint32_t ahead = !spare ? (f < bits ? f : bits) : f + (fg == bg ? spare / 2 : fg ? spare : 0);
	ahead = !forwards ? 0 : !backwards ? bits : ahead;
	if (forwards) {
		fit(forward, forwards, ahead, false);
		fillGap(l, forward, forwards, false);
	}
	if (cells & 1) {
		put(l, 0);  // where the writing began and ended
	}
	if (backwards) {
		fit(backward, backwards, bits - ahead, true);
		fillGap(l, backward, backwards, true);
	}
	return true;
}

// --- Cells of uneven length. The document names the ways and not the lengths; these are the ones the protections
// are known to look for, in thousandths of the usual cell, and are to be checked against games of each.

static uint32_t cellLength(uint32_t density, uint32_t block, uint32_t blocks, bool gap, uint32_t key) {
	// A Copylock's three blocks are short, usual and long, each with the gap before it
	uint32_t const from = density == DENSITY_COPYLOCK ? 4 : 0;
	uint32_t const n = gap ? (block + 1) % blocks : block;
	switch (density) {
	case DENSITY_COPYLOCK:
	case DENSITY_COPYLOCK_NEW:
		return n == from ? 945 : n == from + 1 ? 995 : n == from + 2 ? 1045 : 1000;
	case DENSITY_COPYLOCK_ST:
		return !gap && block == 5 ? 1050 : 1000;
	case DENSITY_SPEEDLOCK:
		return gap ? 1000 : block == 1 ? 1100 : block == 2 ? 900 : 1000;
	case DENSITY_SPEEDLOCK_OLD:
		return !gap && block == 1 ? 1050 : 1000;
	case DENSITY_BRIERLEY: {
		static const uint16_t lengths[] = { 1000, 1100, 1050, 1000, 950, 900, 850 };
		return !gap && block < 7 ? lengths[block] : 1000;
	}
	case DENSITY_BRIERLEY_KEY:
		return gap || !block || block > 32 ? 1000 : key >> (block - 1) & 1 ? 950 : 1050;
	default:
		return 1000;
	}
}

// --- A track

struct Span {
	uint32_t cell, length;
};

static bool layTrack(struct Layer* l, struct Span* spans, uint32_t* spanCount, const struct Ipf* ipf, const uint8_t* image, const uint8_t* data,
	uint32_t size) {
	uint32_t const blocks = big32(image + 52), density = big32(image + 20);
	uint32_t const key = density == DENSITY_BRIERLEY_KEY ? big32(data + 24) : 0;
	for (uint32_t b = 0; b < blocks; b++) {
		const uint8_t* const block = data + b * BLOCK_SIZE;
		uint32_t const dataCells = big32(block), gapCells = big32(block + 4), total = l->room;
		uint32_t const flags = ipf->streams ? big32(block + 20) : 0;
		spans[(*spanCount)++] = (struct Span) { l->at, cellLength(density, b, blocks, false, key) };
		l->room = l->at + dataCells;
		if (dataCells && !blockData(l, data, size, big32(block + 28), flags & 4, big32(block + 16) == 2)) {
			return false;
		}
		while (l->at < l->room) {
			put(l, 0);  // (a description that stops short)
		}
		spans[(*spanCount)++] = (struct Span) { l->at, cellLength(density, b, blocks, true, key) };
		l->room = l->at + gapCells;
		if (!blockGap(l, data, size, block, gapCells, ipf->streams)) {
			return false;
		}
		l->room = total;
	}
	return true;
}

// Turns the track round so its first cell is where it should be from the index hole, and gives each run of cells
// its time, all of them a turn together
static bool turnTrack(struct ArqDiskTrack* out, const struct Layer* l, const struct Span* spans, uint32_t spanCount, uint32_t start) {
	uint32_t const count = l->room, bytes = (count + 7) / 8;
	*out = (struct ArqDiskTrack) { .cells = calloc(1, bytes), .count = count, .zones = malloc((spanCount + 1) * sizeof(*out->zones)) };
	uint8_t any = 0;
	for (uint32_t i = 0; i < bytes; i++) {
		any |= l->weak[i];
	}
	out->weak = any ? calloc(1, bytes) : NULL;
	if (!out->cells || !out->zones || (any && !out->weak)) {
		free(out->cells);
		free(out->weak);
		free(out->zones);
		return false;
	}
	for (uint32_t n = 0, to = start; n < count; n++) {
		out->cells[to >> 3] |= (uint8_t) (bitOf(l->cells, n) << (~to & 7));
		if (any) {
			out->weak[to >> 3] |= (uint8_t) (bitOf(l->weak, n) << (~to & 7));
		}
		to = to + 1 == count ? 0 : to + 1;
	}
	// The spans from the index hole on: the one across it is in two parts
	uint64_t whole = 0;
	uint32_t first = 0;
	for (uint32_t i = 0; i < spanCount; i++) {
		uint32_t const end = i + 1 < spanCount ? spans[i + 1].cell : count;
		whole += (uint64_t) (end - spans[i].cell) * spans[i].length;
		// (The cell at the hole is this one of the layer's)
		uint32_t const hole = start ? count - start : 0;
		first = spans[i].cell <= hole && hole < end ? i : first;
	}
	uint64_t gone = 0;
	uint32_t cell = 0, last = 0;
	for (uint32_t i = 0; i <= spanCount && cell < count; i++) {
		const struct Span* const s = &spans[(first + i) % spanCount];
		uint32_t const n = (first + i) % spanCount, end = n + 1 < spanCount ? spans[n + 1].cell : count;
		uint32_t const from = i ? s->cell : start ? count - start : 0;
		uint32_t cells = end - from;
		if (i == spanCount) {
			cells = count - cell;  // the part before the hole
		}
		if (!cells) {
			continue;
		}
		if (!out->zoneCount || s->length != last) {
			uint32_t const time = (uint32_t) (gone * ARQ_DISK_TURN / whole);
			out->zones[out->zoneCount++] = (struct ArqDiskZone) { cell, time };
			last = s->length;
		}
		gone += (uint64_t) cells * s->length;
		cell += cells;
	}
	return true;
}

bool ipfTrack(const struct Ipf* ipf, const uint8_t* file, unsigned track, struct ArqDiskTrack* out) {
	if (track >= TRACKS || !ipf->image[track] || !ipf->data[track]) {
		return false;
	}
	const uint8_t* const image = file + ipf->image[track];
	const uint8_t* const data = file + ipf->data[track];
	uint32_t const size = ipf->size[track], blocks = big32(image + 52);
	if (big32(image + 20) == DENSITY_NOISE || !blocks || blocks > BLOCKS_MOST || blocks * BLOCK_SIZE > size) {
		return false;
	}
	uint64_t cells = 0;
	for (uint32_t b = 0; b < blocks; b++) {
		cells += (uint64_t) big32(data + b * BLOCK_SIZE) + big32(data + b * BLOCK_SIZE + 4);
	}
	if (!cells || cells > CELLS_MOST) {
		return false;
	}
	struct Layer l = { .room = (uint32_t) cells };
	struct Span* const spans = malloc(2 * blocks * sizeof(*spans));
	uint32_t spanCount = 0;
	l.cells = calloc(1, (l.room + 7) / 8);
	l.weak = calloc(1, (l.room + 7) / 8);
	bool const good = spans && l.cells && l.weak && layTrack(&l, spans, &spanCount, ipf, image, data, size) &&
		turnTrack(out, &l, spans, spanCount, big32(image + 36) % l.room);
	free(spans);
	free(l.cells);
	free(l.weak);
	return good;
}
