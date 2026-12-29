/* Copyright (c) Aaron Giles
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After Analog Devices' ADSP-2100 Family User's Manual, with MAME's devices/cpu/adsp2100 (BSD-3-Clause) beside it. */

// Analog Devices' ADSP-2101, 2105 and 2181: signal processors with programs of 24-bit words and data of 16, an instruction a cycle, two address generators
// with ring buffers, an adder, a multiplier that adds up in 40 bits, a shifter, loops without jumps, and two sets of the registers they work with.
// Its serial ports, its timer and the registers at 3FE0 on are the board's to do: it is told of what is written to the ports and of the timer's switch.
// The 2181 has more interrupts, ports of its own (IO) and memory that lies over other memory, which the board puts there when it's told.

#ifndef ARQULATORS_ADSP21XX_H
#define ARQULATORS_ADSP21XX_H

#include <stdbool.h>
#include <stdint.h>

enum { ADSP21_PAGE = 8, ADSP21_PAGES = 64 };       // 256 words to a page
enum Adsp21Line { ADSP21_IRQ0, ADSP21_IRQ1, ADSP21_IRQ2, ADSP21_SPORT0_IN, ADSP21_SPORT0_OUT, ADSP21_TIMER,
	ADSP21_IRQE, ADSP21_BDMA, ADSP21_IRQL1, ADSP21_IRQL0 };  // the 2181's  // 0 and 1 are the second serial port's too

struct Adsp21Set {                                    // the registers that it has twice
	int64_t mr;                                        // 40 bits, with their sign
	uint32_t sr;
	uint16_t ax[2], ay[2], mx[2], my[2], ar, af, mf, si;
	int8_t se, sb;
	uint8_t spare[2];
};
struct Adsp21 {                                       // part of a board's state
	int64_t clock;                                     // cycles from the frame's start
	struct Adsp21Set own, other;
	uint16_t i[8], l[8], base[8];                      // where in memory, a ring's length and its beginning
	int16_t m[8];                                      // the steps
	uint32_t loops[4];                                 // end << 4 | while what holds
	uint16_t pcs[16], counters[4];
	uint16_t pc, loop, counter;                        // loop: where the innermost one ends, FFFF for none
	uint16_t statuses[4][3];
	uint8_t pcDepth, loopDepth, counterDepth, statusDepth;
	uint16_t imask, lines, latched;                    // the interrupts' lines, a bit for each, and their edges
	uint8_t astat, mstat, sstat, icntl, px;
	uint8_t idle;
	uint8_t isSerial;                                  // IRQ0 and IRQ1 are the second serial port's, whose interrupts are always edges
	uint8_t is2181;                                    // which it is: the board says so after adsp21Power
	uint8_t masked;                                    // the 2181's DIS INTS
	uint8_t overlays[2];                               // the 2181's PMOVLAY and DMOVLAY
	uint8_t spare[3];
};

struct Adsp21Bus {
	uint32_t* program[ADSP21_PAGES];                 // words of 24 bits, to be read and written
	uint32_t* shared[ADSP21_PAGES];                  // data memory that is the upper 16 bits of such words
	const uint16_t* read[ADSP21_PAGES];              // other data memory
	uint16_t* write[ADSP21_PAGES];
	uint16_t (*readOther)(uint16_t at);                // where there is none of these
	void (*writeOther)(uint16_t at, uint16_t data);
	uint32_t (*programRead)(uint16_t at);              // the same for program memory; or NULL
	void (*programWrite)(uint16_t at, uint32_t data);
	void (*sent)(unsigned port, uint16_t data);        // a word for one of the serial ports
	void (*timer)(bool on);                            // it is switched on or off
	uint16_t (*portRead)(uint16_t at);                 // the 2181's IO; or NULL
	void (*portWrite)(uint16_t at, uint16_t data);
	void (*overlaid)(void);                            // PMOVLAY or DMOVLAY may have changed
};

void adsp21Power(struct Adsp21* p);
void adsp21Reset(struct Adsp21* p);                  // its registers stay as they are
void adsp21Boot(uint32_t* program, const uint8_t* rom);  // what it does by itself at a reset: a page of 8 to 2,048 words out of a ROM of bytes
void adsp21Run(struct Adsp21* p, const struct Adsp21Bus* b, int64_t until);
void adsp21Stop(void);                                // ends the turn after this instruction
void adsp21Irq(struct Adsp21* p, enum Adsp21Line line, bool on);
// A word of a ring moves through a serial port by itself: where it is, for register n and step m. True as the ring begins again
bool adsp21Auto(struct Adsp21* p, unsigned n, unsigned m, uint16_t* at);
void adsp21Index(struct Adsp21* p, unsigned n, unsigned at);  // sets an address register from outside
void adsp21Frame(struct Adsp21* p, int64_t cycles);
void adsp21Loaded(struct Adsp21* p);

extern bool adsp21WaitsRun;                            // for tests: loops that wait are run after all

#endif
