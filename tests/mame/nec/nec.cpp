/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// MAME's V20, V30 and V33, compiled from its source tree with everything in them open, and the choice among them and the V25 and V35
#include "emu.h"
#define private public
#define protected public
#include "cpu/nec/nec.cpp"
#include "theirs.hpp"

sigjmp_buf trapped;
static std::unique_ptr<Side> side;

template<typename D> struct SideNec : Side {
	D d{ machine_config(), "", nullptr, 0 };
	uint16_t pages[64];  // of a V33 after BRKXA, which cpu/nec leaves out: each in its place, so that it can go on to the end of the slice
	explicit SideNec(bool wide) {
		for (unsigned i = 0; i < 64; i++) {
			pages[i] = uint16_t(i);
		}
		d.m_v33_transtable.to = pages;
		d.spaces[AS_PROGRAM].width = d.spaces[AS_IO].width = wide ? 16 : 8;
		d.spaces[AS_IO].kind = AS_IO;
		d.device_start();
		d.device_reset();
	}
	void get(Seen& s) override {
		memcpy(s.r, d.m_regs.w, sizeof(s.r));
		memcpy(s.s, d.m_sregs, sizeof(s.s));
		commonGet(d, s);
		s.psw = uint16_t(flagsGet(d) | 0x7002 | d.m_MF << 15);
	}
	void set(const Seen& s) override {
		memcpy(d.m_regs.w, s.r, sizeof(s.r));
		memcpy(d.m_sregs, s.s, sizeof(s.s));
		commonSet(d, s);
		flagsSet(d, s.psw);
		d.m_MF = d.m_em = 1;
		d.m_xa = false;
	}
	bool run(int cycles, int64_t& took) override { return commonRun(d, cycles, took); }
	void line(int n, bool up) override { d.execute_set_input(n == LINE_NMI ? INPUT_LINE_NMI : 0, up); }
};

extern "C" void theirsPower(int kind, const uint8_t* opcodes) {
	struct sigaction action = {};
	action.sa_handler = [](int) { siglongjmp(trapped, 1); };
	sigaction(SIGFPE, &action, nullptr);
	if (kind == 20) {
		side = std::make_unique<SideNec<v20_device>>(false);
	} else if (kind == 30) {
		side = std::make_unique<SideNec<v30_device>>(true);
	} else if (kind == 33) {
		side = std::make_unique<SideNec<v33_device>>(true);
	} else {
		side.reset(sideV25(kind, opcodes));
	}
}
extern "C" void theirsGet(Seen* s) {
	memset(s, 0, sizeof(*s));
	side->get(*s);
}
extern "C" void theirsSet(const Seen* s) { side->set(*s); }
extern "C" bool theirsRun(int cycles, int64_t* took) { return side->run(cycles, *took); }
extern "C" void theirsLine(int n, bool up) { side->line(n, up); }
