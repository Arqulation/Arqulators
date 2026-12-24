/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// xdeltafuzz source patch patched [rounds]: applies an xdelta patch and checks what it makes, then
// spoils the patch at random, rounds times. A spoilt one may be refused or not (a patch without
// checksums can't tell); built with the address and undefined behaviour sanitizers, a read or write
// past a buffer stops it.
#include "xdelta.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t* load(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f) {
		printf("can't read %s\n", path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	*size = (size_t) ftell(f);
	rewind(f);
	uint8_t* const data = malloc(*size ? *size : 1);
	if (!data || fread(data, 1, *size, f) != *size) {
		exit(2);
	}
	fclose(f);
	return data;
}

int main(int argc, char** argv) {
	if (argc < 4) {
		return 2;
	}
	size_t sourceSize, patchSize, wantedSize, size = 0;
	uint8_t* const source = load(argv[1], &sourceSize);
	uint8_t* const patch = load(argv[2], &patchSize);
	uint8_t* const wanted = load(argv[3], &wantedSize);
	uint8_t* out = NULL;
	size_t const most = (size_t) 512 << 20;
	if (!xdeltaApply(patch, patchSize, source, sourceSize, most, &out, &size) || size != wantedSize || memcmp(out, wanted, size)) {
		printf("FAIL %s\n", argv[2]);
		return 1;
	}
	free(out);
	unsigned const rounds = argc > 4 ? (unsigned) atoi(argv[4]) : 0;
	unsigned refused = 0, same = 0;
	uint32_t random = 1;
	for (unsigned i = 0; i < rounds; ++i) {
		uint8_t* const spoilt = malloc(patchSize);
		memcpy(spoilt, patch, patchSize);
		size_t length = patchSize;
		for (unsigned n = 0; n < 1 + i % 4; ++n) {
			random = random * 1664525 + 1013904223;
			uint32_t const where = random;
			random = random * 1664525 + 1013904223;
			// Half of them near the start, where the headers are.
			size_t const at = where % (i & 1 && patchSize > 64 ? 64 : patchSize);
			spoilt[at] = (uint8_t) (random >> 24);
		}
		if (i % 8 == 7) {
			length = random % patchSize;
		}
		uint8_t* const exact = malloc(length ? length : 1);
		memcpy(exact, spoilt, length);
		out = NULL;
		if (!xdeltaApply(exact, length, source, sourceSize, (size_t) 32 << 20, &out, &size)) {
			++refused;
		} else {
			same += size == wantedSize && !memcmp(out, wanted, size);
			free(out);
		}
		free(exact);
		free(spoilt);
	}
	printf("ok %s: %zu bytes; %u spoilt, %u refused, %u the same\n", argv[2], wantedSize, rounds, refused, same);
	free(source);
	free(patch);
	free(wanted);
	return 0;
}
