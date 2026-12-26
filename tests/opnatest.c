/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The YM2608 (snd/opna) as a program uses it: samples put into its memory and read back, one played to its end with the interrupt for that, a drum, and
// which registers are left to the PSG. (tests/opnalockstep.cpp has it beside ymfm's.)

#include "opna.h"

#include <stdio.h>
#include <string.h>

static uint8_t memory[0x40000], drums[OPNA_DRUMS];
static struct Opna y;
static struct OpnaMemory const m = { drums, { memory, memory, sizeof(memory) } };
static int failures;

static void check(bool right, const char* what) {
	failures += !right;
	printf("%s: %s\n", right ? "ok" : "FAILED", what);
}

static void write(unsigned address, uint8_t data) {
	opnaWrite(&y, &m, address >> 7 & 2, (uint8_t) address);
	opnaWrite(&y, &m, (address >> 7 & 2) | 1, data);
}

static void stretch(unsigned from, unsigned to) {   // in units of 4 bytes
	write(0x101, 0xC0);
	write(0x102, (uint8_t) from), write(0x103, (uint8_t) (from >> 8));
	write(0x104, (uint8_t) to), write(0x105, (uint8_t) (to >> 8));
	write(0x10C, 0xFF), write(0x10D, 0xFF);
}

static unsigned loud(unsigned samples) {
	unsigned heard = 0;
	for (int32_t out[2]; samples--;) {
		opnaClock(&y, &m, out);
		heard += out[0] || out[1];
	}
	return heard;
}

int main(void) {
	memset(drums, 0x17, sizeof(drums));
	opnaPower(&y);
	check(!opnaWrite(&y, &m, 0, 7) + opnaWrite(&y, &m, 1, 0x38) == 0 && y.address == 7 && opnaRead(&y, &m, 1) == -1, "the PSG's registers are the machine's");
	opnaWrite(&y, &m, 0, 0xFF);
	check(opnaRead(&y, &m, 1) == 1, "it says that it's a YM2608");

	write(0x110, 0x00), write(0x110, 0x80);
	stretch(0x100, 0x10F);
	write(0x100, 0x60);
	for (unsigned i = 0; i < 64; i++) {
		write(0x108, (uint8_t) (i * 37 + 5));
	}
	check(memory[0x400] == 5 && memory[0x43F] == (uint8_t) (63 * 37 + 5) && !memory[0x3FF] && !memory[0x440], "64 bytes are where they belong");
	check(opnaRead(&y, &m, 2) & 4, "and the end of the stretch shows");
	write(0x100, 0x00), write(0x110, 0x80);
	stretch(0x100, 0x10F);
	write(0x100, 0x20);
	opnaWrite(&y, &m, 2, 8);
	bool same = true;
	opnaRead(&y, &m, 3), opnaRead(&y, &m, 3);        // (two that aren't of the memory come first)
	for (unsigned i = 0; i < 64; i++) {
		same &= opnaRead(&y, &m, 3) == (uint8_t) (i * 37 + 5);
	}
	check(same, "they read back");

	write(0x100, 0x01), write(0x110, 0x80), write(0x29, 0x04);
	check(!opnaIrq(&y), "no interrupt yet");
	stretch(0x100, 0x10F);
	write(0x109, 0x00), write(0x10A, 0x80), write(0x10B, 0xFF);
	write(0x100, 0xA0);
	unsigned const heard = loud(200);
	check(heard > 100 && (opnaRead(&y, &m, 2) & 0x20) && !opnaIrq(&y), "they play");
	loud(200);
	check((opnaRead(&y, &m, 2) & 4) && opnaIrq(&y), "to their end, which interrupts");
	write(0x110, 0x80);
	check(!opnaIrq(&y), "until it's put away");

	write(0x100, 0x01);
	write(0x101, 0x00);              // (it stays at its last level)
	loud(4);
	write(0x11, 0x3F), write(0x18, 0xDF), write(0x10, 0x01);
	check(loud(3000) > 2000 && !loud(1), "a drum plays, and ends");
	return failures != 0;
}
