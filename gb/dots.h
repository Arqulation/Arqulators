/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQ_GB_DOTS_H
#define ARQ_GB_DOTS_H

#include "gb.h"

// A line drawn dot by dot (dots.c), for one whose registers are written while mode 3 draws it.
void gbDotsWrite(struct GB*, uint8_t reg, uint8_t value);
void gbDotsFinish(struct GB*);
void gbDotsWindow(struct GB*);
int gbDotsEnd(const struct GB*);
void gbDotsSave(const struct GB*, void* data);
void gbDotsLoaded(struct GB*);

#endif
