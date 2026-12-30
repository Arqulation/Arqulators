/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The SCSP DSP's recompiler, included by scsp.inc. A sample runs the whole program, the same steps
 * each time, so each program is compiled into one function that runs all of them, straight through:
 * every field of every step settled when it's compiled, the registers every step uses (SFT_REG,
 * FRC_REG, Y_REG, ADRS_REG, INPUTS, the memory address and the values read and written) kept in the
 * host's registers from the first step to the last, and the memory read or write each step finishes
 * known from the steps before it. What a program reads that its CPU can change between samples
 * (COEF, MADRS, MEMS, MIXS, EXTS, TEMP, RBL, RBP, MDEC_CT) is read as it runs.
 *
 * It does exactly what scspDSPStep does, step by step, so a sample's sound, memory and state are the
 * interpreter's. Nothing it keeps is state: a program's code is found again from the program as
 * scspRunDSP decodes it (after every write to MPROG and every state load), and kept while the program
 * is the one compiled.
 *
 * One backend, written for AArch64 (emit/a64emit.h), runs on x86-64 through emit/x64a64.h, as
 * arqGEN's recompilers do. Its tables are the process's, for SCSPs run on one thread. */
#ifndef SCSP_DSP_JIT
#if (defined(__aarch64__) || defined(__x86_64__)) && (defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__))
#define SCSP_DSP_JIT 1
#else
#define SCSP_DSP_JIT 0
#endif
#endif

#if SCSP_DSP_JIT

#include <stddef.h>

#if defined(__aarch64__)
#include "../../emit/a64emit.h"
#else
// x0-x12 in registers (the ones C keeps saved around the code), the rest in slots.
#define A64X64_MAP { RDI, RSI, RDX, RCX, RAX, R8, R9, RBX, RBP, R12, R13, R14, R15, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 }
#include "../../emit/x64a64.h"
#endif

// Registers: the SCSP, its RAM, then what the steps keep, and temporaries (only x0-x17, which C
// doesn't keep on AArch64, so the code saves none there).
enum {
	SDJ_Y = 0,      // struct Scsp*
	SDJ_RAM = 1,    // y->RAM
	SDJ_SFT = 2,    // SFT_REG
	SDJ_MDEC = 3,   // MDEC_CT
	SDJ_T0 = 4,
	SDJ_T1 = 5,
	SDJ_T2 = 6,
	SDJ_IN = 7,     // INPUTS (as stored: not sign-extended)
	SDJ_SHF = 8,    // the shifter's output, a step's
	SDJ_FRC = 9,    // FRC_REG
	SDJ_RWA = 10,   // RWAddr
	SDJ_YREG = 11,  // Y_REG
	SDJ_ADRS = 12,  // ADRS_REG
	SDJ_RV = 13,    // ReadValue
	SDJ_WV = 14,    // WriteValue
	SDJ_RBL = 15,   // (0x2000 << RBL) - 1
	SDJ_RBP = 16,   // RBP << 12
	SDJ_T3 = 17,    // also the address of a field too far for an offset
};

#define SDJ_OFF(f) ((uint32_t) offsetof(struct Scsp, f))

typedef void (*ScspDspCode)(struct Scsp* y);

// Code room, and how much is used; started over when full (each program then compiled again as it
// next runs: SdjEpoch counts the times).
enum { SDJ_BYTES = 1 << 20 };
static a64ins* SdjBuf;
static size_t SdjUsed;
static bool SdjTried;
static uint32_t SdjEpoch;

// Samples a program runs in the interpreter after it last changed before it's compiled (a program is
// written a word at a time, the DSP running as it is).
enum { SDJ_WAIT = 64 };

// Each SCSP's program as it was last decoded, and its code for each memory access left pending as a
// sample starts (ReadPending 0-2, WritePending 0-1).
struct SdjEntry {
	const struct Scsp* y;
	uint32_t epoch;
	uint16_t wait;
	uint8_t len;
	ScspDspCode code[6];
	uint64_t mprog[0x80];
};
static struct SdjEntry SdjEntries[4];

static struct SdjEntry* sdjEntry(const struct Scsp* y)
{
	for (unsigned i = 0; i < 4; i++) {
		if (SdjEntries[i].y == y) {
			return &SdjEntries[i];
		}
	}
	for (unsigned i = 0; i < 4; i++) {
		if (!SdjEntries[i].y) {
			SdjEntries[i].y = y;
			SdjEntries[i].wait = SDJ_WAIT;
			SdjEntries[i].epoch = SdjEpoch;
			return &SdjEntries[i];
		}
	}
	return NULL;
}

// A load or store of size bytes at base + off (AArch64: through SDJ_T3 when off doesn't fit).
static void sdjMem(struct A64* e, bool store, unsigned size, int rt, int base, uint32_t off)
{
#if defined(__aarch64__)
	if (off % size || off / size >= 4096) {
		a64_mov_w_imm(e, SDJ_T3, off);
		a64_add_x(e, SDJ_T3, base, SDJ_T3);
		base = SDJ_T3;
		off = 0;
	}
#endif
	switch (size) {
	case 1:
		store ? a64_strb_w(e, rt, base, off) : a64_ldrb_w(e, rt, base, off);
		break;
	case 2:
		store ? a64_strh_w(e, rt, base, off) : a64_ldrh_w(e, rt, base, off);
		break;
	default:
		store ? a64_str_w(e, rt, base, off) : a64_ldr_w(e, rt, base, off);
		break;
	}
}

// rd = scspDspfloatToInt(rs) (rs a halfword; T0, T2 and T3 used).
static void sdjFloatToInt(struct A64* e, int rd, int rs)
{
	a64_ubfm_w(e, SDJ_T2, rs, 11, 14);  // exp
	a64_sbfm_w(e, SDJ_T0, rs, 15, 15);
	a64_lsl_w_imm(e, SDJ_T0, SDJ_T0, 30);  // sign_xor
	a64_and_w_imm(e, rd, rs, 0x7FF);
	a64_orr_w_imm(e, SDJ_T3, rd, 0x800);
	a64_cmp_w_imm(e, SDJ_T2, 12);
	a64_csel_w(e, rd, SDJ_T3, rd, A64_LO);
	a64_lsl_w_imm(e, rd, rd, 19);
	a64_eor_w(e, rd, rd, SDJ_T0);
	a64_mov_w_imm(e, SDJ_T0, 11);
	a64_cmp_w_imm(e, SDJ_T2, 11);
	a64_csel_w(e, SDJ_T2, SDJ_T2, SDJ_T0, A64_LO);
	a64_add_w_imm(e, SDJ_T2, SDJ_T2, 8);
	a64_asrv_w(e, rd, rd, SDJ_T2);
	a64_ubfm_w(e, rd, rd, 0, 23);
}

// rd = scspIntToDspfloat(rs) (T0-T3 used).
static void sdjIntToFloat(struct A64* e, int rd, int rs)
{
	a64_lsl_w_imm(e, SDJ_T0, rs, 8);  // invsl8
	a64_asr_w_imm(e, SDJ_T1, SDJ_T0, 31);  // sign_xor
	a64_eor_w(e, SDJ_T2, SDJ_T0, SDJ_T1);
	a64_lsl_w_imm(e, SDJ_T2, SDJ_T2, 1);
	a64_orr_w_imm(e, SDJ_T2, SDJ_T2, 1u << 19);
	a64_clz_w(e, SDJ_T2, SDJ_T2);  // exp
	a64_cmp_w_imm(e, SDJ_T2, 12);
	a64_cset_w(e, SDJ_T1, A64_EQ);
	a64_sub_w(e, SDJ_T1, SDJ_T2, SDJ_T1);  // shift
	a64_mov_w_imm(e, SDJ_T3, 19);
	a64_sub_w(e, SDJ_T1, SDJ_T3, SDJ_T1);
	a64_asrv_w(e, SDJ_T0, SDJ_T0, SDJ_T1);
	a64_mov_w_imm(e, SDJ_T3, 0x87FF);
	a64_and_w(e, SDJ_T0, SDJ_T0, SDJ_T3);
	a64_lsl_w_imm(e, SDJ_T2, SDJ_T2, 11);
	a64_orr_w(e, rd, SDJ_T0, SDJ_T2);
}

// One step, scspDSPStep's parts in its order. *rp and *wp: the read and write pending as it starts
// (ReadPending and WritePending), and as it ends. last: the program's last step (its memory address
// is the state's).
static void sdjStep(struct A64* e, const struct Scsp* y, unsigned step, unsigned* rp, bool* wp, bool last)
{
	const struct ScspDspOp* const o = &y->DspOps[step];
	const uint64_t b = y->DSP.MPROG[step];
	const bool YRL = b >> 19 & 1, SAT = !(b >> 21 & 1), FRCL = b >> 22 & 1, ADRL = b >> 23 & 1;
	const bool EWT = b >> 28 & 1, MRT = b >> 29 & 1, MWT = b >> 30 & 1, TABLE = b >> 31 & 1;
	const bool IWT = b >> 37 & 1, TWT = b >> 55 & 1, ADRGB = b >> 1 & 1;
	const unsigned IRA = o->IRA;

	// INPUTS (unchanged for IRA 0x32-0x3F).
	if (IRA & 0x20) {
		if (IRA & 0x10) {
			if (!(IRA & 0xE)) {
				sdjMem(e, false, 2, SDJ_IN, SDJ_Y, SDJ_OFF(EXTS) + 2 * (IRA & 1));
				a64_lsl_w_imm(e, SDJ_IN, SDJ_IN, 8);
			}
		} else {
			sdjMem(e, false, 4, SDJ_IN, SDJ_Y, SDJ_OFF(DSP.MIXS) + 4 * (IRA & 0xF));
			a64_lsl_w_imm(e, SDJ_IN, SDJ_IN, 4);
		}
	} else {
		sdjMem(e, false, 4, SDJ_IN, SDJ_Y, SDJ_OFF(DSP.MEMS) + 4 * (IRA & 0x1F));
	}

	// Y_SEL's input as 13 bits signed, in T0 (from before YRL and FRCL).
	switch (o->YSEL) {
	case 0:
		a64_sbfm_w(e, SDJ_T0, SDJ_FRC, 0, 12);
		break;
	case 1:
		sdjMem(e, false, 2, SDJ_T0, SDJ_Y, SDJ_OFF(DSP.COEF) + 2 * o->CRA);
		a64_sbfm_w(e, SDJ_T0, SDJ_T0, 0, 12);
		break;
	case 2:
		a64_sbfm_w(e, SDJ_T0, SDJ_YREG, 11, 23);
		break;
	default:
		a64_ubfm_w(e, SDJ_T0, SDJ_YREG, 4, 15);
		break;
	}
	if (YRL) {
		a64_ubfm_w(e, SDJ_YREG, SDJ_IN, 0, 23);
	}

	// The shifter's output (from SFT_REG before this step's), where something takes it.
	if (FRCL || EWT || TWT || MWT || (ADRL && o->FSEL)) {
		a64_sbfm_w(e, SDJ_SHF, SDJ_SFT, 0, 25);
		if (o->SHIFT) {
			a64_lsl_w_imm(e, SDJ_SHF, SDJ_SHF, 1);
		}
		if (SAT) {
			// Clamped to -0x800000 ... 0x7FFFFF (the low 24 bits of -0x800000 are 0x800000).
			a64_mov_w_imm(e, SDJ_T1, 0x7FFFFF);
			a64_cmp_w(e, SDJ_SHF, SDJ_T1);
			a64_csel_w(e, SDJ_SHF, SDJ_T1, SDJ_SHF, A64_GT);
			a64_mov_w_imm(e, SDJ_T1, 0xFF800000);
			a64_cmp_w(e, SDJ_SHF, SDJ_T1);
			a64_csel_w(e, SDJ_SHF, SDJ_T1, SDJ_SHF, A64_LT);
		}
		a64_ubfm_w(e, SDJ_SHF, SDJ_SHF, 0, 23);
	}
	if (FRCL) {
		if (o->FSEL) {
			a64_ubfm_w(e, SDJ_FRC, SDJ_SHF, 0, 11);
		} else {
			a64_lsr_w_imm(e, SDJ_FRC, SDJ_SHF, 11);
		}
	}

	// The product and SGA: SFT_REG.
	const bool zero = !o->ZMASK;
	if (!o->XSEL || (!zero && !o->BSEL)) {
		a64_add_w_imm(e, SDJ_T2, SDJ_MDEC, o->TRA);
		a64_and_w_imm(e, SDJ_T2, SDJ_T2, 0x7F);
		a64_add_x_lsl(e, SDJ_T2, SDJ_Y, SDJ_T2, 2);
		sdjMem(e, false, 4, SDJ_T2, SDJ_T2, SDJ_OFF(DSP.TEMP));
		a64_sbfm_w(e, SDJ_T2, SDJ_T2, 0, 23);
	}
	if (o->XSEL) {
		a64_sbfm_w(e, SDJ_T1, SDJ_IN, 0, 23);
	}
	a64_smull(e, SDJ_T0, SDJ_T0, o->XSEL ? SDJ_T1 : SDJ_T2);
	a64_lsr_x_imm(e, SDJ_T0, SDJ_T0, 12);
	if (zero) {
		a64_ubfm_w(e, SDJ_SFT, SDJ_T0, 0, 25);
	} else {
		const int in = o->BSEL ? SDJ_SFT : SDJ_T2;
		if (o->NEG) {
			a64_sub_w(e, SDJ_SFT, SDJ_T0, in);
		} else {
			a64_add_w(e, SDJ_SFT, SDJ_T0, in);
		}
		a64_ubfm_w(e, SDJ_SFT, SDJ_SFT, 0, 25);
	}

	if (EWT) {
		a64_lsr_w_imm(e, SDJ_T1, SDJ_SHF, 8);
		sdjMem(e, true, 2, SDJ_T1, SDJ_Y, SDJ_OFF(DSP.EFREG) + 2 * o->EWA);
	}
	if (TWT) {
		a64_add_w_imm(e, SDJ_T2, SDJ_MDEC, o->TWA);
		a64_and_w_imm(e, SDJ_T2, SDJ_T2, 0x7F);
		a64_add_x_lsl(e, SDJ_T2, SDJ_Y, SDJ_T2, 2);
		sdjMem(e, true, 4, SDJ_SHF, SDJ_T2, SDJ_OFF(DSP.TEMP));
	}
	if (IWT) {
		sdjMem(e, true, 4, SDJ_RV, SDJ_Y, SDJ_OFF(DSP.MEMS) + 4 * o->IWA);
	}

	// The memory access pending from the steps before (a read first).
	if (*rp) {
		a64_add_x_lsl(e, SDJ_T1, SDJ_RAM, SDJ_RWA, 1);
		a64_ldrh_w(e, SDJ_T1, SDJ_T1, 0);
		if (*rp == 2) {
			a64_lsl_w_imm(e, SDJ_RV, SDJ_T1, 8);
		} else {
			sdjFloatToInt(e, SDJ_RV, SDJ_T1);
		}
		*rp = 0;
	} else if (*wp) {
		a64ins* const skip = a64_tbnz(e, SDJ_RWA, 18);
		a64_add_x_lsl(e, SDJ_T1, SDJ_RAM, SDJ_RWA, 1);
		a64_strh_w(e, SDJ_WV, SDJ_T1, 0);
		a64_patch(skip, e->p);
		*wp = false;
	}

	// The address, where a later step's access or the state takes it.
	const unsigned nr = MRT ? 1u + o->NOFL : *rp;
	const bool nw = MWT || *wp;
	if (nr || nw || last) {
		sdjMem(e, false, 2, SDJ_T1, SDJ_Y, SDJ_OFF(DSP.MADRS) + 2 * o->MASA);
		if (o->NXADDR) {
			a64_add_w_imm(e, SDJ_T1, SDJ_T1, 1);
		}
		if (ADRGB) {
			a64_sbfm_w(e, SDJ_T2, SDJ_ADRS, 0, 11);
			a64_add_w(e, SDJ_T1, SDJ_T1, SDJ_T2);
		}
		if (!TABLE) {
			a64_add_w(e, SDJ_T1, SDJ_T1, SDJ_MDEC);
			a64_and_w(e, SDJ_T1, SDJ_T1, SDJ_RBL);
		} else {
			a64_uxth_w(e, SDJ_T1, SDJ_T1);
		}
		a64_add_w(e, SDJ_T1, SDJ_T1, SDJ_RBP);
		a64_and_w_imm(e, SDJ_RWA, SDJ_T1, 0x7FFFF);
	}
	if (MWT) {
		if (o->NOFL) {
			a64_lsr_w_imm(e, SDJ_WV, SDJ_SHF, 8);
		} else {
			sdjIntToFloat(e, SDJ_WV, SDJ_SHF);
		}
	}
	*rp = nr;
	*wp = nw;

	if (ADRL) {
		if (o->FSEL) {
			a64_lsr_w_imm(e, SDJ_ADRS, SDJ_SHF, 12);
		} else {
			a64_sbfm_w(e, SDJ_ADRS, SDJ_IN, 16, 23);
			a64_and_w_imm(e, SDJ_ADRS, SDJ_ADRS, 0xFFF);
		}
	}
}

#if !defined(__aarch64__)
static const int SdjSaved[6] = { RBX, RBP, R12, R13, R14, R15 };
#endif

// The program's function, for a sample started with ReadPending rp and WritePending wp: the steps
// scspRunDSP runs, in its order.
static void sdjProgram(struct A64* e, const struct Scsp* y, unsigned rp, bool wp)
{
#if !defined(__aarch64__)
	for (unsigned i = 0; i < 6; i++) {
		xPush(X(e), SdjSaved[i]);
	}
#endif
	a64_mov_w_imm(e, SDJ_T3, SDJ_OFF(RAM));
	a64_add_x(e, SDJ_RAM, SDJ_Y, SDJ_T3);
	sdjMem(e, false, 1, SDJ_RBL, SDJ_Y, SDJ_OFF(RBL));
	a64_mov_w_imm(e, SDJ_T0, 0x2000);
	a64_lslv_w(e, SDJ_RBL, SDJ_T0, SDJ_RBL);
	a64_sub_w_imm(e, SDJ_RBL, SDJ_RBL, 1);
	sdjMem(e, false, 1, SDJ_RBP, SDJ_Y, SDJ_OFF(RBP));
	a64_lsl_w_imm(e, SDJ_RBP, SDJ_RBP, 12);
	sdjMem(e, false, 4, SDJ_SFT, SDJ_Y, SDJ_OFF(DSP.SFT_REG));
	sdjMem(e, false, 2, SDJ_MDEC, SDJ_Y, SDJ_OFF(DSP.MDEC_CT));
	sdjMem(e, false, 4, SDJ_IN, SDJ_Y, SDJ_OFF(DSP.INPUTS));
	sdjMem(e, false, 2, SDJ_FRC, SDJ_Y, SDJ_OFF(DSP.FRC_REG));
	sdjMem(e, false, 4, SDJ_RWA, SDJ_Y, SDJ_OFF(DSP.RWAddr));
	sdjMem(e, false, 4, SDJ_YREG, SDJ_Y, SDJ_OFF(DSP.Y_REG));
	sdjMem(e, false, 2, SDJ_ADRS, SDJ_Y, SDJ_OFF(DSP.ADRS_REG));
	sdjMem(e, false, 4, SDJ_RV, SDJ_Y, SDJ_OFF(DSP.ReadValue));
	sdjMem(e, false, 2, SDJ_WV, SDJ_Y, SDJ_OFF(DSP.WriteValue));

	const unsigned len = y->DSP.Len;
	const unsigned steps = len < 128 ? (len < 127 ? len + 2 : len + 1) : 128;
	for (unsigned i = 0; i < steps; i++) {
		const unsigned step = i < len ? i : (i == len ? len : 127);
		sdjStep(e, y, step, &rp, &wp, i == steps - 1);
	}

	sdjMem(e, true, 4, SDJ_IN, SDJ_Y, SDJ_OFF(DSP.INPUTS));
	sdjMem(e, true, 4, SDJ_SFT, SDJ_Y, SDJ_OFF(DSP.SFT_REG));
	sdjMem(e, true, 4, SDJ_YREG, SDJ_Y, SDJ_OFF(DSP.Y_REG));
	sdjMem(e, true, 4, SDJ_RWA, SDJ_Y, SDJ_OFF(DSP.RWAddr));
	sdjMem(e, true, 4, SDJ_RV, SDJ_Y, SDJ_OFF(DSP.ReadValue));
	sdjMem(e, true, 2, SDJ_FRC, SDJ_Y, SDJ_OFF(DSP.FRC_REG));
	sdjMem(e, true, 2, SDJ_ADRS, SDJ_Y, SDJ_OFF(DSP.ADRS_REG));
	sdjMem(e, true, 2, SDJ_WV, SDJ_Y, SDJ_OFF(DSP.WriteValue));
	a64_mov_w_imm(e, SDJ_T0, wp);
	sdjMem(e, true, 1, SDJ_T0, SDJ_Y, SDJ_OFF(DSP.WritePending));
	a64_mov_w_imm(e, SDJ_T0, rp);
	sdjMem(e, true, 1, SDJ_T0, SDJ_Y, SDJ_OFF(DSP.ReadPending));
#if !defined(__aarch64__)
	for (unsigned i = 6; i--;) {
		xPop(X(e), SdjSaved[i]);
	}
#endif
	a64_ret(e);
}

// The program's code (NULL: none, the code room can't be had).
static ScspDspCode sdjCompile(const struct Scsp* y, unsigned rp, bool wp)
{
	if (!SdjTried) {
		SdjTried = true;
		SdjBuf = a64_code_alloc(SDJ_BYTES);
	}
	if (!SdjBuf) {
		return NULL;
	}
	for (unsigned attempt = 0; attempt < 2; attempt++) {
		struct A64 e;
		memset(&e, 0, sizeof(e));
		a64ins* const start = SdjBuf + SdjUsed;
#if !defined(__aarch64__)
		e.start = start;
#endif
		e.p = start;
		e.end = SdjBuf + SDJ_BYTES / sizeof(a64ins);
		codeMemWrite();
		sdjProgram(&e, y, rp, wp);
		codeMemRun();
		if (!e.full) {
#if defined(__aarch64__)
			codeMemFlush((char*) start, (char*) e.p);
#endif
			SdjUsed = (size_t) (e.p - SdjBuf);
			SdjUsed = (SdjUsed + 15 / sizeof(a64ins)) & ~(size_t) (15 / sizeof(a64ins));
			return (ScspDspCode) (void*) start;
		}
		SdjUsed = 0;
		SdjEpoch++;
	}
	return NULL;
}

// After scspRunDSP decodes the program: its code kept if it's the one compiled.
static void sdjProgramDecoded(const struct Scsp* y)
{
	struct SdjEntry* const t = sdjEntry(y);
	if (!t || (t->len == y->DSP.Len && !memcmp(t->mprog, y->DSP.MPROG, sizeof(t->mprog)))) {
		return;
	}
	t->len = y->DSP.Len;
	memcpy(t->mprog, y->DSP.MPROG, sizeof(t->mprog));
	memset(t->code, 0, sizeof(t->code));
	t->wait = SDJ_WAIT;
}

// The code for the sample about to run (NULL: the interpreter's).
static INLINE ScspDspCode sdjCode(const struct Scsp* y)
{
	struct SdjEntry* const t = sdjEntry(y);
	if (UNLIKELY(!t)) {
		return NULL;
	}
	if (UNLIKELY(t->wait)) {
		t->wait--;
		return NULL;
	}
	if (UNLIKELY(t->epoch != SdjEpoch)) {
		memset(t->code, 0, sizeof(t->code));
		t->epoch = SdjEpoch;
	}
	const unsigned rp = y->DSP.ReadPending;
	const bool wp = y->DSP.WritePending;
	if (UNLIKELY(rp > 2)) {
		return NULL;
	}
	ScspDspCode* const c = &t->code[rp * 2 + wp];
	if (UNLIKELY(!*c)) {
		const uint32_t epoch = SdjEpoch;
		const ScspDspCode code = sdjCompile(y, rp, wp);
		if (SdjEpoch != epoch) {
			memset(t->code, 0, sizeof(t->code));
			t->epoch = SdjEpoch;
		}
		*c = code;
	}
	return *c;
}

#endif
