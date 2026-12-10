/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_MCS48_H
#define ARQULATORS_MCS48_H

#include <stdbool.h>
#include <stdint.h>

// Intel's MCS-48 family (the 8048 and 8049, and the 8035, 8039 and 8040 without their ROM): its
// registers. The instructions are in mcs48.inc, which each machine includes with its pins defined
// (mcs48.inc lists what), so they are inlined into every instruction.

// The program status word: carry, auxiliary carry, flag 0, register bank, a bit that reads 1, and the
// stack pointer
enum {
	MCS48_CY = 0x80, MCS48_AC = 0x40, MCS48_F0 = 0x20, MCS48_BS = 0x10, MCS48_PSW_ONE = 0x08, MCS48_SP = 0x07
};

// The timer/counter's input: none (stopped), the prescaler (STRT T) or T1's falling edges (STRT CNT)
enum { MCS48_STOPPED, MCS48_TIMER, MCS48_COUNTER };

struct Mcs48 {
	// The program counter's 12 bits: 11 count, bit 11 changes only on a jump, a call or a return
	uint16_t pc;
	uint8_t a, psw;
	bool f1;
	// The memory bank flip-flop (SEL MB0, SEL MB1), which a JMP or CALL copies to PC bit 11
	bool dbf;
	// The latches of ports 1 and 2 and of the BUS
	uint8_t p1, p2, bus;
	// The timer/event counter, its input, and the prescaler's count of machine cycles toward the next
	// step of the timer (0-31)
	uint8_t timer, timerMode, prescaler;
	// The timer flag (JTF), the timer interrupt latched until its call, and T1's level at the end of the
	// last instruction (the counter counts its falls)
	bool timerFlag, timerRequest, t1;
	// Machine cycles before the interrupt logic sees a new timer interrupt request (0-2)
	uint8_t timerDelay;
	// Interrupt enables (EN I, EN TCNTI), and the interrupt in progress flip-flop, which locks out every
	// other interrupt and holds A11 low until RETR
	bool intEnabled, timerIntEnabled, inInterrupt;
	// ENT0 CLK: T0 gives out the state clock until reset
	bool clockOut;
	// The resident data memory: 64 bytes in the 8048, 128 in the 8049, 256 in the 8050; registers 0-7
	// and 24-31, the stack at 8-23
	uint8_t ram[256];
};

#endif
