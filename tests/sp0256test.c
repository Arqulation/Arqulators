/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// sp0256test: the SP0256 speech processor and the SPB640 speech buffer (snd/sp0256). Without a ROM, on
// microcode the test writes in the reverse-engineering notes' formats: the state after a reset (SBY high,
// LRQ low, silence), ALD and LRQ, a parameter instruction's periods, the filter's output against the
// notes' formula, noise, the amplitude and pitch steps, SETPAGE, JSR and RTS, SETMODE's repeat bits, a
// repeat count of 0, the SPB640 (the same speech from its FIFO as from memory, a partial decle dropped at
// a jump to it, full, empty and reset), the same samples however Run is called, and Loaded. Given the
// SP0256-012's ROM (the Intellivoice's 2 KiB, CRC-32 0de7579d) as its first argument, every entry point:
// how long it lasts (against a walk of its microcode), that the words sound and the pauses don't, that
// the chip stops within bounds, and a word from the FIFO. Given the SP0256A-AL2's (CRC-32 b504ac15) as
// its second, its pauses against the data sheet's lengths, and an allophone going on after SBY as the
// data sheet says it does. With --bench, what a sample costs. It prints each failure and fails if there
// is one.
#define _POSIX_C_SOURCE 200809L
#include "crc32.h"
#include "sp0256.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// The speech memory: the chip's ROM at $1000, and what the test writes
struct Speech {
	uint8_t rom[0x10000];
};

static struct Speech mem;
static struct Sp0256 chip;
static unsigned failures, checks;

#define SP0256_NAME(x) test##x
#define SP0256_BUS struct Speech
#define SP0256_ROM(m, a) ((m)->rom[(a)])
#ifndef SP0256_SPB640
#define SP0256_SPB640 1
#endif
#include "sp0256.inc"

static void check(bool ok, const char* format, ...) {
	checks++;
	if (!ok && failures++ < 40) {
		va_list a;
		va_start(a, format);
		vprintf(format, a);
		va_end(a);
		putchar('\n');
	}
}

// The chip's output for a filter sum y: its top 8 of 12 bits, held, times 256 (14 bits, held, times 4
// with SP0256_WIDE), with the sum rounded down as the chip's shifts do
static int32_t floorDiv(int32_t a, int32_t d) {
	return a >= 0 ? a / d : -((-a + d - 1) / d);
}

static int16_t output(int32_t y) {
#if SP0256_WIDE
	return (int16_t) ((y < -8192 ? -8192 : y > 8191 ? 8191 : y) * 4);
#else
	int32_t const v = floorDiv(y, 16);
	return (int16_t) ((v < -128 ? -128 : v > 127 ? 127 : v) * 256);
#endif
}

// Runs the chip a sample at a time into out (up to max samples) until SBY is high after one: gives how
// many it ran, one more than the speech lasted (the sample the microsequencer stopped in)
static unsigned speak(int16_t* out, unsigned max) {
	for (unsigned n = 0; n < max; n++) {
		testRun(&mem, &chip, &out[n], 1);
		if (testSby(&chip)) {
			return n + 1;
		}
	}
	return max;
}

// A stream of bits as the microsequencer reads it, each byte's lowest bit first
struct Stream {
	uint8_t* bytes;
	unsigned bit;
};

static void put(struct Stream* s, unsigned value, unsigned n) {
	for (unsigned i = 0; i < n; i++, s->bit++) {
		uint8_t const mask = (uint8_t) (1u << (s->bit & 7));
		if (value >> i & 1) {
			s->bytes[s->bit >> 3] |= mask;
		} else {
			s->bytes[s->bit >> 3] &= (uint8_t) ~mask;
		}
	}
}

static unsigned reverse(unsigned v, unsigned n) {
	unsigned r = 0;
	for (unsigned i = 0; i < n; i++) {
		r = r << 1 | (v >> i & 1);
	}
	return r;
}

// An instruction as the notes give it: a 4-bit operand, a 4-bit opcode, then its data
static void instruction(struct Stream* s, unsigned operand, unsigned opcode) {
	put(s, operand, 4);
	put(s, opcode, 4);
}

// JMP or JSR to address, whose top 4 bits must be the page: the operand and the byte after it are its low
// 12 bits, most significant first
static void jump(struct Stream* s, unsigned opcode, unsigned address) {
	instruction(s, reverse(address >> 8 & 15, 4), opcode);
	put(s, reverse(address & 0xFF, 8), 8);
}

static void setpage(struct Stream* s, unsigned page) {
	instruction(s, reverse(page, 4), SP0256_RTS);
}

// LOAD_C (and LOAD_2, with its steps) in MODE 00, the notes' format: the amplitude's top 6 bits, 8 of
// pitch, then B and F for five stages, at 3 and 5 bits for the first three, 4 and 6 for the fourth, 7 and
// 6 for the fifth; LOAD_2's steps at 5 bits each
struct Params {
	unsigned am, pitch, b[5], f[5], ia, ip;
};

static void load(struct Stream* s, unsigned opcode, unsigned repeat, const struct Params* p) {
	static const uint8_t bBits[5] = { 3, 3, 3, 4, 7 }, fBits[5] = { 5, 5, 5, 6, 6 };
	instruction(s, repeat, opcode);
	put(s, p->am, 6);
	put(s, p->pitch, 8);
	for (int n = 0; n < 5; n++) {
		put(s, p->b[n], bBits[n]);
		put(s, p->f[n], fBits[n]);
	}
	if (opcode == SP0256_LOAD_2) {
		put(s, p->ia, 5);
		put(s, p->ip, 5);
	}
}

// The test's entry points
enum { E_FIFO, E_IMPULSES, E_RESONATOR, E_NOISE, E_STEPS, E_CALL, E_PREFIX, E_REPEAT0 };

// An amplitude field of 11100b, register 70h: a mantissa of 16 shifted up 3, 128, which the 8-bit output
// gives as 8 (times 256)
enum { AM128 = 0x1C, A128 = 128 };
static const struct Params impulses = { .am = AM128, .pitch = 80 };
// B0's field 101b is register 50h, 80, which the table gives as -447 (a register's sign negates); F0's
// 11000b is C0h, -64, given as +405: a damped resonance in the first stage, the others 0
static const struct Params resonator = { .am = AM128, .pitch = 100, .b = { 5 }, .f = { 0x18 } };
enum { B0 = -447, F0 = 405 };
static const struct Params noise = { .am = AM128, .pitch = 0 };
static const struct Params steps = { .am = AM128, .pitch = 50, .ia = 1, .ip = 2 };

static struct Stream at(unsigned address) {
	return (struct Stream) { mem.rom, address * 8 };
}

static void entry(unsigned e, unsigned address) {
	struct Stream s = at(0x1000 + 2 * e);
	jump(&s, SP0256_JMP, address);
}

// Three periods of 80 samples, each an impulse of 128 alone, a pause, a return
static void impulseProgram(struct Stream* s) {
	load(s, SP0256_LOAD_C, 3, &impulses);
	instruction(s, 1, SP0256_PAUSE);
	instruction(s, 0, SP0256_RTS);
}

static void buildRom(void) {
	memset(mem.rom, 0, sizeof mem.rom);
	struct Stream s;
	// As the SP0256-012's entry 0: a pause, then the FIFO
	entry(E_FIFO, 0x1100);
	s = at(0x1100);
	instruction(&s, 1, SP0256_PAUSE);
	jump(&s, SP0256_JMP, 0x1800);
	entry(E_IMPULSES, 0x1200);
	s = at(0x1200);
	impulseProgram(&s);
	entry(E_RESONATOR, 0x1300);
	s = at(0x1300);
	load(&s, SP0256_LOAD_C, 2, &resonator);
	instruction(&s, 1, SP0256_PAUSE);
	instruction(&s, 0, SP0256_RTS);
	entry(E_NOISE, 0x1400);
	s = at(0x1400);
	load(&s, SP0256_LOAD_C, 2, &noise);
	instruction(&s, 1, SP0256_PAUSE);
	instruction(&s, 0, SP0256_RTS);
	entry(E_STEPS, 0x1500);
	s = at(0x1500);
	load(&s, SP0256_LOAD_2, 4, &steps);
	instruction(&s, 1, SP0256_PAUSE);
	instruction(&s, 0, SP0256_RTS);
	// A period of 30, then SETPAGE 2 and JSR $2000, which ends 3 bits short of a byte: those bits are
	// 1s, which the return skips
	entry(E_CALL, 0x1600);
	s = at(0x1600);
	load(&s, SP0256_LOAD_C, 1, &(struct Params) { .am = AM128, .pitch = 30 });
	setpage(&s, 2);
	jump(&s, SP0256_JSR, 0x2000);
	check(s.bit % 8 == 5, "the test's JSR doesn't end 3 bits short of a byte");
	put(&s, 7, 3);
	instruction(&s, 1, SP0256_PAUSE);
	instruction(&s, 0, SP0256_RTS);
	s = at(0x2000);
	load(&s, SP0256_LOAD_C, 1, &(struct Params) { .am = AM128, .pitch = 40 });
	instruction(&s, 0, SP0256_RTS);
	// SETMODE's repeat bits: 1 above a repeat of 1, 17 periods
	entry(E_PREFIX, 0x1700);
	s = at(0x1700);
	instruction(&s, 1, SP0256_SETMODE);
	load(&s, SP0256_LOAD_C, 1, &(struct Params) { .am = AM128, .pitch = 20 });
	instruction(&s, 1, SP0256_PAUSE);
	instruction(&s, 0, SP0256_RTS);
	// LOAD_E with a repeat of 0, which has no data
	entry(E_REPEAT0, 0x1780);
	s = at(0x1780);
	instruction(&s, 0, SP0256_LOAD_E);
	load(&s, SP0256_LOAD_C, 1, &(struct Params) { .am = AM128, .pitch = 25 });
	instruction(&s, 1, SP0256_PAUSE);
	instruction(&s, 0, SP0256_RTS);
}

static int16_t out[1 << 16], out2[1 << 16];

// Each sample of out[from, to) is 0
static bool silent(const int16_t* o, unsigned from, unsigned to) {
	for (unsigned i = from; i < to; i++) {
		if (o[i]) {
			return false;
		}
	}
	return true;
}

// Impulses of 128 at the given places, and nothing else
static void checkImpulses(const char* what, const unsigned* where, unsigned count, unsigned length) {
	unsigned k = 0;
	for (unsigned i = 0; i < length; i++) {
		int16_t const want = k < count && where[k] == i ? output(A128) : 0;
		if (k < count && where[k] == i) {
			k++;
		}
		if (out[i] != want) {
			check(false, "%s: sample %u is %d, not %d", what, i, out[i], want);
			return;
		}
	}
	checks++;
}

static void resetTests(void) {
	testReset(&chip);
	check(testSby(&chip) == 1 && testLrq(&chip) == 0, "after a reset SBY is %d and LRQ %d, not 1 and 0", testSby(&chip), testLrq(&chip));
#if SP0256_SPB640
	check(testSpb640Read(&chip, 0) == 0x8000, "after a reset $0080 reads %04X, not 8000 (ready)", testSpb640Read(&chip, 0));
	check(testSpb640Read(&chip, 1) == 0, "after a reset $0081 reads %04X, not 0 (not full)", testSpb640Read(&chip, 1));
#endif
	memset(out, 0x55, 30000 * sizeof(*out));
	int const sound = testRun(&mem, &chip, out, 30000);
	check(!sound && silent(out, 0, 30000), "a reset chip isn't silent");
	check(testSby(&chip) == 1, "a reset chip leaves standby by itself");
}

static void aldTests(void) {
	// ALD raises LRQ and lowers SBY until the microsequencer takes the address, at the next period's
	// end; one loaded meanwhile is lost
	testReset(&chip);
	testAld(&chip, E_IMPULSES);
	check(testLrq(&chip) == 1 && testSby(&chip) == 0, "after ALD LRQ is %d and SBY %d, not 1 and 0", testLrq(&chip), testSby(&chip));
#if SP0256_SPB640
	check(testSpb640Read(&chip, 0) == 0, "with an address waiting $0080 reads %04X, not 0 (busy)", testSpb640Read(&chip, 0));
#endif
	testAld(&chip, E_NOISE);
	testRun(&mem, &chip, &out[0], 1);
	check(testLrq(&chip) == 0 && testSby(&chip) == 0, "once the address is taken LRQ is %d and SBY %d, not 0 and 0",
		testLrq(&chip), testSby(&chip));
	unsigned const n = speak(&out[1], 1000) + 1;
	check(n == 3 * 80 + 64 + 1, "three periods of 80 and a pause last %u samples, not %u", n - 1, 3 * 80 + 64);
	checkImpulses("three periods of 80", (const unsigned[]) { 0, 80, 160 }, 3, n);
	check(testLrq(&chip) == 0, "LRQ is high after the speech");

	// An address loaded while the chip speaks waits, and is taken as the speech stops
	testReset(&chip);
	testAld(&chip, E_IMPULSES);
	testRun(&mem, &chip, &out[0], 1);
	testAld(&chip, E_REPEAT0);
	unsigned waited = 0;
	for (; waited < 1000 && testLrq(&chip); waited++) {
		check(!testSby(&chip), "SBY is high with an address waiting");
		testRun(&mem, &chip, &out[1 + waited], 1);
	}
	check(waited == 3 * 80 + 64, "the second address is taken after %u samples, not %u", waited, 3 * 80 + 64);
	unsigned const m = 1 + waited + speak(&out[1 + waited], 1000);
	check(m == 3 * 80 + 64 + 25 + 64 + 1, "two in a row last %u samples, not %u", m - 1, 3 * 80 + 64 + 25 + 64);
}

static void instructionTests(void) {
	// The filter: an impulse into the first stage's resonance (B0 -447, F0 +405), each sample the input
	// plus B times the older output over 512 plus F times the newer over 256, cleared each period
	testReset(&chip);
	testAld(&chip, E_RESONATOR);
	unsigned n = speak(out, 1000);
	check(n == 2 * 100 + 64 + 1, "the resonance lasts %u samples, not %u", n - 1, 2 * 100 + 64);
	int32_t y1 = 0, y2 = 0;
	unsigned bad = 0;
	int peak = 0;
	for (unsigned i = 0; i < n - 1; i++) {
		int32_t x = 0;
		if (i % 100 == 0 && i < 200) {
			x = A128;
			y1 = y2 = 0;
		}
		int32_t y = x + floorDiv(B0 * y2, 512) + floorDiv(F0 * y1, 256);
		if (i >= 200) {
			y = 0;
		}
		y2 = y1;
		y1 = y;
		peak = abs(out[i]) > peak ? abs(out[i]) : peak;
		if (out[i] != output(y) && !bad++) {
			check(false, "the resonance's sample %u is %d, not %d", i, out[i], output(y));
		}
	}
	check(!bad && peak > output(A128), "the resonance: %u samples wrong, peak %d", bad, peak);

	// Noise: +128 for a 1 from the 15-bit shift register (seeded 1, feedback 4001h), -128 for a 0, for
	// two periods of 64 samples
	testReset(&chip);
	testAld(&chip, E_NOISE);
	n = speak(out, 1000);
	check(n == 2 * 64 + 64 + 1, "two periods of noise and a pause last %u samples, not %u", n - 1, 3 * 64);
	unsigned r = 1, ones = 0;
	bad = 0;
	for (unsigned i = 0; i < 128; i++) {
		unsigned const bit = r & 1;
		r = r >> 1 ^ (bit ? 0x4001u : 0);
		ones += bit;
		bad += out[i] != (bit ? output(A128) : output(-A128));
	}
	check(!bad && ones > 32 && ones < 96, "noise: %u samples wrong, %u of 128 positive", bad, ones);
	check(silent(out, 128, n), "noise: the pause isn't silent");

	// The steps: the amplitude register 70h, 71h, 72h, 73h (128, 136, 144, 152) and the pitch 50, 52, 54,
	// 56, each stepped after its period's impulse
	testReset(&chip);
	testAld(&chip, E_STEPS);
	n = speak(out, 1000);
	check(n == 50 + 52 + 54 + 56 + 64 + 1, "four stepped periods and a pause last %u samples, not %u", n - 1, 50 + 52 + 54 + 56 + 64);
	static const unsigned stepAt[4] = { 0, 50, 102, 156 };
	static const int32_t stepAmplitude[4] = { 128, 136, 144, 152 };
	for (int i = 0; i < 4; i++) {
		check(out[stepAt[i]] == output(stepAmplitude[i]), "stepped period %d's impulse is %d, not %d", i, out[stepAt[i]],
			output(stepAmplitude[i]));
		check(silent(out, stepAt[i] + 1, i < 3 ? stepAt[i + 1] : n), "stepped period %d isn't an impulse alone", i);
	}

	// SETPAGE, JSR into page 2, and RTS to the byte after the JSR
	testReset(&chip);
	testAld(&chip, E_CALL);
	n = speak(out, 1000);
	check(n == 30 + 40 + 64 + 1, "a call lasts %u samples, not %u", n - 1, 30 + 40 + 64);
	checkImpulses("a call", (const unsigned[]) { 0, 30 }, 2, n);
	check(chip.page == 2, "SETPAGE 2 gives page %u", chip.page);

	// SETMODE's repeat bits above the next instruction's count, and only that one's
	testReset(&chip);
	testAld(&chip, E_PREFIX);
	n = speak(out, 1000);
	check(n == 17 * 20 + 64 + 1, "a repeat of 1 with SETMODE's 16 lasts %u samples, not %u", n - 1, 17 * 20 + 64);
	unsigned every20[17];
	for (unsigned i = 0; i < 17; i++) {
		every20[i] = 20 * i;
	}
	checkImpulses("17 periods", every20, 17, n);

	// A repeat count of 0: nothing, and no data
	testReset(&chip);
	testAld(&chip, E_REPEAT0);
	n = speak(out, 1000);
	check(n == 25 + 64 + 1, "LOAD_E with a repeat of 0, then a period, lasts %u samples, not %u", n - 1, 25 + 64);
	checkImpulses("after a repeat of 0", (const unsigned[]) { 0 }, 1, n);

	// The chip stops a loop of jumps that make no sound for the machine: a JMP to itself
	testReset(&chip);
	struct Stream s = at(0x1000 + 2 * 100);
	jump(&s, SP0256_JMP, 0x1000 + 2 * 100);
	testAld(&chip, 100);
	int const sound = testRun(&mem, &chip, out, 10000);
	check(!sound && !testSby(&chip), "a JMP to itself: sound %d, SBY %d", sound, testSby(&chip));
	buildRom();
}

// Pushes a stream's first bits into the FIFO, 10 to a decle, the first bit lowest
#if SP0256_SPB640
static void pushBits(const uint8_t* bytes, unsigned bits) {
	for (unsigned i = 0; i < bits; i += 10) {
		unsigned d = 0;
		for (unsigned j = 0; j < 10 && i + j < bits; j++) {
			d |= (unsigned) (bytes[(i + j) >> 3] >> ((i + j) & 7) & 1) << j;
		}
		testSpb640Write(&chip, 1, (uint16_t) d);
	}
}

static void fifoTests(void) {
	// The same microcode from the FIFO as from memory, after entry 0's pause
	testReset(&chip);
	testAld(&chip, E_IMPULSES);
	unsigned const n = speak(out2, 1000);
	uint8_t bytes[64] = { 0 };
	struct Stream s = { bytes, 0 };
	impulseProgram(&s);
	testReset(&chip);
	pushBits(bytes, s.bit);
	testSpb640Write(&chip, 0, E_FIFO);
	unsigned m = speak(out, 2000);
	check(m == 64 + n, "from the FIFO the speech lasts %u samples, not %u", m - 1, 64 + n - 1);
	check(silent(out, 0, 64) && !memcmp(&out[64], out2, (n - 1) * sizeof(*out)), "from the FIFO the speech isn't what it is from memory");

	// A JMP to $1800 from the FIFO drops the rest of the decle it ends in: 4 bits of 1s here
	memset(bytes, 0, sizeof bytes);
	s = (struct Stream) { bytes, 0 };
	jump(&s, SP0256_JMP, 0x1800);
	put(&s, 15, 4);
	impulseProgram(&s);
	testReset(&chip);
	pushBits(bytes, s.bit);
	testSpb640Write(&chip, 0, E_FIFO);
	m = speak(out, 2000);
	check(m == 64 + n && !memcmp(&out[64], out2, (n - 1) * sizeof(*out)), "after a JMP to the FIFO in the FIFO, the speech isn't the same");

	// Full at 64 decles, the 65th lost; bit 10 at $0081 empties it and resets the chip
	testReset(&chip);
	for (unsigned i = 0; i < 64; i++) {
		check(testSpb640Read(&chip, 1) == 0, "the FIFO is full at %u decles", i);
		testSpb640Write(&chip, 1, (uint16_t) i);
	}
	check(testSpb640Read(&chip, 1) == 0x8000, "$0081 reads %04X with 64 decles, not 8000", testSpb640Read(&chip, 1));
	testSpb640Write(&chip, 1, 0x3FF);
	check(chip.fifoCount == 64 && chip.fifo[(chip.fifoOut + 63) & 63] == 63, "a decle pushed into a full FIFO isn't lost");
	testSpb640Write(&chip, 0, E_IMPULSES);
	testRun(&mem, &chip, out, 100);
	testSpb640Write(&chip, 1, 0x400);
	check(testSpb640Read(&chip, 1) == 0 && chip.fifoCount == 0, "bit 10 at $0081 doesn't empty the FIFO");
	check(testSby(&chip) == 1 && testSpb640Read(&chip, 0) == 0x8000, "bit 10 at $0081 doesn't reset the SP0256");
	check(!testRun(&mem, &chip, out, 1000) && silent(out, 0, 1000), "after bit 10 at $0081 the chip isn't silent");

	// An empty FIFO reads 0s: a return, which stops the chip after entry 0's pause
	testReset(&chip);
	testSpb640Write(&chip, 0, E_FIFO);
	m = speak(out, 2000);
	check(m == 64 + 1, "entry 0 with an empty FIFO lasts %u samples, not 64", m - 1);
}
#endif

// The same samples whatever lengths Run is asked for
static void chunkTest(unsigned e, unsigned length, const char* what) {
	testReset(&chip);
	testAld(&chip, (uint8_t) e);
	for (unsigned i = 0; i < length; i++) {
		testRun(&mem, &chip, &out2[i], 1);
	}
	uint32_t r = 12345;
	testReset(&chip);
	testAld(&chip, (uint8_t) e);
	for (unsigned i = 0; i < length;) {
		r = r * 1103515245u + 12345u;
		unsigned k = 1 + (r >> 16) % 700;
		k = k < length - i ? k : length - i;
		testRun(&mem, &chip, &out[i], k);
		i += k;
	}
	check(!memcmp(out, out2, length * sizeof(*out)), "%s: Run in pieces doesn't give what it gives a sample at a time", what);
}

static void loadedTests(void) {
	// A state the chip saved comes back unchanged, mid-speech with the FIFO in use
	testReset(&chip);
#if SP0256_SPB640
	uint8_t bytes[64] = { 0 };
	struct Stream s = { bytes, 0 };
	impulseProgram(&s);
	pushBits(bytes, s.bit);
	testSpb640Write(&chip, 0, E_FIFO);
	testRun(&mem, &chip, out, 100);
	check(chip.fromFifo && chip.fifoBit, "the test doesn't save the state partway through a decle");
#else
	testAld(&chip, E_STEPS);
	testRun(&mem, &chip, out, 60);
#endif
	struct Sp0256 saved = chip;
	testLoaded(&chip);
	check(!memcmp(&saved, &chip, sizeof chip), "Loaded changed a state the chip saved");
	// Every byte 0, and every byte FFh: in range after Loaded, and running on
	for (int fill = 0; fill < 2; fill++) {
		memset(&chip, fill ? 0xFF : 0, sizeof chip);
		testLoaded(&chip);
		unsigned char flags[4];
		memcpy(&flags[0], &chip.loaded, 1);
		memcpy(&flags[1], &chip.halted, 1);
		memcpy(&flags[2], &chip.fromFifo, 1);
		memcpy(&flags[3], &chip.interpolating, 1);
		bool ok = flags[0] < 2 && flags[1] < 2 && flags[2] < 2 && flags[3] < 2;
		ok = ok && chip.pc <= 0x7FFFF && chip.stack <= 0x7FFFF && !(chip.stack & 7);
		ok = ok && chip.amplitude >= 0 && chip.amplitude <= 31 << 7 && chip.noise && chip.noise <= 0x7FFF;
		for (int n = 0; n < 6; n++) {
			ok = ok && abs(chip.b[n]) <= 511 && abs(chip.f[n]) <= 511;
		}
		ok = ok && chip.periods < 64 && chip.page >= 1 && chip.page <= 15 && chip.mode < 4 && !(chip.prefix & ~0x30);
		ok = ok && chip.fifoOut < 64 && chip.fifoCount <= 64 && chip.fifoBit < 10;
		for (int i = 0; i < 64; i++) {
			ok = ok && chip.fifo[i] < 0x400;
		}
		check(ok, "a state of %s bytes isn't in range after Loaded", fill ? "FFh" : "0");
		testRun(&mem, &chip, out, 50000);
	}
}

// The SP0256-012's entry points, 0 to 47: how many samples each lasts, from a walk of its microcode
// (entry 0 with an empty FIFO)
static const uint16_t durations012[48] = {
	64, 9856, 4928, 1984, 960, 448, 18618, 4503, 3714, 4030, 5203, 5396, 6293, 4126, 4682, 2889, 4234, 4042, 5295, 5114,
	8203, 8574, 8531, 9285, 8938, 6832, 8433, 5227, 5418, 6685, 6322, 7396, 7049, 4495, 6544, 4533, 7093, 4263, 2374, 3520,
	3692, 3860, 3111, 64, 64, 64, 64, 64,
};

// The SP0256A-AL2's 64 allophones, the same way
static const uint16_t durationsAl2[64] = {
	64, 256, 448, 960, 1984, 2912, 1729, 546, 768, 1472, 984, 1729, 455, 960, 1274, 546, 1820, 768, 1365, 1729, 2002, 455,
	637, 728, 637, 1274, 819, 896, 364, 1280, 728, 1729, 2548, 721, 1105, 1274, 721, 1984, 1341, 819, 1088, 1344, 1152,
	1486, 2002, 819, 1456, 2457, 1452, 910, 1472, 1092, 2093, 1729, 1820, 640, 1365, 1260, 2366, 2002, 2457, 694, 1365, 502,
};

static bool loadRom(const char* path, uint32_t crc, const char* name) {
	FILE* f = fopen(path, "rb");
	if (!f) {
		printf("sp0256test: can't open %s: skipping the %s's checks\n", path, name);
		return false;
	}
	memset(mem.rom, 0, sizeof mem.rom);
	size_t const n = fread(mem.rom + 0x1000, 1, 0x800, f);
	fclose(f);
	uint32_t const c = arqCrc32(mem.rom + 0x1000, n);
	check(n == 0x800 && c == crc, "%s: %zu bytes, CRC-32 %08x, not the %s's 2048 bytes, %08x", path, n, (unsigned) c, name, (unsigned) crc);
	return n == 0x800 && c == crc;
}

// The chip's own output steps: its 8 bits times 256, or its 14 times 4
static bool onStep(int16_t v) {
	return SP0256_WIDE ? v % 4 == 0 : v % 256 == 0;
}

static void rom012Tests(void) {
	unsigned long words = 0, clipped = 0, nonzero = 0;
	int peak = 0;
	for (unsigned e = 0; e < 48; e++) {
		testReset(&chip);
		testAld(&chip, (uint8_t) e);
		unsigned const n = speak(out, 40000);
		check(n == durations012[e] + 1u, "SP0256-012 entry %u lasts %u samples, not %u", e, n - 1, durations012[e]);
		bool const pause = e < 6 || e > 42;
		unsigned sounding = 0, steps = 0;
		for (unsigned i = 0; i < n; i++) {
			sounding += out[i] != 0;
			steps += onStep(out[i]);
			if (!pause) {
				peak = abs(out[i]) > peak ? abs(out[i]) : peak;
				clipped += out[i] == output(-(1 << 20)) || out[i] == output(1 << 20);
			}
		}
		check(steps == n, "SP0256-012 entry %u: a sample off the output's steps", e);
		if (pause) {
			check(!sounding, "SP0256-012 entry %u is a pause, but %u samples sound", e, sounding);
		} else {
			words += n;
			nonzero += sounding;
			check(sounding > n / 4, "SP0256-012 entry %u is a word, but only %u of %u samples sound", e, sounding, n);
		}
		// Each ends with a pause: the chip is silent after it, and stays in standby
		check(!testRun(&mem, &chip, out, 3000) && testSby(&chip), "SP0256-012 entry %u: sound, or no standby, after it ends", e);
	}
	printf("SP0256-012: words %lu samples, %lu sounding, peak %d, %lu at the output's ends\n", words, nonzero, peak, clipped);
	check(peak >= 8192 && clipped * 200 < words, "SP0256-012: words peak at %d, with %lu of %lu samples at the output's ends",
		peak, clipped, words);

	chunkTest(6, 20000, "SP0256-012 entry 6");

#if SP0256_SPB640
	// A word from the FIFO: entry 0's pause, then a JSR to entry 7 pushed as decles, whose return comes back
	// to an empty FIFO; the word as ALD 7 gives it
	testReset(&chip);
	testAld(&chip, 7);
	unsigned const n = speak(out2, 40000);
	uint8_t bytes[4] = { 0 };
	struct Stream s = { bytes, 0 };
	jump(&s, SP0256_JSR, 0x1000 + 2 * 7);
	testReset(&chip);
	pushBits(bytes, s.bit);
	testSpb640Write(&chip, 0, 0);
	unsigned const m = speak(out, 40000);
	check(m == 64 + n && silent(out, 0, 64) && !memcmp(&out[64], out2, (n - 1) * sizeof(*out)),
		"SP0256-012: entry 7 through the FIFO lasts %u samples (not %u) or differs", m - 1, 64 + n - 1);
#endif
}

static void al2Tests(void) {
	for (unsigned e = 0; e < 64; e++) {
		testReset(&chip);
		testAld(&chip, (uint8_t) e);
		unsigned const n = speak(out, 40000);
		check(n == durationsAl2[e] + 1u, "SP0256A-AL2 allophone %u lasts %u samples, not %u", e, n - 1, durationsAl2[e]);
		if (e >= 5) {
			check(!silent(out, 0, n), "SP0256A-AL2 allophone %u is silent", e);
		}
	}
	// The data sheet's PA4 and PA5, 100 and 200 ms: 960 and 1984 samples at 10 kHz, within 5%
	static const unsigned sheet[2] = { 1000, 2000 };
	for (int i = 0; i < 2; i++) {
		unsigned const d = durationsAl2[3 + i];
		check(d * 20 >= sheet[i] * 19 && d * 20 <= sheet[i] * 21, "PA%d lasts %u samples, not within 5%% of %u", 4 + i, d, sheet[i]);
	}
	// "The SP0256 will continue to output the last sound until a pause is addressed": AA (24) goes on
	// after SBY
	testReset(&chip);
	testAld(&chip, 24);
	speak(out, 40000);
	check(testRun(&mem, &chip, out, 2000) && !silent(out, 0, 2000), "AA doesn't go on after SBY");
	testAld(&chip, 4);
	speak(out, 40000);
	check(!testRun(&mem, &chip, out, 2000), "PA5 after AA doesn't stop the sound");
}

static double now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec + (double) t.tv_nsec * 1e-9;
}

// What a sample costs: voiced speech through every stage (63 periods of 255 samples, again and again), a
// chip in standby, and the -012's longest entry if it's given; made 167 at a time, a 60th of a second's
// worth
static void bench(const char* rom) {
	static int16_t frame[167];
	unsigned long sum = 0;
	buildRom();
	struct Stream s = at(0x1A00);
	instruction(&s, 3, SP0256_SETMODE);
	load(&s, SP0256_LOAD_C, 15, &(struct Params) { .am = AM128, .pitch = 255, .b = { 5, 4, 3, 2, 1 }, .f = { 0x18, 8, 0x14, 0x30, 0x20 } });
	instruction(&s, 0, SP0256_RTS);
	struct Stream e = at(0x1000 + 2 * 200);
	jump(&e, SP0256_JMP, 0x1A00);
	const struct {
		const char* what;
		int entry;
	} runs[] = { { "voiced speech", 200 }, { "standby", -1 }, { "SP0256-012 entry 6", 6 } };
	for (int k = 0; k < 3; k++) {
		// (The -012's ROM over the test's microcode, for its entry 6)
		if (k == 2 && (!rom || !loadRom(rom, 0x0de7579du, "SP0256-012"))) {
			break;
		}
		testReset(&chip);
		unsigned long samples = 0;
		double const start = now();
		while (samples < 30000000ul) {
			if (runs[k].entry >= 0 && testSby(&chip)) {
				testAld(&chip, (uint8_t) runs[k].entry);
			}
			testRun(&mem, &chip, frame, 167);
			sum += (uint16_t) frame[166];
			samples += 167;
		}
		double const t = now() - start;
		printf("bench: %s, %.2f ns a sample (%.0fx real time)\n", runs[k].what, t * 1e9 / (double) samples, (double) samples / 10000.0 / t);
	}
	printf("bench: (checksum %lu)\n", sum % 65521);
}

int main(int argc, char** argv) {
	const char* roms[2] = { NULL, NULL };
	int count = 0;
	bool benchmark = false;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--bench")) {
			benchmark = true;
		} else if (count < 2) {
			roms[count++] = argv[i];
		}
	}
	buildRom();
	resetTests();
	aldTests();
	instructionTests();
#if SP0256_SPB640
	fifoTests();
#endif
	chunkTest(E_RESONATOR, 1000, "the resonance");
	chunkTest(E_NOISE, 1000, "noise");
	loadedTests();
	bool rom012 = false;
	if (!roms[0]) {
		printf("sp0256test: no SP0256-012 ROM given: skipping its checks\n");
	} else if (loadRom(roms[0], 0x0de7579du, "SP0256-012")) {
		rom012Tests();
		rom012 = true;
	}
	if (roms[1] && loadRom(roms[1], 0xb504ac15u, "SP0256A-AL2")) {
		al2Tests();
	}
	if (benchmark) {
		bench(rom012 ? roms[0] : NULL);
	}
	printf("%u checks, %u failures\n", checks, failures);
	return failures ? 1 : 0;
}
