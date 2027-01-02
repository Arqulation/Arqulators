/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "disk.h"

#include "crc32.h"
#include "fdi.h"
#include "ipf.h"

#include <stdlib.h>
#include <string.h>

// The cells in a turn of a double-density track written at 2 microseconds a cell, and one written by a PAL
// Amiga, whose cells are 7 of its 3.546895 MHz colour clocks
// (a high-density one has cells of 1 microsecond, at 360 turns a minute)
enum { CELLS = 100000, CELLS_AMIGA = 101340, CELLS_HIGH = 166656, CELLS_MOST = 1 << 20 };
// The most cells on a double-density track that's been written, and the most zones and runs of weak cells
enum { CELLS_WRITTEN = 112000, ZONES_WRITTEN = 64, WEAK_WRITTEN = 64 };
enum { TRACKS = ARQ_DISK_CYLINDERS * ARQ_DISK_HEADS };

struct ArqDisk {
	uint8_t* file;
	size_t size;
	uint32_t crc;
	enum ArqDiskKind kind;
	unsigned cylinders, heads, sectors;  // (sectors: ADF and SECTORS)
	uint32_t most;                       // the most cells a written track may have
	struct Ipf ipf;                      // IPF
	struct Fdi fdi;                      // FDI
	bool extended;                       // CPC: the extended .dsk
	uint32_t length;                     // DMK: a track's bytes in the file
	uint32_t starts[ARQ_DISK_CYLINDERS]; // FSD: where each track is in the file, 0 for none
	uint8_t code;                        // SECTORS: their size, 128 << this
	bool mayBeAcorn;                     // Acorn's sectors alone are wanted too
	bool mayBeHigh, high;                // D88: a high-density disk is wanted too, and is one
	struct ArqDiskTrack tracks[TRACKS];  // cells NULL until asked for
};

static struct ArqDiskZone wholeTurn[1] = { { 0, 0 } };
static uint8_t blankCells[CELLS / 8], blankWeak[CELLS / 8];

static uint32_t get16(const uint8_t* p) { return p[0] | (uint32_t) p[1] << 8; }
static uint32_t get32(const uint8_t* p) { return get16(p) | get16(p + 2) << 16; }
static void put32(uint8_t* p, uint32_t v) {
	for (int i = 0; i < 4; i++) {
		p[i] = (uint8_t) (v >> 8 * i);
	}
}

static unsigned bitAt(const uint8_t* bits, uint32_t n) { return bits[n >> 3] >> (~n & 7) & 1; }
static void setBit(uint8_t* bits, uint32_t n) { bits[n >> 3] |= (uint8_t) (0x80 >> (n & 7)); }

// --- Building a track

// The cells as they are laid down: more than there's room for are dropped
struct Writer {
	uint8_t* cells;
	uint8_t* weak;  // made when first needed
	uint32_t at, room;
	unsigned last;  // the last data bit
	uint16_t crc;
	uint32_t readingsCount;
	struct ArqDiskReadings* readings;
};

static bool writerStart(struct Writer* w, uint32_t room) {
	*w = (struct Writer) { .cells = calloc(1, (room + 7) / 8), .room = room };
	return w->cells;
}

static void freeReadings(struct ArqDiskReadings* r, uint32_t count) {
	for (uint32_t i = 0; i < count; i++) {
		free(r[i].cells);
	}
	free(r);
}

static void cell(struct Writer* w, unsigned bit) {
	if (w->at < w->room) {
		if (bit) {
			setBit(w->cells, w->at);
		}
		w->at++;
	}
}

// A byte in MFM: before each bit a clock, 1 between two 0s. weak: its bits that read differently each time.
static void mfmWeak(struct Writer* w, uint8_t byte, uint8_t weak) {
	for (int i = 7; i >= 0; i--) {
		unsigned const bit = byte >> i & 1;
		if (weak >> i & 1) {
			if (!w->weak) {
				w->weak = calloc(1, (w->room + 7) / 8);
			}
			if (w->weak && w->at + 2 <= w->room) {
				setBit(w->weak, w->at);
				setBit(w->weak, w->at + 1);
			}
		}
		cell(w, !bit && !w->last);
		cell(w, bit);
		w->last = bit;
	}
	// CRC-16-CCITT, as the disk controllers count it
	w->crc ^= (uint16_t) (byte << 8);
	for (int i = 0; i < 8; i++) {
		w->crc = (uint16_t) (w->crc << 1 ^ (w->crc & 0x8000 ? 0x1021 : 0));
	}
}

static void mfm(struct Writer* w, uint8_t byte) { mfmWeak(w, byte, 0); }

// Data that there are whole readings of. Without the memory for them it reads as the first.
static void mfmReadings(struct Writer* w, const uint8_t* data, uint32_t size, uint32_t count, uint32_t stride) {
	uint32_t const from = w->at;
	unsigned const last = w->last;
	for (uint32_t b = 0; b < size; b++) {
		mfm(w, data[b]);
	}
	uint32_t const cells = w->at - from, bytes = (cells + 7) / 8;
	struct ArqDiskReadings* const more = realloc(w->readings, (w->readingsCount + 1) * sizeof(*more));
	w->readings = more ? more : w->readings;
	w->weak = w->weak ? w->weak : calloc(1, (w->room + 7) / 8);
	uint8_t* const all = calloc(count, bytes);
	if (!more || !w->weak || !all) {
		free(all);
		return;
	}
	uint32_t first = cells;
	for (uint32_t c = 0; c < count; c++) {
		struct Writer one = { .cells = all + c * bytes, .room = cells, .last = last };
		for (uint32_t b = 0; b < size; b++) {
			mfm(&one, data[c * stride + b]);
		}
		for (uint32_t n = 0; n < cells; n++) {
			if (bitAt(one.cells, n) != bitAt(w->cells, from + n)) {
				setBit(w->weak, from + n);
				first = n < first ? n : first;
			}
		}
	}
	// (Each starts at a byte of its own, so they're kept from the sector's start; from is where another is picked)
	w->readings[w->readingsCount++] = (struct ArqDiskReadings) { .start = from, .from = from + first, .to = from + cells, .count = count, .cells = all };
}

static void fill(struct Writer* w, uint8_t byte, uint32_t times) {
	while (times--) {
		mfm(w, byte);
	}
}

// Three sync marks (an A1 or C2 with a clock missing), and the address mark after them
static void mark(struct Writer* w, uint16_t sync, uint8_t address) {
	w->crc = 0xFFFF;
	for (int i = 0; i < 3; i++) {
		uint32_t const from = w->at;
		mfm(w, sync == 0x4489 ? 0xA1 : 0xC2);
		if (from + 16 <= w->room) {
			for (uint32_t n = 0; n < 16; n++) {
				if (!(sync >> (15 - n) & 1)) {
					w->cells[(from + n) >> 3] &= (uint8_t) ~(0x80 >> ((from + n) & 7));
				}
			}
		}
	}
	mfm(w, address);
}

// The CRC of what's gone since the mark, spoilt or not
static void endCrc(struct Writer* w, bool bad) {
	uint16_t const crc = (uint16_t) (w->crc ^ (bad ? 0xFFFF : 0));
	mfm(w, (uint8_t) (crc >> 8));
	mfm(w, (uint8_t) crc);
}

// The rest of a turn is gap; one longer than a turn has its cells closer together.
static bool writerEnd(struct Writer* w, struct ArqDiskTrack* t, uint32_t cells, uint8_t gap) {
	while (w->at < cells && w->at + 16 <= w->room) {
		mfm(w, gap);
	}
	struct ArqDiskZone* const zones = malloc(sizeof(*zones));
	if (!zones) {
		free(w->cells);
		free(w->weak);
		freeReadings(w->readings, w->readingsCount);
		return false;
	}
	zones[0] = wholeTurn[0];
	*t = (struct ArqDiskTrack) { .cells = w->cells, .weak = w->weak, .count = w->at, .zoneCount = 1, .zones = zones,
		.readingsCount = w->readingsCount, .readings = w->readings };
	return true;
}

// --- IBM's format: the ST's, the MSX's, the CPC's and the PC's

struct Sector {
	uint8_t id[4];               // cylinder, head, number, size
	const uint8_t* data;         // NULL for a sector with no data field
	uint32_t size;               // the bytes of data
	uint32_t copies, stride;     // further readings of it, which differ where it's weak
	bool deleted, badId, badData;
	bool single;                 // it's in single density
	bool noise;                  // its data is weak (but its first bytes, in FM, and long runs of one byte, in MFM)
	bool cut;                    // its data runs on into whatever comes next on the track
	uint32_t after;              // bytes stored past its end: the gap after it
	uint32_t more;               // and how many more like the last of them there were on the disk
	const uint8_t* gap2;         // the 22 bytes between its ID and its data, where they're known
	uint32_t gap3;               // how many there are between it and the next, where that's known (0 when it isn't)
	const uint8_t* lead;         // on the first: what comes before it, from the last one's end over the index hole, where that's known
	uint32_t leadSize;
};

static uint32_t sectorCells(const struct Sector* s, uint32_t gap3) {
	if (s->single) {
		return 32 * (6 + 1 + 4 + 2 + 11 + (s->data ? 6 + 1 + s->size + (s->cut ? 0 : 2) : 0)) + 16 * gap3;
	}
	return 16 * (12 + 4 + 4 + 2 + 22 + (s->data ? 12 + 4 + s->size + (s->cut ? 0 : 2) : 0) + (s->cut ? 0 : s->after ? s->after + s->more : s->gap3 ? s->gap3 : gap3));
}

static uint32_t trackCells(const struct Sector* sectors, unsigned count, uint32_t gap3) {
	uint32_t cells = 0;
	for (unsigned i = 0; i < count; i++) {
		cells += sectorCells(&sectors[i], gap3);
	}
	return cells;
}

static bool isId(const uint8_t* data, const struct Sector* s) {
	static const uint8_t mark[4] = { 0xA1, 0xA1, 0xA1, 0xFE };
	return !s->single && !memcmp(data, mark, 4) && !memcmp(data + 4, s->id, 4);
}

// Sectors of 8 KB are longer than a turn, and a controller reads one round over its own start and any other
// sectors on the track. An image has all that was read, so on the track goes only what comes before the next
// sector's ID, found in the data (an image may list them in another order), or else what there's room for.
static void cutLong(struct Sector* sectors, unsigned count, uint32_t room) {
	unsigned n = 0;
	while (n < count && (!sectors[n].data || sectors[n].size < 4096)) {
		n++;
	}
	if (n == count) {
		return;
	}
	struct Sector turned[64];
	struct Sector const s = sectors[n];
	uint32_t keep = s.size;
	unsigned next = 0;
	for (uint32_t b = 12; count > 1 && count <= 64 && keep == s.size && b + 8 <= s.size; b++) {
		for (unsigned i = 0; i < count; i++) {
			if (i != n && isId(s.data + b, &sectors[i])) {
				keep = b - 12;
				next = i;
				break;
			}
		}
	}
	if (keep < s.size) {
		// The long one, then the others round from the one that follows it
		unsigned at = 1;
		for (unsigned i = 0; i < count; i++) {
			if ((next + i) % count != n) {
				turned[at++] = sectors[(next + i) % count];
			}
		}
		turned[0] = s;
		memcpy(sectors, turned, count * sizeof(*sectors));
		n = 0;
	}
	sectors[n].size = keep;
	sectors[n].copies = 1;
	sectors[n].after = 0;
	sectors[n].cut = true;
	// (With gaps of 24 bytes at least, as formats have)
	uint32_t const need = trackCells(sectors, count, 24);
	if (need > room) {
		uint32_t const over = (need - room + 15) / 16;
		sectors[n].size = over < keep ? keep - over : 0;
	}
}

// A protected track of short sectors whose IDs give longer sizes: each one's data, as it was read, goes on through the next
// sectors. On the track goes what comes before the next one's ID, found in the data, so the IDs are as far apart as they were;
// and so are the whole sectors in between, which it may have been read through too.
static void cutNested(struct Sector* sectors, unsigned count) {
	for (unsigned i = 0; i + 1 < count; i++) {
		struct Sector* const s = &sectors[i];
		for (uint32_t b = 12; s->data && !s->single && b + 8 <= s->size; b++) {
			if (isId(s->data + b, &sectors[i + 1])) {
				// (The gap after that ID may have something written in it, which this one's CRC covers)
				static const uint8_t mark[3] = { 0xA1, 0xA1, 0xA1 };
				uint32_t const cut = b - 12, gap = b + 10, data = gap + 22 + 12;
				if (data + 3 <= s->size && !memcmp(s->data + data, mark, 3)) {
					sectors[i + 1].gap2 = s->data + gap;
				}
				for (unsigned j = i + 1; j < count && sectors[j].data && !sectors[j].single; j++) {
					uint32_t const end = b + 10 + 22 + 12 + 4 + sectors[j].size + 2;
					for (b = end + 12; b + 8 <= s->size && !isId(s->data + b, &sectors[(j + 1) % count]); b++) {
					}
					if (b + 8 > s->size) {
						break;
					}
					if (j + 1 == count) {
						sectors[0].lead = s->data + end;
						sectors[0].leadSize = b - 12 - end;
						break;
					}
					sectors[j].gap3 = b - 12 - end;
				}
				s->size = cut;
				s->copies = 1;
				s->after = 0;
				s->cut = true;
				break;
			}
		}
	}
}

// A byte in FM: a clock before each bit, or a mark's own cells. Each of its cells is two of a track's.
static void fmCells(struct Writer* w, uint8_t byte, unsigned cells) {
	bool const mark = cells;
	for (int i = 7; !mark && i >= 0; i--) {
		cells |= (2u | (byte >> i & 1)) << 2 * i;
	}
	for (int i = 15; i >= 0; i--) {
		cell(w, cells >> i & 1);
		cell(w, 0);
	}
	w->crc ^= (uint16_t) (byte << 8);
	for (int i = 0; i < 8; i++) {
		w->crc = (uint16_t) (w->crc << 1 ^ (w->crc & 0x8000 ? 0x1021 : 0));
	}
}

// One whose bits read differently each time; its clocks are there, so that what follows it is still found
static void fmNoise(struct Writer* w, uint8_t byte) {
	if (!w->weak) {
		w->weak = calloc(1, (w->room + 7) / 8);
	}
	for (int i = 0; w->weak && i < 8 && w->at + 32 <= w->room; i++) {
		setBit(w->weak, w->at + 4 * i + 2);
	}
	fmCells(w, byte, 0);
}

static void fmFill(struct Writer* w, uint8_t byte, uint32_t times) {
	while (times--) {
		fmCells(w, byte, 0);
	}
}

static void fmMark(struct Writer* w, uint8_t address) {
	w->crc = 0xFFFF;
	fmCells(w, address, address == 0xFE ? 0xF57E : address == 0xFB ? 0xF56F : 0xF56A);
}

static void fmCrc(struct Writer* w, bool bad) {
	uint16_t const crc = (uint16_t) (w->crc ^ (bad ? 0xFFFF : 0));
	fmCells(w, (uint8_t) (crc >> 8), 0);
	fmCells(w, (uint8_t) crc, 0);
}

// A single-density sector among the others, as a few protected disks have
static void fmSector(struct Writer* w, const struct Sector* s) {
	fmFill(w, 0x00, 6);
	fmMark(w, 0xFE);
	for (int b = 0; b < 4; b++) {
		fmCells(w, s->id[b], 0);
	}
	fmCrc(w, s->badId);
	fmFill(w, 0xFF, 11);
	if (s->data) {
		fmFill(w, 0x00, 6);
		fmMark(w, s->deleted ? 0xF8 : 0xFB);
		for (uint32_t b = 0; b < s->size; b++) {
			if (s->noise && b >= 8) {
				fmNoise(w, s->data[b]);
			} else {
				fmCells(w, s->data[b], 0);
			}
		}
		if (!s->cut) {
			fmCrc(w, s->badData);
		}
	}
}

// Where a run of one byte from here ends, or here when it's a short one
static uint32_t runEnd(const struct Sector* s, uint32_t from) {
	enum { RUN_LEAST = 16 };
	uint32_t to = from + 1;
	while (to < s->size && s->data[to] == s->data[from]) {
		to++;
	}
	return to - from >= RUN_LEAST ? to : from;
}

// A gap filled with a byte of its own for a game to check is the usual 80 bytes long: dumps that go on past it all have
// that many. Others stop part of the way through, which leaves too few for a loader that misses some to interrupts.
// (A run that starts later is an ordinary gap's 4E, read out of step past where the sector was written again.)
static uint32_t gapCutShort(const struct Sector* s) {
	enum { CRC = 2, GAP = CRC + 80, LEAST = CRC + 24 };   // (the CRC is stored before it)
	if (!s->data || s->cut || s->single || s->after < LEAST || s->after >= GAP) {
		return 0;
	}
	const uint8_t* const after = s->data + s->size;
	for (uint32_t b = CRC; b < s->after; b++) {
		if (after[b] != after[CRC]) {
			return 0;
		}
	}
	return after[CRC] == 0x4E || !after[CRC] ? 0 : GAP - s->after;
}

// Whether its readings differ where one has a run of one byte. Those are no noise: the data is well written, but read from
// a place that's different each time, and games look for the runs as well as for the differences.
static bool steadyReadings(const struct Sector* s) {
	enum { RUN_LEAST = 16 };
	for (uint32_t c = 0; s->copies > 1 && c < s->copies; c++) {
		const uint8_t* const one = s->data + c * s->stride;
		uint32_t run = 0;
		for (uint32_t b = 0; b < s->size; b++) {
			bool differs = false;
			for (uint32_t other = 0; other < s->copies; other++) {
				differs |= s->data[other * s->stride + b] != one[b];
			}
			run = !differs ? 0 : run && one[b] == one[b - 1] ? run + 1 : 1;
			if (run == RUN_LEAST) {
				return true;
			}
		}
	}
	return false;
}

static bool ibmTrack(struct ArqDiskTrack* t, struct Sector* sectors, unsigned count, uint32_t gap3, uint32_t turn) {
	enum { HEADER = 16 * (80 + 12 + 4 + 50), SHORT = 16 * 10 };
	// What's stored past a sector's end may go on through the next one's ID, which is laid down on its own
	for (unsigned i = 0; i < count; i++) {
		for (uint32_t b = 12; sectors[i].data && b + 8 <= sectors[i].after; b++) {
			bool id = false;
			for (unsigned j = 0; j < count; j++) {
				id |= isId(sectors[i].data + sectors[i].size + b, &sectors[j]);
			}
			if (id) {
				sectors[i].after = b - 12;
			}
		}
	}
	for (unsigned i = 0; i < count; i++) {
		// The zeros at its end are the next sector's, before its mark
		struct Sector* const s = &sectors[i];
		for (int zeros = 0; s->data && zeros < 12 && s->after > 24 && !s->data[s->size + s->after - 1]; zeros++) {
			s->after--;
		}
	}
	uint32_t need = trackCells(sectors, count, gap3);
	if (need + SHORT > turn) {
		cutNested(sectors, count);
		need = trackCells(sectors, count, gap3);
	}
	if (count && sectors[count - 1].data && need + SHORT > turn) {
		// What's stored past the last sector may go on through the index hole, into the track's start
		struct Sector* const last = &sectors[count - 1];
		uint32_t const over = (need + SHORT - turn + 15) / 16;
		last->after = last->after > 24 + over ? last->after - over : last->after > 24 ? 24 : last->after;
		need = trackCells(sectors, count, gap3);
	}
	if (need + SHORT > turn) {
		cutLong(sectors, count, turn - SHORT);
	}
	while ((need = trackCells(sectors, count, gap3)) + SHORT > turn && gap3 > 1) {
		gap3--;
	}
	for (unsigned i = 0; i < count; i++) {
		uint32_t const more = gapCutShort(&sectors[i]);
		if (need + HEADER + 16 * more <= turn) {
			sectors[i].more = more;
			need += 16 * more;
		}
	}
	const uint8_t* const lead = count ? sectors[0].lead : NULL;
	bool const index = !lead && need + HEADER <= turn;
	uint32_t const room = need + HEADER + (lead ? sectors[0].leadSize * 16 : 0) + turn + 16;   // (a turn that was read longer stays so)
	struct Writer w;
	if (room > CELLS_MOST || !writerStart(&w, room)) {
		return false;
	}
	if (index) {
		fill(&w, 0x4E, 80);
		fill(&w, 0x00, 12);
		mark(&w, 0x5224, 0xFC);
		fill(&w, 0x4E, 50);
	} else if (lead) {
		for (uint32_t b = 0; b < sectors[0].leadSize; b++) {
			static const uint8_t indexMark[4] = { 0xC2, 0xC2, 0xC2, 0xFC };
			if (b + 4 <= sectors[0].leadSize && !memcmp(lead + b, indexMark, 4)) {
				mark(&w, 0x5224, 0xFC);
				b += 3;
			} else {
				mfm(&w, lead[b]);
			}
		}
	} else {
		fill(&w, 0x4E, SHORT / 16);  // (as formats with more sectors than usual do)
	}
	for (unsigned i = 0; i < count; i++) {
		const struct Sector* const s = &sectors[i];
		if (s->single) {
			fmSector(&w, s);
			fill(&w, 0x4E, gap3);
			continue;
		}
		fill(&w, 0x00, 12);
		mark(&w, 0x4489, 0xFE);
		for (int b = 0; b < 4; b++) {
			mfm(&w, s->id[b]);
		}
		endCrc(&w, s->badId);
		for (int b = 0; b < 22; b++) {
			mfm(&w, s->gap2 ? s->gap2[b] : 0x4E);
		}
		if (!s->data) {
			fill(&w, 0x4E, gap3);
			continue;
		}
		fill(&w, 0x00, 12);
		mark(&w, 0x4489, s->deleted ? 0xF8 : 0xFB);
		uint32_t steady = 0;
		bool const whole = steadyReadings(s);
		if (whole) {
			mfmReadings(&w, s->data, s->size, s->copies, s->stride);
		}
		for (uint32_t b = 0; !whole && b < s->size; b++) {
			steady = s->noise && steady <= b ? runEnd(s, b) : steady;
			uint8_t differ = s->noise && b >= steady ? 0xFF : 0;
			for (uint32_t c = 1; c < s->copies; c++) {
				differ |= s->data[b] ^ s->data[b + c * s->stride];
			}
			mfmWeak(&w, s->data[b], differ);
		}
		if (s->cut) {
			continue;
		}
		uint16_t const crc = w.crc;
		endCrc(&w, s->badData);
		// (What's stored past the end may start with the CRC itself, which is there already)
		const uint8_t* const after = s->data + s->size;
		bool const again = s->after >= 2 && (after[0] << 8 | after[1]) == (s->badData ? crc ^ 0xFFFF : crc);
		for (uint32_t b = again ? 2 : 0; b < s->after; b++) {
			mfm(&w, after[b]);
		}
		fill(&w, s->after ? after[s->after - 1] : 0, s->more);
		if (!s->after && !(lead && i + 1 == count)) {
			fill(&w, 0x4E, s->gap3 ? s->gap3 : gap3);
		}
	}
	return writerEnd(&w, t, turn, 0x4E);
}

static bool sectorsTrack(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	struct Sector s[64];
	uint32_t const size = 128u << d->code;
	const uint8_t* const from = d->file + (size_t) (cylinder * d->heads + head) * d->sectors * size;
	unsigned count = 0;
	for (unsigned i = 0; i < d->sectors; i++) {
		const uint8_t* const data = from + i * size;
		// Some MSX images have a mark in place of a sector that couldn't be read, then MSX-DOS's error for it: 4
		// for a wrong CRC, which protected disks look for. With any other the sector wasn't found.
		bool const unread = size == 512 && !memcmp(data, "_ErrSec_", 8);
		if (unread && data[8] != 4) {
			continue;
		}
		s[count++] = (struct Sector) { .id = { (uint8_t) cylinder, (uint8_t) head, (uint8_t) (i + 1), d->code }, .data = data, .size = size, .copies = 1, .badData = unread };
	}
	return ibmTrack(t, s, count, size != 512 ? 54 : d->sectors < 10 ? 84 : d->sectors == 10 ? 30 : 1, CELLS);
}

// --- .dsk, the CPC's and Spectrum +3's

static bool cpcHeaderAt(const struct ArqDisk* d, size_t at) {
	return at + 0x100 <= d->size && !memcmp(d->file + at, "Track-Info", 10);
}

// The older kind has one size for all its tracks. In some files that's only the first's, and the others are as long as their sectors
static size_t cpcOldSize(const struct ArqDisk* d, size_t at) {
	size_t const size = get16(d->file + 0x32);
	if (cpcHeaderAt(d, at) && !cpcHeaderAt(d, at + size)) {
		size_t const own = 0x100 + (size_t) d->file[at + 0x15] * (128u << (d->file[at + 0x14] & 7));
		if (cpcHeaderAt(d, at + own) || at + own == d->size) {
			return own;
		}
	}
	return size;
}

// Where a track's block is in the file, or 0
static size_t cpcBlock(const struct ArqDisk* d, unsigned track, size_t* size) {
	size_t at = 0x100;
	for (unsigned i = 0; i <= track; i++) {
		if (d->extended && 0x34 + i >= 0x100) {
			return 0;
		}
		*size = d->extended ? (size_t) d->file[0x34 + i] << 8 : cpcOldSize(d, at);
		if (i < track) {
			at += *size;
		}
	}
	// (Some files are cut short, in their last track's unused end)
	if (*size < 0x100 || at + 0x100 > d->size) {
		return 0;
	}
	*size = *size < d->size - at ? *size : d->size - at;
	return at;
}

// How many cells a turn of the track had, for one that holds more than a turn usually does. Some images end in a table of it: for each
// track its length in bytes, then where each of its sectors starts.
static uint32_t cpcTurn(const struct ArqDisk* d, unsigned track) {
	unsigned const tracks = d->extended ? d->file[0x30] * d->file[0x31] : 0;
	size_t at = 0x100, entry = 15;
	for (unsigned i = 0; i < tracks && 0x34 + i < 0x100; i++) {
		size_t const size = (size_t) d->file[0x34 + i] << 8;
		if (i < track) {
			entry += 2 + (size && at + 0x16 <= d->size ? 2 * d->file[at + 0x15] : 0);
		}
		at += size;
	}
	if (track >= tracks || at + entry + 2 > d->size || memcmp(d->file + at, "Offset-Info\r\n", 13)) {
		return CELLS;
	}
	uint32_t const cells = get16(d->file + at + entry) * 16u;
	return cells > CELLS && cells < CELLS + CELLS / 16 ? cells : CELLS;
}

// And how many its one sector needs, if that shows where it ends: a gap's bytes follow (some tables fall short of it)
static uint32_t cpcLoneTurn(const struct Sector* s) {
	enum { FROM = 6144, TO = 6560, GAP = 24 };
	uint32_t gap = 0;
	for (uint32_t b = FROM; s->data && b < s->size && b < TO + GAP; b++) {
		gap = s->data[b] == 0x4E ? gap + 1 : 0;
		if (gap == GAP) {
			struct Sector whole = *s;
			whole.size = b + 1 - GAP;
			whole.after = 0;
			return trackCells(&whole, 1, GAP) + 16 * 10;
		}
	}
	return 0;
}

static bool cpcTrack(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	size_t size = 0;
	size_t const at = cpcBlock(d, cylinder * d->heads + head, &size);
	const uint8_t* const block = d->file + at;
	if (!at || memcmp(block, "Track-Info", 10) || !block[0x15]) {
		return false;
	}
	// More than 29 sectors go on past the header's 256 bytes, to a multiple of them
	struct Sector s[255];
	unsigned const count = block[0x15];
	uint32_t from = (0x18 + 8 * count + 0xFF) & ~0xFFu;
	if (from > size) {
		return false;
	}
	for (unsigned i = 0; i < count; i++) {
		const uint8_t* const e = block + 0x18 + 8 * i;
		uint8_t const st1 = e[4], st2 = e[5];
		// (The uPD765 takes a size of more than 8 as 8)
		uint32_t const nominal = 128u << (e[3] < 8 ? e[3] : 8);
		uint32_t stored = d->extended ? get16(e + 6) : 128u << (block[0x14] & 7);
		stored = stored < size - from ? stored : (uint32_t) size - from;
		s[i] = (struct Sector) {
			.id = { e[0], e[1], e[2], e[3] }, .data = block + from, .size = stored, .copies = 1,
			.deleted = st2 & 0x40, .badData = st2 & 0x20, .badId = (st1 & 0x20) && !(st2 & 0x20),
		};
		if (!stored || st1 & 0x01 || st2 & 0x01) {
			s[i].data = NULL;  // no data field's mark was found
		} else if (stored > nominal && !(stored % nominal)) {
			s[i].size = s[i].stride = nominal;
			s[i].copies = stored / nominal;
		} else if (stored > nominal) {
			s[i].size = nominal;
			s[i].after = stored - nominal;
		}
		from += stored;
	}
	// Speedlock's weak sector, which many images have a single reading of: 512 bytes of noise with a wrong CRC on
	// track 0, where most sectors are deleted ones. The game reads it twice for a difference. (Images with three readings of one
	// differ all through it. In 287 images from the CPC and the +3, no other sector is like this.) Some have parts that were
	// written well, in runs of one byte: the first 256, and some 50 more. Their games look at those too. A deleted one with a wrong
	// CRC is something else: on three disks it's the list of what to load.
	unsigned deleted = 0;
	for (unsigned i = 0; i < count; i++) {
		deleted += s[i].deleted;
	}
	for (unsigned i = 0; i < count && d->extended && !cylinder && 2 * deleted > count; i++) {
		const uint8_t* const e = block + 0x18 + 8 * i;
		s[i].noise = s[i].data && !s[i].deleted && s[i].copies == 1 && s[i].size == 512 && e[3] == 2 && (e[4] & 0x20) && (e[5] & 0x20);
	}
	uint32_t turn = CELLS;
	if (trackCells(s, count, 24) + 16 * 10 > turn) {
		uint32_t const lone = count == 1 ? cpcLoneTurn(s) : 0;
		turn = cpcTurn(d, cylinder * d->heads + head);
		turn = turn > lone ? turn : lone;
	}
	return ibmTrack(t, s, count, block[0x16], turn);
}

// --- .adf, the Amiga's

static void odd(struct Writer* w, const uint8_t* data, uint32_t size, int shift, uint32_t* sum) {
	// Half the bits of each byte, two bytes to a byte of MFM's data bits
	uint32_t half = 0;
	for (uint32_t i = 0; i < size; i++) {
		half = half << 8 | (data[i] >> shift & 0x55);
		if (i % 4 == 3) {
			*sum ^= half;
			for (int b = 30; b >= 0; b -= 2) {
				unsigned const bit = half >> b & 1;
				cell(w, !bit && !w->last);
				cell(w, bit);
				w->last = bit;
			}
			half = 0;
		}
	}
}

static uint32_t halves(struct Writer* w, const uint8_t* data, uint32_t size) {
	uint32_t sum = 0;
	odd(w, data, size, 1, &sum);
	odd(w, data, size, 0, &sum);
	return sum;
}

static void checksum(struct Writer* w, uint32_t sum) {
	uint8_t const bytes[4] = { (uint8_t) (sum >> 24), (uint8_t) (sum >> 16), (uint8_t) (sum >> 8), (uint8_t) sum };
	halves(w, bytes, 4);
}

static uint32_t sumOf(const uint8_t* data, uint32_t size) {
	uint32_t sum = 0;
	for (uint32_t i = 0; i < size; i += 4) {
		uint32_t const v = (uint32_t) data[i] << 24 | (uint32_t) data[i + 1] << 16 | (uint32_t) data[i + 2] << 8 | data[i + 3];
		sum ^= (v >> 1 & 0x55555555) ^ (v & 0x55555555);
	}
	return sum;
}

static bool amigaTrack(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	unsigned const track = cylinder * 2 + head;
	uint32_t const turn = d->sectors > 11 ? CELLS_AMIGA * 2 : CELLS_AMIGA;
	struct Writer w;
	if (!writerStart(&w, turn + 16)) {
		return false;
	}
	for (unsigned s = 0; s < d->sectors; s++) {
		const uint8_t* const data = d->file + ((size_t) track * d->sectors + s) * 512;
		// Two zeros, two syncs, then the header (format, track, sector, sectors to the gap) and an empty label
		uint8_t header[20] = { 0xFF, (uint8_t) track, (uint8_t) s, (uint8_t) (d->sectors - s) };
		fill(&w, 0x00, 2);
		for (int i = 0; i < 2; i++) {
			for (int b = 15; b >= 0; b--) {
				cell(&w, 0x4489 >> b & 1);
			}
		}
		w.last = 1;
		halves(&w, header, 4);
		halves(&w, header + 4, 16);
		checksum(&w, sumOf(header, 20));
		checksum(&w, sumOf(data, 512));
		halves(&w, data, 512);
	}
	return writerEnd(&w, t, turn, 0x00);
}

// --- The disk

static bool findSectors(struct ArqDisk* d) {
	if (d->size < 512) {
		return false;
	}
	// A file cut short, whose boot sector says how much there was: the rest is as formatting left it
	uint32_t const whole = get16(d->file + 0x13);
	if (get16(d->file + 0x0B) == 512 && whole > d->size / 512 && whole <= 11 * 2 * ARQ_DISK_CYLINDERS) {
		uint8_t* const file = realloc(d->file, whole * 512);
		if (!file) {
			return false;
		}
		memset(file + d->size, 0xE5, whole * 512 - d->size);
		d->file = file;
		d->size = whole * 512;
	}
	if (d->size % 512) {
		return false;
	}
	uint32_t const total = (uint32_t) (d->size / 512);
	// The boot sector's own numbers, when they agree with the size
	uint32_t const perTrack = get16(d->file + 0x18), heads = get16(d->file + 0x1A);
	if (get16(d->file + 0x0B) == 512 && perTrack >= 8 && perTrack <= 11 && (heads == 1 || heads == 2) &&
		!(total % (perTrack * heads)) && total / (perTrack * heads) >= 40 && total / (perTrack * heads) <= ARQ_DISK_CYLINDERS) {
		d->sectors = perTrack;
		d->heads = heads;
		d->cylinders = total / (perTrack * heads);
		return true;
	}
	// A smaller disk in a file filled out with zeros
	uint32_t const track = perTrack * heads;
	if (get16(d->file + 0x0B) == 512 && perTrack >= 8 && perTrack <= 11 && (heads == 1 || heads == 2) && whole < total &&
		!(whole % track) && whole / track >= 40 && whole / track <= ARQ_DISK_CYLINDERS) {
		size_t at = (size_t) whole * 512;
		while (at < d->size && !d->file[at]) {
			at++;
		}
		if (at == d->size) {
			d->sectors = perTrack;
			d->heads = heads;
			d->cylinders = whole / track;
			return true;
		}
	}
	for (unsigned h = 2; h >= 1; h--) {
		for (unsigned s = 8; s <= 11; s++) {
			for (unsigned c = 80; c <= ARQ_DISK_CYLINDERS; c++) {
				if (total == h * s * c) {
					d->heads = h, d->sectors = s, d->cylinders = c;
					return true;
				}
			}
		}
	}
	for (unsigned s = 8; s <= 9; s++) {
		if (total == 40 * s) {
			d->heads = 1, d->sectors = s, d->cylinders = 40;
			return true;
		}
	}
	return false;
}

// --- TR-DOS's, the Spectrum's Beta Disk: 16 sectors of 256 bytes a track. A .trd is all of them, or as many as have
// anything in them. A .scl is its files alone: their directory entries without where they start, then their bytes.

enum {
	TRD_SECTORS = 16, TRD_TRACK = TRD_SECTORS * 256, TRD_FILES = 128, TRD_INFO = 0x800, TRD_WHOLE = 160 * TRD_TRACK,
	TRD_NEXT = TRD_INFO + 0xE1, TRD_TYPE = TRD_INFO + 0xE3, TRD_COUNT = TRD_INFO + 0xE4, TRD_FREE = TRD_INFO + 0xE5, TRD_MARK = TRD_INFO + 0xE7,
	SCL_HEADER = 9, SCL_ENTRY = 14,
};

static bool trdIs(struct ArqDisk* d) {
	if (d->size < TRD_INFO + 256 || d->file[TRD_MARK] != TRD_SECTORS || d->file[TRD_TYPE] < 0x16 || d->file[TRD_TYPE] > 0x19) {
		return false;
	}
	// (Another machine's disk may have those two by chance: what it says of its files must make sense too)
	if (d->file[TRD_NEXT] >= TRD_SECTORS || d->file[TRD_NEXT + 1] > TRACKS || d->file[TRD_COUNT] > TRD_FILES || get16(d->file + TRD_FREE) > TRACKS * TRD_SECTORS) {
		return false;
	}
	// 16 to 19: 80 tracks and two sides, 40 and two, 80 and one, 40 and one
	unsigned const type = d->file[TRD_TYPE] - 0x16u;
	size_t const cylinder = (type & 2 ? 1 : 2) * (size_t) TRD_TRACK;
	size_t cylinders = type & 1 ? 40 : 80;
	if (d->size > cylinders * cylinder) {
		cylinders = (d->size + cylinder - 1) / cylinder;
	}
	if (cylinders > ARQ_DISK_CYLINDERS) {
		return false;
	}
	size_t const whole = cylinders * cylinder;
	uint8_t* const file = realloc(d->file, whole);
	if (!file) {
		return false;
	}
	if (d->size < whole) {
		memset(file + d->size, 0, whole - d->size);
	}
	d->file = file;
	d->size = whole;
	d->heads = type & 2 ? 1 : 2;
	d->cylinders = (unsigned) cylinders;
	return true;
}

static bool sclIs(struct ArqDisk* d) {
	if (d->size < SCL_HEADER || memcmp(d->file, "SINCLAIR", 8) || d->file[8] > TRD_FILES) {
		return false;
	}
	unsigned const count = d->file[8];
	size_t const data = SCL_HEADER + (size_t) count * SCL_ENTRY;
	if (data > d->size) {
		return false;
	}
	uint8_t* const out = calloc(1, TRD_WHOLE);
	if (!out) {
		return false;
	}
	size_t at = TRD_TRACK;  // the first track is the directory's
	for (unsigned i = 0; i < count; i++) {
		const uint8_t* const entry = d->file + SCL_HEADER + i * SCL_ENTRY;
		size_t const size = entry[SCL_ENTRY - 1] * (size_t) 256, from = data + at - TRD_TRACK;
		if (size > TRD_WHOLE - at) {
			free(out);
			return false;
		}
		memcpy(out + i * 16, entry, SCL_ENTRY);
		out[i * 16 + 14] = (uint8_t) (at / 256 % TRD_SECTORS);
		out[i * 16 + 15] = (uint8_t) (at / TRD_TRACK);
		// (One cut short has what there is)
		size_t const have = from < d->size ? d->size - from : 0;
		memcpy(out + at, d->file + (have ? from : 0), size < have ? size : have);
		at += size;
	}
	size_t const left = (TRD_WHOLE - at) / 256;
	out[TRD_NEXT] = (uint8_t) (at / 256 % TRD_SECTORS);
	out[TRD_NEXT + 1] = (uint8_t) (at / TRD_TRACK);
	out[TRD_TYPE] = 0x16;
	out[TRD_COUNT] = (uint8_t) count;
	out[TRD_FREE] = (uint8_t) left;
	out[TRD_FREE + 1] = (uint8_t) (left >> 8);
	out[TRD_MARK] = TRD_SECTORS;
	memset(out + TRD_INFO + 0xEA, ' ', 9);
	memset(out + TRD_INFO + 0xF5, ' ', 8);
	free(d->file);
	d->file = out;
	d->size = TRD_WHOLE;
	d->heads = 2;
	d->cylinders = 80;
	return true;
}

// Every other sector is the next one, as TR-DOS formats them
static bool trdTrack(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	struct Sector s[TRD_SECTORS];
	const uint8_t* const from = d->file + (size_t) (cylinder * d->heads + head) * TRD_TRACK;
	for (unsigned i = 0; i < TRD_SECTORS; i++) {
		unsigned const n = i / 2 + (i & 1) * TRD_SECTORS / 2;
		s[i] = (struct Sector) { .id = { (uint8_t) cylinder, 0, (uint8_t) (n + 1), 1 }, .data = from + n * 256, .size = 256, .copies = 1 };
	}
	return ibmTrack(t, s, TRD_SECTORS, 57, CELLS);
}

// --- .dmk, David Keil's: 16 bytes, then each track's bytes as a controller would read them, after a table of
// where its IDs' marks are. Which other bytes have clocks missing isn't said: the marks before those IDs, and
// before the data after each.

enum { DMK_HEADER = 16, DMK_TABLE = 128, DMK_IDS = DMK_TABLE / 2 };

// Whether three A1s and then a mark are at a byte of a track (t, with length bytes)
static bool dmkMark(const uint8_t* t, uint32_t length, uint32_t at) {
	return at >= DMK_TABLE + 3u && at < length && t[at - 1] == 0xA1 && t[at - 2] == 0xA1 && t[at - 3] == 0xA1;
}

static bool dmkIs(struct ArqDisk* d) {
	const uint8_t* const f = d->file;
	uint32_t const length = d->size > DMK_HEADER ? get16(f + 2) : 0;
	if (length <= DMK_TABLE || length > 0x4000 || (f[0] && f[0] != 0xFF) || !f[1] || get32(f + 12) || d->size < DMK_HEADER + length) {
		return false;
	}
	// Its first track with an ID has it where the table says
	for (size_t at = DMK_HEADER; at + length <= d->size; at += length) {
		uint32_t const id = get16(f + at);
		if (id) {
			d->length = length;
			d->heads = f[4] & 0x10 ? 1 : 2;
			d->cylinders = f[1] < ARQ_DISK_CYLINDERS ? f[1] : ARQ_DISK_CYLINDERS;
			return id & 0x8000 && dmkMark(f + at, length, id & 0x3FFF) && f[at + (id & 0x3FFF)] == 0xFE;
		}
	}
	return false;
}

static bool dmkTrack(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	uint32_t const length = d->length;
	size_t const from = DMK_HEADER + (size_t) (cylinder * d->heads + head) * length;
	if (from + length > d->size) {
		return false;
	}
	const uint8_t* const f = d->file + from;
	// The bytes the marks are at
	uint8_t marks[0x4000 / 8] = { 0 };
	bool any = false;
	for (int i = 0; i < DMK_IDS; i++) {
		uint32_t const id = get16(f + i * 2), at = id & 0x3FFF;
		if (!(id & 0x8000) || !dmkMark(f, length, at)) {
			continue;
		}
		any = true;
		setBit(marks, at);
		// Its data's within 43 bytes of its end, or it has none (Western Digital's controllers give up there)
		for (uint32_t n = at + 7; n < at + 7 + 60 && n < length; n++) {
			if (dmkMark(f, length, n) && f[n] >= 0xF8 && f[n] <= 0xFB) {
				setBit(marks, n);
				break;
			}
		}
	}
	struct Writer w;
	if (!any || !writerStart(&w, (length - DMK_TABLE) * 16)) {
		return false;
	}
	for (uint32_t n = DMK_TABLE; n < length; n++) {
		if (n + 3 < length && bitAt(marks, n + 3)) {
			mark(&w, 0x4489, f[n + 3]);
			n += 3;
		} else {
			mfm(&w, f[n]);
		}
	}
	return writerEnd(&w, t, w.at, 0x4E);
}

// --- Acorn's, in single density: .ssd and .dsd (the sectors alone, of one side or both), and .fsd (each track's sectors
// with their IDs, and the error Intel's 8271 gives for each)

static bool fmTrack(struct ArqDiskTrack* t, const struct Sector* sectors, unsigned count, uint32_t most, uint32_t cells) {
	uint32_t const turn = cells / 32;
	enum { HEADER = 16, FIELDS = 6 + 5 + 2 + 11, DATA = 6 + 1 + 2 };
	uint32_t need = HEADER;
	for (unsigned i = 0; i < count; i++) {
		need += FIELDS + (sectors[i].data ? DATA + sectors[i].size : 0);
	}
	uint32_t const spare = need < turn && count ? (turn - need) / count : 0, gap = spare < 4 ? 4 : spare > most ? most : spare;
	uint32_t const room = (need + gap * count + turn) * 32;
	struct Writer w;
	if (room > CELLS_MOST || !writerStart(&w, room)) {
		return false;
	}
	fmFill(&w, 0xFF, HEADER);
	for (unsigned i = 0; i < count; i++) {
		fmSector(&w, &sectors[i]);
		fmFill(&w, 0xFF, gap);
	}
	while (w.at + 32 <= cells) {
		fmCells(&w, 0xFF, 0);
	}
	return writerEnd(&w, t, 0, 0);
}

// Whether a DFS catalogue is there: two sectors with up to 31 files, each of them on the disk, and the disk's size,
// which is returned. Titles and names may hold anything. An image of most sectors may have more than the disk it
// says it is.
static unsigned dfsSectors(const uint8_t* p, size_t most) {
	unsigned const files = p[0x105] >> 3, sectors = (p[0x106] & 3u) << 8 | p[0x107];
	// (The other computers' disks of these sizes have 512 at byte 11, the bytes of a sector)
	bool const other = !p[11] && p[12] == 2;
	if (other || p[0x106] & 0xCC || sectors < 2 || (!files && sectors != 400 && sectors != 800)) {
		return 0;
	}
	size_t const end = sectors > most ? sectors : most;
	for (unsigned i = 1; i <= files; i++) {
		const uint8_t* const where = p + 0x100 + 8 * i;
		unsigned const start = (where[6] & 3u) << 8 | where[7], length = (where[6] >> 4 & 3u) << 16 | where[5] << 8 | where[4];
		if (start < 2 || start + (length + 255) / 256 > end) {
			return 0;
		}
	}
	return sectors;
}

static bool dfsIs(struct ArqDisk* d) {
	enum { TRACK = 2560 };
	unsigned const sectors = d->size >= 0x200 && d->size < 2 * 80 * TRACK + 0x100 ? dfsSectors(d->file, d->size / 256) : 0;
	if (!sectors) {
		return false;
	}
	// (Some have an odd few bytes at the end.) Two sides have their tracks by turns, so the second side's catalogue is where the first's second track would be
	d->heads = d->size >= TRACK + 0x200 && dfsSectors(d->file + TRACK, d->size / 512) ? 2 : 1;
	unsigned const held = (unsigned) ((d->size + TRACK * d->heads - 1) / (TRACK * d->heads)), said = (sectors + 9) / 10;
	d->cylinders = held > said ? held : said;
	d->cylinders = d->cylinders <= 40 ? 40 : d->cylinders <= 80 ? 80 : ARQ_DISK_CYLINDERS;
	d->sectors = 10;
	return true;
}

// ADFS's: 16 sectors of 256 bytes a track in double density, from 0, the sides' tracks by turns. The disk's size in sectors
// is in its map; a directory's name is after that and at the root directory's end. (An image may stop after the last file.)
static bool adfsIs(struct ArqDisk* d) {
	enum { SECTORS = 16, TRACK = SECTORS * 256 };
	const uint8_t* const f = d->file;
	if (d->size < 0x700 || d->size > 2 * 80 * TRACK || d->size & 0xFF || memcmp(f + 0x201, "Hugo", 4) || memcmp(f + 0x6FB, "Hugo", 4)) {
		return false;
	}
	uint32_t const said = get16(f + 0xFC) | (uint32_t) f[0xFE] << 16;
	// (A double-sided disk's size on an image as long as one side has only the one)
	d->heads = d->size > 80 * TRACK || (said > 80 * SECTORS && d->size != 80 * TRACK) ? 2 : 1;
	d->cylinders = d->size <= 40 * TRACK && said <= 40 * SECTORS ? 40 : 80;
	d->sectors = SECTORS;
	return true;
}

static bool dfsTrack(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	static const uint8_t none[256];
	struct Sector s[10];
	for (unsigned i = 0; i < 10; i++) {
		// (An image may stop after the last file)
		size_t const at = ((size_t) (cylinder * d->heads + head) * 10 + i) * 256;
		s[i] = (struct Sector) { .id = { (uint8_t) cylinder, 0, (uint8_t) i, 1 }, .data = at + 256 <= d->size ? d->file + at : none, .size = 256 };
	}
	return fmTrack(t, s, 10, 21, CELLS);
}

static bool adfsTrack(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	static const uint8_t none[256];
	struct Sector s[16];
	for (unsigned i = 0; i < 16; i++) {
		size_t const at = ((size_t) (cylinder * d->heads + head) * 16 + i) * 256;
		s[i] = (struct Sector) { .id = { (uint8_t) cylinder, (uint8_t) head, (uint8_t) i, 1 }, .data = at + 256 <= d->size ? d->file + at : none, .size = 256, .copies = 1 };
	}
	return ibmTrack(t, s, 16, 57, CELLS);
}

// The sectors of a track that starts at p; how many, or -1 for a file that ends too soon. *next is what follows.
static int fsdSectors(const struct ArqDisk* d, size_t p, struct Sector* s, size_t* next) {
	const uint8_t* const f = d->file;
	if (p + 2 > d->size) {
		return -1;
	}
	unsigned const count = f[p + 1];
	p += 2;
	if (count) {
		if (p >= d->size) {
			return -1;
		}
		bool const readable = f[p++] == 0xFF;
		for (unsigned i = 0; i < count; i++) {
			if (p + 4 + (readable ? 2 : 0) > d->size) {
				return -1;
			}
			struct Sector one = { 0 };
			memcpy(one.id, f + p, 4);
			p += 4;
			if (readable) {
				uint8_t const error = f[p + 1];
				one.size = 128u << (f[p] & 7);
				p += 2;
				if (p + one.size > d->size) {
					return -1;
				}
				one.data = f + p;
				one.deleted = error & 0x20 && error < 0xE0;
				one.badData = (error & 0x1F) == 0x0E;
				one.badId = (error & 0x1F) == 0x0C;
				// The file has one reading of each sector and doesn't say which are unformatted within, for a protection
				// that wants them different each time. Those read mostly as FF, after a few bytes that are there.
				unsigned ones = 0;
				for (unsigned b = 8; b < one.size; b++) {
					ones += one.data[b] == 0xFF;
				}
				one.noise = one.badData && f[p - 2] == one.id[3] && one.size == 256 && ones >= 128;
				one.cut = error >= 0xE0;  // its CRC is among the bytes, after a shorter sector than its ID says
				p += one.size;
			}
			s[i] = one;
		}
	}
	*next = p;
	return (int) count;
}

static bool fsdIs(struct ArqDisk* d) {
	if (d->size < 16 || memcmp(d->file, "FSD", 3)) {
		return false;
	}
	size_t p = 8;
	while (p < d->size && d->file[p]) {
		p++;
	}
	if (p + 2 >= d->size) {
		return false;
	}
	unsigned const tracks = d->file[p + 1] + 1u;
	p += 2;
	struct Sector s[256];
	for (unsigned i = 0; i < tracks; i++) {
		size_t next;
		if (fsdSectors(d, p, s, &next) < 0) {
			break;  // (some stop short: the rest is unformatted)
		}
		unsigned const track = d->file[p];
		if (track < ARQ_DISK_CYLINDERS) {
			d->starts[track] = (uint32_t) p;
			d->cylinders = track + 1 > d->cylinders ? track + 1 : d->cylinders;
		}
		p = next;
	}
	d->heads = 1;
	return d->cylinders;
}

static bool fsdTrack(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder) {
	struct Sector s[256];
	size_t next;
	int const count = d->starts[cylinder] ? fsdSectors(d, d->starts[cylinder], s, &next) : 0;
	// A sector shorter than its ID says is there to be read on past its end: into the gap after it, which the file
	// doesn't have, but which has zeros by its tenth byte
	uint32_t gap = 21;
	for (int i = 0; i < count; i++) {
		gap = s[i].data && s[i].size < 128u << (s[i].id[3] & 7) ? 9 : gap;
	}
	return count > 0 && fmTrack(t, s, (unsigned) count, gap, CELLS);
}

// --- .d88, the Japanese computers': where each track is, by cylinder and head, then its sectors as they were read, each
// after 16 bytes: its ID, how many there are, its density, whether it's a deleted one, how the read ended, and its size

enum { D88_KIND = 0x1B, D88_SIZE = 0x1C, D88_TRACKS = 0x20, D88_TABLE = 164, D88_SHORTER = 0x2A0, D88_SECTOR = 16, D88_SECTORS = 128 };
// How a read ended, as the PC-8801's BIOS says it (a deleted sector is 10 with nothing wrong)
enum { D88_BAD_ID = 0xA0, D88_BAD_DATA = 0xB0, D88_NO_ID = 0xE0, D88_NO_DATA = 0xF0 };

static uint32_t d88Track(const struct ArqDisk* d, unsigned track) {
	// (Some have a shorter table, and their first track where its end would be)
	uint32_t const first = get32(d->file + D88_TRACKS), end = first >= D88_SHORTER ? first : D88_TRACKS + D88_TABLE * 4, at = D88_TRACKS + track * 4;
	uint32_t const from = track < D88_TABLE && at + 4 <= end ? get32(d->file + at) : 0;
	return from >= D88_SHORTER && from + D88_SECTOR <= d->size ? from : 0;
}

static bool d88Is(struct ArqDisk* d) {
	enum { HEADER = D88_TRACKS + D88_TABLE * 4 };
	// (More than one may be in a file: this is the first)
	uint32_t const whole = d->size > HEADER ? get32(d->file + D88_SIZE) : 0;
	uint8_t const kind = whole ? d->file[D88_KIND] : 0xFF;
	bool const high = kind == 0x20;
	if (whole <= D88_SHORTER || whole > d->size || (kind != 0x00 && kind != 0x10 && kind != 0x30 && kind != 0x40 && !(high && d->mayBeHigh))) {
		return false;
	}
	// (Nothing's there, but for a name too long for its place, which some have)
	for (int i = 0x11; i < 0x1A; i++) {
		if (d->file[i] && whole != d->size) {
			return false;
		}
	}
	unsigned last = 0, places = 0;
	for (unsigned i = 0; i < D88_TABLE; i++) {
		uint32_t const at = d88Track(d, i);
		last = at && get16(d->file + at + 4) ? i + 1 : last;
		places = at ? i + 1 : places;
	}
	// (A new disk, for the program to format, has its tracks' places and nothing in them)
	last = last || whole != d->size ? last : places;
	d->high = high;
	d->size = whole;
	d->heads = kind == 0x30 || kind == 0x40 ? 1 : 2;
	d->cylinders = (last + ARQ_DISK_HEADS - 1) / ARQ_DISK_HEADS;
	return last;
}

static bool d88TrackMade(struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	// (One head's images have a place for the other's tracks too)
	uint32_t at = d88Track(d, cylinder * ARQ_DISK_HEADS + head);
	struct Sector s[D88_SECTORS];
	unsigned const stored = at ? get16(d->file + at + 4) : 0;
	unsigned count = 0;
	bool single = false;
	for (unsigned i = 0; i < stored && count < D88_SECTORS && at + D88_SECTOR <= d->size; i++) {
		const uint8_t* const e = d->file + at;
		uint32_t const size = get16(e + 14), left = (uint32_t) (d->size - at - D88_SECTOR);
		uint8_t const ended = e[8] & 0xF0;
		at += D88_SECTOR + size;
		if (size > left) {
			break;
		}
		if (ended == D88_NO_ID) {
			continue;
		}
		// A high-density disk's first track may be in single density, and a protected one may have both. (In a damaged image
		// what comes after the sectors may look like more of them: one of a track's has the track's own count)
		bool const fm = e[6] & 0x40;
		if (fm && count && !single && (e[6] != 0x40 || get16(e + 4) != stored)) {
			continue;
		}
		single = fm && (single || !count);
		s[count++] = (struct Sector) {
			.id = { e[0], e[1], e[2], e[3] }, .data = size && ended != D88_NO_DATA ? e + D88_SECTOR : NULL, .size = size, .copies = 1,
			.deleted = e[7] & 0x10, .badId = ended == D88_BAD_ID, .badData = ended == D88_BAD_DATA,
			.single = fm,
		};
	}
	uint32_t const cells = d->high ? CELLS_HIGH : CELLS;
	return count && (single ? fmTrack(t, s, count, 27, cells) : ibmTrack(t, s, count, 54, cells));
}

// --- .mfm, the HxC Floppy Emulator's: a header, a list of the tracks, and each one's cells for a turn, the first in bit 7.
// (A high-density disk's, for a drive that turns 360 times a minute, would open as a turn at 300: none has been tried)

enum { MFM_HEADER = 19, MFM_ENTRY = 11 };

static bool mfmIs(const struct ArqDisk* d) { return d->size >= MFM_HEADER && !memcmp(d->file, "HXCMFM", 7); }

static bool mfmOpen(struct ArqDisk* d) {
	unsigned const cylinders = get16(d->file + 7);
	uint32_t const list = get32(d->file + 15);
	d->heads = d->file[9];
	d->cylinders = cylinders < ARQ_DISK_CYLINDERS ? cylinders : ARQ_DISK_CYLINDERS;
	return cylinders && (d->heads == 1 || d->heads == 2) && list <= d->size && (d->size - list) / MFM_ENTRY >= (size_t) cylinders * d->heads;
}

static bool mfmTrack(const struct ArqDisk* d, struct ArqDiskTrack* t, unsigned cylinder, unsigned head) {
	const uint8_t* e = d->file + get32(d->file + 15);
	const uint8_t* const end = e + (size_t) get16(d->file + 7) * d->heads * MFM_ENTRY;
	while (e < end && (get16(e) != cylinder || e[2] != head)) {
		e += MFM_ENTRY;
	}
	if (e == end) {
		return false;
	}
	uint32_t const bytes = get32(e + 3), at = get32(e + 7);
	if (!bytes || bytes > CELLS_MOST / 8 || at > d->size || bytes > d->size - at) {
		return false;
	}
	*t = (struct ArqDiskTrack) { .cells = malloc(bytes), .count = bytes * 8, .zoneCount = 1, .zones = calloc(1, sizeof(*t->zones)) };
	if (!t->cells || !t->zones) {
		free(t->cells);
		free(t->zones);
		*t = (struct ArqDiskTrack) { 0 };
		return false;
	}
	memcpy(t->cells, d->file + at, bytes);
	return true;
}

static bool identify(struct ArqDisk* d) {
	if (ipfIs(d->file, d->size)) {
		d->kind = ARQ_DISK_IPF;
		if (!ipfOpen(&d->ipf, d->file, d->size)) {
			return false;
		}
		d->cylinders = d->ipf.cylinders;
		d->heads = d->ipf.heads;
		return true;
	}
	if (fdiIs(d->file, d->size)) {
		d->kind = ARQ_DISK_FDI;
		if (!fdiOpen(&d->fdi, d->file, d->size)) {
			return false;
		}
		d->cylinders = d->fdi.cylinders;
		d->heads = d->fdi.heads;
		return true;
	}
	if (mfmIs(d)) {
		d->kind = ARQ_DISK_MFM;
		return mfmOpen(d);
	}
	if (d->size >= 0x200 && (!memcmp(d->file, "MV - CPC", 8) || !memcmp(d->file, "EXTENDED", 8))) {
		d->kind = ARQ_DISK_CPC;
		d->extended = d->file[0] == 'E';
		d->cylinders = d->file[0x30] < ARQ_DISK_CYLINDERS ? d->file[0x30] : ARQ_DISK_CYLINDERS;
		d->heads = d->file[0x31];
		return d->cylinders && (d->heads == 1 || d->heads == 2);
	}
	if (dmkIs(d)) {
		d->kind = ARQ_DISK_DMK;
		return true;
	}
	if (d88Is(d)) {
		d->kind = ARQ_DISK_D88;
		return true;
	}
	if (sclIs(d) || trdIs(d)) {
		d->kind = ARQ_DISK_TRD;
		return true;
	}
	if (fsdIs(d)) {
		d->kind = ARQ_DISK_FSD;
		return true;
	}
	if (d->mayBeAcorn && adfsIs(d)) {
		d->kind = ARQ_DISK_ADFS;
		return true;
	}
	if (d->mayBeAcorn && dfsIs(d)) {
		d->kind = ARQ_DISK_DFS;
		return true;
	}
	for (unsigned sectors = 11; sectors <= 22; sectors += 11) {
		size_t const cylinder = (size_t) sectors * 512 * 2;
		if (!(d->size % cylinder) && d->size / cylinder >= 80 && d->size / cylinder <= ARQ_DISK_CYLINDERS) {
			// (An 11-sector ST disk is as long: its boot sector says so)
			if (sectors == 11 && get16(d->file + 0x0B) == 512 && get16(d->file + 0x18) == 11 && memcmp(d->file, "DOS", 3)) {
				break;
			}
			d->kind = ARQ_DISK_ADF;
			d->sectors = sectors;
			d->heads = 2;
			d->cylinders = (unsigned) (d->size / cylinder);
			return true;
		}
	}
	d->kind = ARQ_DISK_SECTORS;
	d->code = 2;
	return findSectors(d);
}

static struct ArqDiskTrack* trackOf(struct ArqDisk* d, unsigned cylinder, unsigned head);

static struct ArqDisk* openAs(const uint8_t* data, size_t size, bool (*as)(struct ArqDisk*), const struct ArqDisk* like) {
	struct ArqDisk* const d = size && size <= 1 << 26 ? calloc(1, sizeof(*d)) : NULL;
	if (!d) {
		return NULL;
	}
	if (like) {
		*d = *like;
	}
	d->file = malloc(size);
	d->size = size;
	if (d->file) {
		memcpy(d->file, data, size);
	}
	if (!d->file || !as(d)) {
		arqDiskClose(d);
		return NULL;
	}
	d->crc = arqCrc32(data, size);
	bool const high = d->kind == ARQ_DISK_ADF && d->sectors > 11;
	d->most = high ? 2 * CELLS_WRITTEN : CELLS_WRITTEN;
	if (d->ipf.longest + d->ipf.longest / 8 > d->most) {
		d->most = d->ipf.longest + d->ipf.longest / 8;
	}
	uint32_t const cells = d->length > DMK_TABLE ? (d->length - DMK_TABLE) * 16 : 0;
	d->most = cells + cells / 8 > d->most ? cells + cells / 8 : d->most;
	for (unsigned i = 0; (d->kind == ARQ_DISK_CPC || d->kind == ARQ_DISK_D88 || d->kind == ARQ_DISK_FSD || d->kind == ARQ_DISK_MFM) && i < d->cylinders * d->heads; i++) {
		uint32_t const count = trackOf(d, i / d->heads, i % d->heads)->count;
		d->most = count + count / 8 > d->most ? count + count / 8 : d->most;
	}
	return d;
}

struct ArqDisk* arqDiskOpen(const uint8_t* data, size_t size) { return openAs(data, size, identify, NULL); }

struct ArqDisk* arqDiskOpenHigh(const uint8_t* data, size_t size) {
	struct ArqDisk const like = { .mayBeHigh = true };
	return openAs(data, size, identify, &like);
}

struct ArqDisk* arqDiskOpenAcorn(const uint8_t* data, size_t size) {
	struct ArqDisk const like = { .mayBeAcorn = true };
	return openAs(data, size, identify, &like);
}

bool arqDiskHigh(const struct ArqDisk* d) { return d->high; }

static bool wholeCylinders(struct ArqDisk* d) {
	size_t const cylinder = (size_t) d->heads * d->sectors << (7 + d->code);
	d->cylinders = (unsigned) (d->size / cylinder);
	return !(d->size % cylinder) && d->cylinders <= ARQ_DISK_CYLINDERS;
}

struct ArqDisk* arqDiskOpenSectors(const uint8_t* data, size_t size, unsigned heads, unsigned sectors, unsigned code) {
	if (!heads || heads > ARQ_DISK_HEADS || !sectors || sectors > 32 || code > 3) {
		return NULL;
	}
	struct ArqDisk const like = { .kind = ARQ_DISK_SECTORS, .heads = heads, .sectors = sectors, .code = (uint8_t) code };
	return openAs(data, size, wholeCylinders, &like);
}

static void dropTrack(struct ArqDiskTrack* t) {
	if (t->cells != blankCells) {
		free(t->cells);
		free(t->weak);
		free(t->zones);
		freeReadings(t->readings, t->readingsCount);
	}
	*t = (struct ArqDiskTrack) { 0 };
}

void arqDiskClose(struct ArqDisk* d) {
	if (d) {
		for (int i = 0; i < TRACKS; i++) {
			dropTrack(&d->tracks[i]);
		}
		free(d->file);
		free(d);
	}
}

enum ArqDiskKind arqDiskKind(const struct ArqDisk* d) { return d->kind; }
uint32_t arqDiskCrc(const struct ArqDisk* d) { return d->crc; }
unsigned arqDiskPlatforms(const struct ArqDisk* d) { return d->kind == ARQ_DISK_ADF ? 1u << ARQ_DISK_AMIGA : d->ipf.platforms; }
unsigned arqDiskCylinders(const struct ArqDisk* d) { return d->cylinders; }
unsigned arqDiskHeads(const struct ArqDisk* d) { return d->heads; }

static struct ArqDiskTrack* trackOf(struct ArqDisk* d, unsigned cylinder, unsigned head) {
	cylinder = cylinder < ARQ_DISK_CYLINDERS ? cylinder : ARQ_DISK_CYLINDERS - 1;
	head &= 1;
	struct ArqDiskTrack* const t = &d->tracks[cylinder * ARQ_DISK_HEADS + head];
	if (t->cells) {
		return t;
	}
	bool made = false;
	if (cylinder < d->cylinders && head < d->heads) {
		made = d->kind == ARQ_DISK_IPF ? ipfTrack(&d->ipf, d->file, cylinder * ARQ_DISK_HEADS + head, t) : d->kind == ARQ_DISK_ADF ? amigaTrack(d, t, cylinder, head) : d->kind == ARQ_DISK_CPC ? cpcTrack(d, t, cylinder, head) :
			d->kind == ARQ_DISK_DMK ? dmkTrack(d, t, cylinder, head) : d->kind == ARQ_DISK_TRD ? trdTrack(d, t, cylinder, head) :
			d->kind == ARQ_DISK_DFS ? dfsTrack(d, t, cylinder, head) : d->kind == ARQ_DISK_ADFS ? adfsTrack(d, t, cylinder, head) : d->kind == ARQ_DISK_FSD ? fsdTrack(d, t, cylinder) :
			d->kind == ARQ_DISK_FDI ? fdiTrack(&d->fdi, d->file, cylinder * ARQ_DISK_HEADS + head, t) :
			d->kind == ARQ_DISK_MFM ? mfmTrack(d, t, cylinder, head) :
			d->kind == ARQ_DISK_D88 ? d88TrackMade(d, t, cylinder, head) :
			sectorsTrack(d, t, cylinder, head);
	}
	if (!made) {
		memset(blankWeak, 0xFF, sizeof(blankWeak));
		*t = (struct ArqDiskTrack) { .cells = blankCells, .weak = blankWeak, .count = CELLS, .zoneCount = 1, .zones = wholeTurn };
	}
	return t;
}

const struct ArqDiskTrack* arqDiskTrack(struct ArqDisk* d, unsigned cylinder, unsigned head) { return trackOf(d, cylinder, head); }

unsigned arqDiskWeak(const struct ArqDiskTrack* t, struct ArqDiskAt* at, uint32_t n) {
	uint32_t const was = at->random;
	const struct ArqDiskReadings* r = t->readings;
	const struct ArqDiskReadings* const end = r + t->readingsCount;
	while (r < end && (n < r->from || n >= r->to)) {
		r++;
	}
	if (r == end || n == r->from) {
		at->random ^= at->random << 13;
		at->random ^= at->random >> 17;
		at->random ^= at->random << 5;
	}
	if (r == end) {
		return at->random >> 16 & 1;
	}
	// Which reading it is comes from the number too, so that there's no more to keep in a save state
	if (n == r->from && at->random % r->count == was % r->count) {
		at->random += at->random == UINT32_MAX ? 2 : 1;
	}
	return bitAt(r->cells + at->random % r->count * ((r->to - r->start + 7) / 8), n - r->start);
}

void arqDiskSeek(const struct ArqDiskTrack* t, struct ArqDiskAt* at, uint32_t time) {
	uint32_t zone = 0;
	time %= ARQ_DISK_TURN;
	while (zone + 1 < t->zoneCount && t->zones[zone + 1].time <= time) {
		zone++;
	}
	bool const last = zone + 1 == t->zoneCount;
	uint32_t const from = t->zones[zone].cell, to = last ? t->count : t->zones[zone + 1].cell;
	uint32_t const end = last ? ARQ_DISK_TURN : t->zones[zone + 1].time;
	uint32_t n = from + (uint32_t) ((uint64_t) (time - t->zones[zone].time) * (to - from) / (end - t->zones[zone].time));
	// (The division above rounds down, and so does a cell's time)
	while (n + 1 < to && arqDiskTime(t, zone, n + 1) <= time) {
		n++;
	}
	at->cell = n;
	at->zone = zone;
}

void arqDiskLoaded(const struct ArqDiskTrack* t, struct ArqDiskAt* at) {
	uint32_t const zone = at->zone;
	if (at->cell >= t->count || zone >= t->zoneCount || at->cell < t->zones[zone].cell ||
		(zone + 1 < t->zoneCount && at->cell >= t->zones[zone + 1].cell)) {
		at->cell = at->zone = 0;
	}
	at->random = at->random ? at->random : 1;
}

// --- Writing

// A track being put together from pieces of others
struct Pieces {
	struct ArqDiskTrack t;
	uint32_t room, zoneRoom;
};

static void addZone(struct Pieces* p, uint32_t time) {
	struct ArqDiskTrack* const t = &p->t;
	uint32_t const n = t->zoneCount;
	if (n && (t->zones[n - 1].cell == t->count || t->zones[n - 1].time >= time)) {
		return;  // (nothing since the last one)
	}
	if (n < p->zoneRoom) {
		t->zones[t->zoneCount++] = (struct ArqDiskZone) { t->count, n ? time : 0 };
	}
}

static void addCells(struct Pieces* p, const uint8_t* cells, const uint8_t* weak, uint32_t from, uint32_t to) {
	for (uint32_t n = from; n < to && p->t.count < p->room; n++, p->t.count++) {
		if (bitAt(cells, n)) {
			setBit(p->t.cells, p->t.count);
		}
		if (weak && bitAt(weak, n)) {
			setBit(p->t.weak, p->t.count);
		}
	}
}

// The old track's cells that start at or after one time and before another
static uint32_t firstFrom(const struct ArqDiskTrack* t, uint32_t zone, uint32_t lo, uint32_t hi, uint32_t time) {
	while (lo < hi) {
		uint32_t const middle = lo + (hi - lo) / 2;
		if (arqDiskTime(t, zone, middle) < time) {
			lo = middle + 1;
		} else {
			hi = middle;
		}
	}
	return lo;
}

static void addOld(struct Pieces* p, const struct ArqDiskTrack* old, uint32_t from, uint32_t to) {
	for (uint32_t z = 0; z < old->zoneCount; z++) {
		uint32_t const end = z + 1 < old->zoneCount ? old->zones[z + 1].cell : old->count;
		uint32_t const lo = firstFrom(old, z, old->zones[z].cell, end, from), hi = firstFrom(old, z, lo, end, to);
		if (lo < hi) {
			addZone(p, arqDiskTime(old, z, lo));
			addCells(p, old->cells, old->weak, lo, hi);
		}
	}
}

// Zones that say what the ones round them would, to within half a cell, are left out, so writing the same
// place again and again doesn't pile them up.
static void joinZones(struct ArqDiskTrack* t) {
	uint32_t kept = 1;
	for (uint32_t z = 1; z < t->zoneCount; z++) {
		struct ArqDiskZone const a = t->zones[kept - 1], b = t->zones[z];
		struct ArqDiskZone const c = z + 1 < t->zoneCount ? t->zones[z + 1] : (struct ArqDiskZone) { t->count, ARQ_DISK_TURN };
		int64_t const even = a.time + (int64_t) (c.time - a.time) * (b.cell - a.cell) / (c.cell - a.cell);
		int64_t const off = even > b.time ? even - b.time : b.time - even;
		if (off * 2 >= (c.time - a.time) / (c.cell - a.cell)) {
			t->zones[kept++] = b;
		}
	}
	t->zoneCount = kept;
	// Still too many: the shortest go to the ones before them
	while (t->zoneCount > ZONES_WRITTEN) {
		uint32_t least = 1;
		for (uint32_t z = 2; z < t->zoneCount; z++) {
			uint32_t const end = z + 1 < t->zoneCount ? t->zones[z + 1].cell : t->count;
			least = end - t->zones[z].cell < t->zones[least + 1].cell - t->zones[least].cell ? z : least;
		}
		memmove(&t->zones[least], &t->zones[least + 1], (--t->zoneCount - least) * sizeof(*t->zones));
	}
}

// The runs of weak cells, as where each starts and ends; how many there are, which may be more than most
static uint32_t weakRuns(const struct ArqDiskTrack* t, struct ArqDiskZone* runs, uint32_t most) {
	uint32_t count = 0;
	for (uint32_t n = 0; t->weak && n < t->count;) {
		if (!(n & 7) && !t->weak[n >> 3]) {
			n += 8;
			continue;
		}
		if (!bitAt(t->weak, n)) {
			n++;
			continue;
		}
		uint32_t const from = n;
		while (n < t->count && bitAt(t->weak, n)) {
			n += !(n & 7) && n + 8 <= t->count && t->weak[n >> 3] == 0xFF ? 8 : 1;
		}
		if (count++ < most) {
			runs[count - 1] = (struct ArqDiskZone) { from, n };
		}
	}
	return count;
}

// A written track's weak cells are kept as runs: more of them than are kept have the least gaps between filled.
static void joinWeak(struct ArqDiskTrack* t) {
	static const uint32_t gaps[] = { 1, 4, 16, 64, 256, 1024, 4096, CELLS_MOST * 2 };
	if (!t->weak) {
		return;
	}
	uint32_t runs = weakRuns(t, NULL, 0);
	for (int g = 0; runs > WEAK_WRITTEN; g++) {
		uint32_t last = UINT32_MAX;
		for (uint32_t n = 0; n < t->count; n++) {
			if (bitAt(t->weak, n)) {
				for (uint32_t m = last + 1; last != UINT32_MAX && n - last - 1 <= gaps[g] && m < n; m++) {
					setBit(t->weak, m);
				}
				last = n;
			}
		}
		runs = weakRuns(t, NULL, 0);
	}
	if (!runs) {
		free(t->weak);
		t->weak = NULL;
	}
}

bool arqDiskWrite(struct ArqDisk* d, unsigned cylinder, unsigned head, uint32_t time, const uint8_t* cells, uint32_t count, uint32_t length) {
	if (!count || !length) {
		return true;
	}
	struct ArqDiskTrack* const old = trackOf(d, cylinder, head);
	uint32_t first = 0;
	uint64_t start = time % ARQ_DISK_TURN;
	if (length > ARQ_DISK_TURN) {
		first = (uint32_t) (((uint64_t) (length - ARQ_DISK_TURN) * count + length - 1) / length);
		start += (uint64_t) first * length / count;
		length -= (uint32_t) ((uint64_t) first * length / count);
		count -= first;
		start %= ARQ_DISK_TURN;
	}
	if (count > CELLS_MOST) {
		return false;
	}
	struct Pieces p = { .room = old->count + count, .zoneRoom = old->zoneCount + 4 };
	p.t.cells = calloc(1, (p.room + 7) / 8);
	p.t.weak = old->weak ? calloc(1, (p.room + 7) / 8) : NULL;
	p.t.zones = malloc(p.zoneRoom * sizeof(*p.t.zones));
	if (!p.t.cells || !p.t.zones || (old->weak && !p.t.weak)) {
		free(p.t.cells);
		free(p.t.weak);
		free(p.t.zones);
		return false;
	}
	uint64_t const end = start + length;
	if (end <= ARQ_DISK_TURN) {
		addOld(&p, old, 0, (uint32_t) start);
		addZone(&p, (uint32_t) start);
		addCells(&p, cells, NULL, first, first + count);
		addOld(&p, old, (uint32_t) end, ARQ_DISK_TURN);
	} else {
		// Past the index hole: the cells after it come first
		uint32_t before = (uint32_t) ((ARQ_DISK_TURN - start) * count / length);
		while (before < count && start + (uint64_t) before * length / count < ARQ_DISK_TURN) {
			before++;
		}
		if (before < count) {
			addZone(&p, 0);
			addCells(&p, cells, NULL, first + before, first + count);
		}
		addOld(&p, old, (uint32_t) (end - ARQ_DISK_TURN), (uint32_t) start);
		addZone(&p, (uint32_t) start);
		addCells(&p, cells, NULL, first, first + before);
	}
	if (p.t.count > d->most) {
		dropTrack(&p.t);
		return false;
	}
	joinZones(&p.t);
	joinWeak(&p.t);
	p.t.changed = true;
	dropTrack(old);
	*old = p.t;
	return true;
}

// --- What was written, as a file or a part of a save state: "ARQDISK1", the image's CRC-32, how many bytes
// there are and how many tracks; then each track: its number, how many cells, zones and runs of weak cells, those
// zones (cell, time) and runs (start, end), and the cells. Every number is 32 bits, the low byte first.

enum { CHANGES_HEAD = 20, CHANGES_TRACK = 16 };
static const char changesName[8] = { 'A', 'R', 'Q', 'D', 'I', 'S', 'K', '1' };

static size_t entrySize(uint32_t cells, uint32_t zones, uint32_t runs) {
	return CHANGES_TRACK + ((size_t) zones + runs) * 8 + (size_t) (cells + 7) / 8;
}

bool arqDiskChanged(const struct ArqDisk* d) {
	for (int i = 0; i < TRACKS; i++) {
		if (d->tracks[i].changed) {
			return true;
		}
	}
	return false;
}

size_t arqDiskChangesSize(const struct ArqDisk* d) {
	size_t size = CHANGES_HEAD;
	for (int i = 0; i < TRACKS; i++) {
		const struct ArqDiskTrack* const t = &d->tracks[i];
		size += t->changed ? entrySize(t->count, t->zoneCount, weakRuns(t, NULL, 0)) : 0;
	}
	return size;
}

size_t arqDiskChangesMost(const struct ArqDisk* d, unsigned cylinders, unsigned heads) {
	return CHANGES_HEAD + (size_t) cylinders * heads * entrySize(d->most, ZONES_WRITTEN, WEAK_WRITTEN);
}

static uint8_t* putPairs(uint8_t* p, const struct ArqDiskZone* pairs, uint32_t count) {
	for (uint32_t i = 0; i < count; i++, p += 8) {
		put32(p, pairs[i].cell);
		put32(p + 4, pairs[i].time);
	}
	return p;
}

bool arqDiskChangesSave(const struct ArqDisk* d, uint8_t* out, size_t size) {
	size_t const used = arqDiskChangesSize(d);
	if (used > size) {
		return false;
	}
	uint32_t tracks = 0;
	uint8_t* p = out + CHANGES_HEAD;
	for (int i = 0; i < TRACKS; i++) {
		const struct ArqDiskTrack* const t = &d->tracks[i];
		if (!t->changed) {
			continue;
		}
		struct ArqDiskZone runs[WEAK_WRITTEN];
		uint32_t const weak = weakRuns(t, runs, WEAK_WRITTEN);
		tracks++;
		put32(p, (uint32_t) i);
		put32(p + 4, t->count);
		put32(p + 8, t->zoneCount);
		put32(p + 12, weak);
		p = putPairs(p + CHANGES_TRACK, t->zones, t->zoneCount);
		p = putPairs(p, runs, weak);
		memcpy(p, t->cells, (t->count + 7) / 8);
		p += (t->count + 7) / 8;
	}
	memcpy(out, changesName, 8);
	put32(out + 8, d->crc);
	put32(out + 12, (uint32_t) used);
	put32(out + 16, tracks);
	memset(out + used, 0, size - used);
	return true;
}

// The size of one track's part of a file that may hold anything, or 0 when it's no track
static size_t checkEntry(const struct ArqDisk* d, const uint8_t* in, size_t size) {
	if (size < CHANGES_TRACK) {
		return 0;
	}
	uint32_t const count = get32(in + 4), zones = get32(in + 8), runs = get32(in + 12);
	if (get32(in) >= TRACKS || !count || count > d->most || !zones || zones > ZONES_WRITTEN || runs > WEAK_WRITTEN ||
		entrySize(count, zones, runs) > size) {
		return 0;
	}
	const uint8_t* p = in + CHANGES_TRACK;
	uint32_t cell = 0, time = 0;
	for (uint32_t z = 0; z < zones; z++, p += 8) {
		uint32_t const c = get32(p), t = get32(p + 4);
		if (z ? c <= cell || c >= count || t <= time || t >= ARQ_DISK_TURN : c || t) {
			return 0;
		}
		cell = c, time = t;
	}
	uint32_t end = 0;
	for (uint32_t r = 0; r < runs; r++, p += 8) {
		uint32_t const from = get32(p), to = get32(p + 4);
		// (Runs that touched would be one)
		if ((r && from <= end) || to <= from || to > count) {
			return 0;
		}
		end = to;
	}
	return entrySize(count, zones, runs);
}

static bool makeEntry(const uint8_t* in, struct ArqDiskTrack* t) {
	uint32_t const count = get32(in + 4), zones = get32(in + 8), runs = get32(in + 12);
	size_t const bytes = (count + 7) / 8;
	*t = (struct ArqDiskTrack) { .cells = malloc(bytes), .weak = runs ? calloc(1, bytes) : NULL, .zones = malloc(zones * sizeof(*t->zones)),
		.count = count, .zoneCount = zones, .changed = true };
	if (!t->cells || !t->zones || (runs && !t->weak)) {
		dropTrack(t);
		return false;
	}
	const uint8_t* p = in + CHANGES_TRACK;
	for (uint32_t z = 0; z < zones; z++, p += 8) {
		t->zones[z] = (struct ArqDiskZone) { get32(p), get32(p + 4) };
	}
	for (uint32_t r = 0; r < runs; r++, p += 8) {
		for (uint32_t n = get32(p); n < get32(p + 4); n++) {
			setBit(t->weak, n);
		}
	}
	memcpy(t->cells, p, bytes);
	return true;
}

static bool sameEntry(const uint8_t* in, const struct ArqDiskTrack* t) {
	uint32_t const zones = get32(in + 8), runs = get32(in + 12);
	struct ArqDiskZone now[WEAK_WRITTEN];
	if (!t->changed || get32(in + 4) != t->count || zones != t->zoneCount) {
		return false;
	}
	const uint8_t* p = in + CHANGES_TRACK;
	if (memcmp(p + ((size_t) zones + runs) * 8, t->cells, (t->count + 7) / 8)) {
		return false;
	}
	for (uint32_t z = 0; z < zones; z++, p += 8) {
		if (get32(p) != t->zones[z].cell || get32(p + 4) != t->zones[z].time) {
			return false;
		}
	}
	if (weakRuns(t, now, WEAK_WRITTEN) != runs) {
		return false;
	}
	for (uint32_t r = 0; r < runs; r++, p += 8) {
		if (get32(p) != now[r].cell || get32(p + 4) != now[r].time) {
			return false;
		}
	}
	return true;
}

bool arqDiskChangesLoad(struct ArqDisk* d, const uint8_t* in, size_t size) {
	if (size < CHANGES_HEAD || memcmp(in, changesName, 8) || get32(in + 8) != d->crc || get32(in + 12) > size || get32(in + 12) < CHANGES_HEAD) {
		return false;
	}
	size = get32(in + 12);
	const uint8_t* entries[TRACKS] = { NULL };
	size_t at = CHANGES_HEAD;
	for (uint32_t i = get32(in + 16); i; i--) {
		size_t const took = checkEntry(d, in + at, size - at);
		if (!took || entries[get32(in + at)]) {
			return false;
		}
		entries[get32(in + at)] = in + at;
		at += took;
	}
	struct ArqDiskTrack made[TRACKS] = { { 0 } };
	bool good = true;
	for (int i = 0; good && i < TRACKS; i++) {
		good = !entries[i] || sameEntry(entries[i], &d->tracks[i]) || makeEntry(entries[i], &made[i]);
	}
	for (int i = 0; i < TRACKS; i++) {
		if (!good) {
			dropTrack(&made[i]);
		} else if (made[i].cells || (!entries[i] && d->tracks[i].changed)) {
			dropTrack(&d->tracks[i]);  // (made from the image again when asked for, if it isn't changed any more)
			d->tracks[i] = made[i];
		}
	}
	return good;
}
