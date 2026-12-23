/* Copyright (c) superctr, Valley Bell, Vas Crabb
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * After MAME 0.289 (BSD-3-Clause), commit f34f02505e32c1993c6a782b6814232cbfc74e36:
 * src/devices/sound/qsoundhle.cpp (superctr, Valley Bell), and for the port and the registers the
 * comments of qsound.cpp (Vas Crabb); see LICENSES/BSD-3-Clause-MAME.txt. */

// QSound's steps (qsound.h has its state). Included by each machine after it defines:
//   QSOUND_NAME(x)           a prefix for the functions made here (e.g. boardQsound##x)
//   QSOUND_BUS               the type passed through to QSOUND_ROM and QSOUND_DSP_ROM (the machine)
//   QSOUND_ROM(m, s, a)      the sample ROM's byte at address a (0 to $FFFFFF: a bank's 64 KiB and the
//                            bank's lower 8 bits above it) for the chip s, as the board mirrors a smaller
//                            ROM. a is a plain variable, so it may be used more than once.
//   QSOUND_DSP_ROM(m, s, a)  the 16-bit word a (0 to $FFF) of the DSP's program ROM, for its tables: the
//                            stereo volumes, the ADPCM steps and the filters. The emulator has to bring the
//                            ROM. In MAME's dump of it, dl-1425.bin (8 KiB), word a is byte 2a plus 256
//                            times byte 2a + 1.
// and gets QSOUND_NAME(Power)(s) and QSOUND_NAME(Reset)(s); QSOUND_NAME(Write)(s, offset, data), the write
// port's three bytes: a word's upper byte (offset 0) and lower byte (1), then the register it goes to (2);
// QSOUND_NAME(Register)(s, address, data), the same in one go; QSOUND_NAME(Read)(s), the ready flag, $80
// when the DSP can take a register and 0 while it can't; QSOUND_NAME(Run)(m, s, out, n), which makes the
// next n pairs of samples into out[0] to out[2n - 1], left first; and QSOUND_NAME(Loaded)(s), to call
// after a save state is put back into s (a crafted one checked, a saved one unchanged).
//
// The samples are the chip's own, for the machine to resample: a pair every QSOUND_DIVIDER cycles of its
// 60 MHz input clock, which the DSP halves and then takes 1248 of its cycles a pair (24038.46 Hz). A
// machine runs the chip up to the time of each read, and of each write to offset 2, before making it: the
// DSP takes a register a sample, and the ready flag shows the samples already made.
//
// Levels. A sample is what the DSP sends the DAC, 16 bits, held at -32767 and 32767, so full scale is
// 32768: MAME's level, where 1.0 is full scale, is exactly out[n] / 32768.0, before the route's gain.
// (The volume control chip after the DAC isn't here, nor in MAME.)
//
// The registers, from the comments in MAME's qsound.cpp, with voice n in 0 to 15:
//   8n      the bank of voice n + 1 (of voice 0 for n = 15), as the DSP reads a sample one read late
//   8n + 1  its address in its bank        8n + 2  its rate, 4096 for one sample a pair
//   8n + 3  the part of a sample past it   8n + 4  how far its loop goes back from its end
//   8n + 5  its end                        8n + 6  its volume
//   $80 + n   its place from left to right: a place in the DSP ROM's table, $110 (left) to $130 (right)
//   $90-$92   the ADPCM voices' places
//   $93       the echo's feedback          $BA + n  how much of voice n goes to the echo
//   $CA + 4n  ADPCM voice n's start, end, bank and volume (n in 0 to 2)
//   $D6 + n   starts ADPCM voice n when it isn't 0
//   $D9       the echo's length, plus $554 (or $53C in the second mode)
//   $DA-$DD   the filters' places in the DSP's ROM: left wet, left dry, right wet, right dry
//   $DE-$E1   the delays, in the same order; they are put to use when $E2 isn't 0
//   $E3       the part of the program to run next (enum QsoundState)
//   $E4-$E7   the volumes, in the same order
//
// What is skipped here and not in MAME, as no sample can tell: the ROM reads and volumes of a voice at
// volume 0 (its address moves on all the same), an ADPCM voice that has ended, and a filter whose inputs
// are all 0. Everything else is MAME's integer arithmetic to the bit, and where MAME's sums go past 32
// bits (only settings no sound driver makes) they wrap here, as they do in MAME as it is built.

#include <stdbool.h>
#include <string.h>

#ifndef ARQULATORS_QSOUND_TABLES
#define ARQULATORS_QSOUND_TABLES
enum { QSOUND_DIVIDER = 2 * 1248 };

// The program's parts, by their places in the DSP's ROM. Any other number is the first start.
enum QsoundState {
	QSOUND_BOOT = 0x000,
	QSOUND_INIT1 = 0x288,     // its start in the first mode: one filter a side, of 95 taps
	QSOUND_INIT2 = 0x61A,     // and in the second: two a side, of 45 and 44 taps
	QSOUND_REFRESH1 = 0x039,  // the filters' taps read from the ROM
	QSOUND_REFRESH2 = 0x04F,
	QSOUND_NORMAL1 = 0x314,   // playing
	QSOUND_NORMAL2 = 0x6B2,
};

// Tables in the DSP's ROM, and lines in its RAM
enum {
	QSOUND_PANS = 0x110,       // a volume for each place on the left's dry side
	QSOUND_PANS_WET = 98,      // from there to the wet side's
	QSOUND_PANS_RIGHT = 196,   // and to the right's
	QSOUND_STEPS = 0x9DC,      // what each ADPCM nibble does to the step size, from -8
	QSOUND_FILTERS = 0xD53,    // the first mode's filters, 95 taps each
	QSOUND_ECHO1 = 0x554,      // the echo's line in each mode
	QSOUND_ECHO2 = 0x53C,
	QSOUND_CHUNK = 64,         // the most samples made in one go
	QSOUND_LANES = 16,         // the loops below go by these, for the compiler to make vectors of
	QSOUND_LINE = 51,          // a delay line's length
};
#endif

static inline int32_t QSOUND_NAME(Clamp)(int32_t v, int32_t low, int32_t high) {
	return v < low ? low : v > high ? high : v;
}

static inline void QSOUND_NAME(Reset)(struct Qsound* s) {
	s->ready = 0;
	s->out[0] = s->out[1] = 0;
	s->state = QSOUND_BOOT;
	s->count = 0;
}

static void QSOUND_NAME(Power)(struct Qsound* s) {
	memset(s, 0, sizeof(*s));
	QSOUND_NAME(Reset)(s);
}

static inline uint8_t QSOUND_NAME(Read)(const struct Qsound* s) {
	return s->ready;
}

static void QSOUND_NAME(Register)(struct Qsound* s, uint8_t address, uint16_t data) {
	s->ready = 0;
	if (address < 0x80) {
		struct QsoundVoice* const v = &s->voices[address >> 3];
		switch (address & 7) {
		case 0:
			s->voices[((address >> 3) + 1) & 15].bank = data;
			break;
		case 1:
			v->address = (int16_t) data;
			break;
		case 2:
			v->rate = data;
			break;
		case 3:
			v->phase = data;
			break;
		case 4:
			v->loopLength = (int16_t) data;
			break;
		case 5:
			v->end = (int16_t) data;
			break;
		case 6:
			v->volume = (int16_t) data;
			break;
		default:
			break;
		}
	} else if (address < 0x93) {
		s->pan[address - 0x80] = data;
	} else if (address == 0x93) {
		s->echo.feedback = (int16_t) data;
	} else if (address < 0xBA) {
		return;
	} else if (address < 0xCA) {
		s->voices[address - 0xBA].echo = (int16_t) data;
	} else if (address < 0xD6) {
		struct QsoundAdpcm* const v = &s->adpcm[(address - 0xCA) >> 2];
		switch ((address - 0xCA) & 3) {
		case 0:
			v->start = data;
			break;
		case 1:
			v->end = data;
			break;
		case 2:
			v->bank = data;
			break;
		default:
			v->volume = (int16_t) data;
			break;
		}
	} else if (address < 0xD9) {
		s->adpcm[address - 0xD6].flag = data;
	} else if (address == 0xD9) {
		s->echo.end = data;
	} else if (address < 0xDE) {
		unsigned const n = address - 0xDAu;
		(n & 1 ? s->dryFilter : s->wetFilter)[n >> 1].table = data;
	} else if (address < 0xE2) {
		unsigned const n = address - 0xDEu;
		(n & 1 ? s->dry : s->wet)[n >> 1].delay = (int16_t) data;
	} else if (address == 0xE2) {
		s->delayUpdate = data;
	} else if (address == 0xE3) {
		s->next = data;
	} else if (address < 0xE8) {
		unsigned const n = address - 0xE4u;
		(n & 1 ? s->dry : s->wet)[n >> 1].volume = (int16_t) data;
	}
}

static inline void QSOUND_NAME(Write)(struct Qsound* s, unsigned offset, uint8_t data) {
	if (offset == 0) {
		s->data = (uint16_t) ((s->data & 0x00FF) | data << 8);
	} else if (offset == 1) {
		s->data = (uint16_t) ((s->data & 0xFF00) | data);
	} else if (offset == 2) {
		QSOUND_NAME(Register)(s, data, s->data);
	}
}

// The program's start: a sample that sets every register, then two more
static void QSOUND_NAME(Init)(struct Qsound* s) {
	if (s->count >= 2) {
		s->count = 0;
		s->state = s->next;
		return;
	}
	if (s->count == 1) {
		s->count++;
		return;
	}
	memset(s->voices, 0, sizeof(s->voices));
	memset(s->adpcm, 0, sizeof(s->adpcm));
	memset(s->levels, 0, sizeof(s->levels));
	memset(&s->echo, 0, sizeof(s->echo));
	memset(s->wetFilter, 0, sizeof(s->wetFilter));
	memset(s->dryFilter, 0, sizeof(s->dryFilter));
	memset(s->wet, 0, sizeof(s->wet));
	memset(s->dry, 0, sizeof(s->dry));
	for (int i = 0; i < 19; i++) {
		s->pan[i] = QSOUND_PANS + 0x10;
	}
	for (int i = 0; i < 16; i++) {
		s->voices[i].bank = 0x8000;
	}
	for (int i = 0; i < 3; i++) {
		s->adpcm[i].bank = 0x8000;
	}
	if (s->state != QSOUND_INIT2) {
		s->dry[0].delay = 46;
		s->dry[1].delay = 48;
		s->wetFilter[0].table = QSOUND_FILTERS + 95 * 1;
		s->wetFilter[1].table = QSOUND_FILTERS + 95 * 2;
		s->echo.end = QSOUND_ECHO1 + 6;
		s->next = QSOUND_REFRESH1;
	} else {
		s->wet[0].delay = 1;
		s->wetFilter[0].table = s->dryFilter[0].table = 0xF73;
		s->wetFilter[1].table = s->dryFilter[1].table = 0xFA4;
		s->echo.end = QSOUND_ECHO2 + 6;
		s->next = QSOUND_REFRESH2;
	}
	for (int i = 0; i < 2; i++) {
		s->wet[i].volume = s->dry[i].volume = 0x3FFF;
	}
	s->delayUpdate = 1;
	s->ready = 0;
	s->count = 1;
}

static void QSOUND_NAME(Taps)(QSOUND_BUS* m, struct Qsound* s, struct QsoundFilter* f, unsigned count) {
	f->place = 0;
	f->count = (uint8_t) count;
	memset(f->taps, 0, sizeof(f->taps));
	for (unsigned i = 0; i < count; i++) {
		uint32_t const a = (f->table + i) & 0xFFF;
		f->taps[i] = (int16_t) QSOUND_DSP_ROM(m, s, a);
	}
	(void) m;
	(void) s;
}

static void QSOUND_NAME(Refresh)(QSOUND_BUS* m, struct Qsound* s) {
	bool const second = s->state == QSOUND_REFRESH2;
	for (int i = 0; i < 2; i++) {
		QSOUND_NAME(Taps)(m, s, &s->wetFilter[i], second ? 45 : 95);
		if (second) {
			QSOUND_NAME(Taps)(m, s, &s->dryFilter[i], 44);
		}
	}
	s->state = s->next = second ? QSOUND_NORMAL2 : QSOUND_NORMAL1;
}

// A voice's level taken into the two sides' sums, dry and wet, by the volumes of its place
static inline void QSOUND_NAME(Mix)(QSOUND_BUS* m, struct Qsound* s, uint32_t mix[4][QSOUND_CHUNK], const int16_t* level, unsigned pan,
	uint32_t n) {
	for (unsigned side = 0; side < 4; side++) {
		uint32_t const a = (pan + (side >> 1) * QSOUND_PANS_RIGHT + (side & 1) * QSOUND_PANS_WET) & 0xFFF;
		int16_t const volume = (int16_t) QSOUND_DSP_ROM(m, s, a);
		uint32_t* const sum = mix[side];
		if (n < QSOUND_LANES / 2) {
			for (uint32_t k = 0; k < n; k++) {
				sum[k] -= (uint32_t) (level[k] * volume);
			}
			continue;
		}
		for (uint32_t k = 0; k < n; k += QSOUND_LANES) {
			for (unsigned i = 0; i < QSOUND_LANES; i++) {
				sum[k + i] -= (uint32_t) (level[k + i] * volume);
			}
		}
	}
	(void) m;
	(void) s;
}

// A voice's address moved on by a sample, in 4096ths, and back by its loop if that reaches its end
static inline int32_t QSOUND_NAME(Move)(int32_t at, int32_t rate, int32_t end, int32_t loop) {
	at += rate;
	at -= at >= end ? loop : 0;
	return QSOUND_NAME(Clamp)(at, -0x8000000, 0x7FFFFFF);
}

static inline void QSOUND_NAME(Voice)(QSOUND_BUS* m, struct Qsound* s, unsigned n, uint32_t mix[4][QSOUND_CHUNK], uint32_t* echo,
	int16_t* level, uint32_t samples) {
	struct QsoundVoice* const v = &s->voices[n];
	int32_t const rate = v->rate, end = v->end * 4096, loop = v->loopLength * 4096;
	int32_t at = v->address * 4096 + (v->phase >> 4);
	if (v->volume) {
		// (Of the bank's 15 bits, the ROM has the lower 8.)
		uint32_t const bank = (v->bank & 0xFFu) << 16;
		int32_t const volume = v->volume;
		for (uint32_t k = 0; k < samples; k++) {
			uint32_t const a = bank | ((uint32_t) at >> 12 & 0xFFFF);
			// (The byte is the upper half of a 16-bit sample.)
			level[k] = (int16_t) (volume * (int16_t) (uint16_t) ((unsigned) (uint8_t) QSOUND_ROM(m, s, a) << 8) >> 14);
			at = QSOUND_NAME(Move)(at, rate, end, loop);
		}
		int32_t const amount = v->echo;
		for (uint32_t k = 0; amount && k < samples; k++) {
			echo[k] += (uint32_t) (level[k] * amount) << 2;
		}
		QSOUND_NAME(Mix)(m, s, mix, level, s->pan[n], samples);
		s->levels[n] = level[samples - 1];
	} else {
		for (uint32_t k = 0; k < samples; k++) {
			int32_t const next = QSOUND_NAME(Move)(at, rate, end, loop);
			if (next == at) {
				break;  // it stays here
			}
			at = next;
		}
		s->levels[n] = 0;
	}
	v->address = (int16_t) (at >> 12);
	v->phase = (uint16_t) ((uint32_t) at << 4);
	(void) m;
}

// An ADPCM voice's turn, every third sample: half a byte. Its last level goes in and its next comes out.
static inline int16_t QSOUND_NAME(Adpcm)(QSOUND_BUS* m, struct Qsound* s, struct QsoundAdpcm* v, int32_t level, bool lower) {
	if (!lower) {
		if (v->address == v->end) {
			v->playing = 0;
		}
		if (v->flag) {
			v->flag = 0;
			level = 0;
			v->step = 10;
			v->playing = v->volume;
			v->address = v->start;
		}
	}
	if (!v->playing) {
		return 0;  // (all that is left to move is set again when it starts)
	}
	uint32_t const a = (v->bank & 0xFFu) << 16 | v->address;
	unsigned const byte = (uint8_t) QSOUND_ROM(m, s, a), nibble = lower ? byte & 15 : byte >> 4;
	int const move = (int) (nibble ^ 8) - 8;
	v->address = (uint16_t) (v->address + lower);
	// The step size times the nibble and a half, away from 0 (and down for a nibble of 0)
	int32_t const add = (1 + 2 * (move < 0 ? -move : move)) * v->step >> 1;
	level = QSOUND_NAME(Clamp)(level + (move <= 0 ? -add : add), -32768, 32767);
	uint32_t const t = (uint32_t) (QSOUND_STEPS + 8 + move);
	int16_t const step = (int16_t) ((int32_t) (uint16_t) QSOUND_DSP_ROM(m, s, t) * v->step >> 6);
	v->step = (int16_t) QSOUND_NAME(Clamp)(step, 1, 2000);
	(void) m;
	(void) s;
	return (int16_t) (level * v->playing >> 16);
}

// The ADPCM voices, each holding its level for three samples
static inline void QSOUND_NAME(AdpcmVoices)(QSOUND_BUS* m, struct Qsound* s, uint32_t mix[4][QSOUND_CHUNK], uint32_t n) {
	for (unsigned i = 0; i < 3; i++) {
		struct QsoundAdpcm* const v = &s->adpcm[i];
		if (!v->playing && !v->flag && !s->levels[16 + i]) {
			continue;
		}
		int16_t level[QSOUND_CHUNK] = { 0 };
		bool sounds = false;
		unsigned turn = s->count;
		for (uint32_t k = 0; k < n; k++) {
			if (turn % 3 == i) {
				s->levels[16 + i] = QSOUND_NAME(Adpcm)(m, s, v, s->levels[16 + i], turn >= 3);
			}
			level[k] = s->levels[16 + i];
			sounds |= level[k] != 0;
			turn = turn == 5 ? 0 : turn + 1;
		}
		if (sounds) {
			QSOUND_NAME(Mix)(m, s, mix, level, s->pan[16 + i], n);
		}
	}
}

// The sum of the voices' echo through its line, onto the left's dry side and the right's wet side
static inline void QSOUND_NAME(Echo)(struct Qsound* s, uint32_t mix[4][QSOUND_CHUNK], const uint32_t* in, uint32_t n) {
	struct QsoundEcho* const e = &s->echo;
	int16_t const length = (int16_t) (e->end - (s->state == QSOUND_NORMAL2 ? QSOUND_ECHO2 : QSOUND_ECHO1));
	e->length = (int16_t) QSOUND_NAME(Clamp)(length, 0, 1024);
	for (uint32_t k = 0; k < n; k++) {
		// The last two samples out of the line, averaged
		int16_t const old = e->line[e->place];
		int32_t const out = (old + e->last) >> 1;
		e->last = old;
		e->line[e->place] = (int16_t) ((int32_t) (in[k] + ((uint32_t) (out * e->feedback) << 2)) >> 16);
		e->place = (int16_t) (e->place + 1 >= e->length ? 0 : e->place + 1);
		mix[0][k] += (uint32_t) out << 14;
		mix[3][k] += (uint32_t) out << 14;
	}
}

// A filter's sum over a window of its inputs, the oldest first, with taps of 0 past its own up to size
static inline int32_t QSOUND_NAME(Window)(const int16_t* taps, const int16_t* inputs, unsigned size) {
	uint32_t sum = 0;
	for (unsigned i = 0; i < size; i++) {
		sum += (uint32_t) (taps[i] * inputs[i]);
	}
	return (int32_t) (0 - (sum << 2));
}

// n samples through a filter, in place: the upper 16 bits of its sums. With nothing but 0 among its inputs
// it gives 0.
static void QSOUND_NAME(Filter)(struct QsoundFilter* f, int16_t* samples, uint32_t n) {
	if (!f->count) {
		// Before its taps are read it gives 0, and keeps only its last input
		f->inputs[0] = samples[n - 1];
		memset(samples, 0, n * sizeof(*samples));
		return;
	}
	uint16_t any = 0;
	for (unsigned i = 0; i < 94; i++) {
		any |= (uint16_t) f->inputs[i];
	}
	for (uint32_t k = 0; k < n; k++) {
		any |= (uint16_t) samples[k];
	}
	if (!any) {
		f->place = (uint8_t) ((f->place + n) % (f->count - 1u));
		return;
	}
	// The inputs it has kept, oldest first, then the new ones, and room for the last window
	int16_t line[94 + QSOUND_CHUNK + 4];
	unsigned const kept = f->count - 1u, older = kept - f->place;
	memcpy(line, f->inputs + f->place, older * sizeof(*line));
	memcpy(line + older, f->inputs, f->place * sizeof(*line));
	memcpy(line + kept, samples, n * sizeof(*line));
	memset(line + kept + n, 0, 4 * sizeof(*line));
	unsigned place = f->place;
	for (uint32_t k = 0; k < n; k++) {
		f->inputs[place] = samples[k];
		place = place + 1 == kept ? 0 : place + 1;
	}
	f->place = (uint8_t) place;
	if (kept < 48) {
		for (uint32_t k = 0; k < n; k++) {
			samples[k] = (int16_t) (QSOUND_NAME(Window)(f->taps, line + k, 48) >> 16);
		}
	} else {
		for (uint32_t k = 0; k < n; k++) {
			samples[k] = (int16_t) (QSOUND_NAME(Window)(f->taps, line + k, 96) >> 16);
		}
	}
}

// n samples through a delay line and its volume, added to sum
static inline void QSOUND_NAME(Delay)(struct QsoundDelay* d, const int16_t* samples, uint32_t* sum, uint32_t n) {
	int write = d->write, read = d->read;
	int32_t const volume = d->volume;
	for (uint32_t k = 0; k < n; k++) {
		d->line[write] = samples[k];
		sum[k] += (uint32_t) (d->line[read] * volume);
		write = write + 1 == QSOUND_LINE ? 0 : write + 1;
		read = read + 1 == QSOUND_LINE ? 0 : read + 1;
	}
	d->write = (int16_t) write;
	d->read = (int16_t) read;
}

// Where a delay line is read from, for its delay
static inline void QSOUND_NAME(DelayUpdate)(struct QsoundDelay* d) {
	int const read = (d->write - d->delay) % QSOUND_LINE;
	d->read = (int16_t) (read < 0 ? read + QSOUND_LINE : read);
}

// n samples of the program at play: up to QSOUND_CHUNK, or one if the delays are to be put to use
static void QSOUND_NAME(Play)(QSOUND_BUS* m, struct Qsound* s, int16_t* out, uint32_t n) {
	uint32_t mix[4][QSOUND_CHUNK];  // left dry, left wet, right dry, right wet
	uint32_t echo[QSOUND_CHUNK];
	int16_t level[QSOUND_CHUNK];
	uint32_t const size = (n + QSOUND_LANES - 1) & ~(QSOUND_LANES - 1u);  // what the loops by lanes reach
	for (unsigned i = 0; i < 4; i++) {
		memset(mix[i], 0, size * sizeof(**mix));
	}
	memset(echo, 0, size * sizeof(*echo));
	memset(level, 0, size * sizeof(*level));
	s->ready = 0x80;
	for (unsigned i = 0; i < 16; i++) {
		QSOUND_NAME(Voice)(m, s, i, mix, echo, level, n);
	}
	QSOUND_NAME(AdpcmVoices)(m, s, mix, n);
	QSOUND_NAME(Echo)(s, mix, echo, n);
	for (unsigned side = 0; side < 2; side++) {
		int16_t dry[QSOUND_CHUNK], wet[QSOUND_CHUNK];
		for (uint32_t k = 0; k < n; k++) {
			dry[k] = (int16_t) (QSOUND_NAME(Clamp)((int32_t) mix[2 * side][k], -0x1FFFFFFF, 0x1FFFFFFF) >> 14);
			wet[k] = (int16_t) (QSOUND_NAME(Clamp)((int32_t) mix[2 * side + 1][k], -0x1FFFFFFF, 0x1FFFFFFF) >> 14);
		}
		QSOUND_NAME(Filter)(&s->wetFilter[side], wet, n);
		if (s->state == QSOUND_NORMAL2) {
			QSOUND_NAME(Filter)(&s->dryFilter[side], dry, n);
		}
		uint32_t sum[QSOUND_CHUNK];
		memset(sum, 0, n * sizeof(*sum));
		QSOUND_NAME(Delay)(&s->wet[side], wet, sum, n);
		QSOUND_NAME(Delay)(&s->dry[side], dry, sum, n);
		for (uint32_t k = 0; k < n; k++) {
			out[2 * k + side] = (int16_t) QSOUND_NAME(Clamp)((int32_t) (sum[k] + 0x2000) >> 14, -0x7FFF, 0x7FFF);
		}
		s->out[side] = out[2 * (n - 1) + side];
		if (s->delayUpdate) {
			QSOUND_NAME(DelayUpdate)(&s->wet[side]);
			QSOUND_NAME(DelayUpdate)(&s->dry[side]);
		}
	}
	s->delayUpdate = 0;
}

static void QSOUND_NAME(Run)(QSOUND_BUS* m, struct Qsound* s, int16_t* out, uint32_t n) {
	while (n) {
		uint32_t made = 1;
		switch (s->state) {
		case QSOUND_NORMAL1:
		case QSOUND_NORMAL2:
			// The next part of the program is taken up every sixth sample
			made = s->delayUpdate ? 1 : s->next != s->state ? 6u - s->count : QSOUND_CHUNK;
			made = made < n ? made : n;
			QSOUND_NAME(Play)(m, s, out, made);
			if (s->count + made > 5) {
				s->state = s->next;
			}
			s->count = (uint8_t) ((s->count + made) % 6);
			break;
		case QSOUND_REFRESH1:
		case QSOUND_REFRESH2:
			QSOUND_NAME(Refresh)(m, s);
			out[0] = s->out[0];
			out[1] = s->out[1];
			break;
		default:
			QSOUND_NAME(Init)(s);
			out[0] = s->out[0];
			out[1] = s->out[1];
			break;
		}
		out += 2 * made;
		n -= made;
	}
}

// After a save state is put back: every place in a line or a ring and every count to what the chip can
// give it, so that a state from elsewhere can't read past one. (No-ops for any state the chip saved
// itself.)
static inline void QSOUND_NAME(Loaded)(struct Qsound* s) {
	for (int i = 0; i < 3; i++) {
		s->adpcm[i].step = (int16_t) QSOUND_NAME(Clamp)(s->adpcm[i].step, 0, 2000);
	}
	s->echo.place &= 1023;
	s->echo.length = (int16_t) QSOUND_NAME(Clamp)(s->echo.length, 0, 1024);
	for (int i = 0; i < 4; i++) {
		struct QsoundFilter* const f = i & 1 ? &s->dryFilter[i >> 1] : &s->wetFilter[i >> 1];
		if (f->count != 0 && f->count != 44 && f->count != 45) {
			f->count = 95;
		}
		if (f->place >= (f->count ? f->count - 1 : 1)) {
			f->place = 0;
		}
		for (int n = f->count; n < 96; n++) {
			f->taps[n] = 0;
		}
		struct QsoundDelay* const d = i & 1 ? &s->dry[i >> 1] : &s->wet[i >> 1];
		d->write = d->write < 0 || d->write >= QSOUND_LINE ? 0 : d->write;
		d->read = d->read < 0 || d->read >= QSOUND_LINE ? 0 : d->read;
	}
	s->count %= 6;
	s->ready &= 0x80;
}

#undef QSOUND_NAME
#undef QSOUND_BUS
#undef QSOUND_ROM
#undef QSOUND_DSP_ROM
