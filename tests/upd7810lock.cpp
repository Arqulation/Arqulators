/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// upd7810lock SEED STEPS: MAME's uPD7810 and cpu/upd7810 on the same random programs, with interrupts and pins that change, all of
// their state compared after every instruction. A program ends at what neither is meant to run (no such instruction, STOP). Known
// and passed over: HC, and CY after ADCX, where a carry comes in (upd7810.inc says how they differ).
#include "mamecore.hpp"
#include "upd7810lock.h"
#undef A
#undef B
#undef C
#undef D
#undef E
#undef H
#undef L
#undef V
#undef MA
#undef MB
#undef MC
#undef OP
#include <map>
#include <string>
Pins pins[2]; static uint8_t mem[65536], iram[256]; static upd7810_device u;
uint8_t stubmem::read_byte(unsigned a) { a &= 0xFFFF; return a >= 0xFF00 && u.m_ram_view.on ? iram[a & 255] : mem[a]; }
void stubmem::write_byte(unsigned a, uint8_t v) { a &= 0xFFFF; if (a >= 0xFF00 && u.m_ram_view.on) iram[a & 255] = v; else mem[a] = v; }
extern "C" { uint8_t oursIn(int n) { return pins[0].in[n]; } uint8_t oursAnalog(int n) { return pins[0].analog[n]; } int oursRxd(void) { return pins[0].rxd; }
void oursOut(int n, uint8_t v) { pins[1].out[n] = v; pins[1].outs[n]++; } }
static uint64_t seed; static uint32_t rnd() { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (uint32_t) (seed >> 16); }
static char why[400]; static int64_t clk, base;
#define CMP(name, x, y) do { if ((unsigned) (x) != (unsigned) (y)) { size_t l = strlen(why); snprintf(why + l, sizeof(why) - l, " %s %x/%x", name, (unsigned) (x), (unsigned) (y)); } } while (0)
static void compare() {
	why[0] = 0; Upd7810& o = ours;
	CMP("pc", u.m_pc.w.l, o.pc); CMP("sp", u.m_sp.w.l, o.sp); CMP("psw", u.m_psw, o.psw); CMP("ea", u.m_ea.w.l, o.ea); CMP("ea2", u.m_ea2.w.l, o.ea2);
	CMP("va", u.m_va.w.l, o.r[0] << 8 | o.r[1]); CMP("bc", u.m_bc.w.l, o.r[2] << 8 | o.r[3]); CMP("de", u.m_de.w.l, o.r[4] << 8 | o.r[5]); CMP("hl", u.m_hl.w.l, o.r[6] << 8 | o.r[7]);
	CMP("va2", u.m_va2.w.l, o.r2[0] << 8 | o.r2[1]); CMP("bc2", u.m_bc2.w.l, o.r2[2] << 8 | o.r2[3]); CMP("de2", u.m_de2.w.l, o.r2[4] << 8 | o.r2[5]); CMP("hl2", u.m_hl2.w.l, o.r2[6] << 8 | o.r2[7]);
	CMP("iff", u.m_iff, o.ie); CMP("pend", u.m_iff_pending, o.ieNext); CMP("irr", u.m_irr, o.asked); CMP("itf", u.m_itf, o.tests); CMP("halt", u.m_halt, o.halted);
	CMP("clock", clk, o.clock - base); CMP("cnt0", u.m_cnt.b.l, o.count[0]); CMP("cnt1", u.m_cnt.b.h, o.count[1]); CMP("ecnt", u.m_ecnt.w.l, o.ecnt); CMP("tm0", u.m_tm.b.l, o.tm[0]); CMP("tm1", u.m_tm.b.h, o.tm[1]);
	CMP("etm0", u.m_etm.w.l, o.etm[0]); CMP("etm1", u.m_etm.w.h, o.etm[1]); CMP("to", u.m_to, o.to); CMP("co0", u.m_co0, o.co[0]); CMP("co1", u.m_co1, o.co[1]); CMP("lv0", u.m_lv0, o.lv[0]); CMP("lv1", u.m_lv1, o.lv[1]);
	CMP("eom", u.m_eom, o.eom); CMP("anm", u.m_anm, o.anm); CMP("smh", u.m_smh, o.smh); CMP("sml", u.m_sml, o.sml); CMP("tmm", u.m_tmm, o.tmm); CMP("etmm", u.m_etmm, o.etmm); CMP("mm", u.m_mm, o.mm); CMP("mcc", u.m_mcc, o.mcc);
	CMP("mkl", u.m_mkl, o.mkl); CMP("mkh", u.m_mkh, o.mkh); CMP("ma", u.m_ma, o.mode[0]); CMP("mb", u.m_mb, o.mode[1]); CMP("mc", u.m_mc, o.mode[2]); CMP("mf", u.m_mf, o.mode[4]); CMP("zcm", u.m_zcm, o.zcm);
	for (int i = 0; i < 4; i++) CMP("cr", u.m_cr[i], o.cr[i]);
	if (u.m_anm == u.m_panm) { CMP("adcnt", u.m_adcnt, o.analogClock); CMP("adout", u.m_adout, o.analogOut); } CMP("txd", u.m_txd, o.txd); CMP("rxd", u.m_rxd, o.rxd); CMP("rxb", u.m_rxb, o.rxb); CMP("txcnt", u.m_txcnt, o.txCount); CMP("rxcnt", u.m_rxcnt, o.rxCount);
	CMP("txs", u.m_txs, o.txShift); CMP("rxs", u.m_rxs >> 15, o.rxShift >> 15); CMP("ovc0", u.m_ovc0, o.over[0]); CMP("ovc1", u.m_ovc1, o.over[1]); CMP("ovce", u.m_ovce, o.over[2]); CMP("ovcs", u.m_ovcs, o.over[3]);
	for (int i = 0; i < 5; i++) { CMP("out", pins[0].out[i], pins[1].out[i]); CMP("outs", pins[0].outs[i], pins[1].outs[i]); }
}
static void scramble() {  // a random program, and both at its start
	for (unsigned i = 0; i < 65536; i++) mem[i] = (uint8_t) rnd();
	for (unsigned i = 0; i < 256; i++) iram[i] = (uint8_t) rnd();
	memcpy(oursMem, mem, 65536);
	u.device_reset(); u.m_ram_view.disable(); u.m_mm = 0; oursPower(); memcpy(ours.ram, iram, 256); memset(pins, 0, sizeof(pins)); clk = base = 0;
	Upd7810& o = ours;
	for (int i = 0; i < 8; i++) o.r[i] = (uint8_t) rnd(), o.r2[i] = (uint8_t) rnd();
	u.m_va.w.l = o.r[0] << 8 | o.r[1]; u.m_bc.w.l = o.r[2] << 8 | o.r[3]; u.m_de.w.l = o.r[4] << 8 | o.r[5]; u.m_hl.w.l = o.r[6] << 8 | o.r[7];
	u.m_va2.w.l = o.r2[0] << 8 | o.r2[1]; u.m_bc2.w.l = o.r2[2] << 8 | o.r2[3]; u.m_de2.w.l = o.r2[4] << 8 | o.r2[5]; u.m_hl2.w.l = o.r2[6] << 8 | o.r2[7];
	u.m_sp.w.l = o.sp = (uint16_t) rnd(); u.m_ea.w.l = o.ea = (uint16_t) rnd(); u.m_ea2.w.l = o.ea2 = (uint16_t) rnd(); u.m_pc.w.l = o.pc = (uint16_t) rnd();
	u.m_psw = o.psw = (uint8_t) (rnd() & 0x51);
}
int main(int argc, char** argv) {
	seed = 88172645463325252ull + strtoull(argv[1], 0, 0) * 1000003; long const steps = atol(argv[2]);
	u.configure_ops(); u.m_rxd_func.n = -1; for (int i = 0; i < 8; i++) u.m_an_func[i].n = 8 + i;
	u.m_pa_in_cb.n = 0; u.m_pb_in_cb.n = 1; u.m_pc_in_cb.n = 2; u.m_pd_in_cb.n = 3; u.m_pf_in_cb.n = 4; u.m_pt_in_cb.n = 7;
	u.m_pa_out_cb.n = 0; u.m_pb_out_cb.n = 1; u.m_pc_out_cb.n = 2; u.m_pd_out_cb.n = 3; u.m_pf_out_cb.n = 4;
	u.m_pa_pullups = u.m_pb_pullups = u.m_pc_pullups = u.m_pd_pullups = u.m_pf_pullups = 0xFF;
	std::map<std::string, std::pair<long, std::string>> bad; static bool seen[8][256]; long restarts = 0, apart = 0, known = 0; int left = 0;
	static char const* const pre[] = {"", "48", "4c", "4d", "60", "64", "70", "74"};
	for (long i = 0; i < steps; i++) {
		if (!left--) { scramble(); left = 20 + rnd() % 300; restarts++; }
		for (int n = 0; n < 8; n++) if (!(rnd() & 7)) pins[0].in[n] = (uint8_t) rnd(), pins[0].analog[n] = (uint8_t) rnd();
		pins[0].rxd = rnd() & 1;
		unsigned const pc = u.m_pc.w.l, op = stubmem().read_byte(pc), op2 = stubmem().read_byte(pc + 1), psw = u.m_psw; bool const halted = u.m_halt;
		int p = op == 0x48 ? 1 : op == 0x4C ? 2 : op == 0x4D ? 3 : op == 0x60 ? 4 : op == 0x64 ? 5 : op == 0x70 ? 6 : op == 0x74 ? 7 : 0; unsigned const which = p ? op2 : op;
		upd7810_device::opcode_s const* const tables[8] = {u.m_opXX, u.m_op48, u.m_op4C, u.m_op4D, u.m_op60, u.m_op64, u.m_op70, u.m_op74};
		auto const f = tables[p][which].opfunc;
		if (!halted && (f == &upd7810_device::illegal || f == &upd7810_device::illegal2 || f == &upd7810_device::STOP || f == &upd7810_device::MOV_A_PT || f == &upd7810_device::MOV_MT_A || (op == 0x72 && psw & 0x20) || (p == 1 && op2 >= 0xAC && op2 <= 0xAF))) { left = 0; known++; continue; }
		if (!(rnd() & 63)) { int const l = rnd() & 1, w = rnd() % 3; u.execute_set_input(w == 0 ? INPUT_LINE_NMI : w == 1 ? UPD7810_INTF1 : UPD7810_INTF2, l); if (w == 0) oursNmi(l); else if (w == 1) oursInt1(l); else oursInt2(l); }
		u.m_icount = 1; u.execute_run(); clk += 1 - u.m_icount; oursStep(); if (ours.analogClock != u.m_adcnt && u.m_adcnt == 0 && ours.analogClock < 64) u.m_adcnt = ours.analogClock; compare();
		if (!halted) seen[p][which] = true;
		if (!why[0] && (i & 255) == 0 && (memcmp(mem, oursMem, 65536) || memcmp(iram, ours.ram, 256))) snprintf(why, sizeof(why), " memory");
		if (why[0]) {
			if (!strncmp(why, " psw", 4) && !strchr(why + 5, ' ') && ((u.m_psw ^ ours.psw) == 0x10 || (((u.m_psw ^ ours.psw) & ~0x11) == 0 && p == 6 && ((which & 0xF8) == 0xD0 || (which & 0xF8) == 0xF0)))) { known++; ours.psw = u.m_psw; memcpy(oursMem, mem, 65536); memcpy(ours.ram, iram, 256); continue; }  // HC with a carry in
			apart++; char name[64]; snprintf(name, sizeof(name), "%s %02x%s%s", pre[p], which, psw & 0x20 ? " skipped" : "", halted ? " halted" : "");
			auto& b = bad[name]; b.first++; if (b.second.empty()) { char at[80]; snprintf(at, sizeof(at), "pc %04x psw %02x:", pc, psw); b.second = std::string(at) + why; } left = 0;
		}
	}
	int missing = 0; for (int p = 0; p < 8; p++) { upd7810_device::opcode_s const* const tables[8] = {u.m_opXX, u.m_op48, u.m_op4C, u.m_op4D, u.m_op60, u.m_op64, u.m_op70, u.m_op74};
		for (int n = 0; n < 256; n++) if (!seen[p][n] && tables[p][n].opfunc != &upd7810_device::illegal && tables[p][n].opfunc != &upd7810_device::illegal2 && tables[p][n].cycles) missing++; }
	int shown = 0; for (auto& b : bad) if (shown++ < 45) printf("%-14s %6ld  %s\n", b.first.c_str(), b.second.first, b.second.second.c_str());
	printf("%ld steps, %ld programs, %ld apart in %zu kinds, %ld known differences or ends, %d instructions never met\n", steps, restarts, apart, bad.size(), known, missing);
	return apart != 0;
}
