/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "atapi.h"

enum { BUSY = 0x80, READY = 0x40, DONE = 0x10, DRQ = 8, FAILED = 1 };
enum { IS_COMMAND = 1, IS_IN = 2 };
enum Doing { NOTHING, ASKS, RUNS, READS, ENDS, RESETS, HELD };
enum { RESET_LINE = 4, OTHER_DRIVE = 0x10 };
enum { ATTENTION_RESET = 1, ATTENTION_DISC = 2 };
enum { PLAYS = 0x11, PAUSED, PLAYED, BROKE, SILENT };
enum { READS_DATA, READS_PARTS, READS_NEC };
enum { LEADOUT = 100, BUFFERED = 64 };   // (a buffer of 128 KB)

static const char* nameOf(const struct AtapiDrive* d) { return d->name ? d->name : "ARQ     CD-ROM DRIVE    1.0 "; }
static int64_t microseconds(const struct AtapiDrive* d, int64_t n) { return n * d->second / 1000000; }

static void put16(uint8_t* to, unsigned n) { to[0] = (uint8_t) (n >> 8), to[1] = (uint8_t) n; }
static void put32(uint8_t* to, uint32_t n) { put16(to, n >> 16), put16(to + 2, n & 0xffff); }
static unsigned get16(const uint8_t* from) { return (unsigned) from[0] << 8 | from[1]; }
static uint32_t get32(const uint8_t* from) { return (uint32_t) get16(from) << 16 | get16(from + 2); }
static unsigned number(const struct AtapiDrive* d, uint8_t n) { return d->bcd ? BCD_to_U8(n) : n; }
static int32_t placeAt(const struct AtapiDrive* d, const uint8_t* from) { return (int32_t) (number(d, from[0]) * 4500 + number(d, from[1]) * 75 + number(d, from[2])) - 150; }
static void address(const struct AtapiDrive* d, uint8_t* to, int32_t sector, bool red, bool relative) {
	if (red) {
		uint32_t const n = relative ? (uint32_t) (sector < 0 ? -sector : sector) : (uint32_t) (sector + 150);
		to[0] = 0, to[1] = (uint8_t) (n / 4500), to[2] = (uint8_t) (n / 75 % 60), to[3] = (uint8_t) (n % 75);
		for (unsigned i = 1; i < 4 && d->bcd; i++) {
			to[i] = U8_to_BCD(to[i]);
		}
	} else {
		put32(to, (uint32_t) sector);
	}
}

static int32_t total(const struct AtapiDrive* d) { return d->disc ? (int32_t) d->toc.tracks[LEADOUT].lba : 0; }
static int trackOf(const struct AtapiDrive* d, int32_t sector) { return sector >= 0 && sector < total(d) ? tocFindTrackByLba(&d->toc, (uint32_t) sector) : 0; }
static bool isData(const struct AtapiDrive* d, int32_t sector) {
	int const track = trackOf(d, sector);
	return track && d->toc.tracks[track].control & SUBQ_CTRLF_DATA;
}

// --- What it does next ---

static void busy(struct Atapi* a, enum Doing what, int64_t due) {
	a->status = (uint8_t) ((a->status & ~(DRQ | FAILED)) | BUSY);
	a->doing = (uint8_t) what;
	a->due = due;
}
static void idle(struct Atapi* a) { a->doing = NOTHING, a->due = INT64_MAX; }
static void signature(struct Atapi* a) {
	a->error = 1, a->reason = 1, a->low = 0x14, a->high = 0xeb;
	a->drive &= OTHER_DRIVE;
}

static void ends(struct Atapi* a) {
	idle(a);
	a->reason = IS_COMMAND | IS_IN;
	a->status = READY | DONE | (a->key ? FAILED : 0);
	a->error = (uint8_t) (a->key << 4 | (a->code == 0x20 ? 4 : 0));
	a->irq = true;
}
static bool fails(struct Atapi* a, unsigned key, unsigned code, unsigned qualifier) {
	a->key = (uint8_t) key, a->code = (uint8_t) code, a->qualifier = (uint8_t) qualifier;
	return false;
}
static bool isWrong(struct Atapi* a) { return fails(a, 5, 0x24, 0); }

// The next part of the buffer, with its size in the count's registers
static void part(struct Atapi* a, bool in) {
	unsigned const left = a->size - a->at;
	unsigned const most = a->limit && a->limit != 0xffff ? (a->limit > 1 ? a->limit & ~1u : 2) : 0xfffe;
	unsigned const size = left < most ? left : most;
	a->end = (uint16_t) (a->at + size);
	a->low = (uint8_t) size, a->high = (uint8_t) (size >> 8);
	a->reason = in ? IS_IN : 0;
	a->status = READY | DONE | DRQ;
	a->irq = true;
	idle(a);
}

// --- Sectors ---

// When a sector is there: the drive reads on by itself for as long as its buffer has room. (The arm's times are my choice for a drive of the
// middle of the nineties: a tenth of a second or so on the average)
static int64_t arrival(struct AtapiDrive* d, struct Atapi* a, int32_t sector, int64_t now) {
	int64_t const each = d->second / (75 * (int64_t) d->speed);
	int64_t ready;
	if (sector == a->next) {
		ready = a->arrives > now ? a->arrives : now;
		int64_t const full = now - BUFFERED * each;
		a->arrives = (a->arrives > full ? a->arrives : full) + each;
	} else {
		int32_t const way = a->next < 0 ? 30000 : sector > a->next ? sector - a->next : a->next - sector;
		ready = now + microseconds(d, 20000 + (int64_t) way * 2 / 3) + each;
		a->arrives = ready + each;
	}
	a->next = sector + 1;
	int64_t const soon = now + microseconds(d, 100);
	return ready > soon ? ready : soon;
}

// What READ CD is asked for of a sector, by its flags
static unsigned gather(const uint8_t* raw, bool data, unsigned flags, unsigned sub, const uint8_t* q, uint8_t* to) {
	unsigned n = 0;
#define TAKE(from, size) (memcpy(to + n, raw + (from), (size)), n += (size))
	if (!data) {
		if (flags & 0x10) {
			TAKE(0, 2352);
		}
	} else {
		bool const second = raw[15] == 2, hasForm = second && !memcmp(raw + 16, raw + 20, 4), form2 = hasForm && raw[18] & 0x20;
		if (flags & 0x80) {
			TAKE(0, 12);
		}
		if (flags & 0x20) {
			TAKE(12, 4);
		}
		if (flags & 0x40 && hasForm) {
			TAKE(16, 8);
		}
		if (flags & 0x10) {
			if (!second) {
				TAKE(16, 2048);
			} else if (hasForm) {
				TAKE(24, form2 ? 2328u : 2048u);
			} else {
				TAKE(16, 2336);
			}
		}
		if (flags & 8 && (!second || (hasForm && !form2))) {
			unsigned const at = second ? 2072 : 2064;
			TAKE(at, 2352 - at);
		}
	}
#undef TAKE
	if (flags & 6) {                 // (none of a file's bytes is wrong)
		unsigned const size = flags & 4 ? 296 : 294;
		memset(to + n, 0, size);
		n += size;
	}
	if (sub == 2) {
		memcpy(to + n, q, 12);
		memset(to + n + 12, 0, 4);
		n += 16;
	}
	return n;
}

static void subQ(struct AtapiDrive* d, int32_t sector, uint8_t q[12]) {
	uint8_t pw[96];
	discReadPw(d->disc, sector, pw);
	for (unsigned i = 0; i < 12; i++) {
		q[i] = 0;
		for (unsigned b = 0; b < 8; b++) {
			q[i] = (uint8_t) (q[i] << 1 | (pw[8 * i + b] >> 6 & 1));
		}
	}
}

// Puts the read's next sector in the buffer. False when it can't be
static bool fetch(struct AtapiDrive* d, struct Atapi* a) {
	uint8_t raw[2352 + 96];
	bool const data = isData(d, a->sector);
	if (a->sector < 0 || a->sector >= total(d)) {
		return fails(a, 5, 0x21, 0);
	}
	if (a->reading == READS_DATA && !data) {
		return fails(a, 5, 0x64, 0);
	}
	discReadRaw(d->disc, a->sector, raw);
	a->at = 0;
	if (a->reading == READS_DATA) {
		memcpy(a->buffer, raw + (raw[15] == 2 ? 24 : 16), 2048);
		a->size = 2048;
	} else if (a->reading == READS_NEC && data) {
		memcpy(a->buffer, raw + 12, 2340);
		a->size = 2340;
	} else {
		unsigned const kind = a->packet[1] >> 2 & 7;
		bool const form2 = raw[15] == 2 && !memcmp(raw + 16, raw + 20, 4) && raw[18] & 0x20;
		unsigned const is = !data ? 1 : raw[15] != 2 ? 2 : memcmp(raw + 16, raw + 20, 4) ? 3 : form2 ? 5 : 4;
		if (kind && kind != is) {
			return fails(a, 5, 0x64, 0);
		}
		uint8_t q[12] = { 0 };
		if (a->sub == 2) {
			subQ(d, a->sector, q);
		}
		a->size = (uint16_t) gather(raw, data, a->reading == READS_NEC ? 0x10 : a->flags, a->sub, q, a->buffer);
	}
	a->sector++, a->left--;
	return true;
}

static void nextSector(struct AtapiDrive* d, struct Atapi* a, int64_t now) {
	if (a->left <= 0) {
		busy(a, ENDS, now + microseconds(d, 30));
	} else if (a->sector < 0 || a->sector >= total(d)) {
		fails(a, 5, 0x21, 0);
		busy(a, ENDS, now + microseconds(d, 100));
	} else {
		busy(a, READS, arrival(d, a, a->sector, now));
	}
}

static bool reads(struct AtapiDrive* d, struct Atapi* a, unsigned how, int32_t from, uint32_t count, int64_t now) {
	if (from < 0 || from > total(d) || count > (uint32_t) (total(d) - from)) {
		return fails(a, 5, 0x21, 0);
	}
	a->audio = a->audio == PLAYS || a->audio == PAUSED ? SILENT : a->audio;
	a->reading = (uint8_t) how, a->sector = from, a->left = (int32_t) count;
	if (count && how == READS_DATA && !isData(d, from)) {
		return fails(a, 5, 0x64, 0);
	}
	if (how != READS_PARTS) {
		a->limit = 0;                // (a sector is one part whatever was asked for: NEC's driver counts on it)
	}
	nextSector(d, a, now);
	return true;
}

// --- Music ---

static bool plays(struct AtapiDrive* d, struct Atapi* a, int32_t from, int32_t end) {
	if (from > end || from < 0 || from >= total(d)) {
		return fails(a, 5, 0x21, 0);
	}
	if (from == end) {
		return true;
	}
	if (isData(d, from)) {
		return fails(a, 5, 0x64, 0);
	}
	a->play = from, a->playEnd = end < total(d) ? end : total(d);
	a->sample = 0;
	a->audio = PLAYS;
	a->next = -1;
	return true;
}

void atapiSample(struct AtapiDrive* d, struct Atapi* a, int16_t out[2]) {
	out[0] = out[1] = 0;
	if (a->audio != PLAYS || !d->disc) {
		return;
	}
	if (!a->sample) {
		bool const over = a->play >= a->playEnd;
		if (over || isData(d, a->play)) {
			a->audio = over ? PLAYED : BROKE;
			return;
		}
	}
	if (d->heard != a->play) {
		uint8_t raw[2352 + 96];
		discReadRaw(d->disc, a->play, raw);
		memcpy(d->samples, raw, sizeof(d->samples));
		d->heard = a->play;
	}
	int16_t in[2];
	for (unsigned n = 0; n < 2; n++) {
		uint8_t const* const at = d->samples + 4 * a->sample + 2 * n;
		in[n] = (int16_t) (at[0] | at[1] << 8);
	}
	for (unsigned n = 0; n < 2; n++) {
		int32_t const both = (a->ports[n][0] & 1 ? in[0] : 0) + (a->ports[n][0] & 2 ? in[1] : 0);
		int32_t const loud = both * a->ports[n][1] / 255;
		out[n] = (int16_t) (loud > 32767 ? 32767 : loud < -32768 ? -32768 : loud);
	}
	if (++a->sample == 588) {
		a->sample = 0;
		if (a->stopsAtTrack && trackOf(d, a->play + 1) != trackOf(d, a->play)) {
			a->playEnd = a->play + 1;
		}
		a->play++;
	}
}

// --- The packets ---

static void gives(struct AtapiDrive* d, struct Atapi* a, unsigned size, unsigned most, int64_t now) {
	a->at = 0, a->size = (uint16_t) (size < most ? size : most);
	a->left = 0;
	busy(a, a->size ? RUNS : ENDS, now + microseconds(d, 300));
}

static unsigned page(const struct Atapi* a, const struct AtapiDrive* d, unsigned code, unsigned which, uint8_t* to) {
	static uint8_t const sizes[5] = { 8, 8, 16, 18, 16 };
	static uint8_t const codes[5] = { 1, 13, 14, 0x2a, 15 };
	unsigned n = 0;
	while (n < 5 && codes[n] != code) {
		n++;
	}
	if (n == 5 || (code == 15 && !d->bcd)) {
		return 0;
	}
	memset(to, 0, sizes[n]);
	to[0] = (uint8_t) code, to[1] = (uint8_t) (sizes[n] - 2);
	bool const mask = which == 1;    // (which bits can be changed)
	if (code == 13 && !mask) {
		to[5] = 60, to[7] = 75;
	} else if (code == 14) {
		to[2] = mask ? 2 : (uint8_t) (4 | (which == 0 && a->stopsAtTrack ? 2 : 0));
		for (unsigned i = 0; i < 2; i++) {
			to[8 + 2 * i] = mask ? 15 : which ? (uint8_t) (1 << i) : a->ports[i][0];
			to[9 + 2 * i] = mask || which ? 0xff : a->ports[i][1];
		}
	} else if (code >= 15 && !mask) {
		to[4] = 0x31, to[5] = 3;
		to[6] = (uint8_t) (0x29 | (a->locked ? 2 : 0));
		to[7] = 3;
		put16(to + 8, 176 * d->speed);
		put16(to + 10, 256);
		put16(to + 12, 128);
		put16(to + 14, 176 * d->speed);
	}
	return sizes[n];
}

static bool contents(struct AtapiDrive* d, struct Atapi* a, int64_t now) {
	uint8_t const* const p = a->packet;
	uint8_t* const to = a->buffer;
	bool const red = p[1] & 2;
	unsigned const format = p[9] >> 6 ? p[9] >> 6 : p[2] & 15u, first = d->toc.first_track, last = d->toc.last_track;
	unsigned n = 4;
	if (format == 0) {
		unsigned track = p[6] < first ? first : p[6];
		if (p[6] > last && p[6] != 0xaa) {
			return isWrong(a);
		}
		for (track = p[6] == 0xaa ? last + 1 : track; track <= last + 1; track++, n += 8) {
			struct TocTrack const* const t = &d->toc.tracks[track > last ? LEADOUT : track];
			to[n] = to[n + 3] = 0;
			to[n + 1] = (uint8_t) (0x10 | t->control);
			to[n + 2] = (uint8_t) (track > last ? 0xaa : track);
			address(d, to + n + 4, (int32_t) t->lba, red, false);
		}
		to[2] = (uint8_t) first, to[3] = (uint8_t) last;
	} else if (format == 1) {
		to[2] = to[3] = 1;
		to[4] = to[7] = 0;
		to[5] = (uint8_t) (0x10 | d->toc.tracks[first].control), to[6] = (uint8_t) first;
		address(d, to + 8, (int32_t) d->toc.tracks[first].lba, red, false);
		n = 12;
	} else if (format == 2) {
		to[2] = to[3] = 1;
		for (unsigned i = 0; i < 3 + last - first + 1; i++, n += 11) {
			unsigned const track = i < 3 ? (i == 0 ? first : i == 1 ? last : LEADOUT) : first + i - 3;
			struct TocTrack const* const t = &d->toc.tracks[track];
			memset(to + n, 0, 11);
			to[n] = 1, to[n + 1] = (uint8_t) (0x10 | t->control);
			to[n + 3] = (uint8_t) (i < 3 ? 0xa0 + i : track);
			if (i < 2) {
				to[n + 8] = (uint8_t) track, to[n + 9] = i ? 0 : d->toc.disc_type;
			} else {
				LBA_to_AMSF((int32_t) t->lba, to + n + 8, to + n + 9, to + n + 10);
			}
		}
	} else {
		return isWrong(a);
	}
	put16(to, n - 2);
	gives(d, a, n, get16(p + 7), now);
	return true;
}

// Where the head is once music has ended: it stays on the track by following it for a turn and jumping back, so the place goes up and then down
// again. (A program can wait for the place to go down to know that the music is over. The sectors to a turn are by the disc's measures: from
// 25 mm out, 1.6 um between turns and 17.33 mm to a sector, which makes their square 82 and one more every 862 sectors)
static int32_t rests(const struct AtapiDrive* d, int32_t end, int64_t now) {
	int32_t turn = 9;
	while ((turn + 1) * (turn + 1) <= 82 + end / 862) {
		turn++;
	}
	int32_t const at = end + 1 - turn + (int32_t) (now % d->second * 75 / d->second % turn);
	return at < 0 ? 0 : at;
}

static bool subChannel(struct AtapiDrive* d, struct Atapi* a, int64_t now) {
	uint8_t const* const p = a->packet;
	uint8_t* const to = a->buffer;
	unsigned const format = p[3];
	unsigned n = 4;
	memset(to, 0, 48);
	to[1] = a->audio;
	if (a->audio == PLAYED || a->audio == BROKE) {
		a->audio = SILENT;
	}
	if (p[2] & 0x40) {
		if (format > 3) {
			return isWrong(a);
		}
		int32_t at = a->play;
		if (to[1] != PLAYS && to[1] != PAUSED) {
			at = a->next > 0 ? a->next - 1 : a->play ? rests(d, a->play, now) : 0;
		}
		at = at < 0 ? 0 : at >= total(d) ? total(d) - 1 : at;
		to[4] = (uint8_t) format;
		int const track = format == 3 ? p[6] : trackOf(d, at);
		if (format == 3 && (track < d->toc.first_track || track > d->toc.last_track)) {
			return isWrong(a);
		}
		to[5] = (uint8_t) (0x10 | d->toc.tracks[track].control);
		n = format == 1 ? 16 : format ? 24 : 48;
		if (format < 2) {
			uint8_t q[12];
			int32_t from = at - (int32_t) d->toc.tracks[track].lba;
			to[6] = (uint8_t) track, to[7] = 1;
			subQ(d, at, q);
			if ((q[0] & 15) == 1 && subq_check_checksum(q)) {
				to[5] = (uint8_t) (0x10 | q[0] >> 4), to[6] = BCD_to_U8(q[1]), to[7] = BCD_to_U8(q[2]);
				from = 4500 * BCD_to_U8(q[3]) + 75 * BCD_to_U8(q[4]) + BCD_to_U8(q[5]);
				from = to[7] ? from : -from;
			}
			address(d, to + 8, at, p[1] & 2, false);
			address(d, to + 12, from, p[1] & 2, true);
		} else if (format == 3) {
			to[6] = (uint8_t) track;
		}
	}
	put16(to + 2, n - 4);
	gives(d, a, n, get16(p + 7), now);
	return true;
}

// Does what a packet asks. False when it can't, with why in the sense data
static bool obey(struct AtapiDrive* d, struct Atapi* a, int64_t now) {
	uint8_t const* const p = a->packet;
	uint8_t* const to = a->buffer;
	int64_t const soon = now + microseconds(d, 300);
	if (p[0] == 3) {
		memset(to, 0, 18);
		to[0] = 0x70, to[7] = 10;
		if (!a->key && a->attention) {
			fails(a, 6, a->attention & ATTENTION_RESET ? 0x29 : 0x28, 0);
			a->attention &= (uint8_t) (a->attention - 1);
		}
		to[2] = a->key, to[12] = a->code, to[13] = a->qualifier;
		fails(a, 0, 0, 0);
		gives(d, a, 18, p[4], now);
		return true;
	}
	fails(a, 0, 0, 0);
	if (p[0] == 0x12) {
		memset(to, 0, 36);
		to[0] = 5, to[1] = 0x80, to[3] = 0x21, to[4] = 31;
		memcpy(to + 8, nameOf(d), 28);
		if (p[1] & 1) {
			return isWrong(a);
		}
		gives(d, a, 36, p[4], now);
		return true;
	}
	if (a->attention) {
		fails(a, 6, a->attention & ATTENTION_RESET ? 0x29 : 0x28, 0);
		a->attention &= (uint8_t) (a->attention - 1);
		return false;
	}
	// (Those that go without a disc)
	switch (p[0]) {
	case 0x1e:
		a->locked = p[4] & 1;
		busy(a, ENDS, soon);
		return true;
	case 0xbb: case 0xda: busy(a, ENDS, soon); return true;
	case 0x55:
		a->at = 0, a->size = (uint16_t) (get16(p + 7) < 256 ? get16(p + 7) : 256);
		a->left = 0;
		busy(a, a->size ? RUNS : ENDS, soon);
		return true;
	case 0x5a: {
		unsigned const code = p[2] & 63, which = p[2] >> 6;
		unsigned n = 8;
		if (which == 3) {
			return fails(a, 5, 0x39, 0);
		}
		memset(to, 0, 8);
		for (unsigned each = 0; each < 63; each++) {
			n += each == code || code == 63 ? page(a, d, each, which, to + n) : 0;
		}
		if (n == 8) {
			return isWrong(a);
		}
		bool data = false, music = false;
		for (int t = d->toc.first_track; d->disc && t <= d->toc.last_track; t++) {
			*(d->toc.tracks[t].control & SUBQ_CTRLF_DATA ? &data : &music) = true;
		}
		put16(to, n - 2);
		to[2] = !d->disc ? 0x70 : (uint8_t) (data + 2 * music);
		gives(d, a, n, get16(p + 7), now);
		return true;
	}
	case 0x1b:
		if ((p[4] & 3) == 2 && a->locked) {
			return fails(a, 2, 0x53, 2);
		}
		if (d->disc && !(p[4] & 1)) {   // (the disc comes out only by the host's hand)
			a->audio = SILENT;
			a->next = -1;
		}
		busy(a, ENDS, soon);
		return true;
	default: break;
	}
	static uint8_t const known[] = { 0, 1, 0x25, 0x28, 0x2b, 0x42, 0x43, 0x44, 0x45, 0x47, 0x48, 0x49, 0x4b, 0x4e, 0xa5, 0xa8, 0xa9, 0xb9, 0xbe, 0xd4, 0xd5 };
	if (!memchr(known, p[0], sizeof(known))) {
		return fails(a, 5, 0x20, 0);
	}
	if (!d->disc) {
		return fails(a, 2, 0x3a, 0);
	}
	int32_t const from = (int32_t) get32(p + 2), here = a->audio == PLAYS || a->audio == PAUSED ? a->play : a->next < 0 ? 0 : a->next;
	switch (p[0]) {
	case 0x25:
		put32(to, (uint32_t) total(d) - 1);
		put32(to + 4, 2048);
		gives(d, a, 8, 8, now);
		return true;
	case 0x28: return reads(d, a, READS_DATA, from, get16(p + 7), now);
	case 0xa8: return reads(d, a, READS_DATA, from, get32(p + 6), now);
	case 0xd4: case 0xbe: {
		// (NEC's form of it has no flags: it gives the header and all that comes after)
		a->flags = p[9], a->sub = p[10] & 7;
		uint32_t const count = p[0] == 0xd4 && !p[9] ? get16(p + 7) : (uint32_t) p[6] << 16 | get16(p + 7);
		if (a->sub != 0 && a->sub != 2) {
			return isWrong(a);
		}
		if (p[0] == 0xbe && !a->flags && !a->sub) {
			busy(a, ENDS, soon);
			return true;
		}
		return reads(d, a, p[9] || p[0] == 0xbe ? READS_PARTS : READS_NEC, from, count, now);
	}
	case 0xd5: case 0xb9: {
		int32_t const start = placeAt(d, p + 3), end = placeAt(d, p + 6);
		a->flags = p[9], a->sub = p[10] & 7;
		if (end < start || (a->sub != 0 && a->sub != 2)) {
			return isWrong(a);
		}
		if (!a->flags && !a->sub) {
			busy(a, ENDS, soon);
			return true;
		}
		return reads(d, a, READS_PARTS, start, (uint32_t) (end - start), now);
	}
	case 0x42: return subChannel(d, a, now);
	case 0x43: return contents(d, a, now);
	case 0x44: {
		uint8_t raw[2352 + 96];
		if (!isData(d, from)) {
			return fails(a, 5, from < 0 || from >= total(d) ? 0x21 : 0x64, 0);
		}
		discReadRaw(d->disc, from, raw);
		memset(to, 0, 8);
		to[0] = raw[15];
		address(d, to + 4, from, p[1] & 2, false);
		gives(d, a, 8, get16(p + 7), now);
		return true;
	}
	case 0x01: case 0x2b: {
		int32_t const target = p[0] == 1 ? 0 : from;
		if (target < 0 || target >= total(d)) {
			return fails(a, 5, 0x21, 0);
		}
		a->audio = a->audio == PLAYS || a->audio == PAUSED ? SILENT : a->audio;
		arrival(d, a, target, now);
		a->next = target;
		busy(a, ENDS, soon);
		return true;
	}
	case 0x45: case 0xa5: {
		uint32_t const count = p[0] == 0x45 ? get16(p + 7) : get32(p + 6);
		int32_t const start = from == -1 ? here : from;
		if (count > (uint32_t) total(d)) {
			return fails(a, 5, 0x21, 0);
		}
		if (!plays(d, a, start, start + (int32_t) count)) {
			return false;
		}
		break;
	}
	case 0x47: {
		int32_t const start = p[3] == 0xff && p[4] == 0xff && p[5] == 0xff ? here : placeAt(d, p + 3);
		if (!plays(d, a, start, placeAt(d, p + 6))) {
			return false;
		}
		break;
	}
	case 0x48: {
		unsigned const first = number(d, p[4]), end = number(d, p[7]), last = end > d->toc.last_track ? d->toc.last_track : end;
		if (first < d->toc.first_track || first > last) {
			return isWrong(a);
		}
		if (!plays(d, a, (int32_t) d->toc.tracks[first].lba, (int32_t) d->toc.tracks[last == d->toc.last_track ? LEADOUT : last + 1].lba)) {
			return false;
		}
		break;
	}
	case 0x49: case 0xa9: {
		unsigned const track = p[p[0] == 0x49 ? 6 : 10];
		uint32_t const count = p[0] == 0x49 ? get16(p + 7) : get32(p + 6);
		if (track < d->toc.first_track || track > d->toc.last_track || count > (uint32_t) total(d) || from < -total(d) || from > total(d)) {
			return isWrong(a);
		}
		int32_t const start = (int32_t) d->toc.tracks[track].lba + from;
		if (!plays(d, a, start, start + (int32_t) count)) {
			return false;
		}
		break;
	}
	case 0x4b:
		if (a->audio != PLAYS && a->audio != PAUSED) {
			return fails(a, 5, 0x2c, 0);
		}
		a->audio = p[8] & 1 ? PLAYS : PAUSED;
		break;
	case 0x4e: a->audio = a->audio == PLAYS || a->audio == PAUSED ? SILENT : a->audio; break;
	default: break;
	}
	busy(a, ENDS, soon);
	return true;
}

// The pages a program sent, after a header of 8 bytes: of them only the music's says anything here
static void selected(struct Atapi* a) {
	for (unsigned at = 8; at + 2 <= a->size && at + 2u + a->buffer[at + 1] <= a->size; at += 2u + a->buffer[at + 1]) {
		uint8_t const* const page = a->buffer + at;
		if ((page[0] & 63) == 14 && page[1] == 14) {
			a->stopsAtTrack = page[2] >> 1 & 1;
			for (unsigned n = 0; n < 4; n++) {
				a->ports[n][0] = page[8 + 2 * n] & 15, a->ports[n][1] = page[9 + 2 * n];
			}
		}
	}
}

// --- The registers ---

static void identify(struct AtapiDrive* d, struct Atapi* a, int64_t now) {
	// (The maker, a space and the drive)
	char const* const name = nameOf(d);
	char model[40], version[8];
	int maker = 8;
	while (maker && name[maker - 1] == ' ') {
		maker--;
	}
	memset(model, ' ', sizeof(model)), memset(version, ' ', sizeof(version));
	memcpy(model, name, (size_t) maker);
	memcpy(model + maker + 1, name + 8, 16);
	memcpy(version, name + 24, 4);
	uint8_t* const to = a->buffer;
	memset(to, 0, 512);
#define WORD(n, data) (to[2 * (n)] = (uint8_t) (data), to[2 * (n) + 1] = (uint8_t) ((data) >> 8))
	WORD(0, 0x85c0);                 // (a CD-ROM drive by packets of 12 bytes, which it takes within 50 microseconds)
	for (unsigned n = 0; n < 20; n++) {
		WORD(10 + n / 2, 0x2020);
		WORD(27 + n, model[2 * n] << 8 | model[2 * n + 1]);
	}
	for (unsigned n = 0; n < 4; n++) {
		WORD(23 + n, version[2 * n] << 8 | version[2 * n + 1]);
	}
	WORD(49, 0x0a00);
	WORD(51, 0x0200);
	WORD(53, 2);
	WORD(64, 1);
	WORD(67, 180);
	WORD(68, 180);
#undef WORD
	a->at = 0, a->size = 512, a->left = 0, a->limit = 0;
	a->isIdentity = true;
	busy(a, RUNS, now + microseconds(d, 300));
}

static void command(struct AtapiDrive* d, struct Atapi* a, uint8_t code, int64_t now) {
	bool const wasReady = a->status & READY;
	a->irq = false;
	a->isIdentity = false;
	switch (code) {
	case 0xa0:
		a->limit = (uint16_t) (a->low | a->high << 8);
		a->packetAt = 0;
		busy(a, ASKS, now + microseconds(d, 20));
		return;
	case 0xa1: fails(a, 0, 0, 0), identify(d, a, now); return;
	case 0x08: busy(a, RESETS, now + microseconds(d, 2000)); return;
	case 0x90:
		signature(a);
		a->status = (uint8_t) (DONE | (wasReady ? READY : 0));
		a->irq = true;
		return;
	case 0x20: case 0x21: case 0xec:   // (a hard disk's, by which it is told from one)
		signature(a);
		a->error = 4;
		a->status = (uint8_t) (DONE | FAILED | (wasReady ? READY : 0));
		a->irq = true;
		return;
	case 0xe5: case 0x98: a->reason = 0xff; break;
	case 0xe0: case 0xe1: case 0x94: case 0x95: case 0xef: break;
	default:
		a->error = 4;
		a->status = READY | DONE | FAILED;
		a->irq = true;
		return;
	}
	a->error = 0;
	a->status = READY | DONE;
	a->irq = true;
}

uint8_t atapiState(const struct Atapi* a) { return a->drive & OTHER_DRIVE ? 0 : a->status; }

// A part of the buffer has gone, one way or the other
static void partGone(struct AtapiDrive* d, struct Atapi* a, int64_t now) {
	if (a->isIdentity) {
		a->isIdentity = false;
		a->status = READY | DONE;
	} else if (a->at < a->size) {
		busy(a, RUNS, now + microseconds(d, 20));
	} else if (a->packet[0] == 0x55) {
		selected(a);
		busy(a, ENDS, now + microseconds(d, 100));
	} else {
		nextSector(d, a, now);
	}
}

uint16_t atapiRead(struct AtapiDrive* d, struct Atapi* a, unsigned reg, int64_t now) {
	bool const isOurs = !(a->drive & OTHER_DRIVE);
	switch (reg) {
	case ATAPI_DATA: {
		if (!isOurs || (a->status & (BUSY | DRQ)) != DRQ || !(a->reason & IS_IN)) {
			return 0xffff;
		}
		uint16_t const data = (uint16_t) (a->buffer[a->at] | (a->at + 1 < a->end ? a->buffer[a->at + 1] << 8 : 0));
		a->at = (uint16_t) (a->at + 2 < a->end ? a->at + 2 : a->end);
		if (a->at == a->end) {
			partGone(d, a, now);
		}
		return data;
	}
	case ATAPI_ERROR: return isOurs ? a->error : 0;
	case ATAPI_REASON: return isOurs ? a->reason : 0;
	case ATAPI_TAG: return isOurs ? 1 : 0;
	case ATAPI_COUNT_LOW: return isOurs ? a->low : 0;
	case ATAPI_COUNT_HIGH: return isOurs ? a->high : 0;
	case ATAPI_DRIVE: return a->drive;
	default:
		a->irq = isOurs ? false : a->irq;
		return atapiState(a);
	}
}

void atapiWrite(struct AtapiDrive* d, struct Atapi* a, unsigned reg, uint16_t data, int64_t now) {
	bool const isOurs = !(a->drive & OTHER_DRIVE);
	if (reg == ATAPI_STATUS) {
		// (A reset gets through whatever it does)
		if (isOurs && !a->isResetting && (!(a->status & (BUSY | DRQ)) || (uint8_t) data == 8)) {
			command(d, a, (uint8_t) data, now);
		}
		return;
	}
	if (reg == ATAPI_DATA) {
		if (!isOurs || (a->status & (BUSY | DRQ)) != DRQ || a->reason & IS_IN) {
			return;
		}
		if (a->reason & IS_COMMAND) {
			a->packet[a->packetAt] = (uint8_t) data, a->packet[a->packetAt + 1] = (uint8_t) (data >> 8);
			a->packetAt += 2;
			if (a->packetAt == sizeof(a->packet)) {
				a->status = (uint8_t) ((a->status & ~DRQ) | BUSY);
				if (!obey(d, a, now)) {
					busy(a, ENDS, now + microseconds(d, 300));
				}
			}
			return;
		}
		a->buffer[a->at] = (uint8_t) data;
		if (a->at + 1 < a->end) {
			a->buffer[a->at + 1] = (uint8_t) (data >> 8);
		}
		a->at = (uint16_t) (a->at + 2 < a->end ? a->at + 2 : a->end);
		if (a->at == a->end) {
			partGone(d, a, now);
		}
		return;
	}
	if (a->status & (BUSY | DRQ) && reg != ATAPI_DRIVE) {
		return;
	}
	switch (reg) {
	case ATAPI_ERROR: a->feature = (uint8_t) data; break;
	case ATAPI_REASON: a->reason = (uint8_t) data; break;
	case ATAPI_COUNT_LOW: a->low = (uint8_t) data; break;
	case ATAPI_COUNT_HIGH: a->high = (uint8_t) data; break;
	case ATAPI_DRIVE: a->drive = (uint8_t) data; break;
	default: break;
	}
}

// (The line's reset leaves the music and what was set, and stops only what it was giving)
void atapiControl(struct AtapiDrive* d, struct Atapi* a, uint8_t data, int64_t now) {
	uint8_t const changed = a->control ^ data;
	(void) d, (void) now;
	a->control = data;
	if (changed & RESET_LINE && data & RESET_LINE) {
		a->irq = false;
		a->isResetting = true;
		busy(a, HELD, INT64_MAX);
	} else if (changed & RESET_LINE && a->isResetting) {
		a->isResetting = false;
		idle(a);
		signature(a);
		a->drive = 0;
		a->status = 0;               // (or 10h, by the specification; NEC's BIOS wants this)
	}
}

void atapiHappen(struct AtapiDrive* d, struct Atapi* a, int64_t now) {
	if (a->due > now) {
		return;
	}
	enum Doing const did = a->doing;
	idle(a);
	a->status &= (uint8_t) ~BUSY;
	switch (did) {
	case ASKS:
		a->reason = IS_COMMAND;
		a->status = READY | DONE | DRQ;
		break;
	case RUNS: part(a, a->isIdentity || a->packet[0] != 0x55); break;
	case READS:
		if (!d->disc) {
			fails(a, 2, 0x3a, 0);
			ends(a);
		} else if (!fetch(d, a)) {
			ends(a);
		} else if (!a->size) {
			nextSector(d, a, now);
		} else {
			part(a, true);
		}
		break;
	case ENDS: ends(a); break;
	case RESETS:
		signature(a);
		a->audio = SILENT;
		a->status = READY | DONE;    // (it is one of the commands that make it ready)
		break;
	default: break;
	}
}

// --- Its disc and its time ---

static void holds(struct AtapiDrive* d, struct Disc* disc) {
	d->disc = disc;
	d->heard = -1;
	memset(&d->toc, 0, sizeof(d->toc));
	if (disc) {
		discToc(disc, &d->toc);
	}
}

void atapiInsert(struct AtapiDrive* d, struct Atapi* a, struct Disc* disc) {
	holds(d, disc);
	a->hasDisc = disc != NULL;
	a->attention |= ATTENTION_DISC;
	a->audio = SILENT;
	a->next = -1;
	a->play = a->playEnd = 0, a->sample = 0;
}

void atapiPower(struct AtapiDrive* d, struct Atapi* a) {
	memset(a, 0, sizeof(*a));
	idle(a);
	signature(a);
	a->hasDisc = d->disc != NULL;
	a->next = -1;
	a->audio = SILENT;
	a->attention = ATTENTION_RESET;
	a->ports[0][0] = 1, a->ports[1][0] = 2;
	a->ports[0][1] = a->ports[1][1] = 0xff;
}

void atapiLoaded(struct AtapiDrive* d, struct Atapi* a, struct Disc* disc) {
	holds(d, disc);
	if ((disc != NULL) != a->hasDisc) {
		atapiInsert(d, a, disc);
	}
	int32_t const most = total(d);
	a->size = a->size <= ATAPI_BUFFER ? a->size : ATAPI_BUFFER;
	a->end = a->end <= a->size ? a->end : a->size;
	a->at = a->at < a->end ? a->at : a->end;
	if (a->status & DRQ && !(a->reason & IS_COMMAND) && a->at == a->end) {
		a->status = READY | DONE;
	}
	a->packetAt = a->packetAt < 12 ? a->packetAt & 0xfe : 0;
	a->sample = a->sample < 588 ? a->sample : 0;
	a->play = a->play >= 0 && a->play <= most ? a->play : 0;
	a->playEnd = a->playEnd >= 0 && a->playEnd <= most ? a->playEnd : most;
	a->next = a->next >= -1 && a->next <= most ? a->next : -1;
	if (a->sector < 0 || a->sector > most || a->left < 0 || a->left > most - a->sector) {
		a->sector = a->left = 0;
	}
}
