/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Arqulators' uPD7810 for upd7810lock.cpp, which has MAME's
#include "upd7810.h"
#ifdef __cplusplus
extern "C" {
#endif
extern struct Upd7810 ours; extern uint8_t oursMem[65536];
extern uint8_t oursIn(int n), oursAnalog(int n); extern int oursRxd(void); extern void oursOut(int n, uint8_t v);
void oursPower(void); void oursStep(void); void oursNmi(int), oursInt1(int), oursInt2(int), oursLoaded(void);
#ifdef __cplusplus
}
#endif
