/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// opltest: the OPL (snd/opl) as a Y8950 against its Application Manual: the attack and decay times, the key scale
// levels, the pitch, the total level, the timers, and the ADPCM's ways of being used. Then that no interrupt comes
// before it said one could, and that a chip put through its save state plays on the same. It prints each failure.
#include "opl.h"

static unsigned char memory[1 << 18];
#define OPL_NAME(x) test##x
#define OPL_MEMORY(y) memory
#define OPL_MEMORY_SIZE (1 << 18)
#include "opl.inc"
#define OPL_NAME(x) ym3526##x
#include "opl.inc"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static struct Opl chip;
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

static unsigned load(unsigned address) {
	testAddress(&chip, (uint8_t) address);
	return testRead(&chip);
}

// Table 3-6, 0 to 96 dB, in ms at 3.6 MHz: 50 samples each. The rates from 15-0 down to 1-0.
static const double attacks[] = {
	0.38, 0.30, 0.24, 0.20, 0.70, 0.56, 0.46, 0.42, 1.40, 1.12, 0.92, 0.80, 2.76, 2.20, 1.84, 1.56,
	5.52, 4.40, 3.68, 3.12, 11.04, 8.80, 7.36, 6.24, 22.08, 17.60, 14.72, 12.48, 44.16, 35.20, 29.44, 24.96,
	88.32, 70.40, 58.88, 49.92, 176.64, 140.80, 117.76, 99.84, 353.28, 281.60, 235.52, 199.68,
	706.56, 563.20, 471.04, 399.36, 1413.12, 1126.40, 942.08, 798.72, 2826.24, 2252.80, 1884.16, 1597.44,
};  // 14-0 to 14-3, then 13-0...
static const double decays[] = {
	4.80, 3.84, 3.20, 2.74, 9.60, 7.68, 6.40, 5.48, 19.20, 15.36, 12.80, 10.96, 38.36, 30.68, 25.56, 21.92,
	76.72, 61.36, 51.12, 43.84, 153.44, 122.72, 102.24, 87.68, 306.88, 245.44, 204.48, 175.36, 613.76, 490.88, 408.96, 350.72,
	1227.52, 981.76, 817.92, 701.44, 2455.04, 1963.52, 1635.84, 1402.88, 4910.08, 3927.04, 3271.68, 2805.76,
	9820.16, 7854.08, 6543.36, 5611.52, 19640.32, 15708.16, 13086.72, 11223.04, 39280.64, 31416.32, 26173.44, 22446.08,
};

static void envelopes(void) {
	for (unsigned n = 0; n < 56; n++) {
		unsigned const rate = 14 - n / 4, low = n % 4;
		testPower(&chip);
		// (The low bits from the key: KSR on, block 0 or 1)
		store(0x20, 0x31);
		store(0x60, rate << 4 | rate);
		store(0x80, 0xf0);
		store(0xa0, low & 1 ? 0xff : 0), store(0xb0, 0x20 | low >> 1 << 2 | (low & 1 ? 3 : 0));
		check(chip.slots[0].high == rate && chip.slots[0].low == low, "rate %u-%u is %u-%u", rate, low, chip.slots[0].high, chip.slots[0].low);
		double samples = 0;
		while (chip.slots[0].state == OPL_ATTACK && samples < 3e6) {
			testClock(&chip);
			samples++;
		}
		double const attack = attacks[n] * 50, turn = rate < 12 ? 1u << (13 - rate) : 2;
		check(fabs(samples - attack) <= attack * 0.08 + 2 * turn, "attack %u-%u: %.0f samples, not %.0f", rate, low, samples, attack);
		samples = 0;
		while (chip.slots[0].envelope < 480 && samples < 3e6) {
			testClock(&chip);
			samples++;
		}
		double const decay = decays[n] * 50;
		check(fabs(samples - decay) <= decay * 0.01 + 2 * turn, "decay %u-%u: %.0f samples, not %.0f", rate, low, samples, decay);
	}
	// Keyed again at its loudest, it stays there
	store(0xb0, 0), chip.slots[0].envelope = 0, store(0xb0, 0x20);
	testClock(&chip);
	check(!chip.slots[0].envelope, "an attack from the top goes to %u", chip.slots[0].envelope);
	testPower(&chip);
	store(0x20, 0x21), store(0x60, 0xff), store(0x80, 0xf0), store(0xb0, 0x20);
	testClock(&chip);
	check(!chip.slots[0].envelope, "an attack at rate 15 takes no time");
	unsigned samples = 0;
	for (; chip.slots[0].envelope < 480 && samples < 1000; samples++) {
		testClock(&chip);
	}
	check(samples >= 119 && samples <= 121, "decay 15: %u samples, not 120", samples);
}

// Table 3-5, at 3 dB an octave, for F-numbers whose top four bits are 0 to 15
static void levels(void) {
	static const double octave7[16] = {0, 9, 12, 13.875, 15, 16.125, 16.875, 17.625, 18, 18.75, 19.125, 19.5, 19.875, 20.25, 20.625, 21};
	for (unsigned f = 0; f < 16; f++) {
		for (unsigned block = 0; block < 8; block++) {
			for (unsigned scale = 0; scale < 4; scale++) {
				testPower(&chip);
				store(0x40, scale << 6 | 5);
				store(0xa0, f << 6 & 0xff), store(0xb0, block << 2 | f >> 2);
				double const three = octave7[f] - 3 * (7 - (int) block), by = scale == 0 ? 0 : scale == 1 ? 1 : scale == 2 ? 0.5 : 2;
				double const want = f && three > 0 ? three * by : 0, got = (chip.slots[0].level - 20) * 0.1875;
				check(fabs(got - want) < 0.19, "level at F %u block %u scale %u: %g dB, not %g", f, block, scale, got, want);
			}
		}
	}
}

static void voice(unsigned level) {
	store(0x20, 0x21), store(0x40, 0x3f), store(0x60, 0xf0), store(0x80, 0x0f);
	store(0x23, 0x21), store(0x43, level), store(0x63, 0xf0), store(0x83, 0x0f);
	store(0xa0, 577 & 0xff), store(0xb0, 0x20 | 4 << 2 | 577 >> 8);
}

static void pitch(void) {
	// Table 3-7-1's A, 440 Hz with 50 kHz samples
	testPower(&chip);
	voice(0);
	int before = 0, most = 0;
	unsigned rises = 0;
	for (int n = 0; n < 50000; n++) {
		int const v = testClock(&chip);
		rises += before < 0 && v >= 0;
		before = v;
		most = v > most ? v : most;
	}
	check(rises >= 439 && rises <= 441, "A is %u Hz", rises);
	check(most > 4000 && most < 4096, "a voice's loudest is %d", most);
	int half = 0;
	store(0x43, 8);  // 6 dB
	for (int n = 0; n < 2000; n++) {
		int const v = testClock(&chip);
		half = v > half ? v : half;
	}
	check(abs(half * 2 - most) < 40, "6 dB down is %d of %d", half, most);
	store(0xb0, 0);
	for (int n = 0; n < 3000; n++) {
		before = testClock(&chip);
	}
	check(!before, "%d is left after the release", before);
}

static void timers(void) {
	testPower(&chip);
	check(testStatus(&chip) == 0x06 && !testIrq(&chip), "status %02x at power", testStatus(&chip));
	store(0x02, 0xf6), store(0x03, 0xff);
	store(0x04, 0x03);
	unsigned n = 0;
	for (; !(testStatus(&chip) & 0x20) && n < 100; n++) {
		testClock(&chip);
	}
	check(n == 16 && testStatus(&chip) == 0xa6 && testIrq(&chip), "timer 2 after %u, status %02x", n, testStatus(&chip));
	for (; !(testStatus(&chip) & 0x40) && n < 100; n++) {
		testClock(&chip);
	}
	check(n == 40, "timer 1 after %u", n);
	store(0x04, 0x80);
	check(testStatus(&chip) == 0x06, "flags reset");
	store(0x04, 0x63);
	for (n = 0; n < 100; n++) {
		testClock(&chip);
	}
	check(testStatus(&chip) == 0x06, "masked timers' flags stay away");
	// Composite sinusoidal modelling: all keyed by timer 1
	store(0x20, 0x21), store(0x60, 0xf0), store(0x80, 0x04), store(0x08, 0x80);
	unsigned keyed = 0;
	for (n = 0; n < 400; n++) {
		testClock(&chip);
		keyed += chip.slots[0].key;
	}
	check(keyed == 10, "timer 1 keyed it %u times", keyed);
}

static void wait(uint8_t flag) {
	for (int n = 0; n < 100000 && !(testStatus(&chip) & flag); n++) {
		testClock(&chip);
	}
	check(testStatus(&chip) & flag, "flag %02x comes", flag);
}

// The manual's sections 3-5 and 3-7, step by step
static void adpcm(void) {
	testPower(&chip);
	store(0x04, 0x00), store(0x04, 0x80), store(0x07, 0x60), store(0x08, 0x00);
	store(0x09, 0x10), store(0x0a, 0x00), store(0x0b, 0x1f), store(0x0c, 0x00);
	for (unsigned n = 0; n < 64; n++) {
		check(!(testStatus(&chip) & 0x10), "%u bytes aren't the end", n);
		store(0x0f, n < 32 ? 0x77 : 0xff);
		testClock(&chip);
		store(0x04, 0x80);  // (after the byte: its flag is still to come)
		check(!(testStatus(&chip) & 0x18), "%u's flags came at once", n);
		wait(0x08);
	}
	check(testStatus(&chip) & 0x10, "the end of writing");
	check(memory[0x40] == 0x77 && memory[0x7f] == 0xff && !memory[0x3f] && !memory[0x80], "where it was written");
	store(0x07, 0x00), store(0x04, 0x80);
	store(0x07, 0x20), store(0x08, 0x00);
	store(0x09, 0x10), store(0x0a, 0x00), store(0x0b, 0x1f), store(0x0c, 0x00);
	load(0x0f), load(0x0f);
	for (unsigned n = 0; n < 64; n++) {
		unsigned const got = load(0x0f);
		store(0x04, 0x80);
		wait(0x08);
		check(got == (n < 32 ? 0x77 : 0xff), "byte %u reads %02x", n, got);
		check(!(testStatus(&chip) & 0x10) == (n < 63), "the end's flag at byte %u", n);
	}
	check(testStatus(&chip) & 0x10, "the end of reading");
	store(0x07, 0x00), store(0x04, 0x08), store(0x04, 0x80);
	// Played at 16 kHz (delta N 20972): 128 samples take 400 of the chip's
	store(0x10, 0xec), store(0x11, 0x51), store(0x12, 0xff);
	store(0x07, 0xa0);
	int most = 0, least = 0;
	unsigned n = 0;
	for (; !(testStatus(&chip) & 0x10) && n < 1000; n++) {
		check((testStatus(&chip) & 1) == 1, "busy");
		int const v = testClock(&chip);
		most = v > most ? v : most, least = v < least ? v : least;
	}
	check(n >= 399 && n <= 401, "played in %u samples, not 400", n);
	check(most > 3900 && most <= 4096, "its loudest is %d", most);
	check(!(testStatus(&chip) & 1) && !testClock(&chip), "silent after");
	// Again and again until told otherwise
	store(0x04, 0x80), store(0x07, 0x00), store(0x07, 0xb0);
	for (n = 0; n < 1000; n++) {
		testClock(&chip);
	}
	check(testStatus(&chip) == 0x07, "repeating, status %02x", testStatus(&chip));
	store(0x07, 0xa0);
	wait(0x10);
	// From the CPU: a byte is taken every two samples
	store(0x07, 0x00), store(0x04, 0x00), store(0x04, 0x80);
	store(0x07, 0x80), store(0x10, 0x00), store(0x11, 0x80);
	wait(0x08);
	for (n = 0; n < 100; n++) {
		store(0x04, 0x80), store(0x0f, 0x07);
		wait(0x08);
	}
	check(chip.adpcm.value > 10000, "the CPU's sample is at %d", chip.adpcm.value);
	store(0x07, 0x01);
	check(!(testStatus(&chip) & 1), "reset");
	// Recorded, there's silence; and the CPU's own level
	store(0x04, 0x80), store(0x0d, 0xe1), store(0x0e, 0), store(0x07, 0x68), store(0x07, 0xe8);
	wait(0x10);
	check(memory[0x40] == 0x08 && memory[0x7f] == 0x08, "recorded silence");
	store(0x07, 0), store(0x08, 0x04), store(0x15, 0xff), store(0x16, 0xc0), store(0x17, 7);
	check(testClock(&chip) == 511 * 64, "the DAC's most");
	store(0x17, 1);
	check(testClock(&chip) == 511, "the DAC's finest");
}

// Anything at all written: no interrupt before it said, and the same after a state
static void anything(void) {
	uint32_t seed = 1;
#define NEXT() (seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5)
	testPower(&chip);
	unsigned early = 0, apart = 0, interrupts = 0;
	for (int n = 0; n < 200000; n++) {
		unsigned const r = NEXT();
		static const uint8_t often[8] = {0x04, 0x07, 0x08, 0x0f, 0x02, 0x11, 0x0b, 0xbd};
		unsigned const address = r & 1 ? often[r >> 1 & 7] : r >> 8 & 0xff;
		store(address, address == 0x04 && !(r & 0x3000) ? 0x80 : r >> 16 & 0xff);
		if (address == 0x0f && r >> 30) {
			load(0x0f);
		}
		if (!(n & 63)) {
			struct Opl const saved = chip;
			testLoaded(&chip);
			apart += memcmp(&saved, &chip, sizeof(chip)) != 0;
		}
		uint32_t const quiet = testQuiet(&chip);
		bool const was = testIrq(&chip);
		for (unsigned k = 0; k < (r >> 24) % 20; k++) {
			testClock(&chip);
			if (!was && testIrq(&chip)) {
				early += k + 1 < quiet;
				interrupts++;
				break;
			}
		}
	}
	check(!early && interrupts > 100, "%u of %u interrupts came before they were said to", early, interrupts);
	check(!apart, "%u states loaded otherwise than saved", apart);
	for (int n = 0; n < 2000; n++) {
		uint8_t* const p = (uint8_t*) &chip;
		for (unsigned k = 0; k < sizeof(chip); k++) {
			p[k] = (uint8_t) NEXT();
		}
		testLoaded(&chip);
		for (int k = 0; k < 50; k++) {
			testClock(&chip);
		}
		load(0x0f);
	}
}

int main(void) {
	envelopes();
	levels();
	pitch();
	timers();
	adpcm();
	anything();
	// The YM3526 has no ADPCM
	struct Opl y;
	ym3526Power(&y);
	ym3526Address(&y, 0x07), ym3526Write(&y, 0xa0);
	ym3526Loaded(&y);
	check(!ym3526Clock(&y) && ym3526Status(&y) == 0x06 && ym3526Read(&y) == 0xff && !ym3526Irq(&y) && ym3526Quiet(&y) > 1000, "the YM3526");
	printf("%u checks, %u failed\n", checks, failures);
	return failures != 0;
}
