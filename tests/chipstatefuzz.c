/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// chipstatefuzz seed rounds: save states for the shared sound and video chips (the AY-3-8910, the
// SN76489, the TMS9918, the OPN, the OPLL, the OPM, the MSM6295, QSound and the SP0256), as a frontend or
// a netplay host could hand them over.
// Each round runs a chip from power-on with random register writes (the SP0256 random addresses and
// decles, speaking from random bytes) and checks that its Loaded changes nothing in the state it saved;
// then fills the chip's state with random bytes, lets Loaded bring it into range, and runs the chip on,
// checking that every level it gives is one a machine can look up (0 to 15), or for the SP0256 one of
// its output's steps. Built with the address and undefined behaviour sanitizers, a read past a table or
// a shift out of range stops it.
#include "ay8910.h"
#include "msm6295.h"
#include "opll.h"
#include "opm.h"
#include "opn.h"
#include "qsound.h"
#include "qsoundplay.h"
#include "sn76489.h"
#include "sp0256.h"
#include "tms9918.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AY8910_NAME(x) fuzzAy##x
#include "ay8910.inc"

#define SN76489_NAME(x) fuzzSn##x
#include "sn76489.inc"

#define OPN_NAME(x) fuzzOpn##x
#include "opn.inc"

#define OPLL_NAME(x) fuzzOpll##x
#include "opll.inc"
#define OPLL_NAME(x) fuzzVrc7##x
#define OPLL_ROM opllRomVrc7
#define OPLL_VOICES 6
#include "opll.inc"

#define OPM_NAME(x) fuzzOpm##x
#include "opm.inc"

// The TMS9918 drawing into 192 lines and a spare row for the lines not shown
struct Vdp {
	struct Tms9918 vdp;
	uint8_t picture[193 * TMS9918_DOTS];
};
#define TMS9918_NAME(x) fuzzVdp##x
#define TMS9918_BUS struct Vdp
#define TMS9918_STATE(m) ((m)->vdp)
#define TMS9918_DOT uint8_t
#define TMS9918_PICTURE(m) ((m)->picture)
#define TMS9918_ROW(m, y) ((int32_t) ((y) < 192 ? (y) : 192) * TMS9918_DOTS)
#define TMS9918_IRQ(m, level) ((void) (m), (void) (level))
#define TMS9918_FRAME(m) ((void) (m))
#include "tms9918.inc"

// The MSM6295 on a sample ROM of random bytes
struct Samples {
	uint8_t rom[0x40000];
};
#define MSM6295_NAME(x) fuzzOki##x
#define MSM6295_BUS struct Samples
#define MSM6295_ROM(m, s, a) ((m)->rom[(a)])
#include "msm6295.inc"

// QSound on the ROMs qsoundplay.h makes, of any values at all
#define QSOUND_NAME(x) fuzzQs##x
#define QSOUND_BUS void
#define QSOUND_ROM(m, s, a) (qsoundRom[(a) & 0xFFFFF])
#define QSOUND_DSP_ROM(m, s, a) (qsoundDsp[a])
#include "qsound.inc"

// The SP0256 with the SPB640, its speech memory random bytes
struct Speech {
	uint8_t rom[0x10000];
};
#define SP0256_NAME(x) fuzzSp##x
#define SP0256_BUS struct Speech
#define SP0256_ROM(m, a) ((m)->rom[(a)])
#define SP0256_SPB640 1
#include "sp0256.inc"

// (Built with CHIPSTATE_UNCHECKED, the random states go in unchecked: what the checks are for.)
#ifdef CHIPSTATE_UNCHECKED
#define CHECKED(call) ((void) 0)
#else
#define CHECKED(call) call
#endif

static uint64_t fuzzRandom;

static uint32_t next(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

static void randomBytes(void* p, size_t n) {
	uint8_t* b = p;
	for (size_t i = 0; i < n; i++) {
		// Mostly any byte; now and then the ends of a range
		uint32_t const r = next();
		b[i] = r % 8 == 0 ? 0xFF : r % 8 == 1 ? 0 : (uint8_t) (r >> 8);
	}
}

static unsigned failures;

static void check(bool ok, const char* chip, const char* what, unsigned round) {
	if (!ok && failures++ < 20) {
		printf("%s, round %u: %s\n", chip, round, what);
	}
}

static void ayRound(unsigned round) {
	static struct Ay8910 s;
	uint8_t level[3];
	fuzzAyPower(&s);
	for (int i = 0; i < 20000; i++) {
		if (next() % 16 == 0) {
			fuzzAyStore(&s, (int) next(), (uint8_t) next());
		}
		fuzzAyStep(&s, level);
	}
	struct Ay8910 saved = s;
	fuzzAyLoaded(&s);
	check(!memcmp(&saved, &s, sizeof s), "AY-3-8910", "Loaded changed a state the chip saved", round);
	randomBytes(&s, sizeof s);
	CHECKED(fuzzAyLoaded(&s));
	for (int i = 0; i < 20000; i++) {
		if (next() % 64 == 0) {
			fuzzAyStep(&s, level);
		} else {
			unsigned const steps = fuzzAySkip(&s, 1 + next() % 300, next() & 7);
			if (!steps) {
				fuzzAyStep(&s, level);
			} else {
				fuzzAyLevels(&s, level);
			}
		}
		check(level[0] < 16 && level[1] < 16 && level[2] < 16, "AY-3-8910", "a level past 15", round);
	}
}

static void snRound(unsigned round) {
	static struct Sn76489 s;
	uint8_t output[4];
	fuzzSnPower(&s);
	for (int i = 0; i < 20000; i++) {
		if (next() % 16 == 0) {
			fuzzSnWrite(&s, (uint8_t) next());
		}
		fuzzSnClock(&s, output);
	}
	struct Sn76489 saved = s;
	fuzzSnLoaded(&s);
	check(!memcmp(&saved, &s, sizeof s), "SN76489", "Loaded changed a state the chip saved", round);
	randomBytes(&s, sizeof s);
	CHECKED(fuzzSnLoaded(&s));
	for (int i = 0; i < 20000; i++) {
		if (next() % 64 == 0) {
			fuzzSnWrite(&s, (uint8_t) next());
		}
		fuzzSnClock(&s, output);
		check(output[0] < 16 && output[1] < 16 && output[2] < 16 && output[3] < 16, "SN76489", "a volume past 15", round);
	}
}

static void vdpRound(unsigned round) {
	static struct Vdp m;
	memset(&m, 0, sizeof m);
	fuzzVdpPower(&m);
	// About a frame and a half, with the ports used along the way
	for (int i = 0; i < 120000; i++) {
		uint32_t const r = next();
		if (r % 97 == 0) {
			fuzzVdpControl(&m, (uint8_t) next());
		} else if (r % 97 == 1) {
			fuzzVdpDataWrite(&m, (uint8_t) next());
		} else if (r % 97 == 2) {
			fuzzVdpStatus(&m);
		}
		fuzzVdpStep(&m);
	}
	struct Tms9918 saved = m.vdp;
	fuzzVdpLoaded(&m);
	check(!memcmp(&saved, &m.vdp, sizeof saved), "TMS9918", "Loaded changed a state the VDP saved", round);
	// (The video RAM is all its values already: the rest is what's random.)
	randomBytes(&m.vdp, offsetof(struct Tms9918, vram));
	randomBytes((uint8_t*) &m.vdp + sizeof m.vdp.vram + offsetof(struct Tms9918, vram),
		sizeof m.vdp - sizeof m.vdp.vram - offsetof(struct Tms9918, vram));
	CHECKED(fuzzVdpLoaded(&m));
	uint32_t clocks = 0;
	for (int i = 0; i < 120000; i++) {
		if (next() % 97 == 0) {
			fuzzVdpControl(&m, (uint8_t) next());
		}
		clocks += fuzzVdpStep(&m);
		check(fuzzVdpQuiet(&m) <= 684 * 313, "TMS9918", "the next interrupt more than a frame away", round);
	}
	check(clocks > 0, "TMS9918", "no clocks", round);
	for (size_t i = 0; i < sizeof m.picture; i++) {
		check(m.picture[i] < 16, "TMS9918", "a colour past 15", round);
	}
}

static void opnRound(unsigned round) {
	static struct Opn y;
	int16_t out[2];
	fuzzOpnPower(&y);
	for (int i = 0; i < 20000; i++) {
		if (next() % 8 == 0) {
			uint32_t const a = next();
			fuzzOpnWriteAddress(&y, (uint16_t) ((a % 8 ? 0x20 + (a >> 8) % 0x98 : a >> 8 & 0xff) | (a >> 20 & 1) << 8));
			fuzzOpnWriteData(&y, (uint8_t) (next() >> 4));
		}
		fuzzOpnClock(&y, out);
	}
	struct Opn saved = y;
	fuzzOpnLoaded(&y);
	check(!memcmp(&saved, &y, sizeof y), "OPN", "Loaded changed a state the chip saved", round);
	randomBytes(&y, sizeof y);
	CHECKED(fuzzOpnLoaded(&y));
	for (int i = 0; i < 20000; i++) {
		if (next() % 64 == 0) {
			fuzzOpnWriteAddress(&y, (uint16_t) (next() & 0x1ff));
			fuzzOpnWriteData(&y, (uint8_t) next());
		}
		fuzzOpnClock(&y, out);
	}
}

// As a YM2413, and every other round as the VRC7's
static void opllRound(unsigned round) {
	static struct Opll y;
	bool const vrc7 = round & 1;
	(vrc7 ? fuzzVrc7Power : fuzzOpllPower)(&y);
	for (int i = 0; i < 40000; i++) {
		if (i == 20000) {
			struct Opll saved = y;
			(vrc7 ? fuzzVrc7Loaded : fuzzOpllLoaded)(&y);
			check(!memcmp(&saved, &y, sizeof y), "OPLL", "Loaded changed a state the chip saved", round);
			randomBytes(&y, sizeof y);
			CHECKED((vrc7 ? fuzzVrc7Loaded : fuzzOpllLoaded)(&y));
		}
		if (next() % (i < 20000 ? 8 : 64) == 0) {
			(vrc7 ? fuzzVrc7Address : fuzzOpllAddress)(&y, (uint8_t) (next() % 0x44));
			(vrc7 ? fuzzVrc7Write : fuzzOpllWrite)(&y, (uint8_t) next());
		}
		int const out = (vrc7 ? fuzzVrc7Clock : fuzzOpllClock)(&y);
		// (A gain is a byte: up to 255% of the voices' and the drums' levels)
		check(abs(out) <= 14 * 2048 * 255 / 100, "OPLL", "a sample past the output's range", round);
	}
}

// In runs of up to 100 samples, with the timers and the CSM mode
static void opmRound(unsigned round) {
	static struct Opm y;
	int16_t out[2 * 101];
	fuzzOpmPower(&y);
	for (int i = 0; i < 4000; i++) {
		if (i == 2000) {
			struct Opm saved = y;
			fuzzOpmLoaded(&y);
			check(!memcmp(&saved, &y, sizeof y), "OPM", "Loaded changed a state the chip saved", round);
			randomBytes(&y, sizeof y);
			CHECKED(fuzzOpmLoaded(&y));
		}
		uint32_t const r = next();
		if (i < 2000 || r % 8 == 0) {
			fuzzOpmAddress(&y, (uint8_t) (r % 3 ? r >> 8 : r >> 8 & 0x1f));
			fuzzOpmWrite(&y, (uint8_t) next());
		}
		uint32_t const clocks = next() % 6400, due = fuzzOpmDue(&y, clocks), ahead = fuzzOpmStatus(&y, clocks);
		check(fuzzOpmNextTimer(&y) > 0, "OPM", "a timer with no time left", round);
		check(due <= 100 && fuzzOpmRun(&y, clocks, out) == due, "OPM", "not the samples it said", round);
		check(ahead == fuzzOpmStatus(&y, 0), "OPM", "not the status it said", round);
	}
}

static void okiRound(unsigned round) {
	static struct Samples m;
	static struct Msm6295 s;
	int32_t out[128];
	randomBytes(m.rom, sizeof m.rom);
	fuzzOkiPower(&s, round & 1);
	for (int i = 0; i < 2000; i++) {
		if (i == 1000) {
			struct Msm6295 saved = s;
			fuzzOkiLoaded(&s);
			check(!memcmp(&saved, &s, sizeof s), "MSM6295", "Loaded changed a state the chip saved", round);
			randomBytes(&s, sizeof s);
			CHECKED(fuzzOkiLoaded(&s));
		}
		if (next() % 4 == 0) {
			fuzzOkiWrite(&m, &s, (uint8_t) (next() >> 4));
		}
		unsigned const n = 1 + next() % 128;
		fuzzOkiRun(&m, &s, out, n);
		for (unsigned k = 0; k < n; k++) {
			check(out[k] >= -4 * 2048 && out[k] <= 4 * 2047, "MSM6295", "a sample past the output's range", round);
		}
		unsigned const divider = fuzzOkiDivider(&s);
		check(fuzzOkiRead(&s) >= 0xF0 && (divider == 132 || divider == 165), "MSM6295", "a status or a rate it can't have", round);
	}
}

static void qsRound(unsigned round) {
	static struct Qsound s;
	int16_t out[2 * 128];
	playRandom = next();
	makeQsoundRoms(true);
	fuzzQsPower(&s);
	for (int i = 0; i < 1000; i++) {
		if (i == 500) {
			struct Qsound saved = s;
			fuzzQsLoaded(&s);
			check(!memcmp(&saved, &s, sizeof s), "QSound", "Loaded changed a state the chip saved", round);
			randomBytes(&s, sizeof s);
			// (Most states are the program's start, which sets everything: rather one that plays)
			s.state = next() % 8 ? next() % 2 ? QSOUND_NORMAL1 : QSOUND_NORMAL2 : s.state;
			CHECKED(fuzzQsLoaded(&s));
		}
		struct QsoundCommand c[8];
		unsigned const commands = qsoundCommands(c, true);
		for (unsigned n = 0; n < commands; n++) {
			fuzzQsRegister(&s, c[n].address, c[n].data);
		}
		unsigned const n = 1 + next() % 128;
		fuzzQsRun(NULL, &s, out, n);
		check(fuzzQsRead(&s) == 0 || fuzzQsRead(&s) == 0x80, "QSound", "a ready flag it can't have", round);
	}
}

// Now and then an address, a decle or a reset of the FIFO and the chip
static void spWrite(struct Sp0256* s) {
	uint32_t const r = next();
	switch (r % 16) {
	case 0:
		fuzzSpAld(s, (uint8_t) (r >> 8));
		break;
	case 1:
		fuzzSpSpb640Write(s, 0, (uint16_t) (r >> 8));
		break;
	case 2:
	case 3:
	case 4:
		fuzzSpSpb640Write(s, 1, (uint16_t) (r >> 8 & 0x3FF));
		break;
	case 5:
		if ((r >> 8) % 64 == 0) {
			fuzzSpSpb640Write(s, 1, 0x400);
		}
		break;
	default:
		break;
	}
}

static void spRound(unsigned round) {
	static struct Speech m;
	static struct Sp0256 s;
	int16_t out[128];
	randomBytes(m.rom, sizeof m.rom);
	fuzzSpReset(&s);
	for (int i = 0; i < 1000; i++) {
		spWrite(&s);
		fuzzSpRun(&m, &s, out, 1 + next() % 128);
	}
	struct Sp0256 saved = s;
	fuzzSpLoaded(&s);
	check(!memcmp(&saved, &s, sizeof s), "SP0256", "Loaded changed a state the chip saved", round);
	randomBytes(&s, sizeof s);
	CHECKED(fuzzSpLoaded(&s));
	for (int i = 0; i < 1000; i++) {
		spWrite(&s);
		unsigned const n = 1 + next() % 128;
		fuzzSpRun(&m, &s, out, n);
		bool steps = true;
		for (unsigned k = 0; k < n; k++) {
			steps = steps && out[k] % 256 == 0;
		}
		check(steps, "SP0256", "a sample off the output's steps", round);
		check(s.amplitude >= 0 && s.amplitude <= 31 << 7 && s.fifoCount <= 64 && s.fifoBit < 10 && s.page >= 1 && s.page <= 15 && s.noise,
			"SP0256", "a register out of range", round);
	}
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	fuzzRandom = strtoull(argv[1], NULL, 10);
	unsigned const rounds = (unsigned) strtoul(argv[2], NULL, 10);
	// (CHIPSTATE_ONLY=ay, sn, vdp, opn, opll, opm, oki, qs or sp: just that chip)
	char const* const only = getenv("CHIPSTATE_ONLY");
	for (unsigned round = 0; round < rounds; round++) {
		if (!only || !strcmp(only, "ay")) {
			ayRound(round);
		}
		if (!only || !strcmp(only, "sn")) {
			snRound(round);
		}
		if (!only || !strcmp(only, "vdp")) {
			vdpRound(round);
		}
		if (!only || !strcmp(only, "opn")) {
			opnRound(round);
		}
		if (!only || !strcmp(only, "opll")) {
			opllRound(round);
		}
		if (!only || !strcmp(only, "opm")) {
			opmRound(round);
		}
		if (!only || !strcmp(only, "oki")) {
			okiRound(round);
		}
		if (!only || !strcmp(only, "qs")) {
			qsRound(round);
		}
		if (!only || !strcmp(only, "sp")) {
			spRound(round);
		}
	}
	printf("%u rounds, %u failures\n", rounds, failures);
	return failures ? 1 : 0;
}
