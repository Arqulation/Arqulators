/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "lha.h"

#include <string.h>

static uint32_t get(const uint8_t* p, int bytes) {
	uint32_t v = 0;
	while (bytes--) {
		v = v << 8 | p[bytes];
	}
	return v;
}

void arqLhaOpen(struct ArqLha* a, const uint8_t* data, size_t size) {
	memset(a, 0, sizeof(*a));
	a->data = data;
	a->size = size;
}

// A name from a header. An Amiga's has its comment after a zero
static size_t addName(char* out, size_t at, const uint8_t* name, size_t length) {
	for (size_t i = 0; i < length && name[i] && at < ARQ_LHA_PATH - 1; i++) {
		out[at++] = name[i] == 0xFF || name[i] == '\\' ? '/' : (char) name[i];
	}
	out[at] = 0;
	return at;
}

bool arqLhaNext(struct ArqLha* a) {
	if (a->size - a->at < 22 || !a->data[a->at]) {
		return false;
	}
	const uint8_t* const h = a->data + a->at;
	size_t const left = a->size - a->at;
	unsigned const level = h[20];
	if (level > 2 || h[2] != '-' || h[6] != '-') {
		return false;
	}
	size_t const base = level == 2 ? 26 : h[0] + 2u;
	if (left < base || (level < 2 && base < 24u + h[21])) {
		return false;
	}
	uint32_t packed = get(h + 7, 4);
	uint8_t name[ARQ_LHA_PATH], folder[ARQ_LHA_PATH];
	size_t names = 0, folders = 0;
	if (level < 2) {
		uint8_t sum = 0;
		for (size_t i = 2; i < base; i++) {
			sum = (uint8_t) (sum + h[i]);
		}
		if (sum != h[1]) {
			return false;
		}
		names = h[21];
		memcpy(name, h + 22, names);
		a->crc = (uint16_t) get(h + 22 + names, 2);
	} else {
		a->crc = (uint16_t) get(h + 21, 2);
	}
	// Those after it, each with the next one's size at its end
	size_t end = base;
	if (level) {
		if (level == 1 && base < 27u + h[21]) {
			return false;
		}
		size_t next = get(h + base - 2, 2);
		while (next) {
			if (next < 3 || next > left - end) {
				return false;
			}
			const uint8_t* const e = h + end;
			size_t const length = next - 3 < ARQ_LHA_PATH ? next - 3 : ARQ_LHA_PATH;
			if (e[0] == 1) {
				memcpy(name, e + 1, names = length);
			} else if (e[0] == 2) {
				memcpy(folder, e + 1, folders = length);
			}
			end += next;
			next = get(h + end - 2, 2);
		}
		if (level == 1) {
			if (packed < end - base) {
				return false;
			}
			packed -= (uint32_t) (end - base);
		} else {
			end = get(h, 2) > end ? get(h, 2) : end;   // (there may be a byte more, so that it isn't a multiple of 256)
		}
	}
	if (end > left || packed > left - end) {
		return false;
	}
	size_t length = addName(a->path, 0, folder, folders);
	if (length && a->path[length - 1] != '/' && length < ARQ_LHA_PATH - 1) {
		a->path[length++] = '/';
	}
	length = addName(a->path, length, name, names);
	memcpy(a->method, h + 2, 5);
	a->method[5] = 0;
	a->folder = !strcmp(a->method, "-lhd-");
	while (a->folder && length && a->path[length - 1] == '/') {
		a->path[--length] = 0;
	}
	a->packed = h + end;
	a->packedSize = packed;
	a->unpackedSize = get(h + 11, 4);
	a->at += end + packed;
	return true;
}

// --- Unpacking: blocks of Huffman codes, whose lengths come first, for bytes and for copies of what came before

enum { SYMBOLS = 510, LONGEST = 16 };

struct Bits { const uint8_t* at; const uint8_t* end; uint32_t held; int count; unsigned past; };

static unsigned peek(struct Bits* b, int n) {
	while (b->count < n) {
		b->held = b->held << 8 | (b->at < b->end ? *b->at : 0);
		b->past += b->at >= b->end;
		b->at += b->at < b->end;
		b->count += 8;
	}
	return b->held >> (b->count - n) & ((1u << n) - 1);
}
static unsigned take(struct Bits* b, int n) {
	unsigned const v = n ? peek(b, n) : 0;
	b->count -= n;
	return v;
}

// Codes in order of their lengths, as they're given out: how many there are of each length and their symbols
struct Codes { uint16_t count[LONGEST + 1], symbol[SYMBOLS]; int only; };

static bool codesMake(struct Codes* c, const uint8_t* lengths, int n) {
	uint16_t at[LONGEST + 2] = { 0 };
	memset(c->count, 0, sizeof(c->count));
	c->only = -1;
	uint32_t sum = 0;
	for (int i = 0; i < n; i++) {
		c->count[lengths[i]]++;
	}
	c->count[0] = 0;
	for (int i = 1; i <= LONGEST; i++) {
		at[i + 1] = (uint16_t) (at[i] + c->count[i]);
		sum += (uint32_t) c->count[i] << (LONGEST - i);
	}
	for (int i = 0; i < n; i++) {
		if (lengths[i]) {
			c->symbol[at[lengths[i]]++] = (uint16_t) i;
		}
	}
	return sum == 1u << LONGEST;
}

static int codeTake(struct Bits* b, const struct Codes* c) {
	if (c->only >= 0) {
		return c->only;
	}
	unsigned const v = peek(b, LONGEST);
	unsigned first = 0, index = 0;
	for (int i = 1; i <= LONGEST; i++) {
		unsigned const code = v >> (LONGEST - i);
		if (code - first < c->count[i]) {
			b->count -= i;
			return c->symbol[index + code - first];
		}
		index += c->count[i];
		first = (first + c->count[i]) << 1;
	}
	return -1;
}

// The lengths of a small set of codes. After the third of those for other codes' lengths, a few may be left out
static bool smallCodes(struct Bits* b, struct Codes* c, int most, int bits, bool gap) {
	uint8_t lengths[32] = { 0 };
	int const n = (int) take(b, bits);
	if (!n) {
		memset(c, 0, sizeof(*c));
		c->only = (int) take(b, bits);
		return c->only < most;
	}
	if (n > most) {
		return false;
	}
	for (int i = 0; i < n; ) {
		unsigned length = take(b, 3);
		while (length >= 7 && take(b, 1)) {
			if (++length > LONGEST) {
				return false;
			}
		}
		lengths[i++] = (uint8_t) length;
		if (gap && i == 3) {
			i += (int) take(b, 2);
		}
	}
	return codesMake(c, lengths, most);
}

static bool byteCodes(struct Bits* b, struct Codes* c, const struct Codes* small) {
	uint8_t lengths[SYMBOLS] = { 0 };
	int const n = (int) take(b, 9);
	if (!n) {
		memset(c, 0, sizeof(*c));
		c->only = (int) take(b, 9);
		return c->only < SYMBOLS;
	}
	if (n > SYMBOLS) {
		return false;
	}
	for (int i = 0; i < n; ) {
		int const v = codeTake(b, small);
		if (v < 0) {
			return false;
		}
		if (v > 2) {
			lengths[i++] = (uint8_t) (v - 2);
		} else {
			i += v == 0 ? 1 : v == 1 ? (int) take(b, 4) + 3 : (int) take(b, 9) + 20;
		}
	}
	return codesMake(c, lengths, SYMBOLS);
}

static bool unpack(const struct ArqLha* a, uint8_t* out, int window) {
	int const places = window == 12 || window == 13 ? 14 : window + 1, placeBits = places > 15 ? 5 : 4;
	struct Bits b = { a->packed, a->packed + a->packedSize, 0, 0, 0 };
	struct Codes small, bytes, distances;
	unsigned block = 0;
	uint32_t at = 0;
	while (at < a->unpackedSize) {
		if (!block) {
			block = take(&b, 16);
			if (!block || !smallCodes(&b, &small, 19, 5, true) || !byteCodes(&b, &bytes, &small) || !smallCodes(&b, &distances, places, placeBits, false)) {
				return false;
			}
		}
		block--;
		int const v = codeTake(&b, &bytes);
		if (v < 0 || b.past > 4) {
			return false;
		}
		if (v < 256) {
			out[at++] = (uint8_t) v;
			continue;
		}
		int const p = codeTake(&b, &distances);
		if (p < 0) {
			return false;
		}
		uint32_t const back = (p > 1 ? (1u << (p - 1)) + take(&b, p - 1) : (uint32_t) p) + 1;
		for (int i = v - 256 + 3; i && at < a->unpackedSize; i--, at++) {
			out[at] = back <= at ? out[at - back] : ' ';   // (before the start there are spaces)
		}
	}
	return true;
}

bool arqLhaUnpack(const struct ArqLha* a, uint8_t* out) {
	static const struct { char method[6]; int window; } methods[] = { { "-lh4-", 12 }, { "-lh5-", 13 }, { "-lh6-", 15 }, { "-lh7-", 16 } };
	if (!strcmp(a->method, "-lh0-") || !strcmp(a->method, "-lz4-")) {
		if (a->packedSize != a->unpackedSize) {
			return false;
		}
		memcpy(out, a->packed, a->unpackedSize);
	} else {
		int window = 0;
		for (int i = 0; i < 4; i++) {
			window = strcmp(a->method, methods[i].method) ? window : methods[i].window;
		}
		if (!window || !unpack(a, out, window)) {
			return false;
		}
	}
	uint16_t crc = 0;
	for (uint32_t i = 0; i < a->unpackedSize; i++) {
		crc ^= out[i];
		for (int k = 0; k < 8; k++) {
			crc = (uint16_t) (crc >> 1 ^ (crc & 1 ? 0xA001 : 0));
		}
	}
	return crc == a->crc;
}
