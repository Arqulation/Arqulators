/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_TESTS_NECLOCK_H
#define ARQULATORS_TESTS_NECLOCK_H

// MAME's processors (tests/mame/nec) for neclock.c, one at a time
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct Seen {               // what both sides are compared by
	uint16_t r[8];          // AW, CW, DW, BW, SP, BP, IX, IY
	uint16_t s[4];          // DS1, PS, SS, DS0
	uint16_t ip, psw, repeat, again;
	uint8_t halted, hold, emptied;
	int8_t queue;
	uint32_t pending;
	// the V25's and V35's own
	uint16_t ram[128];
	uint32_t enabled, macro, banked, internal;
	uint8_t bank, inService, vector, ramOn, divider;
	uint8_t priority[5];
	int64_t next[4];        // how long until each timer asks, -1 for never
	uint16_t counters[4];   // TM0, MD0, TM1, MD1
};
enum { LINE_INT, LINE_NMI, LINE_P0, LINE_P1, LINE_P2 };
void theirsPower(int kind, const uint8_t* opcodes);
void theirsGet(struct Seen* s);
void theirsSet(const struct Seen* s);
bool theirsRun(int clocks, int64_t* took);  // false: it divided the least number by -1, which C++ can't
void theirsLine(int line, bool up);
#ifdef __cplusplus
}
#endif
#endif
