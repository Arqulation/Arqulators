/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// MAME's device_rom_interface as its sound chips see it: a byte at an address of AddrWidth bits, from the
// test (tests/mame/emu.h).
#ifndef ARQULATORS_TESTS_MAME_DIROM_H
#define ARQULATORS_TESTS_MAME_DIROM_H

template<int AddrWidth> class device_rom_interface {
public:
	device_rom_interface(const machine_config&, device_t&) {}
	virtual ~device_rom_interface() = default;
	u8 read_byte(offs_t a) { return rom(a & ((1u << AddrWidth) - 1)); }

	uint8_t (*rom)(uint32_t a) = nullptr;

protected:
	virtual void rom_bank_pre_change() {}
};

#endif
