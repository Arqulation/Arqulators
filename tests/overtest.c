/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// common/over.h's divisions, as a 32-bit processor does them, against the compiler's own
#define ARQ_OVER_NARROW
#include "over.h"

#include <stdio.h>

static uint64_t seed = 0x9e3779b97f4a7c15u;
static uint64_t any(void) {
	seed ^= seed << 13;
	seed ^= seed >> 7;
	return seed ^= seed << 17;
}

static unsigned checks, wrong;
static void same(const char* what, uint64_t n, uint32_t by, uint64_t is, uint64_t want) {
	checks++;
	if (is != want && wrong++ < 10) {
		printf("%s: %llu by %u is %llu, not %llu\n", what, (unsigned long long) n, by, (unsigned long long) is, (unsigned long long) want);
	}
}

static void one(uint64_t n, uint32_t by, uint32_t up) {
	same("over", n, by, arqOver(n, by), n / by);
	same("by", n, by, arqOverBy(n, by, arqInverse(by)), n / by);
	same("any", n, by, arqOverAny(n, by), n / by);
	uint64_t const q = n / by, rest = n % by * up;
	same("scale", n, by, arqScale(n, up, by), q * up + rest / by);
	if (rest <= UINT64_MAX - by) {
		same("scale up", n, by, arqScaleUp(n, up, by), q * up + (rest + by - 1) / by);
	}
}

int main(void) {
	static uint32_t const sizes[] = { 1, 2, 3, 7, 63, 176, 200, 220, 1000, 13125, 65536, 105263, 1157893, 0x7fffffff, 0x80000000u, 0x80000001u, 0xfffffffeu, 0xffffffffu };
	for (unsigned k = 0; k < sizeof(sizes) / sizeof(*sizes) + 2000; k++) {
		uint32_t const by = k < sizeof(sizes) / sizeof(*sizes) ? sizes[k] : (uint32_t) (any() >> (32 + any() % 32)) | 1, up = (uint32_t) (any() >> (32 + any() % 32));
		// The ends, and about the multiples, where one too many or too few would show
		static uint64_t const ends[] = { 0, 1, UINT32_MAX, 1ull << 32, 1ull << 63, UINT64_MAX - 1, UINT64_MAX };
		for (unsigned i = 0; i < sizeof(ends) / sizeof(*ends); i++) {
			one(ends[i], by, up);
		}
		for (unsigned i = 0; i < 500; i++) {
			uint64_t const n = any() >> any() % 64, whole = n / by * by;
			one(n, by, up);
			one(whole, by, up);
			one(whole - 1, by, up);
			one(UINT64_MAX / by * by - (i & 1), by, up);
		}
	}
	printf("%u checks, %u wrong\n", checks, wrong);
	return wrong != 0;
}
