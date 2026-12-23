/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What MAME's m68kcpu.cpp and m68kops.cpp need of MAME's emu.h, to be built by themselves from a MAME source tree for
// the lockstep test (tests/m68020lock.c). Written for it; none of it is MAME's. The one address space is a memory of
// 16 MB that the test gives, and save states, the debugger, logs and address maps are nothing.
#ifndef ARQULATORS_TESTS_MAME_M68020_EMU_H
#define ARQULATORS_TESTS_MAME_M68020_EMU_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s8 = int8_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;
using offs_t = u32;

#define ATTR_COLD
#define ATTR_HOT
#define ATTR_FORCE_INLINE
#define NAME(x) 0
#define STRUCT_MEMBER(s, m) 0
#define FUNC(x) &x, #x

enum endianness_t { ENDIANNESS_LITTLE, ENDIANNESS_BIG };
enum { AS_PROGRAM, AS_DATA, AS_IO, AS_OPCODES };
enum { STATE_GENPC = -1, STATE_GENPCBASE = -2, STATE_GENFLAGS = -3 };
enum { CLEAR_LINE, ASSERT_LINE, HOLD_LINE };
constexpr int INPUT_LINE_NMI = 32;
constexpr bool WORD_ALIGNED(offs_t a) { return !(a & 1); }
constexpr bool DWORD_ALIGNED(offs_t a) { return !(a & 3); }

template<typename T, typename U> constexpr T BIT(T x, U n) { return (x >> n) & T(1); }
template<typename T, typename U, typename V> constexpr T BIT(T x, U n, V w) { return (x >> n) & ((T(1) << w) - 1); }
template<typename T, typename U> constexpr T make_bitmask(U n) { return T((u64(1) << n) - 1); }
constexpr u32 rotl_32(u32 v, int n) { return v << (n & 31) | v >> (-n & 31); }
constexpr u32 rotr_32(u32 v, int n) { return v >> (n & 31) | v << (-n & 31); }

// The memory, and the log of what is written to it (tests/m68020lock.c)
extern "C" {
extern u8 theirMemory[1 << 24];
void theirWrote(u32 address, u8 data);
void theirRead(u32 address, int size);
int theirVector(int level);
[[noreturn]] void theirEnd(const char* why);
}

struct memory_side {
	static u32 get(offs_t a, int size) {
		u32 v = 0;
		for (int i = 0; i < size; i++) v = v << 8 | theirMemory[(a + i) & 0xFFFFFF];
		return v;
	}
	static u32 read(offs_t a, int size) { theirRead(a, size); return get(a, size); }
	static void put(offs_t a, u32 data, u32 mask) {
		for (int i = 0; i < 4; i++) {
			if (mask >> (24 - 8 * i) & 0xFF) {
				theirWrote((a + i) & 0xFFFFFF, u8(data >> (24 - 8 * i)));
			}
		}
	}
	u8 read_byte(offs_t a) { return u8(read(a, 1)); }
	u16 read_word(offs_t a, u16 = 0xFFFF) { return u16(read(a, 2)); }
	u16 read_word_unaligned(offs_t a) { return u16(read(a, 2)); }
	u32 read_dword(offs_t a, u32 = 0xFFFFFFFF) { return read(a, 4); }
	u32 read_dword_unaligned(offs_t a) { return read(a, 4); }
	void write_byte(offs_t a, u8 data) { theirWrote(a & 0xFFFFFF, data); }
	void write_word(offs_t a, u16 data, u16 = 0xFFFF) { put(a, u32(data) << 16, 0xFFFF0000); }
	void write_word_unaligned(offs_t a, u16 data) { write_word(a, data); }
	void write_dword(offs_t a, u32 data, u32 mask = 0xFFFFFFFF) { put(a, data, mask); }
	void write_dword_unaligned(offs_t a, u32 data) { write_dword(a, data); }
};
struct memory_program : memory_side {  // (what is fetched isn't logged)
	u16 read_word(offs_t a) { return u16(get(a, 2)); }
	u32 read_dword(offs_t a) { return get(a, 4); }
};
template<int, int, int, endianness_t> struct memory_access {
	using cache = memory_program;
	using specific = memory_side;
};
struct address_space : memory_side {
	bool processor = false;  // the space that the interrupts' vectors are read from
	template<typename T> void cache(T&) {}
	template<typename T> void specific(T&) {}
	u8 read_byte(offs_t a) { return processor ? u8(theirVector(a >> 1 & 7)) : memory_side::read_byte(a); }
};

struct address_map {
	struct entry { template<typename... A> void m(A&&...) {} };
	entry operator()(offs_t, offs_t) { return {}; }
};
struct address_map_constructor { template<typename... A> address_map_constructor(A&&...) {} };
struct address_space_config {
	template<typename... A> address_space_config(A&&...) {}
	int addr_width() const { return 24; }
};
struct machine_config {};
using device_type = int;
struct device_state_entry { int index() const { return 0; } };
namespace util { struct disasm_interface { virtual ~disasm_interface() = default; }; }
template<typename... A> std::string string_format(const char*, A&&...) { return {}; }
template<typename... A> [[noreturn]] void fatalerror(const char* why, A&&...) { theirEnd(why); }

class device_t {
public:
	virtual ~device_t() = default;
	const char* tag() const { return ""; }

protected:
	struct context {
		bool side_effects_disabled() const { return false; }
		const char* describe_context() const { return ""; }
	};
	context machine() const { return {}; }
	template<typename... A> void logerror(A&&...) const {}
	template<typename... A> void save_item(A&&...) {}
	virtual void device_start() {}
	virtual void device_reset() {}
	virtual void device_stop() {}
	virtual void device_pre_save() {}
	virtual void device_post_load() {}
};
struct devcb_write_line {
	devcb_write_line(device_t&) {}
	int bind() { return 0; }
	void operator()(int) {}
};
struct device_memory_interface { using space_config_vector = std::vector<std::pair<int, const address_space_config*>>; };

class cpu_device : public device_t {
public:
	cpu_device(const machine_config&, device_type, const char*, device_t*, u32) {}

protected:
	struct state_shim {
		state_shim& mask(u32) { return *this; }
		state_shim& callimport() { return *this; }
		state_shim& callexport() { return *this; }
		state_shim& noshow() { return *this; }
		state_shim& formatstr(const char*) { return *this; }
	};
	using space_config_vector = device_memory_interface::space_config_vector;
	template<typename... A> state_shim state_add(A&&...) { return {}; }
	address_space& space(int n) { return n == AS_PROGRAM ? memory : processor; }
	bool has_space(int) const { return false; }
	bool has_configured_map(int) const { return false; }
	void set_icountptr(int&) {}
	void standard_irq_callback(int, offs_t) {}
	void debugger_instruction_hook(offs_t) {}
	void debugger_exception_hook(int) {}
	void debugger_privilege_hook() {}
	void debugger_wait_hook() {}
	virtual u32 execute_min_cycles() const noexcept { return 1; }
	virtual u32 execute_max_cycles() const noexcept { return 1; }
	virtual void execute_run() {}
	virtual void execute_set_input(int, int) {}
	virtual bool execute_input_edge_triggered(int) const noexcept { return false; }
	virtual std::unique_ptr<util::disasm_interface> create_disassembler() { return nullptr; }
	virtual space_config_vector memory_space_config() const { return {}; }
	virtual void state_import(const device_state_entry&) {}
	virtual void state_export(const device_state_entry&) {}
	virtual void state_string_export(const device_state_entry&, std::string&) const {}
	virtual bool memory_translate(int, int, offs_t&, address_space*&) { return true; }

	address_space memory, processor{ {}, true };
};

// (The disassembler isn't built.)
#define MAME_CPU_M68000_M68KDASM_H
struct m68k_disassembler : util::disasm_interface {
	enum { TYPE_68000, TYPE_68020 };
	m68k_disassembler(int) {}
};

#endif
