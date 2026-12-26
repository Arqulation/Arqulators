/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Intel's support chips (io/intel): inteltest <seed> <rounds>. What their data sheets' waveforms and tables say, then the
// timer run many clocks at once against one at a time, and random states brought into range by the Loaded functions,
// which must change nothing in a state the chip saved.

#include "i8237.h"
#include "i8253.h"
#include "i8255.h"
#include "i8259.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(what) do { if (!(what) && failures++ < 20) { printf("%s:%d: %s\n", __FILE__, __LINE__, #what); } } while (0)

static uint64_t state;
static uint32_t rnd(void) {
	state ^= state << 13;
	state ^= state >> 7;
	state ^= state << 17;
	return (uint32_t) (state >> 16);
}

// --- The timer: its output after each clock, as a string of H and L
static const char* wave(struct I8253* pit, unsigned clocks) {
	static char out[64];
	for (unsigned n = 0; n < clocks; n++) {
		i8253Run(pit, 0, 1);
		out[n] = pit->counters[0].out ? 'H' : 'L';
	}
	out[clocks] = 0;
	return out;
}

static void begin(struct I8253* pit, unsigned mode, uint8_t count) {
	i8253Power(pit, true);
	i8253Gate(pit, 0, true);
	i8253Write(pit, 3, (uint8_t) (0x10 | mode << 1));
	CHECK(pit->counters[0].out == (mode != 0));
	i8253Write(pit, 0, count);
}

static void timer(void) {
	struct I8253 pit;
	begin(&pit, 0, 4);
	CHECK(!strcmp(wave(&pit, 7), "LLLLHHH"));       // N + 1 clocks after the write
	CHECK(i8253Read(&pit, 0) == 0xfe);              // and on through FFFF
	begin(&pit, 0, 4);
	wave(&pit, 2);
	i8253Gate(&pit, 0, false);
	CHECK(!strcmp(wave(&pit, 5), "LLLLL"));
	i8253Gate(&pit, 0, true);
	CHECK(!strcmp(wave(&pit, 4), "LLHH"));

	begin(&pit, 1, 3);
	CHECK(!strcmp(wave(&pit, 4), "HHHH"));
	i8253Gate(&pit, 0, false);
	i8253Gate(&pit, 0, true);
	CHECK(!strcmp(wave(&pit, 6), "LLLHHH"));        // low for N
	i8253Gate(&pit, 0, false);
	i8253Gate(&pit, 0, true);
	wave(&pit, 2);
	i8253Gate(&pit, 0, false);
	i8253Gate(&pit, 0, true);
	CHECK(!strcmp(wave(&pit, 5), "LLLHH"));         // triggered again

	begin(&pit, 2, 3);
	CHECK(!strcmp(wave(&pit, 9), "HHLHHLHHL"));     // low for the last clock of N
	begin(&pit, 2, 4);
	wave(&pit, 2);
	i8253Write(&pit, 0, 3);                         // a new count comes in at the period's end
	CHECK(!strcmp(wave(&pit, 9), "HLHHLHHLH"));
	begin(&pit, 2, 4);
	wave(&pit, 2);
	i8253Gate(&pit, 0, false);
	CHECK(pit.counters[0].out);
	wave(&pit, 3);
	i8253Gate(&pit, 0, true);
	CHECK(!strcmp(wave(&pit, 5), "HHHLH"));         // the gate starts it over

	begin(&pit, 3, 4);
	CHECK(!strcmp(wave(&pit, 9), "HHLLHHLLH"));
	begin(&pit, 3, 5);
	CHECK(!strcmp(wave(&pit, 11), "HHHLLHHHLLH"));  // (N + 1) / 2 high, (N - 1) / 2 low

	begin(&pit, 4, 3);
	CHECK(!strcmp(wave(&pit, 6), "HHHLHH"));        // the strobe N + 1 clocks after the write
	begin(&pit, 5, 3);
	i8253Gate(&pit, 0, false);
	i8253Gate(&pit, 0, true);
	CHECK(!strcmp(wave(&pit, 6), "HHHLHH"));

	// BCD, both bytes, a latched count, and the 8254's status
	i8253Write(&pit, 3, 0x31);
	i8253Write(&pit, 0, 0x00);
	i8253Write(&pit, 0, 0x10);
	i8253Run(&pit, 0, 2);
	i8253Write(&pit, 3, 0x00);
	i8253Run(&pit, 0, 5);
	CHECK(i8253Read(&pit, 0) == 0x99 && i8253Read(&pit, 0) == 0x09);
	CHECK(i8253Read(&pit, 0) == 0x94 && i8253Read(&pit, 0) == 0x09);
	i8253Write(&pit, 3, 0xe2);
	CHECK(i8253Read(&pit, 0) == 0x31);
	// The PC's own tick: 65536 clocks, in modes 2 and 3
	for (unsigned mode = 2; mode <= 3; mode++) {
		begin(&pit, mode, 0);
		i8253Run(&pit, 0, 1);
		unsigned rises = 0;
		for (unsigned n = 0, was = 1; n < 65536 * 4; n++) {
			i8253Run(&pit, 0, 1);
			rises += pit.counters[0].out && !was;
			was = pit.counters[0].out;
		}
		CHECK(rises == 4);
	}
}

static void timerAtOnce(unsigned rounds) {
	struct I8253 a, b;
	i8253Power(&a, true);
	b = a;
	for (unsigned n = 0; n < rounds && !failures; n++) {
		uint32_t const what = rnd(), r = rnd();
		if (what % 8 == 0) {
			uint8_t const control = (uint8_t) (r & 0x3f);
			i8253Write(&a, 3, control);
			i8253Write(&b, 3, control);
		} else if (what % 8 < 4) {
			// (BCD digits stay digits)
			uint8_t const data = r >> 8 & 3 ? r & 7 : (r & 0x77);
			i8253Write(&a, 0, data);
			i8253Write(&b, 0, data);
		} else if (what % 8 == 4) {
			i8253Gate(&a, 0, r & 1);
			i8253Gate(&b, 0, r & 1);
		} else if (what % 8 == 5) {
			CHECK(i8253Read(&a, 0) == i8253Read(&b, 0));
		}
		uint32_t const clocks = r >> 16 & 1 ? r >> 17 & 15 : r >> 17 & 1023;
		uint32_t const next = i8253Next(&a, 0);
		uint8_t const out = a.counters[0].out;
		for (uint32_t c = 0; c < clocks; c++) {
			i8253Run(&a, 0, 1);
			CHECK(c + 1 >= next || a.counters[0].out == out);
		}
		i8253Run(&b, 0, clocks);
		CHECK(!memcmp(&a, &b, sizeof(a)));
		struct I8253 kept = a;
		i8253Loaded(&kept);
		CHECK(!memcmp(&a, &kept, sizeof(a)));
	}
}

// --- The interrupt controller
static void setUp(struct I8259* pic, uint8_t icw1, uint8_t icw4) {
	i8259Power(pic);
	i8259Write(pic, 0, icw1);
	i8259Write(pic, 1, 0x08);
	i8259Write(pic, 1, icw4);
}

static void interrupts(void) {
	struct I8259 pic;
	setUp(&pic, 0x13, 0x01);
	CHECK(!i8259Output(&pic) && i8259Read(&pic, 1) == 0);
	i8259Line(&pic, 3, true);
	i8259Line(&pic, 1, true);
	CHECK(i8259Output(&pic) && i8259Read(&pic, 0) == 0x0a);
	CHECK(i8259Vector(&pic, i8259Acknowledge(&pic)) == 0x09);
	CHECK(!i8259Output(&pic));                      // 3 waits for 1's end
	i8259Line(&pic, 0, true);
	CHECK(i8259Output(&pic) && i8259Acknowledge(&pic) == 0);
	i8259Write(&pic, 0, 0x0b);
	CHECK(i8259Read(&pic, 0) == 0x03);
	i8259Write(&pic, 0, 0x20);
	CHECK(i8259Read(&pic, 0) == 0x02);
	i8259Write(&pic, 0, 0x20);
	CHECK(i8259Output(&pic) && i8259Acknowledge(&pic) == 3);
	i8259Line(&pic, 3, false);
	i8259Line(&pic, 3, true);
	CHECK(!i8259Output(&pic));                      // asking again waits for its own end
	i8259Acknowledge(&pic);
	i8259Line(&pic, 3, false);
	i8259Line(&pic, 3, true);
	i8259Write(&pic, 0, 0x63);
	CHECK(i8259Output(&pic) && i8259Acknowledge(&pic) == 3);
	i8259Write(&pic, 0, 0x63);
	CHECK(i8259Read(&pic, 0) == 0);
	CHECK(!i8259Output(&pic));                      // the lines are still high: no new edge
	i8259Line(&pic, 3, false);
	i8259Line(&pic, 3, true);
	CHECK(i8259Output(&pic));
	i8259Line(&pic, 3, false);                      // gone before the acknowledge: 7, and nothing in service
	CHECK(!i8259Output(&pic) && i8259Acknowledge(&pic) == 7 && i8259Read(&pic, 0) == 0);
	i8259Line(&pic, 5, true);
	i8259Write(&pic, 1, 0x20);
	CHECK(!i8259Output(&pic));
	i8259Write(&pic, 1, 0x00);
	CHECK(i8259Output(&pic));                       // a masked edge isn't lost
	i8259Write(&pic, 0, 0x0c);
	CHECK(i8259Read(&pic, 0) == 0x85 && i8259Read(&pic, 0) == 0x20);   // polled
	i8259Write(&pic, 0, 0xa0);                      // the end of 5, which then comes last
	i8259Line(&pic, 4, true);
	i8259Line(&pic, 6, true);
	CHECK(i8259Acknowledge(&pic) == 6);
	i8259Write(&pic, 0, 0x68);                      // special mask: a masked level in service holds nothing back
	i8259Write(&pic, 1, 0x40);
	CHECK(i8259Output(&pic) && i8259Acknowledge(&pic) == 4);

	setUp(&pic, 0x1b, 0x03);                        // levels, with automatic ends
	i8259Line(&pic, 2, true);
	CHECK(i8259Acknowledge(&pic) == 2 && i8259Output(&pic) && i8259Acknowledge(&pic) == 2);
	i8259Line(&pic, 2, false);
	CHECK(!i8259Output(&pic));
}

// --- The DMA controller
static void dma(void) {
	struct I8237 d;
	i8237Power(&d);
	i8237Line(&d, 2, true);
	CHECK(i8237Next(&d) == -1);                     // all are masked
	i8237Write(&d, 11, 0x46);                       // channel 2, single, to memory
	i8237Write(&d, 12, 0);
	i8237Write(&d, 4, 0xff);
	i8237Write(&d, 4, 0x12);
	i8237Write(&d, 5, 1);
	i8237Write(&d, 5, 0);
	i8237Write(&d, 10, 2);
	CHECK(i8237Next(&d) == 2);
	struct I8237Transfer t = i8237Transfer(&d, 2);
	CHECK(t.address == 0x12ff && t.kind == I8237_TO_MEMORY && !t.last);
	CHECK(i8237Read(&d, 4) == 0x00 && i8237Read(&d, 4) == 0x13);
	t = i8237Transfer(&d, 2);
	CHECK(t.address == 0x1300 && t.last);           // a count of N is N + 1 bytes
	CHECK(i8237Next(&d) == -1);                     // and it masks itself
	CHECK(i8237Read(&d, 5) == 0xff && i8237Read(&d, 5) == 0xff);
	CHECK(i8237Read(&d, 8) == 0x44 && i8237Read(&d, 8) == 0x40);
	i8237Write(&d, 11, 0x78);                       // channel 0, down, by itself again
	i8237Write(&d, 0, 5);
	i8237Write(&d, 0, 0);
	i8237Write(&d, 1, 0);
	i8237Write(&d, 1, 0);
	i8237Write(&d, 14, 0);
	i8237Line(&d, 0, true);
	CHECK(i8237Next(&d) == 0);
	t = i8237Transfer(&d, 0);
	CHECK(t.address == 5 && t.kind == I8237_FROM_MEMORY && t.last && d.channels[0].address == 5 && i8237Next(&d) == 0);
	i8237Write(&d, 8, 0x10);                        // rotating: the one served comes last
	i8237Transfer(&d, 0);
	CHECK(i8237Next(&d) == 2);
	i8237Write(&d, 8, 0x04);
	CHECK(i8237Next(&d) == -1);
	i8237Write(&d, 13, 0);
	CHECK(d.mask == 0x0f && !d.command);
}

static void ports(void) {
	struct I8255 p;
	i8255Power(&p);
	CHECK(i8255Read(&p, 0, 0x5a) == 0x5a && i8255Output(&p, 1) == 0xff);
	i8255Write(&p, 3, 0x99);                        // the PC's: A and C in, B out
	i8255Write(&p, 1, 0x3c);
	CHECK(i8255Read(&p, 1, 0) == 0x3c && i8255Output(&p, 1) == 0x3c && i8255Read(&p, 2, 0xa5) == 0xa5);
	i8255Write(&p, 3, 0x81);                        // C's upper half out
	CHECK(!p.out[1]);
	i8255Write(&p, 3, 0x0d);
	CHECK(i8255Read(&p, 2, 0x05) == 0x45);
	i8255Write(&p, 3, 0x0c);
	CHECK(i8255Read(&p, 2, 0x05) == 0x05);
}

// Any bytes at all as a state: brought into range once, and no further by a second time
#define SETTLES(type, fix) do { \
	type s, again; \
	for (size_t b = 0; b < sizeof(s); b++) { ((uint8_t*) &s)[b] = (uint8_t) rnd(); } \
	fix(&s); \
	again = s; \
	fix(&again); \
	CHECK(!memcmp(&s, &again, sizeof(s))); \
} while (0)

int main(int argc, char** argv) {
	state = argc > 1 ? strtoull(argv[1], NULL, 0) * 0x9e3779b97f4a7c15ull | 1 : 1;
	unsigned const rounds = argc > 2 ? (unsigned) strtoul(argv[2], NULL, 0) : 200000;
	timer();
	interrupts();
	dma();
	ports();
	timerAtOnce(rounds);
	for (unsigned n = 0; n < rounds / 10; n++) {
		SETTLES(struct I8253, i8253Loaded);
		SETTLES(struct I8259, i8259Loaded);
		SETTLES(struct I8237, i8237Loaded);
		SETTLES(struct I8255, i8255Loaded);
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
