/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// adsp21test: Analog Devices' ADSP-2105 and 2181 (cpu/adsp21xx). Short programs for what the 2181 has of its own, by the manual: numbers with one bit
// for the adder, squares, flags alone, ports, the overlays' registers, its ten interrupts with their places, and DIS INTS. Then random programs on both,
// with the loops that wait skipped and run after all: nothing but the time it takes may differ. It prints each failure and fails if there is one.
#include "adsp21xx.h"

#include <stdio.h>
#include <string.h>

static uint32_t words[0x4000], start[0x4000];
static uint16_t data[0x4000];
static struct Adsp21 cpu;
static struct Adsp21Bus bus;
static uint32_t rolled, noise;
static uint64_t asked;
static unsigned failures, overlaid;

static uint32_t roll(uint32_t n) {
	rolled = rolled * 1664525u + 1013904223u;
	return (rolled >> 8) % n;
}
static uint32_t next(void) {
	noise = noise * 1103515245u + 12345u;
	return noise >> 16;
}
static void note(uint64_t what) {
	asked = (asked ^ what ^ (uint64_t) cpu.clock << 24) * 0x100000001B3ull;
}

static uint16_t otherRead(uint16_t at) {
	note(1u << 20 | at);
	if (next() % 9 == 0) {
		adsp21Irq(&cpu, (enum Adsp21Line) (next() % (cpu.is2181 ? 10 : 6)), next() % 2);
	}
	return (uint16_t) (next() % 5 ? 0 : next());
}
static void otherWrite(uint16_t at, uint16_t v) {
	note(2u << 20 | at | (uint64_t) v << 48);
	if (next() % 30 == 0) {
		adsp21Stop();
	}
}
static void sent(unsigned port, uint16_t v) { note(3u << 20 | port | (uint64_t) v << 48); }
static void timer(bool on) { note(4u << 20 | on); }
static uint16_t portRead(uint16_t at) {
	note(5u << 20 | at);
	return (uint16_t) (at * 3 + 1);
}
static void portWrite(uint16_t at, uint16_t v) { note(6u << 20 | at | (uint64_t) v << 48); data[0x3FFF] = (uint16_t) (at ^ v); }
static void overlay(void) { overlaid++; }

static void power(bool is2181) {
	memset(&bus, 0, sizeof bus);
	memset(data, 0, sizeof data);
	for (unsigned page = 0; page < ADSP21_PAGES; page++) {
		size_t const at = (size_t) page << ADSP21_PAGE;
		bus.program[page] = words + at;
		bus.read[page] = bus.write[page] = at < 0x3000 ? data + at : NULL;
	}
	bus.readOther = otherRead, bus.writeOther = otherWrite, bus.sent = sent, bus.timer = timer;
	bus.portRead = portRead, bus.portWrite = portWrite, bus.overlaid = overlay;
	adsp21Power(&cpu);
	cpu.is2181 = is2181;
}

static void expect(const char* what, unsigned is, unsigned should) {
	if (is != should) {
		printf("%s: %04x, not %04x\n", what, is, should);
		failures++;
	}
}

static void run(const uint32_t* program, unsigned count) {
	power(true);
	memset(words, 0, sizeof words);
	memcpy(words, program, count * sizeof *program);
	adsp21Run(&cpu, &bus, count);
}

static void byHand(void) {
	static const uint32_t constant[] = { 0x401230, 0x22680F | 0x10 | 0x800 | 0x40 };         // AX0 = 0123; AR = AX0 + 0020
	run(constant, 2);
	expect("AR = AX0 + 0020", cpu.own.ar, 0x143);
	static const uint32_t cleared[] = { 0x4FFFF0, 0x23800F | 0x30 | 0x1800 | 0xC0 };         // AX0 = FFFF; AR = AX0 AND 7FFF
	run(cleared, 2);
	expect("AR = AX0 AND 7FFF", cpu.own.ar, 0x7FFF);
	static const uint32_t square[] = { 0x0C3000, 0x400032, 0x20801F };                       // ENA M_MODE; MX0 = 3; MR = MX0 * MX0 (SS)
	run(square, 3);
	expect("MR = MX0 * MX0", (uint16_t) cpu.own.mr, 9);
	static const uint32_t none[] = { 0x400050, 0x400054, 0x40777A, 0x2AE0AA };               // AX0 = AY0 = 5; AR = 0777; NONE = AX0 - AY0
	run(none, 4);
	expect("NONE keeps AR", cpu.own.ar, 0x777);
	expect("NONE sets the flags", cpu.astat & 1, 1);
	static const uint32_t ports[] = { 0x010050, 0x018120 };                                  // AX0 = IO(5); IO(12) = AX0
	run(ports, 2);
	expect("AX0 = IO(5)", cpu.own.ax[0], 16);
	expect("IO(12) = AX0", data[0x3FFF], 0x12 ^ 16);
	static const uint32_t overlays[] = { 0x340000 | 2 << 4 | 15, 0x0D010F };  // DMOVLAY = 2; AX0 = DMOVLAY
	overlaid = 0;
	run(overlays, 2);
	expect("DMOVLAY", cpu.own.ax[0], 2);
	expect("the board is told", overlaid, 1);

	static const struct { enum Adsp21Line line; unsigned at; } order[10] = {
		{ ADSP21_IRQ2, 0x04 }, { ADSP21_IRQL1, 0x08 }, { ADSP21_IRQL0, 0x0C }, { ADSP21_SPORT0_OUT, 0x10 }, { ADSP21_SPORT0_IN, 0x14 },
		{ ADSP21_IRQE, 0x18 }, { ADSP21_BDMA, 0x1C }, { ADSP21_IRQ1, 0x20 }, { ADSP21_IRQ0, 0x24 }, { ADSP21_TIMER, 0x28 },
	};
	for (unsigned i = 0; i < 10; i++) {
		power(true);
		memset(words, 0, sizeof words);
		cpu.pc = 0x100, cpu.imask = (uint16_t) (0x200 >> i);
		for (unsigned n = 0; n < 10; n++) {
			adsp21Irq(&cpu, order[n].line, n != i);
		}
		adsp21Run(&cpu, &bus, 1);
		expect("masked", cpu.pc, 0x101);
		adsp21Irq(&cpu, order[i].line, true);
		cpu.masked = 1;
		adsp21Run(&cpu, &bus, 2);
		expect("DIS INTS", cpu.pc, 0x102);
		cpu.masked = 0;
		adsp21Run(&cpu, &bus, 3);
		expect("an interrupt's place", cpu.pc, order[i].at + 1);
	}

	power(true);
	cpu.l[1] = 6, cpu.m[2] = 2;
	adsp21Index(&cpu, 1, 0x100);
	uint16_t at = 0;
	unsigned again = 0;
	for (unsigned i = 0; i < 7; i++) {
		again += adsp21Auto(&cpu, 1, 2, &at);
	}
	expect("a ring's place", at, 0x100);
	expect("its turns", again, 2);
}

static void randomProgram(void) {
	for (unsigned at = 0; at < 0x4000;) {
		if (roll(5) == 0 && at < 0x3FF0) {
			unsigned const from = at;
			start[at++] = 0x800000 | (roll(6) ? 0x2000 + roll(4) : 0x3000) << 4 | roll(16);  // a register from data memory,
			for (unsigned i = roll(3); i; i--) {
				start[at++] = 0x200000 | roll(0x100000);                                    // something calculated,
			}
			start[at++] = 0x180000 | from << 4 | roll(16);                                 // and back, if
		} else {
			start[at++] = roll(0x1000000);
		}
	}
}

static void go(uint32_t seed, bool is2181, bool runs) {
	adsp21WaitsRun = runs;
	power(is2181);
	memcpy(words, start, sizeof words);
	noise = rolled = seed, asked = 0;
	int64_t until = 0;
	for (unsigned i = 0; i < 100; i++) {
		until += 1 + roll(800);
		adsp21Run(&cpu, &bus, until);
		data[0x2000 + roll(4)] = (uint16_t) (roll(3) ? roll(65536) : 0);
		adsp21Irq(&cpu, (enum Adsp21Line) roll(is2181 ? 10 : 6), roll(2));
	}
}

int main(void) {
	static uint32_t left[0x4000];
	static uint16_t leftData[0x4000];
	byHand();
	for (unsigned n = 0; n < 600 && failures < 9; n++) {
		bool const is2181 = n & 1;
		rolled = n * 7919 + 5;
		randomProgram();
		uint32_t const seed = roll(1u << 20);
		go(seed, is2181, true);
		struct Adsp21 const one = cpu;
		uint64_t const was = asked;
		memcpy(left, words, sizeof left), memcpy(leftData, data, sizeof leftData);
		go(seed, is2181, false);
		if (memcmp(&one, &cpu, sizeof one) || was != asked || memcmp(left, words, sizeof left) || memcmp(leftData, data, sizeof leftData)) {
			printf("program %u parts from the one that was run\n", n);
			failures++;
		}
	}
	printf("%u failures\n", failures);
	return failures != 0;
}
