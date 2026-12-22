/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */

// The NEC V30MZ's instructions, ares's (component/processor/v30mz), for the machine that includes this
// after v30.h. Before it, the includer defines:
//   v30                          its struct V30 (an lvalue)
//   V30_STEP(clocks)             the clock moved on and the other parts caught up
//   V30_WIDTH(address)           1 or 2: the bytes the bus carries at a 20-bit address at once
//   V30_SPEED(address)           the clocks an access there takes
//   V30_READ(address), V30_WRITE(address, data)            memory, 20-bit addresses
//   V30_IOWIDTH(port), V30_IOSPEED(port)                   the same for I/O ports
//   V30_IN(port), V30_OUT(port, data)
// and, for the mono WonderSwan, may define:
//   V30_ASWAN                    non-zero (an expression the machine reads at run time will do) for
//                                its SoC, ASWAN, whose unsigned multiplies clear Z; the Color's and the
//                                SwanCrystal's (SPHINX, SPHINX2) set it, which 0, the default, gives
// and gets v30Power, v30Instruction (one instruction, or one clock while halted), v30Irq (a maskable
// interrupt, taken if the CPU allows it), v30Nmi (the NMI line), v30Psw (the PSW as the CPU reads it) and
// v30Loaded, to call after a save state is put back into v30 (a crafted one checked, a saved one
// unchanged).
// The macros expand inside v30.inc's functions, whose parameters and locals have names of their own: name
// the machine's counters otherwise (n, address, data, port and clocks are taken), or call a function.
// v30.inc's register names (AW, PC, SP and the rest) are macros until its end, so it goes in a source file
// of its own beside another processor's that names its registers the same way.
//
// ares's C++ ran with its own integer types (masked to their widths, and single PSW bits that take any
// non-zero value as 1); the masks and bool conversions below are where those were. Where C++ left the
// order open (the immediate of IMUL reg,mem,imm against its memory operand), this takes the order GCC
// gives ares. Where ares's C++ multiplied or shifted a signed int past its range, this works in unsigned and
// gets the same bits, and a signed divide of 0x80000000 by -1 (which stops an x86 host) takes the divide
// error, as its quotient doesn't fit.
//
// Where a test that passes on the chip or NEC's V30MZ manual (A13761EJ1V1UM00, Appendix A) shows ares
// wrong, this follows them instead, each place marked "Not ares's" and logged in arqPCKT's docs/OPEN.md:
// - the flags of the divides and AAM, the signed divides' results for the lowest number divided by 0 and
//   for a quotient of -128 or -32768, and unsigned multiplies' Z by SoC (FluBBa's WSCpuTest 0.7.6);
// - 0x82 as a byte operation on a byte immediate (NEC's encoding, 1000 00sW; and the 8086's);
// - the clocks NEC's Appendix A gives (as the WSdev wiki does) for MOV mem16,sreg, POP reg16 (8F),
//   POPA, ENTER with a level above 0, LEAVE, JMP through a register or memory, CALL near and far,
//   LOOP, LOOPE and LOOPNE not taken, and CHKIND;
// - a repeat's clocks: NEC's 5 before it and 6 to 10 a step, as FluBBa's WSTimingTest measures them on
//   the chip too, and none for REP before an instruction that doesn't repeat (the same test).

#ifndef V30_ASWAN
#define V30_ASWAN 0
#endif

enum { V30_BYTE = 1, V30_WORD = 2, V30_LONG = 4 };
enum {
	V30_SEGMENT_DS1 = 0x26, // ES:
	V30_SEGMENT_PS = 0x2e,  // CS:
	V30_SEGMENT_SS = 0x36,  // SS:
	V30_SEGMENT_DS0 = 0x3e, // DS:
	V30_LOCK = 0xf0,
	V30_REPNZ = 0xf2,
	V30_REPZ = 0xf3,
};
// Where an interrupt comes from: its clocks differ.
enum { V30_FROM_CPU = 1, V30_FROM_NMI = 2, V30_FROM_INT = 3, V30_FROM_STEP = 4 };

#define AW v30.r[0]
#define CW v30.r[1]
#define DW v30.r[2]
#define BW v30.r[3]
#define SP v30.r[4]
#define BP v30.r[5]
#define IX v30.r[6]
#define IY v30.r[7]
#define AL (((u8*) &v30.r[0])[0])
#define AH (((u8*) &v30.r[0])[1])
#define CL (((u8*) &v30.r[1])[0])
#define DS1 v30.s[0]
#define PS v30.s[1]
#define SS v30.s[2]
#define DS0 v30.s[3]
#define PC v30.pc
#define PFP v30.pfp
#define PFW v30.pfw
#define PSW v30.psw
#define FLAG(bit) ((unsigned) (PSW >> (bit)) & 1u)

static bool v30Interrupt_(u8 vector, unsigned source);

static inline void v30SetFlag_(unsigned bit, bool value) {
	PSW = (u16) ((PSW & ~(1u << bit)) | (u32) value << bit);
}

// The PSW as read: the bits that don't exist read 1 (bits 1, 12-14) or 0 (3, 5).
static inline u16 v30Psw(void) {
	return (u16) ((PSW & 0x8fd5) | 0x7002);
}

static inline u8* v30RegB_(unsigned n) {
	return &((u8*) &v30.r[n & 3])[n >> 2 & 1];
}

static inline u16* v30RegW_(unsigned n) {
	return &v30.r[n & 7];
}

// registers.cpp

static inline u16 v30Segment_(u16 segment) {
	if (v30.prefixSegment == V30_SEGMENT_DS1) {
		return DS1;
	}
	if (v30.prefixSegment == V30_SEGMENT_PS) {
		return PS;
	}
	if (v30.prefixSegment == V30_SEGMENT_SS) {
		return SS;
	}
	if (v30.prefixSegment == V30_SEGMENT_DS0) {
		return DS0;
	}
	return segment;
}

static inline u32 v30GetAcc_(unsigned size) {
	if (size == V30_BYTE) {
		return AL;
	}
	if (size == V30_WORD) {
		return AW;
	}
	return AW | (u32) DW << 16;
}

static inline void v30SetAcc_(unsigned size, u32 data) {
	if (size == V30_BYTE) {
		AL = (u8) data;
	} else if (size == V30_WORD) {
		AW = (u16) data;
	} else {
		AW = (u16) data;
		DW = (u16) (data >> 16);
	}
}

// memory.cpp: a word access takes a second bus cycle when its second byte is on a byte-wide bus or the
// word doesn't start on an even address.

static inline u32 v30Read_(unsigned size, u16 segment, u16 address) {
	u32 base = (u32) segment * 16;
	u32 data = 0;
	V30_STEP(V30_SPEED((base + address) & 0xfffff));
	data |= (u32) (u8) V30_READ((base + address) & 0xfffff);
	address++;
	for (unsigned n = 1; n < size; ++n) {
		if (V30_WIDTH((base + address) & 0xfffff) == V30_BYTE || !(address & 1)) {
			V30_STEP(V30_SPEED((base + address) & 0xfffff));
		}
		data |= (u32) (u8) V30_READ((base + address) & 0xfffff) << 8 * n;
		address++;
	}
	return data;
}

static inline void v30Write_(unsigned size, u16 segment, u16 address, u16 data) {
	u32 base = (u32) segment * 16;
	V30_STEP(V30_SPEED((base + address) & 0xfffff));
	V30_WRITE((base + address) & 0xfffff, (u8) data);
	address++;
	if (size == V30_WORD) {
		if (V30_WIDTH((base + address) & 0xfffff) == V30_BYTE || !(address & 1)) {
			V30_STEP(V30_SPEED((base + address) & 0xfffff));
		}
		V30_WRITE((base + address) & 0xfffff, (u8) (data >> 8));
	}
}

static inline u16 v30In_(unsigned size, u16 port) {
	u16 data = 0;
	V30_STEP(V30_IOSPEED(port));
	data |= (u8) V30_IN(port);
	port++;
	if (size == V30_WORD) {
		if (V30_IOWIDTH(port) == V30_BYTE || !(port & 1)) {
			V30_STEP(V30_IOSPEED(port));
		}
		data |= (u16) ((u8) V30_IN(port) << 8);
	}
	return data;
}

static inline void v30Out_(unsigned size, u16 port, u16 data) {
	V30_STEP(V30_IOSPEED(port));
	V30_OUT(port, (u8) data);
	port++;
	if (size == V30_WORD) {
		if (V30_IOWIDTH(port) == V30_BYTE || !(port & 1)) {
			V30_STEP(V30_IOSPEED(port));
		}
		V30_OUT(port, (u8) (data >> 8));
	}
}

static inline u16 v30Pop_(void) {
	u16 data = (u16) v30Read_(V30_WORD, SS, SP);
	SP += V30_WORD;
	return data;
}

static inline void v30Push_(u16 data) {
	SP -= V30_WORD;
	v30Write_(V30_WORD, SS, SP, data);
}

// prefetch.cpp: the queue holds 16 bytes. Every clock the CPU spends (wait) is a clock the prefetcher may
// use to read the next byte or two at PS:PFP.

static inline bool v30QueueFull_(void) {
	return v30.pfSize >= 16;
}

static inline void v30QueueWrite_(u8 data) {
	if (v30QueueFull_()) {
		return;
	}
	v30.pf[(v30.pfHead + v30.pfSize) & 15] = data;
	v30.pfSize++;
}

static inline u8 v30QueueRead_(void) {
	if (v30.pfSize == 0) {
		return 0;
	}
	u8 data = v30.pf[v30.pfHead];
	v30.pfHead = (u8) ((v30.pfHead + 1) & 15);
	v30.pfSize--;
	return data;
}

static void v30Prefetch_(void) {
	V30_STEP(1);
	u32 address = ((u32) PS * 16 + PFP) & 0xfffff;
	unsigned size = V30_WIDTH(address);
	u32 speed = V30_SPEED(address);
	if (++PFW < speed) {
		return;
	}
	PFW = (u8) (PFW - speed);
	if (size == V30_WORD && !(PFP & 1)) {
		if (!v30QueueFull_()) {
			v30QueueWrite_((u8) V30_READ(((u32) PS * 16 + PFP) & 0xfffff));
			PFP++;
		}
	}
	if (!v30QueueFull_()) {
		v30QueueWrite_((u8) V30_READ(((u32) PS * 16 + PFP) & 0xfffff));
		PFP++;
	}
}

static void v30Wait_(u32 n) {
	while (n--) {
		v30Prefetch_();
	}
}

// A repeated string instruction goes again: its opcode back at the front of the queue, ahead of what was
// fetched after it. A byte that no longer fits is fetched again.
static void v30Loop_(void) {
	u8 queue[16];
	unsigned size = 0;
	queue[size++] = v30.opcode;
	while (v30.pfSize != 0) {
		if (size == 16) {
			PFP--;
			break;
		}
		queue[size++] = v30QueueRead_();
	}
	for (unsigned n = 0; n < size; ++n) {
		v30.pf[n] = queue[n];
	}
	v30.pfHead = 0;
	v30.pfSize = (u8) size;
}

static inline void v30Flush_(void) {
	v30.pfHead = 0;
	v30.pfSize = 0;
	PFP = PC;
	PFW = 0;
}

static inline u16 v30FetchB_(void) {
	PC++;
	while (v30.pfSize < 2) {
		v30Prefetch_();
	}
	return v30QueueRead_();
}

static inline u16 v30FetchW_(void) {
	PC += 2;
	while (v30.pfSize < 2) {
		v30Prefetch_();
	}
	u8 lo = v30QueueRead_();
	u8 hi = v30QueueRead_();
	return (u16) (lo | hi << 8);
}

static inline u16 v30Fetch_(unsigned size) {
	return size == V30_BYTE ? v30FetchB_() : v30FetchW_();
}

// modrm.cpp

static void v30ModRM_(bool forceAddress) {
	u8 data = (u8) v30FetchB_();
	v30.modrmMem = data >> 0 & 7;
	v30.modrmReg = data >> 3 & 7;
	v30.modrmMod = data >> 6 & 3;
	v30.modrmUseAddress = v30.modrmMod != 3;

	if (v30.modrmMod == 0 && v30.modrmMem == 6) {
		v30.modrmSegment = v30Segment_(DS0);
		v30.modrmAddress = v30FetchW_();
	} else if (v30.modrmMod == 3) {
		if (!forceAddress) {
			return;
		}
		// LEA, LDS and LES with a register operand, which is undefined: an address made this way (ares's
		// reading of it; whether it costs the clock is open there).
		v30.modrmUseAddress = 1;
		v30Wait_(1);
		switch (v30.modrmMem) {
		case 0: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = (u16) (BW + AW); break;
		case 1: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = (u16) (BW + CW); break;
		case 2: v30.modrmSegment = v30Segment_(SS); v30.modrmAddress = (u16) (BP + DW); break;
		case 3: v30.modrmSegment = v30Segment_(SS); v30.modrmAddress = (u16) (BP + BW); break;
		case 4: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = (u16) (IX + SP); break;
		case 5: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = (u16) (IY + BP); break;
		case 6: v30.modrmSegment = v30Segment_(SS); v30.modrmAddress = (u16) (BP + IX); break;
		case 7: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = (u16) (BW + IY); break;
		}
	} else {
		switch (v30.modrmMem) {
		case 0: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = (u16) (BW + IX); v30Wait_(1); break;
		case 1: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = (u16) (BW + IY); v30Wait_(1); break;
		case 2: v30.modrmSegment = v30Segment_(SS); v30.modrmAddress = (u16) (BP + IX); v30Wait_(1); break;
		case 3: v30.modrmSegment = v30Segment_(SS); v30.modrmAddress = (u16) (BP + IY); v30Wait_(1); break;
		case 4: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = IX; break;
		case 5: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = IY; break;
		case 6: v30.modrmSegment = v30Segment_(SS); v30.modrmAddress = BP; break;
		case 7: v30.modrmSegment = v30Segment_(DS0); v30.modrmAddress = BW; break;
		}
		if (v30.modrmMod == 1) {
			v30.modrmAddress = (u16) (v30.modrmAddress + (i8) v30FetchB_());
		}
		if (v30.modrmMod == 2) {
			v30.modrmAddress = (u16) (v30.modrmAddress + (i16) v30FetchW_());
		}
	}
}

static inline u16 v30GetSegment_(void) {
	return v30.s[v30.modrmReg & 3];
}

static inline void v30SetSegment_(u16 data) {
	v30.s[v30.modrmReg & 3] = data;
}

static inline u16 v30GetReg_(unsigned size) {
	return size == V30_BYTE ? *v30RegB_(v30.modrmReg) : *v30RegW_(v30.modrmReg);
}

static inline void v30SetReg_(unsigned size, u16 data) {
	if (size == V30_BYTE) {
		*v30RegB_(v30.modrmReg) = (u8) data;
	} else {
		*v30RegW_(v30.modrmReg) = data;
	}
}

static inline u16 v30GetMem_(unsigned size, u32 offset) {
	if (!v30.modrmUseAddress) {
		return size == V30_BYTE ? *v30RegB_(v30.modrmMem) : *v30RegW_(v30.modrmMem);
	}
	return (u16) v30Read_(size, v30.modrmSegment, (u16) (v30.modrmAddress + offset));
}

static inline void v30SetMem_(unsigned size, u16 data) {
	if (!v30.modrmUseAddress) {
		if (size == V30_BYTE) {
			*v30RegB_(v30.modrmMem) = (u8) data;
		} else {
			*v30RegW_(v30.modrmMem) = data;
		}
		return;
	}
	v30Write_(size, v30.modrmSegment, v30.modrmAddress, data);
}

// algorithms.cpp

#define V30_BITS(size) ((size) == V30_BYTE ? 8u : 16u)
#define V30_MASK(size) ((size) == V30_BYTE ? 0xffu : 0xffffu)
#define V30_SIGN(size) ((size) == V30_BYTE ? 0x80u : 0x8000u)

// Even parity of the low byte: 1 for an even number of bits set.
static inline bool v30Parity_(u8 value) {
	value ^= value >> 4;
	value ^= value >> 2;
	value ^= value >> 1;
	return !(value & 1);
}

static inline u16 v30ADD_(unsigned size, u16 x, u16 y, u16 c) {
	u32 result = (u32) x + y + c;
	v30SetFlag_(V30_CY, result > V30_MASK(size));
	result &= V30_MASK(size);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_AC, (x & 15u) + (y & 15u) + (c & 15u) >= 16);
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, (result ^ x) & (result ^ y) & V30_SIGN(size));
	return (u16) (result & V30_MASK(size));
}

static inline u16 v30ADC_(unsigned size, u16 x, u16 y) {
	return v30ADD_(size, x, y, (u16) FLAG(V30_CY));
}

static inline u16 v30AND_(unsigned size, u16 x, u16 y) {
	u16 result = (u16) (x & y & V30_MASK(size));
	v30SetFlag_(V30_CY, 0);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, 0);
	return result;
}

static inline u16 v30DEC_(unsigned size, u16 x) {
	u16 result = (u16) ((x - 1u) & V30_MASK(size));
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_AC, (x & 0x0f) == 0);
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, result == V30_SIGN(size) - 1);
	return result;
}

// Not ares's: the divides' flags and edge cases are the chip's (FluBBa's WSCpuTest, which ares fails).
// AC, P and S are cleared, and Z is set when the remainder is 0 and the quotient odd, but in a signed
// 16/8 divide P, Z and S come from the quotient. CY and V are those of the last multiply of the divide's
// size, 8 x 8 bits for a 16/8 divide and 16 x 16 for a 32/16 one, but a signed 16/8 divide without an
// error clears them. A divide error sets them all before the interrupt pushes them. A quotient of -128 or
// -32768 is a divide error, as on the 8086; the lowest number divided by 0 isn't, but gives -127 or
// -32767 (0x81, 0x8001) and a remainder of 0.
enum { V30_CARRY8 = 1, V30_CARRY16 = 2 }; // v30.mulCarry's bits

static inline bool v30MulCarry_(unsigned size) {
	return v30.mulCarry & (size == V30_BYTE ? V30_CARRY8 : V30_CARRY16);
}

static inline void v30KeepMulCarry_(unsigned size, bool carry) {
	u8 const bit = size == V30_BYTE ? V30_CARRY8 : V30_CARRY16;
	v30.mulCarry = (u8) ((v30.mulCarry & ~bit) | (carry ? bit : 0));
}

static inline void v30DivideFlags_(bool carry, bool zero) {
	v30SetFlag_(V30_CY, carry);
	v30SetFlag_(V30_P, 0);
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_Z, zero);
	v30SetFlag_(V30_S, 0);
	v30SetFlag_(V30_V, carry);
}

// A divide error's Z looks at the dividend's top bits alone, above the last `steps` quotient bits' worth
// of divisor (2 unsigned, 4 signed, on the numbers' sizes without their signs), as if the chip gave up
// after so many steps: it is set where they are an odd multiple of the divisor, or of the divisor less
// 2^8 or 2^16, and, divided by 0, where the divisor's width of them is 0. (The test lists the cases; this
// is one rule for them all.)
static bool v30DivideErrorZero_(unsigned size, unsigned steps, u32 x, u32 y) {
	u32 const above = V30_MASK(size) + 1;
	u32 const top = x >> (V30_BITS(size) - steps);
	if (y == 0) {
		return !(top & V30_MASK(size));
	}
	for (u32 n = 1; n < 1u << steps; n += 2) {
		if (top == n * y || top == (n * (y - above) & ((above << steps) - 1))) {
			return true;
		}
	}
	return false;
}

static u32 v30DivideError_(unsigned size, u32 x, bool zero) {
	v30DivideFlags_(v30MulCarry_(size), zero);
	v30Interrupt_(0, V30_FROM_CPU);
	return x;
}

static u32 v30DIVI_(unsigned size, i32 x, i32 y) {
	x = size == V30_BYTE ? (i16) x : x;
	y = size == V30_BYTE ? (i8) y : (i16) y;
	u32 const dividend = x < 0 ? 0u - (u32) x : (u32) x;
	u32 const divisor = y < 0 ? 0u - (u32) y : (u32) y;
	if (y == 0 && x == (size == V30_BYTE ? INT16_MIN : INT32_MIN)) {
		// Remainder 0, quotient 0x81 or 0x8001
		if (size == V30_BYTE) {
			v30DivideFlags_(0, 0);
			v30SetFlag_(V30_S, 1);
			v30SetFlag_(V30_P, v30Parity_(0x81));
			return 0x0081;
		}
		v30DivideFlags_(v30MulCarry_(size), 1);
		return 0x00008001;
	}
	if (y == 0 || dividend / divisor > V30_MASK(size) >> 1) {
		return v30DivideError_(size, (u32) x, v30DivideErrorZero_(size, 4, dividend, divisor));
	}
	i32 quotient = x / y;
	i32 remainder = x % y;
	if (size == V30_BYTE) {
		v30DivideFlags_(0, (u8) quotient == 0);
		v30SetFlag_(V30_S, quotient & 0x80);
		v30SetFlag_(V30_P, v30Parity_((u8) quotient));
	} else {
		v30DivideFlags_(v30MulCarry_(size), remainder == 0 && (quotient & 1));
	}
	return ((u32) remainder & V30_MASK(size)) << V30_BITS(size) | ((u32) quotient & V30_MASK(size));
}

static u32 v30DIVU_(unsigned size, u32 x, u32 y) {
	if (y == 0 || x / y > V30_MASK(size)) {
		return v30DivideError_(size, x, v30DivideErrorZero_(size, 2, x, y));
	}
	u32 quotient = x / y;
	u32 remainder = x % y;
	v30DivideFlags_(v30MulCarry_(size), remainder == 0 && (quotient & 1));
	return (remainder & V30_MASK(size)) << V30_BITS(size) | (quotient & V30_MASK(size));
}

static inline u16 v30INC_(unsigned size, u16 x) {
	u16 result = (u16) ((x + 1u) & V30_MASK(size));
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_AC, (x & 0x0f) == 0x0f);
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, result == V30_SIGN(size));
	return result;
}

// MUL and IMUL leave P, AC, Z and S at fixed values, undefined in the manuals; Z is 1 but where an
// unsigned multiply clears it on the mono WonderSwan (not ares's: FluBBa's WSCpuTest, on the chip). Each
// keeps its CY and V for the divides of its size to give back (the same test).
static u32 v30MULI_(unsigned size, i16 x, i16 y) {
	x = size == V30_BYTE ? (i8) x : x;
	y = size == V30_BYTE ? (i8) y : y;
	i32 result = (i32) x * y;
	i32 truncated = size == V30_BYTE ? (i8) result : (i16) result;
	v30SetFlag_(V30_CY, result != truncated);
	v30SetFlag_(V30_V, result != truncated);
	v30SetFlag_(V30_P, 0);
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_Z, 1);
	v30SetFlag_(V30_S, 0);
	v30KeepMulCarry_(size, result != truncated);
	return (u32) result;
}

static u32 v30MULU_(unsigned size, u16 x, u16 y) {
	u32 result = (u32) x * y;
	v30SetFlag_(V30_CY, result >> V30_BITS(size));
	v30SetFlag_(V30_V, result >> V30_BITS(size));
	v30SetFlag_(V30_P, 0);
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_Z, !(V30_ASWAN));
	v30SetFlag_(V30_S, 0);
	v30KeepMulCarry_(size, result >> V30_BITS(size));
	return result;
}

static inline u16 v30NEG_(unsigned size, u16 x) {
	u16 result = (u16) ((0u - x) & V30_MASK(size));
	v30SetFlag_(V30_CY, x);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_AC, x & 0x0f);
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, x == V30_SIGN(size));
	return result;
}

static inline u16 v30NOT_(unsigned size, u16 x) {
	return (u16) (~x & V30_MASK(size));
}

static inline u16 v30OR_(unsigned size, u16 x, u16 y) {
	u16 result = (u16) ((x | y) & V30_MASK(size));
	v30SetFlag_(V30_CY, 0);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, 0);
	return result;
}

// The rotates and shifts take their count modulo 32 (ares's 5-bit count) and go a bit at a time. Byte
// rotates keep the bits shifted past bit 7 until the end, as ares's did: only bit 7 is ever looked at.

static u16 v30RCL_(unsigned size, u16 x, unsigned y) {
	y &= 31;
	u16 result = x;
	for (unsigned n = 0; n < y; ++n) {
		bool carry = result & V30_SIGN(size);
		result = (u16) (result << 1 | FLAG(V30_CY));
		v30SetFlag_(V30_CY, carry);
	}
	v30SetFlag_(V30_V, (result ^ FLAG(V30_CY) << (V30_BITS(size) - 1)) & V30_SIGN(size));
	return (u16) (result & V30_MASK(size));
}

static u16 v30RCR_(unsigned size, u16 x, unsigned y) {
	y &= 31;
	u16 result = x;
	for (unsigned n = 0; n < y; ++n) {
		bool carry = result & 1;
		result = (u16) ((FLAG(V30_CY) ? V30_SIGN(size) : 0) | result >> 1);
		v30SetFlag_(V30_CY, carry);
	}
	v30SetFlag_(V30_V, (result ^ result << 1) & V30_SIGN(size));
	return (u16) (result & V30_MASK(size));
}

static u16 v30ROL_(unsigned size, u16 x, unsigned y) {
	y &= 31;
	u16 result = x;
	for (unsigned n = 0; n < y; ++n) {
		v30SetFlag_(V30_CY, result & V30_SIGN(size));
		result = (u16) (result << 1 | FLAG(V30_CY));
	}
	v30SetFlag_(V30_V, (result ^ FLAG(V30_CY) << (V30_BITS(size) - 1)) & V30_SIGN(size));
	return (u16) (result & V30_MASK(size));
}

static u16 v30ROR_(unsigned size, u16 x, unsigned y) {
	y &= 31;
	u16 result = x;
	for (unsigned n = 0; n < y; ++n) {
		v30SetFlag_(V30_CY, result & 1);
		result = (u16) ((FLAG(V30_CY) ? V30_SIGN(size) : 0) | result >> 1);
	}
	v30SetFlag_(V30_V, (result ^ result << 1) & V30_SIGN(size));
	return (u16) (result & V30_MASK(size));
}

static u16 v30SAR_(unsigned size, u16 x, unsigned y) {
	y &= 31;
	u16 result = x;
	for (unsigned n = 0; n < y; ++n) {
		v30SetFlag_(V30_CY, result & 1);
		result = (u16) ((result & V30_SIGN(size)) | result >> 1);
	}
	result &= V30_MASK(size);
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, (result ^ result << 1) & V30_SIGN(size));
	return result;
}

static u16 v30SHL_(unsigned size, u16 x, unsigned y) {
	y &= 31;
	if (y != 0) {
		v30SetFlag_(V30_CY, ((u32) x << y) & (1u << V30_BITS(size)));
	}
	u16 result = (u16) (((u32) x << y) & V30_MASK(size));
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, (result ^ FLAG(V30_CY) << (V30_BITS(size) - 1)) & V30_SIGN(size));
	return result;
}

static u16 v30SHR_(unsigned size, u16 x, unsigned y) {
	y &= 31;
	if (y != 0) {
		v30SetFlag_(V30_CY, (x >> (y - 1)) & 1);
	}
	u16 result = (u16) ((x >> y) & V30_MASK(size));
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, (result ^ result << 1) & V30_SIGN(size));
	return result;
}

static inline u16 v30SUB3_(unsigned size, u16 x, u16 y, u16 c) {
	i32 result = (i32) x - (i32) y - (i32) c;
	v30SetFlag_(V30_CY, result < 0);
	result &= (i32) V30_MASK(size);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_AC, (i32) (x & 0xf) - (i32) (y & 0xf) - (i32) (c & 0xf) < 0);
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, (u32) result & V30_SIGN(size));
	v30SetFlag_(V30_V, (x ^ y) & (x ^ (u32) result) & V30_SIGN(size));
	return (u16) result;
}

static inline u16 v30SUB_(unsigned size, u16 x, u16 y) {
	return v30SUB3_(size, x, y, 0);
}

static inline u16 v30SBB_(unsigned size, u16 x, u16 y) {
	return v30SUB3_(size, x, y, (u16) FLAG(V30_CY));
}

static inline u16 v30XOR_(unsigned size, u16 x, u16 y) {
	u16 result = (u16) ((x ^ y) & V30_MASK(size));
	v30SetFlag_(V30_CY, 0);
	v30SetFlag_(V30_P, v30Parity_((u8) result));
	v30SetFlag_(V30_AC, 0);
	v30SetFlag_(V30_Z, result == 0);
	v30SetFlag_(V30_S, result & V30_SIGN(size));
	v30SetFlag_(V30_V, 0);
	return result;
}

// instruction.cpp

static inline void v30PrefixFlush_(void) {
	v30.prefixCount = 0;
	v30.prefixLock = 0;
	v30.prefixRepeat = 0;
	v30.prefixSegment = 0;
}

static bool v30Interrupt_(u8 vector, unsigned source) {
	if (source == V30_FROM_INT) {
		v30Wait_(32);
	} else if (source == V30_FROM_NMI) {
		v30Wait_(26);
	} else {
		v30Wait_(25);
	}

	v30.halt = 0;
	v30.poll = 1;

	// An interrupt inside a repeated string instruction goes back to its first prefix, so the transfer
	// goes on after the interrupt.
	if (v30.prefix) {
		v30.prefix = 0;
		PC = (u16) (PC - v30.prefixCount);
	}
	v30PrefixFlush_();

	u16 pc = (u16) v30Read_(V30_WORD, 0x0000, (u16) (vector * 4 + 0));
	u16 ps = (u16) v30Read_(V30_WORD, 0x0000, (u16) (vector * 4 + 2));

	v30Push_(v30Psw());

	v30SetFlag_(V30_MD, 1);
	v30SetFlag_(V30_IE, 0);
	v30SetFlag_(V30_BRK, 0);

	v30Push_(PS);
	PS = ps;
	v30Push_(PC);
	PC = pc;

	v30Flush_();
	return true;
}

// A maskable interrupt: taken if IE is set and was set before the last instruction. Either way it ends a
// HLT.
static __attribute__((unused)) bool v30Irq(u8 vector) {
	v30.halt = 0;
	if (!v30.interrupt || !FLAG(V30_IE)) {
		return false;
	}
	return v30Interrupt_(vector, V30_FROM_INT);
}

// The NMI line: while it is held, an NMI is taken after each instruction that allows interrupts.
static __attribute__((unused)) bool v30Nmi(bool value) {
	v30.nmi = value;
	return true;
}

// instructions-adjust.cpp

static void v30DecimalAdjust_(bool negate) {
	v30Wait_(10 + negate);
	u8 al = AL;
	v30SetFlag_(V30_V, 0); // undefined
	if (FLAG(V30_AC) || (al & 0x0f) > 0x09) {
		AL = (u8) (AL + (negate ? -0x06 : 0x06));
		v30SetFlag_(V30_AC, 1);
		if (negate) {
			v30SetFlag_(V30_V, FLAG(V30_V) | (((al ^ 0x06) & (al ^ AL) & 0x80) != 0)); // undefined
		} else {
			v30SetFlag_(V30_V, FLAG(V30_V) | (((AL ^ al) & (AL ^ 0x06) & 0x80) != 0)); // undefined
		}
	} else {
		v30SetFlag_(V30_AC, 0);
	}
	if (FLAG(V30_CY) || al > 0x99) {
		al = AL;
		AL = (u8) (AL + (negate ? -0x60 : 0x60));
		v30SetFlag_(V30_CY, 1);
		if (negate) {
			v30SetFlag_(V30_V, FLAG(V30_V) | (((al ^ 0x60) & (al ^ AL) & 0x80) != 0)); // undefined
		} else {
			v30SetFlag_(V30_V, FLAG(V30_V) | (((AL ^ al) & (AL ^ 0x60) & 0x80) != 0)); // undefined
		}
	} else {
		v30SetFlag_(V30_CY, 0);
	}
	v30SetFlag_(V30_S, AL & 0x80);
	v30SetFlag_(V30_Z, AL == 0);
	v30SetFlag_(V30_P, v30Parity_(AL));
}

static void v30AsciiAdjust_(bool negate) {
	v30Wait_(9);
	if (FLAG(V30_AC) || (AL & 0x0f) > 0x09) {
		AL = (u8) (AL + (negate ? -0x06 : 0x06));
		AH = (u8) (AH + (negate ? -0x01 : 0x01));
		v30SetFlag_(V30_AC, 1);
		v30SetFlag_(V30_CY, 1);
		v30SetFlag_(V30_S, 0); // undefined
		v30SetFlag_(V30_Z, 1); // undefined
	} else {
		AL &= 0x0f;
		v30SetFlag_(V30_AC, 0);
		v30SetFlag_(V30_CY, 0);
		v30SetFlag_(V30_S, 1); // undefined
		v30SetFlag_(V30_Z, 0); // undefined
	}
	AL &= 0x0f;
	v30SetFlag_(V30_V, 0); // undefined
	v30SetFlag_(V30_P, 1); // undefined
}

// Not ares's flags: the chip's (FluBBa's WSCpuTest). P, Z and S come from AL, and AC, CY and V are
// cleared. Divided by 0, AW stays as it was, AC, P and S are cleared, CY and V are the last 8 x 8 multiply's,
// and Z is set when AL is below 0x40, as the test checks it on the chip (its README says the opposite;
// see arqPCKT's docs/OPEN.md).
static void v30AdjustAfterMultiply_(void) {
	v30Wait_(16);
	u8 imm = (u8) v30FetchB_();
	if (imm == 0) {
		v30DivideFlags_(v30MulCarry_(V30_BYTE), AL < 0x40);
		v30Interrupt_(0, V30_FROM_CPU);
		return;
	}
	AH = AL / imm;
	AL %= imm;
	v30DivideFlags_(0, AL == 0);
	v30SetFlag_(V30_S, AL & 0x80);
	v30SetFlag_(V30_P, v30Parity_(AL));
}

// The flags are the addition's. Not ares's: the multiply is kept as a 16 x 16 one, which carries from
// 0x8000 up (FluBBa's WSCpuTest).
static void v30AdjustAfterDivide_(void) {
	v30Wait_(6);
	u8 imm = (u8) v30FetchB_();
	u16 product = (u16) (AH * imm);
	v30KeepMulCarry_(V30_WORD, product >= 0x8000);
	AL = (u8) v30ADD_(V30_BYTE, AL, product & 0xff, 0);
	AH = 0;
}

// instructions-alu.cpp: ADD, OR, ADC, SBB, AND, SUB, XOR and CMP in their three forms, by number (the
// order of the opcodes and of group 1's reg field).

static inline u16 v30Alu_(unsigned op, unsigned size, u16 x, u16 y) {
	switch (op & 7) {
	case 0: return v30ADD_(size, x, y, 0);
	case 1: return v30OR_(size, x, y);
	case 2: return v30ADC_(size, x, y);
	case 3: return v30SBB_(size, x, y);
	case 4: return v30AND_(size, x, y);
	case 5: return v30SUB_(size, x, y);
	case 6: return v30XOR_(size, x, y);
	default: return v30SUB_(size, x, y);
	}
}

static void v30AluMemReg_(unsigned op, unsigned size) {
	v30Wait_(1);
	v30ModRM_(false);
	u16 result = v30Alu_(op, size, v30GetMem_(size, 0), v30GetReg_(size));
	if (op != 7) {
		v30SetMem_(size, result);
	}
}

static void v30AluRegMem_(unsigned op, unsigned size) {
	v30Wait_(1);
	v30ModRM_(false);
	u16 result = v30Alu_(op, size, v30GetReg_(size), v30GetMem_(size, 0));
	if (op != 7) {
		v30SetReg_(size, result);
	}
}

static void v30AluAccImm_(unsigned op, unsigned size) {
	v30Wait_(1);
	u16 x = (u16) v30GetAcc_(size);
	u16 result = v30Alu_(op, size, x, v30Fetch_(size));
	if (op != 7) {
		v30SetAcc_(size, result);
	}
}

static void v30TestMemReg_(unsigned size) {
	v30Wait_(1);
	v30ModRM_(false);
	v30AND_(size, v30GetMem_(size, 0), v30GetReg_(size));
}

static void v30TestAcc_(unsigned size) {
	v30Wait_(1);
	u16 x = (u16) v30GetAcc_(size);
	v30AND_(size, x, v30Fetch_(size));
}

// The immediate is fetched before the memory operand is read: the instruction is decoded before it runs.
// (ares leaves the order to its C++ compiler; this is the order GCC gives it.)
static void v30MultiplySignedRegMemImm_(unsigned size) {
	v30Wait_(3);
	v30ModRM_(false);
	i16 imm = size == V30_WORD ? (i16) v30FetchW_() : (i8) v30FetchB_();
	u16 x = v30GetMem_(V30_WORD, 0);
	v30SetReg_(V30_WORD, (u16) v30MULI_(V30_WORD, (i16) x, imm));
}

static void v30IncReg_(u16* reg) {
	v30Wait_(1);
	*reg = v30INC_(V30_WORD, *reg);
}

static void v30DecReg_(u16* reg) {
	v30Wait_(1);
	*reg = v30DEC_(V30_WORD, *reg);
}

static void v30SignExtendByte_(void) {
	v30Wait_(1);
	v30SetAcc_(V30_WORD, (u32) (i32) (i8) v30GetAcc_(V30_BYTE));
}

static void v30SignExtendWord_(void) {
	v30Wait_(1);
	v30SetAcc_(V30_LONG, (u32) (i32) (i16) v30GetAcc_(V30_WORD));
}

// instructions-exec.cpp

// Not ares's: not taken, each takes a clock more, as NEC's Appendix A has it (2, 3 and 3).
static void v30Loop_Op_(void) {
	v30Wait_(1);
	i8 offset = (i8) v30FetchB_();
	if (--CW) {
		v30Wait_(3);
		PC = (u16) (PC + offset);
		v30Flush_();
	} else {
		v30Wait_(1);
	}
}

static void v30LoopWhile_(bool value) {
	v30Wait_(2);
	i8 offset = (i8) v30FetchB_();
	if (--CW && FLAG(V30_Z) == value) {
		v30Wait_(3);
		PC = (u16) (PC + offset);
		v30Flush_();
	} else {
		v30Wait_(1);
	}
}

static void v30JumpShort_(void) {
	v30Wait_(3);
	i8 offset = (i8) v30FetchB_();
	PC = (u16) (PC + offset);
	v30Flush_();
}

static void v30JumpIf_(bool condition) {
	v30Wait_(1);
	i8 offset = (i8) v30FetchB_();
	if (condition) {
		v30Wait_(2);
		PC = (u16) (PC + offset);
		v30Flush_();
	}
}

// The offset is fetched first (C++17 sequences ares's PC += fetch() that way): it counts from the next
// instruction.
static void v30JumpNear_(void) {
	v30Wait_(3);
	i16 offset = (i16) v30FetchW_();
	PC = (u16) (PC + offset);
	v30Flush_();
}

static void v30JumpFar_(void) {
	v30Wait_(6);
	u16 pc = v30FetchW_();
	u16 ps = v30FetchW_();
	PS = ps;
	PC = pc;
	v30Flush_();
}

// Not ares's: a clock more, 5 (NEC's Appendix A).
static void v30CallNear_(void) {
	v30Wait_(3);
	i16 offset = (i16) v30FetchW_();
	v30Push_(PC);
	PC = (u16) (PC + offset);
	v30Flush_();
}

// Not ares's: a clock more, 10 (NEC's Appendix A).
static void v30CallFar_(void) {
	v30Wait_(7);
	u16 pc = v30FetchW_();
	u16 ps = v30FetchW_();
	v30Push_(PS);
	v30Push_(PC);
	PS = ps;
	PC = pc;
	v30Flush_();
}

static void v30Return_(void) {
	v30Wait_(4);
	PC = v30Pop_();
	v30Flush_();
}

static void v30ReturnImm_(void) {
	v30Wait_(4);
	u16 offset = v30FetchW_();
	PC = v30Pop_();
	SP = (u16) (SP + offset);
	v30Flush_();
}

static void v30ReturnFar_(void) {
	v30Wait_(5);
	PC = v30Pop_();
	PS = v30Pop_();
	v30Flush_();
}

static void v30ReturnFarImm_(void) {
	v30Wait_(6);
	u16 offset = v30FetchW_();
	PC = v30Pop_();
	PS = v30Pop_();
	SP = (u16) (SP + offset);
	v30Flush_();
}

static void v30ReturnInt_(void) {
	v30Wait_(6);
	PC = v30Pop_();
	PS = v30Pop_();
	PSW = v30Pop_();
	v30Flush_();
}

static void v30Int3_(void) {
	v30Wait_(9);
	v30Interrupt_(3, V30_FROM_CPU);
}

static void v30IntImm_(void) {
	v30Wait_(10);
	v30Interrupt_((u8) v30FetchB_(), V30_FROM_CPU);
}

static void v30Into_(void) {
	v30Wait_(6);
	if (FLAG(V30_V)) {
		v30Wait_(7);
		v30Interrupt_(4, V30_FROM_CPU);
	}
}

// Not ares's clocks: with a level of 1, 14; above, 15 + 4 x level (NEC's Appendix A; 139 at 31, as its
// chapter 5 says too). ares took 15, and 12 + 4 x level.
static void v30Enter_(void) {
	v30Wait_(7);
	u16 offset = v30FetchW_();
	unsigned length = v30FetchB_() & 0x1f;
	v30Push_(BP);
	u16 bp = SP;

	if (length) {
		v30Wait_(length > 1 ? 10 : 5);
		for (unsigned index = 1; index < length; ++index) {
			v30Wait_(2);
			u16 data = (u16) v30Read_(V30_WORD, v30Segment_(SS), (u16) (BP - index * 2));
			v30Push_(data);
		}
		v30Push_(bp);
	}

	BP = bp;
	SP = (u16) (SP - offset);
}

// Not ares's: 2 clocks (NEC's Appendix A), not 3.
static void v30Leave_(void) {
	v30Wait_(1);
	SP = BP;
	BP = v30Pop_();
}

// PUSH SP pushes SP as it is after the push, as the 8086 and 80186 do.
static void v30PushReg_(u16* reg) {
	if (reg == &SP) {
		v30Push_((u16) (*reg - 2));
	} else {
		v30Push_(*reg);
	}
}

static void v30PushSeg_(u16* seg) {
	v30Wait_(1);
	v30Push_(*seg);
}

static void v30PopReg_(u16* reg) {
	*reg = v30Pop_();
}

// POP SS holds interrupts off until after the next instruction.
static void v30PopSeg_(u16* seg) {
	v30Wait_(2);
	*seg = v30Pop_();
	if (seg == &SS) {
		v30.poll = 0;
	}
}

static void v30PushFlags_(void) {
	v30Wait_(1);
	v30Push_(v30Psw());
}

static void v30PopFlags_(void) {
	v30Wait_(2);
	PSW = v30Pop_();
}

static void v30PushAll_(void) {
	v30Wait_(1);
	u16 sp = SP;
	v30Push_(AW);
	v30Push_(CW);
	v30Push_(DW);
	v30Push_(BW);
	v30Push_(sp);
	v30Push_(BP);
	v30Push_(IX);
	v30Push_(IY);
}

// POPA doesn't load SP: the word is read and dropped. Not ares's: 8 clocks, its 8 reads (NEC's Appendix
// A), not 9.
static void v30PopAll_(void) {
	IY = v30Pop_();
	IX = v30Pop_();
	BP = v30Pop_();
	(void) v30Pop_();
	BW = v30Pop_();
	DW = v30Pop_();
	CW = v30Pop_();
	AW = v30Pop_();
}

static void v30PushImm_(unsigned size) {
	if (size == V30_BYTE) {
		v30Push_((u16) (i8) v30FetchB_());
	} else {
		v30Push_(v30FetchW_());
	}
}

// Not ares's: to a register, 1 clock, as POP reg16's other form (NEC's Appendix A), not 2. To memory, as
// ares has it, the clock before the ModRM byte, which the opcode's fetch left at the front of the queue
// (v30FetchB_ waits for two bytes).
static void v30PopMem_(void) {
	if (v30.pf[v30.pfHead] >> 6 != 3) {
		v30Wait_(1);
	}
	v30ModRM_(false);
	u16 data = v30Pop_();
	v30SetMem_(V30_WORD, data);
}

// instructions-flag.cpp

static void v30StoreFlagsAcc_(void) {
	v30Wait_(4);
	PSW = (u16) ((v30Psw() & 0xff00) | AH);
}

static void v30LoadAccFlags_(void) {
	v30Wait_(2);
	AH = (u8) (v30Psw() & 0x00ff);
}

static void v30ComplementCarry_(void) {
	v30Wait_(4);
	v30SetFlag_(V30_CY, !FLAG(V30_CY));
}

static void v30ClearFlag_(unsigned bit) {
	v30Wait_(4);
	PSW &= (u16) ~(1u << bit);
}

static void v30SetFlagOp_(unsigned bit) {
	v30Wait_(4);
	PSW |= (u16) (1u << bit);
}

// instructions-group.cpp

// Group 1 (0x80-0x83). Not ares's: 0x82 acts as 0x80, a byte operation on a byte immediate, as NEC's
// encoding (1000 00sW, then imm8 or imm16) has it and the 8086 does. ares sign-extended its immediate to
// 16 bits, so its carry came out of a 16-bit sum.
static void v30Group1MemImm_(unsigned size, bool sign) {
	v30Wait_(1);
	v30ModRM_(false);
	u16 mem = v30GetMem_(size, 0);
	u16 imm = 0;
	if (sign) {
		imm = (u16) ((i8) v30FetchB_() & V30_MASK(size));
	} else if (size == V30_BYTE) {
		imm = v30FetchB_();
	} else {
		imm = v30FetchW_();
	}
	u16 result = v30Alu_(v30.modrmReg, size, mem, imm);
	if (v30.modrmReg != 7) {
		v30SetMem_(size, result);
	}
}

// Group 2 (0xc0, 0xc1, 0xd0-0xd3): count is the shift count, or -1 for an immediate after the operand.
static void v30Group2MemImm_(unsigned size, unsigned clocks, int count) {
	v30Wait_(clocks);
	v30ModRM_(false);
	u16 mem = v30GetMem_(size, 0);
	if (count < 0) {
		count = (u8) v30FetchB_();
	}
	unsigned y = (unsigned) count & 0xff;
	switch (v30.modrmReg) {
	case 0: v30SetMem_(size, v30ROL_(size, mem, y)); break;
	case 1: v30SetMem_(size, v30ROR_(size, mem, y)); break;
	case 2: v30SetMem_(size, v30RCL_(size, mem, y)); break;
	case 3: v30SetMem_(size, v30RCR_(size, mem, y)); break;
	case 4: v30SetMem_(size, v30SHL_(size, mem, y)); break;
	case 5: v30SetMem_(size, v30SHR_(size, mem, y)); break;
	case 6: v30SetMem_(size, 0); break; // undefined opcode
	case 7: v30SetMem_(size, v30SAR_(size, mem, y)); break;
	}
}

static void v30Group3MemImm_(unsigned size) {
	v30ModRM_(false);
	u16 mem = v30GetMem_(size, 0);
	unsigned wide = size * 2;
	switch (v30.modrmReg) {
	case 0: // TEST
		v30Wait_(1);
		v30AND_(size, mem, v30Fetch_(size));
		break;
	case 1: // undefined (acts as NOP)
		v30Wait_(1);
		break;
	case 2: // NOT
		v30Wait_(1);
		v30SetMem_(size, v30NOT_(size, mem));
		break;
	case 3: // NEG
		v30Wait_(1);
		v30SetMem_(size, v30NEG_(size, mem));
		break;
	case 4: // MUL
		v30Wait_(3);
		v30SetAcc_(wide, v30MULU_(size, (u16) v30GetAcc_(size), mem));
		break;
	case 5: // IMUL
		v30Wait_(3);
		v30SetAcc_(wide, v30MULI_(size, (i16) v30GetAcc_(size), (i16) mem));
		break;
	case 6: // DIV
		v30Wait_(size == V30_BYTE ? 15 : 23);
		v30SetAcc_(wide, v30DIVU_(size, v30GetAcc_(wide), mem));
		break;
	case 7: // IDIV
		v30Wait_(size == V30_BYTE ? 17 : 24);
		v30SetAcc_(wide, v30DIVI_(size, (i32) v30GetAcc_(wide), mem));
		break;
	}
}

static void v30Group4MemImm_(unsigned size) {
	v30ModRM_(false);
	switch (v30.modrmReg) {
	case 0: // INC
		v30Wait_(1);
		v30SetMem_(size, v30INC_(size, v30GetMem_(size, 0)));
		break;
	case 1: // DEC
		v30Wait_(1);
		v30SetMem_(size, v30DEC_(size, v30GetMem_(size, 0)));
		break;
	case 2: // CALL
		v30Wait_(3);
		v30Push_(PC);
		PC = v30GetMem_(V30_WORD, 0);
		v30Flush_();
		break;
	case 3: // CALLF
		v30Wait_(7);
		v30Push_(PS);
		v30Push_(PC);
		PC = v30GetMem_(V30_WORD, 0);
		PS = v30GetMem_(V30_WORD, 2);
		v30Flush_();
		break;
	case 4: // JMP (not ares's: 4 through a register, 5 through memory, as NEC's Appendix A has them)
		v30Wait_(3);
		PC = v30GetMem_(V30_WORD, 0);
		v30Flush_();
		break;
	case 5: // JMPF (not ares's: 10, as NEC's Appendix A has it, not 12)
		v30Wait_(7);
		PC = v30GetMem_(V30_WORD, 0);
		PS = v30GetMem_(V30_WORD, 2);
		v30Flush_();
		break;
	case 6: // PUSH
		v30Push_(v30GetMem_(V30_WORD, 0));
		break;
	case 7: // undefined opcode
		v30Wait_(1);
		break;
	}
}

// instructions-misc.cpp

// A prefix takes no clocks but where it is the last one before a string instruction that repeats: the
// repeat's 5 before its first step go there, whatever CW is, and none before an instruction that doesn't
// repeat. Not ares's, whose REP and REPNE took 4 always (NEC's Appendix A; FluBBa's WSTimingTest). The next
// opcode is at the front of the queue (v30FetchB_ waits for two bytes).
static void v30Prefix_(void) {
	v30.prefixCount++;
	v30.prefix = 1;
	v30.poll = 0;
	u8 const next = v30.pf[v30.pfHead];
	bool const string = (next >= 0x6c && next <= 0x6f) || (next >= 0xa4 && next <= 0xa7) || (next >= 0xaa && next <= 0xaf);
	if (v30.prefixRepeat && string) {
		v30Wait_(5);
	}
}

static void v30PrefixSegment_(void) {
	v30.prefixSegment = v30.opcode;
	v30Prefix_();
}

static void v30PrefixRepeat_(void) {
	v30.prefixRepeat = v30.opcode;
	v30Prefix_();
}

static void v30PrefixLock_(void) {
	v30.prefixLock = v30.opcode;
	v30Prefix_();
}

static void v30Halt_(void) {
	v30Wait_(9);
	v30.halt = 1;
}

// The ESC opcodes (0xd8-0xdf) skip a byte.
static void v30Undefined1_(void) {
	v30Wait_(1);
	v30FetchB_();
}

// When the I/O access falls within IN and OUT is not known (ares).
static void v30InImm_(unsigned size) {
	v30Wait_(5);
	u16 port = v30FetchB_();
	v30SetAcc_(size, v30In_(size, port));
	v30Wait_(1);
}

static void v30OutImm_(unsigned size) {
	v30Wait_(6);
	u16 port = v30FetchB_();
	v30Out_(size, port, (u16) v30GetAcc_(size));
}

static void v30InDW_(unsigned size) {
	v30Wait_(4);
	v30SetAcc_(size, v30In_(size, DW));
	v30Wait_(1);
}

static void v30OutDW_(unsigned size) {
	v30Wait_(5);
	v30Out_(size, DW, (u16) v30GetAcc_(size));
}

static void v30SetALCarry_(void) {
	v30Wait_(8);
	AL = FLAG(V30_CY) ? 0xff : 0x00;
}

static void v30Translate_(void) {
	v30Wait_(4);
	AL = (u8) v30Read_(V30_BYTE, v30Segment_(DS0), (u16) (BW + AL));
}

// Not ares's clocks: 13 in range, and 20 out of range before the interrupt (NEC's Appendix A, as for
// BRKV's 6 and 13); ares took 14 either way.
static void v30Bound_(void) {
	v30Wait_(11);
	v30ModRM_(false);
	i16 lo = (i16) v30GetMem_(V30_WORD, 0);
	i16 hi = (i16) v30GetMem_(V30_WORD, 2);
	i16 reg = (i16) v30GetReg_(V30_WORD);
	if (reg < lo || reg > hi) {
		v30Wait_(7);
		v30Interrupt_(5, V30_FROM_CPU);
	}
}

// instructions-move.cpp

static void v30MoveMemReg_(unsigned size) {
	v30ModRM_(false);
	if (v30.modrmMod == 3) {
		v30Wait_(1);
	}
	v30SetMem_(size, v30GetReg_(size));
}

static void v30MoveRegMem_(unsigned size) {
	v30ModRM_(false);
	if (v30.modrmMod == 3) {
		v30Wait_(1);
	}
	v30SetReg_(size, v30GetMem_(size, 0));
}

// Not ares's: to memory, 3 clocks (NEC's Appendix A), not 2.
static void v30MoveMemSeg_(void) {
	v30Wait_(1);
	v30ModRM_(false);
	if (v30.modrmMod != 3) {
		v30Wait_(1);
	}
	v30SetMem_(V30_WORD, v30GetSegment_());
}

// A move to SS holds interrupts off until after the next instruction.
static void v30MoveSegMem_(void) {
	v30Wait_(2);
	v30ModRM_(false);
	v30SetSegment_(v30GetMem_(V30_WORD, 0));
	if ((v30.modrmReg & 3) == 2) {
		v30.poll = 0;
	}
}

static void v30MoveAccMem_(unsigned size) {
	u16 segment = v30Segment_(DS0);
	u16 address = v30FetchW_();
	v30SetAcc_(size, v30Read_(size, segment, address));
}

static void v30MoveMemAcc_(unsigned size) {
	u16 segment = v30Segment_(DS0);
	u16 address = v30FetchW_();
	v30Write_(size, segment, address, (u16) v30GetAcc_(size));
}

static void v30MoveRegImmB_(u8* reg) {
	v30Wait_(1);
	*reg = (u8) v30FetchB_();
}

static void v30MoveRegImmW_(u16* reg) {
	v30Wait_(1);
	*reg = v30FetchW_();
}

static void v30MoveMemImm_(unsigned size) {
	v30ModRM_(false);
	v30SetMem_(size, v30Fetch_(size));
}

static void v30Exchange_(u16* x, u16* y) {
	v30Wait_(3);
	u16 z = *x;
	*x = *y;
	*y = z;
}

static void v30ExchangeMemReg_(unsigned size) {
	v30Wait_(3);
	v30ModRM_(false);
	u16 mem = v30GetMem_(size, 0);
	u16 reg = v30GetReg_(size);
	v30SetMem_(size, reg);
	v30SetReg_(size, mem);
}

static void v30LoadEffectiveAddress_(void) {
	v30Wait_(1);
	v30ModRM_(true);
	v30SetReg_(V30_WORD, v30.modrmAddress);
}

static void v30LoadSegmentMem_(u16* segment) {
	v30Wait_(4);
	v30ModRM_(true);
	v30SetReg_(V30_WORD, v30GetMem_(V30_WORD, 0));
	*segment = v30GetMem_(V30_WORD, 2);
}

// instructions-string.cpp: with a repeat prefix and CW not yet 0, each one does a step, then goes again
// from its opcode (PC back on it, the opcode back in the queue) with its prefixes kept, so an interrupt
// can come between steps. Not ares's: a repeated step takes 1 to 5 clocks more than the instruction does
// alone, and none is taken once CW is 0 (NEC's Appendix A: 5 + 6n for INM, OUTM, LDM and STM, 5 + 7n for
// MOVBK, 5 + 9n for CMPM and 5 + 10n for CMPBK, the 5 being the prefix's; FluBBa's WSTimingTest measures
// the same on the chip. NEC gives REPNE CMPBK 5 + 9n, where the chip takes 5 + 10n).

static inline u16 v30StringStep_(unsigned size) {
	return FLAG(V30_DIR) ? (u16) -(i32) size : (u16) size;
}

static inline bool v30RepeatOver_(void) {
	return v30.prefixRepeat && !CW;
}

// After a step: a repeated instruction's further clocks, and its next step, if there is one to come.
static void v30RepeatStep_(unsigned clocks, bool compares) {
	if (!v30.prefixRepeat) {
		return;
	}
	v30Wait_(clocks);
	if (!--CW || (compares && FLAG(V30_Z) != (v30.prefixRepeat == V30_REPZ))) {
		return;
	}
	v30.prefix = 1;
	PC--;
	v30Loop_();
}

static void v30InString_(unsigned size) {
	if (v30RepeatOver_()) {
		return;
	}
	v30Wait_(3);
	u16 data = v30In_(size, DW);
	v30Write_(size, DS1, IY, data);
	IY = (u16) (IY + v30StringStep_(size));
	v30RepeatStep_(1, false);
}

static void v30OutString_(unsigned size) {
	if (v30RepeatOver_()) {
		return;
	}
	v30Wait_(3);
	u16 data = (u16) v30Read_(size, v30Segment_(DS0), IX);
	v30Out_(size, DW, data);
	IX = (u16) (IX + v30StringStep_(size));
	v30RepeatStep_(1, false);
}

static void v30MoveString_(unsigned size) {
	if (v30RepeatOver_()) {
		return;
	}
	v30Wait_(3);
	u16 data = (u16) v30Read_(size, v30Segment_(DS0), IX);
	v30Write_(size, DS1, IY, data);
	IX = (u16) (IX + v30StringStep_(size));
	IY = (u16) (IY + v30StringStep_(size));
	v30RepeatStep_(2, false);
}

static void v30CompareString_(unsigned size) {
	if (v30RepeatOver_()) {
		return;
	}
	v30Wait_(4);
	u16 x = (u16) v30Read_(size, v30Segment_(DS0), IX);
	u16 y = (u16) v30Read_(size, DS1, IY);
	IX = (u16) (IX + v30StringStep_(size));
	IY = (u16) (IY + v30StringStep_(size));
	v30SUB_(size, x, y);
	v30RepeatStep_(4, true);
}

static void v30StoreString_(unsigned size) {
	if (v30RepeatOver_()) {
		return;
	}
	v30Wait_(2);
	v30Write_(size, DS1, IY, (u16) v30GetAcc_(size));
	IY = (u16) (IY + v30StringStep_(size));
	v30RepeatStep_(3, false);
}

static void v30LoadString_(unsigned size) {
	if (v30RepeatOver_()) {
		return;
	}
	v30Wait_(2);
	v30SetAcc_(size, v30Read_(size, v30Segment_(DS0), IX));
	IX = (u16) (IX + v30StringStep_(size));
	v30RepeatStep_(3, false);
}

static void v30ScanString_(unsigned size) {
	if (v30RepeatOver_()) {
		return;
	}
	v30Wait_(3);
	u16 x = (u16) v30GetAcc_(size);
	u16 y = (u16) v30Read_(size, DS1, IY);
	IY = (u16) (IY + v30StringStep_(size));
	v30SUB_(size, x, y);
	v30RepeatStep_(5, true);
}

// v30mz.cpp: power on. The general registers are undefined at power-on; ares makes them 0.

static __attribute__((unused)) void v30Power(void) {
	v30.halt = 0;
	v30.poll = 1;
	v30.prefix = 0;
	v30.interrupt = 0;
	v30.brk = 0;
	v30.nmi = 0;
	v30.mulCarry = 0;

	v30.opcode = 0;
	v30PrefixFlush_();
	v30.modrmMod = 0;
	v30.modrmReg = 0;
	v30.modrmMem = 0;
	v30.modrmSegment = 0;
	v30.modrmAddress = 0;
	v30.modrmUseAddress = 0;

	for (unsigned n = 0; n < 8; ++n) {
		v30.r[n] = 0x0000;
	}
	DS1 = 0x0000;
	PS = 0xffff;
	SS = 0x0000;
	DS0 = 0x0000;
	PC = 0x0000;
	PSW = 0x8000;
	for (unsigned n = 0; n < 16; ++n) {
		v30.pf[n] = 0;
	}
	v30Flush_();
}

// After a save state is put back: every field that indexes or counts brought into range, and the
// one-bit ones made 0 or 1. A state the core saved is left as it was.
static __attribute__((cold, unused)) void v30Loaded(void) {
	u8* const flags[] = { &v30.halt, &v30.poll, &v30.prefix, &v30.interrupt, &v30.brk, &v30.nmi,
		&v30.modrmUseAddress };
	for (size_t n = 0; n < sizeof(flags) / sizeof(flags[0]); ++n) {
		*flags[n] = *flags[n] != 0;
	}
	v30.mulCarry &= V30_CARRY8 | V30_CARRY16;
	v30.modrmMod &= 3;
	v30.modrmReg &= 7;
	v30.modrmMem &= 7;
	v30.pfHead &= 15;
	if (v30.pfSize > 16) {
		v30.pfSize = 16;
	}
}

// instruction.cpp: one instruction (a prefix is one), then an NMI or a trap if one is due. While halted,
// one clock.

static __attribute__((unused)) void v30Instruction(void) {
	v30.brk = (u8) FLAG(V30_BRK);
	v30.interrupt = (u8) FLAG(V30_IE);
	v30.poll = 1;
	v30.prefix = 0;
	if (v30.halt) {
		v30Wait_(1);
		return;
	}

	switch (v30.opcode = (u8) v30FetchB_()) {
	case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: case 0x05:
	case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d:
	case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15:
	case 0x18: case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d:
	case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25:
	case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d:
	case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35:
	case 0x38: case 0x39: case 0x3a: case 0x3b: case 0x3c: case 0x3d: {
		unsigned op = v30.opcode >> 3;
		unsigned size = v30.opcode & 1 ? V30_WORD : V30_BYTE;
		switch (v30.opcode & 7) {
		case 0: case 1: v30AluMemReg_(op, size); break;
		case 2: case 3: v30AluRegMem_(op, size); break;
		default: v30AluAccImm_(op, size); break;
		}
		break;
	}
	case 0x06: v30PushSeg_(&DS1); break;
	case 0x07: v30PopSeg_(&DS1); break;
	case 0x0e: v30PushSeg_(&PS); break;
	case 0x0f: v30Wait_(1); break; // undefined
	case 0x16: v30PushSeg_(&SS); break;
	case 0x17: v30PopSeg_(&SS); break;
	case 0x1e: v30PushSeg_(&DS0); break;
	case 0x1f: v30PopSeg_(&DS0); break;
	case 0x26: case 0x2e: case 0x36: case 0x3e: v30PrefixSegment_(); break;
	case 0x27: v30DecimalAdjust_(0); break; // DAA
	case 0x2f: v30DecimalAdjust_(1); break; // DAS
	case 0x37: v30AsciiAdjust_(0); break;   // AAA
	case 0x3f: v30AsciiAdjust_(1); break;   // AAS
	case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
		v30IncReg_(v30RegW_(v30.opcode));
		break;
	case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f:
		v30DecReg_(v30RegW_(v30.opcode));
		break;
	case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
		v30PushReg_(v30RegW_(v30.opcode));
		break;
	case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e: case 0x5f:
		v30PopReg_(v30RegW_(v30.opcode));
		break;
	case 0x60: v30PushAll_(); break;
	case 0x61: v30PopAll_(); break;
	case 0x62: v30Bound_(); break;
	case 0x63: case 0x64: case 0x65: case 0x66: case 0x67: v30Wait_(1); break; // undefined
	case 0x68: v30PushImm_(V30_WORD); break;
	case 0x69: v30MultiplySignedRegMemImm_(V30_WORD); break;
	case 0x6a: v30PushImm_(V30_BYTE); break;
	case 0x6b: v30MultiplySignedRegMemImm_(V30_BYTE); break;
	case 0x6c: v30InString_(V30_BYTE); break;
	case 0x6d: v30InString_(V30_WORD); break;
	case 0x6e: v30OutString_(V30_BYTE); break;
	case 0x6f: v30OutString_(V30_WORD); break;
	case 0x70: v30JumpIf_(FLAG(V30_V) == 1); break;
	case 0x71: v30JumpIf_(FLAG(V30_V) == 0); break;
	case 0x72: v30JumpIf_(FLAG(V30_CY) == 1); break;
	case 0x73: v30JumpIf_(FLAG(V30_CY) == 0); break;
	case 0x74: v30JumpIf_(FLAG(V30_Z) == 1); break;
	case 0x75: v30JumpIf_(FLAG(V30_Z) == 0); break;
	case 0x76: v30JumpIf_(FLAG(V30_Z) == 1 || FLAG(V30_CY) == 1); break;
	case 0x77: v30JumpIf_(FLAG(V30_Z) == 0 && FLAG(V30_CY) == 0); break;
	case 0x78: v30JumpIf_(FLAG(V30_S) == 1); break;
	case 0x79: v30JumpIf_(FLAG(V30_S) == 0); break;
	case 0x7a: v30JumpIf_(FLAG(V30_P) == 1); break;
	case 0x7b: v30JumpIf_(FLAG(V30_P) == 0); break;
	case 0x7c: v30JumpIf_(FLAG(V30_S) != FLAG(V30_V)); break;
	case 0x7d: v30JumpIf_(FLAG(V30_S) == FLAG(V30_V)); break;
	case 0x7e: v30JumpIf_(FLAG(V30_S) != FLAG(V30_V) || FLAG(V30_Z) == 1); break;
	case 0x7f: v30JumpIf_(FLAG(V30_S) == FLAG(V30_V) && FLAG(V30_Z) == 0); break;
	case 0x80: v30Group1MemImm_(V30_BYTE, 0); break;
	case 0x81: v30Group1MemImm_(V30_WORD, 0); break;
	case 0x82: v30Group1MemImm_(V30_BYTE, 1); break;
	case 0x83: v30Group1MemImm_(V30_WORD, 1); break;
	case 0x84: v30TestMemReg_(V30_BYTE); break;
	case 0x85: v30TestMemReg_(V30_WORD); break;
	case 0x86: v30ExchangeMemReg_(V30_BYTE); break;
	case 0x87: v30ExchangeMemReg_(V30_WORD); break;
	case 0x88: v30MoveMemReg_(V30_BYTE); break;
	case 0x89: v30MoveMemReg_(V30_WORD); break;
	case 0x8a: v30MoveRegMem_(V30_BYTE); break;
	case 0x8b: v30MoveRegMem_(V30_WORD); break;
	case 0x8c: v30MoveMemSeg_(); break;
	case 0x8d: v30LoadEffectiveAddress_(); break;
	case 0x8e: v30MoveSegMem_(); break;
	case 0x8f: v30PopMem_(); break;
	case 0x90: v30Wait_(1); break; // NOP
	case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
		v30Exchange_(&AW, v30RegW_(v30.opcode));
		break;
	case 0x98: v30SignExtendByte_(); break;
	case 0x99: v30SignExtendWord_(); break;
	case 0x9a: v30CallFar_(); break;
	case 0x9b: v30Wait_(10); break; // WAIT
	case 0x9c: v30PushFlags_(); break;
	case 0x9d: v30PopFlags_(); break;
	case 0x9e: v30StoreFlagsAcc_(); break;
	case 0x9f: v30LoadAccFlags_(); break;
	case 0xa0: v30MoveAccMem_(V30_BYTE); break;
	case 0xa1: v30MoveAccMem_(V30_WORD); break;
	case 0xa2: v30MoveMemAcc_(V30_BYTE); break;
	case 0xa3: v30MoveMemAcc_(V30_WORD); break;
	case 0xa4: v30MoveString_(V30_BYTE); break;
	case 0xa5: v30MoveString_(V30_WORD); break;
	case 0xa6: v30CompareString_(V30_BYTE); break;
	case 0xa7: v30CompareString_(V30_WORD); break;
	case 0xa8: v30TestAcc_(V30_BYTE); break;
	case 0xa9: v30TestAcc_(V30_WORD); break;
	case 0xaa: v30StoreString_(V30_BYTE); break;
	case 0xab: v30StoreString_(V30_WORD); break;
	case 0xac: v30LoadString_(V30_BYTE); break;
	case 0xad: v30LoadString_(V30_WORD); break;
	case 0xae: v30ScanString_(V30_BYTE); break;
	case 0xaf: v30ScanString_(V30_WORD); break;
	case 0xb0: case 0xb1: case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb6: case 0xb7:
		v30MoveRegImmB_(v30RegB_(v30.opcode));
		break;
	case 0xb8: case 0xb9: case 0xba: case 0xbb: case 0xbc: case 0xbd: case 0xbe: case 0xbf:
		v30MoveRegImmW_(v30RegW_(v30.opcode));
		break;
	case 0xc0: v30Group2MemImm_(V30_BYTE, 3, -1); break;
	case 0xc1: v30Group2MemImm_(V30_WORD, 3, -1); break;
	case 0xc2: v30ReturnImm_(); break;
	case 0xc3: v30Return_(); break;
	case 0xc4: v30LoadSegmentMem_(&DS1); break;
	case 0xc5: v30LoadSegmentMem_(&DS0); break;
	case 0xc6: v30MoveMemImm_(V30_BYTE); break;
	case 0xc7: v30MoveMemImm_(V30_WORD); break;
	case 0xc8: v30Enter_(); break;
	case 0xc9: v30Leave_(); break;
	case 0xca: v30ReturnFarImm_(); break;
	case 0xcb: v30ReturnFar_(); break;
	case 0xcc: v30Int3_(); break;
	case 0xcd: v30IntImm_(); break;
	case 0xce: v30Into_(); break;
	case 0xcf: v30ReturnInt_(); break;
	case 0xd0: v30Group2MemImm_(V30_BYTE, 1, 1); break;
	case 0xd1: v30Group2MemImm_(V30_WORD, 1, 1); break;
	case 0xd2: v30Group2MemImm_(V30_BYTE, 3, CL); break;
	case 0xd3: v30Group2MemImm_(V30_WORD, 3, CL); break;
	case 0xd4: v30AdjustAfterMultiply_(); break; // AAM
	case 0xd5: v30AdjustAfterDivide_(); break;   // AAD
	case 0xd6: v30SetALCarry_(); break;          // SALC
	case 0xd7: v30Translate_(); break;           // XLAT
	case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf:
		v30Undefined1_();
		break;
	case 0xe0: v30LoopWhile_(0); break; // LOOPNZ
	case 0xe1: v30LoopWhile_(1); break; // LOOPZ
	case 0xe2: v30Loop_Op_(); break;
	case 0xe3: v30JumpIf_(CW == 0); break;
	case 0xe4: v30InImm_(V30_BYTE); break;
	case 0xe5: v30InImm_(V30_WORD); break;
	case 0xe6: v30OutImm_(V30_BYTE); break;
	case 0xe7: v30OutImm_(V30_WORD); break;
	case 0xe8: v30CallNear_(); break;
	case 0xe9: v30JumpNear_(); break;
	case 0xea: v30JumpFar_(); break;
	case 0xeb: v30JumpShort_(); break;
	case 0xec: v30InDW_(V30_BYTE); break;
	case 0xed: v30InDW_(V30_WORD); break;
	case 0xee: v30OutDW_(V30_BYTE); break;
	case 0xef: v30OutDW_(V30_WORD); break;
	case 0xf0: v30PrefixLock_(); break;
	case 0xf1: break; // nothing, as ares has it
	case 0xf2: case 0xf3: v30PrefixRepeat_(); break;
	case 0xf4: v30Halt_(); break;
	case 0xf5: v30ComplementCarry_(); break;
	case 0xf6: v30Group3MemImm_(V30_BYTE); break;
	case 0xf7: v30Group3MemImm_(V30_WORD); break;
	case 0xf8: v30ClearFlag_(V30_CY); break;
	case 0xf9: v30SetFlagOp_(V30_CY); break;
	case 0xfa: v30ClearFlag_(V30_IE); break;
	case 0xfb: v30SetFlagOp_(V30_IE); break;
	case 0xfc: v30ClearFlag_(V30_DIR); break;
	case 0xfd: v30SetFlagOp_(V30_DIR); break;
	case 0xfe: v30Group4MemImm_(V30_BYTE); break;
	case 0xff: v30Group4MemImm_(V30_WORD); break;
	}

	if (!v30.prefix) {
		v30PrefixFlush_();
	}
	if (v30.poll && v30.nmi) {
		v30Interrupt_(2, V30_FROM_NMI);
	}
	if (v30.poll && v30.brk) {
		v30Interrupt_(1, V30_FROM_STEP);
	}
}

#undef AW
#undef CW
#undef DW
#undef BW
#undef SP
#undef BP
#undef IX
#undef IY
#undef AL
#undef AH
#undef CL
#undef DS1
#undef PS
#undef SS
#undef DS0
#undef PC
#undef PFP
#undef PFW
#undef PSW
#undef FLAG
#undef V30_BITS
#undef V30_MASK
#undef V30_SIGN
