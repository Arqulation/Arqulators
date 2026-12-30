/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_GB_JIT_H
#define ARQULATORS_GB_JIT_H

#include "gb.h"

// The recompiler: the cartridge's code compiled to the host's, laid out as arqGBA's recompiler is.
// Its entry points are in gb.h (gbJitInit and the rest). GB_JIT_NATIVE says whether this host has a
// backend of its own; 32-bit ARM needs ARMv7 (MOVW, UBFX, BFI). GB_JIT_BACKEND: whether it has any, as
// every host with mmap does (the block interpreter, ops/); without one nojit.c stands in and the
// interpreter runs.
#if (defined(__x86_64__) || defined(__aarch64__) || (defined(__arm__) && defined(__ARM_ARCH) && __ARM_ARCH >= 7)) && (defined(__linux__) || defined(__APPLE__))
#define GB_JIT_NATIVE 1
#else
#define GB_JIT_NATIVE 0
#endif
#if defined(__linux__) || defined(__APPLE__)
#define GB_JIT_BACKEND 1
#else
#define GB_JIT_BACKEND 0
#endif

#endif
