/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Intel's 8086 and 8088, for the machine that includes this after x86.h. Before it, the includer defines:
//   x86                                      its struct X86 (an lvalue)
//   X86_READ8(address), X86_READ16(address)  memory, by 20-bit addresses; a word may start at an odd one, but never
//   X86_WRITE8(address, data), X86_WRITE16   runs past the end of memory
//   X86_IN8(port), X86_IN16(port), X86_OUT8(port, data), X86_OUT16(port, data)
//   X86_WIDE                                 whether the bus has 16 bits (an 8086) or 8 (an 8088)
//   X86_CLOCK(cycle, t, queue)               a clock passes: enum X86Cycle, its T-state (0 idle), what the queue did
//   X86_WAITS(cycle)                         how many wait states a cycle takes
//   X86_ACKNOWLEDGE()                        the interrupt controller's vector for the INTR taken
// and gets x86Power, x86Instruction (one instruction with its prefixes, or the interrupt due before it), x86Nmi (an edge on the
// NMI line) and x86Loaded, to call after a save state is put back. The INTR line is x86.irq.
//
// Written from Intel's 8086 Family User's Manual (9800722-03). What the manual leaves undefined (flags, opcodes with no
// name) follows what the chip was measured to do: SingleStepTests' 8086 v2 set and its notes.
//
// Its timing is theirs too, clock for clock, from the same recordings of an 8086 and an 8088. An access of the machine's comes in
// its cycle's T3 or T4; X86_CLOCK is called at the start of every clock, and may change x86.irq and x86.test.

typedef uint16_t x86u16 __attribute__((may_alias));
#define X86_R16(n) (*(x86u16*) &x86.r[n])
#define X86_R8(n) (((uint8_t*) &x86.r[(n) & 3])[(n) >> 2 & 1])

enum { X86_FLAGS_KEPT = 0x0fd5, X86_FLAGS_ONES = 0xf002 };

// --- The bus unit: a clock at a time, with the execution unit's work going on beside it
//
// A bus cycle is T1 to T4, with the machine's wait states after T3. What follows it is decided in T3: the cycle the execution
// unit has asked for, or a fetch if the queue will have room for it, or nothing. From idle a cycle starts two clocks after
// it is decided, a fetch only being decided on in the first idle clock when
// the queue has two bytes or fewer.

#define X86_WIDE_ (X86_WIDE)
enum { X86_NOT_READ, X86_FIRST, X86_EMPTIED, X86_NEXT };   // what the queue did in a clock, as its status pins say it

static inline unsigned x86QueueSize_(void) { return X86_WIDE_ ? 6 : 4; }

static inline uint32_t x86FetchAt_(void) { return (x86.base[X86_CS] + ((x86.ip + x86.queued) & 0xffff)) & 0xfffff; }

// Whether a fetch would find room, with so many bytes already on their way
static inline bool x86Room_(unsigned coming) {
	return !x86.suspended && x86.queued + coming + (X86_WIDE_ ? 2 : 1) <= x86QueueSize_();
}

static inline void x86Decide_(bool fetch) {
	x86.next = x86.asked ? x86.asked : fetch ? X86_FETCH : X86_IDLE;
}

static void x86Tick_(unsigned queue) {
	x86.tested = x86.test;
	X86_CLOCK(x86.t ? x86.cycle : X86_IDLE, x86.t, queue);
	(void) queue;
	x86.seen = (uint8_t) (x86.seen << 2 | x86.nmi << 1 | x86.irq);
	x86.flushed = 0;
	x86.queued += x86.arriving;   // (what a fetch brought can be read from the second clock after its T4)
	x86.arriving = 0;
	switch (x86.t) {
	case 1:
		x86.t = x86.cycle == X86_HALT ? 0 : 2;   // (telling the machine it has halted takes a clock)
		return;
	case 2:
		x86.t = 3;
		x86.waits = (uint8_t) X86_WAITS(x86.cycle);
		return;
	case 3:
		if (x86.waits) {
			x86.waits--;
			return;
		}
		x86.t = 4;
		if (x86.asked == x86.cycle) {
			x86.asked = X86_IDLE;   // (served: another is asked for before the decision when a word takes two)
			if (x86.again) {
				x86.again = 0;
				x86.asked = x86.cycle;
			}
		}
		x86Decide_(x86Room_(x86.cycle == X86_FETCH ? X86_WIDE_ ? 2 : 1 : 0));
		return;
	case 4:
		if (x86.cycle == X86_FETCH) {
			uint32_t const at = x86FetchAt_();
			if (X86_WIDE_ && !(at & 1)) {
				uint32_t const data = X86_READ16(at);
				x86.queue[x86.queued] = (uint8_t) data;
				x86.queue[x86.queued + 1] = (uint8_t) (data >> 8);
				x86.arriving = 2;
			} else {
				x86.queue[x86.queued] = (uint8_t) X86_READ8(at);
				x86.arriving = 1;
			}
		}
		x86.rested = x86.cycle != X86_FETCH;
		// (Asked for in T4 itself: too late for a fetch already decided on, which is dropped)
		if (x86.next && (x86.next != X86_FETCH || (!x86.asked && !x86.suspended))) {
			x86.cycle = x86.next;
			x86.t = 1;
		} else {
			x86.t = 0;
		}
		x86.next = X86_IDLE;
		return;
	default:
		if (x86.halting && x86.next != X86_FETCH) {
			x86.halting = 0;
			x86.next = X86_IDLE;
			x86.cycle = X86_HALT;
			x86.t = 1;
			return;
		}
		if (x86.next == X86_FETCH && (x86.asked || x86.suspended)) {
			x86.next = X86_IDLE;
			return;
		}
		if (!x86.next) {
			x86Decide_((x86.rested || x86.queued <= 2) && x86Room_(0));
			x86.rested = 1;
			return;
		}
		x86.cycle = x86.next;
		x86.next = X86_IDLE;
		x86.t = 1;
		return;
	}
}

// A fetch about to start, or a halt cycle, but not yet on the bus, gives way
static inline void x86Drop_(void) {
	x86.halting = 0;
	if (x86.t == 1 && (x86.cycle == X86_FETCH || x86.cycle == X86_HALT)) {
		x86.t = 0;
		x86.rested = 1;
	}
}

// The execution unit works on for so many clocks
static inline void x86Work_(unsigned clocks) {
	while (clocks--) {
		x86Tick_(X86_NOT_READ);
	}
}

static inline uint8_t x86Take_(unsigned how) {
	while (!x86.queued) {
		x86Tick_(X86_NOT_READ);
	}
	uint8_t const data = x86.queue[0];
	memmove(x86.queue, x86.queue + 1, sizeof(x86.queue) - 1);   // (with what is arriving)
	x86.queued--;
	x86.ip = (x86.ip + 1) & 0xffff;
	x86Tick_(how);
	return data;
}

static inline uint8_t x86Fetch8_(void) { return x86Take_(X86_NEXT); }

static inline uint16_t x86Fetch16_(void) {
	uint16_t const low = x86Fetch8_();
	return (uint16_t) (low | x86Fetch8_() << 8);
}

static inline uint32_t x86Fetch_(bool word) { return word ? x86Fetch16_() : x86Fetch8_(); }

// A jump: no more fetching where it was, once the cycle under way is over; then from the new address
static inline void x86Suspend_(void) {
	x86.suspended = 1;
	x86Drop_();
	while (x86.t) {
		x86Tick_(X86_NOT_READ);
	}
	x86Tick_(X86_NOT_READ);
}

static inline void x86Flush_(void) {
	x86.queued = 0;
	x86.suspended = 0;
	x86.rested = 1;
	x86Tick_(X86_EMPTIED);
	x86.flushed = 1;
}

// A cycle of the execution unit's, from asking for it to the clock before its last: T4
static inline void x86Cycle_(unsigned cycle, bool twice) {
	x86.asked = (uint8_t) cycle;
	x86Drop_();
	x86.again = twice;
	while (x86.asked) {
		x86Tick_(X86_NOT_READ);
	}
}

// --- Memory, by segment and offset: a word at the segment's last byte has its second half at the first

static inline uint32_t x86At_(unsigned segment, uint32_t offset) { return (x86.base[segment] + (offset & 0xffff)) & 0xfffff; }

static inline bool x86Twice_(uint32_t at, bool word) { return word && (!X86_WIDE_ || at & 1); }

static inline uint32_t x86Read_(unsigned segment, uint32_t offset, bool word) {
	uint32_t const at = x86At_(segment, offset);
	bool const twice = x86Twice_(at, word);
	x86Cycle_(X86_READ, twice);
	uint32_t data;
	if (twice) {
		data = (uint8_t) X86_READ8(at);
		data |= (uint32_t) (uint8_t) X86_READ8(x86At_(segment, offset + 1)) << 8;
	} else {
		data = word ? (uint16_t) X86_READ16(at) : (uint8_t) X86_READ8(at);
	}
	x86Tick_(X86_NOT_READ);
	x86.bus = (uint16_t) data;
	return data;
}

// A word of the interrupt table
static inline uint32_t x86ReadAt_(uint32_t at) {
	x86Cycle_(X86_READ, !X86_WIDE_);
	uint32_t const data = (uint16_t) X86_READ16(at);
	x86Tick_(X86_NOT_READ);
	return data;
}

static inline void x86Write_(unsigned segment, uint32_t offset, bool word, uint32_t data) {
	uint32_t const at = x86At_(segment, offset);
	bool const twice = x86Twice_(at, word);
	x86.bus = (uint16_t) data;
	x86Cycle_(X86_WRITE, twice);
	if (twice) {
		X86_WRITE8(at, (uint8_t) data);
		X86_WRITE8(x86At_(segment, offset + 1), (uint8_t) (data >> 8));
	} else if (word) {
		X86_WRITE16(at, (uint16_t) data);
	} else {
		X86_WRITE8(at, (uint8_t) data);
	}
}

static inline uint32_t x86In_(uint16_t port, bool word) {
	bool const twice = x86Twice_(port, word);
	x86Cycle_(X86_IN, twice);
	uint32_t data;
	if (twice) {
		data = (uint8_t) X86_IN8(port);
		data |= (uint32_t) (uint8_t) X86_IN8((uint16_t) (port + 1)) << 8;
	} else {
		data = word ? (uint16_t) X86_IN16(port) : (uint8_t) X86_IN8(port);
	}
	x86Tick_(X86_NOT_READ);
	return data;
}

static inline void x86Out_(uint16_t port, bool word, uint32_t data) {
	bool const twice = x86Twice_(port, word);
	x86Cycle_(X86_OUT, twice);
	if (twice) {
		X86_OUT8(port, (uint8_t) data);
		X86_OUT8((uint16_t) (port + 1), (uint8_t) (data >> 8));
	} else if (word) {
		X86_OUT16(port, (uint16_t) data);
	} else {
		X86_OUT8(port, (uint8_t) data);
	}
}

static inline void x86Push_(uint32_t data) {
	X86_R16(X86_SP) = (uint16_t) (X86_R16(X86_SP) - 2);
	x86Write_(X86_SS, X86_R16(X86_SP), true, data);
}

// A byte read where a word is used: the other half of the bus still has the address that was on it (an 8088 has
// no other half: ones)
static inline uint32_t x86ReadHalf_(unsigned segment, uint32_t offset) {
	uint32_t const at = x86At_(segment, offset);
	return x86Read_(segment, offset, false) | (!X86_WIDE_ ? 0xff00 : at & 1 ? at << 8 & 0xff00 : at & 0xff00);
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

// To another address, the bus unit let finish and told to start again there
static inline void x86Go_(uint32_t ip, unsigned clocks) {
	x86Suspend_();
	x86Work_(clocks);
	x86.ip = ip & 0xffff;
	x86Flush_();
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

// The lines count as they were a few clocks before the instruction's end
#ifndef X86_NMI_SEEN
#define X86_NMI_SEEN 3
#define X86_IRQ_SEEN 2
#endif
static inline bool x86NmiSeen_(void) { return x86.nmi && x86.seen >> (2 * X86_NMI_SEEN + 1) & 1; }
static inline bool x86IrqSeen_(uint32_t flags) { return x86.seen >> (2 * X86_IRQ_SEEN) & 1 && flags & X86_IF; }

// What comes before the next instruction, decided as one ends; trap: whether it began with TF set; flags: with the IF that counts
static inline void x86End_(bool trap, uint32_t flags) {
	// (A trap comes last, and isn't forgotten when another goes first: TF set by now is enough then. After STI only INTR has to wait)
	x86.barred = x86.inhibit == 1;
	x86.held = x86.inhibit == 2;
	x86.trapped = (trap || x86.flags & X86_TF) && x86.inhibit != 1;
	x86.due = x86.inhibit == 1 ? X86_NOTHING : x86NmiSeen_() ? X86_NMI : x86IrqSeen_(flags) && !x86.inhibit ? X86_INTR :
		trap ? X86_TRAP : X86_NOTHING;
	x86.inhibit = 0;
	x86.waited = x86.flushed;
}

// Up to where the next instruction's first byte can be read, or an interrupt comes instead: with the queue empty, one that
// arrives meanwhile is still in time
static inline void x86Ready_(void) {
	while (!x86.due && !x86.queued && !x86.halted) {
		x86Tick_(X86_NOT_READ);
		x86.waited += x86.waited < 4;
		if (!x86.barred) {
			x86.due = x86NmiSeen_() ? X86_NMI : x86IrqSeen_(x86.flags) && !x86.held ? X86_INTR : X86_NOTHING;
		}
	}
}

static void x86Interrupt_(uint8_t vector) {
	uint32_t const at = vector * 4u;   // (read before the pushes, which may land on it)
	if (X86_WIDE_) {
		x86Suspend_();
		x86Work_(2);
	} else {
		x86Work_(2);   // (the 8088 as measured starts these reads sooner, and goes on fetching)
	}
	uint16_t const ip = (uint16_t) x86ReadAt_(at);
	x86Work_(1);
	uint16_t const cs = (uint16_t) x86ReadAt_(at + 2);
	x86Suspend_();
	x86Work_(1);
	x86Push_(x86.flags);
	x86.flags &= ~(uint32_t) (X86_IF | X86_TF);
	x86Work_(5);
	x86Push_(x86.s[X86_CS]);
	x86Work_(4);
	uint32_t const back = x86.ip;
	x86Segment_(X86_CS, cs);
	x86.ip = ip;
	x86Flush_();
	x86Work_(2);
	x86Push_(back);
}

// The one that is due. An INTR is acknowledged twice, the second time for its vector
static void x86Due_(void) {
	unsigned const due = x86.due, whole = due == X86_INTR ? 2 : 4, lead = whole > x86.waited ? whole - x86.waited : 0;
	uint8_t vector = due == X86_TRAP ? 1 : 2;
	x86.halted = 0;
	x86.waited = 0;
	x86Work_(lead);
	if (due == X86_INTR) {
		// (An 8086 does the two one by one, an 8088 as a word's halves)
		x86Cycle_(X86_ACK, !X86_WIDE_);
		x86.suspended = 1;
		if (X86_WIDE_) {
			x86Work_(2);
			x86Cycle_(X86_ACK, false);
		}
		vector = (uint8_t) X86_ACKNOWLEDGE();
		x86Work_(X86_WIDE_ ? 1 : 4);
	} else {
		x86.nmi = due == X86_NMI ? 0 : x86.nmi;
	}
	bool const trap = due != X86_TRAP && x86.trapped;
	x86Interrupt_(vector);
	x86End_(trap, x86.flags);
	x86.tracing = 0;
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
	// Clocks: a bit of the accumulator at a time, one more for each that is set; more to turn signs round
	bool const less = isSigned && a >> (bits - 1), other = isSigned && b >> (bits - 1) & 1;
	uint32_t const size = less ? (0u - a) & mask : a, by = other ? (0u - b) & mask : b & mask;
	bool const turn = less != (other != turned);
	x86Work_((word ? 116u : 68u) + (isSigned ? 10 : 0) + (unsigned) __builtin_popcount(size) + (less ? 2 : 0) - other +
		(turn ? 12u - (by >> (bits - 1)) : 0) - (rest != 0));
}

// The chip's division, a bit at a time, since its flags are those of the last compare it kept: a bit shifted out of the trial
// remainder means the divisor fits, and then the compare's flags aren't stored. adjusting: for AAM, which gets there sooner. False for a quotient that doesn't fit.
static bool x86Divide_(uint32_t dividend, uint32_t divisor, bool isSigned, bool turned, bool word, bool adjusting,
	uint32_t* quotient, uint32_t* remainder) {
	unsigned const bits = word ? 16 : 8;
	uint32_t const mask = word ? 0xffff : 0xff;
	bool negative = false, opposite = turned;
	unsigned signs = 0;   // the clocks they cost
	if (isSigned) {
		if (dividend >> (2 * bits - 1) & 1) {
			dividend = (0u - dividend) & (word ? 0xffffffff : 0xffff);
			negative = true;
			signs = 4;
			opposite = !opposite;
		}
		if (divisor >> (bits - 1) & 1) {
			divisor = (0u - divisor) & mask;
			signs--;
			opposite = !opposite;
		}
	}
	uint32_t left = dividend >> bits, compared = left, q = 0, sure = 0;
	if (left >= divisor) {
		x86Sub_(compared, divisor, 0, word);
		x86Work_(isSigned ? 22u + signs : adjusting ? 9 : 12);
		return false;
	}
	for (unsigned bit = bits; bit--;) {
		left = left << 1 | (dividend >> bit & 1);
		compared = left <= mask ? left : compared;
		q <<= 1;
		if (left >= divisor) {
			sure += left > mask;
			left -= divisor;
			q |= 1;
		}
	}
	// Clocks: one more for each bit of the quotient that is set, but not where a bit shifted out made the compare needless
	x86Work_((word ? 142u : adjusting ? 74u : 78u) - sure + (unsigned) __builtin_popcount(q) + 2 * (q & 1));
	x86Sub_(compared, divisor, 0, word);
	x86Flags_(X86_CF, q >> (bits - 1) & 1 ? 0 : X86_CF);
	if (isSigned) {
		if (q >> (bits - 1)) {
			x86Work_(15 + signs);
			return false;
		}
		x86Work_(21 + signs);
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
	x86Work_(adjust ? 7 : 8);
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
		static const uint8_t clocks[8] = { 5, 6, 6, 5, 3, 3, 3, 3 };
		uint32_t at = 0;
		x86Work_(m >> 6 || o.rm != 6 ? clocks[o.rm] : 1);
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
				x86Work_(1);
			}
			break;
		default: at = X86_R16(X86_BX); break;
		}
		if (m >> 6 == 1) {
			at += (uint32_t) (int8_t) x86Fetch8_();
			x86Work_(3);
		} else if (m >> 6 == 2) {
			at += x86Fetch16_();
			x86Work_(2);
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

static inline void x86Jump_(uint32_t by) { x86Go_(x86.ip + by, 3); }

// --- String instructions: one, or as many as CX says. An interrupt due stops a repeat between two: it goes on from the byte
// before the opcode, so of several prefixes only the last is still there, as on the chip.
static void x86String_(uint8_t op, uint8_t repeat, int over) {
	bool const word = op & 1;
	unsigned const from = over >= 0 ? (unsigned) over : X86_DS;
	uint32_t const by = (x86.flags & X86_DF ? 0u - 1 : 1u) << word;
	bool const compares = (op & 0xf6) == 0xa6;
	// Clocks: up to the first bus cycle, and after the last: once, and between two of a repeat
	unsigned const before = (op & 0xfe) == 0xae ? 4 : compares ? 3 : 2;
	unsigned const after = compares ? 4 : 3, between = op < 0xa6 || (op & 0xfe) == 0xaa ? 3 : 5;
	bool const none = repeat && !X86_R16(X86_CX);
	if (repeat) {
		x86Work_(none ? 6 : 7);
	}
	while (!repeat || X86_R16(X86_CX)) {
		x86Work_(before);
		uint16_t const si = X86_R16(X86_SI), di = X86_R16(X86_DI);
		if (repeat) {
			X86_R16(X86_CX)--;
		}
		bool source = false, target = true;
		switch (op & 0xfe) {
		case 0xa4: {
			uint32_t const a = x86Read_(from, si, word);
			x86Work_(1);
			x86Write_(X86_ES, di, word, a);
			source = true;
			break;
		}
		case 0xa6: {
			uint32_t const a = x86Read_(from, si, word);
			x86Work_(2);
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
			x86Work_(after + (repeat != 0));
			return;
		}
		x86Work_(between);
		if (x86NmiSeen_() || x86.tracing || x86IrqSeen_(x86.flags)) {
			x86Work_(1);
			x86Suspend_();
			x86Work_(3);
			x86.ip = (x86.ip - 2) & 0xffff;
			x86Flush_();
			return;
		}
	}
	if (repeat && !none) {
		x86Work_(1);
	}
}

// --- The groups

static void x86Group3_(bool word, uint8_t repeat, int over) {
	struct X86Operand const o = x86ModRm_(over);
	uint32_t const a = x86Get_(&o, word);
	switch (o.reg) {
	case 0: case 1:
		x86Work_(o.memory ? 2 : 1);
		x86Logic_(a & x86Fetch_(word), word);
		x86Work_((o.memory ? 1 : 0) + !word);
		break;
	case 2: x86Work_(o.memory ? 4 : 1); x86Put_(&o, word, ~a); break;
	case 3: x86Work_(o.memory ? 4 : 1); x86Put_(&o, word, x86Sub_(0, a, 0, word)); break;
	case 4: case 5:
		x86Work_(o.memory);
		x86Multiply_(a, o.reg == 5, repeat, word);
		break;
	default: {
		uint32_t q, r;
		x86Work_(o.memory);
		uint32_t const dividend = word ? (uint32_t) X86_R16(X86_DX) << 16 | X86_R16(X86_AX) : X86_R16(X86_AX);
		if (!x86Divide_(dividend, a, o.reg == 7, repeat && o.reg == 7, word, false, &q, &r)) {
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
static void x86Pointer_(const struct X86Operand* o, bool word, uint32_t* offset, uint32_t* segment, unsigned clocks, bool jump) {
	*offset = o->memory ? x86GetWhole_(o, word, 0) : x86.bus;
	x86Work_(o->memory ? clocks : 2);
	if (jump) {
		x86Suspend_();
	}
	*segment = word ? x86Read_(o->segment, x86.address + 2, true) : x86ReadHalf_(o->segment, x86.address + 2);
}

static void x86Group5_(bool word, int over) {
	struct X86Operand const o = x86ModRm_(over);
	uint32_t const back = x86.ip;
	uint32_t to;
	switch (o.reg) {
	case 0: case 1: {
		uint32_t const a = x86Get_(&o, word);
		x86Work_(o.memory ? 4 : 1);
		x86Put_(&o, word, x86Step_(a, o.reg, word));
		break;
	}
	case 2:
		to = x86GetWhole_(&o, word, 0);
		x86Work_(o.memory ? 2 : 1);
		x86Go_(to, 3);
		x86Work_(2);
		x86PushPart_(word, back);
		break;
	case 4: to = x86GetWhole_(&o, word, 0); x86Work_(o.memory ? 2 : 1); x86Go_(to, 0); break;
	case 3: case 5: {
		uint32_t ip, cs;
		x86Pointer_(&o, word, &ip, &cs, 3, o.reg == 5);
		if (o.reg == 3) {
			x86Work_(1);
			x86Suspend_();
			x86Work_(2);
			x86PushPart_(word, x86.s[X86_CS]);
			x86Work_(4);
		}		x86Segment_(X86_CS, (uint16_t) cs);
		x86.ip = ip;
		x86Flush_();
		if (o.reg == 3) {
			x86Work_(2);
			x86PushPart_(word, back);
		}
		break;
	}
	default:   // PUSH; of SP, what it is after
		to = x86GetWhole_(&o, word, 0) - (word && !o.memory && o.rm == X86_SP ? 2 : 0);
		x86Work_(o.memory ? 5 : 4);
		x86PushPart_(word, to);
		break;
	}
}

static void x86CallFar_(uint32_t cs, uint32_t ip) {
	uint32_t const back = x86.ip;
	x86Work_(1);
	x86Suspend_();
	x86Work_(2);
	x86Push_(x86.s[X86_CS]);
	x86Work_(4);
	x86Segment_(X86_CS, (uint16_t) cs);
	x86.ip = ip;
	x86Flush_();
	x86Work_(2);
	x86Push_(back);
}

// --- One instruction

static __attribute__((unused)) void x86Instruction(void) {
	x86Ready_();
	if (x86.due) {
		x86Due_();
		return;
	}
	if (x86.halted) {
		x86Work_(1);
		if (!x86.halting) {
			x86End_(x86.tracing, x86.flags);
			x86.suspended = !x86.due;
		}
		return;
	}
	bool const trap = x86.tracing;
	uint32_t const before = x86.flags;
	int over = -1;
	uint8_t repeat = 0, op;
	for (;;) {
		op = x86Take_(X86_FIRST);
		if ((op & 0xe7) == 0x26) {
			over = op >> 3 & 3;
			x86Work_(1);
		} else if (op == 0xf2 || op == 0xf3) {
			repeat = op;
			x86Work_(1);
		} else if (op != 0xf0 && op != 0xf1) {   // LOCK
			break;
		} else {
			x86Work_(1);
		}
	}
	bool const word = op & 1;
	switch (op) {
	case 0x00: case 0x01: case 0x08: case 0x09: case 0x10: case 0x11: case 0x18: case 0x19:
	case 0x20: case 0x21: case 0x28: case 0x29: case 0x30: case 0x31: case 0x38: case 0x39: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const r = x86Alu_(op >> 3, x86Get_(&o, word), x86Reg_(o.reg, word), word);
		x86Work_(o.memory ? op < 0x38 ? 5 : 3 : 1);
		if (op < 0x38) {
			x86Put_(&o, word, r);
		}
		break;
	}
	case 0x02: case 0x03: case 0x0a: case 0x0b: case 0x12: case 0x13: case 0x1a: case 0x1b:
	case 0x22: case 0x23: case 0x2a: case 0x2b: case 0x32: case 0x33: case 0x3a: case 0x3b: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const r = x86Alu_(op >> 3, x86Reg_(o.reg, word), x86Get_(&o, word), word);
		x86Work_(o.memory ? 3 : 1);
		if (op < 0x38) {
			x86SetReg_(o.reg, word, r);
		}
		break;
	}
	case 0x04: case 0x05: case 0x0c: case 0x0d: case 0x14: case 0x15: case 0x1c: case 0x1d:
	case 0x24: case 0x25: case 0x2c: case 0x2d: case 0x34: case 0x35: case 0x3c: case 0x3d: {
		x86Work_(1);
		uint32_t const r = x86Alu_(op >> 3, x86Reg_(X86_AX, word), x86Fetch_(word), word);
		x86Work_(word ? 0 : 1);
		if (op < 0x38) {
			x86SetReg_(X86_AX, word, r);
		}
		break;
	}
	case 0x06: case 0x0e: case 0x16: case 0x1e: x86Work_(4); x86Push_(x86.s[op >> 3]); break;
	case 0x07: case 0x0f: case 0x17: case 0x1f:
		x86Work_(1);
		x86Segment_(op >> 3, x86Pop_());
		x86.inhibit = 1;
		break;
	case 0x27: x86Work_(3); x86Decimal_(false); break;
	case 0x2f: x86Work_(3); x86Decimal_(true); break;
	case 0x37: x86Ascii_(false); break;
	case 0x3f: x86Ascii_(true); break;
	case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
	case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f:
		X86_R16(op & 7) = (uint16_t) x86Step_(X86_R16(op & 7), op & 8, true);
		x86Work_(1);
		break;
	case 0x50: case 0x51: case 0x52: case 0x53: case 0x55: case 0x56: case 0x57: x86Work_(4); x86Push_(X86_R16(op & 7)); break;
	case 0x54: x86Work_(4); x86Push_(X86_R16(X86_SP) - 2u); break;
	case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e: case 0x5f: {
		x86Work_(1);
		uint16_t const data = x86Pop_();
		X86_R16(op & 7) = data;
		break;
	}
	case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67:   // (the same as 70 to 7F)
	case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: case 0x6d: case 0x6e: case 0x6f:
	case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
	case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f: {
		x86Work_(1);
		uint32_t const by = (uint32_t) (int8_t) x86Fetch8_();
		x86Work_(1);
		if (x86Condition_(op & 15)) {
			x86Work_(1);
			x86Jump_(by);
		}
		break;
	}
	case 0x80: case 0x81: case 0x82: case 0x83: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const a = x86Get_(&o, word);
		x86Work_(o.memory ? 2 : 0);
		uint32_t const b = op == 0x81 ? x86Fetch16_() : (uint32_t) (int8_t) x86Fetch8_() & (word ? 0xffff : 0xff);
		uint32_t const r = x86Alu_(o.reg, a, b, word);
		x86Work_((o.memory ? o.reg == 7 ? 1 : 2 : 0) + (op != 0x81));
		if (o.reg != 7) {
			x86Put_(&o, word, r);
		}
		break;
	}
	case 0x84: case 0x85: {
		struct X86Operand const o = x86ModRm_(over);
		x86Logic_(x86Get_(&o, word) & x86Reg_(o.reg, word), word);
		x86Work_(o.memory ? 3 : 1);
		break;
	}
	case 0x86: case 0x87: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const a = x86Get_(&o, word);
		x86Work_(o.memory ? 6 : 2);
		x86Put_(&o, word, x86Reg_(o.reg, word));
		x86SetReg_(o.reg, word, a);
		break;
	}
	case 0x88: case 0x89: {
		struct X86Operand const o = x86ModRm_(over);
		x86Work_(o.memory ? 4 : 0);
		x86Put_(&o, word, x86Reg_(o.reg, word));
		break;
	}
	case 0x8a: case 0x8b: {
		struct X86Operand const o = x86ModRm_(over);
		x86SetReg_(o.reg, word, x86Get_(&o, word));
		x86Work_(o.memory ? 2 : 0);
		break;
	}
	case 0x8c: {
		struct X86Operand const o = x86ModRm_(over);
		x86Work_(o.memory ? 3 : 0);
		x86Put_(&o, true, x86.s[o.reg & 3]);
		break;
	}
	case 0x8d: {
		struct X86Operand const o = x86ModRm_(over);
		X86_R16(o.reg) = (uint16_t) x86.address;
		x86Work_(o.memory ? 2 : 0);
		break;
	}
	case 0x8e: {
		struct X86Operand const o = x86ModRm_(over);
		x86Segment_(o.reg & 3, (uint16_t) x86Get_(&o, true));
		x86Work_(o.memory ? 2 : 0);
		x86.inhibit = 1;
		break;
	}
	case 0x8f: {
		struct X86Operand const o = x86ModRm_(over);
		x86Work_(o.memory ? 3 : 1);
		uint16_t const data = x86Pop_();
		x86Work_(o.memory ? 3 : 1);
		x86Put_(&o, true, data);
		break;
	}
	case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
		uint16_t const a = X86_R16(op & 7);
		x86Work_(2);
		X86_R16(op & 7) = X86_R16(X86_AX);
		X86_R16(X86_AX) = a;
		break;
	}
	case 0x98: x86Work_(1); X86_R16(X86_AX) = (uint16_t) (int8_t) X86_R8(0); break;
	case 0x99: x86Work_(X86_R16(X86_AX) & 0x8000 ? 5 : 4); X86_R16(X86_DX) = X86_R16(X86_AX) & 0x8000 ? 0xffff : 0; break;
	case 0x9a: {
		x86Work_(1);
		uint16_t const ip = x86Fetch16_(), cs = x86Fetch16_();
		x86CallFar_(cs, ip);
		break;
	}
	case 0x9b:   // WAIT, for TEST, looked at every 5 clocks; an interrupt comes in between, and then it waits again
		while (x86.tested) {
			x86Work_(5);
			if (x86NmiSeen_() || x86IrqSeen_(x86.flags) || x86.tracing) {
				x86Go_(x86.ip - 1, 3);
				break;
			}
		}
		if (!x86.flushed) {
			x86Work_(3);
		}
		break;
	case 0x9c: x86Work_(4); x86Push_(x86.flags); break;
	case 0x9d: x86Work_(1); x86.flags = (x86Pop_() & X86_FLAGS_KEPT) | X86_FLAGS_ONES; break;
	case 0x9e: x86Work_(3); x86Flags_(0xff, (X86_R8(4) & 0xd5) | 2); break;
	case 0x9f: x86Work_(1); X86_R8(4) = (uint8_t) x86.flags; break;
	case 0xa0: case 0xa1: {
		x86Work_(1);
		uint32_t const at = x86Fetch16_();
		x86SetReg_(X86_AX, word, x86Read_(over >= 0 ? (unsigned) over : X86_DS, at, word));
		break;
	}
	case 0xa2: case 0xa3: {
		x86Work_(1);
		uint32_t const at = x86Fetch16_();
		x86Work_(1);
		x86Write_(over >= 0 ? (unsigned) over : X86_DS, at, word, X86_R16(X86_AX));
		break;
	}
	case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf:
		x86String_(op, repeat, over);
		break;
	case 0xa8: case 0xa9:
		x86Work_(1);
		x86Logic_(x86Reg_(X86_AX, word) & x86Fetch_(word), word);
		x86Work_(word ? 0 : 1);
		break;
	case 0xb0: case 0xb1: case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb6: case 0xb7: x86Work_(1); X86_R8(op & 7) = x86Fetch8_(); x86Work_(1); break;
	case 0xb8: case 0xb9: case 0xba: case 0xbb: case 0xbc: case 0xbd: case 0xbe: case 0xbf: x86Work_(1); X86_R16(op & 7) = x86Fetch16_(); break;
	case 0xc0: case 0xc1: case 0xc2: case 0xc3: {   // (C0, C1, C8 and C9 are C2, C3, CA and CB)
		x86Work_(1);
		uint32_t const more = word ? 0 : x86Fetch16_();
		x86Work_(word ? 0 : 1);
		uint32_t const ip = x86Pop_();
		x86Go_(ip, word ? 0 : 1);
		X86_R16(X86_SP) = (uint16_t) (X86_R16(X86_SP) + more);
		x86Work_(word ? 1 : 2);
		break;
	}
	case 0xc8: case 0xc9: case 0xca: case 0xcb: {
		x86Work_(1);
		uint32_t const more = word ? 0 : x86Fetch16_();
		x86Work_(word ? 2 : 1);
		uint32_t const ip = x86Pop_();
		x86Suspend_();
		x86Work_(2);
		uint16_t const cs = x86Pop_();
		x86Segment_(X86_CS, cs);
		x86.ip = ip;
		x86Flush_();
		X86_R16(X86_SP) = (uint16_t) (X86_R16(X86_SP) + more);
		x86Work_(word ? 1 : 2);
		break;
	}
	case 0xc4: case 0xc5: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t offset, segment;
		x86Pointer_(&o, true, &offset, &segment, 4, false);
		x86Segment_(word ? X86_DS : X86_ES, (uint16_t) segment);
		X86_R16(o.reg) = (uint16_t) offset;
		break;
	}
	case 0xc6: case 0xc7: {
		struct X86Operand const o = x86ModRm_(over);
		x86Work_(o.memory ? 2 : 0);
		uint32_t const data = x86Fetch_(word);
		x86Work_(o.memory ? word ? 1 : 2 : word ? 0 : 1);
		x86Put_(&o, word, data);
		break;
	}
	case 0xcc: x86Work_(5); x86Interrupt_(3); break;
	case 0xcd: {
		x86Work_(1);
		uint8_t const vector = x86Fetch8_();
		x86Work_(X86_WIDE_ ? 2 : 1);
		x86Interrupt_(vector);
		break;
	}
	case 0xce:
		x86Work_(3);
		if (x86.flags & X86_OF) {
			x86Work_(3);
			x86Interrupt_(4);
		}
		break;
	case 0xcf:
	{
		x86Work_(3);
		uint32_t const ip = x86Pop_();
		x86Suspend_();
		x86Work_(2);
		uint16_t const cs = x86Pop_();
		x86Segment_(X86_CS, cs);
		x86.ip = ip;
		x86Flush_();
		x86Work_(1);
		x86.flags = (x86Pop_() & X86_FLAGS_KEPT) | X86_FLAGS_ONES;
		x86Work_(1);
	}
		break;
	case 0xd0: case 0xd1: case 0xd2: case 0xd3: {
		struct X86Operand const o = x86ModRm_(over);
		uint32_t const a = x86Get_(&o, word);
		x86Work_(op & 2 ? (o.memory ? 9 : 6) + 4u * X86_R8(1) : o.memory ? 4 : 0);
		x86Put_(&o, word, x86Shift_(o.reg, a, op & 2 ? X86_R8(1) : 1, word));
		break;
	}
	case 0xd4: {
		uint32_t q, r;
		x86Work_(1);
		uint32_t const by = x86Fetch8_();
		if (x86Divide_(X86_R8(0), by, false, false, false, true, &q, &r)) {
			X86_R16(X86_AX) = (uint16_t) (q << 8 | r);
			x86Logic_(r, false);
		} else {
			x86Interrupt_(0);
		}
		break;
	}
	case 0xd5: {
		x86Work_(1);
		uint32_t const by = x86Fetch8_(), tens = X86_R8(4) * by & 0xff;
		x86Work_(56u + (unsigned) __builtin_popcount(by));
		X86_R16(X86_AX) = (uint16_t) x86Add_(X86_R8(0), tens, 0, false);
		break;
	}
	case 0xd6: x86Work_(x86.flags & X86_CF ? 3 : 2); X86_R8(0) = x86.flags & X86_CF ? 0xff : 0; break;   // SALC
	case 0xd7:
		x86Work_(4);
		X86_R8(0) = (uint8_t) x86Read_(over >= 0 ? (unsigned) over : X86_DS, X86_R16(X86_BX) + (uint32_t) X86_R8(0), false);
		break;
	case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf: {
		struct X86Operand const o = x86ModRm_(over);   // ESC: the operand is read for an 8087 to see
		x86Get_(&o, true);
		x86Work_(o.memory ? 2 : 0);
		break;
	}
	case 0xe0: case 0xe1: case 0xe2: case 0xe3: {
		x86Work_(3);
		uint32_t const by = (uint32_t) (int8_t) x86Fetch8_();
		x86Work_(op != 0xe2);
		if (op != 0xe3) {
			X86_R16(X86_CX)--;
		}
		bool const zero = x86.flags & X86_ZF, some = X86_R16(X86_CX);
		if (op == 0xe3 ? !some : some && (op == 0xe2 || zero == (op == 0xe1))) {
			x86Work_(1);
			x86Jump_(by);
		}
		break;
	}
	case 0xe4: { x86Work_(1); uint16_t const port = x86Fetch8_(); x86Work_(1); X86_R8(0) = (uint8_t) x86In_(port, false); break; }
	case 0xe5: { x86Work_(1); uint16_t const port = x86Fetch8_(); x86Work_(1); X86_R16(X86_AX) = (uint16_t) x86In_(port, true); break; }
	case 0xe6: { x86Work_(1); uint16_t const port = x86Fetch8_(); x86Work_(2); x86Out_(port, false, X86_R8(0)); break; }
	case 0xe7: { x86Work_(1); uint16_t const port = x86Fetch8_(); x86Work_(2); x86Out_(port, true, X86_R16(X86_AX)); break; }
	case 0xe8: {
		x86Work_(1);
		uint32_t const by = x86Fetch16_(), back = x86.ip;
		x86Go_(back + by, 3);
		x86Work_(2);
		x86Push_(back);
		break;
	}
	case 0xe9: { x86Work_(1); uint32_t const by = x86Fetch16_(); x86Jump_(by); break; }
	case 0xea: {
		x86Work_(1);
		uint16_t const ip = x86Fetch16_(), cs = x86Fetch16_();
		x86Suspend_();
		x86Work_(1);
		x86Segment_(X86_CS, cs);
		x86.ip = ip;
		x86Flush_();
		break;
	}
	case 0xeb: { x86Work_(1); uint32_t const by = (uint32_t) (int8_t) x86Fetch8_(); x86Work_(1); x86Jump_(by); break; }
	case 0xec: x86Work_(1); X86_R8(0) = (uint8_t) x86In_(X86_R16(X86_DX), false); break;
	case 0xed: x86Work_(1); X86_R16(X86_AX) = (uint16_t) x86In_(X86_R16(X86_DX), true); break;
	case 0xee: x86Work_(2); x86Out_(X86_R16(X86_DX), false, X86_R8(0)); break;
	case 0xef: x86Work_(2); x86Out_(X86_R16(X86_DX), true, X86_R16(X86_AX)); break;
	case 0xf4:
		x86.halting = 1;
		x86Work_(1);
		x86.halted = x86.suspended = 1;
		break;
	case 0xf5: x86Work_(1); x86.flags ^= X86_CF; break;
	case 0xf6: case 0xf7: x86Group3_(word, repeat, over); break;
	case 0xf8: case 0xf9: x86Work_(1); x86Flags_(X86_CF, op & 1); break;
	case 0xfa: x86Work_(1); x86.flags &= ~(uint32_t) X86_IF; break;
	case 0xfb:
		x86Work_(1);
		// (An interrupt waits for the instruction after it, if they were off)
		x86.inhibit = x86.flags & X86_IF ? 0 : 2;
		x86.flags |= X86_IF;
		break;
	case 0xfc: case 0xfd: x86Work_(1); x86Flags_(X86_DF, op & 1 ? X86_DF : 0); break;
	case 0xfe: case 0xff: x86Group5_(word, over); break;
	default: break;   // (the prefixes: not here)
	}
	// Flags from the stack: POPF's come in the last clock, too late for an interrupt right after it and for the next instruction
	// to begin with TF
	x86End_(trap, op == 0x9d ? before : x86.flags);
	x86.tracing = ((op == 0x9d ? before : x86.flags) & X86_TF) != 0;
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
	x86.inhibit = x86.inhibit <= 2 ? x86.inhibit : 0;
	x86.trapped = x86.trapped != 0;
	x86.tracing = x86.tracing != 0;
	x86.irq = x86.irq != 0;
	x86.nmi = x86.nmi != 0;
	x86.test = x86.test != 0;
	x86.tested = x86.tested != 0;
	x86.due = x86.due <= X86_INTR ? x86.due : X86_NOTHING;
	x86.flushed = x86.flushed != 0;
	x86.waited = x86.waited <= 4 ? x86.waited : 0;
	x86.halting = x86.halting && x86.halted;
	x86.barred = x86.barred != 0;
	x86.held = x86.held != 0;
	x86.queued = x86.queued <= x86QueueSize_() ? x86.queued : 0;
	x86.arriving = x86.queued + x86.arriving <= x86QueueSize_() ? x86.arriving : 0;
	x86.t = x86.t <= 4 ? x86.t : 0;
	x86.cycle = x86.cycle <= X86_HALT ? x86.cycle : X86_IDLE;
	x86.next = x86.next <= X86_HALT ? x86.next : X86_IDLE;
	x86.asked = X86_IDLE;   // (none is asked for between two instructions)
	x86.again = 0;
	x86.rested = x86.rested != 0;
	x86.suspended = x86.halted;
}

#undef X86_R16
#undef X86_R8
