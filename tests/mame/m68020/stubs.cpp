/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What MAME's core has outside m68kcpu.cpp and m68kops.cpp: the FPU and its memory management, which the 68EC020 has none of
#include "emu.h"
#include "cpu/m68000/m68kmusashi.h"

#define NOT_BUILT { theirEnd("the FPU isn't built"); }
u32 m68000_musashi_device::m6888x_read_cir(offs_t) NOT_BUILT
void m68000_musashi_device::m6888x_write_cir(offs_t, u32) NOT_BUILT
u8 m68000_musashi_device::READ_EA_8(int) NOT_BUILT
u16 m68000_musashi_device::READ_EA_16(int) NOT_BUILT
u32 m68000_musashi_device::READ_EA_32(int) NOT_BUILT
u64 m68000_musashi_device::READ_EA_64(int) NOT_BUILT
void m68000_musashi_device::WRITE_EA_8(int, u8) NOT_BUILT
void m68000_musashi_device::WRITE_EA_16(int, u16) NOT_BUILT
void m68000_musashi_device::WRITE_EA_32(int, u32) NOT_BUILT
void m68000_musashi_device::WRITE_EA_64(int, u64) NOT_BUILT
