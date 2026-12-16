/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_TLCS900_H
#define ARQULATORS_TLCS900_H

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

// The Toshiba TLCS-900/H, the Neo Geo Pocket's CPU (in its TMP95C061): its registers. Its instructions
// are in tlcs900.inc, which a machine includes after defining its bus and clock (tlcs900.inc lists
// what), so the compiler inlines the bus into the CPU. The peripherals around it on the chip (timers,
// serial, ports, the interrupt controller, which starts micro DMA) are the machine's.

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the byte registers are the long registers' bytes");

struct Tlcs900 {
	u32 bank[4][4];  // the four register banks' XWA XBC XDE XHL
	u32 x[4];        // XIX XIY XIZ XSP
	u32 pc;
	u32 dma[3][4];   // micro DMA channels 0-3: sources (DMAS), destinations (DMAD), modes (DMAM: the
	                 // count in bits 0-15, the mode in 16-31)
	u32 intnest;     // INTNEST: interrupts taken and not yet returned from (16 bits)
	u32 mar;         // A0-A23 and D0-D15: what the machine's bus last carried, which the machine keeps
	u16 mdr;
	u8 cf, nf, vf, hf, zf, sf; // F, a byte each (0 or 1)
	u8 ca, na, va, ha, za, sa; // F'
	u8 rfp;          // the register file pointer: the bank of the current registers (0-3)
	u8 iff;          // the interrupt mask (0-7)
	u8 op;           // this instruction's first byte
	u8 halt;         // HALT executed: the machine runs no instructions until an interrupt
	u8 pic;          // clocks counted toward the prefetch's next bus access (8 bits, as ares has it)
	u8 piq[4];       // the prefetch queue: piqSize bytes from piq[piqHead], wrapping
	u8 piqHead, piqSize;
	u8 repeat;       // LDIR, LDDR, CPIR or CPDR stopped between steps for the machine (TLCS_PAUSE): 1 to 4
	                 // in bits 0-3, its size (1 or 2) in bits 4-7; 0 when none is
	u8 repeatTarget; // its long registers' codes (0xe0 + 4 * n): LDIR and LDDR's target and source, CPIR
	u8 repeatSource; // and CPDR's pointer in repeatSource (repeatTarget 0)
};
_Static_assert(sizeof(struct Tlcs900) == 168, "struct Tlcs900 has no padding");

#endif
