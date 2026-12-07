/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// z80zexall zexall.zip: Frank Cringle's ZEXALL instruction exerciser run on the Z80 (cpu/z80). Its
// CRCs were taken on a real Z80, flags undocumented ones included, so it checks the core against the
// chip, not against another emulator. The zip is MAME's zexall set: Blargg's build of the exerciser
// (zexall.bin, at 0x100) and Kevin Horton's interface (interface.bin, at 0), which prints through three
// bytes at the top of memory: the character at 0xffff, a request count the Z80 raises at 0xfffe, and an
// acknowledge count at 0xfffd it waits on. The run ends when it prints "Tests complete", after which the
// program would start again. The program is GPL and stays out of this repository: the test runs when
// Arqulators is configured with ARQULATORS_ZEXALL naming the zip.
//
// It prints what ZEXALL prints, and fails when a test prints ERROR or the run doesn't reach its end.
#include "z80.h"
#include "miniz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Z80 cpu;
static uint8_t ram[65536];
static uint64_t elapsed;
static char line[256];
static size_t lineLength;
static int errors, complete;

static void print(uint8_t c) {
	putchar(c);
	if (c == '\n' || c == '\r') {
		line[lineLength] = 0;
		if (strstr(line, "ERROR")) {
			errors++;
		}
		lineLength = 0;
	} else if (lineLength + 1 < sizeof(line)) {
		line[lineLength++] = (char) c;
		line[lineLength] = 0;
		// It says so without a new line, then starts again from 0: the run ends here.
		if (lineLength >= 14 && !strcmp(line + lineLength - 14, "Tests complete")) {
			complete = 1;
		}
	}
	if (c == '\n') {
		fflush(stdout);
	}
}

static inline void write(uint16_t address, uint8_t data) {
	ram[address] = data;
	// A request: the character is printed, and acknowledged.
	if (address == 0xfffe) {
		print(ram[0xffff]);
		ram[0xfffd]++;
	}
}

#define z80 cpu
#define Z80_STEP(n) (elapsed += (n))
#define Z80_READ(address) ram[(address)]
#define Z80_FETCH(address) ram[(address)]
#define Z80_WRITE(address, data) write((address), (data))
#define Z80_IN(address) ((void) (address), (uint8_t) 0xff)
#define Z80_OUT(address, data) ((void) (address), (void) (data))
#include "z80.inc"

static int load(mz_zip_archive* zip, const char* name, uint16_t at, size_t size) {
	int const index = mz_zip_reader_locate_file(zip, name, NULL, 0);
	mz_zip_archive_file_stat st;
	if (index < 0 || !mz_zip_reader_file_stat(zip, (mz_uint) index, &st) || st.m_uncomp_size != size ||
		!mz_zip_reader_extract_to_mem(zip, (mz_uint) index, ram + at, size, 0)) {
		fprintf(stderr, "z80zexall: the zip has no %s of %zu bytes\n", name, size);
		return 0;
	}
	return 1;
}

int main(int argc, char** argv) {
	if (argc != 2) {
		fprintf(stderr, "usage: z80zexall zexall.zip\n");
		return 2;
	}
	// The zip read whole (it's a few KB), for miniz built without its own file reading.
	static uint8_t file[1 << 20];
	FILE* f = fopen(argv[1], "rb");
	size_t const size = f ? fread(file, 1, sizeof(file), f) : 0;
	if (f) {
		fclose(f);
	}
	mz_zip_archive zip;
	memset(&zip, 0, sizeof(zip));
	if (!size || !mz_zip_reader_init_mem(&zip, file, size, 0)) {
		fprintf(stderr, "z80zexall: %s isn't a zip\n", argv[1]);
		return 2;
	}
	int const loaded = load(&zip, "interface.bin", 0x0000, 81) && load(&zip, "zexall.bin", 0x0100, 8585);
	mz_zip_reader_end(&zip);
	if (!loaded) {
		return 2;
	}
	z80Power(MOSFET_NMOS);
	// The whole exerciser is some tens of billions of clocks; 100 billion means it never ended.
	while (!complete && !cpu.halt && elapsed < 100000000000ull) {
		z80Instruction();
	}
	printf("\n%llu clocks; %s, %d error%s\n", (unsigned long long) elapsed, complete ? "complete" : "NOT COMPLETE", errors,
		errors == 1 ? "" : "s");
	return complete && !errors ? 0 : 1;
}
