/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// An .lha made here: stored files, folders, names after a level 1 header, a packed file, and damage.
#include "lha.h"

#include <stdio.h>
#include <string.h>

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static size_t header(uint8_t* p, const char* method, const char* folder, const char* name, uint32_t packed, uint32_t size, uint16_t crc) {
	size_t const names = strlen(name), folders = strlen(folder), more = folders ? folders + 3 : 0;
	memset(p, 0, 64);
	p[0] = (uint8_t) (25 + names);
	memcpy(p + 2, method, 5);
	uint32_t const all = packed + (uint32_t) more;
	for (int i = 0; i < 4; i++) {
		p[7 + i] = (uint8_t) (all >> 8 * i);
		p[11 + i] = (uint8_t) (size >> 8 * i);
	}
	p[20] = 1;
	p[21] = (uint8_t) names;
	memcpy(p + 22, name, names);
	p[22 + names] = (uint8_t) crc, p[23 + names] = (uint8_t) (crc >> 8);
	p[24 + names] = 'A';
	p[25 + names] = (uint8_t) more;
	for (size_t i = 2; i < 27 + names; i++) {
		p[1] = (uint8_t) (p[1] + p[i]);
	}
	if (more) {
		uint8_t* const e = p + 27 + names;
		e[0] = 2;
		memcpy(e + 1, folder, folders);
		e[1 + folders] = e[2 + folders] = 0;
	}
	return 27 + names + more;
}

int main(void) {
	uint8_t file[512], out[64];
	size_t at = header(file, "-lh0-", "One\xFFTwo\xFF", "Nine", 9, 9, 0xBB3D);
	memcpy(file + at, "123456789", 9);
	size_t const second = at += 9;
	// A block of 5 codes with one code each for the lengths, 'a' and the distance: no bits to a code
	at += header(file + at, "-lh5-", "", "Aaaaa", 8, 5, 0x921B);
	uint8_t const packed[8] = { 0x00, 0x05, 0x00, 0x00, 0x06, 0x10, 0x00, 0x00 };
	memcpy(file + at, packed, 8);
	at += 8;
	file[at++] = 0;

	struct ArqLha a;
	arqLhaOpen(&a, file, at);
	CHECK(arqLhaNext(&a) && !strcmp(a.path, "One/Two/Nine") && !a.folder && a.unpackedSize == 9);
	CHECK(arqLhaUnpack(&a, out) && !memcmp(out, "123456789", 9));
	CHECK(arqLhaNext(&a) && !strcmp(a.path, "Aaaaa") && a.unpackedSize == 5);
	memset(out, 0, sizeof(out));
	CHECK(arqLhaUnpack(&a, out));
	CHECK(!memcmp(out, "aaaaa", 5));
	CHECK(!arqLhaNext(&a));

	file[second - 1] ^= 1;
	arqLhaOpen(&a, file, at);
	CHECK(arqLhaNext(&a) && !arqLhaUnpack(&a, out));
	for (size_t n = 0; n < second; n++) {
		arqLhaOpen(&a, file, n);
		CHECK(!arqLhaNext(&a));
	}
	file[5] = 'x';
	arqLhaOpen(&a, file, at);
	CHECK(!arqLhaNext(&a));
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
