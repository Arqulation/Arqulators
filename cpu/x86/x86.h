/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_X86_H
#define ARQULATORS_X86_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Intel's x86 family: its registers. Its instructions are in x86.inc, which a machine includes after defining
// its bus (x86.inc lists what), so the compiler inlines the bus into the CPU. That one is the 8086 and 8088, a clock at a
// time; x86p.inc has the 80286 with its protection, an instruction at
// a time, and x86e.inc after it the 80386 with its 32 bits and the 80486 with its floating-point unit.

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the byte registers are the word registers' halves");

enum { X86_AX, X86_CX, X86_DX, X86_BX, X86_SP, X86_BP, X86_SI, X86_DI };
enum { X86_ES, X86_CS, X86_SS, X86_DS, X86_FS, X86_GS };
enum {
	X86_CF = 0x001, X86_PF = 0x004, X86_AF = 0x010, X86_ZF = 0x040, X86_SF = 0x080,
	X86_TF = 0x100, X86_IF = 0x200, X86_DF = 0x400, X86_OF = 0x800, X86_IOPL = 0x3000, X86_NT = 0x4000,
	X86_RF = 0x10000, X86_VM = 0x20000, X86_AC = 0x40000,
	X86_ARITHMETIC = X86_CF | X86_PF | X86_AF | X86_ZF | X86_SF | X86_OF,
};

enum X86Cycle { X86_IDLE, X86_FETCH, X86_READ, X86_WRITE, X86_IN, X86_OUT, X86_ACK, X86_HALT };

enum X86Care { X86_PAGED = 1, X86_WATCHED = 2, X86_ALIGNED = 4 };   // it has pages; an address is waited for; one may have to be even

enum X86Due { X86_NOTHING, X86_TRAP, X86_NMI, X86_INTR };

// What a segment may be used for
enum X86Rights { X86_READABLE = 1, X86_WRITABLE = 2, X86_DOWN = 4, X86_CODE = 8, X86_CONFORMING = 16, X86_LEVEL = 32,
	X86_BIG = 128 };                // (LEVEL times the privilege level; WIDE is 32 bits where the descriptor doesn't say otherwise)
enum { X86_PE = 1, X86_MP = 2, X86_EM = 4, X86_TS = 8, X86_ET = 16, X86_NE = 32, X86_WP = 0x10000, X86_AM = 0x40000, X86_NW = 0x20000000, X86_CD = 0x40000000 };
static uint32_t const X86_PG = 0x80000000;   // the machine status word, and what became of it

enum X86Model { X86_386, X86_486, X86_PENTIUM, X86_PENTIUM_MMX };
enum { X86_VIF = 0x80000, X86_VIP = 0x100000, X86_ID = 0x200000 };           // the Pentium's flags
enum { X86_VME = 1, X86_PVI = 2, X86_TSD = 4, X86_DE = 8, X86_PSE = 16, X86_MCE = 64 };   // and its fourth control register

// The floating-point unit's registers
struct X87 {
	uint64_t m[8];        // the significands, by their places: the top of the stack is in the status word
	uint16_t se[8];       // the signs and exponents
	uint32_t ip, data;    // where the last instruction was that wasn't for control, and its operand
	uint16_t cs, ds;
	uint16_t opcode;      // its eleven bits
	uint16_t control, status;
	uint8_t used;         // a bit for each place that isn't empty
	uint8_t ignored;      // the board has said to go on after the error there is
	uint32_t reserved;
};
_Static_assert(sizeof(struct X87) == 64 + 16 + 8 + 4 + 6 + 2 + 4, "struct X87 has no padding");

enum { X86_DATA_PAGE_BITS = 8, X86_DATA_PAGES = 1 << X86_DATA_PAGE_BITS, X86_CODE_PAGES = 64 };
struct X86 {
	uint32_t r[8];        // AX CX DX BX SP BP SI DI
	uint32_t base[6];     // where each segment starts
	uint32_t ip;
	uint32_t flags;       // as PUSHF gives them
	uint32_t address;     // the last effective address: what a memory instruction given a register uses
	uint16_t s[6];        // ES CS SS DS FS GS
	uint16_t bus;         // the last word read or written as data: what a far pointer in a register starts with
	uint8_t halted;       // HLT: nothing until an interrupt
	uint8_t inhibit;      // before the next instruction: 1 no interrupt or trap (a segment register was loaded), 2 no INTR (STI)
	uint8_t irq;          // the INTR line
	uint8_t nmi;          // an edge on NMI, not yet taken
	uint8_t test;         // the TEST line, high: WAIT waits (an 8087 is busy)
	uint8_t tested;       // TEST as it was in the last clock
	uint8_t due;          // what comes before the next instruction: enum X86Due
	uint8_t seen;         // INTR and NMI as they were in the last clocks, two bits a clock, the latest lowest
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
	uint8_t waited;       // clocks since the instruction ended with none of the next one's bytes fetched, up to 4
	uint8_t barred;       // while so waiting: no interrupt may come...
	uint8_t held;         // ...or no INTR
	uint8_t halting;      // the bus unit has a halt cycle to do
	uint8_t flushed;      // the queue was emptied in the last clock
	uint8_t trapped;      // the instruction that ended began with TF set, and its trap hasn't come yet
	uint8_t tracing;      // TF, as the next instruction begins with it
	uint8_t care;         // the 80386's memory isn't just there: enum X86Care
	uint8_t taskWide;     // the task's state segment is an 80386's
	uint8_t model;        // of those x86e.inc has: enum X86Model
	// From the 80286 on: what the segments' descriptors said, and the system's registers
	uint32_t limit[6];    // the last offset there is, or with X86_DOWN the last there isn't
	uint8_t rights[6];    // enum X86Rights
	uint8_t cpl;          // the privilege level
	uint8_t shut;         // a fault came while a double one was delivered: nothing until a reset
	uint32_t cr0;         // the 80286's machine status word
	uint32_t gdt, idt;    // the tables' bases
	uint16_t gdtLimit, idtLimit;
	uint16_t ldtr, tr;    // the selectors
	uint32_t ldt, ldtLimit, tss, tssLimit;
	// From the 80386 on
	uint32_t cr2, cr3;
	uint32_t dr[8];       // (4 and 5 are 6 and 7)
	uint32_t tlb[X86_DATA_PAGES + X86_CODE_PAGES][2]; // pages lately used: the linear one, with 1 when there is one, and its entry in the tables. Those of data, then those of code
	struct X87 fpu;       // the 80486's
	// From the Pentium on
	uint32_t cr4;
	uint32_t events;      // what its two counters are asked to count
	uint64_t counters[2]; // (those of clocks: from when they began)
	uint64_t began;       // when the time stamp counter was 0
	uint64_t pipe;        // what its two pipes are doing: struct X86tPipe
};
_Static_assert(sizeof(struct X86) == 116 + 24 + 8 + 4 + 8 + 8 + 16 + 40 + 8 * (X86_DATA_PAGES + X86_CODE_PAGES) + sizeof(struct X87) + 40, "struct X86 has no padding");

#endif
