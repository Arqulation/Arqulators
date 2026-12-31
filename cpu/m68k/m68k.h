/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_M68K_H
#define ARQULATORS_M68K_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
#ifndef BIT
#define BIT(x, n) ((unsigned) ((x) >> (n)) & 1u)
#define BITS(x, lo, hi) ((unsigned) ((x) >> (lo)) & ((1u << ((hi) - (lo) + 1)) - 1))
#endif

// The Motorola MC68000, for any emulator whose machine has one (arqGEN's Mega Drive and Mega CD): its
// registers. The instructions are in m68k.inc, which each machine that has one includes after defining its
// bus and clock (m68k.inc lists what), so the compiler inlines the bus into the CPU. A machine with two
// includes it in two source files.
//
// The MC68HC000 and MC68EC000 are this core too: Motorola's M68000 User's Manual has them object-code
// compatible with the MC68000, with one set of timing tables for all three. The one instruction its
// manuals disagree on is MOVE from SR on the MC68EC000 (M68K_SR_PRIVILEGED below).
//
// Compile-time switches, off unless defined:
//   M68K_FAULTS          (before this header) the registers an address error needs (M68K_ADDRESS_ERROR,
//                        in m68k.inc)
//   M68K_SR_PRIVILEGED   (before m68k.inc) MOVE from SR is privileged, as on the MC68010. Motorola's
//                        Programmer's Reference Manual lists the MC68EC000 with it; the User's Manual says
//                        the MC68010 only.
//   M68K_SCC68070     (before this header) Philips's SCC68070, whose processor runs the MC68000's programs
//                        but stacks an exception with a format word under the program counter, which RTE
//                        reads, and a bus or address error (with M68K_FAULTS) as 17 words. Addresses reach
//                        the bus with all 32 bits, for the machine to find the on-chip parts by. m68k.inc's
//                        m_rte070 and m_fault say what is done and what is still open.
//   M68K_SPLIT           (before m68k.inc) each instruction case is a function of its own, reached through
//                        a table, in place of one function holding all of them. It runs the same code; the
//                        compiler makes it with a fraction of the memory.

struct M68000 {
	struct {
		u32 d[8];  // data registers
		u32 a[8];  // address registers (a7 = s ? ssp : usp)
		u32 sp;    // the inactive stack pointer (s ? usp : ssp)
		u32 pc;
		bool c, v, z, n, x;
		u8 i;      // interrupt mask
		bool s;    // supervisor mode
		bool t;    // trace mode
		u16 irc;   // the instruction prefetched from external memory
		u16 ir;    // the instruction being decoded
		u16 ird;   // the instruction being executed
		bool stop, reset;
#ifdef M68K_FAULTS
		// For a machine that takes address errors (M68K_ADDRESS_ERROR in m68k.inc):
		bool fault;        // an address error waits to be processed
		bool faulting;     // one is being processed (another now halts the processor)
		bool halt;         // halted by a double fault, until reset
		u32 faultAddress;  // the address accessed
		u16 faultStatus;   // bit 4: read, bit 3: in another exception's processing, bits 0-2: the function code
#ifdef M68K_SCC68070
		u32 faultData;     // what a write that failed was writing
		u32 faultPc;       // the address of the instruction being executed
#endif
#endif
	} r;
};

enum {
	M68K_VECTOR_LEVEL1 = 25, M68K_VECTOR_LEVEL2, M68K_VECTOR_LEVEL3, M68K_VECTOR_LEVEL4, M68K_VECTOR_LEVEL5, M68K_VECTOR_LEVEL6,
	M68K_VECTOR_LEVEL7,
};

#endif
