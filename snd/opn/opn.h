/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_OPN_H
#define ARQULATORS_OPN_H

#include <stdint.h>

// Yamaha's OPN family's FM part: the YM2612 (OPN2), the YM3438 (its CMOS version) and the YM2610
// (OPNB)'s four FM channels. From arqGEN, a port of ares's YM2612 (by Talarubi), for arqGEN's Mega
// Drive, arqMDL's Model 1 and 2 sound boards and arqNEO's Neo Geo: its state. Its steps are in opn.inc, which each machine includes with its prefix and
// the chip's variant defined (opn.inc lists them).


struct OpnOperator {
	uint8_t keyOn, keyLine, tremoloEnable, keyScale, detune, multiple, totalLevel;
	uint16_t outputLevel;
	int16_t output, prior, priorBuffer;
	struct {
		uint16_t value, reload, latch;
	} pitch;
	struct {
		uint8_t value, reload, latch;
	} octave;
	struct {
		uint32_t value, delta;
	} phase;
	struct {
		uint32_t state;
		int32_t rate, divider;
		uint32_t steps;
		uint16_t value;
		uint8_t rateScaling, attackRate, decayRate, sustainRate, sustainLevel, releaseRate;
	} envelope;
	struct {
		uint8_t enable, attack, alternate, hold, invert;
	} ssg;
};

struct OpnChannel {
	uint8_t leftEnable, rightEnable, algorithm, feedback, vibrato, tremolo, mode;
	struct OpnOperator operators[4];
};

struct Opn {
	uint8_t gain[6];  // each channel's volume in percent (100 at power-on, as the chip is)
	struct {
		uint16_t address;
	} io;
	struct {
		uint8_t enable, rate;
		uint32_t clock, divider;
	} lfo;
	struct {
		uint8_t enable, sample;
	} dac;
	struct {
		uint16_t clock;
		uint32_t divider;
	} envelope;
	struct {
		uint8_t enable, enableLatch, irq, line;
		uint16_t period, counter;
	} timerA;
	struct {
		uint8_t enable, enableLatch, irq, line, period, counter, divider;
	} timerB;
	struct OpnChannel channels[6];
	uint8_t csm;  // the third channel keyed on for the next sample by timer A in the CSM mode (OPN_NAME(Csm))
};

#endif
