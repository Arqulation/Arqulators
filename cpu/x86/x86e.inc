/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Intel's 80386 and 80486, for the machine that includes this after x86p.inc, whose bus and arithmetic it uses, with besides:
//   X86P_READ32(address), X86P_WRITE32(address, data)     at any address
//   X86P_IN32(port), X86P_OUT32(port, data)
//   X86P_ERROR()     the interrupt's number a floating-point error comes as, when the program leaves that to the board
// It gets x86ePower, given the processor, x86eRun and x86eLoaded, which are as x86p.inc's; x86pNmi is for both.
//
// Written from Intel's 386 DX Programmer's Reference Manual (230985-003), whose clocks these are; what it leaves undefined follows what
// SingleStepTests' 80386 set measured. As with the 80286, a fault leaves an instruction by longjmp with nothing of it done.
// (What the manual leaves out or has otherwise is as test386.asm expects: the upper halves of registers from an 80286's task, the NT flag
// after a jump to a task, which Intel's later manuals have too, and ENTER's last page fault. Table 6-4's combined rights of a page aren't what the text around it says, that the stricter of the two holds: they are here.)
//
// The 80486 follows Intel's 486 Programmer's Reference Manual (1992), which has its clocks when all is in its cache: nothing is slower for
// not being there. Where it isn't said to differ from the 80386 it is as that one, its undefined flags too. Whole-number instructions
// don't go on while the floating-point unit works, as they do in the chip.

//
// The Pentium follows Intel's Pentium Processor Family Developer's Manual, volume 3 (241430-004), and for the virtual interrupts and the 4 MB
// pages it leaves out, the IA-32 Intel Architecture Software Developer's Manual, volume 3 (245472). It needs X86P_TIME(), the clocks since
// some moment, for its counter of them. The other events it can count aren't counted, and there is no system management mode.

#ifndef X86P_TIME
#define X86P_TIME() 0
#endif
#include "x87.inc"
#include "x86t.inc"

enum { X86E_LENGTH = 15 };           // the longest instruction
enum { X86E_PF = 14, X86E_MF = 16, X86E_AC = 17 };

// The instruction being run: its operands' bytes when not 1, the bits its addresses have, and the segment asked for or -1
static struct { unsigned size; uint32_t reach; int over; bool resumed, ended, repeats; uint16_t op; uint8_t byte, sib, prefixes, others; } x86eNow_;   // (from `ended` on for the Pentium's clocks)

// Protected mode with its segments; virtual-8086 mode has real mode's
static inline bool x86eProtected_(void) { return (x86.cr0 & X86_PE) && !(x86.flags & X86_VM); }
static inline bool x86eLater_(void) { return x86.model >= X86_486; }
static inline bool x86ePentium_(void) { return x86.model >= X86_PENTIUM; }
// The flags there are
static inline uint32_t x86eFlags_(void) { return x86ePentium_() ? 0x3f7fd5 : x86eLater_() ? 0x77fd5 : 0x37fd5; }
// The 80386's clocks, and the 80486's
// (The Pentium's are counted after the instruction, but for what is more than x86tFacts_ has)
static inline void x86eClocksOf_(unsigned first, unsigned later, unsigned pentium) { x86pSpend_(x86ePentium_() ? pentium : x86eLater_() ? later : first); }
static inline void x86eClocks_(unsigned first, unsigned later) {
	if (!x86ePentium_()) {
		x86pSpend_(x86eLater_() ? later : first);
	}
}
static inline unsigned x86ePrecision_(void) { return x86.fpu.control >> 8 & 3; }
// The Pentium's clocks for the instruction there is, which come before what it does when that has to know the time; own: when it isn't in the tables
static __attribute__((noinline)) void x86eEnd_(int own) {
	if (x86eNow_.ended) {
		return;
	}
	x86eNow_.ended = true;
	struct X86tInst const i = { .op = x86eNow_.op, .byte = x86eNow_.byte, .sib = x86eNow_.sib, .prefixes = x86eNow_.prefixes, .others = x86eNow_.others, .length = (uint8_t) (x86.ip - x86pFirst_), .size = (uint8_t) x86eNow_.size,
		.narrow = x86eNow_.reach == 0xffff, .mmx = x86.model == X86_PENTIUM_MMX, .repeats = x86eNow_.repeats, .precision = (uint8_t) x86ePrecision_(), .own = (int16_t) own };
	struct X86tPipe pipe;
	memcpy(&pipe, &x86.pipe, 8);
	unsigned const clocks = x86tTake_(&pipe, &i);
	memcpy(&x86.pipe, &pipe, 8);
	x86pSpend_(clocks);
}
static inline void x86eOwn_(int clocks) {
	if (x86ePentium_()) {
		x86eEnd_(clocks);
	}
}

// --- Memory. n is an operand's bytes throughout: 1, 2 or 4

static inline bool x86eInside_(uint32_t limit, unsigned rights, uint32_t offset, unsigned n) {
	uint32_t const last = offset + (n - 1);
	return last >= offset && (rights & X86_DOWN ? offset > limit && last <= (rights & X86_BIG ? 0xffffffff : 0xffff) : last <= limit);
}
static inline void x86eCheck_(unsigned segment, uint32_t offset, unsigned n, unsigned rights) {
	if (__builtin_expect(!x86eInside_(x86.limit[segment], x86.rights[segment], offset, n) || (x86.rights[segment] & rights) != rights, 0)) {
		x86pRaise_(segment == X86_SS ? X86P_SS : X86P_GP, true, 0);
	}
}

// Where the page tables put a linear address; a user's access is one at privilege level 3
// (Code has pages of its own, as the Pentium's does: with one set for both, a loop whose data is 64 pages from it would look them up all the
// time. The 386 and the 486 have one, but with four places for each page)
static inline __attribute__((always_inline)) uint32_t x86eMapIn_(uint32_t* known, uint32_t at, bool write, bool user) {
	if (!(x86.cr0 & X86_PG)) {
		return at;
	}
	enum { PRESENT = 1, WRITABLE = 2, USER = 4, ACCESSED = 0x20, DIRTY = 0x40 };
	uint32_t const page = at & 0xfffff000, want = (user ? USER : 0) | (write && (user || x86.cr0 & X86_WP) ? WRITABLE : 0) | (write ? DIRTY : 0);
	if (known[0] == (page | 1) && (known[1] & want) == want) {
		return (known[1] & 0xfffff000) | (at & 0xfff);
	}
	uint32_t const above = (x86.cr3 & 0xfffff000) | (at >> 22) << 2, table = X86P_READ32(above);
	if (__builtin_expect(x86.cr4 & X86_PSE && (table & 0x81) == 0x81, 0)) {
		// (One of 4 MB, kept as the 4 KB asked for)
		if (table & 0x3ff000 || (table & want & (USER | WRITABLE)) != (want & (USER | WRITABLE))) {
			x86.cr2 = at;
			x86pRaise_(X86E_PF, true, PRESENT | write << 1 | user << 2 | (table & 0x3ff000 ? 8 : 0));
		}
		uint32_t const now = table | ACCESSED | (write ? DIRTY : 0);
		if (now != table) {
			X86P_WRITE32(above, now);
		}
		known[0] = page | 1;
		known[1] = (now & 0xffc00000) | (at & 0x3ff000) | (now & (USER | WRITABLE | DIRTY)) | PRESENT;
		return (known[1] & 0xfffff000) | (at & 0xfff);
	}
	uint32_t const place = (table & 0xfffff000) | (at >> 12 & 0x3ff) << 2, entry = table & PRESENT ? X86P_READ32(place) : 0;
	uint32_t const rights = table & entry & (USER | WRITABLE);
	bool const there = entry & PRESENT;
	if (!there || (rights & want) != (want & (USER | WRITABLE))) {
		x86.cr2 = at;
		x86pRaise_(X86E_PF, true, there | write << 1 | user << 2);
	}
	if (!(table & ACCESSED)) {
		X86P_WRITE32(above, table | ACCESSED);
	}
	uint32_t const now = entry | ACCESSED | (write ? DIRTY : 0);
	if (now != entry) {
		X86P_WRITE32(place, now);
	}
	known[0] = page | 1;
	known[1] = (now & 0xfffff000) | rights | (now & DIRTY) | PRESENT;
	return (now & 0xfffff000) | (at & 0xfff);
}
static uint32_t x86eMap_(uint32_t at, bool write, bool user) { return x86eMapIn_(x86.tlb[at >> 12 & (X86_DATA_PAGES - 1)], at, write, user); }
static uint32_t x86eMapCode_(uint32_t at) { return x86eMapIn_(x86.tlb[X86_DATA_PAGES + (at >> 12 & (X86_CODE_PAGES - 1))], at, false, x86.cpl == 3); }
static void x86eForgetPages_(void) {
	for (unsigned n = 0; n < X86_DATA_PAGES + X86_CODE_PAGES; n++) {
		x86.tlb[n][0] = x86.tlb[n][1] = 0;
	}
}
static void x86eCare_(void) { x86.care = (uint8_t) ((x86.cr0 & X86_PG ? X86_PAGED : 0) | (x86.dr[7] & 0xff ? X86_WATCHED : 0) | (x86.cr0 & X86_AM ? X86_ALIGNED : 0)); }

// The debug registers' addresses: a data access traps after its instruction
static bool x86eMatches_(unsigned n, uint32_t at, unsigned size, bool write) {
	unsigned const how = x86.dr[7] >> (16 + 4 * n) & 15, kind = how & 3, length = (how >> 2) + 1;
	uint32_t const first = x86.dr[n] & ~(uint32_t) (length - 1);
	return (kind == 3 || (kind == 1 && write)) && at - first + size - 1 < length + size - 1;
}
static void x86eWatch_(uint32_t at, unsigned size, bool write) {
	unsigned hit = 0, all = 0;
	for (unsigned n = 0; n < 4; n++) {
		if (x86eMatches_(n, at, size, write)) {
			all |= 1u << n;
			hit |= x86.dr[7] >> (2 * n) & 3;
		}
	}
	if (hit) {
		x86.dr[6] |= all;
		x86.trapped |= 2;
	}
}

static inline uint32_t x86ePhysicalLoad_(uint32_t at, unsigned n) { return n == 1 ? X86P_READ8(at) : n == 2 ? X86P_READ16(at) : X86P_READ32(at); }
static inline void x86ePhysicalStore_(uint32_t at, unsigned n, uint32_t data) {
	if (n == 1) {
		X86P_WRITE8(at, (uint8_t) data);
	} else if (n == 2) {
		X86P_WRITE16(at, (uint16_t) data);
	} else {
		X86P_WRITE32(at, data);
	}
}
// A program at level 3 may ask to be stopped at an operand that isn't at a multiple of its size
static inline void x86eAlign_(uint32_t at, unsigned n) {
	if (x86.care & X86_ALIGNED && x86.flags & X86_AC && x86.cpl == 3 && at & (n - 1)) {
		x86pRaise_(X86E_AC, true, 0);
	}
}
static __attribute__((noinline)) uint32_t x86eCarefulLoad_(uint32_t at, unsigned n, bool user, bool watched) {
	if (watched) {
		x86eAlign_(at, n);
	}
	uint32_t const from = x86eMap_(at, false, user), left = 0x1000 - (at & 0xfff);
	uint32_t data;
	if (__builtin_expect(left < n, 0)) {
		uint32_t const then = x86eMap_(at + left, false, user);
		data = 0;
		for (unsigned i = 0; i < n; i++) {
			data |= (uint32_t) X86P_READ8(i < left ? from + i : then + i - left) << 8 * i;
		}
	} else {
		data = x86ePhysicalLoad_(from, n);
	}
	if (watched && x86.care & X86_WATCHED) {
		x86eWatch_(at, n, false);
	}
	return data;
}
static __attribute__((noinline)) void x86eCarefulStore_(uint32_t at, unsigned n, uint32_t data, bool user) {
	if (user) {
		x86eAlign_(at, n);
	}
	uint32_t const to = x86eMap_(at, true, user), left = 0x1000 - (at & 0xfff);
	if (__builtin_expect(left < n, 0)) {
		uint32_t const then = x86eMap_(at + left, true, user);
		for (unsigned i = 0; i < n; i++) {
			X86P_WRITE8(i < left ? to + i : then + i - left, (uint8_t) (data >> 8 * i));
		}
	} else {
		x86ePhysicalStore_(to, n, data);
	}
	if (x86.care & X86_WATCHED) {
		x86eWatch_(at, n, true);
	}
}
// By linear address: the program's, and the processor's own for its tables, which are a supervisor's at any level
static inline uint32_t x86eLoad_(uint32_t at, unsigned n) { return __builtin_expect(x86.care, 0) ? x86eCarefulLoad_(at, n, x86.cpl == 3, true) : x86ePhysicalLoad_(at, n); }
static inline void x86eStore_(uint32_t at, unsigned n, uint32_t data) {
	if (__builtin_expect(x86.care, 0)) {
		x86eCarefulStore_(at, n, data, x86.cpl == 3);
	} else {
		x86ePhysicalStore_(at, n, data);
	}
}
static uint32_t x86eOwnLoad_(uint32_t at, unsigned n) { return x86eCarefulLoad_(at, n, false, false); }
static void x86eOwnStore_(uint32_t at, unsigned n, uint32_t data) { x86eCarefulStore_(at, n, data, false); }

// Bytes that will be written, over a page's end or not
static void x86eMapAll_(uint32_t at, unsigned n, bool user) {
	x86eMap_(at, true, user);
	if ((at & 0xfff) + n > 0x1000) {
		x86eMap_((at + n) & 0xfffff000, true, user);
	}
}
// Whether it can be written, all but doing it
static inline void x86eReady_(unsigned segment, uint32_t offset, unsigned n, unsigned rights) {
	x86eCheck_(segment, offset, n, rights);
	if (__builtin_expect(x86.care, 0)) {
		x86eAlign_(x86.base[segment] + offset, n < 8 ? n : 8);
		x86eMapAll_(x86.base[segment] + offset, n, x86.cpl == 3);
	}
}
static inline uint32_t x86eRead_(unsigned segment, uint32_t offset, unsigned n) {
	x86eCheck_(segment, offset, n, X86_READABLE);
	return x86eLoad_(x86.base[segment] + offset, n);
}
static inline void x86eWrite_(unsigned segment, uint32_t offset, unsigned n, uint32_t data) {
	x86eCheck_(segment, offset, n, X86_WRITABLE);
	x86eStore_(x86.base[segment] + offset, n, data);
}

// The instructions' own bytes, which a machine may tell from the data: X86P_FETCH(address, n)
#ifndef X86P_FETCH
#define X86P_FETCH(at, n) x86ePhysicalLoad_(at, n)
#endif
static __attribute__((noinline)) uint32_t x86eCarefulFetch_(uint32_t at, unsigned n) {
	uint32_t const from = x86eMapCode_(at), left = 0x1000 - (at & 0xfff);
	if (__builtin_expect(left >= n, 1)) {
		return X86P_FETCH(from, n);
	}
	uint32_t const then = x86eMapCode_(at + left);
	uint32_t data = 0;
	for (unsigned i = 0; i < n; i++) {
		data |= (uint32_t) X86P_FETCH(i < left ? from + i : then + i - left, 1) << 8 * i;
	}
	return data;
}
static inline __attribute__((always_inline)) uint32_t x86eFetch_(unsigned n) {
	if (__builtin_expect(!x86eInside_(x86.limit[X86_CS], 0, x86.ip, n) || x86.ip - x86pFirst_ + n > X86E_LENGTH, 0)) {
		x86pRaise_(X86P_GP, true, 0);
	}
	uint32_t const at = x86.base[X86_CS] + x86.ip, data = __builtin_expect(x86.care, 0) ? x86eCarefulFetch_(at, n) : X86P_FETCH(at, n);
	x86.ip += n;
	return data;
}
static inline uint32_t x86eFetchSigned_(void) { return (uint32_t) (int32_t) (int8_t) x86eFetch_(1); }

// The stack, whose segment says how wide its pointer is
static inline uint32_t x86eSpan_(void) { return x86.rights[X86_SS] & X86_BIG ? 0xffffffff : 0xffff; }
static inline uint32_t x86eSp_(uint32_t more) { return (x86.r[X86_SP] + more) & x86eSpan_(); }
static inline void x86eSetSp_(uint32_t sp) { x86.r[X86_SP] = (x86.r[X86_SP] & ~x86eSpan_()) | (sp & x86eSpan_()); }
static inline void x86ePush_(uint32_t data, unsigned n) {
	uint32_t const sp = x86eSp_(-n);
	x86eWrite_(X86_SS, sp, n, data);
	x86eSetSp_(sp);
}
static inline uint32_t x86eTop_(uint32_t at, unsigned n) { return x86eRead_(X86_SS, x86eSp_(at), n); }
static inline void x86eDrop_(uint32_t bytes) { x86eSetSp_(x86.r[X86_SP] + bytes); }
// A selector is all that is moved, however wide its place
static inline void x86ePushSegment_(uint32_t selector, unsigned n) {
	uint32_t const sp = x86eSp_(-n);
	x86eWrite_(X86_SS, sp, 2, selector);
	x86eSetSp_(sp);
}
static void x86eRoom_(unsigned count, unsigned n) {
	for (unsigned i = 1; i <= count; i++) {
		x86eReady_(X86_SS, x86eSp_(-(i * n)), n, X86_WRITABLE);
	}
}

// --- Segments. (Real mode changes where one starts; its limit stays as protected mode left it)

static inline void x86eRealSegment_(unsigned segment, uint32_t selector) {
	x86.s[segment] = (uint16_t) selector;
	x86.base[segment] = (selector & 0xffff) << 4;
	if (segment == X86_CS) {
		x86.rights[X86_CS] = X86_READABLE | X86_WRITABLE | X86_CODE;
	}
}
static void x86eVirtualSegment_(unsigned segment, uint32_t selector) {
	x86eRealSegment_(segment, selector);
	x86.limit[segment] = 0xffff;
	x86.rights[segment] = X86_READABLE | X86_WRITABLE | X86_CODE;
}

// A descriptor, as its table has it: a segment's, or a gate's
struct X86eDescriptor {
	uint32_t at, base, limit, high;
	uint8_t access;
	bool wide;
};
struct X86eGate { uint32_t selector, offset; unsigned count, size; };
enum { X86E_WIDE = 8 };              // of a system one's type: the 80386's own

static struct X86eDescriptor x86eDescriptor_(uint32_t at) {
	uint32_t const low = x86eOwnLoad_(at, 4), high = x86eOwnLoad_(at + 4, 4), limit = (low & 0xffff) | (high & 0xf0000);
	return (struct X86eDescriptor) { .at = at, .base = low >> 16 | (high & 0xff) << 16 | (high & 0xff000000), .limit = high & 0x800000 ? limit << 12 | 0xfff : limit,
		.high = high, .access = (uint8_t) (high >> 8), .wide = high & 0x400000 };
}
static struct X86eGate x86eGateOf_(const struct X86eDescriptor* d) {
	uint32_t const low = x86eOwnLoad_(d->at, 4);
	bool const wide = d->access & X86E_WIDE;
	return (struct X86eGate) { .selector = low >> 16, .offset = (low & 0xffff) | (wide ? d->high & 0xffff0000 : 0), .count = d->high & 31, .size = wide ? 4 : 2 };
}
static bool x86eFind_(uint32_t selector, struct X86eDescriptor* d) {
	bool const local = selector & 4;
	if (!(selector & 0xfffc) || (selector | 7) > (local ? x86.ldtLimit : x86.gdtLimit)) {
		return false;
	}
	*d = x86eDescriptor_((local ? x86.ldt : x86.gdt) + (selector & 0xfff8));
	return true;
}
static struct X86eDescriptor x86eNeed_(uint32_t selector, unsigned vector, unsigned outside) {
	struct X86eDescriptor d;
	if (!x86eFind_(selector, &d)) {
		x86pRefuse_(vector, selector, outside);
	}
	return d;
}

static inline uint8_t x86eRights_(const struct X86eDescriptor* d) { return (uint8_t) (x86pRights_(d->access) | (d->wide ? X86_BIG : 0)); }
static void x86eCache_(unsigned segment, uint32_t selector, const struct X86eDescriptor* d) {
	if (!(d->access & X86P_ACCESSED)) {
		x86eOwnStore_(d->at + 5, 1, d->access | X86P_ACCESSED);
	}
	x86.s[segment] = (uint16_t) selector;
	x86.base[segment] = d->base;
	x86.limit[segment] = d->limit;
	x86.rights[segment] = x86eRights_(d);
}

// The checks for DS, ES, FS and GS, and for SS at a privilege level; vector is the fault for all but an absent segment
static void x86eDataSegment_(unsigned segment, uint32_t selector, unsigned vector, unsigned outside) {
	if (!(selector & 0xfffc)) {
		x86pNoSegment_(segment, selector);
		return;
	}
	struct X86eDescriptor const d = x86eNeed_(selector, vector, outside);
	unsigned const level = x86pLevel_(d.access);
	if (!x86pIsReadable_(d.access) || (!x86pIsOpen_(d.access) && (level < x86.cpl || level < (selector & 3)))) {
		x86pRefuse_(vector, selector, outside);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, outside);
	}
	x86eCache_(segment, selector, &d);
}
static struct X86eDescriptor x86eStackSegment_(uint32_t selector, unsigned level, unsigned vector, unsigned outside) {
	struct X86eDescriptor const d = x86eNeed_(selector, vector, outside);
	if ((selector & 3) != level || !x86pIsStack_(d.access) || x86pLevel_(d.access) != level) {
		x86pRefuse_(vector, selector, outside);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_SS, selector, outside);
	}
	return d;
}
// A segment register but CS is loaded
static void x86eSegment_(unsigned segment, uint32_t selector) {
	selector &= 0xffff;
	if (!x86eProtected_()) {
		x86eRealSegment_(segment, selector);
		return;
	}
	if (segment == X86_SS) {
		struct X86eDescriptor const d = x86eStackSegment_(selector, x86.cpl, X86P_GP, 0);
		x86eCache_(X86_SS, selector, &d);
	} else {
		x86eDataSegment_(segment, selector, X86P_GP, 0);
	}
	x86eClocksOf_(15, 6, 0);
}

static inline void x86eGo_(uint32_t ip) {
	ip &= x86eNow_.size == 2 ? 0xffff : 0xffffffff;
	if (ip > x86.limit[X86_CS]) {
		x86pRaise_(X86P_GP, true, 0);
	}
	x86.ip = ip;
}

// --- Registers and flags

static inline uint32_t x86eReg_(unsigned reg, unsigned n) { return n == 1 ? X86P_R8(reg) : n == 2 ? X86P_R16(reg) : x86.r[reg]; }
static inline void x86eSetReg_(unsigned reg, unsigned n, uint32_t data) {
	if (n == 1) {
		X86P_R8(reg) = (uint8_t) data;
	} else if (n == 2) {
		X86P_R16(reg) = (uint16_t) data;
	} else {
		x86.r[reg] = data;
	}
}

// ROL ROR RCL RCR SHL SHR SHL SAR, by a count of up to 31
static uint32_t x86eShift_(unsigned op, uint32_t a, unsigned count, unsigned n) {
	unsigned const bits = 8 * n, top = bits - 1;
	uint32_t const mask = x86pMask_(n);
	if (!count) {
		return a;
	}
	uint32_t r, carry;
	if (op < 2) {
		unsigned const turn = count & top, left = op ? (bits - turn) & top : turn;
		r = left ? (a << left | a >> (bits - left)) & mask : a;
		carry = op ? r >> top : r & 1;
		uint32_t const over = op ? (r >> top ^ r >> (top - 1)) & 1 : (r >> top) ^ carry;
		x86pFlags_(X86_CF | X86_OF, carry | over * X86_OF);
		return r;
	}
	if (op < 4) {
		// (Through the carry: a number of one bit more)
		uint64_t const all = (uint64_t) (x86.flags & X86_CF) << bits | a, whole = ((uint64_t) 2 << bits) - 1;
		unsigned const turn = count % (bits + 1), left = op & 1 ? bits + 1 - turn : turn;
		uint64_t const turned = turn ? (all << left | all >> (bits + 1 - left)) & whole : all;
		r = (uint32_t) turned & mask;
		carry = (uint32_t) (turned >> bits);
		uint32_t const over = op & 1 ? (r >> top ^ r >> (top - 1)) & 1 : (r >> top) ^ carry;
		x86pFlags_(X86_CF | X86_OF, carry | over * X86_OF);
		return r;
	}
	uint32_t over;
	// (A byte's carry after 16 or 24 is as after 8)
	bool const again = n == 1 && count > 8 && !(count & 7);
	if (!(op & 1)) {
		uint64_t const wide = (uint64_t) a << count;
		r = (uint32_t) wide & mask;
		carry = again ? a & 1 : (uint32_t) (wide >> bits) & 1;
		over = (r >> top) ^ carry;
	} else {
		int64_t const from = op == 5 ? (int64_t) a : n == 1 ? (int8_t) a : n == 2 ? (int16_t) a : (int32_t) a;
		r = (uint32_t) (from >> count) & mask;
		carry = again ? a >> top : (uint32_t) (from >> (count - 1)) & 1;
		over = (r >> top ^ (uint32_t) (from >> (count - 1)) >> top) & 1;
	}
	x86pFlags_(X86_ARITHMETIC, x86pSzp_(r, n) | X86_AF | carry | over * X86_OF);
	return r;
}

// SHLD and SHRD: a's place is filled from b
static uint32_t x86eShiftDouble_(bool right, uint32_t a, uint32_t b, unsigned count, unsigned n) {
	unsigned const bits = 8 * n, top = bits - 1;
	uint32_t const mask = x86pMask_(n);
	if (!count) {
		return a;
	}
	// (By more than 16 of a word, b comes in again behind itself)
	uint64_t const all = n == 4 ? (right ? (uint64_t) b << 32 | a : (uint64_t) a << 32 | b)
	                            : (right ? (uint64_t) b << 32 | b << 16 | a : (uint64_t) a << 32 | b << 16 | b);
	unsigned const whole = n == 4 ? 64 : 48;
	uint32_t const r = (uint32_t) (right ? all >> count : all >> (whole - bits - count)) & mask;
	uint32_t const before = (uint32_t) (right ? all >> (count - 1) : all >> (whole - bits - (count - 1))) & mask;
	uint32_t const carry = right ? before & 1 : before >> top;
	x86pFlags_(X86_ARITHMETIC, x86pSzp_(r, n) | X86_AF | carry | ((r ^ before) >> top & 1) * X86_OF);
	return r;
}

static void x86ePopFlags_(uint32_t value, unsigned n) {
	uint32_t mask = X86_ARITHMETIC | X86_TF | X86_DF | X86_NT;
	bool const guarded = x86.cr0 & X86_PE;
	mask |= (!guarded || x86.cpl <= x86pIopl_() ? X86_IF : 0) | (!guarded || !x86.cpl ? X86_IOPL : 0) | (n == 4 ? X86_RF | (x86eLater_() ? X86_AC : 0) | (x86ePentium_() ? X86_ID : 0) : 0);
	x86.flags = (x86.flags & ~mask & 0x3fffff) | (value & mask) | 2;
}

// --- Privilege

// What virtual-8086 mode leaves to the program that runs it, unless the I/O privilege level is 3
static inline void x86eVirtualTrust_(void) {
	if (x86.flags & X86_VM && x86pIopl_() < 3) {
		x86pRaise_(X86P_GP, true, 0);
	}
}
// But with the Pentium's extensions its interrupt flag is another one, and it goes on; so it may be at level 3 in protected mode
static inline bool x86eOwnFlag_(void) {
	return x86.cr4 & (X86_VME | X86_PVI) && x86.cr0 & X86_PE && x86.cpl == 3 && x86pIopl_() < 3 && x86.cr4 & (x86.flags & X86_VM ? X86_VME : X86_PVI);
}
static void x86eSetOwnFlag_(bool on) {
	if (on && x86.flags & X86_VIP) {
		x86pRaise_(X86P_GP, true, 0);    // (an interrupt was kept for when it is)
	}
	x86.flags = (x86.flags & ~(uint32_t) X86_VIF) | (on ? X86_VIF : 0);
}
// For what has flags on the stack, in virtual-8086 mode
static inline bool x86eOwnStack_(void) {
	if (x86.flags & X86_VM && x86eNow_.size == 2 && x86eOwnFlag_()) {
		return true;
	}
	x86eVirtualTrust_();
	return false;
}
static void x86eMayTake_(uint32_t flags) {
	if (flags & X86_TF || (flags & X86_IF && x86.flags & X86_VIP)) {
		x86pRaise_(X86P_GP, true, 0);
	}
}
// Flags from the most privileged level, for a program that then has an interrupt kept for it and wants it: that stops it at once
static inline void x86eBothFlags_(void) {
	if ((x86.flags & (X86_VIF | X86_VIP)) == (X86_VIF | X86_VIP) && x86eOwnFlag_()) {
		x86.trapped |= 4;
	}
}
// Whether ports may be used: by the I/O privilege level, or by the map in the task's state segment
static inline void x86ePort_(uint32_t port, unsigned n) {
	if (!(x86.cr0 & X86_PE) || (!(x86.flags & X86_VM) && x86.cpl <= x86pIopl_())) {
		return;
	}
	uint32_t at = 0;
	bool yes = x86.taskWide && x86.tssLimit >= 103;
	if (yes) {
		at = x86eOwnLoad_(x86.tss + 102, 2) + (port >> 3);
		yes = at < x86.tssLimit;         // (two bytes are read)
	}
	if (!yes || x86eOwnLoad_(x86.tss + at, 2) >> (port & 7) & ((1u << n) - 1)) {
		x86pRaise_(X86P_GP, true, 0);
	}
}

// (And how many more clocks they take than real mode's)
static inline int x86ePortTime_(void) { return !(x86.cr0 & X86_PE) ? 0 : x86.flags & X86_VM ? 12 : x86.cpl <= x86pIopl_() ? -3 : 14; }

// --- Tasks

static void x86eTask_(uint32_t selector, struct X86eDescriptor d, enum X86pSwitch how, unsigned outside) {
	bool const wide = d.access & X86E_WIDE, was = x86.taskWide;
	if (x86.tssLimit < (was ? 103u : 41u) || d.limit < (wide ? 103u : 43u)) {
		x86pRefuse_(X86P_TS, selector, outside);
	}
	// (Both have to be there: once it has begun it can't go back)
	x86eMapAll_(x86.tss, was ? 104 : 42, false);
	x86eMapAll_(d.base, wide ? 104 : 44, false);
	uint16_t const from = x86.tr;
	unsigned n = was ? 4 : 2;
	uint32_t at = x86.tss + (was ? 0x20 : 14);
	x86eOwnStore_(at, n, x86.ip);
	x86eOwnStore_(at + n, n, how == X86P_RETURN ? x86.flags & ~(uint32_t) X86_NT : x86.flags);
	for (unsigned i = 0; i < 8; i++) {
		x86eOwnStore_(at + (2 + i) * n, n, x86.r[i]);
	}
	for (unsigned i = 0; i < (was ? 6 : 4); i++) {
		x86eOwnStore_(at + (10 + i) * n, 2, x86.s[i]);
	}
	if (how != X86P_CALL) {
		uint32_t const access = x86.gdt + (from & 0xfff8) + 5;
		x86eOwnStore_(access, 1, x86eOwnLoad_(access, 1) & ~2u);
	}
	if (how != X86P_RETURN) {
		x86eOwnStore_(d.at + 5, 1, d.access | 2);
	}
	if (how == X86P_CALL) {
		x86eOwnStore_(d.base, 2, from);
	}
	x86.tr = (uint16_t) selector;
	x86.tss = d.base;
	x86.tssLimit = d.limit;
	x86.taskWide = wide;
	// The new one's, all read before its own page tables are used
	n = wide ? 4 : 2;
	at = d.base + (wide ? 0x20 : 14);
	uint32_t given[17];
	for (unsigned i = 0; i < 10; i++) {
		given[i] = x86eOwnLoad_(at + i * n, n);
	}
	for (unsigned i = 0; i < 7; i++) {
		given[10 + i] = wide || i < 4 ? x86eOwnLoad_(at + (10 + i) * n, 2) : i == 6 ? x86eOwnLoad_(at + 14 * n, 2) : 0;
	}
	bool const trap = wide && x86eOwnLoad_(d.base + 100, 2) & 1;
	if (wide && x86.cr0 & X86_PG) {
		uint32_t const cr3 = x86eOwnLoad_(d.base + 0x1c, 4);
		if (cr3 != x86.cr3) {
			x86.cr3 = cr3;
			x86eForgetPages_();
		}
	}
	x86.ip = x86pFirst_ = given[0];
	x86.flags = (given[1] & (wide ? x86eFlags_() : 0x7fd5)) | (how == X86P_CALL ? X86_NT : 0) | 2;
	for (unsigned i = 0; i < 8; i++) {
		x86.r[i] = wide ? given[2 + i] : 0xffff0000 | given[2 + i];
	}
	for (unsigned i = 0; i < 6; i++) {
		x86pNoSegment_(i, given[10 + i]);
	}
	x86.ldtr = (uint16_t) given[16];
	x86.ldtLimit = 0;
	x86.cr0 |= X86_TS;
	x86.dr[7] &= ~(uint32_t) 0x155;
	x86eCare_();
	x86.halted = 0;
	x86.trapped = 0;
	bool const virtual = x86.flags & X86_VM;
	x86.cpl = virtual ? 3 : x86.s[X86_CS] & 3;

	if (x86.ldtr & 0xfffc) {
		struct X86eDescriptor table;
		if (x86.ldtr & 4 || !x86eFind_(x86.ldtr, &table) || (table.access & 0x9f) != (X86P_PRESENT | X86P_LDT)) {
			x86pRefuse_(X86P_TS, x86.ldtr, outside);
		}
		x86.ldt = table.base;
		x86.ldtLimit = table.limit;
	}
	if (virtual) {
		for (unsigned i = 0; i < 6; i++) {
			x86eVirtualSegment_(i, x86.s[i]);
		}
	} else {
		struct X86eDescriptor const stack = x86eStackSegment_(x86.s[X86_SS], x86.cpl, X86P_TS, outside);
		x86eCache_(X86_SS, x86.s[X86_SS], &stack);
		uint16_t const cs = x86.s[X86_CS];
		struct X86eDescriptor const code = x86eNeed_(cs, X86P_TS, outside);
		if (!x86pIsCode_(code.access) || (x86pIsOpen_(code.access) ? x86pLevel_(code.access) > x86.cpl : x86pLevel_(code.access) != x86.cpl)) {
			x86pRefuse_(X86P_TS, cs, outside);
		}
		if (!(code.access & X86P_PRESENT)) {
			x86pRefuse_(X86P_NP, cs, outside);
		}
		x86eCache_(X86_CS, cs, &code);
		static uint8_t const others[] = { X86_DS, X86_ES, X86_FS, X86_GS };
		for (unsigned i = 0; i < sizeof(others); i++) {
			x86eDataSegment_(others[i], x86.s[others[i]], X86P_TS, outside);
		}
	}
	if (x86.ip > x86.limit[X86_CS]) {
		x86pRaise_(X86P_GP, true, outside);
	}
	if (trap) {
		x86.dr[6] |= 0x8000;
		x86.trapped = 2;
	}
}
// The same for what a task gate names
static void x86eTaskGate_(uint32_t selector, enum X86pSwitch how, unsigned vector, unsigned outside) {
	struct X86eDescriptor d;
	if (selector & 4 || !x86eFind_(selector, &d) || (d.access & 0x17) != X86P_TSS) {
		x86pRefuse_(vector, selector, outside);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, outside);
	}
	x86eTask_(selector, d, how, outside);
}

// --- Between privilege levels

struct X86eStack {
	uint32_t selector, sp;
	struct X86eDescriptor d;
};
// An inner level's stack, from the task's state segment, with room for so many pushes of n bytes
static struct X86eStack x86eInner_(unsigned level, unsigned count, unsigned n, unsigned outside) {
	unsigned const size = x86.taskWide ? 4 : 2;
	uint32_t const at = size + 2 * size * level;
	if (at + 2 * size - 1 > x86.tssLimit) {
		x86pRefuse_(X86P_TS, x86.tr, outside);
	}
	struct X86eStack s = { .sp = x86eOwnLoad_(x86.tss + at, size), .selector = x86eOwnLoad_(x86.tss + at + size, 2) };
	s.d = x86eStackSegment_(s.selector, level, X86P_TS, outside);
	uint32_t const span = s.d.wide ? 0xffffffff : 0xffff;
	for (unsigned i = 1; i <= count; i++) {
		uint32_t const offset = (s.sp - i * n) & span;
		if (!x86eInside_(s.d.limit, x86eRights_(&s.d), offset, n)) {
			x86pRefuse_(X86P_SS, s.selector, outside);
		}
		x86eMapAll_(s.d.base + offset, n, false);
	}
	return s;
}
static void x86eEnterInner_(const struct X86eStack* s, unsigned level) {
	x86eCache_(X86_SS, s->selector, &s->d);
	x86eSetSp_(s->sp);
	x86.cpl = (uint8_t) level;
}

// --- Interrupts and faults

static void x86eGate_(unsigned vector, uint32_t ip, enum X86pCause cause) {
	unsigned const outside = cause != X86P_SOFTWARE;
	uint32_t const entry = vector * 8 + 2, code = x86pFault_.code;
	if (vector * 8 + 7 > x86.idtLimit) {
		x86pRefuse_(X86P_GP, 0, entry | outside);
	}
	struct X86eDescriptor const gate = x86eDescriptor_(x86.idt + vector * 8);
	unsigned const type = gate.access & 0x1f, kind = type & 7;
	if (type != X86P_TASK_GATE && (type & 0x10 || kind < X86P_INTERRUPT_GATE)) {
		x86pRefuse_(X86P_GP, 0, entry | outside);
	}
	if (cause == X86P_SOFTWARE && x86pLevel_(gate.access) < x86.cpl) {
		x86pRefuse_(X86P_GP, 0, entry | outside);
	}
	if (!(gate.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, 0, entry | outside);
	}
	struct X86eGate const to = x86eGateOf_(&gate);
	if (type == X86P_TASK_GATE) {
		x86.ip = ip;
		x86eTaskGate_(to.selector, X86P_CALL, X86P_TS, outside);
		if (cause == X86P_CODED) {
			x86ePush_(code, x86.taskWide ? 4 : 2);
		}
		x86eClocksOf_(250, 213, 102);
		return;
	}
	struct X86eDescriptor const d = x86eNeed_(to.selector, X86P_GP, outside);
	unsigned const level = x86pLevel_(d.access), n = to.size;
	bool const virtual = x86.flags & X86_VM;
	if (!x86pIsCode_(d.access) || level > x86.cpl || (virtual && (level || x86pIsOpen_(d.access)))) {
		x86pRefuse_(X86P_GP, to.selector, outside);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, to.selector, outside);
	}
	bool const inner = !x86pIsOpen_(d.access) && level < x86.cpl;
	unsigned const coded = cause == X86P_CODED;
	struct X86eStack stack;
	if (inner) {
		stack = x86eInner_(level, (virtual ? 9 : 5) + coded, n, outside);
	} else {
		x86eRoom_(3 + coded, n);
	}
	if (to.offset > d.limit) {
		x86pRaise_(X86P_GP, true, outside);
	}
	uint32_t const cs = x86.s[X86_CS], flags = x86.flags, ss = x86.s[X86_SS], sp = x86.r[X86_SP];
	x86.flags &= ~(uint32_t) (X86_TF | X86_NT | X86_RF | X86_VM | (kind == X86P_INTERRUPT_GATE ? X86_IF : 0));
	if (inner) {
		x86eEnterInner_(&stack, level);
		if (virtual) {
			static uint8_t const others[] = { X86_GS, X86_FS, X86_DS, X86_ES };
			for (unsigned i = 0; i < sizeof(others); i++) {
				x86ePush_(x86.s[others[i]], n);
				x86pNoSegment_(others[i], 0);
			}
		}
		x86ePush_(ss, n);
		x86ePush_(sp, n);
	}
	x86ePush_(flags, n);
	x86ePush_(cs, n);
	x86ePush_(ip, n);
	if (coded) {
		x86ePush_(code, n);
	}
	x86eCache_(X86_CS, (to.selector & 0xfffc) | x86.cpl, &d);
	x86.ip = to.offset;
	x86eClocksOf_(virtual ? 82 : inner ? 62 : 22, virtual ? 56 : inner ? 45 : 18, virtual ? 54 : inner ? 42 : 25);
}

// (Real mode's part of an interrupt's clocks; x86eGate_ has protected mode's)
static inline unsigned x86eRealTime_(void) { return x86.cr0 & X86_PE ? 0 : 11; }
static void x86eInterrupt_(unsigned vector, uint32_t ip, enum X86pCause cause) {
	x86.trapped &= 2;                // (INT isn't followed by a single step)
	if (x86.cr0 & X86_PE) {
		x86eGate_(vector, ip, cause);
		return;
	}
	if (vector * 4 + 3 > x86.idtLimit) {
		x86pRaise_(X86P_DF, true, 0);
	}
	uint32_t const to = x86eOwnLoad_(x86.idt + vector * 4, 4);
	x86eRoom_(3, 2);
	x86ePush_(x86.flags, 2);
	x86ePush_(x86.s[X86_CS], 2);
	x86ePush_(ip, 2);
	x86pFlags_(X86_IF | X86_TF | X86_RF, 0);
	x86.ip = to & 0xffff;
	x86eRealSegment_(X86_CS, to >> 16);
}

// INT in virtual-8086 mode, which the map before the ports' in the task's state segment can leave to the program itself
static bool x86eOwnInterrupt_(uint32_t vector) {
	uint32_t const at = x86.tssLimit >= 103 ? x86eOwnLoad_(x86.tss + 102, 2) - 32 + vector / 8 : 0xffffffff;
	if (at > x86.tssLimit || x86eOwnLoad_(x86.tss + at, 1) >> (vector & 7) & 1) {
		return false;
	}
	bool const own = x86pIopl_() < 3;
	uint32_t const to = x86eOwnLoad_(vector * 4, 4);
	uint32_t const flags = own ? (x86.flags & ~(uint32_t) X86_IF) | X86_IOPL | (x86.flags & X86_VIF ? X86_IF : 0) : x86.flags & ~(uint32_t) (X86_IOPL | X86_NT);
	x86eRoom_(3, 2);
	x86ePush_(flags, 2);
	x86ePush_(x86.s[X86_CS], 2);
	x86ePush_(x86.ip, 2);
	x86.flags &= ~(uint32_t) (X86_TF | (own ? X86_VIF : X86_IF));
	x86.trapped &= 2;
	x86.ip = to & 0xffff;
	x86eVirtualSegment_(X86_CS, to >> 16);
	return true;
}

// After a longjmp: the fault, or the double fault that two make, or a stop
static bool x86eGrave_(unsigned vector) { return vector == X86P_DE || (vector >= X86P_TS && vector <= X86P_GP); }
static void x86eDeliver_(void) {
	static uint8_t depth, first;     // (0 again whenever one is delivered)
	unsigned const now = x86pFault_.vector;
	if (depth && first == X86P_DF) {
		depth = 0;
		x86.shut = x86.halted = 1;
		return;
	}
	if (depth && ((x86eGrave_(first) && x86eGrave_(now)) || (first == X86E_PF && (x86eGrave_(now) || now == X86E_PF)))) {
		x86pFault_.vector = X86P_DF;
		x86pFault_.coded = true;
		x86pFault_.code = 0;
	}
	depth = 1;
	first = x86pFault_.vector;
	x86.ip = x86pFirst_;
	x86.trapped = 0;
	x86.flags |= X86_RF;             // (as it is saved: the instruction is run again without stopping for its address)
	x86eClocksOf_(33, 26, x86eRealTime_() + (first == X86E_PF ? 40 : 0));
	x86.pipe = 0;
	x86eInterrupt_(first, x86pFirst_, x86pFault_.coded ? X86P_CODED : X86P_HARDWARE);
	depth = 0;
}

// --- Operands

struct X86eOperand {
	uint8_t reg, rm, segment;
	bool memory;
	uint32_t offset;
};

static inline struct X86eOperand x86eModRm_(void) {
	uint32_t const byte = x86eFetch_(1), mode = byte >> 6;
	x86eNow_.byte = (uint8_t) byte;
	struct X86eOperand o = { .reg = byte >> 3 & 7, .rm = byte & 7, .memory = mode != 3 };
	if (mode == 3) {
		return o;
	}
	uint32_t at = 0;
	unsigned segment = X86_DS;
	if (x86eNow_.reach == 0xffff) {
		switch (byte & 7) {
		case 0: at = x86.r[X86_BX] + x86.r[X86_SI]; break;
		case 1: at = x86.r[X86_BX] + x86.r[X86_DI]; break;
		case 2: at = x86.r[X86_BP] + x86.r[X86_SI]; segment = X86_SS; break;
		case 3: at = x86.r[X86_BP] + x86.r[X86_DI]; segment = X86_SS; break;
		case 4: at = x86.r[X86_SI]; break;
		case 5: at = x86.r[X86_DI]; break;
		case 6: at = mode ? x86.r[X86_BP] : x86eFetch_(2); segment = mode ? X86_SS : X86_DS; break;
		default: at = x86.r[X86_BX]; break;
		}
		at += !mode ? 0 : mode == 1 ? x86eFetchSigned_() : x86eFetch_(2);
		at &= 0xffff;
	} else {
		unsigned base = byte & 7;
		if (base == 4) {
			uint32_t const sib = x86eFetch_(1), index = sib >> 3 & 7;
			x86eNow_.sib = (uint8_t) sib;
			base = sib & 7;
			if (index != 4) {
				at = x86.r[index] << (sib >> 6);
			}
			if (base != 5 || mode) {
				// (With no index it's the base that is multiplied, in the 80386)
				at += x86.r[base] << (index == 4 && !x86eLater_() ? sib >> 6 : 0);
			}
		} else if (base != 5 || mode) {
			at = x86.r[base];
		}
		if (base == 5 && !mode) {
			at += x86eFetch_(4);
		} else {
			segment = base == X86_SP || base == X86_BP ? X86_SS : X86_DS;
			at += !mode ? 0 : mode == 1 ? x86eFetchSigned_() : x86eFetch_(4);
		}
	}
	o.offset = at;
	o.segment = x86eNow_.over >= 0 ? (uint8_t) x86eNow_.over : (uint8_t) segment;
	return o;
}
static inline uint32_t x86eGet_(const struct X86eOperand* o, unsigned n) { return o->memory ? x86eRead_(o->segment, o->offset, n) : x86eReg_(o->rm, n); }
static inline void x86ePut_(const struct X86eOperand* o, unsigned n, uint32_t data) {
	if (o->memory) {
		x86eWrite_(o->segment, o->offset, n, data);
	} else {
		x86eSetReg_(o->rm, n, data);
	}
}
// The same for what will be written back: that is found out before the flags change
static inline uint32_t x86eModify_(const struct X86eOperand* o, unsigned n) {
	if (o->memory) {
		x86eReady_(o->segment, o->offset, n, X86_READABLE | X86_WRITABLE);
	}
	return x86eGet_(o, n);
}
static inline void x86eTime_(const struct X86eOperand* o, unsigned reg, unsigned memory, unsigned laterReg, unsigned laterMemory) {
	x86eClocks_(o->memory ? memory : reg, o->memory ? laterMemory : laterReg);
}

// --- The longer instructions

static unsigned x86eMultiplyTime_(uint32_t by, bool isSigned, unsigned n) {
	// (It ends when what is left of the multiplier is all the same)
	uint32_t const size = isSigned && by >> (8 * n - 1) ? ~by & x86pMask_(n) : by;
	unsigned const bits = size ? 32u - (unsigned) __builtin_clz(size) : 0;
	return (x86eLater_() ? 10 : 6) + (bits < 3 ? 3 : bits);
}
// Its flags are those of the addition in its last step, which is made whether that bit of the multiplier asks for it or not
static void x86eMultiplyFlags_(uint32_t a, uint32_t by, bool isSigned, unsigned n, bool fits) {
	unsigned const bits = 8 * n, spare = 64 - bits;
	bool const minus = isSigned && by >> (bits - 1);
	int64_t const add = isSigned ? (int64_t) ((uint64_t) a << spare) >> spare : (int64_t) a;
	uint32_t const size = minus ? -by & x86pMask_(n) : by, steps = 32u - (unsigned) __builtin_clz(size | (minus ? 8 : 4));
	// (What the steps before it have made, at their place: all of the product but the last step's)
	int64_t const before = (int64_t) (size & ((1u << (steps - 1)) - 1)) * (minus ? -add : add) >> (steps - 1);
	if (minus) {
		x86pSub_((uint32_t) before & x86pMask_(n), a, 0, n);
	} else {
		x86pAdd_((uint32_t) before & x86pMask_(n), a, 0, n);
	}
	x86pFlags_(X86_CF | X86_OF, fits ? 0 : X86_CF | X86_OF);
}
static void x86eMultiply_(uint32_t b, bool isSigned, unsigned n) {
	uint32_t const a = x86eReg_(X86_AX, n), mask = x86pMask_(n);
	unsigned const bits = 8 * n;
	uint64_t const product = !isSigned ? (uint64_t) a * b
		: (uint64_t) (((int64_t) ((uint64_t) a << (64 - bits)) >> (64 - bits)) * ((int64_t) ((uint64_t) b << (64 - bits)) >> (64 - bits)));
	uint32_t const low = (uint32_t) product & mask, high = (uint32_t) (product >> bits) & mask;
	if (n == 1) {
		X86P_R16(X86_AX) = (uint16_t) product;
	} else {
		x86eSetReg_(X86_AX, n, low);
		x86eSetReg_(X86_DX, n, high);
	}
	bool const fits = high == (isSigned && low >> (bits - 1) ? mask : 0);
	x86eMultiplyFlags_(a, b, isSigned, n, fits);
}
static uint32_t x86eMultiplyShort_(uint32_t a, uint32_t b, unsigned n) {
	int64_t const product = n == 2 ? (int64_t) (int16_t) a * (int16_t) b : (int64_t) (int32_t) a * (int32_t) b;
	bool const fits = product == (n == 2 ? (int16_t) product : (int32_t) product);
	x86eMultiplyFlags_(a & x86pMask_(n), b & x86pMask_(n), true, n, fits);
	return (uint32_t) product & x86pMask_(n);
}

static void x86eDivide_(uint32_t b, bool isSigned, unsigned n) {
	unsigned const bits = 8 * n;
	uint32_t const mask = x86pMask_(n);
	uint64_t const a = n == 1 ? X86P_R16(X86_AX) : (uint64_t) x86eReg_(X86_DX, n) << bits | x86eReg_(X86_AX, n);
	uint32_t quotient, rest;
	if (!isSigned) {
		if (a >> bits >= b) {
			x86pRaise_(X86P_DE, false, 0);
		}
		quotient = (uint32_t) (a / b);
		rest = (uint32_t) (a % b);
		// (The flags are its last trial's)
		x86pSub_((uint32_t) ((a >> 1) % b << 1 | (a & 1)) & mask, b, 0, n);
	} else {
		unsigned const spare = 64 - 2 * bits;
		int64_t const over = (int64_t) (a << spare) >> spare, by = (int64_t) ((uint64_t) b << (64 - bits)) >> (64 - bits);
		bool const possible = by && !(by == -1 && over == INT64_MIN);
		int64_t const limit = (int64_t) 1 << (bits - 1);
		int64_t q = possible ? over / by : limit, left = possible ? over % by : 0;
		if (by && q < -limit) {
			// Its first step loses a bit, so some quotients that are too large come out as the least there is
			uint64_t const d = (uint64_t) (by < 0 ? -by : by), size = over < 0 ? -(uint64_t) over : (uint64_t) over, gone = (uint64_t) limit * ((uint64_t) limit + d);
			if (size >= gone + (over < 0) && size - gone < d) {
				q = -limit;
				left = over < 0 ? -(int64_t) (size - gone) : (int64_t) (size - gone);
			}
		}
		if (q < -limit || q >= limit) {
			x86pRaise_(X86P_DE, false, 0);
		}
		quotient = (uint32_t) q & mask;
		rest = (uint32_t) left & mask;
		// (The flags are those of taking the divisor off once more, a negative number's from a whole one when nothing is left)
		uint32_t const from = over < 0 && !left ? (uint32_t) (by < 0 ? by : -by) & mask : rest;
		if ((over < 0) == (by < 0)) {
			x86pSub_(from, b, 0, n);
		} else {
			x86pAdd_(from, b, 0, n);
		}
	}
	if (n == 1) {
		X86P_R16(X86_AX) = (uint16_t) (rest << 8 | quotient);
	} else {
		x86eSetReg_(X86_AX, n, quotient);
		x86eSetReg_(X86_DX, n, rest);
	}
}

// The string instructions, by their opcodes. A fault or an interrupt between two of a repeated one's rounds leaves it to go on
static void x86eString_(uint8_t op, unsigned repeat) {
	unsigned const n = op & 1 ? x86eNow_.size : 1, from = x86eNow_.over >= 0 ? (unsigned) x86eNow_.over : X86_DS;
	uint32_t const by = x86.flags & X86_DF ? -n : n, reach = x86eNow_.reach;
	static uint8_t const alone[16] = { 15, 15, 14, 14, 8, 8, 10, 10, 0, 0, 5, 5, 5, 5, 8, 8 }, each[16] = { 6, 6, 5, 5, 4, 4, 9, 9, 0, 0, 5, 5, 6, 6, 8, 8 };
	static uint8_t const later[16] = { 17, 17, 17, 17, 7, 7, 8, 8, 0, 0, 5, 5, 5, 5, 6, 6 }, eachLater[16] = { 8, 8, 5, 5, 3, 3, 7, 7, 0, 0, 4, 4, 4, 4, 5, 5 };
	unsigned const kind = op >= 0xa4 ? op & 15 : op - 0x6cu;   // (0 to 3: INS and OUTS)
	bool const compares = (op & 0xf6) == 0xa6;
	if (op < 0x70) {
		x86ePort_(X86P_R16(X86_DX), n);
	}
	#define X86E_MOVE(reg) (x86.r[reg] = (x86.r[reg] & ~reach) | ((x86.r[reg] + by) & reach))
	bool const some = x86.r[X86_CX] & reach;
	static uint8_t const pentium[16] = { 9, 9, 13, 13, 4, 4, 5, 5, 0, 0, 3, 3, 2, 2, 4, 4 }, begins[16] = { 11, 11, 13, 13, 13, 13, 8, 8, 0, 0, 9, 9, 7, 7, 8, 8 }, eachPentium[16] = { 3, 3, 4, 4, 1, 1, 4, 4, 0, 0, 1, 1, 3, 3, 4, 4 };
	x86eNow_.repeats = repeat;
	x86eOwn_(!repeat ? pentium[kind] + (kind < 4 ? x86ePortTime_() : 0) : kind < 4 ? begins[kind] + x86ePortTime_() : !some ? (kind < 6 || kind == 10 || kind == 11 ? 6 : 7) : begins[kind] + (compares && repeat == 0xf2));
	if (repeat) {
		x86eClocks_(op < 0x70 ? 12 : 5, !(x86.r[X86_CX] & reach) ? 5 : op < 0x6e ? 16 : op < 0x70 ? 17 : (op & 0xfe) == 0xa4 ? 12 : 7);
		if (!(x86.r[X86_CX] & reach)) {
			return;
		}
	} else {
		x86eClocks_(alone[kind], later[kind]);
	}
	for (;;) {
		uint32_t const si = x86.r[X86_SI] & reach, di = x86.r[X86_DI] & reach;
		switch (op & 0xfe) {
		case 0x6c: {
			x86eReady_(X86_ES, di, n, X86_WRITABLE);
			uint16_t const port = X86P_R16(X86_DX);
			x86eWrite_(X86_ES, di, n, n == 1 ? X86P_IN8(port) : n == 2 ? X86P_IN16(port) : X86P_IN32(port));
			X86E_MOVE(X86_DI);
			break;
		}
		case 0x6e: {
			uint32_t const data = x86eRead_(from, si, n);
			uint16_t const port = X86P_R16(X86_DX);
			if (n == 1) {
				X86P_OUT8(port, (uint8_t) data);
			} else if (n == 2) {
				X86P_OUT16(port, (uint16_t) data);
			} else {
				X86P_OUT32(port, data);
			}
			X86E_MOVE(X86_SI);
			break;
		}
		case 0xa4:
			x86eWrite_(X86_ES, di, n, x86eRead_(from, si, n));
			X86E_MOVE(X86_SI);
			X86E_MOVE(X86_DI);
			break;
		case 0xa6: {
			uint32_t const a = x86eRead_(from, si, n);
			x86pSub_(a, x86eRead_(X86_ES, di, n), 0, n);
			X86E_MOVE(X86_SI);
			X86E_MOVE(X86_DI);
			break;
		}
		case 0xaa:
			x86eWrite_(X86_ES, di, n, x86eReg_(X86_AX, n));
			X86E_MOVE(X86_DI);
			break;
		case 0xac:
			x86eSetReg_(X86_AX, n, x86eRead_(from, si, n));
			X86E_MOVE(X86_SI);
			break;
		default:
			x86pSub_(x86eReg_(X86_AX, n), x86eRead_(X86_ES, di, n), 0, n);
			X86E_MOVE(X86_DI);
			break;
		}
		if (!repeat) {
			return;
		}
		uint32_t const count = (x86.r[X86_CX] - 1) & reach;
		x86.r[X86_CX] = (x86.r[X86_CX] & ~reach) | count;
		x86eClocksOf_(each[kind], eachLater[kind], eachPentium[kind]);
		if (!count || (compares && !(x86.flags & X86_ZF) == (repeat == 0xf3))) {
			return;
		}
		if (x86.nmi || (x86.irq && x86.flags & X86_IF) || !(X86P_MORE)) {
			x86.ip = x86pFirst_;         // (it starts again, prefixes and all)
			x86.flags |= x86eNow_.resumed ? X86_RF : 0;
			return;
		}
	}
	#undef X86E_MOVE
}

// A far jump, or a call: to code, through a gate, or to a task
static void x86eFar_(uint32_t selector, uint32_t ip, bool call) {
	unsigned n = x86eNow_.size;
	if (!x86eProtected_()) {
		if (ip > x86.limit[X86_CS]) {
			x86pRaise_(X86P_GP, true, 0);
		}
		if (call) {
			x86eRoom_(2, n);
			x86ePush_(x86.s[X86_CS], n);
			x86ePush_(x86.ip, n);
		}
		x86eRealSegment_(X86_CS, selector);
		x86.ip = ip;
		return;
	}
	struct X86eDescriptor d = x86eNeed_(selector, X86P_GP, 0);
	unsigned const type = d.access & 0x1f, asked = selector & 3;
	unsigned level = x86pLevel_(d.access), words = 0;
	bool inner = false;
	if (type & X86P_SEGMENT) {
		if (!x86pIsCode_(d.access) || (x86pIsOpen_(d.access) ? level > x86.cpl : level != x86.cpl || asked > x86.cpl)) {
			x86pRefuse_(X86P_GP, selector, 0);
		}
		x86eClocksOf_(call ? 17 : 15, 2, 0);
	} else {
		bool const task = (type & 7) == X86P_TSS, through = (type & 7) == X86P_CALL_GATE;
		if ((!task && !through && type != X86P_TASK_GATE) || level < x86.cpl || level < asked) {
			x86pRefuse_(X86P_GP, selector, 0);
		}
		if (!(d.access & X86P_PRESENT)) {
			x86pRefuse_(X86P_NP, selector, 0);
		}
		if (task) {
			x86eTask_(selector, d, call ? X86P_CALL : X86P_JUMP, 0);
			x86eClocksOf_(280, call ? 181 : 187, 101);
			return;
		}
		struct X86eGate const gate = x86eGateOf_(&d);
		if (!through) {
			x86eTaskGate_(gate.selector, call ? X86P_CALL : X86P_JUMP, X86P_GP, 0);
			x86eClocksOf_(290, call ? 182 : 188, 102);
			return;
		}
		selector = gate.selector;
		words = gate.count;
		ip = gate.offset;
		n = gate.size;
		d = x86eNeed_(selector, X86P_GP, 0);
		level = x86pLevel_(d.access);
		if (!x86pIsCode_(d.access) || level > x86.cpl || (!call && !x86pIsOpen_(d.access) && level != x86.cpl)) {
			x86pRefuse_(X86P_GP, selector, 0);
		}
		inner = call && !x86pIsOpen_(d.access) && level < x86.cpl;
		x86eClocksOf_(inner ? 69 + (words ? 8 + 4 * words : 0) : call ? 35 : 33, inner ? 51 + (words ? 8 + 4 * words : 0) : call ? 17 : 15, inner ? 40 + (words ? 1 + 2 * words : 0) : call ? 18 : 15);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, 0);
	}
	uint32_t const cs = x86.s[X86_CS], back = x86.ip;
	if (inner) {
		uint32_t given[31];
		struct X86eStack const stack = x86eInner_(level, words + 4, n, 0);
		for (unsigned i = 0; i < words; i++) {
			given[i] = x86eTop_(i * n, n);
		}
		if (ip > d.limit) {
			x86pRaise_(X86P_GP, true, 0);
		}
		uint32_t const ss = x86.s[X86_SS], sp = x86.r[X86_SP];
		x86eEnterInner_(&stack, level);
		x86ePush_(ss, n);
		x86ePush_(sp, n);
		while (words) {
			x86ePush_(given[--words], n);
		}
	} else {
		if (call) {
			x86eRoom_(2, n);
		}
		if (ip > d.limit) {
			x86pRaise_(X86P_GP, true, 0);
		}
	}
	if (call) {
		x86ePush_(cs, n);
		x86ePush_(back, n);
	}
	x86eCache_(X86_CS, (selector & 0xfffc) | x86.cpl, &d);
	x86.ip = ip;
}

// RETF, letting go of more bytes, and IRET
static void x86eReturnFar_(uint32_t more, bool interrupt) {
	unsigned const n = x86eNow_.size, words = interrupt ? 3 : 2;
	uint32_t const ip = x86eTop_(0, n), selector = x86eTop_(n, n) & 0xffff, flags = interrupt ? x86eTop_(2 * n, n) : 0;
	if (!x86eProtected_()) {
		x86eGo_(ip);
		x86eRealSegment_(X86_CS, selector);
		x86eDrop_(words * n + more);
		if (interrupt) {
			x86ePopFlags_(flags, n);
		}
		return;
	}
	if (interrupt && n == 4 && flags & X86_VM && !x86.cpl) {
		// To virtual-8086 mode, whose segments are all on the stack
		uint32_t given[6];
		for (unsigned i = 0; i < 6; i++) {
			given[i] = x86eTop_((3 + i) * 4, 4);
		}
		if (ip > 0xffff) {
			x86pRaise_(X86P_GP, true, 0);
		}
		x86.flags = (flags & x86eFlags_()) | 2;
		x86.cpl = 3;
		x86.ip = ip;
		static uint8_t const order[] = { X86_SS, X86_ES, X86_DS, X86_FS, X86_GS };
		x86eVirtualSegment_(X86_CS, selector);
		for (unsigned i = 0; i < sizeof(order); i++) {
			x86eVirtualSegment_(order[i], given[1 + i]);
		}
		x86.r[X86_SP] = given[0];
		x86eBothFlags_();
		x86eClocksOf_(38, 0, 17);
		return;
	}
	unsigned const level = selector & 3;
	if (level < x86.cpl) {
		x86pRefuse_(X86P_GP, selector, 0);
	}
	struct X86eDescriptor const d = x86eNeed_(selector, X86P_GP, 0);
	if (!x86pIsCode_(d.access) || (x86pIsOpen_(d.access) ? x86pLevel_(d.access) > level : x86pLevel_(d.access) != level)) {
		x86pRefuse_(X86P_GP, selector, 0);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, 0);
	}
	bool const outer = level > x86.cpl;
	struct X86eStack stack = { 0 };
	if (outer) {
		stack.sp = x86eTop_(words * n + more, n);
		stack.selector = x86eTop_((words + 1) * n + more, n) & 0xffff;
		stack.d = x86eStackSegment_(stack.selector, level, X86P_GP, 0);
	}
	if (ip > d.limit) {
		x86pRaise_(X86P_GP, true, 0);
	}
	if (interrupt) {
		x86ePopFlags_(flags, n);
		if (n == 4 && !x86.cpl && x86ePentium_()) {
			x86.flags = (x86.flags & ~(uint32_t) (X86_VIF | X86_VIP)) | (flags & (X86_VIF | X86_VIP));
		}
	}
	x86eCache_(X86_CS, selector, &d);
	x86.ip = ip;
	x86.cpl = (uint8_t) level;
	if (interrupt) {
		x86eBothFlags_();
	}
	if (!outer) {
		x86eDrop_(words * n + more);
		x86eClocksOf_(16, interrupt ? 5 : 4, 0);
		return;
	}
	x86eCache_(X86_SS, stack.selector, &stack.d);
	if (n == 4 || stack.d.wide) {
		x86.r[X86_SP] = stack.sp;
	} else {
		X86P_R16(X86_SP) = (uint16_t) stack.sp;
	}
	x86eDrop_(more);
	static uint8_t const others[] = { X86_ES, X86_DS, X86_FS, X86_GS };
	for (unsigned i = 0; i < sizeof(others); i++) {
		unsigned const rights = x86.rights[others[i]];
		if (!(rights & X86_CONFORMING) && (rights / X86_LEVEL & 3) < level) {
			x86pNoSegment_(others[i], 0);
		}
	}
	x86eClocksOf_(interrupt ? 60 : 50, interrupt ? 21 : 22, interrupt ? 17 : 19);
}
static void x86eReturnInterrupt_(void) {
	if (x86eOwnStack_()) {
		uint32_t const flags = x86eTop_(4, 2);
		x86eMayTake_(flags);
		x86eReturnFar_(0, true);
		x86eSetOwnFlag_(flags & X86_IF);
		return;
	}
	if (!x86eProtected_() || !(x86.flags & X86_NT)) {
		x86eReturnFar_(0, true);
		return;
	}
	uint32_t const selector = x86eOwnLoad_(x86.tss, 2);
	struct X86eDescriptor d;
	if (selector & 4 || !x86eFind_(selector, &d) || (d.access & 0x17) != X86P_BUSY_TSS) {
		x86pRefuse_(X86P_TS, selector, 0);
	}
	if (!(d.access & X86P_PRESENT)) {
		x86pRefuse_(X86P_NP, selector, 0);
	}
	x86eTask_(selector, d, X86P_RETURN, 0);
	x86eClocksOf_(250, 179, 85);
}

// Whether the selector's descriptor may be looked at from here
static bool x86eVisible_(uint32_t selector, struct X86eDescriptor* d) {
	return x86eFind_(selector, d) && (x86pIsOpen_(d->access) || (x86pLevel_(d->access) >= x86.cpl && x86pLevel_(d->access) >= (selector & 3)));
}

// SLDT STR LLDT LTR VERR VERW
static void x86eGroup6_(void) {
	struct X86eOperand const o = x86eModRm_();
	if (o.reg > 5) {
		x86pUndefined_();
	}
	if (o.reg < 2) {
		x86ePut_(&o, o.memory ? 2 : x86eNow_.size, o.reg ? x86.tr : x86.ldtr);
		x86eClocks_(2, 2 + o.memory);
		return;
	}
	if (o.reg < 4) {
		x86pPrivileged_();
	}
	uint32_t const selector = x86eGet_(&o, 2);
	struct X86eDescriptor d;
	if (o.reg > 3) {
		x86pZero_(x86eVisible_(selector, &d) && (o.reg == 4 ? x86pIsReadable_(d.access) : x86pIsStack_(d.access)));
		x86eTime_(&o, o.reg == 4 ? 10 : 15, o.reg == 4 ? 11 : 16, 11, 11);
		return;
	}
	x86eTime_(&o, o.reg == 2 ? 20 : 23, o.reg == 2 ? 24 : 27, o.reg == 2 ? 11 : 20, o.reg == 2 ? 11 : 20);
	if (o.reg == 2 && !(selector & 0xfffc)) {
		x86.ldtr = (uint16_t) selector;
		x86.ldtLimit = 0;
		return;
	}
	if (selector & 4 || !x86eFind_(selector, &d) || (o.reg == 2 ? (d.access & 0x1f) != X86P_LDT : (d.access & 0x17) != X86P_TSS)) {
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
		x86eOwnStore_(d.at + 5, 1, d.access | 2);
		x86.tr = (uint16_t) selector;
		x86.tss = d.base;
		x86.tssLimit = d.limit;
		x86.taskWide = (d.access & X86E_WIDE) != 0;
	}
}
// LAR and LSL
static void x86eLook_(bool limit) {
	struct X86eOperand const o = x86eModRm_();
	uint32_t const selector = x86eGet_(&o, 2);
	struct X86eDescriptor d;
	bool yes = x86eVisible_(selector, &d);
	if (yes && !(d.access & X86P_SEGMENT)) {
		// (By type: the state segments and tables, and for LAR the gates)
		yes = (limit ? 0x0a0e : 0xdafe) >> (d.access & 15) & 1;
	}
	if (yes) {
		x86eSetReg_(o.reg, x86eNow_.size, limit ? d.limit : d.high & 0x00f0ff00);
	}
	x86pZero_(yes);
	x86eTime_(&o, limit ? 20 : 15, limit ? 21 : 16, limit ? 10 : 11, limit ? 10 : 11);
}
static void x86eAdjustLevel_(void) {
	if (!x86eProtected_()) {
		x86pUndefined_();
	}
	struct X86eOperand const o = x86eModRm_();
	uint32_t const a = x86eGet_(&o, 2), level = X86P_R16(o.reg) & 3;
	bool const raise = (a & 3) < level;
	if (raise) {
		x86ePut_(&o, 2, (a & 0xfffc) | level);
	}
	x86pZero_(raise);
	x86eTime_(&o, 20, 21, 9, 9);
}

static void x86eGroup3_(unsigned n) {
	struct X86eOperand const o = x86eModRm_();
	switch (o.reg) {
	case 0: case 1: {
		uint32_t const b = x86eFetch_(n);
		x86pLogic_(x86eGet_(&o, n) & b, n);
		x86eTime_(&o, 2, 5, 1, 2);
		break;
	}
	case 2: x86ePut_(&o, n, ~x86eModify_(&o, n)); x86eTime_(&o, 2, 6, 1, 3); break;
	case 3: {
		uint32_t const a = x86eModify_(&o, n);
		x86ePut_(&o, n, x86pSub_(0, a, 0, n));
		x86eTime_(&o, 2, 6, 1, 3);
		break;
	}
	case 4: case 5: {
		uint32_t const by = x86eGet_(&o, n);
		x86eClocks_(x86eMultiplyTime_(by, o.reg & 1, n) + (o.memory ? 3 : 0), x86eMultiplyTime_(by, o.reg & 1, n));
		x86eMultiply_(by, o.reg & 1, n);
		break;
	}
	default: {
		uint32_t const by = x86eGet_(&o, n);
		x86eClocks_((n == 1 ? 14 : n == 2 ? 22 : 38) + (o.reg & 1 ? 5 : 0) + (o.memory ? 3 : 0), (n == 1 ? 16 : n == 2 ? 24 : 40) + (o.reg & 1 ? 3 + o.memory : 0));
		x86eDivide_(by, o.reg & 1, n);
		break;
	}
	}
}

static void x86eGroup5_(unsigned n) {
	struct X86eOperand const o = x86eModRm_();
	unsigned const size = x86eNow_.size;
	if ((n == 1 && o.reg > 1) || o.reg == 7 || (!o.memory && (o.reg == 3 || o.reg == 5))) {
		x86pUndefined_();
	}
	switch (o.reg) {
	case 0: case 1: {
		uint32_t const a = x86eModify_(&o, n);
		x86ePut_(&o, n, x86pStep_(a, o.reg, n));
		x86eTime_(&o, 2, 6, 1, 3);
		break;
	}
	case 2: {
		uint32_t const to = x86eGet_(&o, size);
		if (to > x86.limit[X86_CS]) {
			x86pRaise_(X86P_GP, true, 0);
		}
		x86ePush_(x86.ip, size);
		x86eGo_(to);
		x86eTime_(&o, 9, 12, 5, 5);
		break;
	}
	case 4: x86eGo_(x86eGet_(&o, size)); x86eTime_(&o, 9, 12, 5, 5); break;
	case 6: x86ePush_(x86eGet_(&o, size), size); x86eTime_(&o, 2, 5, 4, 4); break;
	default: {
		uint32_t const ip = x86eGet_(&o, size), selector = x86eRead_(o.segment, (o.offset + size) & x86eNow_.reach, 2);
		x86eFar_(selector, ip, o.reg == 3);
		x86eClocks_(o.reg == 3 ? 24 : 45, o.reg == 3 ? 17 : 13);
		break;
	}
	}
}

static void x86eEnter_(void) {
	unsigned const n = x86eNow_.size;
	uint32_t const size = x86eFetch_(2), level = x86eFetch_(1) & 31, span = x86eSpan_();
	uint32_t at = x86eSp_(-n), bp = x86.r[X86_BP];
	x86eWrite_(X86_SS, at, n, bp);
	uint32_t const frame = at;
	for (uint32_t i = 1; i < level; i++) {
		bp -= n;
		at = (at - n) & span;
		x86eWrite_(X86_SS, at, n, x86eRead_(X86_SS, bp & span, n));
	}
	if (level) {
		at = (at - n) & span;
		x86eWrite_(X86_SS, at, n, (x86.r[X86_SP] & ~span) | frame);
	}
	// (Its page has to be one that can be written where the pointer ends, too)
	if (x86.care & X86_PAGED) {
		x86eMapAll_(x86.base[X86_SS] + ((at - size) & span), n, x86.cpl == 3);
	}
	x86eSetReg_(X86_BP, n, (x86.r[X86_SP] & ~span) | frame);
	x86eSetSp_(at - size);
	x86eOwn_(level < 2 ? 11 + 4 * (int) level : 15 + 2 * (int) level);
	x86eClocks_(level == 0 ? 10 : level == 1 ? 12 : 11 + 4 * level, level == 0 ? 14 : level == 1 ? 17 : 17 + 3 * level);
}

// BT BTS BTR BTC. The bit may be anywhere around a memory operand when a register says which
static void x86eBit_(const struct X86eOperand* given, unsigned op, uint32_t bit, bool far) {
	unsigned const n = x86eNow_.size, bits = 8 * n;
	struct X86eOperand o = *given;
	if (far && o.memory) {
		int32_t const at = n == 2 ? (int16_t) bit : (int32_t) bit;
		o.offset = (o.offset + (uint32_t) (at >> (n == 2 ? 4 : 5)) * n) & x86eNow_.reach;
	}
	bit &= bits - 1;
	uint32_t const a = op ? x86eModify_(&o, n) : x86eGet_(&o, n), mask = 1u << bit;
	// (The overflow is that of a rotation by as much)
	x86pFlags_(X86_CF | X86_OF, (a & mask ? X86_CF : 0) | ((a >> ((bit - 1) & (bits - 1)) ^ a >> ((bit - 2) & (bits - 1))) & 1) * X86_OF);
	if (op) {
		x86ePut_(&o, n, op == 1 ? a | mask : op == 2 ? a & ~mask : a ^ mask);
	}
	x86eTime_(&o, op ? 6 : 3, (op ? 8 : 6) + (far ? 5 + !op : 0), op ? 6 : 3, (op ? 8 : 3) + (far ? 5 : 0));
}

#include "x86f.inc"
#include "x86m.inc"

// What the processor says of itself: a Pentium at more than 66 MHz or one with MMX, by its stepping, and what it has
static void x86eIdentify_(void) {
	bool const mmx = x86.model == X86_PENTIUM_MMX;
	uint32_t all[4] = { 0 };         // AX BX CX DX
	if (!x86.r[X86_AX]) {
		all[0] = 1;
		all[1] = 0x756e6547;         // GenuineIntel
		all[2] = 0x6c65746e;
		all[3] = 0x49656e69;
	} else if (x86.r[X86_AX] == 1) {
		all[0] = mmx ? 0x543 : 0x52c;
		all[3] = 0x1bf | (mmx ? 0x800000u : 0);
	}
	x86.r[X86_AX] = all[0];
	x86.r[X86_BX] = all[1];
	x86.r[X86_CX] = all[2];
	x86.r[X86_DX] = all[3];
}
// The time stamp counter, and the registers of this model: that, and the two counters with what they count
static inline bool x86eCountsClocks_(unsigned n) { return (x86.events >> 16 * n >> 6 & 7) > 4; }
static uint64_t x86eCounter_(unsigned n) { return (x86eCountsClocks_(n) ? X86P_TIME() - x86.counters[n] : x86.counters[n]) & 0xffffffffff; }
static void x86eCounters_(uint32_t op) {
	if (op == 0x31) {
		if (x86.cr4 & X86_TSD && x86.cr0 & X86_PE && x86.cpl) {
			x86pRaise_(X86P_GP, true, 0);
		}
	} else {
		x86pPrivileged_();
	}
	uint32_t const which = op == 0x31 ? 0x10 : x86.r[X86_CX];
	uint64_t data = x86.r[X86_AX] | (uint64_t) x86.r[X86_DX] << 32;
	if (which == 3 || which == 15 || which > 0x13) {
		x86pRaise_(X86P_GP, true, 0);
	}
	if (op == 0x30) {
		if (which == 0x10) {
			x86.began = X86P_TIME() - data;
		} else if (which == 0x11) {
			uint64_t const so[2] = { x86eCounter_(0), x86eCounter_(1) };
			x86.events = (uint32_t) data & 0x03ff03ff;
			for (unsigned n = 0; n < 2; n++) {
				x86.counters[n] = x86eCountsClocks_(n) ? X86P_TIME() - so[n] : so[n];
			}
		} else if (which > 0x11) {
			x86.counters[which & 1] = x86eCountsClocks_(which & 1) ? X86P_TIME() - data : data & 0xffffffffff;
		}
		x86eOwn_(30);
		return;
	}
	data = which == 0x10 ? X86P_TIME() - x86.began : which == 0x11 ? x86.events : which > 0x11 ? x86eCounter_(which & 1) : 0;
	x86.r[X86_AX] = (uint32_t) data;
	x86.r[X86_DX] = (uint32_t) (data >> 32);
	x86eOwn_(op == 0x31 ? (x86.cr0 & X86_PE && x86.cpl ? 11 : 6) : 20);
}

// The two-byte ones
static void x86eTwo_(void) {
	uint32_t const op = x86eFetch_(1);
	unsigned const n = x86eNow_.size;
	x86eNow_.op = (uint16_t) (0x100 | op);
	switch (op) {
	case 0x01: {
		struct X86eOperand const o = x86eModRm_();
		uint32_t const after = (o.offset + 2) & x86eNow_.reach;
		if ((o.reg < 4 && !o.memory) || o.reg == 5 || (o.reg == 7 && (!o.memory || !x86eLater_()))) {
			x86pUndefined_();
		}
		if (o.reg == 2 || o.reg == 3 || o.reg > 5) {
			x86pPrivileged_();
		}
		switch (o.reg) {
		case 0: case 1:
			x86ePut_(&o, 2, o.reg ? x86.idtLimit : x86.gdtLimit);
			x86eWrite_(o.segment, after, 4, (o.reg ? x86.idt : x86.gdt) & (n == 4 ? 0xffffffff : 0xffffff));
			x86eClocks_(9, 10);
			break;
		case 2: case 3: {
			uint32_t const limit = x86eGet_(&o, 2), base = x86eRead_(o.segment, after, 4) & (n == 4 ? 0xffffffff : 0xffffff);
			*(o.reg & 1 ? &x86.idtLimit : &x86.gdtLimit) = (uint16_t) limit;
			*(o.reg & 1 ? &x86.idt : &x86.gdt) = base;
			x86eClocks_(11, 12);
			break;
		}
		case 4: x86ePut_(&o, o.memory ? 2 : n, x86.cr0); x86eTime_(&o, 2, 3, 2, 3); break;
		case 7: {
			uint32_t const at = x86.base[o.segment] + o.offset;
			memset(x86.tlb[at >> 12 & (X86_DATA_PAGES - 1)], 0, 8);
			memset(x86.tlb[X86_DATA_PAGES + (at >> 12 & (X86_CODE_PAGES - 1))], 0, 8);
			x86eClocks_(0, 12);
			break;
		}
		default: x86.cr0 = (x86.cr0 & ~14u) | (x86eGet_(&o, 2) & 15); x86eTime_(&o, 10, 13, 13, 13); break;
		}
		break;
	}
	case 0x00: case 0x02: case 0x03:
		if (!x86eProtected_()) {
			x86pUndefined_();
		}
		if (op) {
			x86eLook_(op == 3);
		} else {
			x86eGroup6_();
		}
		break;
	case 0x06: x86pPrivileged_(); x86.cr0 &= ~(uint32_t) X86_TS; x86eClocks_(5, 7); break;
	case 0x08: case 0x09:            // INVD WBINVD: there's no cache to empty
		if (!x86eLater_()) {
			x86pUndefined_();
		}
		x86pPrivileged_();
		x86eClocks_(0, op & 1 ? 5 : 4);
		if (op & 1) {
			x86eOwn_(2000);
		}
		break;
	case 0xb0: case 0xb1: {          // CMPXCHG
		if (!x86eLater_()) {
			x86pUndefined_();
		}
		struct X86eOperand const o = x86eModRm_();
		unsigned const size = op & 1 ? n : 1;
		uint32_t const a = x86eModify_(&o, size), was = x86eReg_(X86_AX, size);
		bool const same = a == was;
		x86ePut_(&o, size, same ? x86eReg_(o.reg, size) : a);
		x86pSub_(was, a, 0, size);
		if (!same) {
			x86eSetReg_(X86_AX, size, a);
		}
		x86eClocks_(0, !o.memory ? 6 : same ? 7 : 10);
		break;
	}
	case 0xc0: case 0xc1: {          // XADD
		if (!x86eLater_()) {
			x86pUndefined_();
		}
		struct X86eOperand const o = x86eModRm_();
		unsigned const size = op & 1 ? n : 1;
		uint32_t const a = x86eModify_(&o, size), sum = x86pAdd_(a, x86eReg_(o.reg, size), 0, size);
		if (o.memory) {
			x86ePut_(&o, size, sum);
			x86eSetReg_(o.reg, size, a);
		} else {
			x86eSetReg_(o.reg, size, a);
			x86ePut_(&o, size, sum);     // (a register added to itself)
		}
		x86eClocks_(0, o.memory ? 4 : 3);
		break;
	}
	case 0xc7: {                     // CMPXCHG8B
		struct X86eOperand const o = x86eModRm_();
		if (!x86ePentium_() || !o.memory || o.reg != 1) {
			x86pUndefined_();
		}
		x86eReady_(o.segment, o.offset, 8, X86_READABLE | X86_WRITABLE);
		uint64_t const a = x86fRead64_(&o);
		bool const same = a == (x86.r[X86_AX] | (uint64_t) x86.r[X86_DX] << 32);
		x86fWrite64_(&o, same ? x86.r[X86_BX] | (uint64_t) x86.r[X86_CX] << 32 : a);
		if (!same) {
			x86.r[X86_AX] = (uint32_t) a;
			x86.r[X86_DX] = (uint32_t) (a >> 32);
		}
		x86pFlags_(X86_ZF, same ? X86_ZF : 0);
		x86eClocks_(0, 10);
		break;
	}
	case 0xa2:                       // CPUID
		if (!x86ePentium_()) {
			x86pUndefined_();
		}
		x86eIdentify_();
		x86eClocks_(0, 14);
		break;
	case 0x30: case 0x31: case 0x32: // WRMSR RDTSC RDMSR
		if (!x86ePentium_()) {
			x86pUndefined_();
		}
		x86eCounters_(op);
		break;
	case 0xc8 ... 0xcf:              // BSWAP; of 16 bits it isn't defined
		if (!x86eLater_()) {
			x86pUndefined_();
		}
		x86eSetReg_(op & 7, n, n == 4 ? __builtin_bswap32(x86.r[op & 7]) : 0);
		x86eClocks_(0, 1);
		break;
	case 0x20 ... 0x24: case 0x26: {
		uint32_t const byte = x86eFetch_(1);
		x86eNow_.byte = (uint8_t) byte;
		x86pPrivileged_();
		unsigned const which = byte >> 3 & 7, reg = byte & 7;
		if (op & 4) {
			if (x86ePentium_()) {
				x86pUndefined_();
			}
			// (The test registers, for the memory of pages: there's nothing in them)
			if (which < (x86eLater_() ? 3 : 6)) {
				x86pUndefined_();
			}
			x86.r[reg] = op & 2 ? x86.r[reg] : 0;
			x86eClocks_(12, op & 2 || which > 3 ? 4 : 3);
			break;
		}
		if (op & 1) {
			unsigned const at = (which & 6) == 4 ? which + 2 : which;
			if (at != which && x86.cr4 & X86_DE) {
				x86pUndefined_();
			}
			if (op & 2) {
				x86.dr[at] = x86.r[reg];
				x86eCare_();
			} else {
				x86.r[reg] = x86.dr[at];
			}
			x86eClocks_(op & 2 ? (which < 4 ? 22 : 16) : which < 4 ? 22 : 14, op & 2 ? 10 : 9);
			break;
		}
		if (which == 4 && x86ePentium_()) {
			if (op & 2) {
				if (x86.r[reg] & ~(uint32_t) (X86_VME | X86_PVI | X86_TSD | X86_DE | X86_PSE | X86_MCE)) {
					x86pRaise_(X86P_GP, true, 0);
				}
				x86.cr4 = x86.r[reg];
				x86eForgetPages_();
			} else {
				x86.r[reg] = x86.cr4;
			}
			x86eClocks_(0, 4);
			break;
		}
		if (which == 1 || which > 3) {
			x86pUndefined_();
		}
		uint32_t* const cr = which == 0 ? &x86.cr0 : which == 2 ? &x86.cr2 : &x86.cr3;
		if (op & 2) {
			if (which == 0 && ((x86.r[reg] & (X86_PG | X86_PE)) == X86_PG || (x86eLater_() && (x86.r[reg] & (X86_CD | X86_NW)) == X86_NW))) {
				x86pRaise_(X86P_GP, true, 0);
			}
			uint32_t const more = x86eLater_() ? X86_CD | X86_NW | X86_AM | X86_WP | X86_NE : 0;
			*cr = which == 0 ? (x86.r[reg] & (X86_PG | 15 | more)) | X86_ET : x86.r[reg];
			x86eForgetPages_();
			x86eCare_();
			x86eClocks_(which == 0 ? 10 : which == 2 ? 4 : 5, which == 0 ? 17 : 4);
		} else {
			x86.r[reg] = *cr;
			x86eClocks_(6, 4);
		}
		break;
	}
	case 0x80 ... 0x8f: {
		uint32_t const by = n == 2 ? (uint32_t) (int32_t) (int16_t) x86eFetch_(2) : x86eFetch_(4);
		bool const yes = x86pCondition_(op);
		if (yes) {
			x86eGo_(x86.ip + by);
		}
		x86eClocks_(yes ? 9 : 3, yes ? 3 : 1);
		break;
	}
	case 0x90 ... 0x9f: {
		struct X86eOperand const o = x86eModRm_();
		x86ePut_(&o, 1, x86pCondition_(op));
		x86eTime_(&o, 4, 5, x86pCondition_(op) ? 4 : 3, x86pCondition_(op) ? 3 : 4);
		break;
	}
	case 0xa0: case 0xa8: x86ePushSegment_(x86.s[op & 8 ? X86_GS : X86_FS], n); x86eClocks_(2, 3); break;
	case 0xa1: case 0xa9:
		x86eSegment_(op & 8 ? X86_GS : X86_FS, x86eTop_(0, 2));
		x86eDrop_(n);
		x86eClocks_(7, 3);
		break;
	case 0xa3: case 0xab: case 0xb3: case 0xbb: {
		struct X86eOperand const o = x86eModRm_();
		x86eBit_(&o, op >> 3 & 3, x86eReg_(o.reg, n), true);
		break;
	}
	case 0xba: {
		struct X86eOperand const o = x86eModRm_();
		if (o.reg < 4) {
			x86pUndefined_();
		}
		x86eBit_(&o, o.reg & 3, x86eFetch_(1), false);
		break;
	}
	case 0xa4: case 0xa5: case 0xac: case 0xad: {
		struct X86eOperand const o = x86eModRm_();
		unsigned const count = (op & 1 ? X86P_R8(X86_CX) : x86eFetch_(1)) & 31;
		uint32_t const a = x86eModify_(&o, n);
		x86ePut_(&o, n, x86eShiftDouble_(op & 8, a, x86eReg_(o.reg, n), count, n));
		x86eTime_(&o, 3, 7, op & 1 ? 3 : 2, op & 1 ? 4 : 3);
		break;
	}
	case 0xaf: {
		struct X86eOperand const o = x86eModRm_();
		uint32_t const by = x86eGet_(&o, n);
		x86eSetReg_(o.reg, n, x86eMultiplyShort_(x86eReg_(o.reg, n), by, n));
		x86eClocks_(x86eMultiplyTime_(by, true, n) + (o.memory ? 3 : 0), x86eMultiplyTime_(by, true, n));
		break;
	}
	case 0xb2: case 0xb4: case 0xb5: {
		struct X86eOperand const o = x86eModRm_();
		if (!o.memory) {
			x86pUndefined_();
		}
		uint32_t const offset = x86eGet_(&o, n);
		x86eSegment_(op & 7, x86eRead_(o.segment, (o.offset + n) & x86eNow_.reach, 2));
		x86eSetReg_(o.reg, n, offset);
		x86eClocks_(7, 6);
		break;
	}
	case 0xb6: case 0xb7: case 0xbe: case 0xbf: {
		struct X86eOperand const o = x86eModRm_();
		uint32_t const a = x86eGet_(&o, op & 1 ? 2 : 1);
		x86eSetReg_(o.reg, n, !(op & 8) ? a : op & 1 ? (uint32_t) (int32_t) (int16_t) a : (uint32_t) (int32_t) (int8_t) a);
		x86eTime_(&o, 3, 6, 3, 3);
		break;
	}
	case 0xbc: case 0xbd: {
		struct X86eOperand const o = x86eModRm_();
		uint32_t const a = x86eGet_(&o, n);
		if (!a) {
			x86pLogic_(0, n);
		} else {
			unsigned const at = op & 1 ? 31u - (unsigned) __builtin_clz(a) : (unsigned) __builtin_ctz(a);
			// (The flags are a negation's, with the carry and overflow of a shift, or those of what it counted)
			x86pSub_(0, a, 0, n);
			if (op & 1) {
				x86pFlags_(X86_CF | X86_OF, (at && a >> (at - 1) & 1 ? X86_CF : 0) | (!at || ((uint64_t) a << 2 >> (at + 1) ^ (uint64_t) a << 2 >> at) & 1) * X86_OF);
			} else if (!at) {
				x86pFlags_(X86_CF | X86_OF, (a >> 1 & 1) | (a >> (8 * n - 1)) * X86_OF);
			} else {
				x86pLogic_(at, n);
			}
			x86eSetReg_(o.reg, n, at);
			// (The 80486 finds the byte, then its half, then the bit)
			x86eClocks_(10 + 3 * (op & 1 ? 8 * n - 1 - at : at), op & 1 ? 7 + 3 * (32 - at) : 8 + 4 * (at / 8 + 1) + 3 * (at / 4 % 2 + 1) + 3 * (at % 4 + 1));
			x86eOwn_((int) (op & 1 ? 7 + 2 * (32 - at) : 8 + 4 * (at / 8 + 1) + 3 * (at / 4 % 2 + 1) + 3 * (at % 4 + 1)) + o.memory);
		}
		if (!a) {
			x86eClocks_(10, 6);
		}
		break;
	}
	default: x86mRun_(op); break;
	}
}

// Whether LOCK may come before this: what reads memory, changes it and writes it back
static bool x86eLockable_(uint32_t op) {
	uint32_t byte = x86eLoad_(x86.base[X86_CS] + x86.ip, 1);
	bool yes = false;
	if (op == 0x0f) {
		op = byte;
		byte = x86eLoad_(x86.base[X86_CS] + x86.ip + 1, 1);
		yes = op == 0xab || op == 0xb3 || op == 0xbb || (x86eLater_() && ((op & 0xfe) == 0xb0 || (op & 0xfe) == 0xc0)) || (op == 0xba && (byte >> 3 & 7) > 4) || (op == 0xc7 && x86ePentium_());
	} else if (op < 0x38) {
		yes = (op & 7) < 2;
	} else {
		unsigned const reg = byte >> 3 & 7;
		yes = (op >= 0x80 && op < 0x84 && reg != 7) || op == 0x86 || op == 0x87 || ((op & 0xfe) == 0xf6 && (reg == 2 || reg == 3)) || ((op & 0xfe) == 0xfe && reg < 2);
	}
	return yes && byte < 0xc0;
}

// --- An instruction

static void x86eInstruction_(void) {
	unsigned repeat = 0;
	uint32_t op;
	bool locked = false;
	bool const wide = x86.rights[X86_CS] & X86_BIG;
	x86pFirst_ = x86.ip;
	x86eNow_.over = -1;
	x86eNow_.ended = x86eNow_.repeats = false;
	x86eNow_.prefixes = x86eNow_.others = 0;
	x86eNow_.size = wide ? 4 : 2;
	x86eNow_.reach = wide ? 0xffffffff : 0xffff;
	for (;;) {
		op = x86eFetch_(1);
		if ((op & 0xe7) == 0x26) {
			x86eNow_.over = op >> 3 & 3;
		} else if (op == 0x66) {
			x86eNow_.size = wide ? 2 : 4;
		} else if (op == 0x67) {
			x86eNow_.reach = wide ? 0xffff : 0xffffffff;
		} else if (op == 0x64 || op == 0x65) {
			x86eNow_.over = X86_FS + (op & 1);
		} else if (op == 0xf2 || op == 0xf3) {
			repeat = op;
		} else if (op == 0xf0) {
			locked = true;
		} else {
			break;
		}
		x86eClocks_(0, 1);
		x86eNow_.prefixes++;
		x86eNow_.others += (op & 0xfe) != 0x66;
	}
	x86eNow_.op = (uint16_t) op;
	if (__builtin_expect(locked, 0) && !x86eLockable_(op)) {
		x86pUndefined_();
	}
	unsigned const size = x86eNow_.size, n = op & 1 ? size : 1;
	if (op < 0x40 && (op & 7) < 6) {
		if ((op & 7) > 3) {
			uint32_t const b = x86eFetch_(n), r = x86pAlu_(op >> 3, x86eReg_(X86_AX, n), b, n);
			if (op >> 3 != 7) {
				x86eSetReg_(X86_AX, n, r);
			}
			x86eClocks_(2, 1);
			return;
		}
		struct X86eOperand const o = x86eModRm_();
		if (op & 2) {
			uint32_t const r = x86pAlu_(op >> 3, x86eReg_(o.reg, n), x86eGet_(&o, n), n);
			if (op >> 3 != 7) {
				x86eSetReg_(o.reg, n, r);
			}
			x86eTime_(&o, 2, 6, 1, 2);
		} else if (op >> 3 == 7) {
			x86pSub_(x86eGet_(&o, n), x86eReg_(o.reg, n), 0, n);
			x86eTime_(&o, 2, 5, 1, 2);
		} else {
			uint32_t const a = x86eModify_(&o, n);
			x86ePut_(&o, n, x86pAlu_(op >> 3, a, x86eReg_(o.reg, n), n));
			x86eTime_(&o, 2, 7, 1, 3);
		}
		return;
	}
	switch (op) {
	case 0x06: case 0x0e: case 0x16: case 0x1e: x86ePushSegment_(x86.s[op >> 3], size); x86eClocks_(2, 3); break;
	case 0x07: case 0x17: case 0x1f: {
		uint32_t const selector = x86eTop_(0, 2);
		uint32_t const span = x86eSpan_(), sp = (x86.r[X86_SP] & ~span) | x86eSp_(size);
		x86eSegment_(op >> 3, selector);
		x86.r[X86_SP] = sp;
		x86.inhibit = op == 0x17;
		x86eClocks_(7, 3);
		break;
	}
	case 0x0f: x86eTwo_(); break;
	case 0x27: case 0x2f: x86pDecimal_(op & 8); x86eClocks_(4, 2); break;
	case 0x37: case 0x3f: x86pAscii_(op & 8); x86eClocks_(4, 3); break;
	case 0x40 ... 0x4f: x86eSetReg_(op & 7, size, x86pStep_(x86eReg_(op & 7, size), op & 8, size)); x86eClocks_(2, 1); break;
	case 0x50 ... 0x57: x86ePush_(x86.r[op & 7], size); x86eClocks_(2, 1); break;
	case 0x58 ... 0x5f: {
		uint32_t const data = x86eTop_(0, size);
		x86eDrop_(size);
		x86eSetReg_(op & 7, size, data);
		x86eClocks_(4, 1);
		break;
	}
	case 0x60: {
		for (unsigned i = 0; i < 8; i++) {
			x86eWrite_(X86_SS, x86eSp_(-((i + 1) * size)), size, x86.r[i]);
		}
		x86eDrop_(-(8 * size));
		x86eClocks_(18, 11);
		break;
	}
	case 0x61: {
		// (Those it has read are kept when the next isn't there; the stack pointer's upper half is read too)
		uint32_t above = x86.r[X86_SP];
		for (unsigned i = 0; i < 8; i++) {
			uint32_t const data = x86eTop_(i * size, size);
			if (7 - i != X86_SP) {
				x86eSetReg_(7 - i, size, data);
			} else if (size == 4) {
				above = data;
			}
		}
		x86.r[X86_SP] = (above & ~x86eSpan_()) | x86eSp_(8 * size);
		x86eClocks_(24, 9);
		break;
	}
	case 0x63: x86eAdjustLevel_(); break;
	case 0x62: {
		struct X86eOperand const o = x86eModRm_();
		if (!o.memory) {
			x86pUndefined_();
		}
		uint32_t const low = x86eGet_(&o, size), high = x86eRead_(o.segment, (o.offset + size) & x86eNow_.reach, size), at = x86.r[o.reg];
		x86eClocks_(10, 7);
		if (size == 2 ? (int16_t) at < (int16_t) low || (int16_t) at > (int16_t) high : (int32_t) at < (int32_t) low || (int32_t) at > (int32_t) high) {
			x86pRaise_(X86P_BR, false, 0);
		}
		break;
	}
	case 0x68: x86ePush_(x86eFetch_(size), size); x86eClocks_(2, 1); break;
	case 0x6a: x86ePush_(x86eFetchSigned_(), size); x86eClocks_(2, 1); break;
	case 0x69: case 0x6b: {
		struct X86eOperand const o = x86eModRm_();
		uint32_t const b = op & 2 ? x86eFetchSigned_() : x86eFetch_(size), a = x86eGet_(&o, size);
		x86eSetReg_(o.reg, size, x86eMultiplyShort_(a, b, size));
		x86eClocks_(x86eMultiplyTime_(b & x86pMask_(size), true, size) + (o.memory ? 3 : 0), x86eMultiplyTime_(b & x86pMask_(size), true, size));
		break;
	}
	case 0x6c ... 0x6f: case 0xa4 ... 0xa7: case 0xaa ... 0xaf: x86eString_((uint8_t) op, repeat); break;
	case 0x70 ... 0x7f: {
		uint32_t const by = x86eFetchSigned_();
		bool const yes = x86pCondition_(op);
		if (yes) {
			x86eGo_(x86.ip + by);
		}
		x86eClocks_(yes ? 9 : 3, yes ? 3 : 1);
		break;
	}
	case 0x80 ... 0x83: {
		struct X86eOperand const o = x86eModRm_();
		uint32_t const b = (op == 0x83 ? x86eFetchSigned_() : x86eFetch_(n)) & x86pMask_(n);
		if (o.reg == 7) {
			x86pSub_(x86eGet_(&o, n), b, 0, n);
			x86eTime_(&o, 2, 5, 1, 2);
			break;
		}
		uint32_t const a = x86eModify_(&o, n);
		x86ePut_(&o, n, x86pAlu_(o.reg, a, b, n));
		x86eTime_(&o, 2, 7, 1, 3);
		break;
	}
	case 0x84: case 0x85: {
		struct X86eOperand const o = x86eModRm_();
		x86pLogic_(x86eGet_(&o, n) & x86eReg_(o.reg, n), n);
		x86eTime_(&o, 2, 5, 1, 2);
		break;
	}
	case 0x86: case 0x87: {
		struct X86eOperand const o = x86eModRm_();
		uint32_t const a = x86eModify_(&o, n);
		x86ePut_(&o, n, x86eReg_(o.reg, n));
		x86eSetReg_(o.reg, n, a);
		x86eTime_(&o, 3, 5, 3, 5);
		break;
	}
	case 0x88: case 0x89: {
		struct X86eOperand const o = x86eModRm_();
		x86ePut_(&o, n, x86eReg_(o.reg, n));
		x86eClocks_(2, 1);
		break;
	}
	case 0x8a: case 0x8b: {
		struct X86eOperand const o = x86eModRm_();
		x86eSetReg_(o.reg, n, x86eGet_(&o, n));
		x86eTime_(&o, 2, 4, 1, 1);
		break;
	}
	case 0x8c: case 0x8e: {
		struct X86eOperand const o = x86eModRm_();
		if (o.reg > X86_GS || (op == 0x8e && o.reg == X86_CS)) {
			x86pUndefined_();
		}
		if (op == 0x8c) {
			x86ePut_(&o, o.memory ? 2 : size, x86.s[o.reg]);
			x86eClocks_(2, 3);
		} else {
			x86eSegment_(o.reg, x86eGet_(&o, 2));
			x86.inhibit = o.reg == X86_SS;
			x86eTime_(&o, 2, 5, 3, 3);
		}
		break;
	}
	case 0x8d: {
		struct X86eOperand const o = x86eModRm_();
		if (!o.memory) {
			x86pUndefined_();
		}
		x86eSetReg_(o.reg, size, o.offset);
		x86eClocks_(2, 1);
		break;
	}
	case 0x8f: {
		// (An address made of the stack pointer has it as it is after the pop)
		uint32_t const data = x86eTop_(0, size), sp = x86.r[X86_SP];
		x86eDrop_(size);
		struct X86eOperand const o = x86eModRm_();
		uint32_t const after = x86.r[X86_SP];
		x86.r[X86_SP] = sp;
		if (o.reg) {
			x86pUndefined_();
		}
		if (o.memory) {
			x86ePut_(&o, size, data);
			x86.r[X86_SP] = after;
		} else {
			x86.r[X86_SP] = after;
			x86ePut_(&o, size, data);
		}
		x86eTime_(&o, 4, 5, 4, 5);
		break;
	}
	case 0x90 ... 0x97: {
		uint32_t const a = x86.r[X86_AX];
		x86eSetReg_(X86_AX, size, x86.r[op & 7]);
		x86eSetReg_(op & 7, size, a);
		x86eClocks_(3, op == 0x90 ? 1 : 3);
		break;
	}
	case 0x98: x86eSetReg_(X86_AX, size, size == 2 ? (uint32_t) (int32_t) (int8_t) x86.r[X86_AX] : (uint32_t) (int32_t) (int16_t) x86.r[X86_AX]); x86eClocks_(3, 3); break;
	case 0x99: x86eSetReg_(X86_DX, size, x86eReg_(X86_AX, size) >> (8 * size - 1) ? 0xffffffff : 0); x86eClocks_(2, 3); break;
	case 0x9a: {
		uint32_t const ip = x86eFetch_(size), selector = x86eFetch_(2);
		x86eFar_(selector, ip, true);
		x86eClocks_(19, 18);
		break;
	}
	case 0x9b:
		if ((x86.cr0 & (X86_MP | X86_TS)) == (X86_MP | X86_TS)) {
			x86pRaise_(X86P_NM, false, 0);
		}
		if (x86eLater_() && !x86fReady_()) {
			break;
		}
		x86eClocks_(6, 1);
		break;
	case 0x9c:
		if (x86eOwnStack_()) {
			x86ePush_((x86.flags & ~(uint32_t) X86_IF) | X86_IOPL | (x86.flags & X86_VIF ? X86_IF : 0), 2);
		} else {
			x86ePush_(x86.flags & ~(uint32_t) (X86_RF | X86_VM), size);
		}
		x86eClocks_(4, x86eProtected_() ? 3 : 4);
		x86eOwn_(x86eProtected_() ? 9 : 3);
		break;
	case 0x9d: {
		bool const own = x86eOwnStack_();
		uint32_t const flags = x86eTop_(0, size);
		if (own) {
			x86eMayTake_(flags);
			x86eSetOwnFlag_(flags & X86_IF);
		}
		x86eDrop_(size);
		x86ePopFlags_(flags & ~(uint32_t) X86_RF, size);
		if (size == 4 && x86.cr0 & X86_PE && !x86.cpl) {
			x86.flags &= ~(uint32_t) (X86_VIF | X86_VIP);
		}
		x86eClocks_(5, x86eProtected_() ? 6 : 9);
		x86eOwn_(x86eProtected_() ? 14 : 4);
		break;
	}
	case 0x9e: x86pFlags_(X86_ARITHMETIC & 0xff, X86P_R8(4) & X86_ARITHMETIC); x86eClocks_(3, 2); break;
	case 0x9f: X86P_R8(4) = (uint8_t) x86.flags; x86eClocks_(2, 3); break;
	case 0xa0 ... 0xa3: {
		unsigned const segment = x86eNow_.over >= 0 ? (unsigned) x86eNow_.over : X86_DS;
		uint32_t const at = x86eFetch_(x86eNow_.reach == 0xffff ? 2 : 4);
		if (op & 2) {
			x86eWrite_(segment, at, n, x86eReg_(X86_AX, n));
		} else {
			x86eSetReg_(X86_AX, n, x86eRead_(segment, at, n));
		}
		x86eClocks_(op & 2 ? 2 : 4, 1);
		break;
	}
	case 0xa8: case 0xa9: x86pLogic_(x86eReg_(X86_AX, n) & x86eFetch_(n), n); x86eClocks_(2, 1); break;
	case 0xb0 ... 0xb7: X86P_R8(op & 7) = (uint8_t) x86eFetch_(1); x86eClocks_(2, 1); break;
	case 0xb8 ... 0xbf: x86eSetReg_(op & 7, size, x86eFetch_(size)); x86eClocks_(2, 1); break;
	case 0xc0: case 0xc1: case 0xd0 ... 0xd3: {
		struct X86eOperand const o = x86eModRm_();
		unsigned const count = (op < 0xd0 ? x86eFetch_(1) : op & 2 ? X86P_R8(X86_CX) : 1u) & 31;
		uint32_t const a = x86eModify_(&o, n);
		x86ePut_(&o, n, x86eShift_(o.reg, a, count, n));
		x86eTime_(&o, (o.reg & 6) == 2 ? 9 : 3, (o.reg & 6) == 2 ? 10 : 7, (o.reg & 6) == 2 ? (op & 0xfe) == 0xd0 ? 3 : 9 : op < 0xd0 ? 2 : 3, (o.reg & 6) == 2 && (op & 0xfe) != 0xd0 ? 10 : 4);
		break;
	}
	case 0xc2: case 0xc3: {
		uint32_t const more = op & 1 ? 0 : x86eFetch_(2);
		x86eGo_(x86eTop_(0, size));
		x86eDrop_(size + more);
		x86eClocks_(12, 5);
		break;
	}
	case 0xc4: case 0xc5: {
		struct X86eOperand const o = x86eModRm_();
		if (!o.memory) {
			x86pUndefined_();
		}
		uint32_t const offset = x86eGet_(&o, size);
		x86eSegment_(op & 1 ? X86_DS : X86_ES, x86eRead_(o.segment, (o.offset + size) & x86eNow_.reach, 2));
		x86eSetReg_(o.reg, size, offset);
		x86eClocks_(7, 6);
		break;
	}
	case 0xc6: case 0xc7: {
		struct X86eOperand const o = x86eModRm_();
		if (o.reg) {
			x86pUndefined_();
		}
		uint32_t const data = x86eFetch_(n);
		x86ePut_(&o, n, data);
		x86eClocks_(2, 1);
		break;
	}
	case 0xc8: x86eEnter_(); break;
	case 0xc9: {
		uint32_t const bp = x86.r[X86_BP] & x86eSpan_(), data = x86eRead_(X86_SS, bp, size);
		x86eSetSp_(bp + size);
		x86eSetReg_(X86_BP, size, data);
		x86eClocks_(4, 5);
		break;
	}
	case 0xca: case 0xcb: x86eReturnFar_(op & 1 ? 0 : x86eFetch_(2), false); x86eClocks_(20, 13); break;
	case 0xcc: x86eOwn_((int) x86eRealTime_() + 5); x86eInterrupt_(3, x86.ip, X86P_SOFTWARE); x86eClocks_(33, 26); break;
	case 0xcd: {
		uint32_t const vector = x86eFetch_(1);
		if (x86.cr4 & X86_VME && x86.flags & X86_VM && x86eOwnInterrupt_(vector)) {
			x86eOwn_(6 + 13);
			break;
		}
		x86eVirtualTrust_();
		x86eOwn_((int) x86eRealTime_() + 6);
		x86eInterrupt_(vector, x86.ip, X86P_SOFTWARE);
		x86eClocks_(37, 30);
		break;
	}
	case 0xce:
		if (x86.flags & X86_OF) {
			x86eOwn_((int) x86eRealTime_() + 5);
			x86eInterrupt_(4, x86.ip, X86P_SOFTWARE);
			x86eClocks_(35, 28);
		} else {
			x86eClocks_(3, 3);
			x86eOwn_(4);
		}
		break;
	case 0xcf: x86eOwn_(x86eProtected_() ? 10 : 7); x86eReturnInterrupt_(); x86eClocks_(22, 15); break;
	case 0xd4: {
		uint32_t const by = x86eFetch_(1), a = X86P_R8(0);
		x86eClocks_(17, 15);
		if (!by) {
			x86pLogic_(a >> 1, 1);
			x86pRaise_(X86P_DE, false, 0);
		}
		X86P_R16(X86_AX) = (uint16_t) (a / by << 8 | a % by);
		x86pLogic_(a % by, 1);
		break;
	}
	case 0xd5: {
		uint32_t const by = x86eFetch_(1);
		X86P_R16(X86_AX) = (uint16_t) x86pAdd_(X86P_R8(0), X86P_R8(4) * by & 0xff, 0, 1);
		x86eClocks_(19, 14);
		break;
	}
	case 0xd6: X86P_R8(0) = x86.flags & X86_CF ? 0xff : 0; x86eClocks_(3, 3); break;   // (not in the manual)
	case 0xd7: X86P_R8(0) = (uint8_t) x86eRead_(x86eNow_.over >= 0 ? (unsigned) x86eNow_.over : X86_DS, (x86.r[X86_BX] + X86P_R8(0)) & x86eNow_.reach, 1); x86eClocks_(5, 4); break;
	case 0xd8 ... 0xdf: {
		if (x86.cr0 & (X86_EM | X86_TS)) {
			x86pRaise_(X86P_NM, false, 0);
		}
		if (x86eLater_()) {
			x86fEscape_(op);
			break;
		}
		struct X86eOperand const o = x86eModRm_();
		if (o.memory) {
			x86eCheck_(o.segment, o.offset, 2, X86_READABLE);
		}
		x86pSpend_(9);
		break;
	}
	case 0xe0 ... 0xe3: {
		uint32_t const by = x86eFetchSigned_(), reach = x86eNow_.reach, count = (x86.r[X86_CX] - (op != 0xe3)) & reach;
		bool const yes = op == 0xe3 ? !count : count && (op == 0xe2 || !(x86.flags & X86_ZF) == (op == 0xe0));
		if (yes) {
			x86eGo_(x86.ip + by);
		}
		x86.r[X86_CX] = (x86.r[X86_CX] & ~reach) | count;
		x86eOwn_((op == 0xe2 ? 5 : op == 0xe3 ? 6 : 7) + (op == 0xe3 ? -!yes : !yes));
		x86eClocks_(op == 0xe3 ? (yes ? 11 : 5) : 13, op == 0xe3 ? (yes ? 8 : 5) : op == 0xe2 ? (yes ? 7 : 6) : yes ? 9 : 6);
		break;
	}
	case 0xe4: case 0xe5: case 0xec: case 0xed: {
		uint16_t const port = op & 8 ? X86P_R16(X86_DX) : (uint16_t) x86eFetch_(1);
		x86ePort_(port, n);
		x86eClocks_(op & 8 ? 13 : 12, 14);
		x86eOwn_(7 + x86ePortTime_());
		x86eSetReg_(X86_AX, n, n == 1 ? X86P_IN8(port) : n == 2 ? X86P_IN16(port) : X86P_IN32(port));
		break;
	}
	case 0xe6: case 0xe7: case 0xee: case 0xef: {
		uint16_t const port = op & 8 ? X86P_R16(X86_DX) : (uint16_t) x86eFetch_(1);
		x86ePort_(port, n);
		x86eClocks_(op & 8 ? 11 : 10, 16);
		x86eOwn_(12 + x86ePortTime_());
		if (n == 1) {
			X86P_OUT8(port, X86P_R8(0));
		} else if (n == 2) {
			X86P_OUT16(port, X86P_R16(X86_AX));
		} else {
			X86P_OUT32(port, x86.r[X86_AX]);
		}
		break;
	}
	case 0xe8: {
		uint32_t const by = x86eFetch_(size), back = x86.ip;
		x86eRoom_(1, size);
		x86eGo_(back + by);
		x86ePush_(back, size);
		x86eClocks_(9, 3);
		break;
	}
	case 0xe9: case 0xeb: {
		uint32_t const by = op & 2 ? x86eFetchSigned_() : x86eFetch_(size);
		x86eGo_(x86.ip + by);
		x86eClocks_(9, 3);
		break;
	}
	case 0xea: {
		uint32_t const ip = x86eFetch_(size), selector = x86eFetch_(2);
		x86eFar_(selector, ip, false);
		x86eClocks_(14, 17);
		break;
	}
	case 0xf1: x86eOwn_((int) x86eRealTime_() + 5); x86eInterrupt_(X86P_DB, x86.ip, X86P_HARDWARE); x86eClocks_(33, 26); break;   // (not in the manual)
	case 0xf4: x86pPrivileged_(); x86.halted = 1; x86eClocks_(5, 4); break;
	case 0xf5: x86.flags ^= X86_CF; x86eClocks_(2, 2); break;
	case 0xf6: case 0xf7: x86eGroup3_(n); break;
	case 0xf8: case 0xf9: x86pFlags_(X86_CF, op & 1); x86eClocks_(2, 2); break;
	case 0xfa:
		if (__builtin_expect(x86eOwnFlag_(), 0)) {
			x86eSetOwnFlag_(false);
		} else {
			x86pTrusted_();
			x86pFlags_(X86_IF, 0);
		}
		x86eClocks_(3, 5);
		break;
	case 0xfb:
		if (__builtin_expect(x86eOwnFlag_(), 0)) {
			x86eSetOwnFlag_(true);
			x86eClocks_(3, 5);
			break;
		}
		x86pTrusted_();
		x86.inhibit = x86.flags & X86_IF ? 0 : 2;
		x86pFlags_(0, X86_IF);
		x86eClocks_(3, 5);
		break;
	case 0xfc: case 0xfd: x86pFlags_(X86_DF, op & 1 ? X86_DF : 0); x86eClocks_(2, 2); break;
	case 0xfe: case 0xff: x86eGroup5_(n); break;
	default: x86pUndefined_();
	}
}

// An instruction waited for is a fault, before it is run
static void x86eStopHere_(void) {
	uint32_t const at = x86.base[X86_CS] + x86.ip;
	unsigned hit = 0, all = 0;
	for (unsigned n = 0; n < 4; n++) {
		if (!(x86.dr[7] >> (16 + 4 * n) & 3) && x86.dr[n] == at) {
			all |= 1u << n;
			hit |= x86.dr[7] >> (2 * n) & 3;
		}
	}
	if (hit) {
		x86.dr[6] |= all;
		x86.trapped = 0;
		x86pFirst_ = x86.ip;
		x86pRaise_(X86P_DB, false, 0);
	}
}

// The next instruction, or what comes before it
static inline __attribute__((always_inline)) void x86eStep_(void) {
	uint8_t const inhibit = x86.inhibit;
	x86.inhibit = 0;
	if (__builtin_expect(x86.shut, 0)) {
		if (!x86.nmi) {
			X86P_DOZE();
			return;
		}
		x86.shut = 0;
	}
	if (__builtin_expect((x86.trapped || x86.nmi || x86.irq) && inhibit != 1, 0)) {
		x86pFirst_ = x86.ip;
		if (__builtin_expect(x86.trapped & 4, 0)) {
			x86.trapped &= 3;
			x86pRaise_(X86P_GP, true, 0);
		}
		if (x86.trapped) {
			x86.dr[6] |= x86.trapped & 1 ? 0x4000 : 0;
			x86.trapped = 0;
			x86eClocksOf_(0, 0, x86eRealTime_() + 5);
			x86.pipe = 0;
			x86eInterrupt_(X86P_DB, x86.ip, X86P_HARDWARE);
			x86eClocks_(33, 26);
			return;
		}
		if (x86.nmi) {
			x86.nmi = x86.halted = 0;
			x86eClocksOf_(0, 0, x86eRealTime_() + 6);
			x86.pipe = 0;
			x86eInterrupt_(X86P_NMI_VECTOR, x86.ip, X86P_HARDWARE);
			x86eClocks_(33, 29);
			return;
		}
		if (x86.flags & X86_IF && !inhibit) {
			x86.halted = 0;
			x86eClocksOf_(0, 0, x86eRealTime_() + 14);
			x86.pipe = 0;
			x86eInterrupt_(X86P_ACKNOWLEDGE(), x86.ip, X86P_HARDWARE);
			x86eClocks_(33, 37);
			return;
		}
	}
	if (x86.halted) {
		X86P_DOZE();
		return;
	}
	x86.trapped = x86.flags >> 8 & 1;
	x86eNow_.resumed = x86.flags & X86_RF;
	if (__builtin_expect(x86.care & X86_WATCHED, 0) && !x86eNow_.resumed) {
		x86eStopHere_();
	}
	x86.flags &= ~(uint32_t) X86_RF;
	x86eInstruction_();
	x86eOwn_(-1);
}
static __attribute__((unused)) void x86eRun(void) {
	if (setjmp(x86pOut_)) {
		x86eDeliver_();
	}
	while (X86P_MORE) {
		x86eStep_();
	}
}

static __attribute__((unused)) void x86ePower(enum X86Model model) {
	bool const later = model >= X86_486;
	x86 = (struct X86) { .flags = 2, .ip = 0xfff0, .cr0 = X86_ET | (later ? X86_CD | X86_NW : 0), .idtLimit = 0x3ff, .model = (uint8_t) model };
	x86.r[X86_DX] = model == X86_PENTIUM_MMX ? 0x543 : model == X86_PENTIUM ? 0x52c : later ? 0x0432 : 0x0308;   // a 386 DX, a 486 DX2 or a Pentium, and its stepping
	x86.began = X86P_TIME();
	x87Initialize_();
	for (unsigned n = 0; n < 6; n++) {
		x86.limit[n] = 0xffff;
		x86.rights[n] = X86_READABLE | X86_WRITABLE | X86_CODE;
		x86eRealSegment_(n, n == X86_CS ? 0xf000 : 0);
	}
	x86.base[X86_CS] = 0xffff0000;   // (until the first far jump)
	x86.dr[6] = 0xffff0ff0;
}

static __attribute__((cold, unused)) void x86eLoaded(void) {
	x86.model = x86.model > X86_PENTIUM_MMX ? X86_PENTIUM_MMX : x86.model;
	x86.cr4 = x86ePentium_() ? x86.cr4 & 0x5f : 0;
	x86.pipe = x86ePentium_() ? x86.pipe : 0;
	x86.events &= 0x03ff03ff;
	x86.flags = (x86.flags & x86eFlags_()) | 2;
	x86.cpl &= 3;
	x86.halted = x86.halted != 0;
	x86.shut = x86.shut != 0;
	x86.trapped &= 7;
	for (unsigned n = 0; n < X86_DATA_PAGES + X86_CODE_PAGES; n++) {
		x86.tlb[n][1] = x86.tlb[n][0] ? x86.tlb[n][1] | 1 : 0;
	}
	x86eCare_();
	x87Loaded_();
}
