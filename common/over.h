/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_COMMON_OVER_H
#define ARQULATORS_COMMON_OVER_H

#include <stdint.h>

// Divisions of 64-bit times by what fits in 32 bits, with the same results as '/'. A 32-bit processor has no instruction for one, and the
// function a compiler calls instead takes ten times as long as this: machines that go from one clock to another at every step notice it.
// A 64-bit processor divides as ever.
//
//   arqOver(n, by)           n / by, for a `by` known to the compiler
//   arqScale(n, up, down)    n * up / down likewise, where n * up itself needn't fit
//   arqScaleUp(n, up, down)  the same rounded up
//   arqOverBy(n, by, i)      n / by, for one that seldom changes: i is arqInverse(by), kept beside it
//   arqOverAny(n, by)        n / by, for one that is mostly of numbers below 2^32

// (ARQ_OVER_NARROW: a 32-bit processor's way on any, for the test)
#if UINTPTR_MAX > UINT32_MAX && !defined(ARQ_OVER_NARROW)
#define ARQ_OVER_WIDE 1
#else
#define ARQ_OVER_WIDE 0
#endif
#ifdef __GNUC__
#define ARQ_OVER_INLINE static inline __attribute__((always_inline))
#else
#define ARQ_OVER_INLINE static inline
#endif

// 2^64 / by, rounded down, or one less
ARQ_OVER_INLINE uint64_t arqInverse(uint32_t by) { return UINT64_MAX / by; }

// The upper half of a product
ARQ_OVER_INLINE uint64_t arqHigh_(uint64_t a, uint64_t b) {
	uint32_t const a0 = (uint32_t) a, a1 = (uint32_t) (a >> 32), b0 = (uint32_t) b, b1 = (uint32_t) (b >> 32);
	uint64_t const one = (uint64_t) a1 * b0 + ((uint64_t) a0 * b0 >> 32), two = (uint64_t) a0 * b1 + (uint32_t) one;
	return (uint64_t) a1 * b1 + (one >> 32) + (two >> 32);
}

ARQ_OVER_INLINE uint64_t arqOverBy(uint64_t n, uint32_t by, uint64_t inverse) {
	if (ARQ_OVER_WIDE) {
		return n / by;
	}
	// (The inverse is less than 1 short of 2^64 / by, or just 1, so this is right or one too few)
	uint64_t const q = arqHigh_(n, inverse);
	return q + (n - q * by >= by);
}
ARQ_OVER_INLINE uint64_t arqOver(uint64_t n, uint32_t by) { return ARQ_OVER_WIDE ? n / by : arqOverBy(n, by, arqInverse(by)); }

ARQ_OVER_INLINE uint64_t arqScale(uint64_t n, uint32_t up, uint32_t down) {
	uint64_t const q = arqOver(n, down);
	return q * up + arqOver((n - q * down) * up, down);
}
ARQ_OVER_INLINE uint64_t arqScaleUp(uint64_t n, uint32_t up, uint32_t down) {
	uint64_t const q = arqOver(n, down);
	return q * up + arqOver((n - q * down) * up + down - 1, down);
}

ARQ_OVER_INLINE uint64_t arqOverAny(uint64_t n, uint64_t by) {
	return ARQ_OVER_WIDE || (n | by) >> 32 ? n / by : (uint32_t) n / (uint32_t) by;
}

#endif
