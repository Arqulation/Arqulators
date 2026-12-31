/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// cpustatefuzz seed rounds: save states for the shared CPUs (the Z80, 68000, 6502, ARM, SH-2, MCS-48,
// V30MZ, TLCS-900/H, 68EC020 and uPD7810), as a frontend or a netplay host could hand them over. Each round runs a CPU on random
// memory of its own from power-on, with interrupts along the way, and checks that its Loaded
// changes nothing in the state it saved (the SH-2's is in sh2StateAction: a state saved, loaded and
// saved again is the same). Then it spoils the state: all of it random, or a few fields set to 0,
// 0xFF, 0x7FFFFFFF, 0xFFFFFFFF or 0x80000000, or a few bytes changed; lets Loaded bring it into
// range, and runs the CPU on. Built with the address and undefined behaviour sanitizers, a read
// past a table, a bool that is neither 0 nor 1 or a time that overflows stops it; a CPU that never
// gets to the end of its run is a hang.
// CPUSTATE_ONLY=z80, m68k, 6502, arm, sh2, mcs48, v30, tlcs900, m68020 or upd7810: just that CPU.
//
// The SH-2 is compiled with a machine's sh2config.h: tests/CMakeLists.txt makes one that includes
// this file with CPUSTATEFUZZ_SH2CONFIG defined, which gives the part just below.

#ifdef CPUSTATEFUZZ_SH2CONFIG

// ---- The SH-2's machine (sh2config.h): 1 MiB of RAM over the whole address space, its DMA as an
// event, the accuracy mode chosen for each round.
#ifndef CPUSTATEFUZZ_SH2CONFIG_H
#define CPUSTATEFUZZ_SH2CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

void shFuzzBus(uint32_t A, uint32_t* DB, unsigned size, bool write, int32_t* dmaHax, unsigned width);
void shFuzzDmaEvent(unsigned which, int32_t ts);
extern int shFuzzMode;
extern uint16_t shFuzzRam[];

// CS0 is 16 bits wide, CS1-CS3 32.
#define SH2_BUS_CS0(c, A, DB, size, write, burstHax, dmaHax) shFuzzBus((A), (DB), (size), (write), (dmaHax), 2)
#define SH2_BUS_CS12(c, A, DB, size, write, burstHax, dmaHax) shFuzzBus((A), (DB), (size), (write), (dmaHax), 4)
#define SH2_BUS_CS3(c, A, DB, size, write, burstHax, dmaHax) shFuzzBus((A), (DB), (size), (write), (dmaHax), 4)
#define SH2_TS_DISABLED 0x7FFFFFFF
#define SH2_DMA_EVENT(c, ts) shFuzzDmaEvent((c)->which, (ts))
#define SH2_MODE shFuzzMode
#define SH2_TURN() (shFuzzMode <= SH2_MODE_FAST ? 256 : shFuzzMode == SH2_MODE_BALANCED ? 64 : 0)
#define SH2_NO_DMA_PENALTY 0
#define SH2_JIT_RAM shFuzzRam
#define SH2_JIT_RAM_BITS 20
#define SH2_PLAIN(A) ((void) (A), true)
#define SH2_CODE(A) ((A) < 0x00100000)
#define SH2_DBG(...) ((void) 0)

struct ShFuzzState {
	uint8_t* at;
};
#define SH2_STATE struct ShFuzzState
#define SH2_STATE_BYTES(sm, load, p, n) shFuzzStateBytes((sm), (load), (p), (n))
static inline void shFuzzStateBytes(struct ShFuzzState* sm, bool load, void* p, size_t n) {
	if (load) {
		memcpy(p, sm->at, n);
	} else {
		memcpy(sm->at, p, n);
	}
	sm->at += n;
}

#endif

#else

#define M68K_FAULTS
#include "arm.h"
#include "m6502.h"
#include "mcs48.h"
#include "m68k.h"
#include "m68020.h"
#include "sh2.h"
#include "tlcs900.h"
#include "upd7810.h"
#include "v30.h"
#include "z80.h"

#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// (Built with CPUSTATE_UNCHECKED, the spoilt states go in unchecked, and the CPUs' own code may have
// no Loaded: what the checks are for. The SH-2's is in sh2.c either way.)
#ifdef CPUSTATE_UNCHECKED
#define CHECKED(call) ((void) 0)
#else
#define CHECKED(call) call
#endif

static uint64_t fuzzRandom;

static uint32_t fuzzNext(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static void fuzzBytes(void* p, size_t n) {
	uint8_t* const b = p;
	for (size_t i = 0; i < n; i++) {
		// Mostly any byte; now and then the ends of a range
		uint32_t const r = fuzzNext();
		b[i] = r % 8 == 0 ? 0xFF : r % 8 == 1 ? 0 : (uint8_t) (r >> 8);
	}
}

// Random memory for a CPU to run.
static void fuzzFill(void* p, size_t n) {
	uint8_t* const b = p;
	for (size_t i = 0; i < n; i += 4) {
		uint32_t const r = fuzzNext();
		memcpy(b + i, &r, n - i < 4 ? n - i : 4);
	}
}

// A state spoilt as a crafted one could be: all of it, a few fields at the ends of their ranges, or a
// few bytes.
static void spoil(void* p, size_t n) {
	static const uint32_t ends[] = { 0, 0xFF, 0x7FFFFFFF, 0xFFFFFFFF, 0x80000000 };
	uint8_t* const b = p;
	switch (fuzzNext() % 3) {
	case 0:
		fuzzBytes(p, n);
		break;
	case 1:
		for (unsigned k = 1 + fuzzNext() % 8; k--;) {
			uint32_t const v = ends[fuzzNext() % 5];
			if (fuzzNext() % 2) {
				memcpy(b + fuzzNext() % (n / 4) * 4, &v, 4);
			} else {
				b[fuzzNext() % n] = (uint8_t) v;
			}
		}
		break;
	default:
		for (unsigned k = 1 + fuzzNext() % 8; k--;) {
			b[fuzzNext() % n] = (uint8_t) fuzzNext();
		}
		break;
	}
}

static unsigned failures;

static void check(bool ok, const char* cpu, const char* what, unsigned round) {
	if (!ok && failures++ < 20) {
		printf("%s, round %u: %s\n", cpu, round, what);
	}
}

// ---- The Z80: 64 KiB of RAM, ports that answer at random

static struct Z80 cpuZ80;
static uint8_t z80Ram[65536];
#define z80 cpuZ80
#define Z80_STEP(clocks) ((void) (clocks))
#define Z80_READ(address) z80Ram[(u16) (address)]
#define Z80_FETCH(address) z80Ram[(u16) (address)]
#define Z80_WRITE(address, data) (z80Ram[(u16) (address)] = (data))
#define Z80_IN(address) ((void) (address), (u8) fuzzNext())
#define Z80_OUT(address, data) ((void) (address), (void) (data))
// (The 68000 has an instructionNOP of its own.)
#define instructionNOP z80InstructionNOP
#include "z80.inc"
#undef instructionNOP
#undef z80

static void z80Run(unsigned instructions) {
	for (unsigned n = 0; n < instructions; n++) {
		uint32_t const r = fuzzNext();
		if (r % 97 == 0) {
			z80Nmi();
		} else if (r % 13 == 0) {
			z80Irq((u8) (r >> 8));
		}
		z80Instruction();
	}
}

static void z80Round(unsigned round) {
	fuzzFill(z80Ram, sizeof z80Ram);
	z80Power(fuzzNext() & 1 ? MOSFET_CMOS : MOSFET_NMOS);
	z80Run(4000);
	struct Z80 const saved = cpuZ80;
	CHECKED(z80Loaded());
	check(!memcmp(&saved, &cpuZ80, sizeof saved), "Z80", "Loaded changed a state the CPU saved", round);
	spoil(&cpuZ80, sizeof cpuZ80);
	CHECKED(z80Loaded());
	z80Run(4000);
}

// ---- The V30MZ: 1 MiB of RAM, buses of both widths and speeds, ports that answer at random

static struct V30 cpuV30;
static uint8_t v30Ram[1 << 20];
#define v30 cpuV30
#define V30_STEP(clocks) ((void) (clocks))
#define V30_WIDTH(address) ((address) >> 16 & 1 ? 1u : 2u)
#define V30_SPEED(address) (1u + ((address) >> 17 & 1))
#define V30_READ(address) v30Ram[(address) & 0xfffff]
#define V30_WRITE(address, data) (v30Ram[(address) & 0xfffff] = (data))
#define V30_IOWIDTH(port) ((port) >= 0xc0 && (port) <= 0xff ? 1u : 2u)
#define V30_IOSPEED(port) ((void) (port), 1u)
#define V30_IN(port) ((void) (port), (u8) fuzzNext())
#define V30_OUT(port, data) ((void) (port), (void) (data))
#include "v30.inc"
#undef v30

static void v30Run(unsigned instructions) {
	for (unsigned n = 0; n < instructions; n++) {
		uint32_t const r = fuzzNext();
		v30Nmi(r % 97 == 0);
		if (r % 13 == 0 && cpuV30.poll) {
			v30Irq((u8) (r >> 8));
		}
		v30Instruction();
	}
}

static void v30Round(unsigned round) {
	fuzzFill(v30Ram, sizeof v30Ram);
	v30Power();
	v30Run(4000);
	struct V30 const saved = cpuV30;
	CHECKED(v30Loaded());
	check(!memcmp(&saved, &cpuV30, sizeof saved), "V30MZ", "Loaded changed a state the CPU saved", round);
	spoil(&cpuV30, sizeof cpuV30);
	CHECKED(v30Loaded());
	v30Run(4000);
}

// ---- The TLCS-900/H: 1 MiB of RAM seen all over the 24-bit address space, buses of both widths and
// speeds, interrupts and micro DMA along the way

static struct Tlcs900 cpuTlcs;
static uint8_t tlcsRam[1 << 20];

static uint32_t tlcsFuzzRead(uint32_t size, uint32_t address) {
	uint32_t data = 0;
	for (uint32_t n = 0; n < size; n++) {
		data |= (uint32_t) tlcsRam[(address + n) & 0xfffff] << 8 * n;
	}
	return data;
}

static void tlcsFuzzWrite(uint32_t size, uint32_t address, uint32_t data) {
	for (uint32_t n = 0; n < size; n++) {
		tlcsRam[(address + n) & 0xfffff] = (uint8_t) (data >> 8 * n);
	}
}

#define tlcs cpuTlcs
#define TLCS_STEP(clocks) ((void) (clocks))
#define TLCS_WIDTH(address) ((address) >> 16 & 1 ? 1u : 2u)
#define TLCS_SPEED(size, address) ((size) * (1u + ((address) >> 17 & 1)))
#define TLCS_READ(size, address) tlcsFuzzRead((size), (address))
#define TLCS_WRITE(size, address, data) tlcsFuzzWrite((size), (address), (data))
// Block instructions stopped between steps now and then, so states carry one part way (tlcs.repeat)
static unsigned tlcsPauseTick;
#define TLCS_PAUSE() (++tlcsPauseTick % 5 == 0)
#include "tlcs900.inc"
#undef tlcs

static void tlcsRun(unsigned instructions) {
	for (unsigned n = 0; n < instructions; n++) {
		uint32_t const r = fuzzNext();
		if (cpuTlcs.repeat) {
			// a stopped block instruction goes on first, as a machine has it
		} else if (r % 23 == 0) {
			tlcsInterrupt((u8) (r >> 8));
			cpuTlcs.iff = (u8) (r >> 16 & 7);
			cpuTlcs.halt = 0;
		} else if (r % 29 == 0) {
			tlcsDma(r >> 8 & 3);
		}
		if (cpuTlcs.halt && !cpuTlcs.repeat) {
			cpuTlcs.halt = 0;
		} else {
			tlcsInstruction();
		}
	}
}

static void tlcsRound(unsigned round) {
	fuzzFill(tlcsRam, sizeof tlcsRam);
	tlcsPower();
	tlcsRun(4000);
	struct Tlcs900 const saved = cpuTlcs;
	CHECKED(tlcsLoaded());
	check(!memcmp(&saved, &cpuTlcs, sizeof saved), "TLCS-900/H", "Loaded changed a state the CPU saved", round);
	spoil(&cpuTlcs, sizeof cpuTlcs);
	CHECKED(tlcsLoaded());
	tlcsRun(4000);
}

// ---- The 68000: 64 KiB of RAM mirrored through the address space, with address errors

static struct M68000 cpuM68k;
static uint16_t m68kRam[32768];
static jmp_buf m68kError;

static void m68kWriteRam(bool upper, bool lower, uint32_t address, uint16_t data) {
	uint16_t* const word = &m68kRam[address >> 1 & 32767];
	*word = (uint16_t) ((upper ? data & 0xff00 : *word & 0xff00) | (lower ? data & 0x00ff : *word & 0x00ff));
}

#define m68k cpuM68k
#define M68K_IDLE(clocks) ((void) (clocks))
#define M68K_WAIT(clocks) ((void) (clocks))
#define M68K_READ(upper, lower, address, data) m68kRam[(address) >> 1 & 32767]
#define M68K_WRITE(upper, lower, address, data) m68kWriteRam((upper), (lower), (address), (data))
#define M68K_LOCKABLE true
#define M68K_ADDRESS_ERROR() longjmp(m68kError, 1)
#define M68K_SPLIT
#include "m68k.inc"
#undef m68k

// One instruction, or an interrupt first; an address error leaves it for the next to process.
static void m68kStep(uint32_t r) {
	if (setjmp(m68kError)) {
		return;
	}
	if (r % 53 == 0) {
		uint32_t const level = 1 + (r >> 8) % 7;
		if (level > cpuM68k.r.i) {
			m68kInterrupt(M68K_VECTOR_LEVEL1 + level - 1, level);
		}
	}
	m68kInstruction();
}

static void m68kRun(unsigned instructions) {
	for (unsigned n = 0; n < instructions; n++) {
		m68kStep(fuzzNext());
	}
}

static void m68kRound(unsigned round) {
	fuzzFill(m68kRam, sizeof m68kRam);
	m68kPower();
	m68kRun(4000);
	struct M68000 const saved = cpuM68k;
	CHECKED(m68kLoaded());
	check(!memcmp(&saved, &cpuM68k, sizeof saved), "68000", "Loaded changed a state the CPU saved", round);
	spoil(&cpuM68k, sizeof cpuM68k);
	CHECKED(m68kLoaded());
	m68kRun(4000);
}

// ---- The 68EC020: 64 KiB of RAM mirrored through the address space, with everything it can take an exception for

static struct M68020 cpuM68020;
static uint8_t m68020Ram[65536];
static unsigned m68020FuzzLevel;

static uint32_t m68020FuzzRead(int size, uint32_t address) {
	uint32_t v = 0;
	for (int i = 0; i < size; i++) {
		v = v << 8 | m68020Ram[(address + (uint32_t) i) & 0xFFFF];
	}
	return v;
}

static void m68020FuzzWrite(int size, uint32_t address, uint32_t data) {
	for (int i = 0; i < size; i++) {
		m68020Ram[(address + (uint32_t) i) & 0xFFFF] = (uint8_t) (data >> (size - 1 - i) * 8);
	}
}

#define m68020 cpuM68020
#define M68020_IDLE(clocks) ((void) (clocks))
#define M68020_READ(size, address) m68020FuzzRead((size), (address))
#define M68020_WRITE(size, address, data) m68020FuzzWrite((size), (address), (data))
#define M68020_FETCH(address) m68020FuzzRead(4, (address))
#define M68020_LEVEL() m68020FuzzLevel
#define M68020_ACKNOWLEDGE(level) ((void) (level), fuzzNext() & 0xFF)
#include "m68020.inc"
#undef m68020
#undef cpu
#undef ALWAYS

static void m68020Run(unsigned instructions) {
	for (unsigned n = 0; n < instructions; n++) {
		uint32_t const r = fuzzNext();
		if (r % 53 == 0) {
			m68020FuzzLevel = (r >> 8) % 8;
		}
		if (r % 997 == 0) {
			m68020Reset();
		}
		m68020Instruction();
	}
}

static void m68020Round(unsigned round) {
	fuzzFill(m68020Ram, sizeof m68020Ram);
	m68020Power();
	m68020Reset();
	m68020Run(4000);
	struct M68020 const saved = cpuM68020;
	CHECKED(m68020Loaded());
	check(!memcmp(&saved, &cpuM68020, sizeof saved), "68EC020", "Loaded changed a state the CPU saved", round);
	spoil(&cpuM68020, sizeof cpuM68020);
	CHECKED(m68020Loaded());
	m68020Run(4000);
}

// ---- The uPD7810 family: 64 KiB of RAM, ports and an analog input that answer at random

static struct Upd7810 cpuUpd;
static uint8_t updRam[65536];
#define upd cpuUpd
#define UPD_READ(a) updRam[(uint16_t) (a)]
#define UPD_WRITE(a, data) (updRam[(uint16_t) (a)] = (data))
#define UPD_PORT_IN(n) ((void) (n), (uint8_t) fuzzNext())
#define UPD_ANALOG(n) ((void) (n), (uint8_t) fuzzNext())
#define UPD_RXD() (fuzzNext() & 1)
#include "upd7810.inc"
#undef upd

static void updFuzzRun(unsigned turns) {
	for (unsigned n = 0; n < turns; n++) {
		uint32_t const r = fuzzNext();
		if (r % 7 == 0) {
			updInt1(r >> 8 & 1);
		} else if (r % 11 == 0) {
			updInt2(r >> 8 & 1);
		} else if (r % 97 == 0) {
			updNmi(r >> 8 & 1);
		}
		updRun(cpuUpd.clock + 40);
	}
	updFrame(cpuUpd.clock);
}

static void updRound(unsigned round) {
	fuzzFill(updRam, sizeof updRam);
	updPower();
	updFuzzRun(1000);
	struct Upd7810 const saved = cpuUpd;
	CHECKED(updLoaded());
	check(!memcmp(&saved, &cpuUpd, sizeof saved), "uPD7810", "Loaded changed a state the CPU saved", round);
	spoil(&cpuUpd, sizeof cpuUpd);
	CHECKED(updLoaded());
	updFuzzRun(1000);
}

// ---- The 6502: 64 KiB of RAM, as the NMOS chip, the 65SC02 and WDC's 65C02

struct FuzzMos {
	uint8_t ram[65536];
};
#define M6502_BUS struct FuzzMos
#define M6502_RD(m, a) ((m)->ram[(a)])
#define M6502_WR(m, a, v) ((m)->ram[(a)] = (v))

#define M6502_NAME(x) fuzzNmos##x
#define M6502_CMOS 0
#include "m6502.inc"
#undef M6502_NAME
#undef M6502_CMOS

#define M6502_NAME(x) fuzzSc02##x
#define M6502_CMOS 1
#include "m6502.inc"
#undef M6502_NAME
#undef M6502_CMOS

#define M6502_NAME(x) fuzzWdc##x
#define M6502_CMOS 3
#include "m6502.inc"
#undef M6502_NAME
#undef M6502_CMOS

struct FuzzMosChip {
	const char* name;
	void (*reset)(struct FuzzMos*, struct M6502*);
	void (*step)(struct FuzzMos*, struct M6502*);
	void (*loaded)(struct M6502*);
};

static void mosRun(const struct FuzzMosChip* chip, struct FuzzMos* m, struct M6502* c, unsigned instructions) {
	for (unsigned n = 0; n < instructions; n++) {
		uint32_t const r = fuzzNext();
		if (r % 211 == 0) {
			c->nmi = true;
		}
		if (r % 7 == 0) {
			c->irq = (uint8_t) (r >> 8 & 3);
		}
		chip->step(m, c);
	}
}

static void mosRound(const struct FuzzMosChip* chip, unsigned round) {
	static struct FuzzMos m;
	static struct M6502 c;
	fuzzFill(m.ram, sizeof m.ram);
	memset(&c, 0, sizeof c);
	chip->reset(&m, &c);
	mosRun(chip, &m, &c, 4000);
	struct M6502 const saved = c;
	CHECKED(chip->loaded(&c));
	check(!memcmp(&saved, &c, sizeof saved), chip->name, "Loaded changed a state the CPU saved", round);
	spoil(&c, sizeof c);
	CHECKED(chip->loaded(&c));
	mosRun(chip, &m, &c, 4000);
}

#ifdef CPUSTATE_UNCHECKED
#define MOS_LOADED(name) NULL
#else
#define MOS_LOADED(name) name##Loaded
#endif
static const struct FuzzMosChip mosChips[] = {
	{ "6502", fuzzNmosReset, fuzzNmosStep, MOS_LOADED(fuzzNmos) },
	{ "65SC02", fuzzSc02Reset, fuzzSc02Step, MOS_LOADED(fuzzSc02) },
	{ "WDC 65C02", fuzzWdcReset, fuzzWdcStep, MOS_LOADED(fuzzWdc) },
};

// ---- The MCS-48: 4 KiB of program memory, 256 bytes of external data memory, the ports, the 8243
// and the test pins at random, as the 8049 (128 bytes of RAM)

struct FuzzMcs48 {
	uint8_t rom[4096], xram[256], expander[8];
	uint32_t pins;
};
#define MCS48_NAME(x) fuzzMcs48##x
#define MCS48_BUS struct FuzzMcs48
#define MCS48_ROM(m, a) ((m)->rom[(a)])
#define MCS48_XRD(m, a) ((m)->xram[(a)])
#define MCS48_XWR(m, a, v) ((m)->xram[(a)] = (v))
#define MCS48_IN(m, p) ((uint8_t) ((m)->pins >> (8 * (p))))
#define MCS48_OUT(m, p, v) ((void) (m), (void) (p), (void) (v))
#define MCS48_T0(m) ((m)->pins >> 24 & 1)
#define MCS48_T1(m) ((m)->pins >> 25 & 1)
#define MCS48_INT(m) ((m)->pins >> 26 & 1)
#define MCS48_EXPANDER(m, op, p, v) fuzzExpander((m), (op), (p), (v))
static uint8_t fuzzExpander(struct FuzzMcs48* m, int op, unsigned p, uint8_t v) {
	uint8_t* const port = &m->expander[p];
	*port = (uint8_t) (op == 1 ? v : op == 2 ? (*port | v) : op == 3 ? (*port & v) : *port);
	return *port;
}
#define MCS48_RAM_MASK 0x7F
#include "mcs48.inc"

static void mcs48Run(struct FuzzMcs48* m, struct Mcs48* c, unsigned instructions) {
	for (unsigned n = 0; n < instructions; n++) {
		if (n % 16 == 0) {
			m->pins = fuzzNext();
		}
		fuzzMcs48Step(m, c);
	}
}

static void mcs48Round(unsigned round) {
	static struct FuzzMcs48 m;
	static struct Mcs48 c;
	fuzzFill(&m, sizeof m);
	memset(&c, 0, sizeof c);
	fuzzMcs48Reset(&c);
	mcs48Run(&m, &c, 4000);
	struct Mcs48 const saved = c;
	CHECKED(fuzzMcs48Loaded(&c));
	check(!memcmp(&saved, &c, sizeof saved), "MCS-48", "Loaded changed a state the CPU saved", round);
	spoil(&c, sizeof c);
	CHECKED(fuzzMcs48Loaded(&c));
	mcs48Run(&m, &c, 4000);
}

// ---- The ARM (ARMv4T): 64 KiB of RAM mirrored through the address space, an IRQ line at random

struct FuzzArmCpu {
	uint32_t r[16], cpsr, spsr;
	uint32_t bank[6][7];
	uint32_t bankSpsr[6];
	uint32_t prefetch[2];
	uint32_t mode;
	bool irqMasked;
	bool fetchSeq;
};

struct FuzzArm {
	struct FuzzArmCpu cpu;
	uint8_t ram[65536];
	bool irq;
};

static uint32_t armRead(struct FuzzArm* a, uint32_t address, unsigned size) {
	uint32_t v = 0;
	memcpy(&v, &a->ram[address & 0xFFFF & ~(size - 1)], size);
	return v;
}

static void armWrite(struct FuzzArm* a, uint32_t address, uint32_t value, unsigned size) {
	memcpy(&a->ram[address & 0xFFFF & ~(size - 1)], &value, size);
}

#define ARM(name) fuzzArm##name
#define ARM_CTX struct FuzzArm*
#define ARM_CPU_TYPE struct FuzzArmCpu
#define ARM_CPU(ctx) (&(ctx)->cpu)
#define ARM_READ(ctx, address, size, seq) armRead((ctx), (address), (size))
#define ARM_WRITE(ctx, address, value, size, seq) armWrite((ctx), (address), (value), (size))
#define ARM_FETCH(ctx, address, thumb) armRead((ctx), (address), (thumb) ? 2 : 4)
#define ARM_IDLE(ctx) ((void) (ctx))
#define ARM_CODE16(ctx, address) armRead((ctx), (address), 2)
#define ARM_CODE32(ctx, address) armRead((ctx), (address), 4)
#define ARM_JUMPED(ctx, pc) ((void) (ctx), (void) (pc))
#define ARM_FETCH_NEEDED(ctx, pc, thumb) ((void) (ctx), (void) (pc), (void) (thumb), true)
#define ARM_BLOCK_ADDRESS(ctx, address) (address)
#define ARM_IRQ_TAKEN(ctx, returnPc) ((void) (ctx), (void) (returnPc))
#define ARM_IRQ_LINE(ctx) ((ctx)->irq)
#define ARM_STEP_HOOK(ctx) ((void) (ctx))
#define ARM_STEP_TRAP(ctx, pc) ((void) (ctx), (void) (pc))
#include "arm-psr.inc"
#include "arm-flags.inc"
#include "arm-decode.inc"
#include "arm-step.inc"
#include "arm-run.inc"

static void armRun(struct FuzzArm* a, unsigned instructions) {
	for (unsigned n = 0; n < instructions; n++) {
		uint32_t const r = fuzzNext();
		if (r % 31 == 0) {
			a->irq = r >> 8 & 1;
		}
		fuzzArmstepInstruction(a);
	}
}

static void armRound(unsigned round) {
	static struct FuzzArm a;
	fuzzFill(a.ram, sizeof a.ram);
	memset(&a.cpu, 0, sizeof a.cpu);
	a.irq = false;
	// Reset: Supervisor mode, IRQs and FIQs masked, from 0
	a.cpu.cpsr = MODE_SUPERVISOR | PSR_I | PSR_F;
	fuzzArmcpuSetPrivilegeMode(&a, MODE_SUPERVISOR);
	a.cpu.r[15] = 4;
	fuzzArmstepReset(&a);
	armRun(&a, 4000);
	struct FuzzArmCpu const saved = a.cpu;
	CHECKED(fuzzArmLoaded(&a));
	check(!memcmp(&saved, &a.cpu, sizeof saved), "ARM", "Loaded changed a state the CPU saved", round);
	// (The pipeline is part of the state, as a machine saves it: no refill after the load.)
	spoil(&a.cpu, sizeof a.cpu);
	CHECKED(fuzzArmLoaded(&a));
	armRun(&a, 4000);
}

// ---- The SH-2s: the master and slave on 1 MiB of RAM (and a page more, where a read past a page's end
// lands), with their DMA, interrupt lines and timer input moved at random

enum { SH_RAM_BYTES = 1 << 20, SH_STATE_BYTES = offsetof(struct Sh2, which) };
uint16_t shFuzzRam[(SH_RAM_BYTES + 65536) / 2];
int shFuzzMode;
static int32_t shDmaAt[2], shEnd, shPokeAt, shNext;
static uint64_t shSlices;

static void shNextAgain(void) {
	shNext = MIN(MIN(shEnd, shPokeAt), MIN(shDmaAt[0], shDmaAt[1]));
}

void shFuzzDmaEvent(unsigned which, int32_t ts) {
	shDmaAt[which & 1] = ts;
	shNextAgain();
}

// As the Saturn's: 7 clocks an access on the 16-bit bus and 4 in areas 1 and 2; in area 3 nothing more, as
// the SH-2 counts the SDRAM's own. (No area is free: a DMA between two free places does all its transfers,
// up to 16 million, at one time, while the bus's idle cycles take the frame's end millions of clocks on. The
// CPUs' times are then further from 0 than a loaded state's may be.)
void shFuzzBus(uint32_t A, uint32_t* DB, unsigned size, bool write, int32_t* dmaHax, unsigned width) {
	uint32_t const a = A & (SH_RAM_BYTES - 1);
	if (width == 2) {
		if (dmaHax) {
			*dmaHax += 7;
		} else {
			SH7095_mem_timestamp += 7;
		}
		if (!write) {
			*DB = (*DB & 0xFFFF0000) | ne16_rbo_be16(shFuzzRam, a & ~1u);
			return;
		}
		uint32_t const v = *DB >> (((A & 1) ^ (2 - size)) << 3);
		sh2IcWrite(A);
		if (size == 1) {
			ne16_wbo_be8(shFuzzRam, a, (uint8_t) v);
		} else {
			ne16_wbo_be16(shFuzzRam, a & ~1u, (uint16_t) v);
		}
		return;
	}
	if ((A & 0x07FFFFFF) < 0x06000000) {
		*(dmaHax ? dmaHax : &SH7095_mem_timestamp) += 4;
	}
	if (!write) {
		*DB = ne16_rbo_be32(shFuzzRam, a & ~3u);
		return;
	}
	sh2IcWrite(A);
	if (size == 4) {
		ne16_wbo_be32(shFuzzRam, a & ~3u, *DB);
		return;
	}
	uint32_t const v = *DB >> (((A & 3) ^ (4 - size)) << 3);
	if (size == 1) {
		ne16_wbo_be8(shFuzzRam, a, (uint8_t) v);
	} else {
		ne16_wbo_be16(shFuzzRam, a & ~1u, (uint16_t) v);
	}
}

static uint8_t shVector(void) {
	return (uint8_t) fuzzNext();
}

// A DMA event, as arqSAT's: not before the bus is free.
static int32_t shDma(unsigned w, int32_t et) {
	if (et < SH7095_mem_timestamp) {
		return SH7095_mem_timestamp;
	}
	if (SH7095_BusLock) {
		return et + 1;
	}
	return sh2DmaUpdate(&CPU[w], et);
}

// The lines into a CPU moved at random.
static void shPoke(void) {
	uint32_t const r = fuzzNext();
	struct Sh2* const c = &CPU[r & 1];
	bool const level = r >> 8 & 1;
	switch (r >> 1 & 15) {
	case 0:
		sh2SetNMI(c, level);
		break;
	case 1:
		sh2SetFTI(c, level);
		break;
	case 2:
		sh2SetFTCI(c, level);
		break;
	case 3:
		sh2SetExtHalt(c, level && r % 7 == 0);
		break;
	default:
		sh2SetIRL(c, r >> 12 & 15);
		break;
	}
}

static void shEvents(int32_t eff) {
	for (;;) {
		unsigned const w = shDmaAt[1] < shDmaAt[0];
		if (shDmaAt[w] <= eff) {
			shDmaAt[w] = shDma(w, shDmaAt[w]);
		} else if (shPokeAt <= eff) {
			shPoke();
			shPokeAt = eff + 1 + (int32_t) (fuzzNext() % 4096);
		} else {
			return;
		}
	}
}

// A frame of the given length, then the times moved back by it, as a machine does at each frame's end.
static void shFrame(int32_t length, unsigned round) {
	shEnd = length;
	shPokeAt = (int32_t) (fuzzNext() % 4096);
	for (unsigned w = 0; w < 2; w++) {
		sh2ForceInternalEventUpdates(&CPU[w]);
		if (shDmaAt[w] != SH2_TS_DISABLED) {
			shDmaAt[w] = shDma(w, 0);
		}
	}
	int32_t eff;
	uint64_t const slices = shSlices;
	do {
		shNextAgain();
		eff = sh2RunSlice(&shNext);
		shEvents(eff);
		// A frame is a few thousand slices at most: far more is a CPU whose time stands still.
		if (++shSlices - slices > 10000000) {
			check(false, "SH-2", "the time stood still", round);
			break;
		}
	} while (eff < shEnd);
	sh2ParkSync();
	for (unsigned w = 0; w < 2; w++) {
		sh2ForceInternalEventUpdates(&CPU[w]);
		if (shDmaAt[w] != SH2_TS_DISABLED) {
			shDmaAt[w] = shDma(w, eff);
		}
	}
	SH7095_mem_timestamp -= eff;
	for (unsigned w = 0; w < 2; w++) {
		sh2AdjustTS(&CPU[w], -eff);
		if (shDmaAt[w] != SH2_TS_DISABLED) {
			shDmaAt[w] -= eff;
		}
	}
	sh2SlaveSettle();
}

static void shState(uint8_t* p, bool load) {
	struct ShFuzzState sm = { p };
	sh2StateAction(&CPU[0], &sm, load);
	sh2StateAction(&CPU[1], &sm, load);
}

static void shRound(unsigned round) {
	static uint8_t saved[2 * SH_STATE_BYTES], again[2 * SH_STATE_BYTES];
	static const int modes[] = { SH2_MODE_TURBO, SH2_MODE_FAST, SH2_MODE_BALANCED, SH2_MODE_EXACT };
	shFuzzMode = modes[fuzzNext() % 4];
	fuzzFill(shFuzzRam, sizeof shFuzzRam);
	SH7095_mem_timestamp = 0;
	SH7095_BusLock = 0;
	SH7095_DB = 0;
	shDmaAt[0] = shDmaAt[1] = SH2_TS_DISABLED;
	sh2Init(&CPU[0], 0, 0, shVector);
	sh2Init(&CPU[1], 1, 1, shVector);
	sh2Reset(&CPU[0], true, false);
	sh2Reset(&CPU[1], true, false);
	// Now and then the slave held in reset, as the Saturn's is until its program starts it
	if (fuzzNext() % 4 == 0) {
		sh2SetActive(&CPU[1], false);
	}
	for (int f = 0; f < 3; f++) {
		shFrame(5000 + (int32_t) (fuzzNext() % 20000), round);
	}
	shState(saved, false);
	shState(saved, true);
	shState(again, false);
	check(!memcmp(saved, again, sizeof saved), "SH-2", "a state the CPUs saved changed as it loaded", round);
	// The machine's own state (its bus time, its events) as it saved it; now and then a DMA event that
	// runs a CPU's DMA at once, as a crafted state of the machine's could have it.
	int32_t const bus = SH7095_mem_timestamp, dma[2] = { shDmaAt[0], shDmaAt[1] };
	spoil(saved, sizeof saved);
	shState(saved, true);
	SH7095_mem_timestamp = bus;
	shDmaAt[0] = dma[0];
	shDmaAt[1] = dma[1];
	if (fuzzNext() % 4 == 0) {
		shDmaAt[fuzzNext() & 1] = 0;
	}
	for (int f = 0; f < 3; f++) {
		shFrame(5000 + (int32_t) (fuzzNext() % 20000), round);
	}
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	fuzzRandom = strtoull(argv[1], NULL, 10);
	unsigned const rounds = (unsigned) strtoul(argv[2], NULL, 10);
	char const* const only = getenv("CPUSTATE_ONLY");
	// The SH-2s' fast map: every 64 KiB page of the address space to its place in the RAM
	for (uint32_t p = 0; p < (1u << (32 - SH7095_EXT_MAP_GRAN_BITS)); p++) {
		uint32_t const A = p << SH7095_EXT_MAP_GRAN_BITS;
		SH7095_FastMap[p] = (uintptr_t) shFuzzRam + (A & (SH_RAM_BYTES - 1)) - A;
	}
	for (unsigned round = 0; round < rounds; round++) {
		if (!only || !strcmp(only, "z80")) {
			z80Round(round);
		}
		if (!only || !strcmp(only, "m68k")) {
			m68kRound(round);
		}
		if (!only || !strcmp(only, "6502")) {
			for (size_t i = 0; i < sizeof mosChips / sizeof mosChips[0]; i++) {
				mosRound(&mosChips[i], round);
			}
		}
		if (!only || !strcmp(only, "arm")) {
			armRound(round);
		}
		if (!only || !strcmp(only, "sh2")) {
			shRound(round);
		}
		if (!only || !strcmp(only, "mcs48")) {
			mcs48Round(round);
		}
		if (!only || !strcmp(only, "v30")) {
			v30Round(round);
		}
		if (!only || !strcmp(only, "tlcs900")) {
			tlcsRound(round);
		}
		if (!only || !strcmp(only, "m68020")) {
			m68020Round(round);
		}
		if (!only || !strcmp(only, "upd7810")) {
			updRound(round);
		}
	}
	printf("%u rounds, %u failures\n", rounds, failures);
	return failures ? 1 : 0;
}

#endif
