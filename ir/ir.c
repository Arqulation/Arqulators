/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "ir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct IrStats irStats;

// What each core op is.
const uint16_t irCoreFlags[IR_GUEST] = {
	[IR_NOP] = 0,
	[IR_CONST] = IR_DEF,
	[IR_MOV] = IR_DEF | IR_USE_A,
	[IR_SET] = IR_DEF | IR_USE_A | IR_EFFECT,
	[IR_LD8] = IR_DEF,
	[IR_LD16] = IR_DEF,
	[IR_LD32] = IR_DEF,
	[IR_ST8] = IR_USE_A | IR_EFFECT,
	[IR_ST16] = IR_USE_A | IR_EFFECT,
	[IR_ST32] = IR_USE_A | IR_EFFECT,
	[IR_ADD] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_SUB] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_AND] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_OR] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_XOR] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_SHL] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_SHR] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_SAR] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_ROR] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_MUL] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_SEQ] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_SNE] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_SLTU] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_SLT] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_ADDI] = IR_DEF | IR_USE_A,
	[IR_SUBI] = IR_DEF | IR_USE_A,
	[IR_ANDI] = IR_DEF | IR_USE_A,
	[IR_ORI] = IR_DEF | IR_USE_A,
	[IR_XORI] = IR_DEF | IR_USE_A,
	[IR_SHLI] = IR_DEF | IR_USE_A,
	[IR_SHRI] = IR_DEF | IR_USE_A,
	[IR_SARI] = IR_DEF | IR_USE_A,
	[IR_RORI] = IR_DEF | IR_USE_A,
	[IR_MULI] = IR_DEF | IR_USE_A,
	[IR_SEQI] = IR_DEF | IR_USE_A,
	[IR_SNEI] = IR_DEF | IR_USE_A,
	[IR_SLTUI] = IR_DEF | IR_USE_A,
	[IR_SLTI] = IR_DEF | IR_USE_A,
	[IR_NOT] = IR_DEF | IR_USE_A,
	[IR_NEG] = IR_DEF | IR_USE_A,
	[IR_ZX8] = IR_DEF | IR_USE_A,
	[IR_ZX16] = IR_DEF | IR_USE_A,
	[IR_SX8] = IR_DEF | IR_USE_A,
	[IR_SX16] = IR_DEF | IR_USE_A,
	[IR_SEL] = IR_DEF | IR_USE_A | IR_USE_B,
	[IR_LABEL] = 0,
	[IR_JMP] = IR_ENDS | IR_LABELED | IR_EFFECT,
	[IR_JZ] = IR_USE_A | IR_LABELED | IR_EFFECT,
	[IR_JNZ] = IR_USE_A | IR_LABELED | IR_EFFECT,
	[IR_CYC] = IR_EFFECT,
	[IR_CHECK] = IR_EXITS | IR_LABELED | IR_EFFECT,
	[IR_GOTO] = IR_EXITS | IR_ENDS | IR_EFFECT,
	[IR_COLD] = IR_EFFECT,
	[IR_ENTRY] = IR_EFFECT,
};

static const char* const coreNames[IR_GUEST] = {
	"nop", "const", "mov", "set", "ld8", "ld16", "ld32", "st8", "st16", "st32",
	"add", "sub", "and", "or", "xor", "shl", "shr", "sar", "ror", "mul", "seq", "sne", "sltu", "slt",
	"addi", "subi", "andi", "ori", "xori", "shli", "shri", "sari", "rori", "muli", "seqi", "snei", "sltui", "slti",
	"not", "neg", "zx8", "zx16", "sx8", "sx16", "sel", "label", "jmp", "jz", "jnz", "cyc", "check", "goto", "cold", "entry",
};

void irBegin(struct IrBlock* b, const struct IrGuestInfo* guest) {
	b->guest = guest;
	b->count = 0;
	b->temps = 0;
	b->labels = 0;
	b->overflow = false;
}

uint16_t irTemp(struct IrBlock* b) {
	if (b->temps >= IR_MAX_TEMPS - 1) {
		b->overflow = true;
		return 0;
	}
	return (uint16_t) b->temps++;
}

int irNewLabel(struct IrBlock* b) {
	if (b->labels >= IR_MAX_LABELS) {
		b->overflow = true;
		return 0;
	}
	b->labelAt[b->labels] = -1;
	return b->labels++;
}

struct IrInst* irEmit(struct IrBlock* b, uint8_t op, uint16_t d, uint16_t a, uint16_t b2, int32_t imm, int32_t imm2) {
	static struct IrInst sink;
	if (b->count >= IR_MAX_INSTS) {
		b->overflow = true;
		return &sink;
	}
	struct IrInst* in = &b->insts[b->count++];
	*in = (struct IrInst) { .op = op, .d = d, .a = a, .b = b2 };
	in->imm = imm;
	in->imm2 = imm2;
	return in;
}

uint16_t irConst(struct IrBlock* b, int32_t value) {
	uint16_t d = irTemp(b);
	irEmit(b, IR_CONST, d, IR_NONE, IR_NONE, value, 0);
	return d;
}

uint16_t irLoad(struct IrBlock* b, int size, int32_t offset) {
	uint16_t d = irTemp(b);
	irEmit(b, size == 1 ? IR_LD8 : size == 2 ? IR_LD16 : IR_LD32, d, IR_NONE, IR_NONE, offset, 0);
	return d;
}

void irStore(struct IrBlock* b, int size, int32_t offset, uint16_t value) {
	irEmit(b, size == 1 ? IR_ST8 : size == 2 ? IR_ST16 : IR_ST32, IR_NONE, value, IR_NONE, offset, 0);
}

uint16_t irOp(struct IrBlock* b, uint8_t op, uint16_t a, uint16_t b2) {
	uint16_t d = irTemp(b);
	irEmit(b, op, d, a, b2, 0, 0);
	return d;
}

uint16_t irOpI(struct IrBlock* b, uint8_t op, uint16_t a, int32_t imm) {
	uint16_t d = irTemp(b);
	irEmit(b, op, d, a, IR_NONE, imm, 0);
	return d;
}

uint16_t irUnary(struct IrBlock* b, uint8_t op, uint16_t a) {
	uint16_t d = irTemp(b);
	irEmit(b, op, d, a, IR_NONE, 0, 0);
	return d;
}

uint16_t irSel(struct IrBlock* b, uint16_t cond, uint16_t a, uint16_t c) {
	uint16_t d = irTemp(b);
	irEmit(b, IR_SEL, d, cond, a, c, 0);
	return d;
}

void irSet(struct IrBlock* b, uint16_t d, uint16_t a) {
	irEmit(b, IR_SET, d, a, IR_NONE, 0, 0);
}

void irLabel(struct IrBlock* b, int label) {
	b->labelAt[label] = b->count;
	irEmit(b, IR_LABEL, IR_NONE, IR_NONE, IR_NONE, label, 0);
}

void irJump(struct IrBlock* b, uint8_t op, uint16_t a, int label) {
	irEmit(b, op, IR_NONE, a, IR_NONE, label, 0);
}

void irCycles(struct IrBlock* b, int32_t n) {
	if (n) {
		irEmit(b, IR_CYC, IR_NONE, IR_NONE, IR_NONE, n, 0);
	}
}

void irCheck(struct IrBlock* b, int32_t threshold, int label) {
	irEmit(b, IR_CHECK, IR_NONE, IR_NONE, IR_NONE, label, threshold);
}

// Passes.

static bool isImmForm(uint8_t op) {
	return op >= IR_ADDI && op <= IR_SLTI;
}

static uint8_t immForm(uint8_t op) {
	return (uint8_t) (op - IR_ADD + IR_ADDI);
}

static bool commutes(uint8_t op) {
	switch (op) {
	case IR_ADD:
	case IR_AND:
	case IR_OR:
	case IR_XOR:
	case IR_MUL:
	case IR_SEQ:
	case IR_SNE:
		return true;
	default:
		return false;
	}
}

static uint32_t fold(uint8_t op, uint32_t a, uint32_t b) {
	switch (op) {
	case IR_ADD:
	case IR_ADDI:
		return a + b;
	case IR_SUB:
	case IR_SUBI:
		return a - b;
	case IR_AND:
	case IR_ANDI:
		return a & b;
	case IR_OR:
	case IR_ORI:
		return a | b;
	case IR_XOR:
	case IR_XORI:
		return a ^ b;
	case IR_SHL:
	case IR_SHLI:
		return (b & 31) == b ? a << b : 0;
	case IR_SHR:
	case IR_SHRI:
		return b < 32 ? a >> b : 0;
	case IR_SAR:
	case IR_SARI:
		return (uint32_t) ((int32_t) a >> (b < 32 ? b : 31));
	case IR_ROR:
	case IR_RORI:
		b &= 31;
		return b ? a >> b | a << (32 - b) : a;
	case IR_MUL:
	case IR_MULI:
		return a * b;
	case IR_SEQ:
	case IR_SEQI:
		return a == b;
	case IR_SNE:
	case IR_SNEI:
		return a != b;
	case IR_SLTU:
	case IR_SLTUI:
		return a < b;
	case IR_SLT:
	case IR_SLTI:
		return (int32_t) a < (int32_t) b;
	default:
		return 0;
	}
}

static uint32_t foldUnary(uint8_t op, uint32_t a) {
	switch (op) {
	case IR_NOT:
		return ~a;
	case IR_NEG:
		return -a;
	case IR_ZX8:
		return a & 0xFF;
	case IR_ZX16:
		return a & 0xFFFF;
	case IR_SX8:
		return (uint32_t) (int32_t) (int8_t) a;
	case IR_SX16:
		return (uint32_t) (int32_t) (int16_t) a;
	default:
		return a;
	}
}

static void toConst(struct IrInst* in, uint32_t value) {
	in->op = IR_CONST;
	in->a = in->b = IR_NONE;
	in->imm = (int32_t) value;
	in->imm2 = 0;
}

static void toMov(struct IrInst* in, uint16_t a) {
	in->op = IR_MOV;
	in->a = a;
	in->b = IR_NONE;
}

// A guest field's value as last stored or loaded, while nothing since can have changed it.
struct Known {
	int32_t offset;
	int size;
	uint16_t temp;
	// Stored from a temp that may be wider than the field
	bool wide;
};

enum { KNOWN_MAX = 64 };

static uint16_t resolve(const struct IrBlock* b, uint16_t t) {
	return t == IR_NONE ? t : b->alias[t];
}

// Whether a value is known to fit in bits.
static bool fits(const struct IrBlock* b, uint16_t t, int bits) {
	return b->bits[t] <= bits || (b->known[t] == 1 && ((uint32_t) b->value[t] >> bits) == 0);
}

static int bitLength(uint32_t v) {
	return v ? 32 - __builtin_clz(v) : 0;
}

static int most(int a, int b) {
	return a > b ? a : b;
}

static int least(int a, int b) {
	return a < b ? a : b;
}

// How many low bits an instruction's result may have set, from what its operands may have.
static int resultBits(const struct IrBlock* b, const struct IrInst* in) {
	uint8_t const op = in->op;
	int const ba = in->a != IR_NONE && in->a < b->temps ? b->bits[in->a] : 32;
	int const bb = in->b != IR_NONE && in->b < b->temps ? b->bits[in->b] : 32;
	uint32_t const imm = (uint32_t) in->imm;
	switch (op) {
	case IR_CONST:
		return bitLength(imm);
	case IR_MOV:
		return ba;
	case IR_LD8:
	case IR_ZX8:
		return op == IR_ZX8 ? least(8, ba) : 8;
	case IR_LD16:
	case IR_ZX16:
		return op == IR_ZX16 ? least(16, ba) : 16;
	case IR_AND:
		return least(ba, bb);
	case IR_OR:
	case IR_XOR:
		return most(ba, bb);
	case IR_ADD:
		return least(32, most(ba, bb) + 1);
	case IR_ANDI:
		return least(ba, bitLength(imm));
	case IR_ORI:
	case IR_XORI:
		return most(ba, bitLength(imm));
	case IR_ADDI:
		return least(32, most(ba, bitLength(imm)) + 1);
	case IR_SHLI:
		return imm >= 32 ? 0 : least(32, ba + (int) imm);
	case IR_SHRI:
		return imm >= 32 ? 0 : most(0, ba - (int) imm);
	case IR_SARI:
		return ba < 32 ? most(0, ba - (int) (imm & 31)) : 32;
	case IR_MUL:
		return least(32, ba + bb);
	case IR_SEQ:
	case IR_SNE:
	case IR_SLTU:
	case IR_SLT:
	case IR_SEQI:
	case IR_SNEI:
	case IR_SLTUI:
	case IR_SLTI:
		return 1;
	case IR_SEL: {
		int const bc = (uint16_t) in->imm < b->temps ? b->bits[(uint16_t) in->imm] : 32;
		return most(bb, bc);
	}
	default:
		if (op >= IR_GUEST && b->guest->defBits && op - IR_GUEST < b->guest->count) {
			int const n = b->guest->defBits[op - IR_GUEST];
			return n ? n : 32;
		}
		return 32;
	}
}

// A pure op's value, for finding it computed again.
struct Value {
	uint8_t op;
	uint16_t a, b;
	int32_t imm;
	uint16_t temp;
};

static bool pure(uint8_t op) {
	return op >= IR_ADD && op <= IR_SX16;
}

static void simplify(struct IrBlock*, struct IrInst*, const bool* multi, struct Known*, int* knownCount);

// ARQ_IR_NOVN=1 turns off the narrowing and the reuse of values (for comparing).
static int noValueReuse = -1;

static void forward(struct IrBlock* b) {
	if (noValueReuse < 0) {
		noValueReuse = getenv("ARQ_IR_NOVN") != NULL;
	}
	bool multi[IR_MAX_TEMPS];
	memset(multi, 0, (size_t) b->temps);
	for (int i = 0; i < b->count; ++i) {
		if (b->insts[i].op == IR_SET) {
			multi[b->insts[i].d] = true;
		}
	}
	for (int t = 0; t < b->temps; ++t) {
		b->alias[t] = (uint16_t) t;
		b->known[t] = 0;
		b->bits[t] = 32;
	}
	struct Known known[KNOWN_MAX];
	int knownCount = 0;
	struct Value values[KNOWN_MAX];
	int valueCount = 0;
	for (int i = 0; i < b->count; ++i) {
		struct IrInst* in = &b->insts[i];
		simplify(b, in, multi, known, &knownCount);
		uint16_t const flags = irFlags(b, in->op);
		if (in->op == IR_LABEL || in->op == IR_COLD || in->op == IR_ENTRY) {
			valueCount = 0;
		}
		if (!(flags & IR_DEF) || in->d == IR_NONE || multi[in->d]) {
			continue;
		}
		if (noValueReuse) {
			b->bits[in->d] = 32;
			continue;
		}
		// Narrowing what is already narrow.
		uint8_t op = in->op;
		if (((op == IR_ZX8 && b->bits[in->a] <= 8) || (op == IR_ZX16 && b->bits[in->a] <= 16) ||
		     (op == IR_ANDI && ((uint32_t) in->imm & ((uint32_t) in->imm + 1)) == 0 && b->bits[in->a] <= bitLength((uint32_t) in->imm))) &&
		    !multi[in->a]) {
			toMov(in, in->a);
			b->alias[in->d] = in->a;
			b->known[in->d] = b->known[in->a];
			b->value[in->d] = b->value[in->a];
			op = IR_MOV;
		}
		// The same value computed again.
		if (pure(op) && !(in->a != IR_NONE && multi[in->a]) && !(in->b != IR_NONE && multi[in->b])) {
			int v;
			for (v = 0; v < valueCount; ++v) {
				if (values[v].op == op && values[v].a == in->a && values[v].b == in->b && values[v].imm == in->imm) {
					break;
				}
			}
			if (v < valueCount) {
				uint16_t const from = values[v].temp;
				toMov(in, from);
				b->alias[in->d] = from;
				b->known[in->d] = b->known[from];
				b->value[in->d] = b->value[from];
				op = IR_MOV;
			} else if (valueCount < KNOWN_MAX) {
				values[valueCount++] = (struct Value) { op, in->a, in->b, in->imm, in->d };
			} else {
				memmove(values, values + 1, (KNOWN_MAX - 1) * sizeof(*values));
				values[KNOWN_MAX - 1] = (struct Value) { op, in->a, in->b, in->imm, in->d };
			}
		}
		b->bits[in->d] = (uint8_t) resultBits(b, in);
	}
}

// Folds and rewrites one instruction, from what is known of its operands.
static void simplify(struct IrBlock* b, struct IrInst* in, const bool* multi, struct Known* known, int* knownCountP) {
	int knownCount = *knownCountP;
	{
		uint16_t const flags = irFlags(b, in->op);
		if (flags & IR_USE_A) {
			in->a = resolve(b, in->a);
		}
		if (flags & IR_USE_B) {
			in->b = resolve(b, in->b);
		}
		if (in->op == IR_SEL) {
			in->imm = resolve(b, (uint16_t) in->imm);
		}
		if (in->op == IR_LABEL || in->op == IR_COLD || in->op == IR_ENTRY || (flags & IR_BARRIER)) {
			knownCount = 0;
		} else if (flags & IR_WRITES_MEM) {
			int kept = 0;
			for (int k = 0; k < knownCount; ++k) {
				if (b->guest->isReg(known[k].offset, known[k].size)) {
					known[kept++] = known[k];
				}
			}
			knownCount = kept;
		}
		if (in->op >= IR_GUEST) {
			goto out;
		}
		uint8_t op = in->op;
		bool const def = (flags & IR_DEF) && !multi[in->d];
		switch (op) {
		case IR_CONST:
			if (def) {
				b->known[in->d] = 1;
				b->value[in->d] = in->imm;
			}
			break;
		case IR_MOV:
			if (def) {
				b->alias[in->d] = in->a;
				b->known[in->d] = b->known[in->a];
				b->value[in->d] = b->value[in->a];
			}
			break;
		case IR_LD8:
		case IR_LD16:
		case IR_LD32: {
			int const size = op == IR_LD8 ? 1 : op == IR_LD16 ? 2 : 4;
			int k;
			for (k = 0; k < knownCount; ++k) {
				if (known[k].offset == in->imm && known[k].size == size) {
					break;
				}
			}
			if (k < knownCount && !multi[known[k].temp]) {
				uint16_t from = known[k].temp;
				if (known[k].wide && size < 4 && !fits(b, from, size * 8)) {
					in->op = size == 1 ? IR_ZX8 : IR_ZX16;
					in->a = from;
				} else {
					toMov(in, from);
					if (def) {
						b->alias[in->d] = from;
						b->known[in->d] = b->known[from];
						b->value[in->d] = b->value[from];
					}
					break;
				}
				if (b->known[from] == 1 && def) {
					uint32_t v = foldUnary(in->op, (uint32_t) b->value[from]);
					toConst(in, v);
					b->known[in->d] = 1;
					b->value[in->d] = (int32_t) v;
				}
				break;
			}
			if (def && knownCount < KNOWN_MAX) {
				known[knownCount++] = (struct Known) { in->imm, size, in->d, false };
			}
			break;
		}
		case IR_ST8:
		case IR_ST16:
		case IR_ST32: {
			int const size = op == IR_ST8 ? 1 : op == IR_ST16 ? 2 : 4;
			int kept = 0;
			for (int k = 0; k < knownCount; ++k) {
				if (known[k].offset + known[k].size <= in->imm || in->imm + size <= known[k].offset) {
					known[kept++] = known[k];
				}
			}
			knownCount = kept;
			if (knownCount < KNOWN_MAX && !multi[in->a]) {
				known[knownCount++] = (struct Known) { in->imm, size, in->a, size < 4 };
			}
			break;
		}
		case IR_SEL:
			if (def && b->known[in->a] == 1) {
				toMov(in, b->value[in->a] ? in->b : (uint16_t) in->imm);
				b->alias[in->d] = in->a;
				b->known[in->d] = b->known[in->a];
				b->value[in->d] = b->value[in->a];
			}
			break;
		case IR_JZ:
		case IR_JNZ:
			if (b->known[in->a] == 1) {
				bool const taken = (b->value[in->a] == 0) == (op == IR_JZ);
				if (taken) {
					in->op = IR_JMP;
					in->a = IR_NONE;
				} else {
					in->op = IR_NOP;
				}
			}
			break;
		default:
			if (op >= IR_ADD && op <= IR_SLT) {
				bool ka = b->known[in->a] == 1, kb = b->known[in->b] == 1;
				if (ka && kb) {
					if (def) {
						uint32_t v = fold(op, (uint32_t) b->value[in->a], (uint32_t) b->value[in->b]);
						toConst(in, v);
						b->known[in->d] = 1;
						b->value[in->d] = (int32_t) v;
					}
					break;
				}
				if (ka && commutes(op)) {
					uint16_t t = in->a;
					in->a = in->b;
					in->b = t;
					kb = true;
				}
				if (kb) {
					in->imm = b->value[in->b];
					in->b = IR_NONE;
					in->op = immForm(op);
					op = in->op;
				}
			}
			if (isImmForm(op)) {
				if (b->known[in->a] == 1) {
					if (def) {
						uint32_t v = fold(op, (uint32_t) b->value[in->a], (uint32_t) in->imm);
						toConst(in, v);
						b->known[in->d] = 1;
						b->value[in->d] = (int32_t) v;
					}
					break;
				}
				// Identities.
				uint32_t const imm = (uint32_t) in->imm;
				if ((imm == 0 && (op == IR_ADDI || op == IR_SUBI || op == IR_ORI || op == IR_XORI || op == IR_SHLI || op == IR_SHRI || op == IR_SARI || op == IR_RORI)) ||
				    (imm == 0xFFFFFFFFu && op == IR_ANDI) || (imm == 1 && op == IR_MULI)) {
					toMov(in, in->a);
					if (def) {
						b->alias[in->d] = in->a;
					}
				} else if (imm == 0 && (op == IR_ANDI || op == IR_MULI) && def) {
					toConst(in, 0);
					b->known[in->d] = 1;
					b->value[in->d] = 0;
				}
				break;
			}
			if (op >= IR_NOT && op <= IR_SX16 && b->known[in->a] == 1 && def) {
				uint32_t v = foldUnary(op, (uint32_t) b->value[in->a]);
				toConst(in, v);
				b->known[in->d] = 1;
				b->value[in->d] = (int32_t) v;
			}
			break;
		}
	}
out:
	*knownCountP = knownCount;
}

// Drops stores that a later one overwrites with nothing between that could see the first.
static void deadStores(struct IrBlock* b) {
	struct {
		int32_t offset;
		int size;
	} later[KNOWN_MAX];
	int count = 0;
	for (int i = b->count - 1; i >= 0; --i) {
		struct IrInst* in = &b->insts[i];
		uint8_t const op = in->op;
		uint16_t const flags = irFlags(b, op);
		if (op == IR_LABEL || op == IR_COLD || op == IR_ENTRY || (flags & (IR_BARRIER | IR_EXITS | IR_LABELED | IR_ENDS))) {
			count = 0;
			continue;
		}
		if (op == IR_LD8 || op == IR_LD16 || op == IR_LD32) {
			int const size = op == IR_LD8 ? 1 : op == IR_LD16 ? 2 : 4;
			int kept = 0;
			for (int k = 0; k < count; ++k) {
				if (later[k].offset + later[k].size <= in->imm || in->imm + size <= later[k].offset) {
					later[kept++] = later[k];
				}
			}
			count = kept;
			continue;
		}
		if (op == IR_ST8 || op == IR_ST16 || op == IR_ST32) {
			int const size = op == IR_ST8 ? 1 : op == IR_ST16 ? 2 : 4;
			bool covered = false;
			for (int k = 0; k < count; ++k) {
				if (later[k].offset <= in->imm && in->imm + size <= later[k].offset + later[k].size) {
					covered = true;
					break;
				}
			}
			if (covered) {
				in->op = IR_NOP;
				in->a = IR_NONE;
			} else if (count < KNOWN_MAX) {
				later[count].offset = in->imm;
				later[count].size = size;
				++count;
			}
		}
	}
}

static void countUses(struct IrBlock* b) {
	memset(b->uses, 0, (size_t) b->temps * sizeof(b->uses[0]));
	for (int i = 0; i < b->count; ++i) {
		const struct IrInst* in = &b->insts[i];
		uint16_t const flags = irFlags(b, in->op);
		if ((flags & IR_USE_A) && in->a != IR_NONE) {
			++b->uses[in->a];
		}
		if ((flags & IR_USE_B) && in->b != IR_NONE) {
			++b->uses[in->b];
		}
		if (in->op == IR_SEL) {
			++b->uses[(uint16_t) in->imm];
		}
	}
}

// Drops what nothing uses, and what can't be reached.
static void deadCode(struct IrBlock* b) {
	bool reachable = true;
	for (int i = 0; i < b->count; ++i) {
		struct IrInst* in = &b->insts[i];
		if (in->op == IR_LABEL || in->op == IR_COLD || in->op == IR_ENTRY) {
			reachable = true;
		} else if (!reachable) {
			in->op = IR_NOP;
		} else if (irFlags(b, in->op) & IR_ENDS) {
			reachable = false;
		}
	}
	countUses(b);
	bool changed = true;
	while (changed) {
		changed = false;
		for (int i = b->count - 1; i >= 0; --i) {
			struct IrInst* in = &b->insts[i];
			uint16_t const flags = irFlags(b, in->op);
			if (in->op == IR_NOP || !(flags & IR_DEF) || (flags & IR_EFFECT) || b->uses[in->d]) {
				continue;
			}
			if ((flags & IR_USE_A) && in->a != IR_NONE) {
				--b->uses[in->a];
			}
			if ((flags & IR_USE_B) && in->b != IR_NONE) {
				--b->uses[in->b];
			}
			if (in->op == IR_SEL) {
				--b->uses[(uint16_t) in->imm];
			}
			in->op = IR_NOP;
			changed = true;
		}
	}
	// Labels nothing jumps to.
	bool target[IR_MAX_LABELS];
	memset(target, 0, (size_t) b->labels);
	for (int i = 0; i < b->count; ++i) {
		if (irFlags(b, b->insts[i].op) & IR_LABELED) {
			target[b->insts[i].imm] = true;
		}
	}
	for (int i = 0; i < b->count; ++i) {
		if (b->insts[i].op == IR_LABEL && !target[b->insts[i].imm]) {
			b->insts[i].op = IR_NOP;
		}
	}
	// A jump to the very next label.
	for (int i = 0; i < b->count; ++i) {
		struct IrInst* in = &b->insts[i];
		if (in->op != IR_JMP) {
			continue;
		}
		int j = i + 1;
		while (j < b->count && b->insts[j].op == IR_NOP) {
			++j;
		}
		if (j < b->count && b->insts[j].op == IR_LABEL && b->insts[j].imm == in->imm) {
			in->op = IR_NOP;
		}
	}
}

static void compact(struct IrBlock* b) {
	int out = 0;
	for (int i = 0; i < b->count; ++i) {
		if (b->insts[i].op != IR_NOP) {
			if (b->insts[i].op == IR_LABEL) {
				b->labelAt[b->insts[i].imm] = out;
			}
			b->insts[out++] = b->insts[i];
		}
	}
	b->count = out;
}

void irOptimize(struct IrBlock* b) {
	b->before = b->count;
	int nops = 0;
	for (int i = 0; i < b->count; ++i) {
		nops += b->insts[i].op == IR_NOP;
	}
	b->before -= nops;
	forward(b);
	deadStores(b);
	deadCode(b);
	// Again, now that jumps folded may have joined straight lines.
	forward(b);
	deadStores(b);
	deadCode(b);
	compact(b);
	++irStats.blocks;
	irStats.before += (uint64_t) b->before;
	irStats.after += (uint64_t) b->count;
}

void irDump(const struct IrBlock* b, const char* title) {
	fprintf(stderr, "== %s (%d ops, %d before)\n", title, b->count, b->before);
	for (int i = 0; i < b->count; ++i) {
		const struct IrInst* in = &b->insts[i];
		const char* name = in->op < IR_GUEST ? coreNames[in->op] : (in->op - IR_GUEST < b->guest->count ? b->guest->names[in->op - IR_GUEST] : "guest?");
		uint16_t const flags = irFlags(b, in->op);
		fprintf(stderr, "  %3d %-8s", i, name ? name : "?");
		if (flags & IR_DEF) {
			fprintf(stderr, " t%d =", in->d);
		}
		if ((flags & IR_USE_A) && in->a != IR_NONE) {
			fprintf(stderr, " t%d", in->a);
		}
		if ((flags & IR_USE_B) && in->b != IR_NONE) {
			fprintf(stderr, " t%d", in->b);
		}
		fprintf(stderr, " #%d", in->imm);
		if (in->imm2) {
			fprintf(stderr, " #%d", in->imm2);
		}
		fprintf(stderr, "\n");
	}
}

bool irLayout(const struct IrBlock* b, struct IrInst* hot, const struct IrInst* hotLimit, struct IrInst* cold,
              const struct IrInst* coldLimit, struct IrInst** hotEnd, struct IrInst** coldEnd, struct IrInst** where) {
	struct IrInst* labelPlace[IR_MAX_LABELS];
	struct IrInst* p = hot;
	const struct IrInst* limit = hotLimit;
	// Places first, then the copy with jumps resolved.
	for (int i = 0; i < b->count; ++i) {
		const struct IrInst* in = &b->insts[i];
		if (in->op == IR_COLD) {
			*hotEnd = p;
			p = cold;
			limit = coldLimit;
		}
		where[i] = p;
		if (in->op == IR_LABEL) {
			labelPlace[in->imm] = p;
		} else if (in->op != IR_COLD && in->op != IR_ENTRY) {
			++p;
		}
		if (p > limit) {
			return false;
		}
	}
	if (p > limit) {
		return false;
	}
	bool inCold = false;
	for (int i = 0; i < b->count; ++i) {
		const struct IrInst* in = &b->insts[i];
		if (in->op == IR_COLD) {
			inCold = true;
			continue;
		}
		if (in->op == IR_LABEL || in->op == IR_ENTRY) {
			continue;
		}
		struct IrInst* out = where[i];
		*out = *in;
		if (irFlags(b, in->op) & IR_LABELED) {
			out->imm = (int32_t) (labelPlace[in->imm] - out);
		}
	}
	if (inCold) {
		*coldEnd = p;
	} else {
		*hotEnd = p;
		*coldEnd = cold;
	}
	return true;
}
