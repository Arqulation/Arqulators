/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Intel's 8086 and 8088, for the machine that includes this after x86.h. Before it, the includer defines:
//   x86                                      its struct X86 (an lvalue)
//   X86_READ8(address), X86_READ16(address)  memory, by 20-bit addresses; a word may start at an odd one, but never
//   X86_WRITE8(address, data), X86_WRITE16   runs past the end of memory
//   X86_IN8(port), X86_IN16(port), X86_OUT8(port, data), X86_OUT16(port, data)
//   X86_ACKNOWLEDGE()                        the interrupt controller's vector for the INTR taken
// and gets x86Power, x86Instruction (one instruction with its prefixes, or the interrupt due before it), x86Nmi (an edge on the
// NMI line) and x86Loaded, to call after a save state is put back. The INTR line is x86.irq.
//
// Written from Intel's 8086 Family User's Manual (9800722-03). What the manual leaves undefined (flags, opcodes with no
// name) follows what the chip was measured to do: SingleStepTests' 8086 v2 set and its notes.
//
// Not here yet: the bus unit and its queue, so no instruction takes time, and one that changes the code right after it is
// seen to at once, where the chip has already fetched the old bytes.

typedef uint16_t x86u16 __attribute__((may_alias));
#define X86_R16(n) (*(x86u16*) &x86.r[n])
#define X86_R8(n) (((uint8_t*) &x86.r[(n) & 3])[(n) >> 2 & 1])

enum { X86_FLAGS_KEPT = 0x0fd5, X86_FLAGS_ONES = 0xf002 };

// --- Memory, by segment and offset: a word at the segment's last byte has its second half at the first

static inline uint32_t x86At_(unsigned segment, uint32_t offset) { return (x86.base[segment] + (offset & 0xffff)) & 0xfffff; }

static inline uint32_t x86ReadCode_(unsigned segment, uint32_t offset, bool word) {
	uint32_t const at = x86At_(segment, offset);
	if (!word) {
		return (uint8_t) X86_READ8(at);
	}
	if ((offset & 0xffff) == 0xffff || at == 0xfffff) {
		uint32_t const low = (uint8_t) X86_READ8(at);
		return low | (uint32_t) (uint8_t) X86_READ8(x86At_(segment, offset + 1)) << 8;
	}
	return (uint16_t) X86_READ16(at);
}

static inline uint32_t x86Read_(unsigned segment, uint32_t offset, bool word) {
	uint32_t const data = x86ReadCode_(segment, offset, word);
	x86.bus = (uint16_t) data;
	return data;
}

static inline void x86Write_(unsigned segment, uint32_t offset, bool word, uint32_t data) {
	uint32_t const at = x86At_(segment, offset);
	x86.bus = (uint16_t) data;
	if (!word) {
		X86_WRITE8(at, (uint8_t) data);
	} else if ((offset & 0xffff) == 0xffff || at == 0xfffff) {
		X86_WRITE8(at, (uint8_t) data);
		X86_WRITE8(x86At_(segment, offset + 1), (uint8_t) (data >> 8));
	} else {
		X86_WRITE16(at, (uint16_t) data);
	}
}

static inline uint8_t x86Fetch8_(void) {
	uint8_t const data = (uint8_t) x86ReadCode_(X86_CS, x86.ip, false);
	x86.ip = (x86.ip + 1) & 0xffff;
	return data;
}

static inline uint16_t x86Fetch16_(void) {
	uint16_t const data = (uint16_t) x86ReadCode_(X86_CS, x86.ip, true);
	x86.ip = (x86.ip + 2) & 0xffff;
	return data;
}

static inline uint32_t x86Fetch_(bool word) { return word ? x86Fetch16_() : x86Fetch8_(); }

static inline void x86Push_(uint32_t data) {
	X86_R16(X86_SP) = (uint16_t) (X86_R16(X86_SP) - 2);
	x86Write_(X86_SS, X86_R16(X86_SP), true, data);
}

// A byte read where a word is used: the other half of the bus still has the address that was on it
static inline uint32_t x86ReadHalf_(unsigned segment, uint32_t offset) {
	uint32_t const at = x86At_(segment, offset);
	return x86Read_(segment, offset, false) | (at & 1 ? at << 8 & 0xff00 : at & 0xff00);
}

static inline uint16_t x86Pop_(void) {
	uint16_t const data = (uint16_t) x86Read_(X86_SS, X86_R16(X86_SP), true);
	X86_R16(X86_SP) = (uint16_t) (X86_R16(X86_SP) + 2);
	return data;
}

static inline void x86Segment_(unsigned segment, uint16_t selector) {
	x86.s[segment] = selector;
	x86.base[segment] = (uint32_t) selector << 4;
}

static inline uint32_t x86Reg_(unsigned n, bool word) { return word ? X86_R16(n) : X86_R8(n); }
static inline void x86SetReg_(unsigned n, bool word, uint32_t data) {
	if (word) {
		X86_R16(n) = (uint16_t) data;
	} else {
		X86_R8(n) = (uint8_t) data;
	}
}

// --- Flags

static inline uint32_t x86Szp_(uint32_t result, bool word) {
	result &= word ? 0xffff : 0xff;
	return (result ? 0 : X86_ZF) | (result >> (word ? 8 : 0) & X86_SF) | (__builtin_parity(result & 0xff) ? 0 : X86_PF);
}

static inline void x86Flags_(uint32_t mask, uint32_t value) { x86.flags = (x86.flags & ~mask) | value; }

static inline uint32_t x86Add_(uint32_t a, uint32_t b, uint32_t carry, bool word) {
	uint32_t const r = a + b + carry;
	x86Flags_(X86_ARITHMETIC, x86Szp_(r, word) | (r >> (word ? 16 : 8) & X86_CF) | ((a ^ b ^ r) & X86_AF) |
		(((a ^ r) & (b ^ r)) >> (word ? 15 : 7) & 1) * X86_OF);
	return r & (word ? 0xffff : 0xff);
}

static inline uint32_t x86Sub_(uint32_t a, uint32_t b, uint32_t borrow, bool word) {
	uint32_t const r = a - b - borrow;
	x86Flags_(X86_ARITHMETIC, x86Szp_(r, word) | (r >> (word ? 16 : 8) & X86_CF) | ((a ^ b ^ r) & X86_AF) |
		(((a ^ b) & (a ^ r)) >> (word ? 15 : 7) & 1) * X86_OF);
	return r & (word ? 0xffff : 0xff);
}

static inline uint32_t x86Logic_(uint32_t r, bool word) {
	x86Flags_(X86_ARITHMETIC, x86Szp_(r, word));
	return r;
}

// ADD OR ADC SBB AND SUB XOR CMP; CMP's result is not kept
static inline uint32_t x86Alu_(unsigned op, uint32_t a, uint32_t b, bool word) {
	switch (op & 7) {
	case 0: return x86Add_(a, b, 0, word);
	case 1: return x86Logic_(a | b, word);
	case 2: return x86Add_(a, b, x86.flags & X86_CF, word);
	case 3: return x86Sub_(a, b, x86.flags & X86_CF, word);
	case 4: return x86Logic_(a & b, word);
	case 6: return x86Logic_(a ^ b, word);
	default: return x86Sub_(a, b, 0, word);
	}
}

static inline uint32_t x86Step_(uint32_t a, bool down, bool word) {
	uint32_t const carry = x86.flags & X86_CF;
	uint32_t const r = down ? x86Sub_(a, 1, 0, word) : x86Add_(a, 1, 0, word);
	x86Flags_(X86_CF, carry);
	return r;
}

// ROL ROR RCL RCR SHL SHR SETMO SAR, a bit at a time as the chip does them: the flags are the last step's, and all 8 bits of the
// count are used
static uint32_t x86Shift_(unsigned op, uint32_t a, unsigned count, bool word) {
	unsigned const top = word ? 15 : 7;
	uint32_t const mask = word ? 0xffff : 0xff;
	if (!count) {
		return a;
	}
	if (op == 6) {
		return x86Logic_(mask, word);
	}
	uint32_t carry = x86.flags & X86_CF, overflow = 0, half = 0;
	for (; count; count--) {
		uint32_t const high = a >> top & 1, low = a & 1;
		switch (op) {
		case 0: a = (a << 1 | high) & mask; carry = high; overflow = (a >> top & 1) ^ carry; break;
		case 1: a = a >> 1 | low << top; carry = low; overflow = (a >> top ^ a >> (top - 1)) & 1; break;
		case 2: a = (a << 1 | carry) & mask; carry = high; overflow = (a >> top & 1) ^ carry; break;
		case 3: a = a >> 1 | carry << top; carry = low; overflow = (a >> top ^ a >> (top - 1)) & 1; break;
		case 4: a = a << 1 & mask; carry = high; overflow = (a >> top & 1) ^ carry; half = a & X86_AF; break;
		case 5: a >>= 1; carry = low; overflow = high; break;
		default: a = a >> 1 | high << top; carry = low; overflow = 0; break;
		}
	}
	if (op < 4) {
		x86Flags_(X86_CF | X86_OF, carry | overflow * X86_OF);
	} else {
		x86Flags_(X86_ARITHMETIC, x86Szp_(a, word) | carry | overflow * X86_OF | half);
	}
	return a;
}

// --- Interrupts

static void x86Interrupt_(uint8_t vector) {
	uint32_t const at = vector * 4u;   // (read before the pushes, which may land on it)
	uint16_t const ip = (uint16_t) X86_READ16(at), cs = (uint16_t) X86_READ16(at + 2);
	x86Push_(x86.flags);
	x86.flags &= ~(uint32_t) (X86_IF | X86_TF);
	x86Push_(x86.s[X86_CS]);
	x86Push_(x86.ip);
	x86Segment_(X86_CS, cs);
	x86.ip = ip;
}

// --- Multiplying and dividing

// A repeat prefix sets the same latch as the operands' signs do, so it turns the result round (MUL's too, but not DIV's)
static void x86Multiply_(uint32_t b, bool isSigned, bool turned, bool word) {
	unsigned const bits = word ? 16 : 8;
	uint32_t const mask = word ? 0xffff : 0xff, a = X86_R16(X86_AX) & mask;
	uint32_t product;
	if (isSigned) {
		int32_t const p = word ? (int32_t) (int16_t) a * (int16_t) b : (int32_t) (int8_t) a * (int8_t) b;
		product = turned ? 0u - (uint32_t) p : (uint32_t) p;
	} else {
		product = turned ? 0u - a * b : a * b;
	}
	uint32_t const low = product & mask, high = product >> bits & mask;
	if (word) {
		X86_R16(X86_AX) = (uint16_t) low;
		X86_R16(X86_DX) = (uint16_t) high;
	} else {
		X86_R16(X86_AX) = (uint16_t) product;
	}
	// The flags are those of adding the low half's sign to the high half: zero when the product fits
	uint32_t const sign = isSigned ? low >> (bits - 1) : 0, rest = (high + sign) & mask;
	x86Flags_(X86_ARITHMETIC, x86Szp_(rest, word) | (sign && (high & 15) == 15 ? X86_AF : 0) | (rest ? X86_CF | X86_OF : 0));
}

// The chip's division, a bit at a time, since its flags are those of the last compare it kept: a bit shifted out of the trial
// remainder means the divisor fits, and then the compare's flags aren't stored. False for a quotient that doesn't fit.
static bool x86Divide_(uint32_t dividend, uint32_t divisor, bool isSigned, bool turned, bool word, uint32_t* quotient, uint32_t* remainder) {
	unsigned const bits = word ? 16 : 8;
	uint32_t const mask = word ? 0xffff : 0xff;
	bool negative = false, opposite = turned;
	if (isSigned) {
		if (dividend >> (2 * bits - 1) & 1) {
			dividend = (0u - dividend) & (word ? 0xffffffff : 0xffff);
			negative = true;
			opposite = !opposite;
		}
		if (divisor >> (bits - 1) & 1) {
			divisor = (0u - divisor) & mask;
			opposite = !opposite;
		}
	}
	uint32_t left = dividend >> bits, compared = left, q = 0;
	if (left >= divisor) {
		x86Sub_(compared, divisor, 0, word);
		return false;
	}
	for (unsigned bit = bits; bit--;) {
		left = left << 1 | (dividend >> bit & 1);
		compared = left <= mask ? left : compared;
		q <<= 1;
		if (left >= divisor) {
			left -= divisor;
			q |= 1;
		}
	}
	x86Sub_(compared, divisor, 0, word);
	x86Flags_(X86_CF, q >> (bits - 1) & 1 ? 0 : X86_CF);
	if (isSigned) {
		if (q >> (bits - 1)) {
			return false;
		}
		x86Flags_(X86_CF | X86_OF, 0);
		q = opposite ? 0u - q : q;
		left = negative ? 0u - left : left;
	}
	*quotient = q & mask;
	*remainder = left & mask;
	return true;
}

// --- Decimal adjusting

static void x86Decimal_(bool subtract) {
	uint32_t const before = X86_R8(0), flags = x86.flags;
	bool const half = (before & 15) > 9 || flags & X86_AF;
	bool const carry = before > (flags & X86_AF ? 0x9fu : 0x99u) || flags & X86_CF;
	uint32_t const by = (half ? 6 : 0) + (carry ? 0x60 : 0), after = (subtract ? before - by : before + by) & 0xff;
	X86_R8(0) = (uint8_t) after;
	uint32_t const overflow = (subtract ? before & ~after : ~before & after) & 0x80;
	x86Flags_(X86_ARITHMETIC, x86Szp_(after, false) | (half ? X86_AF : 0) | (carry ? X86_CF : 0) | (overflow ? X86_OF : 0));
}

static void x86Ascii_(bool subtract) {
	uint32_t const before = X86_R8(0);
	bool const adjust = (before & 15) > 9 || x86.flags & X86_AF;
	uint32_t const by = adjust ? 6 : 0, after = (subtract ? before - by : before + by) & 0xff;
	uint32_t const overflow = (subtract ? before & ~after : ~before & after) & 0x80;
	X86_R8(0) = after & 15;
	X86_R8(4) = (uint8_t) (X86_R8(4) + (adjust ? subtract ? -1 : 1 : 0));
	x86Flags_(X86_ARITHMETIC, x86Szp_(after, false) | (adjust ? X86_AF | X86_CF : 0) | (overflow ? X86_OF : 0));
}

// --- Operands

struct X86Operand {
	uint8_t reg, rm;       // rm: the register, when it is one
	uint8_t segment;
	bool memory;
};

// The ModR/M byte and its displacement; over: the segment a prefix names, or -1
static inline struct X86Operand x86ModRm_(int over) {
	uint8_t const m = x86Fetch8_();
	struct X86Operand o = { m >> 3 & 7, m & 7, X86_DS, m < 0xc0 };
	if (o.memory) {
		uint32_t at = 0;
		switch (o.rm) {
		case 0: at = X86_R16(X86_BX) + X86_R16(X86_SI); break;
		case 1: at = X86_R16(X86_BX) + X86_R16(X86_DI); break;
		case 2: at = X86_R16(X86_BP) + X86_R16(X86_SI); o.segment = X86_SS; break;
		case 3: at = X86_R16(X86_BP) + X86_R16(X86_DI); o.segment = X86_SS; break;
		case 4: at = X86_R16(X86_SI); break;
		case 5: at = X86_R16(X86_DI); break;
		case 6:
			if (m >> 6) {
				at = X86_R16(X86_BP);
				o.segment = X86_SS;
			} else {
				at = x86Fetch16_();
			}
			break;
		default: at = X86_R16(X86_BX); break;
		}
		if (m >> 6 == 1) {
			at += (uint32_t) (int8_t) x86Fetch8_();
		} else if (m >> 6 == 2) {
			at += x86Fetch16_();
		}
		x86.address = at & 0xffff;
	}
	if (over >= 0) {
		o.segment = (uint8_t) over;
	}
	return o;
}

static inline uint32_t x86Get_(const struct X86Operand* o, bool word) {
	return o->memory ? x86Read_(o->segment, x86.address, word) : x86Reg_(o->rm, word);
}

static inline void x86Put_(const struct X86Operand* o, bool word, uint32_t data) {
	if (o->memory) {
		x86Write_(o->segment, x86.address, word, data);
	} else {
		x86SetReg_(o->rm, word, data);
	}
}

static inline bool x86Condition_(unsigned c) {
	uint32_t const f = x86.flags;
	bool const less = !(f & X86_SF) != !(f & X86_OF);
	bool yes;
	switch (c >> 1 & 7) {
	case 0: yes = f & X86_OF; break;
	case 1: yes = f & X86_CF; break;
	case 2: yes = f & X86_ZF; break;
	case 3: yes = f & (X86_CF | X86_ZF); break;
	case 4: yes = f & X86_SF; break;
	case 5: yes = f & X86_PF; break;
	case 6: yes = less; break;
	default: yes = less || f & X86_ZF; break;
	}
	return yes != (c & 1);
}

static inline void x86Jump_(uint32_t by) { x86.ip = (x86.ip + by) & 0xffff; }

// --- String instructions: one, or as many as CX says. An interrupt due stops a repeat between two: it goes on from the byte
// before the opcode, so of several prefixes only the last is still there, as on the chip.
static void x86String_(uint8_t op, uint8_t repeat, int over) {
	bool const word = op & 1;
	unsigned const from = over >= 0 ? (unsigned) over : X86_DS;
	uint32_t const by = (x86.flags & X86_DF ? 0u - 1 : 1u) << word;
	bool const compares = (op & 0xf6) == 0xa6;
	while (!repeat || X86_R16(X86_CX)) {
		uint16_t const si = X86_R16(X86_SI), di = X86_R16(X86_DI);
		if (repeat) {
			X86_R16(X86_CX)--;
		}
		bool source = false, target = true;
		switch (op & 0xfe) {
		case 0xa4: x86Write_(X86_ES, di, word, x86Read_(from, si, word)); source = true; break;
		case 0xa6: {
			uint32_t const a = x86Read_(from, si, word);
			x86Sub_(a, x86Read_(X86_ES, di, word), 0, word);
			source = true;
			break;
		}
		case 0xaa: x86Write_(X86_ES, di, word, X86_R16(X86_AX)); break;
		case 0xac: x86SetReg_(X86_AX, word, x86Read_(from, si, word)); source = true; target = false; break;
		default: x86Sub_(x86Reg_(X86_AX, word), x86Read_(X86_ES, di, word), 0, word); break;
		}
		if (source) {
			X86_R16(X86_SI) = (uint16_t) (si + by);
		}
		if (target) {
			X86_R16(X86_DI) = (uint16_t) (di + by);
		}
		if (!repeat || (compares && !(x86.flags & X86_ZF) == (repeat == 0xf3))) {
			return;
		}
		if (X86_R16(X86_CX) && (x86.nmi || x86.flags & X86_TF || (x86.irq && x86.flags & X86_IF))) {
			x86.ip = (x86.ip - 2) & 0xffff;
			return;
		}
	}
}

// --- The groups

static void x86Group3_(bool word, uint8_t repeat, int over) {
	struct X86Operand const o = x86ModRm_(over);
	uint32_t const a = x86Get_(&o, word);
	switch (o.reg) {
	case 0: case 1: x86Logic_(a & x86Fetch_(word), word); break;
	case 2: x86Put_(&o, word, ~a); break;
	case 3: x86Put_(&o, word, x86Sub_(0, a, 0, word)); break;
	case 4: case 5: x86Multiply_(a, o.reg == 5, repeat, word); break;
	default: {
		uint32_t q, r;
		uint32_t const dividend = word ? (uint32_t) X86_R16(X86_DX) << 16 | X86_R16(X86_AX) : X86_R16(X86_AX);
		if (!x86Divide_(dividend, a, o.reg == 7, repeat && o.reg == 7, word, &q, &r)) {
			x86Interrupt_(0);
		} else if (word) {
			X86_R16(X86_AX) = (uint16_t) q;
			X86_R16(X86_DX) = (uint16_t) r;
		} else {
			X86_R16(X86_AX) = (uint16_t) (q | r << 8);
		}
		break;
	}
	}
}

// The byte forms do what the word ones do with half a bus: only a byte is read or pushed, and a byte register gives its whole
// word with its own half first
static void x86PushPart_(bool word, uint32_t data) {
	X86_R16(X86_SP) = (uint16_t) (X86_R16(X86_SP) - 2);
	x86Write_(X86_SS, X86_R16(X86_SP), word, data);
}

static uint32_t x86GetWhole_(const struct X86Operand* o, bool word, uint32_t more) {
	if (o->memory) {
		return word ? x86Read_(o->segment, x86.address + more, true) : x86ReadHalf_(o->segment, x86.address + more);
	}
	uint32_t const whole = X86_R16(word ? o->rm : o->rm & 3);
	return !word && o->rm & 4 ? (whole >> 8 | whole << 8) & 0xffff : whole;
}

// A far pointer in memory; for one in a register the chip takes the last word that was on the bus, and the word after the last address
static void x86Pointer_(const struct X86Operand* o, bool word, uint32_t* offset, uint32_t* segment) {
	*offset = o->memory ? x86GetWhole_(o, word, 0) : x86.bus;
	*segment = word ? x86Read_(o->segment, x86.address + 2, true) : x86ReadHalf_(o->segment, x86.address + 2);
}

static void x86Group5_(bool word, int over) {
	struct X86Operand const o = x86ModRm_(over);
	uint32_t const back = x86.ip;
	switch (o.reg) {
	case 0: case 1: x86Put_(&o, word, x86Step_(x86Get_(&o, word), o.reg, word)); break;
	case 2:
		x86.ip = x86GetWhole_(&o, word, 0);
		x86PushPart_(word, back);
		break;
	case 4: x86.ip = x86GetWhole_(&o, word, 0); break;
	case 3: case 5: {
		uint32_t ip, cs;
		x86Pointer_(&o, word, &ip, &cs);
		if (o.reg == 3) {
			x86PushPart_(word, x86.s[X86_CS]);
			x86PushPart_(word, back);
		}
		x86Segment_(X86_CS, (uint16_t) cs);
		x86.ip = ip;
		break;
	}
	default:   // PUSH; of SP, what it is after
		x86PushPart_(word, x86GetWhole_(&o, word, 0) - (word && !o.memory && o.rm == X86_SP ? 2 : 0));
		break;
	}
}

// --- One instruction

static __attribute__((unused)) void x86Instruction(void) {
	if (x86.inhibit) {
		x86.inhibit = 0;
	} else if (x86.nmi) {
		x86.nmi = 0;
		x86.halted = 0;
		x86Interrupt_(2);
		return;
	} else if (x86.irq && x86.flags & X86_IF) {
		x86.halted = 0;
		x86Interrupt_((uint8_t) X86_ACKNOWLEDGE());
		return;
	}
	if (x86.halted) {
		return;
	}
	uint32_t const trap = x86.flags & X86_TF;
	int over = -1;
	uint8_t repeat = 0, op;
	for (;;) {
		op = x86Fetch8_();
		if ((op & 0xe7) == 0x26) {
			over = op >> 3 & 3;
		} else if (op == 0xf2 || op == 0xf3) {
			repeat = op;
		} else if (op != 0xf0 && op != 0xf1) {   // LOCK
			break;
		}
	}
	bool const word = op & 1;
	switch (op) {
	case 0x00: case 0x01: case 0x08: case 0x09: case 0x10: case 0x11: case 0x18: case 0x19:
	case 0x20: case 0x21: case 0x28: case 0x29: case 0x30: case 0x31: case 0x38: case 0x39: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const r = x86Alu_(op >> 3, x86Get_(&o, word), x86Reg_(o.reg, word), word);
		if (op < 0x38) {
			x86Put_(&o, word, r);
		}
		break;
	}
	case 0x02: case 0x03: case 0x0a: case 0x0b: case 0x12: case 0x13: case 0x1a: case 0x1b:
	case 0x22: case 0x23: case 0x2a: case 0x2b: case 0x32: case 0x33: case 0x3a: case 0x3b: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const r = x86Alu_(op >> 3, x86Reg_(o.reg, word), x86Get_(&o, word), word);
		if (op < 0x38) {
			x86SetReg_(o.reg, word, r);
		}
		break;
	}
	case 0x04: case 0x05: case 0x0c: case 0x0d: case 0x14: case 0x15: case 0x1c: case 0x1d:
	case 0x24: case 0x25: case 0x2c: case 0x2d: case 0x34: case 0x35: case 0x3c: case 0x3d: {
		uint32_t const r = x86Alu_(op >> 3, x86Reg_(X86_AX, word), x86Fetch_(word), word);
		if (op < 0x38) {
			x86SetReg_(X86_AX, word, r);
		}
		break;
	}
	case 0x06: case 0x0e: case 0x16: case 0x1e: x86Push_(x86.s[op >> 3]); break;
	case 0x07: case 0x0f: case 0x17: case 0x1f:
		x86Segment_(op >> 3, x86Pop_());
		x86.inhibit = 1;
		break;
	case 0x27: x86Decimal_(false); break;
	case 0x2f: x86Decimal_(true); break;
	case 0x37: x86Ascii_(false); break;
	case 0x3f: x86Ascii_(true); break;
	case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
	case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f:
		X86_R16(op & 7) = (uint16_t) x86Step_(X86_R16(op & 7), op & 8, true);
		break;
	case 0x50: case 0x51: case 0x52: case 0x53: case 0x55: case 0x56: case 0x57: x86Push_(X86_R16(op & 7)); break;
	case 0x54: x86Push_(X86_R16(X86_SP) - 2u); break;
	case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e: case 0x5f: {
		uint16_t const data = x86Pop_();
		X86_R16(op & 7) = data;
		break;
	}
	case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67:   // (the same as 70 to 7F)
	case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: case 0x6d: case 0x6e: case 0x6f:
	case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
	case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f: {
		uint32_t const by = (uint32_t) (int8_t) x86Fetch8_();
		if (x86Condition_(op & 15)) {
			x86Jump_(by);
		}
		break;
	}
	case 0x80: case 0x81: case 0x82: case 0x83: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const a = x86Get_(&o, word);
		uint32_t const b = op == 0x81 ? x86Fetch16_() : (uint32_t) (int8_t) x86Fetch8_() & (word ? 0xffff : 0xff);
		uint32_t const r = x86Alu_(o.reg, a, b, word);
		if (o.reg != 7) {
			x86Put_(&o, word, r);
		}
		break;
	}
	case 0x84: case 0x85: {
		struct X86Operand const o = x86ModRm_(over);
		x86Logic_(x86Get_(&o, word) & x86Reg_(o.reg, word), word);
		break;
	}
	case 0x86: case 0x87: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const a = x86Get_(&o, word);
		x86Put_(&o, word, x86Reg_(o.reg, word));
		x86SetReg_(o.reg, word, a);
		break;
	}
	case 0x88: case 0x89: {
		struct X86Operand const o = x86ModRm_(over);
		x86Put_(&o, word, x86Reg_(o.reg, word));
		break;
	}
	case 0x8a: case 0x8b: {
		struct X86Operand const o = x86ModRm_(over);
		x86SetReg_(o.reg, word, x86Get_(&o, word));
		break;
	}
	case 0x8c: {
		struct X86Operand const o = x86ModRm_(over);
		x86Put_(&o, true, x86.s[o.reg & 3]);
		break;
	}
	case 0x8d: {
		struct X86Operand const o = x86ModRm_(over);
		X86_R16(o.reg) = (uint16_t) x86.address;
		break;
	}
	case 0x8e: {
		struct X86Operand const o = x86ModRm_(over);
		x86Segment_(o.reg & 3, (uint16_t) x86Get_(&o, true));
		x86.inhibit = 1;
		break;
	}
	case 0x8f: {
		struct X86Operand const o = x86ModRm_(over);
		uint16_t const data = x86Pop_();
		x86Put_(&o, true, data);
		break;
	}
	case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
		uint16_t const a = X86_R16(op & 7);
		X86_R16(op & 7) = X86_R16(X86_AX);
		X86_R16(X86_AX) = a;
		break;
	}
	case 0x98: X86_R16(X86_AX) = (uint16_t) (int8_t) X86_R8(0); break;
	case 0x99: X86_R16(X86_DX) = X86_R16(X86_AX) & 0x8000 ? 0xffff : 0; break;
	case 0x9a: {
		uint16_t const ip = x86Fetch16_(), cs = x86Fetch16_();
		x86Push_(x86.s[X86_CS]);
		x86Push_(x86.ip);
		x86Segment_(X86_CS, cs);
		x86.ip = ip;
		break;
	}
	case 0x9b: break;   // WAIT: the TEST pin is held ready until there is an 8087
	case 0x9c: x86Push_(x86.flags); break;
	case 0x9d: x86.flags = (x86Pop_() & X86_FLAGS_KEPT) | X86_FLAGS_ONES; break;
	case 0x9e: x86Flags_(0xff, (X86_R8(4) & 0xd5) | 2); break;
	case 0x9f: X86_R8(4) = (uint8_t) x86.flags; break;
	case 0xa0: case 0xa1: x86SetReg_(X86_AX, word, x86Read_(over >= 0 ? (unsigned) over : X86_DS, x86Fetch16_(), word)); break;
	case 0xa2: case 0xa3: x86Write_(over >= 0 ? (unsigned) over : X86_DS, x86Fetch16_(), word, X86_R16(X86_AX)); break;
	case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf:
		x86String_(op, repeat, over);
		break;
	case 0xa8: case 0xa9: x86Logic_(x86Reg_(X86_AX, word) & x86Fetch_(word), word); break;
	case 0xb0: case 0xb1: case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb6: case 0xb7: X86_R8(op & 7) = x86Fetch8_(); break;
	case 0xb8: case 0xb9: case 0xba: case 0xbb: case 0xbc: case 0xbd: case 0xbe: case 0xbf: X86_R16(op & 7) = x86Fetch16_(); break;
	case 0xc0: case 0xc1: case 0xc2: case 0xc3: {   // (C0, C1, C8 and C9 are C2, C3, CA and CB)
		uint32_t const more = word ? 0 : x86Fetch16_();
		x86.ip = x86Pop_();
		X86_R16(X86_SP) = (uint16_t) (X86_R16(X86_SP) + more);
		break;
	}
	case 0xc8: case 0xc9: case 0xca: case 0xcb: {
		uint32_t const more = word ? 0 : x86Fetch16_();
		x86.ip = x86Pop_();
		x86Segment_(X86_CS, x86Pop_());
		X86_R16(X86_SP) = (uint16_t) (X86_R16(X86_SP) + more);
		break;
	}
	case 0xc4: case 0xc5: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t offset, segment;
		x86Pointer_(&o, true, &offset, &segment);
		x86Segment_(word ? X86_DS : X86_ES, (uint16_t) segment);
		X86_R16(o.reg) = (uint16_t) offset;
		break;
	}
	case 0xc6: case 0xc7: {
		struct X86Operand const o = x86ModRm_(over);
		x86Put_(&o, word, x86Fetch_(word));
		break;
	}
	case 0xcc: x86Interrupt_(3); break;
	case 0xcd: x86Interrupt_(x86Fetch8_()); break;
	case 0xce:
		if (x86.flags & X86_OF) {
			x86Interrupt_(4);
		}
		break;
	case 0xcf:
		x86.ip = x86Pop_();
		x86Segment_(X86_CS, x86Pop_());
		x86.flags = (x86Pop_() & X86_FLAGS_KEPT) | X86_FLAGS_ONES;
		break;
	case 0xd0: case 0xd1: case 0xd2: case 0xd3: {
		struct X86Operand const o = x86ModRm_(over);
		x86Put_(&o, word, x86Shift_(o.reg, x86Get_(&o, word), op & 2 ? X86_R8(1) : 1, word));
		break;
	}
	case 0xd4: {
		uint32_t q, r;
		if (x86Divide_(X86_R8(0), x86Fetch8_(), false, false, false, &q, &r)) {
			X86_R16(X86_AX) = (uint16_t) (q << 8 | r);
			x86Logic_(r, false);
		} else {
			x86Interrupt_(0);
		}
		break;
	}
	case 0xd5: {
		uint32_t const tens = X86_R8(4) * x86Fetch8_() & 0xff;
		X86_R16(X86_AX) = (uint16_t) x86Add_(X86_R8(0), tens, 0, false);
		break;
	}
	case 0xd6: X86_R8(0) = x86.flags & X86_CF ? 0xff : 0; break;   // SALC
	case 0xd7: X86_R8(0) = (uint8_t) x86Read_(over >= 0 ? (unsigned) over : X86_DS, X86_R16(X86_BX) + (uint32_t) X86_R8(0), false); break;
	case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf: {
		struct X86Operand const o = x86ModRm_(over);   // ESC: the operand is read for an 8087 to see
		x86Get_(&o, true);
		break;
	}
	case 0xe0: case 0xe1: case 0xe2: case 0xe3: {
		uint32_t const by = (uint32_t) (int8_t) x86Fetch8_();
		if (op != 0xe3) {
			X86_R16(X86_CX)--;
		}
		bool const zero = x86.flags & X86_ZF, some = X86_R16(X86_CX);
		if (op == 0xe3 ? !some : some && (op == 0xe2 || zero == (op == 0xe1))) {
			x86Jump_(by);
		}
		break;
	}
	case 0xe4: X86_R8(0) = (uint8_t) X86_IN8(x86Fetch8_()); break;
	case 0xe5: X86_R16(X86_AX) = (uint16_t) X86_IN16(x86Fetch8_()); break;
	case 0xe6: { uint16_t const port = x86Fetch8_(); X86_OUT8(port, X86_R8(0)); break; }
	case 0xe7: { uint16_t const port = x86Fetch8_(); X86_OUT16(port, X86_R16(X86_AX)); break; }
	case 0xe8: {
		uint32_t const by = x86Fetch16_();
		x86Push_(x86.ip);
		x86Jump_(by);
		break;
	}
	case 0xe9: { uint32_t const by = x86Fetch16_(); x86Jump_(by); break; }
	case 0xea: {
		uint16_t const ip = x86Fetch16_();
		x86Segment_(X86_CS, x86Fetch16_());
		x86.ip = ip;
		break;
	}
	case 0xeb: { uint32_t const by = (uint32_t) (int8_t) x86Fetch8_(); x86Jump_(by); break; }
	case 0xec: X86_R8(0) = (uint8_t) X86_IN8(X86_R16(X86_DX)); break;
	case 0xed: X86_R16(X86_AX) = (uint16_t) X86_IN16(X86_R16(X86_DX)); break;
	case 0xee: X86_OUT8(X86_R16(X86_DX), X86_R8(0)); break;
	case 0xef: X86_OUT16(X86_R16(X86_DX), X86_R16(X86_AX)); break;
	case 0xf4: x86.halted = 1; break;
	case 0xf5: x86.flags ^= X86_CF; break;
	case 0xf6: case 0xf7: x86Group3_(word, repeat, over); break;
	case 0xf8: case 0xf9: x86Flags_(X86_CF, op & 1); break;
	case 0xfa: x86.flags &= ~(uint32_t) X86_IF; break;
	case 0xfb:
		// (An interrupt waits for the instruction after it, if they were off)
		x86.inhibit = !(x86.flags & X86_IF);
		x86.flags |= X86_IF;
		break;
	case 0xfc: case 0xfd: x86Flags_(X86_DF, op & 1 ? X86_DF : 0); break;
	case 0xfe: case 0xff: x86Group5_(word, over); break;
	default: break;   // (the prefixes: not here)
	}
	if (trap && !x86.inhibit) {
		x86.halted = 0;
		x86Interrupt_(1);
	}
}

static __attribute__((unused)) void x86Nmi(void) { x86.nmi = 1; }

static __attribute__((unused)) void x86Power(void) {
	x86 = (struct X86) { .flags = X86_FLAGS_ONES };
	x86Segment_(X86_CS, 0xffff);
}

// After a save state is put back: everything in the range the chip gives it, a state the core saved left as it was
static __attribute__((cold, unused)) void x86Loaded(void) {
	for (int n = 0; n < 8; n++) {
		x86.r[n] &= 0xffff;
	}
	for (int n = 0; n < 6; n++) {
		x86.base[n] = (uint32_t) x86.s[n] << 4;
	}
	x86.ip &= 0xffff;
	x86.address &= 0xffff;
	x86.flags = (x86.flags & X86_FLAGS_KEPT) | X86_FLAGS_ONES;
	x86.halted = x86.halted != 0;
	x86.inhibit = x86.inhibit != 0;
	x86.irq = x86.irq != 0;
	x86.nmi = x86.nmi != 0;
}

#undef X86_R16
#undef X86_R8
