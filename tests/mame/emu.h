/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What MAME's okim6295.cpp, okiadpcm.cpp and qsoundhle.cpp need of MAME's emu.h, to be built by themselves
// from a MAME source tree for the lockstep tests (tests/msm6295lock.c, tests/qsoundlock.c). Written for
// them; none of it is MAME's. A stream here is a buffer the test reads, a ROM is a function the test gives,
// and save states, logs and ROM loading are nothing.
#ifndef ARQULATORS_TESTS_MAME_EMU_H
#define ARQULATORS_TESTS_MAME_EMU_H

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <limits>

// (qsoundhle.cpp only wants the address of the other QSound device's type.)
#define MAME_SOUND_QSOUND_H
#define MAME_CPU_DSP16_DSP16_H

#define ATTR_COLD
#define DEVICE_SELF ""

using offs_t = uint32_t;
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using s32 = int32_t;

struct device_type_shim {};
#define DECLARE_DEVICE_TYPE(type, name) extern const device_type_shim type;
#define DEFINE_DEVICE_TYPE(type, name, shortname, fullname) const device_type_shim type{};
extern const device_type_shim QSOUND;

struct machine_config {};
struct validity_checker {};
struct tiny_rom_entry {};
#define ROM_START(name) static const tiny_rom_entry rom_##name[] = {
#define ROM_REGION16_LE(...)
#define ROM_LOAD16_WORD(...)
#define ROM_IGNORE(...)
#define ROM_END {} };
#define ROM_NAME(name) rom_##name

#define NAME(x) 0
#define STRUCT_MEMBER(s, m) 0

// MAME 0.289's sound_stream in what these devices call: floats where 1.0 is full scale, an integer divided
// by its full scale in double precision first
class sound_stream {
public:
	using sample_t = float;
	int samples() const { return count; }
	void put_int(s32 output, s32 index, s32 sample, s32 max) { buffer[index * outputs + output] = double(sample) / max; }
	void add_int(s32 output, s32 index, s32 sample, s32 max) { buffer[index * outputs + output] += double(sample) / max; }
	void update() {}
	void set_sample_rate(u32 hz) { rate = hz; }

	float* buffer = nullptr;
	int count = 0, outputs = 0;
	u32 rate = 0;
};

class device_t {
public:
	device_t(const machine_config&, const device_type_shim&, const char*, device_t*, u32 clock) : hertz(clock) {}
	virtual ~device_t() = default;
	u32 clock() const { return hertz; }
	bool started() const { return stream.outputs != 0; }

	sound_stream stream;

protected:
	virtual void device_validity_check(validity_checker&) const {}
	virtual void device_start() = 0;
	virtual void device_reset() {}
	virtual void device_post_load() {}
	virtual void device_clock_changed() {}
	virtual const tiny_rom_entry* device_rom_region() const { return nullptr; }

	struct context {
		const char* describe_context() const { return ""; }
	};
	context machine() const { return {}; }
	template<typename... A> void logerror(A&&...) const {}
	template<typename... A> void save_item(A&&...) {}
	sound_stream* stream_alloc(int, int outputs, u32 rate) {
		stream.outputs = outputs;
		stream.rate = rate;
		return &stream;
	}

private:
	u32 hertz;
};

template<typename... A> void osd_printf_error(A&&...) {}

class device_sound_interface {
public:
	device_sound_interface(const machine_config&, device_t&) {}
	virtual ~device_sound_interface() = default;

protected:
	virtual void sound_stream_update(sound_stream&) = 0;
};

struct optional_memory_region {
	optional_memory_region(device_t&, const char*) {}
};

template<typename T> struct required_region_ptr {
	required_region_ptr(device_t&, const char*) {}
	const T& operator[](offs_t a) const { return base[a]; }
	const T* base = nullptr;
};

#endif
