/* Copyright (c) Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * Its status and interrupts, drums and samples are after ymfm's model of it (ymfm_opn.cpp and ymfm_adpcm.cpp, BSD-3-Clause). */

#include "opna.h"

#include <string.h>

#define OPN_NAME(x) opnaOpn##x
#define OPN_CHANNELS channels
static unsigned channels = 0x3F;  // the last three only where the program asks for them
#define OPN_DAC 0
#define OPN_OPNB 1
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "opn.inc"
#pragma GCC diagnostic pop

enum { KEYS = 0, LEVEL = 1, DRUM = 8 };                                              // of the drums' registers
enum { TIMERS = 0x03, ENDED = 0x04, READY = 0x08, PLAYS = 0x20, FLAGS = 0x1F };      // its status

static int32_t within(int32_t x, int32_t low, int32_t high) {
	return x < low ? low : x > high ? high : x;
}

void opnaPower(struct Opna* y) {
	memset(y, 0, sizeof(*y));
	opnaOpnPower(&y->fm);
	deltaTPower(&y->samples);
	memset(y->drumRegister + DRUM, 0xDF, 6);
	y->asks = 0x1F, y->hides = 0x1C;
}

// --- The drums ---

static const uint16_t bounds[7] = { 0x0000, 0x01C0, 0x0440, 0x1B80, 0x1D00, 0x1F80, 0x2000 };  // of the six in its ROM

static void drumStep(struct Opna* y, unsigned n, const uint8_t* rom) {
	static const uint16_t steps[49] = {
		16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253,
		279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552,
	};
	static const int8_t moves[8] = { -1, -1, -1, -1, 2, 5, 7, 9 };
	if (!y->drums[n].playing) {
		y->drums[n].level = 0;
		return;
	}
	if (!y->drums[n].nibble) {
		if (y->drums[n].place >= bounds[n + 1]) {
			y->drums[n].playing = 0, y->drums[n].level = 0;
			return;
		}
		y->drums[n].byte = rom ? rom[y->drums[n].place] : 0;
		y->drums[n].place++;
	}
	unsigned const data = y->drums[n].nibble ? y->drums[n].byte & 15 : y->drums[n].byte >> 4;
	y->drums[n].nibble ^= 1;
	int32_t const change = (int32_t) (2 * (data & 7) + 1) * steps[y->drums[n].step] / 8;
	y->drums[n].level = rom ? (y->drums[n].level + (data & 8 ? -change : change)) & 0xFFF : 0;  // 12 bits, which wrap
	y->drums[n].step = within(y->drums[n].step + moves[data & 7], 0, 48);
}

static void drumAdd(const struct Opna* y, unsigned n, int32_t out[2]) {
	uint8_t const own = y->drumRegister[DRUM + n];
	int const down = (~own & 0x1F) + (~y->drumRegister[LEVEL] & 0x3F);
	if (!y->drums[n].level || down >= 63) {
		return;
	}
	int32_t const value = (((int16_t) (y->drums[n].level << 4) * (15 - (down & 7))) >> (5 + (down >> 3))) & ~3;
	out[0] += own & 0x80 ? value : 0;
	out[1] += own & 0x40 ? value : 0;
}

static void drumWrite(struct Opna* y, unsigned n, uint8_t data) {
	y->drumRegister[n] = data;
	for (unsigned c = 0; c < 6 && n == KEYS; c++) {
		if (data >> c & 1 && data & 0x80) {
			y->drums[c].playing = 0;     // (its level goes with its next step)
		} else if (data >> c & 1) {
			memset(&y->drums[c], 0, sizeof(y->drums[c]));
			y->drums[c].playing = 1, y->drums[c].place = bounds[c];
		}
	}
}

// --- All of it ---

void opnaClock(struct Opna* y, const struct OpnaMemory* m, int32_t out[2]) {
	channels = y->asks & 0x80 ? 0x3F : 0x07;
	opnaOpnClockWide(&y->fm, out);
	if (!y->fm.envelope.divider) {  // with the FM's envelopes, every third sample; and the last two only with every other of them
		y->half ^= 1;               // (the envelopes' own count skips 0, so it can't say which)
		for (unsigned n = 0; n < (y->half ? 4u : 6u); n++) {
			drumStep(y, n, m->drums);
		}
	}
	deltaTStep(&y->samples, &m->samples);
	for (unsigned n = 0; n < 6; n++) {
		drumAdd(y, n, out);
	}
	int32_t const loud = deltaTLevel(&y->samples) >> 1;
	out[0] = within(out[0] + (y->samples.registers[1] & 0x80 ? loud : 0), -32768, 32767);
	out[1] = within(out[1] + (y->samples.registers[1] & 0x40 ? loud : 0), -32768, 32767);
}

static uint8_t flags(const struct Opna* y) {
	unsigned const s = y->samples.status, timers = opnaOpnReadStatus(&y->fm) & TIMERS;
	unsigned const all = timers | (s & DELTAT_ENDED ? ENDED : 0) | (s & DELTAT_READY ? READY : 0) | (s & DELTAT_PLAYS ? PLAYS : 0);
	return (uint8_t) (all & ~(y->hides & (unsigned) FLAGS));
}

bool opnaWrite(struct Opna* y, const struct OpnaMemory* m, unsigned port, uint8_t data) {
	if (!(port & 1)) {
		y->address = (uint16_t) ((port & 2) << 7 | data);
		if (y->address == 0x2D || y->address == 0x2F || (y->address == 0x2E && !y->divider)) {
			y->divider = (uint8_t) (data - 0x2D);
		}
		return true;
	}
	if ((port & 2) << 7 != (y->address & 0x100)) {
		return true;  // the address was given to the other pair
	}
	unsigned const n = y->address;
	if (n < 0x10) {
		return false;
	} else if (n < 0x20) {
		drumWrite(y, n & 15, data);
	} else if (n == 0x29) {
		y->asks = data;
	} else if (n >= 0x100 && n < 0x110) {
		deltaTWrite(&y->samples, &m->samples, n & 15, data);
	} else if (n == 0x110 && data & 0x80) {
		y->fm.timerA.line = 0, y->fm.timerB.line = 0;
		y->samples.status &= (uint8_t) ~(DELTAT_ENDED | DELTAT_PLAYS);
	} else if (n == 0x110) {
		y->hides = data;
	} else {
		opnaOpnWriteAddress(&y->fm, (uint16_t) n);
		opnaOpnWriteData(&y->fm, data);
	}
	return true;
}

int opnaRead(struct Opna* y, const struct OpnaMemory* m, unsigned port) {
	switch (port & 3) {
	case 0: return opnaOpnReadStatus(&y->fm) & TIMERS;
	case 1: return y->address < 0x10 ? -1 : y->address == 0xFF;
	case 2: return flags(y);
	default: return (y->address & 0xFF) < 0x10 ? deltaTRead(&y->samples, &m->samples, y->address & 15) : 0;
	}
}

bool opnaIrq(const struct Opna* y) {
	return flags(y) & y->asks & FLAGS;
}

void opnaLoaded(struct Opna* y) {
	opnaOpnLoaded(&y->fm);
	deltaTLoaded(&y->samples);
	for (unsigned n = 0; n < 6; n++) {
		y->drums[n].nibble &= 1, y->drums[n].level &= 0xFFF, y->drums[n].step = within(y->drums[n].step, 0, 48);
		y->drums[n].place = y->drums[n].place < OPNA_DRUMS ? y->drums[n].place : OPNA_DRUMS;
	}
	y->divider = y->divider < 3 ? y->divider : 0;
	y->half &= 1;
	y->address &= 0x1FF;
}
