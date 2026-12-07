/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_Z80_H
#define ARQULATORS_Z80_H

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

// The Zilog Z80, for any emulator whose machine has one (arqGEN's Mega Drive, Master System and SG-1000,
// arqMDL's Model 1 I/O board): its registers. The instructions are in z80.inc, which each machine that has
// one includes after defining its bus and clock (z80.inc lists what), so the compiler inlines the bus into
// the CPU. z80.inc's register names (A, PC, SP and the rest) are macros until its end, so it goes in a
// source file of its own beside another processor's that names its registers the same way.

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the register pairs are laid out for a little-endian host");

union Z80Pair {
	u16 word;
	struct {
		u8 lo, hi;
	} byte;
};

// CMOS: out (c) writes 0x00. NMOS: out (c) writes 0xff, and an interrupt during "ld a,i" or "ld a,r"
// clears PF. (As ares has them.)
enum { MOSFET_CMOS, MOSFET_NMOS };
enum { PREFIX_HL, PREFIX_IX, PREFIX_IY };

struct Z80 {
	u8 mosfet, prefix;
	// AF's low byte is only the flags while they are packed (z80PackFlags): they are kept apart below.
	union Z80Pair af, af_, bc, bc_, de, de_, hl, hl_, ix, iy, ir, wz;
	u16 sp, pc;
	u8 cf, nf, pf, xf, hf, yf, zf, sf;
	u8 ei;    // "ei" executed last
	u8 p;     // "ld a,i" or "ld a,r" executed last
	u8 q;     // an opcode that updated the flags executed last
	u8 halt;  // "halt" executed
	u8 iff1, iff2;
	u8 im;    // interrupt mode (0-2)
};

#endif
