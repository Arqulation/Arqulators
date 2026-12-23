/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "tape.h"

#include <stdlib.h>
#include <string.h>

// The Spectrum ROM's own timings, which .tap files and .tzx's standard blocks (0x10) have.
enum { PILOT = 2168, SYNC_1 = 667, SYNC_2 = 735, ZERO = 855, ONE = 1710, HEADER_PULSES = 8063, DATA_PULSES = 3223 };
enum { CLOCKS_PER_MS = ARQ_TAPE_HZ / 1000 };
// A .tap file doesn't say how long the gaps are; the ROM's SAVE leaves about a second.
enum { TAP_PAUSE = 1000 };
// The MSX's, at 1200 baud: half waves of 1200 Hz and 2400, and its header tones before a file and before what's in it
enum { MSX_ZERO = 1458, MSX_ONE = 729, MSX_LONG = 32000, MSX_SHORT = 8000, MSX_PAUSE = 1000 };
static const uint8_t casMark[8] = {0x1F, 0xA6, 0xDE, 0xBA, 0xCC, 0x13, 0x7D, 0x74};
enum { STAGE_START, STAGE_PILOT, STAGE_SYNC_1, STAGE_SYNC_2, STAGE_BITS, STAGE_EDGE, STAGE_PAUSE };

static uint32_t le(const uint8_t* p, unsigned bytes) {
	uint32_t v = 0;
	for (unsigned i = 0; i < bytes; i++) {
		v |= (uint32_t) p[i] << (8 * i);
	}
	return v;
}

static struct ArqTapeBlock* add(struct ArqTape* t, uint32_t* room, unsigned kind, unsigned id) {
	if (t->count == *room) {
		uint32_t const more = *room ? *room * 2 : 32;
		struct ArqTapeBlock* const blocks = realloc(t->blocks, more * sizeof(*blocks));
		if (!blocks) {
			return NULL;
		}
		t->blocks = blocks;
		*room = more;
	}
	struct ArqTapeBlock* const b = &t->blocks[t->count++];
	memset(b, 0, sizeof(*b));
	b->kind = (uint8_t) kind;
	b->id = (uint8_t) id;
	b->lastBits = 8;
	return b;
}

static void standard(const struct ArqTape* t, struct ArqTapeBlock* b, size_t at, size_t size, uint32_t pause) {
	b->pilot = PILOT, b->sync[0] = SYNC_1, b->sync[1] = SYNC_2, b->zero = ZERO, b->one = ONE;
	b->at = (uint32_t) at;
	b->size = (uint32_t) size;
	b->pilotPulses = size && t->file[at] < 0x80 ? HEADER_PULSES : DATA_PULSES;
	b->pause = pause;
}

// A .tap: blocks of bytes, each after its length. A last block cut short by the file's end is kept, as far as
// it goes; the file is one if its first block is whole.
static bool readTap(struct ArqTape* t) {
	uint32_t room = 0;
	size_t at = 0;
	while (at + 2 <= t->size) {
		size_t size = le(t->file + at, 2);
		at += 2;
		if (size > t->size - at) {
			if (!t->count) {
				return false;
			}
			size = t->size - at;
		}
		if (size) {
			struct ArqTapeBlock* const b = add(t, &room, ARQ_TAPE_DATA, 0x10);
			if (!b) {
				return false;
			}
			standard(t, b, at, size, TAP_PAUSE);
		}
		at += size;
	}
	return t->count != 0;
}

// A .tzx's blocks, read until the first that doesn't fit in the file.
static bool readTzx(struct ArqTape* t) {
	uint32_t room = 0;
	size_t at = 10;
	while (at < t->size) {
		unsigned const id = t->file[at++];
		const uint8_t* const p = t->file + at;
		size_t const left = t->size - at;
		// Each block's fixed part, and then how long it is with what follows
		static const struct {
			uint8_t id, fixed;
		} sizes[] = {
			{ 0x10, 4 }, { 0x11, 18 }, { 0x12, 4 }, { 0x13, 1 }, { 0x14, 10 }, { 0x15, 8 }, { 0x20, 2 }, { 0x21, 1 },
			{ 0x22, 0 }, { 0x23, 2 }, { 0x24, 2 }, { 0x25, 0 }, { 0x26, 2 }, { 0x27, 0 }, { 0x28, 2 }, { 0x30, 1 },
			{ 0x31, 2 }, { 0x32, 2 }, { 0x33, 1 }, { 0x34, 8 }, { 0x35, 20 }, { 0x40, 4 }, { 0x5A, 9 },
		};
		size_t fixed = 4;
		for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
			fixed = sizes[i].id == id ? sizes[i].fixed : fixed;
		}
		if (left < fixed) {
			break;
		}
		size_t whole = fixed;
		switch (id) {
		case 0x10: whole += le(p + 2, 2); break;
		case 0x11: whole += le(p + 15, 3); break;
		case 0x13: whole += 2u * p[0]; break;
		case 0x14: whole += le(p + 7, 3); break;
		case 0x15: whole += le(p + 5, 3); break;
		case 0x21: case 0x30: whole += p[0]; break;
		case 0x26: whole += 2 * (size_t) le(p, 2); break;
		case 0x28: case 0x32: whole += le(p, 2); break;
		case 0x31: whole += p[1]; break;
		case 0x33: whole += 3u * p[0]; break;
		case 0x35: whole += le(p + 16, 4); break;
		case 0x40: whole += le(p + 1, 3); break;
		case 0x12: case 0x20: case 0x22: case 0x23: case 0x24: case 0x25: case 0x27: case 0x34: case 0x5A: break;
		default: whole += le(p, 4); break;  // the specification's rule for blocks to come: their length first
		}
		// A data block cut short by the file's end plays as far as it goes
		bool const cut = whole > left;
		size_t const bytes = (cut ? left : whole) - fixed;
		struct ArqTapeBlock* b = add(t, &room, ARQ_TAPE_NOTE, id);
		if (!b) {
			return false;
		}
		switch (id) {
		case 0x10:
			b->kind = ARQ_TAPE_DATA;
			standard(t, b, at + fixed, bytes, le(p, 2));
			break;
		case 0x11:
			b->kind = ARQ_TAPE_DATA;
			b->pilot = (uint16_t) le(p, 2), b->sync[0] = (uint16_t) le(p + 2, 2), b->sync[1] = (uint16_t) le(p + 4, 2);
			b->zero = (uint16_t) le(p + 6, 2), b->one = (uint16_t) le(p + 8, 2);
			b->pilotPulses = le(p + 10, 2);
			b->lastBits = p[12];
			b->pause = le(p + 13, 2);
			b->at = (uint32_t) (at + fixed), b->size = (uint32_t) bytes;
			break;
		case 0x12:
			b->kind = ARQ_TAPE_DATA;
			b->pilot = (uint16_t) le(p, 2);
			b->pilotPulses = le(p + 2, 2);
			break;
		case 0x13:
			b->kind = ARQ_TAPE_PULSES;
			b->at = (uint32_t) (at + fixed), b->size = (uint32_t) bytes / 2;
			break;
		case 0x14:
			b->kind = ARQ_TAPE_DATA;
			b->zero = (uint16_t) le(p, 2), b->one = (uint16_t) le(p + 2, 2);
			b->lastBits = p[4];
			b->pause = le(p + 5, 2);
			b->at = (uint32_t) (at + fixed), b->size = (uint32_t) bytes;
			break;
		case 0x15:
			b->kind = ARQ_TAPE_DIRECT;
			b->zero = (uint16_t) le(p, 2);
			b->pause = le(p + 2, 2);
			b->lastBits = p[4];
			b->at = (uint32_t) (at + fixed), b->size = (uint32_t) bytes;
			break;
		case 0x18: case 0x19: case 0x26: case 0x27: b->kind = ARQ_TAPE_UNKNOWN; break;
		case 0x20:
			b->kind = ARQ_TAPE_PAUSE;
			b->pause = le(p, 2);
			break;
		case 0x23:
			b->kind = ARQ_TAPE_JUMP;
			b->number = (int32_t) t->count - 1 + (int16_t) le(p, 2);
			break;
		case 0x24:
			b->kind = ARQ_TAPE_LOOP;
			b->number = (int32_t) le(p, 2);
			break;
		case 0x25: b->kind = ARQ_TAPE_LOOP_END; break;
		case 0x2A: b->kind = ARQ_TAPE_STOP_48K; break;
		case 0x2B:
			b->kind = ARQ_TAPE_LEVEL;
			b->number = left > 4 && p[4];
			break;
		default: break;
		}
		if (b->lastBits < 1 || b->lastBits > 8) {
			b->lastBits = 8;
		}
		if (cut) {
			break;
		}
		at += whole;
	}
	return arqTapePlays(t, 0) < t->count;
}

// A .cas: bytes, with a mark in place of each header tone. The mark is said to come every 8 bytes only, but isn't
// always there.
static bool readCas(struct ArqTape* t) {
	uint32_t room = 0;
	size_t at = sizeof(casMark);
	while (at <= t->size) {
		size_t end = at;
		while (end < t->size && (t->size - end < sizeof(casMark) || memcmp(t->file + end, casMark, sizeof(casMark)))) {
			end++;
		}
		if (end > at) {
			struct ArqTapeBlock* const b = add(t, &room, ARQ_TAPE_FRAMED, 0);
			if (!b) {
				return false;
			}
			// A file's own header is its kind ten times over and its name
			const uint8_t* const p = t->file + at;
			bool const header = end - at >= 16 && (p[0] == 0xD0 || p[0] == 0xD3 || p[0] == 0xEA) && !memcmp(p, p + 1, 9);
			b->id = header ? p[0] : 0;
			b->pilot = MSX_ONE, b->zero = MSX_ZERO, b->one = MSX_ONE;
			b->pilotPulses = header || t->count == 1 ? MSX_LONG : MSX_SHORT;
			b->at = (uint32_t) at, b->size = (uint32_t) (end - at);
			b->pause = MSX_PAUSE;
		}
		at = end + sizeof(casMark);
	}
	return t->count != 0;
}

struct ArqTape* arqTapeOpen(const uint8_t* data, size_t size) {
	if (!data || size < 3 || size > UINT32_MAX / 2) {
		return NULL;
	}
	struct ArqTape* const t = calloc(1, sizeof(*t));
	if (!t || !(t->file = malloc(size))) {
		free(t);
		return NULL;
	}
	memcpy(t->file, data, size);
	t->size = size;
	bool const tzx = size > 10 && !memcmp(data, "ZXTape!\x1A", 8), cas = size > 8 && !memcmp(data, casMark, 8);
	if (!(tzx ? readTzx(t) : cas ? readCas(t) : readTap(t))) {
		arqTapeClose(t);
		return NULL;
	}
	return t;
}

void arqTapeClose(struct ArqTape* t) {
	if (t) {
		free(t->blocks);
		free(t->file);
		free(t);
	}
}

void arqTapeSeek(struct ArqTapeAt* at, uint32_t block) {
	memset(at, 0, sizeof(*at));
	at->block = block;
}

uint32_t arqTapePlays(const struct ArqTape* t, uint32_t block) {
	while (block < t->count && t->blocks[block].kind != ARQ_TAPE_DATA && t->blocks[block].kind != ARQ_TAPE_PULSES &&
		t->blocks[block].kind != ARQ_TAPE_DIRECT && t->blocks[block].kind != ARQ_TAPE_FRAMED) {
		block++;
	}
	return block < t->count ? block : t->count;
}

void arqTapeCue(const struct ArqTape* t, struct ArqTapeAt* at, uint32_t block, uint32_t pilotPulses) {
	arqTapeSeek(at, block < t->count ? block : t->count);
	if (block < t->count && t->blocks[block].kind == ARQ_TAPE_FRAMED) {
		uint32_t const all = t->blocks[block].pilotPulses;
		at->stage = STAGE_PILOT;
		at->pulse = pilotPulses < all ? all - pilotPulses : 0;
	}
}

bool arqTapeByte(const struct ArqTape* t, struct ArqTapeAt* at, uint8_t* byte) {
	if (at->block >= t->count || t->blocks[at->block].kind != ARQ_TAPE_FRAMED) {
		return false;
	}
	const struct ArqTapeBlock* const b = &t->blocks[at->block];
	// (The start bit's first pulse may have begun)
	if (at->stage > STAGE_BITS || at->byte >= b->size || (at->stage == STAGE_BITS && (at->bit || at->half > 1))) {
		return false;
	}
	if (at->stage < STAGE_BITS) {
		at->byte = 0;
	}
	at->stage = STAGE_BITS;
	at->bit = at->half = 0;
	*byte = t->file[b->at + at->byte++];
	return true;
}

static bool about(unsigned value, unsigned wanted) {
	return value * 10 >= wanted * 9 && value * 10 <= wanted * 11;
}

bool arqTapeStandard(const struct ArqTapeBlock* b) {
	// The ROM needs some 256 pulses of pilot after its one second's wait for the tone to settle
	return b->kind == ARQ_TAPE_DATA && b->size && b->lastBits == 8 && b->pilotPulses >= 1500 && about(b->pilot, PILOT) &&
		about(b->sync[0], SYNC_1) && about(b->sync[1], SYNC_2) && about(b->zero, ZERO) && about(b->one, ONE);
}

void arqTapeLoaded(const struct ArqTape* t, struct ArqTapeAt* at) {
	uint32_t const count = t ? t->count : 0;
	if (at->block >= count) {
		arqTapeSeek(at, count);
		return;
	}
	const struct ArqTapeBlock* const b = &t->blocks[at->block];
	bool const framed = b->kind == ARQ_TAPE_FRAMED;
	at->level &= 1;
	at->half &= framed ? 3 : 1;
	at->bit = framed ? at->bit % 11 : at->bit & 7;
	if (at->stage > STAGE_PAUSE || at->byte > b->size || at->loopBlock >= count) {
		arqTapeSeek(at, at->block);
	}
}

static enum ArqTapeEvent pulse(struct ArqTapeAt* at, uint32_t length, uint32_t* clocks, uint8_t* level) {
	*clocks = length;
	*level = at->level;
	at->level ^= 1;
	return ARQ_TAPE_PULSE;
}

// Before the tape stops: the edge that ends the last pulse, when no pause did it. A loader waits for it to know the
// last bit. True when that was a pulse still to play; a tape that has stopped is low.
static bool lastEdge(struct ArqTapeAt* at, uint32_t* clocks, uint8_t* level) {
	*level = at->level;
	if (!at->level) {
		return false;
	}
	*clocks = CLOCKS_PER_MS;
	at->level = 0;
	return true;
}

static void nextBlock(struct ArqTapeAt* at) {
	at->block++;
	at->byte = 0;
	at->stage = STAGE_START;
}

enum ArqTapeEvent arqTapeNext(const struct ArqTape* t, struct ArqTapeAt* at, bool is48k, uint32_t* clocks, uint8_t* level) {
	// Blocks that play nothing are few between two pulses, but a jump or a loop round nothing would never end
	for (unsigned silent = 0; at->block < t->count && silent < 100000; silent++) {
		const struct ArqTapeBlock* const b = &t->blocks[at->block];
		switch (at->stage) {
		case STAGE_START:
			at->pulse = 0, at->byte = 0, at->bit = 0, at->half = 0;
			switch (b->kind) {
			case ARQ_TAPE_DATA: case ARQ_TAPE_FRAMED: at->stage = STAGE_PILOT; continue;
			case ARQ_TAPE_PULSES: case ARQ_TAPE_DIRECT: at->stage = STAGE_BITS; continue;
			case ARQ_TAPE_PAUSE:
				if (!b->pause) {
					if (lastEdge(at, clocks, level)) {
						return ARQ_TAPE_PULSE;
					}
					nextBlock(at);
					return ARQ_TAPE_STOP;
				}
				at->stage = STAGE_EDGE;
				continue;
			case ARQ_TAPE_STOP_48K:
				if (is48k && lastEdge(at, clocks, level)) {
					return ARQ_TAPE_PULSE;
				}
				nextBlock(at);
				if (is48k) {
					return ARQ_TAPE_STOP;
				}
				continue;
			case ARQ_TAPE_LEVEL:
				at->level = b->number != 0;
				break;
			case ARQ_TAPE_JUMP:
				if (b->number >= 0 && (uint32_t) b->number < t->count && b->number != (int32_t) at->block) {
					at->block = (uint32_t) b->number;
					continue;
				}
				break;
			case ARQ_TAPE_LOOP:
				at->loopBlock = at->block;
				at->loopsLeft = b->number > 0 ? (uint32_t) b->number - 1 : 0;
				break;
			case ARQ_TAPE_LOOP_END:
				if (at->loopsLeft) {
					at->loopsLeft--;
					at->block = at->loopBlock;
				}
				break;
			default: break;
			}
			nextBlock(at);
			continue;
		case STAGE_PILOT:
			if (at->pulse < b->pilotPulses && b->pilot) {
				at->pulse++;
				return pulse(at, b->pilot, clocks, level);
			}
			at->stage = STAGE_SYNC_1;
			continue;
		case STAGE_SYNC_1:
		case STAGE_SYNC_2: {
			unsigned const length = b->sync[at->stage - STAGE_SYNC_1];
			at->stage++;
			if (length) {
				return pulse(at, length, clocks, level);
			}
			continue;
		}
		case STAGE_BITS:
			if (at->byte >= b->size) {
				at->stage = STAGE_EDGE;
				continue;
			}
			if (b->kind == ARQ_TAPE_PULSES) {
				uint32_t const length = le(t->file + b->at + 2 * (size_t) at->byte++, 2);
				return pulse(at, length, clocks, level);
			} else if (b->kind == ARQ_TAPE_FRAMED) {
				bool const one = at->bit > 8 || (at->bit && t->file[b->at + at->byte] >> (at->bit - 1) & 1);
				if (++at->half >= (one ? 4 : 2)) {
					at->half = 0;
					if (++at->bit == 11) {
						at->bit = 0;
						at->byte++;
					}
				}
				return pulse(at, one ? b->one : b->zero, clocks, level);
			} else {
				unsigned const bit = t->file[b->at + at->byte] >> (7 - at->bit) & 1;
				bool const half = b->kind == ARQ_TAPE_DATA && !at->half;
				at->half = half;
				if (!half && ++at->bit == (at->byte + 1 == b->size ? b->lastBits : 8)) {
					at->bit = 0;
					at->byte++;
				}
				if (b->kind == ARQ_TAPE_DATA) {
					return pulse(at, bit ? b->one : b->zero, clocks, level);
				}
				at->level = (uint8_t) bit;
				*clocks = b->zero;
				*level = (uint8_t) bit;
				return ARQ_TAPE_PULSE;
			}
		case STAGE_EDGE:
			// A pause: a millisecond at the level the last pulse left, so that its edge is heard, then low
			if (!b->pause) {
				nextBlock(at);
				continue;
			}
			at->stage = STAGE_PAUSE;
			*clocks = CLOCKS_PER_MS;
			*level = at->level;
			return ARQ_TAPE_PULSE;
		default:
			nextBlock(at);
			at->level = 0;
			if (b->pause > 1) {
				*clocks = (b->pause - 1) * CLOCKS_PER_MS;
				*level = 0;
				return ARQ_TAPE_PULSE;
			}
			continue;
		}
	}
	at->block = t->count;
	at->stage = STAGE_START;
	return lastEdge(at, clocks, level) ? ARQ_TAPE_PULSE : ARQ_TAPE_END;
}
