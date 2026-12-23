/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <stddef.h>
#include "upd7810lock.h"
struct Upd7810 ours; uint8_t oursMem[65536];
#define upd ours
#define UPD_READ(a) oursMem[a]
#define UPD_WRITE(a, d) (oursMem[a] = (d))
#define UPD_PORT_IN(n) oursIn(n)
#define UPD_PORT_OUT(n, d) oursOut(n, d)
#define UPD_ANALOG(n) oursAnalog(n)
#define UPD_RXD() oursRxd()
#include "upd7810.inc"
void oursPower(void) { updPower(); }
void oursStep(void) { updRun(upd.clock + 1); updFrame(0); }
void oursNmi(int l) { updNmi(l); }
void oursInt1(int l) { updInt1(l); }
void oursInt2(int l) { updInt2(l); }
void oursLoaded(void) { updLoaded(); }
