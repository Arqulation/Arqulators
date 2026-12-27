/* Copyright (c) Bryan McPhail, Alex W. Jackson
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 * Ported from MAME 0.289's devices/cpu/nec (BSD-3-Clause); see LICENSES/BSD-3-Clause-MAME.txt. */

// The instructions of NEC's V20, V30 and V33, and those of the V25 and V35 with their on-chip parts, as MAME has them, for the machine
// that includes this after nec.h, one of them to a file. Before it, the includer defines:
//   nec                              its struct Nec (an lvalue)
//   NEC_READ(a), NEC_WRITE(a, data)  a byte of memory, 20-bit addresses, outside the chip
// and may define:
//   NEC_KIND                         NEC_V20, NEC_V30, NEC_V33, NEC_V25 (without it) or NEC_V35
//   NEC_FETCH(a)                     a byte of the program; NEC_READ without it
//   NEC_FETCH16(a)                   two bytes of it at once, at odd addresses too (else they come one by one)
//   NEC_READ16(a), NEC_WRITE16(a, data)    a word of memory at once, at odd addresses too (else it comes as two bytes)
//   NEC_IN(port), NEC_OUT(port, data)      a byte of I/O (nothing is there without them)
//   NEC_IN16(port), NEC_OUT16(port, data)  and a word (else two bytes)
//   NEC_VECTOR()                     the number that the board gives when INT is taken; necIrq says there what the line is from then on
//   NEC_PORT_IN(n), NEC_PORT_OUT(n, data)  the V25's and V35's ports 0 to 2, and 3 for PT
//   NEC_DMA_IN(channel), NEC_DMA_OUT(channel, data)
//   NEC_OPCODES                      256 bytes: what each opcode stands for in secure mode (V25S and V35S)
//   NEC_SECURE                       whether there is such a table, where that isn't known before it runs
//   NEC_RESUMED                      the clocks of a repeated instruction that goes on after the end of a run; 2, as in MAME, without it
//   NEC_LOUD                         an lvalue that its NEC_READ, NEC_WRITE, NEC_IN, NEC_OUT, NEC_PORT_IN and NEC_PORT_OUT set to 1 for everything
//                                    but reading what stays as it is while the chip runs. The rounds of a loop that only waits are skipped then.
// and gets necPower(), necReset() (which leaves the time and the RAM), necRun(until) (to a time in clocks, or a bit further; while it runs,
// that time is necUntil, and may be made earlier), necFrame(clocks) (which takes clocks away from its time), necIrq(line) (INT),
// necNmi(line), necInterrupt(n, line) (INTP0 to INTP2) and necLoaded(), for after a state is put back.
//
// As in MAME: the V25's clocks are the V20's and the V35's the V30's, the prefetching is a rough guess (the V33's a wild one), macro
// services and serial channels do nothing, and BTCLR and STOP aren't there. The V20's and V30's 8080 mode and the V33's extended
// addresses, which nothing here has a use for, are left out.
// Not as in MAME, but as on the 8086 and the V30MZ (tests/necfuzz.c runs this beside cpu/v30):
// - BLT and BGE look at S and V alone, where MAME's look at Z too;
// - a signed multiply sets CY and V when its upper half is more than the sign, where MAME's do when it isn't 0;
// - NEG sets AC and V too, CVTBD's flags are those of AL, and CHKIND's index and bounds are signed;
// - ADJBA and ADJBS carry into AH what AL runs over by, where MAME's look at AL when it has changed already;
// - PREPARE takes the room for a procedure's variables after it has pushed the frames, where MAME does before;
// - the second word of a far pointer is at the next offset of its segment, where MAME's stays in its 64 KiB of memory;
// - a shift by 32 or more gives what is left after it (0, or the sign), where C leaves it open;
// - ADD4S, SUB4S and CMP4S go round at the end of their segments like the other strings, where MAME's go on past it;
// - HALT ends while INT is up, where MAME's waits for the line to be set anew;
// - the V25 and V35 have INS and EXT like the others, and with their registers at the end of memory the word at FFFFE is one of them, where
//   MAME has its lower byte outside.

#ifndef NEC_KIND
#define NEC_KIND NEC_V25
#endif
#define NEC_WIDE (NEC_KIND != NEC_V20 && NEC_KIND != NEC_V25)    // a bus of 16 bits
#define NEC_ON_CHIP (NEC_KIND == NEC_V25 || NEC_KIND == NEC_V35)  // RAM, ports, timers and the rest
#ifndef NEC_FETCH
#define NEC_FETCH(a) NEC_READ(a)
#endif
#ifndef NEC_IN
#define NEC_IN(port) ((void) (port), 0xFF)
#endif
#ifndef NEC_OUT
#define NEC_OUT(port, data) ((void) (port), (void) (data))
#endif
#ifndef NEC_VECTOR
#define NEC_VECTOR() 0xFF
#endif
#ifndef NEC_RESUMED
#define NEC_RESUMED 2
#endif
#ifndef NEC_PORT_IN
#define NEC_PORT_IN(n) 0xFF
#endif
#ifndef NEC_PORT_OUT
#define NEC_PORT_OUT(n, data) ((void) (data))
#endif
#ifndef NEC_DMA_IN
#define NEC_DMA_IN(channel) 0xFF
#endif
#ifndef NEC_DMA_OUT
#define NEC_DMA_OUT(channel, data) ((void) (data))
#endif
#ifndef NEC_OPCODES
#define NEC_SECURE 0
#define NEC_OPCODES ((const uint8_t*) NULL)
#elif !defined(NEC_SECURE)
#define NEC_SECURE 1
#endif

// The words of a bank. An instruction's register n is word 15 - n.
enum { NEC_VECTOR_PC = 1, NEC_PSW_SAVE, NEC_PC_SAVE, NEC_DS0, NEC_SS, NEC_PS, NEC_DS1, NEC_IY, NEC_IX, NEC_BP, NEC_SP, NEC_BW, NEC_DW, NEC_CW, NEC_AW };
enum { NEC_AL, NEC_CL, NEC_DL, NEC_BL, NEC_AH, NEC_CH, NEC_DH, NEC_BH };  // an instruction's numbers for the halves
enum {
	NEC_FROM_CPU = 0, NEC_FROM_INT = 1, NEC_FROM_NMI = 2, NEC_FROM_TU0 = 4, NEC_FROM_TU1 = 8, NEC_FROM_TU2 = 0x10, NEC_FROM_D0 = 0x20, NEC_FROM_D1 = 0x40,
	NEC_FROM_P0 = 0x80, NEC_FROM_SER0 = 0x400, NEC_FROM_SR0 = 0x800, NEC_FROM_ST0 = 0x1000, NEC_FROM_SER1 = 0x2000, NEC_FROM_SR1 = 0x4000,
	NEC_FROM_ST1 = 0x8000, NEC_FROM_TB = 0x10000, NEC_FROM_BRKN = 0x20000, NEC_FROM_BRKS = 0x40000,
};
enum { NEC_DIVIDE = 0, NEC_TRAP = 1, NEC_NMI = 2, NEC_BREAKPOINT = 3, NEC_BRKV = 4, NEC_CHKIND = 5 };
#define NEC_NEVER INT64_MAX

static uint32_t necCycles;  // of the instruction that runs
static uint32_t necSpent;   // those the prefetching takes besides
static int64_t necUntil;

#define NEC_W(n) nec.ram[(NEC_ON_CHIP ? nec.bank * 16 : 0) + (n)]
#define NEC_CLK(n) (necCycles += (unsigned) (n))
#define NEC_UNIT (NEC_ON_CHIP ? nec.divider : 1)  // the chip's clocks in one of its instructions'
// The V20's and V25's, the V30's and V35's, and the V33's; and the same for a word in memory, whose address may be odd or even
#define NEC_T(v20, v30, v33) NEC_CLK(NEC_KIND == NEC_V33 ? (v33) : NEC_WIDE ? (v30) : (v20))
#define NEC_TA(v20, odd30, odd33, even30, even33, address) \
	NEC_CLK(!NEC_WIDE ? (v20) : (address) & 1 ? (NEC_KIND == NEC_V33 ? (odd33) : (odd30)) : NEC_KIND == NEC_V33 ? (even33) : (even30))
#define NEC_CF (nec.carry != 0)
#define NEC_ZF (nec.zero == 0)
#define NEC_SF (nec.sign < 0)
#define NEC_OF (nec.over != 0)
#define NEC_AF (nec.aux != 0)
#define NEC_PF (!(__builtin_popcount((uint8_t) nec.parity) & 1))

static inline uint8_t necB(unsigned n) {
	return (uint8_t) (NEC_W(15 - (n & 3)) >> (n & 4) * 2);
}

static inline void necBSet(unsigned n, uint8_t data) {
	uint16_t* const w = &NEC_W(15 - (n & 3));
	*w = (uint16_t) (n & 4 ? (*w & 0x00FF) | data << 8 : (*w & 0xFF00) | data);
}

// --- Memory ---

#if NEC_ON_CHIP

static uint8_t necRegister(unsigned n);
static void necRegisterSet(unsigned n, uint8_t data);

static inline bool necInside(uint32_t a) {
	return ((a & 0xFFE00) == nec.internal && (nec.ramOn || (a & 0x100))) || a == 0xFFFFF;
}

static uint8_t necRead8(uint32_t a) {
	a &= 0xFFFFF;
	if (!necInside(a)) {
		return NEC_READ(a);
	}
	return a & 0x100 ? necRegister(a & 0xFF) : (uint8_t) (nec.ram[a >> 1 & 127] >> (a & 1) * 8);
}

static void necWrite8(uint32_t a, uint8_t data) {
	a &= 0xFFFFF;
	if (!necInside(a)) {
		NEC_WRITE(a, data);
	} else if (a & 0x100) {
		necRegisterSet(a & 0xFF, data);
	} else {
		uint16_t* const w = &nec.ram[a >> 1 & 127];
		*w = (uint16_t) (a & 1 ? (*w & 0x00FF) | data << 8 : (*w & 0xFF00) | data);
	}
}

#else

static inline bool necInside(uint32_t a) {
	return (void) a, false;
}

static uint8_t necRead8(uint32_t a) {
	a &= 0xFFFFF;
	return NEC_READ(a);
}

static void necWrite8(uint32_t a, uint8_t data) {
	a &= 0xFFFFF;
	NEC_WRITE(a, data);
}

#endif

static uint16_t necRead16(uint32_t a) {
	#ifdef NEC_READ16
	a &= 0xFFFFF;
	if (!necInside(a) && !necInside(a + 1)) {
		return NEC_READ16(a);
	}
	#endif
	uint8_t const low = necRead8(a);
	return (uint16_t) (low | necRead8(a + 1) << 8);
}

static void necWrite16(uint32_t a, uint16_t data) {
	#ifdef NEC_WRITE16
	a &= 0xFFFFF;
	if (!necInside(a) && !necInside(a + 1)) {
		NEC_WRITE16(a, data);
		return;
	}
	#endif
	necWrite8(a, (uint8_t) data);
	necWrite8(a + 1, (uint8_t) (data >> 8));
}

static uint16_t necIn16(uint16_t port) {
	#ifdef NEC_IN16
	return NEC_IN16(port);
	#else
	uint8_t const low = NEC_IN(port);
	return (uint16_t) (low | NEC_IN((uint16_t) (port + 1)) << 8);
	#endif
}

static void necOut16(uint16_t port, uint16_t data) {
	#ifdef NEC_OUT16
	NEC_OUT16(port, data);
	#else
	NEC_OUT(port, (uint8_t) data);
	NEC_OUT((uint16_t) (port + 1), (uint8_t) (data >> 8));
	#endif
}

static inline uint32_t necSeg(unsigned segment) {  // for operands, which a prefix gives another
	return nec.prefixed && (segment == NEC_DS0 || segment == NEC_SS) ? nec.base : (uint32_t) NEC_W(segment) << 4;
}

static inline __attribute__((always_inline)) uint8_t necFetch(void) {
	nec.queue--;
	return NEC_FETCH((((uint32_t) NEC_W(NEC_PS) << 4) + nec.ip++) & 0xFFFFF);
}

static inline __attribute__((always_inline)) uint16_t necFetch16(void) {
	#ifdef NEC_FETCH16
	uint16_t const ip = nec.ip;
	if (__builtin_expect(ip != 0xFFFF, 1)) {
		nec.queue -= 2, nec.ip = (uint16_t) (ip + 2);
		return NEC_FETCH16((((uint32_t) NEC_W(NEC_PS) << 4) + ip) & 0xFFFFF);
	}
	#endif
	uint8_t const low = necFetch();
	return (uint16_t) (low | necFetch() << 8);
}

static inline uint8_t necFetchOpcode(void) {
	uint8_t const op = necFetch();
	return NEC_SECURE && !nec.md ? NEC_OPCODES[op] : op;
}

static void necPush(uint16_t data) {
	NEC_W(NEC_SP) -= 2;
	necWrite16(((uint32_t) NEC_W(NEC_SS) << 4) + NEC_W(NEC_SP), data);
}

static uint16_t necPop(void) {
	uint16_t const from = NEC_W(NEC_SP);
	NEC_W(NEC_SP) += 2;
	return necRead16(((uint32_t) NEC_W(NEC_SS) << 4) + from);
}

static void necJump(uint16_t to) {
	nec.ip = to;
	nec.emptied = 1;
}

// --- Flags ---

static uint16_t necPsw(void) {
	unsigned const own = NEC_ON_CHIP ? (unsigned) (nec.ibrk << 1 | nec.f0 << 3 | nec.f1 << 5 | nec.bank << 12 | nec.md << 15) : 0xF002;
	return (uint16_t) (NEC_CF | NEC_PF << 2 | NEC_AF << 4 | NEC_ZF << 6 | NEC_SF << 7 | nec.tf << 8 | nec.ie << 9 | nec.df << 10 | NEC_OF << 11 | own);
}

static void necPswSet(uint16_t f) {  // all but the bank
	nec.carry = f & 1, nec.parity = !(f & 4), nec.aux = f & 0x10, nec.zero = !(f & 0x40), nec.sign = f & 0x80 ? -1 : 0;
	nec.tf = f >> 8 & 1, nec.ie = f >> 9 & 1, nec.df = f >> 10 & 1, nec.over = f & 0x800;
	if (NEC_ON_CHIP) {
		nec.ibrk = f >> 1 & 1, nec.f0 = f >> 3 & 1, nec.f1 = f >> 5 & 1, nec.md = f >> 15;
	}
}

static inline void necSzp(uint32_t result, bool word) {
	nec.sign = nec.zero = nec.parity = word ? (int16_t) result : (int8_t) result;
}

// The eight operations of the first opcodes, in their order: ADD, OR, ADDC, SUBC, AND, SUB, XOR, CMP
static uint32_t necAlu(unsigned how, uint32_t a, uint32_t b, bool word) {
	uint32_t const top = word ? 0x8000 : 0x80;
	uint32_t result;
	switch (how & 7) {
	case 0: case 2:
		result = a + b + (how == 2 ? NEC_CF : 0);
		nec.over = (int32_t) ((result ^ a) & (result ^ b) & top);
		break;
	case 1: case 4: case 6:
		result = how == 1 ? a | b : how == 4 ? a & b : a ^ b;
		nec.carry = nec.over = nec.aux = 0;
		necSzp(result, word);
		return result;
	default:
		result = a - b - (how == 3 ? NEC_CF : 0);
		nec.over = (int32_t) ((a ^ b) & (a ^ result) & top);
		break;
	}
	nec.carry = (int32_t) (result & top << 1);
	nec.aux = (int32_t) ((result ^ a ^ b) & 0x10);
	necSzp(result, word);
	return result & ((top << 1) - 1);
}

static uint32_t necStep(uint32_t a, bool down, bool word) {  // INC and DEC, which leave the carry
	uint32_t const result = down ? a - 1 : a + 1, top = word ? 0x8000 : 0x80;
	nec.over = a == (down ? top : top - 1);
	nec.aux = (int32_t) ((result ^ a ^ 1) & 0x10);
	necSzp(result, word);
	return result & ((top << 1) - 1);
}

// --- Operands ---

static uint32_t necAddress(unsigned m) {
	static const uint8_t first[8] = { NEC_BW, NEC_BW, NEC_BP, NEC_BP, NEC_IX, NEC_IY, NEC_BP, NEC_BW };
	static const uint8_t second[4] = { NEC_IX, NEC_IY, NEC_IX, NEC_IY };
	unsigned const how = m & 7;
	unsigned segment = how == 2 || how == 3 || how == 6 ? NEC_SS : NEC_DS0;
	uint32_t offset = 0;
	if (m < 0x40 && how == 6) {
		offset = necFetch16();
		segment = NEC_DS0;
	} else {
		offset = NEC_W(first[how]) + (how < 4 ? NEC_W(second[how]) : 0u);
		if (m >= 0x80) {
			offset += necFetch16();
		} else if (m >= 0x40) {
			offset += (uint32_t) (int8_t) necFetch();
		}
	}
	nec.eo = (uint16_t) offset;
	return nec.ea = necSeg(segment) + nec.eo;
}

static inline __attribute__((always_inline)) uint32_t necRm(unsigned m, bool word) {
	if (m >= 0xC0) {
		return word ? NEC_W(15 - (m & 7)) : necB(m & 7);
	}
	uint32_t const a = necAddress(m);
	return word ? necRead16(a) : necRead8(a);
}

static void necRmBack(unsigned m, uint32_t data, bool word) {  // where necRm has read
	if (m >= 0xC0) {
		if (word) {
			NEC_W(15 - (m & 7)) = (uint16_t) data;
		} else {
			necBSet(m & 7, (uint8_t) data);
		}
	} else if (word) {
		necWrite16(nec.ea, (uint16_t) data);
	} else {
		necWrite8(nec.ea, (uint8_t) data);
	}
}

static void necRmPut(unsigned m, uint32_t data, bool word) {
	if (m < 0xC0) {
		necAddress(m);
	}
	necRmBack(m, data, word);
}

static uint16_t necRmNext(void) {  // the word after the one necRm has read
	return necRead16(nec.ea - nec.eo + (uint16_t) (nec.eo + 2));
}

static inline uint32_t necReg(unsigned m, bool word) {
	return word ? NEC_W(15 - (m >> 3 & 7)) : necB(m >> 3 & 7);
}

static inline void necRegSet(unsigned m, uint32_t data, bool word) {
	if (word) {
		NEC_W(15 - (m >> 3 & 7)) = (uint16_t) data;
	} else {
		necBSet(m >> 3 & 7, (uint8_t) data);
	}
}

// --- Interrupts ---

static void necTo(unsigned vector, uint32_t source) {
	nec.repeat = 0;
	necPush(necPsw());
	NEC_T(12, 8, 3);
	nec.tf = nec.ie = 0;
	nec.md = !NEC_SECURE;
	if (source == NEC_FROM_BRKN) {
		nec.md = 1;
	} else if (source == NEC_FROM_BRKS && NEC_SECURE) {
		nec.md = 0;
	} else if (source == NEC_FROM_INT) {
		nec.pending &= ~(uint32_t) NEC_FROM_INT;
		vector = NEC_VECTOR();
	}
	uint16_t const offset = necRead16(vector * 4), segment = necRead16(vector * 4 + 2);
	necPush(NEC_W(NEC_PS));
	necPush(nec.ip);
	NEC_W(NEC_PS) = segment;
	necJump(offset);
	nec.before = offset;
}

#if NEC_ON_CHIP

static void necToBank(unsigned bank) {
	uint16_t const psw = necPsw();
	nec.tf = nec.ie = 0;
	nec.md = !NEC_SECURE;
	nec.bank = bank & 7;
	NEC_W(NEC_PSW_SAVE) = psw;
	NEC_W(NEC_PC_SAVE) = nec.ip;
	necJump(NEC_W(NEC_VECTOR_PC));
	nec.before = nec.ip;
}

// Those with a priority: which of the five it is, in the order they are looked at
static const struct {
	uint32_t source;
	uint8_t group, vector;
} necSources[] = {
	{ NEC_FROM_TU0, 0, 28 }, { NEC_FROM_TU1, 0, 29 }, { NEC_FROM_TU2, 0, 30 }, { NEC_FROM_D0, 1, 20 }, { NEC_FROM_D1, 1, 21 },
	{ NEC_FROM_P0, 2, 24 }, { NEC_FROM_P0 << 1, 2, 25 }, { NEC_FROM_P0 << 2, 2, 26 }, { NEC_FROM_SER0, 3, 12 }, { NEC_FROM_SR0, 3, 13 }, { NEC_FROM_ST0, 3, 14 },
	{ NEC_FROM_SER1, 4, 16 }, { NEC_FROM_SR1, 4, 17 }, { NEC_FROM_ST1, 4, 18 }, { NEC_FROM_TB, 5, 31 },
};
enum { NEC_SOURCES = sizeof(necSources) / sizeof(necSources[0]) };

// The one to be served now (-1: none), and its priority: 0 to 7, and lower than any that is being served
static int necNext(uint32_t pending, unsigned* priority) {
	for (unsigned p = 0; p < 8 && !(nec.inService >> p & 1); p++) {
		for (unsigned i = 0; i < NEC_SOURCES; i++) {
			if ((pending & necSources[i].source) && (necSources[i].group < 5 ? nec.priority[necSources[i].group] : 7) == p) {
				*priority = p;
				return (int) i;
			}
		}
	}
	return -1;
}

static void necServeOwn(uint32_t pending) {
	unsigned priority;
	int const i = necNext(pending, &priority);
	if (i < 0) {
		return;
	}
	uint32_t const source = necSources[i].source;
	nec.pending &= ~source;
	if (nec.macro & source) {
		return;
	}
	nec.vector = necSources[i].vector;
	nec.inService |= (uint8_t) (1u << priority);
	if (nec.banked & source) {
		necToBank(priority);
	} else {
		necTo(nec.vector, source);
	}
}

#endif

// NMI, then those of the chip, then INT
static void necServe(void) {
	uint32_t const pending = nec.pending & nec.enabled;
	if (pending & NEC_FROM_NMI) {
		necTo(NEC_NMI, NEC_FROM_NMI);
		nec.pending &= ~(uint32_t) NEC_FROM_NMI;
	#if NEC_ON_CHIP
	} else if (pending & ~(uint32_t) NEC_FROM_INT) {
		necServeOwn(pending);
	#endif
	} else {
		necTo(0, NEC_FROM_INT);
	}
}

static inline void necIrq(bool line) {
	nec.pending = line ? nec.pending | NEC_FROM_INT : nec.pending & ~(uint32_t) NEC_FROM_INT;
	nec.halted = nec.halted && !line;
}

static inline void necNmi(bool line) {
	if (line && !nec.nmi) {
		nec.pending |= NEC_FROM_NMI;
		nec.halted = 0;
	}
	nec.nmi = line;
}

#if NEC_ON_CHIP

static inline void necInterrupt(unsigned n, bool line) {
	if (line && !nec.intp[n]) {
		nec.pending |= (uint32_t) NEC_FROM_P0 << n;
	}
	nec.intp[n] = line;
}

// --- The registers on the chip, by the last byte of their addresses ---

static void necTimer(unsigned n, uint64_t clocks, bool again) {
	int64_t const now = nec.clock + (int64_t) necCycles * nec.divider;
	nec.at[n] = clocks ? now + (int64_t) clocks : NEC_NEVER;
	nec.period[n] = again ? (int64_t) clocks : 0;
}

static void necTimer0(uint8_t data) {
	uint64_t const unit = nec.divider;
	if (data & 1) {  // once
		necTimer(0, data & 0x80 ? unit * nec.count[0] * (data & 0x40 ? 128 : 12) : 0, false);
		necTimer(1, data & 0x20 ? unit * nec.modulo[0] * (data & 0x10 ? 128 : 12) : 0, false);
	} else {
		necTimer(0, data & 0x80 ? unit * nec.modulo[0] * (data & 0x40 ? 128 : 6) : 0, true);
		necTimer(1, 0, false);
		nec.count[0] = data & 0x80 && nec.modulo[0] ? nec.modulo[0] : nec.count[0];
	}
}

static void necTimer1(uint8_t data) {
	necTimer(2, data & 0x80 ? (uint64_t) nec.divider * nec.modulo[1] * (data & 0x40 ? 128 : 6) : 0, true);
	nec.count[1] = data & 0x80 && nec.modulo[1] ? nec.modulo[1] : nec.count[1];
}

// An interrupt's control register: the source, and the group whose priority is in it (-1: none)
static uint32_t necControl(unsigned n, int* group) {
	*group = -1;
	switch (n) {
	case 0x4C: *group = 2; return NEC_FROM_P0;
	case 0x4D: return NEC_FROM_P0 << 1;
	case 0x4E: return NEC_FROM_P0 << 2;
	case 0x6C: *group = 3; return NEC_FROM_SER0;
	case 0x6D: *group = 3; return NEC_FROM_SR0;
	case 0x6E: *group = 3; return NEC_FROM_ST0;
	case 0x7C: *group = 4; return NEC_FROM_SER1;
	case 0x7D: *group = 4; return NEC_FROM_SR1;
	case 0x7E: *group = 4; return NEC_FROM_ST1;
	case 0x9C: *group = 0; return NEC_FROM_TU0;
	case 0x9D: return NEC_FROM_TU1;
	case 0x9E: return NEC_FROM_TU2;
	case 0xAC: *group = 1; return NEC_FROM_D0;
	case 0xAD: return NEC_FROM_D1;
	case 0xEC: return NEC_FROM_TB;
	default: return 0;
	}
}

static uint8_t necRegister(unsigned n) {
	int group;
	uint32_t const source = necControl(n, &group);
	if (source) {
		return (uint8_t) ((nec.pending & source ? 0x80 : 0) | (nec.enabled & source ? 0 : 0x40) | (nec.macro & source ? 0x20 : 0) | (nec.banked & source ? 0x10 : 0)
			| (group < 0 ? 7 : nec.priority[group]));
	}
	switch (n) {
	case 0x00: return NEC_PORT_IN(0);
	case 0x08: return (uint8_t) ((NEC_PORT_IN(1) & 0xF0) | !nec.nmi | !nec.intp[0] << 1 | !nec.intp[1] << 2 | !nec.intp[2] << 3);
	case 0x10: return NEC_PORT_IN(2);
	case 0x38: return NEC_PORT_IN(3);
	case 0x80: case 0x88: return (uint8_t) nec.count[n >> 3 & 1];
	case 0x81: case 0x89: return (uint8_t) (nec.count[n >> 3 & 1] >> 8);
	case 0x82: case 0x8A: return (uint8_t) nec.modulo[n >> 3 & 1];
	case 0x83: case 0x8B: return (uint8_t) (nec.modulo[n >> 3 & 1] >> 8);
	case 0xA1: return nec.dmaMode[0];
	case 0xA3: return nec.dmaMode[1];
	case 0xE8: return (uint8_t) nec.refresh;
	case 0xE9: return (uint8_t) (nec.refresh >> 8);
	case 0xEA: return (uint8_t) (nec.f0 << 3 | nec.f1 << 5);
	case 0xEB:
		return (uint8_t) ((nec.ramOn ? 0x40 : 0) | (nec.timeBase == 13 ? 4 : nec.timeBase == 16 ? 8 : nec.timeBase == 20 ? 12 : 0) | (nec.divider == 4 ? 1 : nec.divider == 8 ? 2 : 0));
	case 0xEF: return nec.vector;
	case 0xFC: return nec.inService;
	case 0xFF: return (uint8_t) (nec.internal >> 12);
	case 0x40: case 0x44: case 0x45: case 0x46: case 0x65: case 0x66: case 0x68: case 0x69: case 0x6A: case 0x75: case 0x76: case 0x78: case 0x79: case 0x7A:
	case 0x94: case 0x95: case 0x96: case 0xA0: case 0xA2: case 0xE1:
		return nec.registers[n];
	default: return 0;
	}
}

static void necHalf(uint16_t* w, bool high, uint8_t data) {
	*w = (uint16_t) (high ? (*w & 0x00FF) | data << 8 : (*w & 0xFF00) | data);
}

static void necRegisterSet(unsigned n, uint8_t data) {
	int group;
	uint32_t const source = necControl(n, &group);
	if (source) {
		data &= source == NEC_FROM_TB ? 0xC0 : source == NEC_FROM_SER0 || source == NEC_FROM_SER1 ? 0xD7 : 0xFF;  // (no macro service, or no more either)
		nec.pending = data & 0x80 ? nec.pending | source : nec.pending & ~source;
		nec.enabled = data & 0x40 ? nec.enabled & ~source : nec.enabled | source;
		nec.macro = data & 0x20 ? nec.macro | source : nec.macro & ~source;
		nec.banked = data & 0x10 ? nec.banked | source : nec.banked & ~source;
		if (group >= 0) {
			nec.priority[group] = data & 7;
		}
		return;
	}
	switch (n) {
	case 0x00: NEC_PORT_OUT(0, data); break;
	case 0x08: NEC_PORT_OUT(1, data & 0xF0); break;
	case 0x10: NEC_PORT_OUT(2, data); break;
	case 0x40: nec.registers[n] = data & 0x55; break;
	case 0x44: case 0x45: case 0x46: case 0x65: case 0x66: case 0x75: case 0x76: case 0x94: case 0x95: case 0x96:
		nec.registers[n] = data & 0xF7;
		break;
	case 0x69: case 0x79: nec.registers[n] = data & 15; break;
	case 0x80: case 0x81: case 0x88: case 0x89: necHalf(&nec.count[n >> 3 & 1], n & 1, data); break;
	case 0x82: case 0x83: necHalf(&nec.modulo[0], n & 1, data); break;
	case 0x8A: case 0x8B: {
		uint16_t const old = nec.modulo[1];
		necHalf(&nec.modulo[1], n & 1, data);
		if (!old && nec.modulo[1]) {
			necTimer1(nec.registers[0x91]);
		} else if (n & 1 && (nec.registers[0x91] & 0x80) && nec.at[2] != NEC_NEVER && old != nec.modulo[1] && old == (nec.modulo[1] & 0xFF)) {
			necTimer1(nec.registers[0x91]);  // (the upper half of a word whose lower half has just started it)
		}
		break;
	}
	case 0x90: nec.registers[n] = data; necTimer0(data); break;
	case 0x91: nec.registers[n] = data & 0xC0; necTimer1(data); break;
	case 0xA0: case 0xA2: nec.registers[n] = data & 0x33; break;
	case 0xA1: nec.dmaMode[0] = data & 0xFC; break;
	case 0xA3: nec.dmaMode[1] = data & 0xFC; break;
	case 0xE8: case 0xE9: necHalf(&nec.refresh, n & 1, data); break;
	case 0xEA: nec.f0 = data >> 3 & 1, nec.f1 = data >> 5 & 1; break;
	case 0xEB: {  // PRC
		static const uint8_t bases[4] = { 10, 13, 16, 20 }, dividers[4] = { 2, 4, 8, 8 };
		int64_t const now = nec.clock + (int64_t) necCycles * nec.divider;
		nec.ramOn = data >> 6 & 1;
		nec.timeBase = bases[data >> 2 & 3];
		nec.divider = dividers[data & 3];
		nec.clock = now - (int64_t) necCycles * nec.divider;  // (what this instruction has taken was at the old rate)
		necTimer(3, (uint64_t) nec.divider << nec.timeBase, true);
		break;
	}
	case 0xFF: nec.internal = (uint32_t) data << 12 | 0xE00; break;
	default: nec.registers[n] = data; break;
	}
}

// --- DMA ---

static void necDma(void) {
	unsigned const n = (unsigned) nec.dma & 1;
	uint16_t* const r = &nec.ram[n * 4];  // from, to, their upper bits, and how many are left
	uint8_t const mode = nec.dmaMode[n], move = nec.registers[0xA0 + 2 * n];
	bool const word = mode & 0x10;
	uint32_t const from = ((uint32_t) (r[2] & 0xFF00) << 4) + r[0], to = ((uint32_t) (r[2] & 0x00FF) << 12) + r[1];
	unsigned const how = mode >> 5 & 3;
	for (unsigned i = 0; how < 3 && i < (word ? 2u : 1u); i++) {
		uint8_t const data = how == 1 ? NEC_DMA_IN(n) : necRead8(from + i);
		if (how == 2) {
			NEC_DMA_OUT(n, data);
		} else {
			necWrite8(to + i, data);
		}
	}
	NEC_CLK(how == 0 ? (word && !NEC_WIDE ? 8 : 4) : how == 3 ? 1 : word && !NEC_WIDE ? 4 : 2);
	uint16_t const step = word ? 2 : 1;
	r[0] = (uint16_t) (r[0] + ((move & 3) == 1 ? step : (move & 3) == 2 ? -step : 0));
	r[1] = (uint16_t) (r[1] + ((move >> 4 & 3) == 1 ? step : (move >> 4 & 3) == 2 ? -step : 0));
	if (!--r[3]) {
		nec.dmaMode[n] &= 0xF0;
		nec.pending |= n ? NEC_FROM_D1 : NEC_FROM_D0;
	}
	if (!(mode >> 5) || mode >> 5 > 4 || !r[3]) {
		nec.dmaLast = (uint8_t) n;
		nec.dma = -1;
	}
}

#endif

// --- Instructions ---

static void necOp(uint8_t op);

static void necSegment(unsigned segment) {
	nec.prefixed = 1;
	nec.base = (uint32_t) NEC_W(segment) << 4;
	NEC_CLK(2);
}

static void necString(uint8_t op) {
	bool const word = op & 1;
	uint16_t const step = (uint16_t) ((nec.df ? -1 : 1) * (word ? 2 : 1));
	uint32_t const from = necSeg(NEC_DS0) + NEC_W(NEC_IX), to = ((uint32_t) NEC_W(NEC_DS1) << 4) + NEC_W(NEC_IY);
	#define NEC_LOAD(a) (word ? necRead16(a) : necRead8(a))
	#define NEC_STORE(a, data) (word ? necWrite16((a), (uint16_t) (data)) : necWrite8((a), (uint8_t) (data)))
	switch (op & 0xFE) {
	case 0x6C:  // INM
		NEC_STORE(to, word ? necIn16(NEC_W(NEC_DW)) : NEC_IN(NEC_W(NEC_DW)));
		NEC_W(NEC_IY) += step;
		word ? NEC_T(18, 10, 8) : NEC_CLK(8);
		break;
	case 0x6E: {  // OUTM
		uint32_t const data = NEC_LOAD(from);
		if (word) {
			necOut16(NEC_W(NEC_DW), (uint16_t) data);
		} else {
			NEC_OUT(NEC_W(NEC_DW), (uint8_t) data);
		}
		NEC_W(NEC_IX) += step;
		word ? NEC_T(18, 10, 8) : NEC_CLK(8);
		break;
	}
	case 0xA4:  // MOVBK
		NEC_STORE(to, NEC_LOAD(from));
		NEC_W(NEC_IY) += step, NEC_W(NEC_IX) += step;
		word ? NEC_T(16, 16, 10) : NEC_T(8, 8, 6);
		break;
	case 0xA6: {  // CMPBK
		uint32_t const b = NEC_LOAD(to), a = NEC_LOAD(from);
		necAlu(7, a, b, word);
		NEC_W(NEC_IY) += step, NEC_W(NEC_IX) += step;
		NEC_CLK(14);
		break;
	}
	case 0xAA:  // STM
		NEC_STORE(to, NEC_W(NEC_AW));
		NEC_W(NEC_IY) += step;
		word ? NEC_TA(8, 8, 5, 4, 3, NEC_W(NEC_IY)) : NEC_T(4, 4, 3);
		break;
	case 0xAC:  // LDM
		if (word) {
			NEC_W(NEC_AW) = necRead16(from);
		} else {
			necBSet(NEC_AL, necRead8(from));
		}
		NEC_W(NEC_IX) += step;
		word ? NEC_TA(8, 8, 5, 4, 3, NEC_W(NEC_IX)) : NEC_T(4, 4, 3);
		break;
	default:  // CMPM
		necAlu(7, word ? NEC_W(NEC_AW) : necB(NEC_AL), NEC_LOAD(to), word);
		NEC_W(NEC_IY) += step;
		word ? NEC_TA(8, 8, 5, 4, 3, NEC_W(NEC_IY)) : NEC_T(4, 4, 3);
		break;
	}
	#undef NEC_LOAD
	#undef NEC_STORE
}

static bool necStays(unsigned kind, uint8_t op) {  // a repeated instruction isn't at its end by the flags
	bool const compares = (op & 0xFE) == 0xA6 || (op & 0xFE) == 0xAE;
	return kind == 0 ? !NEC_CF : kind == 1 ? NEC_CF : !compares || NEC_ZF == (kind == 3);
}

// kind: 0 REPNC, 1 REPC, 2 REPNE, 3 REPE; clocks: before the first
static void necRepeat(unsigned kind, uint8_t op, unsigned clocks) {
	bool const string = (op >= 0x6C && op < 0x70) || (op >= 0xA4 && op < 0xB0 && (op & 0xFE) != 0xA8);
	if (!string) {
		necOp(op);
		nec.prefixed = 0;
		return;
	}
	uint16_t left = NEC_W(NEC_CW);
	NEC_CLK(clocks);
	if (left) {
		do {
			necString(op);
			left--;
		} while (left && necStays(kind, op) && nec.clock + (int64_t) necCycles * NEC_UNIT < necUntil);
	}
	NEC_W(NEC_CW) = left;
	if (left && necStays(kind, op)) {  // the time is up, or an interrupt may come: it goes on from there
		nec.again = nec.ip;
		nec.ip = nec.before;
		nec.repeat = (uint16_t) (op << 8 | kind | (nec.prefixed ? 4 : 0));
	}
	nec.prefixed = 0;
}

static void necRepeatStart(unsigned kind) {
	uint8_t op = necFetchOpcode();
	if (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E) {
		necSegment(op == 0x26 ? NEC_DS1 : op == 0x2E ? NEC_PS : op == 0x36 ? NEC_SS : NEC_DS0);
		op = necFetchOpcode();
	}
	necRepeat(kind, op, 2);
}

// ROL, ROR, ROLC, RORC, SHL, SHR, nothing and SHRA. once: the forms by one, which set V
static void necShift(unsigned m, uint32_t value, unsigned count, bool word, bool once) {
	uint32_t const top = word ? 0x8000 : 0x80, mask = ((top << 1) - 1);
	unsigned const bits = word ? 16 : 8, how = m >> 3 & 7;
	uint32_t a = value;
	if (!count || how == 6) {
		return;
	}
	if (how < 4) {
		for (unsigned i = 0; i < count; i++) {
			uint32_t const carry = NEC_CF;
			if (how & 1) {
				nec.carry = a & 1;
				a = a >> 1 | (how == 1 ? (uint32_t) nec.carry : carry) << (bits - 1);
			} else {
				nec.carry = (int32_t) (a & top);
				a = (a << 1 | (how == 0 ? NEC_CF : carry)) & mask;
			}
		}
		NEC_CLK(once ? 0 : count);
	} else {
		NEC_CLK(count);
		if (how == 4) {
			a = count < 32 ? a << count : 0;
			nec.carry = (int32_t) (a & top << 1);
		} else {
			int32_t const whole = how == 7 ? (word ? (int16_t) a : (int8_t) a) : (int32_t) a;
			int32_t const last = whole >> (count - 1 < 31 ? count - 1 : 31);
			nec.carry = last & 1;
			a = (uint32_t) (last >> 1);
		}
		a &= mask;
		necSzp(a, word);
	}
	necRmBack(m, a, word);
	if (once) {
		nec.over = how == 7 ? 0 : (int32_t) ((value ^ a) & top);
	}
}

static void necDivide(uint32_t by, bool word, bool isSigned) {
	uint32_t const whole = word ? (uint32_t) NEC_W(NEC_DW) << 16 | NEC_W(NEC_AW) : NEC_W(NEC_AW);
	uint32_t quotient = 0, rest = 0;
	bool fits = false;
	if (by && isSigned) {
		int64_t const a = word ? (int32_t) whole : (int16_t) whole, b = word ? (int16_t) by : (int8_t) by;
		int64_t const q = a / b;
		quotient = (uint32_t) q, rest = (uint32_t) (a % b);
		fits = q <= (word ? 0x7FFF : 0x7F) && q >= -(word ? 0x7FFF : 0x7F);
	} else if (by) {
		quotient = whole / by, rest = whole % by;
		fits = quotient <= (word ? 0xFFFF : 0xFF);
	}
	if (NEC_KIND != NEC_V33 || !by) {
		nec.carry = nec.over = by && fits;
	}
	if (!fits) {
		necTo(NEC_DIVIDE, NEC_FROM_CPU);
	}
	if (!fits && (NEC_KIND != NEC_V33 || !by)) {  // (the V33 leaves the lower half of a quotient that is too large)
		return;
	}
	if (word) {
		NEC_W(NEC_AW) = (uint16_t) quotient, NEC_W(NEC_DW) = (uint16_t) rest;
	} else {
		NEC_W(NEC_AW) = (uint16_t) ((quotient & 0xFF) | (rest & 0xFF) << 8);
	}
}

// ADD4S, SUB4S and CMP4S, on strings of decimal digits
static void necDecimals(unsigned how) {
	unsigned const count = (necB(NEC_CL) + 1u) / 2;
	uint16_t from = NEC_W(NEC_IX), to = NEC_W(NEC_IY);
	nec.zero = 0;
	int carry = 0;
	for (unsigned i = 0; i < count; i++, from++, to++) {
		uint32_t const place = ((uint32_t) NEC_W(NEC_DS1) << 4) + to;
		uint8_t const b = necRead8(necSeg(NEC_DS0) + from), a = necRead8(place);
		int const x = (a >> 4) * 10 + (a & 15), y = (b >> 4) * 10 + (b & 15);
		int result = how == 0 ? x + y + carry : x - y - carry;
		carry = how == 0 ? result > 99 : result < 0;
		result = how == 0 ? result % 100 : result + (carry ? 100 : 0);
		uint8_t const digits = (uint8_t) ((unsigned) (result / 10) << 4 | (unsigned) (result % 10));
		if (how != 2) {
			necWrite8(place, digits);
		}
		nec.zero |= digits != 0;
		NEC_T(19, 19, how == 2 ? 14 : 18);
	}
	nec.carry = carry;
	NEC_T(7, 7, 2);
}

// INS and EXT: up to 16 bits of AW to the bit string at DS1:IY, and of the one at DS0:IX to AW. How many less one and the first one's
// place in its word are in the lower four bits of byte registers; the place moves on, and with it IY or IX past the end of a word.
static void necBits(bool insert, bool byNumber) {
	unsigned const m = necFetch(), start = necB(m & 7) & 15, count = ((byNumber ? necFetch() : necB(m >> 3 & 7)) & 15) + 1, end = start + count;
	uint32_t const mask = (1u << count) - 1;
	uint16_t* const place = &NEC_W(insert ? NEC_IY : NEC_IX);
	uint32_t const segment = insert ? (uint32_t) NEC_W(NEC_DS1) << 4 : necSeg(NEC_DS0);
	uint32_t bits = necRead16(segment + *place);
	if (insert) {
		uint32_t const wanted = (NEC_W(NEC_AW) & mask) << start;
		necWrite16(segment + *place, (uint16_t) ((bits & ~(mask << start)) | wanted));
		if (end > 15) {
			*place += 2;
			necWrite16(segment + *place, (uint16_t) ((necRead16(segment + *place) & ~(mask << start >> 16)) | wanted >> 16));
		}
	} else {
		if (end > 15) {
			*place += 2;
			bits |= (uint32_t) necRead16(segment + *place) << 16;
		}
		NEC_W(NEC_AW) = (uint16_t) (bits >> start & mask);
	}
	necBSet(m & 7, end & 15);
	if (insert) {
		byNumber ? NEC_TA(103, 103, 77, 87, 69, *place) : NEC_TA(113, 113, 77, 117, 69, *place);
	} else {
		byNumber ? NEC_TA(52, 52, 63, 44, 62, *place) : NEC_TA(59, 59, 63, 55, 62, *place);
	}
}

#if NEC_ON_CHIP

static unsigned necBankOf(void) {
	unsigned const m = necFetch();
	return m >= 0xC0 ? NEC_W(15 - (m & 7)) & 7 : 0;
}

#endif

static void necExtra(void) {  // after 0F
	uint8_t const op = necFetch();
	if (op >= 0x10 && op < 0x20) {  // TEST1, CLR1, SET1 and NOT1, by CL or a number
		static const uint8_t clocks[8] = { 3, 5, 4, 4, 4, 6, 5, 5 };  // (the V33: always 4)
		bool const word = op & 1;
		unsigned const m = necFetch();
		uint32_t value = necRm(m, word);
		NEC_CLK(NEC_KIND == NEC_V33 ? 4 : clocks[op >> 1 & 7]);
		uint32_t const bit = 1u << ((op & 8 ? necFetch() : necB(NEC_CL)) & (word ? 15 : 7));
		switch (op >> 1 & 3) {
		case 0:
			nec.zero = (value & bit) != 0;
			nec.carry = nec.over = 0;
			return;
		case 1: value &= ~bit; break;
		case 2: value |= bit; break;
		default: value ^= bit; break;
		}
		necRmBack(m, value, word);
		return;
	}
	switch (op) {
	case 0x20: necDecimals(0); break;
	case 0x22: necDecimals(1); break;
	case 0x26: necDecimals(2); break;
	case 0x31: case 0x33: case 0x39: case 0x3B:
		necBits(!(op & 2), op & 8);
		break;
	#if NEC_ON_CHIP
	case 0x25: {  // MOVSPA
		unsigned const bank = NEC_W(NEC_PSW_SAVE) >> 12 & 7;
		NEC_W(NEC_SS) = nec.ram[bank * 16 + NEC_SS];
		NEC_W(NEC_SP) = nec.ram[bank * 16 + NEC_SP];
		NEC_CLK(16);
		break;
	}
	#endif
	case 0x28: case 0x2A: {  // ROL4 and ROR4
		unsigned const m = necFetch(), value = necRm(m, false), low = necB(NEC_AL) & 15;
		if (op == 0x28) {
			necBSet(NEC_AL, (uint8_t) ((necB(NEC_AL) & 0xF0) | value >> 4));
			necRmBack(m, (value << 4 | low) & 0xFF, false);
			m >= 0xC0 ? NEC_T(13, 13, 9) : NEC_T(28, 28, 15);
		} else {
			necBSet(NEC_AL, (uint8_t) ((necB(NEC_AL) & 0xF0) | (value & 15)));
			necRmBack(m, low << 4 | value >> 4, false);
			m >= 0xC0 ? NEC_T(17, 17, 13) : NEC_T(32, 32, 19);
		}
		break;
	}
	#if NEC_ON_CHIP
	case 0x2D:  // BRKCS
		necToBank(necBankOf());
		NEC_CLK(15);
		break;
	case 0x91: {  // RETRBI
		uint16_t const psw = NEC_W(NEC_PSW_SAVE);
		necJump(NEC_W(NEC_PC_SAVE));
		necPswSet(psw);
		nec.bank = psw >> 12 & 7;
		NEC_CLK(12);
		break;
	}
	case 0x92:  // FINT
		nec.inService &= (uint8_t) (nec.inService - 1);
		nec.hold = 1;
		NEC_CLK(2);
		break;
	case 0x94: {  // TSKSW
		unsigned const bank = necBankOf();
		NEC_W(NEC_PSW_SAVE) = necPsw();
		NEC_W(NEC_PC_SAVE) = nec.ip;
		nec.bank = (uint8_t) bank;
		necJump(NEC_W(NEC_PC_SAVE));
		necPswSet(NEC_W(NEC_PSW_SAVE));
		NEC_CLK(20);
		break;
	}
	case 0x95: {  // MOVSPB
		unsigned const bank = necBankOf();
		nec.ram[bank * 16 + NEC_SS] = NEC_W(NEC_SS);
		nec.ram[bank * 16 + NEC_SP] = NEC_W(NEC_SP);
		NEC_CLK(11);
		break;
	}
	#endif
	default:
		break;
	}
}

static bool necCondition(unsigned n) {
	bool yes;
	switch (n >> 1 & 7) {
	case 0: yes = NEC_OF; break;
	case 1: yes = NEC_CF; break;
	case 2: yes = NEC_ZF; break;
	case 3: yes = NEC_CF || NEC_ZF; break;
	case 4: yes = NEC_SF; break;
	case 5: yes = NEC_PF; break;
	case 6: yes = NEC_SF != NEC_OF; break;
	default: yes = NEC_ZF || NEC_SF != NEC_OF; break;
	}
	return yes != (n & 1);
}

static void necAdjust4(int low, int high) {  // ADJ4A and ADJ4S
	uint8_t al = necB(NEC_AL);
	if (NEC_AF || (al & 15) > 9) {
		uint16_t const sum = (uint16_t) (al + low);
		al = (uint8_t) sum;
		nec.aux = 1;
		nec.carry |= sum & 0x100;
	}
	if (NEC_CF || al > 0x9F) {
		al = (uint8_t) (al + high);
		nec.carry = 1;
	}
	necBSet(NEC_AL, al);
	necSzp(al, false);
	NEC_T(3, 3, 2);
}

static void necAdjustB(int low, int high) {  // ADJBA and ADJBS
	uint8_t const al = necB(NEC_AL);
	bool const past = NEC_AF || (al & 15) > 9;
	if (past) {
		necBSet(NEC_AH, (uint8_t) (necB(NEC_AH) + high));
	}
	necBSet(NEC_AL, (uint8_t) (al + (past ? low : 0)) & 15);
	nec.aux = nec.carry = past;
	NEC_T(7, 7, 4);
}

static void necLoop(bool go, unsigned clocks) {
	int8_t const by = (int8_t) necFetch();
	if (go) {
		nec.ip = (uint16_t) (nec.ip + by);
	}
	go ? NEC_T(clocks, clocks, 6) : NEC_T(5, 5, 3);
}

static void necOp(uint8_t op) {
	bool const word = op & 1;
	if (op < 0x40) {
		unsigned const how = op >> 3;
		switch (op & 7) {
		case 0: case 1: {
			unsigned const m = necFetch();
			uint32_t const b = necReg(m, word), a = necRm(m, word);
			uint32_t const result = necAlu(how, a, b, word);
			if (how != 7) {
				necRmBack(m, result, word);
				m >= 0xC0 ? NEC_CLK(2) : word ? NEC_TA(24, 24, 11, 16, 7, nec.ea) : NEC_T(16, 16, 7);
			} else {
				m >= 0xC0 ? NEC_CLK(2) : word ? NEC_TA(15, 15, 8, 11, 6, nec.ea) : NEC_T(11, 11, 6);
			}
			return;
		}
		case 2: case 3: {
			unsigned const m = necFetch();
			uint32_t const a = necReg(m, word), b = necRm(m, word);
			uint32_t const result = necAlu(how, a, b, word);
			if (how != 7) {
				necRegSet(m, result, word);
			}
			m >= 0xC0 ? NEC_CLK(2) : word ? NEC_TA(15, 15, 8, 11, 6, nec.ea) : NEC_T(11, 11, 6);
			return;
		}
		case 4: case 5: {
			uint32_t const b = word ? necFetch16() : necFetch();
			uint32_t const result = necAlu(how, word ? NEC_W(NEC_AW) : necB(NEC_AL), b, word);
			if (how != 7) {
				necRegSet(0, result, word);
			}
			NEC_T(4, 4, 2);
			return;
		}
		default:
			break;
		}
		static const uint8_t segments[4] = { NEC_DS1, NEC_PS, NEC_SS, NEC_DS0 };
		unsigned const segment = segments[how & 3];
		if (op == 0x0F) {
			necExtra();
		} else if (op < 0x20) {
			if (word) {
				NEC_W(segment) = necPop();
				nec.hold = segment == NEC_SS ? 1 : nec.hold;
			} else {
				necPush(NEC_W(segment));
			}
			NEC_T(12, 8, word ? 5 : 3);
		} else if (!word) {
			necSegment(segment);
			necOp(necFetchOpcode());
			nec.prefixed = 0;
		} else if (op == 0x27) {
			necAdjust4(6, 0x60);
		} else if (op == 0x2F) {
			necAdjust4(-6, -0x60);
		} else if (op == 0x37) {
			necAdjustB(6, necB(NEC_AL) > 0xF9 ? 2 : 1);
		} else {
			necAdjustB(-6, necB(NEC_AL) < 6 ? -2 : -1);
		}
		return;
	}
	switch (op) {
	case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
	case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: {
		uint16_t* const r = &NEC_W(15 - (op & 7));
		*r = (uint16_t) necStep(*r, op & 8, true);
		NEC_CLK(2);
		break;
	}
	case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
		if (op == 0x54) {  // SP itself, as it is after
			NEC_W(NEC_SP) -= 2;
			necWrite16(((uint32_t) NEC_W(NEC_SS) << 4) + NEC_W(NEC_SP), NEC_W(NEC_SP));
		} else {
			necPush(NEC_W(15 - (op & 7)));
		}
		NEC_T(12, 8, 3);
		break;
	case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F: {
		uint16_t const data = necPop();
		NEC_W(15 - (op & 7)) = data;
		NEC_T(12, 8, 5);
		break;
	}
	case 0x60: {  // PUSH R
		uint16_t const sp = NEC_W(NEC_SP);
		for (unsigned i = 0; i < 8; i++) {
			necPush(i == 4 ? sp : NEC_W(15 - i));
		}
		NEC_T(67, 35, 20);
		break;
	}
	case 0x61:  // POP R
		for (unsigned i = 8; i-- > 0;) {
			uint16_t const data = necPop();
			if (i != 4) {
				NEC_W(15 - i) = data;
			}
		}
		NEC_T(75, 43, 22);
		break;
	case 0x62: {  // CHKIND
		unsigned const m = necFetch();
		int const low = (int16_t) necRm(m, true), high = (int16_t) necRmNext(), value = (int16_t) necReg(m, true);
		if (value < low || value > high) {
			necTo(NEC_CHKIND, NEC_FROM_CPU);
		}
		NEC_CLK(20);
		break;
	}
	#if NEC_ON_CHIP
	case 0x63:  // BRKN
		necTo(necFetch(), NEC_FROM_BRKN);
		NEC_CLK(50);
		break;
	case 0xF1:  // BRKS
		necTo(necFetch(), NEC_FROM_BRKS);
		NEC_CLK(50);
		break;
	#endif
	case 0x64: necRepeatStart(0); break;
	case 0x65: necRepeatStart(1); break;
	case 0x68:
		necPush(necFetch16());
		NEC_TA(12, 12, 5, 8, 5, NEC_W(NEC_SP));
		break;
	case 0x6A:
		necPush((uint16_t) (int8_t) necFetch());
		NEC_TA(11, 11, 5, 7, 3, NEC_W(NEC_SP));
		break;
	case 0x69: case 0x6B: {
		unsigned const m = necFetch();
		int32_t const a = (int16_t) necRm(m, true), b = op == 0x69 ? (int16_t) necFetch16() : (int8_t) necFetch(), result = a * b;
		nec.carry = nec.over = result != (int16_t) result;
		necRegSet(m, (uint32_t) result, true);
		if (op == 0x69) {
			m >= 0xC0 ? NEC_T(42, 42, 12) : NEC_T(52, 48, 16);
		} else {
			m >= 0xC0 ? NEC_T(34, 34, 12) : NEC_T(44, 40, 16);
		}
		break;
	}
	case 0x6C: case 0x6D: case 0x6E: case 0x6F: case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
		necString(op);
		break;
	case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
	case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
		nec.emptied = 1;
		int8_t const by = (int8_t) necFetch();
		bool const go = necCondition(op);
		if (go) {
			nec.ip = (uint16_t) (nec.ip + by);
		}
		go ? NEC_T(10, 10, 3) : NEC_T(4, 4, 3);
		break;
	}
	case 0x80: case 0x81: case 0x82: case 0x83: {
		unsigned const m = necFetch(), how = m >> 3 & 7;
		uint32_t const a = necRm(m, word);
		uint32_t const b = op == 0x81 ? necFetch16() : op == 0x83 ? (uint16_t) (int8_t) necFetch() : necFetch();
		if (m >= 0xC0) {
			NEC_T(4, 4, 2);
		} else if (word) {
			how == 7 ? NEC_TA(17, 17, 8, 13, 6, nec.ea) : NEC_TA(26, 26, 11, 18, 7, nec.ea);
		} else {
			how == 7 ? NEC_T(13, 13, 6) : NEC_T(18, 18, 7);
		}
		uint32_t const result = necAlu(how, a, b, word);
		if (how != 7) {
			necRmBack(m, result, word);
		}
		break;
	}
	case 0x84: case 0x85: {
		unsigned const m = necFetch();
		uint32_t const b = necReg(m, word);
		necAlu(4, necRm(m, word), b, word);
		m >= 0xC0 ? NEC_CLK(2) : word ? NEC_TA(14, 14, 8, 10, 6, nec.ea) : NEC_T(10, 10, 6);
		break;
	}
	case 0x86: case 0x87: {
		unsigned const m = necFetch();
		uint32_t const b = necReg(m, word), a = necRm(m, word);
		necRegSet(m, a, word);
		necRmBack(m, b, word);
		m >= 0xC0 ? NEC_CLK(3) : word ? NEC_TA(24, 24, 12, 16, 8, nec.ea) : NEC_T(16, 18, 8);
		break;
	}
	case 0x88: case 0x89: {
		unsigned const m = necFetch();
		necRmPut(m, necReg(m, word), word);
		m >= 0xC0 ? NEC_CLK(2) : word ? NEC_TA(13, 13, 5, 9, 3, nec.ea) : NEC_T(9, 9, 3);
		break;
	}
	case 0x8A: case 0x8B: {
		unsigned const m = necFetch();
		necRegSet(m, necRm(m, word), word);
		m >= 0xC0 ? NEC_CLK(2) : word ? NEC_TA(15, 15, 7, 11, 5, nec.ea) : NEC_T(11, 11, 5);
		break;
	}
	case 0x8C: case 0x8E: {
		static const uint8_t segments[4] = { NEC_DS1, NEC_PS, NEC_SS, NEC_DS0 };
		unsigned const m = necFetch(), n = m >> 3 & 7;
		if (op == 0x8E) {
			uint16_t const data = (uint16_t) necRm(m, true);
			m >= 0xC0 ? NEC_CLK(2) : NEC_TA(15, 15, 7, 11, 5, nec.ea);
			if (n < 4) {
				NEC_W(segments[n]) = data;
			}
			nec.hold = 1;
		} else if (n < 4) {
			necRmPut(m, NEC_W(segments[n]), true);
			m >= 0xC0 ? NEC_CLK(2) : NEC_TA(14, 14, 5, 10, 3, nec.ea);
		}
		break;
	}
	case 0x8D: {
		unsigned const m = necFetch();
		if (m < 0xC0) {
			necAddress(m);
			necRegSet(m, nec.eo, true);
		}
		NEC_T(4, 4, 2);
		break;
	}
	case 0x8F: {
		unsigned const m = necFetch();
		uint16_t const data = necPop();
		necRmPut(m, data, true);
		NEC_CLK(21);
		break;
	}
	case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
		uint16_t* const r = &NEC_W(15 - (op & 7));
		uint16_t const data = *r;
		*r = NEC_W(NEC_AW);
		NEC_W(NEC_AW) = data;
		NEC_CLK(3);
		break;
	}
	case 0x98:
		necBSet(NEC_AH, necB(NEC_AL) & 0x80 ? 0xFF : 0);
		NEC_CLK(2);
		break;
	case 0x99:
		NEC_W(NEC_DW) = necB(NEC_AH) & 0x80 ? 0xFFFF : 0;
		NEC_CLK(4);
		break;
	case 0x9A: {
		uint16_t const offset = necFetch16(), segment = necFetch16();
		necPush(NEC_W(NEC_PS));
		necPush(nec.ip);
		NEC_W(NEC_PS) = segment;
		necJump(offset);
		NEC_TA(29, 29, 13, 21, 9, NEC_W(NEC_SP));
		break;
	}
	case 0x9B:
		if (!nec.poll) {
			nec.ip--;
		}
		NEC_CLK(5);
		break;
	case 0x9C:
		necPush(necPsw());
		NEC_T(12, 8, 3);
		break;
	case 0x9D:
		necPswSet(necPop());
		NEC_T(12, 8, 5);
		if (nec.tf) {
			necOp(necFetchOpcode());
			necTo(NEC_TRAP, NEC_FROM_CPU);
		}
		break;
	case 0x9E:
		necPswSet((uint16_t) ((necPsw() & 0xFF00) | (necB(NEC_AH) & 0xD5)));
		NEC_T(3, 3, 2);
		break;
	case 0x9F:
		necBSet(NEC_AH, (uint8_t) necPsw());
		NEC_T(3, 3, 2);
		break;
	case 0xA0: case 0xA1: {
		uint16_t const at = necFetch16();
		necRegSet(0, word ? necRead16(necSeg(NEC_DS0) + at) : necRead8(necSeg(NEC_DS0) + at), word);
		word ? NEC_TA(14, 14, 7, 10, 5, at) : NEC_T(10, 10, 5);
		break;
	}
	case 0xA2: case 0xA3: {
		uint16_t const at = necFetch16();
		if (word) {
			necWrite16(necSeg(NEC_DS0) + at, NEC_W(NEC_AW));
			NEC_TA(13, 13, 5, 9, 3, at);
		} else {
			necWrite8(necSeg(NEC_DS0) + at, necB(NEC_AL));
			NEC_T(9, 9, 3);
		}
		break;
	}
	case 0xA8:
		necAlu(4, necB(NEC_AL), necFetch(), false);
		NEC_T(4, 4, 2);
		break;
	case 0xA9:
		necAlu(4, NEC_W(NEC_AW), necFetch16(), true);
		NEC_T(4, 4, 2);
		break;
	case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
		necBSet(op & 7, necFetch());
		NEC_T(4, 4, 2);
		break;
	case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: {
		uint16_t const data = necFetch16();
		NEC_W(15 - (op & 7)) = data;
		NEC_T(4, 4, 2);
		break;
	}
	case 0xC0: case 0xC1: case 0xD2: case 0xD3: {
		unsigned const m = necFetch();
		uint32_t const value = necRm(m, word);
		unsigned const count = op < 0xD0 ? necFetch() : necB(NEC_CL);
		m >= 0xC0 ? NEC_T(7, 7, 2) : word ? NEC_T(27, 19, 6) : NEC_T(19, 19, 6);
		necShift(m, value, count, word, false);
		break;
	}
	case 0xD0: case 0xD1: {
		unsigned const m = necFetch();
		uint32_t const value = necRm(m, word);
		m >= 0xC0 ? NEC_T(6, 6, 2) : word ? NEC_T(24, 16, 7) : NEC_T(16, 16, 7);
		necShift(m, value, 1, word, true);
		break;
	}
	case 0xC2: case 0xC3: {
		uint16_t const more = op == 0xC2 ? necFetch16() : 0;
		necJump(necPop());
		NEC_W(NEC_SP) += more;
		op == 0xC2 ? NEC_T(24, 24, 10) : NEC_T(19, 19, 10);
		break;
	}
	case 0xC4: case 0xC5: {
		unsigned const m = necFetch();
		uint16_t const data = (uint16_t) necRm(m, true);
		necRegSet(m, data, true);
		NEC_W(op == 0xC4 ? NEC_DS1 : NEC_DS0) = necRmNext();
		NEC_TA(26, 26, 14, 18, 10, nec.ea);
		break;
	}
	case 0xC6: case 0xC7: {
		unsigned const m = necFetch();
		if (m < 0xC0) {
			necAddress(m);
		}
		necRmBack(m, word ? necFetch16() : necFetch(), word);
		NEC_CLK(m >= 0xC0 ? 4 : word ? 15 : 11);
		break;
	}
	case 0xC8: {  // PREPARE
		uint16_t const room = necFetch16();
		uint8_t const level = necFetch();
		NEC_CLK(23);
		necPush(NEC_W(NEC_BP));
		uint16_t const frame = NEC_W(NEC_SP);
		for (unsigned i = 1; i < level; i++) {
			NEC_W(NEC_BP) -= 2;
			necPush(necRead16(necSeg(NEC_SS) + NEC_W(NEC_BP)));
			NEC_CLK(16);
		}
		if (level) {
			necPush(frame);
		}
		NEC_W(NEC_BP) = frame;
		NEC_W(NEC_SP) -= room;
		break;
	}
	case 0xC9:
		NEC_W(NEC_SP) = NEC_W(NEC_BP);
		NEC_W(NEC_BP) = necPop();
		NEC_CLK(8);
		break;
	case 0xCA: case 0xCB: {
		uint16_t const more = op == 0xCA ? necFetch16() : 0;
		uint16_t const offset = necPop();
		NEC_W(NEC_PS) = necPop();
		necJump(offset);
		NEC_W(NEC_SP) += more;
		op == 0xCA ? NEC_T(32, 32, 16) : NEC_T(29, 29, 16);
		break;
	}
	case 0xCC:
		necTo(NEC_BREAKPOINT, NEC_FROM_CPU);
		NEC_T(50, 50, 24);
		break;
	case 0xCD:
		necTo(necFetch(), NEC_FROM_CPU);
		NEC_T(50, 50, 24);
		break;
	case 0xCE:
		if (NEC_OF) {
			necTo(NEC_BRKV, NEC_FROM_CPU);
			NEC_T(52, 52, 26);
		} else {
			NEC_CLK(3);
		}
		break;
	case 0xCF: {
		uint16_t const offset = necPop();
		NEC_W(NEC_PS) = necPop();
		necJump(offset);
		necOp(0x9D);
		NEC_T(39, 39, 19);
		break;
	}
	case 0xD4:
		necFetch();
		NEC_W(NEC_AW) = (uint16_t) (necB(NEC_AL) / 10 << 8 | necB(NEC_AL) % 10);
		necSzp(NEC_W(NEC_AW), false);
		NEC_T(15, 15, 12);
		break;
	case 0xD5:
		necFetch();
		NEC_W(NEC_AW) = (uint8_t) (necB(NEC_AH) * 10 + necB(NEC_AL));
		necSzp(NEC_W(NEC_AW), false);
		NEC_T(7, 7, 8);
		break;
	case 0xD6:
		necBSet(NEC_AL, NEC_CF ? 0xFF : 0);
		NEC_CLK(3);
		break;
	case 0xD7:
		necBSet(NEC_AL, necRead8(necSeg(NEC_DS0) + (uint16_t) (NEC_W(NEC_BW) + necB(NEC_AL))));
		NEC_T(9, 9, 5);
		break;
	case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
		necRm(necFetch(), false);
		NEC_CLK(2);
		break;
	case 0xE0: case 0xE1: case 0xE2:
		NEC_W(NEC_CW)--;
		necLoop(NEC_W(NEC_CW) && (op == 0xE2 || NEC_ZF == (op == 0xE1)), op == 0xE2 ? 13 : 14);
		break;
	case 0xE3:
		necLoop(!NEC_W(NEC_CW), 13);
		break;
	case 0xE4: case 0xE5: case 0xEC: case 0xED: {
		uint16_t const port = op & 8 ? NEC_W(NEC_DW) : necFetch();
		necRegSet(0, word ? necIn16(port) : NEC_IN(port), word);
		if (op & 8) {
			word ? NEC_TA(12, 12, 7, 8, 5, port) : NEC_T(8, 8, 5);
		} else {
			word ? NEC_TA(13, 13, 7, 9, 5, port) : NEC_T(9, 9, 5);
		}
		break;
	}
	case 0xE6: case 0xE7: case 0xEE: case 0xEF: {
		uint16_t const port = op & 8 ? NEC_W(NEC_DW) : necFetch();
		if (word) {
			necOut16(port, NEC_W(NEC_AW));
		} else {
			NEC_OUT(port, necB(NEC_AL));
		}
		word ? NEC_TA(12, 12, 5, 8, 3, port) : NEC_T(8, 8, 3);
		break;
	}
	case 0xE8: {
		uint16_t const by = necFetch16();
		necPush(nec.ip);
		necJump((uint16_t) (nec.ip + by));
		NEC_CLK(24);
		break;
	}
	case 0xE9: {
		uint16_t const by = necFetch16();
		necJump((uint16_t) (nec.ip + by));
		NEC_CLK(15);
		break;
	}
	case 0xEA: {
		uint16_t const offset = necFetch16(), segment = necFetch16();
		NEC_W(NEC_PS) = segment;
		necJump(offset);
		NEC_CLK(27);
		break;
	}
	case 0xEB: {
		int8_t const by = (int8_t) necFetch();
		nec.ip = (uint16_t) (nec.ip + by);
		NEC_CLK(12);
		break;
	}
	case 0xF0:
		nec.hold = 1;
		NEC_CLK(2);
		break;
	case 0xF2: necRepeatStart(2); break;
	case 0xF3: necRepeatStart(3); break;
	case 0xF4: nec.halted = 1; break;
	case 0xF5:
		nec.carry = !NEC_CF;
		NEC_CLK(2);
		break;
	case 0xF6: case 0xF7: {
		unsigned const m = necFetch();
		uint32_t const value = necRm(m, word), low = word ? NEC_W(NEC_AW) : necB(NEC_AL);
		bool const direct = m >= 0xC0;
		switch (m >> 3 & 7) {
		case 0:
			necSzp(value & (word ? necFetch16() : necFetch()), word);
			nec.carry = nec.over = 0;
			NEC_CLK(direct ? 4 : 11);
			break;
		case 2:
			necRmBack(m, ~value, word);
			NEC_CLK(direct ? 2 : 16);
			break;
		case 3:
			necRmBack(m, necAlu(5, 0, value, word), word);
			NEC_CLK(direct ? 2 : 16);
			break;
		case 4: case 5: {
			bool const isSigned = m & 8;
			uint32_t const result = !isSigned ? low * value : word ? (uint32_t) ((int16_t) low * (int16_t) value) : (uint32_t) ((int8_t) low * (int8_t) value);
			NEC_W(NEC_AW) = (uint16_t) result;
			if (word) {
				NEC_W(NEC_DW) = (uint16_t) (result >> 16);
			}
			nec.carry = nec.over = isSigned ? (word ? (int32_t) result != (int16_t) result : (int16_t) result != (int8_t) result) : (result >> (word ? 16 : 8)) != 0;
			if (isSigned) {
				direct ? NEC_T(47, 47, word ? 12 : 8) : NEC_T(57, 53, word ? 16 : 12);
			} else {
				direct ? NEC_T(30, 30, word ? 12 : 8) : NEC_T(36, 36, word ? 16 : 12);
			}
			break;
		}
		case 6: case 7: {
			bool const isSigned = m & 8;
			necDivide(value, word, isSigned);
			if (isSigned) {
				direct ? NEC_T(43, 43, word ? 24 : 17) : NEC_T(53, 49, word ? 28 : 20);
			} else {
				direct ? NEC_T(25, 25, word ? 19 : 11) : NEC_T(35, 31, word ? 23 : 15);
			}
			break;
		}
		default:
			break;
		}
		break;
	}
	case 0xF8: case 0xF9:
		nec.carry = op & 1;
		NEC_CLK(2);
		break;
	case 0xFA: case 0xFB:
		nec.ie = op & 1;
		NEC_CLK(2);
		break;
	case 0xFC: case 0xFD:
		nec.df = op & 1;
		NEC_CLK(2);
		break;
	case 0xFE: case 0xFF: {
		unsigned const m = necFetch(), how = m >> 3 & 7;
		uint32_t const value = necRm(m, word);
		bool const direct = m >= 0xC0;
		if (how < 2) {
			necRmBack(m, necStep(value, how, word), word);
			direct ? NEC_CLK(2) : word ? NEC_T(24, 16, 7) : NEC_T(16, 16, 7);
			break;
		}
		if (!word) {
			break;
		}
		switch (how) {
		case 2:
			necPush(nec.ip);
			necJump((uint16_t) value);
			NEC_CLK(direct ? 16 : 20);
			break;
		case 3: {
			uint16_t const segment = NEC_W(NEC_PS);
			NEC_W(NEC_PS) = necRmNext();
			necPush(segment);
			necPush(nec.ip);
			necJump((uint16_t) value);
			NEC_CLK(direct ? 16 : 26);
			break;
		}
		case 4:
			necJump((uint16_t) value);
			NEC_CLK(13);
			break;
		case 5:
			NEC_W(NEC_PS) = necRmNext();
			necJump((uint16_t) value);
			NEC_CLK(15);
			break;
		case 6:
			necPush((uint16_t) value);
			NEC_CLK(4);
			break;
		default:
			break;
		}
		break;
	}
	default:
		NEC_CLK(10);
		break;
	}
}

// --- Running ---

// The instruction queue, roughly: a byte takes four clocks (on 16 bits two, on the V33 one), hidden behind instructions that leave the
// bus alone
static void necPrefetch(void) {
	uint32_t const each = NEC_KIND == NEC_V33 ? 1 : NEC_WIDE ? 2 : 4;
	int const size = NEC_WIDE ? 6 : 4;
	int queue = nec.queue;
	uint32_t rest = necCycles;
	if (queue < 0) {
		uint32_t const lacks = (uint32_t) -queue, room = rest ? (rest - 1) / each : 0, hidden = lacks < room ? lacks : room;
		rest -= hidden * each, necSpent += (lacks - hidden) * each;
		queue = 0;
	}
	if (nec.emptied) {
		nec.queue = 0;
		nec.emptied = 0;
		return;
	}
	if (queue < size) {
		uint32_t const more = rest / each, room = (uint32_t) (size - queue);
		queue += (int) (more < room ? more : room);
	}
	nec.queue = (int8_t) queue;
}

static void necTook(void) {
	nec.clock += (int64_t) (necCycles + necSpent) * NEC_UNIT;
	necCycles = necSpent = 0;
}

#if NEC_ON_CHIP

static inline void necTimers(void) {
	static const uint32_t sources[NEC_TIMERS] = { NEC_FROM_TU0, NEC_FROM_TU1, NEC_FROM_TU1 | NEC_FROM_TU2, NEC_FROM_TB };
	int64_t const now = nec.clock;
	if (__builtin_expect(!((nec.at[0] <= now) | (nec.at[1] <= now) | (nec.at[2] <= now) | (nec.at[3] <= now)), 1)) {
		return;
	}
	for (unsigned i = 0; i < NEC_TIMERS; i++) {
		while (nec.at[i] <= nec.clock) {
			nec.pending |= sources[i];
			nec.at[i] = nec.period[i] ? nec.at[i] + nec.period[i] : NEC_NEVER;
		}
	}
}

// What the parts on the chip do before an instruction. false: there is none now
static bool necParts(void) {
	necTimers();
	if (nec.halted) {
		unsigned priority;
		if (!(nec.pending & NEC_FROM_INT) && necNext(nec.pending & nec.enabled, &priority) < 0) {
			int64_t next = necUntil;
			for (unsigned i = 0; i < NEC_TIMERS; i++) {
				next = nec.at[i] < next ? nec.at[i] : next;
			}
			nec.clock = next;
			return false;
		}
		nec.halted = 0;
	}
	if (nec.dma >= 0) {
		necDma();
		necTook();
		return false;
	}
	return true;
}

#endif

#ifdef NEC_LOUD
// Once some rounds of a short loop have left the whole chip as it was, without a write and without reading anything that may change, all further
// ones up to the next timer or the end of the run do too. It may take several to come back to the same, as with a loop in a loop: the chip is kept
// at the 1st, 2nd, 4th, 8th round and so on, and each round is compared with the last one kept.
static struct {
	struct Nec chip;       // some rounds ago
	uint32_t rounds, keep; // since the last write or change, 0 while there is no chip here; at which of them it is kept next
} necTurn;

static void necTurnEnds(void) {
	size_t const clock = sizeof(nec.clock);
	_Static_assert(offsetof(struct Nec, clock) == 0, "the clock comes first");
	if (NEC_LOUD || ((nec.dmaMode[0] | nec.dmaMode[1]) & 0x0C)) {
		NEC_LOUD = 0;
		necTurn.rounds = 0, necTurn.keep = 1;
		return;
	}
	if (necTurn.rounds && necTurn.chip.ip == nec.ip && !memcmp((const char*) &necTurn.chip + clock, (const char*) &nec + clock, sizeof(nec) - clock)) {
		int64_t const length = nec.clock - necTurn.chip.clock;
		int64_t until = necUntil;
		for (unsigned i = 0; i < NEC_TIMERS; i++) {
			until = nec.at[i] < until ? nec.at[i] : until;
		}
		nec.clock += until > nec.clock ? (until - 1 - nec.clock) / length * length : 0;
		necTurn.rounds = 0, necTurn.keep = 1;
		return;
	}
	if (++necTurn.rounds >= necTurn.keep) {
		memcpy(&necTurn.chip, &nec, sizeof(nec));
		necTurn.rounds = necTurn.keep, necTurn.keep = necTurn.keep < 1u << 30 ? necTurn.keep * 2 : necTurn.keep;
	}
}
#endif

static inline void necTurns(void) {
	#ifdef NEC_LOUD
	enum { NEAR = 64 };
	if ((uint16_t) (nec.before - nec.ip) < NEAR) {
		necTook();
		necTurnEnds();
	}
	#endif
}

static void necRun(int64_t until) {
	necUntil = until;
	necCycles = necSpent = 0;
	#ifdef NEC_LOUD
	NEC_LOUD = 1;  // (what others have written since the last run is new)
	#endif
	while (nec.clock < necUntil) {
		#if NEC_ON_CHIP
		if (!necParts()) {
			continue;
		}
		#else
		if (nec.halted && !nec.pending) {
			nec.clock = necUntil;
			break;
		}
		nec.halted = 0;
		#endif
		nec.before = nec.ip;
		if (!nec.hold && (nec.pending & nec.enabled) && ((nec.pending & NEC_FROM_NMI) || nec.ie)) {
			necServe();
			necTook();
		}
		nec.hold = 0;
		if (nec.repeat) {
			uint16_t const what = nec.repeat;
			nec.repeat = 0;
			nec.ip = nec.again;
			nec.prefixed = what >> 2 & 1;
			necRepeat(what & 3, (uint8_t) (what >> 8), NEC_RESUMED);
		} else {
			necOp(necFetchOpcode());
		}
		necPrefetch();
		necTurns();
		necTook();
		if (NEC_ON_CHIP && ((nec.dmaMode[0] | nec.dmaMode[1]) & 0x0C) && ((nec.dmaMode[0] & 0x0C) == 0x0C || (nec.dmaMode[1] & 0x0C) == 0x0C)) {
			unsigned const other = !nec.dmaLast;
			nec.dma = (int8_t) ((nec.dmaMode[other] & 0x0C) == 0x0C ? other : nec.dmaLast);
		}
	}
}

static void necFrame(int64_t clocks) {
	nec.clock -= clocks;
	for (unsigned i = 0; i < NEC_TIMERS; i++) {
		nec.at[i] = nec.at[i] == NEC_NEVER ? NEC_NEVER : nec.at[i] - clocks;
	}
}

static void necReset(void) {
	int64_t const clock = nec.clock;
	uint16_t ram[128];
	memcpy(ram, nec.ram, sizeof(ram));
	memset(&nec, 0, sizeof(nec));
	nec.clock = clock;
	nec.zero = nec.parity = 1;
	nec.enabled = NEC_FROM_INT | NEC_FROM_NMI;
	nec.poll = 1;
	nec.md = !NEC_SECURE;
	nec.emptied = 1;
	for (unsigned i = 0; i < NEC_TIMERS; i++) {
		nec.at[i] = NEC_NEVER;
	}
	#if NEC_ON_CHIP
	memcpy(nec.ram, ram, sizeof(ram));
	nec.ibrk = 1;
	memset(nec.priority, 7, sizeof(nec.priority));
	nec.dma = -1;
	nec.ramOn = 1;
	nec.timeBase = 20;
	nec.divider = 8;
	nec.registers[0xE1] = 0xFC;
	nec.refresh = 0xFFFF;
	nec.internal = 0xFFE00;
	nec.bank = 7;
	necCycles = 0;
	necTimer(3, (uint64_t) nec.divider << nec.timeBase, true);
	#endif
	NEC_W(NEC_SS) = NEC_W(NEC_DS0) = NEC_W(NEC_DS1) = 0;
	NEC_W(NEC_PS) = 0xFFFF;
}

static void necPower(void) {
	memset(&nec, 0, sizeof(nec));
	necReset();
}

static void necLoaded(void) {
	nec.tf &= 1, nec.ie &= 1, nec.df &= 1, nec.md &= 1;
	nec.queue = nec.queue < -6 || nec.queue > 6 ? 0 : nec.queue;
	#if NEC_ON_CHIP
	nec.bank &= 7;
	nec.ibrk &= 1, nec.f0 &= 1, nec.f1 &= 1, nec.dmaLast &= 1;
	nec.dma = nec.dma < 0 ? -1 : nec.dma & 1;
	nec.divider = nec.divider == 2 || nec.divider == 4 ? nec.divider : 8;
	nec.timeBase = nec.timeBase == 10 || nec.timeBase == 13 || nec.timeBase == 16 ? nec.timeBase : 20;
	for (unsigned i = 0; i < 5; i++) {
		nec.priority[i] &= 7;
	}
	for (unsigned i = 0; i < NEC_TIMERS; i++) {  // (a period as short as nothing would never end)
		nec.period[i] = nec.period[i] < 0 ? 0 : nec.period[i] > 0 && nec.period[i] < 12 ? 12 : nec.period[i];
		nec.at[i] = nec.at[i] < 0 ? 0 : nec.at[i];
	}
	#endif
}

#undef NEC_WIDE
#undef NEC_ON_CHIP
#undef NEC_UNIT
#undef NEC_SECURE
#undef NEC_W
#undef NEC_CLK
#undef NEC_T
#undef NEC_TA
#undef NEC_CF
#undef NEC_ZF
#undef NEC_SF
#undef NEC_OF
#undef NEC_AF
#undef NEC_PF
#undef NEC_NEVER
