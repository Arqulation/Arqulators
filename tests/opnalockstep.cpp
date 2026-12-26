/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The YM2608 (snd/opna) beside ymfm's, given the same writes to its drums, its samples and their memory: opnalockstep [seed] [samples]. What each
// puts out, its status and what's read of its memory must be the same. (Its FM and timers are snd/opn's, with tests of their own: silent here.)

#include "ymfm_opn.h"

extern "C" {
#include "opna.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

namespace {
uint8_t drums[OPNA_DRUMS], ours[0x40000], theirs[0x40000];

class Machine : public ymfm::ymfm_interface {
public:
	uint8_t ymfm_external_read(ymfm::access_class type, uint32_t address) override {
		return type == ymfm::ACCESS_ADPCM_A ? drums[address % sizeof(drums)] : address < sizeof(theirs) ? theirs[address] : 0;
	}
	void ymfm_external_write(ymfm::access_class type, uint32_t address, uint8_t data) override {
		if (type == ymfm::ACCESS_ADPCM_B && address < sizeof(theirs)) {
			theirs[address] = data;
		}
	}
};
}

int main(int argc, char** argv) {
	std::mt19937 random(argc > 1 ? (unsigned) atoi(argv[1]) : 1);
	long const samples = argc > 2 ? atol(argv[2]) : 1000000;
	for (unsigned i = 0; i < sizeof(ours); i++) {
		ours[i] = theirs[i] = (uint8_t) random();
	}
	for (uint8_t& byte : drums) {
		byte = (uint8_t) random();
	}
	Machine machine;
	ymfm::ym2608 chip(machine);
	chip.set_fidelity(ymfm::OPN_FIDELITY_MIN);
	chip.reset();
	static struct Opna y;
	struct OpnaMemory const memory = { drums, { ours, ours, sizeof(ours) } };
	opnaPower(&y);
	auto write = [&](unsigned address, unsigned data) {
		unsigned const pair = address >> 7 & 2;
		for (unsigned odd = 0; odd < 2; odd++) {
			chip.write(pair | odd, (uint8_t) (odd ? data : address));
			opnaWrite(&y, &memory, pair | odd, (uint8_t) (odd ? data : address));
		}
	};
	long loud = 0, reads = 0, ends = 0;
	for (long n = 0; n < samples; n++) {
		switch (random() % 64) {
		case 0: write(0x10, random() & 0xBF); break;
		case 1: write(0x11, random() | 0x30); break;
		case 2: write(0x18 + random() % 6, random() | 0xD0); break;
		case 3: {  // a short stretch of samples, played or gone over by the processor
			unsigned const start = random() & 0x1FFF, kind = random() % 8;
			static const uint8_t controls[8] = { 0xA0, 0xB0, 0x20, 0x60, 0x30, 0x70, 0x80, 0x01 };
			write(0x101, (random() & 0xC0) | (random() & 3));
			write(0x102, start), write(0x103, start >> 8);
			write(0x104, start + random() % 8), write(0x105, start >> 8);
			write(0x10C, 0xFF), write(0x10D, 0xFF);
			write(0x109, random()), write(0x10A, random() | 0x40), write(0x10B, random());
			write(0x100, controls[kind]);
			break;
		}
		case 4: write(0x110, random() & 1 ? 0x80 : random() & 0x1F); break;
		case 5: case 6: case 7: case 8: write(0x108, random()); break;
		case 9: case 10: case 11: case 12: {
			for (unsigned i = random() % 40; i--; reads++) {
				chip.write(2, 8), opnaWrite(&y, &memory, 2, 8);
				int const a = chip.read(3), b = opnaRead(&y, &memory, 3);
				if (a != b) {
					printf("sample %ld: read %02x, ymfm's %02x\n", n, b, a);
					return 1;
				}
			}
			break;
		}
		}
		ymfm::ym2608::output_data out[3];
		chip.generate(out, 3);
		int32_t mine[2];
		opnaClock(&y, &memory, mine);
		int const status = chip.read(2) & 0x7F, own = opnaRead(&y, &memory, 2);
		loud += mine[0] || mine[1];
		ends += own >> 2 & 1;
		if (mine[0] != out[2].data[0] || mine[1] != out[2].data[1] || status != own) {
			printf("sample %ld: %d %d status %02x, ymfm's %d %d %02x\n", n, mine[0], mine[1], own, out[2].data[0], out[2].data[1], status);
			return 1;
		}
	}
	if (memcmp(ours, theirs, sizeof(ours))) {
		printf("their memories differ\n");
		return 1;
	}
	printf("%ld samples the same: %ld heard, %ld with an end shown, %ld bytes read\n", samples, loud, ends, reads);
	return 0;
}
