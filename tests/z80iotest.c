/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The Z80's DMA and CTC (io/z80): a block moved at once and a byte at a time come to the same, and searches, interrupts and the timers do
// what Zilog's data sheets say.

#include "z80ctc.h"
#include "z80dma.h"

#include <stdio.h>
#include <string.h>

static uint8_t memory[0x10000], sent[0x400];
static unsigned sentCount, fed;
static int bad;

#define CHECK(what) do { if (!(what)) { printf("line %d: %s\n", __LINE__, #what); bad = 1; } } while (0)

static uint8_t rd(uint16_t a) { return memory[a]; }
static void wr(uint16_t a, uint8_t v) { memory[a] = v; }
static uint8_t in(uint16_t p) { (void) p; return (uint8_t) (fed++ * 7 + 3); }
static void out(uint16_t p, uint8_t v) { (void) p; sent[sentCount++ % sizeof(sent)] = v; }

static void program(struct Z80Dma* d, const struct Z80DmaWiring* w, const uint8_t* bytes, unsigned count) {
	while (count--) {
		CHECK(z80DmaWrite(d, w, *bytes++) == 0 || !w->byByte);
	}
}

static void blocks(bool fourCycles, bool timed) {
	struct Z80DmaWiring once = { rd, wr, in, out, false, fourCycles }, each = { rd, wr, in, out, true, fourCycles };
	// Port B to memory A, up, 100 bytes, as a floppy's sector is read
	uint8_t const setup[] = { 0xC3, 0x79, 0x00, 0x40, 99, 0, timed ? 0x54 : 0x14, 0x02, 0x28, 0x85, 0xFB, 0x8A, 0xCF, 0x01, 0xCF, 0x87 };
	uint8_t bytes[sizeof(setup)];
	memcpy(bytes, setup, sizeof(setup));
	unsigned count = sizeof(setup);
	if (!timed) {
		memmove(bytes + 7, bytes + 8, --count - 7);
	}
	struct Z80Dma a, b;
	static uint8_t first[0x10000];
	z80DmaPower(&a), z80DmaPower(&b);
	memset(memory, 0, sizeof(memory)), fed = 0;
	program(&a, &once, bytes, count);
	unsigned const whole = z80DmaReady(&a, &once, true);
	memcpy(first, memory, sizeof(memory));
	memset(memory, 0, sizeof(memory)), fed = 0;
	program(&b, &each, bytes, count);
	unsigned took = 0, steps = 0;
	CHECK(z80DmaStep(&b, &each) == 0);
	for (unsigned i = 0; i < 1000; i++) {
		CHECK(z80DmaReady(&b, &each, i & 1) == 0);
		unsigned const one = z80DmaStep(&b, &each);
		CHECK((i & 1) || !one);
		took += one, steps += one != 0;
	}
	CHECK(whole && took == whole && steps == 100 && fed == 100);
	CHECK(!memcmp(first, memory, sizeof(memory)) && memory[0x4000] == 3 && memory[0x4063] == (uint8_t) (99 * 7 + 3) && !memory[0x4064]);
	CHECK(a.a == b.a && a.b == b.b && a.moved == b.moved && !a.enabled && !b.enabled);
}

// What the addresses read as after a block a byte at a time: the last that was written to
static void readBack(void) {
	struct Z80DmaWiring const w = { rd, wr, in, out, true, false };
	uint8_t const setup[] = { 0xC3, 0x79, 0x00, 0x40, 99, 0, 0x14, 0x28, 0x85, 0xFB, 0x8A, 0xCF, 0x01, 0xCF, 0x87 }, ask[] = { 0xBB, 0x18, 0xA7 };
	struct Z80Dma d;
	z80DmaPower(&d);
	program(&d, &w, setup, sizeof(setup));
	program(&d, &w, ask, sizeof(ask));
	CHECK(z80DmaRead(&d) == 0x00 && z80DmaRead(&d) == 0x40);
	z80DmaReady(&d, &w, true);
	while (z80DmaStep(&d, &w)) {
	}
	program(&d, &w, ask, sizeof(ask));
	CHECK(z80DmaRead(&d) == 0x63 && z80DmaRead(&d) == 0x40);
}

// An interrupt at a block's end that was asked for before side B's address was set again
static void keepsAsking(void) {
	struct Z80DmaWiring const w = { rd, wr, in, out, true, false };
	uint8_t const setup[] = { 0xC3, 0x91, 0x12, 0x0C, 0x7D, 0x00, 0x10, 9, 0, 0x24, 0x18, 0x8D, 0x00, 0x20, 0x9A, 0xAB, 0xCF, 0x87 };
	struct Z80Dma d;
	z80DmaPower(&d);
	program(&d, &w, setup, sizeof(setup));
	z80DmaReady(&d, &w, true);
	unsigned steps = 0;
	while (z80DmaStep(&d, &w) && ++steps < 1000) {
	}
	CHECK(steps == 10 && z80DmaAsks(&d) == 0x0C);
}

static void searches(void) {
	struct Z80DmaWiring const w = { rd, wr, in, out, true, false };
	for (unsigned i = 0; i < 0x10000; i++) {
		memory[i] = (uint8_t) i;
	}
	// Search memory from 1000 for 5x, stop there and interrupt; the vector says why
	uint8_t const setup[] = { 0xC3, 0x7E, 0x00, 0x10, 0xFF, 0, 0x14, 0xBC, 0x0F, 0x50, 0x91, 0x31, 0x40, 0x8A, 0xCF, 0xB3, 0xAB, 0x87 };
	struct Z80Dma d;
	z80DmaPower(&d);
	program(&d, &w, setup, sizeof(setup));
	unsigned steps = 0;
	while (z80DmaStep(&d, &w) && ++steps < 1000) {
	}
	CHECK(steps == 0x51 && d.a == 0x1051 && !d.enabled);
	CHECK(z80DmaAsks(&d) == 0x42 && !(d.status & 0x18) && d.status & 0x20);
	z80DmaTaken(&d);
	CHECK(z80DmaAsks(&d) == -1);
	z80DmaReturned(&d);
	CHECK(!d.served);
}

static unsigned rises, pulses;
static void output(unsigned channel, bool high, int64_t now) { (void) now; rises += channel == 1 && high; pulses += channel == 1 && !high; }

static void timers(void) {
	struct Z80Ctc c;
	z80CtcPower(&c);
	z80CtcWrite(&c, 0, 0x58, 0);          // the vector
	z80CtcWrite(&c, 1, 0x85, 0);          // a timer of 16s, which interrupts
	z80CtcWrite(&c, 1, 10, 0);
	z80CtcTo(&c, 159, output);
	CHECK(z80CtcAsks(&c) == -1 && z80CtcRead(&c, 1, 150) == 1);
	z80CtcTo(&c, 1601, output);
	CHECK(z80CtcAsks(&c) == 0x5A && rises == 10 && pulses == 10);
	z80CtcTaken(&c);
	CHECK(z80CtcAsks(&c) == -1);
	z80CtcTo(&c, 1761, output);           // one that comes while the last is being served is lost
	CHECK(z80CtcAsks(&c) == -1 && rises == 11);
	z80CtcReturned(&c);
	CHECK(z80CtcAsks(&c) == -1);
	z80CtcTo(&c, 1921, output);           // and the next isn't
	CHECK(z80CtcAsks(&c) == 0x5A);
	z80CtcTaken(&c);
	z80CtcReturned(&c);
	z80CtcWrite(&c, 3, 0xD5, 1601);       // a counter of 2 rising edges
	z80CtcWrite(&c, 3, 2, 1601);
	for (int i = 0; i < 4; i++) {
		z80CtcLine(&c, 3, !(i & 1), 1602 + i, output);
		CHECK(z80CtcAsks(&c) == (i < 2 ? -1 : 0x5E));
	}
}

int main(void) {
	for (int i = 0; i < 4; i++) {
		blocks(i & 1, i & 2);
	}
	searches();
	readBack();
	keepsAsking();
	timers();
	puts(bad ? "FAILED" : "the same");
	return bad;
}
