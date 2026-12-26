/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "record.h"

#include <stdlib.h>
#include <string.h>

// A tag is its number, the length of what's in it, and that: for a tone and for bytes, when they start and how long they last,
// and for bytes how many and their kind
enum { HEADER = 24, TAG = 4, TIMES = 8, DATA = 12, VERSION_TAG = TAG + 2, BYTES_MOST = 0x8000 };
enum { T88_END = 0, T88_VERSION = 1, T88_SILENCE = 0x100, T88_BYTES, T88_SPACE, T88_MARK };
enum { KIND_600 = 0x00CC, KIND_1200 = 0x01CC };
static const char header[HEADER] = "PC-8801 Tape Image(T88)";

static uint32_t get(const uint8_t* p, int bytes) {
	uint32_t value = 0;
	while (bytes--) {
		value = value << 8 | p[bytes];
	}
	return value;
}

static void put(uint8_t* p, uint32_t value, int bytes) {
	for (; bytes--; value >>= 8) {
		*p++ = (uint8_t) value;
	}
}

// The tag at a place, and the next one's: 0 at the end or where the image is spoilt
static size_t next(const uint8_t* image, size_t size, size_t at) {
	if (at + TAG > size || get(image + at, 2) == T88_END) {
		return 0;
	}
	size_t const after = at + TAG + get(image + at + 2, 2);
	return after <= size ? after : 0;
}

// Whether a tag is one of the tape's blocks, as arqTapeOpen counts them
static bool isBlock(const uint8_t* tag) {
	uint32_t const kind = get(tag, 2), size = get(tag + 2, 2);
	return kind == T88_BYTES ? size > DATA : kind >= T88_SILENCE && kind <= T88_MARK && size >= TIMES;
}

void arqRecordClear(struct ArqTapeRecord* r) {
	memcpy(r->image, header, HEADER);
	put(r->image + HEADER, T88_VERSION, 2);
	put(r->image + HEADER + 2, 2, 2);
	put(r->image + HEADER + TAG, 0x100, 2);
	r->size = HEADER + VERSION_TAG;
	r->changes++;
}

// Sharp's header: TAPE, a name, whether it's protected, the kind (1), and four numbers: how many samples there are a second and in all,
// and where the tape stands. A byte has 8 of them, the first the highest bit
enum { SHARP = 40, SHARP_KIND = 27, SHARP_HZ = 28, SHARP_COUNT = 32 };

static bool sharp(const uint8_t* image, size_t size) {
	return size >= SHARP && !memcmp(image, "TAPE", 4) && get(image + SHARP_HZ, 4) >= 8000 && get(image + SHARP_HZ, 4) <= 48000 && (get(image + SHARP_COUNT, 4) + 7ull) / 8 == size - SHARP;
}

void arqRecordClearSamples(struct ArqTapeRecord* r, uint32_t hz) {
	memset(r->image, 0, SHARP);
	memcpy(r->image, "TAPE", 4);
	r->image[SHARP_KIND] = 1;
	put(r->image + SHARP_HZ, hz, 4);
	r->size = SHARP;
	r->changes++;
}

uint32_t arqRecordHz(const struct ArqTapeRecord* r) {
	return !memcmp(r->image, "TAPE", 4) ? get(r->image + SHARP_HZ, 4) : 0;
}

uint32_t arqRecordSamples(const struct ArqTapeRecord* r) {
	return arqRecordHz(r) ? get(r->image + SHARP_COUNT, 4) : 0;
}

uint32_t arqRecordMost(const struct ArqTapeRecord* r) {
	return arqRecordHz(r) ? (r->room - SHARP) * 8 : 0;
}

bool arqRecordSample(const struct ArqTapeRecord* r, uint32_t which) {
	return which < arqRecordSamples(r) && r->image[SHARP + which / 8] << which % 8 & 0x80;
}

void arqRecordLevel(struct ArqTapeRecord* r, uint32_t which, bool level) {
	if (which >= arqRecordMost(r)) {
		return;
	}
	if (which >= arqRecordSamples(r)) {
		uint32_t const size = SHARP + which / 8 + 1;
		memset(r->image + r->size, 0, size - r->size);
		r->size = size;
		put(r->image + SHARP_COUNT, which + 1, 4);
	}
	uint8_t* const at = &r->image[SHARP + which / 8];
	uint8_t const bit = (uint8_t) (0x80 >> which % 8);
	*at = level ? *at | bit : *at & (uint8_t) ~bit;
	r->changes++;
}

bool arqRecordOpen(struct ArqTapeRecord* r, const uint8_t* data, size_t size) {
	if (arqRecordHz(r)) {
		if (!sharp(data, size) || size > r->room) {
			return false;
		}
		memcpy(r->image, data, size);
		r->size = (uint32_t) size;
		r->changes++;
		return true;
	}
	if (size < HEADER || memcmp(data, header, HEADER)) {
		return false;
	}
	size_t end = HEADER;
	for (size_t at = HEADER; (at = next(data, size, at)) != 0;) {
		end = at;
	}
	if (end > r->room) {
		return false;
	}
	memcpy(r->image, data, end);
	r->size = (uint32_t) end;
	r->changes++;
	return true;
}

bool arqRecordGood(const struct ArqTapeRecord* r) {
	return r->size >= HEADER && r->size <= r->room && (sharp(r->image, r->size) || !memcmp(r->image, header, HEADER));
}

bool arqRecordEmpty(const struct ArqTapeRecord* r) {
	if (arqRecordHz(r)) {
		return !arqRecordSamples(r);
	}
	for (size_t at = HEADER, after; (after = next(r->image, r->size, at)) != 0; at = after) {
		if (isBlock(r->image + at)) {
			return false;
		}
	}
	return true;
}

// The last block's tag, or 0; and when it ends
static size_t last(const struct ArqTapeRecord* r, uint32_t* time) {
	size_t found = 0;
	*time = 0;
	for (size_t at = HEADER, after; (after = next(r->image, r->size, at)) != 0; at = after) {
		if (isBlock(r->image + at)) {
			found = at;
			*time = get(r->image + at + TAG, 4) + get(r->image + at + TAG + 4, 4);
		}
	}
	return found;
}

static unsigned clocksOf(const uint8_t* tag) {
	return tag[TAG + 11] & 1 ? 44 : 88;
}

static void setBytes(uint8_t* tag, uint32_t count) {
	put(tag + 2, DATA + count, 2);
	put(tag + TAG + 4, count * clocksOf(tag), 4);
	put(tag + TAG + 8, count, 2);
}

void arqRecordCut(struct ArqTapeRecord* r, uint32_t block, uint32_t byte) {
	for (size_t at = HEADER, after; (after = next(r->image, r->size, at)) != 0; at = after) {
		uint8_t* const tag = r->image + at;
		if (!isBlock(tag) || block--) {
			continue;
		}
		if (get(tag, 2) == T88_BYTES && byte) {
			uint32_t const count = get(tag + 2, 2) - DATA;
			byte = byte < count ? byte : count;
			setBytes(tag, byte);
			at += TAG + DATA + byte;
		}
		r->size = (uint32_t) at;
		r->changes++;
		return;
	}
}

// Room for a tag, which starts when the last one ends
static uint8_t* add(struct ArqTapeRecord* r, unsigned kind, uint32_t size) {
	if (r->room - r->size < TAG + size) {
		return NULL;
	}
	uint32_t time;
	last(r, &time);
	uint8_t* const tag = r->image + r->size;
	put(tag, kind, 2);
	put(tag + 2, size, 2);
	put(tag + TAG, time, 4);
	r->size += TAG + size;
	r->changes++;
	return tag;
}

void arqRecordTone(struct ArqTapeRecord* r, uint32_t clocks) {
	uint8_t* const tag = clocks ? add(r, T88_MARK, TIMES) : NULL;
	if (tag) {
		put(tag + TAG + 4, clocks, 4);
	}
}

void arqRecordByte(struct ArqTapeRecord* r, uint8_t byte, unsigned clocks) {
	uint32_t time;
	size_t const before = last(r, &time);
	uint8_t* tag = r->image + before;
	uint32_t const count = before && get(tag, 2) == T88_BYTES ? get(tag + 2, 2) - DATA : 0;
	if (count && count < BYTES_MOST && clocksOf(tag) == clocks && before + TAG + DATA + count == r->size) {
		if (r->size < r->room) {
			r->image[r->size++] = byte;
			setBytes(tag, count + 1);
			r->changes++;
		}
		return;
	}
	tag = add(r, T88_BYTES, DATA + 1);
	if (tag) {
		put(tag + TAG + 10, clocks == 44 ? KIND_1200 : KIND_600, 2);
		setBytes(tag, 1);
		tag[TAG + DATA] = byte;
	}
}

uint8_t* arqRecordFile(const struct ArqTapeRecord* r, size_t* size) {
	size_t const all = (size_t) r->size + (arqRecordHz(r) ? 0 : TAG);
	uint8_t* const file = calloc(1, all);
	if (file) {
		memcpy(file, r->image, r->size);
		*size = all;
	}
	return file;
}
