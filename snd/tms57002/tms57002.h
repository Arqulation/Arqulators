/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause AND GPL-2.0-or-later
 *
 * After MAME's devices/cpu/tms57002 (BSD-3-Clause). */

// Texas Instruments' TMS57002 sound processor (and Zoom's ZFX-2, which does the same): programs of up to 256 instructions, run once for each sample
// of its four inputs and outputs, with a RAM outside for the delays. The instructions that nobody has seen used do nothing.

#ifndef ARQULATORS_TMS57002_H
#define ARQULATORS_TMS57002_H

#include <stdbool.h>
#include <stdint.h>

struct Tms57002 {                  // part of a board's state
	int64_t macc, maccRead, maccWrite;  // (what isn't pipelined sees the sum of two instructions ago)
	uint32_t program[256];
	uint32_t c[256], d0[256], d1[32];
	uint32_t in[4], out[4];        // 24 bits
	uint32_t updates[16];          // of c, waiting for the program to come to them
	uint32_t st0, st1, status;
	uint32_t a, creg;
	uint32_t outsideAt, outsideBase, outsidePlace, outsideWrite, outsideRead, outsideShift;
	uint8_t pc, ca, id, ba0, ba1, repeat, repeatNext, updateAt;
	uint8_t host[4], hosts, updateHead, updateTail, spare;
};
struct Tms57002Memory {            // the RAM outside, whose size is a power of 2
	uint8_t* data;
	uint32_t size;
};

void tms57002Power(struct Tms57002* t);  // all of it
void tms57002Reset(struct Tms57002* t);  // keeps its memories
void tms57002LoadProgram(struct Tms57002* t, bool on);  // its two pins, which are low for on
void tms57002LoadC(struct Tms57002* t, bool on);
void tms57002Write(struct Tms57002* t, uint8_t data);
uint8_t tms57002Read(struct Tms57002* t);
bool tms57002Empty(const struct Tms57002* t);    // no update waits
bool tms57002Ready(const struct Tms57002* t);    // its DREADY pin: it has nothing for the host to read
bool tms57002Runs(const struct Tms57002* t);     // its PC0 pin: it is past its first instruction
void tms57002In(struct Tms57002* t, unsigned n, int32_t v);  // an input's next sample, of 16 bits
int32_t tms57002Out(const struct Tms57002* t, unsigned n);   // and what an output has, the same
// Starts the program again, for at most that many instructions
void tms57002Sample(struct Tms57002* t, const struct Tms57002Memory* m, unsigned instructions);
void tms57002Loaded(struct Tms57002* t);

#endif
