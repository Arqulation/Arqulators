/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_MC68901_H
#define ARQULATORS_MC68901_H

// The 68901 Multi-Function Peripheral (the Atari ST's and the Sharp X68000's), from SGS-Thomson's MK68901 data sheet
// (December 1988): eight pins that can interrupt, sixteen interrupt channels, four timers and a serial port.
//
// The machine runs it to the present (mfpRun, in cycles of its timers' clock) before each access and each change of a pin, and
// asks mfpNext how far it can go without looking at the interrupt. struct Mfp is a save state's: nothing in it points outside,
// and any bytes loaded into it are safe to run once mfpLoaded has seen them.

#include <stdbool.h>
#include <stdint.h>

enum { MFP_GPIP, MFP_AER, MFP_DDR, MFP_IERA, MFP_IERB, MFP_IPRA, MFP_IPRB, MFP_ISRA, MFP_ISRB, MFP_IMRA, MFP_IMRB, MFP_VR, MFP_TACR,
	MFP_TBCR, MFP_TCDCR, MFP_TADR, MFP_TBDR, MFP_TCDR, MFP_TDDR, MFP_SCR, MFP_UCR, MFP_RSR, MFP_TSR, MFP_UDR, MFP_REGISTERS };

// The interrupt channels, by the numbers their vectors end with
enum { MFP_TIMER_D = 4, MFP_TIMER_C = 5, MFP_TIMER_B = 8, MFP_SEND_ERROR = 9, MFP_SEND_EMPTY = 10, MFP_RECEIVE_ERROR = 11, MFP_RECEIVED = 12,
	MFP_TIMER_A = 13 };

struct MfpTimer {
	uint8_t mode;               // its control register's four bits: 0 stopped, 1 to 7 delay, 8 counts events, 9 to 15 measures a pulse
	uint8_t data, counter;
	uint8_t prescale;           // the clocks since the last count
	uint8_t input, output;      // TAI's or TBI's level; and the output pin's
};

struct Mfp {
	uint8_t pins;               // what's on the eight pins from outside (1 for nothing): mfpPins changes it
	uint8_t gpip, aer, ddr, vector;
	uint8_t edges;              // each pin's channel as its edge detector last had it
	uint16_t enabled, pending, inService, mask;
	struct MfpTimer timer[4];   // A, B, C and D
	uint8_t sync, control, receive, send;   // the serial port's registers
	uint8_t received, sendBuffer;
	uint8_t sendFull;           // the buffer has a byte for the shifter
	uint8_t shifter;            // and the one that's going out
	uint8_t sent, hasSent;      // the last to have gone, and that there is one, for the machine to clear
	uint16_t shifting;          // the serial clocks until it's gone
};

void mfpReset(struct Mfp* m);
void mfpRun(struct Mfp* m, uint32_t clocks);
// The clocks to the next change of the interrupt line by a timer, as things stand; UINT32_MAX when none can.
uint32_t mfpNext(const struct Mfp* m);

uint8_t mfpRead(struct Mfp* m, unsigned reg);
void mfpWrite(struct Mfp* m, unsigned reg, uint8_t v);
void mfpPins(struct Mfp* m, uint8_t pins);
void mfpInput(struct Mfp* m, int timer, bool level);   // TAI (0) or TBI (1)
// Its serial clock's edges, one a bit or sixteen by its control register. (A machine that ties a timer's output to it gives half
// as many as the timer's time-outs.)
void mfpSerialClock(struct Mfp* m, uint32_t clocks);
void mfpReceive(struct Mfp* m, uint8_t v);

bool mfpAsks(const struct Mfp* m);
// The processor's acknowledge: the vector, or -1 when nothing asks (which is a spurious interrupt)
int mfpAcknowledge(struct Mfp* m);
void mfpLoaded(struct Mfp* m);

#endif
