/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// MMX, for x86e.inc. Its eight registers are the significands of the floating-point unit's, by their places and not from the stack's top.
//
// Written from Intel's MMX Technology Programmer's Reference Manual (243007-002), chapters 4 and 5.

typedef uint8_t x86mBytes __attribute__((vector_size(8)));
typedef int8_t x86mSignedBytes __attribute__((vector_size(8)));
typedef uint16_t x86mWords __attribute__((vector_size(8)));
typedef int16_t x86mSignedWords __attribute__((vector_size(8)));
typedef uint32_t x86mLongs __attribute__((vector_size(8)));
typedef int32_t x86mSignedLongs __attribute__((vector_size(8)));

// Whether there is one after 0Fh and this
static bool x86mIs_(unsigned op) {
	static uint16_t const rows[] = { 0xcfff, 0xc0fe };                                                    // 60h, 70h
	static uint16_t const after[] = { 0xbb2e, 0xbb26, 0x772e };                                           // D0h, E0h, F0h
	return op >= 0x60 && op < 0x80 ? rows[(op - 0x60) >> 4] >> (op & 15) & 1 : op >= 0xd0 && op <= 0xff && after[(op >> 4) - 13] >> (op & 15) & 1;
}
// 71h to 73h shift by a number in the program: 2, 4 and 6 of the ModRM byte say how
static inline bool x86mIsShift_(unsigned op) { return op >= 0x71 && op <= 0x73; }
static inline bool x86mShifts_(unsigned op, unsigned reg) { return reg == 2 || reg == 6 || (reg == 4 && op != 0x73); }
// The same shift's opcode by a register
static inline unsigned x86mShift_(unsigned op, unsigned reg) { return op - 0x71 + (reg == 2 ? 0xd1 : reg == 4 ? 0xe1 : 0xf1); }

static inline int x86mClamp_(int a, int least, int most) { return a < least ? least : a > most ? most : a; }

// What an operation makes of its two operands
static uint64_t x86mOperate_(unsigned op, uint64_t first, uint64_t second) {
	union X86mValue { uint64_t all; x86mBytes b; x86mSignedBytes sb; x86mWords w; x86mSignedWords sw; x86mLongs l; x86mSignedLongs sl; } a = { first }, b = { second }, r = { 0 };
	unsigned const by = second > 64 ? 64 : (unsigned) second;
	switch (op) {
	case 0x60: for (unsigned n = 0; n < 4; n++) { r.b[2 * n] = a.b[n]; r.b[2 * n + 1] = b.b[n]; } break;
	case 0x61: for (unsigned n = 0; n < 2; n++) { r.w[2 * n] = a.w[n]; r.w[2 * n + 1] = b.w[n]; } break;
	case 0x62: r.all = (first & 0xffffffff) | second << 32; break;
	case 0x68: for (unsigned n = 0; n < 4; n++) { r.b[2 * n] = a.b[n + 4]; r.b[2 * n + 1] = b.b[n + 4]; } break;
	case 0x69: for (unsigned n = 0; n < 2; n++) { r.w[2 * n] = a.w[n + 2]; r.w[2 * n + 1] = b.w[n + 2]; } break;
	case 0x6a: r.all = first >> 32 | (second >> 32 << 32); break;
	case 0x63: for (unsigned n = 0; n < 4; n++) { r.sb[n] = (int8_t) x86mClamp_(a.sw[n], -128, 127); r.sb[n + 4] = (int8_t) x86mClamp_(b.sw[n], -128, 127); } break;
	case 0x67: for (unsigned n = 0; n < 4; n++) { r.b[n] = (uint8_t) x86mClamp_(a.sw[n], 0, 255); r.b[n + 4] = (uint8_t) x86mClamp_(b.sw[n], 0, 255); } break;
	case 0x6b: for (unsigned n = 0; n < 2; n++) { r.sw[n] = (int16_t) x86mClamp_(a.sl[n], -32768, 32767); r.sw[n + 2] = (int16_t) x86mClamp_(b.sl[n], -32768, 32767); } break;
	case 0x64: r.sb = a.sb > b.sb; break;
	case 0x65: r.sw = a.sw > b.sw; break;
	case 0x66: r.sl = a.sl > b.sl; break;
	case 0x74: r.sb = a.b == b.b; break;
	case 0x75: r.sw = a.w == b.w; break;
	case 0x76: r.sl = a.l == b.l; break;
	case 0xd1: r.w = by > 15 ? r.w : a.w >> (uint16_t) by; break;
	case 0xd2: r.l = by > 31 ? r.l : a.l >> by; break;
	case 0xd3: r.all = by > 63 ? 0 : first >> by; break;
	case 0xe1: r.sw = a.sw >> (int16_t) (by > 15 ? 15 : by); break;
	case 0xe2: r.sl = a.sl >> (int32_t) (by > 31 ? 31 : by); break;
	case 0xf1: r.w = by > 15 ? r.w : a.w << (uint16_t) by; break;
	case 0xf2: r.l = by > 31 ? r.l : a.l << by; break;
	case 0xf3: r.all = by > 63 ? 0 : first << by; break;
	case 0xd5: r.w = a.w * b.w; break;
	case 0xe5: for (unsigned n = 0; n < 4; n++) { r.sw[n] = (int16_t) (a.sw[n] * b.sw[n] >> 16); } break;
	case 0xf5: for (unsigned n = 0; n < 2; n++) { r.l[n] = (uint32_t) (a.sw[2 * n] * b.sw[2 * n]) + (uint32_t) (a.sw[2 * n + 1] * b.sw[2 * n + 1]); } break;
	case 0xd8: r.b = (a.b - b.b) & (x86mBytes) (a.b > b.b); break;
	case 0xd9: r.w = (a.w - b.w) & (x86mWords) (a.w > b.w); break;
	case 0xdc: r.b = a.b + b.b; r.b |= (x86mBytes) (r.b < a.b); break;
	case 0xdd: r.w = a.w + b.w; r.w |= (x86mWords) (r.w < a.w); break;
	case 0xe8: for (unsigned n = 0; n < 8; n++) { r.sb[n] = (int8_t) x86mClamp_(a.sb[n] - b.sb[n], -128, 127); } break;
	case 0xe9: for (unsigned n = 0; n < 4; n++) { r.sw[n] = (int16_t) x86mClamp_(a.sw[n] - b.sw[n], -32768, 32767); } break;
	case 0xec: for (unsigned n = 0; n < 8; n++) { r.sb[n] = (int8_t) x86mClamp_(a.sb[n] + b.sb[n], -128, 127); } break;
	case 0xed: for (unsigned n = 0; n < 4; n++) { r.sw[n] = (int16_t) x86mClamp_(a.sw[n] + b.sw[n], -32768, 32767); } break;
	case 0xdb: r.all = first & second; break;
	case 0xdf: r.all = ~first & second; break;
	case 0xeb: r.all = first | second; break;
	case 0xef: r.all = first ^ second; break;
	case 0xf8: r.b = a.b - b.b; break;
	case 0xf9: r.w = a.w - b.w; break;
	case 0xfa: r.l = a.l - b.l; break;
	case 0xfc: r.b = a.b + b.b; break;
	case 0xfd: r.w = a.w + b.w; break;
	case 0xfe: r.l = a.l + b.l; break;
	default: break;
	}
	return r.all;
}
// Any of them but EMMS makes the whole stack full, and its top the first place
static inline void x86mFill_(void) {
	x86.fpu.status &= 0xc7ff;
	x86.fpu.used = 0xff;
}
static inline void x86mSet_(unsigned to, uint64_t data) {
	x86.fpu.m[to] = data;
	x86.fpu.se[to] = 0xffff;
}

static void x86mRun_(unsigned op) {
	if (x86.model != X86_PENTIUM_MMX || !x86mIs_(op) || x86.cr0 & X86_EM) {
		x86pUndefined_();
	}
	struct X86eOperand o = { 0 };
	if (op != 0x77) {
		o = x86eModRm_();
	}
	unsigned const by = x86mIsShift_(op) ? x86eFetch_(1) : 0;
	if (x86mIsShift_(op) && (o.memory || !x86mShifts_(op, o.reg))) {
		x86pUndefined_();
	}
	if (x86.cr0 & X86_TS) {
		x86pRaise_(X86P_NM, false, 0);
	}
	if (!x86fReady_()) {
		return;
	}
	switch (op) {
	case 0x77:
		x86mFill_();
		x86.fpu.used = 0;
		return;
	case 0x6e: {
		uint32_t const data = o.memory ? x86fRead_(&o, 0, 4) : x86.r[o.rm];
		x86mFill_();
		x86mSet_(o.reg, data);
		return;
	}
	case 0x7e:
		if (o.memory) {
			x86fWrite_(&o, 0, 4, (uint32_t) x86.fpu.m[o.reg]);
		} else {
			x86.r[o.rm] = (uint32_t) x86.fpu.m[o.reg];
		}
		x86mFill_();
		return;
	case 0x7f:
		if (o.memory) {
			x86fWrite64_(&o, x86.fpu.m[o.reg]);
		}
		x86mFill_();
		if (!o.memory) {
			x86mSet_(o.rm, x86.fpu.m[o.reg]);
		}
		return;
	case 0x71 ... 0x73:
		x86mFill_();
		x86mSet_(o.rm, x86mOperate_(x86mShift_(op, o.reg), x86.fpu.m[o.rm], by));
		return;
	default: {
		// (The low halves are unpacked from 32 bits of memory)
		uint64_t const data = !o.memory ? x86.fpu.m[o.rm] : op < 0x63 ? x86fRead_(&o, 0, 4) : x86fRead64_(&o);
		x86mFill_();
		x86mSet_(o.reg, op == 0x6f ? data : x86mOperate_(op, x86.fpu.m[o.reg], data));
	}
	}
}
