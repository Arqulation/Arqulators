/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What MAME's nec.cpp, v25.cpp and v25sfr.cpp need of MAME's emu.h, to be built by themselves from a MAME source tree for the
// lockstep test (tests/neclock.c). Written for it; none of it is MAME's. The program's space and the I/O are the test's; the
// registers on the chip go through MAME's own address map; save states, the debugger and logs are nothing.
#ifndef ARQULATORS_TESTS_MAME_NEC_EMU_H
#define ARQULATORS_TESTS_MAME_NEC_EMU_H

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using s8 = int8_t;
using s16 = int16_t;
using s32 = int32_t;
using offs_t = u32;

#define __EMU_H__  // (logmacro.h asks for it)
#define ATTR_COLD
#define NAME(x) 0
#define FUNC(x) &x, #x
#define DECLARE_DEVICE_TYPE(type, name) extern const int type;
#define DEFINE_DEVICE_TYPE(type, name, tag, text) const int type = 0;
#define TIMER_CALLBACK_MEMBER(name) void name(s32 param)

enum endianness_t { ENDIANNESS_LITTLE, ENDIANNESS_BIG };
enum { AS_PROGRAM, AS_DATA, AS_IO };
enum { TR_READ, TR_WRITE, TR_FETCH };
enum { STATE_GENPC = -1, STATE_GENPCBASE = -2, STATE_GENFLAGS = -3 };
enum { CLEAR_LINE, ASSERT_LINE, HOLD_LINE };
constexpr int INPUT_LINE_NMI = 32;

template<typename T, typename U> constexpr T BIT(T x, U n) { return (x >> n) & T(1); }
template<typename T, typename U, typename V> constexpr T BIT(T x, U n, V w) { return (x >> n) & ((T(1) << w) - 1); }

// The test's memory and I/O, a byte at a time
extern "C" {
u8 theirRead(u32 address);
void theirWrite(u32 address, u8 data);
u8 theirIn(u16 port);
void theirOut(u16 port, u8 data);
u8 theirVector(void);
}

class device_t;
struct address_map {
	struct entry {
		offs_t start, end;
		u16* ram_ = nullptr;
		std::function<u16(offs_t)> get;
		std::function<void(offs_t, u16, u16)> put;
		bool wide = false;
		device_t* device;
		std::vector<std::vector<u16>>* memories;
		entry& ram() { return *this; }
		entry& unmapw() { return *this; }
		entry& unmaprw() { return *this; }
		entry& share(const char*) { memories->emplace_back((end - start + 1) / 2); ram_ = memories->back().data(); return *this; }
		template<typename T> void reads(u8 (T::*f)()) { get = [this, f](offs_t) { return (static_cast<T*>(device)->*f)(); }; }
		template<typename T> void reads(u8 (T::*f)(offs_t)) { get = [this, f](offs_t a) { return (static_cast<T*>(device)->*f)(a); }; }
		template<typename T> void reads(u16 (T::*f)()) { wide = true; get = [this, f](offs_t) { return (static_cast<T*>(device)->*f)(); }; }
		template<typename T> void writes(void (T::*f)(u8)) { put = [this, f](offs_t, u16 d, u16) { (static_cast<T*>(device)->*f)(u8(d)); }; }
		template<typename T> void writes(void (T::*f)(offs_t, u8)) { put = [this, f](offs_t a, u16 d, u16) { (static_cast<T*>(device)->*f)(a, u8(d)); }; }
		template<typename T> void writes(void (T::*f)(u16)) { wide = true; put = [this, f](offs_t, u16 d, u16) { (static_cast<T*>(device)->*f)(d); }; }
		template<typename T> void writes(void (T::*f)(offs_t, u16, u16)) { wide = true; put = [this, f](offs_t a, u16 d, u16 m) { (static_cast<T*>(device)->*f)(a, d, m); }; }
		template<typename F> entry& r(F f, const char*) { reads(f); return *this; }
		template<typename F> entry& w(F f, const char*) { writes(f); return *this; }
		template<typename F, typename G> entry& rw(F f, const char*, G g, const char*) { reads(f); writes(g); return *this; }
	};
	device_t* device = nullptr;
	std::vector<std::unique_ptr<entry>> entries;
	std::vector<std::vector<u16>> memories;
	address_map() { memories.reserve(16); }
	entry& operator()(offs_t start, offs_t end) {
		entries.push_back(std::make_unique<entry>());
		entry& e = *entries.back();
		e.start = start, e.end = end, e.device = device, e.memories = &memories;
		return e;
	}
	entry* at(offs_t a) {
		for (auto& e : entries) {
			if (a >= e->start && a <= e->end) return e.get();
		}
		return nullptr;
	}
};
struct address_map_constructor { template<typename... A> address_map_constructor(A&&...) {} };
struct address_space_config {
	int width = 8;
	template<typename... A> address_space_config(const char*, endianness_t, int data, A&&...) : width(data) {}
	template<typename... A> address_space_config(A&&...) {}
};

struct address_space {
	int kind = AS_PROGRAM, width = 8;
	address_map map;
	int data_width() const { return width; }
	int addr_width() const { return width; }  // (v25.cpp's DMA asks for this where it means the data's: so a V25's word takes 8 clocks, not 4)
	template<typename T> void cache(T& t) { t.of = this; }
	template<typename T> void specific(T& t) { t.of = this; }
	u8 read_byte(offs_t a) {
		if (kind == AS_PROGRAM) return theirRead(a & 0xFFFFF);
		if (kind == AS_IO) return theirIn(u16(a));
		address_map::entry* const e = map.at(a);
		if (!e) return 0;
		if (e->ram_) return u8(e->ram_[(a - e->start) >> 1] >> (a & 1) * 8);
		return !e->get ? 0 : e->wide ? u8(e->get(a - e->start) >> (a & 1) * 8) : u8(e->get(a - e->start));
	}
	void write_byte(offs_t a, u8 data) {
		if (kind == AS_PROGRAM) return theirWrite(a & 0xFFFFF, data);
		if (kind == AS_IO) return theirOut(u16(a), data);
		address_map::entry* const e = map.at(a);
		if (!e) return;
		if (e->ram_) {
			u16& w = e->ram_[(a - e->start) >> 1];
			w = u16(a & 1 ? (w & 0x00FF) | data << 8 : (w & 0xFF00) | data);
		} else if (e->put) {
			unsigned const up = e->wide ? (a & 1) * 8 : 0;
			e->put(a - e->start, u16(data << up), u16(0xFF << up));
		}
	}
	u16 read_word(offs_t a) {
		address_map::entry* const e = kind == AS_DATA ? map.at(a) : nullptr;
		if (e && e->wide) return e->get ? e->get(a - e->start) : 0;
		u8 const low = read_byte(a);
		return u16(low | read_byte(a + 1) << 8);
	}
	void write_word(offs_t a, u16 data) {
		address_map::entry* const e = kind == AS_DATA ? map.at(a) : nullptr;
		if (e && e->wide) {
			if (e->put) e->put(a - e->start, data, 0xFFFF);
			return;
		}
		write_byte(a, u8(data));
		write_byte(a + 1, u8(data >> 8));
	}
	u16 read_word_unaligned(offs_t a) { return read_word(a); }
	void write_word_unaligned(offs_t a, u16 data) { write_word(a, data); }
};
struct memory_side {
	address_space* of = nullptr;
	address_space& space() { return *of; }
	u8 read_byte(offs_t a) { return of->read_byte(a); }
	u16 read_word(offs_t a) { return of->read_word(a); }
	void write_byte(offs_t a, u8 data) { of->write_byte(a, data); }
	void write_word(offs_t a, u16 data) { of->write_word(a, data); }
};
template<int, int, int, endianness_t> struct memory_access {
	using cache = memory_side;
	using specific = memory_side;
};

struct machine_config {};
using device_type = int;
struct device_state_entry { int index() const { return 0; } };
namespace util { struct disasm_interface { virtual ~disasm_interface() = default; }; }
template<typename... A> std::string string_format(const char*, A&&...) { return {}; }

struct attotime {  // in the chip's clocks here
	int64_t clocks = 0;
	static const attotime never;
};
inline const attotime attotime::never{ std::numeric_limits<int64_t>::max() };

class device_t {
public:
	virtual ~device_t() = default;
	int64_t clocks = 0;           // how many it has run for before this slice
	int* icount = nullptr;
	int slice = 0;
	virtual uint64_t execute_cycles_to_clocks(uint64_t cycles) const noexcept { return cycles; }
	virtual uint64_t execute_clocks_to_cycles(uint64_t n) const noexcept { return n; }
	int64_t time() const { return clocks + int64_t(execute_cycles_to_clocks(uint64_t(slice - *icount))); }

protected:
	struct context { bool side_effects_disabled() const { return false; } };
	context machine() const { return {}; }
	template<typename... A> void logerror(A&&...) const {}
	template<typename... A> void save_item(A&&...) {}
	virtual void device_start() {}
	virtual void device_reset() {}
	virtual void device_post_load() {}
};
struct emu_timer {
	device_t* device;
	std::function<void(s32)> call;
	int64_t at = std::numeric_limits<int64_t>::max(), period = 0;
	s32 param = 0;
	void adjust(attotime when, s32 p = 0, attotime again = {}) {
		at = when.clocks == attotime::never.clocks ? when.clocks : device->time() + when.clocks;
		param = p, period = again.clocks;
	}
};
struct devcb_read8 {
	std::function<u8()> call;
	u8 const other;
	devcb_read8(device_t&, u8 n) : other(n) {}
	int bind() { return 0; }
	u8 operator()() { return call ? call() : other; }
};
struct devcb_write8 {
	std::function<void(u8)> call;
	devcb_write8(device_t&) {}
	int bind() { return 0; }
	void operator()(u8 data) { if (call) call(data); }
};
template<int N, typename T> struct devcb_array {
	T one[N];
	template<typename... A> devcb_array(A&&... a) : one{ { std::forward<A>(a)... }, { std::forward<A>(a)... } } {}
	T& operator[](int i) { return one[i]; }
};
struct devcb_read16 {
	template<int N> using array = devcb_array<N, devcb_read16>;
	devcb_read16(device_t&, u16) {}
	int bind() { return 0; }
	u16 operator()(offs_t) { return 0xFFFF; }
};
struct devcb_write16 {
	template<int N> using array = devcb_array<N, devcb_write16>;
	devcb_write16(device_t&) {}
	int bind() { return 0; }
	void operator()(offs_t, u16) {}
};
template<typename T> struct shared_ptr_ {
	T* to = nullptr;
	shared_ptr_(device_t&, const char*) {}
	T& operator[](int i) { return to[i]; }
	const T& operator[](int i) const { return to[i]; }
};
template<typename T> using required_shared_ptr = shared_ptr_<T>;
template<typename T> using optional_shared_ptr = shared_ptr_<T>;

struct device_memory_interface { using space_config_vector = std::vector<std::pair<int, const address_space_config*>>; };

class cpu_device : public device_t {
public:
	cpu_device(const machine_config&, device_type, const char*, device_t*, u32) {}

	struct state_shim {
		state_shim& mask(u32) { return *this; }
		state_shim& callimport() { return *this; }
		state_shim& callexport() { return *this; }
		state_shim& noshow() { return *this; }
		state_shim& formatstr(const char*) { return *this; }
	};
	using space_config_vector = device_memory_interface::space_config_vector;
	template<typename... A> state_shim state_add(A&&...) { return {}; }
	template<typename T, typename... A> state_shim state_add(A&&...) { return {}; }
	address_space& space(int n) { return spaces[n]; }
	void set_icountptr(int& n) { icount = &n; }
	int standard_irq_callback(int, offs_t) { return theirVector(); }
	void debugger_instruction_hook(offs_t) {}
	void debugger_exception_hook(int) {}
	void debugger_wait_hook() {}
	attotime clocks_to_attotime(uint64_t n) const { return { int64_t(n) }; }
	void notify_clock_changed() {}
	template<typename T> emu_timer* timer_alloc(void (T::*f)(s32), const char*, T* self) {
		timers.push_back(std::make_unique<emu_timer>());
		timers.back()->device = this;
		timers.back()->call = [self, f](s32 p) { (self->*f)(p); };
		return timers.back().get();
	}
	virtual uint32_t execute_min_cycles() const noexcept { return 1; }
	virtual uint32_t execute_max_cycles() const noexcept { return 1; }
	virtual uint32_t execute_default_irq_vector(int) const noexcept { return 0; }
	virtual void execute_run() {}
	virtual void execute_set_input(int, int) {}
	virtual bool execute_input_edge_triggered(int) const noexcept { return false; }
	virtual std::unique_ptr<util::disasm_interface> create_disassembler() { return nullptr; }
	virtual space_config_vector memory_space_config() const { return {}; }
	virtual void state_import(const device_state_entry&) {}
	virtual void state_export(const device_state_entry&) {}
	virtual void state_string_export(const device_state_entry&, std::string&) const {}
	virtual bool memory_translate(int, int, offs_t&, address_space*&) { return true; }

	address_space spaces[3];
	std::vector<std::unique_ptr<emu_timer>> timers;
};

// (The disassembler isn't built.)
#define MAME_CPU_NEC_NECDASM_H
struct nec_disassembler : util::disasm_interface {
	struct config { virtual ~config() = default; virtual int get_mode() const = 0; };
	nec_disassembler(config*, const u8* = nullptr) {}
};

#endif
