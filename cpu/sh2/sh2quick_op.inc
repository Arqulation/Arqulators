/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * One handler of the quick loop (sh2quick.inc): sh2_ops.inc's own code for the instruction QUICK_OP, then
 * straight on to the next one's. */
QUICK_LABEL(QUICK_OP): {
	__label__ SkipPCInc, SPEPRecover;
	const unsigned sel = QUICK_OP;
	const bool eic = false;
	SPEPRecover: __attribute__((unused));
	const uint32_t instr = id;
	const unsigned instr_nyb1 = (instr >> 4) & 0xF;
	const unsigned instr_nyb2 = (instr >> 8) & 0xF;
	(void) instr_nyb1, (void) instr_nyb2;
#include "sh2_ops.inc"
	QUICK_NEXT();
}
#undef QUICK_OP
