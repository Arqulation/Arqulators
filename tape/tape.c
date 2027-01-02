/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "tape.h"
#include "crc32.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// The Spectrum ROM's own timings, which .tap files and .tzx's standard blocks (0x10) have.
enum { PILOT = 2168, SYNC_1 = 667, SYNC_2 = 735, ZERO = 855, ONE = 1710, HEADER_PULSES = 8063, DATA_PULSES = 3223 };
// A .tap file doesn't say how long the gaps are; the ROM's SAVE leaves about a second.
enum { TAP_PAUSE = 1000 };
// The MSX's, at 1200 baud: half waves of 1200 Hz and 2400, and its header tones before a file and before what's in it.
// A .cas doesn't say how long the gaps were. Between files it's longer, as whoever recorded them left it: a program that
// waits 8 seconds with the motor on before it loads the next finds that one's tone still there
enum { MSX_ZERO = 1458, MSX_ONE = 729, MSX_LONG = 32000, MSX_SHORT = 8000, MSX_PAUSE = 1000, MSX_FILE_PAUSE = 3000 };
static const uint8_t casMark[8] = {0x1F, 0xA6, 0xDE, 0xBA, 0xCC, 0x13, 0x7D, 0x74};
enum { STAGE_START, STAGE_PILOT, STAGE_SYNC_1, STAGE_SYNC_2, STAGE_BITS, STAGE_EDGE, STAGE_PAUSE };

static uint32_t le(const uint8_t* p, unsigned bytes) {
	uint32_t v = 0;
	for (unsigned i = 0; i < bytes; i++) {
		v |= (uint32_t) p[i] << (8 * i);
	}
	return v;
}

// Kansas City's frame, an MSX's
static void setFrame(struct ArqTapeBlock* b, unsigned bits, unsigned parity, unsigned stops, unsigned slowed) {
	b->bits = (uint8_t) bits, b->parity = (uint8_t) parity, b->stops = (uint8_t) stops, b->slowed = (uint8_t) slowed;
}

static unsigned frameBits(const struct ArqTapeBlock* b) {
	return 1u + b->bits + (b->parity != 0) + b->stops;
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

// --- Blocks decoded when the file is opened ---

// A pulse's level: the other one from the last pulse's, the same, or a given one
enum { EDGE, SAME, LOW, HIGH };
enum { PULSE_CLOCKS = 0x3FFFFFFF, PULSES_MOST = 1 << 23 };

static bool addPulse(struct ArqTape* t, unsigned level, uint64_t clocks) {
	if (t->pulseCount == t->pulseRoom) {
		uint32_t const more = t->pulseRoom ? t->pulseRoom * 2 : 4096;
		uint32_t* const pulses = more > PULSES_MOST ? NULL : realloc(t->pulses, more * sizeof(*pulses));
		if (!pulses) {
			return false;
		}
		t->pulses = pulses;
		t->pulseRoom = more;
	}
	t->pulses[t->pulseCount++] = level << 30 | (uint32_t) (clocks < PULSE_CLOCKS ? clocks : PULSE_CLOCKS);
	return true;
}

// CSW: how many samples each pulse lasts, in a byte, or in four after a 0
static bool addRuns(struct ArqTape* t, const uint8_t* p, size_t size, uint32_t rate) {
	uint64_t part = 0;  // what's left of a clock, so that the times add up
	for (size_t i = 0; i < size;) {
		uint64_t samples = p[i++];
		if (!samples) {
			if (size - i < 4) {
				break;
			}
			samples = le(p + i, 4);
			i += 4;
		}
		uint64_t const time = samples * ARQ_TAPE_HZ + part;
		part = time % rate;
		if (!addPulse(t, EDGE, time / rate)) {
			return false;
		}
	}
	return true;
}

static bool readCsw(struct ArqTape* t, const uint8_t* p, size_t size) {
	uint32_t const rate = le(p + 6, 3);
	unsigned const packing = p[9];
	if (!rate || (packing != 1 && packing != 2)) {
		return false;
	}
	if (packing == 1) {
		return addRuns(t, p + 14, size - 14, rate);
	}
	// Runs of at most five bytes a pulse; the count of them isn't to be trusted with memory
	uint32_t const pulses = le(p + 10, 4);
	uLongf room = 5ul * (pulses < PULSES_MOST ? pulses : PULSES_MOST) + 5;
	uint8_t* const runs = malloc(room);
	if (!runs) {
		return false;
	}
	bool const good = uncompress(runs, &room, p + 14, (uLong) (size - 14)) == Z_OK && addRuns(t, runs, room, rate);
	free(runs);
	return good;
}

// Generalized data: a table of symbols, each a level and some pulses, and which of them follow each other
static bool addSymbol(struct ArqTape* t, const uint8_t* symbol, unsigned most) {
	for (unsigned i = 0; i < most; i++) {
		uint32_t const clocks = le(symbol + 1 + 2 * i, 2);
		if (!clocks) {
			break;
		}
		if (!addPulse(t, i ? EDGE : symbol[0] & 3, clocks)) {
			return false;
		}
	}
	return true;
}

static bool readGeneralized(struct ArqTape* t, const uint8_t* p, size_t size) {
	uint32_t const tones = le(p + 6, 4), symbols = le(p + 12, 4);
	unsigned const toneMost = p[10], toneKinds = p[11] ? p[11] : 256, most = p[16], kinds = p[17] ? p[17] : 256;
	size_t at = 18;
	if (tones) {
		size_t const table = at, each = 1 + 2 * toneMost;
		at += toneKinds * each;
		if (at > size || tones > (size - at) / 3) {
			return false;
		}
		for (uint32_t i = 0; i < tones; i++, at += 3) {
			if (p[at] >= toneKinds) {
				return false;
			}
			for (uint32_t n = le(p + at + 1, 2); n; n--) {
				if (!addSymbol(t, p + table + p[at] * each, toneMost)) {
					return false;
				}
			}
		}
	}
	if (symbols) {
		size_t const table = at, each = 1 + 2 * most;
		unsigned bits = 0;
		while (1u << bits < kinds) {
			bits++;
		}
		at += kinds * each;
		if (at > size || ((uint64_t) symbols * bits + 7) / 8 > size - at) {
			return false;
		}
		uint64_t bit = 0;
		for (uint32_t i = 0; i < symbols; i++) {
			unsigned symbol = 0;
			for (unsigned n = 0; n < bits; n++, bit++) {
				symbol = symbol << 1 | (p[at + bit / 8] >> (7 - bit % 8) & 1);
			}
			// (With one kind of symbol there are no bits to bound how many)
			if (symbol >= kinds || t->pulseCount >= PULSES_MOST || !most || !addSymbol(t, p + table + symbol * each, most)) {
				return false;
			}
			if (!bits && !le(p + table + 1, 2)) {
				break;
			}
		}
	}
	return true;
}

// The kind of file these bytes are an MSX's header for: that kind ten times over and a name
static uint8_t msxHeader(const uint8_t* p, size_t size) {
	return size >= 16 && (p[0] == 0xD0 || p[0] == 0xD3 || p[0] == 0xEA) && !memcmp(p, p + 1, 9) ? p[0] : 0;
}

// Kansas City data (.tsx's): bytes with bits before and after them, each bit so many pulses
static bool readKansas(struct ArqTape* t, struct ArqTapeBlock* b, const uint8_t* p, size_t at, size_t size) {
	unsigned const zeros = p[14] >> 4 ? p[14] >> 4 : 16, ones = p[14] & 15 ? p[14] & 15 : 16, frame = p[15];
	b->pilot = (uint16_t) le(p + 6, 2), b->pilotPulses = le(p + 8, 2);
	b->zero = (uint16_t) le(p + 10, 2), b->one = (uint16_t) le(p + 12, 2);
	if (zeros == 2 && ones == 4 && (frame & 0xFD) == 0x54) {
		b->kind = ARQ_TAPE_FRAMED;
		setFrame(b, 8, 0, 2, 1);
		b->id = msxHeader(p + 16, size - 16);
		b->at = (uint32_t) (at + 16), b->size = (uint32_t) (size - 16);
		return true;
	}
	for (uint32_t i = 0; i < b->pilotPulses && b->pilot; i++) {
		if (!addPulse(t, EDGE, b->pilot)) {
			return false;
		}
	}
	unsigned const before = frame >> 6, after = frame >> 3 & 3;
	for (size_t i = 16; i < size; i++) {
		for (unsigned n = 0; n < before + 8 + after; n++) {
			unsigned const in = n - before;
			bool const bit = n < before ? frame >> 5 & 1 : in >= 8 ? frame >> 2 & 1 : p[i] >> (frame & 1 ? 7 - in : in) & 1;
			for (unsigned k = bit ? ones : zeros; k; k--) {
				if (!addPulse(t, EDGE, bit ? b->one : b->zero)) {
					return false;
				}
			}
		}
	}
	return true;
}

// A .tzx's calls play blocks elsewhere on the tape, up to a return, and go on. Those blocks are put in the call's place
// when the tape is opened, so none of these two kinds are left.
enum { CALL = 0xFE, RETURN = 0xFF, CALLS_MOST = 1 << 16 };

static bool followCalls(struct ArqTape* t) {
	uint32_t const count = t->count;
	bool calls = false;
	for (uint32_t i = 0; i < count; i++) {
		calls |= t->blocks[i].kind == CALL;
		if (t->blocks[i].kind == RETURN) {
			t->blocks[i].kind = ARQ_TAPE_NOTE;
		}
	}
	if (!calls) {
		return true;
	}
	struct ArqTapeBlock* const old = t->blocks;
	uint32_t* const moved = malloc(count * sizeof(*moved));
	uint32_t room = 0;
	bool good = moved != NULL;
	t->blocks = NULL;
	t->count = 0;
	for (uint32_t i = 0; good && i < count; i++) {
		struct ArqTapeBlock* b = add(t, &room, 0, 0);
		if (!(good = b != NULL)) {
			break;
		}
		moved[i] = t->count - 1;
		*b = old[i];
		if (b->kind == ARQ_TAPE_JUMP && (b->number < 0 || (uint32_t) b->number >= count)) {
			b->number = -1;
		}
		if (b->kind != CALL) {
			continue;
		}
		b->kind = ARQ_TAPE_NOTE;
		for (uint32_t c = 0; good && c < old[i].size && t->count < CALLS_MOST; c++) {
			int64_t const to = (int64_t) i + (int16_t) le(t->file + old[i].at + 2 * (size_t) c, 2);
			if (to < 0 || to >= count) {
				continue;
			}
			uint32_t const first = (uint32_t) to, base = t->count;
			uint32_t last = first;
			while (last + 1 < count && old[last].id != 0x27) {
				last++;
			}
			for (uint32_t j = first; j <= last && t->count < CALLS_MOST; j++) {
				b = add(t, &room, 0, 0);
				if (!(good = b != NULL)) {
					break;
				}
				*b = old[j];
				if (b->kind == CALL) {
					b->kind = ARQ_TAPE_NOTE;  // (the format has no calls in what's called)
				} else if (b->kind == ARQ_TAPE_JUMP) {
					// A jump inside what's called stays in this copy of it: below -1 until the others are put right
					bool const inside = b->number >= (int32_t) first && b->number <= (int32_t) last;
					b->number = inside ? -2 - (int32_t) (base + (uint32_t) b->number - first) : b->number < 0 || (uint32_t) b->number >= count ? -1 : b->number;
				}
			}
		}
	}
	for (uint32_t i = 0; good && i < t->count; i++) {
		struct ArqTapeBlock* const b = &t->blocks[i];
		if (b->kind == ARQ_TAPE_JUMP) {
			b->number = b->number >= 0 ? (int32_t) moved[b->number] : b->number < -1 ? -2 - b->number : -1;
		}
	}
	free(moved);
	free(old);
	return good;
}

static bool sounds(const struct ArqTapeBlock* b) {
	return b->kind == ARQ_TAPE_DATA || b->kind == ARQ_TAPE_PULSES || b->kind == ARQ_TAPE_DIRECT || b->kind == ARQ_TAPE_FRAMED ||
		b->kind == ARQ_TAPE_DECODED || b->kind == ARQ_TAPE_WAVES || b->kind == ARQ_TAPE_HALF_WAVES;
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
		case 0x18: case 0x19: case 0x4B: {
			size_t const size = fixed + bytes, least = id == 0x18 ? 14 : id == 0x19 ? 18 : 16;
			uint32_t const first = t->pulseCount;
			b->kind = ARQ_TAPE_DECODED;
			if (size < least || !(id == 0x18 ? readCsw(t, p, size) : id == 0x19 ? readGeneralized(t, p, size) : readKansas(t, b, p, at, size))) {
				t->pulseCount = first;
				b->kind = ARQ_TAPE_UNKNOWN;
				break;
			}
			b->pause = le(p + 4, 2);
			if (b->kind == ARQ_TAPE_DECODED) {
				b->at = first, b->size = t->pulseCount - first;
			}
			break;
		}
		case 0x26:
			b->kind = CALL;
			b->at = (uint32_t) (at + fixed), b->size = (uint32_t) bytes / 2;
			break;
		case 0x27: b->kind = RETURN; break;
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
	if (!followCalls(t)) {
		return false;
	}
	bool any = false;
	for (uint32_t i = 0; i < t->count; i++) {
		any |= sounds(&t->blocks[i]);
	}
	return any;
}

// Commodore's .tap: a byte a wave, in units of 8 clocks, and a 0 before a longer one's clocks in three bytes. In the first
// version a 0 is all there is to say that a wave was too long.
enum { WAVE_UNIT = 8, WAVE_HEADER = 20 };

// Files known to have been cleaned with a wrong length for their fast part's short waves, by the CRC of all of them: the length there, and
// the one that other tapes of that format have, both in the file's units. Their loader draws as it loads, and reads the longer ones wrong
static const struct { uint32_t crc; uint8_t is, was; } wavesCleaned[] = { { 0x4D7FFB38, 36, 34 } };

// Files whose program hangs when its loading ends in one part of the screen, for it starts with an interrupt on that it can't answer. A tape
// player's motor made that a matter of luck, but a file ends in the same place each time. By the same CRC: where a pause is, and how many
// clocks are added to it
static const struct { uint32_t crc, at, more; } pausesLonger[] = { { 0xA2C619D9, 410072, 6552 } };

static void mendWaves(struct ArqTape* t) {
	uint32_t const crc = arqCrc32(t->file, t->size);
	for (unsigned n = 0; n < sizeof(pausesLonger) / sizeof(*pausesLonger); n++) {
		uint8_t* const p = t->file + pausesLonger[n].at;
		if (pausesLonger[n].crc == crc && pausesLonger[n].at + 4 <= t->size && !p[0]) {
			uint32_t const clocks = le(p + 1, 3) + pausesLonger[n].more;
			p[1] = (uint8_t) clocks, p[2] = (uint8_t) (clocks >> 8), p[3] = (uint8_t) (clocks >> 16);
		}
	}
	for (unsigned n = 0; n < sizeof(wavesCleaned) / sizeof(*wavesCleaned); n++) {
		for (size_t at = WAVE_HEADER; wavesCleaned[n].crc == crc && at < t->size; at += t->file[at] ? 1 : 4) {
			if (t->file[at] == wavesCleaned[n].is) {
				t->file[at] = wavesCleaned[n].was;
			}
		}
	}
}

static bool readWaves(struct ArqTape* t) {
	// The clocks a second of each computer, PAL and NTSC, from their crystals. (A C16's are its timers', at one speed
	// whatever the CPU's; PETs and the CBM-II have the same everywhere)
	static const uint32_t clocks[][2] = {
		[ARQ_TAPE_C64] = { 985248, 1022727 }, [ARQ_TAPE_VIC20] = { 1108405, 1022727 }, [ARQ_TAPE_C16] = { 886724, 894886 },
		[ARQ_TAPE_PET] = { 1000000, 1000000 }, [ARQ_TAPE_CBM2] = { 985248, 1022727 }, [ARQ_TAPE_CBM2_FAST] = { 2000000, 2000000 },
	};
	unsigned const version = t->file[12];
	if (version > 2) {
		return false;
	}
	// (The bytes that say the computer aren't always filled in as they should be)
	bool const known = t->file[13] < sizeof(clocks) / sizeof(*clocks) && t->file[14] < 4;
	t->computer = known ? t->file[13] : t->file[1] == '1' ? ARQ_TAPE_C16 : ARQ_TAPE_C64;
	t->video = known ? t->file[14] : 0;
	t->hz = t->computer == ARQ_TAPE_C64 && t->video == 3 ? 1023440 : clocks[t->computer][t->video == 1 || t->video == 2];
	uint32_t room = 0;
	uint32_t const says = le(t->file + 16, 4), left = (uint32_t) t->size - WAVE_HEADER;
	struct ArqTapeBlock* const b = left ? add(t, &room, version == 2 ? ARQ_TAPE_HALF_WAVES : ARQ_TAPE_WAVES, version) : NULL;
	if (!b) {
		return false;
	}
	b->at = WAVE_HEADER;
	b->size = says && says < left ? says : left;
	mendWaves(t);
	return true;
}

// The wave at a byte: its clocks, and how many bytes it takes (0 when they're cut short)
static uint32_t wave(const struct ArqTape* t, const struct ArqTapeBlock* b, uint32_t byte, unsigned* bytes) {
	const uint8_t* const p = t->file + b->at + byte;
	*bytes = 1;
	if (p[0] || !b->id) {
		return (p[0] ? p[0] : 256u) * WAVE_UNIT;
	}
	*bytes = b->size - byte >= 4 ? 4 : 0;
	return *bytes ? le(p + 1, 3) : 0;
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
			setFrame(b, 8, 0, 2, 1);
			b->id = msxHeader(t->file + at, end - at);
			b->pilot = MSX_ONE, b->zero = MSX_ZERO, b->one = MSX_ONE;
			b->pilotPulses = b->id || t->count == 1 ? MSX_LONG : MSX_SHORT;
			b->at = (uint32_t) at, b->size = (uint32_t) (end - at);
			b->pause = MSX_PAUSE;
			if (b->id && t->count > 1) {
				b[-1].pause = MSX_FILE_PAUSE;
			}
		}
		at = end + sizeof(casMark);
	}
	return t->count != 0;
}

// Acorn's .uef: chunks of tones, bytes, gaps and single cycles, the whole of it often packed as gzip does

enum { ACORN_BASE = 1200, UEF_HEADER = 12, UEF_MOST = 1 << 26 };

static bool unpack(struct ArqTape* t) {
	z_stream z = { .next_in = t->file, .avail_in = (uInt) t->size };
	if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) {
		return false;
	}
	uint8_t* out = NULL;
	size_t room = 0, size = 0;
	for (int result = Z_OK; result == Z_OK && size < UEF_MOST;) {
		if (size == room) {
			size_t const more = room ? room * 2 : 1 << 16;
			uint8_t* const grown = realloc(out, more);
			if (!grown) {
				break;
			}
			out = grown;
			room = more;
		}
		z.next_out = out + size;
		z.avail_out = (uInt) (room - size);
		result = inflate(&z, Z_NO_FLUSH);
		size = room - z.avail_out;
		if (result == Z_STREAM_END && z.avail_in) {
			result = inflateReset(&z);  // some are more than one, end to end
		}
	}
	inflateEnd(&z);
	// (One cut short plays as far as it goes)
	if (!out || size <= UEF_HEADER || memcmp(out, "UEF File!", 10)) {
		free(out);
		return false;
	}
	free(t->file);
	t->file = out;
	t->size = size;
	return true;
}

static float number32(const uint8_t* p) {
	uint32_t const bits = le(p, 4);
	float f;
	memcpy(&f, &bits, sizeof(f));
	return f;
}

static struct ArqTapeBlock* addTone(struct ArqTape* t, uint32_t* room, uint32_t cycles, unsigned length) {
	struct ArqTapeBlock* const b = add(t, room, ARQ_TAPE_DATA, 0);
	if (b) {
		b->pilot = (uint16_t) length;
		b->pilotPulses = 2 * cycles;
	}
	return b;
}

static bool addGap(struct ArqTape* t, uint32_t* room, double seconds) {
	struct ArqTapeBlock* const b = add(t, room, ARQ_TAPE_PAUSE, 0);
	if (b) {
		// (No time at all would stop the tape)
		b->pause = seconds > 0.001 ? seconds < 3600 ? (uint32_t) (seconds * 1000) : 3600000 : 1;
	}
	return b != NULL;
}

static bool readUef(struct ArqTape* t) {
	if (t->file[0] == 0x1F && !unpack(t)) {
		return false;
	}
	uint32_t room = 0;
	float base = ACORN_BASE;
	unsigned slowed = 1;
	bool swapped = false;
	size_t next;
	for (size_t at = UEF_HEADER; t->size - at >= 6; at = next) {
		unsigned const id = le(t->file + at, 2);
		size_t size = le(t->file + at + 2, 4);
		at += 6;
		size = size < t->size - at ? size : t->size - at;
		next = at + size;
		const uint8_t* const p = t->file + at;
		unsigned const zero = (unsigned) (ARQ_TAPE_HZ / (2 * base)), one = (unsigned) (ARQ_TAPE_HZ / (4 * base));
		struct ArqTapeBlock* b = NULL;
		switch (id) {
		case 0x0000:
			// MakeUEF took odd parity for even before its version 2.4
			if (size >= 13 && !memcmp(p, "MakeUEF V", 9) && p[10] == '.') {
				swapped = p[9] < '2' || (p[9] == '2' && p[11] < '4' && (p[12] < '0' || p[12] > '9'));
			}
			continue;
		case 0x0104:
			if (size < 3) {
				continue;
			}
			// fall through
		case 0x0100: {
			unsigned const head = id == 0x0104 ? 3 : 0;
			int const stops = head ? (int8_t) p[2] : 1;
			unsigned const parity = head ? p[1] == 'O' ? 1 : p[1] == 'E' ? 2 : 0 : 0;
			if (!(b = add(t, &room, ARQ_TAPE_FRAMED, 0))) {
				return false;
			}
			setFrame(b, head && p[0] < 8 && p[0] ? p[0] : 8, parity && swapped ? 3 - parity : parity, stops == 2 || stops == -2 ? 2 : 1, slowed);
			b->zero = (uint16_t) zero, b->one = (uint16_t) one;
			b->at = (uint32_t) (at + head), b->size = (uint32_t) (size - head);
			break;
		}
		case 0x0102: case 0x0114: {
			// Single bits, or single cycles: a 1's is the fast one. Its first and last pulses may be half of one
			bool const cycles = id == 0x0114;
			unsigned const head = cycles ? 5 : 1;
			if (size < head) {
				continue;
			}
			uint32_t const held = (uint32_t) (size - head) * 8;
			uint32_t count = cycles ? le(p, 3) : held > p[0] ? held - p[0] : 0;
			count = count < held ? count : held;
			uint32_t const from = t->pulseCount;
			for (uint32_t i = 0; i < count; i++) {
				bool const bit = p[head + i / 8] >> (cycles ? 7 - i % 8 : i % 8) & 1;
				unsigned pulses = cycles ? 2 : bit ? 4 : 2;
				pulses -= cycles && ((!i && p[3] == 'P') || (i + 1 == count && p[4] == 'P' && count > 1));
				while (pulses--) {
					if (!addPulse(t, EDGE, bit ? one : zero)) {
						return false;
					}
				}
			}
			if (t->pulseCount != from) {
				if (!(b = add(t, &room, ARQ_TAPE_DECODED, 0))) {
					return false;
				}
				b->at = from, b->size = t->pulseCount - from;
			}
			break;
		}
		case 0x0110:
			if (size >= 2 && !addTone(t, &room, le(p, 2), one)) {
				return false;
			}
			break;
		case 0x0111: {
			// A tone with the byte AA in it
			if (size < 4) {
				continue;
			}
			// (Some files have the two tones the wrong way round, with none for the computer to find what follows by)
			uint32_t const first = le(p, 2), second = le(p + 2, 2), before = second ? first : 0, after = second ? second : first;
			uint32_t const from = t->pulseCount;
			for (unsigned i = 0; i < 10; i++) {
				bool const bit = i == 9 || (i && !(i & 1));
				for (unsigned pulses = bit ? 4 : 2; pulses--;) {
					if (!addPulse(t, EDGE, bit ? one : zero)) {
						return false;
					}
				}
			}
			if (!addTone(t, &room, before, one) || !(b = add(t, &room, ARQ_TAPE_DECODED, 0))) {
				return false;
			}
			b->at = from, b->size = t->pulseCount - from;
			if (!addTone(t, &room, after, one)) {
				return false;
			}
			break;
		}
		case 0x0112:
			if (size >= 2 && !addGap(t, &room, le(p, 2) / (2.0 * base))) {
				return false;
			}
			break;
		case 0x0116:
			if (size >= 4 && !addGap(t, &room, number32(p))) {
				return false;
			}
			break;
		case 0x0113:
			if (size >= 4 && number32(p) >= 300 && number32(p) <= 9600) {
				base = number32(p);
			}
			break;
		case 0x0117:
			slowed = size >= 2 && le(p, 2) == 300 ? 4 : 1;
			break;
		default: break;  // what's about the tape and not on it, or other machines'
		}
	}
	return t->count != 0;
}

static bool oneBlock(struct ArqTape* t, size_t at, uint64_t samples, uint32_t rate) {
	uint64_t const have = (uint64_t) (t->size - at) * 8;
	uint32_t room = 0;
	struct ArqTapeBlock* const b = samples && have ? add(t, &room, ARQ_TAPE_DIRECT, 0) : NULL;
	if (!b) {
		return false;
	}
	samples = samples < have ? samples : have;
	b->at = (uint32_t) at;
	b->size = (uint32_t) ((samples + 7) / 8);
	b->lastBits = (uint8_t) ((samples - 1) % 8 + 1);
	b->zero = 1;
	t->hz = rate;
	return t->samples = true;
}

// The X1's .tap: samples of a bit each, from the highest, after how many there are a second; or after a header of 40 bytes
// that has a name, that number and how many there are in all.
static bool isRate(uint32_t rate) {
	return rate == 8000 || rate == 11025 || rate == 16000 || rate == 22050 || rate == 24000 || rate == 32000 || rate == 44100 || rate == 48000;
}

static bool sharpIs(const uint8_t* p, size_t size) {
	return size > 40 && isRate(le(p + (memcmp(p, "TAPE", 4) ? 0 : 28), 4));
}

static bool readSharp(struct ArqTape* t) {
	bool const headed = !memcmp(t->file, "TAPE", 4);
	return oneBlock(t, headed ? 40 : 4, headed ? le(t->file + 32, 4) : UINT64_MAX, le(t->file + (headed ? 28 : 0), 4));
}

// A .wav's first channel, as the levels a computer makes of it: they turn only well past the middle, so noise doesn't
static bool readWav(struct ArqTape* t) {
	uint32_t channels = 0, rate = 0, bits = 0;
	for (size_t at = 12; at + 8 <= t->size;) {
		const uint8_t* const p = t->file + at;
		uint32_t const wanted = le(p + 4, 4);
		size_t const have = t->size - at - 8, size = wanted < have ? wanted : have;
		if (!memcmp(p, "fmt ", 4) && size >= 16) {
			bool const plain = le(p + 8, 2) == 1;
			channels = plain ? le(p + 10, 2) : 0;
			rate = le(p + 12, 4);
			bits = le(p + 22, 2);
		} else if (!memcmp(p, "data", 4)) {
			if (!channels || channels > 8 || rate < 4000 || rate > 192000 || (bits != 8 && bits != 16)) {
				return false;
			}
			size_t const each = (size_t) channels * bits / 8, samples = size / each;
			// (In the file's place: each byte written is behind what is still to be read)
			bool level = false;
			uint8_t byte = 0;
			for (size_t i = 0; i < samples; i++) {
				const uint8_t* const s = p + 8 + i * each;
				int const value = bits == 8 ? (s[0] - 128) * 256 : (int16_t) le(s, 2);
				level = level ? value > -1000 : value > 1000;
				byte = (uint8_t) (byte << 1 | level);
				if (i % 8 == 7 || i + 1 == samples) {
					t->file[i / 8] = (uint8_t) (byte << (7 - i % 8));
				}
			}
			return oneBlock(t, 0, samples, rate);
		}
		at += 8 + (size_t) wanted + (wanted & 1);
	}
	return false;
}

// A .t88: tags of a number, a length and what's in them. Tones and bytes begin with when they start and how long they last
enum { NEC_HZ = 4800, T88_HEADER = 24, T88_TIMES = 8, T88_DATA = 12 };
enum { T88_END = 0, T88_SILENCE = 0x100, T88_BYTES, T88_SPACE, T88_MARK };

static bool readT88(struct ArqTape* t) {
	uint32_t room = 0;
	t->hz = NEC_HZ;
	t->serial = true;
	for (size_t at = T88_HEADER; at + 4 <= t->size;) {
		const uint8_t* const p = t->file + at + 4;
		unsigned const tag = le(p - 4, 2);
		size_t const size = le(p - 2, 2);
		if (tag == T88_END || size > t->size - at - 4) {
			break;
		}
		bool const bytes = tag == T88_BYTES && size > T88_DATA;
		if (bytes || ((tag == T88_SILENCE || tag == T88_SPACE || tag == T88_MARK) && size >= T88_TIMES)) {
			struct ArqTapeBlock* const b = add(t, &room, bytes ? ARQ_TAPE_SERIAL : tag == T88_SILENCE ? ARQ_TAPE_SILENCE : ARQ_TAPE_TONE, 0);
			if (!b) {
				return false;
			}
			b->pilotPulses = le(p + 4, 4);
			b->number = tag == T88_MARK;
			if (bytes) {
				b->at = (uint32_t) (at + 4 + T88_DATA);
				b->size = (uint32_t) (size - T88_DATA);
				b->number = p[11] & 1 ? 44 : 88;
				b->pilotPulses = b->size * (uint32_t) b->number;
			}
		}
		at += 4 + size;
	}
	return t->count != 0;
}

// A .cmt has only the bytes, and nothing to know it by but how such tapes start: a BASIC program's header, ten times D3 and
// its name, the monitor's $$$ and a name, or one of its files: 3A, an address and the sum of the two,
// and the first block's own 3A
static bool cmtIs(const uint8_t* p, size_t size) {
	return size >= 16 && ((p[0] == 0xD3 && !memcmp(p, p + 1, 9)) || !memcmp(p, "$$$", 3) || (p[0] == 0x3A && !((p[1] + p[2] + p[3]) & 0xFF) && p[4] == 0x3A));
}

// One that has noise first, which the recorder took for bytes: that's looked for when it's nothing else
static bool cmtIsNoisy(const uint8_t* p, size_t size) {
	enum { NOISE_MOST = 512 };
	for (size_t i = 1; i < NOISE_MOST && i + 16 <= size; i++) {
		if (p[i] == 0xD3 && !memcmp(p + i, p + i + 1, 9)) {
			return true;
		}
	}
	return false;
}

static bool readCmt(struct ArqTape* t) {
	uint32_t room = 0;
	t->count = 0;
	struct ArqTapeBlock* const b = add(t, &room, ARQ_TAPE_SERIAL, 0);
	if (b) {
		b->size = (uint32_t) t->size;
		t->hz = NEC_HZ;
		t->serial = true;
	}
	return b;
}

uint32_t arqTapeSamples(const struct ArqTape* t) {
	return t && t->samples ? (t->blocks[0].size - 1) * 8 + t->blocks[0].lastBits : 0;
}

bool arqTapeSample(const struct ArqTape* t, uint32_t which) {
	return which < arqTapeSamples(t) && t->file[t->blocks[0].at + which / 8] >> (7 - which % 8) & 1;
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
	t->hz = ARQ_TAPE_HZ;
	bool const tzx = size > 10 && !memcmp(data, "ZXTape!\x1A", 8), cas = size > 8 && !memcmp(data, casMark, 8);
	bool const uef = size > 12 && (!memcmp(data, "UEF File!", 10) || (data[0] == 0x1F && data[1] == 0x8B));
	bool const waves = size > WAVE_HEADER && (!memcmp(data, "C64-TAPE-RAW", 12) || !memcmp(data, "C16-TAPE-RAW", 12));
	bool const wav = size > 44 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WAVE", 4);
	bool const t88 = size > T88_HEADER && !memcmp(data, "PC-8801 Tape Image(T88)", T88_HEADER);
	if (!(t88 ? readT88(t) : cmtIs(data, size) ? readCmt(t) : wav ? readWav(t) : sharpIs(data, size) ? readSharp(t) : tzx ? readTzx(t) : cas ? readCas(t) : uef ? readUef(t) : waves ? readWaves(t) : readTap(t) || (cmtIsNoisy(data, size) && readCmt(t)))) {
		arqTapeClose(t);
		return NULL;
	}
	return t;
}

void arqTapeClose(struct ArqTape* t) {
	if (t) {
		free(t->pulses);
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
	while (block < t->count && !sounds(&t->blocks[block])) {
		int32_t const to = t->blocks[block].kind == ARQ_TAPE_JUMP ? t->blocks[block].number : -1;
		block = to > (int64_t) block ? (uint32_t) to : block + 1;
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
	// In a byte's stop bits it's the next one that's asked for: what listened to this one had it from the bits before them
	bool const stops = at->stage == STAGE_BITS && at->bit > b->bits + (b->parity != 0);
	uint32_t const from = at->byte + stops;
	// (The start bit's first pulse may have begun)
	if (at->stage > STAGE_BITS || from >= b->size || (at->stage == STAGE_BITS && !stops && (at->bit || at->half > 1))) {
		return false;
	}
	at->byte = from;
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
	at->half = framed ? at->half % (4 * b->slowed) : at->half & 1;
	at->bit = framed ? at->bit % frameBits(b) : at->bit & 7;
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
static bool lastEdge(const struct ArqTape* t, struct ArqTapeAt* at, uint32_t* clocks, uint8_t* level) {
	*level = at->level;
	if (!at->level) {
		return false;
	}
	*clocks = t->hz / 1000;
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
			case ARQ_TAPE_PULSES: case ARQ_TAPE_DIRECT: case ARQ_TAPE_DECODED: case ARQ_TAPE_WAVES: at->stage = STAGE_BITS; continue;
			case ARQ_TAPE_HALF_WAVES:
				// (The C16 tells a wave's halves apart, and each begins low, as a whole one does)
				at->level = t->computer != ARQ_TAPE_C16;
				at->stage = STAGE_BITS;
				continue;
			case ARQ_TAPE_PAUSE:
				if (!b->pause) {
					if (lastEdge(t, at, clocks, level)) {
						return ARQ_TAPE_PULSE;
					}
					nextBlock(at);
					return ARQ_TAPE_STOP;
				}
				at->stage = STAGE_EDGE;
				continue;
			case ARQ_TAPE_STOP_48K:
				if (is48k && lastEdge(t, at, clocks, level)) {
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
			} else if (b->kind == ARQ_TAPE_DECODED) {
				uint32_t const next = t->pulses[b->at + at->byte++];
				unsigned const how = next >> 30;
				at->level = how == EDGE ? at->level : how == SAME ? at->level ^ 1 : how == HIGH;
				return pulse(at, next & PULSE_CLOCKS, clocks, level);
			} else if (b->kind == ARQ_TAPE_WAVES || b->kind == ARQ_TAPE_HALF_WAVES) {
				unsigned bytes;
				uint32_t const length = wave(t, b, at->byte, &bytes);
				if (length < 2) {
					// (Cut short, or no time at all)
					at->byte = bytes ? at->byte + bytes : b->size;
					at->half = 0;
					continue;
				}
				if (b->kind == ARQ_TAPE_HALF_WAVES) {
					at->byte += bytes;
					return pulse(at, length, clocks, level);
				}
				bool const high = at->half;
				at->half = !high;
				at->byte += high ? bytes : 0;
				at->level = 0;  // (the last wave's end is an edge too, as whatever comes next starts low)
				*clocks = high ? length - length / 2 : length / 2;
				*level = high;
				return ARQ_TAPE_PULSE;
			} else if (b->kind == ARQ_TAPE_FRAMED) {
				uint8_t const byte = t->file[b->at + at->byte];
				bool one = at->bit != 0;
				if (at->bit && at->bit <= b->bits) {
					one = byte >> (at->bit - 1) & 1;
				} else if (at->bit == b->bits + 1 && b->parity) {
					uint8_t ones = byte & ((1u << b->bits) - 1);
					ones ^= ones >> 4, ones ^= ones >> 2, ones ^= ones >> 1;
					one = (ones & 1) ^ (b->parity & 1);
				}
				if (++at->half >= (one ? 4 : 2) * b->slowed) {
					at->half = 0;
					if (++at->bit == frameBits(b)) {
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
			*clocks = t->hz / 1000;
			*level = at->level;
			return ARQ_TAPE_PULSE;
		default:
			nextBlock(at);
			at->level = 0;
			if (b->pause > 1) {
				*clocks = (b->pause - 1) * (t->hz / 1000);
				*level = 0;
				return ARQ_TAPE_PULSE;
			}
			continue;
		}
	}
	at->block = t->count;
	at->stage = STAGE_START;
	return lastEdge(t, at, clocks, level) ? ARQ_TAPE_PULSE : ARQ_TAPE_END;
}
