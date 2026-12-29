/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_FUNOPEN64_H
#define ARQULATORS_FUNOPEN64_H

// Android's funopen64 and its types under the same names on macOS and iOS, where funopen, off_t and fpos_t
// are 64 bits wide already.

#ifdef __APPLE__
#include <stdio.h>
#include <sys/types.h>

typedef off_t off64_t;
#define fpos64_t fpos_t
#define funopen64 funopen
#endif

#endif
