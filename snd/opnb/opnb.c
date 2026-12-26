/* Copyright (c) Aaron Giles
 * Copyright (c) Rupert Carmichael
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * Its channels of samples are after ymfm's model of them (Aaron Giles, BSD-3-Clause) as Geolith's C port has it (Rupert Carmichael, BSD-3-Clause). */

#include "opnb.h"

#include <string.h>

#define OPN_NAME(x) opnbOpn##x
#define OPN_CHANNELS channels
static _Thread_local unsigned channels;  // those of the chip that runs: 2, 3, 5 and 6 of the family's six, or all in a YM2610B
#define OPN_DAC 0
#define OPN_OPNB 1
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "opn.inc"
#pragma GCC diagnostic pop

enum { A_KEYS = 0x00, A_LEVEL = 0x01, A_CHANNEL = 0x08, A_START = 0x10, A_END = 0x20 };           // each start and end is 8 low bytes, then 8 high
enum { B_CONTROL = 0, B_SIDES = 1, B_START = 2, B_END = 4, B_PITCH = 9, B_LEVEL = 11, B_LIMIT = 12 };

static int32_t within(int32_t x, int32_t low, int32_t high) {
	return x < low ? low : x > high ? high : x;
}

static void bPower(struct Opnb* y) {
	memset(&y->b, 0, sizeof(y->b));
	y->b.step = 127;
}

void opnbPower(struct Opnb* y, bool six) {
	memset(y, 0, sizeof(*y));
	opnbOpnPower(&y->fm);
	memset(y->aRegister + A_CHANNEL, 0xDF, 6);
	y->bRegister[B_LIMIT] = y->bRegister[B_LIMIT + 1] = 0xFF;
	bPower(y);
	y->endMask = 0xBF;
	y->six = six;
}

// --- The six channels at one pitch ---

static void aKey(struct Opnb* y, unsigned c, bool on) {
	memset(&y->a[c], 0, sizeof(y->a[c]));
	y->a[c].playing = on;
	y->a[c].place = (uint32_t) (y->aRegister[A_START + c] | y->aRegister[A_START + 8 + c] << 8) << 8;
}

static void aStep(struct Opnb* y, unsigned c, const struct OpnbRom* rom) {
	static const uint16_t steps[49] = {
		16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253,
		279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552,
	};
	static const int8_t moves[8] = { -1, -1, -1, -1, 2, 5, 7, 9 };
	if (!y->a[c].playing) {
		y->a[c].level = 0;
		return;
	}
	if (!y->a[c].nibble) {
		// The end is the last 256 bytes that play; only its low 20 bits are compared.
		uint32_t const end = (uint32_t) ((y->aRegister[A_END + c] | y->aRegister[A_END + 8 + c] << 8) + 1) << 8;
		if (!((y->a[c].place ^ end) & 0xFFFFF)) {
			y->a[c].playing = 0, y->a[c].level = 0;
			y->ends |= (uint8_t) (1 << c);
			return;
		}
		y->a[c].byte = y->a[c].place < rom->aSize ? rom->a[y->a[c].place] : 0;
		y->a[c].place = (y->a[c].place + 1) & 0xFFFFFF;
	}
	unsigned const data = y->a[c].nibble ? y->a[c].byte & 15 : y->a[c].byte >> 4;
	y->a[c].nibble ^= 1;
	int32_t const change = (int32_t) (2 * (data & 7) + 1) * steps[y->a[c].step] / 8;
	y->a[c].level = (y->a[c].level + (data & 8 ? -change : change)) & 0xFFF;  // 12 bits, which wrap
	y->a[c].step = within(y->a[c].step + moves[data & 7], 0, 48);
}

static void aAdd(const struct Opnb* y, unsigned c, int32_t out[2]) {
	uint8_t const own = y->aRegister[A_CHANNEL + c];
	int const down = (~own & 0x1F) + (~y->aRegister[A_LEVEL] & 0x3F);
	if (!y->a[c].level || down >= 63) {
		return;
	}
	int32_t const value = (((int16_t) (y->a[c].level << 4) * (15 - (down & 7))) >> (5 + (down >> 3))) & ~3;
	out[0] += own & 0x80 ? value : 0;
	out[1] += own & 0x40 ? value : 0;
}

// --- The channel of any pitch ---

static uint32_t bPlace(const struct Opnb* y, unsigned n) {
	return (uint32_t) (y->bRegister[n] | y->bRegister[n + 1] << 8) << 8;
}
static uint32_t bLast(const struct Opnb* y, unsigned n) {  // the last byte there
	return bPlace(y, n) + 0xFF;
}

static void bStart(struct Opnb* y) {
	bPower(y);
	y->b.playing = 1;
	y->b.place = bPlace(y, B_START);
}

static void bStep(struct Opnb* y, const struct OpnbRom* rom) {
	if (!(y->bRegister[B_CONTROL] & 0x80) || !y->b.playing) {
		y->b.playing = 0;
		return;
	}
	uint32_t const position = y->b.position + (uint32_t) (y->bRegister[B_PITCH] | y->bRegister[B_PITCH + 1] << 8);
	y->b.position = (uint16_t) position;
	if (position < 0x10000) {
		return;
	}
	if (!y->b.nibble) {
		y->b.byte = y->b.place < rom->bSize ? rom->b[y->b.place] : 0;
	}
	unsigned const data = y->b.nibble ? y->b.byte & 15 : y->b.byte >> 4;
	y->b.nibble ^= 1;
	if (!y->b.nibble) {
		if (y->b.place == bLast(y, B_END)) {
			if (y->bRegister[B_CONTROL] & 0x10) {  // again from the start
				bStart(y);
			} else {
				y->b.level = y->b.before = 0;
				y->b.playing = 0, y->b.ended = 1;
				return;
			}
		} else {
			y->b.place = y->b.place == bLast(y, B_LIMIT) ? 0 : (y->b.place + 1) & 0xFFFFFF;
		}
	}
	static const uint8_t scales[8] = { 57, 57, 57, 57, 77, 102, 128, 153 };
	int32_t const change = (int32_t) (2 * (data & 7) + 1) * y->b.step / 8;
	y->b.before = y->b.level;
	y->b.level = within(y->b.level + (data & 8 ? -change : change), -32768, 32767);
	y->b.step = within(y->b.step * scales[data & 7] / 64, 127, 24576);
}

static void bAdd(const struct Opnb* y, int32_t out[2]) {
	if (!(y->b.before | y->b.level)) {
		return;
	}
	// Between its last two values, by how far it is to the next
	int32_t const level = (int32_t) (((int64_t) y->b.before * (0x10000 - y->b.position) + (int64_t) y->b.level * y->b.position) >> 16);
	int32_t const value = (level * y->bRegister[B_LEVEL]) >> 9;
	out[0] += y->bRegister[B_SIDES] & 0x80 ? value : 0;
	out[1] += y->bRegister[B_SIDES] & 0x40 ? value : 0;
}

// --- All of it ---

void opnbClock(struct Opnb* y, const struct OpnbRom* rom, int32_t out[2]) {
	channels = y->six ? 0x3F : 0x36;
	opnbOpnClockWide(&y->fm, out);
	if (!y->fm.envelope.divider) {  // with the FM's envelopes, every third sample
		for (unsigned c = 0; c < 6; c++) {
			aStep(y, c, rom);
		}
	}
	bStep(y, rom);
	// Bit 6 is whether the last channel is at its end, which doesn't show; bit 7 that it changed.
	uint8_t const ended = y->b.ended ? 0x40 : 0;
	if ((ended ^ y->ends) & 0x40) {
		y->ends = (uint8_t) ((y->ends & 0x3F) | ended | ended << 1);
	}
	for (unsigned c = 0; c < 6; c++) {
		aAdd(y, c, out);
	}
	bAdd(y, out);
	out[0] = within(out[0], -32768, 32767), out[1] = within(out[1], -32768, 32767);  // (its DAC, a YM3016, takes 16 bits)
}

static void bWrite(struct Opnb* y, unsigned n, uint8_t data) {
	y->bRegister[n] = data;
	if (n == B_CONTROL) {
		if (data & 0x80) {
			bStart(y);
		} else {
			y->b.ended = 0;
		}
		if (data & 1) {
			bPower(y);
		}
	}
}

static void aWrite(struct Opnb* y, unsigned n, uint8_t data) {
	y->aRegister[n] = data;
	for (unsigned c = 0; c < 6 && n == A_KEYS; c++) {
		if (data >> c & 1) {
			aKey(y, c, !(data & 0x80));
		}
	}
}

static bool addressed(struct Opnb* y, unsigned port, uint8_t data) {  // whether this byte is for a register
	if (!(port & 1)) {
		y->address = (uint16_t) ((port & 2) << 7 | data);
	}
	return port & 1 && (port & 2) << 7 == (y->address & 0x100);  // (else the address was given to the other pair)
}

bool opnbWrite(struct Opnb* y, unsigned port, uint8_t data) {
	if (!addressed(y, port, data)) {
		return true;
	}
	unsigned const n = y->address;
	if (n < 0x10) {
		return n >= 0x0E;  // (it hasn't the two ports)
	}
	if (n < 0x1C) {
		bWrite(y, n & 15, data);
	} else if (n == 0x1C) {
		y->endMask = (uint8_t) (~data & 0xBF);
		y->ends &= (uint8_t) ~(data & 0xBF);
		y->b.ended = data & 0x80 ? 0 : y->b.ended;
	} else if (n >= 0x100 && n < 0x130) {
		aWrite(y, n & 0x3F, data);
	} else if (n >= 0x20) {
		opnbOpnWriteAddress(&y->fm, (uint16_t) n);
		opnbOpnWriteData(&y->fm, data);
	}
	return true;
}

int opnbRead(const struct Opnb* y, unsigned port) {
	switch (port & 3) {
	case 0:
		return opnbOpnReadStatus((struct Opn*) &y->fm) & 3;
	case 1:
		return y->address < 0x0E ? -1 : y->address < 0x10 ? 0xFF : y->address == 0xFF;
	case 2:
		return y->ends & y->endMask;
	default:
		return 0;
	}
}

bool opnbIrq(const struct Opnb* y) {
	return opnbOpnReadStatus((struct Opn*) &y->fm) & 3;
}

void opnbLoaded(struct Opnb* y) {
	opnbOpnLoaded(&y->fm);
	for (unsigned c = 0; c < 6; c++) {
		y->a[c].nibble &= 1, y->a[c].level &= 0xFFF, y->a[c].place &= 0xFFFFFF;
		y->a[c].step = within(y->a[c].step, 0, 48);
	}
	y->b.nibble &= 1, y->b.place &= 0xFFFFFF;
	y->b.level = within(y->b.level, -32768, 32767), y->b.before = within(y->b.before, -32768, 32767);
	y->b.step = within(y->b.step, 127, 24576);
	y->address &= 0x1FF;
}
