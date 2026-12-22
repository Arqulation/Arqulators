/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// msm6295lock seed samples: the MSM6295 (snd/msm6295) beside MAME's own (tests/mame/okim6295.cpp, built from
// the tree ARQULATORS_MAME names), given the same random commands, changes of bank and pin 7 and resets, and
// compared after every sample: MAME's level, a float, has to be this one's over 2048, bit for bit, and the
// status the same.
#include "msm6295.h"
#include "msm6295play.h"

#define MSM6295_NAME(x) oki##x
#define MSM6295_BUS void
#define MSM6295_ROM(m, s, a) (okiRom[okiBank][a])
#include "msm6295.inc"

#include <stdio.h>
#include <stdlib.h>

void mameOkiPower(uint32_t clock, bool pin7, uint8_t (*rom)(uint32_t a));
void mameOkiReset(void);
void mameOkiWrite(uint8_t data);
uint8_t mameOkiRead(void);
void mameOkiPin7(bool high);
uint32_t mameOkiRate(void);
void mameOkiRun(float* out, int n);

static uint8_t romByte(uint32_t a) {
	return okiRom[okiBank][a];
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	playRandom = strtoull(argv[1], NULL, 10);
	uint64_t const count = strtoull(argv[2], NULL, 10);
	uint64_t writes = 0, sounding = 0;
	static struct Msm6295 chip;
	makeOkiRom();
	okiPower(&chip, false);
	mameOkiPower(1056000, false, romByte);
	for (uint64_t made = 0; made < count;) {
		uint32_t const r = next();
		uint8_t bytes[2];
		unsigned const commands = okiCommand(bytes);
		for (unsigned n = 0; n < commands; n++) {
			okiWrite(NULL, &chip, bytes[n]);
			mameOkiWrite(bytes[n]);
			writes++;
		}
		if (r % 64 == 1) {
			okiBank ^= 1;
		} else if (r % 64 == 2) {
			okiPin7(&chip, r >> 8 & 1);
			mameOkiPin7(r >> 8 & 1);
		} else if (r % 512 == 3) {
			okiReset(&chip);
			mameOkiReset();
		}
		int32_t out[1000];
		float level[1000];
		uint32_t n = next() % (r % 8 ? 200 : 1000);
		n = n < count - made ? n : (uint32_t) (count - made);
		okiRun(NULL, &chip, out, n);
		mameOkiRun(level, (int) n);
		for (uint32_t k = 0; k < n; k++) {
			float const mine = (float) (out[k] / 2048.0);
			if (memcmp(&mine, &level[k], sizeof mine)) {
				printf("Sample %llu: %d, MAME's %.9g\n", (unsigned long long) (made + k), out[k], level[k] * 2048.0);
				return 1;
			}
			sounding += out[k] != 0;
		}
		if (okiRead(&chip) != mameOkiRead() || 1056000 / okiDivider(&chip) != mameOkiRate()) {
			printf("After %llu samples: status %02x, MAME's %02x; divider %u, MAME's rate %u\n", (unsigned long long) (made + n),
				okiRead(&chip), mameOkiRead(), okiDivider(&chip), mameOkiRate());
			return 1;
		}
		made += n;
	}
	printf("%llu samples the same as MAME's (%llu not 0), %llu command bytes\n", (unsigned long long) count, (unsigned long long) sounding,
		(unsigned long long) writes);
	return 0;
}
