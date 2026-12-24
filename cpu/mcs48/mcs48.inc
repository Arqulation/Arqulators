/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The MCS-48, an instruction at a time, from Intel's MCS-48 Family of Single Chip Microcomputers User's
// Manual (September 1980) and its MCS-48 and UPI-41 Assembly Language Manual (December 1978). Included by
// each machine after it defines:
//   MCS48_NAME(x)          a prefix for the functions made here (e.g. o2Cpu##x)
//   MCS48_BUS              the type passed through to the pins (the machine)
//   MCS48_ROM(m, a)        the program memory's byte at a (12 bits): the internal ROM, or the external
//                          memory the BUS and P2's low four bits address, as the machine has them
//   MCS48_XRD(m, a)        MOVX A,@R: a read of external data memory at a (8 bits, on the BUS)
//   MCS48_XWR(m, a, v)     MOVX @R,A
//   MCS48_IN(m, p)         what drives port p's lines from outside (1 or 2; 0 for the BUS, read by INS),
//                          a 1 for each line nothing pulls low; a line of port 1 or 2 its latch holds low
//                          reads low whatever drives it
//   MCS48_OUT(m, p, v)     port p's latch written (1, 2, or 0 for the BUS)
//   MCS48_T0(m), MCS48_T1(m)  the test inputs' levels, 0 or 1
//   MCS48_T1_CLOCKED(m), MCS48_T1_AT(m, n)  only for a machine that can have a clock at T1 whose level changes from
//                          one machine cycle to the next: whether it has, and the level in the instruction's cycle n
//   MCS48_INT(m)           the INT pin's level: 0 asks for an interrupt
//   MCS48_EXPANDER(m, op, p, v)  an 8243's transfer through P2's low four bits: op 0 reads port p (4-7)
//                          and gives its four bits, 1 writes v to it, 2 ORs it with v, 3 ANDs it
//   MCS48_RAM_MASK         the resident RAM: 0x3F for the 8048 and 8035, 0x7F for the 8049 and 8039,
//                          0xFF for the 8050 and 8040
// and gets MCS48_NAME(Step)(m, c), which runs one instruction, or the call an interrupt makes, and gives
// its machine cycles (1 or 2; a machine cycle is 15 of the oscillator's), MCS48_NAME(Reset)(c), and
// MCS48_NAME(Loaded)(c) to call after a save state is put back into c (a crafted one checked, a saved
// one unchanged).
//
// The timer counts in Step, after each instruction's cycles; T1 is looked at once an instruction for
// the event counter (which the manual allows to count at most once every three cycles), a clocked one in
// each of its cycles as in the chip. Interrupts are
// taken between instructions, from INT as it stands when Step begins and from a timer request two
// machine cycles old (see the note at the end).

#include <stddef.h>
#include <string.h>

#define MCS48_REG(n) c->ram[((c->psw & MCS48_BS) ? 24 : 0) + (n)]
#define MCS48_AT(n) c->ram[MCS48_REG(n) & MCS48_RAM_MASK]

// Each opcode's machine cycles. Every instruction that takes a second byte, jumps, calls, returns,
// reaches a port, the BUS, external data memory, an 8243 or program memory as data takes two
static const uint8_t MCS48_NAME(Cycles)[256] = {
	1, 1, 2, 2, 2, 1, 1, 1, 2, 2, 2, 1, 2, 2, 2, 2, // 00
	1, 1, 2, 2, 2, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, // 10
	1, 1, 1, 2, 2, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, // 20
	1, 1, 2, 1, 2, 1, 2, 1, 1, 2, 2, 1, 2, 2, 2, 2, // 30
	1, 1, 1, 2, 2, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, // 40
	1, 1, 2, 2, 2, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, // 50
	1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, // 60
	1, 1, 2, 1, 2, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, // 70
	2, 2, 1, 2, 2, 1, 2, 1, 2, 2, 2, 1, 2, 2, 2, 2, // 80
	2, 2, 2, 2, 2, 1, 2, 1, 2, 2, 2, 1, 2, 2, 2, 2, // 90
	1, 1, 1, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, // A0
	2, 2, 2, 2, 2, 1, 2, 1, 2, 2, 2, 2, 2, 2, 2, 2, // B0
	1, 1, 1, 1, 2, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, // C0
	1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, // D0
	1, 1, 1, 2, 2, 1, 2, 1, 2, 2, 2, 2, 2, 2, 2, 2, // E0
	1, 1, 2, 1, 2, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, // F0
};

// Program memory at the program counter: A11 is held low while an interrupt is in progress (all 12
// bits are still kept and stacked), and the counter's low 11 bits count on, from 7FFH back to 000H
static inline uint8_t MCS48_NAME(Fetch)(MCS48_BUS* m, struct Mcs48* c) {
	uint8_t const v = MCS48_ROM(m, c->pc & (c->inInterrupt ? 0x7FF : 0xFFF));
	c->pc = (uint16_t) ((c->pc & 0x800) | ((c->pc + 1) & 0x7FF));
	return v;
}

// A pair of stack registers gets the program counter and PSW bits 4-7, and the stack pointer moves on
// (from 7 back to 0)
static inline void MCS48_NAME(Push)(struct Mcs48* c) {
	unsigned const sp = c->psw & MCS48_SP;
	c->ram[8 + sp * 2] = (uint8_t) c->pc;
	c->ram[9 + sp * 2] = (uint8_t) ((c->psw & 0xF0) | ((c->pc >> 8) & 0x0F));
	c->psw = (uint8_t) ((c->psw & ~MCS48_SP) | ((sp + 1) & 7));
}

// The pair below the stack pointer back into the program counter, and with RETR into PSW bits 4-7
static inline void MCS48_NAME(Pop)(struct Mcs48* c, bool status) {
	unsigned const sp = (c->psw - 1u) & 7;
	uint8_t const high = c->ram[9 + sp * 2];
	c->pc = (uint16_t) (c->ram[8 + sp * 2] | (high & 0x0F) << 8);
	c->psw = (uint8_t) ((c->psw & 0x08) | sp | (status ? (high & 0xF0) : (c->psw & 0xF0)));
}

// JMP and CALL: PC bit 11 from the memory bank flip-flop
static inline void MCS48_NAME(Jump)(struct Mcs48* c, unsigned opcode, uint8_t low) {
	c->pc = (uint16_t) ((c->dbf ? 0x800 : 0) | (opcode & 0xE0) << 3 | low);
}

// A conditional jump within the page its address byte is in
static inline void MCS48_NAME(Branch)(MCS48_BUS* m, struct Mcs48* c, bool taken) {
	uint16_t const page = c->pc & 0xF00;
	uint8_t const low = MCS48_NAME(Fetch)(m, c);
	if (taken) {
		c->pc = (uint16_t) (page | low);
	}
}

// ADD and ADDC: the carry out of bit 3 to AC, out of bit 7 to C
static inline void MCS48_NAME(Add)(struct Mcs48* c, uint8_t v, unsigned carry) {
	unsigned const sum = c->a + v + carry;
	unsigned const half = (c->a & 0x0F) + (v & 0x0F) + carry;
	c->psw = (uint8_t) ((c->psw & ~(MCS48_CY | MCS48_AC)) | (sum > 0xFF ? MCS48_CY : 0)
		| (half > 0x0F ? MCS48_AC : 0));
	c->a = (uint8_t) sum;
}

// A port's latch changed
static inline void MCS48_NAME(Port)(MCS48_BUS* m, struct Mcs48* c, unsigned port, uint8_t v) {
	if (port == 1) {
		c->p1 = v;
	} else if (port == 2) {
		c->p2 = v;
	} else {
		c->bus = v;
	}
	MCS48_OUT(m, port, v);
}

// An 8243 transfer: P2's low four bits carry the opcode and port, then the data, and keep the data
// after a write, AND or OR; after a read they are left as inputs (all ones)
static inline void MCS48_NAME(Expand)(MCS48_BUS* m, struct Mcs48* c, unsigned op, unsigned opcode) {
	unsigned const port = 4 + (opcode & 3);
	uint8_t const read = (uint8_t) (MCS48_EXPANDER(m, op, port, c->a & 0x0F) & 0x0F);
	if (op == 0) {
		c->a = read;
		MCS48_NAME(Port)(m, c, 2, (uint8_t) (c->p2 | 0x0F));
	} else {
		MCS48_NAME(Port)(m, c, 2, (uint8_t) ((c->p2 & 0xF0) | (c->a & 0x0F)));
	}
}

// The timer counts one, with the given machine cycles of the instruction left after it: from FF to 00
// it sets the timer flag, and asks for the timer interrupt if that is enabled (an overflow while it is
// disabled is not kept)
static inline void MCS48_NAME(Count)(struct Mcs48* c, unsigned after) {
	if (++c->timer == 0) {
		c->timerFlag = true;
		if (c->timerIntEnabled) {
			c->timerRequest = true;
			c->timerDelay = (uint8_t) (after < 2 ? 2 - after : 0);
		}
	}
}

static __attribute__((cold, unused)) void MCS48_NAME(Reset)(struct Mcs48* c) {
	// The program counter, stack pointer, register bank, memory bank, ports (all inputs), BUS (floating),
	// interrupts, timer, timer flag, F0, F1 and the clock on T0. The timer's count and RAM are kept.
	c->pc = 0;
	c->psw = MCS48_PSW_ONE | (c->psw & MCS48_CY) | (c->psw & MCS48_AC);
	c->f1 = false;
	c->dbf = false;
	c->p1 = c->p2 = c->bus = 0xFF;
	c->timerMode = MCS48_STOPPED;
	c->prescaler = 0;
	c->timerFlag = c->timerRequest = false;
	c->timerDelay = 0;
	c->intEnabled = c->timerIntEnabled = c->inInterrupt = false;
	c->clockOut = false;
}

// After a save state is put back into c: what a crafted state could leave wrong is put right, and a
// state the chip saved stays as it was. The bools are read as bytes and made 0 or 1, since a crafted
// state's 2 to 255 isn't a bool.
static __attribute__((cold, unused)) void MCS48_NAME(Loaded)(struct Mcs48* c) {
	bool* const flags[] = {
		&c->f1, &c->dbf, &c->timerFlag, &c->timerRequest, &c->t1, &c->intEnabled, &c->timerIntEnabled,
		&c->inInterrupt, &c->clockOut,
	};
	_Static_assert(sizeof(bool) == 1, "a bool is a byte");
	for (unsigned n = 0; n < sizeof(flags) / sizeof(flags[0]); n++) {
		unsigned char b;
		memcpy(&b, flags[n], 1);
		*flags[n] = b != 0;
	}
	c->pc &= 0xFFF;
	c->psw |= MCS48_PSW_ONE;
	if (c->timerMode > MCS48_COUNTER) {
		c->timerMode = MCS48_STOPPED;
	}
	c->prescaler &= 31;
	if (c->timerDelay > 2) {
		c->timerDelay = 2;
	}
}

static inline int MCS48_NAME(Step)(MCS48_BUS* m, struct Mcs48* c) {
	int cycles;
	bool started = false;
	if (!c->inInterrupt && ((c->intEnabled && !MCS48_INT(m)) || (c->timerRequest && !c->timerDelay))) {
		// An interrupt calls location 3 (INT, which wins when both ask) or 7 (the timer, whose request the
		// call clears); the interrupt in progress flip-flop holds off any other until RETR
		bool const external = c->intEnabled && !MCS48_INT(m);
		MCS48_NAME(Push)(c);
		c->pc = external ? 3 : 7;
		if (!external) {
			c->timerRequest = false;
		}
		c->inInterrupt = true;
		cycles = 2;
	} else {
		unsigned const op = MCS48_NAME(Fetch)(m, c);
		cycles = MCS48_NAME(Cycles)[op];
		uint8_t v;
		switch (op) {
		case 0x00: // NOP
			break;
		case 0x02: // OUTL BUS,A
			MCS48_NAME(Port)(m, c, 0, c->a);
			break;
		case 0x03: // ADD A,#data
			MCS48_NAME(Add)(c, MCS48_NAME(Fetch)(m, c), 0);
			break;
		case 0x04: case 0x24: case 0x44: case 0x64: case 0x84: case 0xA4: case 0xC4: case 0xE4: // JMP
			MCS48_NAME(Jump)(c, op, MCS48_NAME(Fetch)(m, c));
			break;
		case 0x05: // EN I
			c->intEnabled = true;
			break;
		case 0x07: // DEC A
			c->a--;
			break;
		case 0x08: // INS A,BUS
			c->a = (uint8_t) MCS48_IN(m, 0);
			break;
		case 0x09: case 0x0A: // IN A,Pp: the lines, which the latch's zeros hold low
			c->a = (uint8_t) ((op == 0x09 ? c->p1 : c->p2) & MCS48_IN(m, op - 0x08));
			break;
		case 0x0C: case 0x0D: case 0x0E: case 0x0F: // MOVD A,Pp
			MCS48_NAME(Expand)(m, c, 0, op);
			break;
		case 0x10: case 0x11: // INC @Rr
			MCS48_AT(op & 1)++;
			break;
		case 0x12: case 0x32: case 0x52: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2: // JBb
			MCS48_NAME(Branch)(m, c, (c->a >> (op >> 5)) & 1);
			break;
		case 0x13: // ADDC A,#data
			MCS48_NAME(Add)(c, MCS48_NAME(Fetch)(m, c), (c->psw & MCS48_CY) ? 1 : 0);
			break;
		case 0x14: case 0x34: case 0x54: case 0x74: case 0x94: case 0xB4: case 0xD4: case 0xF4: { // CALL
			uint8_t const low = MCS48_NAME(Fetch)(m, c);
			MCS48_NAME(Push)(c);
			MCS48_NAME(Jump)(c, op, low);
			break;
		}
		case 0x15: // DIS I
			c->intEnabled = false;
			break;
		case 0x16: // JTF: tests the timer flag and clears it
			v = c->timerFlag;
			c->timerFlag = false;
			MCS48_NAME(Branch)(m, c, v);
			break;
		case 0x17: // INC A
			c->a++;
			break;
		case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F: // INC Rr
			MCS48_REG(op & 7)++;
			break;
		case 0x20: case 0x21: // XCH A,@Rr
			v = MCS48_AT(op & 1);
			MCS48_AT(op & 1) = c->a;
			c->a = v;
			break;
		case 0x23: // MOV A,#data
			c->a = MCS48_NAME(Fetch)(m, c);
			break;
		case 0x25: // EN TCNTI
			c->timerIntEnabled = true;
			break;
		case 0x26: // JNT0
			MCS48_NAME(Branch)(m, c, !MCS48_T0(m));
			break;
		case 0x27: // CLR A
			c->a = 0;
			break;
		case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F: // XCH A,Rr
			v = MCS48_REG(op & 7);
			MCS48_REG(op & 7) = c->a;
			c->a = v;
			break;
		case 0x30: case 0x31: // XCHD A,@Rr: the low four bits only
			v = MCS48_AT(op & 1);
			MCS48_AT(op & 1) = (uint8_t) ((v & 0xF0) | (c->a & 0x0F));
			c->a = (uint8_t) ((c->a & 0xF0) | (v & 0x0F));
			break;
		case 0x35: // DIS TCNTI: a pending timer interrupt is cleared too
			c->timerIntEnabled = false;
			c->timerRequest = false;
			break;
		case 0x36: // JT0
			MCS48_NAME(Branch)(m, c, MCS48_T0(m));
			break;
		case 0x37: // CPL A
			c->a = (uint8_t) ~c->a;
			break;
		case 0x39: case 0x3A: // OUTL Pp,A
			MCS48_NAME(Port)(m, c, op - 0x38, c->a);
			break;
		case 0x3C: case 0x3D: case 0x3E: case 0x3F: // MOVD Pp,A
			MCS48_NAME(Expand)(m, c, 1, op);
			break;
		case 0x40: case 0x41: // ORL A,@Rr
			c->a |= MCS48_AT(op & 1);
			break;
		case 0x42: // MOV A,T
			c->a = c->timer;
			break;
		case 0x43: // ORL A,#data
			c->a |= MCS48_NAME(Fetch)(m, c);
			break;
		case 0x45: // STRT CNT
			c->timerMode = MCS48_COUNTER;
			break;
		case 0x46: // JNT1
			MCS48_NAME(Branch)(m, c, !MCS48_T1(m));
			break;
		case 0x47: // SWAP A
			c->a = (uint8_t) (c->a << 4 | c->a >> 4);
			break;
		case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: // ORL A,Rr
			c->a |= MCS48_REG(op & 7);
			break;
		case 0x50: case 0x51: // ANL A,@Rr
			c->a &= MCS48_AT(op & 1);
			break;
		case 0x53: // ANL A,#data
			c->a &= MCS48_NAME(Fetch)(m, c);
			break;
		case 0x55: // STRT T: the prescaler starts again from 0 after this cycle, the timer keeps its count
			c->timerMode = MCS48_TIMER;
			c->prescaler = 0;
			started = true;
			break;
		case 0x56: // JT1
			MCS48_NAME(Branch)(m, c, MCS48_T1(m));
			break;
		case 0x57: { // DA A
			// Six added if bits 0-3 are over nine or AC is set, then 60H if bits 4-7 are over nine or C is
			// set; a carry out of bit 7 from either sets C, which is otherwise kept (see the note below)
			unsigned sum = c->a;
			if ((sum & 0x0F) > 9 || (c->psw & MCS48_AC)) {
				sum += 0x06;
			}
			if (sum > 0xFF) {
				c->psw |= MCS48_CY;
			}
			if ((sum & 0xF0) > 0x90 || (c->psw & MCS48_CY)) {
				sum = (sum & 0xFF) + 0x60;
			}
			if (sum > 0xFF) {
				c->psw |= MCS48_CY;
			}
			c->a = (uint8_t) sum;
			break;
		}
		case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F: // ANL A,Rr
			c->a &= MCS48_REG(op & 7);
			break;
		case 0x60: case 0x61: // ADD A,@Rr
			MCS48_NAME(Add)(c, MCS48_AT(op & 1), 0);
			break;
		case 0x62: // MOV T,A
			c->timer = c->a;
			break;
		case 0x65: // STOP TCNT
			c->timerMode = MCS48_STOPPED;
			break;
		case 0x67: // RRC A
			v = c->a & 1;
			c->a = (uint8_t) (c->a >> 1 | ((c->psw & MCS48_CY) ? 0x80 : 0));
			c->psw = (uint8_t) ((c->psw & ~MCS48_CY) | (v ? MCS48_CY : 0));
			break;
		case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E: case 0x6F: // ADD A,Rr
			MCS48_NAME(Add)(c, MCS48_REG(op & 7), 0);
			break;
		case 0x70: case 0x71: // ADDC A,@Rr
			MCS48_NAME(Add)(c, MCS48_AT(op & 1), (c->psw & MCS48_CY) ? 1 : 0);
			break;
		case 0x75: // ENT0 CLK
			c->clockOut = true;
			break;
		case 0x76: // JF1
			MCS48_NAME(Branch)(m, c, c->f1);
			break;
		case 0x77: // RR A
			c->a = (uint8_t) (c->a >> 1 | c->a << 7);
			break;
		case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: // ADDC A,Rr
			MCS48_NAME(Add)(c, MCS48_REG(op & 7), (c->psw & MCS48_CY) ? 1 : 0);
			break;
		case 0x80: case 0x81: // MOVX A,@Rr: the BUS's latch is lost, and it floats after
			c->a = (uint8_t) MCS48_XRD(m, MCS48_REG(op & 1));
			c->bus = 0xFF;
			break;
		case 0x83: // RET
			MCS48_NAME(Pop)(c, false);
			break;
		case 0x85: // CLR F0
			c->psw &= (uint8_t) ~MCS48_F0;
			break;
		case 0x86: // JNI: the INT pin low
			MCS48_NAME(Branch)(m, c, !MCS48_INT(m));
			break;
		case 0x88: // ORL BUS,#data
			MCS48_NAME(Port)(m, c, 0, (uint8_t) (c->bus | MCS48_NAME(Fetch)(m, c)));
			break;
		case 0x89: case 0x8A: // ORL Pp,#data: on the latch (see the note below)
			v = MCS48_NAME(Fetch)(m, c);
			MCS48_NAME(Port)(m, c, op - 0x88, (uint8_t) ((op == 0x89 ? c->p1 : c->p2) | v));
			break;
		case 0x8C: case 0x8D: case 0x8E: case 0x8F: // ORLD Pp,A
			MCS48_NAME(Expand)(m, c, 2, op);
			break;
		case 0x90: case 0x91: // MOVX @Rr,A
			MCS48_XWR(m, MCS48_REG(op & 1), c->a);
			c->bus = 0xFF;
			break;
		case 0x93: // RETR: PSW bits 4-7 back too, and the interrupt logic open again
			MCS48_NAME(Pop)(c, true);
			c->inInterrupt = false;
			break;
		case 0x95: // CPL F0
			c->psw ^= MCS48_F0;
			break;
		case 0x96: // JNZ
			MCS48_NAME(Branch)(m, c, c->a != 0);
			break;
		case 0x97: // CLR C
			c->psw &= (uint8_t) ~MCS48_CY;
			break;
		case 0x98: // ANL BUS,#data
			MCS48_NAME(Port)(m, c, 0, (uint8_t) (c->bus & MCS48_NAME(Fetch)(m, c)));
			break;
		case 0x99: case 0x9A: // ANL Pp,#data
			v = MCS48_NAME(Fetch)(m, c);
			MCS48_NAME(Port)(m, c, op - 0x98, (uint8_t) ((op == 0x99 ? c->p1 : c->p2) & v));
			break;
		case 0x9C: case 0x9D: case 0x9E: case 0x9F: // ANLD Pp,A
			MCS48_NAME(Expand)(m, c, 3, op);
			break;
		case 0xA0: case 0xA1: // MOV @Rr,A
			MCS48_AT(op & 1) = c->a;
			break;
		case 0xA3: // MOVP A,@A: the page the program counter has reached (the next one for an
			// instruction at the end of a page)
			c->a = MCS48_ROM(m, ((c->pc & (c->inInterrupt ? 0x700 : 0xF00)) | c->a));
			break;
		case 0xA5: // CLR F1
			c->f1 = false;
			break;
		case 0xA7: // CPL C
			c->psw ^= MCS48_CY;
			break;
		case 0xA8: case 0xA9: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF: // MOV Rr,A
			MCS48_REG(op & 7) = c->a;
			break;
		case 0xB0: case 0xB1: // MOV @Rr,#data
			v = MCS48_NAME(Fetch)(m, c);
			MCS48_AT(op & 1) = v;
			break;
		case 0xB3: // JMPP @A: the page's byte at A becomes PC bits 0-7
			v = MCS48_ROM(m, ((c->pc & (c->inInterrupt ? 0x700 : 0xF00)) | c->a));
			c->pc = (uint16_t) ((c->pc & 0xF00) | v);
			break;
		case 0xB5: // CPL F1
			c->f1 = !c->f1;
			break;
		case 0xB6: // JF0
			MCS48_NAME(Branch)(m, c, c->psw & MCS48_F0);
			break;
		case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: // MOV Rr,#data
			MCS48_REG(op & 7) = MCS48_NAME(Fetch)(m, c);
			break;
		case 0xC5: // SEL RB0
			c->psw &= (uint8_t) ~MCS48_BS;
			break;
		case 0xC6: // JZ
			MCS48_NAME(Branch)(m, c, c->a == 0);
			break;
		case 0xC7: // MOV A,PSW (bit 3 reads 1)
			c->a = c->psw | MCS48_PSW_ONE;
			break;
		case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xCC: case 0xCD: case 0xCE: case 0xCF: // DEC Rr
			MCS48_REG(op & 7)--;
			break;
		case 0xD0: case 0xD1: // XRL A,@Rr
			c->a ^= MCS48_AT(op & 1);
			break;
		case 0xD3: // XRL A,#data
			c->a ^= MCS48_NAME(Fetch)(m, c);
			break;
		case 0xD5: // SEL RB1
			c->psw |= MCS48_BS;
			break;
		case 0xD7: // MOV PSW,A: every bit, the stack pointer too
			c->psw = c->a | MCS48_PSW_ONE;
			break;
		case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF: // XRL A,Rr
			c->a ^= MCS48_REG(op & 7);
			break;
		case 0xE3: // MOVP3 A,@A: page 3
			c->a = MCS48_ROM(m, 0x300 | c->a);
			break;
		case 0xE5: // SEL MB0
			c->dbf = false;
			break;
		case 0xE6: // JNC
			MCS48_NAME(Branch)(m, c, !(c->psw & MCS48_CY));
			break;
		case 0xE7: // RL A
			c->a = (uint8_t) (c->a << 1 | c->a >> 7);
			break;
		case 0xE8: case 0xE9: case 0xEA: case 0xEB: case 0xEC: case 0xED: case 0xEE: case 0xEF: // DJNZ Rr
			v = --MCS48_REG(op & 7);
			MCS48_NAME(Branch)(m, c, v != 0);
			break;
		case 0xF0: case 0xF1: // MOV A,@Rr
			c->a = MCS48_AT(op & 1);
			break;
		case 0xF5: // SEL MB1
			c->dbf = true;
			break;
		case 0xF6: // JC
			MCS48_NAME(Branch)(m, c, c->psw & MCS48_CY);
			break;
		case 0xF7: // RLC A
			v = c->a >> 7;
			c->a = (uint8_t) (c->a << 1 | ((c->psw & MCS48_CY) ? 1 : 0));
			c->psw = (uint8_t) ((c->psw & ~MCS48_CY) | (v ? MCS48_CY : 0));
			break;
		case 0xF8: case 0xF9: case 0xFA: case 0xFB: case 0xFC: case 0xFD: case 0xFE: case 0xFF: // MOV A,Rr
			c->a = MCS48_REG(op & 7);
			break;
		default:
			// The 8048's unused opcodes (01, 06, 0B, 22, 33, 38, 3B, 63, 66, 73, 82, 87, 8B, 9B, A2, A6, B7,
			// C0-C3, D6, E0-E2 and F3): the manual gives them nothing to do. One cycle, as a NOP.
			break;
		}
	}
	// The timer: the prescaler counts machine cycles and steps it every 32. The event counter counts T1's
	// high-to-low transitions. A request made before this instruction gets older by its cycles.
	c->timerDelay = (uint8_t) (c->timerDelay > cycles ? c->timerDelay - cycles : 0);
	if (c->timerMode == MCS48_TIMER && !started) {
		c->prescaler = (uint8_t) (c->prescaler + cycles);
		if (c->prescaler >= 32) {
			c->prescaler -= 32;
			MCS48_NAME(Count)(c, c->prescaler);
		}
	}
#ifdef MCS48_T1_CLOCKED
	if (MCS48_T1_CLOCKED(m)) {
		for (int i = 0; i < cycles; i++) {
			bool const level = MCS48_T1_AT(m, i) != 0;
			if (c->timerMode == MCS48_COUNTER && c->t1 && !level) {
				MCS48_NAME(Count)(c, (unsigned) (cycles - 1 - i));
			}
			c->t1 = level;
		}
		return cycles;
	}
#endif
	bool const t1 = MCS48_T1(m) != 0;
	if (c->timerMode == MCS48_COUNTER && c->t1 && !t1) {
		MCS48_NAME(Count)(c, 0);
	}
	c->t1 = t1;
	return cycles;
}

// Notes on where the manuals leave a choice:
// - When the timer steps and when its interrupt is seen: the manual gives neither to the cycle. MAME's
//   mcs48.cpp (0.289, its TODO) quotes two programs run on a real 8048. STRT T, then MOV A,T after 31
//   NOPs reads the count before the step and after 32 the count after it: the prescaler's 32 cycles
//   start after STRT T's own, and MOV A,T reads the count as it stands when the instruction is done.
//   With FFH in the timer, EN TCNTI, STRT T and INC A after it again and again, the call to 7 comes
//   after the 34th INC: two instructions after the 32nd, whose end the step falls on. Here the request
//   waits two machine cycles before the interrupt logic sees it, which gives that; it fits the logic
//   the manual draws, where the request is sampled by ALE once a cycle, if the step comes on the ALE
//   just after the sample. The event counter's request waits the same.
// - DA A: the User's Manual (1980) says only that an overflow sets C. The Assembly Language Manual (1978)
//   adds that C is cleared otherwise, which would lose the hundreds carry from adding 99 and 99 (ADD
//   leaves 32H with C and AC set, and DA A's 98H doesn't overflow). C is kept here, and the first six's
//   carry out of bit 7 sets it too, so the result is decimal for any sum of two decimal bytes.
// - ANL and ORL on ports 1 and 2 work on the latch: the manual's timing chart reads "the port" in their
//   first cycle without saying which, but reading the lines would turn a line kept as an input (latch 1,
//   pulled low outside) into an output stuck low, which the quasi-bidirectional ports are meant for.

#undef MCS48_REG
#undef MCS48_AT
