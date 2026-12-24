/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What nec.cpp and v25.cpp here have in common: one of MAME's processors behind the functions of tests/neclock.h
#include "neclock.h"

#include <csetjmp>
#include <csignal>

struct Side {
	virtual ~Side() = default;
	virtual void get(Seen& s) = 0;
	virtual void set(const Seen& s) = 0;
	virtual bool run(int cycles, int64_t& took) = 0;
	virtual void line(int n, bool up) = 0;
};
Side* sideNec(int kind);
Side* sideV25(int kind, const uint8_t* opcodes);
extern sigjmp_buf trapped;

template<typename D> void flagsSet(D& d, uint16_t f) {
	d.m_CarryVal = f & 1, d.m_ParityVal = !(f & 4), d.m_AuxVal = f & 0x10, d.m_ZeroVal = !(f & 0x40), d.m_SignVal = f & 0x80 ? -1 : 0;
	d.m_TF = f >> 8 & 1, d.m_IF = f >> 9 & 1, d.m_DF = f >> 10 & 1, d.m_OverVal = f & 0x800;
}

template<typename D> uint16_t flagsGet(const D& d) {
	return uint16_t((d.m_CarryVal != 0) | !(__builtin_popcount(uint8_t(d.m_ParityVal)) & 1) << 2 | (d.m_AuxVal != 0) << 4 | (d.m_ZeroVal == 0) << 6
		| (d.m_SignVal < 0) << 7 | d.m_TF << 8 | d.m_IF << 9 | d.m_DF << 10 | (d.m_OverVal != 0) << 11);
}

template<typename D> void commonGet(const D& d, Seen& s) {
	s.ip = d.m_ip, s.repeat = uint16_t(d.m_rep_params), s.again = d.m_rep_ip, s.halted = d.m_halted, s.hold = d.m_no_interrupt;
	s.emptied = d.m_prefetch_reset, s.queue = int8_t(d.m_prefetch_count), s.pending = d.m_pending_irq;
}

template<typename D> void commonSet(D& d, const Seen& s) {
	d.m_ip = s.ip, d.m_rep_params = s.repeat, d.m_rep_ip = s.again, d.m_halted = s.halted, d.m_no_interrupt = s.hold;
	d.m_prefetch_reset = s.emptied, d.m_prefetch_count = s.queue, d.m_pending_irq = s.pending;
}

template<typename D> bool commonRun(D& d, int cycles, int64_t& took) {
	if (sigsetjmp(trapped, 1)) {
		return false;
	}
	for (auto& t : d.timers) {
		while (t->at <= d.clocks) {
			int64_t const at = t->at;
			t->at = t->period ? at + t->period : attotime::never.clocks;
			t->call(t->param);
		}
	}
	d.m_icount = d.slice = cycles;
	d.execute_run();
	took = d.time() - d.clocks;
	d.clocks += took;
	d.m_icount = d.slice = 0;
	return true;
}
