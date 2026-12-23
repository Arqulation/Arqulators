/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// opmlockstep seed samples: the OPM (snd/opm) beside ymfm's YM2151 (opmymfm.cpp), both given the same
// register writes at the same clocks: any registers at random, or voices, notes, tempos and LFOs as music
// has them. Every sample, and the status, the IRQ line and the pins after it, must be the same. A second
// OPM runs from write to write in one go and must play the same and end in the same state. It prints what
// the writes reached and how many samples were compared, and fails at the first that differs. With --bench
// in place of the seed, what a sample costs each.
#define _POSIX_C_SOURCE 200809L
#include "opm.h"

static unsigned hookIrq, hookPins;
#define OPM_NAME(x) testOpm##x
#define OPM_IRQ(y, level) (hookIrq = (level))
#define OPM_CT(y, pins) (hookPins = (pins))
#include "opm.inc"
#define OPM_NAME(x) blockOpm##x
#include "opm.inc"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void ymfmPower(void);
void ymfmReset(void);
void ymfmWrite(unsigned address, unsigned data);
unsigned ymfmRun(unsigned clocks, int16_t* out);
unsigned ymfmStatus(void);
unsigned ymfmIrq(void);
unsigned ymfmPins(void);
int64_t ymfmGenerate(unsigned samples);

static struct Opm chip, block;
static uint64_t compared, fuzzRandom;

// What was reached: samples with a channel of each algorithm to be heard, and so on
static struct {
	uint64_t algorithms[8], waveforms[4], noise, csm, flags[2], irq, sound, writes, loads;
} reached;

static uint32_t next(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static void differs(const char* what, int ours, int theirs) {
	printf("Sample %llu: %s %d, ymfm's %d\n", (unsigned long long) compared, what, ours, theirs);
	exit(1);
}

static void run(uint32_t clocks) {
	static int16_t whole[2 * 0x10000];
	uint32_t const many = blockOpmRun(&block, clocks, whole);
	const int16_t* w = whole;
	uint32_t count = 0;
	while (clocks) {
		int16_t ours[2] = {0}, theirs[2] = {0};
		// To the end of a sample, or somewhere in it
		uint32_t step = 64 - chip.part;
		if (next() % 4 == 0) {
			step = 1 + next() % step;
		}
		step = step < clocks ? step : clocks;
		clocks -= step;
		// (What the first says ahead of time is held to what is so then.)
		unsigned const ahead = testOpmStatus(&chip, step), line = testOpmIrq(&chip, step);
		uint32_t const irq = testOpmNextIrq(&chip);
		if (line != (irq <= step)) {
			differs("NextIrq", (int) irq, (int) step);
		}
		unsigned const made = testOpmRun(&chip, step, ours), wanted = ymfmRun(step, theirs);
		if (made != wanted) {
			differs("samples", (int) made, (int) wanted);
		}
		if (ours[0] != theirs[0]) {
			differs("left", ours[0], theirs[0]);
		}
		if (ours[1] != theirs[1]) {
			differs("right", ours[1], theirs[1]);
		}
		unsigned const status = testOpmStatus(&chip, 0);
		if (status != ymfmStatus()) {
			differs("status", (int) status, (int) ymfmStatus());
		}
		if (ahead != status || line != ymfmIrq()) {
			differs("status ahead", (int) (ahead | line << 8), (int) (status | ymfmIrq() << 8));
		}
		if (testOpmIrq(&chip, 0) != ymfmIrq() || hookIrq != ymfmIrq()) {
			differs("IRQ", (int) hookIrq, (int) ymfmIrq());
		}
		if (testOpmPins(&chip) != ymfmPins() || hookPins != ymfmPins()) {
			differs("pins", (int) hookPins, (int) ymfmPins());
		}
		reached.csm += chip.csm;
		if (made) {
			if (w[0] != ours[0] || w[1] != ours[1]) {
				differs("sample in a block", w[0], ours[0]);
			}
			w += 2;
			++count;
			++compared;
			for (unsigned channel = 0; channel < 8; ++channel) {
				reached.algorithms[chip.regs[0x20 + channel] & 7] += chip.active >> channel & 1;
			}
			reached.waveforms[chip.regs[0x1b] & 3] += (chip.regs[0x19] | chip.regs[0x1a]) & 0x7f ? 1 : 0;
			reached.noise += chip.regs[0x0f] >> 7 && chip.active & 0x80;
			reached.flags[0] += chip.status & 1;
			reached.flags[1] += chip.status >> 1;
			reached.irq += ymfmIrq();
			reached.sound += ours[0] || ours[1];
		}
	}
	if (many != count || memcmp(&chip, &block, sizeof chip)) {
		differs("the state after a block of", (int) many, (int) count);
	}
}

static void store(unsigned address, unsigned data) {
	testOpmAddress(&chip, (uint8_t) address);
	testOpmWrite(&chip, (uint8_t) data);
	blockOpmAddress(&block, (uint8_t) address);
	blockOpmWrite(&block, (uint8_t) data);
	ymfmWrite(address, data & 0xff);
	++reached.writes;
	if (next() % 64 == 0) {
		// A state taken and put back must change nothing.
		struct Opm const saved = chip;
		testOpmLoaded(&chip);
		if (memcmp(&saved, &chip, sizeof chip)) {
			differs("Loaded changed the state at", (int) address, (int) address);
		}
		++reached.loads;
	}
}

static void power(void) {
	ymfmPower();
	testOpmPower(&chip);
	blockOpmPower(&block);
	hookIrq = hookPins = 0;
}

// Any registers at all, at a pace that changes
static void anything(uint64_t samples) {
	uint64_t const end = compared + samples;
	unsigned pace = 0, keys = 0;
	while (compared < end) {
		if (next() % 256 == 0) {
			pace = next() % 14;
			keys = next() % 4;
		}
		uint32_t const r = next();
		unsigned const kind = r % 8;
		if (kind < keys) {
			store(0x08, next() >> 8 & 0xff);
		} else if (kind < 6) {
			store(0x20 + (r >> 8) % 0xe0, next() >> 8 & 0xff);
		} else {
			unsigned const address = r >> 8 & 0x1f;
			if (address != 0x01 || !(r >> 16 & 7)) {
				store(address, next() >> 8 & 0xff);
			}
		}
		if (next() % 20000 == 0) {
			ymfmReset();
			testOpmReset(&chip);
			blockOpmReset(&block);
		}
		if (next() % 4) {
			run(next() % (64u << pace));
		}
	}
}

static unsigned from(unsigned low, unsigned high) {
	return low + (next() >> 4) % (high - low + 1);
}

static void voice(unsigned channel) {
	unsigned const algorithm = from(0, 7);
	unsigned const carriers = algorithm < 4 ? 8 : algorithm == 4 ? 12 : algorithm < 7 ? 14 : 15;
	store(0x20 + channel, from(0, 9) ? from(1, 3) << 6 | from(0, 7) << 3 | algorithm : algorithm);
	store(0x38 + channel, from(0, 1) ? from(0, 7) << 4 | from(0, 3) : 0);
	for (unsigned slot = 0; slot < 4; ++slot) {
		unsigned const at = 8 * slot + channel;
		store(0x40 + at, from(0, 7) << 4 | from(0, from(0, 3) ? 4 : 15));
		store(0x60 + at, carriers >> slot & 1 ? from(0, 40) : from(10, 90));
		store(0x80 + at, from(0, 3) << 6 | from(from(0, 7) ? 14 : 0, 31));
		store(0xa0 + at, from(0, 3) / 3 << 7 | from(0, from(0, 3) ? 18 : 31));
		store(0xc0 + at, (from(0, 3) ? 0 : from(0, 3)) << 6 | from(0, from(0, 3) ? 12 : 31));
		store(0xe0 + at, from(0, 15) << 4 | from(2, 15));
	}
}

// Notes on a tempo from the timers, as a sound program plays them: it waits for a flag or the IRQ, clears
// it, and writes a run of registers a few clocks apart.
static void music(uint64_t samples) {
	uint64_t const end = compared + samples;
	unsigned lengths[8], mode;
	bool const csm = from(0, 3) == 0, b = from(0, 1);
	power();
	for (unsigned channel = 0; channel < 8; ++channel) {
		voice(channel);
		lengths[channel] = from(1, 20);
	}
	store(0x10, from(csm ? 200 : 0, 250));
	store(0x11, from(0, 3));
	store(0x12, from(180, 250));
	store(0x18, from(0, 1) ? from(180, 230) : from(0, 255));
	store(0x19, from(0, 127));
	store(0x19, 0x80 | from(0, 127));
	store(0x1b, from(0, 255));
	store(0x0f, from(0, 2) ? 0 : 0x80 | from(0, 31));
	mode = 0x0f | csm << 7;
	store(0x14, mode | 0x30);
	while (compared < end) {
		// (The flag is looked for as a program would, by the status port, or awaited.)
		unsigned const flag = b ? 2 : 1;
		if (from(0, 1)) {
			while (!(testOpmStatus(&chip, 0) & flag)) {
				run(from(20, 400));
			}
		} else {
			while (!(testOpmStatus(&chip, 0) & flag)) {
				uint32_t const wait = testOpmNextTimer(&chip);
				run(wait);
			}
		}
		run(from(30, 300));
		store(0x14, mode | 0x10 << b);
		for (unsigned channel = 0; channel < 8; ++channel) {
			if (--lengths[channel]) {
				if (lengths[channel] == 1) {
					run(from(70, 200));
					store(0x08, channel);
				}
				continue;
			}
			lengths[channel] = from(0, 9) ? from(2, 24) : from(100, 400);
			if (from(0, 11) == 0) {
				voice(channel);
			}
			run(from(70, 200));
			store(0x28 + channel, from(1, 6) << 4 | from(0, 15));
			run(from(70, 200));
			store(0x30 + channel, from(0, 63) << 2);
			run(from(70, 200));
			store(0x08, (from(0, 7) ? 15 : from(0, 15)) << 3 | channel);
		}
		if (from(0, 63) == 0) {
			store(0x18, from(0, 255));
			store(0x1b, from(0, 255));
		}
		if (from(0, 63) == 0) {
			store(0x19, from(0, 255));
		}
		if (from(0, 127) == 0) {
			store(0x0f, from(0, 1) << 7 | from(0, 31));
		}
		if (from(0, 255) == 0) {
			// A silence: everything let go for a while
			for (unsigned channel = 0; channel < 8; ++channel) {
				store(0x08, channel);
			}
			run(from(100000, 2000000));
		}
	}
}

static double seconds(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double) now.tv_sec + (double) now.tv_nsec / 1e9;
}

static void bench(const char* what, bool notes, bool lfo, unsigned size, uint64_t count) {
	static int16_t out[2 * 64];
	power();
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
	double best[2] = {1e9, 1e9};
	int64_t sum[2] = {0};
	for (unsigned round = 0; round < 6; ++round) {
		// (Each has its own turn, from the same place.)
		double const start = seconds();
		for (uint64_t n = 0; n < count; n += size) {
			if (notes && n % 8192 == 0) {
				for (unsigned key = 0; key < 2; ++key) {
					for (unsigned channel = 0; channel < 8; ++channel) {
						testOpmAddress(&chip, 8);
						testOpmWrite(&chip, (uint8_t) (key * 0x78 | channel));
					}
					testOpmSamples(&chip, size, out);
				}
			}
			testOpmSamples(&chip, size, out);
			sum[0] += out[0] + out[2 * size - 1];
		}
		double const middle = seconds();
		for (uint64_t n = 0; n < count; n += size) {
			if (notes && n % 8192 == 0) {
				for (unsigned key = 0; key < 2; ++key) {
					for (unsigned channel = 0; channel < 8; ++channel) {
						ymfmWrite(8, key * 0x78 | channel);
					}
					ymfmGenerate(size);
				}
			}
			sum[1] += ymfmGenerate(size);
		}
		double const end = seconds();
		best[0] = middle - start < best[0] ? middle - start : best[0];
		best[1] = end - middle < best[1] ? end - middle : best[1];
	}
	printf("%-24s %2u at a time: %6.1f ns a sample, ymfm %6.1f%s\n", what, size, best[0] * 1e9 / (double) count,
		best[1] * 1e9 / (double) count, sum[0] == sum[1] ? "" : " (not the same sound)");
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	uint64_t const count = strtoull(argv[2], NULL, 10);
	if (!strcmp(argv[1], "--bench")) {
		for (unsigned size = 64; size; size = size == 64 ? 8 : size == 8 ? 1 : 0) {
			bench("eight channels", true, false, size, count);
			bench("eight channels, the LFO", true, true, size, count);
			bench("idle", false, false, size, count);
		}
		return 0;
	}
	fuzzRandom = strtoull(argv[1], NULL, 10);
	uint64_t random = 0;
	power();
	while (compared < count) {
		uint64_t const start = compared;
		power();
		anything(count / 16 < 200000 ? count / 16 : 200000);
		random += compared - start;
		music(count / 16 < 200000 ? count / 16 : 200000);
	}
	printf("algorithms");
	for (unsigned n = 0; n < 8; ++n) {
		printf(" %llu", (unsigned long long) reached.algorithms[n]);
	}
	printf("\nLFO waveforms");
	for (unsigned n = 0; n < 4; ++n) {
		printf(" %llu", (unsigned long long) reached.waveforms[n]);
	}
	printf("\nnoise %llu, CSM keys %llu, timer A's flag %llu, B's %llu, IRQ %llu, sound %llu\n", (unsigned long long) reached.noise,
		(unsigned long long) reached.csm, (unsigned long long) reached.flags[0], (unsigned long long) reached.flags[1],
		(unsigned long long) reached.irq, (unsigned long long) reached.sound);
	printf("%llu writes, %llu states put back\n", (unsigned long long) reached.writes, (unsigned long long) reached.loads);
	printf("%llu samples the same as ymfm's (%llu of random registers, %llu of music)\n", (unsigned long long) compared,
		(unsigned long long) random, (unsigned long long) (compared - random));
	return 0;
}
