/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */

// The Toshiba TLCS-900/H's instructions, ares's (component/processor/tlcs900h), for the machine that
// includes this after tlcs900.h. Before it, the includer defines:
//   tlcs                                  its struct Tlcs900 (an lvalue)
//   TLCS_STEP(clocks)                     the clock moved on and the other parts caught up
//   TLCS_WIDTH(address)                   1 or 2: the bytes the bus carries at a 24-bit address at once
//   TLCS_SPEED(size, address)             the clocks an access of size bytes (1, 2 or 4) there takes
//   TLCS_READ(size, address)              size bytes from a 24-bit address, little-endian (u32)
//   TLCS_WRITE(size, address, data)       size bytes of data to one
// and may define (0 if not):
//   TLCS_PAUSE()                          true when the machine wants the CPU to stop where it can: a
//                                         block instruction (LDIR, LDDR, CPIR, CPDR) stops after a step,
//                                         and the next tlcsInstruction goes on with it, fetching nothing
//                                         (the machine takes no interrupt before that, as in ares, whose
//                                         loop takes none)
// and gets tlcsPower, tlcsInstruction (one instruction; the machine runs none while tlcs.halt is set),
// tlcsInterrupt (an interrupt or SWI's entry: the machine sets IFF after it), tlcsDma (one transfer of
// micro DMA; true when its count has run out), tlcsSr (the status register as read), tlcsJump (PC set,
// as a branch sets it) and tlcsLoaded, to call after a save state is put back into tlcs.
// The macros expand inside tlcs900.inc's functions, whose parameters and locals have names of their own:
// name the machine's counters otherwise (size, address, data and clocks are taken), or call a function.
// tlcs900.inc's register and flag names (PC, XSP, CF and the rest) are macros until its end, so it goes in
// a source file of its own beside another processor's that names its registers the same way.
//
// ares's C++ ran with its own integer types, masked to their widths; the masks below are where those
// were. Where ares's C++ shifted past a type's width (STCF's bit number on a word), this gives the bits the
// x86 code GCC made of it gave; where a signed divide would stop an x86 host (0x80000000 by -1), this
// works in 64 bits and keeps the low bits.

enum { TLCS_BYTE = 1, TLCS_WORD = 2, TLCS_LONG = 4 };

#define PC tlcs.pc
#define XSP tlcs.x[3]
#define CF tlcs.cf
#define NF tlcs.nf
#define VF tlcs.vf
#define HF tlcs.hf
#define ZF tlcs.zf
#define SF tlcs.sf
#ifndef TLCS_PAUSE
#define TLCS_PAUSE() 0
#endif
#define TLCS_INLINE_ static inline __attribute__((always_inline))

// ---- Operands: ares's Register, ControlRegister, Memory, Immediate, FlagRegister, StatusRegister and
// ProgramCounter, each with its size in bytes. The instructions below take them as ares's templates did;
// every one is inlined where the decoder makes its operands, so each switch on a kind folds away.

enum {
	TLCS_KIND_I_, // an immediate: the constant
	TLCS_KIND_R_, // a register: its id
	TLCS_KIND_C_, // a control register: its id
	TLCS_KIND_M_, // memory: its address (32 bits; the bus gets the low 24)
	TLCS_KIND_F_, // F (0) or F' (1)
	TLCS_KIND_SR_,
	TLCS_KIND_PC_,
};
typedef struct {
	u8 kind, size;
	u32 value;
} TlcsOperand_;
#define TLCS_I_(size, constant) ((TlcsOperand_) { TLCS_KIND_I_, (u8) (size), (u32) (constant) })
#define TLCS_R_(size, id) ((TlcsOperand_) { TLCS_KIND_R_, (u8) (size), (u8) (id) })
#define TLCS_C_(size, id) ((TlcsOperand_) { TLCS_KIND_C_, (u8) (size), (u8) (id) })
#define TLCS_M_(size, address) ((TlcsOperand_) { TLCS_KIND_M_, (u8) (size), (u32) (address) })
#define TLCS_F_ ((TlcsOperand_) { TLCS_KIND_F_, 1, 0 })
#define TLCS_FP_ ((TlcsOperand_) { TLCS_KIND_F_, 1, 1 })
#define TLCS_SR_ ((TlcsOperand_) { TLCS_KIND_SR_, 2, 0 })
#define TLCS_PC_ ((TlcsOperand_) { TLCS_KIND_PC_, 4, 0 })

// The current bank's registers, and the index ones, by id.
enum {
	TLCS_A = 0xe0, TLCS_W = 0xe1, TLCS_C = 0xe4, TLCS_B = 0xe5, TLCS_E = 0xe8, TLCS_D = 0xe9,
	TLCS_L = 0xec, TLCS_H = 0xed,
	TLCS_WA = 0xe0, TLCS_BC = 0xe4, TLCS_DE = 0xe8, TLCS_HL = 0xec,
	TLCS_XWA = 0xe0, TLCS_XBC = 0xe4, TLCS_XDE = 0xe8, TLCS_XHL = 0xec,
	TLCS_XIX = 0xf0, TLCS_XIY = 0xf4, TLCS_XIZ = 0xf8, TLCS_XSP = 0xfc,
	TLCS_INTNEST = 0x3c,
};

static inline u32 tlcsMask_(unsigned size) {
	return size == 1 ? 0xffu : size == 2 ? 0xffffu : 0xffffffffu;
}

static inline u32 tlcsSign_(unsigned size) {
	return size == 1 ? 0x80u : size == 2 ? 0x8000u : 0x80000000u;
}

// A value of size bytes, sign-extended to 32 bits.
static inline u32 tlcsSigned_(unsigned size, u32 value) {
	return size == 1 ? (u32) (i32) (i8) value : size == 2 ? (u32) (i32) (i16) value : value;
}

// registers.cpp: a register's id is 0x00-0x3f for the four banks' registers, 0xd0-0xdf for the
// previous bank's, 0xe0-0xef for the current bank's and 0xf0-0xff for XIX XIY XIZ XSP: a byte's id is
// its own, a word's or a long's that of its lowest byte, its low bit (or two) ignored. Any other id is
// no register: reading one gives 0 and writing one does nothing.
static inline u8* tlcsRegister_(unsigned id) {
	if (id < 0x40) {
		return (u8*) tlcs.bank[id >> 4] + (id & 15);
	}
	if (id >= 0xf0) {
		return (u8*) tlcs.x + (id & 15);
	}
	if (id >= 0xe0) {
		return (u8*) tlcs.bank[tlcs.rfp & 3] + (id & 15);
	}
	if (id >= 0xd0) {
		return (u8*) tlcs.bank[(tlcs.rfp - 1u) & 3] + (id & 15);
	}
	return NULL;
}

TLCS_INLINE_ u32 tlcsLoadR_(unsigned size, unsigned id) {
	u8 const* const r = tlcsRegister_(size == 1 ? id : size == 2 ? id & ~1u : id & ~3u);
	if (!r) {
		return 0;
	}
	if (size == 1) {
		return *r;
	}
	if (size == 2) {
		return (u32) r[0] | (u32) r[1] << 8;
	}
	return *(u32 const*) r;
}

TLCS_INLINE_ void tlcsStoreR_(unsigned size, unsigned id, u32 data) {
	u8* const r = tlcsRegister_(size == 1 ? id : size == 2 ? id & ~1u : id & ~3u);
	if (!r) {
		return;
	}
	if (size == 1) {
		r[0] = (u8) data;
	} else if (size == 2) {
		r[0] = (u8) data;
		r[1] = (u8) (data >> 8);
	} else {
		*(u32*) r = data;
	}
}

// Not ares's (arqPCKT's docs/OPEN.md, entries 41-43, 45-48, 50 and 51): where Toshiba's manual is plain
// and ares differs, the core follows Toshiba, as the V30MZ follows NEC (the maintainer confirmed it on 2026-12-16);
// each place is marked "Not ares's". TLCS_ARES gives ares's instead, for checks against it.
#ifdef TLCS_ARES
#define TLCS_NOT_ARES_(toshiba, ares) (ares)
#else
#define TLCS_NOT_ARES_(toshiba, ares) (toshiba)
#endif

// control-registers.cpp: 0x00-0x2f the micro DMA registers (DMAS0-3, DMAD0-3, DMAM0-3), 0x3c INTNEST.
// A long's id is taken with only its low bit ignored, so 0x02, 0x03 and the like are no register for a
// long. Not ares's: a byte at 0x2e is DMAM3's mode, as 0x22, 0x26 and 0x2a are the others' (Toshiba's
// map); ares took it as DMAM3's top byte, as 0x2f.
static inline u8* tlcsControl_(unsigned size, unsigned id) {
	if (size == 1) {
		if (id < 0x30) {
			return (u8*) tlcs.dma + (id == 0x2e ? TLCS_NOT_ARES_(0x2eu, 0x2fu) : id);
		}
		return id == 0x3c || id == 0x3d ? (u8*) &tlcs.intnest + (id & 1) : NULL;
	}
	id &= ~1u;
	if (size == 4 && id & 2) {
		return NULL;
	}
	if (id < 0x30) {
		return (u8*) tlcs.dma + id;
	}
	return id == 0x3c ? (u8*) &tlcs.intnest : NULL;
}

TLCS_INLINE_ u32 tlcsLoadC_(unsigned size, unsigned id) {
	u8 const* const r = tlcsControl_(size, id);
	if (!r) {
		return 0;
	}
	u32 data = 0;
	for (unsigned n = 0; n < size; ++n) {
		data |= (u32) r[n] << 8 * n;
	}
	return data;
}

TLCS_INLINE_ void tlcsStoreC_(unsigned size, unsigned id, u32 data) {
	// INTNEST is 16 bits: a long written to it keeps the low 16.
	if (size == 4 && (id & ~3u) == TLCS_INTNEST) {
		data &= 0xffff;
	}
	u8* const r = tlcsControl_(size, id);
	if (!r) {
		return;
	}
	for (unsigned n = 0; n < size; ++n) {
		r[n] = (u8) (data >> 8 * n);
	}
}

// F and F': bit 3 (the TLCS-90's X) and bit 5 (its IFF) read 0.
static inline u8 tlcsF_(void) {
	return (u8) (CF | NF << 1 | VF << 2 | HF << 4 | ZF << 6 | SF << 7);
}

static inline u8 tlcsFp_(void) {
	return (u8) (tlcs.ca | tlcs.na << 1 | tlcs.va << 2 | tlcs.ha << 4 | tlcs.za << 6 | tlcs.sa << 7);
}

static inline void tlcsSetF_(u32 data) {
	CF = data & 1;
	NF = data >> 1 & 1;
	VF = data >> 2 & 1;
	HF = data >> 4 & 1;
	ZF = data >> 6 & 1;
	SF = data >> 7 & 1;
}

static inline void tlcsSetFp_(u32 data) {
	tlcs.ca = data & 1;
	tlcs.na = data >> 1 & 1;
	tlcs.va = data >> 2 & 1;
	tlcs.ha = data >> 4 & 1;
	tlcs.za = data >> 6 & 1;
	tlcs.sa = data >> 7 & 1;
}

// The status register: bit 10 (the TLCS-900's RFP2) reads 0, bits 11 (MAX) and 15 (SYSM) read 1.
static inline u16 tlcsSr(void) {
	return (u16) (tlcsF_() | (tlcs.rfp & 3) << 8 | 1 << 11 | (tlcs.iff & 7) << 12 | 1 << 15);
}

static inline void tlcsSetSr_(u32 data) {
	tlcsSetF_(data & 0xff);
	tlcs.rfp = data >> 8 & 3;
	tlcs.iff = data >> 12 & 7;
}

// ---- prefetch.cpp: the prefetch queue holds up to 4 bytes and is filled while an instruction counts
// its clocks (tlcsPrefetch_), as many bus accesses as those pay for, to 3 bytes or more; a branch
// empties it (tlcsInvalidate_), the clocks not yet spent then passing. A memory operand's access first
// lets those clocks pass too (tlcsLoadM_, tlcsStoreM_). A byte fetched from an empty queue costs only
// what the bus takes for it (TLCS_READ's own clocks), none of the instruction's.

static inline void tlcsInvalidate_(void) {
	if (tlcs.pic) {
		TLCS_STEP(tlcs.pic);
		tlcs.pic = 0;
	}
	tlcs.piqHead = 0;
	tlcs.piqSize = 0;
}

static inline void tlcsJump(u32 address) {
	PC = address;
	tlcsInvalidate_();
}

static inline void tlcsQueue_(u8 data) {
	if (tlcs.piqSize < 4) {
		tlcs.piq[(tlcs.piqHead + tlcs.piqSize) & 3] = data;
		++tlcs.piqSize;
	}
}

// One bus access's worth of bytes into the queue: a byte at an odd address or on a byte-wide bus,
// else a word.
static inline void tlcsQueueAt_(u32 address, u32 size) {
	if (size == TLCS_BYTE || address & 1) {
		tlcsQueue_((u8) TLCS_READ(TLCS_BYTE, address));
	} else {
		u32 const word = TLCS_READ(TLCS_WORD, address);
		tlcsQueue_((u8) word);
		tlcsQueue_((u8) (word >> 8));
	}
}

static void tlcsPrefetch_(u32 clocks) {
	tlcs.pic = (u8) (tlcs.pic + clocks);
	while (tlcs.pic) {
		if (tlcs.piqSize >= 3) {
			break;
		}
		u32 const address = (PC + tlcs.piqSize) & 0xffffff;
		u32 const size = TLCS_WIDTH(address);
		u32 const wait = TLCS_SPEED(size, address);
		if (wait > tlcs.pic) {
			break;
		}
		tlcs.pic = (u8) (tlcs.pic - wait);
		tlcsQueueAt_(address, size);
	}
}

static inline u8 tlcsFetch_(void) {
	if (tlcs.pic) {
		tlcsPrefetch_(0); // (with no clocks to spend it fetches nothing)
	}
	if (!tlcs.piqSize) {
		u32 const address = PC & 0xffffff;
		tlcsQueueAt_(address, TLCS_WIDTH(address));
	}
	++PC;
	u8 const data = tlcs.piq[tlcs.piqHead];
	tlcs.piqHead = (tlcs.piqHead + 1) & 3;
	--tlcs.piqSize;
	return data;
}

static inline u32 tlcsFetch16_(void) {
	u32 const d0 = tlcsFetch_();
	u32 const d1 = tlcsFetch_();
	return d0 | d1 << 8;
}

static inline u32 tlcsFetch24_(void) {
	u32 const d0 = tlcsFetch_();
	u32 const d1 = tlcsFetch_();
	u32 const d2 = tlcsFetch_();
	return d0 | d1 << 8 | d2 << 16;
}

static inline u32 tlcsFetch32_(void) {
	u32 const d0 = tlcsFetch_();
	u32 const d1 = tlcsFetch_();
	u32 const d2 = tlcsFetch_();
	u32 const d3 = tlcsFetch_();
	return d0 | d1 << 8 | d2 << 16 | d3 << 24;
}

// An immediate of size bytes.
static inline u32 tlcsFetchSized_(unsigned size) {
	return size == 1 ? tlcsFetch_() : size == 2 ? tlcsFetch16_() : tlcsFetch32_();
}

// ---- memory.cpp

TLCS_INLINE_ u32 tlcsLoadM_(unsigned size, u32 address) {
	if (tlcs.pic) {
		TLCS_STEP(tlcs.pic);
		tlcs.pic = 0;
	}
	return TLCS_READ(size, address & 0xffffff) & tlcsMask_(size);
}

TLCS_INLINE_ void tlcsStoreM_(unsigned size, u32 address, u32 data) {
	if (tlcs.pic) {
		TLCS_STEP(tlcs.pic);
		tlcs.pic = 0;
	}
	TLCS_WRITE(size, address & 0xffffff, data & tlcsMask_(size));
}

TLCS_INLINE_ u32 tlcsLoad_(TlcsOperand_ o) {
	switch (o.kind) {
	case TLCS_KIND_R_:
		return tlcsLoadR_(o.size, o.value);
	case TLCS_KIND_C_:
		return tlcsLoadC_(o.size, o.value);
	case TLCS_KIND_M_:
		return tlcsLoadM_(o.size, o.value);
	case TLCS_KIND_F_:
		return o.value ? tlcsFp_() : tlcsF_();
	case TLCS_KIND_SR_:
		return tlcsSr();
	case TLCS_KIND_PC_:
		return PC;
	default:
		return o.value & tlcsMask_(o.size);
	}
}

TLCS_INLINE_ void tlcsStore_(TlcsOperand_ o, u32 data) {
	switch (o.kind) {
	case TLCS_KIND_R_:
		tlcsStoreR_(o.size, o.value, data);
		break;
	case TLCS_KIND_C_:
		tlcsStoreC_(o.size, o.value, data);
		break;
	case TLCS_KIND_M_:
		tlcsStoreM_(o.size, o.value, data);
		break;
	case TLCS_KIND_F_:
		if (o.value) {
			tlcsSetFp_(data);
		} else {
			tlcsSetF_(data);
		}
		break;
	case TLCS_KIND_SR_:
		tlcsSetSr_(data);
		break;
	case TLCS_KIND_PC_:
		tlcsJump(data);
		break;
	default:
		break;
	}
}

// The stack: pushes and pops reach the bus directly, without letting the counted clocks pass first. A
// push moves XSP before it reads its operand (so PUSH SP pushes the new SP); a pop writes its operand
// before it moves XSP (so POP XSP leaves the value popped, plus 4).
TLCS_INLINE_ void tlcsPush_(TlcsOperand_ data) {
	XSP -= data.size;
	u32 const value = tlcsLoad_(data);
	TLCS_WRITE(data.size, XSP & 0xffffff, value);
}

TLCS_INLINE_ void tlcsPop_(TlcsOperand_ data) {
	u32 const value = TLCS_READ(data.size, XSP & 0xffffff) & tlcsMask_(data.size);
	tlcsStore_(data, value);
	XSP += data.size;
}

// ---- conditions.cpp

static inline bool tlcsCondition_(unsigned code) {
	switch (code & 15) {
	case 0: return false;                 // F
	case 1: return (SF ^ VF) == 1;        // LT
	case 2: return (ZF | (SF ^ VF)) == 1; // LE
	case 3: return (CF | ZF) == 1;        // ULE
	case 4: return VF == 1;               // OV
	case 5: return SF == 1;               // MI
	case 6: return ZF == 1;               // EQ
	case 7: return CF == 1;               // ULT
	case 8: return true;                  // T
	case 9: return (SF ^ VF) == 0;        // GE
	case 10: return (ZF | (SF ^ VF)) == 0; // GT
	case 11: return (CF | ZF) == 0;       // UGT
	case 12: return VF == 0;              // NOV
	case 13: return SF == 0;              // PL
	case 14: return ZF == 0;              // NE
	default: return CF == 0;              // UGE
	}
}

// ---- algorithms.cpp: what ares leaves undefined (a long's parity, a long add's half carry) is 0.

static inline u8 tlcsParity_(unsigned size, u32 data) {
	if (size == 4) {
		return 0;
	}
	if (size == 2) {
		data ^= data >> 8;
	}
	data ^= data >> 4;
	data ^= data >> 2;
	data ^= data >> 1;
	return !(data & 1);
}

TLCS_INLINE_ u32 tlcsAlgorithmAdd_(unsigned size, u32 target, u32 source, u32 carry) {
	u32 const mask = tlcsMask_(size), sign = tlcsSign_(size);
	u32 const result = (target + source + carry) & mask;
	u32 const carries = target ^ source ^ result;
	u32 const overflow = (target ^ result) & (source ^ result);
	CF = ((carries ^ overflow) & sign) != 0;
	NF = 0;
	VF = (overflow & sign) != 0;
	HF = size == 4 ? 0 : carries >> 4 & 1;
	ZF = result == 0;
	SF = (result & sign) != 0;
	return result;
}

TLCS_INLINE_ u32 tlcsAlgorithmAnd_(unsigned size, u32 target, u32 source) {
	u32 const result = target & source;
	CF = 0;
	NF = 0;
	VF = tlcsParity_(size, result);
	HF = 1;
	ZF = result == 0;
	SF = (result & tlcsSign_(size)) != 0;
	return result;
}

TLCS_INLINE_ u32 tlcsAlgorithmDecrement_(unsigned size, u32 target, u32 source) {
	u32 const sign = tlcsSign_(size);
	u32 const result = (target - source) & tlcsMask_(size);
	NF = 1;
	VF = ((target ^ source) & (target ^ result) & sign) != 0;
	HF = (target ^ source ^ result) >> 4 & 1;
	ZF = result == 0;
	SF = (result & sign) != 0;
	return result;
}

TLCS_INLINE_ u32 tlcsAlgorithmIncrement_(unsigned size, u32 target, u32 source) {
	u32 const sign = tlcsSign_(size);
	u32 const result = (target + source) & tlcsMask_(size);
	NF = 0;
	VF = ((target ^ result) & (source ^ result) & sign) != 0;
	HF = (target ^ source ^ result) >> 4 & 1;
	ZF = result == 0;
	SF = (result & sign) != 0;
	return result;
}

TLCS_INLINE_ u32 tlcsAlgorithmOr_(unsigned size, u32 target, u32 source) {
	u32 const result = target | source;
	CF = 0;
	NF = 0;
	VF = tlcsParity_(size, result);
	HF = 0;
	ZF = result == 0;
	SF = (result & tlcsSign_(size)) != 0;
	return result;
}

// algorithmRotated and algorithmShifted, which are the same.
TLCS_INLINE_ u32 tlcsAlgorithmShifted_(unsigned size, u32 result) {
	NF = 0;
	VF = tlcsParity_(size, result);
	HF = 0;
	ZF = result == 0;
	SF = (result & tlcsSign_(size)) != 0;
	return result;
}

TLCS_INLINE_ u32 tlcsAlgorithmSubtract_(unsigned size, u32 target, u32 source, u32 carry) {
	u32 const sign = tlcsSign_(size);
	u32 const result = (target - source - carry) & tlcsMask_(size);
	u32 const carries = target ^ source ^ result;
	u32 const overflow = (target ^ result) & (source ^ target);
	CF = ((carries ^ overflow) & sign) != 0;
	NF = 1;
	VF = (overflow & sign) != 0;
	HF = size == 4 ? 0 : carries >> 4 & 1;
	ZF = result == 0;
	SF = (result & sign) != 0;
	return result;
}

TLCS_INLINE_ u32 tlcsAlgorithmXor_(unsigned size, u32 target, u32 source) {
	u32 const result = target ^ source;
	CF = 0;
	NF = 0;
	VF = tlcsParity_(size, result);
	HF = 0;
	ZF = result == 0;
	SF = (result & tlcsSign_(size)) != 0;
	return result;
}

// ---- tlcs900h.cpp: an interrupt's entry (a software one's too): PC and SR pushed, PC from the vector
// table at 0xffff00, INTNEST counted up. The machine that takes a hardware interrupt sets IFF after.

static __attribute__((unused)) void tlcsInterrupt(u8 vector) {
	tlcsPrefetch_(34);
	tlcsPush_(TLCS_PC_);
	tlcsPush_(TLCS_SR_);
	tlcsStore_(TLCS_PC_, tlcsLoadM_(4, 0xffff00u | vector));
	tlcsStore_(TLCS_C_(2, TLCS_INTNEST), tlcsLoad_(TLCS_C_(2, TLCS_INTNEST)) + 1);
}

// Power on: the registers 0 (ares's choice), XSP 0x100, IFF 7.
static __attribute__((unused)) void tlcsPower(void) {
	tlcs = (struct Tlcs900) { 0 };
	XSP = 0x100;
	tlcs.iff = 7;
}

// After a save state is put back: every field that indexes or counts brought into range, and the
// one-bit ones made 0 or 1. A state the core saved is left as it was.
static __attribute__((cold, unused)) void tlcsLoaded(void) {
	u8* const flags[] = { &tlcs.cf, &tlcs.nf, &tlcs.vf, &tlcs.hf, &tlcs.zf, &tlcs.sf, &tlcs.ca, &tlcs.na,
		&tlcs.va, &tlcs.ha, &tlcs.za, &tlcs.sa, &tlcs.halt };
	for (size_t n = 0; n < sizeof(flags) / sizeof(flags[0]); ++n) {
		*flags[n] = *flags[n] != 0;
	}
	tlcs.rfp &= 3;
	tlcs.iff &= 7;
	tlcs.intnest &= 0xffff;
	tlcs.mar &= 0xffffff;
	tlcs.piqHead &= 3;
	if (tlcs.piqSize > 4) {
		tlcs.piqSize = 4;
	}
	// A stopped block instruction only as the core leaves one: else none
	unsigned const kind = tlcs.repeat & 15, size = tlcs.repeat >> 4;
	bool const load = kind == 1 || kind == 2;
	bool const valid = kind >= 1 && kind <= 4 && (size == 1 || size == 2) && tlcs.repeatSource >= 0xe0 &&
		(tlcs.repeatSource & 3) == 0 && (load ? tlcs.repeatTarget >= 0xe0 && (tlcs.repeatTarget & 3) == 0 :
		tlcs.repeatTarget == 0);
	if (!valid) {
		tlcs.repeat = tlcs.repeatTarget = tlcs.repeatSource = 0;
	}
}

// SWI 2: what an undefined instruction does.
static void tlcsUndefined_(void) {
	tlcsInterrupt(2 << 2);
}

// ---- instructions.cpp. A target's size is the operation's. Where an instruction reads two operands,
// at most one of them is memory, so the order of the reads changes nothing.

TLCS_INLINE_ void tlcsAdd_(TlcsOperand_ target, TlcsOperand_ source, bool carry) {
	u32 const t = tlcsLoad_(target);
	u32 const s = tlcsLoad_(source);
	tlcsStore_(target, tlcsAlgorithmAdd_(target.size, t, s, carry ? CF : 0));
}

TLCS_INLINE_ void tlcsAnd_(TlcsOperand_ target, TlcsOperand_ source) {
	u32 const t = tlcsLoad_(target);
	u32 const s = tlcsLoad_(source);
	tlcsStore_(target, tlcsAlgorithmAnd_(target.size, t, s));
}

// The bit ANDCF, ORCF, XORCF and LDCF read: none (and CF unchanged) for a byte's bit given by A with
// A's bit 3 set.
TLCS_INLINE_ bool tlcsCarryBit_(TlcsOperand_ source, TlcsOperand_ offset, u8* bit) {
	if (source.size == 1 && offset.kind == TLCS_KIND_R_ && tlcsLoad_(offset) & 8) {
		return false;
	}
	u32 const value = tlcsLoad_(source);
	*bit = value >> (tlcsLoad_(offset) & (8u * source.size - 1)) & 1;
	return true;
}

TLCS_INLINE_ void tlcsAndCarry_(TlcsOperand_ source, TlcsOperand_ offset) {
	u8 bit;
	if (tlcsCarryBit_(source, offset, &bit)) {
		CF &= bit;
	}
}

TLCS_INLINE_ void tlcsOrCarry_(TlcsOperand_ source, TlcsOperand_ offset) {
	u8 bit;
	if (tlcsCarryBit_(source, offset, &bit)) {
		CF |= bit;
	}
}

TLCS_INLINE_ void tlcsXorCarry_(TlcsOperand_ source, TlcsOperand_ offset) {
	u8 bit;
	if (tlcsCarryBit_(source, offset, &bit)) {
		CF ^= bit;
	}
}

TLCS_INLINE_ void tlcsLoadCarry_(TlcsOperand_ source, TlcsOperand_ offset) {
	u8 bit;
	if (tlcsCarryBit_(source, offset, &bit)) {
		CF = bit;
	}
}

// BIT: the bit number isn't masked (a byte's bits 8-15 read 0); V and S, undefined, are made 0.
TLCS_INLINE_ void tlcsBit_(TlcsOperand_ source, TlcsOperand_ offset) {
	NF = 0;
	VF = 0;
	HF = 1;
	u32 const value = tlcsLoad_(source);
	u32 const index = tlcsLoad_(offset);
	ZF = index < 8u * source.size ? !(value >> index & 1) : 1;
	SF = 0;
}

TLCS_INLINE_ void tlcsBitSearch1Backward_(TlcsOperand_ source) {
	u32 const value = tlcsLoad_(source);
	for (int index = 15; index >= 0; --index) {
		if (value >> index & 1) {
			VF = 0;
			tlcsStoreR_(1, TLCS_A, (u32) index);
			return;
		}
	}
	VF = 1;
}

TLCS_INLINE_ void tlcsBitSearch1Forward_(TlcsOperand_ source) {
	u32 const value = tlcsLoad_(source);
	for (unsigned index = 0; index < 16; ++index) {
		if (value >> index & 1) {
			VF = 0;
			tlcsStoreR_(1, TLCS_A, index);
			return;
		}
	}
	VF = 1;
}

TLCS_INLINE_ void tlcsCall_(TlcsOperand_ source) {
	u32 const address = tlcsLoad_(source);
	tlcsPush_(TLCS_PC_);
	tlcsStore_(TLCS_PC_, address);
}

// displacement: sign-extended.
TLCS_INLINE_ void tlcsCallRelative_(u32 displacement) {
	tlcsPush_(TLCS_PC_);
	tlcsStore_(TLCS_PC_, PC + displacement);
}

TLCS_INLINE_ void tlcsChange_(TlcsOperand_ target, TlcsOperand_ offset) {
	u32 const result = tlcsLoad_(target);
	tlcsStore_(target, result ^ 1u << (tlcsLoad_(offset) & (8u * target.size - 1)));
}

// CPI and CPD: A (or WA) compared with memory at a long register, which moves on by adjust; BC counts
// down. CF is kept; V is BC not 0.
TLCS_INLINE_ void tlcsCompareString_(unsigned size, int adjust, unsigned source) {
	u8 const cf = CF;
	u32 const t = tlcsLoadR_(size, TLCS_A);
	u32 const s = tlcsLoadM_(size, tlcsLoadR_(4, source));
	tlcsAlgorithmSubtract_(size, t, s, 0);
	tlcsStoreR_(4, source, tlcsLoadR_(4, source) + (u32) adjust);
	tlcsStoreR_(2, TLCS_BC, tlcsLoadR_(2, TLCS_BC) - 1);
	CF = cf;
	VF = tlcsLoadR_(2, TLCS_BC) != 0;
}

// A block instruction stopped between steps for the machine (TLCS_PAUSE), to go on at the next
// tlcsInstruction
TLCS_INLINE_ void tlcsPauseRepeat_(unsigned kind, unsigned size, unsigned target, unsigned source) {
	tlcs.repeat = (u8) (kind | size << 4);
	tlcs.repeatTarget = (u8) target;
	tlcs.repeatSource = (u8) source;
}

TLCS_INLINE_ void tlcsCompareRepeat_(unsigned size, int adjust, unsigned source) {
	do {
		tlcsPrefetch_(14);
		tlcsCompareString_(size, adjust, source);
		if (tlcsLoadR_(2, TLCS_BC) && !ZF && TLCS_PAUSE()) {
			tlcsPauseRepeat_(adjust < 0 ? 4 : 3, size, 0, source);
			return;
		}
	} while (tlcsLoadR_(2, TLCS_BC) && !ZF);
}

TLCS_INLINE_ void tlcsCompare_(TlcsOperand_ target, TlcsOperand_ source) {
	u32 const t = tlcsLoad_(target);
	u32 const s = tlcsLoad_(source);
	tlcsAlgorithmSubtract_(target.size, t, s, 0);
}

TLCS_INLINE_ void tlcsComplement_(TlcsOperand_ target) {
	tlcsStore_(target, ~tlcsLoad_(target));
	NF = 1;
	HF = 1;
}

TLCS_INLINE_ void tlcsDecimalAdjust_(TlcsOperand_ modify) {
	u32 const input = tlcsLoad_(modify);
	u32 value = input;
	if (CF || value > 0x99) {
		value = (value + (NF ? 0u - 0x60 : 0x60u)) & 0xff;
	}
	if (HF || (value & 15) > 0x09) {
		value = (value + (NF ? 0u - 0x06 : 0x06u)) & 0xff;
	}
	if (NF == 0) {
		CF |= value < input;
	}
	if (NF == 1) {
		CF |= value > input;
	}
	VF = tlcsParity_(1, value);
	HF = (value ^ input) >> 4 & 1;
	ZF = value == 0;
	SF = value >> 7 & 1;
	tlcsStore_(modify, value);
}

// INC and DEC #3: 0 is 8. A word or long register's leave the flags as they were.
TLCS_INLINE_ void tlcsDecrement_(TlcsOperand_ target, TlcsOperand_ source) {
	u32 immediate = tlcsLoad_(source);
	if (!immediate) {
		immediate = 8;
	}
	if (target.kind == TLCS_KIND_R_ && target.size != 1) {
		tlcsStore_(target, tlcsLoad_(target) - immediate);
	} else {
		tlcsStore_(target, tlcsAlgorithmDecrement_(target.size, tlcsLoad_(target), immediate));
	}
}

TLCS_INLINE_ void tlcsIncrement_(TlcsOperand_ target, TlcsOperand_ source) {
	u32 immediate = tlcsLoad_(source);
	if (!immediate) {
		immediate = 8;
	}
	if (target.kind == TLCS_KIND_R_ && target.size != 1) {
		tlcsStore_(target, tlcsLoad_(target) + immediate);
	} else {
		tlcsStore_(target, tlcsAlgorithmIncrement_(target.size, tlcsLoad_(target), immediate));
	}
}

// offset: sign-extended.
TLCS_INLINE_ void tlcsDecrementJumpNotZero_(TlcsOperand_ target, u32 offset) {
	u32 const result = (tlcsLoad_(target) - 1) & tlcsMask_(target.size);
	tlcsStore_(target, result);
	if (!result) {
		return;
	}
	tlcsPrefetch_(2);
	tlcsStore_(TLCS_PC_, PC + offset);
	tlcsPrefetch_(2);
}

// The register twice a byte or word register's width that holds it (MUL, DIV and the like).
static inline TlcsOperand_ tlcsExpand_(TlcsOperand_ target) {
	return TLCS_R_(2 * target.size, target.size == 1 ? target.value & ~1u : target.value & ~3u);
}

// DIV and DIVS: the quotient in the target, the remainder above it. By 0, the quotient is the
// complement of the dividend's upper half and the remainder its lower half. Not ares's: V is set by 0
// or by a quotient too wide for the half, as Toshiba has it; ares set it by 0 and, from the remainder
// in twice the width, by a negative remainder (DIVS), and cut a quotient that didn't fit with V 0.
TLCS_INLINE_ void tlcsDivide_(TlcsOperand_ target, TlcsOperand_ source) {
	unsigned const bits = 8u * target.size;
	u32 const mask = tlcsMask_(target.size);
	TlcsOperand_ const wide = tlcsExpand_(target);
	u32 const dividend = tlcsLoad_(wide);
	u32 const divisor = tlcsLoad_(source);
	u32 quotient, remainder;
	if (divisor) {
		quotient = dividend / divisor;
		remainder = dividend % divisor;
	} else {
		quotient = ~(dividend >> bits) & mask;
		remainder = dividend & mask;
	}
	tlcsStore_(wide, (remainder & mask) << bits | (quotient & mask));
	VF = !divisor || TLCS_NOT_ARES_(quotient > mask, remainder >> bits);
}

TLCS_INLINE_ void tlcsDivideSigned_(TlcsOperand_ target, TlcsOperand_ source) {
	unsigned const bits = 8u * target.size;
	u32 const mask = tlcsMask_(target.size), wideMask = tlcsMask_(2 * target.size);
	TlcsOperand_ const wide = tlcsExpand_(target);
	i64 const dividend = (i32) tlcsSigned_(2 * target.size, tlcsLoad_(wide));
	i64 const divisor = (i32) tlcsSigned_(target.size, tlcsLoad_(source));
	u32 quotient, remainder;
	if (divisor) {
		quotient = (u32) (dividend / divisor) & wideMask;
		remainder = (u32) (dividend % divisor) & wideMask;
	} else {
		quotient = (u32) ~(dividend >> bits) & mask;
		remainder = (u32) dividend & mask;
	}
	tlcsStore_(wide, (remainder & mask) << bits | (quotient & mask));
	// a signed quotient fits when its bits from the half's sign up are all the sign
	VF = !divisor || TLCS_NOT_ARES_(((quotient ^ (quotient & 1u << (bits - 1) ? wideMask : 0)) & wideMask & ~(mask >> 1)) != 0,
		remainder >> bits);
}

TLCS_INLINE_ void tlcsExchange_(TlcsOperand_ target, TlcsOperand_ source) {
	u32 const data = tlcsLoad_(target);
	tlcsStore_(target, tlcsLoad_(source));
	tlcsStore_(source, data);
}

// EXTS and EXTZ: the register's lower half (by its id, as given) extended over it.
TLCS_INLINE_ void tlcsExtendSign_(TlcsOperand_ target) {
	unsigned const half = target.size / 2;
	tlcsStore_(target, tlcsSigned_(half, tlcsLoadR_(half, target.value)));
}

TLCS_INLINE_ void tlcsExtendZero_(TlcsOperand_ target) {
	tlcsStore_(target, tlcsLoadR_(target.size / 2, target.value));
}

TLCS_INLINE_ void tlcsLink_(TlcsOperand_ target, u32 offset) {
	tlcsPush_(target);
	tlcsStore_(target, XSP);
	XSP += offset;
}

TLCS_INLINE_ void tlcsLd_(TlcsOperand_ target, TlcsOperand_ source) {
	tlcsStore_(target, tlcsLoad_(source));
}

// LDI and LDD: memory at one long register to memory at another, both moving on by adjust; BC counts
// down.
TLCS_INLINE_ void tlcsLoadString_(unsigned size, int adjust, unsigned target, unsigned source) {
	u32 const data = tlcsLoadM_(size, tlcsLoadR_(4, source));
	tlcsStoreM_(size, tlcsLoadR_(4, target), data);
	tlcsStoreR_(4, source, tlcsLoadR_(4, source) + (u32) adjust);
	tlcsStoreR_(4, target, tlcsLoadR_(4, target) + (u32) adjust);
	tlcsStoreR_(2, TLCS_BC, tlcsLoadR_(2, TLCS_BC) - 1);
	NF = 0;
	VF = tlcsLoadR_(2, TLCS_BC) != 0;
	HF = 0;
}

// LDIR and LDDR: as many as BC says, 65536 for 0. Toshiba's manual has an extra read when BC is 0,
// which ares leaves out, not knowing which address it reads or when.
TLCS_INLINE_ void tlcsLoadRepeat_(unsigned size, int adjust, unsigned target, unsigned source) {
	do {
		tlcsPrefetch_(14);
		tlcsLoadString_(size, adjust, target, source);
		if (tlcsLoadR_(2, TLCS_BC) && TLCS_PAUSE()) {
			tlcsPauseRepeat_(adjust < 0 ? 2 : 1, size, target, source);
			return;
		}
	} while (tlcsLoadR_(2, TLCS_BC));
}

TLCS_INLINE_ void tlcsMirror_(TlcsOperand_ modify) {
	u32 const data = tlcsLoad_(modify);
	u32 result = 0;
	for (unsigned n = 0; n < 16; ++n) {
		result |= (data >> n & 1) << (15 - n);
	}
	tlcsStore_(modify, result);
}

// Not ares's: MDEC wraps from the buffer's start (r mod # is 0) to its last element, as Toshiba has it
// (the immediate is # - k, the step k); ares wrapped from the last element instead.
TLCS_INLINE_ void tlcsModuloDecrement_(u32 modulo, TlcsOperand_ target, TlcsOperand_ source) {
	u32 result = tlcsLoad_(target);
	u32 const number = tlcsLoad_(source);
	if (TLCS_NOT_ARES_((result & (number + modulo - 1)) == 0, (result & number) == number)) {
		result += number;
	} else {
		result -= modulo;
	}
	tlcsStore_(target, result);
}

TLCS_INLINE_ void tlcsModuloIncrement_(u32 modulo, TlcsOperand_ target, TlcsOperand_ source) {
	u32 result = tlcsLoad_(target);
	u32 const number = tlcsLoad_(source);
	if ((result & number) == number) {
		result -= number;
	} else {
		result += modulo;
	}
	tlcsStore_(target, result);
}

TLCS_INLINE_ void tlcsMultiply_(TlcsOperand_ target, TlcsOperand_ source) {
	u32 const t = tlcsLoad_(target);
	u32 const s = tlcsLoad_(source);
	tlcsStore_(tlcsExpand_(target), t * s);
}

TLCS_INLINE_ void tlcsMultiplySigned_(TlcsOperand_ target, TlcsOperand_ source) {
	i32 const t = (i32) tlcsSigned_(target.size, tlcsLoad_(target));
	i32 const s = (i32) tlcsSigned_(target.size, tlcsLoad_(source));
	tlcsStore_(tlcsExpand_(target), (u32) (t * s));
}

// MULA: the long register holding the word register given, plus the product of the signed words at
// XDE and XHL; XHL moves back 2.
TLCS_INLINE_ void tlcsMultiplyAdd_(TlcsOperand_ modify) {
	u32 const xde = tlcsLoadR_(4, TLCS_XDE);
	u32 const xhl = tlcsLoadR_(4, TLCS_XHL);
	TlcsOperand_ const wide = tlcsExpand_(modify);
	u32 const source = tlcsLoad_(wide);
	i32 const a = (i16) tlcsLoadM_(2, xde);
	i32 const b = (i16) tlcsLoadM_(2, xhl);
	u32 const target = (u32) (a * b);
	tlcsStore_(wide, source + target);
	tlcsStoreR_(4, TLCS_XHL, tlcsLoadR_(4, TLCS_XHL) - 2);
	u32 const result = tlcsLoad_(wide);
	VF = ((target ^ result) & (source ^ result)) >> 31;
	ZF = result == 0;
	SF = result >> 31;
}

TLCS_INLINE_ void tlcsNegate_(TlcsOperand_ target) {
	tlcsStore_(target, tlcsAlgorithmSubtract_(target.size, 0, tlcsLoad_(target), 0));
}

TLCS_INLINE_ void tlcsOr_(TlcsOperand_ target, TlcsOperand_ source) {
	u32 const t = tlcsLoad_(target);
	u32 const s = tlcsLoad_(source);
	tlcsStore_(target, tlcsAlgorithmOr_(target.size, t, s));
}

// PAA: an odd address made even.
TLCS_INLINE_ void tlcsPointerAdjust_(TlcsOperand_ target) {
	u32 const result = tlcsLoad_(target);
	tlcsStore_(target, result + (result & 1));
}

TLCS_INLINE_ void tlcsReset_(TlcsOperand_ target, TlcsOperand_ offset) {
	u32 const result = tlcsLoad_(target);
	tlcsStore_(target, result & ~(1u << (tlcsLoad_(offset) & (8u * target.size - 1))));
}

TLCS_INLINE_ void tlcsSet_(TlcsOperand_ target, TlcsOperand_ offset) {
	u32 const result = tlcsLoad_(target);
	tlcsStore_(target, result | 1u << (tlcsLoad_(offset) & (8u * target.size - 1)));
}

// displacement: sign-extended.
TLCS_INLINE_ void tlcsReturnDeallocate_(u32 displacement) {
	tlcsPop_(TLCS_PC_);
	XSP += displacement;
}

TLCS_INLINE_ void tlcsReturnInterrupt_(void) {
	tlcsPop_(TLCS_SR_);
	tlcsPop_(TLCS_PC_);
	tlcsStore_(TLCS_C_(2, TLCS_INTNEST), tlcsLoad_(TLCS_C_(2, TLCS_INTNEST)) - 1);
}

// RLD and RRD: A's low digit and the byte in memory's two, as three digits rotated.
TLCS_INLINE_ void tlcsRotateLeftDigit_(TlcsOperand_ lhs, TlcsOperand_ rhs) {
	u32 lvalue = tlcsLoad_(lhs);
	u32 rvalue = tlcsLoad_(rhs);
	u32 const old = lvalue;
	lvalue = (lvalue & 0xf0) | (rvalue >> 4 & 15);
	rvalue = (rvalue & 15) << 4 | (old & 15);
	tlcsStore_(lhs, lvalue);
	tlcsStore_(rhs, rvalue);
	NF = 0;
	VF = tlcsParity_(1, lvalue);
	HF = 0;
	ZF = lvalue == 0;
	SF = lvalue >> 7 & 1;
}

TLCS_INLINE_ void tlcsRotateRightDigit_(TlcsOperand_ lhs, TlcsOperand_ rhs) {
	u32 lvalue = tlcsLoad_(lhs);
	u32 rvalue = tlcsLoad_(rhs);
	u32 const old = rvalue;
	rvalue = (lvalue & 15) << 4 | (rvalue >> 4 & 15);
	lvalue = (lvalue & 0xf0) | (old & 15);
	tlcsStore_(lhs, lvalue);
	tlcsStore_(rhs, rvalue);
	NF = 0;
	VF = tlcsParity_(1, lvalue);
	HF = 0;
	ZF = lvalue == 0;
	SF = lvalue >> 7 & 1;
}

// The rotates and shifts: by 1-16 (0 is 16), the clocks counted 2 for each 4.
enum { TLCS_RL_, TLCS_RLC_, TLCS_RR_, TLCS_RRC_, TLCS_SLA_, TLCS_SRA_, TLCS_SRL_ };

TLCS_INLINE_ void tlcsShift_(unsigned kind, TlcsOperand_ target, TlcsOperand_ amount) {
	u32 const mask = tlcsMask_(target.size), sign = tlcsSign_(target.size);
	unsigned const top = 8u * target.size - 1;
	u32 result = tlcsLoad_(target);
	unsigned length = tlcsLoad_(amount) & 15;
	if (!length) {
		length = 16;
	}
	tlcsPrefetch_(length >> 2 << 1);
	for (unsigned n = 0; n < length; ++n) {
		u8 cf;
		switch (kind) {
		case TLCS_RL_:
			cf = (result & sign) != 0;
			result = (result << 1 | CF) & mask;
			CF = cf;
			break;
		case TLCS_RLC_:
			CF = (result & sign) != 0;
			result = (result << 1 | CF) & mask;
			break;
		case TLCS_RR_:
			cf = result & 1;
			result = (u32) CF << top | result >> 1;
			CF = cf;
			break;
		case TLCS_RRC_:
			CF = result & 1;
			result = (u32) CF << top | result >> 1;
			break;
		case TLCS_SLA_:
			CF = (result & sign) != 0;
			result = result << 1 & mask;
			break;
		case TLCS_SRA_:
			CF = result & 1;
			result = result >> 1 | (result & sign);
			break;
		default:
			CF = result & 1;
			result >>= 1;
			break;
		}
	}
	tlcsStore_(target, tlcsAlgorithmShifted_(target.size, result));
}

TLCS_INLINE_ void tlcsSetCarryFlag_(u8 value) {
	CF = value;
	NF = 0;
	HF = 0;
}

// CCF and ZCF: H, undefined, made 0.
TLCS_INLINE_ void tlcsSetCarryFlagComplement_(u8 value) {
	CF = !value;
	NF = 0;
	HF = 0;
}

// STCF: a byte's bit given by A with A's bit 3 set is left alone. ares sets the bit numbered by the
// rest unmasked, past the operand's width for a word's from 16 on; in the x86 code GCC made of that, a
// number whose low six bits are below the width (0x40-0x4f, 0x80-0x8f, 0xc0-0xcf) sets that bit, and
// any other number past the width nothing.
TLCS_INLINE_ void tlcsStoreCarry_(TlcsOperand_ target, TlcsOperand_ offset) {
	unsigned const bits = 8u * target.size;
	if (bits == 8 && tlcsLoad_(offset) & 8) {
		return;
	}
	u32 result = tlcsLoad_(target);
	// Not ares's: the bit's number is the low 4 bits, as Toshiba has it (and as LDCF's by A); ares took 6
	unsigned const index = tlcsLoad_(offset) & TLCS_NOT_ARES_(15, 63);
	if (index < bits) {
		result = (result & ~(1u << index)) | (u32) CF << index;
	}
	tlcsStore_(target, result);
}

TLCS_INLINE_ void tlcsSubtract_(TlcsOperand_ target, TlcsOperand_ source, bool borrow) {
	u32 const t = tlcsLoad_(target);
	u32 const s = tlcsLoad_(source);
	tlcsStore_(target, tlcsAlgorithmSubtract_(target.size, t, s, borrow ? CF : 0));
}

// TSET: V and S, undefined, made 0. Not ares's: Z is the bit as it was inverted, as BIT's (Toshiba's
// "Z <- not r<#4>"); ares took the bit itself.
TLCS_INLINE_ void tlcsTestSet_(TlcsOperand_ target, TlcsOperand_ offset) {
	u32 const result = tlcsLoad_(target);
	unsigned const index = tlcsLoad_(offset) & (8u * target.size - 1);
	NF = 0;
	VF = 0;
	HF = 1;
	ZF = TLCS_NOT_ARES_(~result, result) >> index & 1;
	SF = 0;
	tlcsStore_(target, result | 1u << index);
}

TLCS_INLINE_ void tlcsUnlink_(TlcsOperand_ target) {
	XSP = tlcsLoad_(target);
	tlcsPop_(target);
}

TLCS_INLINE_ void tlcsXor_(TlcsOperand_ target, TlcsOperand_ source) {
	u32 const t = tlcsLoad_(target);
	u32 const s = tlcsLoad_(source);
	tlcsStore_(target, tlcsAlgorithmXor_(target.size, t, s));
}

// dma.cpp: one transfer of a micro DMA channel; true when its count (DMAM's low 16 bits, 0 for 65536)
// has run out. Modes 0-4 move a byte, word or long (sizes 2 and 3 are both longs here, as ares has
// them): 0 and 1 count the destination up or down, 2 and 3 the source, 4 neither; 5 counts the source
// up without moving anything; 6 and 7 do nothing, but count.
static __attribute__((unused)) bool tlcsDma(unsigned channel) {
	u32* const source = &tlcs.dma[0][channel & 3];
	u32* const target = &tlcs.dma[1][channel & 3];
	u32* const control = &tlcs.dma[2][channel & 3];
	u32 const config = *control >> 16;
	u32 const mode = config >> 2 & 7;
	u32 const size = (config & 3) == 0 ? 1u : (config & 3) == 1 ? 2u : 4u;
	tlcsPrefetch_(6);
	if (mode <= 4) {
		TLCS_STEP(2);
		u32 const data = TLCS_READ(size, *source & 0xffffff);
		TLCS_STEP(4);
		TLCS_WRITE(size, *target & 0xffffff, data);
		if (TLCS_NOT_ARES_(size == 4, 0)) {
			TLCS_STEP(4); // Not ares's: a long's transfer 24 in all, Toshiba's, not 20
		}
	} else {
		TLCS_STEP(4);
	}
	switch (mode) {
	case 0:
		*target += size;
		break;
	case 1:
		*target -= size;
		break;
	case 2:
	case 5:
		*source += size;
		break;
	case 3:
		*source -= size;
		break;
	default:
		break;
	}
	u32 const length = (*control - 1) & 0xffff;
	*control = (*control & 0xffff0000) | length;
	return length == 0;
}

// ---- instruction.cpp

#define TLCS_CASE4_(n) case (n): case (n) + 1: case (n) + 2: case (n) + 3
#define TLCS_CASE8_(n) TLCS_CASE4_(n): TLCS_CASE4_((n) + 4)
#define TLCS_CASE16_(n) TLCS_CASE8_(n): TLCS_CASE8_((n) + 8)
// The clocks of a byte, word or long form.
#define TLCS_BWL_(b, w, l) (size == 1 ? (b) : size == 2 ? (w) : (l))

// A register of size bytes by its 3-bit code: W A B C D E H L, or (X)WA (X)BC (X)DE (X)HL (X)IX (X)IY
// (X)IZ (X)SP.
static inline unsigned tlcsR3_(unsigned size, unsigned code) {
	static u8 const bytes[8] = { TLCS_W, TLCS_A, TLCS_B, TLCS_C, TLCS_D, TLCS_E, TLCS_H, TLCS_L };
	return size == 1 ? bytes[code & 7] : 0xe0 + 4 * (code & 7);
}

// The instructions on a register of size bytes (its id), after their first byte or two.
TLCS_INLINE_ void tlcsRegisterOps_(unsigned size, unsigned id) {
	TlcsOperand_ const r = TLCS_R_(size, id);
	TlcsOperand_ const a = TLCS_R_(1, TLCS_A);
	u32 const data = tlcsFetch_();
	TlcsOperand_ const r3 = TLCS_R_(size, tlcsR3_(size, data));
	switch (data) {
	case 0x03: { // LD r,#
		u32 const immediate = tlcsFetchSized_(size);
		tlcsPrefetch_(TLCS_BWL_(6, 8, 12));
		tlcsLd_(r, TLCS_I_(size, immediate));
		return;
	}
	case 0x04: // PUSH r
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsPush_(r);
		return;
	case 0x05: // POP r (Not ares's: a long's 14, Toshiba's, not 16)
		tlcsPrefetch_(TLCS_BWL_(8, 8, TLCS_NOT_ARES_(10, 12)));
		tlcsPop_(r);
		return;
	case 0x06: // CPL r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(4);
		tlcsComplement_(r);
		return;
	case 0x07: // NEG r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(4);
		tlcsNegate_(r);
		return;
	case 0x08: // MUL rr,#
	case 0x09: // MULS rr,#
	case 0x0a: // DIV rr,#
	case 0x0b: { // DIVS rr,#
		if (size == 4) {
			break;
		}
		u32 const immediate = tlcsFetchSized_(size);
		TlcsOperand_ const source = TLCS_I_(size, immediate);
		if (data == 0x08) {
			tlcsPrefetch_(TLCS_BWL_(24, 30, 0));
			tlcsMultiply_(r, source);
		} else if (data == 0x09) {
			tlcsPrefetch_(TLCS_BWL_(20, 26, 0));
			tlcsMultiplySigned_(r, source);
		} else if (data == 0x0a) {
			tlcsPrefetch_(TLCS_BWL_(30, 46, 0));
			tlcsDivide_(r, source);
		} else {
			tlcsPrefetch_(TLCS_BWL_(36, 52, 0));
			tlcsDivideSigned_(r, source);
		}
		return;
	}
	case 0x0c: { // LINK r,dd
		if (size != 4) {
			break;
		}
		u32 const immediate = tlcsSigned_(2, tlcsFetch16_());
		tlcsPrefetch_(12);
		tlcsLink_(r, immediate);
		return;
	}
	case 0x0d: // UNLK r
		if (size != 4) {
			break;
		}
		tlcsPrefetch_(10);
		tlcsUnlink_(r);
		return;
	case 0x0e: // BS1F A,r
		if (size != 2) {
			break;
		}
		tlcsPrefetch_(6);
		tlcsBitSearch1Forward_(r);
		return;
	case 0x0f: // BS1B A,r
		if (size != 2) {
			break;
		}
		tlcsPrefetch_(6);
		tlcsBitSearch1Backward_(r);
		return;
	case 0x10: // DAA r
		if (size != 1) {
			break;
		}
		tlcsPrefetch_(8);
		tlcsDecimalAdjust_(r);
		return;
	case 0x12: // EXTZ r
		if (size == 1) {
			break;
		}
		tlcsPrefetch_(6);
		tlcsExtendZero_(r);
		return;
	case 0x13: // EXTS r
		if (size == 1) {
			break;
		}
		tlcsPrefetch_(6);
		tlcsExtendSign_(r);
		return;
	case 0x14: // PAA r
		if (size == 1) {
			break;
		}
		tlcsPrefetch_(8);
		tlcsPointerAdjust_(r);
		return;
	case 0x16: // MIRR r
		if (size != 2) {
			break;
		}
		tlcsPrefetch_(6);
		tlcsMirror_(r);
		return;
	case 0x19: // MULA r
		if (size != 2) {
			break;
		}
		tlcsPrefetch_(TLCS_NOT_ARES_(34, 38)); // Not ares's: 38 in all, Toshiba's, not 42
		tlcsMultiplyAdd_(r);
		return;
	case 0x1c: { // DJNZ r,d
		if (size == 4) {
			break;
		}
		u32 const immediate = tlcsSigned_(1, tlcsFetch_());
		tlcsPrefetch_(8);
		tlcsDecrementJumpNotZero_(r, immediate);
		return;
	}
	case 0x20: // ANDCF #,r
	case 0x21: // ORCF #,r
	case 0x22: // XORCF #,r
	case 0x23: // LDCF #,r
	case 0x24: { // STCF #,r
		if (size == 4) {
			break;
		}
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsPrefetch_(6);
		if (data == 0x20) {
			tlcsAndCarry_(r, immediate);
		} else if (data == 0x21) {
			tlcsOrCarry_(r, immediate);
		} else if (data == 0x22) {
			tlcsXorCarry_(r, immediate);
		} else if (data == 0x23) {
			tlcsLoadCarry_(r, immediate);
		} else {
			tlcsStoreCarry_(r, immediate);
		}
		return;
	}
	case 0x28: // ANDCF A,r
	case 0x29: // ORCF A,r
	case 0x2a: // XORCF A,r
	case 0x2b: // LDCF A,r
	case 0x2c: // STCF A,r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(6);
		if (data == 0x28) {
			tlcsAndCarry_(r, a);
		} else if (data == 0x29) {
			tlcsOrCarry_(r, a);
		} else if (data == 0x2a) {
			tlcsXorCarry_(r, a);
		} else if (data == 0x2b) {
			tlcsLoadCarry_(r, a);
		} else {
			tlcsStoreCarry_(r, a);
		}
		return;
	case 0x2e: { // LDC cr,r
		u32 const control = tlcsFetch_();
		tlcsPrefetch_(6);
		tlcsLd_(TLCS_C_(size, control), r);
		return;
	}
	case 0x2f: { // LDC r,cr
		u32 const control = tlcsFetch_();
		tlcsPrefetch_(6);
		tlcsLd_(r, TLCS_C_(size, control));
		return;
	}
	case 0x30: // RES #,r
	case 0x31: // SET #,r
	case 0x32: { // CHG #,r
		if (size == 4) {
			break;
		}
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsPrefetch_(6);
		if (data == 0x30) {
			tlcsReset_(r, immediate);
		} else if (data == 0x31) {
			tlcsSet_(r, immediate);
		} else {
			tlcsChange_(r, immediate);
		}
		return;
	}
	case 0x33: { // BIT #,r: the bit number's low 4 bits
		if (size == 4) {
			break;
		}
		u32 const index = tlcsFetch_() & 15;
		tlcsPrefetch_(6);
		tlcsBit_(r, TLCS_I_(1, index));
		return;
	}
	case 0x34: { // TSET #,r
		if (size == 4) {
			break;
		}
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsPrefetch_(8);
		tlcsTestSet_(r, immediate);
		return;
	}
	case 0x38: // MINC1 #,r
	case 0x39: // MINC2 #,r
	case 0x3a: // MINC4 #,r
	case 0x3c: // MDEC1 #,r
	case 0x3d: // MDEC2 #,r
	case 0x3e: { // MDEC4 #,r
		if (size != 2) {
			break;
		}
		TlcsOperand_ const immediate = TLCS_I_(2, tlcsFetch16_());
		u32 const modulo = 1u << (data & 3);
		if (data < 0x3c) {
			tlcsPrefetch_(10);
			tlcsModuloIncrement_(modulo, r, immediate);
		} else {
			tlcsPrefetch_(8);
			tlcsModuloDecrement_(modulo, r, immediate);
		}
		return;
	}
	TLCS_CASE8_(0x40): // MUL R,r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(TLCS_BWL_(22, 28, 0));
		tlcsMultiply_(r3, r);
		return;
	TLCS_CASE8_(0x48): // MULS R,r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(TLCS_BWL_(18, 24, 0));
		tlcsMultiplySigned_(r3, r);
		return;
	TLCS_CASE8_(0x50): // DIV R,r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(TLCS_BWL_(30, 46, 0));
		tlcsDivide_(r3, r);
		return;
	TLCS_CASE8_(0x58): // DIVS R,r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(TLCS_BWL_(36, 52, 0));
		tlcsDivideSigned_(r3, r);
		return;
	TLCS_CASE8_(0x60): // INC #3,r
		tlcsPrefetch_(4);
		tlcsIncrement_(r, TLCS_I_(size, data & 7));
		return;
	TLCS_CASE8_(0x68): // DEC #3,r
		tlcsPrefetch_(4);
		tlcsDecrement_(r, TLCS_I_(size, data & 7));
		return;
	TLCS_CASE16_(0x70): // SCC cc,r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(4);
		tlcsStore_(r, tlcsCondition_(data));
		return;
	TLCS_CASE8_(0x80): // ADD R,r
		tlcsPrefetch_(4);
		tlcsAdd_(r3, r, false);
		return;
	TLCS_CASE8_(0x88): // LD R,r
		tlcsPrefetch_(4);
		tlcsLd_(r3, r);
		return;
	TLCS_CASE8_(0x90): // ADC R,r
		tlcsPrefetch_(4);
		tlcsAdd_(r3, r, true);
		return;
	TLCS_CASE8_(0x98): // LD r,R
		tlcsPrefetch_(4);
		tlcsLd_(r, r3);
		return;
	TLCS_CASE8_(0xa0): // SUB R,r
		tlcsPrefetch_(4);
		tlcsSubtract_(r3, r, false);
		return;
	TLCS_CASE8_(0xa8): // LD r,#3
		tlcsPrefetch_(4);
		tlcsLd_(r, TLCS_I_(size, data & 7));
		return;
	TLCS_CASE8_(0xb0): // SBC R,r
		tlcsPrefetch_(4);
		tlcsSubtract_(r3, r, true);
		return;
	TLCS_CASE8_(0xb8): // EX R,r
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(6);
		tlcsExchange_(r3, r);
		return;
	TLCS_CASE8_(0xc0): // AND R,r
		tlcsPrefetch_(4);
		tlcsAnd_(r3, r);
		return;
	case 0xc8: // ADD r,#
	case 0xc9: // ADC r,#
	case 0xca: // SUB r,#
	case 0xcb: // SBC r,#
	case 0xcc: // AND r,#
	case 0xcd: // XOR r,#
	case 0xce: // OR r,#
	case 0xcf: { // CP r,#
		TlcsOperand_ const immediate = TLCS_I_(size, tlcsFetchSized_(size));
		tlcsPrefetch_(TLCS_BWL_(6, 8, 12));
		switch (data) {
		case 0xc8:
			tlcsAdd_(r, immediate, false);
			break;
		case 0xc9:
			tlcsAdd_(r, immediate, true);
			break;
		case 0xca:
			tlcsSubtract_(r, immediate, false);
			break;
		case 0xcb:
			tlcsSubtract_(r, immediate, true);
			break;
		case 0xcc:
			tlcsAnd_(r, immediate);
			break;
		case 0xcd:
			tlcsXor_(r, immediate);
			break;
		case 0xce:
			tlcsOr_(r, immediate);
			break;
		default:
			tlcsCompare_(r, immediate);
			break;
		}
		return;
	}
	TLCS_CASE8_(0xd0): // XOR R,r
		tlcsPrefetch_(4);
		tlcsXor_(r3, r);
		return;
	TLCS_CASE8_(0xd8): // CP r,#3
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(4);
		tlcsCompare_(r, TLCS_I_(size, data & 7));
		return;
	TLCS_CASE8_(0xe0): // OR R,r
		tlcsPrefetch_(4);
		tlcsOr_(r3, r);
		return;
	TLCS_CASE8_(0xe8): { // RLC RRC RL RR SLA SRA SLL SRL #,r
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsPrefetch_(6);
		static u8 const kinds[8] = { TLCS_RLC_, TLCS_RRC_, TLCS_RL_, TLCS_RR_, TLCS_SLA_, TLCS_SRA_, TLCS_SLA_,
			TLCS_SRL_ };
		tlcsShift_(kinds[data & 7], r, immediate);
		return;
	}
	TLCS_CASE8_(0xf0): // CP R,r
		tlcsPrefetch_(4);
		tlcsCompare_(r3, r);
		return;
	TLCS_CASE8_(0xf8): { // RLC RRC RL RR SLA SRA SLL SRL A,r
		tlcsPrefetch_(6);
		static u8 const kinds[8] = { TLCS_RLC_, TLCS_RRC_, TLCS_RL_, TLCS_RR_, TLCS_SLA_, TLCS_SRA_, TLCS_SLA_,
			TLCS_SRL_ };
		tlcsShift_(kinds[data & 7], r, a);
		return;
	}
	default:
		break;
	}
	tlcsUndefined_();
}

static __attribute__((noinline)) void tlcsRegisterB_(unsigned id) {
	tlcsRegisterOps_(1, id);
}

static __attribute__((noinline)) void tlcsRegisterW_(unsigned id) {
	tlcsRegisterOps_(2, id);
}

static __attribute__((noinline)) void tlcsRegisterL_(unsigned id) {
	tlcsRegisterOps_(4, id);
}

// The instructions that read memory of size bytes at address (and may write it back), after the bytes
// that gave the address.
TLCS_INLINE_ void tlcsSourceMemoryOps_(unsigned size, u32 address) {
	TlcsOperand_ const m = TLCS_M_(size, address);
	u32 const data = tlcsFetch_();
	TlcsOperand_ const r3 = TLCS_R_(size, tlcsR3_(size, data));
	// LDI and the like: (XDE) from (XHL), or (XIX) from (XIY) after a first byte of 0x85 or 0x95.
	unsigned const target = (tlcs.op & 7) == 5 ? TLCS_XIX : TLCS_XDE;
	unsigned const source = (tlcs.op & 7) == 5 ? TLCS_XIY : TLCS_XHL;
	// CPI and the like: the long register the first byte gave.
	unsigned const pointer = tlcsR3_(4, tlcs.op);
	switch (data) {
	case 0x04: // PUSH (mem)
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(8);
		tlcsPush_(m);
		return;
	case 0x06: // RLD A,(mem)
		if (size != 1) {
			break;
		}
		tlcsPrefetch_(24);
		tlcsRotateLeftDigit_(TLCS_R_(1, TLCS_A), m);
		return;
	case 0x07: // RRD A,(mem)
		if (size != 1) {
			break;
		}
		tlcsPrefetch_(24);
		tlcsRotateRightDigit_(TLCS_R_(1, TLCS_A), m);
		return;
	case 0x10: // LDI
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(12);
		tlcsLoadString_(size, (int) size, target, source);
		return;
	case 0x11: // LDIR
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(2);
		tlcsLoadRepeat_(size, (int) size, target, source);
		return;
	case 0x12: // LDD
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(12);
		tlcsLoadString_(size, -(int) size, target, source);
		return;
	case 0x13: // LDDR
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(2);
		tlcsLoadRepeat_(size, -(int) size, target, source);
		return;
	case 0x14: // CPI
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(10);
		tlcsCompareString_(size, (int) size, pointer);
		return;
	case 0x15: // CPIR
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(2);
		tlcsCompareRepeat_(size, (int) size, pointer);
		return;
	case 0x16: // CPD
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(10);
		tlcsCompareString_(size, -(int) size, pointer);
		return;
	case 0x17: // CPDR: 2 clocks more than CPIR, as ares has it
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(2);
		tlcsPrefetch_(2);
		tlcsCompareRepeat_(size, -(int) size, pointer);
		return;
	case 0x19: { // LD (nn),(mem)
		if (size == 4) {
			break;
		}
		TlcsOperand_ const to = TLCS_M_(size, tlcsFetch16_());
		tlcsPrefetch_(12);
		tlcsLd_(to, m);
		return;
	}
	TLCS_CASE8_(0x20): // LD R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsLd_(r3, m);
		return;
	TLCS_CASE8_(0x30): // EX (mem),R
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(8);
		tlcsExchange_(m, r3);
		return;
	case 0x38: // ADD (mem),#
	case 0x39: // ADC (mem),#
	case 0x3a: // SUB (mem),#
	case 0x3b: // SBC (mem),#
	case 0x3c: // AND (mem),#
	case 0x3d: // XOR (mem),#
	case 0x3e: // OR (mem),#
	case 0x3f: { // CP (mem),#
		if (size == 4) {
			break;
		}
		TlcsOperand_ const immediate = TLCS_I_(size, tlcsFetchSized_(size));
		if (data == 0x3f) {
			tlcsPrefetch_(TLCS_BWL_(8, 10, 0));
		} else {
			tlcsPrefetch_(TLCS_BWL_(10, 12, 0));
		}
		switch (data) {
		case 0x38:
			tlcsAdd_(m, immediate, false);
			break;
		case 0x39:
			tlcsAdd_(m, immediate, true);
			break;
		case 0x3a:
			tlcsSubtract_(m, immediate, false);
			break;
		case 0x3b:
			tlcsSubtract_(m, immediate, true);
			break;
		case 0x3c:
			tlcsAnd_(m, immediate);
			break;
		case 0x3d:
			tlcsXor_(m, immediate);
			break;
		case 0x3e:
			tlcsOr_(m, immediate);
			break;
		default:
			tlcsCompare_(m, immediate);
			break;
		}
		return;
	}
	TLCS_CASE8_(0x40): // MUL R,(mem)
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(TLCS_BWL_(24, 30, 0));
		tlcsMultiply_(r3, m);
		return;
	TLCS_CASE8_(0x48): // MULS R,(mem)
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(TLCS_BWL_(20, 26, 0));
		tlcsMultiplySigned_(r3, m);
		return;
	TLCS_CASE8_(0x50): // DIV R,(mem)
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(TLCS_BWL_(30, 46, 0));
		tlcsDivide_(r3, m);
		return;
	TLCS_CASE8_(0x58): // DIVS R,(mem)
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(TLCS_BWL_(36, 52, 0));
		tlcsDivideSigned_(r3, m);
		return;
	TLCS_CASE8_(0x60): // INC #3,(mem)
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(8);
		tlcsIncrement_(m, TLCS_I_(size, data & 7));
		return;
	TLCS_CASE8_(0x68): // DEC #3,(mem)
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(8);
		tlcsDecrement_(m, TLCS_I_(size, data & 7));
		return;
	TLCS_CASE8_(0x78): { // RLC RRC RL RR SLA SRA SLL SRL (mem), by 1
		if (size == 4) {
			break;
		}
		tlcsPrefetch_(8);
		static u8 const kinds[8] = { TLCS_RLC_, TLCS_RRC_, TLCS_RL_, TLCS_RR_, TLCS_SLA_, TLCS_SRA_, TLCS_SLA_,
			TLCS_SRL_ };
		tlcsShift_(kinds[data & 7], m, TLCS_I_(1, 1));
		return;
	}
	TLCS_CASE8_(0x80): // ADD R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsAdd_(r3, m, false);
		return;
	TLCS_CASE8_(0x88): // ADD (mem),R
		tlcsPrefetch_(TLCS_BWL_(8, 8, 12));
		tlcsAdd_(m, r3, false);
		return;
	TLCS_CASE8_(0x90): // ADC R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsAdd_(r3, m, true);
		return;
	TLCS_CASE8_(0x98): // ADC (mem),R
		tlcsPrefetch_(TLCS_BWL_(8, 8, 12));
		tlcsAdd_(m, r3, true);
		return;
	TLCS_CASE8_(0xa0): // SUB R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsSubtract_(r3, m, false);
		return;
	TLCS_CASE8_(0xa8): // SUB (mem),R
		tlcsPrefetch_(TLCS_BWL_(8, 8, 12));
		tlcsSubtract_(m, r3, false);
		return;
	TLCS_CASE8_(0xb0): // SBC R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsSubtract_(r3, m, true);
		return;
	TLCS_CASE8_(0xb8): // SBC (mem),R
		tlcsPrefetch_(TLCS_BWL_(8, 8, 12));
		tlcsSubtract_(m, r3, true);
		return;
	TLCS_CASE8_(0xc0): // AND R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsAnd_(r3, m);
		return;
	TLCS_CASE8_(0xc8): // AND (mem),R
		tlcsPrefetch_(TLCS_BWL_(8, 8, 12));
		tlcsAnd_(m, r3);
		return;
	TLCS_CASE8_(0xd0): // XOR R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsXor_(r3, m);
		return;
	TLCS_CASE8_(0xd8): // XOR (mem),R
		tlcsPrefetch_(TLCS_BWL_(8, 8, 12));
		tlcsXor_(m, r3);
		return;
	TLCS_CASE8_(0xe0): // OR R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsOr_(r3, m);
		return;
	TLCS_CASE8_(0xe8): // OR (mem),R
		tlcsPrefetch_(TLCS_BWL_(8, 8, 12));
		tlcsOr_(m, r3);
		return;
	TLCS_CASE8_(0xf0): // CP R,(mem)
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsCompare_(r3, m);
		return;
	TLCS_CASE8_(0xf8): // CP (mem),R
		tlcsPrefetch_(TLCS_BWL_(6, 6, 8));
		tlcsCompare_(m, r3);
		return;
	default:
		break;
	}
	tlcsUndefined_();
}

static __attribute__((noinline)) void tlcsSourceMemoryB_(u32 address) {
	tlcsSourceMemoryOps_(1, address);
}

static __attribute__((noinline)) void tlcsSourceMemoryW_(u32 address) {
	tlcsSourceMemoryOps_(2, address);
}

static __attribute__((noinline)) void tlcsSourceMemoryL_(u32 address) {
	tlcsSourceMemoryOps_(4, address);
}

static void tlcsSourceMemory_(unsigned size, u32 address) {
	if (size == 1) {
		tlcsSourceMemoryB_(address);
	} else if (size == 2) {
		tlcsSourceMemoryW_(address);
	} else {
		tlcsSourceMemoryL_(address);
	}
}

// The instructions that write memory at address, or take it as an address (LDA, JP, CALL), after the
// bytes that gave it.
static __attribute__((noinline)) void tlcsTargetMemory_(u32 address) {
	u32 const data = tlcsFetch_();
	TlcsOperand_ const a = TLCS_R_(1, TLCS_A);
	TlcsOperand_ const m = TLCS_M_(1, address);
	TlcsOperand_ const bit = TLCS_I_(1, data & 7);
	switch (data) {
	case 0x00: { // LD.B (mem),#
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsPrefetch_(8);
		tlcsLd_(m, immediate);
		return;
	}
	case 0x02: { // LD.W (mem),#
		TlcsOperand_ const immediate = TLCS_I_(2, tlcsFetch16_());
		tlcsPrefetch_(10);
		tlcsLd_(TLCS_M_(2, address), immediate);
		return;
	}
	case 0x04: // POP.B (mem)
		tlcsPrefetch_(10);
		tlcsPop_(m);
		return;
	case 0x06: // POP.W (mem)
		tlcsPrefetch_(10);
		tlcsPop_(TLCS_M_(2, address));
		return;
	case 0x14: { // LD.B (mem),(nn)
		TlcsOperand_ const from = TLCS_M_(1, tlcsFetch16_());
		tlcsPrefetch_(12);
		tlcsLd_(m, from);
		return;
	}
	case 0x16: { // LD.W (mem),(nn)
		TlcsOperand_ const from = TLCS_M_(2, tlcsFetch16_());
		tlcsPrefetch_(12);
		tlcsLd_(TLCS_M_(2, address), from);
		return;
	}
	TLCS_CASE8_(0x20): // LDA.W R,mem
		tlcsPrefetch_(8);
		tlcsLd_(TLCS_R_(2, tlcsR3_(2, data)), TLCS_I_(2, address));
		return;
	case 0x28: // ANDCF A,(mem)
		tlcsPrefetch_(10);
		tlcsAndCarry_(m, a);
		return;
	case 0x29: // ORCF A,(mem)
		tlcsPrefetch_(10);
		tlcsOrCarry_(m, a);
		return;
	case 0x2a: // XORCF A,(mem)
		tlcsPrefetch_(10);
		tlcsXorCarry_(m, a);
		return;
	case 0x2b: // LDCF A,(mem)
		tlcsPrefetch_(10);
		tlcsLoadCarry_(m, a);
		return;
	case 0x2c: // STCF A,(mem) (Not ares's: 14, Toshiba's, not 16)
		tlcsPrefetch_(TLCS_NOT_ARES_(10, 12));
		tlcsStoreCarry_(m, a);
		return;
	TLCS_CASE8_(0x30): // LDA.L R,mem
		tlcsPrefetch_(8);
		tlcsLd_(TLCS_R_(4, tlcsR3_(4, data)), TLCS_I_(4, address));
		return;
	TLCS_CASE8_(0x40): // LD.B (mem),R
		tlcsPrefetch_(6);
		tlcsLd_(m, TLCS_R_(1, tlcsR3_(1, data)));
		return;
	TLCS_CASE8_(0x50): // LD.W (mem),R
		tlcsPrefetch_(6);
		tlcsLd_(TLCS_M_(2, address), TLCS_R_(2, tlcsR3_(2, data)));
		return;
	TLCS_CASE8_(0x60): // LD.L (mem),R
		tlcsPrefetch_(8);
		tlcsLd_(TLCS_M_(4, address), TLCS_R_(4, tlcsR3_(4, data)));
		return;
	TLCS_CASE8_(0x80): // ANDCF #3,(mem)
		tlcsPrefetch_(10);
		tlcsAndCarry_(m, bit);
		return;
	TLCS_CASE8_(0x88): // ORCF #3,(mem)
		tlcsPrefetch_(10);
		tlcsOrCarry_(m, bit);
		return;
	TLCS_CASE8_(0x90): // XORCF #3,(mem)
		tlcsPrefetch_(10);
		tlcsXorCarry_(m, bit);
		return;
	TLCS_CASE8_(0x98): // LDCF #3,(mem)
		tlcsPrefetch_(10);
		tlcsLoadCarry_(m, bit);
		return;
	TLCS_CASE8_(0xa0): // STCF #3,(mem)
		tlcsPrefetch_(10);
		tlcsStoreCarry_(m, bit);
		return;
	TLCS_CASE8_(0xa8): // TSET #3,(mem)
		tlcsPrefetch_(10);
		tlcsTestSet_(m, bit);
		return;
	TLCS_CASE8_(0xb0): // RES #3,(mem)
		tlcsPrefetch_(10);
		tlcsReset_(m, bit);
		return;
	TLCS_CASE8_(0xb8): // SET #3,(mem)
		tlcsPrefetch_(10);
		tlcsSet_(m, bit);
		return;
	TLCS_CASE8_(0xc0): // CHG #3,(mem)
		tlcsPrefetch_(10);
		tlcsChange_(m, bit);
		return;
	TLCS_CASE8_(0xc8): // BIT #3,(mem)
		tlcsPrefetch_(10);
		tlcsBit_(m, bit);
		return;
	TLCS_CASE16_(0xd0): // JP cc,mem
		tlcsPrefetch_(8);
		if (!tlcsCondition_(data)) {
			return;
		}
		tlcsPrefetch_(4);
		tlcsStore_(TLCS_PC_, address);
		tlcsPrefetch_(2);
		return;
	TLCS_CASE16_(0xe0): // CALL cc,mem
		if (!tlcsCondition_(data)) {
			tlcsPrefetch_(8);
			return;
		}
		tlcsPrefetch_(TLCS_NOT_ARES_(18, 20)); // Not ares's: taken, 24, Toshiba's, not 26
		tlcsCall_(TLCS_I_(4, address));
		tlcsPrefetch_(2);
		return;
	TLCS_CASE16_(0xf0): // RET cc
		if (!tlcsCondition_(data)) {
			tlcsPrefetch_(8);
			return;
		}
		tlcsPrefetch_(TLCS_NOT_ARES_(18, 20)); // Not ares's: taken, 24, Toshiba's, not 26
		tlcsPop_(TLCS_PC_);
		tlcsPrefetch_(2);
		return;
	default:
		break;
	}
	tlcsUndefined_();
}

// 0xc3, 0xd3, 0xe3 and 0xf3's addressing, after its second byte: a long register (its id's low bit 0),
// plus a 16-bit displacement (low bit 1), or plus a byte (0x03) or word (0x07) register given in the
// next bytes. False for a second byte that is none of those.
static bool tlcsIndexed_(u32 data, u32* address) {
	if ((data & 3) == 0) {
		*address = tlcsLoadR_(4, data);
		tlcsPrefetch_(2);
		return true;
	}
	if ((data & 3) == 1) {
		u32 const base = tlcsLoadR_(4, data);
		u32 const displacement = tlcsSigned_(2, tlcsFetch16_());
		tlcsPrefetch_(6);
		*address = base + displacement;
		return true;
	}
	if (data == 0x03 || data == 0x07) {
		u32 const base = tlcsLoadR_(4, tlcsFetch_());
		unsigned const size = data == 0x03 ? 1 : 2;
		u32 const displacement = tlcsSigned_(size, tlcsLoadR_(size, tlcsFetch_()));
		tlcsPrefetch_(6);
		*address = base + displacement;
		return true;
	}
	return false;
}

// 0xc4, 0xd4, 0xe4 and 0xf4's: a long register moved back by 1, 2 or 4 (none for 3), then used; and
// 0xc5, 0xd5, 0xe5 and 0xf5's: used, then moved on.
static u32 tlcsStepped_(bool before) {
	u32 const data = tlcsFetch_();
	tlcsPrefetch_(2);
	u32 const location = tlcsLoadR_(4, data);
	u32 const step = (data & 3) == 3 ? 0 : 1u << (data & 3);
	if ((data & 3) != 3) {
		tlcsStoreR_(4, data, before ? location - step : location + step);
	}
	return before ? location - step : location;
}

// A block instruction the machine stopped (tlcs.repeat), going on from its next step
static __attribute__((noinline)) void tlcsResumeRepeat_(void) {
	unsigned const kind = tlcs.repeat & 15, size = tlcs.repeat >> 4;
	unsigned const target = tlcs.repeatTarget, source = tlcs.repeatSource;
	tlcs.repeat = tlcs.repeatTarget = tlcs.repeatSource = 0; // all 0 while none is stopped, as tlcsLoaded has it
	switch (kind) {
	case 1: tlcsLoadRepeat_(size, (int) size, target, source); break;
	case 2: tlcsLoadRepeat_(size, -(int) size, target, source); break;
	case 3: tlcsCompareRepeat_(size, (int) size, source); break;
	default: tlcsCompareRepeat_(size, -(int) size, source); break;
	}
}

static __attribute__((unused)) void tlcsInstruction(void) {
	if (tlcs.repeat) {
		tlcsResumeRepeat_();
		return;
	}
	u32 const data = tlcsFetch_();
	tlcs.op = (u8) data;
	switch (data) {
	case 0x00: // NOP
		tlcsPrefetch_(4);
		return;
	case 0x02: // PUSH.W SR
		tlcsPrefetch_(4);
		tlcsPush_(TLCS_SR_);
		return;
	case 0x03: // POP.W SR
		tlcsPrefetch_(6);
		tlcsPop_(TLCS_SR_);
		return;
	case 0x05: // HALT
		tlcsPrefetch_(12);
		tlcs.halt = 1;
		return;
	case 0x06: { // EI n (DI is EI 7, 2 clocks more)
		u32 const level = tlcsFetch_() & 7;
		tlcsPrefetch_(6);
		if (level == 7) {
			tlcsPrefetch_(2);
		}
		tlcs.iff = (u8) level;
		return;
	}
	case 0x07: // RETI (Not ares's: 24, Toshiba's, not 26)
		tlcsPrefetch_(TLCS_NOT_ARES_(16, 18));
		tlcsReturnInterrupt_();
		tlcsPrefetch_(2);
		return;
	case 0x08: { // LD.B (n),n
		TlcsOperand_ const memory = TLCS_M_(1, tlcsFetch_());
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsPrefetch_(8);
		tlcsLd_(memory, immediate);
		return;
	}
	case 0x09: { // PUSH.B n
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsPrefetch_(6);
		tlcsPush_(immediate);
		return;
	}
	case 0x0a: { // LD.W (n),nn
		TlcsOperand_ const memory = TLCS_M_(2, tlcsFetch_());
		TlcsOperand_ const immediate = TLCS_I_(2, tlcsFetch16_());
		tlcsPrefetch_(10);
		tlcsLd_(memory, immediate);
		return;
	}
	case 0x0b: { // PUSH.W nn
		TlcsOperand_ const immediate = TLCS_I_(2, tlcsFetch16_());
		tlcsPrefetch_(8);
		tlcsPush_(immediate);
		return;
	}
	case 0x0c: // INCF
		tlcsPrefetch_(4);
		tlcs.rfp = (tlcs.rfp + 1) & 3;
		return;
	case 0x0d: // DECF
		tlcsPrefetch_(4);
		tlcs.rfp = (tlcs.rfp - 1) & 3;
		return;
	case 0x0e: // RET (Not ares's: 18, Toshiba's, not 20)
		tlcsPrefetch_(TLCS_NOT_ARES_(12, 14));
		tlcsPop_(TLCS_PC_);
		tlcsPrefetch_(2);
		return;
	case 0x0f: { // RETD dd
		u32 const displacement = tlcsSigned_(2, tlcsFetch16_());
		tlcsPrefetch_(TLCS_NOT_ARES_(16, 18)); // Not ares's: 22, Toshiba's, not 24
		tlcsReturnDeallocate_(displacement);
		tlcsPrefetch_(2);
		return;
	}
	case 0x10: // RCF
		tlcsPrefetch_(4);
		tlcsSetCarryFlag_(0);
		return;
	case 0x11: // SCF
		tlcsPrefetch_(4);
		tlcsSetCarryFlag_(1);
		return;
	case 0x12: // CCF
		tlcsPrefetch_(4);
		tlcsSetCarryFlagComplement_(CF);
		return;
	case 0x13: // ZCF
		tlcsPrefetch_(4);
		tlcsSetCarryFlagComplement_(ZF);
		return;
	case 0x14: // PUSH.B A
		tlcsPrefetch_(4);
		tlcsPush_(TLCS_R_(1, TLCS_A));
		return;
	case 0x15: // POP.B A
		tlcsPrefetch_(6);
		tlcsPop_(TLCS_R_(1, TLCS_A));
		return;
	case 0x16: // EX F,F'
		tlcsPrefetch_(4);
		tlcsExchange_(TLCS_F_, TLCS_FP_);
		return;
	case 0x17: { // LDF n
		u32 const bank = tlcsFetch_();
		tlcsPrefetch_(4);
		tlcs.rfp = bank & 3;
		return;
	}
	case 0x18: // PUSH.B F
		tlcsPrefetch_(4);
		tlcsPush_(TLCS_F_);
		return;
	case 0x19: // POP.B F
		tlcsPrefetch_(6);
		tlcsPop_(TLCS_F_);
		return;
	case 0x1a: // JP nn
	case 0x1b: { // JP nnn
		u32 const address = data == 0x1a ? tlcsFetch16_() : tlcsFetch24_();
		tlcsPrefetch_(data == 0x1a ? 8 : TLCS_NOT_ARES_(10, 8)); // Not ares's: JP #24 12, Toshiba's, not 10
		tlcsStore_(TLCS_PC_, address);
		tlcsPrefetch_(2);
		return;
	}
	case 0x1c: // CALL nn
	case 0x1d: { // CALL nnn
		u32 const address = data == 0x1c ? tlcsFetch16_() : tlcsFetch24_();
		tlcsPrefetch_(TLCS_NOT_ARES_(data == 0x1c ? 12 : 14, data == 0x1c ? 14 : 16)); // Not ares's: 18 and 20 (Toshiba's), not 20 and 22
		tlcsCall_(TLCS_I_(4, address));
		tlcsPrefetch_(2);
		return;
	}
	case 0x1e: { // CALR PC+dd
		u32 const displacement = tlcsSigned_(2, tlcsFetch16_());
		tlcsPrefetch_(TLCS_NOT_ARES_(14, 16)); // Not ares's: 20, Toshiba's, not 22
		tlcsCallRelative_(displacement);
		tlcsPrefetch_(2);
		return;
	}
	TLCS_CASE8_(0x20): { // LD R,n
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsPrefetch_(4);
		tlcsLd_(TLCS_R_(1, tlcsR3_(1, data)), immediate);
		return;
	}
	TLCS_CASE8_(0x28): // PUSH.W rr
		tlcsPrefetch_(4);
		tlcsPush_(TLCS_R_(2, tlcsR3_(2, data)));
		return;
	TLCS_CASE8_(0x30): { // LD RR,nn
		TlcsOperand_ const immediate = TLCS_I_(2, tlcsFetch16_());
		tlcsPrefetch_(6);
		tlcsLd_(TLCS_R_(2, tlcsR3_(2, data)), immediate);
		return;
	}
	TLCS_CASE8_(0x38): // PUSH.L XRR
		tlcsPrefetch_(6);
		tlcsPush_(TLCS_R_(4, tlcsR3_(4, data)));
		return;
	TLCS_CASE8_(0x40): { // LD XRR,nnnn
		TlcsOperand_ const immediate = TLCS_I_(4, tlcsFetch32_());
		tlcsPrefetch_(10);
		tlcsLd_(TLCS_R_(4, tlcsR3_(4, data)), immediate);
		return;
	}
	TLCS_CASE8_(0x48): // POP.W RR
		tlcsPrefetch_(6);
		tlcsPop_(TLCS_R_(2, tlcsR3_(2, data)));
		return;
	TLCS_CASE8_(0x58): // POP.L XRR
		tlcsPrefetch_(8);
		tlcsPop_(TLCS_R_(4, tlcsR3_(4, data)));
		return;
	TLCS_CASE16_(0x60): // JR cc,PC+d
	TLCS_CASE16_(0x70): { // JRL cc,PC+dd
		u32 const displacement = data < 0x70 ? tlcsSigned_(1, tlcsFetch_()) : tlcsSigned_(2, tlcsFetch16_());
		tlcsPrefetch_(4);
		if (!tlcsCondition_(data)) {
			return;
		}
		tlcsPrefetch_(4);
		tlcsStore_(TLCS_PC_, PC + displacement);
		tlcsPrefetch_(2);
		return;
	}
	TLCS_CASE8_(0x80): // src.B (XRR)
	TLCS_CASE8_(0x90): // src.W (XRR)
	TLCS_CASE8_(0xa0): // src.L (XRR)
		tlcsSourceMemory_(1u << (data >> 4 & 3), tlcsLoadR_(4, tlcsR3_(4, data)));
		return;
	TLCS_CASE8_(0x88): // src.B (XRR+d)
	TLCS_CASE8_(0x98): // src.W (XRR+d)
	TLCS_CASE8_(0xa8): { // src.L (XRR+d)
		u32 const displacement = tlcsSigned_(1, tlcsFetch_());
		tlcsPrefetch_(2);
		tlcsSourceMemory_(1u << (data >> 4 & 3), tlcsLoadR_(4, tlcsR3_(4, data)) + displacement);
		return;
	}
	TLCS_CASE8_(0xb0): // dst (XRR)
		tlcsTargetMemory_(tlcsLoadR_(4, tlcsR3_(4, data)));
		return;
	TLCS_CASE8_(0xb8): { // dst (XRR+d)
		u32 const displacement = tlcsSigned_(1, tlcsFetch_());
		tlcsPrefetch_(2);
		tlcsTargetMemory_(tlcsLoadR_(4, tlcsR3_(4, data)) + displacement);
		return;
	}
	case 0xc0: // src.B (n)
	case 0xd0: // src.W (n)
	case 0xe0: { // src.L (n)
		u32 const address = tlcsFetch_();
		tlcsPrefetch_(2);
		tlcsSourceMemory_(1u << ((data >> 4) - 0xc), address);
		return;
	}
	case 0xc1: // src.B (nn)
	case 0xd1: // src.W (nn)
	case 0xe1: { // src.L (nn)
		u32 const address = tlcsFetch16_();
		tlcsPrefetch_(4);
		tlcsSourceMemory_(1u << ((data >> 4) - 0xc), address);
		return;
	}
	case 0xc2: // src.B (nnn)
	case 0xd2: // src.W (nnn)
	case 0xe2: { // src.L (nnn)
		u32 const address = tlcsFetch24_();
		tlcsPrefetch_(6);
		tlcsSourceMemory_(1u << ((data >> 4) - 0xc), address);
		return;
	}
	case 0xc3: // src.B (indexed)
	case 0xd3: // src.W (indexed)
	case 0xe3: { // src.L (indexed)
		u32 address;
		if (!tlcsIndexed_(tlcsFetch_(), &address)) {
			break;
		}
		tlcsSourceMemory_(1u << ((data >> 4) - 0xc), address);
		return;
	}
	case 0xc4: // src.B (-XRR)
	case 0xd4: // src.W (-XRR)
	case 0xe4: // src.L (-XRR)
		tlcsSourceMemory_(1u << ((data >> 4) - 0xc), tlcsStepped_(true));
		return;
	case 0xc5: // src.B (XRR+)
	case 0xd5: // src.W (XRR+)
	case 0xe5: // src.L (XRR+)
		tlcsSourceMemory_(1u << ((data >> 4) - 0xc), tlcsStepped_(false));
		return;
	case 0xc7: { // reg.B r
		u32 const id = tlcsFetch_();
		tlcsPrefetch_(2);
		tlcsRegisterB_(id);
		return;
	}
	case 0xd7: { // reg.W r
		u32 const id = tlcsFetch_();
		tlcsPrefetch_(2);
		tlcsRegisterW_(id);
		return;
	}
	case 0xe7: { // reg.L r
		u32 const id = tlcsFetch_();
		tlcsPrefetch_(2);
		tlcsRegisterL_(id);
		return;
	}
	TLCS_CASE8_(0xc8): // reg.B R
		tlcsRegisterB_(tlcsR3_(1, data));
		return;
	TLCS_CASE8_(0xd8): // reg.W R
		tlcsRegisterW_(tlcsR3_(2, data));
		return;
	TLCS_CASE8_(0xe8): // reg.L R
		tlcsRegisterL_(tlcsR3_(4, data));
		return;
	case 0xf0: { // dst (n)
		u32 const address = tlcsFetch_();
		tlcsPrefetch_(2);
		tlcsTargetMemory_(address);
		return;
	}
	case 0xf1: { // dst (nn)
		u32 const address = tlcsFetch16_();
		tlcsPrefetch_(4);
		tlcsTargetMemory_(address);
		return;
	}
	case 0xf2: { // dst (nnn)
		u32 const address = tlcsFetch24_();
		tlcsPrefetch_(6);
		tlcsTargetMemory_(address);
		return;
	}
	case 0xf3: { // dst (indexed), and LDAR
		u32 const mode = tlcsFetch_();
		u32 address;
		if (tlcsIndexed_(mode, &address)) {
			tlcsTargetMemory_(address);
			return;
		}
		if (mode == 0x13) { // LDAR R,PC+dd: PC as it is before the last byte's fetch
			u32 const displacement = tlcsSigned_(2, tlcsFetch16_());
			address = PC + displacement;
			u32 const code = tlcsFetch_();
			if (code >= 0x20 && code <= 0x27) {
				tlcsPrefetch_(14);
				tlcsLd_(TLCS_R_(2, tlcsR3_(2, code)), TLCS_I_(2, address));
				return;
			}
			if (code >= 0x30 && code <= 0x37) {
				tlcsPrefetch_(14);
				tlcsLd_(TLCS_R_(4, tlcsR3_(4, code)), TLCS_I_(4, address));
				return;
			}
		}
		break;
	}
	case 0xf4: // dst (-XRR)
		tlcsTargetMemory_(tlcsStepped_(true));
		return;
	case 0xf5: // dst (XRR+)
		tlcsTargetMemory_(tlcsStepped_(false));
		return;
	case 0xf7: { // LDX (n),n: three padding bytes, read and not looked at
		tlcsFetch_();
		TlcsOperand_ const memory = TLCS_M_(1, tlcsFetch_());
		tlcsFetch_();
		TlcsOperand_ const immediate = TLCS_I_(1, tlcsFetch_());
		tlcsFetch_();
		tlcsPrefetch_(14);
		tlcsLd_(memory, immediate);
		return;
	}
	TLCS_CASE8_(0xf8): // SWI n
		tlcsInterrupt((u8) ((data & 7) << 2));
		return;
	default:
		break;
	}
	tlcsUndefined_();
}

#undef TLCS_CASE4_
#undef TLCS_CASE8_
#undef TLCS_CASE16_
#undef TLCS_BWL_
#undef TLCS_INLINE_
#undef PC
#undef XSP
#undef CF
#undef NF
#undef VF
#undef HF
#undef ZF
#undef SF
