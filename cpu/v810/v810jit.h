/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "v810.h"

// The recompiler as the rest of a machine sees it. v810jit.inc is the recompiler.

#if (defined(__aarch64__) || defined(__x86_64__) || (defined(__ARMEL__) && defined(__linux__) && __ARM_ARCH >= 7)) && \
	!defined(_WIN32) && !defined(__APPLE__)
#define V810JIT_HERE 1
#else
#define V810JIT_HERE 0
#endif

enum { V810JIT_PAGE = 5 }; // a byte of the map stands for this many bits of address in the RAM

// The kinds of access, as compiled code asks for them
enum {
	V810JIT_8, V810JIT_16, V810JIT_32, V810JIT_S8, V810JIT_S16, V810JIT_IN8, V810JIT_IN16, V810JIT_IN32, V810JIT_KINDS,
};
