/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// ayskip seed count: the AY-3-8910 (snd/ay8910), or with AY8910_8914 the AY-3-8914, checking Skip against
// Step. Two chips get the same random register writes; between them one takes a run of steps with Skip and
// the other the same number with Step, which must leave the two the same, each Step giving the levels
// Levels gave before the run for the channels Skip was given. Prints how many steps Skip took of those
// asked for, and returns 1 at the first difference.
#include "ay8910.h"

#define AY8910_NAME(x) fuzzAy##x
#include "ay8910.inc"

#include <stdio.h>
#include <stdlib.h>

static uint64_t fuzzRandom;

static uint32_t next(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static bool same(const struct Ay8910* a, const struct Ay8910* b) {
	return !memcmp(a->regs, b->regs, sizeof(a->regs)) && !memcmp(a->toneCount, b->toneCount, sizeof(a->toneCount)) &&
		a->toneOut == b->toneOut && a->noiseShift == b->noiseShift && a->noiseCount == b->noiseCount &&
		a->noiseHalf == b->noiseHalf && a->envelopeCount == b->envelopeCount && a->envelopeHalf == b->envelopeHalf &&
		a->envelopeStep == b->envelopeStep && a->envelopeAttack == b->envelopeAttack &&
		a->envelopeHolding == b->envelopeHolding;
}

// A register's value: periods mostly short so that their ends come often, sometimes anything
static uint8_t value(int r) {
	uint32_t const v = next();
	switch (r) {
	case 0: case 2: case 4: case 11: return (uint8_t) (v % 4 ? v >> 8 & 0x3F : v >> 8);
	case 1: case 3: case 5: case 12: return (uint8_t) (v % 8 ? 0 : v >> 8);
	case 7: return (uint8_t) (v >> 8);
	default: return (uint8_t) (v >> 8);
	}
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	fuzzRandom = strtoull(argv[1], NULL, 10);
	uint64_t const count = strtoull(argv[2], NULL, 10);
	uint64_t asked = 0, skipped = 0;
	static struct Ay8910 a, b;
	fuzzAyPower(&a);
	fuzzAyPower(&b);
	for (uint64_t n = 0; n < count; n++) {
		uint32_t const r = next();
		if (r % 3 == 0) {
			int const reg = (int) (next() % 14);
			uint8_t const v = value(reg);
			fuzzAyStore(&a, reg, v);
			fuzzAyStore(&b, reg, v);
		}
		unsigned const steps = r >> 8 & 1 ? 1 + next() % 40 : 1 + next() % 4000, channels = next() % 8;
		uint8_t before[3], level[3];
		fuzzAyLevels(&a, before);
		unsigned const took = fuzzAySkip(&a, steps, channels);
		if (took > steps) {
			printf("%llu: took %u of %u steps\n", (unsigned long long) n, took, steps);
			return 1;
		}
		for (unsigned i = 0; i < took; i++) {
			fuzzAyStep(&b, level);
			for (int c = 0; c < 3; c++) {
				if ((channels >> c & 1) && level[c] != before[c]) {
					printf("%llu: channel %d's level %u at step %u of %u, not %u\n", (unsigned long long) n, c,
						level[c], i + 1, took, before[c]);
					return 1;
				}
			}
		}
		if (!same(&a, &b)) {
			printf("%llu: the chips differ after %u steps\n", (unsigned long long) n, took);
			return 1;
		}
		asked += steps;
		skipped += took;
		// And a step of each, as a machine takes when Skip takes none
		uint8_t other[3];
		fuzzAyStep(&a, level);
		fuzzAyStep(&b, other);
		if (memcmp(level, other, 3) || !same(&a, &b)) {
			printf("%llu: the chips differ after a step\n", (unsigned long long) n);
			return 1;
		}
	}
	printf("%llu runs: Skip took %llu of %llu steps\n", (unsigned long long) count, (unsigned long long) skipped,
		(unsigned long long) asked);
	return 0;
}
