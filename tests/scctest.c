/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// scctest [seed rounds]: the SCC (snd/scc) run in stretches of random length against the same chip stepped
// one clock at a time by a plain model here, with random writes between; its registers' addresses and the
// waves read back; and random bytes as a save state, brought into range by Loaded and run on.
#include "scc.h"

#include <stdio.h>
#include <stdlib.h>

#define SCC_NAME(x) test##x
#include "scc.inc"

static uint32_t seed = 1;
static uint32_t rnd(void) {
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed;
}

#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)

// One clock by the description in scc.inc
static int32_t clockOnce(struct Scc* s) {
	int32_t sum = 0;
	for (int n = 0; n < SCC_CHANNELS; n++) {
		if (s->keys >> n & 1) {
			int const product = s->wave[n][s->position[n]] * s->volume[n];
			sum += product >= 0 ? product / 16 : -((15 - product) / 16);
		}
		unsigned const period = s->test & 2 ? s->period[n] & 0xFF : s->test & 1 ? s->period[n] >> 8 : s->period[n];
		if (period >= 9 && ++s->count[n] > period) {
			s->count[n] = 0;
			s->position[n] = (s->position[n] + 1) % 32;
		}
	}
	return sum;
}

int main(int argc, char** argv) {
	seed = argc > 1 ? (uint32_t) strtoul(argv[1], NULL, 0) | 1 : 1;
	int const rounds = argc > 2 ? atoi(argv[2]) : 20000;
	struct Scc a, b;
	testPower(&a);
	// The waves: the fourth's bytes are the fifth's, and the registers read as nothing driven
	for (unsigned i = 0; i < 0x80; i++) {
		testWrite(&a, i, (uint8_t) (i * 3));
	}
	for (unsigned i = 0; i < 0x80; i++) {
		CHECK(testRead(&a, i) == (uint8_t) (i * 3));
	}
	CHECK(!memcmp(a.wave[3], a.wave[4], 32));
	testWrite(&a, 0x82, 0x34), testWrite(&a, 0x93, 0xF5);
	CHECK(a.period[1] == 0x534);
	testWrite(&a, 0x8E, 0xFA), testWrite(&a, 0x9F, 0xFF);
	CHECK(a.volume[4] == 10 && a.keys == 31);
	CHECK(testRead(&a, 0x82) == 0xFF && testRead(&a, 0xC0) == 0xFF);
	// A full-scale square of 16 steps up and 16 down: its sum over one turn, and its position after it
	testPower(&a);
	for (unsigned i = 0; i < 32; i++) {
		testWrite(&a, i, i < 16 ? 127 : 0);
	}
	testWrite(&a, 0x80, 99), testWrite(&a, 0x8F, 1);
	CHECK(testRun(&a, 3200) == 16 * 100 * (127 * 15 / 16) && a.position[0] == 0 && a.count[0] == 0);
	// The SCC-I's two layouts: five waves of its own, or the fourth written to the fifth too; the test register
	for (int own = 0; own < 2; own++) {
		testPower(&a);
		for (unsigned i = 0; i < 0xA0; i++) {
			if (own || i < 0x80) {
				testWriteI(&a, i, (uint8_t) (i * 3), own);
			}
		}
		unsigned const rest = own ? 0xA0 : 0x80;
		testWriteI(&a, rest + 8, 0x34, own), testWriteI(&a, rest + 0x19, 0x12, own);
		testWriteI(&a, rest + 14, 7, own), testWriteI(&a, rest + 15, 0x10, own);
		CHECK(a.period[4] == 0x234 && a.volume[4] == 7 && a.keys == 0x10);
		CHECK(testReadI(&a, 0x65, own) == (uint8_t) (0x65 * 3));
		CHECK(testReadI(&a, own ? 0x85 : 0xA5, own) == (uint8_t) ((own ? 0x85 : 0x65) * 3) && testReadI(&a, own ? 0xA5 : 0x85, own) == 0xFF);
		testWriteI(&a, 0xC3, 0xC0, own);
		a.position[1] = 2;
		testWriteI(&a, 0x20, 99, own);
		CHECK(a.test == 0x40 && testReadI(&a, 0x20, own) == (uint8_t) (0x22 * 3));
	}
	testPower(&a);
	b = a;
	for (int r = 0; r < rounds; r++) {
		for (unsigned w = rnd() % 4; w; w--) {
			unsigned const address = rnd() % 8 ? rnd() % 0xA0 : 0xE0;
			// (The test register's cuts leave a count past its period: the model isn't asked about those)
			uint8_t const data = address == 0xE0 ? (uint8_t) (rnd() & 0xE0) : (uint8_t) rnd();
			testWrite(&a, address, data), testWrite(&b, address, data);
		}
		uint32_t const clocks = rnd() % 700;
		int32_t sum = 0;
		for (uint32_t i = 0; i < clocks; i++) {
			sum += clockOnce(&b);
		}
		CHECK(testRun(&a, clocks) == sum && !memcmp(&a, &b, sizeof(a)));
		testLoaded(&a);
		CHECK(!memcmp(&a, &b, sizeof(a)));
	}
	for (int r = 0; r < rounds; r++) {
		for (size_t i = 0; i < sizeof(a); i++) {
			((uint8_t*) &a)[i] = (uint8_t) rnd();
		}
		testLoaded(&a);
		int32_t const sum = testRun(&a, 1000);
		CHECK(sum >= -640 * 1000 && sum <= 635 * 1000);
	}
	puts("scc: all passed");
	return 0;
}
