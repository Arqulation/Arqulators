/* Copyright (C) 2015-2021 Mednafen Team
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * A C port of Mednafen 1.32.1's ss/scsp.h and scsp.inc (Mednafen Sega Saturn Emulation Module), by way
 * of arqSAT, whose copy this was:
 *
 *   This program is free software; you can redistribute it and/or modify it under the terms of the
 *   GNU General Public License as published by the Free Software Foundation; either version 2 of the
 *   License, or (at your option) any later version. */
// The SCSP's steps (scsp.h has its state). Included by each machine after it defines:
//   SCSP_NAME(x)              a prefix for the functions made here (e.g. m2Scsp##x)
//   SCSP_SOUND_IRQ(y, level)  the interrupt level (0-7) to its sound CPU, a 68000, each time it's worked out
//   SCSP_MAIN_IRQ(y, on)      (optional) its interrupt line to the main CPU, each time it's worked out
//   SCSP_MIDI_OUT(y, byte)    (optional) a byte its MIDI port starts to send (ten bits at 31.25 kHz)
//   SCSP_DAC18_SHIFT          (optional, 1 if not defined) whether a sample with the 18-bit DAC selected
//                             comes out shifted left two (Mednafen's): 0 keeps it at the 16-bit level, as
//                             MAME's SCSP does (an 18-bit DAC's full scale), so that it doesn't wrap
// and gets SCSP_NAME(Reset)(y, powering_up); SCSP_NAME(Rw)(y, address, &value, size, is_write): an
// access to it, of size 1 or 2 bytes, at an address below 0x100000 for its RAM (the first 512 KB; the
// rest reads 0) or from 0x100000 for its registers, the value in the low bits (a byte at an even address
// is a word's high byte); SCSP_NAME(Sample)(y, out): one sample, left and right, every 512 of its
// 22.58 MHz clock's cycles (256 of its 68000's), with its external input as left in y->EXTS;
// SCSP_NAME(MidiIn)(y, byte): a byte its MIDI port has received; and SCSP_NAME(Loaded)(y): after a save
// state is put back into y (all of it up to its RAM's first 512 KB, or more), to rebuild what's kept for
// speed.
#ifndef SCSP_MAIN_IRQ
#define SCSP_MAIN_IRQ(y, on) ((void) (y), (void) (on))
#endif
#ifndef SCSP_MIDI_OUT
#define SCSP_MIDI_OUT(y, byte) ((void) (y), (void) (byte))
#endif
#ifndef SCSP_DAC18_SHIFT
#define SCSP_DAC18_SHIFT 1
#endif
#include <string.h>
#include "scsp.h"
#ifndef ARQULATORS_SCSP_INC
#define ARQULATORS_SCSP_INC
#ifndef INLINE
#define INLINE inline __attribute__((always_inline))
#endif
#ifndef NO_INLINE
#define NO_INLINE __attribute__((noinline))
#endif
#ifndef LIKELY
#define LIKELY(x) __builtin_expect(!!(x), 1)
#endif
#ifndef UNLIKELY
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#endif
#define SCSP_MIN(a, b) ((a) < (b) ? (a) : (b))
#define SCSP_MAX(a, b) ((a) > (b) ? (a) : (b))
// A byte of RAM held as 16-bit words in the host's order (a little-endian host's)
static INLINE uint8_t scspRamByte(const uint16_t* base, uint32_t off) { return ((const uint8_t*) base)[off ^ 1]; }
enum {
	SCSP_MIDIF_INPUT_EMPTY = 0x01,
	SCSP_MIDIF_INPUT_FULL = 0x02,
	SCSP_MIDIF_INPUT_OFLOW = 0x04,
	SCSP_MIDIF_OUTPUT_EMPTY = 0x08,
	SCSP_MIDIF_OUTPUT_FULL = 0x10,
};
#endif

static const uint16_t SB_XOR_Table[4] = { 0x0000, 0x7FFF, 0x8000, 0xFFFF };



static INLINE int32_t scspSignXToS32(unsigned bits, uint32_t v)
{
	return (int32_t) (v << (32 - bits)) >> (32 - bits);
}

// Slots a sample leaves as they are (a bit each): released and fully attenuated, with no waveform
// access, the volume controls in use, and the loop logic found to change nothing. Such a slot stays so
// until its registers are written or it's keyed on, and its sample is 0 or -1 by its sign bit alone.

static void scspRecalcSoundInt(struct Scsp* y)
{
	unsigned mask_test;
	unsigned lvmasked[3];
	unsigned out_level = 0;
	mask_test = y->SCIPD & y->SCIEB;
	if (mask_test & ~0xFF) {
		mask_test = (mask_test & 0xFF) | 0x80;
	}
	lvmasked[0] = y->SCILV[0] & mask_test;
	lvmasked[1] = y->SCILV[1] & mask_test;
	lvmasked[2] = y->SCILV[2] & mask_test;
	if (lvmasked[2]) {
		out_level |= 0x4;
		lvmasked[1] &= lvmasked[2];
		lvmasked[0] &= lvmasked[2];
	}
	if (lvmasked[1]) {
		out_level |= 0x2;
		lvmasked[0] &= lvmasked[1];
	}
	out_level |= (bool) lvmasked[0];
	SCSP_SOUND_IRQ(y, out_level);
}

static void scspRecalcMainInt(struct Scsp* y)
{
	SCSP_MAIN_IRQ(y, (bool) (y->MCIPD & y->MCIEB));
}

static INLINE void scspRecalcShortWaveMask(struct ScspSlot* s)
{
	const unsigned lev = s->LoopEnd & 0x780;
	s->ShortWaveMask = 0xFFFFFFFF;
	if (s->ShortWave && lev) {
		s->ShortWaveMask = (1u << __builtin_ctz(lev)) - 1;
	}
}

static void scspMidiReset(struct Scsp* y)
{
	memset(y->MIDI.InputFIFO, 0, sizeof(y->MIDI.InputFIFO));
	memset(y->MIDI.OutputFIFO, 0, sizeof(y->MIDI.OutputFIFO));
	y->MIDI.InputRP = y->MIDI.InputWP = y->MIDI.InputCount = 0;
	y->MIDI.OutputRP = y->MIDI.OutputWP = y->MIDI.OutputCount = 0;
	y->MIDI.Flags = SCSP_MIDIF_INPUT_EMPTY | SCSP_MIDIF_OUTPUT_EMPTY;
	y->MIDI.SimuClockDivider = 0;
	y->MIDI.TransmitBitCounter = 0;
	y->MIDI.TransmitBuffer = 0x00;
}

static void scspReset(struct Scsp* y, bool powering_up)
{
	// (Mednafen: may need a DecodeSlotReg() with more aggressive slot register optimizations.)
	memset(y->SlotRegs, 0, sizeof(y->SlotRegs));
	memset(y->Slots, 0, sizeof(y->Slots));
	y->QuietSlots = 0;
	for (unsigned i = 0; i < 32; i++) {
		// Some SSFs need this (Mednafen TODO: correct for a reset?)
		y->Slots[i].EnvLevel = 0x3FF;
		y->Slots[i].EnvPhase = SCSP_ENV_RELEASE;
		y->Slots[i].LFOTimeCounter = 1;
		scspRecalcShortWaveMask(&y->Slots[i]);
	}
	y->EXTS[0] = y->EXTS[1] = 0;
	memset(y->SoundStack, 0, sizeof(y->SoundStack));
	memset(y->SoundStackDelayer, 0, sizeof(y->SoundStackDelayer));
	if (powering_up) {
		memset(&y->RAM[0], 0, 0x40000 * sizeof(uint16_t));
	}
	y->MVOL = 0;
	y->MasterVolume = 0;
	y->SlotMonitorWhich = 0;
	y->SlotMonitorData = 0;
	y->DAC18bit = false;
	y->Mem4Mb = false;
	y->KeyExecute = false;
	y->LFSR = 1;
	y->GlobalCounter = 0;
	scspMidiReset(y);
	y->DMEA = 0;
	y->DRGA = 0;
	y->DTLG = 0;
	y->DMA_Execute = false;
	y->DMA_Direction = false;
	y->DMA_Gate = false;
	for (unsigned i = 0; i < 3; i++) {
		y->Timers[i].Control = 0;
		y->Timers[i].Counter = 0;
		y->Timers[i].Reload = -1;
	}
	y->RBP = 0;
	y->RBL = 0;
	memset(&y->DSP, 0, sizeof(y->DSP));
	y->DSP.MPROG_Dirty = true;  // (for y->DspOps)
	y->DSP.MDEC_CT = 0;
	y->SCIEB = 0;
	y->SCIPD = 0;
	y->MCIEB = 0;
	y->MCIPD = 0;
	y->SCILV[0] = y->SCILV[1] = y->SCILV[2] = 0;
	scspRecalcSoundInt(y);
	scspRecalcMainInt(y);
}

static INLINE uint8_t scspMidiReadInput(struct Scsp* y)
{
	uint8_t ret = y->MIDI.InputFIFO[y->MIDI.InputRP];  // Mednafen TODO: may not be right for InputCount == 0.
	if (y->MIDI.InputCount) {
		y->MIDI.InputRP = (y->MIDI.InputRP + 1) & 0x3;
		y->MIDI.InputCount--;
		y->MIDI.Flags &= ~SCSP_MIDIF_INPUT_FULL;
		y->MIDI.Flags &= ~SCSP_MIDIF_INPUT_OFLOW;
		if (!y->MIDI.InputCount) {
			y->MIDI.Flags |= SCSP_MIDIF_INPUT_EMPTY;
			y->SCIPD &= ~0x008;
			y->MCIPD &= ~0x008;
			scspRecalcSoundInt(y);
			scspRecalcMainInt(y);
		}
	}
	return ret;
}

static INLINE void scspMidiWriteOutput(struct Scsp* y, uint8_t V)
{
	if (y->MIDI.OutputCount == 4) {
		return;  // Mednafen TODO: discarded, or replaces the last entry?
	}
	y->MIDI.OutputFIFO[y->MIDI.OutputWP] = V;
	y->MIDI.OutputWP = (y->MIDI.OutputWP + 1) & 0x3;
	y->MIDI.OutputCount++;
	y->MIDI.Flags &= ~SCSP_MIDIF_OUTPUT_EMPTY;
	if (y->MIDI.OutputCount == 4) {
		y->MIDI.Flags |= SCSP_MIDIF_OUTPUT_FULL;
	}
	y->SCIPD &= ~0x200;
	y->MCIPD &= ~0x200;
	scspRecalcSoundInt(y);
	scspRecalcMainInt(y);
}

static INLINE void scspMidiRun(struct Scsp* y)
{
	y->MIDI.SimuClockDivider += 32;
	if (y->MIDI.SimuClockDivider >= 45) {
		y->MIDI.SimuClockDivider -= 45;
		if (!y->MIDI.TransmitBitCounter) {
			if (y->MIDI.OutputCount) {
				y->MIDI.TransmitBitCounter = 10;
				y->MIDI.TransmitBuffer = (uint32_t) (y->MIDI.OutputFIFO[y->MIDI.OutputRP] | ~0xFF) << 1;
				SCSP_MIDI_OUT(y, y->MIDI.OutputFIFO[y->MIDI.OutputRP]);  // its start bit going out
				y->MIDI.OutputRP = (y->MIDI.OutputRP + 1) & 0x3;
				y->MIDI.OutputCount--;
				y->MIDI.Flags &= ~SCSP_MIDIF_OUTPUT_FULL;
				if (!y->MIDI.OutputCount) {
					y->MIDI.Flags |= SCSP_MIDIF_OUTPUT_EMPTY;
					y->SCIPD |= 0x200;
					y->MCIPD |= 0x200;
					scspRecalcSoundInt(y);
					scspRecalcMainInt(y);
				}
			}
		}
		y->MIDI.TransmitBitCounter -= (bool) y->MIDI.TransmitBitCounter;
	}
}

static INLINE void scspSDLPANToVolume(int16_t* outvol, const unsigned level, const unsigned pan)
{
	const bool pan_which = (bool) (pan & 0x10);
	unsigned basev;
	unsigned panv;
	basev = (0x80 << level);
	if (!level) {
		basev = 0;
	}
	panv = basev >> ((pan & 0x0F) >> 1);
	if (pan & 0x01) {
		panv -= (panv >> 2);
	}
	if ((pan & 0x0F) == 0x0F) {
		panv = 0;
	}
	outvol[pan_which] = panv;
	outvol[!pan_which] = basev;
}

// Big-endian byte order over host-order 16-bit (or 64-bit) units.
static INLINE void scspRw16(void* base, uint32_t off, unsigned size, bool IsWrite, uint32_t* DBV)
{
	if (size == 1) {
		uint8_t* p = (uint8_t*) base + (off ^ 1);
		if (IsWrite) {
			*p = *DBV;
		} else {
			*DBV = *p;
		}
	} else {
		uint16_t* p = (uint16_t*) ((uint8_t*) base + (off & ~1));
		if (IsWrite) {
			*p = *DBV;
		} else {
			*DBV = *p;
		}
	}
}

static INLINE void scspRw64(uint64_t* base, uint32_t off, unsigned size, bool IsWrite, uint32_t* DBV)
{
	uint64_t* w = &base[off >> 3];
	const unsigned shift = size == 1 ? (7 - (off & 7)) * 8 : (3 - ((off & 7) >> 1)) * 16;
	const uint64_t mask = (size == 1 ? 0xFFull : 0xFFFFull) << shift;
	if (IsWrite) {
		*w = (*w & ~mask) | (((uint64_t) *DBV << shift) & mask);
	} else {
		*DBV = (*w & mask) >> shift;
	}
}

static void scspRunDMA(struct Scsp* y);

static void scspRW(struct Scsp* y, uint32_t A, uint32_t* DBVp, unsigned size, bool IsWrite)
{
	uint32_t DBV = IsWrite ? *DBVp & (size == 1 ? 0xFF : 0xFFFF) : 0;

	if (A < 0x100000) {
		if (UNLIKELY(A >= 0x80000)) {
			if (!IsWrite) {
				DBV = 0;
			}
		} else {
			scspRw16(y->RAM, A, size, IsWrite, &DBV);
		}
		goto Done;
	}

	A &= 0xFFF;

	if (A < 0x400) {
		// Slot registers
		const unsigned slotnum = (A >> 5) & 0x1F;
		scspRw16(y->SlotRegs[slotnum], A & 0x1F, size, IsWrite, &DBV);
		if (IsWrite) {
			struct ScspSlot* s = &y->Slots[slotnum];
			uint16_t* SRV = &y->SlotRegs[slotnum][(A >> 1) & 0xF];
			y->QuietSlots &= ~(1u << slotnum);
			switch ((A >> 1) & 0xF) {
			case 0x00:
				y->KeyExecute |= (bool) (*SRV & 0x1000);
				*SRV &= 0x0FFF;
				s->KeyBit = (*SRV >> 11) & 0x1;
				s->SBXOR = SB_XOR_Table[(*SRV >> 9) & 0x3];
				s->SourceControl = (*SRV >> 7) & 0x3;
				s->LoopMode = (*SRV >> 5) & 0x3;
				s->WF8Bit = (*SRV >> 4) & 0x1;
				s->StartAddr = (s->StartAddr & 0xFFFF) | ((*SRV & 0xF) << 16);
				break;
			case 0x01:
				s->StartAddr = (s->StartAddr & ~0xFFFF) | *SRV;
				break;
			case 0x02:
				s->LoopStart = *SRV;
				break;
			case 0x03:
				s->LoopEnd = *SRV;
				scspRecalcShortWaveMask(s);
				break;
			case 0x04:
				s->EnvRates[SCSP_ENV_ATTACK] = *SRV & 0x1F;
				s->AttackHold = (*SRV >> 5) & 0x1;
				s->EnvRates[SCSP_ENV_DECAY1] = (*SRV >> 6) & 0x1F;
				s->EnvRates[SCSP_ENV_DECAY2] = (*SRV >> 11) & 0x1F;
				break;
			case 0x05:
				s->EnvRates[SCSP_ENV_RELEASE] = *SRV & 0x1F;
				s->DecayLevel = (*SRV >> 5) & 0x1F;
				s->KRS = (*SRV >> 10) & 0xF;
				s->AttackLoopLink = (*SRV >> 14) & 0x1;
				s->EGBypass = (*SRV >> 15) & 0x1;
				break;
			case 0x06:
				*SRV &= 0x0FFF;
				s->TotalLevel = *SRV & 0xFF;
				s->SoundDirect = (*SRV >> 8) & 0x1;
				s->StackWriteInhibit = (*SRV >> 9) & 0x1;
				break;
			case 0x07:
				s->ModInputY = *SRV & 0x3F;
				s->ModInputX = (*SRV >> 6) & 0x3F;
				s->ModLevel = (*SRV >> 12) & 0xF;
				break;
			case 0x08:
				s->FreqNum = *SRV & 0x7FF;
				s->Octave = (*SRV >> 11) & 0xF;
				s->ShortWave = (*SRV >> 15) & 0x1;
				scspRecalcShortWaveMask(s);
				break;
			case 0x09:
				s->ALFOModLevel = *SRV & 0x7;
				s->ALFOWaveform = (*SRV >> 3) & 0x3;
				s->PLFOModLevel = (*SRV >> 5) & 0x7;
				s->PLFOWaveform = (*SRV >> 8) & 0x3;
				s->LFOFreq = (*SRV >> 10) & 0x1F;
				s->LFOReset = (*SRV >> 15) & 0x1;
				break;
			case 0x0A:
				*SRV &= 0x00FF;
				s->ToDSPLevel = *SRV & 0x7;
				s->ToDSPSelect = (*SRV >> 3) & 0xF;
				break;
			case 0x0B:
				scspSDLPANToVolume(s->DirectVolume, (*SRV >> 13) & 0x7, (*SRV >> 8) & 0x1F);
				scspSDLPANToVolume(s->EffectVolume, (*SRV >> 5) & 0x7, (*SRV >> 0) & 0x1F);
				break;
			default:
				*SRV = 0;
				break;
			}
		}
		goto Done;
	}

	if (A < 0x430) {
		unsigned mask = 0xFFFF;
		unsigned shift = 0;
		if (size == 1) {
			shift = ((A & 1) ^ 1) << 3;
			mask = 0xFF << shift;
		}
		// Common registers
		switch ((A >> 1) & 0x1F) {
		case 0x00:  // MVOL (W), DB (W), M4 (W)
			if (IsWrite) {
				uint16_t tmp = y->MVOL | (y->DAC18bit << 8) | (y->Mem4Mb << 9);
				tmp = (tmp & ~mask) | ((DBV << shift) & mask);
				y->MVOL = (tmp & 0xF);
				y->DAC18bit = (tmp >> 8) & 1;
				y->Mem4Mb = (tmp >> 9) & 1;
				unsigned mv = 0x2 << (y->MVOL >> 1);
				if (!(y->MVOL & 1)) {
					mv -= (mv >> 2);
				}
				if (!y->MVOL) {
					mv = 0;
				}
				y->MasterVolume = mv;
			} else {
				DBV = 0;
			}
			break;
		case 0x01:  // RBP (W), RBL (W)
			if (IsWrite) {
				uint16_t tmp = y->RBP | (y->RBL << 7);
				tmp = (tmp & ~mask) | ((DBV << shift) & mask);
				y->RBP = tmp & 0x7F;
				y->RBL = (tmp >> 7) & 0x3;
			} else {
				DBV = 0;
			}
			break;
		case 0x02:  // MIDI input buffer and flags (R)
			if (!IsWrite) {
				if (!shift) {
					// Mednafen TODO: flags latching versus input fetching order.
					unsigned tmp = y->MIDI.Flags << 8;
					tmp |= scspMidiReadInput(y);
					DBV = tmp & mask;
				} else {
					DBV = y->MIDI.Flags;
				}
			}
			break;
		case 0x03:  // MOBUF (W)
			if (IsWrite) {
				if (!shift) {
					scspMidiWriteOutput(y, DBV);
				}
			} else {
				DBV = 0;
			}
			break;
		case 0x04:  // CA/SGC/EG (R), MSLC (W)
			if (IsWrite) {
				uint16_t tmp = (y->SlotMonitorWhich << 11);
				tmp = (tmp & ~mask) | ((DBV << shift) & mask);
				y->SlotMonitorWhich = (tmp >> 11) & 0x1F;
			} else {
				DBV = (y->SlotMonitorData & mask) >> shift;
			}
			break;
		case 0x05:
		case 0x06:
		case 0x07:
			if (!IsWrite) {
				DBV = 0;
			}
			break;
		case 0x08:  // TEST
			if (!IsWrite) {
				DBV = 0;
			}
			break;
		case 0x09:  // DMEA (low) (W)
			if (IsWrite) {
				uint16_t tmp = y->DMEA << 1;
				tmp = (tmp & ~mask) | ((DBV << shift) & mask);
				y->DMEA = tmp >> 1;
			} else {
				DBV = 0;
			}
			break;
		case 0x0A:  // DRGA (W), DMEA (high) (W)
			if (IsWrite) {
				uint16_t tmp = ((y->DMEA >> 3) & 0xF000) | (y->DRGA << 1);
				tmp = (tmp & ~mask) | ((DBV << shift) & mask);
				y->DMEA = (y->DMEA & 0x7FFF) | ((tmp & 0xF000) << 3);
				y->DRGA = (tmp >> 1) & 0x7FF;
			} else {
				DBV = 0;
			}
			break;
		case 0x0B:  // DTLG (W), EX (R/W), DI (R/W), GA (R/W)
			if (IsWrite) {
				uint16_t tmp = (y->DTLG << 1) | (y->DMA_Execute << 12) | (y->DMA_Direction << 13) | (y->DMA_Gate << 14);
				tmp = (tmp & ~mask) | ((DBV << shift) & mask);
				y->DTLG = (tmp >> 1) & 0x7FF;
				y->DMA_Execute |= (tmp >> 12) & 0x1;
				y->DMA_Direction = (tmp >> 13) & 0x1;
				y->DMA_Gate = (tmp >> 14) & 0x1;
				scspRunDMA(y);
			} else {
				uint16_t tmp = (y->DMA_Execute << 12) | (y->DMA_Direction << 13) | (y->DMA_Gate << 14);
				DBV = (tmp & mask) >> shift;
			}
			break;
		case 0x0C:  // TIMA (W), TACTL (W)
		case 0x0D:  // TIMB (W), TBCTL (W)
		case 0x0E:  // TIMC (W), TCCTL (W)
			if (IsWrite) {
				__typeof__(y->Timers[0])* t = &y->Timers[((A >> 1) & 0x1F) - 0x0C];
				uint16_t tmp = (t->Control << 8);
				tmp = (tmp & ~mask) | ((DBV << shift) & mask);
				t->Control = (tmp >> 8) & 0x7;
				if (!shift) {
					t->Reload = DBV & 0xFF;
				}
			} else {
				DBV = 0;
			}
			break;
		case 0x0F:  // SCIEB (R/W)
			if (IsWrite) {
				y->SCIEB = (y->SCIEB & ~mask) | ((DBV << shift) & mask & 0x7FF);
				scspRecalcSoundInt(y);
			} else {
				DBV = (y->SCIEB & mask) >> shift;
			}
			break;
		case 0x10:  // SCIPD (R) (b5 can be written, like MCIPD)
			if (IsWrite) {
				y->SCIPD |= ((DBV << shift) & mask & 0x020);
				scspRecalcSoundInt(y);
			} else {
				DBV = (y->SCIPD & mask) >> shift;
			}
			break;
		case 0x11:  // SCIRE (W)
			if (IsWrite) {
				y->SCIPD &= ~((DBV << shift) & mask);
				scspRecalcSoundInt(y);
			} else {
				DBV = 0;
			}
			break;
		case 0x12:  // SCILV0 (W)
		case 0x13:  // SCILV1 (W)
		case 0x14:  // SCILV2 (W)
			if (IsWrite) {
				const unsigned index = ((A >> 1) & 0x1F) - 0x12;
				y->SCILV[index] = (y->SCILV[index] & ~mask) | ((DBV << shift) & mask & 0x00FF);
				scspRecalcSoundInt(y);
			} else {
				DBV = 0;
			}
			break;
		case 0x15:  // MCIEB (W)
			if (IsWrite) {
				y->MCIEB = (y->MCIEB & ~mask) | ((DBV << shift) & mask & 0x7FF);
				scspRecalcMainInt(y);
			} else {
				DBV = 0;
			}
			break;
		case 0x16:  // MCIPD (R) (writing b5=1 sets it; 0 has no apparent effect)
			if (IsWrite) {
				y->MCIPD |= ((DBV << shift) & mask & 0x020);
				scspRecalcMainInt(y);
			} else {
				DBV = (y->MCIPD & mask) >> shift;
			}
			break;
		case 0x17:  // MCIRE (W)
			if (IsWrite) {
				y->MCIPD &= ~((DBV << shift) & mask);
				scspRecalcMainInt(y);
			} else {
				DBV = 0;
			}
			break;
		default:
			if (!IsWrite) {
				DBV = 0;
			}
			break;
		}
		goto Done;
	}

	if (A >= 0x600 && A <= 0x67F) {
		// Sound stack data
		scspRw16(y->SoundStack, A & 0x7F, size, IsWrite, &DBV);
		goto Done;
	}

	if (A >= 0x700 && A <= 0x77F) {
		// DSP coefficients
		const unsigned index = (A & 0x7F) >> 1;
		unsigned mask = 0xFFFF;
		unsigned shift = 0;
		if (size == 1) {
			shift = ((A & 1) ^ 1) << 3;
			mask = 0xFF << shift;
		}
		if (IsWrite) {
			y->DSP.COEF[index] = (((y->DSP.COEF[index] << 3) & ~mask) | ((DBV << shift) & mask)) >> 3;
		} else {
			DBV = ((y->DSP.COEF[index] << 3) & mask) >> shift;
		}
		goto Done;
	}

	if (A >= 0x780 && A <= 0x7BF) {
		// DSP memory addresses
		scspRw16(y->DSP.MADRS, A & 0x3F, size, IsWrite, &DBV);
		goto Done;
	}

	if (A >= 0x800 && A <= 0xBFF) {
		// DSP microprogram
		scspRw64(y->DSP.MPROG, A & 0x3FF, size, IsWrite, &DBV);
		if (IsWrite) {
			y->DSP.MPROG_Dirty = true;
		}
		goto Done;
	}

	if ((A >= 0xC00 && A <= 0xDFF) || (A >= 0xE00 && A <= 0xE7F) || (A >= 0xE80 && A <= 0xEBF)) {
		// DSP work buffer (TEMP), memory read stack (MEMS), mix stack (MIXS)
		uint32_t* arr;
		unsigned index;
		unsigned shift;
		unsigned lowmask;
		if (A < 0xE00) {
			arr = y->DSP.TEMP;
			index = (A & 0x1FF) >> 2;
			shift = (A & 2) ? 8 : 0;
			lowmask = 0xFF;
		} else if (A < 0xE80) {
			arr = y->DSP.MEMS;
			index = (A & 0x7F) >> 2;
			shift = (A & 2) ? 8 : 0;
			lowmask = 0xFF;
		} else {
			arr = y->DSP.MIXS;
			index = (A & 0x3F) >> 2;
			shift = (A & 2) ? 4 : 0;
			lowmask = 0x0F;
		}
		unsigned mask;
		if (size == 1) {
			shift += ((A & 1) ^ 1) << 3;
			mask = 0xFF << shift;
		} else {
			mask = 0xFFFF << shift;
		}
		if (!(A & 2)) {
			mask &= lowmask;
		}
		if (IsWrite) {
			arr[index] = (arr[index] & ~mask) | ((DBV << shift) & mask & 0xFFFFFF);
		} else {
			DBV = (arr[index] & mask) >> shift;
		}
		goto Done;
	}

	if (A >= 0xEC0 && A <= 0xEDF) {
		scspRw16(y->DSP.EFREG, A & 0x1F, size, IsWrite, &DBV);
		goto Done;
	}

	if (A >= 0xEE0 && A <= 0xEE3) {
		if (!IsWrite) {
			scspRw16(y->EXTS, A & 0x3, size, false, &DBV);
		}
		goto Done;
	}

	if (!IsWrite) {
		DBV = 0;
	}
Done:
	if (!IsWrite) {
		*DBVp = DBV;
	}
}

// The gate bit only forces the value to 0; the read still seems to happen (Mednafen).
static NO_INLINE void scspRunDMA(struct Scsp* y)
{
	if (!y->DMA_Execute) {
		return;
	}
	uint32_t length = y->DTLG;
	uint32_t mem_addr = y->DMEA;
	uint32_t reg_addr = y->DRGA;
	bool dir = y->DMA_Direction;
	bool gate = y->DMA_Gate;
	while (length) {
		if (dir) {
			uint32_t tmp;
			scspRW(y, 0x100000 | (reg_addr << 1), &tmp, 2, false);
			if (gate) {
				tmp = 0;
			}
			if (LIKELY(mem_addr < 0x40000)) {
				y->RAM[mem_addr] = tmp;
			}
		} else {
			uint32_t tmp = y->RAM[mem_addr];
			if (gate) {
				tmp = 0;
			}
			scspRW(y, 0x100000 | (reg_addr << 1), &tmp, 2, true);
		}
		reg_addr = (reg_addr + 1) & 0x000007FF;
		mem_addr = (mem_addr + 1) & 0x0007FFFF;
		length = length - 1;
	}
	y->DMA_Execute = false;
	y->SCIPD |= 0x10;
	y->MCIPD |= 0x10;
	scspRecalcSoundInt(y);
	scspRecalcMainInt(y);
}

static INLINE void scspRunEG(struct ScspSlot* s, const unsigned key_eg_scale, const uint32_t sc, const uint32_t scxc)
{
	const uint32_t EnvLevelCache = s->EnvLevel;
	const unsigned ERateNoScale = s->EnvRates[s->EnvPhase];
	const unsigned ERate = SCSP_MIN(0x1Fu, key_eg_scale + ERateNoScale);
	const unsigned ERateWBT = (0x18 - SCSP_MIN(0x18u, ERate)) >> 1;
	const bool ShiftAdj = (ERate < 0x18) & ERate;
	bool ClockEG;
	// With SampleCounter instead of SampleCounterXC: with ShiftAdj 0, a 1 at bit ERateWBT and lower
	// bits 0 (bit 0 must be 0 when ERateWBT is 0); with ShiftAdj 1, a 1 at bit ERateWBT + 1 or + 2 and
	// lower bits 0 (Mednafen).
	ClockEG = ((scxc | (scxc >> ShiftAdj)) >> (ERateWBT + ShiftAdj)) & (bool) ERateNoScale;
	if (s->EnvPhase == SCSP_ENV_ATTACK && (ERateNoScale + key_eg_scale) >= 0x20) {
		ClockEG = false;
	}
	if (ClockEG) {
		const int32_t inc_base = (s->EnvPhase == SCSP_ENV_ATTACK) ? (int32_t) ~EnvLevelCache : 16;
		const unsigned ermaxo = SCSP_MAX(0x18u, SCSP_MIN(0x1Eu, ERate));
		const uint32_t srac = ((0x20 - ermaxo) >> 1) + (ermaxo & 1 & (sc >> (ERateWBT + 1)));
		int32_t NewEnvLevel = EnvLevelCache + (inc_base >> srac);
		if (NewEnvLevel > 0x3FF) {
			NewEnvLevel = 0x3FF;
		}
		if (NewEnvLevel < 0) {
			NewEnvLevel = 0;
		}
		s->EnvLevel = NewEnvLevel;
	}
	// EnvLevelCache rather than s->EnvLevel here on purpose (Mednafen).
	if (s->EnvPhase == SCSP_ENV_DECAY1) {
		if ((EnvLevelCache >> 5) == s->DecayLevel) {
			s->EnvPhase = SCSP_ENV_DECAY2;
		}
	} else if (s->EnvPhase == SCSP_ENV_ATTACK) {
		if ((s->AttackLoopLink && s->InLoop) || (!s->AttackLoopLink && EnvLevelCache == 0)) {
			s->EnvPhase = SCSP_ENV_DECAY1;
		}
	}
}

// LFSR handled with care, or noise-ALFO-modulated noise's volume is off or biased (Mednafen).
static INLINE uint8_t scspGetALFO(struct Scsp* y, struct ScspSlot* s)
{
	uint8_t ret;
	switch (s->ALFOWaveform) {
	default:
	case 0:  // Saw
		ret = s->LFOCounter & ~1;
		break;
	case 1:  // Square
		ret = ((int8_t) s->LFOCounter >> 7) & ~1;
		break;
	case 2:  // Triangle
		ret = (unsigned) (s->LFOCounter ^ ((int8_t) s->LFOCounter >> 7)) << 1;
		break;
	case 3:  // Noise
		ret = y->LFSR & ~1;
		break;
	}
	ret >>= (7 - s->ALFOModLevel);
	if (!s->ALFOModLevel) {
		ret = 0;
	}
	return ret;
}

static INLINE int scspGetPLFO(struct Scsp* y, struct ScspSlot* s)
{
	int ret;
	switch (s->PLFOWaveform) {
	default:
	case 0:  // Saw
		ret = (int8_t) (s->LFOCounter & ~1);
		break;
	case 1:  // Square
		ret = (int8_t) ((s->LFOCounter & 0x80) ? 0x80 : 0x7E);
		break;
	case 2:  // Triangle
		ret = (int8_t) (((s->LFOCounter & 0x3F) ^ ((s->LFOCounter & 0x40) ? 0x3F : 0x00) ^ ((s->LFOCounter & 0x80) ? 0x7F : 0x00)) << 1);
		break;
	case 3:  // Noise
		ret = (int8_t) (y->LFSR & ~1);
		break;
	}
	ret >>= (7 - s->PLFOModLevel);
	if (!s->PLFOModLevel) {
		ret = 0;
	}
	ret = ((0x40 ^ (s->FreqNum >> 4)) * ret) >> 6;
	return ret;
}

static INLINE void scspRunLFO(struct ScspSlot* s)
{
	s->LFOTimeCounter--;
	if (!s->LFOTimeCounter) {
		s->LFOCounter++;
		s->LFOTimeCounter = (((8 - (s->LFOFreq & 0x3)) << 7) >> (s->LFOFreq >> 2)) - 4;
	}
	if (s->LFOReset) {
		s->LFOCounter = 0;
	}
}

static INLINE uint32_t scspDspfloatToInt(const uint16_t inv)
{
	const uint32_t sign_xor = (int32_t) ((uint32_t) (inv & 0x8000) << 16) >> 1;
	const uint32_t exp = (inv >> 11) & 0xF;
	uint32_t ret;
	ret = inv & 0x7FF;
	if (exp < 12) {
		ret |= 0x800;
	}
	ret <<= 11 + 8;
	ret ^= sign_xor;
	ret = (int32_t) ret >> (8 + SCSP_MIN(11u, exp));
	return ret & 0xFFFFFF;
}

static INLINE uint32_t scspIntToDspfloat(const uint32_t inv)
{
	const uint32_t invsl8 = inv << 8;
	const uint32_t sign_xor = (int32_t) invsl8 >> 31;
	uint32_t exp, shift;
	uint32_t ret;
	exp = __builtin_clz(((invsl8 ^ sign_xor) << 1) | (1 << 19));
	shift = exp - (bool) (exp == 12);
	ret = (int32_t) invsl8 >> (19 - shift);
	ret &= 0x87FF;
	ret |= exp << 11;
	return ret;
}

// Mednafen's notes on the instruction fields: bit 0 NXADDR; 1 ADRGB; 2-6 MASA; 8 NOFL (no float
// conversion, a shift by 8; with MRT=1 or MWT=1); 9-14 CRA; 16 BSEL; 17 ZERO; 18 NEGB (no effect with
// ZERO=1); 19 YRL; 20 SHFT0; 21 SHFT1; 22 FRCL; 23 ADRL; 24-27 EWA; 28 EWT; 29 MRT; 30 MWT; 31 TABLE;
// 32-36 IWA; 37 IWT; 38-43 IRA (0x00-0x1F MEMS, 0x20-0x2F MIXS); 45-46 YSEL; 47 XSEL; 48-54 TWA; 55
// TWT (all 128 steps can freeze a CPU accessing TEMP); 56-62 TRA.
// The program's steps decoded (from MPROG when MPROG_Dirty; not saved, rebuilt after a state load).


static void scspDSPDecode(struct Scsp* y)
{
	for (unsigned step = 0; step < 0x80; step++) {
		const uint64_t instr = y->DSP.MPROG[step];
		struct ScspDspOp* o = &y->DspOps[step];
		const bool SHFT0 = (instr >> 20) & 1;
		const bool SHFT1 = (instr >> 21) & 1;
		o->NXADDR = (instr >> 0) & 1;
		o->ADRGB = (instr >> 1) & 1;
		o->MASA = (instr >> 2) & 0x1F;
		o->NOFL = (instr >> 8) & 1;
		o->CRA = (instr >> 9) & 0x3F;
		o->BSEL = (instr >> 16) & 1;
		o->ZMASK = ((instr >> 17) & 1) ? 0 : ~0u;
		o->NEG = ((instr >> 18) & 1) ? ~0u : 0;
		o->YRL = (instr >> 19) & 1;
		o->SHIFT = SHFT0 ^ SHFT1;
		o->SAT = !SHFT1;
		o->FSEL = SHFT0 & SHFT1;
		o->FRCL = (instr >> 22) & 1;
		o->ADRL = (instr >> 23) & 1;
		o->EWA = (instr >> 24) & 0x0F;
		o->EWT = (instr >> 28) & 1;
		o->MRT = (instr >> 29) & 1;
		o->MWT = (instr >> 30) & 1;
		o->TABLE = (instr >> 31) & 1;
		o->IWA = (instr >> 32) & 0x1F;
		o->IWT = (instr >> 37) & 1;
		o->IRA = (instr >> 38) & 0x3F;
		o->YSEL = (instr >> 45) & 0x03;
		o->XSEL = (instr >> 47) & 1;
		o->TWA = (instr >> 48) & 0x7F;
		o->TWT = (instr >> 55) & 1;
		o->TRA = (instr >> 56) & 0x7F;
	}
}

// The DSP's registers that every step reads or writes, kept in a copy of their own while a sample's
// steps run (in the host's registers, mostly), with the same types so that each assignment
// truncates as it does in y->DSP.
struct ScspDspRegs {
	uint32_t INPUTS, SFT_REG, Y_REG, RWAddr, ReadValue;
	uint16_t FRC_REG, ADRS_REG, WriteValue;
	bool WritePending;
	uint8_t ReadPending;
};

static inline __attribute__((always_inline)) void scspDSPStep(struct Scsp* y, struct ScspDspRegs* r,
	const unsigned step)
{
	{
		const struct ScspDspOp* const o = &y->DspOps[step];
		// The flags straight from the instruction (scspDSPDecode's fields come from it alone), each
		// one bit test.
		const uint64_t b = y->DSP.MPROG[step];
		const unsigned IRA = o->IRA;
		const unsigned TEMPWriteAddr = (o->TWA + y->DSP.MDEC_CT) & 0x7F;
		const unsigned TEMPReadAddr = (o->TRA + y->DSP.MDEC_CT) & 0x7F;

		if (IRA & 0x20) {
			if (IRA & 0x10) {
				if (!(IRA & 0xE)) {
					r->INPUTS = y->EXTS[IRA & 0x1] << 8;
				}
			} else {
				r->INPUTS = y->DSP.MIXS[IRA & 0xF] << 4;
			}
		} else {
			r->INPUTS = y->DSP.MEMS[IRA & 0x1F];
		}

		const int32_t INPUTS = scspSignXToS32(24, r->INPUTS);
		// Y_SEL's input, from before YRL latches INPUTS.
		uint16_t Y_SEL_Input;
		switch (o->YSEL) {
		case 0:
			Y_SEL_Input = r->FRC_REG;
			break;
		case 1:
			Y_SEL_Input = y->DSP.COEF[o->CRA];
			break;
		case 2:
			Y_SEL_Input = (r->Y_REG >> 11) & 0x1FFF;
			break;
		default:
			Y_SEL_Input = (r->Y_REG >> 4) & 0x0FFF;
			break;
		}
		if ((b >> 19 & 1)) {
			r->Y_REG = INPUTS & 0xFFFFFF;
		}
		int32_t ShifterOutput = (uint32_t) scspSignXToS32(26, r->SFT_REG) << o->SHIFT;
		if (!(b >> 21 & 1)) {
			if (ShifterOutput > 0x7FFFFF) {
				ShifterOutput = 0x7FFFFF;
			} else if (ShifterOutput < -0x800000) {
				ShifterOutput = 0x800000;
			}
		}
		ShifterOutput &= 0xFFFFFF;
		if ((b >> 22 & 1)) {
			const unsigned F_SEL_Inputs[2] = { (unsigned) (ShifterOutput >> 11), (unsigned) (ShifterOutput & 0xFFF) };
			r->FRC_REG = F_SEL_Inputs[o->FSEL];
		}
		{
			const int32_t TEMP = scspSignXToS32(24, y->DSP.TEMP[TEMPReadAddr]);
			const uint32_t SGA_Inputs[2] = { (uint32_t) TEMP, r->SFT_REG };
			const int32_t X_SEL_Inputs[2] = { TEMP, INPUTS };
			const uint32_t Product = ((int64_t) scspSignXToS32(13, Y_SEL_Input) * X_SEL_Inputs[o->XSEL]) >> 12;
			const uint32_t SGAOutput = ((SGA_Inputs[o->BSEL] ^ o->NEG) - o->NEG) & o->ZMASK;
			r->SFT_REG = (Product + SGAOutput) & 0x3FFFFFF;
		}
		if ((b >> 28 & 1)) {
			y->DSP.EFREG[o->EWA] = (ShifterOutput >> 8);
		}
		if ((b >> 55 & 1)) {
			y->DSP.TEMP[TEMPWriteAddr] = ShifterOutput;
		}
		if ((b >> 37 & 1)) {
			y->DSP.MEMS[o->IWA] = r->ReadValue;
		}
		if (r->ReadPending) {
			uint16_t tmp = y->RAM[r->RWAddr];
			r->ReadValue = (r->ReadPending == 2) ? (uint32_t) (tmp << 8) : scspDspfloatToInt(tmp);
			r->ReadPending = false;
		} else if (r->WritePending) {
			if (!(r->RWAddr & 0x40000)) {
				y->RAM[r->RWAddr] = r->WriteValue;
			}
			r->WritePending = false;
		}
		{
			uint16_t addr;
			addr = y->DSP.MADRS[o->MASA];
			addr += o->NXADDR;
			if ((b >> 1 & 1)) {
				addr += scspSignXToS32(12, r->ADRS_REG);
			}
			if (!(b >> 31 & 1)) {
				addr += y->DSP.MDEC_CT;
				addr &= (0x2000 << y->RBL) - 1;
			}
			r->RWAddr = (addr + (y->RBP << 12)) & 0x7FFFF;
			if ((b >> 29 & 1)) {
				r->ReadPending = 1 + o->NOFL;
			}
			if ((b >> 30 & 1)) {
				r->WritePending = true;
				r->WriteValue = o->NOFL ? (uint32_t) (ShifterOutput >> 8) : scspIntToDspfloat(ShifterOutput);
			}
		}
		if ((b >> 23 & 1)) {
			// INPUTS is sign-extended above.
			const uint16_t A_SEL_Inputs[2] = { (uint16_t) ((INPUTS >> 16) & 0xFFF), (uint16_t) (ShifterOutput >> 12) };
			r->ADRS_REG = A_SEL_Inputs[o->FSEL];
		}
	}
}

#include "scspdspjit.inc"

// An all-zero instruction only sets INPUTS, SFT_REG and RWAddr, which the next step sets again, and
// finishes a pending memory read or write. So after the last nonzero instruction the first zero step
// and step 127 leave the DSP as all the zero steps would.
static INLINE void scspRunDSP(struct Scsp* y)
{
	if (UNLIKELY(y->DSP.MPROG_Dirty)) {
		unsigned len = 128;
		while (len && !y->DSP.MPROG[len - 1]) {
			len--;
		}
		y->DSP.Len = len;
		y->DSP.MPROG_Dirty = false;
		scspDSPDecode(y);
#if SCSP_DSP_JIT
		sdjProgramDecoded(y);
#endif
	}
#if SCSP_DSP_JIT
	const ScspDspCode code = sdjCode(y);
	if (LIKELY(code != NULL)) {
		code(y);
	} else
#endif
	{
		struct ScspDspRegs r = {
			y->DSP.INPUTS, y->DSP.SFT_REG, y->DSP.Y_REG, y->DSP.RWAddr, y->DSP.ReadValue,
			y->DSP.FRC_REG, y->DSP.ADRS_REG, y->DSP.WriteValue, y->DSP.WritePending, y->DSP.ReadPending,
		};
		const unsigned len = y->DSP.Len;
		for (unsigned step = 0; step < len; step++) {
			scspDSPStep(y, &r, step);
		}
		if (len < 128) {
			scspDSPStep(y, &r, len);
			if (len < 127) {
				scspDSPStep(y, &r, 127);
			}
		}
		y->DSP.INPUTS = r.INPUTS;
		y->DSP.SFT_REG = r.SFT_REG;
		y->DSP.Y_REG = r.Y_REG;
		y->DSP.RWAddr = r.RWAddr;
		y->DSP.ReadValue = r.ReadValue;
		y->DSP.FRC_REG = r.FRC_REG;
		y->DSP.ADRS_REG = r.ADRS_REG;
		y->DSP.WriteValue = r.WriteValue;
		y->DSP.WritePending = r.WritePending;
		y->DSP.ReadPending = r.ReadPending;
	}
	if (!y->DSP.MDEC_CT) {
		y->DSP.MDEC_CT = (0x2000 << y->RBL);
	}
	y->DSP.MDEC_CT--;
}

static INLINE void scspRunSample(struct Scsp* y, int16_t* outlr)
{
	const uint32_t SampleCounter = y->GlobalCounter >> 5;
	const uint32_t SampleCounterXC = (SampleCounter ^ (SampleCounter - 1)) & (SampleCounter ^ 1);
	int32_t out_accum[2] = { 0, 0 };

	scspMidiRun(y);
	for (unsigned i = 0; i < 3; i++) {
		__typeof__(y->Timers[0])* t = &y->Timers[i];
		const bool DoClock = !(SampleCounter & ((1u << t->Control) - 1));
		if (DoClock) {
			if (t->Reload >= 0) {
				t->Counter = t->Reload;
				t->Reload = -1;
			} else {
				t->Counter++;
			}
			if (t->Counter == 0xFF) {
				y->SCIPD |= 0x40 << i;
				y->MCIPD |= 0x40 << i;
			}
		}
	}
	y->SCIPD |= 0x400;
	y->MCIPD |= 0x400;
	scspRecalcSoundInt(y);
	scspRecalcMainInt(y);

	scspRunDSP(y);
	for (unsigned i = 0; i < 0x10; i++) {
		y->DSP.MIXS[i] = 0;
	}

	if (UNLIKELY(y->KeyExecute)) {
		y->QuietSlots = 0;
	}
	for (unsigned slot = 0; slot < 32; slot++) {
		struct ScspSlot* s = &y->Slots[slot];
		unsigned key_eg_scale;
		if (LIKELY(y->QuietSlots >> slot & 1)) {
			continue;
		}
		const uint16_t wasAddr = s->CurrentAddr;
		const bool wasInLoop = s->InLoop, wasLoopSub = s->LoopSub;
		s->WFAllowAccess &= (s->EnvLevel < 0x3C0 || s->EGBypass);
		if (s->KRS == 0xF) {
			key_eg_scale = 0x00;
		} else {
			key_eg_scale = SCSP_MAX(0x00, SCSP_MIN(0x0F, s->KRS + (s->Octave ^ 0x8) - 0x8));
		}
		scspRunEG(s, key_eg_scale, SampleCounter, SampleCounterXC);
		if (y->KeyExecute && (s->EnvPhase == SCSP_ENV_RELEASE) == s->KeyBit) {
			if (s->KeyBit) {
				s->PhaseWhacker = 0;
				s->CurrentAddr = 0;
				s->InLoop = false;
				s->LoopSub = false;
				s->WFAllowAccess = true;
				s->EnvPhase = SCSP_ENV_ATTACK;
				if ((s->EnvRates[SCSP_ENV_ATTACK] + key_eg_scale) >= 0x20) {
					s->EnvLevel = 0x000;
				} else {
					s->EnvLevel = 0x280;
				}
			} else {
				s->EnvPhase = SCSP_ENV_RELEASE;
			}
		}
		if (!s->InLoop) {
			if ((uint16_t) (s->CurrentAddr + 1) > s->LoopStart) {
				if (s->LoopMode == 2) {
					s->CurrentAddr += -(s->LoopStart + s->LoopEnd);
					s->LoopSub = true;
				}
				s->InLoop = true;
			}
		} else {
			const uint16_t ca = 1 + (s->LoopSub ? ~s->CurrentAddr : s->CurrentAddr);
			const uint16_t comp = (s->LoopSub && (s->LoopMode & 0x2)) ? s->LoopStart : s->LoopEnd;
			if (s->LoopSub ^ (ca > comp)) {
				if (s->LoopMode == 0) {
					s->WFAllowAccess = false;
				}
				if (s->LoopMode == 3) {
					s->LoopSub = !s->LoopSub;
					if (s->LoopSub) {
						s->CurrentAddr -= s->LoopEnd << 1;
					} else {
						s->CurrentAddr += s->LoopStart << 1;
					}
				} else {
					if (s->LoopSub && !(s->LoopMode & 0x2)) {
						s->CurrentAddr += s->LoopEnd - s->LoopStart;
					} else {
						s->CurrentAddr += s->LoopStart - s->LoopEnd;
					}
				}
			}
		}
		if (s->EnvPhase == SCSP_ENV_RELEASE && s->EnvLevel == 0x3FF && !s->WFAllowAccess && !s->SoundDirect && !s->EGBypass
			&& s->CurrentAddr == wasAddr && s->InLoop == wasInLoop && s->LoopSub == wasLoopSub) {
			y->QuietSlots |= 1u << slot;
		}
	}

	for (unsigned slot = 0; slot < 32; slot++) {
		struct ScspSlot* s = &y->Slots[slot];
		uint32_t mdata = 0;
		uint16_t sample = 0;
		if (s->SourceControl == 1) {
			sample = y->LFSR << 8;
		}
		// For the zero and noise cases only; waveforms need it before interpolation.
		sample ^= s->SBXOR;
		if (LIKELY(y->QuietSlots >> slot & 1)) {
			// (What the volume's shift by 22 leaves of it.)
			sample = (int16_t) sample >> 15;
			scspRunLFO(s);
			y->LFSR = (y->LFSR >> 1) | (((y->LFSR >> 5) ^ y->LFSR) & 1) << 16;
			mdata = (SCSP_ENV_RELEASE << 5) | (0x3FF >> 5);
			goto mixed;
		}
		if (s->WFAllowAccess) {
			uint32_t modalizer_int[2];
			uint32_t tmppw = s->PhaseWhacker;
			uint16_t tmpa = s->CurrentAddr;
			if (s->LoopSub) {
				tmppw = ~tmppw;
				tmpa = ~tmpa;
			}
			mdata |= ((tmpa >> 12) << 7);
			uint32_t sia;
			int16_t s0, s1;
			{
				// Mednafen TODO/FIXME: the slot 31->0 FM interpolation case with reverse looping needs
				// sub-sample timing.
				struct ScspSlot* ns = &y->Slots[(slot + 1) & 0x1F];
				uint32_t modalizer;
				uint32_t ns_sia;
				modalizer = (int16_t) y->SoundStack[(y->GlobalCounter + s->ModInputX) & 0x3F];
				modalizer += (int16_t) y->SoundStack[(y->GlobalCounter + s->ModInputY) & 0x3F];
				modalizer = ((modalizer << 6) >> (0x10 - s->ModLevel)) & ~1u;
				if (s->ModLevel <= 0x04) {
					modalizer = 0;
				}
				sia = modalizer + ((tmppw >> (14 - 6)) & 0x3F);
				ns_sia = modalizer + (((ns->PhaseWhacker >> (14 - 6)) ^ (ns->LoopSub ? 0x3F : 0x00)) & 0x3F);
				modalizer_int[0] = scspSignXToS32(11, sia >> 6);
				modalizer_int[1] = scspSignXToS32(11, ns_sia >> 6);
				sia &= 0x3F;
			}
			if (s->WF8Bit) {
				const uint32_t addr0 = (s->StartAddr + ((modalizer_int[0] + (uint16_t) (tmpa + 0)) & s->ShortWaveMask)) & 0xFFFFF;
				const uint32_t addr1 = (s->StartAddr + ((modalizer_int[1] + (uint16_t) (tmpa + 1)) & s->ShortWaveMask)) & 0xFFFFF;
				s0 = scspRamByte(y->RAM, addr0) << 8;
				s1 = scspRamByte(y->RAM, addr1) << 8;
			} else {
				s0 = y->RAM[((s->StartAddr >> 1) + ((modalizer_int[0] + (uint16_t) (tmpa + 0)) & s->ShortWaveMask)) & 0x7FFFF];
				s1 = y->RAM[((s->StartAddr >> 1) + ((modalizer_int[1] + (uint16_t) (tmpa + 1)) & s->ShortWaveMask)) & 0x7FFFF];
			}
			s0 ^= s->SBXOR;
			s1 ^= s->SBXOR;
			if (s->SourceControl == 0) {
				sample = ((s0 * (0x40 - (int32_t) sia)) + (s1 * (int32_t) sia)) >> 6;
			}
			s->PhaseWhacker += (((0x400 ^ s->FreqNum) + scspGetPLFO(y, s)) << (s->Octave ^ 0x8)) >> 4;
			s->CurrentAddr += s->PhaseWhacker >> 14;
			s->PhaseWhacker &= (1u << 14) - 1;
		}
		scspRunLFO(s);  // Between PLFO and ALFO fetching
		// LFSR clocked between sample fetching and ALFO fetching.
		y->LFSR = (y->LFSR >> 1) | (((y->LFSR >> 5) ^ y->LFSR) & 1) << 16;
		{
			int32_t vlevel = ((s->EnvPhase == SCSP_ENV_ATTACK && s->AttackHold) || s->EGBypass) ? 0 : (int32_t) s->EnvLevel;
			mdata |= (s->EnvPhase << 5) | (vlevel >> 5);
			if (!s->SoundDirect) {
				vlevel += s->TotalLevel << 2;
				vlevel += scspGetALFO(y, s);
				if (vlevel > 0x3FF) {
					vlevel = 0x3FF;
				}
				sample = ((int16_t) sample * ((vlevel & 0x3F) ^ 0x7F)) >> ((vlevel >> 6) + 7);
			}
		}
	mixed:
		if (!y->Slots[(y->GlobalCounter - 4) & 0x1F].StackWriteInhibit) {
			y->SoundStack[(y->GlobalCounter - 4) & 0x3F] = y->SoundStackDelayer[3];
		}
		y->SoundStackDelayer[3] = y->SoundStackDelayer[2];
		y->SoundStackDelayer[2] = y->SoundStackDelayer[1];
		y->SoundStackDelayer[1] = y->SoundStackDelayer[0];
		y->SoundStackDelayer[0] = sample;
		if (y->SlotMonitorWhich == slot) {
			y->SlotMonitorData = mdata;
		}
		if (s->ToDSPLevel) {
			y->DSP.MIXS[s->ToDSPSelect] = (y->DSP.MIXS[s->ToDSPSelect] + (((uint32_t) (int16_t) sample << 4) >> (7 - s->ToDSPLevel))) & 0xFFFFF;
		}
		out_accum[0] += ((int16_t) sample * s->DirectVolume[0]) >> 14;
		out_accum[1] += ((int16_t) sample * s->DirectVolume[1]) >> 14;
		{
			const uint16_t eff_sample = (slot & 0x10) ? ((slot & 0xE) ? 0 : y->EXTS[slot & 0x1]) : y->DSP.EFREG[slot];
			out_accum[0] += ((int16_t) eff_sample * s->EffectVolume[0]) >> 14;
			out_accum[1] += ((int16_t) eff_sample * s->EffectVolume[1]) >> 14;
		}
		y->GlobalCounter++;
	}
	y->KeyExecute = false;
	out_accum[0] = (out_accum[0] * y->MasterVolume) >> 8;
	out_accum[1] = (out_accum[1] * y->MasterVolume) >> 8;
	out_accum[0] = SCSP_MIN(32767, SCSP_MAX(-32768, out_accum[0]));
	out_accum[1] = SCSP_MIN(32767, SCSP_MAX(-32768, out_accum[1]));
	if (SCSP_DAC18_SHIFT && y->DAC18bit) {
		// Doesn't seem to improve precision (Mednafen).
		out_accum[0] = (uint32_t) out_accum[0] << 2;
		out_accum[1] = (uint32_t) out_accum[1] << 2;
	}
	outlr[0] = out_accum[0];
	outlr[1] = out_accum[1];
}

// ---- The sound CPU's bus and the sound timing (sound.cpp)

// ---- What a machine calls

static void SCSP_NAME(Reset)(struct Scsp* y, bool powering_up)
{
	scspReset(y, powering_up);
}

static INLINE void SCSP_NAME(Rw)(struct Scsp* y, uint32_t A, uint32_t* DBVp, unsigned size, bool IsWrite)
{
	scspRW(y, A, DBVp, size, IsWrite);
}

static INLINE void SCSP_NAME(Sample)(struct Scsp* y, int16_t* outlr)
{
	scspRunSample(y, outlr);
}

static void SCSP_NAME(MidiIn)(struct Scsp* y, uint8_t V)
{
	if (y->MIDI.InputCount == 4) {
		y->MIDI.Flags |= SCSP_MIDIF_INPUT_OFLOW;  // (the byte is lost)
		return;
	}
	y->MIDI.InputFIFO[y->MIDI.InputWP] = V;
	y->MIDI.InputWP = (y->MIDI.InputWP + 1) & 0x3;
	y->MIDI.InputCount++;
	y->MIDI.Flags &= ~SCSP_MIDIF_INPUT_EMPTY;
	if (y->MIDI.InputCount == 4) {
		y->MIDI.Flags |= SCSP_MIDIF_INPUT_FULL;
	}
	y->SCIPD |= 0x008;
	y->MCIPD |= 0x008;
	scspRecalcSoundInt(y);
	scspRecalcMainInt(y);
}

static void SCSP_NAME(Loaded)(struct Scsp* y)
{
	y->QuietSlots = 0;
	for (unsigned i = 0; i < 32; i++) {
		y->Slots[i].EnvLevel &= 0x3FF;
		y->Slots[i].EnvPhase &= 0x3;
		y->Slots[i].ToDSPSelect &= 0xF;
		y->Slots[i].ToDSPLevel &= 0x7;
	}
	y->SlotMonitorWhich &= 0x1F;
	y->MIDI.InputRP &= 0x3;
	y->MIDI.InputWP &= 0x3;
	y->MIDI.OutputRP &= 0x3;
	y->MIDI.OutputWP &= 0x3;
	y->DMEA &= 0x7FFFF;
	y->DRGA &= 0x7FF;
	y->DTLG &= 0x7FF;
	y->RBP &= 0x7F;
	y->RBL &= 0x3;
	y->DSP.RWAddr &= 0x7FFFF;
	y->DSP.MPROG_Dirty = true;
	scspRecalcSoundInt(y);
	scspRecalcMainInt(y);
}
