/* Copyright (c) Karl Stenerud
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later */

// The Motorola MC68EC020 for the machine that includes this, from Motorola's M68020 User's Manual and M68000 Family Programmer's
// Reference Manual. What they leave undefined (the condition codes of decimal arithmetic, CHK and divisions that overflow) is as
// MAME's cpu/m68000 has it (Karl Stenerud, BSD-3-Clause; see LICENSES). Before it, the includer defines:
//   m68020                                its struct M68020 (an lvalue)
//   M68020_IDLE(clocks)                   the clock moved on, with no bus cycle
//   M68020_READ(size, address)            1, 2 or 4 bytes from its bus, at any address: one that crosses a longword or meets a
//                                         narrower port takes more bus cycles, which are the bus's to make
//   M68020_WRITE(size, address, data)
//   M68020_FETCH(address)                 a longword of the program, always aligned
//   M68020_LEVEL()                        the interrupt level asked for, 0 to 7: looked at once an instruction, at its start
//   M68020_ACKNOWLEDGE(level)             the vector number (24 + level for an autovector)
// and may define:
//   M68020_READ_SPACE(size, address, fc)  MOVES's accesses, with their function code (without them, M68020_READ and _WRITE)
//   M68020_WRITE_SPACE(size, address, data, fc)
//   M68020_CACHE(bits)                    CACR was written (bit 0 enable, 1 freeze, 2 clear CAAR's entry, 3 clear all)
//                                         with M68020_MC68030: 4 burst, 8 the data cache's enable, 9 freeze, 10 clear CAAR's entry,
//                                         11 clear all, 12 burst, 13 write allocate
//   M68020_MC68030                        1: the processor is an MC68EC030
//   M68020_ACCESS                         with it, its seven longwords of access control registers: TT0, TT1, TC, SRP, CRP
//   M68020_ACCESS_STATUS                  and their status, a uint16_t
//   M68020_RESETS()                       the RESET instruction
//   M68020_STOPPED()                      time passes until an interrupt comes (without it, 4 clocks at a time)
// and gets m68020Power, m68020Reset, m68020Instruction (takes an interrupt or executes one instruction), m68020Status,
// and m68020Loaded to call after a saved struct is put back.
//
// Time. The processor counts the clocks between its bus cycles, in the order it does things; each bus cycle's own (3 with no
// waits) are the bus's to count, inside M68020_READ and M68020_WRITE. The two add up to the manual's cache case (8.2): the program
// comes from the cache and nothing overlaps. m20_instruction() is the one place that asks for the program: a machine that wants the
// cache's misses, or a slow port's fetches, puts them there or in its M68020_FETCH.
//
// The program is read a longword at a time and held, so a write to a longword already held isn't seen until the program jumps.

#include <stdbool.h>
#include <string.h>

#define ALWAYS static inline __attribute__((always_inline))
#define M20_RARE(x) __builtin_expect(!!(x), 0)
#define cpu m68020
#ifndef M68020_READ_SPACE
#define M68020_READ_SPACE(size, address, fc) ((void) (fc), M68020_READ(size, address))
#define M68020_WRITE_SPACE(size, address, data, fc) ((void) (fc), M68020_WRITE(size, address, data))
#endif
#ifndef M68020_CACHE
#define M68020_CACHE(bits) ((void) (bits))
#endif
#ifndef M68020_MC68030
#define M68020_MC68030 0
#endif
#if !M68020_MC68030
#define M68020_ACCESS ((uint32_t*) NULL)
#define M68020_ACCESS_STATUS (*(uint16_t*) NULL)
#endif
#ifndef M68020_RESETS
#define M68020_RESETS() ((void) 0)
#endif
#ifndef M68020_STOPPED
#define M68020_STOPPED() M68020_IDLE(4)
#endif

// Operands' addressing modes
enum { M20_Dn, M20_An, M20_Ind, M20_Post, M20_Pre, M20_Disp, M20_Index, M20_AbsW, M20_AbsL, M20_PcDisp, M20_PcIndex, M20_Imm };
// The clocks each takes, by what is done with it: fetched; fetched after an immediate of a word (or an extension word) or a longword;
// its address alone; that after a word; jumped to
enum { M20_Fetch, M20_FetchW, M20_FetchL, M20_Calculate, M20_CalculateW, M20_Jump };
enum { M20_Add, M20_Sub, M20_And, M20_Or, M20_Eor, M20_Cmp };
enum { M20_Byte = 1, M20_Word = 2, M20_Long = 4 };

ALWAYS uint32_t m20_clip(int const size, uint32_t const v) { return size == 1 ? (uint8_t) v : size == 2 ? (uint16_t) v : v; }
ALWAYS uint32_t m20_extend(int const size, uint32_t const v) { return size == 1 ? (uint32_t) (int8_t) v : size == 2 ? (uint32_t) (int16_t) v : v; }
ALWAYS void m20_setD(int const size, unsigned const n, uint32_t const v) {  // v: clipped
	cpu.r[n] = size == 4 ? v : size == 2 ? (cpu.r[n] & 0xFFFF0000) | v : (cpu.r[n] & 0xFFFFFF00) | v;
}
#define OP cpu.ir
#define DX (cpu.ir >> 9 & 7)
#define DY (cpu.ir & 7)
#define AX (8 + (cpu.ir >> 9 & 7))
#define AY (8 + (cpu.ir & 7))

// The program

ALWAYS uint32_t m20_instruction(uint32_t const address) { return M68020_FETCH(address); }

ALWAYS uint32_t m20_word(void) {
	uint32_t const at = cpu.pc, whole = at & ~3u;
	cpu.pc = at + 2;
	if (whole != cpu.held) {
		cpu.held = whole;
		cpu.holding = m20_instruction(whole);
	}
	return at & 2 ? cpu.holding & 0xFFFF : cpu.holding >> 16;
}

ALWAYS uint32_t m20_long(void) {
	uint32_t const high = m20_word();
	return high << 16 | m20_word();
}

ALWAYS uint32_t m20_immediate(int const size) { return size == 4 ? m20_long() : m20_clip(size, m20_word()); }

static void m20_addressError(uint32_t to);

ALWAYS void m20_jump(uint32_t const to) {
	cpu.pc = to;
	cpu.held = 1;
	cpu.flow = true;
	if (M20_RARE(to & 1)) m20_addressError(to);
}

// The status register

ALWAYS unsigned m20_ccr(void) { return (cpu.x & 1) << 4 | cpu.n >> 31 << 3 | (unsigned) !cpu.z << 2 | cpu.v >> 31 << 1 | (cpu.c & 1); }

ALWAYS void m20_setCcr(unsigned const v) {
	cpu.x = v >> 4 & 1, cpu.n = v << 28, cpu.z = ~v & 4, cpu.v = v << 30, cpu.c = v & 1;
}

static unsigned m68020Status(void) { return (unsigned) cpu.t1 << 15 | (unsigned) cpu.t0 << 14 | (unsigned) cpu.s << 13 | (unsigned) cpu.m << 12 | (unsigned) cpu.i << 8 | m20_ccr(); }

ALWAYS int m20_stack(void) { return !cpu.s ? 0 : cpu.m ? 2 : 1; }

static void m20_mode(bool const s, bool const m) {
	cpu.sp[m20_stack()] = cpu.r[15];
	cpu.s = s, cpu.m = m;
	cpu.r[15] = cpu.sp[m20_stack()];
}

ALWAYS void m20_settle(void) { cpu.slow = cpu.t1 || cpu.t0 || cpu.stopped || cpu.halted; }

static void m20_setStatus(unsigned const v) {
	m20_setCcr(v);
	cpu.i = v >> 8 & 7;
	cpu.t1 = v >> 15 & 1, cpu.t0 = v >> 14 & 1;
	m20_mode(v >> 13 & 1, v >> 12 & 1);
	m20_settle();
}

ALWAYS bool m20_condition(int const cc) {
	switch (cc) {
	case 0: return true;
	case 1: return false;
	case 2: return !cpu.c && cpu.z;                         // HI
	case 3: return cpu.c || !cpu.z;                         // LS
	case 4: return !cpu.c;                                  // CC
	case 5: return cpu.c;                                   // CS
	case 6: return cpu.z;                                   // NE
	case 7: return !cpu.z;                                  // EQ
	case 8: return !(cpu.v >> 31);                          // VC
	case 9: return cpu.v >> 31;                             // VS
	case 10: return !(cpu.n >> 31);                         // PL
	case 11: return cpu.n >> 31;                            // MI
	case 12: return !((cpu.n ^ cpu.v) >> 31);               // GE
	case 13: return (cpu.n ^ cpu.v) >> 31;                  // LT
	case 14: return cpu.z && !((cpu.n ^ cpu.v) >> 31);      // GT
	default: return !cpu.z || (cpu.n ^ cpu.v) >> 31;        // LE
	}
}

// Exceptions

// A stack frame (6.4) of format 0, 1 or 2 on the supervisor stack in use
static void m20_frame(unsigned const format, unsigned const vector, unsigned const sr, uint32_t const pc, uint32_t const address) {
	uint32_t const sp = cpu.r[15] -= format == 2 ? 12 : 8;
	if (format == 2) M68020_WRITE(4, sp + 8, address);
	M68020_WRITE(2, sp + 6, format << 12 | vector << 2);
	M68020_WRITE(4, sp + 2, pc);
	M68020_WRITE(2, sp, sr);
}

static unsigned m20_supervise(void) {  // the status register as it was
	unsigned const sr = m68020Status();
	cpu.t1 = cpu.t0 = false;
	m20_mode(true, cpu.m);
	m20_settle();
	return sr;
}

static void m20_exception(unsigned const format, unsigned const vector, uint32_t const pc, uint32_t const address, int const clocks) {
	unsigned const sr = m20_supervise();
	M68020_IDLE(clocks);
	m20_frame(format, vector, sr, pc, address);
	m20_jump(M68020_READ(4, cpu.vbr + vector * 4));
}

static void m20_trap(unsigned const vector) { m20_exception(2, vector, cpu.pc, cpu.start, 7); }       // the instruction asked for it: it is done
static void m20_refuse(unsigned const vector) {                                                           // it isn't executed
	m20_exception(0, vector, cpu.start, 0, 5);
	cpu.refused = true;
}

// The program can't be at an odd address. The frame is the short one for bus faults; the pipe's words and the internal registers in
// it are nothing.
static void __attribute__((noinline, cold)) m20_addressError(uint32_t const to) {
	if (cpu.faulting) {
		cpu.halted = cpu.slow = true;
		return;
	}
	cpu.faulting = cpu.refused = true;
	unsigned const sr = m20_supervise();
	M68020_IDLE(10);
	uint32_t const sp = cpu.r[15] -= 32;
	for (unsigned i = 0x1C; i >= 0x14; i -= 4) M68020_WRITE(4, sp + i, 0);
	M68020_WRITE(4, sp + 0x10, to);
	M68020_WRITE(4, sp + 0x0C, 0);
	M68020_WRITE(4, sp + 8, 0x5000 | (sr & 0x2000 ? 6 : 2));  // the special status word: stage B's fetch faulted, and its space
	M68020_WRITE(2, sp + 6, 0xA000 | M68020_ADDRESS_ERROR << 2);
	M68020_WRITE(4, sp + 2, to);
	M68020_WRITE(2, sp, sr);
	m20_jump(M68020_READ(4, cpu.vbr + M68020_ADDRESS_ERROR * 4));
	cpu.faulting = false;
}

static void __attribute__((noinline)) m20_interrupt(unsigned const level) {
	unsigned const sr = m20_supervise(), vector = M68020_ACKNOWLEDGE(level);
	cpu.i = level;
	cpu.stopped = false;
	m20_settle();
	M68020_IDLE(cpu.m ? 14 : 11);  // (3 of them the acknowledge cycle's)
	m20_frame(0, vector, sr, cpu.pc, 0);
	if (cpu.m) {
		m20_mode(true, false);
		m20_frame(1, vector, sr | 0x2000, cpu.pc, 0);
	}
	m20_jump(M68020_READ(4, cpu.vbr + vector * 4));
}

// Operands

// (d8,An,Xn) and its longer forms (the Programmer's Reference Manual's 2.2). moved: the destination of a MOVE; far: what the longer
// ones take beyond the table's (d8,An,Xn)
static uint32_t m20_index(uint32_t base, int const far, bool const moved) {
	uint32_t const w = m20_word();
	uint32_t x = cpu.r[w >> 12];
	if (!(w & 0x800)) x = (uint32_t) (int16_t) x;
	x <<= w >> 9 & 3;
	if (!(w & 0x100)) return base + x + (uint32_t) (int8_t) w;
	int clocks = 0;
	if (w & 0x80) base = 0;
	if (w & 0x40) x = 0;
	if ((w & 0x30) == 0x20) {
		base += (uint32_t) (int16_t) m20_word();
		clocks = 2;
	} else if ((w & 0x30) == 0x30) {
		base += m20_long();
		clocks = 6;
	}
	if (!(w & 7)) {
		M68020_IDLE(clocks + far + moved);
		return base + x;
	}
	uint32_t outer = 0;
	if ((w & 3) == 2) outer = (uint32_t) (int16_t) m20_word();
	else if ((w & 3) == 3) outer = m20_long();
	M68020_IDLE(clocks + far + 2 + (w & 2) + (moved && (w & 3) == 3));  // (and its read's 3)
	return w & 4 ? M68020_READ(4, base) + x + outer : M68020_READ(4, base + x) + outer;
}

static int8_t const m20Clocks[6][12] = {
	// Dn An (An) (An)+ -(An) (d16,An) (d8,An,Xn) xxx.W xxx.L (d16,PC) (d8,PC,Xn) #
	{ 0, 0, 1, 1, 2, 2, 4, 1, 1, 2, 4, 2 },  // (these three less the operand's own read)
	{ 2, 0, 1, 3, 2, 2, 6, 2, 3, 2, 6, 4 },
	{ 4, 0, 1, 5, 4, 4, 8, 4, 5, 4, 8, 6 },
	{ 0, 0, 2, 2, 2, 2, 4, 2, 4, 2, 4, 0 },
	{ 2, 0, 2, 4, 2, 4, 6, 4, 4, 4, 6, 0 },
	{ 0, 0, 2, 0, 0, 4, 6, 2, 2, 4, 6, 0 },
};

ALWAYS uint32_t m20_step(int const size, unsigned const n) { return size == 1 ? 1 + (n == 7) : (uint32_t) size; }

ALWAYS uint32_t m20_where(int const ea, unsigned const n, int const size, int const far, bool const moved) {
	uint32_t* const a = &cpu.r[8 + n];
	uint32_t at;
	switch (ea) {
	case M20_Ind: return *a;
	case M20_Post: at = *a; *a = at + m20_step(size, n); return at;
	case M20_Pre: return *a -= m20_step(size, n);
	case M20_Disp: return *a + (uint32_t) (int16_t) m20_word();
	case M20_Index: return m20_index(*a, far, moved);
	case M20_AbsW: return (uint32_t) (int16_t) m20_word();
	case M20_AbsL: return m20_long();
	case M20_PcDisp: at = cpu.pc; return at + (uint32_t) (int16_t) m20_word();
	default: return m20_index(cpu.pc, far, moved);
	}
}

ALWAYS uint32_t m20_address(int const kind, int const ea, int const size) {
	uint32_t const at = m20_where(ea, DY, size, kind == M20_Calculate || kind == M20_CalculateW ? 2 : 0, false);
	M68020_IDLE(m20Clocks[kind][ea]);
	return at;
}

ALWAYS uint32_t m20_operand(int const kind, int const size, int const ea) {
	switch (ea) {
	case M20_Dn: case M20_An:
		if (kind != M20_Fetch) M68020_IDLE(m20Clocks[kind][ea]);
		return m20_clip(size, cpu.r[(ea == M20_An) * 8 + DY]);
	case M20_Imm:
		M68020_IDLE(m20Clocks[kind][ea] + (size == 4 ? 2 : 0));
		return m20_immediate(size);
	default: {
		uint32_t const at = m20_address(kind, ea, size);
		return M68020_READ(size, at);
	}
	}
}

// Arithmetic. Operands are worked on at the top of 32 bits, so that every size sets the condition codes alike.

ALWAYS uint32_t m20_add(int const size, uint32_t const s, uint32_t const d) {
	int const up = 32 - size * 8;
	uint32_t const a = s << up, b = d << up, r = a + b;
	cpu.n = cpu.z = r, cpu.v = (a ^ r) & (b ^ r), cpu.c = cpu.x = r < a;
	return r >> up;
}

ALWAYS uint32_t m20_compare(int const size, uint32_t const s, uint32_t const d) {
	int const up = 32 - size * 8;
	uint32_t const a = s << up, b = d << up, r = b - a;
	cpu.n = cpu.z = r, cpu.v = (a ^ b) & (r ^ b), cpu.c = b < a;
	return r >> up;
}

ALWAYS uint32_t m20_subtract(int const size, uint32_t const s, uint32_t const d) {
	uint32_t const r = m20_compare(size, s, d);
	cpu.x = cpu.c;
	return r;
}

ALWAYS uint32_t m20_addX(int const size, uint32_t const s, uint32_t const d) {
	int const up = 32 - size * 8;
	uint32_t const a = s << up, b = d << up, r = a + b + (cpu.x << up);
	cpu.n = r, cpu.z |= r, cpu.v = (a ^ r) & (b ^ r), cpu.c = cpu.x = ((a & b) | (~r & (a | b))) >> 31;
	return r >> up;
}

ALWAYS uint32_t m20_subtractX(int const size, uint32_t const s, uint32_t const d) {
	int const up = 32 - size * 8;
	uint32_t const a = s << up, b = d << up, r = b - a - (cpu.x << up);
	cpu.n = r, cpu.z |= r, cpu.v = (a ^ b) & (r ^ b), cpu.c = cpu.x = ((a & ~b) | (r & (a | ~b))) >> 31;
	return r >> up;
}

ALWAYS uint32_t m20_logic(int const size, uint32_t const r) {  // r: clipped
	cpu.n = r << (32 - size * 8), cpu.z = r, cpu.v = cpu.c = 0;
	return r;
}

ALWAYS uint32_t m20_alu(int const what, int const size, uint32_t const s, uint32_t const d) {
	switch (what) {
	case M20_Add: return m20_add(size, s, d);
	case M20_Sub: return m20_subtract(size, s, d);
	case M20_And: return m20_logic(size, m20_clip(size, s & d));
	case M20_Or: return m20_logic(size, m20_clip(size, s | d));
	case M20_Eor: return m20_logic(size, m20_clip(size, s ^ d));
	default: return m20_compare(size, s, d);
	}
}

static uint32_t m20_addDecimal(uint32_t const s, uint32_t const d) {
	uint32_t r = (s & 15) + (d & 15) + cpu.x;
	uint32_t const correct = r > 9 ? 6 : 0;
	r += (s & 0xF0) + (d & 0xF0);
	uint32_t const before = ~r;
	r += correct;
	cpu.c = cpu.x = r > 0x9F;
	if (cpu.c) r -= 0xA0;
	cpu.v = (before & r) << 24, cpu.n = r << 24;
	r &= 0xFF;
	cpu.z |= r;
	return r;
}

static uint32_t m20_subtractDecimal(uint32_t const s, uint32_t const d) {
	uint32_t r = (d & 15) - (s & 15) - cpu.x;
	uint32_t const correct = r > 15 ? 6 : 0;
	r += (d & 0xF0) - (s & 0xF0);
	uint32_t const before = r;
	cpu.c = cpu.x = r > 0xFF || r < correct;
	if (r > 0xFF) r += 0xA0;
	r = (r - correct) & 0xFF;
	cpu.v = (before & ~r) << 24, cpu.n = r << 24;
	cpu.z |= r;
	return r;
}

// The instructions. Each is a function of an operand's addressing mode and two more things, all constants where it is used (the lists
// at the end), so that every opcode gets code of its own. The clocks are the manual's less those of the bus cycles.

#define M20_INSTRUCTION(name) ALWAYS void m20i_##name(int const ea, int const a, int const b)
#define M20_UNUSED(x) (void) (x)

M20_INSTRUCTION(move) {  // a: the destination, b: the size
	uint32_t const v = m20_operand(M20_Fetch, b, ea);
	bool const kept = ea == M20_Dn || ea == M20_An || ea == M20_Imm;  // the source took no bus cycle: the destination's address waits for it
	if (a == M20_Dn) {
		M68020_IDLE(2);
		m20_setD(b, DX, m20_logic(b, v));
		return;
	}
	if (a == M20_An) {
		M68020_IDLE(2);
		cpu.r[AX] = m20_extend(b, v);
		return;
	}
	uint32_t const at = m20_where(a, DX, b, 0, true);
	int const clocks = a == M20_AbsL ? 2 + kept : a == M20_Index ? (ea == M20_Dn || ea == M20_An ? 4 : 2) : !kept ? 0 : a == M20_Pre || a == M20_Disp ? 2 : 1;
	if (clocks) M68020_IDLE(clocks);
	m20_logic(b, v);
	M68020_WRITE(b, at, v);
}

M20_INSTRUCTION(toRegister) {  // a: what, b: the size
	uint32_t const s = m20_operand(M20_Fetch, b, ea), r = m20_alu(a, b, s, m20_clip(b, cpu.r[DX]));
	M68020_IDLE(2);
	if (a != M20_Cmp) m20_setD(b, DX, r);
}

M20_INSTRUCTION(toAddress) {
	uint32_t const s = m20_extend(b, m20_operand(M20_Fetch, b, ea));
	M68020_IDLE(a == M20_Cmp || (M68020_MC68030 && b == 2) ? 4 : 2);
	if (a == M20_Cmp) m20_compare(4, s, cpu.r[AX]);
	else cpu.r[AX] += a == M20_Add ? s : -s;
}

// An operand changed where it is
ALWAYS void m20_change(int const kind, int const what, int const size, int const ea, uint32_t const s) {
	if (ea == M20_Dn) {
		if (kind != M20_Fetch) M68020_IDLE(m20Clocks[kind][ea]);
		M68020_IDLE(2);
		m20_setD(size, DY, m20_alu(what, size, s, m20_clip(size, cpu.r[DY])));
		return;
	}
	uint32_t const at = m20_address(kind, ea, size), r = m20_alu(what, size, s, M68020_READ(size, at));
	M68020_IDLE(1);
	M68020_WRITE(size, at, r);
}

M20_INSTRUCTION(toOperand) { m20_change(M20_Fetch, a, b, ea, m20_clip(b, cpu.r[DX])); }

M20_INSTRUCTION(immediate) {
	uint32_t const s = m20_immediate(b);
	int const kind = b == 4 ? M20_FetchL : M20_FetchW;
	if (a != M20_Cmp) {
		m20_change(kind, a, b, ea, s);
		return;
	}
	m20_compare(b, s, m20_operand(kind, b, ea));
	M68020_IDLE(2);
}

M20_INSTRUCTION(quick) {
	uint32_t const s = ((DX - 1u) & 7) + 1;
	if (ea == M20_An) {
		M68020_IDLE(2);
		cpu.r[AY] += a == M20_Add ? s : -s;
	} else {
		m20_change(M20_Fetch, a, b, ea, s);
	}
}

M20_INSTRUCTION(moveq) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(2);
	cpu.r[DX] = m20_logic(4, m20_extend(1, OP));
}

M20_INSTRUCTION(immediateStatus) {  // b: a byte is the condition codes, a word all of it
	uint32_t const s = m20_word();
	if (b == 2 && M20_RARE(!cpu.s)) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	unsigned const sr = m68020Status(), r = a == M20_And ? sr & s : a == M20_Or ? sr | s : sr ^ s;
	M20_UNUSED(ea);
	M68020_IDLE(12);
	cpu.flow |= b == 2;
	if (b == 1) m20_setCcr(r);
	else m20_setStatus(r);
}

M20_INSTRUCTION(tst) {
	M20_UNUSED(a);
	m20_logic(b, m20_operand(M20_Fetch, b, ea));
	M68020_IDLE(2);
}

M20_INSTRUCTION(clr) {
	M20_UNUSED(a);
	m20_logic(b, 0);
	if (ea == M20_Dn) {
		M68020_IDLE(2);
		m20_setD(b, DY, 0);
		return;
	}
	uint32_t const at = m20_address(M20_Calculate, ea, b);
	M68020_IDLE(1);
	M68020_WRITE(b, at, 0);
}

enum { M20_Neg, M20_Negx, M20_Not, M20_Nbcd };
ALWAYS uint32_t m20_one(int const what, int const size, uint32_t const d) {
	switch (what) {
	case M20_Neg: return m20_subtract(size, d, 0);
	case M20_Negx: return m20_subtractX(size, d, 0);
	case M20_Not: return m20_logic(size, m20_clip(size, ~d));
	default: {
		uint32_t r = 0u - d - cpu.x;
		cpu.v = 0;
		cpu.c = cpu.x = r != 0;
		if (r) {
			uint32_t const before = r;
			if (!((r | d) & 15)) r = (r & 0xF0) | 6;
			r = (r + 0x9A) & 0xFF;
			cpu.v = (before & ~r) << 24;
			cpu.z |= r;
		}
		cpu.n = r << 24;
		return r;
	}
	}
}

M20_INSTRUCTION(one) {  // a: what
	if (ea == M20_Dn) {
		M68020_IDLE(a == M20_Nbcd ? 6 : 2);
		m20_setD(b, DY, m20_one(a, b, m20_clip(b, cpu.r[DY])));
		return;
	}
	uint32_t const at = m20_address(M20_Fetch, ea, b), r = m20_one(a, b, M68020_READ(b, at));
	M68020_IDLE(a == M20_Nbcd ? 3 : 1);
	M68020_WRITE(b, at, r);
}

M20_INSTRUCTION(ext) {  // a: from, b: to
	M20_UNUSED(ea);
	M68020_IDLE(4);
	m20_setD(b, DY, m20_logic(b, m20_clip(b, m20_extend(a, cpu.r[DY]))));
}

M20_INSTRUCTION(swap) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(4);
	cpu.r[DY] = m20_logic(4, cpu.r[DY] >> 16 | cpu.r[DY] << 16);
}

M20_INSTRUCTION(exg) {  // ea: of the first, a: of the second
	uint32_t *const x = &cpu.r[ea == M20_An ? AX : DX], *const y = &cpu.r[a == M20_An ? AY : DY], v = *x;
	M20_UNUSED(b);
	M68020_IDLE(2);
	*x = *y, *y = v;
}

// ADDX, SUBX, ABCD and SBCD, on registers or going down in memory
enum { M20_Addx, M20_Subx, M20_Abcd, M20_Sbcd };
ALWAYS uint32_t m20_chain(int const what, int const size, uint32_t const s, uint32_t const d) {
	return what == M20_Addx ? m20_addX(size, s, d) : what == M20_Subx ? m20_subtractX(size, s, d) : what == M20_Abcd ? m20_addDecimal(s, d) : m20_subtractDecimal(s, d);
}
M20_INSTRUCTION(chain) {
	bool const decimal = a == M20_Abcd || a == M20_Sbcd;
	if (ea == M20_Dn) {
		M68020_IDLE(decimal ? 4 : 2);
		m20_setD(b, DX, m20_chain(a, b, m20_clip(b, cpu.r[DY]), m20_clip(b, cpu.r[DX])));
		return;
	}
	M68020_IDLE(decimal ? 7 : 3);
	uint32_t const from = m20_where(M20_Pre, DY, b, 0, false), s = M68020_READ(b, from);
	uint32_t const at = m20_where(M20_Pre, DX, b, 0, false), d = M68020_READ(b, at);
	M68020_WRITE(b, at, m20_chain(a, b, s, d));
}

M20_INSTRUCTION(cmpm) {
	M20_UNUSED(ea), M20_UNUSED(a);
	M68020_IDLE(3);
	uint32_t const from = m20_where(M20_Post, DY, b, 0, false), s = M68020_READ(b, from), at = m20_where(M20_Post, DX, b, 0, false);
	m20_compare(b, s, M68020_READ(b, at));
}

M20_INSTRUCTION(pack) {
	M20_UNUSED(a), M20_UNUSED(b);
	uint32_t v = m20_word();
	if (ea == M20_Dn) {
		M68020_IDLE(6);
		v += cpu.r[DY];
		m20_setD(1, DX, (v >> 4 & 0xF0) | (v & 15));
		return;
	}
	M68020_IDLE(7);
	uint32_t at = m20_where(M20_Pre, DY, 1, 0, false);
	v += M68020_READ(1, at);
	at = m20_where(M20_Pre, DY, 1, 0, false);
	v += M68020_READ(1, at) << 8;
	at = m20_where(M20_Pre, DX, 1, 0, false);
	M68020_WRITE(1, at, (v >> 4 & 0xF0) | (v & 15));
}

M20_INSTRUCTION(unpk) {
	M20_UNUSED(a), M20_UNUSED(b);
	uint32_t const more = m20_word();
	if (ea == M20_Dn) {
		M68020_IDLE(8);
		m20_setD(2, DX, ((cpu.r[DY] << 4 & 0xF00) + (cpu.r[DY] & 15) + more) & 0xFFFF);
		return;
	}
	M68020_IDLE(7);
	uint32_t at = m20_where(M20_Pre, DY, 1, 0, false), v = M68020_READ(1, at);
	v = (v << 4 & 0xF00) + (v & 15) + more;
	at = m20_where(M20_Pre, DX, 1, 0, false);
	M68020_WRITE(1, at, v & 0xFF);
	at = m20_where(M20_Pre, DX, 1, 0, false);
	M68020_WRITE(1, at, v >> 8 & 0xFF);
}

M20_INSTRUCTION(mulW) {  // a: signed
	uint32_t const s = m20_operand(M20_Fetch, 2, ea), d = cpu.r[DX];
	M20_UNUSED(b);
	M68020_IDLE(27);
	cpu.r[DX] = m20_logic(4, a ? (uint32_t) ((int32_t) (int16_t) s * (int16_t) d) : s * (d & 0xFFFF));
}

M20_INSTRUCTION(mulL) {
	uint32_t const w = m20_word();
	uint32_t const s = m20_operand(M20_FetchW, 4, ea), d = cpu.r[w >> 12 & 7];
	uint64_t const r = w & 0x800 ? (uint64_t) ((int64_t) (int32_t) s * (int32_t) d) : (uint64_t) s * d;
	uint32_t const low = (uint32_t) r, high = (uint32_t) (r >> 32);
	M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(43);
	cpu.c = cpu.v = 0;
	if (w & 0x400) {
		cpu.n = high, cpu.z = high | low;
		cpu.r[w & 7] = high;
	} else {
		cpu.n = cpu.z = low;
		cpu.v = high != (w & 0x800 ? (uint32_t) -(int32_t) (low >> 31) : 0) ? 1u << 31 : 0;
	}
	cpu.r[w >> 12 & 7] = low;
}

M20_INSTRUCTION(divW) {  // a: signed
	uint32_t const s = m20_operand(M20_Fetch, 2, ea), d = cpu.r[DX];
	M20_UNUSED(b);
	if (!s) {
		m20_trap(M68020_ZERO_DIVIDE);
		return;
	}
	M68020_IDLE(a ? 56 : 44);
	cpu.c = 0;
	int64_t const q = a ? (int64_t) (int32_t) d / (int16_t) s : (int64_t) (d / s);
	if (a ? q != (int16_t) q : q > 0xFFFF) {
		cpu.v = 1u << 31;
		return;
	}
	uint32_t const rest = a ? (uint32_t) ((int64_t) (int32_t) d % (int16_t) s) : d % s;
	cpu.r[DX] = rest << 16 | m20_logic(2, (uint32_t) q & 0xFFFF);
}

M20_INSTRUCTION(divL) {
	uint32_t const w = m20_word();
	uint32_t const s = m20_operand(M20_FetchW, 4, ea);
	uint32_t *const low = &cpu.r[w >> 12 & 7], *const high = &cpu.r[w & 7];
	M20_UNUSED(a), M20_UNUSED(b);
	if (!s) {
		m20_trap(M68020_ZERO_DIVIDE);
		return;
	}
	M68020_IDLE(w & 0x800 ? 90 : 78);
	uint64_t d = *low, q, rest;
	if (w & 0x400) d |= (uint64_t) *high << 32;
	else if (w & 0x800) d = (uint64_t) (int64_t) (int32_t) d;
	if (w & 0x800) {
		// (By magnitudes: the quotient that doesn't fit in 64 bits is one of those that don't in 32.)
		bool const minus = d >> 63, other = s >> 31;
		uint64_t const top = minus ? 0 - d : d, by = other ? 0u - s : s;
		q = top / by, rest = top % by;
		if (q > 0x7FFFFFFF + (uint64_t) (minus != other)) {
			// (The one 32-bit division whose quotient doesn't fit gives it all the same in MAME; the manual calls it an overflow.)
			cpu.v = 1u << 31;
			return;
		}
		q = minus != other ? 0 - q : q, rest = minus ? 0 - rest : rest;
	} else {
		q = d / s, rest = d % s;
		if (q > 0xFFFFFFFF) {
			cpu.v = 1u << 31;
			return;
		}
	}
	*high = (uint32_t) rest;
	*low = m20_logic(4, (uint32_t) q);
}

M20_INSTRUCTION(chk) {
	int32_t const most = (int32_t) m20_extend(b, m20_operand(M20_Fetch, b, ea)), v = (int32_t) m20_extend(b, cpu.r[DX]);
	M20_UNUSED(a);
	M68020_IDLE(8);
	cpu.z = (uint32_t) v, cpu.v = cpu.c = 0;
	if (v < 0 || v > most) {
		cpu.n = (uint32_t) v;
		m20_trap(M68020_CHK);
	}
}

M20_INSTRUCTION(chk2) {  // and CMP2
	uint32_t const w = m20_word();
	uint32_t const at = m20_address(M20_FetchW, ea, b), low = M68020_READ(b, at), high = M68020_READ(b, at + (uint32_t) b);
	// An address register is compared whole, with the bounds extended to it. The bounds are from one to the other going up, past the
	// top of the numbers too: that is how one instruction serves with a sign and without.
	int const up = w >> 15 ? 0 : 32 - b * 8;
	uint32_t const v = cpu.r[w >> 12] << up, from = m20_extend(b, low) << up, to = m20_extend(b, high) << up;
	M20_UNUSED(a);
	M68020_IDLE(15);
	cpu.c = v - from > to - from, cpu.z = v != from && v != to;
	if (w & 0x800 && cpu.c) m20_trap(M68020_CHK);
}

// Bits

enum { M20_Test, M20_Flip, M20_Clear, M20_Set };
ALWAYS uint32_t m20_bit(int const what, uint32_t const v, uint32_t const bit) {
	cpu.z = v & bit;
	return what == M20_Flip ? v ^ bit : what == M20_Clear ? v & ~bit : what == M20_Set ? v | bit : v;
}
M20_INSTRUCTION(bit) {  // a: what, b: the number is an immediate
	uint32_t const n = b ? m20_word() : cpu.r[DX];
	if (ea == M20_Dn) {
		M68020_IDLE(4);
		cpu.r[DY] = m20_bit(a, cpu.r[DY], 1u << (n & 31));
		return;
	}
	int const kind = b ? M20_FetchW : M20_Fetch;
	if (a == M20_Test) {
		m20_bit(a, m20_operand(kind, 1, ea), 1u << (n & 7));
		M68020_IDLE(4);
		return;
	}
	uint32_t const at = m20_address(kind, ea, 1), r = m20_bit(a, M68020_READ(1, at), 1u << (n & 7));
	M68020_IDLE(1);
	M68020_WRITE(1, at, r);
}

enum { M20_ExtractU = M20_Set + 1, M20_ExtractS, M20_First, M20_Insert };
static uint8_t const m20FieldClocks[8][3] = {  // in a register, in up to 4 bytes, in 5, by the enumerations above
	{ 6, 8, 9 }, { 12, 10, 12 }, { 12, 10, 12 }, { 12, 10, 12 }, { 8, 10, 12 }, { 8, 10, 12 }, { 18, 21, 26 }, { 10, 8, 8 },
};
// The field at the top of 32 bits (v), which mask covers, done to: what goes in its place
ALWAYS uint32_t m20_field(int const what, uint32_t const w, uint32_t v, uint32_t const mask, unsigned const width, uint32_t const offset) {
	uint32_t* const reg = &cpu.r[w >> 12 & 7];
	cpu.v = cpu.c = 0;
	if (what == M20_Insert) v = *reg << (32 - width);
	cpu.n = v, cpu.z = v & mask;
	switch (what) {
	case M20_Flip: return ~v & mask;
	case M20_Clear: return 0;
	case M20_Set: return mask;
	case M20_Insert: return v;
	case M20_ExtractU: *reg = v >> (32 - width); break;
	case M20_ExtractS: *reg = (uint32_t) ((int32_t) v >> (32 - width)); break;
	case M20_First: *reg = offset + (v & mask ? (unsigned) __builtin_clz(v & mask) : width); break;
	}
	return 0;
}
M20_INSTRUCTION(field) {  // a: what
	bool const changes = a == M20_Flip || a == M20_Clear || a == M20_Set || a == M20_Insert;
	uint32_t const w = m20_word(), offset = w & 0x800 ? cpu.r[w >> 6 & 7] : w >> 6 & 31;
	unsigned const width = (((w & 0x20 ? cpu.r[w & 7] : w) - 1) & 31) + 1;
	uint32_t const mask = 0xFFFFFFFFu << (32 - width);
	M20_UNUSED(b);
	if (ea == M20_Dn) {
		unsigned const by = offset & 31;
		uint32_t const v = cpu.r[DY], turned = by ? v << by | v >> (32 - by) : v;
		M68020_IDLE(m20FieldClocks[a][0]);
		uint32_t const r = m20_field(a, w, turned, mask, width, by);  // (the manual doesn't say that BFFFO's offset wraps: as MAME has it)
		if (changes) {
			uint32_t const all = (turned & ~mask) | r;
			cpu.r[DY] = by ? all >> by | all << (32 - by) : all;
		}
		return;
	}
	uint32_t const at = m20_address(M20_CalculateW, ea, 1) + (uint32_t) ((int32_t) offset >> 3);
	unsigned const by = offset & 7, span = by + width;
	int const size = span <= 8 ? 1 : span <= 16 ? 2 : 4, up = 32 - size * 8;
	uint32_t const first = M68020_READ(size, at) << up, last = span > 32 ? M68020_READ(1, at + 4) : 0;
	M68020_IDLE(m20FieldClocks[a][1 + (span > 32)]);
	uint32_t const r = m20_field(a, w, first << by | (by ? last << by >> 8 : 0), mask, width, offset);
	if (changes) {
		M68020_WRITE(size, at, ((first & ~(mask >> by)) | r >> by) >> up);
		if (span > 32) M68020_WRITE(1, at + 4, (last & ~(mask << (8 - by) & 0xFF)) | (r << (8 - by) & 0xFF));
	}
}

// Shifts and rotations

enum { M20_Asr, M20_Asl, M20_Lsr, M20_Lsl, M20_Roxr, M20_Roxl, M20_Ror, M20_Rol };
ALWAYS uint32_t m20_shift(int const what, int const size, uint32_t const v, unsigned const n) {  // v: clipped
	unsigned const bits = (unsigned) size * 8, up = 32 - bits;
	uint32_t const top = v << up;
	uint32_t r = v;
	cpu.v = 0;
	if (what == M20_Roxl || what == M20_Roxr) {
		unsigned k = n % (bits + 1);
		k = what == M20_Roxr && k ? bits + 1 - k : k;
		uint64_t const all = v | (uint64_t) cpu.x << bits;
		uint64_t const turned = k ? all << k | all >> (bits + 1 - k) : all;
		r = m20_clip(size, (uint32_t) turned);
		cpu.c = cpu.x = turned >> bits & 1;
	} else if (!n) {
		cpu.c = 0;
	} else if (what == M20_Rol || what == M20_Ror) {
		unsigned k = n & (bits - 1);
		k = what == M20_Ror ? (bits - k) & (bits - 1) : k;
		r = k ? m20_clip(size, v << k | v >> (bits - k)) : v;
		cpu.c = what == M20_Rol ? r & 1 : r >> (bits - 1);
	} else if (what == M20_Asl || what == M20_Lsl) {
		r = n < bits ? top << n >> up : 0;
		cpu.c = cpu.x = n <= bits ? v >> (bits - n) & 1 : 0;
		if (what == M20_Asl) {
			uint32_t const seen = n < bits ? ~(0x7FFFFFFFu >> n) : 0, out = top & seen;  // the sign and all that passed through it
			cpu.v = (n < bits ? out && out != seen : v != 0) ? 1u << 31 : 0;
		}
	} else {
		uint32_t const sign = what == M20_Asr ? m20_clip(size, (uint32_t) ((int32_t) top >> 31)) : 0;
		r = n < bits ? v >> n | (sign & ~(m20_clip(size, 0xFFFFFFFF) >> n)) : sign;
		cpu.c = cpu.x = n <= bits ? v >> (n - 1) & 1 : sign & 1;
	}
	cpu.n = r << up, cpu.z = r;
	return r;
}
M20_INSTRUCTION(shift) {  // a: what, b: the size; ea: the count is in a register, or not
	bool const counted = ea == M20_Dn;
	unsigned const n = counted ? cpu.r[DX] & 63 : ((DX - 1u) & 7) + 1;
	M68020_IDLE(a == M20_Lsl || a == M20_Lsr ? counted ? 6 : 4 : a == M20_Asr ? 6 : a == M20_Roxl || a == M20_Roxr ? 12 : 8);
	m20_setD(b, DY, m20_shift(a, b, m20_clip(b, cpu.r[DY]), n));
}
M20_INSTRUCTION(shiftMemory) {
	uint32_t const at = m20_address(M20_Fetch, ea, 2), r = m20_shift(a, 2, M68020_READ(2, at), 1);
	M20_UNUSED(b);
	M68020_IDLE(a == M20_Asl ? 3 : a == M20_Rol || a == M20_Ror ? 4 : 2);
	M68020_WRITE(2, at, r);
}

// Conditions and the program's flow

M20_INSTRUCTION(branch) {  // a: the condition, b: the displacement's size
	uint32_t const from = cpu.pc;
	bool const taken = m20_condition(a);
	uint32_t const by = b == 1 ? m20_extend(1, OP) : b == 2 ? m20_extend(2, m20_word()) : m20_long();
	M20_UNUSED(ea);
	M68020_IDLE(taken || b != 1 ? 6 : 4);
	if (taken) m20_jump(from + by);
}

ALWAYS void m20_push(uint32_t const v) {
	cpu.r[15] -= 4;
	M68020_WRITE(4, cpu.r[15], v);
}
ALWAYS uint32_t m20_pop(void) {
	uint32_t const at = cpu.r[15];
	cpu.r[15] = at + 4;
	return M68020_READ(4, at);
}

M20_INSTRUCTION(bsr) {
	uint32_t const from = cpu.pc, by = b == 1 ? m20_extend(1, OP) : b == 2 ? m20_extend(2, m20_word()) : m20_long();
	M20_UNUSED(ea), M20_UNUSED(a);
	M68020_IDLE(4);
	m20_push(cpu.pc);
	m20_jump(from + by);
}

M20_INSTRUCTION(dbcc) {  // a: the condition
	uint32_t const from = cpu.pc, by = m20_extend(2, m20_word());
	M20_UNUSED(ea), M20_UNUSED(b);
	if (m20_condition(a)) {
		M68020_IDLE(6);
		return;
	}
	uint32_t const n = (cpu.r[DY] - 1) & 0xFFFF;
	m20_setD(2, DY, n);
	M68020_IDLE(n == 0xFFFF ? 10 : 6);
	if (n != 0xFFFF) m20_jump(from + by);
}

M20_INSTRUCTION(scc) {
	uint32_t const v = m20_condition(OP >> 8 & 15) ? 0xFF : 0;
	M20_UNUSED(a), M20_UNUSED(b);
	if (ea == M20_Dn) {
		M68020_IDLE(4);
		m20_setD(1, DY, v);
		return;
	}
	uint32_t const at = m20_address(M20_Calculate, ea, 1);
	M68020_IDLE(3);
	M68020_WRITE(1, at, v);
}

M20_INSTRUCTION(trapcc) {  // b: its operand's size, or 0
	if (b) (void) m20_immediate(b);
	M20_UNUSED(ea), M20_UNUSED(a);
	if (m20_condition(OP >> 8 & 15)) m20_trap(M68020_TRAPV);
	else M68020_IDLE(4 + b);
}

M20_INSTRUCTION(trapv) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	if (cpu.v >> 31) m20_trap(M68020_TRAPV);
	else M68020_IDLE(4);
}

M20_INSTRUCTION(trap) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	m20_exception(0, M68020_TRAP + (OP & 15), cpu.pc, 0, 5);
}

M20_INSTRUCTION(jmp) {  // a: it is a JSR
	uint32_t const to = m20_address(M20_Jump, ea, 4);
	M20_UNUSED(b);
	M68020_IDLE(a ? 2 : 4);
	if (a) m20_push(cpu.pc);
	m20_jump(to);
}

M20_INSTRUCTION(rts) {  // a: with a displacement
	uint32_t const more = a ? m20_extend(2, m20_word()) : 0;
	M20_UNUSED(ea), M20_UNUSED(b);
	M68020_IDLE(7);
	uint32_t const to = m20_pop();
	cpu.r[15] += more;
	m20_jump(to);
}

M20_INSTRUCTION(rtr) {
	uint32_t const sp = cpu.r[15];
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(5);
	m20_setCcr(M68020_READ(2, sp));
	uint32_t const to = M68020_READ(4, sp + 2);
	cpu.r[15] = sp + 6;
	m20_jump(to);
}

M20_INSTRUCTION(rte) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	if (!cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	for (;;) {
		uint32_t const sp = cpu.r[15], format = M68020_READ(2, sp + 6) >> 12;
		if (format > 2 && format != 10 && format != 11) {  // (9 is a coprocessor's)
			m20_refuse(M68020_FORMAT_ERROR);
			return;
		}
		unsigned const sr = M68020_READ(2, sp);
		uint32_t const to = M68020_READ(4, sp + 2);
		// (Of a bus fault's frame there is nothing to go on with: none is made here but for a jump to an odd address.)
		unsigned const more = format == 10 ? 6 : format == 11 ? 21 : format == 2;
		for (unsigned k = 0; format > 2 && k < more; k++) (void) M68020_READ(4, sp + 8 + k * 4);
		M68020_IDLE(format == 1 ? 4 : format == 10 ? 13 : format == 11 ? 17 : 9);
		cpu.r[15] = sp + 8 + more * 4;
		m20_setStatus(sr);
		if (format != 1) {
			m20_jump(to);
			return;
		}
	}
}

M20_INSTRUCTION(refuse) {  // a: why
	M20_UNUSED(ea), M20_UNUSED(b);
	int const mode = OP >> 3 & 7;
	bool saves = false;
	if (a == M68020_LINE_F && (OP & 0x180) == 0x100) {  // cpSAVE and cpRESTORE, if their operand is one they can have
		saves = mode == 2 || mode == (OP & 0x40 ? 3 : 4) || mode == 5 || mode == 6 || (mode == 7 && DY < (OP & 0x40 ? 4u : 2u));
	}
	m20_refuse((unsigned) (saves && !cpu.s ? M68020_PRIVILEGE : a));  // (which are privileged: 7.5.2.2 and 7.5.2.3)
}

// The MC68030's PMOVE, PFLUSH, PLOAD and PTEST, which the EC030 has no translation for. (The manual only has PMOVE for TT0, TT1 and
// the status there, but software finds out which it is by the others, so they can't be refused. How long they take isn't in it)
M20_INSTRUCTION(access) {
	M20_UNUSED(b);
	if (!M68020_MC68030) {
		m20_refuse(M68020_LINE_F);
		return;
	}
	if (!cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	unsigned const w = m20_word(), group = w >> 13, which = w >> 10 & 7;
	bool const reads = w & 0x200;   // (from the register)
	if (a && (group == 1 || group == 4)) {   // PFLUSH, PLOAD, PTEST
		if (ea != M20_Dn) (void) m20_address(M20_CalculateW, ea, 4);
		if (group == 4) M68020_ACCESS_STATUS = 0;
		M68020_IDLE(8);
		return;
	}
	int const at = group == 0 ? which == 2 ? 0 : which == 3 ? 1 : -1 : group == 2 ? which == 0 ? 2 : which == 2 ? 3 : which == 3 ? 5 : -1 : -1;
	if (ea == M20_Dn || (at < 0 && !(group == 3 && which == 0))) {
		m20_refuse(M68020_LINE_F);
		return;
	}
	uint32_t const place = m20_address(M20_CalculateW, ea, 4);
	M68020_IDLE(6);
	if (group == 3) {
		if (reads) M68020_WRITE(2, place, M68020_ACCESS_STATUS);
		else M68020_ACCESS_STATUS = (uint16_t) M68020_READ(2, place);
		return;
	}
	for (int i = 0; i < (at > 2 ? 2 : 1); i++) {
		if (reads) M68020_WRITE(4, place + 4 * (uint32_t) i, M68020_ACCESS[at + i]);
		else M68020_ACCESS[at + i] = M68020_READ(4, place + 4 * (uint32_t) i);
	}
}

M20_INSTRUCTION(bkpt) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(10);
	m20_refuse(M68020_ILLEGAL);
}

M20_INSTRUCTION(nop) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(2);
}

M20_INSTRUCTION(reset) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	if (!cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	M68020_RESETS();
	M68020_IDLE(518);
}

M20_INSTRUCTION(stop) {
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	if (!cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	bool const traced = cpu.t1 || cpu.t0;  // then it doesn't stop (6.1.7)
	uint32_t const sr = m20_word();
	M68020_IDLE(8);
	cpu.stopped = !traced;
	cpu.flow = true;
	m20_setStatus(sr);
}

// Addresses, the stack and the control registers

M20_INSTRUCTION(lea) {
	uint32_t const at = m20_address(M20_Calculate, ea, 4);
	M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(2);
	cpu.r[AX] = at;
}

M20_INSTRUCTION(pea) {
	uint32_t const at = m20_address(M20_Calculate, ea, 4);
	M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(2);
	m20_push(at);
}

M20_INSTRUCTION(link) {
	uint32_t const more = m20_extend(b, m20_immediate(b));
	M20_UNUSED(ea), M20_UNUSED(a);
	M68020_IDLE(b == 4 ? 3 : 2);
	cpu.r[15] -= 4;
	M68020_WRITE(4, cpu.r[15], cpu.r[AY]);
	cpu.r[AY] = cpu.r[15];
	cpu.r[15] += more;
}

M20_INSTRUCTION(unlk) {
	uint32_t const at = cpu.r[AY];
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	M68020_IDLE(3);
	cpu.r[15] = at + 4;
	cpu.r[AY] = M68020_READ(4, at);
}

M20_INSTRUCTION(movemOut) {  // b: the size
	uint32_t const list = m20_word();
	M20_UNUSED(a);
	M68020_IDLE(4);
	if (ea == M20_Pre) {
		uint32_t at = cpu.r[AY];
		M68020_IDLE(m20Clocks[M20_CalculateW][ea]);
		for (unsigned k = 0; k < 16; k++) {
			if (list >> k & 1) {
				unsigned const n = 15 - k;
				at -= (uint32_t) b;
				// The address register itself goes out as it was less one operand
				M68020_WRITE(b, at, m20_clip(b, (int) n == AY ? cpu.r[n] - (uint32_t) b : cpu.r[n]));
			}
		}
		cpu.r[AY] = at;
		return;
	}
	uint32_t at = m20_address(M20_CalculateW, ea, b);
	for (unsigned n = 0; n < 16; n++) {
		if (list >> n & 1) {
			M68020_WRITE(b, at, m20_clip(b, cpu.r[n]));
			at += (uint32_t) b;
		}
	}
}

M20_INSTRUCTION(movemIn) {
	uint32_t const list = m20_word();
	uint32_t at = ea == M20_Post ? cpu.r[AY] : m20_address(M20_CalculateW, ea, b);
	M20_UNUSED(a);
	M68020_IDLE(8 + (ea == M20_Post ? m20Clocks[M20_CalculateW][ea] : 0));
	for (unsigned n = 0; n < 16; n++) {
		if (list >> n & 1) {
			M68020_IDLE(1);
			cpu.r[n] = m20_extend(b, M68020_READ(b, at));
			at += (uint32_t) b;
		}
	}
	if (ea == M20_Post) cpu.r[AY] = at;
}

M20_INSTRUCTION(movep) {  // a: into memory, b: the size
	uint32_t const at = cpu.r[AY] + m20_extend(2, m20_word());
	uint32_t v = a ? cpu.r[DX] : 0;
	M20_UNUSED(ea);
	M68020_IDLE(a ? 5 : 6);
	for (int k = 0; k < b; k++) {
		if (a) M68020_WRITE(1, at + (uint32_t) k * 2, v >> (b - 1 - k) * 8 & 0xFF);
		else v = v << 8 | M68020_READ(1, at + (uint32_t) k * 2);
	}
	if (!a) m20_setD(b, DX, v);
}

M20_INSTRUCTION(moves) {
	if (!cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	uint32_t const w = m20_word(), at = m20_address(M20_CalculateW, ea, b);
	M20_UNUSED(a);
	if (w & 0x800) {
		M68020_IDLE(2);
		M68020_WRITE_SPACE(b, at, m20_clip(b, cpu.r[w >> 12]), cpu.dfc);
		return;
	}
	M68020_IDLE(4);
	uint32_t const v = M68020_READ_SPACE(b, at, cpu.sfc);
	if (w & 0x8000) cpu.r[w >> 12] = m20_extend(b, v);
	else m20_setD(b, w >> 12, v);
}

M20_INSTRUCTION(tas) {
	M20_UNUSED(a), M20_UNUSED(b);
	if (ea == M20_Dn) {
		M68020_IDLE(4);
		m20_logic(1, cpu.r[DY] & 0xFF);
		cpu.r[DY] |= 0x80;
		return;
	}
	uint32_t const at = m20_address(M20_Calculate, ea, 1), v = m20_logic(1, M68020_READ(1, at));
	M68020_IDLE(6);
	M68020_WRITE(1, at, v | 0x80);
}

M20_INSTRUCTION(cas) {
	uint32_t const w = m20_word(), at = m20_address(M20_CalculateW, ea, b), v = M68020_READ(b, at);
	M20_UNUSED(a);
	M68020_IDLE(9);
	m20_compare(b, m20_clip(b, cpu.r[w & 7]), v);
	if (cpu.z) m20_setD(b, w & 7, v);
	else M68020_WRITE(b, at, m20_clip(b, cpu.r[w >> 6 & 7]));
}

M20_INSTRUCTION(cas2) {
	uint32_t const w1 = m20_word(), w2 = m20_word(), at1 = cpu.r[w1 >> 12], at2 = cpu.r[w2 >> 12];
	uint32_t const v1 = M68020_READ(b, at1), v2 = M68020_READ(b, at2);
	M20_UNUSED(ea), M20_UNUSED(a);
	M68020_IDLE(13);
	m20_compare(b, m20_clip(b, cpu.r[w1 & 7]), v1);
	if (!cpu.z) {
		m20_compare(b, m20_clip(b, cpu.r[w2 & 7]), v2);
		if (!cpu.z) {
			M68020_WRITE(b, at1, m20_clip(b, cpu.r[w1 >> 6 & 7]));
			M68020_WRITE(b, at2, m20_clip(b, cpu.r[w2 >> 6 & 7]));
			return;
		}
	}
	M68020_IDLE(3);
	// (A word that was at an address register's place fills its data register. MAME's account: no document says so.)
	m20_setD(b == 2 && w1 & 0x8000 ? 4 : b, w1 & 7, w1 & 0x8000 ? m20_extend(b, v1) : v1);
	m20_setD(b == 2 && w2 & 0x8000 ? 4 : b, w2 & 7, w2 & 0x8000 ? m20_extend(b, v2) : v2);
}

M20_INSTRUCTION(fromStatus) {  // a: all of it, or the condition codes
	if (a && !cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	unsigned const v = a ? m68020Status() : m20_ccr();
	M20_UNUSED(b);
	if (ea == M20_Dn) {
		M68020_IDLE(4);
		m20_setD(2, DY, v);
		return;
	}
	uint32_t const at = m20_address(M20_Calculate, ea, 2);
	M68020_IDLE(2);
	M68020_WRITE(2, at, v);
}

M20_INSTRUCTION(toStatus) {
	M20_UNUSED(b);
	if (a && !cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	uint32_t const v = m20_operand(M20_Fetch, 2, ea);
	M68020_IDLE(a ? 8 : 4);
	if (a) {
		cpu.flow = true;
		m20_setStatus(v);
	} else {
		m20_setCcr(v);
	}
}

M20_INSTRUCTION(moveUsp) {  // a: to the address register
	M20_UNUSED(ea), M20_UNUSED(b);
	if (!cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	M68020_IDLE(2);
	if (a) cpu.r[AY] = cpu.sp[0];
	else cpu.sp[0] = cpu.r[AY];
}

M20_INSTRUCTION(movec) {  // a: to the control register
	M20_UNUSED(ea), M20_UNUSED(b);
	if (!cpu.s) {
		m20_refuse(M68020_PRIVILEGE);
		return;
	}
	uint32_t const w = m20_word();
	uint32_t* const reg = &cpu.r[w >> 12];
	uint32_t* stack = NULL;
	switch (w & 0xFFF) {
	case 0x000:
		if (a) cpu.sfc = *reg & 7;
		else *reg = cpu.sfc;
		break;
	case 0x001:
		if (a) cpu.dfc = *reg & 7;
		else *reg = cpu.dfc;
		break;
	case 0x002:
		if (a) {
			unsigned const bits = *reg & (M68020_MC68030 ? 0x3F1F : 15);
			cpu.cacr = bits & (M68020_MC68030 ? 0x13 : 3);
			cpu.cacrHigh = bits >> 8 & 0x33;
			M68020_CACHE(bits);
		} else {
			*reg = (uint32_t) (cpu.cacrHigh << 8 | cpu.cacr);
		}
		break;
	case 0x800: stack = &cpu.sp[0]; break;
	case 0x801:
		if (a) cpu.vbr = *reg;
		else *reg = cpu.vbr;
		break;
	case 0x802:
		if (a) cpu.caar = *reg;
		else *reg = cpu.caar;
		break;
	case 0x803: stack = cpu.m ? &cpu.r[15] : &cpu.sp[2]; break;
	case 0x804: stack = cpu.m ? &cpu.sp[1] : &cpu.r[15]; break;
	default:
		m20_refuse(M68020_ILLEGAL);
		return;
	}
	M68020_IDLE(a ? 12 : 6);
	if (stack && a) *stack = *reg;
	else if (stack) *reg = *stack;
}

// A module's descriptor and stack frame (9.7), without a change of access level (type 0): that needs a chip beside the processor to
// answer in its own space, and with none there it is a format error.
M20_INSTRUCTION(callm) {
	if (M68020_MC68030) {
		m20_refuse(M68020_ILLEGAL);
		return;
	}
	uint32_t const count = m20_word() & 0xFF, module = m20_address(M20_CalculateW, ea, 4), kind = M68020_READ(4, module);
	M20_UNUSED(a), M20_UNUSED(b);
	if (kind & 0x7F000000) {
		m20_refuse(M68020_FORMAT_ERROR);
		return;
	}
	uint32_t const entry = M68020_READ(4, module + 4), data = M68020_READ(4, module + 8), w = M68020_READ(2, entry), sp = cpu.r[15], at = sp - 24;
	M68020_WRITE(4, at + 20, sp);
	M68020_WRITE(4, at + 16, cpu.r[w >> 12]);
	M68020_WRITE(4, at + 12, cpu.pc);
	M68020_WRITE(4, at + 8, module);
	M68020_WRITE(4, at + 4, count << 16);
	M68020_WRITE(4, at, (kind & 0xFF000000) | m20_ccr());
	cpu.r[w >> 12] = data;
	cpu.r[15] = at;
	m20_jump(entry + 2);
}

M20_INSTRUCTION(rtm) {
	if (M68020_MC68030) {
		m20_refuse(M68020_ILLEGAL);
		return;
	}
	uint32_t const at = cpu.r[15], kind = M68020_READ(4, at);
	M20_UNUSED(ea), M20_UNUSED(a), M20_UNUSED(b);
	if (kind & 0x7F000000) {
		m20_refuse(M68020_FORMAT_ERROR);
		return;
	}
	uint32_t const count = M68020_READ(4, at + 4) >> 16, to = M68020_READ(4, at + 12);
	M68020_IDLE(7);
	cpu.r[OP & 15] = M68020_READ(4, at + 16);
	cpu.r[15] = at + 24 + (count & 0xFF);
	m20_setCcr(kind);
	m20_jump(to);
}

// Which opcodes are which. Each list has X(instruction, addressing mode, a, b, the opcode's bits, those that count); where two share an
// opcode the later one has it.

enum { M20__, M20_1, M20_2, M20_3, M20_4, M20_5, M20_6, M20_7, M20_8, M20_9, M20_10, M20_11, M20_12, M20_13, M20_14, M20_15,
	M20_LineA = M68020_LINE_A, M20_LineF = M68020_LINE_F, M20_Illegal = M68020_ILLEGAL };

#define M20_ON(X, i, a, b, match, mask, ea, mode) X(i, ea, a, b, (match) | (mode), (mask) | ((mode) >= 0x38 ? 0x3F : 0x38))
#define M20_ON_Dn(X, i, a, b, match, mask) M20_ON(X, i, a, b, match, mask, Dn, 0x00)
#define M20_ON_An(X, i, a, b, match, mask) M20_ON(X, i, a, b, match, mask, An, 0x08)
#define M20_ON_Pre(X, i, a, b, match, mask) M20_ON(X, i, a, b, match, mask, Pre, 0x20)
#define M20_ON_Post(X, i, a, b, match, mask) M20_ON(X, i, a, b, match, mask, Post, 0x18)
#define M20_ON_Imm(X, i, a, b, match, mask) M20_ON(X, i, a, b, match, mask, Imm, 0x3C)
#define M20_ON_PC(X, i, a, b, match, mask) M20_ON(X, i, a, b, match, mask, PcDisp, 0x3A) M20_ON(X, i, a, b, match, mask, PcIndex, 0x3B)
#define M20_ON_PLACES(X, i, a, b, match, mask) M20_ON(X, i, a, b, match, mask, Ind, 0x10) M20_ON(X, i, a, b, match, mask, Disp, 0x28) \
	M20_ON(X, i, a, b, match, mask, Index, 0x30) M20_ON(X, i, a, b, match, mask, AbsW, 0x38) M20_ON(X, i, a, b, match, mask, AbsL, 0x39)
#define M20_ON_CONTROL(X, i, a, b, match, mask) M20_ON_PLACES(X, i, a, b, match, mask) M20_ON_PC(X, i, a, b, match, mask)
#define M20_ON_MEMORY(X, i, a, b, match, mask) M20_ON_PLACES(X, i, a, b, match, mask) M20_ON_Post(X, i, a, b, match, mask) M20_ON_Pre(X, i, a, b, match, mask)
#define M20_ON_CHANGED(X, i, a, b, match, mask) M20_ON_Dn(X, i, a, b, match, mask) M20_ON_MEMORY(X, i, a, b, match, mask)
#define M20_ON_DATA(X, i, a, b, match, mask) M20_ON_CHANGED(X, i, a, b, match, mask) M20_ON_PC(X, i, a, b, match, mask) M20_ON_Imm(X, i, a, b, match, mask)
#define M20_ON_ALL(X, i, a, b, match, mask) M20_ON_An(X, i, a, b, match, mask) M20_ON_DATA(X, i, a, b, match, mask)
// In the three sizes, at bits 6 and 7
#define M20_SIZES(ON, X, i, a, match, mask) ON(X, i, a, Byte, (match), (mask) | 0xC0) ON(X, i, a, Word, (match) | 0x40, (mask) | 0xC0) \
	ON(X, i, a, Long, (match) | 0x80, (mask) | 0xC0)

#define M20_MOVES(X, b, match, FROM) \
	FROM(X, move, Dn, b, (match), 0xF1C0) FROM(X, move, Ind, b, (match) | 0x080, 0xF1C0) FROM(X, move, Post, b, (match) | 0x0C0, 0xF1C0) \
	FROM(X, move, Pre, b, (match) | 0x100, 0xF1C0) FROM(X, move, Disp, b, (match) | 0x140, 0xF1C0) FROM(X, move, Index, b, (match) | 0x180, 0xF1C0) \
	FROM(X, move, AbsW, b, (match) | 0x1C0, 0xFFC0) FROM(X, move, AbsL, b, (match) | 0x3C0, 0xFFC0)
#define M20_IMMEDIATES(X, a, match) M20_SIZES(M20_ON_CHANGED, X, immediate, a, match, 0xFF00)
#define M20_ALUS(X, a, match) \
	M20_ON_DATA(X, toRegister, a, Byte, (match), 0xF1C0) M20_ON_ALL(X, toRegister, a, Word, (match) | 0x40, 0xF1C0) \
	M20_ON_ALL(X, toRegister, a, Long, (match) | 0x80, 0xF1C0)
#define M20_LOGICS(X, a, match) M20_SIZES(M20_ON_DATA, X, toRegister, a, match, 0xF100)
#define M20_ADDRESSES(X, a, match) M20_ON_ALL(X, toAddress, a, Word, (match) | 0xC0, 0xF1C0) M20_ON_ALL(X, toAddress, a, Long, (match) | 0x1C0, 0xF1C0)
#define M20_CHAINS(X, a, b, match) X(chain, Dn, a, b, (match), 0xF1F8) X(chain, Pre, a, b, (match) | 8, 0xF1F8)
#define M20_BITS(X, a, match) M20_ON_CHANGED(X, bit, a, 1, 0x0800 | (match), 0xFFC0) M20_ON_CHANGED(X, bit, a, _, 0x0100 | (match), 0xF1C0)
#define M20_SHIFTS(X, a, b, match) X(shift, Imm, a, b, (match), 0xF1F8) X(shift, Dn, a, b, (match) | 0x20, 0xF1F8)
#define M20_SHIFTS3(X, a, match) M20_SHIFTS(X, a, Byte, match) M20_SHIFTS(X, a, Word, (match) | 0x40) M20_SHIFTS(X, a, Long, (match) | 0x80)
#define M20_CONDITION(X, n, N) \
	X(branch, _, N, Byte, 0x6000 | (n) << 8, 0xFF00) X(branch, _, N, Word, 0x6000 | (n) << 8, 0xFFFF) X(branch, _, N, Long, 0x60FF | (n) << 8, 0xFFFF) \
	X(dbcc, _, N, _, 0x50C8 | (n) << 8, 0xFFF8)
#define M20_CONDITIONS(X) \
	M20_CONDITION(X, 2, 2) M20_CONDITION(X, 3, 3) M20_CONDITION(X, 4, 4) M20_CONDITION(X, 5, 5) M20_CONDITION(X, 6, 6) M20_CONDITION(X, 7, 7) \
	M20_CONDITION(X, 8, 8) M20_CONDITION(X, 9, 9) M20_CONDITION(X, 10, 10) M20_CONDITION(X, 11, 11) M20_CONDITION(X, 12, 12) M20_CONDITION(X, 13, 13) \
	M20_CONDITION(X, 14, 14) M20_CONDITION(X, 15, 15)
#define M20_FIELDS(X, a, match, ON) M20_ON_Dn(X, field, a, _, match, 0xFFC0) ON(X, field, a, _, match, 0xFFC0)

#define M20_INSTRUCTIONS(X) \
	X(refuse, _, Illegal, _, 0x0000, 0x0000) X(refuse, _, LineA, _, 0xA000, 0xF000) X(refuse, _, LineF, _, 0xF000, 0xF000) \
	M20_ON_PLACES(X, access, 1, _, 0xF000, 0xFFC0) X(access, Dn, 1, _, 0xF000, 0xFFFF) \
	/* 0: immediates, bits and what the 68010 and 68020 added */ \
	M20_IMMEDIATES(X, Or, 0x0000) M20_IMMEDIATES(X, And, 0x0200) M20_IMMEDIATES(X, Sub, 0x0400) M20_IMMEDIATES(X, Add, 0x0600) \
	M20_IMMEDIATES(X, Eor, 0x0A00) M20_IMMEDIATES(X, Cmp, 0x0C00) M20_SIZES(M20_ON_PC, X, immediate, Cmp, 0x0C00, 0xFF00) \
	X(immediateStatus, _, Or, Byte, 0x003C, 0xFFFF) X(immediateStatus, _, Or, Word, 0x007C, 0xFFFF) X(immediateStatus, _, And, Byte, 0x023C, 0xFFFF) \
	X(immediateStatus, _, And, Word, 0x027C, 0xFFFF) X(immediateStatus, _, Eor, Byte, 0x0A3C, 0xFFFF) X(immediateStatus, _, Eor, Word, 0x0A7C, 0xFFFF) \
	M20_BITS(X, Test, 0x00) M20_BITS(X, Flip, 0x40) M20_BITS(X, Clear, 0x80) M20_BITS(X, Set, 0xC0) \
	M20_ON_PC(X, bit, Test, 1, 0x0800, 0xFFC0) M20_ON_PC(X, bit, Test, _, 0x0100, 0xF1C0) M20_ON_Imm(X, bit, Test, _, 0x0100, 0xF1C0) \
	X(movep, _, _, Word, 0x0108, 0xF1F8) X(movep, _, _, Long, 0x0148, 0xF1F8) X(movep, _, 1, Word, 0x0188, 0xF1F8) X(movep, _, 1, Long, 0x01C8, 0xF1F8) \
	M20_ON_CONTROL(X, chk2, _, Byte, 0x00C0, 0xFFC0) M20_ON_CONTROL(X, chk2, _, Word, 0x02C0, 0xFFC0) M20_ON_CONTROL(X, chk2, _, Long, 0x04C0, 0xFFC0) \
	M20_ON_CONTROL(X, callm, _, _, 0x06C0, 0xFFC0) X(rtm, _, _, _, 0x06C0, 0xFFF0) \
	M20_ON_MEMORY(X, cas, _, Byte, 0x0AC0, 0xFFC0) M20_ON_MEMORY(X, cas, _, Word, 0x0CC0, 0xFFC0) M20_ON_MEMORY(X, cas, _, Long, 0x0EC0, 0xFFC0) \
	X(cas2, _, _, Word, 0x0CFC, 0xFFFF) X(cas2, _, _, Long, 0x0EFC, 0xFFFF) \
	M20_SIZES(M20_ON_MEMORY, X, moves, _, 0x0E00, 0xFF00) \
	/* 1 to 3: MOVE */ \
	M20_MOVES(X, Byte, 0x1000, M20_ON_DATA) M20_MOVES(X, Long, 0x2000, M20_ON_ALL) M20_MOVES(X, Word, 0x3000, M20_ON_ALL) \
	M20_ON_ALL(X, move, An, Long, 0x2040, 0xF1C0) M20_ON_ALL(X, move, An, Word, 0x3040, 0xF1C0) \
	/* 4 */ \
	M20_SIZES(M20_ON_CHANGED, X, one, Negx, 0x4000, 0xFF00) M20_SIZES(M20_ON_CHANGED, X, clr, _, 0x4200, 0xFF00) \
	M20_SIZES(M20_ON_CHANGED, X, one, Neg, 0x4400, 0xFF00) M20_SIZES(M20_ON_CHANGED, X, one, Not, 0x4600, 0xFF00) \
	M20_ON_CHANGED(X, one, Nbcd, Byte, 0x4800, 0xFFC0) \
	M20_ON_CHANGED(X, fromStatus, 1, _, 0x40C0, 0xFFC0) M20_ON_CHANGED(X, fromStatus, _, _, 0x42C0, 0xFFC0) \
	M20_ON_DATA(X, toStatus, _, _, 0x44C0, 0xFFC0) M20_ON_DATA(X, toStatus, 1, _, 0x46C0, 0xFFC0) \
	M20_ON_DATA(X, chk, _, Long, 0x4100, 0xF1C0) M20_ON_DATA(X, chk, _, Word, 0x4180, 0xF1C0) M20_ON_CONTROL(X, lea, _, _, 0x41C0, 0xF1C0) \
	X(link, _, _, Long, 0x4808, 0xFFF8) X(swap, _, _, _, 0x4840, 0xFFF8) X(bkpt, _, _, _, 0x4848, 0xFFF8) M20_ON_CONTROL(X, pea, _, _, 0x4840, 0xFFC0) \
	X(ext, _, Byte, Word, 0x4880, 0xFFF8) X(ext, _, Word, Long, 0x48C0, 0xFFF8) X(ext, _, Byte, Long, 0x49C0, 0xFFF8) \
	M20_ON_PLACES(X, movemOut, _, Word, 0x4880, 0xFFC0) M20_ON_PLACES(X, movemOut, _, Long, 0x48C0, 0xFFC0) \
	M20_ON_Pre(X, movemOut, _, Word, 0x4880, 0xFFC0) M20_ON_Pre(X, movemOut, _, Long, 0x48C0, 0xFFC0) \
	M20_ON_CONTROL(X, movemIn, _, Word, 0x4C80, 0xFFC0) M20_ON_CONTROL(X, movemIn, _, Long, 0x4CC0, 0xFFC0) \
	M20_ON_Post(X, movemIn, _, Word, 0x4C80, 0xFFC0) M20_ON_Post(X, movemIn, _, Long, 0x4CC0, 0xFFC0) \
	M20_ON_DATA(X, tst, _, Byte, 0x4A00, 0xFFC0) M20_ON_ALL(X, tst, _, Word, 0x4A40, 0xFFC0) M20_ON_ALL(X, tst, _, Long, 0x4A80, 0xFFC0) \
	M20_ON_CHANGED(X, tas, _, _, 0x4AC0, 0xFFC0) M20_ON_DATA(X, mulL, _, _, 0x4C00, 0xFFC0) M20_ON_DATA(X, divL, _, _, 0x4C40, 0xFFC0) \
	X(trap, _, _, _, 0x4E40, 0xFFF0) X(link, _, _, Word, 0x4E50, 0xFFF8) X(unlk, _, _, _, 0x4E58, 0xFFF8) \
	X(moveUsp, _, _, _, 0x4E60, 0xFFF8) X(moveUsp, _, 1, _, 0x4E68, 0xFFF8) X(reset, _, _, _, 0x4E70, 0xFFFF) X(nop, _, _, _, 0x4E71, 0xFFFF) \
	X(stop, _, _, _, 0x4E72, 0xFFFF) X(rte, _, _, _, 0x4E73, 0xFFFF) X(rts, _, 1, _, 0x4E74, 0xFFFF) X(rts, _, _, _, 0x4E75, 0xFFFF) \
	X(trapv, _, _, _, 0x4E76, 0xFFFF) X(rtr, _, _, _, 0x4E77, 0xFFFF) X(movec, _, _, _, 0x4E7A, 0xFFFF) X(movec, _, 1, _, 0x4E7B, 0xFFFF) \
	M20_ON_CONTROL(X, jmp, 1, _, 0x4E80, 0xFFC0) M20_ON_CONTROL(X, jmp, _, _, 0x4EC0, 0xFFC0) \
	/* 5 to 7 */ \
	M20_SIZES(M20_ON_CHANGED, X, quick, Add, 0x5000, 0xF100) M20_SIZES(M20_ON_CHANGED, X, quick, Sub, 0x5100, 0xF100) \
	M20_ON_An(X, quick, Add, Word, 0x5040, 0xF1C0) M20_ON_An(X, quick, Add, Long, 0x5080, 0xF1C0) \
	M20_ON_An(X, quick, Sub, Word, 0x5140, 0xF1C0) M20_ON_An(X, quick, Sub, Long, 0x5180, 0xF1C0) \
	M20_ON_CHANGED(X, scc, _, _, 0x50C0, 0xF0C0) X(trapcc, _, _, Word, 0x50FA, 0xF0FF) X(trapcc, _, _, Long, 0x50FB, 0xF0FF) X(trapcc, _, _, _, 0x50FC, 0xF0FF) \
	X(branch, _, _, Byte, 0x6000, 0xFF00) X(branch, _, _, Word, 0x6000, 0xFFFF) X(branch, _, _, Long, 0x60FF, 0xFFFF) \
	X(bsr, _, _, Byte, 0x6100, 0xFF00) X(bsr, _, _, Word, 0x6100, 0xFFFF) X(bsr, _, _, Long, 0x61FF, 0xFFFF) \
	X(dbcc, _, _, _, 0x50C8, 0xFFF8) X(dbcc, _, 1, _, 0x51C8, 0xFFF8) M20_CONDITIONS(X) \
	X(moveq, _, _, _, 0x7000, 0xF100) \
	/* 8 to D: arithmetic */ \
	M20_LOGICS(X, Or, 0x8000) M20_SIZES(M20_ON_MEMORY, X, toOperand, Or, 0x8100, 0xF100) M20_LOGICS(X, And, 0xC000) \
	M20_SIZES(M20_ON_MEMORY, X, toOperand, And, 0xC100, 0xF100) M20_SIZES(M20_ON_CHANGED, X, toOperand, Eor, 0xB100, 0xF100) \
	M20_ALUS(X, Sub, 0x9000) M20_SIZES(M20_ON_MEMORY, X, toOperand, Sub, 0x9100, 0xF100) M20_ADDRESSES(X, Sub, 0x9000) \
	M20_ALUS(X, Add, 0xD000) M20_SIZES(M20_ON_MEMORY, X, toOperand, Add, 0xD100, 0xF100) M20_ADDRESSES(X, Add, 0xD000) \
	M20_ALUS(X, Cmp, 0xB000) M20_ADDRESSES(X, Cmp, 0xB000) \
	M20_ON_DATA(X, divW, _, _, 0x80C0, 0xF1C0) M20_ON_DATA(X, divW, 1, _, 0x81C0, 0xF1C0) M20_ON_DATA(X, mulW, _, _, 0xC0C0, 0xF1C0) \
	M20_ON_DATA(X, mulW, 1, _, 0xC1C0, 0xF1C0) \
	M20_CHAINS(X, Sbcd, Byte, 0x8100) M20_CHAINS(X, Abcd, Byte, 0xC100) M20_CHAINS(X, Subx, Byte, 0x9100) M20_CHAINS(X, Subx, Word, 0x9140) \
	M20_CHAINS(X, Subx, Long, 0x9180) M20_CHAINS(X, Addx, Byte, 0xD100) M20_CHAINS(X, Addx, Word, 0xD140) M20_CHAINS(X, Addx, Long, 0xD180) \
	X(pack, Dn, _, _, 0x8140, 0xF1F8) X(pack, Pre, _, _, 0x8148, 0xF1F8) X(unpk, Dn, _, _, 0x8180, 0xF1F8) X(unpk, Pre, _, _, 0x8188, 0xF1F8) \
	X(cmpm, _, _, Byte, 0xB108, 0xF1F8) X(cmpm, _, _, Word, 0xB148, 0xF1F8) X(cmpm, _, _, Long, 0xB188, 0xF1F8) \
	X(exg, Dn, Dn, _, 0xC140, 0xF1F8) X(exg, An, An, _, 0xC148, 0xF1F8) X(exg, Dn, An, _, 0xC188, 0xF1F8) \
	/* E: shifts and bit fields */ \
	M20_SHIFTS3(X, Asr, 0xE000) M20_SHIFTS3(X, Asl, 0xE100) M20_SHIFTS3(X, Lsr, 0xE008) M20_SHIFTS3(X, Lsl, 0xE108) \
	M20_SHIFTS3(X, Roxr, 0xE010) M20_SHIFTS3(X, Roxl, 0xE110) M20_SHIFTS3(X, Ror, 0xE018) M20_SHIFTS3(X, Rol, 0xE118) \
	M20_ON_MEMORY(X, shiftMemory, Asr, _, 0xE0C0, 0xFFC0) M20_ON_MEMORY(X, shiftMemory, Asl, _, 0xE1C0, 0xFFC0) \
	M20_ON_MEMORY(X, shiftMemory, Lsr, _, 0xE2C0, 0xFFC0) M20_ON_MEMORY(X, shiftMemory, Lsl, _, 0xE3C0, 0xFFC0) \
	M20_ON_MEMORY(X, shiftMemory, Roxr, _, 0xE4C0, 0xFFC0) M20_ON_MEMORY(X, shiftMemory, Roxl, _, 0xE5C0, 0xFFC0) \
	M20_ON_MEMORY(X, shiftMemory, Ror, _, 0xE6C0, 0xFFC0) M20_ON_MEMORY(X, shiftMemory, Rol, _, 0xE7C0, 0xFFC0) \
	M20_FIELDS(X, Test, 0xE8C0, M20_ON_CONTROL) M20_FIELDS(X, ExtractU, 0xE9C0, M20_ON_CONTROL) M20_FIELDS(X, Flip, 0xEAC0, M20_ON_PLACES) \
	M20_FIELDS(X, ExtractS, 0xEBC0, M20_ON_CONTROL) M20_FIELDS(X, Clear, 0xECC0, M20_ON_PLACES) M20_FIELDS(X, First, 0xEDC0, M20_ON_CONTROL) \
	M20_FIELDS(X, Set, 0xEEC0, M20_ON_PLACES) M20_FIELDS(X, Insert, 0xEFC0, M20_ON_PLACES)

#define M20_FUNCTION(i, ea, a, b, match, mask) static void m20_##i##_##ea##_##a##_##b(void) { m20i_##i(M20_##ea, M20_##a, M20_##b); }
M20_INSTRUCTIONS(M20_FUNCTION)
#define M20_ROW(i, ea, a, b, match, mask) { m20_##i##_##ea##_##a##_##b, (match), (mask) },
static struct M20Row { void (*run)(void); uint16_t match, mask; } const m20Rows[] = { M20_INSTRUCTIONS(M20_ROW) };
static uint16_t m20Which[0x10000];  // each opcode's row: filled once, by m20_lists

static void m20_lists(void) {
	if (m20Which[0xFFFF]) return;
	for (unsigned n = 0; n < sizeof(m20Rows) / sizeof(m20Rows[0]); n++) {
		unsigned const rest = ~m20Rows[n].mask & 0xFFFFu;
		for (unsigned bits = rest;; bits = (bits - 1) & rest) {
			m20Which[m20Rows[n].match | bits] = (uint16_t) n;
			if (!bits) break;
		}
	}
}

// From outside

// The RESET line: the registers it leaves alone keep what they had. Its 518 clocks or more are the board's; the vectors' two reads and
// what follows are here.
static void m68020Reset(void) {
	m20_mode(true, false);
	cpu.i = 7, cpu.t1 = cpu.t0 = cpu.stopped = cpu.halted = cpu.faulting = cpu.slow = false;
	cpu.vbr = 0, cpu.cacr = cpu.cacrHigh = 0, cpu.level = 0;
	cpu.r[15] = M68020_READ(4, 0);
	m20_jump(M68020_READ(4, 4));
}

static void m68020Power(void) {
	m20_lists();
	memset(&cpu, 0, sizeof(cpu));
	cpu.z = 1;
	m68020Reset();
}

static __attribute__((cold, unused)) void m68020Loaded(void) {  // after its struct was put back, from anywhere: nothing in it can lead outside
	m20_lists();
	cpu.i &= 7, cpu.sfc &= 7, cpu.dfc &= 7, cpu.cacr &= M68020_MC68030 ? 0x13 : 3, cpu.cacrHigh &= 0x33, cpu.level &= 7;
	cpu.x &= 1, cpu.c &= 1;
	cpu.s &= 1, cpu.m &= 1, cpu.t1 &= 1, cpu.t0 &= 1;
	cpu.stopped &= 1, cpu.halted &= 1, cpu.faulting &= 1, cpu.flow &= 1, cpu.refused &= 1;
	m20_settle();
}

static void __attribute__((noinline)) m20_slowly(void) {  // stopped, halted or traced
	if (cpu.stopped || cpu.halted) {
		M68020_STOPPED();
		return;
	}
	bool const each = cpu.t1, flows = cpu.t0;
	cpu.flow = cpu.refused = false;
	cpu.start = cpu.pc;
	cpu.ir = (uint16_t) m20_word();
	m20Rows[m20Which[cpu.ir]].run();
	if ((each || (flows && cpu.flow)) && !cpu.refused) m20_trap(M68020_TRACE);
}

static void m68020Instruction(void) {
	unsigned const level = M68020_LEVEL();
	if (M20_RARE(level > cpu.i || (level == 7 && cpu.level != 7)) && !cpu.halted) {
		cpu.level = (uint8_t) level;
		m20_interrupt(level);
		return;
	}
	cpu.level = (uint8_t) level;
	if (M20_RARE(cpu.slow)) {
		m20_slowly();
		return;
	}
	cpu.start = cpu.pc;
	cpu.ir = (uint16_t) m20_word();
	m20Rows[m20Which[cpu.ir]].run();
}

#undef cpu
#undef OP
#undef DX
#undef DY
#undef AX
#undef AY
#undef ALWAYS
