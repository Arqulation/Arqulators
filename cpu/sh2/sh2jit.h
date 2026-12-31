/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SH2JIT_H
#define SH2JIT_H

#include "sh2.h"

// The SH-2 recompiler (AArch64 and x86-64): native blocks that do exactly what the interpreter does, step for
// step, including the run loop's work between steps. sh2JitOn is false where there's no recompiler.
extern bool sh2JitOn;
void sh2JitInit(const int32_t* next_event_ts);
void sh2JitEnable(bool on);
// Runs a block for this CPU's state when there is one (true), else leaves the step to the interpreter.
bool sh2JitRun(struct Sh2* c, unsigned which);
bool sh2JitRunTurbo(struct Sh2* c, unsigned which);  // (Turbo's)
// sh2JitRun under a helper's call, while other native code is running: never starts the buffer over.
bool sh2JitRunNested(struct Sh2* c, unsigned which);
// A CPU switched out in native code made steppable from C (its state written, the native place left).
void sh2JitSettle(struct Sh2* c);
void sh2JitPrintStats(void);
void sh2JitCodeRange(uintptr_t* start, uintptr_t* blocks, uintptr_t* end);
void sh2JitStats(uint64_t* blocks, uint64_t* runs, uint64_t* instrs);

// From sh2.c
const uint8_t* sh2DecodeTab(void);
uint32_t sh2JitRead8(struct Sh2* c, uint32_t A);
uint32_t sh2JitRead16(struct Sh2* c, uint32_t A);
uint32_t sh2JitRead32(struct Sh2* c, uint32_t A);
uint32_t sh2JitFetch(struct Sh2* c, uint32_t A);
uint32_t sh2JitFetchIf(struct Sh2* c, uint32_t A);
uint32_t sh2JitStale(struct Sh2* c, uint32_t A);
uint32_t sh2JitFetchWord(struct Sh2* c, uint32_t A);
uint32_t sh2LruUpdate(unsigned way);
uint32_t sh2JitRead16I(struct Sh2* c, uint32_t A);
uint32_t sh2JitRead32I(struct Sh2* c, uint32_t A);
void sh2JitWrite8(struct Sh2* c, uint32_t A, uint32_t V);
void sh2JitWrite16(struct Sh2* c, uint32_t A, uint32_t V);
void sh2JitWrite32(struct Sh2* c, uint32_t A, uint32_t V);
// The same for Turbo: 1 for a write that took the time of one in line.
uint32_t sh2TurboWrite8(struct Sh2* c, uint32_t A, uint32_t V);
uint32_t sh2TurboWrite16(struct Sh2* c, uint32_t A, uint32_t V);
uint32_t sh2TurboWrite32(struct Sh2* c, uint32_t A, uint32_t V);
// Fast and Turbo, no compiled code running: with little room left for it, all of it goes now, not in mid-frame.
void sh2JitFrameStart(void);
void sh2JitMacL(struct Sh2* c, uint32_t nm);
void sh2JitMacLSum(struct Sh2* c, uint32_t m1, uint32_t m0);
void sh2JitMacW(struct Sh2* c, uint32_t nm);
uint32_t sh2JitTas(struct Sh2* c, uint32_t A);
void sh2JitLdcSr(struct Sh2* c, uint32_t v);
void sh2JitCount(struct Sh2* c, uint32_t head, uint32_t n);
#ifdef SH2_POLL_PORTS
void sh2JitPoll(struct Sh2* c, uint32_t head, uint32_t A);
#endif
#ifdef SH2_SPINS
void sh2JitSpin(struct Sh2* c, uint32_t head, uint32_t slot);
bool sh2SpinStays(struct Sh2* c, int32_t until);
void sh2SpinLeave(void);
// Its loop goes from lo to hi: one too long for the wait loops' own check (sh2.c idleTry) isn't tried for it.
void sh2SpinSpan(struct Sh2* c, uint32_t lo, uint32_t hi);
#endif

#endif
