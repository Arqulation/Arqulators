/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The Pentium's clocks, for x86e.inc, which asks after each instruction, and for x86j.inc, which asks when it compiles one.
//
// It has two pipes. An instruction that can goes with the one before it, in the second pipe, and takes no more time than it needs beyond that
// one; what takes long in the floating-point unit goes on while others are run. So an instruction's clocks depend on those before it, and what
// matters of them is kept in 64 bits, struct X86tPipe. Nothing else counts: not the data, nor where memory is.
//
// Written from Intel's Pentium Processor Family Developer's Manual, volume 3, appendix F (the clocks, when all is in the caches), and the
// Intel Architecture Optimization Manual (242816-003), chapters 3 and 5 (which go together, and what waits for what). Left out: the caches and
// what misses them, two accesses to the same bank of one, and branches guessed wrong: they are all taken to be guessed right. A
// division that isn't done at a jump is waited for there. Going from MMX to floating point or back takes a time that Intel gives no number of,
// and none here.

enum X86tKind { X86T_ALONE, X86T_EITHER, X86T_FIRST, X86T_SECOND, X86T_FLOATS, X86T_SWAPS };   // which pipe it can be in when two go together
enum X86tStack { X86T_NO_STACK, X86T_PUSHES, X86T_POPS, X86T_CALLS };

struct X86tPipe {
	uint64_t mate : 2;                // the instruction before waits for one: 1 of the whole numbers', 2 of the floating point's, 3 of MMX's
	uint64_t changes : 1;             // and it changes memory: the second begins with its last clock (of MMX's: it uses memory or the other registers)
	uint64_t stack : 2, waited : 1, first : 2;   // how it uses the stack (of MMX's: 1 it shifts, 2 it multiplies), whether it waited for an address, its clocks less one
	uint64_t writes : 8;              // the registers it writes (MMX's own are others)
	uint64_t earlier : 8;             // and those written in the clocks before it
	uint64_t fresh : 8;               // those written in the clock that has just been
	uint64_t results : 12;            // places from the stack's top whose results are 3, 2 and 1 clocks away from being stored, each with 8 when there is one;
	                                  // or MMX's products by their registers
	uint64_t compared : 2;            // clocks until a comparison is in the status word
	uint64_t multiplied : 1;
	uint64_t busy : 7;                // clocks the floating-point unit still divides
	uint64_t recent : 8;              // the MMX registers written in the clock that has just been
	uint64_t none : 2;
};
_Static_assert(sizeof(struct X86tPipe) == 8, "the pipes are 64 bits");

struct X86tInst {
	uint16_t op;                      // 100h more for those after 0Fh
	uint8_t byte, sib;                // ModRM and what follows it
	uint8_t prefixes, others, length; // (others: those that aren't for a size; the length has them all)
	uint8_t size;                     // its operands' bytes when not 1
	bool narrow, mmx, repeats;        // 16-bit addresses; the processor is one with MMX; a string instruction that is repeated
	uint8_t precision;                // the control word's
	int16_t own;                      // its clocks, for those whose clocks x86tFacts_ doesn't know, or -1
};
struct X86tFacts { uint8_t clocks, kind, reads, writes, uses, stack; bool changes; };

// The registers of its address
static uint8_t x86tUses_(const struct X86tInst* i) {
	static uint8_t const narrow[8] = { 1 << X86_BX | 1 << X86_SI, 1 << X86_BX | 1 << X86_DI, 1 << X86_BP | 1 << X86_SI, 1 << X86_BP | 1 << X86_DI, 1 << X86_SI, 1 << X86_DI, 1 << X86_BP, 1 << X86_BX };
	unsigned const mode = i->byte >> 6, rm = i->byte & 7;
	if (mode == 3) {
		return 0;
	}
	if (i->narrow) {
		return !mode && rm == 6 ? 0 : narrow[rm];
	}
	if (rm != 4) {
		return !mode && rm == 5 ? 0 : (uint8_t) (1 << rm);
	}
	unsigned const index = i->sib >> 3 & 7, base = i->sib & 7;
	return (uint8_t) ((index == 4 ? 0 : 1 << index) | (!mode && base == 5 ? 0 : 1 << base));
}

static struct X86tFacts x86tFacts_(const struct X86tInst* i) {
	unsigned const op = i->op, n = op & 1, reg = i->byte >> 3 & 7, rm = i->byte & 7;
	bool const memory = i->byte < 0xc0;
	uint8_t const ofReg = (uint8_t) (1 << (n ? reg : reg & 3)), ofRm = memory ? 0 : (uint8_t) (1 << (n ? rm : rm & 3)), all = (uint8_t) (1 << reg), ax = 1 << X86_AX;
	#define X86T(...) (struct X86tFacts) { __VA_ARGS__ }
	#define X86T_ALONE_(clocks, writes) X86T(clocks, X86T_ALONE, 0, writes, 0, 0, false)
	if (op < 0x40 && (op & 7) < 6) {
		unsigned const what = op >> 3;
		uint8_t const kind = (what & 6) == 2 ? X86T_FIRST : X86T_EITHER;
		if ((op & 7) > 3) {
			return X86T(1, kind, ax, what == 7 ? 0 : ax, 0, 0, false);
		}
		if (op & 2) {
			return X86T(memory ? 2 : 1, kind, ofReg | ofRm, what == 7 ? 0 : ofReg, x86tUses_(i), 0, false);
		}
		return X86T(!memory ? 1 : what == 7 ? 2 : 3, kind, ofReg | ofRm, what == 7 ? 0 : ofRm, x86tUses_(i), 0, memory && what != 7);
	}
	switch (op) {
	case 0x06: case 0x0e: case 0x16: case 0x1e: case 0x1a0: case 0x1a8: return X86T_ALONE_(1, 0);
	case 0x07: case 0x17: case 0x1f: case 0x1a1: case 0x1a9: return X86T_ALONE_(3, 0);
	case 0x27: case 0x2f: case 0x37: case 0x3f: return X86T_ALONE_(3, ax);
	case 0x40 ... 0x4f: return X86T(1, X86T_EITHER, 1 << (op & 7), 1 << (op & 7), 0, 0, false);
	case 0x50 ... 0x57: return X86T(1, X86T_EITHER, 1 << (op & 7), 0, 0, X86T_PUSHES, false);
	case 0x58 ... 0x5f: return X86T(1, X86T_EITHER, 0, 1 << (op & 7), 0, X86T_POPS, false);
	case 0x60: return X86T_ALONE_(5, 0);
	case 0x61: return X86T_ALONE_(5, 0xef);
	case 0x62: return X86T(8, X86T_ALONE, 0, 0, x86tUses_(i), 0, false);
	case 0x63: return X86T(7, X86T_ALONE, 0, 0, x86tUses_(i), 0, false);
	case 0x68: case 0x6a: return X86T(1, X86T_EITHER, 0, 0, 0, X86T_PUSHES, false);
	case 0x69: case 0x6b: case 0x1af: return X86T(10, X86T_ALONE, 0, all, x86tUses_(i), 0, false);
	case 0x70 ... 0x7f: case 0x180 ... 0x18f: case 0xe9: case 0xeb: return X86T(1, X86T_SECOND, 0, 0, 0, 0, false);
	case 0xe8: return X86T(1, X86T_SECOND, 0, 0, 0, X86T_CALLS, false);
	case 0x80 ... 0x83:
		return X86T(!memory ? 1 : reg == 7 ? 2 : 3, (reg & 6) == 2 || (memory && (i->byte >> 6 || (i->narrow ? rm == 6 : rm == 5))) ? X86T_FIRST : X86T_EITHER,
			ofRm, reg == 7 ? 0 : ofRm, x86tUses_(i), 0, memory && reg != 7);
	case 0x84: case 0x85: return X86T(memory ? 2 : 1, X86T_EITHER, ofReg | ofRm, 0, x86tUses_(i), 0, false);
	case 0x86: case 0x87: return X86T(3, X86T_ALONE, 0, ofReg | ofRm, x86tUses_(i), 0, false);
	case 0x88: case 0x89: return X86T(1, X86T_EITHER, ofReg, ofRm, x86tUses_(i), 0, false);
	case 0x8a: case 0x8b: return X86T(1, X86T_EITHER, ofRm, ofReg, x86tUses_(i), 0, false);
	case 0x8c: return X86T(1, X86T_ALONE, 0, memory ? 0 : 1 << rm, x86tUses_(i), 0, false);
	case 0x8d: return X86T(1, X86T_EITHER, 0, ofReg, x86tUses_(i), 0, false);
	case 0x8e: return X86T(memory ? 3 : 2, X86T_ALONE, 0, 0, x86tUses_(i), 0, false);
	case 0x8f: return X86T(3, X86T_ALONE, 0, memory ? 0 : 1 << rm, x86tUses_(i), 0, false);
	case 0x90: return X86T(1, X86T_EITHER, 0, 0, 0, 0, false);
	case 0x91 ... 0x97: return X86T_ALONE_(2, ax | 1 << (op & 7));
	case 0x98: return X86T_ALONE_(3, ax);
	case 0x99: return X86T_ALONE_(2, 1 << X86_DX);
	case 0x9a: case 0xca: case 0xcb: return X86T_ALONE_(4, 0);
	case 0x9b: return X86T_ALONE_(1, 0);
	case 0x9e: case 0xf5: case 0xf8: case 0xf9: case 0xfc: case 0xfd: return X86T_ALONE_(2, 0);
	case 0x9f: return X86T_ALONE_(2, ax);
	case 0xa0: case 0xa1: return X86T(1, X86T_EITHER, 0, ax, 0, 0, false);
	case 0xa2: case 0xa3: case 0xa8: case 0xa9: return X86T(1, X86T_EITHER, ax, 0, 0, 0, false);
	case 0xa4: case 0xa5: return X86T(4, X86T_ALONE, 0, 0xc0, 0xc0, 0, false);
	case 0xa6: case 0xa7: return X86T(5, X86T_ALONE, 0, 0xc0, 0xc0, 0, false);
	case 0xaa: case 0xab: return X86T(3, X86T_ALONE, 0, 1 << X86_DI, 1 << X86_DI, 0, false);
	case 0xac: case 0xad: return X86T(2, X86T_ALONE, 0, ax | 1 << X86_SI, 1 << X86_SI, 0, false);
	case 0xae: case 0xaf: return X86T(4, X86T_ALONE, 0, 1 << X86_DI, 1 << X86_DI, 0, false);
	case 0xb0 ... 0xb7: return X86T(1, X86T_EITHER, 0, 1 << (op & 3), 0, 0, false);
	case 0xb8 ... 0xbf: return X86T(1, X86T_EITHER, 0, 1 << (op & 7), 0, 0, false);
	// (A rotation through the carry by more than its operand's bits takes seven more for each time it goes round: that isn't counted)
	case 0xc0: case 0xc1:
		return (reg & 6) == 2 ? X86T(memory ? 10 : 8, X86T_ALONE, 0, ofRm, x86tUses_(i), 0, false) : X86T(memory ? 3 : 1, X86T_FIRST, ofRm, ofRm, x86tUses_(i), 0, memory);
	case 0xd0: case 0xd1: return X86T(memory ? 3 : 1, X86T_FIRST, ofRm, ofRm, x86tUses_(i), 0, memory);
	case 0xd2: case 0xd3: return X86T((reg & 6) != 2 ? 4 : memory ? 9 : 8, X86T_ALONE, 0, ofRm, x86tUses_(i), 0, false);
	case 0xc2: return X86T_ALONE_(3, 0);
	case 0xc3: return X86T_ALONE_(2, 0);
	case 0xc4: case 0xc5: case 0x1b2: case 0x1b4: case 0x1b5: return X86T(4, X86T_ALONE, 0, all, x86tUses_(i), 0, false);
	case 0xc6: case 0xc7: return X86T(1, memory && (i->byte >> 6 || (i->narrow ? rm == 6 : rm == 5)) ? X86T_FIRST : X86T_EITHER, 0, ofRm, x86tUses_(i), 0, false);
	case 0xc9: return X86T(3, X86T_ALONE, 0, 1 << X86_BP | 1 << X86_SP, 1 << X86_BP, 0, false);
	case 0xd4: return X86T_ALONE_(18, ax);
	case 0xd5: return X86T_ALONE_(10, ax);
	case 0xd6: return X86T_ALONE_(3, ax);
	case 0xd7: return X86T(4, X86T_ALONE, 0, ax, ax | 1 << X86_BX, 0, false);
	case 0xe0: case 0xe1: return X86T_ALONE_(8, 1 << X86_CX);
	case 0xe2: case 0xe3: return X86T_ALONE_(6, op == 0xe2 ? 1 << X86_CX : 0);
	case 0xea: return X86T_ALONE_(3, 0);
	case 0xf4: return X86T_ALONE_(4, 0);
	case 0xf6: case 0xf7: {
		static uint8_t const divides[2][3] = { { 17, 25, 41 }, { 22, 30, 46 } };
		unsigned const wide = !n ? 0 : i->size == 2 ? 1 : 2;
		return reg < 2 ? X86T(memory ? 2 : 1, X86T_ALONE, 0, 0, x86tUses_(i), 0, false) : reg < 4 ? X86T(memory ? 3 : 1, X86T_ALONE, 0, ofRm, x86tUses_(i), 0, false) :
			X86T(reg > 5 ? divides[reg & 1][wide] : wide == 2 ? 10 : 11, X86T_ALONE, 0, wide ? ax | 1 << X86_DX : ax, x86tUses_(i), 0, false);
	}
	case 0xfa: case 0xfb: return X86T_ALONE_(7, 0);
	case 0xfe: case 0xff:
		if (reg < 2) {
			return X86T(memory ? 3 : 1, X86T_EITHER, ofRm, ofRm, x86tUses_(i), 0, memory);
		}
		if (reg == 6 && !memory) {
			return X86T(1, X86T_EITHER, ofRm, 0, 0, X86T_PUSHES, false);
		}
		return X86T(reg == 3 ? 5 : reg == 5 ? 4 : 2, X86T_ALONE, 0, 0, memory ? x86tUses_(i) : ofRm, 0, false);
	case 0x100: return X86T((reg < 2 ? 2 : reg == 2 ? 9 : reg == 3 ? 10 : 7), X86T_ALONE, 0, reg < 2 && !memory ? 1 << rm : 0, x86tUses_(i), 0, false);
	case 0x101: return X86T((reg == 7 ? 29 : reg == 6 ? 8 : reg & 2 ? 6 : 4), X86T_ALONE, 0, reg == 4 && !memory ? 1 << rm : 0, x86tUses_(i), 0, false);
	case 0x102: case 0x103: return X86T(8, X86T_ALONE, 0, all, x86tUses_(i), 0, false);
	case 0x106: return X86T_ALONE_(10, 0);
	case 0x108: return X86T_ALONE_(15, 0);
	case 0x120: return X86T_ALONE_(4, 1 << rm);
	case 0x121: return X86T_ALONE_(reg < 4 ? 2 : reg < 6 ? 12 : 11, 1 << rm);
	case 0x122: return X86T_ALONE_(reg == 0 ? 22 : reg == 2 ? 12 : reg == 3 ? 21 : 14, 0);
	case 0x123: return X86T_ALONE_(reg == 4 || reg == 5 ? 12 : 11, 0);
	case 0x190 ... 0x19f: return X86T(memory ? 2 : 1, X86T_ALONE, 0, memory ? 0 : 1 << (rm & 3), x86tUses_(i), 0, false);
	case 0x1a2: return X86T_ALONE_(14, 0x0f);
	case 0x1a3: return X86T(memory ? 9 : 4, X86T_ALONE, 0, 0, x86tUses_(i), 0, false);
	case 0x1ab: case 0x1b3: case 0x1bb: return X86T(memory ? 13 : 7, X86T_ALONE, 0, ofRm, x86tUses_(i), 0, false);
	case 0x1ba: return X86T(reg == 4 ? 4 : memory ? 8 : 7, X86T_ALONE, 0, memory || reg == 4 ? 0 : 1 << rm, x86tUses_(i), 0, false);
	case 0x1a4: case 0x1a5: case 0x1ac: case 0x1ad: return X86T(memory && n ? 5 : 4, X86T_ALONE, 0, memory ? 0 : 1 << rm, x86tUses_(i), 0, false);
	case 0x1b0: case 0x1b1: return X86T(memory ? 6 : 5, X86T_ALONE, 0, ofRm | ax, x86tUses_(i), 0, false);
	case 0x1b6: case 0x1b7: case 0x1be: case 0x1bf: return X86T(3, X86T_ALONE, 0, all, x86tUses_(i), 0, false);
	case 0x1bc: case 0x1bd: return X86T(6, X86T_ALONE, 0, all, x86tUses_(i), 0, false);
	case 0x1c0: case 0x1c1: return X86T(memory ? 4 : 3, X86T_ALONE, 0, ofReg | ofRm, x86tUses_(i), 0, false);
	case 0x1c7: return X86T(10, X86T_ALONE, 0, 1 << X86_AX | 1 << X86_DX, x86tUses_(i), 0, false);
	case 0x1c8 ... 0x1cf: return X86T_ALONE_(1, 1 << (op & 7));
	default: return X86T_ALONE_(1, 0);
	}
}

// Clocks pass
static void x86tPass_(struct X86tPipe* p, unsigned clocks) {
	p->results = clocks > 2 ? 0 : p->results >> 4 * clocks;
	p->compared = clocks > p->compared ? 0 : p->compared - clocks;
	p->busy = clocks > p->busy ? 0 : p->busy - clocks;
	p->multiplied = p->multiplied && !clocks;
	p->recent = clocks ? 0 : p->recent;
}

// The floating-point unit's: the clocks before the next can begin, and what it leaves. A result can be used 3 clocks after its instruction began,
// and stored in the one after that; one that is loaded, or only moved, is there at once
static unsigned x86tFloat_(struct X86tPipe* p, const struct X86tInst* i, bool* first) {
	unsigned const reg = i->byte >> 3 & 7, rm = i->byte & 7, all = (i->op & 7) << 3 | reg;
	bool const memory = i->byte < 0xc0;
	unsigned issue = 1, later = 0, busy = 0;  // its own clocks, whether it has a result to come, and for how long nothing else begins there
	unsigned needs = 0, stores = 0;           // a bit for each place from the top
	int moves = 0, to = 0;                    // of the stack's top, and where the result goes, before that
	bool multiplies = false, compares = false, status = false;
	static uint8_t const divides[4] = { 18, 38, 32, 38 };
	*first = false;
	if (memory ? !(all & 010) : (all & 040 ? all >> 3 != 5 && all >> 3 != 7 : all >> 3 == 0)) {
		// The arithmetic: with ST and another place, or a number from memory, one that is whole taking three clocks more
		bool const whole = memory && all & 020;
		needs = 1u | (memory ? 0 : 1u << rm);
		if ((reg & 6) == 2) {
			compares = true;
			moves = memory || all >> 3 == 0 ? reg & 1 : 2;
			issue = whole ? 4 : 1;
		} else {
			later = 1;
			issue = whole ? 4 : 1;
			multiplies = reg == 1;
			busy = reg > 5 ? divides[i->precision & 3] : 0;
			to = !memory && all & 040 ? (int) rm : 0;
			moves = !memory && all >> 3 == 6;
		}
		*first = !whole;
	} else if (memory) {
		switch (all) {
		case 010: case 050: moves = -1; *first = true; break;
		case 030: case 070: case 075: moves = -1; later = 1; break;
		case 035: moves = -1; issue = 3; break;
		case 012: case 013: case 052: case 053: stores = 1; issue = 2; moves = reg & 1; break;
		case 037: stores = 1; issue = 3; moves = 1; break;
		case 032: case 033: case 072: case 073: case 077: stores = 1; issue = 6; moves = reg & 1; break;
		case 074: moves = -1; issue = 55; break;
		case 076: stores = 1; issue = 150; moves = 1; break;
		case 015: issue = 7; break;
		case 017: issue = 2; break;
		case 057: issue = 2; status = true; break;
		case 014: issue = 37; break;
		case 016: issue = 50; break;
		case 054: issue = 75; break;
		default: issue = 127; break;
		}
	} else {
		switch (all) {
		case 010: needs = 0; moves = -1; stores = 0; needs = 1u << rm; *first = true; break;
		case 012: break;
		case 025: case 054: case 055: needs = 1u | 1u << rm; compares = true; moves = all == 025 ? 2 : reg & 1; *first = true; break;
		case 052: case 053: stores = 1; moves = reg & 1; break;
		case 074: issue = 2; status = true; break;
		case 034: issue = rm == 3 ? 12 : 9; break;
		case 014:
			needs = 1;
			compares = rm == 4;
			issue = rm == 5 ? 21 : 1;
			*first = rm != 5;
			break;
		case 015: moves = -1; issue = rm == 0 || rm == 6 ? 2 : 3; break;
		case 016: {
			static uint8_t const slow[8] = { 50, 100, 150, 110, 13, 45, 1, 1 };
			needs = rm < 6 ? 3 : 0;
			issue = slow[rm];
			moves = rm == 1 || rm == 3 ? 1 : rm == 2 || rm == 4 || rm == 6 ? -1 : rm == 7 ? 1 : 0;
			break;
		}
		case 017: {
			static uint8_t const slow[8] = { 40, 100, 1, 120, 15, 28, 100, 100 };
			needs = 3;
			issue = slow[rm];
			busy = rm == 2 ? 69 : 0;
			later = rm == 2;
			moves = rm == 1 ? 1 : rm == 3 ? -1 : 0;
			break;
		}
		default: break;
		}
	}
	unsigned wait = p->busy;
	for (unsigned n = 0; n < 3; n++) {
		unsigned const place = p->results >> 4 * n & 15;
		if (place & 8) {
			// (n more clocks and it can be used)
			unsigned const until = stores >> (place & 7) & 1 ? n + 1 : needs >> (place & 7) & 1 ? n : 0;
			wait = until > wait ? until : wait;
		}
	}
	wait = multiplies && p->multiplied && !wait ? 1 : wait;
	wait = status && p->compared > wait ? p->compared : wait;
	x86tPass_(p, wait + issue);
	unsigned results = 0;
	if (moves) {
		for (unsigned n = 0; n < 3; n++) {
			unsigned const place = p->results >> 4 * n & 15;
			int const now = (int) (place & 7) - moves;
			results |= (place & 8 && now >= 0 && now < 8 ? 8u | (unsigned) now : 0) << 4 * n;
		}
		p->results = results & 0xfff;
	}
	to = (moves < 0 ? 0 : to - moves);
	if (later && !busy && to >= 0) {
		p->results = (p->results & 0xff) | (uint64_t) (8 | (to & 7)) << 8;
	}
	p->busy = busy;
	p->compared = compares ? 3 : p->compared;
	p->multiplied = multiplies;
	return wait + issue;
}

static bool x86mIs_(unsigned op);
static inline bool x86tIsVector_(const struct X86tInst* i) { return i->mmx && i->op >= 0x160 && x86mIs_(i->op & 0xff); }
// How long there is to wait for products: a bit for each register that is needed, and that is stored, which takes one clock more
static unsigned x86tWait_(const struct X86tPipe* p, unsigned needs, unsigned stores) {
	unsigned wait = 0;
	for (unsigned n = 0; n < 3; n++) {
		unsigned const place = p->results >> 4 * n & 15;
		if (place & 8) {
			unsigned const until = stores >> (place & 7) & 1 ? n + 1 : needs >> (place & 7) & 1 ? n : 0;
			wait = until > wait ? until : wait;
		}
	}
	return wait;
}
// MMX's: a clock each, a product to be used two after that. Those with memory or the other registers go first
static unsigned x86tVector_(struct X86tPipe* p, const struct X86tInst* i) {
	unsigned const op = i->op & 0xff, reg = 1u << (i->byte >> 3 & 7), rm = i->byte < 0xc0 ? 0 : 1u << (i->byte & 7), low = op & 15, high = op >> 4;
	bool const touches = i->byte < 0xc0 || op == 0x6e || op == 0x7e, empties = op == 0x77, byNumber = op >= 0x71 && op <= 0x73;
	unsigned const unit = op == 0xd5 || op == 0xe5 || op == 0xf5 ? 2 : op < 0x64 || (op > 0x66 && op < 0x6c) || byNumber || (high > 12 && low && low < 4) ? 1 : 0;
	unsigned const stores = (op == 0x7e || op == 0x7f) && touches ? reg : 0;
	unsigned const reads = empties || op == 0x6e || stores ? 0 : byNumber ? rm : op == 0x6f ? rm : op == 0x7f ? reg : reg | rm;
	unsigned const writes = empties || stores ? 0 : byNumber || op == 0x7f ? rm : reg;
	if (p->mate & 1 && (empties || touches || i->prefixes ? false : p->mate == 1 || (!(p->writes & (reads | writes)) && !(unit && unit == p->stack)))) {
		unsigned const clocks = x86tWait_(p, reads | writes, 0);
		x86tPass_(p, clocks);
		*p = (struct X86tPipe) { .fresh = p->mate == 1 ? p->writes : 0, .recent = (p->mate == 3 ? p->writes : 0) | writes, .results = p->results, .compared = p->compared, .busy = p->busy };
		if (unit == 2) {
			p->results = (p->results & 0xff) | (uint64_t) (8 | (i->byte >> 3 & 7)) << 8;
		}
		return clocks;
	}
	unsigned const recent = p->mate == 3 ? p->writes : p->recent, fresh = p->mate == 1 ? p->writes : p->mate == 3 ? 0 : p->fresh;
	bool const stall = !empties && !i->prefixes && x86tUses_(i) & fresh;   // (EMMS has no operand to be addressed)
	unsigned wait = x86tWait_(p, reads | writes, stores);
	wait = !wait && stores & recent ? 1 : wait;
	unsigned const clocks = 1 + i->prefixes + (wait > stall ? wait : stall);
	x86tPass_(p, clocks);
	*p = (struct X86tPipe) { .mate = empties ? 0 : 3, .changes = touches && !empties, .stack = empties ? 0 : unit, .writes = empties ? 0 : writes, .earlier = 0,
		.fresh = op == 0x7e && i->byte >= 0xc0 ? 1u << (i->byte & 7) : 0, .results = p->results, .compared = p->compared, .busy = p->busy };
	if (unit == 2) {
		p->results = (p->results & 0xff) | (uint64_t) (8 | (i->byte >> 3 & 7)) << 8;
	}
	return clocks;
}

// After a jump: the clocks a division still takes. One to an address that isn't in the instruction leaves nothing else either
static unsigned x86tJump_(struct X86tPipe* p, bool near) {
	unsigned const rest = p->busy;
	x86tPass_(p, rest);
	*p = near ? (struct X86tPipe) { .fresh = rest ? 0 : p->fresh, .results = p->results, .compared = p->compared } : (struct X86tPipe) { 0 };
	return rest;
}
static bool x86tLeaves_(const struct X86tInst* i) {
	unsigned const op = i->op, reg = i->byte >> 3 & 7;
	return (op & 0x1f0) == 0x70 || (op & 0x1f0) == 0x180 || (op & 0x1fc) == 0xe0 || (op & 0x1fc) == 0xe8 || op == 0x9a || op == 0xc2 || op == 0xc3 || (op >= 0xca && op <= 0xcf) ||
		(op == 0xff && reg > 1 && reg < 6);
}
static bool x86tMultiplies_(const struct X86tInst* i) {
	return i->op == 0x69 || i->op == 0x6b || i->op == 0x1af || ((i->op & 0x1fe) == 0xf6 && i->byte >> 3 & 4);
}
// The clocks this one takes besides those already counted, and what the pipes are after it
static unsigned x86tTake_(struct X86tPipe* p, const struct X86tInst* i) {
	unsigned const op = i->op, before = i->prefixes - i->repeats + (!i->mmx && op >= 0x100 && (op & 0x1f0) != 0x180);
	bool const floats = op >= 0xd8 && op < 0xe0;
	if (x86tIsVector_(i)) {
		return x86tVector_(p, i);
	}
	if (floats) {
		if (op == 0xd9 && (i->byte & 0xf8) == 0xc8) {
			// FXCH, which goes with one before it
			unsigned const clocks = p->mate == 2 && !before ? 0 : 1 + before, with = i->byte & 7;
			unsigned results = 0;
			x86tPass_(p, clocks);
			for (unsigned n = 0; n < 3; n++) {
				unsigned const place = p->results >> 4 * n & 15;
				results |= (!(place & 8) ? 0 : (place & 7) == 0 ? 8 | with : (place & 7) == with ? 8 : place) << 4 * n;
			}
			p->results = results & 0xfff;
			p->mate = 0;
			p->fresh = clocks ? 0 : p->fresh;
			return clocks;
		}
		bool first;
		unsigned const fresh = p->mate == 1 ? p->writes : p->fresh, stall = before + ((x86tUses_(i) & fresh) != 0 && !before);
		x86tPass_(p, stall);
		unsigned const clocks = stall + x86tFloat_(p, i, &first);
		p->mate = first ? 2 : 0;
		p->changes = p->stack = p->waited = p->first = p->writes = p->earlier = p->recent = 0;
		p->fresh = op == 0xdf && i->byte == 0xe0 ? 1 << X86_AX : 0;
		return clocks;
	}
	struct X86tFacts f = x86tFacts_(i);
	unsigned const own = i->own >= 0 ? (unsigned) i->own : f.clocks;
	uint8_t const kind = i->own >= 0 ? X86T_ALONE : f.kind;
	bool const jumps = kind == X86T_SECOND;
	bool const afterVector = p->mate == 3 && !p->changes;
	unsigned const mates = p->mate == 1 ? p->writes : 0, written = p->mate == 1 ? p->earlier : p->fresh;
	uint8_t const uses = f.uses | (f.stack ? 1 << X86_SP : 0);
	unsigned const length = i->length - i->prefixes;
	if ((p->mate == 1 || afterVector) && (jumps || (length < 8 && kind == X86T_EITHER)) && (!before || (i->mmx && !i->others)) && !(mates & (f.reads | f.writes | uses)) &&
			(afterVector || ((!(p->stack && f.stack) || (p->stack == X86T_PUSHES && f.stack != X86T_POPS) || (p->stack == X86T_POPS && f.stack == X86T_POPS)) &&
			!(p->stack && (f.uses | f.reads | f.writes) & 1 << X86_SP)))) {
		// It goes with the one before
		unsigned const first = p->first + 1u, stall = !p->waited && uses & written;
		unsigned const clocks = stall + before + (p->changes ? own - 1 : own > first ? own - first : 0);
		x86tPass_(p, clocks);
		*p = (struct X86tPipe) { .fresh = mates | f.writes, .recent = afterVector ? p->writes : 0, .results = p->results, .compared = p->compared, .busy = p->busy };
		return jumps ? clocks + x86tJump_(p, true) : clocks;
	}
	unsigned const fresh = p->mate == 1 ? p->writes : p->fresh;
	bool const stall = uses & fresh && !before;
	// (A multiplication is done in the floating-point unit)
	unsigned const clocks = own + before + (x86tMultiplies_(i) && p->busy > stall ? p->busy : stall);
	x86tPass_(p, clocks);
	bool const waits = length < (i->mmx ? 12 : 8) && (kind == X86T_EITHER || kind == X86T_FIRST);
	*p = (struct X86tPipe) { .mate = waits, .changes = waits && f.changes, .stack = waits ? f.stack : 0, .waited = waits && stall, .first = waits ? (own - 1) & 3 : 0,
		.writes = waits ? f.writes : 0, .earlier = waits && !before ? fresh : 0, .fresh = waits ? 0 : f.writes,
		.results = p->results, .compared = p->compared, .busy = p->busy };
	if (i->repeats) {
		// (How often isn't known here: whatever else was being done is taken to be done by then)
		*p = (struct X86tPipe) { 0 };
		return clocks;
	}
	return x86tLeaves_(i) ? clocks + x86tJump_(p, jumps) : clocks;
}
