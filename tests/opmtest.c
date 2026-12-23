/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// opmtest: the OPM (snd/opm) against the YM2151 Application Manual's plain rules (the timers' periods and
// flags, the IRQ line, the state after a reset, which operators each algorithm sends out, the two sides, the
// notes' and the LFO's frequencies, the total level's steps), and the busy flag, the CSM mode and the DAC's
// format as opm.inc has them. Then that a chip run in blocks plays as one run a few clocks at a time does,
// and that one copied partway plays on the same. It prints each failure and fails if there is one.
#include "opm.h"

static unsigned irqs, pins;
static int line;
#define OPM_NAME(x) test##x
#define OPM_IRQ(y, level) (line = (level), ++irqs)
#define OPM_CT(y, level) (pins = (level))
#include "opm.inc"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static struct Opm chip;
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
	testAddress(&chip, (uint8_t) address);
	testWrite(&chip, (uint8_t) data);
}

static int16_t out[2 * 0x10000];

static void run(uint32_t clocks) {
	while (clocks) {
		uint32_t const step = clocks < 0x100000 ? clocks : 0x100000;
		testRun(&chip, step, out);
		clocks -= step;
	}
}

// The highest level of each side over some samples
static void loudest(uint32_t samples, int most[2]) {
	testSamples(&chip, samples, out);
	most[0] = most[1] = 0;
	for (uint32_t n = 0; n < 2 * samples; ++n) {
		int const level = abs(out[n]);
		most[n & 1] = level > most[n & 1] ? level : most[n & 1];
	}
}

// Channel 0 with every operator at a level of its own, held once keyed
static void plain(unsigned control, const uint8_t levels[4]) {
	testPower(&chip);
	store(0x20, control);
	store(0x28, 0x4a);
	for (unsigned slot = 0; slot < 4; ++slot) {
		store(0x40 + 8 * slot, 0x01);
		store(0x60 + 8 * slot, levels[slot]);
		store(0x80 + 8 * slot, 0x1f);
		store(0xe0 + 8 * slot, 0x0f);
	}
	store(0x08, 0x78);
}

static void timers(void) {
	static const unsigned values[] = {0, 1, 2, 3, 200, 511, 512, 1000, 1020, 1021, 1022, 1023};
	for (unsigned n = 0; n < sizeof values / sizeof *values; ++n) {
		unsigned const value = values[n];
		// Timer A: 64 * (1024 - TA) clocks, from wherever in a sample it starts
		testPower(&chip);
		run(64 * n + 7 * n);
		store(0x10, value >> 2);
		store(0x11, value & 3);
		store(0x14, 0x05);
		uint32_t const period = 64 * (1024 - value);
		check(testNextTimer(&chip) == period && testNextIrq(&chip) == period, "Timer A at %u: %u clocks, not %u", value,
			(unsigned) testNextTimer(&chip), (unsigned) period);
		check(!(testStatus(&chip, period - 1) & 3) && (testStatus(&chip, period) & 3) == 1, "Timer A's flag at %u", value);
		irqs = 0;
		run(period - 1);
		check(!(testStatus(&chip, 0) & 3) && !testIrq(&chip, 0) && !irqs, "Timer A at %u was early", value);
		run(1);
		check((testStatus(&chip, 0) & 3) == 1 && testIrq(&chip, 0) && irqs == 1 && line == 1, "Timer A at %u was late", value);
		check(testNextTimer(&chip) == period && testNextIrq(&chip) == 0, "Timer A at %u didn't go on", value);
		store(0x14, 0x15);
		check(!(testStatus(&chip, 0) & 3) && !testIrq(&chip, 0) && irqs == 2 && line == 0, "Timer A's flag wasn't reset");
		check(testNextTimer(&chip) == period, "A write restarted timer A");
		// Timer B: 1024 * (256 - TB), less what its divider had counted
		unsigned const slow = value & 0xff;
		testPower(&chip);
		run(64 * 16 * 3);
		store(0x12, slow);
		store(0x14, 0x0a);
		check(testNextIrq(&chip) == 1024 * (256 - slow), "Timer B at %u: %u clocks", slow, (unsigned) testNextIrq(&chip));
		run(1024 * (256 - slow));
		check((testStatus(&chip, 0) & 3) == 2, "Timer B at %u was late", slow);
		store(0x14, 0x00);
		check((testStatus(&chip, 0) & 3) == 2 && testNextTimer(&chip) == UINT32_MAX, "Timer B's flag went without a reset");
		run(64 * 5);
		store(0x14, 0x2a);
		check(testNextTimer(&chip) == 1024 * (256 - slow) - 64 * 5, "Timer B's divider started again");
	}
	// Loaded but not enabled, they run and set no flag.
	testPower(&chip);
	store(0x10, 0xff);
	store(0x12, 0xff);
	store(0x14, 0x03);
	check(testNextTimer(&chip) != UINT32_MAX && testNextIrq(&chip) == UINT32_MAX, "A timer not enabled asks for an IRQ");
	run(100000);
	check(!(testStatus(&chip, 1000000) & 3), "A timer not enabled set its flag");
}

static void busy(void) {
	testPower(&chip);
	testAddress(&chip, 0x20);
	check(testStatus(&chip, 0) == 0, "An address made it busy");
	testWrite(&chip, 0);
	check(testStatus(&chip, 0) == 0x80 && testStatus(&chip, 63) == 0x80 && testStatus(&chip, 64) == 0, "Busy isn't 64 clocks");
	run(63);
	check(testStatus(&chip, 0) == 0x80, "Busy was short");
	run(1);
	check(testStatus(&chip, 0) == 0, "Busy was long");
}

static void reset(void) {
	int most[2];
	static const uint8_t levels[4] = {0, 0, 0, 0};
	plain(0xc7, levels);
	store(0x1b, 0xc0);
	check(testPins(&chip) == 3 && pins == 3, "CT1 and CT2");
	store(0x10, 0xff);
	store(0x14, 0x0f);
	run(10000);
	check(testIrq(&chip, 0), "No IRQ before the reset");
	testReset(&chip);
	check(testPins(&chip) == 0 && pins == 0, "CT1 and CT2 after a reset");
	check(!testIrq(&chip, 0) && line == 0 && !(testStatus(&chip, 0) & 3), "The IRQ after a reset");
	check(testNextTimer(&chip) == UINT32_MAX, "A timer after a reset");
	loudest(1000, most);
	check(!most[0] && !most[1], "A sound after a reset");
}

// The operators M1, M2, C1 and C2 each algorithm sends out, and to which side
static void algorithms(void) {
	static const uint8_t carriers[8] = {8, 8, 8, 8, 12, 14, 14, 15};
	for (unsigned algorithm = 0; algorithm < 8; ++algorithm) {
		for (unsigned slot = 0; slot < 4; ++slot) {
			uint8_t levels[4] = {127, 127, 127, 127};
			levels[slot] = 0;
			for (unsigned sides = 0; sides < 4; ++sides) {
				int most[2];
				plain(sides << 6 | algorithm, levels);
				loudest(500, most);
				for (unsigned side = 0; side < 2; ++side) {
					bool const heard = carriers[algorithm] >> slot & 1 && sides >> side & 1;
					check(heard ? most[side] > 8000 : !most[side], "Algorithm %u, operator %u, sides %u: %d", algorithm, slot, sides,
						most[side]);
				}
			}
		}
	}
	// 0.75 dB a step of the total level
	int full[2];
	static const uint8_t none[4] = {127, 127, 127, 0};
	plain(0xc7, none);
	loudest(2000, full);
	for (unsigned level = 1; level < 64; ++level) {
		int most[2];
		uint8_t const levels[4] = {127, 127, 127, (uint8_t) level};
		plain(0xc7, levels);
		loudest(2000, most);
		double const wanted = full[0] * pow(10, -0.75 * level / 20);
		check(fabs(most[0] - wanted) < wanted * 0.01 + 8, "Total level %u: %d, not %.0f", level, most[0], wanted);
	}
}

// Rises through zero in a second at 3.579545 MHz
static double pitch(void) {
	static const unsigned samples = 0x10000;
	testSamples(&chip, samples, out);
	unsigned rises = 0, first = 0, last = 0;
	for (unsigned n = 1; n < samples; ++n) {
		if (out[2 * n - 2] < 0 && out[2 * n] >= 0) {
			first = rises++ ? first : n;
			last = n;
		}
	}
	return rises < 2 ? 0 : (rises - 1) * (3579545.0 / 64) / (last - first);
}

static void notes(void) {
	// The key code's notes, C# to C, and A at 440 Hz in octave 4
	static const uint8_t codes[12] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14};
	static const uint8_t levels[4] = {127, 127, 127, 0};
	plain(0xc7, levels);
	for (unsigned octave = 2; octave < 7; ++octave) {
		for (unsigned note = 0; note < 12; ++note) {
			store(0x28, octave << 4 | codes[note]);
			double const wanted = 440 * pow(2, (int) octave - 4 + ((int) note - 8) / 12.0), is = pitch();
			check(fabs(is - wanted) < wanted * 0.0015, "Octave %u, code %u: %.2f Hz, not %.2f", octave, codes[note], is, wanted);
		}
	}
	store(0x28, 0x4a);
	for (unsigned multiple = 0; multiple < 16; ++multiple) {
		store(0x58, multiple);
		double const wanted = multiple ? 440 * multiple : 220, is = pitch();
		check(fabs(is - wanted) < wanted * 0.0015, "MUL %u: %.2f Hz, not %.2f", multiple, is, wanted);
	}
	// DT2's ratios: 1, 1.41, 1.57 and 1.73
	static const double coarse[4] = {1, 1.41, 1.57, 1.73};
	store(0x58, 1);
	for (unsigned n = 0; n < 4; ++n) {
		store(0xd8, n << 6);
		double const is = pitch() / 440;
		check(fabs(is - coarse[n]) < 0.006, "DT2 %u: %.3f, not %.2f", n, is, coarse[n]);
	}
	// The LFO: 0.0008 Hz to 52.9 Hz
	testPower(&chip);
	store(0x18, 0xff);
	unsigned turns = 0;
	for (unsigned n = 0; n < 559304; ++n) {
		uint32_t const before = chip.lfo;
		testSamples(&chip, 1, out);
		turns += chip.lfo < before;
	}
	check(turns == 529, "The LFO's fastest: %.1f Hz, not 52.9", turns / 10.0);
}

static void csm(void) {
	static const uint8_t levels[4] = {127, 127, 127, 0};
	int most[2];
	plain(0xc7, levels);
	store(0x08, 0x00);
	run(64 * 100);
	loudest(200, most);
	check(!most[0], "A sound before the CSM mode's key");
	store(0x10, 0xf0);  // every 64 samples
	store(0x14, 0x81);
	loudest(64, most);
	check(!most[0], "The CSM mode's key was early");
	loudest(64, most);
	check(most[0] > 8000 && most[1] > 8000, "The CSM mode didn't key");
}

static uint32_t randomState = 1;

static uint32_t next(void) {
	randomState = randomState * 1103515245 + 12345;
	return randomState >> 8;
}

static void other(struct Opm* y, unsigned address, unsigned data) {
	testAddress(y, (uint8_t) address);
	testWrite(y, (uint8_t) data);
}

// Blocks against a few clocks at a time, a copy put back partway, and the DAC's 10 bits
static void states(void) {
	static int16_t pieces[2 * 0x1000];
	for (unsigned round = 0; round < 40; ++round) {
		testPower(&chip);
		struct Opm small = chip, copy = chip;
		bool same = true, plays = true, bits = true;
		for (unsigned n = 0; n < 2000; ++n) {
			unsigned const address = next() % 3 ? 0x20 + next() % 0xe0 : next() % 2 ? 0x08 : 0x10 + next() % 0x10, data = next() & 0xff;
			store(address, data);
			other(&small, address, data);
			other(&copy, address, data);
			uint32_t const clocks = next() % (n % 50 ? 0x1000 : 0x20000);
			uint32_t const made = testRun(&chip, clocks, out);
			uint32_t done = 0;
			for (uint32_t left = clocks; left;) {
				uint32_t step = 1 + next() % 150;
				step = step < left ? step : left;
				done += testRun(&small, step, pieces + 2 * done);
				left -= step;
			}
			same = same && done == made && !memcmp(out, pieces, 4 * made) && !memcmp(&small, &chip, sizeof chip);
			testRun(&copy, clocks, pieces);
			plays = plays && !memcmp(out, pieces, 4 * made);
			for (uint32_t k = 0; k < 2 * made; ++k) {
				unsigned const size = (unsigned) (out[k] ^ out[k] >> 15);
				unsigned lost = 0;
				while (size >> lost > 511) {
					++lost;
				}
				bits = bits && !(out[k] & ((1 << lost) - 1));
			}
			if (n % 100 == 50) {
				copy = chip;
				testLoaded(&copy);
				check(!memcmp(&copy, &chip, sizeof chip), "Loaded changed a state the chip saved (round %u)", round);
			}
		}
		check(same, "A block played otherwise than its pieces (round %u)", round);
		check(plays, "A copy played on otherwise (round %u)", round);
		check(bits, "A sample has more than the DAC's bits (round %u)", round);
	}
}

int main(void) {
	timers();
	busy();
	reset();
	algorithms();
	notes();
	csm();
	states();
	printf("%u checks, %u failures\n", checks, failures);
	return failures ? 1 : 0;
}
