/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// opl4test: the YMF278B (snd/opl4) against its Application Manual: what it says it is, its memory, each kind of wave from the
// RAM, pitch, volume, side, the envelope's times, the FM half's pitch, and the timers.
#include "ymf278b.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Ymf278b chip;
static uint8_t rom[0x200000], ram[0x20000];
static struct Ymf278bMemory const memory = { rom, sizeof(rom), ram, 0x200000, sizeof(ram), NULL };
static int64_t now;
static int failures;
#define CHECK(x) do { if (!(x)) { failures++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static void fm(int r, int data) {
	ymf278bWrite(&chip, &memory, r >> 7 & 2, (uint8_t) r, now), ymf278bWrite(&chip, &memory, 1, (uint8_t) data, now);
}
static void wave(int r, int data) {
	ymf278bWrite(&chip, &memory, 4, (uint8_t) r, now), ymf278bWrite(&chip, &memory, 5, (uint8_t) data, now);
}
static uint8_t get(int r) {
	ymf278bWrite(&chip, &memory, 4, (uint8_t) r, now);
	return ymf278bRead(&chip, &memory, 5, now);
}
static uint8_t status(void) {
	return ymf278bRead(&chip, &memory, 0, now);
}
static int32_t out[2];
static void run(int samples) {
	for (int i = 0; i < samples; i++) {
		now += YMF278B_SAMPLE;
		ymf278bSample(&chip, &memory, out, false);
		ymf278bTimers(&chip, now);
	}
}
static void place(uint32_t at) {
	wave(3, (int) (at >> 16)), wave(4, (int) (at >> 8 & 0xFF)), wave(5, (int) (at & 0xFF));
}
static void put(uint32_t at, const uint8_t* from, int n) {
	wave(2, 0x13), place(at);  // the RAM, the CPU's, with the waves from 384 on listed at its start
	for (int i = 0; i < n; i++) {
		wave(6, from[i]);
	}
	wave(2, 0x12);
}
static void power(void) {
	ymf278bPower(&chip);
	now = 0;
	fm(0x105, 3);
	(void) status();
	wave(0xF9, 0);
}
// Wave n of the RAM's list: count samples of one kind, looped from loop, held at its loudest for as long as the key is
static void list(int n, int kind, uint32_t start, int loop, int count) {
	uint8_t const header[12] = { (uint8_t) (kind << 6 | start >> 16), (uint8_t) (start >> 8), (uint8_t) start, (uint8_t) (loop >> 8), (uint8_t) loop,
		(uint8_t) (~(count - 1) >> 8), (uint8_t) ~(count - 1), 0, 0xF0, 0, 0xFF, 0 };
	put(0x200000 + 12 * (uint32_t) n, header, 12);
}
static void play(int voice, int n, int octave, int number) {
	wave(0x20 + voice, (number & 0x7F) << 1 | 1), wave(0x08 + voice, 0x80 + n);
	run(20);
	wave(0x38 + voice, (octave & 15) << 4 | number >> 7), wave(0x50 + voice, 1), wave(0x68 + voice, 0x80);
}

int main(void) {
	// What it is, by its status's first reads and its register 2
	ymf278bPower(&chip);
	CHECK(status() == 6 && status() == 0);
	fm(0x105, 1);
	fm(0x105, 3);
	CHECK((status() & 0xFE) == 2 && (now += 1000, status() == 0) && (get(2) & 0xE0) == 0x20 && get(0xF8) == 0x1B);

	// The memory, by the CPU: the ROM isn't written, the RAM is, and neither where nothing is
	for (size_t i = 0; i < sizeof(rom); i++) {
		rom[i] = (uint8_t) (i * 7 + (i >> 8));
	}
	power();
	static const uint8_t some[4] = { 0x12, 0x34, 0x56, 0x78 };
	put(0x1FFFFE, some, 4);
	wave(2, 0x13), place(0x1FFFFE);
	CHECK(get(6) == rom[0x1FFFFE] && get(6) == rom[0x1FFFFF] && get(6) == 0x56 && get(6) == 0x78 && get(3) == 0x20 && get(5) == 2);
	CHECK(ram[0] == 0x56);

	// The kinds of samples, a loop, and the three that a pair of 12 bits makes
	static const uint8_t eight[4] = { 0x40, 0xC0, 0x20, 0xE0 }, twelve[6] = { 0x40, 0x00, 0xC0, 0x20, 0x00, 0xE0 }, sixteen[8] = { 0x40, 0, 0xC0, 0, 0x20, 0, 0xE0, 0 };
	put(0x201000, eight, 4), put(0x202000, twelve, 6), put(0x203000, sixteen, 8);
	for (int kind = 0; kind < 3; kind++) {
		list(kind, kind, 0x201000 + 0x1000 * (uint32_t) kind, 2, 4);
		power();
		wave(2, 0x12), wave(0xF8, 0x3F);
		play(0, kind, 1, 0);
		int32_t heard[8];
		for (int i = 0; i < 8; i++) {
			run(1), heard[i] = out[0];
			CHECK(out[0] == out[1]);
		}
		int at = 0;
		while (at < 3 && heard[at] <= 0) {
			at++;
		}
		CHECK(heard[at] > 0 && abs(heard[at] + heard[at + 1]) < 4 && abs(heard[at] - 2 * heard[at + 2]) < 4 && abs(heard[at + 2] + heard[at + 3]) < 4 &&
			heard[at + 4] == heard[at + 2]);
	}

	// Pitch: octave 1 and number 0 are 44,100 a second, and each octave doubles that
	static uint8_t ramp[0x400];
	memset(ramp, 0x40, 0x200), memset(ramp + 0x200, 0xC0, 0x200);
	power();
	put(0x204000, ramp, 0x400), list(3, 0, 0x204000, 0, 0x400);
	for (int octave = -3; octave < 5; octave++) {
		for (int number = 0; number < 1024; number += 341) {
			power();
			wave(2, 0x12), wave(0xF8, 0x3F);
			play(0, 3, octave, number);
			int turns = 0, was = 0;
			for (int i = 0; i < 88200; i++) {
				run(1);
				turns += out[0] > 0 && was < 0;
				was = out[0] ? out[0] : was;
			}
			double const want = 88200 / 1024.0 * pow(2, octave - 1) * (1024 + number) / 1024;
			CHECK(fabs(turns - want) < 1.5);
		}
	}

	// Volume: 0.375 dB a step, by the voice's and by the side's 3 dB, and the mix's
	power();
	wave(2, 0x12), wave(0xF8, 0x3F);
	uint8_t const loud[2] = { 0x7F, 0x7F };
	put(0x205000, loud, 2), list(4, 0, 0x205000, 0, 2);
	play(0, 4, 1, 0);
	run(50);
	double const full = out[0];
	for (int level = 0; level < 100; level += 9) {
		wave(0x50, level << 1 | 1), run(2);
		CHECK(fabs(20 * log10(out[0] / full) + 0.375 * level) < 0.5 || out[0] < 8);
	}
	wave(0x50, 1);
	for (int side = 0; side < 16; side++) {
		wave(0x68, 0x80 | side), run(2);
		double const left = side < 7 ? -3 * side : side < 9 ? -99 : 0, right = side < 8 ? 0 : side < 10 ? -99 : -3 * (16 - side);
		CHECK(left < -90 ? !out[0] : fabs(20 * log10(out[0] / full) - left) < 0.2);
		CHECK(right < -90 ? !out[1] : fabs(20 * log10(out[1] / full) - right) < 0.2);
	}
	wave(0x68, 0x80), wave(0xF9, 2 << 3 | 1), run(2);
	CHECK(fabs(20 * log10(out[0] / full) + 3) < 0.1 && fabs(20 * log10(out[1] / full) + 6) < 0.1);
	wave(0xF9, 0), wave(2, 0x13), run(1);
	CHECK(!out[0]);  // none is heard while the memory is the CPU's
	wave(2, 0x12), run(1);
	CHECK(out[0] == (int32_t) full);

	// From the loudest to the softest in 156.4 ms, and back in 78.2
	wave(0x50, 127 << 1);
	int samples = 0;
	for (; samples < 20000 && chip.voice[0].level < 127 << 10; samples++) {
		run(1);
	}
	CHECK(fabs(samples / 44.1 - 156.4) < 2);
	wave(0x50, 0);
	for (samples = 0; samples < 20000 && chip.voice[0].level; samples++) {
		run(1);
	}
	CHECK(fabs(samples / 44.1 - 78.2) < 1);

	// The envelope's time from 0 to 90 dB: 89,165 ms at rate 4, and half for each four more
	for (int rate = 5; rate < 13; rate++) {
		power();
		wave(2, 0x12);
		play(0, 4, 1, 0);
		wave(0xC8, 0xF0 | rate), run(50);
		wave(0x68, 0);
		int from = 0, to = 0;
		for (int i = 1; i < 2000000 && !to; i++) {
			run(1);
			from = !from && chip.voice[0].envelope ? i : from;
			to = chip.voice[0].envelope >= 960 ? i : 0;
		}
		double const want = 89165 / pow(2, rate - 1);
		CHECK(fabs((to - from) / 44.1 / want - 1) < 0.03);
	}

	// The FM half: a sine of number 580, block 4, is 440.4 Hz at its 49,516 samples a second
	power();
	fm(0x20, 0x21), fm(0x23, 0x21), fm(0x40, 0x3F), fm(0x43, 0), fm(0x60, 0xF0), fm(0x63, 0xF0), fm(0x80, 0x0F), fm(0x83, 0x0F);
	fm(0xC0, 0x30), fm(0xA0, 580 & 0xFF), fm(0xB0, 0x20 | 4 << 2 | 580 >> 8);
	int turns = 0, was = 0, most = 0;
	for (int i = 0; i < 44100; i++) {
		run(1);
		turns += out[0] > 0 && was <= 0;
		was = out[0], most = out[0] > most ? out[0] : most;
	}
	CHECK(abs(turns - (int) (580 * 16 / 1048576.0 * 49516 + 0.5)) < 2 && most > 1000);

	// Its timers: 80.8 and 323 microseconds a step
	for (int timer = 0; timer < 2; timer++) {
		power();
		fm(2 + timer, 256 - 50), fm(4, 0x80), fm(4, 1 << timer | (timer ? 0x40 : 0x20));
		int64_t const began = now;
		while (!ymf278bIrq(&chip) && now < 40000000) {
			run(1);
		}
		CHECK(fabs((double) (now - began) / 33868800 * 1e6 / (50 * (timer ? 323.1 : 80.8)) - 1) < 0.03 && (status() & 0xE0) == (timer ? 0xA0 : 0xC0));
		fm(4, 0x80);
		CHECK(!ymf278bIrq(&chip));
	}

	// A wave's sample and its envelope together never come out louder than less attenuation does, up to the most that they add up to
	bool falls = true;
	for (unsigned n = 1; n <= 1023 * 8 + 1023 * 4; n++) {
		falls = falls && ymf262Volume(n) <= ymf262Volume(n - 1);
	}
	CHECK(falls && ymf262Volume(0) > 8000 && !ymf262Volume(0x2000));

	// States of any bytes run
	for (int n = 0; n < 60; n++) {
		srand((unsigned) n);
		for (size_t i = 0; i < sizeof(chip); i++) {
			((uint8_t*) &chip)[i] = (uint8_t) (rand() >> 7);
		}
		ymf278bLoaded(&chip);
		now = 0;
		run(300);
		for (int i = 0; i < 300; i++) {
			ymf278bWrite(&chip, &memory, (unsigned) rand() & 7, (uint8_t) rand(), now);
			(void) ymf278bRead(&chip, &memory, (unsigned) rand() & 7, now);
			run(3);
		}
	}
	printf(failures ? "opl4test: %d failures\n" : "opl4test: all passed\n", failures);
	return failures != 0;
}
