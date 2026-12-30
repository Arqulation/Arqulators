/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// MAME's 68EC020, by itself, for the lockstep test. Its FPU isn't built: the 68EC020 has none.
#include "emu.h"
#include "cpu/m68000/m68kcpu.cpp"
#include "cpu/m68000/m68kops.cpp"
#include "m68020lock.h"

uint_fast8_t softfloat_roundingMode, extF80_roundingPrecision;
#define NOT_BUILT { theirEnd("the FPU isn't built"); }
void m68000_musashi_device::fpgen_rm_reg(u16) NOT_BUILT
void m68000_musashi_device::fmove_reg_mem(u16) NOT_BUILT
void m68000_musashi_device::fmove_fpcr(u16) NOT_BUILT
void m68000_musashi_device::fmovem(u16) NOT_BUILT
void m68000_musashi_device::fdbcc() NOT_BUILT
void m68000_musashi_device::fbcc16() NOT_BUILT
void m68000_musashi_device::fbcc32() NOT_BUILT
void m68000_musashi_device::m68881_ftrap() NOT_BUILT
void m68000_musashi_device::apply_fpcr_rounding() NOT_BUILT
void m68000_musashi_device::do_frestore_null() NOT_BUILT
void m68000_musashi_device::m68040_do_fsave(u32, int, int) NOT_BUILT
void m68000_musashi_device::m68040_do_frestore(u32, int) NOT_BUILT
int m68000_musashi_device::test_condition(int) NOT_BUILT

class Processor : public m68000_musashi_device {
public:
	Processor() : m68000_musashi_device(machine_config(), "", nullptr, 0, device_type(), 32, 24) {
		init_cpu_m68ec020();
		device_reset();
		m_reset_cycles = 0;
	}
	void get(struct Theirs* t) const {
		std::memcpy(t->r, m_dar, sizeof(t->r));
		u32 const sr = m68ki_get_sr();
		t->sp[0] = m_sp[0], t->sp[1] = m_sp[4], t->sp[2] = m_sp[6];
		t->sp[!m_s_flag ? 0 : m_m_flag ? 2 : 1] = m_dar[15];
		t->pc = m_pc, t->sr = sr, t->vbr = m_vbr, t->cacr = m_cacr, t->caar = m_caar, t->sfc = m_sfc, t->dfc = m_dfc, t->stopped = m_stopped;
	}
	void set(const struct Theirs* t) {
		std::memcpy(m_dar, t->r, sizeof(t->r));
		m68ki_set_sr_noint_nosp(t->sr);
		m_sp[0] = t->sp[0], m_sp[4] = t->sp[1], m_sp[6] = t->sp[2];
		m_vbr = t->vbr, m_cacr = t->cacr, m_caar = t->caar, m_sfc = t->sfc, m_dfc = t->dfc, m_stopped = t->stopped;
		m_pref_addr = 1, m_address_error = 0, m_tracing = 0, m_nmi_pending = 0, m_run_mode = 0, m_instr_mode = 0;
		m68ki_ic_clear();
		m68ki_jump(t->pc);
	}
	int step() {
		m_icount = 1;
		execute_run();
		return 1 - m_icount;
	}
	void level(int n) {
		for (int i = 1; i < 8; i++) set_irq_line(i, i == n ? ASSERT_LINE : CLEAR_LINE);
	}
};
static Processor* processor;

extern "C" void theirsPower(void) { processor = new Processor(); }
extern "C" void theirsGet(struct Theirs* t) { processor->get(t); }
extern "C" void theirsSet(const struct Theirs* t) { processor->set(t); }
extern "C" int theirsStep(void) { return processor->step(); }
extern "C" void theirsLevel(int n) { processor->level(n); }
