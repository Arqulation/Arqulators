/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_V30_H
#define ARQULATORS_V30_H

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

// The NEC V30MZ, the WonderSwan's CPU: its registers. It runs the 80186's instructions, without the
// V20/V30's extended ones or their 8080 mode, with timings of its own. Its instructions are in v30.inc,
// which a machine includes after defining its bus and clock (v30.inc lists what), so the compiler inlines
// the bus into the CPU. Other members of NEC's 16-bit family (the V30, V33, V35 of arcade boards) would
// come in as compile-time switches, each measured first; only the V30MZ is here now.
//
// The registers have NEC's names; Intel's are in the comments.

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the byte registers are the word registers' halves");

// PSW bits (Intel's FLAGS).
enum {
	V30_CY = 0,   // carry
	V30_P = 2,    // parity
	V30_AC = 4,   // auxiliary carry
	V30_Z = 6,    // zero
	V30_S = 7,    // sign
	V30_BRK = 8,  // break (trap)
	V30_IE = 9,   // interrupt enable
	V30_DIR = 10, // direction
	V30_V = 11,   // overflow
	V30_MD = 15,  // mode (unused, kept for the V30HL's sake, as ares has it)
};

struct V30 {
	u16 r[8];        // AW CW DW BW SP BP IX IY (AX CX DX BX SP BP SI DI)
	u16 s[4];        // DS1 PS SS DS0 (ES CS SS DS)
	u16 pc;          // PC (IP)
	u16 pfp;         // where the prefetch queue reads next, in PS
	u16 psw;         // as stored: reading it gives (psw & 0x8fd5) | 0x7002 (v30Psw)
	u16 prefixCount; // prefixes before this instruction (an interrupt in a repeat goes back to the first)
	u16 modrmSegment, modrmAddress;
	u8 pf[16];       // the prefetch queue: pfSize bytes from pf[pfHead], wrapping
	u8 pfHead, pfSize;
	u8 pfw;          // clocks counted toward the prefetch's next bus access
	u8 opcode;
	u8 prefixLock, prefixRepeat, prefixSegment; // the prefixes' opcodes, 0 for none
	u8 modrmMod, modrmReg, modrmMem, modrmUseAddress;
	u8 halt;         // HLT executed: no instructions until an interrupt
	u8 poll;         // 0: no interrupt between this instruction and the next
	u8 prefix;       // this instruction was a prefix (or a repeat goes on): its prefixes are kept
	u8 interrupt;    // IE as it was before this instruction
	u8 brk;          // BRK as it was before this instruction
	u8 nmi;          // the NMI line
	u8 mulCarry;     // the last multiplies' CY (and V): bit 0 of the 8 x 8 bit ones, bit 1 of the 16 x 16
};
_Static_assert(sizeof(struct V30) == 70, "struct V30 has no padding");

#endif
