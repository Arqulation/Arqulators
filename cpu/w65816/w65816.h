/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_W65816_H
#define ARQULATORS_W65816_H

#include <stdbool.h>
#include <stdint.h>

// The WDC 65C816's registers, for w65816.inc, which has its instructions (from arqSNES).

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;

union Reg16 {
	u16 w;
	struct {
		u8 l, h;
	};
};

union Reg24 {
	u32 d;
	u16 w;
	struct {
		u8 l, h, b, unused;
	};
};

struct W65816 {
	union Reg24 pc;
	union Reg16 a, x, y, z, s, d;  // z is always 0
	u8 b;
	bool c, zf, i, df, xf, m, vf, n;
	bool e;
	bool irq;
	bool wai;
	bool stp;
	u16 vector;
	u32 mar;
	u8 mdr;
	union Reg24 u, v, w;
};

#endif
