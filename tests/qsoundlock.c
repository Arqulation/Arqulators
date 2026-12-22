/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// qsoundlock seed samples: QSound (snd/qsound) beside MAME's own HLE (tests/mame/qsoundhle.cpp, built from the
// tree ARQULATORS_MAME names), on made-up ROMs (qsoundplay.h), given the same registers, as a sound program
// writes them and then with any values at all, and resets, and compared after every sample: MAME's levels,
// floats, have to be this one's over 32768, bit for bit, and the ready flag the same.
#include "qsound.h"
#include "qsoundplay.h"

#define QSOUND_NAME(x) q##x
#define QSOUND_BUS void
#define QSOUND_ROM(m, s, a) (qsoundRom[(a) & 0xFFFFF])
#define QSOUND_DSP_ROM(m, s, a) (qsoundDsp[a])
#include "qsound.inc"

#include <stdio.h>
#include <stdlib.h>

void mameQsoundPower(uint8_t (*rom)(uint32_t a), const uint16_t* dsp);
void mameQsoundReset(void);
void mameQsoundWrite(unsigned offset, uint8_t data);
uint8_t mameQsoundRead(void);
uint32_t mameQsoundRate(void);
void mameQsoundRun(float* out, int n);

static uint8_t romByte(uint32_t a) {
	return qsoundRom[a & 0xFFFFF];
}

static bool lock(bool wild, uint64_t count) {
	static struct Qsound chip;
	uint64_t writes = 0, sounding = 0, ends = 0, second = 0;
	makeQsoundRoms(wild);
	qPower(&chip);
	mameQsoundPower(romByte, qsoundDsp);
	if (mameQsoundRate() != 60000000 / QSOUND_DIVIDER) {
		printf("MAME's rate is %u\n", mameQsoundRate());
		return false;
	}
	for (uint64_t made = 0; made < count;) {
		uint32_t const r = playNext();
		struct QsoundCommand c[8];
		unsigned const commands = qsoundCommands(c, wild);
		int16_t out[2 * 1000];
		float level[2 * 1000];
		for (unsigned i = 0; i < commands; i++) {
			uint8_t const bytes[3] = { (uint8_t) (c[i].data >> 8), (uint8_t) c[i].data, c[i].address };
			for (unsigned offset = 0; offset < 3; offset++) {
				qWrite(&chip, offset, bytes[offset]);
				mameQsoundWrite(offset, bytes[offset]);
			}
			writes++;
			if (r % 4096 == 3) {
				qReset(&chip);
				mameQsoundReset();
			}
			// Mostly a sample between a program's registers, and a run after its last
			uint32_t n = i + 1 < commands ? r >> 16 & 7 ? 1 : 0 : playNext() % (r % 8 ? 100 : 1000);
			n = n < count - made ? n : (uint32_t) (count - made);
			qRun(NULL, &chip, out, n);
			mameQsoundRun(level, (int) n);
			for (uint32_t k = 0; k < 2 * n; k++) {
				float const mine = (float) (out[k] / 32768.0);
				if (memcmp(&mine, &level[k], sizeof mine)) {
					printf("%s, sample %llu, %s: %d, MAME's %.9g\n", wild ? "Wild" : "Plain", (unsigned long long) (made + k / 2),
						k & 1 ? "right" : "left", out[k], level[k] * 32768.0);
					return false;
				}
				sounding += out[k] != 0;
				ends += abs(out[k]) == 0x7FFF;
			}
			second += chip.state == QSOUND_NORMAL2 ? n : 0;
			made += n;
			if (qRead(&chip) != mameQsoundRead()) {
				printf("%s, after %llu samples: ready %02x, MAME's %02x\n", wild ? "Wild" : "Plain", (unsigned long long) made, qRead(&chip),
					mameQsoundRead());
				return false;
			}
		}
	}
	printf("%s: %llu samples the same as MAME's (%.1f%% of them not 0, %.1f%% at an end, %.1f%% in the second mode), %llu registers\n",
		wild ? "Wild" : "Plain", (unsigned long long) count, 50.0 * (double) sounding / (double) count, 50.0 * (double) ends / (double) count,
		100.0 * (double) second / (double) count, (unsigned long long) writes);
	return true;
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	playRandom = strtoull(argv[1], NULL, 10);
	uint64_t const count = strtoull(argv[2], NULL, 10);
	bool const plain = lock(false, count), wild = lock(true, count);
	return plain && wild ? 0 : 1;
}
