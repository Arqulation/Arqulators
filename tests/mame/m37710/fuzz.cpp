/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The shared M37702 beside MAME's, one instruction at a time from random states, with interrupts now and then: fuzz CASES SEED [INSTRUCTION, in hex]
// What they read and write has to be the same and in the same order. Its own registers are left alone: a case that comes to them isn't counted.
#include "emu.h"
#define private public
#define protected public
#include "m37710cm.h"
#include "m37710il.h"
#include "core.inc"
#undef private
#undef protected
extern "C" {
#define M37702_NAME(x) t37702##x
#include "m37702.h"
}
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
struct Log { u32 at; u8 data, kind; bool operator==(const Log& o) const { return at == o.at && data == o.data && kind == o.kind; } };
static std::vector<Log> logs[2];
static std::vector<std::pair<u32, u8>> undo;
static u8 memory[1 << 24];
static int who;
static bool own;                          // something of the chip's own was touched
static bool inside(u32 a) { own = own || a < 0x80; return a >= 0x80 && a < 0x280; }
extern "C" u8 theirRead(u32 a) { a &= 0xFFFFFF; if (!inside(a)) logs[who].push_back({ a, memory[a], 0 }); return memory[a]; }
extern "C" void theirWrite(u32 a, u8 d) { a &= 0xFFFFFF; if (!inside(a)) logs[who].push_back({ a, d, 1 }); undo.push_back({ a, memory[a] }); memory[a] = d; }
static uint16_t readOther(uint32_t at, uint16_t mask) {
	u16 data = 0;
	if (mask & 0xFF) data = theirRead(at);
	if (mask & 0xFF00) data |= theirRead(at + 1) << 8;
	return data;
}
static void writeOther(uint32_t at, uint16_t data, uint16_t mask) {
	if (mask & 0xFF) theirWrite(at, u8(data));
	if (mask & 0xFF00) theirWrite(at + 1, u8(data >> 8));
}
static uint64_t rng;
static u32 rnd() { rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17; return u32(rng >> 16); }
static u16 word() { return u16(rnd() % 8 ? rnd() : rnd() % 2 ? 0 : rnd() % 2 ? 0xFFFF : rnd() % 2 ? 0x7FFF : 0x8000); }
static void back() { while (!undo.empty()) { memory[undo.back().first] = undo.back().second; undo.pop_back(); } }

int main(int argc, char** argv) {
	long const cases = argc > 1 ? atol(argv[1]) : 1000000;
	rng = 0x9E3779B97F4A7C15ull ^ (argc > 2 ? strtoull(argv[2], 0, 0) * 0x1234567 : 1);
	long const only = argc > 3 ? strtol(argv[3], 0, 16) : -1;
	for (auto& m : memory) m = u8(rnd());
	static m37710_cpu_device d;
	static M37702 p;
	static M37702Bus bus;
	bus.readOther = readOther, bus.writeOther = writeOther;
	long wrong = 0, all = 0, asked = 0, told = 0, slips = 0;
	static long kinds[256];
	for (long n = 0; n < cases; n++) {
		memset(&p, 0, sizeof(p));
		for (auto& due : p.due) due = INT64_MAX;
		p.next = INT64_MAX, p.likeMame = 1;
		p.a = word(), p.b = word(), p.x = word(), p.y = word(), p.s = word(), p.pc = word(), p.dp = rnd() % 3 ? word() : word() & 0xFF00;
		p.pg = u8(rnd()), p.dt = u8(rnd()), p.flags = u8(rnd()), p.level = rnd() & 7;
		u32 const at = u32(p.pg) << 16 | p.pc;
		if (at < 0x280 || p.pc > 0xFFF8) continue;            // (behind a bank's last byte MAME goes on in the same bank for some instructions and in the next for others)
		u8 const code = u8(only >= 0 ? only : rnd());
		if (code == 0xCB || code == 0xDB) continue;             // (those that wait)
		undo.clear(), logs[0].clear(), logs[1].clear(), own = false;
		theirWrite(at, code);
		if (code == 0x89 && rnd() % 8 == 0) theirWrite((u32(p.pg) << 16) | u16(p.pc + 1), 0x49), theirWrite((u32(p.pg) << 16) | u16(p.pc + 3), 0);
		logs[0].clear(), logs[1].clear();
		std::vector<std::pair<u32, u8>> const start = undo;
		bool const looksItself = code == 0x58 || code == 0x28 || code == 0x40 || code == 0xC2 || code == 0xFB;
		if (!looksItself && rnd() % 8 == 0) {
			p.asks = u16(rnd() & rnd()), p.looks = 1;
			for (auto& l : p.lets) l = rnd() & 15;
		}
		memcpy(p.ram, memory + 0x80, sizeof(p.ram));
		M37702 const before = p;
		bool const m = p.flags & 32, x = p.flags & 16;
		d.m_a = m ? p.a & 0xFF : p.a, d.m_b = m ? p.a & 0xFF00 : 0, d.m_ba = m ? p.b & 0xFF : p.b, d.m_bb = m ? p.b & 0xFF00 : 0;
		d.m_x = x ? p.x & 0xFF : p.x, d.m_xh = x ? p.x & 0xFF00 : 0, d.m_y = x ? p.y & 0xFF : p.y, d.m_yh = x ? p.y & 0xFF00 : 0;
		d.m_s = p.s, d.m_pc = p.pc, d.m_pg = u32(p.pg) << 16, d.m_dt = u32(p.dt) << 16, d.m_dpr = p.dp, d.m_flag_e = 0;
		d.m_flag_m = p.flags & 32, d.m_flag_x = p.flags & 16, d.m_flag_n = p.flags & 128, d.m_flag_v = (p.flags & 64) << 1, d.m_flag_d = p.flags & 8;
		d.m_flag_i = p.flags & 4, d.m_flag_z = !(p.flags & 2), d.m_flag_c = (p.flags & 1) << 8, d.m_line_irq = p.asks << 4, d.m_ipl = p.level, d.m_irq_delay = 0, d.m_stopped = 0;
		memcpy(d.m_int_control + 4, p.lets, sizeof(p.lets));      // (the first four are those of a DMA that the M37702 hasn't got)
		d.m37710i_set_execution_mode((m ? 2 : 0) + (x ? 1 : 0));
		who = 0, d.m_ICount = 1;
		d.execute_run();
		int const took = 1 - d.m_ICount;
		static u8 ram[0x200];
		memcpy(ram, memory + 0x80, sizeof(ram));
		undo.erase(undo.begin(), undo.begin() + long(start.size()));
		back();
		who = 1;
		t37702Run(&p, &bus, 1);
		back();
		undo = start, back();
		if (own) continue;
		if (before.asks && p.looks) continue;                   // (the handler's first instruction lets the next one in: MAME takes that in the same step, ours in the next)
		all++, kinds[code]++, asked += before.asks != p.asks;
		bool const m2 = d.m_flag_m, x2 = d.m_flag_x;
		u16 const a = u16(m2 ? (d.m_b & 0xFF00) | (d.m_a & 0xFF) : d.m_a), b = u16(m2 ? (d.m_bb & 0xFF00) | (d.m_ba & 0xFF) : d.m_ba);
		u16 const ix = u16(x2 ? (d.m_xh & 0xFF00) | (d.m_x & 0xFF) : d.m_x), iy = u16(x2 ? (d.m_yh & 0xFF00) | (d.m_y & 0xFF) : d.m_y);
		u8 const flags = u8(d.m37710i_get_reg_ps());
		bool const bad = p.clock != took || p.a != a || p.b != b || p.x != ix || p.y != iy || p.s != u16(d.m_s) || p.pc != u16(d.m_pc) || p.pg != u8(d.m_pg >> 16) || p.dt != u8(d.m_dt >> 16)
			|| p.dp != u16(d.m_dpr) || p.flags != flags || p.level != u8(d.m_ipl) || p.asks != u16(d.m_line_irq >> 4) || memcmp(ram, p.ram, sizeof(ram)) || !(logs[0] == logs[1]);
		// Two slips of MAME's: a decimal subtraction from B takes its upper half from A, and a block move with M set doesn't carry from A's lower half to its upper
		if (bad && p.clock == took && p.pc == u16(d.m_pc) && ((p.b != b && p.a == a && before.flags & 8) || (p.a != a && p.b == b && m2 && p.flags & 32))) { slips++; continue; }
		static long by[256];
		if (bad && ++wrong && by[code]++ < 2 && told++ < 30) {
			printf("%02x %02x %02x at %06x, flags %02x: cycles %d/%d a %04x/%04x b %04x/%04x x %04x/%04x y %04x/%04x s %04x/%04x pc %04x/%04x pg %02x/%02x dt %02x/%02x dp %04x/%04x flags %02x/%02x ram %d\n", code,
				memory[at + 1], memory[at + 2], at, before.flags, int(p.clock), took, p.a, a, p.b, b, p.x, ix, p.y, iy, p.s, u16(d.m_s), p.pc, u16(d.m_pc), p.pg, u8(d.m_pg >> 16), p.dt, u8(d.m_dt >> 16), p.dp,
				u16(d.m_dpr), p.flags, flags, memcmp(ram, p.ram, sizeof(ram)));
			for (size_t i = 0; i < std::max(logs[0].size(), logs[1].size()); i++) {
				if (i < logs[1].size() && i < logs[0].size() && logs[0][i] == logs[1][i]) continue;
				if (i < logs[1].size()) printf("   %d:%06x=%02x", logs[1][i].kind, logs[1][i].at, logs[1][i].data);
				if (i < logs[0].size()) printf(" / %d:%06x=%02x", logs[0][i].kind, logs[0][i].at, logs[0][i].data);
				printf("\n");
			}
		}
	}
	int never = 0;
	for (int i = 0; i < 256; i++) never += !kinds[i];
	printf("%ld cases compared, %ld wrong, %ld with an interrupt, %d instructions left out, %ld slips of MAME's\n", all, wrong, asked, never, slips);
	return wrong != 0;
}
