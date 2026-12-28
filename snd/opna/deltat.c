/* Copyright (c) Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After ymfm's model of it (ymfm_adpcm.cpp, BSD-3-Clause). */

#include "deltat.h"

#include <string.h>

enum { CONTROL = 0, KIND = 1, START = 2, END = 4, DATA = 8, PITCH = 9, VOLUME = 11, LIMIT = 12 };
enum { RUNS = 0x80, RECORDS = 0x40, OUTSIDE = 0x20, AGAIN = 0x10, RESETS = 0x01 };  // of CONTROL (OUTSIDE: the samples are in its memory)
enum { BYTES = 0x02, ROM = 0x01 };                                                  // of KIND: its memory is 8 bits wide, or a ROM
enum { DRAINS = 0x08, INSIDE_PLAYS = 0x10, WRITES_NOTHING = 0x20, SHOWN = DELTAT_ENDED | DELTAT_READY | DELTAT_PLAYS };  // of status
#define LATCH UINT32_MAX                 // of place: it is taken from START at the next access
enum { STEP_LEAST = 127, STEP_MOST = 24576 };

static int32_t within(int32_t x, int32_t low, int32_t high) {
	return x < low ? low : x > high ? high : x;
}

static uint32_t word(const struct DeltaT* d, unsigned n) {
	return (uint32_t) (d->registers[n] | d->registers[n + 1] << 8);
}

static void change(struct DeltaT* d, unsigned on, unsigned off) {
	d->status = (uint8_t) ((d->status & ~off) | on);
}

static unsigned unit(const struct DeltaT* d) {  // how many bits of an address are below those in the registers
	return d->registers[KIND] & (BYTES | ROM) ? 5 : 2;
}

static void latch(struct DeltaT* d) {
	d->place = d->registers[CONTROL] & OUTSIDE ? word(d, START) << unit(d) : 0;
}

static void append(struct DeltaT* d, uint8_t data) {
	d->waiting |= d->halves <= 6 ? (uint32_t) data << (24 - 4 * d->halves) : 0;
	d->halves = (uint8_t) within(d->halves + 2, 0, 8);
}

static uint32_t take(struct DeltaT* d, unsigned count) {
	uint32_t const result = d->waiting >> (32 - 4 * count);
	d->waiting <<= 4 * count;
	d->halves = (uint8_t) (d->halves > count ? d->halves - count : 0);
	return result;
}

static bool onward(struct DeltaT* d) {   // true at the sample's end
	unsigned const shift = unit(d), mask = (1u << shift) - 1;
	if ((d->place & mask) == mask) {
		if (d->place >> shift == word(d, END)) {
			return true;
		}
		if (d->place >> shift == word(d, LIMIT)) {
			d->place = 0;
			return false;
		}
	}
	d->place = (d->place + 1) & 0xFFFFFF;
	return false;
}

static bool fetch(struct DeltaT* d, const struct DeltaTMemory* m) {
	if (d->place == LATCH) {
		latch(d);
	}
	if (!(d->registers[CONTROL] & OUTSIDE)) {  // the processor brings them
		if (!(d->status & DELTAT_READY)) {
			append(d, d->registers[DATA]);
		}
		change(d, DELTAT_READY, 0);
		return false;
	}
	d->registers[DATA] = d->place < m->size ? m->read[d->place] : 0;
	append(d, d->registers[DATA]);
	return onward(d);
}

void deltaTPower(struct DeltaT* d) {
	memset(d, 0, sizeof(*d));
	d->registers[LIMIT] = d->registers[LIMIT + 1] = 0xFF;
	d->status = DELTAT_READY;
	d->step = STEP_LEAST;
}

void deltaTStep(struct DeltaT* d, const struct DeltaTMemory* m) {
	static const uint8_t scales[8] = { 57, 57, 57, 57, 77, 102, 128, 153 };
	unsigned const control = d->registers[CONTROL];
	if ((control & (RUNS | RECORDS)) != RUNS || !(d->status & INSIDE_PLAYS)) {
		d->before = d->now, d->position = 0;
		change(d, 0, INSIDE_PLAYS);
		return;
	}
	uint32_t const position = d->position + word(d, PITCH);
	d->position = (uint16_t) position;
	if (position < 0x10000) {
		return;
	}
	if (d->halves) {
		unsigned const data = take(d, 1);
		int32_t const by = (int32_t) (2 * (data & 7) + 1) * d->step / 8;
		d->level = within(d->level + (data & 8 ? -by : by), -32768, 32767);
		d->step = within(d->step * scales[data & 7] / 64, STEP_LEAST, STEP_MOST);
		d->before = d->now, d->now = d->level;
		if (!d->halves) {                // its end, or where it begins again
			d->level = 0, d->step = STEP_LEAST;
			change(d, DELTAT_ENDED, control & AGAIN ? 0 : INSIDE_PLAYS);
		}
	}
	if (d->status & INSIDE_PLAYS && d->halves < 3 && fetch(d, m)) {
		take(d, 3);                      // (the last three aren't played)
		if (control & AGAIN) {
			latch(d);
		}
	}
}

int32_t deltaTLevel(const struct DeltaT* d) {
	int32_t const level = (int32_t) (((int64_t) d->before * (0x10000 - d->position) + (int64_t) d->now * d->position) >> 16);
	return level * d->registers[VOLUME] >> 8;
}

static uint8_t memoryRead(struct DeltaT* d, const struct DeltaTMemory* m) {
	if (d->place == LATCH) {
		change(d, 0, DRAINS);
		while (d->halves < 4) {
			append(d, d->registers[DATA]);
		}
	}
	uint8_t const result = (uint8_t) take(d, 2);
	change(d, DELTAT_READY, 0);
	if (!(d->status & DRAINS)) {
		change(d, fetch(d, m) ? DRAINS : 0, 0);
	} else if (!d->halves) {
		change(d, DELTAT_ENDED, DRAINS);
		d->place = LATCH;
		if (d->registers[CONTROL] & AGAIN) {
			append(d, d->registers[DATA]);
			d->place = word(d, START) << unit(d);
			fetch(d, m);
		}
	}
	return result;
}

static void memoryWrite(struct DeltaT* d, const struct DeltaTMemory* m, uint8_t data) {
	if (!(d->status & WRITES_NOTHING)) {
		if (d->place == LATCH) {
			latch(d);
		}
		if (m->write && d->place < m->size) {
			m->write[d->place] = data;
		}
		change(d, DELTAT_READY, 0);
		if (onward(d)) {
			change(d, DELTAT_ENDED | (d->registers[CONTROL] & AGAIN ? WRITES_NOTHING : 0), 0);
			d->place = LATCH;
		}
	}
	if (d->status & WRITES_NOTHING) {
		d->waiting = (uint32_t) data << 16, d->halves = 4;
		memoryRead(d, m);
	}
}

uint8_t deltaTRead(struct DeltaT* d, const struct DeltaTMemory* m, unsigned n) {
	return n == DATA && (d->registers[CONTROL] & (RUNS | RECORDS | OUTSIDE)) == OUTSIDE ? memoryRead(d, m) : 0;
}

void deltaTWrite(struct DeltaT* d, const struct DeltaTMemory* m, unsigned n, uint8_t data) {
	d->registers[n & 15] = data;
	unsigned const control = d->registers[CONTROL];
	if (n == CONTROL && control & RESETS) {
		change(d, DELTAT_READY | (d->status & INSIDE_PLAYS ? DELTAT_ENDED : 0), INSIDE_PLAYS);
	} else if (n == CONTROL) {
		change(d, DELTAT_READY, DELTAT_PLAYS | DRAINS | INSIDE_PLAYS | WRITES_NOTHING);
		d->place = LATCH;                // (START may still be written after this)
		if (control & RUNS) {
			d->waiting = 0, d->halves = 0, d->position = 0;
			d->level = d->now = 0, d->step = STEP_LEAST;
			change(d, DELTAT_PLAYS | INSIDE_PLAYS, DELTAT_ENDED);
		}
	} else if (n == DATA && control & RUNS) {
		change(d, 0, control & (RECORDS | OUTSIDE) ? 0 : DELTAT_READY);
	} else if (n == DATA && (control & (RECORDS | OUTSIDE)) == (RECORDS | OUTSIDE)) {
		memoryWrite(d, m, data);
	} else if (n == DATA) {
		memoryRead(d, m);                // (moves on as a read does)
	}
}

void deltaTLoaded(struct DeltaT* d) {
	d->halves = d->halves > 8 ? 8 : d->halves, d->status &= SHOWN | DRAINS | INSIDE_PLAYS | WRITES_NOTHING;
	d->place = d->place == LATCH ? LATCH : d->place & 0xFFFFFF;
	d->level = within(d->level, -32768, 32767), d->now = within(d->now, -32768, 32767), d->before = within(d->before, -32768, 32767);
	d->step = within(d->step, STEP_LEAST, STEP_MOST);
}
