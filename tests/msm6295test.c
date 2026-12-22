/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// msm6295test seed samples: the MSM6295 (snd/msm6295) on a made-up sample ROM (msm6295play.h). First what
// can be worked out by hand: the step sizes, the volumes, a sample's length, its status, stops, a voice
// that is already playing, entries that aren't played, both dividers. Then random commands for so many
// samples, printing a hash of what it played, which has to be the same made one sample at a time, after a
// copy that went through Loaded, and with MSM6295_FINE once its fractions are dropped. With --bench in
// place of the seed, what a sample costs.
#define _POSIX_C_SOURCE 200809L
#include "msm6295.h"
#include "msm6295play.h"

#define MSM6295_NAME(x) oki##x
#define MSM6295_BUS void
#define MSM6295_ROM(m, s, a) (okiRom[okiBank][a])
#include "msm6295.inc"

#define MSM6295_NAME(x) fine##x
#define MSM6295_BUS void
#define MSM6295_ROM(m, s, a) (okiRom[okiBank][a])
#define MSM6295_FINE 1
#include "msm6295.inc"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static struct Msm6295 chip;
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

static void play(unsigned entry, unsigned voices, unsigned volume) {
	okiWrite(NULL, &chip, (uint8_t) (0x80 | entry));
	okiWrite(NULL, &chip, (uint8_t) (voices << 4 | volume));
}

// Entry n of the table, and its bytes
static void entry(unsigned n, uint32_t first, uint32_t last) {
	uint8_t const bytes[6] = { (uint8_t) (first >> 16), (uint8_t) (first >> 8), (uint8_t) first,
		(uint8_t) (last >> 16), (uint8_t) (last >> 8), (uint8_t) last };
	memcpy(okiRom[0] + n * 8, bytes, sizeof bytes);
}

static void byHand(void) {
	static int32_t out[1000], other[1000];
	for (int step = 0; step < 49; step++) {
		int const size = (int) floor(16 * pow(1.1, step));
		for (int n = 0; n < 16; n++) {
			int const add = size / 8 + (n & 1 ? size / 4 : 0) + (n & 2 ? size / 2 : 0) + (n & 4 ? size : 0);
			check(msm6295Adds[step][n] == (n & 8 ? -add : add), "Step %d, nibble %d: %d", step, n, msm6295Adds[step][n]);
		}
	}
	// 9 bytes of +7, whose first nibbles add 30, 63, 136, 293 and 631 (15/8 of 16, 34, 73, 157 and 337, a part
	// at a time), then more than there is room for
	memset(okiRom[0], 0, sizeof okiRom[0]);
	entry(0, 0x1000, 0x1008);
	entry(1, 0x2000, 0x2000);
	entry(2, 0x2001, 0x2000);
	entry(127, 0xFFFFFE, 0xFFFFFF);  // 18 bits count
	memset(okiRom[0] + 0x1000, 0x77, 9);
	okiRom[0][0x3FFFE] = 0x7F;
	static const int first[6] = { 30, 93, 229, 522, 1153, 2047 };
	static const int volumes[16] = { 32, 22, 16, 11, 8, 6, 4, 3, 2 };
	for (unsigned volume = 0; volume < 16; volume++) {
		okiPower(&chip, true);
		play(0, 1, volume);
		check(okiRead(&chip) == 0xF1, "Status %02x with voice 0 playing", okiRead(&chip));
		bool const sounds = okiRun(NULL, &chip, out, 17);
		check(sounds == (volume < 9), "Volume %u: Run says %d", volume, sounds);
		check(okiRead(&chip) == 0xF1, "Volume %u: ended early", volume);
		okiRun(NULL, &chip, out + 17, 3);
		check(okiRead(&chip) == 0xF0, "Volume %u: 18 nibbles took longer", volume);
		for (unsigned n = 0; n < 6; n++) {
			check(out[n] == first[n] * volumes[volume] / 32, "Volume %u, sample %u: %d", volume, n, out[n]);
		}
		check(out[18] == 0 && out[19] == 0, "Volume %u: a level after its end", volume);
	}
	okiPower(&chip, true);
	play(127, 8, 0);
	check(okiRead(&chip) == 0xF8, "Entry 127 isn't playing");
	okiRun(NULL, &chip, out, 5);
	check(out[0] == 30 && out[1] == 30 - 63 && okiRead(&chip) == 0xF0, "Entry 127, at the ROM's end: %d, %d", out[0], out[1]);
	play(1, 1, 0);
	play(2, 1, 0);
	check(okiRead(&chip) == 0xF0, "A sample that ends where it starts or before is playing");
	// Four voices are the sum, one started again goes on, and a stop is for the voices it names
	play(0, 15, 0);
	okiRun(NULL, &chip, out, 6);
	check(out[5] == 4 * 2047, "Four voices: %d", out[5]);
	play(0, 15, 0);
	okiWrite(NULL, &chip, 0x28);
	check(okiRead(&chip) == 0xFA, "Voices 0 and 2 stopped: %02x", okiRead(&chip));
	okiRun(NULL, &chip, out, 1);
	check(out[0] == 2 * 2047, "Two voices left: %d", out[0]);
	okiReset(&chip);
	check(!okiRun(NULL, &chip, out, 3) && !out[0] && okiRead(&chip) == 0xF0, "Not silent after a reset");
	check(okiDivider(&chip) == 132, "Pin 7 high: %u", okiDivider(&chip));
	okiPin7(&chip, false);
	check(okiDivider(&chip) == 165, "Pin 7 low: %u", okiDivider(&chip));
	// With the fractions
	struct Msm6295 fine;
	for (unsigned volume = 0; volume < 16; volume++) {
		finePower(&fine, false);
		okiPower(&chip, false);
		play(0, 2, volume);
		fineWrite(NULL, &fine, 0x80);
		fineWrite(NULL, &fine, (uint8_t) (0x20 | volume));
		fineRun(NULL, &fine, other, 20);
		okiRun(NULL, &chip, out, 20);
		for (unsigned n = 0; n < 20; n++) {
			check(other[n] / 32 == out[n] && (n > 5 || other[n] == first[n] * volumes[volume]), "Volume %u, sample %u with its fraction: %d",
				volume, n, other[n]);
		}
	}
	check(!memcmp(&fine, &chip, sizeof chip), "The states with and without fractions differ");
}

static double seconds(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec + (double) t.tv_nsec * 1e-9;
}

static void bench(const char* what, unsigned voices, uint32_t block, uint64_t count) {
	static int32_t out[1024];
	int64_t sum = 0;
	okiPower(&chip, true);
	double const from = seconds();
	for (uint64_t n = 0; n < count; n += block) {
		if (voices && okiRead(&chip) != (0xF0 | voices)) {
			play((unsigned) (n >> 10) & 127, voices, 0);
		}
		okiRun(NULL, &chip, out, block);
		sum += out[block - 1];
	}
	printf("%s, %u at a time: %.2f ns a sample (sum %lld)\n", what, block, (seconds() - from) * 1e9 / (double) count, (long long) sum);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	uint64_t const count = strtoull(argv[2], NULL, 10);
	if (!strcmp(argv[1], "--bench")) {
		makeOkiRom();
		for (unsigned n = 0; n < 128; n++) {
			entry(n, 0x400 + n * 0x700, 0x400 + n * 0x700 + 0x2000);
		}
		bench("four voices", 15, 256, count);
		bench("four voices", 15, 1, count);
		bench("one voice", 1, 256, count);
		bench("silence", 0, 256, count);
		bench("silence", 0, 1, count);
		return 0;
	}
	byHand();
	playRandom = strtoull(argv[1], NULL, 10);
	makeOkiRom();
	uint64_t hash = 14695981039346656037ull;
	struct Msm6295 single, copy;
	okiPower(&chip, true);
	single = chip;
	for (uint64_t made = 0; made < count;) {
		uint32_t const r = next();
		uint8_t bytes[2];
		unsigned const commands = okiCommand(bytes);
		for (unsigned n = 0; n < commands; n++) {
			okiWrite(NULL, &chip, bytes[n]);
			okiWrite(NULL, &single, bytes[n]);
		}
		if (r % 64 == 1) {
			okiBank ^= 1;
		} else if (r % 64 == 2) {
			okiPin7(&chip, r >> 8 & 1);
			okiPin7(&single, r >> 8 & 1);
		} else if (r % 512 == 3) {
			okiReset(&chip);
			okiReset(&single);
		}
		if (r % 16 == 4) {
			copy = chip;
			okiLoaded(&copy);
			check(!memcmp(&copy, &chip, sizeof chip), "Loaded changed a state the chip saved, at %llu", (unsigned long long) made);
			memset(&chip, 0xA5, sizeof chip);
			chip = copy;
		}
		int32_t out[1000];
		uint32_t n = next() % (r % 8 ? 200 : 1000);
		n = n < count - made ? n : (uint32_t) (count - made);
		okiRun(NULL, &chip, out, n);
		for (uint32_t k = 0; k < n; k++) {
			int32_t one;
			okiRun(NULL, &single, &one, 1);
			check(one == out[k], "Sample %llu alone is %d, not %d", (unsigned long long) (made + k), one, out[k]);
			hash = (hash ^ (uint16_t) out[k]) * 1099511628211ull;
		}
		check(!memcmp(&single, &chip, sizeof chip), "The states differ at %llu", (unsigned long long) made);
		hash = (hash ^ okiRead(&chip) ^ okiDivider(&chip) << 8) * 1099511628211ull;
		made += n;
	}
	printf("%u failures, %llu samples, hash %016llx\n", failures, (unsigned long long) count, (unsigned long long) hash);
	return failures ? 1 : 0;
}
