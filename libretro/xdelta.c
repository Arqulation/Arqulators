/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "xdelta.h"

#include "../deps/7zip/Lzma2Dec.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum {
	// The header's flags, a window's, and the compressors.
	HEADER_COMPRESSOR = 1, HEADER_CODE_TABLE = 2, HEADER_APPLICATION = 4,
	WINDOW_SOURCE = 1, WINDOW_TARGET = 2, WINDOW_ADLER32 = 4,
	COMPRESSOR_NONE = 0, COMPRESSOR_DJW = 1, COMPRESSOR_LZMA = 2,
	// A window's sections, in the order they're stored.
	SECTION_DATA = 0, SECTION_INSTRUCTIONS, SECTION_ADDRESSES, SECTIONS,
	// The address modes of the default code table: from the start, back from here, 4 near and 3 same.
	NEAR = 4, SAME = 3, MODE_NEAR = 2, MODE_SAME = MODE_NEAR + NEAR, MODES = MODE_SAME + SAME,
	// Limits against damaged patches: a section once decompressed, and LZMA's dictionary (xz -9's).
	SECTION_MOST = 128 << 20, DICTIONARY_MOST = 64 << 20,
};

// Bytes being read.
struct Bytes {
	const uint8_t* at;
	const uint8_t* end;
};

static size_t left(const struct Bytes* b) {
	return (size_t) (b->end - b->at);
}

static bool byte(struct Bytes* b, unsigned* value) {
	if (b->at == b->end) {
		return false;
	}
	*value = *b->at++;
	return true;
}

// The next length bytes, as Bytes of their own.
static bool take(struct Bytes* b, uint64_t length, struct Bytes* part) {
	if (length > left(b)) {
		return false;
	}
	*part = (struct Bytes) { b->at, b->at + length };
	b->at += length;
	return true;
}

// VCDIFF's numbers: seven bits a byte, the highest first, every byte but the last with its top bit set.
static bool number(struct Bytes* b, uint64_t* value) {
	uint64_t total = 0;
	for (int i = 0; i < 9; ++i) {
		unsigned next;
		if (!byte(b, &next)) {
			return false;
		}
		total = total << 7 | (next & 0x7F);
		if (!(next & 0x80)) {
			*value = total;
			return true;
		}
	}
	return false;
}

/* LZMA: each kind of section is one .xz stream for the whole patch, flushed at the end of each window's
 * section and never ended, so its decoder is kept from window to window. */

struct Lzma {
	CLzma2Dec decoder;
	bool started;
};

static void* lzmaAlloc(ISzAllocPtr p, size_t size) {
	(void) p;
	return size ? malloc(size) : NULL;
}

static void lzmaFree(ISzAllocPtr p, void* address) {
	(void) p;
	free(address);
}

static const ISzAlloc lzmaMemory = { lzmaAlloc, lzmaFree };

// The .xz stream's header and its block's, which must have LZMA2 alone.
static bool lzmaStart(struct Lzma* l, struct Bytes* in) {
	static const uint8_t magic[7] = { 0xFD, '7', 'z', 'X', 'Z', 0, 0 };
	struct Bytes header, block;
	if (!take(in, 12, &header) || memcmp(header.at, magic, sizeof(magic)) || in->at == in->end || !*in->at ||
	    !take(in, (*in->at + 1) * 4, &block)) {
		return false;
	}
	unsigned flags, dictionary;
	uint64_t skipped, filter, properties;
	++block.at;  // (its size)
	if (!byte(&block, &flags) || (flags & 0x3F) || ((flags & 0x40) && !number(&block, &skipped)) ||
	    ((flags & 0x80) && !number(&block, &skipped)) || !number(&block, &filter) || filter != 0x21 ||
	    !number(&block, &properties) || properties != 1 || !byte(&block, &dictionary) || dictionary > 40 ||
	    (uint64_t) (2 | (dictionary & 1)) << (dictionary / 2 + 11) > DICTIONARY_MOST) {
		return false;
	}
	Lzma2Dec_Construct(&l->decoder);
	if (Lzma2Dec_Allocate(&l->decoder, (Byte) dictionary, &lzmaMemory) != SZ_OK) {
		return false;
	}
	Lzma2Dec_Init(&l->decoder);
	l->started = true;
	return true;
}

static bool lzmaDecode(struct Lzma* l, struct Bytes* in, uint8_t* out, size_t size) {
	if (!l->started && !lzmaStart(l, in)) {
		return false;
	}
	SizeT made = size, read = left(in);
	ELzmaStatus status;
	if (Lzma2Dec_DecodeToBuf(&l->decoder, out, &made, in->at, &read, LZMA_FINISH_ANY, &status) != SZ_OK) {
		return false;
	}
	in->at += read;
	return made == size;
}

/* DJW: Huffman codes, up to 8 sets of them with one picked for every few bytes, their lengths and the
 * picks themselves Huffman coded after moving to front and counting repeats. */

enum { DJW_SETS = 8, DJW_LENGTH = 20, DJW_LENGTH_SYMBOLS = DJW_LENGTH + 2 };

// Bits, the lowest of each byte first.
struct Bits {
	struct Bytes* in;
	unsigned current;
	int count;
};

static bool bit(struct Bits* b, unsigned* value) {
	if (!b->count) {
		if (!byte(b->in, &b->current)) {
			return false;
		}
		b->count = 8;
	}
	*value = b->current & 1;
	b->current >>= 1;
	--b->count;
	return true;
}

// A number of bits, its highest first.
static bool bits(struct Bits* b, int count, unsigned* value) {
	unsigned total = 0, next;
	while (count--) {
		if (!bit(b, &next)) {
			return false;
		}
		total = total << 1 | next;
	}
	*value = total;
	return true;
}

// Canonical Huffman codes: how many there are of each length, and their symbols in order.
struct Codes {
	uint16_t count[DJW_LENGTH + 1];
	uint8_t symbols[256];
};

static void codesFrom(struct Codes* c, const uint8_t* lengths, int symbols) {
	memset(c, 0, sizeof(*c));
	int made = 0;
	for (int length = 1; length <= DJW_LENGTH; ++length) {
		for (int i = 0; i < symbols; ++i) {
			if (lengths[i] == length) {
				c->symbols[made++] = (uint8_t) i;
				++c->count[length];
			}
		}
	}
}

static bool symbol(struct Bits* b, const struct Codes* c, unsigned* value) {
	unsigned code = 0, first = 0, before = 0, next;
	for (int length = 1; length <= DJW_LENGTH; ++length) {
		if (!bit(b, &next)) {
			return false;
		}
		code = code << 1 | next;
		if (code >= first && code - first < c->count[length]) {
			*value = c->symbols[before + (code - first)];
			return true;
		}
		before += c->count[length];
		first = (first + c->count[length]) << 1;
	}
	return false;
}

// Values moved to front: symbols 0 and 1 repeat the front one, as digits of how often, and the rest
// bring another to it. With skip, a value that was 0 skip values ago is 0 again and isn't stored.
static bool movedToFront(struct Bits* b, const struct Codes* c, uint8_t* front, int fronts, uint8_t* values, size_t count, size_t skip) {
	size_t repeat = 0;
	int digit = 0, move = 0;
	for (size_t i = 0; i < count;) {
		if (skip && i >= skip && !values[i - skip]) {
			values[i++] = 0;
		} else if (repeat) {
			values[i++] = front[0];
			--repeat;
		} else if (move) {
			uint8_t const value = front[move];
			memmove(front + 1, front, (size_t) move);
			front[0] = values[i++] = value;
			move = 0;
		} else {
			unsigned next;
			if (!symbol(b, c, &next) || next > (unsigned) fronts) {
				return false;
			}
			if (next < 2) {
				if (digit > 28) {
					return false;
				}
				repeat = (size_t) (next + 1) << digit++;
			} else {
				move = (int) next - 1;
				digit = 0;
			}
		}
	}
	return !repeat;
}

static bool djwDecode(struct Bytes* in, uint8_t* out, size_t size) {
	struct Bits b = { in, 0, 0 };
	unsigned sets, each = 0, value;
	if (!bits(&b, 3, &sets) || (++sets > 1 && !bits(&b, 5, &each))) {
		return false;
	}
	size_t const run = sets > 1 ? (each + 1) * 5 : size;

	// The code lengths' own codes, then the lengths.
	uint8_t lengths[DJW_SETS * 256] = { 0 };
	unsigned extra;
	if (!bits(&b, 4, &extra)) {
		return false;
	}
	for (unsigned i = 0; i < 7 + extra; ++i) {
		if (!bits(&b, 4, &value)) {
			return false;
		}
		lengths[i] = (uint8_t) value;
	}
	struct Codes codes;
	codesFrom(&codes, lengths, DJW_LENGTH_SYMBOLS);
	uint8_t front[DJW_LENGTH + 1] = { 0, 4, 5, 6, 7, 8, 9, 10, 3, 11, 2, 12, 13, 1, 14, 15, 16, 17, 18, 19, 20 };
	if (!movedToFront(&b, &codes, front, DJW_LENGTH + 1, lengths, sets * 256, 256)) {
		return false;
	}
	struct Codes set[DJW_SETS];
	for (unsigned i = 0; i < sets; ++i) {
		codesFrom(&set[i], lengths + i * 256, 256);
	}

	// Which set each run of bytes uses.
	size_t const runs = size ? (size - 1) / run + 1 : 0;
	uint8_t* picks = NULL;
	if (sets > 1) {
		uint8_t order[DJW_SETS];
		for (unsigned i = 0; i < sets + 1; ++i) {
			if (!bits(&b, 3, &value)) {
				return false;
			}
			lengths[i] = (uint8_t) value;
		}
		for (unsigned i = 0; i < sets; ++i) {
			order[i] = (uint8_t) i;
		}
		codesFrom(&codes, lengths, (int) sets + 1);
		picks = malloc(runs ? runs : 1);
		if (!picks || !movedToFront(&b, &codes, order, (int) sets, picks, runs, 0)) {
			free(picks);
			return false;
		}
	}
	bool ok = true;
	for (size_t r = 0, made = 0; r < runs && ok; ++r) {
		const struct Codes* const c = &set[picks ? picks[r] : 0];
		for (size_t end = size - made > run ? made + run : size; made < end && ok; ++made) {
			ok = symbol(&b, c, &value);
			out[made] = (uint8_t) value;
		}
	}
	free(picks);
	return ok;
}

/* Windows. */

struct Window {
	unsigned flags;
	unsigned compressed;  // (a bit for each section)
	uint64_t copySize, copyAt;  // the part of the source, or of what's made, it copies from
	uint64_t size;
	uint32_t adler;
	struct Bytes sections[SECTIONS];
};

static bool window(struct Bytes* in, struct Window* w) {
	uint64_t length, sizes[SECTIONS];
	struct Bytes body;
	w->copySize = w->copyAt = 0;
	if (!byte(in, &w->flags) || w->flags > 7 || (w->flags & 3) == 3 ||
	    ((w->flags & 3) && (!number(in, &w->copySize) || !number(in, &w->copyAt))) || !number(in, &length) ||
	    !take(in, length, &body) || !number(&body, &w->size) || !byte(&body, &w->compressed) || w->compressed > 7) {
		return false;
	}
	for (int i = 0; i < SECTIONS; ++i) {
		if (!number(&body, &sizes[i])) {
			return false;
		}
	}
	if (w->flags & WINDOW_ADLER32) {
		struct Bytes sum;
		if (!take(&body, 4, &sum)) {
			return false;
		}
		w->adler = (uint32_t) sum.at[0] << 24 | sum.at[1] << 16 | sum.at[2] << 8 | sum.at[3];
	}
	for (int i = 0; i < SECTIONS; ++i) {
		if (!take(&body, sizes[i], &w->sections[i])) {
			return false;
		}
	}
	return body.at == body.end;
}

// An instruction byte's first and second instructions, of the default code table.
enum { NOTHING, ADD, RUN, COPY };

struct Instruction {
	uint8_t kind, size, mode;  // (a size of 0 is stored after it)
};

static void instructions(unsigned code, struct Instruction two[2]) {
	two[1] = (struct Instruction) { NOTHING, 0, 0 };
	if (code == 0) {
		two[0] = (struct Instruction) { RUN, 0, 0 };
	} else if (code < 19) {
		two[0] = (struct Instruction) { ADD, (uint8_t) (code - 1), 0 };
	} else if (code < 163) {
		unsigned const size = (code - 19) % 16;
		two[0] = (struct Instruction) { COPY, (uint8_t) (size ? size + 3 : 0), (uint8_t) ((code - 19) / 16) };
	} else if (code < 235) {
		unsigned const i = code - 163;
		two[0] = (struct Instruction) { ADD, (uint8_t) (i / 3 % 4 + 1), 0 };
		two[1] = (struct Instruction) { COPY, (uint8_t) (i % 3 + 4), (uint8_t) (i / 12) };
	} else if (code < 247) {
		unsigned const i = code - 235;
		two[0] = (struct Instruction) { ADD, (uint8_t) (i % 4 + 1), 0 };
		two[1] = (struct Instruction) { COPY, 4, (uint8_t) (MODE_SAME + i / 4) };
	} else {
		two[0] = (struct Instruction) { COPY, 4, (uint8_t) (code - 247) };
		two[1] = (struct Instruction) { ADD, 1, 0 };
	}
}

// The addresses last copied from.
struct Addresses {
	uint64_t near[NEAR];
	uint64_t same[SAME * 256];
	int next;
};

static bool address(struct Addresses* a, struct Bytes* in, unsigned mode, uint64_t here, uint64_t* value) {
	uint64_t at;
	if (mode >= MODE_SAME) {
		unsigned low;
		if (!byte(in, &low)) {
			return false;
		}
		at = a->same[(mode - MODE_SAME) * 256 + low];
	} else {
		if (!number(in, &at)) {
			return false;
		}
		at = mode == 1 ? here - at : mode ? a->near[mode - MODE_NEAR] + at : at;
	}
	if (at >= here) {
		return false;
	}
	a->near[a->next] = at;
	a->next = (a->next + 1) % NEAR;
	a->same[at % (SAME * 256)] = at;
	*value = at;
	return true;
}

// Makes a window's bytes at out, from its sections and the bytes it copies from.
static bool makeWindow(const struct Window* w, struct Bytes* s, const uint8_t* copyFrom, uint8_t* out) {
	struct Addresses addresses;
	memset(&addresses, 0, sizeof(addresses));
	size_t const size = (size_t) w->size, copySize = (size_t) w->copySize;
	size_t made = 0;
	while (s[SECTION_INSTRUCTIONS].at < s[SECTION_INSTRUCTIONS].end) {
		struct Instruction two[2];
		instructions(*s[SECTION_INSTRUCTIONS].at++, two);
		for (int i = 0; i < 2 && two[i].kind != NOTHING; ++i) {
			uint64_t length = two[i].size;
			if ((!length && !number(&s[SECTION_INSTRUCTIONS], &length)) || length > size - made) {
				return false;
			}
			if (two[i].kind == ADD) {
				struct Bytes added;
				if (!take(&s[SECTION_DATA], length, &added)) {
					return false;
				}
				memcpy(out + made, added.at, (size_t) length);
			} else if (two[i].kind == RUN) {
				unsigned value;
				if (!byte(&s[SECTION_DATA], &value)) {
					return false;
				}
				memset(out + made, (int) value, (size_t) length);
			} else {
				// Addresses count the bytes copied from, then the window's own.
				uint64_t at;
				if (!address(&addresses, &s[SECTION_ADDRESSES], two[i].mode, copySize + made, &at)) {
					return false;
				}
				size_t from = (size_t) at, copied = 0;
				if (from < copySize) {
					copied = copySize - from < length ? copySize - from : (size_t) length;
					memcpy(out + made, copyFrom + from, copied);
					from = copySize;
				}
				from -= copySize;
				if (from + (length - copied) <= made) {
					memcpy(out + made + copied, out + from, (size_t) length - copied);
				} else {
					// A byte at a time: the copy reads what it has just made.
					for (; copied < length; ++copied) {
						out[made + copied] = out[from++];
					}
				}
			}
			made += (size_t) length;
		}
	}
	return made == size && s[SECTION_DATA].at == s[SECTION_DATA].end && s[SECTION_ADDRESSES].at == s[SECTION_ADDRESSES].end;
}

bool xdeltaApply(const uint8_t* patch, size_t patchSize, const uint8_t* source, size_t sourceSize, size_t most, uint8_t** out,
	size_t* outSize) {
	static const uint8_t magic[4] = { 0xD6, 0xC3, 0xC4, 0 };
	struct Bytes in = { patch, patch + patchSize }, part;
	unsigned flags, compressor = COMPRESSOR_NONE;
	uint64_t length;
	if (!take(&in, 4, &part) || memcmp(part.at, magic, 4) || !byte(&in, &flags) || flags > 7 || (flags & HEADER_CODE_TABLE) ||
	    ((flags & HEADER_COMPRESSOR) && (!byte(&in, &compressor) || (compressor != COMPRESSOR_DJW && compressor != COMPRESSOR_LZMA))) ||
	    ((flags & HEADER_APPLICATION) && (!number(&in, &length) || !take(&in, length, &part)))) {
		return false;
	}

	// The patched size, first: it's only told a window at a time.
	struct Window w;
	size_t total = 0;
	for (struct Bytes ahead = in; ahead.at < ahead.end;) {
		if (!window(&ahead, &w) || w.size > most - total) {
			return false;
		}
		total += (size_t) w.size;
	}
	uint8_t* const made = malloc(total ? total : 1);
	if (!made) {
		return false;
	}

	struct Lzma lzma[SECTIONS] = { 0 };
	size_t at = 0;
	bool ok = true;
	while (ok && in.at < in.end) {
		ok = window(&in, &w);
		const uint8_t* const copyFrom = w.flags & WINDOW_TARGET ? made : source;
		size_t const copyMost = w.flags & WINDOW_TARGET ? at : sourceSize;
		ok = ok && w.copySize <= copyMost && w.copyAt <= copyMost - w.copySize && (!w.compressed || compressor);
		uint8_t* unpacked[SECTIONS] = { NULL };
		for (int i = 0; i < SECTIONS && ok; ++i) {
			struct Bytes* const s = &w.sections[i];
			if (!(w.compressed >> i & 1)) {
				continue;
			}
			ok = number(s, &length) && length && length <= SECTION_MOST && (unpacked[i] = malloc((size_t) length)) &&
				(compressor == COMPRESSOR_LZMA ? lzmaDecode(&lzma[i], s, unpacked[i], (size_t) length)
				                               : djwDecode(s, unpacked[i], (size_t) length)) && s->at == s->end;
			*s = (struct Bytes) { unpacked[i], unpacked[i] + (ok ? length : 0) };
		}
		ok = ok && makeWindow(&w, w.sections, copyFrom + (ok ? w.copyAt : 0), made + at) &&
			(!(w.flags & WINDOW_ADLER32) || w.adler == (uint32_t) adler32(1, made + at, (uInt) w.size));
		for (int i = 0; i < SECTIONS; ++i) {
			free(unpacked[i]);
		}
		at += ok ? (size_t) w.size : 0;
	}
	for (int i = 0; i < SECTIONS; ++i) {
		if (lzma[i].started) {
			Lzma2Dec_Free(&lzma[i].decoder, &lzmaMemory);
		}
	}
	if (!ok) {
		free(made);
		return false;
	}
	*out = made;
	*outSize = total;
	return true;
}
