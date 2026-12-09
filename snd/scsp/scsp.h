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
#ifndef ARQULATORS_SCSP_H
#define ARQULATORS_SCSP_H
#include <stdbool.h>
#include <stdint.h>
// Yamaha's YMF292, Sega's SCSP (Saturn Custom Sound Processor): 32 slots of PCM and FM over 512 KB of
// sound RAM, its DSP, timers, interrupts, DMA and MIDI ports. Its state; its steps are in scsp.inc,
// which each machine includes with its prefix and hooks defined (scsp.inc lists them). For the Saturn,
// the ST-V and Model 2's 2A-CRX and 2B-CRX boards.
//
// Mednafen's TODOs: relative timing of timers, LFO, EG and the DSP ring buffer; open bus in the audio
// when a slot ends by loop end with the 68K running; MIDI hookup (here: bytes in, and out as each starts);
// proper reset state; Mem4Mb; DSP corner cases of MRT/MWT/IWT.
enum {
	SCSP_ENV_ATTACK = 0,
	SCSP_ENV_DECAY1 = 1,
	SCSP_ENV_DECAY2 = 2,
	SCSP_ENV_RELEASE = 3,
};

struct ScspSlot {
	uint32_t StartAddr;  // 20 bits, memory address
	uint16_t LoopStart;  // 16 bits, in samples
	uint16_t LoopEnd;    // 16 bits, in samples
	bool KeyBit;
	bool WF8Bit;
	uint8_t LoopMode;
	uint8_t SourceControl;
	uint16_t SBXOR;
	uint8_t EnvRates[4];
	bool AttackHold;
	bool AttackLoopLink;
	uint8_t DecayLevel;
	uint8_t KRS;
	uint8_t TotalLevel;
	bool EGBypass;           // EG output forced to 0 (no attenuation); TL and ALFO still apply
	bool SoundDirect;        // EG, TL and ALFO volume control bypassed
	bool StackWriteInhibit;
	uint8_t ModLevel;
	uint8_t ModInputX;
	uint8_t ModInputY;
	uint8_t Octave;
	uint16_t FreqNum;
	uint8_t ALFOModLevel;
	uint8_t ALFOWaveform;
	uint8_t PLFOModLevel;
	uint8_t PLFOWaveform;
	uint8_t LFOFreq;
	bool LFOReset;
	uint8_t ToDSPSelect;
	uint8_t ToDSPLevel;
	int16_t DirectVolume[2];  // 1.14 fixed point, from DISDL and DIPAN
	int16_t EffectVolume[2];  // 1.14 fixed point, from EFSDL and EFPAN
	uint32_t ShortWaveMask;
	bool ShortWave;
	uint16_t CurrentAddr;
	uint32_t PhaseWhacker;
	bool InLoop;
	bool LoopSub;
	bool WFAllowAccess;
	uint8_t EnvPhase;   // SCSP_ENV_*
	uint32_t EnvLevel;  // 0 ... 0x3FF
	uint8_t LFOCounter;
	uint16_t LFOTimeCounter;
};

// A DSP step, decoded (from MPROG, when it's written)
struct ScspDspOp {
	uint8_t IRA, CRA, YSEL, XSEL, BSEL;
	uint8_t SHIFT;  // SHFT0 ^ SHFT1
	uint8_t SAT;    // !SHFT1
	uint8_t FSEL;   // SHFT0 & SHFT1, F_SEL's and A_SEL's input
	uint8_t YRL, FRCL, EWT, TWT, IWT, MRT, MWT, ADRL, NOFL, TABLE, ADRGB, NXADDR;
	uint8_t EWA, IWA, TWA, TRA, MASA;
	uint32_t NEG;    // SGA's output: ((x ^ NEG) - NEG) & ZMASK (NEGB, then ZERO)
	uint32_t ZMASK;
};

struct Scsp {
	uint16_t SlotRegs[0x20][0x10];
	struct ScspSlot Slots[32];
	uint16_t EXTS[2];
	uint16_t SoundStack[0x40];
	uint16_t SoundStackDelayer[4];
	uint16_t MasterVolume;  // 1.8 fixed point, from MVOL
	uint8_t MVOL;
	bool DAC18bit;
	bool Mem4Mb;
	uint32_t SlotMonitorWhich;
	uint16_t SlotMonitorData;
	bool KeyExecute;
	uint32_t LFSR;
	uint32_t GlobalCounter;
	struct {
		uint8_t InputFIFO[4];
		uint8_t InputRP, InputWP, InputCount;
		uint8_t OutputFIFO[4];
		uint8_t OutputRP, OutputWP, OutputCount;
		uint8_t Flags;
		uint8_t SimuClockDivider;
		uint8_t TransmitBitCounter;
		uint16_t TransmitBuffer;
	} MIDI;
	uint16_t SCIEB;
	uint16_t SCIPD;
	uint16_t MCIEB;
	uint16_t MCIPD;
	uint8_t SCILV[3];
	struct {
		uint8_t Control;
		uint8_t Counter;
		int32_t Reload;
	} Timers[3];
	// DMEA, DRGA and DTLG are apparently not altered by executing DMA.
	uint32_t DMEA;
	uint16_t DRGA;
	uint16_t DTLG;
	bool DMA_Execute;
	bool DMA_Direction;
	bool DMA_Gate;
	uint8_t RBP;
	uint8_t RBL;
	struct {
		uint64_t MPROG[0x80];
		uint32_t TEMP[0x80];   // 24 bit
		uint32_t MEMS[0x20];   // 24 bit
		uint16_t COEF[64];     // 13 bit
		uint16_t MADRS[32];    // 16 bit
		uint32_t MIXS[0x10];   // 20 bit
		uint16_t EFREG[0x10];
		uint32_t INPUTS;       // 24 bit
		uint32_t SFT_REG;      // 26 bit
		uint16_t FRC_REG;      // 13 bit
		uint32_t Y_REG;        // 24 bit, latches INPUTS
		uint16_t ADRS_REG;     // 12 bit, latches A_SEL's output
		uint16_t MDEC_CT;
		uint32_t RWAddr;
		bool WritePending;
		uint16_t WriteValue;
		uint8_t ReadPending;  // 1 (NOFL=0), 2 (NOFL=1) at the time of MRT
		uint32_t ReadValue;
		bool MPROG_Dirty;
		uint8_t Len;  // steps up to the last nonzero one (when not MPROG_Dirty)
	} DSP;
	// *2: a dummy half, so the playback code needs fewer conditionals.
	uint16_t RAM[262144 * 2];

	// Kept for speed, rebuilt as needed (not part of a save state: scsp.inc's Loaded clears them):
	// the slots a sample leaves as they are (a bit each): released and fully attenuated, with no
	// waveform access, the volume controls in use, and the loop logic found to change nothing. Such a
	// slot stays so until its registers are written or it's keyed on, and its sample is 0 or -1 by its
	// sign bit alone. And the DSP's steps, decoded.
	uint32_t QuietSlots;
	struct ScspDspOp DspOps[0x80];
};
#endif
