/* Copyright (c) Juergen Buchmueller
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 * After MAME 0.289's devices/cpu/upd7810 (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// The instructions and the on-chip parts of NEC's uPD7810, 7811, 78C10 and 78C11, for the machine that includes this after
// upd7810.h. Before it, the includer defines:
//   upd                              its struct Upd7810 (an lvalue)
//   UPD_READ(a), UPD_WRITE(a, data)  a byte of memory, 16-bit addresses: all but the 256 bytes of RAM on the chip, so the ROM on
//                                    the chip too
// and may define:
//   UPD_FETCH(a)                     a byte of the program; UPD_READ without it
//   UPD_PORT_IN(n)                   a port's pins (UPD_PA to UPD_PF)
//   UPD_PORT_OUT(n, data)            what a port's pins show, inputs as 1
//   UPD_ANALOG(n)                    an analog input, 0 to 255
//   UPD_RXD()                        the serial input's level
// and gets updPower(), updRun(until) (to a time in states, or a bit further), updFrame(states) (which takes states away from its
// time), updNmi(line), updInt1(line), updInt2(line) (asserted or not) and updLoaded(), for after a state is put back.
//
// The timing is MAME's, a state for each three clocks. TI and CI, the timers' pins, aren't wired in any machine yet; neither is
// SCK. Not as in MAME:
// - HC is the carry out of bit 3 also where a carry comes in and bits 0 to 3 of the operand are all 1;
// - ADCX sets CY as the other forms of ADC do when a carry comes in and the operand is FF;
// - after SOFTI, as after an interrupt, SK, L0 and L1 are clear;
// - STOP stops the timers too, and ends with NMI alone;
// - a conversion starts at the write to ANM, where MAME's starts after the instruction that follows.

#ifndef UPD_FETCH
#define UPD_FETCH(a) UPD_READ(a)
#endif
#ifndef UPD_PORT_IN
#define UPD_PORT_IN(n) 0xFF
#endif
#ifndef UPD_PORT_OUT
#define UPD_PORT_OUT(n, data) ((void) (data))
#endif
#ifndef UPD_ANALOG
#define UPD_ANALOG(n) 0
#endif
#ifndef UPD_RXD
#define UPD_RXD() 1
#endif

enum {  // upd.asked
	UPD_NMI = 1, UPD_T0 = 2, UPD_T1 = 4, UPD_INT1 = 8, UPD_INT2 = 0x10, UPD_E0 = 0x20, UPD_E1 = 0x40, UPD_EIN = 0x80,
	UPD_AD = 0x100, UPD_SR = 0x200, UPD_ST = 0x400, UPD_ER = 0x800, UPD_OV = 0x1000
};
enum {  // the special registers, as MOV numbers them
	UPD_SMKH = 6, UPD_SMKL, UPD_SANM, UPD_SSMH, UPD_SSML, UPD_SEOM, UPD_SETMM, UPD_STMM,
	UPD_SMM = 0x10, UPD_SMCC, UPD_SMA, UPD_SMB, UPD_SMC, UPD_SMF = 0x17, UPD_STXB, UPD_SRXB, UPD_STM0, UPD_STM1,
	UPD_SCR = 0x20, UPD_SZCM = 0x28
};
enum {  // what an instruction does with two operands, as bits 3 to 6 of most opcodes give it
	UPD_AND = 1, UPD_XOR, UPD_OR, UPD_ADDNC, UPD_GT, UPD_SUBNB, UPD_LT, UPD_ADD, UPD_ON, UPD_ADC, UPD_OFF, UPD_SUB, UPD_NE,
	UPD_SBB, UPD_EQ
};
#define UPD_KEEPS(kind) ((kind) >= UPD_GT && (kind) & 1)  // it only compares

#define UPD_BC updPair(UPD_B)
#define UPD_DE updPair(UPD_D)
#define UPD_HL updPair(UPD_H)

static inline uint16_t updPair(unsigned n) {
	return (uint16_t) (upd.r[n] << 8 | upd.r[n + 1]);
}

static inline void updPairSet(unsigned n, unsigned value) {
	upd.r[n] = (uint8_t) (value >> 8);
	upd.r[n + 1] = (uint8_t) value;
}

static inline uint8_t updRead(uint16_t a) {
	return a >= 0xFF00 && upd.mm & 8 ? upd.ram[a & 0xFF] : UPD_READ(a);
}

static inline void updWrite(uint16_t a, uint8_t data) {
	if (a >= 0xFF00 && upd.mm & 8) {
		upd.ram[a & 0xFF] = data;
	} else {
		UPD_WRITE(a, data);
	}
}

static inline uint8_t updFetch(void) {
	uint16_t const a = upd.pc++;
	return a >= 0xFF00 && upd.mm & 8 ? upd.ram[a & 0xFF] : UPD_FETCH(a);
}

static inline uint16_t updFetchWord(void) {
	unsigned const low = updFetch();
	return (uint16_t) (low | updFetch() << 8);
}

static inline uint16_t updReadWord(uint16_t a) {
	unsigned const low = updRead(a);
	return (uint16_t) (low | updRead((uint16_t) (a + 1)) << 8);
}

static inline void updWriteWord(uint16_t a, unsigned data) {
	updWrite(a, (uint8_t) data);
	updWrite((uint16_t) (a + 1), (uint8_t) (data >> 8));
}

static inline void updPush(uint8_t data) {
	updWrite(--upd.sp, data);
}

static inline uint8_t updPop(void) {
	return updRead(upd.sp++);
}

static void updCall(uint16_t to) {
	updPush((uint8_t) (upd.pc >> 8));
	updPush((uint8_t) upd.pc);
	upd.pc = to;
}

static void updReturn(void) {
	unsigned const low = updPop();
	upd.pc = (uint16_t) (low | updPop() << 8);
}

// The ports

static uint8_t updPortC(uint8_t data) {  // with the pins that serve something else
	uint8_t const pins = (uint8_t) (upd.txd | upd.rxd << 1 | upd.sck << 2 | (upd.int2 ? 0 : 8) | upd.to << 4 | upd.ci << 5 | upd.co[0] << 6 |
	    upd.co[1] << 7);
	return (data & ~upd.mcc) | (pins & upd.mcc);
}

static uint8_t updPortRead(unsigned n) {
	unsigned const mm = upd.mm;
	switch (n) {
	case UPD_PD:
		return mm & 6 ? 0xFF : mm & 1 ? upd.out[UPD_PD] : UPD_PORT_IN(UPD_PD);
	case UPD_PF:
		if ((mm & 6) == 6) {
			return 0xFF;
		}
		break;
	}
	uint8_t const in = upd.mode[n];
	uint8_t const data = (uint8_t) ((in ? UPD_PORT_IN(n) & in : 0) | (upd.out[n] & ~in));
	return n == UPD_PC ? updPortC(data) : n == UPD_PF ? data | (mm & 4 ? 0x3F : mm & 2 ? 0x0F : 0) : data;
}

static void updPortShow(unsigned n) {
	unsigned const mm = upd.mm;
	uint8_t data = upd.out[n] | upd.mode[n];
	switch (n) {
	case UPD_PC:
		data = updPortC(data);
		break;
	case UPD_PD:
		if (mm & 6) {
			return;
		}
		data = mm & 1 ? upd.out[n] : 0xFF;
		break;
	case UPD_PF:
		data |= (mm & 6) == 6 ? 0xFF : mm & 4 ? 0x3F : mm & 2 ? 0x0F : 0;
		break;
	}
	UPD_PORT_OUT(n, data);
}

// The serial channel

static unsigned updParity(unsigned data) {
	return (unsigned) __builtin_popcount(data) & 1;
}

static void updSerialOut(void) {
	if (upd.txCount) {
		upd.txd = upd.txShift & 1;
		if (upd.mcc & 1) {
			updPortShow(UPD_PC);
		}
		upd.txShift >>= 1;
		if (!--upd.txCount) {
			upd.asked |= UPD_ST;
		}
	} else if (upd.smh & 4 && upd.sending) {
		upd.sending = 0;
		if (upd.sml & 3) {  // a start bit, seven or eight of data, perhaps their parity, and one or two to stop
			unsigned const length = upd.sml & 4 ? 8 : 7, parity = upd.sml >> 4 & 1, stops = upd.sml & 0x80 ? 2 : 1;
			unsigned const data = upd.txb & ((1u << length) - 1);
			upd.txShift = (uint16_t) (data << 1 | (parity ? (updParity(data) ^ (upd.sml >> 5 & 1)) << (length + 1) : 0) |
			    ((1u << stops) - 1) << (length + 1 + parity));
			upd.txCount = (uint8_t) (1 + length + parity + stops);
		} else {
			upd.txShift = upd.txb;
			upd.txCount = 8;
		}
	}
}

static void updSerialIn(void) {
	unsigned const length = upd.sml & 4 ? 8 : 7, parity = upd.sml >> 4 & 1, stops = upd.sml & 0x80 ? 2 : 1;
	if (upd.rxCount) {
		upd.rxd = UPD_RXD() & 1;
		upd.rxShift = (uint16_t) (upd.rxShift >> 1 | upd.rxd << 15);
		if (--upd.rxCount) {
			return;
		}
		upd.smh &= 0xBF;
		upd.asked |= UPD_SR;
		if (upd.sml & 3) {
			unsigned const all = 1 + length + parity + stops, frame = upd.rxShift >> (16 - all), stop = ((1u << stops) - 1) << (all - stops);
			upd.rxb = (uint8_t) (frame >> 1 & ((1u << length) - 1));
			if ((frame & (stop | 1)) != stop || (parity && (updParity(upd.rxb) ^ (upd.sml >> 5 & 1)) != (frame >> (length + 1) & 1))) {
				upd.asked |= UPD_ER;
			}
		} else {
			upd.rxb = (uint8_t) (upd.rxShift >> 8);
		}
		upd.rxShift = 0xFFFF;
	} else if (upd.smh & 8) {
		if (upd.sml & 3) {
			upd.rxd = UPD_RXD() & 1;
			upd.rxShift = (uint16_t) (upd.rxShift >> 1 | upd.rxd << 15);
			if ((upd.rxShift & 0xC000) == 0x4000) {
				upd.rxCount = (uint8_t) (length + parity + stops);
			}
		} else if (upd.smh & 0x40) {
			upd.rxCount = 8;
		}
	}
}

static void updSerial(int32_t states) {
	static uint8_t const half[4] = {1, 64, 4, 1}, scale[4] = {1, 1, 16, 64};
	int32_t const each = half[upd.smh & 3] * scale[upd.sml & 3];
	upd.over[3] += states;
	while (upd.over[3] >= each) {
		upd.over[3] -= each;
		upd.edge ^= 1;
		if (upd.edge) {
			updSerialOut();
		} else {
			updSerialIn();
		}
	}
}

// The timers

static void updTo(void) {
	upd.to ^= 1;
	if (!(upd.smh & 3)) {
		updSerial(1);
	}
	if (upd.mcc & 0x10) {
		updPortShow(UPD_PC);
	}
}

static void updCo(unsigned n) {
	upd.co[n] = upd.lv[n];
	upd.lv[n] ^= upd.eom >> (n ? 5 : 1) & 1;
	if (upd.mcc & (n ? 0x80 : 0x40)) {
		updPortShow(UPD_PC);
	}
}

static void updEom(void) {
	for (unsigned n = 0; n < 2; n++) {
		unsigned const what = upd.eom >> n * 4;
		if ((what & 0xC) == 4 || (what & 0xC) == 8) {
			upd.lv[n] = what >> 3 & 1;
			upd.eom &= (uint8_t) ~(0xC << n * 4);
		}
		if (what & 1) {
			updCo(n);
			upd.eom &= (uint8_t) ~(1 << n * 4);
		}
	}
}

static void updCount(unsigned n) {
	if (++upd.count[n] == upd.tm[n]) {
		upd.count[n] = 0;
		upd.asked |= n ? UPD_T1 : UPD_T0;
		if ((upd.tmm & 3) == n) {
			updTo();
		}
		if (!n && (upd.tmm & 0xE0) == 0x60) {
			updCount(1);
		}
	}
}

static void updTimer(unsigned n, unsigned how, int32_t states) {  // how: its clock, 0 and 1 the chip's own, and bit 2 to hold it at 0
	if (how & 4) {
		upd.count[n] = 0;
	} else if (how < 2) {
		int32_t const each = how ? 128 : 4;
		upd.over[n] += states;
		while (upd.over[n] >= each) {
			upd.over[n] -= each;
			updCount(n);
		}
	}
}

static void updBigTimer(int32_t states) {
	unsigned const m = upd.etmm;
	if (!(m & 0xC)) {
		upd.ecnt = 0;
		return;
	}
	if (m & 2 || (m & 1 && !upd.ci)) {
		return;
	}
	upd.over[2] += states;
	while (upd.over[2] >= 4) {
		upd.over[2] -= 4;
		upd.ecnt++;
		bool const first = upd.ecnt == upd.etm[0], second = upd.ecnt == upd.etm[1];
		upd.asked |= (first ? UPD_E0 : 0) | (second ? UPD_E1 : 0);
		if ((first && (m & 0x30) != 0x10) || (second && (m & 0x30) == 0x30)) {
			updCo(0);
		}
		if ((second && (m & 0xC0) != 0x40) || (first && (m & 0xC0) == 0xC0)) {
			updCo(1);
		}
		if ((m & 0xC) == 4 && !upd.ecnt) {
			upd.asked |= UPD_OV;
		} else if ((m & 0xC) == 0xC && second) {
			upd.ecnt = 0;
		}
	}
}

static void updAnalog(int32_t states) {
	upd.analogClock += states;
	if (!upd.sampled) {  // one input for all four results, or four in turn
		upd.sample = UPD_ANALOG(upd.anm & 1 ? upd.anm >> 1 & 7 : upd.analogIn | (upd.anm >> 1 & 4));
		upd.sampled = 1;
	}
	if (upd.analogClock > upd.analogTime) {
		upd.analogClock -= upd.analogTime;
		upd.cr[upd.analogOut] = upd.sample;
		upd.analogIn = (upd.analogIn + 1) & 3;
		upd.analogOut = (upd.analogOut + 1) & 3;
		if (!upd.analogOut) {
			upd.asked |= UPD_AD;
		}
		upd.sampled = 0;
	}
}

static void updStates(int32_t states) {
	upd.clock += states;
	updTimer(0, upd.tmm >> 2 & 7, states);
	updTimer(1, upd.tmm >> 5, states);
	if ((upd.tmm & 3) == 2) {
		for (int32_t i = 0; i < states; i++) {
			updTo();
		}
	}
	updBigTimer(states);
	if ((upd.smh & 3) == 1 || (upd.smh & 3) == 2) {
		updSerial(states);
	}
	updAnalog(states);
}

// The interrupts

static void updInterrupts(void) {
	unsigned const asked = upd.asked & (0x7FF & ~((upd.mkl | upd.mkh << 8) & 0x7FE));
	if (!asked) {
		return;
	}
	unsigned const n = (unsigned) __builtin_ctz(asked);
	if (upd.halted == 2 && n) {
		return;
	}
	upd.halted = 0;
	if (n && !upd.ie) {
		return;
	}
	unsigned const other = n ? 1u << (((n - 1) ^ 1) + 1) : 0;  // of the two that share a vector: with both allowed, the program finds which
	if (!n || (upd.mkl | upd.mkh << 8) & other) {
		upd.asked &= (uint16_t) ~(1u << n);
	}
	updPush(upd.psw);
	updCall((uint16_t) (n ? 8 + ((n - 1) >> 1) * 8 : 4));
	upd.ie = upd.ieNext = 0;
	upd.psw &= (uint8_t) ~(UPD_SK | UPD_L0 | UPD_L1);
}

// The special registers

static uint8_t updSpecial(unsigned n) {
	switch (n) {
	case 0: case 1: case 2: case 3:
		return updPortRead(n);
	case 5:
		return updPortRead(UPD_PF);
	case UPD_SMKH:
		return upd.mkh;
	case UPD_SMKL:
		return upd.mkl;
	case UPD_SANM:
		return upd.anm;
	case UPD_SSMH:
		return upd.smh;
	case UPD_SEOM:
		return upd.eom & 0x22;
	case UPD_STMM:
		return upd.tmm;
	case UPD_SRXB:
		return upd.rxb;
	case UPD_SCR: case UPD_SCR + 1: case UPD_SCR + 2: case UPD_SCR + 3:
		return upd.cr[n & 3];
	}
	return 0xFF;
}

static void updModeSet(unsigned port, uint8_t data) {
	if (upd.mode[port] != data) {
		upd.mode[port] = data;
		updPortShow(port);
	}
}

static void updSpecialSet(unsigned n, uint8_t data) {
	switch (n) {
	case 0: case 1: case 2: case 3: case 5:
		n = n == 5 ? UPD_PF : n;
		upd.out[n] = data;
		updPortShow(n);
		break;
	case UPD_SMKH:
		upd.mkh = data;
		break;
	case UPD_SMKL:
		upd.mkl = data;
		break;
	case UPD_SANM:
		if (upd.anm != data) {  // the converter starts over
			upd.anm = data;
			upd.analogTime = data & 0x10 ? 144 : 192;
			upd.analogClock = 0;
			upd.analogOut = upd.sampled = upd.analogIn = 0;
		}
		break;
	case UPD_SSMH:
		if (data & ~upd.smh & 4) {
			upd.asked |= UPD_ST;
		}
		upd.smh = data;
		break;
	case UPD_SSML:
		upd.sml = data;
		break;
	case UPD_SEOM:
		upd.eom = data;
		updEom();
		break;
	case UPD_SETMM:
		upd.etmm = data;
		break;
	case UPD_STMM:
		upd.tmm = data;
		break;
	case UPD_SMM:
		upd.mm = data;
		break;
	case UPD_SMCC:
		if (upd.mcc != data) {
			upd.mcc = data;
			updPortShow(UPD_PC);
		}
		break;
	case UPD_SMA: case UPD_SMB: case UPD_SMC:
		updModeSet(n - UPD_SMA, data);
		break;
	case UPD_SMF:
		updModeSet(UPD_PF, data);
		break;
	case UPD_STXB:
		upd.txb = data;
		upd.sending = 1;
		break;
	case UPD_STM0: case UPD_STM1:
		upd.tm[n - UPD_STM0] = data;
		break;
	case UPD_SZCM:
		upd.zcm = data;
		break;
	}
}

// The arithmetic

static inline void updFlag(uint8_t flag, bool on) {
	upd.psw = (uint8_t) ((upd.psw & ~flag) | (on ? flag : 0));
}

static inline void updSkip(bool when) {
	upd.psw |= when ? UPD_SK : 0;
}

static unsigned updSum(unsigned a, unsigned b, unsigned carry, unsigned mask) {
	unsigned const sum = a + b + carry;
	updFlag(UPD_Z, !(sum & mask));
	updFlag(UPD_CY, sum > mask);
	updFlag(UPD_HC, (a & 15) + (b & 15) + carry > 15);
	return sum & mask;
}

static unsigned updDifference(unsigned a, unsigned b, unsigned borrow, unsigned mask) {
	unsigned const rest = a - b - borrow;
	updFlag(UPD_Z, !(rest & mask));
	updFlag(UPD_CY, a < b + borrow);
	updFlag(UPD_HC, (a & 15) < (b & 15) + borrow);
	return rest & mask;
}

// What kind makes of a and b, a itself for those that only compare; mask: 8 or 16 bits
static unsigned updAlu(unsigned kind, unsigned a, unsigned b, unsigned mask) {
	unsigned to = a;
	switch (kind) {
	case UPD_AND:
		to = a & b;
		updFlag(UPD_Z, !to);
		break;
	case UPD_XOR:
		to = a ^ b;
		updFlag(UPD_Z, !to);
		break;
	case UPD_OR:
		to = a | b;
		updFlag(UPD_Z, !to);
		break;
	case UPD_ADDNC:
		to = updSum(a, b, 0, mask);
		updSkip(!(upd.psw & UPD_CY));
		break;
	case UPD_GT:
		updDifference(a, b, 1, mask);
		updFlag(UPD_Z, a == b + 1);
		updSkip(!(upd.psw & UPD_CY));
		break;
	case UPD_SUBNB:
		to = updDifference(a, b, 0, mask);
		updSkip(!(upd.psw & UPD_CY));
		break;
	case UPD_LT:
		updDifference(a, b, 0, mask);
		updSkip(upd.psw & UPD_CY);
		break;
	case UPD_ADD:
		to = updSum(a, b, 0, mask);
		break;
	case UPD_ON:
		updFlag(UPD_Z, !(a & b));
		updSkip(a & b);
		break;
	case UPD_ADC:
		to = updSum(a, b, upd.psw & UPD_CY, mask);
		break;
	case UPD_OFF:
		updFlag(UPD_Z, !(a & b));
		updSkip(!(a & b));
		break;
	case UPD_SUB:
		to = updDifference(a, b, 0, mask);
		break;
	case UPD_NE:
		updDifference(a, b, 0, mask);
		updSkip(a != b);
		break;
	case UPD_SBB:
		to = updDifference(a, b, upd.psw & UPD_CY, mask);
		break;
	case UPD_EQ:
		updDifference(a, b, 0, mask);
		updSkip(a == b);
		break;
	}
	return to;
}

static uint8_t updStep(uint8_t value, int by) {  // INR and DCR: CY stays, and a wrap skips
	uint8_t const carry = upd.psw & UPD_CY;
	value = (uint8_t) (by > 0 ? updSum(value, 1, 0, 0xFF) : updDifference(value, 1, 0, 0xFF));
	updSkip(upd.psw & UPD_CY);
	updFlag(UPD_CY, carry);
	return value;
}

static void updDecimal(void) {
	uint8_t const a = upd.r[UPD_A], low = a & 15, high = a >> 4, carry = upd.psw & UPD_CY;
	uint8_t by = 0;
	if (!(upd.psw & UPD_HC)) {
		by = low < 10 ? (high < 10 && !carry ? 0 : 0x60) : high < 9 && !carry ? 0x06 : 0x66;
	} else if (low < 3) {
		by = high < 10 && !carry ? 0x06 : 0x66;
	}
	upd.r[UPD_A] = (uint8_t) updSum(a, by, 0, 0xFF);
	upd.psw |= carry;
}

// Where the register pairs' indirect modes point: BC, DE, HL, DE+, HL+, DE-, HL-, and those with an offset
static uint16_t updAt(unsigned mode, int size) {
	unsigned const n = mode == 1 ? UPD_B : mode & 1 ? UPD_H : UPD_D;
	switch (mode) {
	case 1: case 2: case 3:
		return updPair(n);
	case 4: case 5: case 6: case 7: {
		uint16_t const at = updPair(n);
		updPairSet(n, (unsigned) (at + (mode < 6 ? size : -size)));
		return at;
	}
	case 0xB:
		return (uint16_t) (UPD_DE + updFetch());
	case 0xC:
		return (uint16_t) (UPD_HL + upd.r[UPD_A]);
	case 0xD:
		return (uint16_t) (UPD_HL + upd.r[UPD_B]);
	case 0xE:
		return (uint16_t) (UPD_HL + upd.ea);
	default:
		return (uint16_t) (UPD_HL + updFetch());
	}
}

static uint16_t updPage(void) {  // the working area: V and a byte
	return (uint16_t) (upd.r[UPD_V] << 8 | updFetch());
}

static void updSwap(unsigned from, unsigned to) {
	for (unsigned n = from; n <= to; n++) {
		uint8_t const was = upd.r[n];
		upd.r[n] = upd.r2[n];
		upd.r2[n] = was;
	}
}

static void updSwapEa(void) {
	uint16_t const was = upd.ea;
	upd.ea = upd.ea2;
	upd.ea2 = was;
}

// The instructions with a prefix

static void updShift(unsigned op, uint8_t* r) {  // 48 01 to 48 37
	uint8_t const carry = upd.psw & UPD_CY, was = *r;
	bool const left = op & 4;
	updFlag(UPD_CY, left ? was >> 7 : was & 1);
	*r = (uint8_t) (left ? was << 1 : was >> 1);
	if (op >= 0x30) {
		*r |= left ? carry : (uint8_t) (carry << 7);
	} else if (op < 0x20) {
		updSkip(upd.psw & UPD_CY);
	}
}

static void updOp48(unsigned op) {
	uint8_t* const a = &upd.r[UPD_A];
	switch (op) {
	case 0x01: case 0x02: case 0x03: case 0x05: case 0x06: case 0x07: case 0x21: case 0x22: case 0x23: case 0x25: case 0x26: case 0x27:
	case 0x31: case 0x32: case 0x33: case 0x35: case 0x36: case 0x37:
		updShift(op, &upd.r[op & 3]);
		return;
	case 0x08: case 0x0A: case 0x0B: case 0x0C: case 0x18: case 0x1A: case 0x1B: case 0x1C: {
		static uint8_t const flags[5] = {0, 0, UPD_CY, UPD_HC, UPD_Z};
		updSkip(((upd.psw & flags[op & 7]) != 0) ^ (op >> 4 & 1));
		return;
	}
	case 0x28:
		upd.pc = upd.ea;
		return;
	case 0x29:
		updCall(UPD_BC);
		return;
	case 0x2A: case 0x2B:
		updFlag(UPD_CY, op & 1);
		return;
	case 0x2D: case 0x2E: case 0x2F:
		upd.ea = (uint16_t) (*a * upd.r[op & 3]);
		return;
	case 0x38: case 0x39: {
		uint8_t const m = updRead(UPD_HL);
		updWrite(UPD_HL, (uint8_t) (op & 1 ? *a << 4 | m >> 4 : m << 4 | (*a & 15)));
		*a = (*a & 0xF0) | (op & 1 ? m & 15 : m >> 4);
		return;
	}
	case 0x3A:
		*a = (uint8_t) -*a;
		return;
	case 0x3B:
		upd.halted = 1;
		return;
	case 0x3D: case 0x3E: case 0x3F: {
		uint8_t* const r = &upd.r[op & 3];
		uint8_t const by = *r;
		*r = by ? (uint8_t) (upd.ea % by) : (uint8_t) upd.ea;
		upd.ea = by ? upd.ea / by : 0xFFFF;
		return;
	}
	case 0x40: case 0x60:  // the NMI's line itself
		updSkip(upd.nmi == (op == 0x60));
		return;
	case 0x82: case 0x83: case 0x84: case 0x85: case 0x8B: case 0x8C: case 0x8D: case 0x8E: case 0x8F:
		upd.ea = updReadWord(updAt(op & 15, 2));
		return;
	case 0x92: case 0x93: case 0x94: case 0x95: case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F:
		updWriteWord(updAt(op & 15, 2), upd.ea);
		return;
	case 0xA0: case 0xB0: {
		uint16_t const carry = op == 0xB0 ? upd.psw & UPD_CY : 0;
		updFlag(UPD_CY, upd.ea & 1);
		upd.ea = (uint16_t) (upd.ea >> 1 | carry << 15);
		return;
	}
	case 0xA4: case 0xB4: {
		uint16_t const carry = op == 0xB4 ? upd.psw & UPD_CY : 0;
		updFlag(UPD_CY, upd.ea >> 15);
		upd.ea = (uint16_t) (upd.ea << 1 | carry);
		return;
	}
	case 0xA8: {
		uint16_t const word = updReadWord((uint16_t) (upd.pc + *a + 1));
		updPairSet(UPD_B, word);
		return;
	}
	case 0xBB:
		upd.halted = 2;
		return;
	case 0xC0: case 0xC1:
		upd.ea = op & 1 ? upd.ecpt : upd.ecnt;
		return;
	case 0xD2: case 0xD3:
		upd.etm[op & 1] = upd.ea;
		return;
	}
	unsigned const n = op & 15;
	if ((op & 0xD0) == 0x40 && n <= 12) {  // SKIT and SKNIT: a flag read is a flag cleared
		updSkip((upd.asked >> n ^ op >> 5) & 1);
		upd.asked &= (uint16_t) ~(1u << n);
	} else if ((op & 0xD0) == 0x50 && n <= 4) {
		updSkip((upd.tests >> n ^ op >> 5) & 1);
		upd.tests &= (uint8_t) ~(1u << n);
	}
}

static void updOp64(unsigned op) {  // a special register and a byte
	unsigned const n = (op & 7) | (op >> 4 & 8), kind = op >> 3 & 15;
	uint8_t const was = kind ? updSpecial(n) : 0, by = updFetch();
	uint8_t const to = kind ? (uint8_t) updAlu(kind, was, by, 0xFF) : by;
	if (!UPD_KEEPS(kind)) {
		updSpecialSet(n, to);
	}
}

static void updOp70(unsigned op) {
	unsigned const kind = op >> 3 & 15;
	if (op >= 0x88) {  // A and a byte of memory
		uint8_t const by = updRead(updAt(op & 7, 1));
		upd.r[UPD_A] = (uint8_t) updAlu(kind, upd.r[UPD_A], by, 0xFF);
	} else if (op >= 0x68) {
		uint16_t const at = updFetchWord();
		if (op < 0x70) {
			upd.r[op & 7] = updRead(at);
		} else {
			updWrite(at, upd.r[op & 7]);
		}
	} else if (op >= 0x40) {
		uint8_t const by = upd.r[op & 3];
		upd.ea = (uint16_t) (op < 0x60 ? updSum(upd.ea, by, 0, 0xFFFF) : updDifference(upd.ea, by, 0, 0xFFFF));
	} else {  // SP, BC, DE or HL and memory
		uint16_t const at = updFetchWord();
		unsigned const n = op >> 4;
		if (!(op & 1)) {
			updWriteWord(at, n ? updPair(n * 2) : upd.sp);
		} else if (n) {
			updPairSet(n * 2, updReadWord(at));
		} else {
			upd.sp = updReadWord(at);
		}
	}
}

static void updOp74(unsigned op) {
	unsigned const kind = op >> 3 & 15, n = op & 7;
	if (op < 0x80) {  // a register and a byte
		uint8_t const by = updFetch();
		upd.r[n] = (uint8_t) updAlu(kind, upd.r[n], by, 0xFF);
	} else if (!n) {
		uint8_t const by = updRead(updPage());
		upd.r[UPD_A] = (uint8_t) updAlu(kind, upd.r[UPD_A], by, 0xFF);
	} else if (n > 4) {  // (1 to 4 are no instructions)
		upd.ea = (uint16_t) updAlu(kind, upd.ea, updPair((n - 4) * 2), 0xFFFF);
	}
}

// Each opcode's length and states: 64 for each byte more than one, and the states. 0 for a prefix.
#define UPD_X4(n) n, n, n, n
#define UPD_X8(n) UPD_X4(n), UPD_X4(n)
#define UPD_X16(n) UPD_X8(n), UPD_X8(n)
enum { UPD_T2 = 64, UPD_T3 = 128 };
static uint8_t const updTimes[256] = {
	4, UPD_T2 + 10, 7, 7, UPD_T3 + 10, UPD_T3 + 19, 4, UPD_T2 + 7, UPD_X8(4),
	4, 4, 7, 7, UPD_T3 + 10, UPD_T3 + 19, UPD_T2 + 7, UPD_T2 + 7, UPD_X8(4),
	UPD_T2 + 16, 4, 7, 7, UPD_T3 + 10, UPD_T3 + 13, UPD_T2 + 7, UPD_T2 + 7, 4, 7, 7, 7, UPD_X4(7),
	UPD_T2 + 16, 13, 7, 7, UPD_T3 + 10, UPD_T3 + 13, UPD_T2 + 7, UPD_T2 + 7, 4, 7, 7, 7, UPD_X4(7),
	UPD_T3 + 16, 4, 4, 4, UPD_T3 + 10, UPD_T3 + 13, UPD_T2 + 7, UPD_T2 + 7,
	0, UPD_T2 + 10, UPD_T2 + 10, UPD_T2 + 10, 0, 0, UPD_T2 + 10, UPD_T2 + 10,
	4, 4, 4, 4, UPD_T3 + 10, UPD_T3 + 13, UPD_T2 + 7, UPD_T2 + 7, UPD_X8(UPD_T2 + 10),
	0, 4, 13, UPD_T2 + 10, 0, UPD_T3 + 13, UPD_T2 + 7, UPD_T2 + 7, UPD_X8(UPD_T2 + 7),
	0, UPD_T3 + 13, 16, 4, 0, UPD_T3 + 13, UPD_T2 + 7, UPD_T2 + 7, UPD_X8(UPD_T2 + 13),
	UPD_X16(16), UPD_X16(16),
	10, 10, 10, 10, 10, 4, 4, 4, 7, 7, 4, UPD_T2 + 13, 13, 13, 13, UPD_T2 + 13,
	13, 13, 13, 13, 13, 4, 4, 4, 10, 10, 4, UPD_T2 + 13, 13, 13, 13, UPD_T2 + 13,
	UPD_X16(10), UPD_X16(10), UPD_X16(10), UPD_X16(10),
};
#undef UPD_X4
#undef UPD_X8
#undef UPD_X16

static unsigned updTime(unsigned prefix, unsigned op) {  // the same for one with a prefix, after both bytes
	switch (prefix) {
	case 0x48:
		switch (op) {
		case 0x29: case 0x38: case 0x39: case 0xA8:
			return 17;
		case 0x2D: case 0x2E: case 0x2F:
			return 32;
		case 0x3B: case 0xBB:
			return 12;
		case 0x3D: case 0x3E: case 0x3F:
			return 59;
		case 0x8B: case 0x8F: case 0x9B: case 0x9F:
			return 64 + 20;
		case 0x8C: case 0x8D: case 0x8E: case 0x9C: case 0x9D: case 0x9E:
			return 20;
		case 0x82: case 0x83: case 0x84: case 0x85: case 0x92: case 0x93: case 0x94: case 0x95: case 0xC0: case 0xC1: case 0xD2: case 0xD3:
			return 14;
		}
		return 8;
	case 0x4C: case 0x4D:
		return 10;
	case 0x64:
		return 64 + (op >> 3 & 15 && !UPD_KEEPS(op >> 3 & 15) ? 20 : 14);
	case 0x70:
		return op < 0x40 ? 128 + 20 : op >= 0x68 && op < 0x80 ? 128 + 17 : 11;
	case 0x74:
		return op < 0x80 ? 64 + 11 : op & 7 ? 11 : 64 + 14;
	}
	return 8;
}

static void updOp(unsigned op) {
	uint8_t* const r = upd.r;
	switch (op) {
	case 0x01:
		r[UPD_A] = updRead(updPage());
		break;
	case 0x02:
		upd.sp++;
		break;
	case 0x03:
		upd.sp--;
		break;
	case 0x04:
		upd.sp = updFetchWord();
		break;
	case 0x05: case 0x15: case 0x25: case 0x35: case 0x45: case 0x55: case 0x65: case 0x75: {  // the working area and a byte
		static uint8_t const kinds[8] = {UPD_AND, UPD_OR, UPD_GT, UPD_LT, UPD_ON, UPD_OFF, UPD_NE, UPD_EQ};
		unsigned const kind = kinds[op >> 4];
		uint16_t const at = updPage();
		uint8_t const by = updFetch(), to = (uint8_t) updAlu(kind, updRead(at), by, 0xFF);
		if (!UPD_KEEPS(kind)) {
			updWrite(at, to);
		}
		break;
	}
	case 0x07: case 0x16: case 0x17: case 0x26: case 0x27: case 0x36: case 0x37: case 0x46: case 0x47: case 0x56: case 0x57: case 0x66:
	case 0x67: case 0x76: case 0x77: {  // A and a byte
		uint8_t const by = updFetch();
		r[UPD_A] = (uint8_t) updAlu((op >> 4) * 2 + (op & 1), r[UPD_A], by, 0xFF);
		break;
	}
	case 0x08:
		r[UPD_A] = (uint8_t) (upd.ea >> 8);
		break;
	case 0x09:
		r[UPD_A] = (uint8_t) upd.ea;
		break;
	case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F:
		r[UPD_A] = r[op & 7];
		break;
	case 0x10:
		updSwap(UPD_V, UPD_A);
		updSwapEa();
		break;
	case 0x11:
		updSwap(UPD_B, UPD_L);
		break;
	case 0x12: case 0x22: case 0x32:
		updPairSet((op >> 4) * 2, updPair((op >> 4) * 2) + 1u);
		break;
	case 0x13: case 0x23: case 0x33:
		updPairSet((op >> 4) * 2, updPair((op >> 4) * 2) - 1u);
		break;
	case 0x14: case 0x24:
		updPairSet((op >> 4) * 2, updFetchWord());
		break;
	case 0x18:
		upd.ea = (uint16_t) (r[UPD_A] << 8 | (upd.ea & 0xFF));
		break;
	case 0x19:
		upd.ea = (upd.ea & 0xFF00) | r[UPD_A];
		break;
	case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
		r[op & 7] = r[UPD_A];
		break;
	case 0x20: case 0x30: {
		uint16_t const at = updPage();
		updWrite(at, updStep(updRead(at), op & 0x10 ? -1 : 1));
		break;
	}
	case 0x21:
		upd.pc = UPD_BC;
		break;
	case 0x29: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
		r[UPD_A] = updRead(updAt(op < 0x80 ? op & 7 : op & 15, 1));
		break;
	case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
		updWrite(updAt(op < 0x80 ? op & 7 : op & 15, 1), r[UPD_A]);
		break;
	case 0x31:
		updWrite(UPD_DE, updRead(UPD_HL));
		updPairSet(UPD_D, UPD_DE + 1u);
		updPairSet(UPD_H, UPD_HL + 1u);
		r[UPD_C]--;
		updFlag(UPD_CY, r[UPD_C] == 0xFF);
		upd.pc -= r[UPD_C] != 0xFF;
		break;
	case 0x34: {  // only the first of a row of these counts, as of 6F's
		uint16_t const word = updFetchWord();
		if (!(upd.psw & UPD_L0)) {
			updPairSet(UPD_H, word);
		}
		upd.psw |= UPD_L0;
		break;
	}
	case 0x40:
		updCall(updFetchWord());
		break;
	case 0x41: case 0x42: case 0x43:
		r[op & 3] = updStep(r[op & 3], 1);
		break;
	case 0x44:
		upd.ea = updFetchWord();
		break;
	case 0x49: case 0x4A: case 0x4B:
		updWrite(updPair((op & 3) * 2), updFetch());
		break;
	case 0x4E:
		upd.pc += updFetch();
		break;
	case 0x4F:
		upd.pc -= 256 - updFetch();
		break;
	case 0x50:
		updSwap(UPD_H, UPD_L);
		break;
	case 0x51: case 0x52: case 0x53:
		r[op & 3] = updStep(r[op & 3], -1);
		break;
	case 0x54:
		upd.pc = updFetchWord();
		break;
	case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
		updSkip(updRead(updPage()) >> (op & 7) & 1);
		break;
	case 0x61:
		updDecimal();
		break;
	case 0x62:
		updReturn();
		upd.psw = updPop();
		break;
	case 0x63:
		updWrite(updPage(), r[UPD_A]);
		break;
	case 0x68: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E:
		r[op & 7] = updFetch();
		break;
	case 0x69: case 0x6F: {
		uint8_t const flag = op == 0x69 ? UPD_L1 : UPD_L0, data = updFetch();
		if (!(upd.psw & flag)) {
			r[op & 7] = data;
		}
		upd.psw |= flag;
		break;
	}
	case 0x71: {
		uint16_t const at = updPage();
		updWrite(at, updFetch());
		break;
	}
	case 0x72:
		updPush(upd.psw);
		updCall(0x60);
		upd.psw &= (uint8_t) ~(UPD_SK | UPD_L0 | UPD_L1);
		break;
	case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F:
		updCall((uint16_t) (0x800 | (op & 7) << 8 | updFetch()));
		break;
	case 0xA0: case 0xA1: case 0xA2: case 0xA3:
		r[(op & 3) * 2 + 1] = updPop();
		r[(op & 3) * 2] = updPop();
		break;
	case 0xA4:
		upd.ea = updPop();
		upd.ea |= (uint16_t) (updPop() << 8);
		break;
	case 0xA5: case 0xA6: case 0xA7:
		upd.ea = updPair((op & 3) * 2);
		break;
	case 0xA8:
		upd.ea++;
		break;
	case 0xA9:
		upd.ea--;
		break;
	case 0xAA:
		upd.ieNext = 1;
		break;
	case 0xB0: case 0xB1: case 0xB2: case 0xB3:
		updPush(r[(op & 3) * 2]);
		updPush(r[(op & 3) * 2 + 1]);
		break;
	case 0xB4:
		updPush((uint8_t) (upd.ea >> 8));
		updPush((uint8_t) upd.ea);
		break;
	case 0xB5: case 0xB6: case 0xB7:
		updPairSet((op & 3) * 2, upd.ea);
		break;
	case 0xB8:
		updReturn();
		break;
	case 0xB9:
		updReturn();
		upd.psw |= UPD_SK;
		break;
	case 0xBA:
		upd.ie = upd.ieNext = 0;
		break;
	default:
		if (op >= 0xC0) {
			upd.pc += (uint16_t) ((op & 0x1F) - (op & 0x20));
		} else if (op >= 0x80 && op < 0xA0) {
			uint16_t const at = (uint16_t) (0x80 + 2 * (op & 0x1F));
			updPush((uint8_t) (upd.pc >> 8));
			updPush((uint8_t) upd.pc);
			upd.pc = updReadWord(at);
		}
	}
}

static void updRun(int64_t until) {
	while (upd.clock < until) {
		if (upd.halted == 2) {
			if (!(upd.asked & UPD_NMI)) {
				upd.clock = until;
				return;
			}
			updInterrupts();
			continue;
		}
		if (upd.halted) {
			updStates(1);
			updInterrupts();
			continue;
		}
		unsigned const op = updFetch();
		upd.psw &= (uint8_t) ~(op == 0x69 ? UPD_L0 : op == 0x34 || op == 0x6F ? UPD_L1 : UPD_L0 | UPD_L1);
		unsigned time = updTimes[op];
		bool const prefix = !time;
		unsigned const second = prefix ? updFetch() : 0;
		if (prefix) {
			time = updTime(op, second);
		}
		if (upd.psw & UPD_SK && op != 0x72) {
			upd.psw &= (uint8_t) ~UPD_SK;
			unsigned const more = time >> 6, last = prefix ? second ^ 0x20 : op;
			// HL with A, B or EA added takes as long to skip as HL with a byte
			bool const wide = (!prefix || op == 0x48) && ((last >= 0xAC && last <= 0xAE) || (last >= 0xBC && last <= 0xBE));
			upd.pc += (uint16_t) more;
			updStates((int32_t) ((prefix ? 8 : 4) + (more + wide) * 3));
		} else {
			updStates((int32_t) (time & 63));
			switch (prefix ? op : 0) {
			case 0:
				updOp(op);
				break;
			case 0x48:
				updOp48(second);
				break;
			case 0x4C:
				upd.r[UPD_A] = updSpecial(second & 0x3F);
				break;
			case 0x4D:
				updSpecialSet(second & 0x3F, upd.r[UPD_A]);
				break;
			case 0x60: {  // A and a register, either way around
				unsigned const n = second & 7, kind = second >> 3 & 15;
				if (second & 0x80) {
					upd.r[UPD_A] = (uint8_t) updAlu(kind, upd.r[UPD_A], upd.r[n], 0xFF);
				} else {
					upd.r[n] = (uint8_t) updAlu(kind, upd.r[n], upd.r[UPD_A], 0xFF);
				}
				break;
			}
			case 0x64:
				updOp64(second);
				break;
			case 0x70:
				updOp70(second);
				break;
			case 0x74:
				updOp74(second);
				break;
			}
		}
		updInterrupts();
		upd.ie = upd.ieNext;
	}
}

static void updFrame(int64_t states) {
	upd.clock -= states;
}

static void updPower(void) {
	upd = (struct Upd7810) {
		.mode = {0xFF, 0xFF, 0xFF, 0, 0xFF}, .tmm = 0xFF, .etmm = 0xFF, .mkl = 0xFF, .mkh = 0xFF, .rxShift = 0xFFFF, .analogTime = 192
	};
}

static void updNmi(bool line) {
	upd.asked |= line && !upd.nmi ? UPD_NMI : 0;
	upd.nmi = line;
}

static void updInt1(bool line) {
	upd.asked |= line && !upd.int1 ? UPD_INT1 : 0;
	upd.int1 = line;
}

static void updInt2(bool line) {
	upd.asked |= line && !upd.int2 ? UPD_INT2 : 0;
	upd.int2 = line;
}

static void updLoaded(void) {
	upd.halted = upd.halted > 2 ? 0 : upd.halted;
	upd.ie &= 1, upd.ieNext &= 1, upd.nmi &= 1, upd.int1 &= 1, upd.int2 &= 1;
	upd.to &= 1, upd.ci &= 1, upd.txd &= 1, upd.rxd &= 1, upd.sck &= 1, upd.edge &= 1, upd.sending &= 1;
	for (unsigned n = 0; n < 2; n++) {
		upd.lv[n] &= 1, upd.co[n] &= 1;
	}
	upd.txCount &= 15, upd.rxCount &= 15, upd.analogIn &= 3, upd.analogOut &= 3;
	for (unsigned n = 0; n < 4; n++) {
		upd.over[n] = upd.over[n] < 0 || upd.over[n] > 4096 ? 0 : upd.over[n];
	}
	upd.analogTime = upd.analogTime < 0 || upd.analogTime > 192 ? 192 : upd.analogTime;
	upd.analogClock = upd.analogClock < 0 || upd.analogClock > 4096 ? 0 : upd.analogClock;
	upd.clock = upd.clock < -(1 << 24) || upd.clock > 1 << 24 ? 0 : upd.clock;
}
