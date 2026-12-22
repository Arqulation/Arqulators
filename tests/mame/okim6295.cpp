/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// MAME's own MSM6295 (src/devices/sound/okim6295.cpp in the tree ARQULATORS_MAME names) behind C functions,
// for tests/msm6295lock.c.
#include "sound/okiadpcm.cpp"
#include "sound/okim6295.cpp"

const device_type_shim QSOUND{};

namespace {
struct Chip : okim6295_device {
	Chip(uint32_t clock, bool pin7) : okim6295_device({}, "", nullptr, clock, pin7 ? PIN7_HIGH : PIN7_LOW) {}
	void power() { device_start(); device_reset(); }
	void reset() { device_reset(); }
	void run() { sound_stream_update(stream); }
};
Chip* chip;
}

extern "C" {
void mameOkiPower(uint32_t clock, bool pin7, uint8_t (*rom)(uint32_t a)) {
	delete chip;
	chip = new Chip(clock, pin7);
	chip->rom = rom;
	chip->power();
}
void mameOkiReset(void) { chip->reset(); }
void mameOkiWrite(uint8_t data) { chip->write(data); }
uint8_t mameOkiRead(void) { return chip->read(); }
void mameOkiPin7(bool high) { chip->set_pin7(high); }
uint32_t mameOkiRate(void) { return chip->stream.rate; }
void mameOkiRun(float* out, int n) {
	std::fill_n(out, n, 0.0f);
	chip->stream.buffer = out;
	chip->stream.count = n;
	chip->run();
}
}
