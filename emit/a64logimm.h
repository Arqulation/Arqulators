/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Which constants AArch64's logical instructions can hold (a64emit.h, x64a64.h). */
#ifndef A64LOGIMM_H
#define A64LOGIMM_H

#include <stdbool.h>
#include <stdint.h>

// A 32-bit logical immediate's N:immr:imms (bits 22-10 of the instruction), or -1 if v has none.
static inline int32_t a64_logimm32(uint32_t v)
{
	if (v == 0 || v == 0xFFFFFFFF) {
		return -1;
	}
	for (unsigned size = 2; size <= 32; size <<= 1) {
		const uint32_t mask = size == 32 ? 0xFFFFFFFF : (1u << size) - 1;
		const uint32_t elt = v & mask;
		bool rep = true;
		for (unsigned i = size; i < 32; i += size) {
			rep &= ((v >> i) & mask) == elt;
		}
		if (!rep) {
			continue;
		}
		for (unsigned r = 0; r < size; r++) {
			// elt rotated left by r: a run of ones from bit 0.
			const uint32_t rot = ((elt << r) | (r ? elt >> (size - r) : 0)) & mask;
			if (rot & (rot + 1)) {
				continue;
			}
			const unsigned ones = (unsigned) __builtin_popcount(rot);
			const uint32_t imms = ((~(size * 2 - 1) & 0x3F) | (ones - 1)) & 0x3F;
			return (int32_t) ((r << 6) | imms);
		}
		return -1;
	}
	return -1;
}

#endif
