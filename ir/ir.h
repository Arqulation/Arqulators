/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_IR_H
#define ARQULATORS_IR_H

// An experiment: a small intermediate form a recompiler's front end translates a guest block into,
// which is cleaned up once (ir.c) and then either run as it is (interp.c) or turned into host code
// (x64.c). Nothing in it is specific to one guest CPU: guest registers are fields of the guest's
// state at fixed offsets, and what only a guest's framework knows (its memory, its exits, its
// helpers) is a guest op, numbered from IR_GUEST, which the guest describes (struct IrGuestInfo) and
// runs or lowers itself.
//
// Values are 32-bit temps, each set once (except where a front end joins two paths through one, which
// only IR_SET may do), so propagation needs no flow analysis. Control within a block is forward jumps
// to labels; between blocks it is IR_GOTO, whose target is patched to link blocks.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum IrOpcode {
	IR_NOP,
	// d = imm
	IR_CONST,
	// d = a
	IR_MOV,
	// d = a, where d may be set more than once (a value two paths join through)
	IR_SET,
	// d = the guest state's 8, 16 or 32 bits at imm, zero-extended; and stores of a there
	IR_LD8,
	IR_LD16,
	IR_LD32,
	IR_ST8,
	IR_ST16,
	IR_ST32,
	// d = a op b, and the same with b the immediate
	IR_ADD,
	IR_SUB,
	IR_AND,
	IR_OR,
	IR_XOR,
	IR_SHL,
	IR_SHR,
	IR_SAR,
	IR_ROR,
	IR_MUL,
	// d = 1 if a op b holds, else 0 (unsigned and signed less than)
	IR_SEQ,
	IR_SNE,
	IR_SLTU,
	IR_SLT,
	IR_ADDI,
	IR_SUBI,
	IR_ANDI,
	IR_ORI,
	IR_XORI,
	IR_SHLI,
	IR_SHRI,
	IR_SARI,
	IR_RORI,
	IR_MULI,
	IR_SEQI,
	IR_SNEI,
	IR_SLTUI,
	IR_SLTI,
	// d = ~a, -a, and a's low 8 or 16 bits zero- or sign-extended
	IR_NOT,
	IR_NEG,
	IR_ZX8,
	IR_ZX16,
	IR_SX8,
	IR_SX16,
	// d = a ? b : the temp numbered imm
	IR_SEL,
	// Forward jumps within the block: to the label numbered imm (to, once laid out), always, or when
	// a is zero or not
	IR_LABEL,
	IR_JMP,
	IR_JZ,
	IR_JNZ,
	// The guest's cycle counter, which counts up to 0 at the next event: plus imm
	IR_CYC,
	// Goes to the label imm (to) when the cycle counter is at imm2 or past it
	IR_CHECK,
	// Goes on at ptr: another block, or a stub until the link is made (patched in place)
	IR_GOTO,
	// What follows is cold code, laid out apart from the block's body
	IR_COLD,
	// Code may come in here from outside (a careful copy's instruction imm): nothing before it is known
	IR_ENTRY,
	IR_GUEST = 0x80,
};

struct IrInst {
	uint8_t op;
	uint8_t pad;
	uint16_t d, a, b;
	union {
		struct {
			int32_t imm;
			int32_t imm2;
		};
		const struct IrInst* to;
		void* ptr;
	};
};

// What the optimizer needs to know of a guest op.
enum {
	// It sets d, and uses a, b
	IR_DEF = 1,
	IR_USE_A = 2,
	IR_USE_B = 4,
	// It may read or write any of the guest's state (its registers have to be where they live first,
	// and may have changed after)
	IR_BARRIER = 8,
	// Control may leave the block at it: the registers have to be where they live first
	IR_EXITS = 16,
	// It never falls through to what follows
	IR_ENDS = 32,
	// It has effects besides d (never removed when d is unused)
	IR_EFFECT = 64,
	// imm is a label (to, once laid out), like IR_JMP's
	IR_LABELED = 128,
	// It may write guest memory, which may be in the guest's state outside its registers
	IR_WRITES_MEM = 256,
};

struct IrGuestInfo {
	// Flags (above) of each guest op, from IR_GUEST
	const uint16_t* flags;
	int count;
	const char* const* names;
	// Whether the state's bytes [offset, offset + size) are the guest's registers, which an
	// IR_WRITES_MEM op leaves alone.
	bool (*isReg)(int32_t offset, int size);
	// How many low bits each guest op's result may have set (0: all 32); NULL for all 32
	const uint8_t* defBits;
};

enum {
	IR_MAX_INSTS = 4096,
	IR_MAX_TEMPS = 4096,
	IR_MAX_LABELS = 512,
	IR_NONE = 0xFFFF,
};

// A block being built.
struct IrBlock {
	const struct IrGuestInfo* guest;
	struct IrInst insts[IR_MAX_INSTS];
	int count;
	int temps;
	int labels;
	bool overflow;
	// Where each label is in insts, once placed
	int labelAt[IR_MAX_LABELS];
	// Per-temp work space for the passes
	int32_t value[IR_MAX_TEMPS];
	uint8_t known[IR_MAX_TEMPS];
	// How many low bits a temp may have set
	uint8_t bits[IR_MAX_TEMPS];
	uint16_t alias[IR_MAX_TEMPS];
	uint16_t uses[IR_MAX_TEMPS];
	// Counts, for ARQ_IR_STATS
	int before;
};

void irBegin(struct IrBlock*, const struct IrGuestInfo*);
uint16_t irTemp(struct IrBlock*);
int irNewLabel(struct IrBlock*);
struct IrInst* irEmit(struct IrBlock*, uint8_t op, uint16_t d, uint16_t a, uint16_t b, int32_t imm, int32_t imm2);

// Builders. Each returns its result temp.
uint16_t irConst(struct IrBlock*, int32_t value);
uint16_t irLoad(struct IrBlock*, int size, int32_t offset);
void irStore(struct IrBlock*, int size, int32_t offset, uint16_t value);
uint16_t irOp(struct IrBlock*, uint8_t op, uint16_t a, uint16_t b);
uint16_t irOpI(struct IrBlock*, uint8_t op, uint16_t a, int32_t imm);
uint16_t irUnary(struct IrBlock*, uint8_t op, uint16_t a);
uint16_t irSel(struct IrBlock*, uint16_t cond, uint16_t a, uint16_t b);
void irSet(struct IrBlock*, uint16_t d, uint16_t a);
void irLabel(struct IrBlock*, int label);
void irJump(struct IrBlock*, uint8_t op, uint16_t a, int label);
void irCycles(struct IrBlock*, int32_t n);
void irCheck(struct IrBlock*, int32_t threshold, int label);

// The passes: constants folded, copies propagated, loads of a guest field after a store of it
// forwarded, stores overwritten before anything could see them dropped, and what nothing uses dropped.
void irOptimize(struct IrBlock*);
// The flags of any op (guest ops' from the guest's table).
extern const uint16_t irCoreFlags[IR_GUEST];

static inline uint16_t irFlags(const struct IrBlock* b, uint8_t op) {
	return op < IR_GUEST ? irCoreFlags[op] : b->guest->flags[op - IR_GUEST];
}
void irDump(const struct IrBlock*, const char* title);

// Lays a block out to run (interp.c): without labels, each jump's imm the distance to its target in
// instructions. The body goes at hot, the cold code at cold (both 16-byte aligned); returns false if
// either doesn't fit before its end. *hotEnd and *coldEnd are where each part ends; where is set to
// each instruction's place, by its index in the block.
bool irLayout(const struct IrBlock*, struct IrInst* hot, const struct IrInst* hotLimit, struct IrInst* cold,
              const struct IrInst* coldLimit, struct IrInst** hotEnd, struct IrInst** coldEnd, struct IrInst** where);

// Running laid-out IR. A guest op runs as guestOp says: it returns where to go on, or NULL to leave
// irRun with exitCode.
struct IrRun;
typedef const struct IrInst* (*IrGuestOp)(struct IrRun*, const struct IrInst*);
struct IrRun {
	uint8_t* state;
	int32_t cyc;
	int exitCode;
	IrGuestOp guestOp;
	void* guest;
	uint32_t t[IR_MAX_TEMPS];
};
int irRun(struct IrRun*, const struct IrInst* at);

// Totals for ARQ_IR_STATS.
struct IrStats {
	uint64_t blocks, before, after;
};
extern struct IrStats irStats;

#endif
