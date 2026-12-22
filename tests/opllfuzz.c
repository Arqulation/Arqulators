/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// opllfuzz seed samples: the OPLL (snd/opll) as a YM2413, or built with OPLL_VRC7 as the VRC7's, given
// random register writes between samples, printing a hash of what it played. With --bench in place of the
// seed, what a sample costs, with nine (or six) voices playing and with the rhythm mode.
#define _POSIX_C_SOURCE 200809L
#include "opll.h"

#define OPLL_NAME(x) fuzzOpll##x
#ifdef OPLL_VRC7
#define OPLL_ROM opllRomVrc7
#define OPLL_VOICES 6
#endif
#include "opll.inc"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint64_t fuzzRandom;
static struct Opll chip;

static uint32_t next(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static void store(unsigned address, unsigned data) {
	fuzzOpllAddress(&chip, (uint8_t) address);
	fuzzOpllWrite(&chip, (uint8_t) data);
}

static void bench(const char* what, bool rhythm, uint64_t count) {
	fuzzOpllPower(&chip);
	for (unsigned voice = 0; voice < 9; ++voice) {
		store(0x10 + voice, 0x40 + 19 * voice);
		store(0x30 + voice, (voice + 1) << 4);
		store(0x20 + voice, 0x10 | (voice % 4 + 2) << 1);
	}
	if (rhythm) {
		store(0x0e, 0x3f);
	}
	int64_t sum = 0;
	struct timespec from, to;
	clock_gettime(CLOCK_MONOTONIC, &from);
	for (uint64_t n = 0; n < count; ++n) {
		if (n % 8192 == 0) {
			// A new note for each, so that none is left silent
			for (unsigned voice = 0; voice < 9; ++voice) {
				store(0x20 + voice, (voice % 4 + 2) << 1);
				store(0x20 + voice, 0x10 | (voice % 4 + 2) << 1);
			}
			if (rhythm) {
				store(0x0e, 0x20);
				store(0x0e, 0x3f);
			}
		}
		sum += fuzzOpllClock(&chip);
	}
	clock_gettime(CLOCK_MONOTONIC, &to);
	printf("%s: %.1f ns a sample (sum %lld)\n", what,
		((double) (to.tv_sec - from.tv_sec) * 1e9 + (double) (to.tv_nsec - from.tv_nsec)) / (double) count, (long long) sum);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	uint64_t const count = strtoull(argv[2], NULL, 10);
	if (!strcmp(argv[1], "--bench")) {
		bench("voices", false, count);
		bench("rhythm", true, count);
		return 0;
	}
	fuzzRandom = strtoull(argv[1], NULL, 10);
	uint64_t hash = 14695981039346656037ull;
	fuzzOpllPower(&chip);
	for (uint64_t n = 0; n < count; ++n) {
		uint32_t const r = next();
		if (r % 32 == 0) {
			// Mostly the registers that exist, sometimes any, the test register seldom; now and then a restart.
			uint32_t const a = next();
			unsigned const address = a % 16 ? (a >> 8) % 0x39 : a >> 8 & 0xff;
			if (address != 0x0f || a >> 20 & 1) {
				store(address, next() >> 4 & 0xff);
			}
		}
		if (r % 500000 == 7) {
			fuzzOpllPower(&chip);
		}
		if (n % 4096 == 0) {
			store(0x0f, 0);
		}
		int const out = fuzzOpllClock(&chip);
		hash = (hash ^ (uint16_t) out) * 1099511628211ull;
		if ((n + 1) % 100000 == 0 || n + 1 == count) {
			printf("%llu %d %016llx\n", (unsigned long long) (n + 1), out, (unsigned long long) hash);
		}
	}
	return 0;
}
