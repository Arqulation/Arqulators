/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "x64.h"

#if defined(__x86_64__)

#include <string.h>

static const int pool[] = { RAX, RCX, RDX, RBX, RBP, R12, R13 };
enum { POOL = (int) (sizeof(pool) / sizeof(pool[0])) };

int irX64Use(struct IrX64* x, uint16_t temp, int scratch) {
	if (x->reg[temp] >= 0) {
		return x->reg[temp];
	}
	xLoad(x->e, 4, scratch, M(RSP, x->slot[temp] * 8));
	return scratch;
}

int irX64Def(struct IrX64* x, uint16_t temp) {
	return x->reg[temp] >= 0 ? x->reg[temp] : R10;
}

void irX64DefDone(struct IrX64* x, uint16_t temp, int reg) {
	if (x->reg[temp] < 0) {
		xStore(x->e, 4, M(RSP, x->slot[temp] * 8), reg);
	}
}

void irX64JumpTo(struct IrX64* x, uint8_t* site, int label) {
	if (x->fixupCount < IR_MAX_INSTS) {
		x->fixups[x->fixupCount].site = site;
		x->fixups[x->fixupCount].label = label;
		++x->fixupCount;
	} else {
		x->failed = true;
	}
}

// Registers for the temps: a linear scan, each temp keeping one place from where it is first set to
// where it is last used.
static bool allocate(struct IrX64* x) {
	const struct IrBlock* b = x->b;
	int first[IR_MAX_TEMPS];
	for (int t = 0; t < b->temps; ++t) {
		x->lastUse[t] = -1;
		first[t] = -1;
		x->reg[t] = -1;
		x->slot[t] = -1;
	}
	for (int i = 0; i < b->count; ++i) {
		const struct IrInst* in = &b->insts[i];
		uint16_t const flags = irFlags(b, in->op);
		if ((flags & IR_DEF) && in->d != IR_NONE) {
			if (first[in->d] < 0) {
				first[in->d] = i;
			}
			if (x->lastUse[in->d] < i) {
				x->lastUse[in->d] = i;
			}
		}
		if ((flags & IR_USE_A) && in->a != IR_NONE) {
			x->lastUse[in->a] = i;
		}
		if ((flags & IR_USE_B) && in->b != IR_NONE) {
			x->lastUse[in->b] = i;
		}
		if (in->op == IR_SEL) {
			x->lastUse[(uint16_t) in->imm] = i;
		}
	}
	// A temp set before a backward jump's target and used after it would need its life stretched;
	// the IR only jumps forward, except cold code back into the body, which no temp lives across.
	int holder[POOL];
	for (int r = 0; r < POOL; ++r) {
		holder[r] = -1;
	}
	int slots = 0;
	for (int i = 0; i < b->count; ++i) {
		const struct IrInst* in = &b->insts[i];
		uint16_t const flags = irFlags(b, in->op);
		if (!(flags & IR_DEF) || in->d == IR_NONE || first[in->d] != i) {
			continue;
		}
		uint16_t const t = in->d;
		// Registers free again: their temps' lives ended before this instruction. One ending here, as
		// an operand, is free too (the result may take the operand's register).
		int pick = -1;
		for (int r = 0; r < POOL; ++r) {
			if (holder[r] < 0 || x->lastUse[holder[r]] < i || (x->lastUse[holder[r]] == i && holder[r] != t)) {
				pick = r;
				break;
			}
		}
		if (pick >= 0) {
			holder[pick] = t;
			x->reg[t] = (int8_t) pool[pick];
			continue;
		}
		if (slots >= IR_X64_SLOTS) {
			x->why = 1;
			return false;
		}
		// None free: the temp that lives longest goes to the frame, for all its life (nothing is
		// emitted yet), and this one takes its register if that is another.
		int furthest = 0;
		for (int r = 1; r < POOL; ++r) {
			if (x->lastUse[holder[r]] > x->lastUse[holder[furthest]]) {
				furthest = r;
			}
		}
		uint16_t const other = (uint16_t) holder[furthest];
		if (x->lastUse[other] > x->lastUse[t]) {
			x->reg[other] = -1;
			x->slot[other] = (int16_t) slots++;
			holder[furthest] = t;
			x->reg[t] = (int8_t) pool[furthest];
		} else {
			x->slot[t] = (int16_t) slots++;
		}
	}
	if (slots > x->slotsUsed) {
		x->slotsUsed = slots;
	}
	return true;
}

static void cmpSet(struct IrX64* x, int cc, int rd) {
	xSetcc(x->e, cc, R(R11));
	xMovzx(x->e, rd, 1, R(R11));
}

static int ccOf(uint8_t op) {
	switch (op) {
	case IR_SEQ:
	case IR_SEQI:
		return CC_E;
	case IR_SNE:
	case IR_SNEI:
		return CC_NE;
	case IR_SLTU:
	case IR_SLTUI:
		return CC_B;
	default:
		return CC_L;
	}
}

static int aluOf(uint8_t op) {
	switch (op) {
	case IR_ADD:
	case IR_ADDI:
		return X_ADD;
	case IR_SUB:
	case IR_SUBI:
		return X_SUB;
	case IR_AND:
	case IR_ANDI:
		return X_AND;
	case IR_OR:
	case IR_ORI:
		return X_OR;
	default:
		return X_XOR;
	}
}

static void lowerOne(struct IrX64* x, const struct IrInst* in, int index) {
	struct Emitter* e = x->e;
	uint8_t const op = in->op;
	switch (op) {
	case IR_NOP:
		return;
	case IR_CONST: {
		int rd = irX64Def(x, in->d);
		xMovI(e, rd, (uint32_t) in->imm);
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_MOV:
	case IR_SET: {
		int ra = irX64Use(x, in->a, R10);
		int rd = irX64Def(x, in->d);
		if (rd != ra) {
			xMovRR(e, 4, rd, ra);
		}
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_LD8:
	case IR_LD16:
	case IR_LD32: {
		int rd = irX64Def(x, in->d);
		if (op == IR_LD32) {
			xLoad(e, 4, rd, M(IR_X64_STATE, in->imm));
		} else {
			xMovzx(e, rd, op == IR_LD8 ? 1 : 2, M(IR_X64_STATE, in->imm));
		}
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_ST8:
	case IR_ST16:
	case IR_ST32: {
		int ra = irX64Use(x, in->a, R10);
		xStore(e, op == IR_ST8 ? 1 : op == IR_ST16 ? 2 : 4, M(IR_X64_STATE, in->imm), ra);
		return;
	}
	case IR_ADD:
	case IR_SUB:
	case IR_AND:
	case IR_OR:
	case IR_XOR:
	case IR_MUL: {
		int ra = irX64Use(x, in->a, R10);
		int rb = irX64Use(x, in->b, R11);
		int rd = irX64Def(x, in->d);
		bool const commutes = op != IR_SUB;
		if (rd == rb && rd != ra) {
			if (commutes) {
				rb = ra;
			} else {
				xMovRR(e, 4, R11, rb);
				rb = R11;
				xMovRR(e, 4, rd, ra);
			}
		} else if (rd != ra) {
			xMovRR(e, 4, rd, ra);
		}
		if (op == IR_MUL) {
			xImul(e, 4, rd, R(rb));
		} else {
			xAluRR(e, aluOf(op), 4, R(rd), rb);
		}
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_SHL:
	case IR_SHR:
	case IR_SAR:
	case IR_ROR: {
		int ra = irX64Use(x, in->a, R10);
		int rb = irX64Use(x, in->b, R11);
		int rd = irX64Def(x, in->d);
		xMovRR(e, 4, R8, ra);
		xMovRR(e, 8, R9, RCX);
		xMovRR(e, 4, RCX, rb);
		if (op == IR_SAR) {
			xAluI(e, X_CMP, 4, R(RCX), 31);
			xMovIKeepFlags(e, R10, 31);
			xCmov(e, CC_A, 4, RCX, R(R10));
			xShiftCl(e, X_SAR, 4, R(R8));
		} else if (op == IR_ROR) {
			xShiftCl(e, X_ROR, 4, R(R8));
		} else {
			xShiftCl(e, op == IR_SHL ? X_SHL : X_SHR, 4, R(R8));
			xAluI(e, X_CMP, 4, R(RCX), 32);
			xMovIKeepFlags(e, R10, 0);
			xCmov(e, CC_AE, 4, R8, R(R10));
		}
		xMovRR(e, 8, RCX, R9);
		xMovRR(e, 4, rd, R8);
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_SEQ:
	case IR_SNE:
	case IR_SLTU:
	case IR_SLT: {
		int ra = irX64Use(x, in->a, R10);
		int rb = irX64Use(x, in->b, R11);
		int rd = irX64Def(x, in->d);
		xAluRR(e, X_CMP, 4, R(ra), rb);
		cmpSet(x, ccOf(op), rd);
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_ADDI:
	case IR_SUBI:
	case IR_ANDI:
	case IR_ORI:
	case IR_XORI: {
		int ra = irX64Use(x, in->a, R10);
		int rd = irX64Def(x, in->d);
		if (op == IR_ANDI && (uint32_t) in->imm == 0xFF) {
			xMovzx(e, rd, 1, R(ra));
		} else if (op == IR_ANDI && (uint32_t) in->imm == 0xFFFF) {
			xMovzx(e, rd, 2, R(ra));
		} else if ((op == IR_ADDI || op == IR_SUBI) && rd != ra) {
			xLea(e, 4, rd, M(ra, op == IR_ADDI ? in->imm : -in->imm));
		} else {
			if (rd != ra) {
				xMovRR(e, 4, rd, ra);
			}
			xAluI(e, aluOf(op), 4, R(rd), in->imm);
		}
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_SHLI:
	case IR_SHRI:
	case IR_SARI:
	case IR_RORI: {
		int ra = irX64Use(x, in->a, R10);
		int rd = irX64Def(x, in->d);
		uint32_t n = (uint32_t) in->imm;
		if (n >= 32 && op != IR_SARI && op != IR_RORI) {
			xMovI(e, rd, 0);
		} else {
			if (rd != ra) {
				xMovRR(e, 4, rd, ra);
			}
			if (op == IR_SARI && n > 31) {
				n = 31;
			}
			n &= 31;
			if (n) {
				xShiftI(e, op == IR_SHLI ? X_SHL : op == IR_SHRI ? X_SHR : op == IR_SARI ? X_SAR : X_ROR, 4, R(rd), (int) n);
			}
		}
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_MULI: {
		int ra = irX64Use(x, in->a, R10);
		int rd = irX64Def(x, in->d);
		xMovI(e, R11, (uint32_t) in->imm);
		if (rd != ra) {
			xMovRR(e, 4, rd, ra);
		}
		xImul(e, 4, rd, R(R11));
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_SEQI:
	case IR_SNEI:
	case IR_SLTUI:
	case IR_SLTI: {
		int ra = irX64Use(x, in->a, R10);
		int rd = irX64Def(x, in->d);
		if (in->imm == 0 && (op == IR_SEQI || op == IR_SNEI)) {
			xTest(e, 4, R(ra), ra);
		} else {
			xAluI(e, X_CMP, 4, R(ra), in->imm);
		}
		cmpSet(x, ccOf(op), rd);
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_NOT:
	case IR_NEG: {
		int ra = irX64Use(x, in->a, R10);
		int rd = irX64Def(x, in->d);
		if (rd != ra) {
			xMovRR(e, 4, rd, ra);
		}
		if (op == IR_NOT) {
			xNot(e, 4, R(rd));
		} else {
			xNeg(e, 4, R(rd));
		}
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_ZX8:
	case IR_ZX16:
	case IR_SX8:
	case IR_SX16: {
		int ra = irX64Use(x, in->a, R10);
		int rd = irX64Def(x, in->d);
		int const w = op == IR_ZX8 || op == IR_SX8 ? 1 : 2;
		if (op == IR_ZX8 || op == IR_ZX16) {
			xMovzx(e, rd, w, R(ra));
		} else {
			xMovsx(e, rd, w, R(ra));
		}
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_SEL: {
		int rc = irX64Use(x, (uint16_t) in->imm, R10);
		xMovRR(e, 4, R8, rc);
		int rb = irX64Use(x, in->b, R11);
		int ra = irX64Use(x, in->a, R10);
		xTest(e, 4, R(ra), ra);
		xCmov(e, CC_NE, 4, R8, R(rb));
		int rd = irX64Def(x, in->d);
		xMovRR(e, 4, rd, R8);
		irX64DefDone(x, in->d, rd);
		return;
	}
	case IR_LABEL:
		x->labelAt[in->imm] = e->p;
		return;
	case IR_JMP:
		irX64JumpTo(x, xJmp(e, NULL), in->imm);
		return;
	case IR_JZ:
	case IR_JNZ: {
		int ra = irX64Use(x, in->a, R10);
		xTest(e, 4, R(ra), ra);
		irX64JumpTo(x, xJcc(e, op == IR_JZ ? CC_E : CC_NE, NULL), in->imm);
		return;
	}
	case IR_CYC:
		xAluI(e, X_ADD, 4, R(IR_X64_CYC), in->imm);
		return;
	case IR_CHECK:
		xAluI(e, X_CMP, 4, R(IR_X64_CYC), in->imm2);
		irX64JumpTo(x, xJcc(e, CC_GE, NULL), in->imm);
		return;
	case IR_GOTO:
		x->gotoSite[index] = xJmp(e, NULL);
		return;
	case IR_COLD:
		x->e = &x->cold;
		x->inCold = true;
		return;
	case IR_ENTRY:
		return;
	default:
		if (op >= IR_GUEST) {
			if (!x->lowerGuest(x, in, index)) {
				x->failed = true;
			}
			return;
		}
		x->failed = true;
		return;
	}
}

bool irLowerX64(struct IrX64* x, const struct IrBlock* b, struct Emitter hot, struct Emitter cold) {
	x->b = b;
	x->hot = hot;
	x->cold = cold;
	x->e = &x->hot;
	x->inCold = false;
	x->failed = false;
	x->fixupCount = 0;
	for (int l = 0; l < b->labels; ++l) {
		x->labelAt[l] = NULL;
	}
	x->why = 0;
	if (!allocate(x)) {
		return false;
	}
	for (int i = 0; i < b->count; ++i) {
		x->at[i] = x->e->p;
		x->gotoSite[i] = NULL;
		lowerOne(x, &b->insts[i], i);
		if (x->failed) {
			x->why = 2;
			return false;
		}
	}
	if (x->hot.p > x->hot.end || x->cold.p > x->cold.end) {
		x->why = 3;
		return false;
	}
	for (int f = 0; f < x->fixupCount; ++f) {
		uint8_t* to = x->labelAt[x->fixups[f].label];
		if (!to) {
			x->why = 4;
			return false;
		}
		patchRel32(x->fixups[f].site, to);
	}
	return true;
}

#endif
