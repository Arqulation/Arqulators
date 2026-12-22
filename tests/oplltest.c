/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// oplltest: the OPLL (snd/opll) against the YM2413 Application Manual's tables (its MULTI, key scale
// levels, attack and decay times, the damping before an attack, the rate a release takes, the two LFOs)
// and against what Wouter Vermaelen measured on a YM2413 (github.com/andete/ym2413): the vibrato's depth,
// the registers' mirrors, the keys in rhythm mode, a modulator's envelope after its key, and 50 samples
// each of the hi-hat's and the snare drum's noise. Then that a chip copied partway plays on the same, and
// that the VRC7's has no rhythm. It prints each failure and fails if there is one.
#include "opll.h"

#define OPLL_NAME(x) test##x
#include "opll.inc"
#define OPLL_NAME(x) vrc7##x
#define OPLL_ROM opllRomVrc7
#define OPLL_VOICES 6
#include "opll.inc"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static struct Opll chip;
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

static void run(unsigned samples) {
	while (samples--) {
		testClock(&chip);
	}
}

// A custom tone: a carrier at full level with no modulation, its key held at a level
static void plain(void) {
	static const uint8_t tone[8] = {0x20, 0x20, 0x3f, 0x00, 0xf0, 0xf0, 0x0f, 0x0f};
	testPower(&chip);
	for (unsigned n = 0; n < 8; ++n) {
		store(n, tone[n]);
	}
}

// The manual's MULTI (Table III-1), and its increment, P = f * 2^18 / fsam, for F-number * 2^(block - 1)
static void multiples(void) {
	static const double multi[16] = {0.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 15, 15};
	plain();
	for (unsigned n = 0; n < 16; ++n) {
		store(0x01, 0x20 | n);
		for (unsigned block = 0; block < 8; ++block) {
			for (unsigned fnumber = 1; fnumber < 512; fnumber += 73) {
				store(0x10, fnumber & 0xff);
				store(0x20, block << 1 | fnumber >> 8);
				unsigned const step = (unsigned) (fnumber * multi[n] * (1 << block)) & 0x7ffff;
				check(chip.slots[1].step == step, "MULTI %u, block %u, F-number %u: %u, not %u", n, block, fnumber,
					(unsigned) chip.slots[1].step, step);
			}
		}
	}
}

// Table III-5, at 3 dB an octave, in the envelope's 0.375 dB; half that at 1.5 dB and twice at 6 dB. Which
// of the register's two bits means which is as measured (opll.inc).
static void keyLevels(void) {
	static const double table[8][16] = {
		{0},
		{0, 0, 0, 0, 0, 0, 0, 0, 0, 0.75, 1.125, 1.5, 1.875, 2.25, 2.625, 3},
		{0, 0, 0, 0, 0, 1.125, 1.875, 2.625, 3, 3.75, 4.125, 4.5, 4.875, 5.25, 5.625, 6},
		{0, 0, 0, 1.875, 3, 4.125, 4.875, 5.625, 6, 6.75, 7.125, 7.5, 7.875, 8.25, 8.625, 9},
		{0, 0, 3, 4.875, 6, 7.125, 7.875, 8.625, 9, 9.75, 10.125, 10.5, 10.875, 11.25, 11.625, 12},
		{0, 3, 6, 7.875, 9, 10.125, 10.875, 11.625, 12, 12.75, 13.125, 13.5, 13.875, 14.25, 14.625, 15},
		{0, 6, 9, 10.875, 12, 13.125, 13.875, 14.625, 15, 15.75, 16.125, 16.5, 16.875, 17.25, 17.625, 18},
		{0, 9, 12, 13.875, 15, 16.125, 16.875, 17.625, 18, 18.75, 19.125, 19.5, 19.875, 20.25, 20.625, 21},
	};
	static const double scales[4] = {0, 0.5, 1, 2};
	plain();
	for (unsigned scale = 0; scale < 4; ++scale) {
		store(0x03, scale << 6);
		for (unsigned block = 0; block < 8; ++block) {
			for (unsigned top = 0; top < 16; ++top) {
				store(0x10, top << 5 & 0xff);
				store(0x20, block << 1 | top >> 3);
				unsigned const level = (unsigned) (table[block][top] * scales[scale] / 0.375);
				check(chip.slots[1].level == level, "KSL %u, block %u, F-number %u: %u, not %u", scale, block, top << 5,
					chip.slots[1].level, level);
			}
		}
	}
}

// Table III-7's times from 0 to 48 dB and back, at 3.6 MHz (50,000 samples a second): within 4% or 2 samples
static void times(void) {
	static const struct {
		unsigned rate;  // times 4, and the key's
		double decay, attack;
	} table[] = {
		{15 * 4, 1.27, 0},
		{14 * 4 + 3, 1.47, 0.14},
		{14 * 4 + 2, 1.71, 0.18},
		{14 * 4 + 1, 2.05, 0.22},
		{14 * 4, 2.55, 0.28},
		{13 * 4 + 3, 2.94, 0.30},
		{13 * 4 + 2, 3.42, 0.34},
		{13 * 4 + 1, 4.10, 0.42},
		{13 * 4, 5.11, 0.50},
		{12 * 4 + 3, 5.87, 0.54},
		{12 * 4 + 2, 6.84, 0.60},
		{12 * 4 + 1, 8.21, 0.70},
		{12 * 4, 10.22, 0.84},
		{11 * 4, 20.44, 1.69},
		{10 * 4 + 1, 32.83, 2.74},
		{8 * 4 + 3, 93.97, 7.72},
		{8 * 4 + 2, 109.42, 9.01},
		{8 * 4 + 1, 131.31, 10.94},
		{8 * 4, 163.49, 13.52},
		{5 * 4, 1307.91, 108.13},
		{3 * 4 + 2, 3501.49, 288.36},
	};
	for (unsigned n = 0; n < sizeof table / sizeof *table; ++n) {
		unsigned const rate = table[n].rate >> 2, key = table[n].rate & 3;
		plain();
		store(0x04, rate << 4 | rate);
		store(0x05, rate << 4 | rate);
		store(0x07, 0xf0);
		store(0x01, 0x30);  // with the key's rate, 0 to 3 for blocks 0 and 1
		store(0x20, key);
		struct OpllSlot* const s = &chip.slots[1];
		s->envelope = 127;
		store(0x20, 0x10 | key);
		while (s->state == OPLL_DAMP) {
			run(1);
		}
		unsigned attack = 0, decay = 0;
		while (s->state == OPLL_ATTACK) {
			run(1);
			++attack;
		}
		while (s->state == OPLL_DECAY && s->envelope < 120) {
			run(1);
			++decay;
		}
		// (To its SL of 45 dB here, 48 dB there)
		double const attackMs = attack / 50.0, decayMs = decay / 50.0 * 127 / 120;
		check(fabs(attackMs - table[n].attack) <= table[n].attack * 0.04 + 0.08, "Attack at %u-%u: %.2f ms, not %.2f", rate, key,
			attackMs, table[n].attack);
		check(fabs(decayMs - table[n].decay) <= table[n].decay * 0.04 + 0.04, "Decay at %u-%u: %.2f ms, not %.2f", rate, key,
			decayMs, table[n].decay);
	}
	// (The manual's note: at rate 0 the envelope doesn't change.)
	plain();
	store(0x05, 0xf0);
	store(0x01, 0x30);
	store(0x20, 0x1f);
	run(20000);
	check(chip.slots[1].envelope == 0, "Decay at rate 0: %u", chip.slots[1].envelope);
}

// A new key brings the last note down first (DP, 10 ms for 48 dB), the modulator's as the carrier's; a
// release takes RR, 310 ms (rate 7) for a percussive tone, 1.2 s (rate 5) with SUS.
static void keys(void) {
	plain();
	store(0x20, 0x10);
	run(3000);
	check(chip.slots[1].envelope == 0 && chip.slots[0].envelope == 0, "A key held isn't at full level");
	store(0x20, 0x00);
	store(0x20, 0x10);
	unsigned damp[2] = {0};
	for (unsigned n = 0; n < 1000; ++n) {
		damp[0] += chip.slots[0].state == OPLL_DAMP;
		damp[1] += chip.slots[1].state == OPLL_DAMP;
		run(1);
	}
	for (unsigned n = 0; n < 2; ++n) {
		check(damp[n] / 50.0 > 9.5 && damp[n] / 50.0 < 10.5, "Damping, slot %u: %.2f ms, not 10", n, damp[n] / 50.0);
	}
	static const struct {
		unsigned flags, high;
		double time;
		const char* name;
	} releases[] = {{0x00, 0x00, 326.98, "percussive"}, {0x00, 0x20, 1307.91, "percussive, SUS"}, {0x20, 0x20, 1307.91, "sustained, SUS"},
		{0x20, 0x00, 81.74, "sustained, RR 9"}};
	for (unsigned n = 0; n < 4; ++n) {
		plain();
		store(0x01, releases[n].flags);
		store(0x07, 0x09);
		store(0x05, 0xf0);
		store(0x20, 0x10);
		while (chip.slots[1].state <= OPLL_ATTACK || chip.slots[1].envelope) {
			run(1);
		}
		chip.slots[1].envelope = 0;
		store(0x20, releases[n].high);
		chip.slots[1].envelope = 0;
		unsigned samples = 0;
		while (chip.slots[1].envelope < 127) {
			run(1);
			++samples;
		}
		check(fabs(samples / 50.0 - releases[n].time) < releases[n].time * 0.04, "Release, %s: %.1f ms, not %.1f", releases[n].name,
			samples / 50.0, releases[n].time);
	}
	// Measured: a modulator goes on after its key, a percussive one past its sustain level.
	plain();
	store(0x00, 0x00);
	store(0x04, 0xf4);
	store(0x06, 0x26);
	store(0x20, 0x10);
	run(2000);
	store(0x20, 0x00);
	unsigned const before = chip.slots[0].envelope;
	run(50000);
	check(chip.slots[0].envelope > before + 20, "A modulator stood still after its key");
}

// The LFOs: 3.7 and 6.4 Hz at 3.6 MHz (the manual's, to two figures); the vibrato's depth as measured
static void lfos(void) {
	plain();
	store(0x01, 0xe1);
	store(0x10, 0xc0);
	store(0x20, 0x19);  // F-number 448, block 4
	unsigned tremolos = 0, vibratos = 0, lowest = ~0u, highest = 0, deepest = 0;
	for (unsigned n = 0; n < 50000 * 20; ++n) {
		unsigned const tremolo = chip.tremoloClock, vibrato = chip.vibratoClock;
		run(1);
		tremolos += chip.tremoloClock < tremolo;
		vibratos += chip.vibratoClock < vibrato;
		unsigned const step = chip.slots[1].step, place = chip.tremoloClock >> 6;
		lowest = step < lowest ? step : lowest;
		highest = step > highest ? step : highest;
		unsigned const depth = (place < 105 ? place : 210 - place) >> 3;
		deepest = depth > deepest ? depth : deepest;
	}
	check(tremolos == 74, "Tremolo: %.2f Hz, not 3.7", tremolos / 20.0);
	check(vibratos >= 121 && vibratos <= 129, "Vibrato: %.2f Hz, not 6.1 to 6.4", vibratos / 20.0);
	check(deepest * 0.375 > 4.7 && deepest * 0.375 < 5, "Tremolo: %.2f dB, not 4.8", deepest * 0.375);
	double const cents = 1200 * log2((double) highest / lowest) / 2;
	check(cents > 13 && cents < 14.5, "Vibrato: %.1f cents, not 14", cents);
}

// 0x19 to 0x1f are 0x10 to 0x16 again, and so on; 0x40 and up are nothing
static void mirrors(void) {
	plain();
	store(0x19, 0x55);
	store(0x2a, 0x07);
	store(0x3f, 0x73);
	check(chip.regs[0x10] == 0x55 && chip.regs[0x21] == 0x07 && chip.regs[0x36] == 0x73, "The registers' mirrors");
	struct Opll const before = chip;
	store(0x50, 0xff);
	chip.address = before.address;
	check(!memcmp(&before, &chip, sizeof chip), "A write past 0x3f did something");
}

// The drums: each keyed by its bit or its voice's, and sent out twice
static void rhythm(void) {
	static const char* const names[5] = {"hi-hat", "top cymbal", "tom-tom", "snare drum", "bass drum"};
	static const uint8_t slots[5] = {14, 17, 16, 15, 13}, voices[5] = {7, 8, 8, 7, 6};
	for (unsigned drum = 0; drum < 5; ++drum) {
		testPower(&chip);
		store(0x16, 0x20);
		store(0x17, 0x50);
		store(0x18, 0xc0);
		store(0x26, 0x05);
		store(0x27, 0x05);
		store(0x28, 0x01);
		store(0x0e, 0x20);
		run(2000);
		for (unsigned voice = 0; voice < 9; ++voice) {
			check(abs(chip.levels[voice]) <= 16, "Voice %u sounds with no key", voice);
		}
		store(0x0e, 0x20 | 1u << drum);
		int most = 0;
		for (unsigned n = 0; n < 1000; ++n) {
			run(1);
			int const level = abs(chip.levels[voices[drum]]);
			most = level > most ? level : most;
		}
		check(most > 2 * 1500 && most <= 2 * 2048, "The %s's level: %d", names[drum], most);
		store(0x20 + voices[drum], 0x15);  // its voice's key as well
		store(0x0e, 0x20);
		check(chip.slots[slots[drum]].state != OPLL_RELEASE, "The %s was let go with its voice's key held", names[drum]);
		store(0x20 + voices[drum], 0x05);
		check(chip.slots[slots[drum]].state == OPLL_RELEASE, "The %s wasn't let go", names[drum]);
	}
	// As a capture had them (results/lfsr and results/rhythm): the noise, x^23 + x^9 + 1 at 18 steps a sample,
	// somewhere along it, for both drums at once
	static const char hihat[] = "00011000110100100001001000110011000010110011001101";
	static const char snare[] = "10010001100000110111000101001100101101111111010011";
	testPower(&chip);
	bool found = false;
	for (unsigned start = 0; start < 0x7fffff && !found; ++start) {
		uint32_t noise = start + 1;
		// (Every state but 0 is on the one sequence, so any start is somewhere on it.)
		unsigned n = 0;
		for (; n < 50; ++n) {
			if ((noise >> 4 & 1) != (unsigned) (hihat[n] - '0') || (noise >> 7 & 1) != (unsigned) (snare[n] - '0')) {
				break;
			}
			chip.noise = noise;
			testNoise(&chip);
			testNoise(&chip);
			noise = chip.noise;
		}
		found = n == 50;
	}
	check(found, "The captured noise isn't the chip's");
}

static uint32_t randomState = 1;

static uint32_t next(void) {
	randomState = randomState * 1103515245 + 12345;
	return randomState >> 8;
}

static void states(void) {
	for (unsigned round = 0; round < 100; ++round) {
		testPower(&chip);
		for (unsigned n = 0; n < 5000; ++n) {
			if (next() % 16 == 0) {
				store(next() % 0x40, next() & 0xff);
			}
			run(1);
		}
		struct Opll copy = chip;
		testLoaded(&copy);
		check(!memcmp(&copy, &chip, sizeof chip), "Loaded changed a state the chip saved (round %u)", round);
		bool same = true;
		for (unsigned n = 0; n < 5000; ++n) {
			if (next() % 16 == 0) {
				unsigned const address = next() % 0x40, data = next() & 0xff;
				store(address, data);
				testAddress(&copy, (uint8_t) address);
				testWrite(&copy, (uint8_t) data);
			}
			same = same && testClock(&chip) == testClock(&copy);
		}
		check(same, "A copy played on otherwise (round %u)", round);
	}
}

static void vrc7(void) {
	static struct Opll y;
	vrc7Power(&y);
	for (unsigned address = 0x0e; address < 0x40; ++address) {
		if (address != 0x0f && (address < 0x20 || ((address & 15) >= 6 && (address & 15) < 9))) {
			vrc7Address(&y, (uint8_t) address);
			vrc7Write(&y, 0x3f);
		}
	}
	int most = 0;
	for (unsigned n = 0; n < 5000; ++n) {
		int const level = abs(vrc7Clock(&y));
		most = level > most ? level : most;
	}
	check(most == 0, "The VRC7 played a drum or a seventh voice (%d)", most);
	vrc7Address(&y, 0x30);
	vrc7Write(&y, 0x10);
	vrc7Address(&y, 0x20);
	vrc7Write(&y, 0x18);
	for (unsigned n = 0; n < 5000; ++n) {
		int const level = abs(vrc7Clock(&y));
		most = level > most ? level : most;
	}
	check(most > 1000, "The VRC7's first voice is silent (%d)", most);
}

int main(void) {
	multiples();
	keyLevels();
	times();
	keys();
	lfos();
	mirrors();
	rhythm();
	states();
	vrc7();
	printf("%u checks, %u failures\n", checks, failures);
	return failures ? 1 : 0;
}
