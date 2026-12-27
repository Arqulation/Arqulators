/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The MT-32 (snd/mt32) with ROMs made up here, which have sounds of no real one: that it plays, that it doesn't matter how many samples
// are asked for at a time, that a state goes on as the machine it is of, and that made-up states and messages do no harm. Against Munt
// itself, with the real ROMs, it was compared when it was made: what the reverb and the filter are given was the same.
// mt32test [CONTROL PCM]: the same with real ones.

#include "mt32.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); failed = 1; } } while (0)
enum { OLD = 3, NEW = 10, LONG = 48000 };

static uint8_t control[131072], pcm[MT32_PCM_MOST];
static int16_t samples[MT32_PCM_MOST / 2];
static struct Mt32Roms roms;
static struct Mt32 one, two;
static int32_t outOne[LONG * 2], outTwo[LONG * 2];
static uint32_t seed, heard;

static unsigned chance(unsigned n) { seed = seed * 1664525 + 1013904223; return (seed >> 8) % n; }

static void word(unsigned at, unsigned v) { control[at] = (uint8_t) v, control[at + 1] = (uint8_t) (v >> 8); }

// A square and a saw wave with a filter, a sampled sound with them, and one with ring modulation
static void tone(uint8_t* p, unsigned n) {
	static uint8_t const slice[58] = { 36, 50, 11, 1, 0, 0, 50, 7, 0, 0, 0, 10, 10, 10, 10, 50, 50, 50, 50, 50, 50, 0, 20, 60, 10, 11, 64, 7, 50, 20, 0, 0,
		10, 30, 30, 30, 40, 100, 80, 60, 50, 90, 50, 64, 12, 64, 12, 0, 0, 2, 20, 20, 20, 40, 100, 90, 80, 70 };
	memcpy(p, "Made up   ", 10);
	p[10] = p[11] = (uint8_t) (n % 13);
	p[12] = 15;
	p[13] = n % 7 == 6;
	for (unsigned k = 0; k < 4; k++) {
		memcpy(p + 14 + k * 58, slice, 58);
		p[14 + k * 58] = (uint8_t) (36 + k * 7 % 24);
		p[14 + k * 58 + 4] = k & 1;
		p[14 + k * 58 + 5] = (uint8_t) ((n + k * 5) % 128);
	}
}

static void make(int version) {
	static uint8_t const most[72] = { 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 12, 12, 15, 1, 96, 100, 16, 1, 3, 127, 100, 14, 10, 100, 4, 100, 100, 100, 100,
		100, 100, 100, 100, 100, 100, 100, 100, 100, 30, 14, 127, 14, 100, 100, 4, 4, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 127, 12, 127, 12, 4, 4,
		100, 100, 100, 100, 100, 100, 100, 100, 100 };
	static uint8_t const part[16] = { 3, 63, 48, 100, 24, 3, 1, 0, 100, 14 }, drum[4] = { 127, 100, 14, 1 };
	static uint8_t const system[23] = { 127, 3, 7, 7, 32, 32, 32, 32, 32, 32, 32, 32, 32, 16, 16, 16, 16, 16, 16, 16, 16, 16, 100 };
	static uint8_t const reserve[9] = { 3, 10, 6, 4, 3, 0, 0, 0, 6 }, pans[9] = { 7, 8, 7, 8, 4, 10, 0, 14, 7 }, programs[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
	bool const old = version == OLD;
	memset(control, 0, sizeof(control));
	for (unsigned n = 0; n < 256; n++) {
		uint8_t* const w = control + (old ? 0x3000 : 0x8100) + n * 4;
		w[0] = (uint8_t) (n % 128), w[1] = (uint8_t) ((n % 3 ? 0 : 0x80) | (n & 1)), w[3] = 0x50;
	}
	for (unsigned n = 0; n < 64; n++) {
		if (old) {
			word(0x8000 + n * 2, 0x8200 + n % 48 * 246), word(0xc000 + n * 2, 0x8200 - 0x4000 + n % 48 * 246);
		} else {
			word(0x8000 + n * 2, 0x0800 + n * 246), word(0x8080 + n * 2, 0x0800 + n * 246);
		}
		word((old ? 0x3200 : 0x8500) + n * 2, old ? 0x8200 + n % 48 * 246 : 0x8800 + n * 246);
	}
	for (unsigned n = 0; n < 64; n++) {
		tone(control + (old ? 0x8200 + n % 48 * 246 : 0x8800 + n * 246), old ? n % 48 : n);
	}
	for (unsigned n = 0; n < 85; n++) {
		uint8_t* const d = control + (old ? 0x73fe : 0x8580) + n * 4;
		d[0] = (uint8_t) (64 + n % 30), d[1] = 90, d[2] = (uint8_t) (n % 15), d[3] = n & 1;
	}
	memcpy(control + (old ? 0x57b1 : 0x4f93), reserve, 9);
	memcpy(control + (old ? 0x57cc : 0x4fae), pans, 9);
	memcpy(control + (old ? 0x57ba : 0x4f9c), programs, 8);
	memcpy(control + (old ? 0x523c : 0x48cb), drum, 4);
	memcpy(control + (old ? 0x5248 : 0x48cf), part, 16);
	memcpy(control + (old ? 0x5258 : 0x48e8), system, 23);
	memcpy(control + (old ? 0x51f4 : 0x48ff), most, 72);
	for (unsigned n = 0; n < MT32_PCM_MOST; n++) {
		pcm[n] = (uint8_t) (n * 2654435761u >> 24 & (n & 1 ? 0xff : 0x9f));
	}
}

static void send(struct Mt32* m, const uint8_t* p, unsigned n) { while (n--) { mt32Byte(m, *p++); } }

static void messages(unsigned count) {
	while (count--) {
		uint8_t b[300];
		unsigned n = 3, kind = chance(20);
		uint8_t const channel = (uint8_t) (1 + chance(9));
		b[0] = (uint8_t) ((kind < 12 ? 0x90 : kind < 14 ? 0x80 : kind < 15 ? 0xe0 : 0xb0) | channel);
		b[1] = (uint8_t) (24 + chance(85)), b[2] = (uint8_t) chance(128);
		if (kind >= 15 && kind < 17) {
			static uint8_t const what[] = { 1, 6, 7, 10, 11, 64, 98, 100, 101, 121, 123, 124 };
			b[1] = what[chance(sizeof(what))];
		} else if (kind == 17) {
			b[0] = 0xc0 | channel, n = 2;
		} else if (kind > 17) {
			// To anywhere there is something
			static uint32_t const places[] = { 0x030000, 0x030110, 0x040000, 0x050000, 0x080000, 0x100000, 0x100001, 0x200000, 0x7f0000 };
			uint32_t const at = places[chance(chance(8) ? 7 : 9)];
			unsigned const data = 1 + chance(250);
			uint8_t const head[] = { 0xf0, 0x41, (uint8_t) (chance(4) ? 16 : chance(18)), 0x16, 0x12, (uint8_t) (at >> 16), (uint8_t) (at >> 8), (uint8_t) (at + chance(16)) };
			memcpy(b, head, 8);
			unsigned sum = b[5] + b[6] + b[7];
			for (n = 8; n < 8 + data; n++) {
				b[n] = (uint8_t) chance(chance(2) ? 128 : 30);
				sum += b[n];
			}
			b[n++] = (uint8_t) (-sum & 127), b[n++] = 0xf7;
		}
		send(&one, b, n), send(&two, b, n);
	}
}

static double loudness(const int32_t* p, unsigned count) {
	double sum = 0;
	for (unsigned n = 0; n < count * 2; n++) {
		sum += (double) p[n] * p[n];
	}
	return sum / (count * 2);
}

static void run(int version, bool real) {
	CHECK(mt32Open(&roms, version, control, sizeof(control), pcm, samples));
	mt32Power(&one, &roms);
	memset(outOne, 0, sizeof(outOne));
	mt32Render(&one, &roms, outOne, LONG);
	CHECK(loudness(outOne, LONG) == 0);
	// A note, that it is over when it is let go, and that the reset is one
	send(&one, (const uint8_t[]) { 0x91, 60, 100 }, 3);
	mt32Render(&one, &roms, outOne, LONG / 4);
	CHECK(loudness(outOne, LONG / 4) > 100);
	CHECK(one.parts[0].count > 0);
	send(&one, (const uint8_t[]) { 60, 0 }, 2);
	for (unsigned n = 0; n < 20; n++) {
		memset(outOne, 0, sizeof(outOne));
		mt32Render(&one, &roms, outOne, LONG);
	}
	CHECK(one.parts[0].count == 0 && one.idleCount == MT32_PARTIALS);
	CHECK(loudness(outOne, LONG) < 100);
	send(&one, (const uint8_t[]) { 0x91, 60, 100, 0xf0, 0x41, 0x10, 0x16, 0x12, 0x7f, 0, 0, 1, 0xf7 }, 13);
	mt32Render(&one, &roms, outOne, 100);
	CHECK(one.idleCount == MT32_PARTIALS);

	// However many samples at a time, and from a state
	for (unsigned t = 0; t < (real ? 12 : 30); t++) {
		seed = t + 1;
		mt32Power(&one, &roms), mt32Power(&two, &roms);
		for (unsigned k = 0; k < 60; k++) {
			messages(1 + chance(6));
			unsigned const count = 1 + chance(chance(8) ? 500 : 6000);
			memset(outOne, 0, count * 8), memset(outTwo, 0, count * 8);
			mt32Render(&one, &roms, outOne, count);
			for (unsigned n = 0; n < count;) {
				unsigned some = 1 + chance(100);
				some = some < count - n ? some : count - n;
				mt32Render(&two, &roms, outTwo + n * 2, some);
				n += some;
			}
			if (memcmp(outOne, outTwo, count * 8) || memcmp(&one, &two, sizeof(one))) {
				printf("version %d, test %u: not the same in parts\n", version, t);
				failed = 1;
				return;
			}
			for (unsigned n = 0; n < count * 2; n++) {
				heard = heard * 31 + (uint32_t) outOne[n];
			}
			mt32Loaded(&two, &roms);
			if (memcmp(&one, &two, sizeof(one))) {
				printf("version %d, test %u: a state of its own isn't good enough\n", version, t);
				failed = 1;
				return;
			}
		}
	}
	// Damaged states
	for (unsigned t = 0; t < 3000; t++) {
		seed = t + 100;
		two = one;
		for (unsigned n = 1 + chance(20); n--;) {
			unsigned const at = chance(2) ? (unsigned) (offsetof(struct Mt32, partials) + chance(offsetof(struct Mt32, queue) - offsetof(struct Mt32, partials))) : chance(sizeof(two));
			((uint8_t*) &two)[at] = (uint8_t) chance(256);
		}
		if (t % 20 == 0) {
			for (unsigned n = 0; n < sizeof(two); n++) {
				((uint8_t*) &two)[n] = (uint8_t) chance(256);
			}
		}
		mt32Loaded(&two, &roms);
		send(&two, (const uint8_t[]) { 0x91, (uint8_t) (36 + t % 60), 100, 0x99, (uint8_t) (24 + t % 85), 100 }, 6);
		mt32Render(&two, &roms, outTwo, 1000);
	}
}

static bool file(const char* path, void* to, size_t most, size_t* size) {
	FILE* const f = fopen(path, "rb");
	*size = f ? fread(to, 1, most, f) : 0;
	return f && !fclose(f) && *size;
}

int main(int count, char** given) {
	if (count == 3) {
		size_t size, pcmSize;
		if (!file(given[1], control, sizeof(control), &size) || !file(given[2], pcm, sizeof(pcm), &pcmSize)) {
			return puts("can't read them"), 2;
		}
		int const version = mt32Version(control, size);
		CHECK(version >= 0 && mt32IsPcm(version, pcm, pcmSize));
		printf("%s\n", mt32Name(version));
		if (!failed) {
			run(version, true);
		}
	} else {
		make(OLD);
		CHECK(mt32Version(control, 65536) == -1);
		run(OLD, false);
		make(NEW);
		run(NEW, false);
		// (The tables have to be the same everywhere)
		uint32_t sum = 0;
		for (unsigned n = 0; n < 512; n++) {
			sum = sum * 31 + roms.exponent[n], sum = sum * 31 + roms.logSine[n];
		}
		for (unsigned n = 0; n < 256; n++) {
			sum = sum * 31 + roms.logTime[n], sum = sum * 31 + (n < 101 ? roms.levelDown[n] + roms.volumeDown[n] * 256u + roms.width[n] * 65536u : 0);
		}
		printf("tables %08x sound %08x\n", sum, heard);
		CHECK(sum == 0x92cd92a0);
	}
	puts(failed ? "FAILED" : "all right");
	return failed;
}
