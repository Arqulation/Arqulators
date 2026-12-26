/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Intel's 80286, and the later ones to come, for the machine that includes this after x86.h. Before it, the includer defines:
//   x86                                      its struct X86 (an lvalue)
//   X86P_READ8(address), X86P_READ16(address), X86P_WRITE8(address, data), X86P_WRITE16   memory; a word may be at an odd address
//   X86P_IN8(port), X86P_IN16(port), X86P_OUT8(port, data), X86P_OUT16(port, data)
//   X86P_SPEND(clocks)                       clocks pass; it may change x86.irq
//   X86P_DOZE()                              halted: clocks pass, up to what may end that
//   X86P_MORE                                whether another instruction is to be run
//   X86P_ACKNOWLEDGE()                       the interrupt controller's vector for the INTR taken
// and gets x86pPower, x86pRun (instructions, and the interrupts between them, while X86P_MORE), x86pNmi and x86pLoaded, to call after
// a save state is put back. The INTR line is x86.irq.
//
// Written from Intel's 80286 Programmer's Reference Manual (210498-005), whose clocks these are; what it leaves undefined follows
// what SingleStepTests' 80286 set measured. A fault leaves an instruction by longjmp, with nothing of it done: what can fault comes
// before what changes a register.

#include <setjmp.h>

typedef uint16_t x86pu16 __attribute__((may_alias));
#define X86P_R16(n) (*(x86pu16*) &x86.r[n])
#define X86P_R8(n) (((uint8_t*) &x86.r[(n) & 3])[(n) >> 2 & 1])

enum { X86P_LENGTH = 10 };           // the longest instruction, prefixes and all
enum { X86P_DE, X86P_DB, X86P_NMI_VECTOR, X86P_BP, X86P_OF, X86P_BR, X86P_UD, X86P_NM, X86P_DF, X86P_MP, X86P_TS, X86P_NP, X86P_SS, X86P_GP };

static jmp_buf x86pOut_;
static uint32_t x86pFirst_;          // where the instruction being run starts
static struct { uint8_t vector; bool coded; uint16_t code; } x86pFault_;

static inline bool x86pProtected_(void) { return x86.cr0 & X86_PE; }

static __attribute__((noreturn, cold)) void x86pRaise_(unsigned vector, bool coded, uint32_t code) {
	x86pFault_.vector = (uint8_t) vector;
	x86pFault_.coded = coded;
	x86pFault_.code = (uint16_t) code;
	longjmp(x86pOut_, 1);
}
static __attribute__((noreturn, cold)) void x86pUndefined_(void) { x86pRaise_(X86P_UD, false, 0); }

static inline void x86pSpend_(unsigned x86pClocks_) { X86P_SPEND(x86pClocks_); }   // (a name the machine won't have)

// --- Memory. n is an operand's bytes throughout: 1 or 2

static inline uint32_t x86pMask_(unsigned n) { return 0xffffffffu >> (32 - 8 * n); }

static inline bool x86pInside_(uint32_t limit, unsigned rights, uint32_t offset, unsigned n) {
	uint32_t const last = offset + n - 1;
	return rights & X86_DOWN ? offset > limit && last <= 0xffff : last <= limit;
}
static inline void x86pCheck_(unsigned segment, uint32_t offset, unsigned n, unsigned rights) {
	if (__builtin_expect(!x86pInside_(x86.limit[segment], x86.rights[segment], offset, n) || (x86.rights[segment] & rights) != rights, 0)) {
		x86pRaise_(segment == X86_SS && x86pProtected_() ? X86P_SS : X86P_GP, true, 0);
	}
}

static inline uint32_t x86pLoad_(uint32_t at, unsigned n) {
	if (n == 1) {
		return X86P_READ8(at);
	}
	if (at & 1) {
		x86pSpend_(2);
	}
	return X86P_READ16(at);
}
static inline void x86pStore_(uint32_t at, unsigned n, uint32_t data) {
	if (n == 1) {
		X86P_WRITE8(at, (uint8_t) data);
		return;
	}
	if (at & 1) {
		x86pSpend_(2);
	}
	X86P_WRITE16(at, (uint16_t) data);
}
static inline uint32_t x86pRead_(unsigned segment, uint32_t offset, unsigned n) {
	x86pCheck_(segment, offset, n, X86_READABLE);
	return x86pLoad_((x86.base[segment] + offset) & 0xffffff, n);
}
static inline void x86pWrite_(unsigned segment, uint32_t offset, unsigned n, uint32_t data) {
	x86pCheck_(segment, offset, n, X86_WRITABLE);
	x86pStore_((x86.base[segment] + offset) & 0xffffff, n, data);
}

static inline uint32_t x86pFetch8_(void) {
	if (__builtin_expect(x86.ip > x86.limit[X86_CS] || ((x86.ip - x86pFirst_) & 0xffff) >= X86P_LENGTH, 0)) {
		x86pRaise_(X86P_GP, true, 0);
	}
	uint32_t const data = X86P_READ8((x86.base[X86_CS] + x86.ip) & 0xffffff);
	x86.ip = (x86.ip + 1) & 0xffff;
	return data;
}
static inline uint32_t x86pFetch_(unsigned n) {
	uint32_t const low = x86pFetch8_();
	return n == 1 ? low : low | x86pFetch8_() << 8;
}
static inline uint32_t x86pFetchSigned_(void) { return (uint32_t) (int32_t) (int8_t) x86pFetch8_(); }

// The stack: a push or a pop is done when its memory was there
static inline void x86pPush_(uint32_t data) {
	uint16_t const sp = (uint16_t) (X86P_R16(X86_SP) - 2);
	x86pWrite_(X86_SS, sp, 2, data);
	X86P_R16(X86_SP) = sp;
}
static inline uint32_t x86pTop_(unsigned words) { return x86pRead_(X86_SS, (uint16_t) (X86P_R16(X86_SP) + 2 * words), 2); }
static inline void x86pDrop_(unsigned bytes) { X86P_R16(X86_SP) = (uint16_t) (X86P_R16(X86_SP) + bytes); }

// --- Segments

// A descriptor, as its table has it
struct X86pDescriptor {
	uint32_t at, base, limit;
	uint8_t access;
};
enum { X86P_PRESENT = 0x80, X86P_SEGMENT = 0x10, X86P_EXECUTABLE = 8, X86P_CONFORMING = 4, X86P_ACCESSED = 1 };          // its access byte
enum { X86P_TSS = 1, X86P_LDT, X86P_BUSY_TSS, X86P_CALL_GATE, X86P_TASK_GATE, X86P_INTERRUPT_GATE, X86P_TRAP_GATE };     // a system one's type

static inline unsigned x86pLevel_(uint8_t access) { return access >> 5 & 3; }
static inline bool x86pIsCode_(uint8_t access) { return (access & 0x18) == 0x18; }
static inline bool x86pIsStack_(uint8_t access) { return (access & 0x1a) == 0x12; }               // data that can be written
static inline bool x86pIsReadable_(uint8_t access) { return access & 0x10 && (access & 0x0a) != 8; }
static inline bool x86pIsOpen_(uint8_t access) { return (access & 0x1c) == 0x1c; }                // conforming code: any level may use it

static __attribute__((noreturn, cold)) void x86pRefuse_(unsigned vector, uint32_t selector, unsigned outside) {
	x86pRaise_(vector, true, (selector & 0xfffc) | outside);
}

static struct X86pDescriptor x86pDescriptor_(uint32_t at) {
	uint32_t const limit = x86pLoad_(at & 0xffffff, 2), low = x86pLoad_((at + 2) & 0xffffff, 2), high = x86pLoad_((at + 4) & 0xffffff, 2);
	return (struct X86pDescriptor) { .at = at & 0xffffff, .base = low | (high & 0xff) << 16, .limit = limit, .access = (uint8_t) (high >> 8) };
}
// The selector's descriptor, if there is one: a null selector has none
static bool x86pFind_(uint32_t selector, struct X86pDescriptor* d) {
	bool const local = selector & 4;
	if (!(selector & 0xfffc) || (selector | 7) > (local ? x86.ldtLimit : x86.gdtLimit)) {
		return false;
	}
	*d = x86pDescriptor_((local ? x86.ldt : x86.gdt) + (selector & 0xfff8));
	return true;
}
// The same, or the fault that says there is none
static struct X86pDescriptor x86pNeed_(uint32_t selector, unsigned vector, unsigned outside) {
	struct X86pDescriptor d;
	if (!x86pFind_(selector, &d)) {
		x86pRefuse_(vector, selector, outside);
	}
	return d;
}

static uint8_t x86pRights_(uint8_t access) {
	bool const code = access & X86P_EXECUTABLE;
	return (uint8_t) ((x86pIsReadable_(access) ? X86_READABLE : 0) | (x86pIsStack_(access) ? X86_WRITABLE : 0) | (!code && access & 4 ? X86_DOWN : 0) |
		(code ? X86_CODE : 0) | (code && access & X86P_CONFORMING ? X86_CONFORMING : 0) | x86pLevel_(access) * X86_LEVEL);
}
// A segment register gets its selector and what its descriptor said, once everything has been checked
static void x86pCache_(unsigned segment, uint32_t selector, const struct X86pDescriptor* d) {
	if (!(d->access & X86P_ACCESSED)) {
		X86P_WRITE8((d->at + 5) & 0xffffff, d->access | X86P_ACCESSED);
	}
	x86.s[segment] = (uint16_t) selector;
	x86.base[segment] = d->base;
	x86.limit[segment] = d->limit;
	x86.rights[segment] = x86pRights_(d->access);
}
static void x86pNoSegment_(unsigned segment, uint32_t selector) {
	x86.s[segment] = (uint16_t) selector;
	x86.base[segment] = x86.limit[segment] = 0;
	x86.rights[segment] = 0;
}

// The checks for DS and ES, and for SS at a privilege level; vector is the fault for all but an absent segment
static void x86pDataSegment_(unsigned segment, uint32_t selector, unsigned vector, unsigned outside) {
	if (!(selector & 0xfffc)) {
		x86pNoSegment_(segment, selector);
		return;
	}
	struct X86pDescriptor const d = x86pNeed_(selector, vector, outside);
	unsigned const level = x86pLevel_(d.access);
	if (!x86pIsReadable_(d.access) || (!x86pIsOpen_(d.access) && (level < x86.cpl || level < (selector & 3)))) {
		x86pRefuse_(vector, selector, outside);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, outside);
	}
	x86pCache_(segment, selector, &d);
}
static struct X86pDescriptor x86pStackSegment_(uint32_t selector, unsigned level, unsigned vector, unsigned outside) {
	struct X86pDescriptor const d = x86pNeed_(selector, vector, outside);
	if ((selector & 3) != level || !x86pIsStack_(d.access) || x86pLevel_(d.access) != level) {
		x86pRefuse_(vector, selector, outside);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_SS, selector, outside);
	}
	return d;
}

static void x86pRealSegment_(unsigned segment, uint32_t selector) {
	x86.s[segment] = (uint16_t) selector;
	x86.base[segment] = selector << 4;
	x86.limit[segment] = 0xffff;
	x86.rights[segment] = X86_READABLE | X86_WRITABLE | X86_CODE;
}
// ES, SS or DS is loaded
static void x86pSegment_(unsigned segment, uint32_t selector) {
	if (!x86pProtected_()) {
		x86pRealSegment_(segment, selector);
		return;
	}
	if (segment == X86_SS) {
		struct X86pDescriptor const d = x86pStackSegment_(selector, x86.cpl, X86P_GP, 0);
		x86pCache_(X86_SS, selector, &d);
	} else {
		x86pDataSegment_(segment, selector, X86P_GP, 0);
	}
	x86pSpend_(15);
}

static inline void x86pGo_(uint32_t ip) {
	ip &= 0xffff;
	if (ip > x86.limit[X86_CS]) {
		x86pRaise_(X86P_GP, true, 0);
	}
	x86.ip = ip;
}

// --- Registers and flags

static inline uint32_t x86pReg_(unsigned reg, unsigned n) { return n == 1 ? X86P_R8(reg) : X86P_R16(reg); }
static inline void x86pSetReg_(unsigned reg, unsigned n, uint32_t data) {
	if (n == 1) {
		X86P_R8(reg) = (uint8_t) data;
	} else {
		X86P_R16(reg) = (uint16_t) data;
	}
}

static inline void x86pFlags_(uint32_t mask, uint32_t value) { x86.flags = (x86.flags & ~mask) | value; }
static inline uint32_t x86pSzp_(uint32_t result, unsigned n) {
	result &= x86pMask_(n);
	return (result ? 0 : X86_ZF) | (result >> (8 * n - 8) & X86_SF) | (__builtin_parity(result & 0xff) ? 0 : X86_PF);
}
static inline uint32_t x86pAdd_(uint32_t a, uint32_t b, uint32_t carry, unsigned n) {
	uint64_t const wide = (uint64_t) a + b + carry;
	uint32_t const r = (uint32_t) wide & x86pMask_(n);
	x86pFlags_(X86_ARITHMETIC, x86pSzp_(r, n) | (uint32_t) (wide >> 8 * n & X86_CF) | ((a ^ b ^ r) & X86_AF) |
		(((a ^ r) & (b ^ r)) >> (8 * n - 1) & 1) * X86_OF);
	return r;
}
static inline uint32_t x86pSub_(uint32_t a, uint32_t b, uint32_t borrow, unsigned n) {
	uint64_t const wide = (uint64_t) a - b - borrow;
	uint32_t const r = (uint32_t) wide & x86pMask_(n);
	x86pFlags_(X86_ARITHMETIC, x86pSzp_(r, n) | (uint32_t) (wide >> 8 * n & X86_CF) | ((a ^ b ^ r) & X86_AF) |
		(((a ^ b) & (a ^ r)) >> (8 * n - 1) & 1) * X86_OF);
	return r;
}
static inline uint32_t x86pLogic_(uint32_t r, unsigned n) {
	x86pFlags_(X86_ARITHMETIC, x86pSzp_(r, n));
	return r;
}

// ADD OR ADC SBB AND SUB XOR CMP; CMP's result is not kept
static inline uint32_t x86pAlu_(unsigned op, uint32_t a, uint32_t b, unsigned n) {
	switch (op & 7) {
	case 0: return x86pAdd_(a, b, 0, n);
	case 1: return x86pLogic_(a | b, n);
	case 2: return x86pAdd_(a, b, x86.flags & X86_CF, n);
	case 3: return x86pSub_(a, b, x86.flags & X86_CF, n);
	case 4: return x86pLogic_(a & b, n);
	case 6: return x86pLogic_(a ^ b, n);
	default: return x86pSub_(a, b, 0, n);
	}
}
static inline uint32_t x86pStep_(uint32_t a, bool down, unsigned n) {
	uint32_t const carry = x86.flags & X86_CF;
	uint32_t const r = down ? x86pSub_(a, 1, 0, n) : x86pAdd_(a, 1, 0, n);
	x86pFlags_(X86_CF, carry);
	return r;
}

// ROL ROR RCL RCR SHL SHR SHL SAR, by a count of up to 31
static uint32_t x86pShift_(unsigned op, uint32_t a, unsigned count, unsigned n) {
	unsigned const top = 8 * n - 1;
	uint32_t const mask = x86pMask_(n);
	count &= 31;
	if (!count) {
		return a;
	}
	uint32_t carry = x86.flags & X86_CF, before = a;
	for (unsigned i = 0; i < count; i++) {
		before = a;
		uint32_t const high = a >> top & 1, low = a & 1;
		switch (op & 7) {
		case 0: a = (a << 1 | high) & mask; carry = high; break;
		case 1: a = a >> 1 | low << top; carry = low; break;
		case 2: a = (a << 1 | carry) & mask; carry = high; break;
		case 3: a = a >> 1 | carry << top; carry = low; break;
		case 5: a = a >> 1; carry = low; break;
		case 7: a = a >> 1 | high << top; carry = low; break;
		default: a = (a << 1) & mask; carry = high; break;
		}
	}
	uint32_t const over = ((a ^ before) >> top & 1) * X86_OF;
	if (op & 4) {
		x86pFlags_(X86_ARITHMETIC, x86pSzp_(a, n) | carry | over | (op & 1 ? X86_AF : a & X86_AF));
	} else {
		x86pFlags_(X86_CF | X86_OF, carry | over);
	}
	return a;
}

// --- Privilege

static inline unsigned x86pIopl_(void) { return x86.flags >> 12 & 3; }
static inline void x86pTrusted_(void) {   // what the I/O privilege level guards
	if (x86pProtected_() && x86.cpl > x86pIopl_()) {
		x86pRaise_(X86P_GP, true, 0);
	}
}
static inline void x86pPrivileged_(void) {
	if (x86pProtected_() && x86.cpl) {
		x86pRaise_(X86P_GP, true, 0);
	}
}
static void x86pPopFlags_(uint32_t value) {
	uint32_t mask = X86_ARITHMETIC | X86_TF | X86_DF | X86_IF;
	if (x86pProtected_()) {
		mask = (mask & ~(uint32_t) X86_IF) | X86_NT | (x86.cpl <= x86pIopl_() ? X86_IF : 0) | (x86.cpl ? 0 : X86_IOPL);
		x86.flags = (x86.flags & (X86_IF | X86_IOPL) & ~mask) | (value & mask) | 2;
	} else {
		x86.flags = (value & mask) | 2;
	}
}

// --- Tasks

enum X86pSwitch { X86P_JUMP, X86P_CALL, X86P_RETURN };

// To the task whose state segment this is; that it may be gone to has been checked. The faults of a new task that can't run come in it
static void x86pTask_(uint32_t selector, struct X86pDescriptor d, enum X86pSwitch how, unsigned outside) {
	if (x86.tssLimit < 41 || d.limit < 43) {
		x86pRefuse_(X86P_TS, selector, outside);
	}
	uint16_t const from = x86.tr;
	uint32_t at = x86.tss + 14;
	x86pStore_(at & 0xffffff, 2, x86.ip);
	x86pStore_((at + 2) & 0xffffff, 2, how == X86P_RETURN ? x86.flags & ~(uint32_t) X86_NT : x86.flags);
	for (unsigned n = 0; n < 8; n++) {
		x86pStore_((at + 4 + 2 * n) & 0xffffff, 2, X86P_R16(n));
	}
	for (unsigned n = 0; n < 4; n++) {
		x86pStore_((at + 20 + 2 * n) & 0xffffff, 2, x86.s[n]);
	}
	if (how != X86P_CALL) {
		uint32_t const access = (x86.gdt + (from & 0xfff8) + 5) & 0xffffff;
		X86P_WRITE8(access, X86P_READ8(access) & ~2);
	}
	if (how != X86P_RETURN) {
		X86P_WRITE8((d.at + 5) & 0xffffff, d.access | 2);
	}
	if (how == X86P_CALL) {
		x86pStore_(d.base, 2, from);
	}
	x86.tr = (uint16_t) selector;
	x86.tss = d.base;
	x86.tssLimit = d.limit;
	at = d.base + 14;
	x86.ip = x86pFirst_ = x86pLoad_(at & 0xffffff, 2);
	uint32_t const flags = x86pLoad_((at + 2) & 0xffffff, 2);
	x86.flags = (flags & 0x7fd5 & ~(uint32_t) (how == X86P_JUMP ? X86_NT : 0)) | (how == X86P_CALL ? X86_NT : 0) | 2;
	for (unsigned n = 0; n < 8; n++) {
		X86P_R16(n) = (uint16_t) x86pLoad_((at + 4 + 2 * n) & 0xffffff, 2);
	}
	for (unsigned n = 0; n < 4; n++) {
		x86pNoSegment_(n, x86pLoad_((at + 20 + 2 * n) & 0xffffff, 2));
	}
	x86.ldtr = (uint16_t) x86pLoad_((at + 28) & 0xffffff, 2);
	x86.ldtLimit = 0;
	x86.cr0 |= X86_TS;
	x86.cpl = x86.s[X86_CS] & 3;
	x86.trapped = x86.halted = 0;

	if (x86.ldtr & 0xfffc) {
		struct X86pDescriptor table;
		if (x86.ldtr & 4 || !x86pFind_(x86.ldtr, &table) || (table.access & 0x9f) != (X86P_PRESENT | X86P_LDT)) {
			x86pRefuse_(X86P_TS, x86.ldtr, outside);
		}
		x86.ldt = table.base;
		x86.ldtLimit = table.limit;
	}
	struct X86pDescriptor const stack = x86pStackSegment_(x86.s[X86_SS], x86.cpl, X86P_TS, outside);
	x86pCache_(X86_SS, x86.s[X86_SS], &stack);
	uint16_t const cs = x86.s[X86_CS];
	struct X86pDescriptor const code = x86pNeed_(cs, X86P_TS, outside);
	if (!x86pIsCode_(code.access) || (x86pIsOpen_(code.access) ? x86pLevel_(code.access) > x86.cpl : x86pLevel_(code.access) != x86.cpl)) {
		x86pRefuse_(X86P_TS, cs, outside);
	}
	if (!(code.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, cs, outside);
	}
	x86pCache_(X86_CS, cs, &code);
	x86pDataSegment_(X86_DS, x86.s[X86_DS], X86P_TS, outside);
	x86pDataSegment_(X86_ES, x86.s[X86_ES], X86P_TS, outside);
	if (x86.ip > x86.limit[X86_CS]) {
		x86pRaise_(X86P_GP, true, outside);
	}
}
// The same for what a task gate names
static void x86pTaskGate_(uint32_t selector, enum X86pSwitch how, unsigned outside) {
	struct X86pDescriptor d;
	if (selector & 4 || !x86pFind_(selector, &d) || (d.access & 0x1f) != X86P_TSS) {
		x86pRefuse_(X86P_GP, selector, outside);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, outside);
	}
	x86pTask_(selector, d, how, outside);
}

// --- Between privilege levels

struct X86pStack {
	uint32_t selector, sp;
	struct X86pDescriptor d;
};
// An inner level's stack, from the task's state segment, with room for so many bytes
static struct X86pStack x86pInner_(unsigned level, unsigned bytes, unsigned outside) {
	uint32_t const at = 2 + 4 * level;
	if (at + 3 > x86.tssLimit) {
		x86pRefuse_(X86P_TS, x86.tr, outside);
	}
	struct X86pStack s = { .sp = x86pLoad_((x86.tss + at) & 0xffffff, 2), .selector = x86pLoad_((x86.tss + at + 2) & 0xffffff, 2) };
	s.d = x86pStackSegment_(s.selector, level, X86P_TS, outside);
	for (unsigned n = 2; n <= bytes; n += 2) {
		if (!x86pInside_(s.d.limit, x86pRights_(s.d.access), (uint16_t) (s.sp - n), 2)) {
			x86pRaise_(X86P_SS, true, outside);
		}
	}
	return s;
}
// It becomes the stack, with where the old one was on it
static void x86pEnterInner_(const struct X86pStack* s, unsigned level) {
	uint32_t const ss = x86.s[X86_SS], sp = X86P_R16(X86_SP);
	x86pCache_(X86_SS, s->selector, &s->d);
	X86P_R16(X86_SP) = (uint16_t) s->sp;
	x86.cpl = (uint8_t) level;
	x86pPush_(ss);
	x86pPush_(sp);
}
static void x86pRoom_(unsigned bytes) {
	for (unsigned n = 2; n <= bytes; n += 2) {
		x86pCheck_(X86_SS, (uint16_t) (X86P_R16(X86_SP) - n), 2, X86_WRITABLE);
	}
}

// --- Interrupts and faults

enum X86pCause { X86P_SOFTWARE, X86P_HARDWARE, X86P_CODED };   // INT; an interrupt, a trap or a fault; a fault with an error code

static void x86pGate_(unsigned vector, uint32_t ip, enum X86pCause cause) {
	unsigned const outside = cause != X86P_SOFTWARE;
	uint32_t const entry = vector * 8 + 2, code = x86pFault_.code;
	if (vector * 8 + 7 > x86.idtLimit) {
		x86pRefuse_(X86P_GP, 0, entry | outside);
	}
	struct X86pDescriptor const gate = x86pDescriptor_(x86.idt + vector * 8);
	unsigned const type = gate.access & 0x1f;
	if (type < X86P_TASK_GATE || type > X86P_TRAP_GATE || (cause == X86P_SOFTWARE && x86pLevel_(gate.access) < x86.cpl)) {
		x86pRefuse_(X86P_GP, 0, entry | outside);
	}
	if (!(gate.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, 0, entry | outside);
	}
	uint32_t const selector = gate.base & 0xffff, to = gate.limit;
	if (type == X86P_TASK_GATE) {
		x86.ip = ip;
		x86pTaskGate_(selector, X86P_CALL, outside);
		if (cause == X86P_CODED) {
			x86pPush_(code);
		}
		x86pSpend_(144);
		return;
	}
	struct X86pDescriptor const d = x86pNeed_(selector, X86P_GP, outside);
	unsigned const level = x86pLevel_(d.access);
	if (!x86pIsCode_(d.access) || level > x86.cpl) {
		x86pRefuse_(X86P_GP, selector, outside);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, outside);
	}
	bool const inner = !x86pIsOpen_(d.access) && level < x86.cpl;
	struct X86pStack stack;
	if (inner) {
		stack = x86pInner_(level, cause == X86P_CODED ? 12 : 10, outside);
	} else {
		x86pRoom_(cause == X86P_CODED ? 8 : 6);
	}
	if (to > d.limit) {
		x86pRaise_(X86P_GP, true, outside);
	}
	uint32_t const cs = x86.s[X86_CS];
	if (inner) {
		x86pEnterInner_(&stack, level);
	}
	x86pPush_(x86.flags);
	x86pPush_(cs);
	x86pPush_(ip);
	if (cause == X86P_CODED) {
		x86pPush_(code);
	}
	x86pCache_(X86_CS, (selector & 0xfffc) | x86.cpl, &d);
	x86.ip = to;
	x86pFlags_(X86_TF | X86_NT | (type == X86P_INTERRUPT_GATE ? X86_IF : 0), 0);
	x86pSpend_(inner ? 55 : 17);
}

static void x86pInterrupt_(unsigned vector, uint32_t ip, enum X86pCause cause) {
	x86.trapped = 0;                 // (INT isn't followed by a single step)
	if (x86pProtected_()) {
		x86pGate_(vector, ip, cause);
		return;
	}
	uint32_t const at = x86.idt + vector * 4;
	if (vector * 4 + 3 > x86.idtLimit) {
		x86pRaise_(X86P_GP, true, 0);
	}
	x86pRoom_(6);
	x86pPush_(x86.flags);
	x86pPush_(x86.s[X86_CS]);
	x86pPush_(ip);
	x86pFlags_(X86_IF | X86_TF, 0);
	x86.ip = x86pLoad_(at, 2);
	x86pRealSegment_(X86_CS, x86pLoad_(at + 2, 2));
}

// After a longjmp: the fault, or the double fault from delivering one that makes it so, or a stop
static void x86pDeliver_(void) {
	static uint8_t depth, first;     // (0 again whenever one is delivered)
	bool const grave = first == X86P_DE || (first >= X86P_TS && first <= X86P_GP);
	if (depth && first == X86P_DF) {
		depth = 0;
		x86.shut = x86.halted = 1;
		return;
	}
	if (depth && grave) {
		x86pFault_.vector = X86P_DF;
		x86pFault_.coded = true;
		x86pFault_.code = 0;
	}
	depth = 1;
	first = x86pFault_.vector;
	x86.ip = x86pFirst_;
	x86pSpend_(23);
	x86pInterrupt_(first, x86pFirst_, x86pFault_.coded ? X86P_CODED : X86P_HARDWARE);
	depth = 0;
}

// --- Operands

struct X86pOperand {
	uint8_t reg, rm, segment;
	bool memory;
	uint32_t offset;
};

static inline struct X86pOperand x86pModRm_(int over) {
	uint32_t const byte = x86pFetch8_(), mode = byte >> 6;
	struct X86pOperand o = { .reg = byte >> 3 & 7, .rm = byte & 7, .memory = mode != 3 };
	if (mode == 3) {
		return o;
	}
	uint32_t at = 0;
	unsigned segment = X86_DS;
	switch (byte & 7) {
	case 0: at = X86P_R16(X86_BX) + X86P_R16(X86_SI); break;
	case 1: at = X86P_R16(X86_BX) + X86P_R16(X86_DI); break;
	case 2: at = X86P_R16(X86_BP) + X86P_R16(X86_SI); segment = X86_SS; break;
	case 3: at = X86P_R16(X86_BP) + X86P_R16(X86_DI); segment = X86_SS; break;
	case 4: at = X86P_R16(X86_SI); break;
	case 5: at = X86P_R16(X86_DI); break;
	case 6: at = mode ? X86P_R16(X86_BP) : x86pFetch_(2); segment = mode ? X86_SS : X86_DS; break;
	default: at = X86P_R16(X86_BX); break;
	}
	if (mode) {
		at += mode == 1 ? x86pFetchSigned_() : x86pFetch_(2);
		if ((byte & 7) < 4) {
			x86pSpend_(1);               // (three numbers to add)
		}
	}
	o.offset = at & 0xffff;
	o.segment = over >= 0 ? (uint8_t) over : (uint8_t) segment;
	return o;
}
static inline uint32_t x86pGet_(const struct X86pOperand* o, unsigned n) { return o->memory ? x86pRead_(o->segment, o->offset, n) : x86pReg_(o->rm, n); }
static inline void x86pPut_(const struct X86pOperand* o, unsigned n, uint32_t data) {
	if (o->memory) {
		x86pWrite_(o->segment, o->offset, n, data);
	} else {
		x86pSetReg_(o->rm, n, data);
	}
}
// The same for what will be written back: that is found out before the flags change
static inline uint32_t x86pModify_(const struct X86pOperand* o, unsigned n) {
	if (o->memory) {
		x86pCheck_(o->segment, o->offset, n, X86_READABLE | X86_WRITABLE);
	}
	return x86pGet_(o, n);
}
static inline void x86pTime_(const struct X86pOperand* o, unsigned reg, unsigned memory) { x86pSpend_(o->memory ? memory : reg); }

static inline bool x86pCondition_(unsigned c) {
	uint32_t const f = x86.flags;
	bool yes;
	switch (c >> 1 & 7) {
	case 0: yes = f & X86_OF; break;
	case 1: yes = f & X86_CF; break;
	case 2: yes = f & X86_ZF; break;
	case 3: yes = f & (X86_CF | X86_ZF); break;
	case 4: yes = f & X86_SF; break;
	case 5: yes = f & X86_PF; break;
	case 6: yes = !(f & X86_SF) != !(f & X86_OF); break;
	default: yes = f & X86_ZF || !(f & X86_SF) != !(f & X86_OF); break;
	}
	return yes != (c & 1);
}

// --- The longer instructions

static void x86pMultiply_(uint32_t b, bool isSigned, unsigned n) {
	uint32_t const a = X86P_R16(X86_AX) & x86pMask_(n);
	uint32_t const product = !isSigned ? a * b : n == 1 ? (uint32_t) ((int32_t) (int8_t) a * (int8_t) b) : (uint32_t) ((int32_t) (int16_t) a * (int16_t) b);
	uint32_t const low = product & x86pMask_(n), high = product >> 8 * n & x86pMask_(n);
	X86P_R16(X86_AX) = (uint16_t) product;
	if (n == 2) {
		X86P_R16(X86_DX) = (uint16_t) high;
	}
	bool const fits = high == (isSigned && low >> (8 * n - 1) ? x86pMask_(n) : 0);
	x86pFlags_(X86_ARITHMETIC, x86pSzp_(high, n) | X86_AF | (fits ? 0 : X86_CF | X86_OF));
}
static uint32_t x86pMultiplyShort_(uint32_t a, uint32_t b) {
	int32_t const product = (int32_t) (int16_t) a * (int16_t) b;
	x86pFlags_(X86_ARITHMETIC, x86pSzp_((uint32_t) product >> 16, 2) | X86_AF | (product == (int16_t) product ? 0 : X86_CF | X86_OF));
	return (uint32_t) product & 0xffff;
}

static void x86pDivide_(uint32_t b, bool isSigned, unsigned n) {
	unsigned const bits = 8 * n;
	uint32_t const mask = x86pMask_(n), a = n == 1 ? X86P_R16(X86_AX) : (uint32_t) X86P_R16(X86_DX) << 16 | X86P_R16(X86_AX);
	uint32_t quotient, rest;
	if (!isSigned) {
		if (a >> bits >= b) {
			// (The flags are its last trial's, with one bit still to come)
			uint32_t left = a >> bits;
			for (unsigned bit = bits; --bit;) {
				left = (left >= b ? left - b : left) << 1 | (a >> bit & 1);
				left &= mask << 1 | 1;
			}
			x86pSub_(left & mask, b, 0, n);
			x86pRaise_(X86P_DE, false, 0);
		}
		quotient = a / b;
		rest = a % b;
		bool const carry = !(quotient & 1) || rest + b > mask;
		x86pFlags_(X86_ARITHMETIC, x86pSzp_(rest, n) | X86_AF | (carry ? X86_CF | X86_OF : 0));
	} else {
		int64_t const over = n == 1 ? (int16_t) a : (int32_t) a, by = n == 1 ? (int8_t) b : (int16_t) b, limit = (int64_t) 1 << (bits - 1);
		int64_t q = by ? over / by : limit * 4, r = by ? over % by : 0;
		bool ok = by && q >= -limit && q < limit;
		if (!ok && by && (over < 0) != (by < 0)) {
			// Its first step loses a bit, so some quotients that are too large come out as the least there is
			int64_t const d = by < 0 ? -by : by, left = (over < 0 ? -over : over) - (limit * limit + limit * d);
			if (left >= (over < 0) && left < d) {
				ok = true;
				q = -limit;
				r = over < 0 ? -left : left;
			}
		}
		if (!ok) {
			// (Its flags are those of the remainder it got to, put right: of a negative number it divides the complement)
			uint32_t const size = (uint32_t) (by < 0 ? -by : by), from = over < 0 ? ~a : a;
			uint32_t left = from >> bits & mask;
			for (unsigned bit = bits; bit--;) {
				left = (left << 1 | (from >> bit & 1)) & mask;
				left -= left >= size ? size : 0;
			}
			uint32_t const got = ((left + (over < 0)) & mask) == size ? 0 : over < 0 ? ~left : left;
			x86pFlags_(X86_ARITHMETIC, x86pSzp_(got, n) | X86_AF | ((left < size) != (by < 0) ? X86_CF | X86_OF : 0));
			x86pRaise_(X86P_DE, false, 0);
		}
		quotient = (uint32_t) q & mask;
		rest = (uint32_t) r & mask;
		x86pFlags_(X86_ARITHMETIC, x86pSzp_(rest, n) | X86_AF | (by > 0 ? X86_CF | X86_OF : 0));
	}
	if (n == 1) {
		X86P_R16(X86_AX) = (uint16_t) (rest << 8 | quotient);
	} else {
		X86P_R16(X86_AX) = (uint16_t) quotient;
		X86P_R16(X86_DX) = (uint16_t) rest;
	}
}

static void x86pDecimal_(bool subtract) {
	uint32_t const before = X86P_R8(0), flags = x86.flags;
	bool const half = (before & 15) > 9 || flags & X86_AF, carry = before > 0x99 || flags & X86_CF;
	uint32_t const by = (half ? 6 : 0) + (carry ? 0x60 : 0), after = (subtract ? before - by : before + by) & 0xff;
	bool const borrowed = subtract && !carry && half && before < 6;
	X86P_R8(0) = (uint8_t) after;
	uint32_t const overflow = (subtract ? before & ~after : ~before & after) & 0x80;
	x86pFlags_(X86_ARITHMETIC, x86pSzp_(after, 1) | (half ? X86_AF : 0) | (carry || borrowed ? X86_CF : 0) | (overflow ? X86_OF : 0));
}
static void x86pAscii_(bool subtract) {
	bool const adjust = (X86P_R8(0) & 15) > 9 || x86.flags & X86_AF;
	uint32_t const ax = X86P_R16(X86_AX), by = adjust ? 0x106 : 0, after = subtract ? ax - by : ax + by;
	X86P_R16(X86_AX) = (uint16_t) (after & 0xff0f);
	uint32_t const overflow = (subtract ? ax & ~after : ~ax & after) & 0x80;
	x86pFlags_(X86_ARITHMETIC, x86pSzp_(after, 1) | (adjust ? X86_AF | X86_CF : 0) | (overflow ? X86_OF : 0));
}

// Where a string instruction will write: a repeated one that can't has counted the next round already
static inline void x86pStringCheck_(uint16_t di, unsigned n, unsigned repeat) {
	uint16_t const cx = X86P_R16(X86_CX);
	X86P_R16(X86_CX) = (uint16_t) (cx - (repeat != 0));
	x86pCheck_(X86_ES, di, n, X86_WRITABLE);
	X86P_R16(X86_CX) = cx;
}

// The string instructions, by their opcodes. A fault or an interrupt between two of a repeated one's rounds leaves it to go on
static void x86pString_(uint8_t op, unsigned repeat, int over) {
	unsigned const n = op & 1 ? 2 : 1, from = over >= 0 ? (unsigned) over : X86_DS;
	uint16_t const by = (uint16_t) (x86.flags & X86_DF ? -n : n);
	static uint8_t const alone[16] = { 5, 5, 5, 5, 5, 5, 8, 8, 0, 0, 3, 3, 5, 5, 7, 7 }, each[16] = { 4, 4, 4, 4, 4, 4, 9, 9, 0, 0, 3, 3, 4, 4, 8, 8 };
	unsigned const kind = op >= 0xa4 ? op & 15 : op - 0x6cu;   // (0 to 3: INS and OUTS)
	if (repeat) {
		x86pSpend_(5);
		if (!X86P_R16(X86_CX)) {
			return;
		}
	} else {
		x86pSpend_(alone[kind]);
	}
	for (;;) {
		// (The pointers and the count have moved on even when the memory then isn't there)
		uint16_t const si = X86P_R16(X86_SI), di = X86P_R16(X86_DI);
		bool const compares = (op & 0xf6) == 0xa6;
		if (repeat && op >> 1 != 0x53) {
			X86P_R16(X86_CX)--;
		}
		switch (op & 0xfe) {
		case 0x6c:
			X86P_R16(X86_DI) = (uint16_t) (di + by);
			x86pStringCheck_(di, n, repeat);
			x86pWrite_(X86_ES, di, n, n == 1 ? X86P_IN8(X86P_R16(X86_DX)) : X86P_IN16(X86P_R16(X86_DX)));
			break;
		case 0x6e: {
			X86P_R16(X86_SI) = (uint16_t) (si + by);
			uint32_t const data = x86pRead_(from, si, n);
			if (n == 1) {
				X86P_OUT8(X86P_R16(X86_DX), (uint8_t) data);
			} else {
				X86P_OUT16(X86P_R16(X86_DX), (uint16_t) data);
			}
			break;
		}
		case 0xa4: {
			X86P_R16(X86_SI) = (uint16_t) (si + by);
			uint32_t const data = x86pRead_(from, si, n);
			X86P_R16(X86_DI) = (uint16_t) (di + by);
			x86pStringCheck_(di, n, repeat);
			x86pWrite_(X86_ES, di, n, data);
			break;
		}
		case 0xa6: {
			X86P_R16(X86_DI) = (uint16_t) (di + by);
			uint32_t const b = x86pRead_(X86_ES, di, n);
			X86P_R16(X86_CX) = (uint16_t) (X86P_R16(X86_CX) - (repeat != 0));
			X86P_R16(X86_SI) = (uint16_t) (si + by);
			x86pSub_(x86pRead_(from, si, n), b, 0, n);
			break;
		}
		case 0xaa:
			X86P_R16(X86_DI) = (uint16_t) (di + by);
			x86pStringCheck_(di, n, repeat);
			x86pWrite_(X86_ES, di, n, x86pReg_(X86_AX, n));
			break;
		case 0xac:
			X86P_R16(X86_SI) = (uint16_t) (si + by);
			x86pSetReg_(X86_AX, n, x86pRead_(from, si, n));
			break;
		default:
			X86P_R16(X86_DI) = (uint16_t) (di + by);
			x86pSub_(x86pReg_(X86_AX, n), x86pRead_(X86_ES, di, n), 0, n);
			break;
		}
		if (!repeat) {
			return;
		}
		x86pSpend_(each[kind]);
		if (!X86P_R16(X86_CX) || (compares && !(x86.flags & X86_ZF) == (repeat == 0xf3))) {
			return;
		}
		if (x86.nmi || (x86.irq && x86.flags & X86_IF) || !(X86P_MORE)) {
			x86.ip = x86pFirst_;         // (it starts again, prefixes and all)
			return;
		}
	}
}

// A far jump, or a call: to code, through a gate, or to a task
static void x86pFar_(uint32_t selector, uint32_t ip, bool call) {
	if (!x86pProtected_()) {
		if (call) {
			x86pRoom_(4);
			x86pPush_(x86.s[X86_CS]);
			x86pPush_(x86.ip);
		}
		x86pRealSegment_(X86_CS, selector);
		x86pGo_(ip);
		return;
	}
	struct X86pDescriptor d = x86pNeed_(selector, X86P_GP, 0);
	unsigned const type = d.access & 0x1f, asked = selector & 3;
	unsigned level = x86pLevel_(d.access), words = 0;
	bool inner = false;
	if (type & X86P_SEGMENT) {
		if (!x86pIsCode_(d.access) || (x86pIsOpen_(d.access) ? level > x86.cpl : level != x86.cpl || asked > x86.cpl)) {
			x86pRefuse_(X86P_GP, selector, 0);
		}
		x86pSpend_(call ? 13 : 12);
	} else {
		if ((type != X86P_TSS && type != X86P_CALL_GATE && type != X86P_TASK_GATE) || level < x86.cpl || level < asked) {
			x86pRefuse_(X86P_GP, selector, 0);
		}
		if (!(d.access & X86P_PRESENT)) {
			x86pRefuse_(X86P_NP, selector, 0);
		}
		if (type == X86P_TSS) {
			x86pTask_(selector, d, call ? X86P_CALL : X86P_JUMP, 0);
			x86pSpend_(164);
			return;
		}
		if (type == X86P_TASK_GATE) {
			x86pTaskGate_(d.base & 0xffff, call ? X86P_CALL : X86P_JUMP, 0);
			x86pSpend_(169);
			return;
		}
		selector = d.base & 0xffff;
		words = d.base >> 16 & 31;
		ip = d.limit;
		d = x86pNeed_(selector, X86P_GP, 0);
		level = x86pLevel_(d.access);
		if (!x86pIsCode_(d.access) || level > x86.cpl || (!call && !x86pIsOpen_(d.access) && level != x86.cpl)) {
			x86pRefuse_(X86P_GP, selector, 0);
		}
		inner = !x86pIsOpen_(d.access) && level < x86.cpl;
		x86pSpend_(inner ? 69 + (words ? 4 + 4 * words : 0) : call ? 28 : 27);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, 0);
	}
	uint32_t const cs = x86.s[X86_CS], back = x86.ip;
	if (inner) {
		uint32_t given[31];
		struct X86pStack const stack = x86pInner_(level, 2 * words + 8, 0);
		for (unsigned n = 0; n < words; n++) {
			given[n] = x86pTop_(n);
		}
		if (ip > d.limit) {
			x86pRaise_(X86P_GP, true, 0);
		}
		x86pEnterInner_(&stack, level);
		while (words) {
			x86pPush_(given[--words]);
		}
	} else {
		if (call) {
			x86pRoom_(4);
		}
		if (ip > d.limit) {
			x86pRaise_(X86P_GP, true, 0);
		}
	}
	if (call) {
		x86pPush_(cs);
		x86pPush_(back);
	}
	x86pCache_(X86_CS, (selector & 0xfffc) | x86.cpl, &d);
	x86.ip = ip;
}

// RETF, letting go of more bytes, and IRET
static void x86pReturnFar_(unsigned more, bool interrupt) {
	uint32_t const ip = x86pTop_(0), selector = x86pTop_(1), flags = interrupt ? x86pTop_(2) : 0;
	unsigned const words = interrupt ? 3 : 2;
	if (!x86pProtected_()) {
		x86pRealSegment_(X86_CS, selector);
		x86pGo_(ip);
		x86pDrop_(2 * words + more);
		if (interrupt) {
			x86pPopFlags_(flags);
		}
		return;
	}
	unsigned const level = selector & 3;
	if (level < x86.cpl) {
		x86pRefuse_(X86P_GP, selector, 0);
	}
	struct X86pDescriptor const d = x86pNeed_(selector, X86P_GP, 0);
	if (!x86pIsCode_(d.access) || (x86pIsOpen_(d.access) ? x86pLevel_(d.access) > level : x86pLevel_(d.access) != level)) {
		x86pRefuse_(X86P_GP, selector, 0);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, 0);
	}
	bool const outer = level > x86.cpl;
	struct X86pStack stack = { 0 };
	if (outer) {
		uint16_t const at = (uint16_t) (X86P_R16(X86_SP) + 2 * words + more);
		stack.sp = x86pRead_(X86_SS, at, 2);
		stack.selector = x86pRead_(X86_SS, (uint16_t) (at + 2), 2);
		stack.d = x86pStackSegment_(stack.selector, level, X86P_GP, 0);
	}
	if (ip > d.limit) {
		x86pRaise_(X86P_GP, true, 0);
	}
	if (interrupt) {
		x86pPopFlags_(flags);
	}
	x86pCache_(X86_CS, selector, &d);
	x86.ip = ip;
	x86.cpl = (uint8_t) level;
	if (!outer) {
		x86pDrop_(2 * words + more);
		x86pSpend_(interrupt ? 14 : 10);
		return;
	}
	x86pCache_(X86_SS, stack.selector, &stack.d);
	X86P_R16(X86_SP) = (uint16_t) (stack.sp + more);
	static uint8_t const others[] = { X86_ES, X86_DS };
	for (unsigned n = 0; n < sizeof(others); n++) {
		unsigned const rights = x86.rights[others[n]];
		if (!(rights & X86_CONFORMING) && rights / X86_LEVEL < level) {
			x86pNoSegment_(others[n], 0);
		}
	}
	x86pSpend_(interrupt ? 38 : 40);
}
static void x86pReturnInterrupt_(void) {
	if (!x86pProtected_() || !(x86.flags & X86_NT)) {
		x86pReturnFar_(0, true);
		return;
	}
	uint32_t const selector = x86pLoad_(x86.tss, 2);
	struct X86pDescriptor d;
	if (selector & 4 || !x86pFind_(selector, &d) || (d.access & 0x1f) != X86P_BUSY_TSS) {
		x86pRefuse_(X86P_TS, selector, 0);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, 0);
	}
	x86pTask_(selector, d, X86P_RETURN, 0);
	x86pSpend_(152);
}

static void x86pGroup3_(unsigned n, int over) {
	struct X86pOperand const o = x86pModRm_(over);
	switch (o.reg) {
	case 0: case 1: {
		uint32_t const a = x86pGet_(&o, n);
		x86pLogic_(a & x86pFetch_(n), n);
		x86pTime_(&o, 3, 6);
		break;
	}
	case 2: x86pPut_(&o, n, ~x86pModify_(&o, n)); x86pTime_(&o, 2, 7); break;
	case 3: {
		uint32_t const a = x86pModify_(&o, n);
		x86pPut_(&o, n, x86pSub_(0, a, 0, n));
		x86pTime_(&o, 2, 7);
		break;
	}
	case 4: case 5: x86pMultiply_(x86pGet_(&o, n), o.reg & 1, n); x86pTime_(&o, n == 1 ? 13 : 21, n == 1 ? 16 : 24); break;
	default: {
		uint32_t const by = x86pGet_(&o, n);
		x86pTime_(&o, (n == 1 ? 14u : 22u) + (o.reg & 1) * 3, (n == 1 ? 17u : 25u) + (o.reg & 1) * 3);
		x86pDivide_(by, o.reg & 1, n);
		break;
	}
	}
}

static void x86pGroup5_(unsigned n, int over) {
	struct X86pOperand const o = x86pModRm_(over);
	if ((n == 1 && o.reg > 1) || o.reg == 7 || (!o.memory && (o.reg == 3 || o.reg == 5))) {
		x86pUndefined_();
	}
	switch (o.reg) {
	case 0: case 1: {
		uint32_t const a = x86pModify_(&o, n);
		x86pPut_(&o, n, x86pStep_(a, o.reg, n));
		x86pTime_(&o, 2, 7);
		break;
	}
	case 2: {
		uint32_t const to = x86pGet_(&o, 2);
		x86pPush_(x86.ip);
		x86pGo_(to);
		x86pTime_(&o, 7, 11);
		break;
	}
	case 4: x86pGo_(x86pGet_(&o, 2)); x86pTime_(&o, 7, 11); break;
	case 6: x86pPush_(x86pGet_(&o, 2)); x86pTime_(&o, 3, 5); break;
	default: {
		uint32_t const ip = x86pGet_(&o, 2), selector = x86pRead_(o.segment, (o.offset + 2) & 0xffff, 2);
		x86pFar_(selector, ip, o.reg == 3);
		x86pSpend_(o.reg == 3 ? 16 : 15);
		break;
	}
	}
}

static void x86pEnter_(void) {
	uint32_t const size = x86pFetch_(2), level = x86pFetch8_() & 31;
	uint16_t const sp = X86P_R16(X86_SP);
	uint16_t bp = X86P_R16(X86_BP), at = (uint16_t) (sp - 2);
	x86pWrite_(X86_SS, at, 2, bp);
	uint16_t const frame = at;
	for (uint32_t n = 1; n < level; n++) {
		bp = (uint16_t) (bp - 2);
		at = (uint16_t) (at - 2);
		x86pWrite_(X86_SS, at, 2, x86pRead_(X86_SS, bp, 2));
	}
	if (level) {
		at = (uint16_t) (at - 2);
		x86pWrite_(X86_SS, at, 2, frame);
	}
	X86P_R16(X86_BP) = frame;
	X86P_R16(X86_SP) = (uint16_t) (at - size);
	x86pSpend_(level == 0 ? 11 : level == 1 ? 15 : 12 + 4 * level);
}

// Whether the selector's descriptor may be looked at from here
static bool x86pVisible_(uint32_t selector, struct X86pDescriptor* d) {
	return x86pFind_(selector, d) && (x86pIsOpen_(d->access) || (x86pLevel_(d->access) >= x86.cpl && x86pLevel_(d->access) >= (selector & 3)));
}
static inline void x86pZero_(bool yes) { x86pFlags_(X86_ZF, yes ? X86_ZF : 0); }

// SLDT STR LLDT LTR VERR VERW
static void x86pGroup6_(int over) {
	struct X86pOperand const o = x86pModRm_(over);
	if (o.reg > 5) {
		x86pUndefined_();
	}
	if (o.reg < 2) {
		x86pPut_(&o, 2, o.reg ? x86.tr : x86.ldtr);
		x86pTime_(&o, 2, 3);
		return;
	}
	if (o.reg < 4) {
		x86pPrivileged_();
	}
	uint32_t const selector = x86pGet_(&o, 2);
	struct X86pDescriptor d;
	if (o.reg > 3) {
		x86pZero_(x86pVisible_(selector, &d) && (o.reg == 4 ? x86pIsReadable_(d.access) : x86pIsStack_(d.access)));
		x86pTime_(&o, 14, 16);
		return;
	}
	x86pTime_(&o, 17, 19);
	if (o.reg == 2 && !(selector & 0xfffc)) {
		x86.ldtr = (uint16_t) selector;
		x86.ldtLimit = 0;
		return;
	}
	if (selector & 4 || !x86pFind_(selector, &d) || (d.access & 0x1f) != (o.reg == 2 ? X86P_LDT : X86P_TSS)) {
		x86pRefuse_(X86P_GP, selector, 0);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, 0);
	}
	if (o.reg == 2) {
		x86.ldtr = (uint16_t) selector;
		x86.ldt = d.base;
		x86.ldtLimit = d.limit;
	} else {
		X86P_WRITE8((d.at + 5) & 0xffffff, d.access | 2);
		x86.tr = (uint16_t) selector;
		x86.tss = d.base;
		x86.tssLimit = d.limit;
	}
}
// LAR and LSL
static void x86pLook_(bool limit, int over) {
	struct X86pOperand const o = x86pModRm_(over);
	uint32_t const selector = x86pGet_(&o, 2);
	struct X86pDescriptor d;
	bool yes = x86pVisible_(selector, &d);
	if (yes && !(d.access & X86P_SEGMENT)) {
		unsigned const type = d.access & 15;
		yes = type && type <= (limit ? X86P_BUSY_TSS : X86P_TRAP_GATE);
	}
	if (yes) {
		X86P_R16(o.reg) = (uint16_t) (limit ? d.limit : (uint32_t) d.access << 8);
	}
	x86pZero_(yes);
	x86pTime_(&o, 14, 16);
}
static void x86pAdjustLevel_(int over) {
	if (!x86pProtected_()) {
		x86pUndefined_();
	}
	struct X86pOperand const o = x86pModRm_(over);
	uint32_t const a = x86pModify_(&o, 2), level = X86P_R16(o.reg) & 3;
	bool const raise = (a & 3) < level;
	if (raise) {
		x86pPut_(&o, 2, (a & 0xfffc) | level);
	}
	x86pZero_(raise);
	x86pTime_(&o, 10, 11);
}

// The two-byte ones: the system's
static void x86pSystem_(int over) {
	uint32_t const op = x86pFetch8_();
	if (op == 0x06) {
		x86pPrivileged_();
		x86.cr0 &= ~(uint32_t) X86_TS;
		x86pSpend_(2);
		return;
	}
	if (op < 4 && op != 1 && x86pProtected_()) {
		if (op) {
			x86pLook_(op == 3, over);
		} else {
			x86pGroup6_(over);
		}
		return;
	}
	if (op != 0x01) {
		x86pUndefined_();
	}
	struct X86pOperand const o = x86pModRm_(over);
	uint32_t const after = (o.offset + 2) & 0xffff, last = (o.offset + 4) & 0xffff;
	if ((o.reg < 4 && !o.memory) || o.reg == 5 || o.reg == 7) {
		x86pUndefined_();
	}
	if (o.reg == 2 || o.reg == 3 || o.reg == 6) {
		x86pPrivileged_();
	}
	switch (o.reg) {
	case 0: case 1:
		x86pPut_(&o, 2, o.reg ? x86.idtLimit : x86.gdtLimit);
		x86pWrite_(o.segment, after, 2, o.reg ? x86.idt : x86.gdt);
		x86pWrite_(o.segment, last, 2, 0xff00 | (o.reg ? x86.idt : x86.gdt) >> 16);
		x86pSpend_(12);
		break;
	case 2: case 3: {
		uint32_t const limit = x86pGet_(&o, 2), low = x86pRead_(o.segment, after, 2), high = x86pRead_(o.segment, last, 2);
		*(o.reg & 1 ? &x86.idtLimit : &x86.gdtLimit) = (uint16_t) limit;
		*(o.reg & 1 ? &x86.idt : &x86.gdt) = low | (high & 0xff) << 16;
		x86pSpend_(12);
		break;
	}
	case 4: x86pPut_(&o, 2, 0xfff0 | x86.cr0); x86pTime_(&o, 2, 3); break;
	default: x86.cr0 = (x86pGet_(&o, 2) & 15) | (x86.cr0 & X86_PE); x86pTime_(&o, 3, 6); break;
	}
}

// --- An instruction

static void x86pInstruction_(void) {
	int over = -1;
	unsigned repeat = 0;
	uint32_t op;
	bool locked = false;
	x86pFirst_ = x86.ip;
	for (;;) {
		op = x86pFetch8_();
		if (op == 0x26 || op == 0x2e || op == 0x36 || op == 0x3e) {
			over = op >> 3 & 3;
		} else if (op == 0xf2 || op == 0xf3) {
			repeat = op;
		} else if (op == 0xf0) {
			locked = true;
		} else {
			break;
		}
	}
	if (__builtin_expect(locked, 0)) {
		x86pTrusted_();
	}
	unsigned const n = op & 1 ? 2 : 1;
	if (op < 0x40 && (op & 7) < 6) {
		if ((op & 7) > 3) {
			uint32_t const b = x86pFetch_(n), r = x86pAlu_(op >> 3, x86pReg_(X86_AX, n), b, n);
			if (op >> 3 != 7) {
				x86pSetReg_(X86_AX, n, r);
			}
			x86pSpend_(3);
			return;
		}
		struct X86pOperand const o = x86pModRm_(over);
		if (op & 2) {
			uint32_t const r = x86pAlu_(op >> 3, x86pReg_(o.reg, n), x86pGet_(&o, n), n);
			if (op >> 3 != 7) {
				x86pSetReg_(o.reg, n, r);
			}
		} else if (op >> 3 == 7) {
			x86pSub_(x86pGet_(&o, n), x86pReg_(o.reg, n), 0, n);
		} else {
			uint32_t const a = x86pModify_(&o, n);
			x86pPut_(&o, n, x86pAlu_(op >> 3, a, x86pReg_(o.reg, n), n));
		}
		x86pTime_(&o, 2, op >> 1 == 0x1d ? 6 : 7);
		return;
	}
	switch (op) {
	case 0x06: case 0x0e: case 0x16: case 0x1e: x86pPush_(x86.s[op >> 3]); x86pSpend_(3); break;
	case 0x07: case 0x17: case 0x1f:
		x86pSegment_(op >> 3, x86pTop_(0));
		x86pDrop_(2);
		x86.inhibit = op == 0x17;
		x86pSpend_(5);
		break;
	case 0x0f: x86pSystem_(over); break;
	case 0x27: case 0x2f: x86pDecimal_(op & 8); x86pSpend_(3); break;
	case 0x37: case 0x3f: x86pAscii_(op & 8); x86pSpend_(3); break;
	case 0x40 ... 0x4f: X86P_R16(op & 7) = (uint16_t) x86pStep_(X86P_R16(op & 7), op & 8, 2); x86pSpend_(2); break;
	case 0x50 ... 0x57: x86pPush_(X86P_R16(op & 7)); x86pSpend_(3); break;
	case 0x58 ... 0x5f: {
		uint32_t const data = x86pTop_(0);
		x86pDrop_(2);
		X86P_R16(op & 7) = (uint16_t) data;
		x86pSpend_(5);
		break;
	}
	case 0x60: {
		uint16_t const sp = X86P_R16(X86_SP);
		for (unsigned i = 1; i < 9; i++) {
			x86pCheck_(X86_SS, (uint16_t) (sp - 2 * i), 2, X86_WRITABLE);
		}
		for (unsigned i = 0; i < 8; i++) {
			x86pPush_(i == X86_SP ? sp : X86P_R16(i));
		}
		x86pSpend_(17);
		break;
	}
	case 0x61: {
		uint32_t data[8];
		for (unsigned i = 0; i < 8; i++) {
			data[7 - i] = x86pTop_(i);
		}
		for (unsigned i = 0; i < 8; i++) {
			if (i != X86_SP) {
				X86P_R16(i) = (uint16_t) data[i];
			}
		}
		x86pDrop_(16);
		x86pSpend_(19);
		break;
	}
	case 0x62: {
		struct X86pOperand const o = x86pModRm_(over);
		if (!o.memory) {
			x86pUndefined_();
		}
		int const low = (int16_t) x86pGet_(&o, 2), high = (int16_t) x86pRead_(o.segment, (o.offset + 2) & 0xffff, 2), at = (int16_t) X86P_R16(o.reg);
		x86pSpend_(13);
		if (at < low || at > high) {
			x86pRaise_(X86P_BR, false, 0);
		}
		break;
	}
	case 0x68: x86pPush_(x86pFetch_(2)); x86pSpend_(3); break;
	case 0x6a: x86pPush_(x86pFetchSigned_()); x86pSpend_(3); break;
	case 0x69: case 0x6b: {
		struct X86pOperand const o = x86pModRm_(over);
		uint32_t const a = x86pGet_(&o, 2);
		X86P_R16(o.reg) = (uint16_t) x86pMultiplyShort_(a, op & 2 ? x86pFetchSigned_() : x86pFetch_(2));
		x86pTime_(&o, 21, 24);
		break;
	}
	case 0x63: x86pAdjustLevel_(over); break;
	case 0x6c ... 0x6f: x86pTrusted_(); x86pString_((uint8_t) op, repeat, over); break;
	case 0xa4 ... 0xa7: case 0xaa ... 0xaf: x86pString_((uint8_t) op, repeat, over); break;
	case 0x70 ... 0x7f: {
		uint32_t const by = x86pFetchSigned_();
		bool const yes = x86pCondition_(op);
		if (yes) {
			x86pGo_(x86.ip + by);
		}
		x86pSpend_(yes ? 7 : 3);
		break;
	}
	case 0x80 ... 0x83: {
		struct X86pOperand const o = x86pModRm_(over);
		if (o.reg == 7) {
			uint32_t const a = x86pGet_(&o, n);
			x86pSub_(a, (op == 0x83 ? x86pFetchSigned_() : x86pFetch_(n)) & x86pMask_(n), 0, n);
			x86pTime_(&o, 3, 6);
			break;
		}
		uint32_t const b = (op == 0x83 ? x86pFetchSigned_() : x86pFetch_(n)) & x86pMask_(n), a = x86pModify_(&o, n);
		x86pPut_(&o, n, x86pAlu_(o.reg, a, b, n));
		x86pTime_(&o, 3, 7);
		break;
	}
	case 0x84: case 0x85: {
		struct X86pOperand const o = x86pModRm_(over);
		x86pLogic_(x86pGet_(&o, n) & x86pReg_(o.reg, n), n);
		x86pTime_(&o, 2, 6);
		break;
	}
	case 0x86: case 0x87: {
		struct X86pOperand const o = x86pModRm_(over);
		uint32_t const a = x86pModify_(&o, n);
		x86pPut_(&o, n, x86pReg_(o.reg, n));
		x86pSetReg_(o.reg, n, a);
		x86pTime_(&o, 3, 5);
		break;
	}
	case 0x88: case 0x89: {
		struct X86pOperand const o = x86pModRm_(over);
		x86pPut_(&o, n, x86pReg_(o.reg, n));
		x86pTime_(&o, 2, 3);
		break;
	}
	case 0x8a: case 0x8b: {
		struct X86pOperand const o = x86pModRm_(over);
		x86pSetReg_(o.reg, n, x86pGet_(&o, n));
		x86pTime_(&o, 2, 5);
		break;
	}
	case 0x8c: case 0x8e: {
		struct X86pOperand const o = x86pModRm_(over);
		if (o.reg > 3 || (op == 0x8e && o.reg == X86_CS)) {
			x86pUndefined_();
		}
		if (op == 0x8c) {
			x86pPut_(&o, 2, x86.s[o.reg]);
			x86pTime_(&o, 2, 3);
		} else {
			x86pSegment_(o.reg, x86pGet_(&o, 2));
			x86.inhibit = o.reg == X86_SS;
			x86pTime_(&o, 2, 5);
		}
		break;
	}
	case 0x8d: {
		struct X86pOperand const o = x86pModRm_(over);
		if (!o.memory) {
			x86pUndefined_();
		}
		X86P_R16(o.reg) = (uint16_t) o.offset;
		x86pSpend_(3);
		break;
	}
	case 0x8f: {
		struct X86pOperand const o = x86pModRm_(over);
		if (o.reg) {
			x86pUndefined_();
		}
		uint32_t const data = x86pTop_(0);
		x86pDrop_(2);
		x86pPut_(&o, 2, data);
		x86pSpend_(5);
		break;
	}
	case 0x90 ... 0x97: {
		uint16_t const a = X86P_R16(X86_AX);
		X86P_R16(X86_AX) = X86P_R16(op & 7);
		X86P_R16(op & 7) = a;
		x86pSpend_(3);
		break;
	}
	case 0x98: X86P_R16(X86_AX) = (uint16_t) (int8_t) X86P_R8(0); x86pSpend_(2); break;
	case 0x99: X86P_R16(X86_DX) = (uint16_t) (X86P_R16(X86_AX) >> 15 ? 0xffff : 0); x86pSpend_(2); break;
	case 0x9a: {
		uint32_t const ip = x86pFetch_(2), selector = x86pFetch_(2);
		x86pFar_(selector, ip, true);
		x86pSpend_(13);
		break;
	}
	case 0x9b:
		if ((x86.cr0 & (X86_MP | X86_TS)) == (X86_MP | X86_TS)) {
			x86pRaise_(X86P_NM, false, 0);
		}
		x86pSpend_(3);
		break;
	case 0x9c: x86pPush_(x86.flags); x86pSpend_(3); break;
	case 0x9d: x86pPopFlags_(x86pTop_(0)); x86pDrop_(2); x86pSpend_(5); break;
	case 0x9e: x86pFlags_(X86_ARITHMETIC & 0xff, X86P_R8(4) & X86_ARITHMETIC); x86pSpend_(2); break;
	case 0x9f: X86P_R8(4) = (uint8_t) x86.flags; x86pSpend_(2); break;
	case 0xa0: case 0xa1: x86pSetReg_(X86_AX, n, x86pRead_(over >= 0 ? (unsigned) over : X86_DS, x86pFetch_(2), n)); x86pSpend_(5); break;
	case 0xa2: case 0xa3: x86pWrite_(over >= 0 ? (unsigned) over : X86_DS, x86pFetch_(2), n, x86pReg_(X86_AX, n)); x86pSpend_(3); break;
	case 0xa8: case 0xa9: x86pLogic_(x86pReg_(X86_AX, n) & x86pFetch_(n), n); x86pSpend_(3); break;
	case 0xb0 ... 0xb7: X86P_R8(op & 7) = (uint8_t) x86pFetch8_(); x86pSpend_(2); break;
	case 0xb8 ... 0xbf: X86P_R16(op & 7) = (uint16_t) x86pFetch_(2); x86pSpend_(2); break;
	case 0xc0: case 0xc1: case 0xd0 ... 0xd3: {
		struct X86pOperand const o = x86pModRm_(over);
		unsigned const count = (op < 0xd0 ? x86pFetch8_() : op & 2 ? X86P_R8(X86_CX) : 1u) & 31;
		uint32_t const a = x86pModify_(&o, n);
		x86pPut_(&o, n, x86pShift_(o.reg, a, count, n));
		x86pTime_(&o, (op & 0xfe) == 0xd0 ? 2 : 5 + count, (op & 0xfe) == 0xd0 ? 7 : 8 + count);
		break;
	}
	case 0xc2: case 0xc3: {
		uint32_t const more = op & 1 ? 0 : x86pFetch_(2);
		x86pGo_(x86pTop_(0));
		x86pDrop_(2 + more);
		x86pSpend_(11);
		break;
	}
	case 0xc4: case 0xc5: {
		struct X86pOperand const o = x86pModRm_(over);
		if (!o.memory) {
			x86pUndefined_();
		}
		uint32_t const offset = x86pGet_(&o, 2);
		x86pSegment_(op & 1 ? X86_DS : X86_ES, x86pRead_(o.segment, (o.offset + 2) & 0xffff, 2));
		X86P_R16(o.reg) = (uint16_t) offset;
		x86pSpend_(x86pProtected_() ? 6 : 7);
		break;
	}
	case 0xc6: case 0xc7: {
		struct X86pOperand const o = x86pModRm_(over);
		uint32_t const data = x86pFetch_(n);
		if (o.reg) {
			x86pUndefined_();
		}
		x86pPut_(&o, n, data);
		x86pTime_(&o, 2, 3);
		break;
	}
	case 0xc8: x86pEnter_(); break;
	case 0xc9: {
		uint16_t const bp = X86P_R16(X86_BP);
		uint32_t const data = x86pRead_(X86_SS, bp, 2);
		X86P_R16(X86_SP) = (uint16_t) (bp + 2);
		X86P_R16(X86_BP) = (uint16_t) data;
		x86pSpend_(5);
		break;
	}
	case 0xca: case 0xcb: x86pReturnFar_(op & 1 ? 0 : x86pFetch_(2), false); x86pSpend_(15); break;
	case 0xcc: x86pInterrupt_(3, x86.ip, X86P_SOFTWARE); x86pSpend_(23); break;
	case 0xcd: {
		uint32_t const vector = x86pFetch8_();
		x86pInterrupt_(vector, x86.ip, X86P_SOFTWARE);
		x86pSpend_(23);
		break;
	}
	case 0xce:
		if (x86.flags & X86_OF) {
			x86pInterrupt_(4, x86.ip, X86P_SOFTWARE);
			x86pSpend_(24);
		} else {
			x86pSpend_(3);
		}
		break;
	case 0xcf: x86pReturnInterrupt_(); x86pSpend_(17); break;
	case 0xd4: {
		uint32_t const by = x86pFetch8_(), a = X86P_R8(0);
		x86pSpend_(16);
		if (!by) {
			x86pLogic_(a >> 1, 1);
			x86pRaise_(X86P_DE, false, 0);
		}
		X86P_R16(X86_AX) = (uint16_t) (a / by << 8 | a % by);
		x86pLogic_(a % by, 1);
		break;
	}
	case 0xd5: {
		uint32_t const by = x86pFetch8_();
		X86P_R16(X86_AX) = (uint16_t) x86pAdd_(X86P_R8(0), X86P_R8(4) * by & 0xff, 0, 1);
		x86pFlags_(X86_OF, x86.flags & X86_CF ? X86_OF : 0);
		x86pSpend_(14);
		break;
	}
	case 0xd6: X86P_R8(0) = x86.flags & X86_CF ? 0xff : 0; x86pSpend_(3); break;   // (not in the manual)
	case 0xd7: X86P_R8(0) = (uint8_t) x86pRead_(over >= 0 ? (unsigned) over : X86_DS, (X86P_R16(X86_BX) + X86P_R8(0)) & 0xffff, 1); x86pSpend_(5); break;
	case 0xd8 ... 0xdf: {
		if (x86.cr0 & (X86_EM | X86_TS)) {
			x86pRaise_(X86P_NM, false, 0);
		}
		struct X86pOperand const o = x86pModRm_(over);
		if (o.memory) {
			x86pCheck_(o.segment, o.offset, 2, X86_READABLE);
		}
		x86pSpend_(9);
		break;
	}
	case 0xe0 ... 0xe3: {
		uint32_t const by = x86pFetchSigned_();
		uint16_t const cx = (uint16_t) (X86P_R16(X86_CX) - (op != 0xe3));
		bool const yes = op == 0xe3 ? !cx : cx && (op == 0xe2 || !(x86.flags & X86_ZF) == (op == 0xe0));
		if (yes) {
			x86pGo_(x86.ip + by);
		}
		X86P_R16(X86_CX) = cx;
		x86pSpend_(yes ? 8 : 4);
		break;
	}
	case 0xe4: case 0xe5: case 0xec: case 0xed: {
		uint16_t const port = op & 8 ? X86P_R16(X86_DX) : (uint16_t) x86pFetch8_();
		x86pTrusted_();
		x86pSpend_(5);
		x86pSetReg_(X86_AX, n, n == 1 ? X86P_IN8(port) : X86P_IN16(port));
		break;
	}
	case 0xe6: case 0xe7: case 0xee: case 0xef: {
		uint16_t const port = op & 8 ? X86P_R16(X86_DX) : (uint16_t) x86pFetch8_();
		x86pTrusted_();
		x86pSpend_(3);
		if (n == 1) {
			X86P_OUT8(port, X86P_R8(0));
		} else {
			X86P_OUT16(port, X86P_R16(X86_AX));
		}
		break;
	}
	case 0xe8: {
		uint32_t const by = x86pFetch_(2);
		x86pPush_(x86.ip);
		x86pGo_(x86.ip + by);
		x86pSpend_(7);
		break;
	}
	case 0xe9: case 0xeb: {
		uint32_t const by = op & 2 ? x86pFetchSigned_() : x86pFetch_(2);
		x86pGo_(x86.ip + by);
		x86pSpend_(7);
		break;
	}
	case 0xea: {
		uint32_t const ip = x86pFetch_(2), selector = x86pFetch_(2);
		x86pFar_(selector, ip, false);
		x86pSpend_(11);
		break;
	}
	case 0xf4: x86pPrivileged_(); x86.halted = 1; x86pSpend_(2); break;
	case 0xf5: x86.flags ^= X86_CF; x86pSpend_(2); break;
	case 0xf6: case 0xf7: x86pGroup3_(n, over); break;
	case 0xf8: case 0xf9: x86pFlags_(X86_CF, op & 1); x86pSpend_(2); break;
	case 0xfa: x86pTrusted_(); x86pFlags_(X86_IF, 0); x86pSpend_(3); break;
	case 0xfb:
		x86pTrusted_();
		x86.inhibit = x86.flags & X86_IF ? 0 : 2;
		x86pFlags_(0, X86_IF);
		x86pSpend_(2);
		break;
	case 0xfc: case 0xfd: x86pFlags_(X86_DF, op & 1 ? X86_DF : 0); x86pSpend_(2); break;
	case 0xfe: case 0xff: x86pGroup5_(n, over); break;
	default: x86pUndefined_();
	}
}

static __attribute__((unused)) void x86pRun(void) {
	if (setjmp(x86pOut_)) {
		x86pDeliver_();
	}
	while (X86P_MORE) {
		uint8_t const inhibit = x86.inhibit;
		x86.inhibit = 0;
		if (__builtin_expect(x86.shut, 0)) {
			if (!x86.nmi) {
				X86P_DOZE();
				continue;
			}
			x86.shut = 0;
		}
		if (__builtin_expect((x86.trapped || x86.nmi || x86.irq) && inhibit != 1, 0)) {
			x86pFirst_ = x86.ip;
			if (x86.trapped) {
				x86.trapped = 0;
				x86pInterrupt_(X86P_DB, x86.ip, X86P_HARDWARE);
				x86pSpend_(23);
				continue;
			}
			if (x86.nmi) {
				x86.nmi = x86.halted = 0;
				x86pInterrupt_(X86P_NMI_VECTOR, x86.ip, X86P_HARDWARE);
				x86pSpend_(23);
				continue;
			}
			if (x86.flags & X86_IF && !inhibit) {
				x86.halted = 0;
				x86pInterrupt_(X86P_ACKNOWLEDGE(), x86.ip, X86P_HARDWARE);
				x86pSpend_(23);
				continue;
			}
		}
		if (x86.halted) {
			X86P_DOZE();
			continue;
		}
		x86.trapped = x86.flags >> 8 & 1;
		x86pInstruction_();
	}
}

static __attribute__((unused)) void x86pNmi(void) { x86.nmi = 1; }

static __attribute__((unused)) void x86pPower(void) {
	x86 = (struct X86) { .flags = 2, .ip = 0xfff0, .cr0 = 0, .idtLimit = 0x3ff };
	for (unsigned n = 0; n < 6; n++) {
		x86pRealSegment_(n, n == X86_CS ? 0xf000 : 0);
	}
	x86.base[X86_CS] = 0xff0000;     // (until the first far jump)
}

static __attribute__((cold, unused)) void x86pLoaded(void) {
	x86.ip &= 0xffff;
	x86.flags = (x86.flags & 0x7fff) | 2;
	x86.cpl &= 3;
	x86.cr0 &= 15;
	x86.halted = x86.halted != 0;
	x86.shut = x86.shut != 0;
}
