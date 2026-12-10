/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "ir.h"

#include <string.h>

// Runs laid-out IR (irLayout) from at, threaded: each op jumps straight to the next one's code.
// Guest ops go to the guest's function, which sees the cycle counter in r->cyc.
#pragma GCC diagnostic ignored "-Woverride-init"

int irRun(struct IrRun* r, const struct IrInst* ip) {
	static const void* const table[256] = {
		[0 ... 255] = &&guest,
		[IR_NOP] = &&nop,
		[IR_CONST] = &&op_const,
		[IR_MOV] = &&op_mov,
		[IR_SET] = &&op_mov,
		[IR_LD8] = &&op_ld8,
		[IR_LD16] = &&op_ld16,
		[IR_LD32] = &&op_ld32,
		[IR_ST8] = &&op_st8,
		[IR_ST16] = &&op_st16,
		[IR_ST32] = &&op_st32,
		[IR_ADD] = &&op_add,
		[IR_SUB] = &&op_sub,
		[IR_AND] = &&op_and,
		[IR_OR] = &&op_or,
		[IR_XOR] = &&op_xor,
		[IR_SHL] = &&op_shl,
		[IR_SHR] = &&op_shr,
		[IR_SAR] = &&op_sar,
		[IR_ROR] = &&op_ror,
		[IR_MUL] = &&op_mul,
		[IR_SEQ] = &&op_seq,
		[IR_SNE] = &&op_sne,
		[IR_SLTU] = &&op_sltu,
		[IR_SLT] = &&op_slt,
		[IR_ADDI] = &&op_addi,
		[IR_SUBI] = &&op_subi,
		[IR_ANDI] = &&op_andi,
		[IR_ORI] = &&op_ori,
		[IR_XORI] = &&op_xori,
		[IR_SHLI] = &&op_shli,
		[IR_SHRI] = &&op_shri,
		[IR_SARI] = &&op_sari,
		[IR_RORI] = &&op_rori,
		[IR_MULI] = &&op_muli,
		[IR_SEQI] = &&op_seqi,
		[IR_SNEI] = &&op_snei,
		[IR_SLTUI] = &&op_sltui,
		[IR_SLTI] = &&op_slti,
		[IR_NOT] = &&op_not,
		[IR_NEG] = &&op_neg,
		[IR_ZX8] = &&op_zx8,
		[IR_ZX16] = &&op_zx16,
		[IR_SX8] = &&op_sx8,
		[IR_SX16] = &&op_sx16,
		[IR_SEL] = &&op_sel,
		[IR_JMP] = &&op_jmp,
		[IR_JZ] = &&op_jz,
		[IR_JNZ] = &&op_jnz,
		[IR_CYC] = &&op_cyc,
		[IR_CHECK] = &&op_check,
		[IR_GOTO] = &&op_goto,
	};
	uint32_t* const t = r->t;
	uint8_t* const s = r->state;
	int32_t cyc = r->cyc;
#define NEXT goto *table[(++ip)->op]
#define JUMP(n) \
	do { \
		ip += (n); \
		goto *table[ip->op]; \
	} while (0)
	goto *table[ip->op];
nop:
	NEXT;
op_const:
	t[ip->d] = (uint32_t) ip->imm;
	NEXT;
op_mov:
	t[ip->d] = t[ip->a];
	NEXT;
op_ld8:
	t[ip->d] = s[ip->imm];
	NEXT;
op_ld16: {
	uint16_t v;
	memcpy(&v, s + ip->imm, 2);
	t[ip->d] = v;
	NEXT;
}
op_ld32:
	memcpy(&t[ip->d], s + ip->imm, 4);
	NEXT;
op_st8:
	s[ip->imm] = (uint8_t) t[ip->a];
	NEXT;
op_st16: {
	uint16_t v = (uint16_t) t[ip->a];
	memcpy(s + ip->imm, &v, 2);
	NEXT;
}
op_st32:
	memcpy(s + ip->imm, &t[ip->a], 4);
	NEXT;
op_add:
	t[ip->d] = t[ip->a] + t[ip->b];
	NEXT;
op_sub:
	t[ip->d] = t[ip->a] - t[ip->b];
	NEXT;
op_and:
	t[ip->d] = t[ip->a] & t[ip->b];
	NEXT;
op_or:
	t[ip->d] = t[ip->a] | t[ip->b];
	NEXT;
op_xor:
	t[ip->d] = t[ip->a] ^ t[ip->b];
	NEXT;
op_shl: {
	uint32_t n = t[ip->b];
	t[ip->d] = n < 32 ? t[ip->a] << n : 0;
	NEXT;
}
op_shr: {
	uint32_t n = t[ip->b];
	t[ip->d] = n < 32 ? t[ip->a] >> n : 0;
	NEXT;
}
op_sar: {
	uint32_t n = t[ip->b];
	t[ip->d] = (uint32_t) ((int32_t) t[ip->a] >> (n < 32 ? n : 31));
	NEXT;
}
op_ror: {
	uint32_t n = t[ip->b] & 31, v = t[ip->a];
	t[ip->d] = n ? v >> n | v << (32 - n) : v;
	NEXT;
}
op_mul:
	t[ip->d] = t[ip->a] * t[ip->b];
	NEXT;
op_seq:
	t[ip->d] = t[ip->a] == t[ip->b];
	NEXT;
op_sne:
	t[ip->d] = t[ip->a] != t[ip->b];
	NEXT;
op_sltu:
	t[ip->d] = t[ip->a] < t[ip->b];
	NEXT;
op_slt:
	t[ip->d] = (int32_t) t[ip->a] < (int32_t) t[ip->b];
	NEXT;
op_addi:
	t[ip->d] = t[ip->a] + (uint32_t) ip->imm;
	NEXT;
op_subi:
	t[ip->d] = t[ip->a] - (uint32_t) ip->imm;
	NEXT;
op_andi:
	t[ip->d] = t[ip->a] & (uint32_t) ip->imm;
	NEXT;
op_ori:
	t[ip->d] = t[ip->a] | (uint32_t) ip->imm;
	NEXT;
op_xori:
	t[ip->d] = t[ip->a] ^ (uint32_t) ip->imm;
	NEXT;
op_shli:
	t[ip->d] = (uint32_t) ip->imm < 32 ? t[ip->a] << ip->imm : 0;
	NEXT;
op_shri:
	t[ip->d] = (uint32_t) ip->imm < 32 ? t[ip->a] >> ip->imm : 0;
	NEXT;
op_sari:
	t[ip->d] = (uint32_t) ((int32_t) t[ip->a] >> ((uint32_t) ip->imm < 32 ? ip->imm : 31));
	NEXT;
op_rori: {
	uint32_t n = (uint32_t) ip->imm & 31, v = t[ip->a];
	t[ip->d] = n ? v >> n | v << (32 - n) : v;
	NEXT;
}
op_muli:
	t[ip->d] = t[ip->a] * (uint32_t) ip->imm;
	NEXT;
op_seqi:
	t[ip->d] = t[ip->a] == (uint32_t) ip->imm;
	NEXT;
op_snei:
	t[ip->d] = t[ip->a] != (uint32_t) ip->imm;
	NEXT;
op_sltui:
	t[ip->d] = t[ip->a] < (uint32_t) ip->imm;
	NEXT;
op_slti:
	t[ip->d] = (int32_t) t[ip->a] < ip->imm;
	NEXT;
op_not:
	t[ip->d] = ~t[ip->a];
	NEXT;
op_neg:
	t[ip->d] = -t[ip->a];
	NEXT;
op_zx8:
	t[ip->d] = t[ip->a] & 0xFF;
	NEXT;
op_zx16:
	t[ip->d] = t[ip->a] & 0xFFFF;
	NEXT;
op_sx8:
	t[ip->d] = (uint32_t) (int32_t) (int8_t) t[ip->a];
	NEXT;
op_sx16:
	t[ip->d] = (uint32_t) (int32_t) (int16_t) t[ip->a];
	NEXT;
op_sel:
	t[ip->d] = t[ip->a] ? t[ip->b] : t[(uint16_t) ip->imm];
	NEXT;
op_jmp:
	JUMP(ip->imm);
op_jz:
	if (!t[ip->a]) {
		JUMP(ip->imm);
	}
	NEXT;
op_jnz:
	if (t[ip->a]) {
		JUMP(ip->imm);
	}
	NEXT;
op_cyc:
	cyc += ip->imm;
	NEXT;
op_check:
	if (cyc >= ip->imm2) {
		JUMP(ip->imm);
	}
	NEXT;
op_goto:
	ip = (const struct IrInst*) ip->ptr;
	goto *table[ip->op];
guest:
	r->cyc = cyc;
	ip = r->guestOp(r, ip);
	cyc = r->cyc;
	if (!ip) {
		return r->exitCode;
	}
	goto *table[ip->op];
#undef NEXT
#undef JUMP
}
