/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The SCC's steps (scc.h has its state). Included by each machine after it defines:
//   SCC_NAME(x)   a prefix for the functions made here (e.g. msxScc##x)
// and gets:
//   SCC_NAME(Power)(s)
//   SCC_NAME(Read)(s, address), SCC_NAME(Write)(s, address, data): its 256 bytes, the low byte of the
//     address: 00-7F the waves (the last 32 bytes the fourth's and the fifth's), 80-89 the periods, low
//     byte first, 8A-8E the volumes, 8F the channels on, 90-9F the same again, E0-FF the test register.
//     The registers can't be read.
//   SCC_NAME(ReadI)(s, address, own), SCC_NAME(WriteI)(s, address, data, own): the same for the SCC-I (the
//       K052539), laid out as the SCC is or in its own way.
//   SCC_NAME(Run)(s, clocks): the chip clocks clocks on. Gives the sum of its output over them, each
//     clock's output being the channels' levels added up (-640 to 635), so the machine divides by the
//     clocks it asked for, or adds several runs up first. The result is exact however the time is cut up.
//   SCC_NAME(Loaded)(s): after a save state is put back into s, to bring what it says into range.
// The machine runs the chip up to the CPU before it reads or writes it.
//
// A channel steps through its wave every period + 1 clocks, and stops where it is with a period under 9.
// Its level is its wave's byte times its volume, over 16, rounded down. Writing a period starts the step
// it is in again. Of the test register: bits 0 and 1 cut the period to its high 4 or low 8 bits, bit 5
// makes writing a period start the wave again too, bit 6 has the waves read as they stand in their steps
// and not be written, and bit 7 the same for the last wave alone. None of this is Konami's word.

#include <stdbool.h>
#include <string.h>

static void SCC_NAME(Power)(struct Scc* s) {
	memset(s, 0, sizeof(*s));
	memset(s->volume, 15, sizeof(s->volume));
}

static inline unsigned SCC_NAME(Period)(const struct Scc* s, int n) {
	return s->test & 2 ? s->period[n] & 0xFFu : s->test & 1 ? s->period[n] >> 8 : s->period[n];
}

static __attribute__((unused)) uint8_t SCC_NAME(Read)(struct Scc* s, unsigned address) {
	address &= 0xFF;
	if (address < 0x80) {
		unsigned const n = address >> 5;
		unsigned at = address;
		if (s->test & 0x40) {
			// Of the last two channels, which share the wave, the fifth's step unless bit 7 is set too
			at += s->position[n == 3 && !(s->test & 0x80) ? 4 : n];
		} else if ((s->test & 0x80) && n == 3) {
			at += s->position[3];
		}
		return (uint8_t) s->wave[n][at & 31];
	}
	// Reading the test register sets it to what's on the bus, which nothing drives
	if (address >= 0xE0) {
		s->test = 0xFF;
	}
	return 0xFF;
}

static void SCC_NAME(Write)(struct Scc* s, unsigned address, uint8_t data) {
	address &= 0xFF;
	if (address < 0x80) {
		unsigned const n = address >> 5;
		if ((s->test & 0x40) || ((s->test & 0x80) && n == 3)) {
			return;
		}
		s->wave[n][address & 31] = (int8_t) data;
		if (n == 3) {
			s->wave[4][address & 31] = (int8_t) data;
		}
	} else if (address < 0xA0) {
		address &= 15;
		if (address < 10) {
			unsigned const n = address >> 1;
			s->period[n] = (uint16_t) (address & 1 ? (s->period[n] & 0xFF) | (data & 15) << 8 : (s->period[n] & 0xF00) | data);
			s->count[n] = 0;
			if (s->test & 0x20) {
				s->position[n] = 0;
			}
		} else if (address < 15) {
			s->volume[address - 10] = data & 15;
		} else {
			s->keys = data & 31;
		}
	} else if (address >= 0xE0) {
		s->test = data;
	}
}

// The K052539's (the SCC-I): laid out nearly as the SCC, or in its own way, with five waves in a row and the
// rest 20 (hexadecimal) further on. The test register is at C0 in both, and its bit 7 does nothing.
static __attribute__((unused)) uint8_t SCC_NAME(ReadI)(struct Scc* s, unsigned address, bool own) {
	address &= 0xFF;
	if (address < 0xA0) {
		// (As the SCC, the fifth wave can still be read)
		unsigned const n = address >> 5;
		if (!own && n == 4) {
			return 0xFF;
		}
		return (uint8_t) s->wave[n][(address + (s->test & 0x40 ? s->position[n] : 0)) & 31];
	}
	if (!own && address < 0xC0) {
		return (uint8_t) s->wave[4][(address + (s->test & 0x40 ? s->position[4] : 0)) & 31];
	}
	if ((address & 0xE0) == 0xC0) {
		s->test = 0x7F;
	}
	return 0xFF;
}

static __attribute__((unused)) void SCC_NAME(WriteI)(struct Scc* s, unsigned address, uint8_t data, bool own) {
	address &= 0xFF;
	unsigned const rest = own ? 0xA0 : 0x80;
	if ((address & 0xE0) == 0xC0) {
		s->test = data & 0x7F;
	} else if ((address & 0xE0) == rest) {
		SCC_NAME(Write)(s, 0x80 | (address & 31), data);
	} else if (address < rest && !(s->test & 0x40)) {
		s->wave[address >> 5][address & 31] = (int8_t) data;
		if (!own && address >= 0x60) {
			s->wave[4][address & 31] = (int8_t) data;
		}
	}
}

static inline int32_t SCC_NAME(Level)(const struct Scc* s, int n) {
	return (s->wave[n][s->position[n]] * s->volume[n]) >> 4;
}

static int32_t SCC_NAME(Run)(struct Scc* s, uint32_t clocks) {
	int32_t sum = 0;
	for (int n = 0; n < SCC_CHANNELS; n++) {
		bool const heard = (s->keys >> n & 1) && s->volume[n];
		unsigned const period = SCC_NAME(Period)(s, n);
		if (period < 9) {
			sum += heard ? SCC_NAME(Level)(s, n) * (int32_t) clocks : 0;
			continue;
		}
		if (!heard) {
			uint32_t const at = s->count[n] + clocks;
			s->position[n] = (uint8_t) ((s->position[n] + at / (period + 1)) & 31);
			s->count[n] = (uint16_t) (at % (period + 1));
			continue;
		}
		uint32_t left = clocks;
		while (left) {
			// (A count past a period the test register has just cut ends its step at once)
			uint32_t const step = s->count[n] > period ? 0 : period + 1 - s->count[n];
			if (left < step) {
				sum += SCC_NAME(Level)(s, n) * (int32_t) left;
				s->count[n] = (uint16_t) (s->count[n] + left);
				break;
			}
			sum += SCC_NAME(Level)(s, n) * (int32_t) step;
			left -= step;
			s->count[n] = 0;
			s->position[n] = (s->position[n] + 1) & 31;
		}
	}
	return sum;
}

// After a save state is put back: each field to the bits it has. (No-ops for a state the chip saved.)
static __attribute__((unused)) void SCC_NAME(Loaded)(struct Scc* s) {
	for (int n = 0; n < SCC_CHANNELS; n++) {
		s->period[n] &= 0xFFF;
		s->count[n] &= 0xFFF;
		s->position[n] &= 31;
		s->volume[n] &= 15;
	}
	s->keys &= 31;
}
