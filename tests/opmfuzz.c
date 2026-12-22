/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// opmfuzz seed samples: the OPM (snd/opm) given random register writes at random clocks, printing a hash of
// what it played, its status and its IRQ line at each write. With --bench in place of the seed, what a sample
// costs: eight channels playing, the same with the LFO, and the chip idle, in blocks of 64 and one by one.
#define _POSIX_C_SOURCE 200809L
#include "opm.h"

#define OPM_NAME(x) fuzzOpm##x
#include "opm.inc"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint64_t fuzzRandom;
static struct Opm chip;

static uint32_t next(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static void store(unsigned address, unsigned data) {
	fuzzOpmAddress(&chip, (uint8_t) address);
	fuzzOpmWrite(&chip, (uint8_t) data);
}

static void bench(const char* what, bool notes, bool lfo, unsigned block, uint64_t count) {
	static int16_t out[2 * 64];
	fuzzOpmPower(&chip);
	for (unsigned channel = 0; notes && channel < 8; ++channel) {
		store(0x20 + channel, 0xc0 | (channel * 3 & 7) << 3 | channel);
		store(0x28 + channel, 0x30 + 5 * channel);
		store(0x38 + channel, lfo ? 0x32 : 0);
		for (unsigned slot = 0; slot < 32; slot += 8) {
			store(0x40 + slot + channel, 0x11 + slot / 8);
			store(0x60 + slot + channel, 0x10);
			store(0x80 + slot + channel, 0x1c);
			store(0xa0 + slot + channel, lfo ? 0x88 : 0x08);
			store(0xc0 + slot + channel, 0x04);
			store(0xe0 + slot + channel, 0x26);
		}
	}
	if (lfo) {
		store(0x18, 0xc8);
		store(0x19, 0x7f);
		store(0x19, 0xff);
		store(0x1b, 2);
	}
	int64_t sum = 0;
	struct timespec from, to;
	clock_gettime(CLOCK_MONOTONIC, &from);
	for (uint64_t n = 0; n < count; n += block) {
		if (notes && n % 8192 == 0) {
			// A new note for each, so that none is left silent
			for (unsigned channel = 0; channel < 8; ++channel) {
				store(0x08, channel);
			}
			fuzzOpmSamples(&chip, 1, out);
			for (unsigned channel = 0; channel < 8; ++channel) {
				store(0x08, 0x78 | channel);
			}
		}
		fuzzOpmSamples(&chip, block, out);
		sum += out[0] + out[2 * block - 1];
	}
	clock_gettime(CLOCK_MONOTONIC, &to);
	printf("%s, %u at a time: %.1f ns a sample (sum %lld)\n", what, block,
		((double) (to.tv_sec - from.tv_sec) * 1e9 + (double) (to.tv_nsec - from.tv_nsec)) / (double) count, (long long) sum);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	uint64_t const count = strtoull(argv[2], NULL, 10);
	if (!strcmp(argv[1], "--bench")) {
		for (unsigned block = 64; block; block = block == 64 ? 1 : 0) {
			bench("eight channels", true, false, block, count);
			bench("with the LFO", true, true, block, count);
			bench("idle", false, false, block, count);
		}
		return 0;
	}
	fuzzRandom = strtoull(argv[1], NULL, 10);
	uint64_t hash = 14695981039346656037ull;
	uint64_t made = 0, told = 0;
	fuzzOpmPower(&chip);
	while (made < count) {
		static int16_t out[2 * 256];
		uint32_t const r = next();
		uint32_t const samples = fuzzOpmRun(&chip, r % 16 ? r >> 4 & 0xfff : r >> 4 & 0x3fff, out);
		for (uint32_t n = 0; n < 2 * samples; ++n) {
			hash = (hash ^ (uint16_t) out[n]) * 1099511628211ull;
		}
		made += samples;
		hash = (hash ^ (fuzzOpmStatus(&chip, next() & 0xffff) | fuzzOpmIrq(&chip, 0) << 8)) * 1099511628211ull;
		// Mostly the channels' and the keys, sometimes any; the test register seldom; now and then a restart.
		uint32_t const a = next();
		unsigned const address = a % 4 == 0 ? 0x08 : a % 4 == 1 ? a >> 8 & 0x1f : 0x20 + (a >> 8) % 0xe0;
		if (address != 0x01 || !(a >> 20 & 7)) {
			store(address, next() >> 4 & 0xff);
		}
		if (r % 50021 == 7) {
			fuzzOpmReset(&chip);
		}
		if (made / 100000 != told || made >= count) {
			told = made / 100000;
			printf("%llu %d %016llx\n", (unsigned long long) made, samples ? out[0] : 0, (unsigned long long) hash);
		}
	}
	return 0;
}
