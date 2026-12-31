/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */

// Motorola MC68000, ares's (component/processor/m68000), for the machine that includes this. Before
// it, the includer defines:
//   m68k                                     its struct M68000 (an lvalue)
//   M68K_IDLE(clocks)                        the clock moved on, with no bus cycle
//   M68K_WAIT(clocks)                        the clock moved on by a bus cycle about to happen (4 before each
//                                            read and write): a machine whose bus counts its own time makes
//                                            this nothing
//   M68K_READ(upper, lower, address, data)   a word from its bus (upper, lower: /UDS and /LDS; data: what an
//                                            open bus leaves)
//   M68K_WRITE(upper, lower, address, data)
//   M68K_LOCKABLE                            whether TAS can write (its bus lock works)
// and may define:
//   M68K_ADDRESS_MASK                        the address lines the processor brings out: 24 of them without it;
//                                            0xffffffff for the core of Motorola's DragonBalls, whose chip
//                                            selects see all 32
//   M68K_FETCH(address)                      a word of the program from its bus, where that isn't M68K_READ
//   M68K_LOOKS(clocks)                       the instruction looks at the interrupt level as an access beginning
//                                            in so many clocks would, whatever it fetches after (else: as its
//                                            last fetch does)
//   M68K_IACK(level)                         the clock moved on by its interrupt acknowledge cycle (without
//                                            it, 14 clocks: ares's, for the Mega Drive's autovectors)
//   M68K_ADDRESS_ERROR()                     (with M68K_FAULTS before m68k.h) makes a word or long access or
//                                            an instruction at an odd address an address error, as the
//                                            processor does. Called at the access, after its M68K_WAIT, it
//                                            must not return: it longjmps back to the machine's loop, whose
//                                            next m68kInstruction() processes the exception. Without it bit 0
//                                            of the address is ignored (ares's).
//                                            With it comes m68kBusError(address, read, program), for a bus to
//                                            call at an address nothing answers.
// and gets m68kPower, m68kInstruction, m68kInterrupt(vector, level), the m_ helpers (m_prefetch,
// m_readSR, m_writeSR...), and m68kLoaded to call after a save state is put back into m68k (a crafted
// one checked, a saved one unchanged).
//
// The program counter is the address of the next word to prefetch: at the start of an instruction, the
// instruction's address + 4, with the instruction in ir and the word after it in irc. A machine that sets
// pc itself (a reset, a state made by hand) prefetches twice afterwards.
//
// An instruction is never stopped partway to be resumed. A machine whose bus makes the processor wait
// runs its other chips from M68K_WAIT or its bus macros before the access goes ahead. The one way out of
// the middle of an instruction is a longjmp from the bus (M68K_ADDRESS_ERROR, or a machine's own for a
// bus nothing answers): what the instruction had done by then stays done, as on the processor.
//
// m68k-ops.inc and m68k-fast.inc are made by tools/m68kgen.py and tools/m68kfast.py; tests/m68kfuzz.c
// runs the core on random memory and ctest checks its hash.

#include <string.h>

#ifndef M68K_ADDRESS_MASK
#define M68K_ADDRESS_MASK 0xffffffu
#endif

typedef i8 s8;
typedef i16 s16;
typedef i32 s32;
typedef i64 s64;
enum { Byte, Word, Long };
enum { Reverse = 1, Extend = 1, Hold = 1, Fast = 1 };
enum {
	DataRegisterDirect, AddressRegisterDirect, AddressRegisterIndirect, AddressRegisterIndirectWithPostIncrement,
	AddressRegisterIndirectWithPreDecrement, AddressRegisterIndirectWithDisplacement, AddressRegisterIndirectWithIndex,
	AbsoluteShortIndirect, AbsoluteLongIndirect, ProgramCounterIndirectWithDisplacement, ProgramCounterIndirectWithIndex, Immediate,
};
enum { Exception_Illegal, Exception_DivisionByZero, Exception_BoundsCheck, Exception_Overflow, Exception_Unprivileged, Exception_Trap, Exception_Interrupt };
enum {
	Vector_ResetSP = 0, Vector_ResetPC = 1, Vector_BusError = 2, Vector_AddressError = 3, Vector_IllegalInstruction = 4, Vector_DivisionByZero = 5,
	Vector_BoundsCheck = 6, Vector_Overflow = 7, Vector_Unprivileged = 8, Vector_Trace = 9, Vector_IllegalLineA = 10, Vector_IllegalLineF = 11,
	Vector_FormatError = 14,
	Vector_Spurious = 24, Vector_Level1 = 25, Vector_Level2, Vector_Level3, Vector_Level4, Vector_Level5, Vector_Level6, Vector_Level7,
	Vector_Trap = 32,
};

struct M68kDr {
	u8 number;
};
struct M68kAr {
	u8 number;
};
// An operand: its mode (7's five kinds as 7 to 11) and register, and once worked out, where it is.
struct M68kEa {
	u8 mode, reg;
	bool valid;
	u32 address;
};
struct M68kOp {
	u16 handler, a, b;
	u16 fast;  // its case in m68kExecuteFast (m68k-fast.inc)
};
static struct M68kOp m68kOps[65536];

#define auto __auto_type
#define swap(a, b) do { __auto_type swapped = (a); (a) = (b); (b) = swapped; } while (0)
#define ALWAYS static inline __attribute__((always_inline))

static struct M68kEa m_ea(u32 mode, u32 reg) {
	return (struct M68kEa) { (u8) (mode == 7 ? mode + reg : mode), (u8) reg, false, 0 };
}

static u16 m_packEa(struct M68kEa ea) {
	return (u16) (ea.mode << 3 | ea.reg);
}

ALWAYS struct M68kEa m_unpackEa(u32 packed) {
	return (struct M68kEa) { (u8) (packed >> 3), (u8) (packed & 7), false, 0 };
}

static void m68kBind(u32 opcode, u32 handler, u32 a, u32 b) {
	m68kOps[opcode & 0xffff] = (struct M68kOp) { (u16) handler, (u16) a, (u16) b, 0 };
}

// traits.cpp

ALWAYS u32 m_bytes(u32 Size) { return Size == Byte ? 1 : Size == Word ? 2 : 4; }
ALWAYS u32 m_bits(u32 Size) { return Size == Byte ? 8 : Size == Word ? 16 : 32; }
ALWAYS u32 m_lsb(u32 Size) { (void) Size; return 1; }
ALWAYS u32 m_msb(u32 Size) { return Size == Byte ? 0x80 : Size == Word ? 0x8000 : 0x80000000; }
ALWAYS u32 m_mask(u32 Size) { return Size == Byte ? 0xff : Size == Word ? 0xffff : 0xffffffff; }
ALWAYS u32 m_clip(u32 Size, u32 data) { return Size == Byte ? (u8) data : Size == Word ? (u16) data : data; }
ALWAYS s32 m_sign(u32 Size, u32 data) { return Size == Byte ? (s8) data : Size == Word ? (s16) data : (s32) data; }

// conditions.cpp

ALWAYS bool m_condition(u32 condition) {
	switch (condition & 15) {
	case 0: return true;                                    // T
	case 1: return false;                                   // F
	case 2: return !m68k.r.c && !m68k.r.z;                  // HI
	case 3: return m68k.r.c || m68k.r.z;                    // LS
	case 4: return !m68k.r.c;                               // CC, HS
	case 5: return m68k.r.c;                                // CS, LO
	case 6: return !m68k.r.z;                               // NE
	case 7: return m68k.r.z;                                // EQ
	case 8: return !m68k.r.v;                               // VC
	case 9: return m68k.r.v;                                // VS
	case 10: return !m68k.r.n;                              // PL
	case 11: return m68k.r.n;                               // MI
	case 12: return m68k.r.n == m68k.r.v;                   // GE
	case 13: return m68k.r.n != m68k.r.v;                   // LT
	case 14: return m68k.r.n == m68k.r.v && !m68k.r.z;      // GT
	default: return m68k.r.n != m68k.r.v || m68k.r.z;       // LE
	}
}

// registers.cpp. The CCR's and SR's unused bits can't be set and read as 0.

ALWAYS u32 m_readDr(u32 Size, int hold, int fast, struct M68kDr reg) {
	(void) hold, (void) fast;
	return m_clip(Size, m68k.r.d[reg.number]);
}

ALWAYS void m_writeDr(u32 Size, int hold, struct M68kDr reg, u32 data) {
	(void) hold;
	u32 const mask = m_mask(Size);
	m68k.r.d[reg.number] = (m68k.r.d[reg.number] & ~mask) | (data & mask);
}

ALWAYS u32 m_readAr(u32 Size, int hold, int fast, struct M68kAr reg) {
	(void) hold, (void) fast;
	return (u32) m_sign(Size, m68k.r.a[reg.number]);
}

ALWAYS void m_writeAr(u32 Size, int hold, struct M68kAr reg, u32 data) {
	(void) hold;
	m68k.r.a[reg.number] = (u32) m_sign(Size, data);
}

ALWAYS u8 m_readCCR(void) {
	return (u8) (m68k.r.c << 0 | m68k.r.v << 1 | m68k.r.z << 2 | m68k.r.n << 3 | m68k.r.x << 4);
}

ALWAYS u16 m_readSR(void) {
	return (u16) (m68k.r.c << 0 | m68k.r.v << 1 | m68k.r.z << 2 | m68k.r.n << 3 | m68k.r.x << 4 | m68k.r.i << 8 | m68k.r.s << 13 | m68k.r.t << 15);
}

ALWAYS void m_writeCCR(u32 ccr) {
	m68k.r.c = BIT(ccr, 0);
	m68k.r.v = BIT(ccr, 1);
	m68k.r.z = BIT(ccr, 2);
	m68k.r.n = BIT(ccr, 3);
	m68k.r.x = BIT(ccr, 4);
}

ALWAYS void m_writeSR(u32 sr) {
	m_writeCCR(sr);
	// Entering or leaving supervisor mode swaps SSP and USP into A7.
	if (m68k.r.s != BIT(sr, 13)) {
		swap(m68k.r.a[7], m68k.r.sp);
	}
	m68k.r.i = BITS(sr, 8, 10);
	m68k.r.s = BIT(sr, 13);
	m68k.r.t = BIT(sr, 15);
}

// memory.cpp: internal accesses as bus accesses. A1-A23 (or M68K_ADDRESS_MASK) go to the bus; a word drives both /UDS and
// /LDS; a byte drives /UDS at an even address (D8-D15) and /LDS at an odd one (D0-D7).

#ifdef M68K_SCC68070
// The SCC68070's clocks are counted an instruction at a time (m68070.inc)
ALWAYS void m_idle(u32 clocks) {
	(void) clocks;
}

ALWAYS void m_wait(u32 clocks) {
	(void) clocks;
}

#include "m68070.inc"
#else
ALWAYS void m_idle(u32 clocks) {
	M68K_IDLE(clocks);
}

ALWAYS void m_wait(u32 clocks) {
	M68K_WAIT(clocks);
}
#endif

#ifdef M68K_SCC68070
#define M68K_ADDRESS_MASK 0xffffffffu  // the on-chip parts are found by the bits above the 24 on the pins
#else
#define M68K_ADDRESS_MASK 0xffffffu
#endif

ALWAYS u16 m_bus(bool upper, bool lower, u32 address) {
	return M68K_READ(upper, lower, (address & M68K_ADDRESS_MASK), 0);
}

ALWAYS void m_busWrite(bool upper, bool lower, u32 address, u32 data) {
	M68K_WRITE(upper, lower, (address & M68K_ADDRESS_MASK), ((u16) data));
}

// Where an instruction looks at the interrupt level, when that isn't as its last fetch begins: as an access beginning
// this many clocks from now would, or as the second word of the long it is about to write does.
#ifdef M68K_LOOKS
static bool m_between;
#define m_looks(clocks) M68K_LOOKS(clocks)
#define m_looksBetween() (m_between = true)
#else
#define m_looks(clocks) ((void) 0)
#define m_looksBetween() ((void) 0)
#endif

#ifdef M68K_ADDRESS_ERROR
static u32 m_startPc;     // pc as the instruction started
static bool m_excepting;  // another exception is being processed

// What the processor had done by then, where this core's order of doing it differs, is put right here:
// measured on a 68000 with one instruction of each kind. Returns the address of a long's half that goes first.
static u32 m_asItStood(u32 address, bool read, bool program, bool instruction) {
	u16 const op = m68k.r.ird;
	u32 const mode = op >> 3 & 7, size = op >> 6 & 3;
	bool const move = op >> 12 >= 1 && op >> 12 <= 3;
	bool const movem = (op & 0xfb80) == 0x4880;
	bool const extended = ((op & 0xb130) == 0x9100 && size != 3) || ((op & 0xf138) == 0xb108 && size != 3);  // ADDX, SUBX, CMPM
	if (instruction && program) {
		m68k.r.pc = m_startPc;  // a jump: still the jump's own
	} else if (instruction && movem) {
		if (mode >= 2 && mode <= 4) {
			m68k.r.pc += 2;
		} else if (mode == 6 || (op & 0x3f) == 0x3b) {
			m68k.r.pc -= 2;
		}
		if (mode == 4 && size == 3) {
			address += 2;  // a long's low word goes first
		}
	} else if (instruction && extended) {
		m68k.r.pc += 2;
		if ((op & 0xf000) != 0xb000 && size == 2) {
			address += 2;
		}
	} else if (instruction && read && mode == 4) {
		m68k.r.a[op & 7] = address;
		bool const addressLong = (op & 0x91c0) == 0x91c0;  // ADDA.L, SUBA.L and CMPA.L
		bool const check = (op & 0xf1c0) == 0x4180;
		if (move ? op >> 12 != 2 : (size == 1 || size == 3 || check) && !addressLong) {
			m68k.r.pc += 2;
		}
	} else if (instruction && !read && move) {
		u32 const to = op >> 6 & 7;
		if (to == 2 || to == 3) {
			m68k.r.pc += 2;
		} else if (to == 4 && op >> 12 == 2) {
			address += 2;
		} else if (to == 4) {
			m68k.r.ird = m68k.r.ir;  // the next instruction has been taken in
		}
	}
	return address;
}

static __attribute__((noinline, cold)) void m_addressError(u32 address, bool read, bool program) {
	if (m68k.r.faulting) {
		m68k.r.halt = true;  // a second one while the first is processed: halted
	}
	bool const instruction = !m68k.r.faulting && !m_excepting;
	address = m_asItStood(address, read, program, instruction);
	m_excepting = false;
	m68k.r.fault = true;
	m68k.r.faultAddress = address;
	m68k.r.faultStatus = (u16) (read << 4 | !instruction << 3 | m68k.r.s << 2 | (program ? 2 : 1));
#ifdef M68K_SCC68070
	m68k.r.faultData = 0;
#endif
#ifdef M68K_LOOKS
	m_between = false;
#endif
	M68K_ADDRESS_ERROR();
	__builtin_unreachable();
}

// For a machine's bus that nothing answers at an address: called from its read or write. As M68K_ADDRESS_ERROR, it doesn't return
enum { BusFault = 32 };   // (kept beside the status bits)
static __attribute__((noinline, cold, unused)) void m68kBusError(u32 address, bool read, bool program) {
	if (m68k.r.faulting) {
		m68k.r.halt = true;
	}
	bool const instruction = !m68k.r.faulting && !m_excepting;
	// (The bus says which half it was. A word further on in the program isn't a jump's.)
	if (!program || address - m_startPc > 8) {
		m_asItStood(address, read, program, instruction);
	}
	m_excepting = false;
	m68k.r.fault = true;
	m68k.r.faultAddress = address;
	m68k.r.faultStatus = (u16) (BusFault | read << 4 | !instruction << 3 | m68k.r.s << 2 | (program ? 2 : 1));
#ifdef M68K_LOOKS
	m_between = false;
#endif
	M68K_ADDRESS_ERROR();
	__builtin_unreachable();
}

#ifdef M68K_SCC68070
// The same for the SCC68070, whose frame also has what a write that failed was writing.
static __attribute__((noinline, cold, unused)) void m68kBusError070(u32 address, bool read, u32 data) {
	m68k.r.faultData = data;
	m68kBusError(address, read, false);
}
#endif
#define m_odd(address, read, program) do { if (__builtin_expect((address) & 1, 0)) m_addressError((address), (read), (program)); } while (0)
#endif

ALWAYS u32 m_readMem(u32 Size, int hold, int fast, u32 address) {
	(void) hold, (void) fast;
	m_wait(4);
#ifdef M68K_ADDRESS_ERROR
	if (Size != Byte) {
		m_odd(address, 1, 0);
	}
#endif
	if (Size == Byte) {
		if (address & 1) {
			return m_bus(0, 1, address & ~1u) & 0xff;  // /LDS
		}
		return m_bus(1, 0, address & ~1u) >> 8;        // /UDS
	}
	if (Size == Word) {
		return m_bus(1, 1, address & ~1u);
	}
	u32 data = (u32) m_bus(1, 1, (address + 0) & ~1u) << 16;
	m_wait(4);
	return data | m_bus(1, 1, (address + 2) & ~1u);
}

// order: a long's low word first.
ALWAYS void m_writeMem(u32 Size, int order, u32 address, u32 data) {
	m_wait(4);
#ifdef M68K_ADDRESS_ERROR
	if (Size != Byte) {
		m_odd(address, 0, 0);
	}
#endif
	if (Size == Byte) {
		m_busWrite(!(address & 1), address & 1, address & ~1u, data << 8 | (u8) data);
	} else if (Size == Word) {
		m_busWrite(1, 1, address & ~1u, data);
	} else if (!order) {
		m_busWrite(1, 1, (address + 0) & ~1u, data >> 16);
#ifdef M68K_LOOKS
		if (m_between) {
			m_between = false;
			m_looks(0);
		}
#endif
		m_wait(4);
		m_busWrite(1, 1, (address + 2) & ~1u, data >> 0);
	} else {
		m_busWrite(1, 1, (address + 2) & ~1u, data >> 0);
		m_wait(4);
		m_busWrite(1, 1, (address + 0) & ~1u, data >> 16);
	}
}

ALWAYS u16 m_prefetch(void) {
	m_wait(4);
#ifdef M68K_ADDRESS_ERROR
	m_odd(m68k.r.pc, 1, 1);
#endif
	m68k.r.ir = m68k.r.irc;
#ifdef M68K_FETCH
	m68k.r.irc = M68K_FETCH((m68k.r.pc & ~1u) & M68K_ADDRESS_MASK);
#else
	m68k.r.irc = m_bus(1, 1, m68k.r.pc & ~1u);
#endif
	m68k.r.pc += 2;
	return m68k.r.ir;
}

// The prefetched value taken without loading another, as JMP and JSR do.
ALWAYS u16 m_prefetched(void) {
	m68k.r.ir = m68k.r.irc;
	m68k.r.irc = 0x0000;
	m68k.r.pc += 2;
	return m68k.r.ir;
}

// The word that m_prefetched left for later.
ALWAYS void m_refill(void) {
	m_wait(4);
#ifdef M68K_FETCH
	m68k.r.irc = M68K_FETCH((m68k.r.pc - 2) & 0xfffffe);
#else
	m68k.r.irc = m_bus(1, 1, (m68k.r.pc - 2) & ~1u);
#endif
}

ALWAYS u32 m_extension(u32 Size) {
	if (Size == Long) {
		u32 hi = m_prefetch();
		u32 lo = m_prefetch();
		return hi << 16 | lo;
	}
	u16 ir = m_prefetch();
	return Size == Byte ? (u8) ir : ir;
}

ALWAYS u32 m_pop(u32 Size) {
	u32 data = m_readMem(Size, 0, 0, m68k.r.a[7]);
	m68k.r.a[7] += m_bytes(Size);
	return data;
}

ALWAYS void m_push(u32 Size, u32 data) {
	m68k.r.a[7] -= m_bytes(Size);
	m_writeMem(Size, Reverse, m68k.r.a[7], data);
}

// effective-address.cpp

// For JMP and JSR: the PC is sure to change, so no prefetch that isn't needed.
ALWAYS u32 m_prefetchedEa(struct M68kEa* ea) {
	if (ea->valid) {
		return ea->address;
	}
	ea->valid = true;
	switch (ea->mode) {
	case AddressRegisterIndirect:
		return ea->address = m68k.r.a[ea->reg];
	case AddressRegisterIndirectWithDisplacement:
		m_idle(2);
		return ea->address = m68k.r.a[ea->reg] + (u32) (s16) m_prefetched();
	case AddressRegisterIndirectWithIndex: {
		m_idle(6);
		u16 extension = m_prefetched();
		u32 index = extension & 0x8000 ? m68k.r.a[extension >> 12 & 7] : m68k.r.d[extension >> 12 & 7];
		if (!(extension & 0x800)) {
			index = (u32) (s16) index;
		}
		return ea->address = m68k.r.a[ea->reg] + index + (u32) (s8) extension;
	}
	case AbsoluteShortIndirect:
		m_idle(2);
		return ea->address = (u32) (s16) m_prefetched();
	case AbsoluteLongIndirect: {
		u32 hi = m_prefetch();
		u32 lo = m_prefetched();
		return ea->address = hi << 16 | lo;
	}
	case ProgramCounterIndirectWithDisplacement: {
		m_idle(2);
		u32 base = m68k.r.pc - 2;
		return ea->address = base + (u32) (s16) m_prefetched();
	}
	case ProgramCounterIndirectWithIndex: {
		m_idle(6);
		u32 base = m68k.r.pc - 2;
		u16 extension = m_prefetched();
		u32 index = extension & 0x8000 ? m68k.r.a[extension >> 12 & 7] : m68k.r.d[extension >> 12 & 7];
		if (!(extension & 0x800)) {
			index = (u32) (s16) index;
		}
		return ea->address = base + index + (u32) (s8) extension;
	}
	}
	return ea->address = 0;  // should never occur
}

ALWAYS u32 m_fetch(u32 Size, struct M68kEa* ea) {
	if (ea->valid) {
		return ea->address;
	}
	ea->valid = true;
	switch (ea->mode) {
	case DataRegisterDirect:
		return ea->address = m68k.r.d[ea->reg];
	case AddressRegisterDirect:
	case AddressRegisterIndirect:
	case AddressRegisterIndirectWithPostIncrement:
	case AddressRegisterIndirectWithPreDecrement:
		return ea->address = m68k.r.a[ea->reg];
	case AddressRegisterIndirectWithDisplacement:
		return ea->address = m68k.r.a[ea->reg] + (u32) (s16) m_extension(Word);
	case AddressRegisterIndirectWithIndex: {
		m_idle(2);
		u32 data = m_extension(Word);
		u32 index = data & 0x8000 ? m68k.r.a[data >> 12 & 7] : m68k.r.d[data >> 12 & 7];
		if (!(data & 0x800)) {
			index = (u32) (s16) index;
		}
		return ea->address = m68k.r.a[ea->reg] + index + (u32) (s8) data;
	}
	case AbsoluteShortIndirect:
		return ea->address = (u32) (s16) m_extension(Word);
	case AbsoluteLongIndirect:
		return ea->address = m_extension(Long);
	case ProgramCounterIndirectWithDisplacement: {
		u32 base = m68k.r.pc - 2;
		return ea->address = base + (u32) (s16) m_extension(Word);
	}
	case ProgramCounterIndirectWithIndex: {
		m_idle(2);
		u32 base = m68k.r.pc - 2;
		u32 data = m_extension(Word);
		u32 index = data & 0x8000 ? m68k.r.a[data >> 12 & 7] : m68k.r.d[data >> 12 & 7];
		if (!(data & 0x800)) {
			index = (u32) (s16) index;
		}
		return ea->address = base + index + (u32) (s8) data;
	}
	case Immediate:
		return ea->address = m_extension(Size);
	}
	return ea->address = 0;  // should never occur
}

// A7 stays even: a byte through it moves it by two.
ALWAYS u32 m_step(u32 Size, const struct M68kEa* ea) {
	return ea->reg == 7 && Size == Byte ? m_bytes(Word) : m_bytes(Size);
}

ALWAYS u32 m_readEa(u32 Size, int hold, int fast, struct M68kEa* ea) {
	m_fetch(Size, ea);
	switch (ea->mode) {
	case DataRegisterDirect:
	case Immediate:
		return m_clip(Size, ea->address);
	case AddressRegisterDirect:
		return (u32) m_sign(Size, ea->address);
	case AddressRegisterIndirectWithPostIncrement: {
		u32 address = ea->address + m_step(Size, ea);
		u32 data = m_readMem(Size, 0, 0, ea->address);
		if (!hold) {
			m68k.r.a[ea->reg] = ea->address = address;
		}
		return data;
	}
	case AddressRegisterIndirectWithPreDecrement: {
		if (!fast) {
			m_idle(2);
		}
		u32 address = ea->address - m_step(Size, ea);
		u32 data = m_readMem(Size, 0, 0, address);
		if (!hold) {
			m68k.r.a[ea->reg] = ea->address = address;
		}
		return data;
	}
	default:
		return m_readMem(Size, 0, 0, ea->address);
	}
}

ALWAYS void m_writeEa(u32 Size, int hold, struct M68kEa* ea, u32 data) {
	m_fetch(Size, ea);
	switch (ea->mode) {
	case DataRegisterDirect:
		m_writeDr(Size, 0, (struct M68kDr) { ea->reg }, data);
		return;
	case AddressRegisterDirect:
		m_writeAr(Size, 0, (struct M68kAr) { ea->reg }, data);
		return;
	case AddressRegisterIndirectWithPostIncrement: {
		u32 address = ea->address + m_step(Size, ea);
		m_writeMem(Size, 0, ea->address, data);
		if (!hold) {
			m68k.r.a[ea->reg] = ea->address = address;
		}
		return;
	}
	case AddressRegisterIndirectWithPreDecrement: {
		u32 address = ea->address - m_step(Size, ea);
		m_writeMem(Size, Reverse, address, data);
		if (!hold) {
			m68k.r.a[ea->reg] = ea->address = address;
		}
		return;
	}
	case Immediate:
		return;
	default:
		m_writeMem(Size, 0, ea->address, data);
		return;
	}
}

// read<Size, Hold, Fast>(x) and write<Size, Hold>(x, data), by what x is.
#define m_read(Size, hold, fast, x) \
	_Generic((x), struct M68kEa*: m_readEa, struct M68kDr: m_readDr, struct M68kAr: m_readAr, default: m_readMem)((Size), (hold), (fast), (x))
#define m_write(Size, hold, x, data) \
	_Generic((x), struct M68kEa*: m_writeEa, struct M68kDr: m_writeDr, struct M68kAr: m_writeAr, default: m_writeMem)((Size), (hold), (x), (data))

// algorithms.cpp

ALWAYS u32 m_ADD(u32 Size, int extend, u32 source, u32 target) {
	target = m_clip(Size, target);
	source = m_clip(Size, source);
	u32 result = target + source + (extend ? m68k.r.x : 0);
	u32 carries = target ^ source ^ result;
	u32 overflow = (target ^ result) & (source ^ result);
	m68k.r.c = (carries ^ overflow) & m_msb(Size);
	m68k.r.v = overflow & m_msb(Size);
	m68k.r.z = m_clip(Size, result) ? 0 : (extend ? m68k.r.z : 1);
	m68k.r.n = m_sign(Size, result) < 0;
	m68k.r.x = m68k.r.c;
	return m_clip(Size, result);
}

ALWAYS u32 m_logic(u32 Size, u32 result) {
	m68k.r.c = 0;
	m68k.r.v = 0;
	m68k.r.z = m_clip(Size, result) == 0;
	m68k.r.n = m_sign(Size, result) < 0;
	return m_clip(Size, result);
}

ALWAYS u32 m_AND(u32 Size, u32 source, u32 target) { return m_logic(Size, target & source); }
ALWAYS u32 m_EOR(u32 Size, u32 source, u32 target) { return m_logic(Size, target ^ source); }
ALWAYS u32 m_OR(u32 Size, u32 source, u32 target) { return m_logic(Size, target | source); }

ALWAYS u32 m_ASL(u32 Size, u32 result, u32 shift) {
	bool carry = false;
	u32 overflow = 0;
	for (u32 n = 0; n < shift; ++n) {
		carry = result & m_msb(Size);
		u32 before = result;
		result <<= 1;
		overflow |= before ^ result;
	}
	m68k.r.c = carry;
	m68k.r.v = m_sign(Size, overflow) < 0;
	m68k.r.z = m_clip(Size, result) == 0;
	m68k.r.n = m_sign(Size, result) < 0;
	if (shift) {
		m68k.r.x = m68k.r.c;
	}
	return m_clip(Size, result);
}

ALWAYS u32 m_ASR(u32 Size, u32 result, u32 shift) {
	bool carry = false;
	u32 overflow = 0;
	for (u32 n = 0; n < shift; ++n) {
		carry = result & m_lsb(Size);
		u32 before = result;
		result = (u32) (m_sign(Size, result) >> 1);
		overflow |= before ^ result;
	}
	m68k.r.c = carry;
	m68k.r.v = m_sign(Size, overflow) < 0;
	m68k.r.z = m_clip(Size, result) == 0;
	m68k.r.n = m_sign(Size, result) < 0;
	if (shift) {
		m68k.r.x = m68k.r.c;
	}
	return m_clip(Size, result);
}

ALWAYS u32 m_CMP(u32 Size, u32 source, u32 target) {
	target = m_clip(Size, target);
	source = m_clip(Size, source);
	u32 result = target - source;
	u32 carries = target ^ source ^ result;
	u32 overflow = (target ^ result) & (source ^ target);
	m68k.r.c = (carries ^ overflow) & m_msb(Size);
	m68k.r.v = overflow & m_msb(Size);
	m68k.r.z = m_clip(Size, result) == 0;
	m68k.r.n = m_sign(Size, result) < 0;
	return m_clip(Size, result);
}

// The flags a shift or rotate without overflow ends with.
ALWAYS u32 m_shifted(u32 Size, u32 result, bool carry) {
	m68k.r.c = carry;
	m68k.r.v = 0;
	m68k.r.z = m_clip(Size, result) == 0;
	m68k.r.n = m_sign(Size, result) < 0;
	return m_clip(Size, result);
}

ALWAYS u32 m_LSL(u32 Size, u32 result, u32 shift) {
	bool carry = false;
	for (u32 n = 0; n < shift; ++n) {
		carry = result & m_msb(Size);
		result <<= 1;
	}
	result = m_shifted(Size, result, carry);
	if (shift) {
		m68k.r.x = m68k.r.c;
	}
	return result;
}

ALWAYS u32 m_LSR(u32 Size, u32 result, u32 shift) {
	bool carry = false;
	for (u32 n = 0; n < shift; ++n) {
		carry = result & m_lsb(Size);
		result >>= 1;
	}
	result = m_shifted(Size, result, carry);
	if (shift) {
		m68k.r.x = m68k.r.c;
	}
	return result;
}

ALWAYS u32 m_ROL(u32 Size, u32 result, u32 shift) {
	bool carry = false;
	for (u32 n = 0; n < shift; ++n) {
		carry = result & m_msb(Size);
		result = result << 1 | carry;
	}
	return m_shifted(Size, result, carry);
}

ALWAYS u32 m_ROR(u32 Size, u32 result, u32 shift) {
	bool carry = false;
	for (u32 n = 0; n < shift; ++n) {
		carry = result & m_lsb(Size);
		result >>= 1;
		if (carry) {
			result |= m_msb(Size);
		}
	}
	return m_shifted(Size, result, carry);
}

ALWAYS u32 m_ROXL(u32 Size, u32 result, u32 shift) {
	bool carry = m68k.r.x;
	for (u32 n = 0; n < shift; ++n) {
		bool extend = carry;
		carry = result & m_msb(Size);
		result = result << 1 | extend;
	}
	result = m_shifted(Size, result, carry);
	m68k.r.x = m68k.r.c;
	return result;
}

ALWAYS u32 m_ROXR(u32 Size, u32 result, u32 shift) {
	bool carry = m68k.r.x;
	for (u32 n = 0; n < shift; ++n) {
		bool extend = carry;
		carry = result & m_lsb(Size);
		result >>= 1;
		if (extend) {
			result |= m_msb(Size);
		}
	}
	result = m_shifted(Size, result, carry);
	m68k.r.x = m68k.r.c;
	return result;
}

// (As ares has it, the result isn't clipped.)
ALWAYS u32 m_SUB(u32 Size, int extend, u32 source, u32 target) {
	target = m_clip(Size, target);
	source = m_clip(Size, source);
	u32 result = target - source - (extend ? m68k.r.x : 0);
	u32 carries = target ^ source ^ result;
	u32 overflow = (target ^ result) & (source ^ target);
	m68k.r.c = (carries ^ overflow) & m_msb(Size);
	m68k.r.v = overflow & m_msb(Size);
	m68k.r.z = m_clip(Size, result) ? 0 : (extend ? m68k.r.z : 1);
	m68k.r.n = m_sign(Size, result) < 0;
	m68k.r.x = m68k.r.c;
	return result;
}

// m68000.cpp

static void m_exception(u32 exception, u32 vector, u32 priority) {
	m68k.r.stop = false;
#ifdef M68K_ADDRESS_ERROR
	m_excepting = true;
#endif
	// register setup (+6 cycles)
	m_idle(6);
	u32 pc = m68k.r.pc - 4;
	u32 sr = m_readSR();
	if (!m68k.r.s) {
		swap(m68k.r.a[7], m68k.r.sp);
	}
	m68k.r.s = 1;
	m68k.r.t = 0;
#ifdef M68K_SCC68070
	// The SCC68070's short frame: a fourth word above the program counter, the format (0000) and the
	// vector's offset. Table 19's times: 65 clocks for an interrupt, 55 for the others.
	M68K_IDLE(exception == Exception_Interrupt ? 65 : 55);
	m_push(Word, vector << 2 & 0x0fff);
#endif
	// push pc low (+4 cycles)
	m_push(Word, pc & 0x0000ffff);
	if (exception == Exception_Interrupt) {
		// IACK vector number acquisition and justification, taken as autovectored (approximated for the Mega Drive)
#ifdef M68K_IACK
		m_idle(4);
		M68K_IACK(priority);
#else
		m_idle(14 + 4);
#endif
		m68k.r.i = (u8) (priority & 7);
	}
	// push pc high and sr (+8 cycles)
	m_push(Long, sr << 16 | pc >> 16);
	// read the vector address (+8 cycles)
	m68k.r.pc = m_readMem(Long, 0, 0, vector << 2);
	// prefetch (+8 cycles), with two dead cycles for an interrupt
	m_prefetch();
	if (exception == Exception_Interrupt) {
		m_idle(2);
	}
	m_prefetch();
#ifdef M68K_ADDRESS_ERROR
	m_excepting = false;
#endif
}

static bool m_supervisor(void) {
	if (m68k.r.s) {
		return true;
	}
	m_exception(Exception_Unprivileged, Vector_Unprivileged, 0);
	return false;
}

#ifdef M68K_SCC68070
// The SCC68070's RTE. The format word is looked at before anything is taken off the stack: 0000 is the
// short frame of four words, 1111 the long one of 17 that a bus or address error leaves, and any other is
// a format error (vector 14), taken with the frame still there (Philips's 1985 data sheet, "68070 stack
// format"). Open: the processor finishes the instruction that faulted from a long frame, running the
// failed bus cycle again unless the special status word's RR bit was set. Here only the status and the
// program counter are taken from it, and m_fault stacks the instruction's own address, so a frame that
// comes back untouched runs the whole instruction again, whatever RR says. Table 18's times: 39 clocks
// from a short frame, 140 from a long one without the rerun.
static void m_rte070(void) {
	if (!m_supervisor()) {
		return;
	}
	u32 format = m_readMem(Word, 0, 0, m68k.r.a[7] + 6) >> 12;
	if (format != 0 && format != 15) {
		m_exception(Exception_Illegal, Vector_FormatError, 0);
		return;
	}
	M68K_IDLE(format ? 140 : 39);
	u32 sr = m_pop(Word);
	m68k.r.pc = m_pop(Long);
	m68k.r.a[7] += format ? 2 * 14 : 2;
	m_writeSR(sr);
	m_prefetch();
	m_prefetch();
}
#endif

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wparentheses"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#include "m68k-ops.inc"
#include "m68k-fast.inc"
#pragma GCC diagnostic pop

static void m68kInterrupt(u32 vector, u32 priority) {
	m_exception(Exception_Interrupt, vector, priority);
}

#ifdef M68K_ADDRESS_ERROR
// An address error's exception: 50 clocks, four reads and seven writes (the User's Manual's table). Above
// the usual frame go the instruction, the address accessed and what kind of access it was. The program
// counter saved is the processor's as it stood (the manual: 2 to 10 bytes past the instruction's first
// word), which is this core's pc - 2 once m_addressError has put it right.
#ifdef M68K_SCC68070
// The SCC68070's: the long frame of 17 words (the data sheet's Fig. 13 and 14). From the stack pointer up:
// the status, the program counter, the format (1111) with the vector's offset, the special status word,
// the MOVEM mask, two words of internal information, what a failed write was writing (TPD), the address
// of the failed cycle (TPF), what was read before it (DBIN), the instruction and the prefetched word, and
// a last internal word. The special status word: bit 13 an instruction fetch, 12 a data fetch, 8 read or
// write, 2-0 the function code. Guesses, the data sheet being silent: 1 in bit 8 is a read; the program
// counter is the instruction's own address (see m_rte070); the order the words are written in. Not set:
// the bits for the size and the half of the access (HB, BY, HW, LC), RM and BM, the MOVEM mask and DBIN.
static void m_fault(void) {
	m68k.r.fault = false;
	m68k.r.faulting = true;
	m68k.r.stop = false;
	u32 sr = m_readSR();
	if (!m68k.r.s) {
		swap(m68k.r.a[7], m68k.r.sp);
	}
	m68k.r.s = 1;
	m68k.r.t = 0;
	M68K_IDLE(158);  // Table 19
	u32 status = m68k.r.faultStatus, vector = status & BusFault ? Vector_BusError : Vector_AddressError;
	m_push(Word, 0);
	m_push(Word, m68k.r.irc);
	m_push(Word, m68k.r.ird);
	m_push(Long, 0);
	m_push(Long, m68k.r.faultAddress);
	m_push(Long, m68k.r.faultData);
	m_push(Long, 0);
	m_push(Word, 0);
	m_push(Word, ((status & 3) == 2 ? 1u << 13 : 1u << 12) | (status & 16) << 4 | (status & 7));
	m_push(Word, 0xf000 | vector << 2);
	m_push(Long, m68k.r.faultPc);
	m_push(Word, sr);
	m68k.r.pc = m_readMem(Long, 0, 0, vector << 2);
	m_prefetch();
	m_prefetch();
	m68k.r.faulting = false;
}
#else
static void m_fault(void) {
	m68k.r.fault = false;
	m68k.r.faulting = true;
	m68k.r.stop = false;
	m_idle(6);
	u32 pc = m68k.r.pc - 2;
	u32 sr = m_readSR();
	if (!m68k.r.s) {
		swap(m68k.r.a[7], m68k.r.sp);
	}
	m68k.r.s = 1;
	m68k.r.t = 0;
	m_push(Word, pc & 0x0000ffff);
	m_push(Long, sr << 16 | pc >> 16);
	m_push(Word, m68k.r.ird);
	m_push(Long, m68k.r.faultAddress);
	m_push(Word, (m68k.r.ird & ~0x1fu) | (m68k.r.faultStatus & 0x1f));
	m68k.r.pc = m_readMem(Long, 0, 0, (m68k.r.faultStatus & BusFault ? Vector_BusError : Vector_AddressError) << 2);
	m_prefetch();
	m_prefetch();
	m68k.r.faulting = false;
}
#endif
#endif

static void m68kInstruction(void) {
#ifdef M68K_ADDRESS_ERROR
	if (__builtin_expect(m68k.r.fault | m68k.r.halt, 0)) {
		if (m68k.r.halt) {
			m_idle(4);  // halted by a double fault, until the machine resets it
		} else {
			m_fault();
		}
		return;
	}
#endif
	if (!m68k.r.stop) {
#ifdef M68K_ADDRESS_ERROR
		m_startPc = m68k.r.pc;
#endif
#if defined(M68K_SCC68070) && defined(M68K_FAULTS)
		m68k.r.faultPc = m68k.r.pc - 4;
#endif
#ifdef M68K_SCC68070
		M68K_IDLE(m_clocks070(m68k.r.ir));
#endif
		m68k.r.ird = m68k.r.ir;
		m68kExecuteFast(&m68kOps[m68k.r.ird]);
	} else {
#ifdef M68K_SCC68070
		M68K_IDLE(1);
#else
		m_wait(1);
#endif
	}
}

static void m68kPower(void) {
	if (!m68kOps[0x4e71].handler) {
		m68kBuildTable();
		for (u32 n = 0; n < 65536; ++n) {
			m68kOps[n].fast = m68kFastOf(m68kOps[n].handler, m68kOps[n].a, m68kOps[n].b);
		}
	}
	memset(&m68k.r, 0, sizeof(m68k.r));
	m68k.r.i = 7;
	m68k.r.s = 1;
	m68k.r.irc = 0x4e71;  // nop
	m68k.r.ir = 0x4e71;
	m68k.r.ird = 0x4e71;
}

// After a save state is put back into m68k: what a crafted state could leave wrong is put right, and a
// state the CPU saved stays as it was. The bools are read as bytes and made 0 or 1, since a crafted
// state's 2 to 255 isn't a bool (m_readSR shifts them into place). The interrupt mask is SR's three
// bits, and an address error's status five (m_addressError).
static __attribute__((cold, unused)) void m68kLoaded(void) {
	bool* const flags[] = {
		&m68k.r.c, &m68k.r.v, &m68k.r.z, &m68k.r.n, &m68k.r.x, &m68k.r.s, &m68k.r.t, &m68k.r.stop, &m68k.r.reset,
#ifdef M68K_FAULTS
		&m68k.r.fault, &m68k.r.faulting, &m68k.r.halt,
#endif
	};
	_Static_assert(sizeof(bool) == 1, "a bool is a byte");
	for (size_t n = 0; n < sizeof(flags) / sizeof(flags[0]); ++n) {
		unsigned char b;
		memcpy(&b, flags[n], 1);
		*flags[n] = b != 0;
	}
	m68k.r.i &= 7;
#ifdef M68K_FAULTS
	m68k.r.faultStatus &= 0x3f;
#endif
}

#undef auto
#undef swap
#undef ALWAYS
