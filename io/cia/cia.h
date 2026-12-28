/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_CIA_H
#define ARQULATORS_CIA_H

// MOS's Complex Interface Adapter: the 6526 (the C64's) and the 8520 (the Amiga's), which counts events in binary
// where the 6526 has a clock of hours. Two ports, two timers, the clock with its alarm, and a serial port.
//
// The machine runs it to the present (ciaRun, in cycles of its clock) before each access and each change of a pin,
// and asks ciaNext how far it can go without looking at the interrupt. struct Cia is a save state's: nothing in it
// points outside, and any bytes loaded into it are safe to run.

#include <stdbool.h>
#include <stdint.h>

enum CiaKind { CIA_6526, CIA_8520, CIA_6526A };  // (the 6526A is the later one, whose pin follows its flags at once, and which loses none)
enum { CIA_PRA, CIA_PRB, CIA_DDRA, CIA_DDRB, CIA_TALO, CIA_TAHI, CIA_TBLO, CIA_TBHI, CIA_TOD0, CIA_TOD1, CIA_TOD2, CIA_TOD3, CIA_SDR, CIA_ICR,
	CIA_CRA, CIA_CRB };
enum { CIA_INT_TA = 1, CIA_INT_TB = 2, CIA_INT_ALARM = 4, CIA_INT_SERIAL = 8, CIA_INT_FLAG = 16 };

struct CiaTimer {
	uint16_t counter, latch;
	uint8_t way;         // the count pulses on their way to the counter, a bit for each cycle they've still to go
	uint8_t load;        // the same for a load from the latch
	uint8_t toggle;      // the output that changes at each underflow
	uint8_t pulse;       // the one that's high for a cycle
	uint8_t loaded;      // whether the 6526's was loaded from the latch this cycle: one written now goes on into it
	uint8_t shot;        // the 6526's one-shot bit as it was a cycle ago, which still counts
};

struct Cia {
	uint8_t kind;
	uint8_t inA, inB;    // what's on the ports' pins from outside (FF for nothing), set by the machine
	uint8_t pra, prb, ddra, ddrb, cra, crb;
	struct CiaTimer a, b;
	uint8_t flags, mask; // the interrupt register's two halves
	uint8_t maskNext;    // the 6526's mask as written, whose new bits count a cycle later
	uint8_t maskSoon;    // whether there's one to come
	uint8_t lately;      // whether the 6526's flags were read a cycle ago, which loses timer B's
	uint8_t irq;         // the IRQ pin: 1 when it's asking
	uint8_t irqSoon;     // the cycles until it does
	uint8_t pc;          // set by an access to port B, for the machine to clear: the PC pin's pulse
	uint8_t cnt, sp;     // the serial pins as they are outside
	uint8_t cntOut, spOut;
	uint8_t sdr, shift, shifts, full;
	uint8_t serialSoon;  // the cycles until a byte that has come in is in the register
	uint8_t sentSoon;    // the cycles until the 6526 tells that a byte has gone out
	uint8_t cntPast;     // the 6526's clock pin in the last eight cycles, the latest lowest
	uint8_t ranOut;      // whether timer A ran out in the last cycle and moved the port's clock
	uint8_t turned;      // whether the 6526's port was turned to an input with that pin low
	uint32_t tod, alarm, todLatch;   // binary, or hours, minutes, seconds and tenths in BCD, a byte each
	uint8_t todStopped, todLatched, todTicks;
	uint8_t todMatched;      // whether the clock was at its alarm when the 8520 last looked
	uint8_t alarmSoon;       // the cycles until the 8520 tells of it
};

void ciaPower(struct Cia* c, enum CiaKind kind);
void ciaReset(struct Cia* c);       // the RES pin
void ciaRun(struct Cia* c, uint32_t cycles);
// The cycles that can go by before its IRQ pin might change by itself; UINT32_MAX if it won't.
uint32_t ciaNext(const struct Cia* c);
uint8_t ciaRead(struct Cia* c, unsigned reg);
void ciaWrite(struct Cia* c, unsigned reg, uint8_t data);
// The ports' pins: what the chip drives, with the pins it reads as they are from outside
uint8_t ciaPortA(const struct Cia* c);
uint8_t ciaPortB(const struct Cia* c);
void ciaFlag(struct Cia* c);        // the FLAG pin goes low
void ciaTod(struct Cia* c);         // the TOD pin goes high
void ciaCnt(struct Cia* c, bool level);
static inline void ciaSp(struct Cia* c, bool level) { c->sp = level; }

#endif
