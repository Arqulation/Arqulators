/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_M68020_H
#define ARQULATORS_M68020_H

#include <stdint.h>

// The Motorola MC68EC020, and the MC68020 without a coprocessor or memory management unit (it differs in its address lines, which
// are the bus's: 24 or 32): its registers. The instructions are in m68020.inc, which each machine that has one includes after
// defining its bus and clock, so the compiler inlines the bus into the CPU. A machine with two includes it in two source files.
//
// With M68020_MC68030 it is the MC68EC030, for a machine that has one: CACR's further bits, and no CALLM or RTM. The clocks are still
// the MC68020's, and it has no memory management: its registers are there to be
// read and written, and nothing comes of them.
//
// A plain struct: copy it to save the processor and copy it back (then m68020Loaded()) to restore it.

struct M68020 {
	uint32_t r[16];     // D0-D7, A0-A7 (A7: the stack pointer in use)
	uint32_t sp[3];     // the user, interrupt and master stack pointers (the one in use is stale: see r[15])
	uint32_t pc;        // the next word of the program to be read
	uint32_t start;     // where the instruction being executed is
	uint32_t vbr, caar;
	uint32_t held;      // the longword last fetched, and its address (1: none)
	uint32_t holding;
	// The condition codes: N and V in bit 31, Z set when z is 0, C and X in bit 0
	uint32_t n, z, v, c, x;
	uint16_t ir;        // the instruction being executed
	uint8_t sfc, dfc;
	uint8_t cacr;       // bit 0: the cache is on, bit 1: frozen
	uint8_t i;          // the interrupt mask
	uint8_t s, m, t1, t0;  // (these and the flags below: 0 or 1)
	uint8_t level;      // the interrupts asked for at the last instruction (a 7 is taken when it comes, whatever the mask)
	uint8_t stopped;       // STOP, until an interrupt
	uint8_t halted;        // a fault while handling a fault, until reset
	uint8_t faulting;
	uint8_t flow;          // the instruction changed the program's flow or the status register (for T0)
	uint8_t refused;       // the instruction wasn't executed, so isn't traced
	uint8_t slow;          // stopped, halted or traced
	uint8_t cacrHigh;      // the MC68030's bits 8 to 15, its data cache's
};

enum {
	M68020_BUS_ERROR = 2, M68020_ADDRESS_ERROR, M68020_ILLEGAL, M68020_ZERO_DIVIDE, M68020_CHK, M68020_TRAPV, M68020_PRIVILEGE, M68020_TRACE,
	M68020_LINE_A, M68020_LINE_F, M68020_FORMAT_ERROR = 14, M68020_UNINITIALIZED, M68020_SPURIOUS = 24,
	M68020_AUTOVECTOR = 24,  // plus the level
	M68020_TRAP = 32,
};

#endif
