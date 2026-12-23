/* Copyright (c) Juergen Buchmueller
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 * After MAME 0.289's devices/cpu/upd7810 (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// The state of an NEC uPD7810 family microcontroller (7810, 7811, 78C10, 78C11): 8-bit registers with a second set of them, a
// 16-bit accumulator, two 8-bit timers and a 16-bit one, a serial channel, an A/D converter and five ports on the chip. Its
// instructions are upd7810.inc's.

#ifndef ARQULATORS_UPD7810_H
#define ARQULATORS_UPD7810_H

#include <stdbool.h>
#include <stdint.h>

enum { UPD_V, UPD_A, UPD_B, UPD_C, UPD_D, UPD_E, UPD_H, UPD_L };             // the registers as instructions number them
enum { UPD_CY = 1, UPD_L0 = 4, UPD_L1 = 8, UPD_HC = 0x10, UPD_SK = 0x20, UPD_Z = 0x40 };  // the PSW
enum { UPD_PA, UPD_PB, UPD_PC, UPD_PD, UPD_PF };                             // the ports as the machine sees them

struct Upd7810 {           // no pointers: a save state is a copy of it
	int64_t clock;         // the states (three clocks of the crystal each) since the machine last took any away
	uint16_t pc, sp, ea, ea2;
	uint8_t r[8], r2[8];   // both sets
	uint8_t psw;
	uint8_t ie, ieNext;    // EI counts from the instruction after the next
	uint8_t halted;        // 1: HLT, 2: STOP
	uint16_t asked;        // interrupts that wait, a bit each; bits 1 to 10 are in the order of the masks' bits
	uint8_t tests;         // the test flags without an interrupt: AN4 to AN7, SB
	uint8_t nmi, int1, int2;   // the lines as they are, asserted or not
	uint8_t out[5];        // the ports' latches
	uint8_t mode[5];       // MA, MB, MC, (none), MF: which bits are inputs
	uint8_t mm, mcc, tmm, etmm, eom, sml, smh, anm, zcm, mkl, mkh;
	uint8_t tm[2], count[2];           // the timers' ends and counts
	uint8_t lv[2], co[2], to, ci;      // the output flip-flops and levels
	uint8_t txb, rxb, txd, rxd, sck, edge, sending, txCount, rxCount;
	uint8_t cr[4], sample, sampled, analogIn, analogOut;       // the converter
	uint16_t txShift, rxShift, ecnt, ecpt, etm[2];
	int32_t over[4];       // states toward a step of each timer and of the serial clock
	int32_t analogClock, analogTime;
	uint8_t ram[256];      // at FF00, while MM lets it be there
};

#endif
