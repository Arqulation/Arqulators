/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Runs a Game Boy game side by side on two ways of running the CPU (0 the recompiler, 1 the block
// interpreter, 2 the interpreter) and stops at the first frame after which their save states,
// pictures or sound differ. With one, times it. Buttons are pressed at random, the same on both. With
// "states", the second console carries on from a state of its own every 50 frames.
// usage: gbcorecmp rom frames core [core [states]]

#include "gb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct GB* load(const uint8_t* rom, size_t size, int core) {
	struct GB* gb = calloc(1, sizeof(*gb));
	if (!gb || !gbLoad(gb, rom, size, rom[0x143] & 0x80 ? GB_MODEL_CGB : GB_MODEL_DMG)) {
		exit(2);
	}
	if (core != 2) {
		gbJitSetBlocks(gb, core == 1 ? GB_BLOCKS_ALWAYS : GB_BLOCKS_NEVER);
		if (!gbJitInit(gb)) {
			fprintf(stderr, "no recompiler\n");
			exit(2);
		}
	}
	gbReset(gb);
	return gb;
}

static double now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec + (double) t.tv_nsec / 1e9;
}

static bool differ(const char* what, const void* a, const void* b, size_t size) {
	const uint8_t* const x = a;
	const uint8_t* const y = b;
	for (size_t i = 0; i < size; ++i) {
		if (x[i] != y[i]) {
			printf("%s+%zX %02X %02X ", what, i, x[i], y[i]);
			return true;
		}
	}
	return false;
}

int main(int argc, char** argv) {
	if (argc < 4) {
		fprintf(stderr, "usage: %s rom frames core [core [states]]\n", argv[0]);
		return 2;
	}
	FILE* const f = fopen(argv[1], "rb");
	if (!f) {
		return 2;
	}
	fseek(f, 0, SEEK_END);
	size_t const length = (size_t) ftell(f);
	fseek(f, 0, SEEK_SET);
	size_t size = 0x8000;
	while (size < length) {
		size *= 2;
	}
	uint8_t* const rom = calloc(1, size);
	if (!rom || fread(rom, 1, length, f) != length) {
		return 2;
	}
	fclose(f);
	int const frames = atoi(argv[2]);
	struct GB* const a = load(rom, size, atoi(argv[3]));
	struct GB* const b = argc > 4 ? load(rom, size, atoi(argv[4])) : NULL;
	size_t const stateSize = gbStateSize();
	void* const stateA = calloc(1, stateSize);
	void* const stateB = calloc(1, stateSize);
	uint32_t random = 1;
	uint8_t keys = 0;
	double const start = now();
	for (int i = 0; i < frames; ++i) {
		if (i % 12 == 0) {
			random = random * 1103515245 + 12345;
			keys = (uint8_t) (random >> 28 & 1 ? 1 << (random >> 16) % 8 : 0);
		}
		a->keys = keys;
		gbRunFrame(a);
		if (!b) {
			continue;
		}
		b->keys = keys;
		gbRunFrame(b);
		gbSaveState(a, stateA);
		gbSaveState(b, stateB);
		bool different = differ("state", stateA, stateB, stateSize);
		different |= differ("picture", a->frame, b->frame, sizeof(a->frame));
		different |= a->audioCount != b->audioCount || differ("sound", a->audio, b->audio, sizeof(*a->audio) * a->audioCount);
		if (different) {
			const struct GBCpu* const p = &a->cpu;
			const struct GBCpu* const q = &b->cpu;
			printf("\nDIFFERENT frame %d: pc %04X %04X a %02X %02X f %02X %02X sp %04X %04X time %u %u\n", i, p->pc, q->pc, p->a, q->a, p->f, q->f, p->sp, q->sp, a->now, b->now);
			return 1;
		}
		if (argc > 5 && i % 50 == 49 && !gbLoadState(b, stateB, stateSize)) {
			return 2;
		}
	}
	printf("%s: %d frames, %.3f ms each\n", b ? "same" : "ran", frames, (now() - start) * 1000 / frames);
	gbJitDeinit(a);
	if (b) {
		gbJitDeinit(b);
	}
	free(a);
	free(b);
	free(stateA);
	free(stateB);
	free(rom);
	return 0;
}
