/* Copyright (c) 2026 Knifethrower
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// How long the SCC68070 takes over each instruction, in clock periods: Tables 7 to 19 of Philips's data
// sheet (PCB68070, November 1985), which m68k.inc includes for M68K_SCC68070. The data sheet says the
// times have nothing in common with the MC68000's, and gives each instruction one figure with its bus
// cycles counted but not placed, so an instruction's whole time goes to M68K_IDLE before it runs, and its
// bus cycles all happen then; m_idle and m_wait give nothing.
//
// Where the tables are silent or odd, and what is done:
//   - MOVEA isn't listed: as MOVE to a register.
//   - CHK, TRAPV and the immediates to the CCR and SR aren't listed: 7 with the operand's time, 7, and
//     14, as the instructions like them. TRAP and an illegal instruction take the exception's time alone.
//   - DIVS is "169 maximum": always 169.
//   - ANDI.L to memory is printed as 24, where ADDI, SUBI, ORI and EORI have 26: as printed.
//   - Scc has a "Long" row (13, and 14 to memory) though it has one size: the "Byte, Word" row is used.
//   - MOVE to CCR and to SR are "10" from a register and from memory alike: the operand's time is added.
//   - A shift of a register is 13+3n: n is taken as the count, 0 to 63 from a register.
//   - TRAP, CHK's trap and division by zero aren't in Table 19: 55, as an illegal instruction.
//   - RTE from a long frame is 140: without the rerun, which isn't done (m_rte070).

// Table 7: an operand's address worked out and the operand read. A long's is 4 more wherever it is read.
static u32 m_ea070(u32 mode, u32 reg, bool isLong) {
	static const u8 times[12] = { 0, 0, 4, 4, 7, 11, 14, 8, 12, 11, 14, 4 };
	u32 kind = mode < 7 ? mode : 7 + reg;
	if (kind > 11) {
		return 0;
	}
	return times[kind] + (kind >= 2 && isLong ? 4 : 0);
}

// Table 16's columns for an address that is only worked out: (An), d(An), d(An,Xi), xxx.S, xxx.L, d(PC),
// d(PC,Xi), counted from 0; 7 for a mode the instruction doesn't have.
static u32 m_control070(u32 mode, u32 reg) {
	static const u8 kinds[12] = { 7, 7, 0, 7, 7, 1, 2, 3, 4, 5, 6, 7 };
	u32 kind = mode < 7 ? mode : 7 + reg;
	return kind > 11 ? 7 : kinds[kind];
}

// The clock periods of the instruction in ir, before it runs: irc is the word after it (MOVEM's mask),
// and the registers are as it will find them (a shift's count, DBcc's condition).
static u32 m_clocks070(u32 op) {
	u32 mode = op >> 3 & 7, reg = op & 7, size = op >> 6 & 3, high = op >> 9 & 7;
	bool isLong = size == 2, memory = mode >= 2;
	switch (op >> 12) {
	case 0x0:
		if (op & 0x100) {
			if (mode == 1) {  // MOVEP (Table 18)
				static const u8 movep[4] = { 22, 36, 25, 39 };
				return movep[size];
			}
			// a bit numbered by a register (Table 14)
			return (size == 0 ? 7 : memory ? 14 : 10) + (memory ? m_ea070(mode, reg, false) : 0);
		}
		if (high == 4) {  // a bit numbered in the instruction
			return (size == 0 ? 14 : memory ? 21 : 17) + (memory ? m_ea070(mode, reg, false) : 0);
		}
		if (mode == 7 && reg == 4) {  // to the CCR or SR
			return 14;
		}
		// ORI, ANDI, SUBI, ADDI, EORI, CMPI (Table 11)
		if (!memory) {
			return isLong ? 18 : 14;
		}
		if (high == 6) {
			return (isLong ? 18 : 14) + m_ea070(mode, reg, isLong);
		}
		return (isLong ? high == 1 ? 24 : 26 : 18) + m_ea070(mode, reg, isLong);
	case 0x1: case 0x2: case 0x3: {  // MOVE (Tables 8 and 9)
		static const u8 to[9] = { 7, 7, 11, 11, 14, 18, 21, 15, 19 };
		u32 toMode = op >> 6 & 7, kind = toMode < 7 ? toMode : 7 + (high & 1);
		isLong = op >> 12 == 2;
		return to[kind] + (isLong && kind >= 2 ? 4 : 0) + m_ea070(mode, reg, isLong);
	}
	case 0x4: {
		static const u8 jump[8] = { 7, 14, 17, 14, 18, 14, 17, 0 }, call[8] = { 18, 25, 28, 25, 29, 25, 28, 0 };
		if (op == 0x4e70) return 154;  // RESET (Table 18, as the rest of this case but where said)
		if (op == 0x4e71) return 7;    // NOP
		if (op == 0x4e72) return 13;   // STOP
		if (op == 0x4e73) return 0;    // RTE: m_rte070 knows which
		if (op == 0x4e75) return 15;   // RTS
		if (op == 0x4e76) return 7;    // TRAPV
		if (op == 0x4e77) return 22;   // RTR
		if ((op & 0xfff0) == 0x4e40) return 0;   // TRAP
		if ((op & 0xfff8) == 0x4e50) return 25;  // LINK
		if ((op & 0xfff8) == 0x4e58) return 15;  // UNLK
		if ((op & 0xfff0) == 0x4e60) return 7;   // MOVE USP
		if ((op & 0xffc0) == 0x4e80) return call[m_control070(mode, reg)];  // JSR (Table 16)
		if ((op & 0xffc0) == 0x4ec0) return jump[m_control070(mode, reg)];  // JMP
		if ((op & 0xf1c0) == 0x41c0) return jump[m_control070(mode, reg)];  // LEA
		if ((op & 0xf1c0) == 0x4180) return 7 + m_ea070(mode, reg, false);  // CHK
		if ((op & 0xffc0) == 0x4840) return mode == 0 ? 7 : call[m_control070(mode, reg)];  // SWAP, PEA
		if ((op & 0xfb80) == 0x4880) {
			if (mode == 0) return 7;  // EXT
			// MOVEM (Table 16): so much for each register in the mask
			u32 each = (op & 0x40 ? 11 : 7) * (u32) __builtin_popcount(m68k.r.irc);
			if (op & 0x400) {  // to the registers
				static const u8 from[8] = { 26, 30, 33, 30, 34, 30, 33, 0 };
				return (mode == 3 ? 26 : from[m_control070(mode, reg)]) + each;
			}
			static const u8 to[8] = { 23, 27, 30, 27, 31, 0, 0, 0 };
			return (mode == 4 ? 23 : to[m_control070(mode, reg)]) + each;
		}
		if ((op & 0xffc0) == 0x40c0) return memory ? 11 + m_ea070(mode, reg, false) : 7;  // MOVE from SR
		if ((op & 0xfdc0) == 0x44c0) return 10 + m_ea070(mode, reg, false);               // MOVE to CCR, to SR
		if ((op & 0xffc0) == 0x4800) return memory ? 14 + m_ea070(mode, reg, false) : 10; // NBCD (Table 12)
		if (op == 0x4afc) return 0;                                                       // ILLEGAL
		if ((op & 0xffc0) == 0x4ac0) return memory ? 15 + m_ea070(mode, reg, false) - 4 : 10;  // TAS
		if ((op & 0xff00) == 0x4a00) return 7 + m_ea070(mode, reg, isLong);               // TST
		if ((op & 0xf900) == 0x4000 && size != 3) {  // NEGX, CLR, NEG, NOT: CLR doesn't read first
			if (!memory) return 7;
			u32 read = (op & 0xff00) == 0x4200 ? isLong ? 8 : 4 : 0;
			return (isLong ? 15 : 11) + m_ea070(mode, reg, isLong) - read;
		}
		return 0;
	}
	case 0x5:
		if (size == 3) {
			if (mode == 1) {  // DBcc (Table 15)
				return m_condition(op >> 8 & 15) ? 14 : 17;
			}
			return memory ? 17 + m_ea070(mode, reg, false) : 13;  // Scc (Table 12)
		}
		return memory ? (isLong ? 15 : 11) + m_ea070(mode, reg, isLong) : 7;  // ADDQ, SUBQ (Table 11)
	case 0x6:  // Bcc, BRA, BSR (Table 15)
		if ((op >> 8 & 15) == 1) {
			return op & 0xff ? 17 : 22;
		}
		return op & 0xff ? 13 : 14;
	case 0x7:
		return 7;  // MOVEQ
	case 0xe:  // shifts and rotates (Table 13)
		if (size == 3) {
			return 14 + m_ea070(mode, reg, false);
		}
		return 13 + 3 * (op & 0x20 ? m68k.r.d[high] & 63 : high ? high : 8);
	case 0x8: case 0x9: case 0xb: case 0xc: case 0xd: {  // Tables 10 and 17
		u32 kind = op >> 12, opmode = op >> 6 & 7;
		if (opmode == 3 || opmode == 7) {
			if (kind == 0x8) return (opmode == 3 ? 130 : 169) + m_ea070(mode, reg, false);  // DIVU, DIVS
			if (kind == 0xc) return 76 + m_ea070(mode, reg, false);                        // MULU, MULS
			return 7 + m_ea070(mode, reg, opmode == 7);                                    // SUBA, CMPA, ADDA
		}
		if (!(op & 0x100)) {
			return 7 + m_ea070(mode, reg, isLong);  // to a data register, and CMP
		}
		if (kind == 0xb) {
			if (mode == 1) return isLong ? 26 : 18;  // CMPM
			return memory ? (isLong ? 15 : 11) + m_ea070(mode, reg, isLong) : 7;  // EOR
		}
		if (mode < 2) {
			if (kind == 0xc && size) return 13;                             // EXG
			if (kind == 0x8 || kind == 0xc) return mode == 0 ? 10 : 31;    // SBCD, ABCD
			return mode == 0 ? 7 : isLong ? 40 : 28;                       // SUBX, ADDX
		}
		return (isLong ? 15 : 11) + m_ea070(mode, reg, isLong);  // to memory
	}
	}
	return 0;
}
