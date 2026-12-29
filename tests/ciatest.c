/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 6526 and 8520: timers, clocks, the serial port and interrupts by their data sheets, and that running many
// cycles at once is the same as running them one by one, whatever is written.
#include "cia.h"

#include <stdio.h>
#include <string.h>

static int checks, failures;

static void check(const char* what, long got, long want) {
	checks++;
	if (got != want) {
		printf("%s: %ld, not %ld\n", what, got, want);
		failures++;
	}
}

static uint32_t seed = 1;
static uint32_t dice(void) {
	seed = seed * 1103515245 + 12345;
	return seed >> 12;
}

static struct Cia c;

static void timer(int reg, uint16_t value) {
	ciaWrite(&c, reg, (uint8_t) value);
	ciaWrite(&c, reg + 1, (uint8_t) (value >> 8));
}

static uint32_t untilIrq(uint32_t most) {
	uint32_t n = 0;
	for (; !c.irq && n < most; n++) {
		ciaRun(&c, 1);
	}
	return n;
}

static void timers(enum CiaKind kind) {
	for (int b = 0; b < 2; b++) {
		int const lo = b ? CIA_TBLO : CIA_TALO, cr = b ? CIA_CRB : CIA_CRA;
		ciaPower(&c, kind);
		check("a timer after reset", ciaRead(&c, lo) | ciaRead(&c, lo + 1) << 8, 0xFFFF);
		ciaWrite(&c, CIA_ICR, 0x83);
		timer(lo, 100);
		ciaRun(&c, 3);
		check("the high byte loads it", ciaRead(&c, lo), 100);
		ciaWrite(&c, cr, 0x01);
		untilIrq(1000);
		check("which timer asks", ciaRead(&c, CIA_ICR), 0x80 | (b ? CIA_INT_TB : CIA_INT_TA));
		check("reading it takes the interrupt back", c.irq || ciaRead(&c, CIA_ICR), 0);
		check("it goes round in one more than its latch", untilIrq(1000), 101);
		ciaRead(&c, CIA_ICR);
		check("and again", untilIrq(1000), 101);
		ciaRead(&c, CIA_ICR);
		ciaWrite(&c, lo + 1, 1);
		check("a new latch waits for the underflow", untilIrq(1000), 101);
		ciaRead(&c, CIA_ICR);
		check("then counts", untilIrq(1000), 357);
		ciaRead(&c, CIA_ICR);
		// Once
		ciaWrite(&c, cr, 0x00);
		timer(lo, 50);
		ciaRun(&c, 5);
		ciaWrite(&c, cr, 0x19);
		untilIrq(1000);
		check("one shot stops", ciaRead(&c, cr) & 1, 0);
		check("with the latch in", ciaRead(&c, lo), 50);
		ciaRead(&c, CIA_ICR);
		check("for good", untilIrq(1000), 1000);
		timer(lo, 60);
		check("the 8520's starts by its high byte", ciaRead(&c, cr) & 1, kind == CIA_8520);
		check("and runs", untilIrq(1000) < 100, kind == CIA_8520);
		// The output on port B
		ciaPower(&c, kind);
		timer(lo, 9);
		ciaRun(&c, 3);
		ciaWrite(&c, cr, 0x07);
		check("a timer's output starts high", ciaPortB(&c) & (b ? 0x80 : 0x40), b ? 0x80 : 0x40);
		ciaRun(&c, 20);
		int changes = 0, last = ciaPortB(&c) & 0xC0;
		for (int i = 0; i < 1000; i++) {
			ciaRun(&c, 1);
			int const now = ciaPortB(&c) & 0xC0;
			changes += now != last;
			last = now;
		}
		check("and changes each time round", changes, 100);
		ciaWrite(&c, cr, 0x03);
		int high = 0;
		for (int i = 0; i < 1000; i++) {
			ciaRun(&c, 1);
			high += (ciaPortB(&c) & (b ? 0x80 : 0x40)) != 0;
		}
		check("or is high a cycle", high, 100);
	}
	// B counting A, and the CNT pin
	ciaPower(&c, kind);
	timer(CIA_TALO, 9);
	timer(CIA_TBLO, 4);
	ciaRun(&c, 3);
	ciaWrite(&c, CIA_ICR, 0x82);
	ciaWrite(&c, CIA_CRB, 0x41);
	ciaWrite(&c, CIA_CRA, 0x01);
	untilIrq(1000);
	ciaRead(&c, CIA_ICR);
	check("B counts A's underflows", untilIrq(1000), 50);
	ciaPower(&c, kind);
	timer(CIA_TALO, 1000);
	ciaRun(&c, 3);
	ciaWrite(&c, CIA_CRA, 0x21);
	ciaRun(&c, 100);
	check("no pulses, no count", ciaRead(&c, CIA_TALO) | ciaRead(&c, CIA_TAHI) << 8, 1000);
	for (int i = 0; i < 7; i++) {
		ciaCnt(&c, false);
		ciaRun(&c, 5);
		ciaCnt(&c, true);
		ciaRun(&c, 5);
	}
	check("the CNT pin's pulses", ciaRead(&c, CIA_TALO) | ciaRead(&c, CIA_TAHI) << 8, 993);
}

static void events(void) {
	ciaPower(&c, CIA_8520);
	ciaWrite(&c, CIA_CRB, 0x80);
	ciaWrite(&c, CIA_TOD2, 1), ciaWrite(&c, CIA_TOD1, 0), ciaWrite(&c, CIA_TOD0, 2);
	ciaWrite(&c, CIA_CRB, 0);
	ciaWrite(&c, CIA_TOD2, 0), ciaWrite(&c, CIA_TOD1, 0xFF);
	ciaTod(&c);
	check("writing stops the count", c.tod, 0xFF00);
	ciaWrite(&c, CIA_TOD0, 0xFE);
	ciaRead(&c, CIA_ICR);
	ciaWrite(&c, CIA_ICR, 0x84);
	ciaTod(&c);
	check("the last byte starts it", ciaRead(&c, CIA_TOD0), 0xFF);
	check("the top byte", ciaRead(&c, CIA_TOD2), 0);
	ciaTod(&c);
	ciaTod(&c);
	check("holds the others", ciaRead(&c, CIA_TOD1), 0xFF);
	check("until the last's read", ciaRead(&c, CIA_TOD0), 0xFF);
	check("which lets go", ciaRead(&c, CIA_TOD0), 1);
	check("no alarm yet", c.irq, 0);
	ciaTod(&c);
	ciaRun(&c, 5);
	check("the alarm", ciaRead(&c, CIA_ICR), 0x84);
	c.tod = 0xFFFFFF;
	ciaTod(&c);
	check("24 bits", c.tod, 0);
}

static void clock(void) {
	ciaPower(&c, CIA_6526);
	ciaWrite(&c, CIA_TOD3, 0x11), ciaWrite(&c, CIA_TOD2, 0x59), ciaWrite(&c, CIA_TOD1, 0x59), ciaWrite(&c, CIA_TOD0, 9);
	for (int i = 0; i < 5; i++) {
		ciaTod(&c);
	}
	check("six pulses to a tenth", c.tod, 0x11595909);
	ciaTod(&c);
	check("11:59:59.9 AM turns to noon", c.tod, 0x92000000);
	ciaWrite(&c, CIA_CRA, 0x80);
	for (int i = 0; i < 5 * 36000; i++) {
		ciaTod(&c);
	}
	check("an hour at 50 Hz: 1 PM", c.tod, 0x81000000);
	for (int i = 0; i < 5 * 36000 * 11; i++) {
		ciaTod(&c);
	}
	check("midnight", c.tod, 0x12000000);
	ciaWrite(&c, CIA_CRB, 0x80);
	ciaWrite(&c, CIA_TOD3, 0x12), ciaWrite(&c, CIA_TOD2, 0), ciaWrite(&c, CIA_TOD1, 0x10), ciaWrite(&c, CIA_TOD0, 0);
	ciaRead(&c, CIA_ICR);
	for (int i = 0; i < 5 * 99; i++) {
		ciaTod(&c);
	}
	check("not yet", ciaRead(&c, CIA_ICR), 0);
	for (int i = 0; i < 5; i++) {
		ciaTod(&c);
	}
	check("the clock's alarm", ciaRead(&c, CIA_ICR), CIA_INT_ALARM);
}

static void serial(enum CiaKind kind) {
	// One chip's output into another's input
	struct Cia to;
	ciaPower(&to, kind);
	ciaPower(&c, kind);
	timer(CIA_TALO, 3);
	ciaRun(&c, 3);
	ciaWrite(&c, CIA_CRA, 0x41);
	static const uint8_t sent[] = { 0xA5, 0x3C, 0x01, 0x80 };
	int got = 0, told = 0;
	ciaWrite(&c, CIA_SDR, sent[0]);
	for (int i = 0; i < 400; i++) {
		ciaRun(&c, 1);
		ciaRun(&to, 1);
		ciaSp(&to, c.spOut);
		ciaCnt(&to, c.cntOut);
		if (ciaRead(&c, CIA_ICR) & CIA_INT_SERIAL && ++told < 4) {
			ciaWrite(&c, CIA_SDR, sent[told]);
		}
		if (ciaRead(&to, CIA_ICR) & CIA_INT_SERIAL) {
			check("a byte over the serial port", ciaRead(&to, CIA_SDR), sent[got & 3]);
			got++;
		}
	}
	check("how many came", got, 4);
	check("the clock rests high", c.cntOut, 1);
	// A byte that has come in takes some cycles to be there, and is lost if the port is an output by then
	for (int lost = 0; lost < 2; lost++) {
		ciaPower(&to, kind);
		ciaWrite(&to, CIA_SDR, 0x8F);
		for (int bit = 0; bit < 8; bit++) {
			ciaCnt(&to, false);
			ciaSp(&to, 0x5A >> (7 - bit) & 1);
			ciaRun(&to, 5);
			ciaCnt(&to, true);
		}
		ciaRun(&to, 3);
		check("a byte that's on its way", ciaRead(&to, CIA_ICR) & CIA_INT_SERIAL, 0);
		ciaWrite(&to, CIA_CRA, lost ? 0x40 : 0);
		ciaRun(&to, 2);
		check("is announced", ciaRead(&to, CIA_ICR) & CIA_INT_SERIAL, CIA_INT_SERIAL);
		check(lost ? "but lost to an output" : "and there", ciaRead(&to, CIA_SDR), lost ? 0x8F : 0x5A);
	}
}

static void ports(void) {
	ciaPower(&c, CIA_8520);
	check("nothing's on the pins", ciaRead(&c, CIA_PRA), 0xFF);
	c.inA = 0x3C;
	ciaWrite(&c, CIA_PRA, 0x55);
	ciaWrite(&c, CIA_DDRA, 0x0F);
	check("half out, half in", ciaRead(&c, CIA_PRA), 0x35);
	ciaFlag(&c);
	check("a flag that isn't asked for", c.irq, 0);
	ciaWrite(&c, CIA_ICR, 0x90);
	check("until it is", c.irq, 1);
	check("the flag", ciaRead(&c, CIA_ICR), 0x90);
	ciaWrite(&c, CIA_ICR, 0x10);
	ciaFlag(&c);
	check("a mask bit cleared", c.irq, 0);
}

// The same writes to two chips, one run a cycle at a time and one in leaps; and ciaNext never lets one by
static void leaps(enum CiaKind kind) {
	int wrong = 0, late = 0;
	for (int round = 0; round < 400; round++) {
		struct Cia one;
		ciaPower(&c, kind);
		if (round & 1) {
			// Any bytes at all, as from a bad save state
			for (size_t i = 0; i < sizeof(c); i++) {
				((uint8_t*) &c)[i] = (uint8_t) dice();
			}
			c.kind = kind;
		}
		one = c;
		for (int i = 0; i < 200; i++) {
			unsigned const reg = dice() & 15;
			uint8_t const data = (uint8_t) dice();
			bool const small = reg == CIA_TAHI || reg == CIA_TBHI;
			switch (dice() % 8) {
			case 0: ciaCnt(&c, data & 1), ciaCnt(&one, data & 1); break;
			case 1: ciaTod(&c), ciaTod(&one); break;
			case 2: wrong += ciaRead(&c, reg) != ciaRead(&one, reg); break;
			default: ciaWrite(&c, reg, small ? data & 1 : data), ciaWrite(&one, reg, small ? data & 1 : data);
			}
			uint32_t const cycles = dice() % 3 ? dice() % 12 : dice() % 900, still = ciaNext(&one);
			uint8_t const irq = one.irq;
			for (uint32_t n = 0; n < cycles; n++) {
				ciaRun(&one, 1);
				late += n + 1 < still && one.irq != irq;
			}
			ciaRun(&c, cycles);
			wrong += memcmp(&c, &one, sizeof(c)) != 0;
		}
	}
	check("leaps end where steps do", wrong, 0);
	check("no interrupt before ciaNext", late, 0);
}

// The 8520's count and alarm as pictures of real Amigas show them (vAmigaTS, CIA/TOD)
static void event8520(void) {
	static const struct { uint32_t alarm, count; uint8_t fires; } carries[] = {
		{ 0x000100, 0x0000FF, 1 }, { 0x000000, 0x000FFF, 1 }, { 0x000000, 0x001FFF, 0 }, { 0x001000, 0x001FFF, 1 },
		{ 0x000000, 0x00FFFF, 0 }, { 0x00F000, 0x00FFFF, 1 }, { 0x000000, 0x0000FF, 0 }, { 0x100000, 0x0FFFFF, 1 },
		{ 0x000000, 0x0FFFFF, 0 }, { 0x100000, 0x1FFFFF, 0 }, { 0x000000, 0xFFFFFF, 1 }, { 0xFFFF00, 0xFFFFFF, 0 },
		{ 0x000000, 0x00000F, 0 }, { 0xFFF000, 0xFFFFFF, 1 }, { 0x100000, 0x100FFF, 1 },
	};
	struct Cia c;
	for (size_t i = 0; i < sizeof(carries) / sizeof(*carries); i++) {
		ciaPower(&c, CIA_8520);
		for (int alarm = 1; alarm >= 0; alarm--) {
			uint32_t const v = alarm ? carries[i].alarm : carries[i].count;
			ciaWrite(&c, CIA_CRB, alarm ? 0x80 : 0);
			ciaWrite(&c, CIA_TOD1, (uint8_t) (v >> 8));
			ciaWrite(&c, CIA_TOD2, (uint8_t) (v >> 16));
			ciaWrite(&c, CIA_TOD0, (uint8_t) v);
		}
		ciaRun(&c, 5);
		ciaRead(&c, CIA_ICR);
		ciaTod(&c);
		ciaRun(&c, 5);
		check("an alarm as a carry goes up", ciaRead(&c, CIA_ICR) >> 2 & 1, carries[i].fires);
		check("and the count after it", ciaRead(&c, CIA_TOD2) << 16 | ciaRead(&c, CIA_TOD1) << 8 | ciaRead(&c, CIA_TOD0),
			(carries[i].count + 1) & 0xFFFFFF);
	}
	for (unsigned n = 0; n < 2; n++) {
		ciaPower(&c, CIA_8520);
		c.carryAtOnce = 1;
		ciaWrite(&c, CIA_CRB, 0x80);
		ciaWrite(&c, CIA_TOD2, 0);
		ciaWrite(&c, CIA_TOD1, n ? 0x10 : 0);
		ciaWrite(&c, CIA_TOD0, 0);
		ciaWrite(&c, CIA_CRB, 0);
		ciaWrite(&c, CIA_TOD2, 0);
		ciaWrite(&c, CIA_TOD1, 0x0F);
		ciaWrite(&c, CIA_TOD0, 0xFF);
		ciaRun(&c, 5);
		ciaRead(&c, CIA_ICR);
		ciaTod(&c);
		ciaRun(&c, 5);
		check("a carry at once passes no count but the next", ciaRead(&c, CIA_ICR) >> 2 & 1, n);
	}
	static const uint8_t stops[3] = { 0, 0, 1 }, fires[3] = { 0, 1, 1 };
	for (unsigned n = 0; n < 3; n++) {
		ciaPower(&c, CIA_8520);
		ciaWrite(&c, CIA_TOD0, 5);
		ciaTod(&c);
		ciaWrite(&c, CIA_TOD0, 0);
		ciaRun(&c, 5);
		check("a low byte written does not", ciaRead(&c, CIA_ICR) >> 2 & 1, 0);
		ciaWrite(&c, CIA_TOD0 + n, 0);
		ciaRun(&c, 1);
		check("a byte written looks for the alarm", ciaRead(&c, CIA_ICR) >> 2 & 1, fires[n]);
		ciaTod(&c);
		check("or stops the count", ciaRead(&c, CIA_TOD0), !stops[n]);
	}
	// At its alarm already: writing the same again is no second one
	ciaPower(&c, CIA_8520);
	ciaWrite(&c, CIA_CRB, 0x80);
	ciaWrite(&c, CIA_TOD0, 1);
	ciaWrite(&c, CIA_CRB, 0);
	ciaWrite(&c, CIA_TOD0, 0);
	ciaTod(&c);
	ciaRun(&c, 4);
	check("an alarm takes five cycles", ciaRead(&c, CIA_ICR) >> 2 & 1, 0);
	ciaRun(&c, 1);
	check("the clock gets to its alarm", ciaRead(&c, CIA_ICR) >> 2 & 1, 1);
	ciaWrite(&c, CIA_CRB, 0x80);
	ciaWrite(&c, CIA_TOD2, 0);
	ciaWrite(&c, CIA_TOD1, 0);
	ciaRun(&c, 5);
	check("and once only while it stays", ciaRead(&c, CIA_ICR) >> 2 & 1, 0);
	// Whether reading a byte holds the others: latch1 to latch9. The clock's stopped, a byte read with the alarm chosen
	// or not, and the clock started again
	for (int n = 0; n < 6; n++) {
		ciaPower(&c, CIA_8520);
		ciaWrite(&c, CIA_TOD1, 0), ciaWrite(&c, CIA_TOD0, 0), ciaWrite(&c, CIA_TOD2, 0);
		ciaWrite(&c, CIA_CRB, n < 3 ? 0 : 0x80);
		ciaRead(&c, CIA_TOD0 + n % 3);
		ciaWrite(&c, CIA_CRB, 0);
		ciaWrite(&c, CIA_TOD0, 0);
		for (int i = 0; i < 0x100; i++) {
			ciaTod(&c);
		}
		check("only the top byte's read holds them, and not with the alarm chosen", ciaRead(&c, CIA_TOD1), n != 2);
	}
}

int main(void) {
	event8520();
	for (int kind = CIA_6526; kind <= CIA_8520; kind++) {
		timers(kind);
		serial(kind);
		leaps(kind);
	}
	events();
	clock();
	ports();
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
