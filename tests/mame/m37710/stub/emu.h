/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What the instructions of MAME's M37710 need of MAME's emu.h
#ifndef ARQULATORS_TESTS_MAME_M37710_EMU_H
#define ARQULATORS_TESTS_MAME_M37710_EMU_H

#include <cstdint>

using offs_t = uint32_t;
enum endianness_t { ENDIANNESS_LITTLE, ENDIANNESS_BIG };
enum { CLEAR_LINE, ASSERT_LINE, HOLD_LINE, PULSE_LINE };
extern "C" {
uint8_t theirRead(uint32_t address);
void theirWrite(uint32_t address, uint8_t data);
}
struct Space {
	uint32_t read_byte(offs_t a) { return theirRead(a); }
	uint32_t read_word(offs_t a) { uint32_t const low = theirRead(a); return low | theirRead(a + 1) << 8; }
	uint32_t read_word_unaligned(offs_t a) { return read_word(a); }
	void write_byte(offs_t a, uint32_t d) { theirWrite(a, uint8_t(d)); }
	void write_word_unaligned(offs_t a, uint32_t d) { theirWrite(a, uint8_t(d)), theirWrite(a + 1, uint8_t(d >> 8)); }
};
template<int, int, int, endianness_t> struct memory_access { using cache = Space; using specific = Space; };
#define debugger_instruction_hook(x)
#define debugger_wait_hook()
#define logerror(...)
enum { STATE_GENPC = -1, STATE_GENPCBASE = -2, STATE_GENFLAGS = -3 };
#define ATTR_COLD
#define WORD_ALIGNED(a) (!((a) & 1))

#endif
