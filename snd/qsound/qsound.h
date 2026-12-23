/* Copyright (c) superctr, Valley Bell
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * After MAME 0.289 (BSD-3-Clause), commit f34f02505e32c1993c6a782b6814232cbfc74e36:
 * src/devices/sound/qsoundhle.h (superctr, Valley Bell); see LICENSES/BSD-3-Clause-MAME.txt. */
#ifndef ARQULATORS_QSOUND_H
#define ARQULATORS_QSOUND_H

#include <stdint.h>

// Capcom's QSound chip, the DL-1425: a DSP16A whose own program plays sixteen voices of 8-bit samples and
// three of ADPCM, places each in stereo, and adds an echo. A port of MAME's high-level emulation of that
// program, for arcade boards: its state. Its steps are in qsound.inc, which each machine includes with its
// prefix, its sample ROM and the DSP's program ROM defined (qsound.inc lists the macros). Numbers and their
// widths are the DSP program's, as MAME has them.

struct QsoundVoice {
	uint16_t bank;
	int16_t address;     // the sample being played, in its bank
	uint16_t phase;      // the part of a sample past it, in 65536ths
	uint16_t rate;       // samples it moves for each of the chip's, in 4096ths
	int16_t loopLength;  // how far it goes back from its end
	int16_t end;
	int16_t volume;      // 16384 for 1
	int16_t echo;        // how much of it goes to the echo
};

struct QsoundAdpcm {
	uint16_t start, end;
	uint16_t bank;
	int16_t volume;      // taken when it starts
	uint16_t flag;       // written to start it
	int16_t playing;     // the volume it plays at, 0 once it ends
	int16_t step;        // the decoder's step size, 1 to 2000 (0 from power-on)
	uint16_t address;
};

// A FIR filter of up to 95 taps (all but the last on the inputs before this one)
struct QsoundFilter {
	uint16_t table;      // where its taps are in the DSP's ROM
	uint8_t count;       // its taps: 0, 44, 45 or 95
	uint8_t place;       // the oldest of its inputs, and where the next goes
	int16_t taps[96];    // 0 past count
	int16_t inputs[94];  // a ring of count - 1; what a longer filter left stays past it
};

struct QsoundDelay {
	int16_t delay;       // in samples, put to use when delayUpdate is written
	int16_t volume;      // 16384 for 1
	int16_t write, read;
	int16_t line[51];
	int16_t spare;
};

struct QsoundEcho {
	uint16_t end;        // where its line ends in the DSP's RAM
	int16_t feedback;
	int16_t length;
	int16_t last;
	int16_t place;
	int16_t line[1024];
};

struct Qsound {
	struct QsoundVoice voices[16];
	struct QsoundAdpcm adpcm[3];
	uint16_t pan[19];    // each voice's place in the DSP ROM's volume tables, the ADPCM voices' last
	int16_t levels[19];  // each voice's last sample (its own output fed back, for the ADPCM ones)
	struct QsoundEcho echo;
	// Left's then right's. The wet side is filtered; the dry side is only in the program's second mode.
	struct QsoundFilter wetFilter[2], dryFilter[2];
	struct QsoundDelay wet[2], dry[2];
	uint16_t state;        // which part of the DSP's program runs (enum QsoundState in qsound.inc)
	uint16_t next;         // which one runs after it
	uint16_t delayUpdate;
	uint16_t data;         // the write port's data, until its address comes
	int16_t out[2];        // the last sample, held while the program starts
	uint8_t count;         // samples of the state so far
	uint8_t ready;         // the ready flag as it's read, $80 or 0
	uint8_t spare[2];
};

#endif
