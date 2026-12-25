/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_X86_H
#define ARQULATORS_X86_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Intel's x86 family: its registers. Its instructions are in x86.inc, which a machine includes after defining
// its bus (x86.inc lists what), so the compiler inlines the bus into the CPU. The registers are 32 bits wide and
// the segments have their bases beside them for the 386 and later; so far the 8086 and 8088 are here.

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the byte registers are the word registers' halves");

enum { X86_AX, X86_CX, X86_DX, X86_BX, X86_SP, X86_BP, X86_SI, X86_DI };
enum { X86_ES, X86_CS, X86_SS, X86_DS, X86_FS, X86_GS };
enum {
	X86_CF = 0x001, X86_PF = 0x004, X86_AF = 0x010, X86_ZF = 0x040, X86_SF = 0x080,
	X86_TF = 0x100, X86_IF = 0x200, X86_DF = 0x400, X86_OF = 0x800,
	X86_ARITHMETIC = X86_CF | X86_PF | X86_AF | X86_ZF | X86_SF | X86_OF,
};

enum X86Cycle { X86_IDLE, X86_FETCH, X86_READ, X86_WRITE, X86_IN, X86_OUT, X86_ACK, X86_HALT };

struct X86 {
	uint32_t r[8];        // AX CX DX BX SP BP SI DI
	uint32_t base[6];     // where each segment starts
	uint32_t ip;
	uint32_t flags;       // as PUSHF gives them
	uint32_t address;     // the last effective address: what a memory instruction given a register uses
	uint16_t s[6];        // ES CS SS DS FS GS
	uint16_t bus;         // the last word read or written as data: what a far pointer in a register starts with
	uint8_t halted;       // HLT: nothing until an interrupt
	uint8_t inhibit;      // no interrupt or trap before the next instruction (a segment register was loaded)
	uint8_t irq;          // the INTR line
	uint8_t nmi;          // an edge on NMI, not yet taken
	// The bus unit: what it has fetched ahead, and the bus cycle it is in
	uint8_t queue[6];     // the next instruction bytes, those from ip on
	uint8_t queued;       // how many
	uint8_t t;            // the clock of the bus cycle, 1 to 4; 0 idle
	uint8_t cycle;        // what it is: enum X86Cycle
	uint8_t next;         // the cycle decided on, to start in the clock after the next, or after T4
	uint8_t again;        // the cycle asked for is a word's first half
	uint8_t waits;        // wait states still to come before T4
	uint8_t rested;       // it has been idle for a clock
	uint8_t suspended;    // no fetching (a jump is on its way)
	uint8_t asked;        // the cycle the execution unit is waiting for, 0 none
	uint8_t arriving;     // bytes the last fetch brought, not yet to be read
	uint8_t reserved[2];
};
_Static_assert(sizeof(struct X86) == 104, "struct X86 has no padding");

#endif
