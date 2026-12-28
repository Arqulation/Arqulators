/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 80486's floating-point instructions: their decoding and memory, for x86e.inc, which includes this. Their arithmetic is x87.inc's.

// Before one that waits: an error of an earlier one that isn't masked comes now, as a fault or, as in the PC, as an interrupt from the board,
// which the processor stands still for. false: this one is to be run again
static bool x86fReady_(void) {
	if (__builtin_expect(!(x86.fpu.status & X87_ES), 1)) {
		return true;
	}
	if (x86.cr0 & X86_NE) {
		x86pRaise_(X86E_MF, false, 0);
	}
	if (x86.fpu.ignored) {
		return true;
	}
	x86.ip = x86pFirst_;
	x86.trapped = 0;
	x86eNow_.ended = true;
	if (x86.flags & X86_IF) {
		x86eInterrupt_(X86P_ERROR(), x86.ip, X86P_HARDWARE);
		x86.pipe = 0;
		x86eClocksOf_(0, 37, x86eRealTime_() + 14);
	} else {
		X86P_DOZE();
	}
	return false;
}

static inline uint32_t x86fRead_(const struct X86eOperand* o, uint32_t at, unsigned n) { return x86eRead_(o->segment, (o->offset + at) & x86eNow_.reach, n); }
static inline void x86fWrite_(const struct X86eOperand* o, uint32_t at, unsigned n, uint32_t data) { x86eWrite_(o->segment, (o->offset + at) & x86eNow_.reach, n, data); }
static uint64_t x86fRead64_(const struct X86eOperand* o) {
	if (x86.care) {
		x86eAlign_(x86.base[o->segment] + o->offset, 8);
	}
	uint32_t const low = x86fRead_(o, 0, 4);
	return low | (uint64_t) x86fRead_(o, 4, 4) << 32;
}
static void x86fWrite64_(const struct X86eOperand* o, uint64_t data) {
	x86eReady_(o->segment, o->offset, 8, X86_WRITABLE);
	x86fWrite_(o, 0, 4, (uint32_t) data);
	x86fWrite_(o, 4, 4, (uint32_t) (data >> 32));
}

// The environment: seven words or doublewords, the pointers in them as addresses in real mode and with their selectors in protected mode
static void x86fSaveEnvironment_(const struct X86eOperand* o) {
	struct X87 const* const f = &x86.fpu;
	unsigned const n = x86eNow_.size;
	unsigned tags = 0;
	for (unsigned i = 0; i < 8; i++) {
		unsigned const e = f->se[i] & 0x7fff;
		tags |= (!(f->used >> i & 1) ? 3u : !e && !f->m[i] ? 1u : !e || e == 0x7fff || !(f->m[i] >> 63) ? 2u : 0) << 2 * i;
	}
	uint32_t const above = 0xffff0000;
	uint32_t all[7] = { above | f->control, above | f->status, above | tags };
	if (x86eProtected_()) {
		all[3] = f->ip;
		all[4] = f->cs | (uint32_t) f->opcode << 16;
		all[5] = f->data;
		all[6] = above | f->ds;
	} else {
		uint32_t const ip = f->ip + (uint32_t) f->cs * 16, data = f->data + (uint32_t) f->ds * 16;
		all[3] = above | ip;
		all[4] = (ip >> 16 << 12 & (n == 4 ? 0x0ffff000 : 0xf000)) | f->opcode;
		all[5] = above | data;
		all[6] = data >> 16 << 12 & 0x0ffff000;
	}
	for (unsigned i = 0; i < 7; i++) {
		x86fWrite_(o, i * n, n, n == 4 ? all[i] : all[i] & 0xffff);
	}
}
static void x86fLoadEnvironment_(const struct X86eOperand* o, struct X87* f) {
	unsigned const n = x86eNow_.size;
	uint32_t all[7];
	for (unsigned i = 0; i < 7; i++) {
		all[i] = x86fRead_(o, i * n, n);
	}
	f->control = (all[0] & 0x1f3f) | 0x40;
	f->status = (uint16_t) all[1];
	f->used = 0;
	for (unsigned i = 0; i < 8; i++) {
		f->used |= (uint8_t) (((all[2] >> 2 * i & 3) != 3) << i);
	}
	if (x86eProtected_()) {
		f->ip = all[3];
		f->cs = (uint16_t) all[4];
		f->opcode = n == 4 ? all[4] >> 16 & 0x7ff : f->opcode;
		f->data = all[5];
		f->ds = (uint16_t) all[6];
	} else {
		uint32_t const high = n == 4 ? 0xffff : 15;
		f->ip = (all[3] & 0xffff) | (all[4] >> 12 & high) << 16;
		f->opcode = all[4] & 0x7ff;
		f->data = (all[5] & 0xffff) | (all[6] >> 12 & high) << 16;
		f->cs = f->ds = 0;
	}
}

// What an instruction with an operand in memory does with it, by its opcode's low bits and ModRM's middle ones: the control ones and packed
// decimal are neither
enum X86fUse { X86F_OTHER, X86F_TAKES, X86F_GIVES };
static enum X86fUse x86fUse_(unsigned all) {
	unsigned const reg = all & 7;
	return !(all & 010) || !reg || all == 035 || all == 075 ? X86F_TAKES : (reg & 6) == 2 || all == 037 || all == 077 ? X86F_GIVES : X86F_OTHER;
}
static unsigned x86fBytes_(unsigned all) {
	static uint8_t const few[8] = { 4, 4, 4, 4, 8, 8, 2, 2 };
	return all == 035 || all == 037 ? 10 : all == 075 || all == 077 ? 8 : few[all >> 3];
}
// Those that take a number; the clocks
static unsigned x86fTake_(unsigned all, uint64_t low, uint32_t high) {
	unsigned const op = all >> 3, reg = all & 7;
	if (!(op & 1)) {
		// ST with a number: 32 bits, a whole number of 32, 64 bits, a whole number of 16
		struct X87Number const b = op == 0 ? x87OpenSingle_((uint32_t) low) : op == 4 ? x87OpenDouble_(low) : x87OpenInteger_(op == 2 ? (int32_t) low : (int16_t) low);
		static uint8_t const more[4] = { 0, 12, 0, 14 };
		if ((reg & 6) == 2) {
			x87CompareWith_(x87Needs_(0), b, false, reg & 1);
			return 4 + more[op >> 1];
		}
		x87Give_(0, x87Needs_(0) ? x87Operate_(reg, x87At_(0), b) : x87Indefinite_);
		return (reg == 1 && op != 4 ? 11 : reg == 1 ? 14 : x87OperateTime_(reg)) + more[op >> 1];
	}
	if (all == 010 || all == 050) {
		struct X87Number const a = op == 1 ? x87OpenSingle_((uint32_t) low) : x87OpenDouble_(low);
		struct X87Real const r = x87Has_(7) ? x87Indefinite_ : x87Load_(a);
		// (A denormal number is there when its exception comes)
		unsigned const small = x87Now_.met & X87_D;
		x87Now_.met &= ~small;
		x87Push_(r);
		x87Now_.met |= small;
		return 3;
	}
	if (all == 035) {
		x87Push_((struct X87Real) { low, (uint16_t) high });
		return 6;
	}
	x87Push_(x87Load_(x87OpenInteger_(all == 075 ? (int64_t) low : op == 3 ? (int32_t) low : (int16_t) low)));
	return all == 075 ? 17 : op == 3 ? 12 : 15;
}
// Those that give one, which goes to memory unless what it met stops it (x87Stores_), and then leaves the stack (x86fGiven_)
static unsigned x86fGive_(unsigned all, uint64_t* low, uint32_t* high) {
	if (all == 037) {
		struct X87Real const r = x87Needs_(0) ? x87Get_(0) : x87Indefinite_;
		*low = r.m;
		*high = r.se;
		return 6;
	}
	if (all >> 3 == 1 || all >> 3 == 5) {
		*low = x87Short_(x87Needs_(0), all >> 3 == 5);
		return all >> 3 == 1 ? 7 : 8;
	}
	*low = (uint64_t) x87Integer_(x87Needs_(0) ? x87At_(0) : x87Open_(x87Indefinite_), 8 * x86fBytes_(all));
	return 33;
}
static inline void x86fGiven_(unsigned all) {
	if (all & 1) {
		x87Pop_();
	}
}
// The shortest way, for the recompiler: of 32 bits or 64, ST with it or to ST; and from ST, which is popped then
static inline uint32_t x86fQuickTake_(unsigned all, uint64_t low, unsigned* clocks) {
	unsigned const reg = all & 7;
	bool const twice = all & 040;
	struct X87Real number;
	if (!x87QuickOpen_(low, twice, &number)) {
		return X87_LONG;
	}
	if (all & 010) {
		if (x87Has_(7)) {
			return X87_LONG;
		}
		x87Turn_(7);
		x87Set_(0, number);
		*clocks = 3;
		return 0;
	}
	if (reg > 5 || (reg & 6) == 2 || !x87Has_(0)) {
		return X87_LONG;
	}
	uint32_t const seen = x87QuickOperate_(reg, x87Get_(0), number, &number);
	if (seen != X87_LONG) {
		x87Set_(0, number);
		*clocks = reg == 1 ? (twice ? 14 : 11) : x87OperateTime_(reg);
	}
	return seen;
}
static inline uint32_t x86fQuickGive_(unsigned all, uint64_t* low, unsigned* clocks) {
	bool const twice = all & 040;
	uint32_t const seen = x87Has_(0) ? x87QuickShort_(x87Get_(0), twice, low) : X87_LONG;
	if (seen != X87_LONG) {
		x86fGiven_(all);
		*clocks = twice ? 8 : 7;
	}
	return seen;
}

// Those with an operand in memory; what it takes in clocks, 0 if there is none such
static unsigned x86fMemory_(const struct X86eOperand* o, unsigned op) {
	unsigned const n = x86eNow_.size, all = op << 3 | o->reg, bytes = x86fBytes_(all);
	bool const protects = x86eProtected_();
	enum X86fUse const use = x86fUse_(all);
	if (use == X86F_TAKES) {
		uint64_t const low = bytes < 8 ? x86fRead_(o, 0, bytes) : x86fRead64_(o);
		return x86fTake_(all, low, bytes == 10 ? x86fRead_(o, 8, 2) : 0);
	}
	if (use == X86F_GIVES) {
		uint64_t low = 0;
		uint32_t high = 0;
		unsigned const clocks = x86fGive_(all, &low, &high);
		if (!x87Stores_()) {
			return clocks;
		}
		if (bytes < 8) {
			x86eWrite_(o->segment, o->offset, bytes, (uint32_t) low);
		} else {
			x86eReady_(o->segment, o->offset, bytes, X86_WRITABLE);
			x86fWrite64_(o, low);
			if (bytes == 10) {
				x86fWrite_(o, 8, 2, high);
			}
		}
		x86fGiven_(all);
		return clocks;
	}
	switch (all) {
	case 074: {
		uint8_t data[10];
		for (unsigned i = 0; i < 10; i++) {
			data[i] = (uint8_t) x86fRead_(o, i, 1);
		}
		x87Push_(x87FromDecimal_(data));
		return 75;
	}
	case 076: {
		uint8_t data[10];
		x87Decimal_(x87Needs_(0) ? x87At_(0) : x87Open_(x87Indefinite_), data);
		if (x87Stores_()) {
			x86eReady_(o->segment, o->offset, 10, X86_WRITABLE);
			for (unsigned i = 0; i < 10; i++) {
				x86fWrite_(o, i, 1, data[i]);
			}
			x87Pop_();
		}
		return 175;
	}
	// The control ones
	case 014: {
		struct X87 f = x86.fpu;
		x86fLoadEnvironment_(o, &f);
		x86.fpu = f;
		x87Summary_();
		return protects ? 34 : 44;
	}
	case 015: x86.fpu.control = (x86fRead_(o, 0, 2) & 0x1f3f) | 0x40; x87Summary_(); return 4;
	case 016:
		x86eReady_(o->segment, o->offset, 7 * n, X86_WRITABLE);
		x86fSaveEnvironment_(o);
		x86.fpu.control |= 0x3f;
		x87Summary_();
		return protects ? 56 : 67;
	case 017: x86fWrite_(o, 0, 2, x86.fpu.control); return 3;
	case 054: {
		struct X87 f = x86.fpu;
		x86fLoadEnvironment_(o, &f);
		for (unsigned i = 0; i < 8; i++) {
			unsigned const at = ((f.status >> 11) + i) & 7;
			uint32_t const from = 7 * n + 10 * i, low = x86fRead_(o, from, 4);
			f.m[at] = low | (uint64_t) x86fRead_(o, from + 4, 4) << 32;
			f.se[at] = (uint16_t) x86fRead_(o, from + 8, 2);
		}
		x86.fpu = f;
		x87Summary_();
		return protects ? 120 : 131;
	}
	case 056:
		x86eReady_(o->segment, o->offset, 7 * n + 80, X86_WRITABLE);
		x86fSaveEnvironment_(o);
		for (unsigned i = 0; i < 8; i++) {
			struct X87Real const r = x87Get_(i);
			uint32_t const to = 7 * n + 10 * i;
			x86fWrite_(o, to, 4, (uint32_t) r.m);
			x86fWrite_(o, to + 4, 4, (uint32_t) (r.m >> 32));
			x86fWrite_(o, to + 8, 2, r.se);
		}
		x87Initialize_();
		return protects ? 143 : 154;
	case 057: x86fWrite_(o, 0, 2, x86.fpu.status); return 3;
	default: return 0;
	}
}

static void x86fEscape_(unsigned op) {
	op &= 7;
	unsigned const second = x86eFetch_(1);
	x86.ip--;
	struct X86eOperand const o = x86eModRm_();
	unsigned const all = op << 3 | o.reg, byte = 0xc0 | o.reg << 3 | o.rm;
	// Those for control don't leave their address, and some don't wait
	bool const waits = o.memory ? all != 016 && all != 017 && all != 056 && all != 057 : all != 034 && all != 074;
	bool const controls = !waits || (o.memory && (all == 014 || all == 015 || all == 054));
	unsigned clocks = 0;
	if (o.memory ? all == 011 || all == 031 || all == 034 || all == 036 || all == 051 || all == 055 || all == 071
		: x87Undefined_(op, byte)) {
		x86pUndefined_();
	}
	if (waits && !x86fReady_()) {
		return;
	}
	if (controls) {
		if (o.memory) {
			clocks = x86fMemory_(&o, op);
		} else if (byte == 0xe0 && op == 7) {
			X86P_R16(X86_AX) = x86.fpu.status;
			clocks = 3;
		} else if (byte == 0xe3) {
			x87Initialize_();
			clocks = 17;
		} else {
			if (byte == 0xe2) {
				x86.fpu.status &= 0x7f00;
				x86.fpu.ignored = 0;
			}
			clocks = byte == 0xe2 ? 7 : 3;   // (and what the 8087 and 80287 had: nothing now)
		}
		x86eClocks_(0, clocks);
		return;
	}
	x87Begin_();
	clocks = o.memory ? x86fMemory_(&o, op) : x87Registers_(op, byte);
	x87End_();
	x86.fpu.ip = x86pFirst_;
	x86.fpu.cs = x86.s[X86_CS];
	x86.fpu.opcode = (uint16_t) (op << 8 | second);
	if (o.memory) {
		x86.fpu.data = o.offset;
		x86.fpu.ds = x86.s[o.segment];
	}
	x86eClocks_(0, clocks);
}
