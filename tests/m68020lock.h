/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_TESTS_M68020LOCK_H
#define ARQULATORS_TESTS_M68020LOCK_H

// MAME's 68EC020 (tests/mame/m68020/m68020.cpp) for m68020lock.c
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct Theirs {
	uint32_t r[16], sp[3];  // sp: the user's, the interrupts' and the master's
	uint32_t pc, sr, vbr, cacr, caar, sfc, dfc, stopped;
};
void theirsPower(void);
void theirsGet(struct Theirs* t);
void theirsSet(const struct Theirs* t);
int theirsStep(void);      // one instruction; gives its clocks
void theirsLevel(int n);   // of the interrupt that is asked for
#ifdef __cplusplus
}
#endif
#endif
