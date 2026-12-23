/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// qsoundtest seed samples: QSound (snd/qsound) on a made-up sample ROM and DSP program ROM (qsoundplay.h).
// First what can be worked out by hand: the ready flag through the program's start, a voice's level through
// its volumes and delays, its loop, its bank's place. Then registers as a sound program writes them for so
// many samples, and again with any values at all, printing a hash of what each played, which has to be the
// same made one sample at a time, and after a copy that went through Loaded. With --bench in place of the
// seed, what a sample costs.
#define _POSIX_C_SOURCE 200809L
#include "qsound.h"
#include "qsoundplay.h"

#define QSOUND_NAME(x) q##x
#define QSOUND_BUS void
#define QSOUND_ROM(m, s, a) (qsoundRom[(a) & 0xFFFFF])
#define QSOUND_DSP_ROM(m, s, a) (qsoundDsp[a])
#include "qsound.inc"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static struct Qsound chip;
static unsigned failures, checks;

static void check(bool ok, const char* format, ...) {
	checks++;
	if (!ok && failures++ < 40) {
		va_list a;
		va_start(a, format);
		vprintf(format, a);
		va_end(a);
		putchar('\n');
	}
}

static void store(unsigned address, unsigned data) {
	qWrite(&chip, 0, (uint8_t) (data >> 8));
	qWrite(&chip, 1, (uint8_t) data);
	qWrite(&chip, 2, (uint8_t) address);
}

static void byHand(void) {
	static int16_t out[2000];
	check(60000000 / QSOUND_DIVIDER == 24038, "The rate");
	memset(qsoundRom, 0, sizeof qsoundRom);
	memset(qsoundDsp, 0, sizeof qsoundDsp);
	qPower(&chip);
	// Three samples of start, one for the filters, then it plays; a register takes it a sample
	for (unsigned n = 0; n < 5; n++) {
		check(qRead(&chip) == 0, "Ready after %u samples", n);
		qRun(NULL, &chip, out, 1);
	}
	check(qRead(&chip) == 0x80, "Not ready after 5 samples");
	store(0x94, 0x1234);  // (no register's there)
	check(qRead(&chip) == 0, "Ready right after a register");
	qRun(NULL, &chip, out, 1);
	check(qRead(&chip) == 0x80, "Not ready a sample after a register");
	// A voice of one level, all of it to the left's dry side and half to the right's: -(level * volume), as
	// the program has it, after the dry sides' delays of 46 and 48 samples and their volumes, $3FFF of $4000
	qsoundDsp[0x120] = 0xC000;             // -1, in 16384ths
	qsoundDsp[0x120 + 196] = 0xE000;       // -1/2
	memset(qsoundRom + 0x50000, 0x40, 16);
	store(1 << 3, 5);                      // voice 2's bank
	store(2 << 3 | 1, 0);
	store(2 << 3 | 5, 16);
	store(2 << 3 | 4, 16);
	store(2 << 3 | 2, 0x1000);
	store(2 << 3 | 6, 0x4000);
	qRun(NULL, &chip, out, 60);
	check(out[2 * 45] == 0 && out[2 * 46] == 0x3FFF && out[2 * 59] == 0x3FFF, "Left: %d, %d, %d", out[2 * 45], out[2 * 46], out[2 * 59]);
	check(out[2 * 47 + 1] == 0 && out[2 * 48 + 1] == 0x2000 && out[2 * 59 + 1] == 0x2000, "Right: %d, %d, %d", out[2 * 47 + 1],
		out[2 * 48 + 1], out[2 * 59 + 1]);
	check(chip.voices[2].address == 60 % 16, "The voice is at %d after 60 samples, not 12", chip.voices[2].address);
	// Silent, it moves on
	store(2 << 3 | 6, 0);
	qRun(NULL, &chip, out, 100);
	check(chip.voices[2].address == 160 % 16 && out[2 * 99] == 0, "Silent, the voice is at %d", chip.voices[2].address);
	// The wet side: a filter that passes the newest input (its last tap -1 of 32768, times 4 and the upper 16
	// bits: 8192 for half), with no delay
	qsoundDsp[0x120] = 0;
	qsoundDsp[0x120 + 98] = 0xC000;
	qsoundDsp[0xD53 + 95 + 94] = 0xE000;
	store(0xE3, 0x039);
	qRun(NULL, &chip, out, 10);
	store(2 << 3 | 6, 0x4000);
	qRun(NULL, &chip, out, 1);
	check(out[0] == 0x2000, "The left's wet side: %d", out[0]);
	// An echo of one line: what goes in comes back at its length, over two samples
	qPower(&chip);
	qRun(NULL, &chip, out, 5);
	memset(qsoundRom + 0x50000, 0, 16);
	qsoundRom[0x50000] = 0x40;
	qsoundDsp[0x120] = qsoundDsp[0x120 + 98] = 0;
	store(1 << 3, 5);
	store(2 << 3 | 5, 0x7FFF);
	store(0xBA + 2, 0x4000);
	store(0xD9, 0x554 + 100);
	store(2 << 3 | 6, 0x4000);
	qRun(NULL, &chip, out, 1);
	store(2 << 3 | 6, 0);
	qRun(NULL, &chip, out + 2, 200);
	unsigned first = 0;
	while (first < 200 && !out[2 * first]) {
		first++;
	}
	check(first == 146 && out[2 * 146] == 0x2000 && out[2 * 147] == 0x2000 && out[2 * 148] == 0, "The echo at %u: %d, %d, %d", first,
		out[2 * 146], out[2 * 147], out[2 * 148]);
}

static double seconds(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec + (double) t.tv_nsec * 1e-9;
}

static void bench(const char* what, unsigned voices, bool second, uint32_t block, uint64_t count) {
	static int16_t out[2048];
	int64_t sum = 0;
	qPower(&chip);
	if (second) {
		qRun(NULL, &chip, out, 5);
		store(0xE3, 0x61A);
	}
	qRun(NULL, &chip, out, 20);
	for (unsigned n = 0; n < voices; n++) {
		store(((n + 15) & 15) << 3, n);
		store(n << 3 | 1, n * 0x400);
		store(n << 3 | 2, 0x600 + n * 0x100);
		store(n << 3 | 4, 0x1234);
		store(n << 3 | 5, 0x4000);
		store(n << 3 | 6, 0x800);
		store(0x80 | n, 0x110 + 2 * n);
		store(0xBA + n, 0x200);
	}
	for (unsigned n = 0; voices && n < 3; n++) {
		store(0xCB + 4 * n, 0xFFFF);
		store(0xCD + 4 * n, 0x2000);
		store(0xD6 + n, 1);
	}
	double const from = seconds();
	for (uint64_t n = 0; n < count; n += block) {
		qRun(NULL, &chip, out, block);
		sum += out[2 * (block - 1)];
	}
	printf("%s, %s mode, %u at a time: %.1f ns a sample (sum %lld)\n", what, second ? "second" : "first", block,
		(seconds() - from) * 1e9 / (double) count, (long long) sum);
}

static void fuzz(bool wild, uint64_t count) {
	uint64_t hash = 14695981039346656037ull;
	struct Qsound single, copy;
	makeQsoundRoms(wild);
	qPower(&chip);
	single = chip;
	for (uint64_t made = 0; made < count;) {
		uint32_t const r = playNext();
		struct QsoundCommand c[8];
		unsigned const commands = qsoundCommands(c, wild);
		for (unsigned n = 0; n < commands; n++) {
			store(c[n].address, c[n].data);
			qRegister(&single, c[n].address, c[n].data);
			single.data = c[n].data;
		}
		if (r % 4096 == 3) {
			qReset(&chip);
			qReset(&single);
		}
		if (r % 16 == 4) {
			copy = chip;
			qLoaded(&copy);
			check(!memcmp(&copy, &chip, sizeof chip), "Loaded changed a state the chip saved, at %llu", (unsigned long long) made);
			memset(&chip, 0xA5, sizeof chip);
			chip = copy;
		}
		int16_t out[2 * 1000];
		uint32_t n = playNext() % (r % 8 ? 100 : 1000);
		n = n < count - made ? n : (uint32_t) (count - made);
		qRun(NULL, &chip, out, n);
		for (uint32_t k = 0; k < n; k++) {
			int16_t one[2];
			qRun(NULL, &single, one, 1);
			check(one[0] == out[2 * k] && one[1] == out[2 * k + 1], "Sample %llu alone is %d, %d, not %d, %d", (unsigned long long) (made + k),
				one[0], one[1], out[2 * k], out[2 * k + 1]);
			hash = (hash ^ (uint16_t) out[2 * k]) * 1099511628211ull;
			hash = (hash ^ (uint16_t) out[2 * k + 1]) * 1099511628211ull;
		}
		check(!memcmp(&single, &chip, sizeof chip), "The states differ at %llu", (unsigned long long) made);
		hash = (hash ^ qRead(&chip)) * 1099511628211ull;
		made += n;
	}
	printf("%s: %u failures, %llu samples, hash %016llx\n", wild ? "wild" : "plain", failures, (unsigned long long) count,
		(unsigned long long) hash);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	uint64_t const count = strtoull(argv[2], NULL, 10);
	if (!strcmp(argv[1], "--bench")) {
		playRandom = 1;
		makeQsoundRoms(false);
		bench("All voices", 16, false, 256, count);
		bench("All voices", 16, true, 256, count);
		bench("Four voices", 4, false, 256, count);
		bench("Idle", 0, false, 256, count);
		bench("Idle", 0, true, 256, count);
		bench("All voices", 16, false, 1, count / 8);
		bench("Idle", 0, false, 1, count / 8);
		return 0;
	}
	playRandom = strtoull(argv[1], NULL, 10);
	byHand();
	fuzz(false, count);
	fuzz(true, count);
	return failures ? 1 : 0;
}
