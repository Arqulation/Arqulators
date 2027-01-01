/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 6522 VIA (io/m6522): m6522test <seed> <rounds>. Its timers' times by the data sheet; then, between random
// accesses and control line changes, a run of cycles taken at once against the same taken one at a time (the chip and
// what its pins did must match), and random states brought into range by Loaded, which must change nothing in a state
// the chip saved.

#include "m6522.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The machine: a history of what the pins did, each with the cycle it did it
struct Pins {
	uint64_t now, history;
	uint8_t a, b;
};

static void pinMoved(struct Pins* p, unsigned pin, unsigned value, int at) {
	p->history = (p->history ^ (pin << 8 | value) ^ (p->now + (uint64_t) at) << 16) * 1099511628211ull;
}

#define M6522_NAME(x) via##x
#define M6522_BUS struct Pins
#define M6522_PORT_A_IN(m) ((m)->a)
#define M6522_PORT_B_IN(m) ((m)->b)
#define M6522_PORT_A_OUT(m, v, at) pinMoved(m, 0, v, at)
#define M6522_PORT_B_OUT(m, v, at) pinMoved(m, 1, v, at)
#define M6522_CA2_OUT(m, l, at) pinMoved(m, 2, l, at)
#define M6522_CB1_OUT(m, l, at) pinMoved(m, 3, l, at)
#define M6522_CB2_OUT(m, l, at) pinMoved(m, 4, l, at)
#include "m6522.inc"

static uint64_t state;

static uint32_t rnd(void) {
	state ^= state << 13;
	state ^= state >> 7;
	state ^= state << 17;
	return (uint32_t) (state >> 16);
}

static int failed(const char* what, unsigned round) {
	printf("%s, round %u\n", what, round);
	return 1;
}

// Cycles until the interrupt, up to a limit
static int untilIrq(struct Pins* p, struct M6522* v, int limit) {
	int n = 0;
	while (!viaIrq(v) && n < limit) {
		viaRun(p, v, 1);
		n++;
	}
	return n;
}

static int timers(void) {
	struct Pins p = { 0 };
	struct M6522 v;
	viaPower(&v);
	viaReset(&p, &v);
	viaWrite(&p, &v, 14, 0xE0);
	// Timer 1 once: N + 2 cycles, and not again
	viaWrite(&p, &v, 4, 0x34);
	viaWrite(&p, &v, 5, 0x12);
	if (untilIrq(&p, &v, 100000) != 0x1234 + 2) {
		return failed("timer 1", 0);
	}
	viaRead(&p, &v, 4);
	if (viaIrq(&v) || untilIrq(&p, &v, 100000) != 100000) {
		return failed("timer 1 again", 0);
	}
	// Free-running, every N + 2
	viaWrite(&p, &v, 11, 0x40);
	viaWrite(&p, &v, 5, 0x01);
	for (int i = 0; i < 4; i++) {
		if (untilIrq(&p, &v, 100000) != 0x134 + 2) {
			return failed("timer 1 free-running", (unsigned) i);
		}
		viaWrite(&p, &v, 13, 0x40);
	}
	// Timer 2 once
	viaWrite(&p, &v, 14, 0x40);
	viaWrite(&p, &v, 8, 0x10);
	viaWrite(&p, &v, 9, 0x02);
	if (untilIrq(&p, &v, 100000) != 0x210 + 2) {
		return failed("timer 2", 0);
	}
	return 0;
}

// Shifting in under timer 2, 14 cycles a bit: writes 43 cycles apart find the first one's shift still on its way, twice, and it goes on with
// the byte as it is then: two ones are left to come after the third write, and the fourth starts another eight
static int shifts(void) {
	struct Pins p = { 0 };
	struct M6522 v;
	memset(&v, 0, sizeof(v));
	viaPower(&v);
	viaWrite(&p, &v, 11, 1 << 2);
	viaWrite(&p, &v, 8, 5);
	viaWrite(&p, &v, 9, 0x40);
	for (unsigned n = 0; n < 4; n++) {
		viaWrite(&p, &v, 10, 0x69);
		viaRun(&p, &v, n < 2 ? 43 : 2000);
		if (n >= 2 && v.sr != (n == 2 ? 0xA7 : 0xFF)) {
			return failed("a shift written to on its way", n);
		}
	}
	// Out under phase 2 a bit takes two cycles: eight cycles in, a read leaves four to come and a write starts eight new ones
	for (unsigned n = 0; n < 2; n++) {
		viaReset(&p, &v);
		viaWrite(&p, &v, 11, 6 << 2);
		viaWrite(&p, &v, 14, 0x84);
		viaWrite(&p, &v, 10, 0x55);
		viaRun(&p, &v, 8);
		if (n) {
			viaWrite(&p, &v, 10, 0x55);
		} else {
			viaRead(&p, &v, 10);
		}
		if (untilIrq(&p, &v, 100) != (n ? 17 : 9)) {
			return failed("an access amid a shift under phase 2", n);
		}
	}
	return 0;
}

int main(int argc, char** argv) {
	if (argc != 3) {
		fprintf(stderr, "usage: m6522test <seed> <rounds>\n");
		return 2;
	}
	state = strtoull(argv[1], NULL, 10) * 0x9E3779B97F4A7C15ull | 1;
	unsigned const rounds = (unsigned) strtoul(argv[2], NULL, 10);
	if (timers() || shifts()) {
		return 1;
	}
	struct Pins p[2] = { { 0 } };
	struct M6522 v[2];
	memset(v, 0, sizeof(v));
	viaPower(&v[0]);
	v[1] = v[0];
	for (unsigned round = 0; round < rounds; round++) {
		unsigned const what = rnd() % 8, reg = rnd() & 15, level = rnd() & 1;
		// Short timers more often than long ones, so that they time out
		uint8_t const value = (uint8_t) ((reg == 5 || reg == 7 || reg == 9) && rnd() % 4 ? rnd() % 3 : rnd());
		int const cycles = (int) (rnd() % 4 ? rnd() % 40 : rnd() % 3000);
		uint8_t const a = (uint8_t) rnd(), b = (uint8_t) rnd();
		uint8_t got[2] = { 0, 0 };
		for (int i = 0; i < 2; i++) {
			p[i].a = a;
			p[i].b = b;
			switch (what) {
			case 0: viaInCa1(&p[i], &v[i], level); break;
			case 1: viaInCa2(&p[i], &v[i], level); break;
			case 2: viaInCb1(&p[i], &v[i], level); break;
			case 3: viaInCb2(&p[i], &v[i], level); break;
			case 4: case 5: got[i] = viaRead(&p[i], &v[i], reg); break;
			default: viaWrite(&p[i], &v[i], reg, value); break;
			}
		}
		if (got[0] != got[1]) {
			return failed("a read differs", round);
		}
		viaRun(&p[0], &v[0], cycles);
		p[0].now += (uint64_t) cycles;
		for (int i = 0; i < cycles; i++) {
			viaRun(&p[1], &v[1], 1);
			p[1].now++;
		}
		if (memcmp(&v[0], &v[1], sizeof(v[0])) || p[0].history != p[1].history) {
			return failed("a run at once differs", round);
		}
		struct M6522 loaded = v[0];
		viaLoaded(&loaded);
		if (memcmp(&loaded, &v[0], sizeof(loaded))) {
			return failed("Loaded changed a state the chip saved", round);
		}
		uint8_t bytes[sizeof(struct M6522)];
		for (size_t i = 0; i < sizeof(bytes); i++) {
			bytes[i] = (uint8_t) rnd();
		}
		memcpy(&loaded, bytes, sizeof(bytes));
		viaLoaded(&loaded);
		struct M6522 const once = loaded;
		viaLoaded(&loaded);
		if (memcmp(&once, &loaded, sizeof(loaded))) {
			return failed("Loaded twice differs", round);
		}
		struct Pins other = { 0 };
		viaRun(&other, &loaded, cycles);
		if (loaded.srEdges > 16) {
			return failed("a random state", round);
		}
	}
	printf("%u rounds the same\n", rounds);
	return 0;
}
