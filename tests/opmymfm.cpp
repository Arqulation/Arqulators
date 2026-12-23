/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// ymfm's YM2151 behind a C interface, for opmlockstep.c, with the machine's side of it: the clock, the
// timers and the busy flag. Built with ymfm's own sources, from where ARQULATORS_YMFM says.
#include "ymfm_opm.h"

namespace {
class Machine : public ymfm::ymfm_interface {
public:
	Machine() : chip(*this) {
		chip.reset();
	}

	void ymfm_set_timer(uint32_t timer, int32_t clocks) override {
		due[timer] = clocks < 0 ? UINT64_MAX : now + (uint64_t) clocks;
	}
	void ymfm_set_busy_end(uint32_t clocks) override {
		busyEnd = now + clocks;
	}
	bool ymfm_is_busy() override {
		return now < busyEnd;
	}
	void ymfm_update_irq(bool level) override {
		irq = level;
	}
	void ymfm_external_write(ymfm::access_class type, uint32_t, uint8_t data) override {
		if (type == ymfm::ACCESS_IO) {
			pins = data;
		}
	}

	// To a clock, with what comes on the way in its order: a sample ahead of a timer at the same clock
	unsigned run(unsigned clocks, int16_t* out) {
		uint64_t const end = now + clocks;
		unsigned made = 0;
		for (;;) {
			uint64_t const sample = (now / 64 + 1) * 64;
			uint64_t const timer = due[0] < due[1] ? due[0] : due[1];
			if (sample > end && timer > end) {
				now = end;
				return made;
			}
			if (sample <= timer) {
				ymfm::ym2151::output_data data;
				now = sample;
				chip.generate(&data);
				*out++ = (int16_t) data.data[0];
				*out++ = (int16_t) data.data[1];
				++made;
				// (A timer at this clock is still due: it is let go before the next sample.)
				expire();
			} else {
				now = timer;
				expire();
			}
		}
	}

	uint64_t now = 0;
	uint64_t due[2] = {UINT64_MAX, UINT64_MAX};
	uint64_t busyEnd = 0;
	bool irq = false;
	uint8_t pins = 0;
	ymfm::ym2151 chip;

private:
	void expire() {
		for (unsigned timer = 0; timer < 2; ++timer) {
			if (due[timer] == now) {
				due[timer] = UINT64_MAX;
				m_engine->engine_timer_expired(timer);
			}
		}
	}
};

Machine* machine;
}  // namespace

extern "C" {
void ymfmPower(void) {
	delete machine;
	machine = new Machine;
}

void ymfmReset(void) {
	machine->chip.reset();
	machine->pins = 0;
}

void ymfmWrite(unsigned address, unsigned data) {
	machine->chip.write_address((uint8_t) address);
	machine->chip.write_data((uint8_t) data);
}

unsigned ymfmRun(unsigned clocks, int16_t* out) {
	return machine->run(clocks, out);
}

unsigned ymfmStatus(void) {
	return machine->chip.read_status();
}

unsigned ymfmIrq(void) {
	return machine->irq;
}

unsigned ymfmPins(void) {
	return machine->pins;
}

// Samples alone, for the speed
int64_t ymfmGenerate(unsigned samples) {
	ymfm::ym2151::output_data data[64];
	machine->chip.generate(data, samples);
	return data[0].data[0] + data[samples - 1].data[1];
}
}
