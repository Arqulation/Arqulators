/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// MAME's own QSound HLE (src/devices/sound/qsoundhle.cpp in the tree ARQULATORS_MAME names) behind C
// functions, for tests/qsoundlock.c. The DSP ROM it reads is a private member, so its members are opened
// up here.
#include "emu.h"
#include "dirom.h"
#include <new>
#define private public
#include "sound/qsoundhle.h"
#undef private
#include "sound/qsoundhle.cpp"

const device_type_shim QSOUND{};

namespace {
struct Chip : qsound_hle_device {
	Chip() : qsound_hle_device({}, "", nullptr) {}
	void power() { device_start(); device_reset(); }
	void reset() { device_reset(); }
	void run() { sound_stream_update(stream); }
};
alignas(Chip) unsigned char storage[sizeof(Chip)];
Chip* chip;
}

extern "C" {
void mameQsoundPower(uint8_t (*rom)(uint32_t a), const uint16_t* dsp) {
	if (chip) {
		chip->~Chip();
	}
	std::fill(std::begin(storage), std::end(storage), 0);  // (what the device doesn't set at power-on)
	chip = new (storage) Chip;
	chip->rom = rom;
	chip->m_dsp_rom.base = dsp;
	chip->power();
}
void mameQsoundReset(void) { chip->reset(); }
void mameQsoundWrite(unsigned offset, uint8_t data) { chip->qsound_w(offset, data); }
uint8_t mameQsoundRead(void) { return chip->qsound_r(); }
uint32_t mameQsoundRate(void) { return chip->stream.rate; }
void mameQsoundRun(float* out, int n) {
	chip->stream.buffer = out;
	chip->stream.count = n;
	chip->run();
}
}
