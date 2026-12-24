/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// MAME's V25 and V35, compiled from its source tree with everything in them open
#include "emu.h"
#define private public
#define protected public
#include "cpu/nec/v25.cpp"
#include "theirs.hpp"

template<typename D> struct SideV25 : Side {
	D d{ machine_config(), "", nullptr, 0 };
	SideV25(bool wide, const uint8_t* opcodes) {
		d.spaces[AS_PROGRAM].width = d.spaces[AS_IO].width = wide ? 16 : 8;
		d.spaces[AS_IO].kind = AS_IO;
		address_space& own = d.spaces[AS_DATA];
		own.kind = AS_DATA, own.width = 16;
		own.map.device = &d;
		d.ida_sfr_map(own.map);
		d.m_internal_ram.to = own.map.entries[0]->ram_;
		d.m_v25v35_decryptiontable = opcodes;
		d.device_start();
		d.device_reset();
	}
	void get(Seen& s) override {
		static const uint8_t general[8] = { 15, 14, 13, 12, 11, 10, 9, 8 }, segments[4] = { 7, 6, 5, 4 };
		memcpy(s.ram, d.m_internal_ram.to, sizeof(s.ram));
		s.bank = d.m_RBW >> 4;
		for (int i = 0; i < 8; i++) s.r[i] = s.ram[s.bank * 16 + general[i]];
		for (int i = 0; i < 4; i++) s.s[i] = s.ram[s.bank * 16 + segments[i]];
		commonGet(d, s);
		s.psw = uint16_t(flagsGet(d) | d.m_IBRK << 1 | d.m_F0 << 3 | d.m_F1 << 5 | s.bank << 12 | d.m_MF << 15);
		s.enabled = d.m_unmasked_irq, s.macro = d.m_macro_service, s.banked = d.m_bankswitch_irq, s.internal = d.m_IDB;
		s.inService = d.m_ISPR, s.vector = d.m_IRQS, s.ramOn = d.m_RAMEN, s.divider = d.m_PCK;
		s.priority[0] = d.m_priority_inttu, s.priority[1] = d.m_priority_intd, s.priority[2] = d.m_priority_intp;
		s.priority[3] = d.m_priority_ints0, s.priority[4] = d.m_priority_ints1;
		for (int i = 0; i < 4; i++) s.next[i] = d.m_timers[i]->at == attotime::never.clocks ? -1 : d.m_timers[i]->at - d.clocks;
		s.counters[0] = d.m_TM0, s.counters[1] = d.m_MD0, s.counters[2] = d.m_TM1, s.counters[3] = d.m_MD1;
	}
	void set(const Seen& s) override {  // (the timers run on)
		memcpy(d.m_internal_ram.to, s.ram, sizeof(s.ram));
		d.m_RBW = uint8_t(s.bank << 4), d.m_RBB = uint8_t(s.bank << 5);
		commonSet(d, s);
		flagsSet(d, s.psw);
		d.m_IBRK = s.psw >> 1 & 1, d.m_F0 = s.psw >> 3 & 1, d.m_F1 = s.psw >> 5 & 1, d.m_MF = s.psw >> 15;
	}
	bool run(int cycles, int64_t& took) override { return commonRun(d, cycles, took); }
	void line(int n, bool up) override {
		d.execute_set_input(n == LINE_NMI ? INPUT_LINE_NMI : n == LINE_INT ? 0 : NEC_INPUT_LINE_INTP0 + n - LINE_P0, up);
	}
};

Side* sideV25(int kind, const uint8_t* opcodes) {
	if (kind == 25) {
		return new SideV25<v25_device>(false, opcodes);
	}
	return new SideV25<v35_device>(true, opcodes);
}
