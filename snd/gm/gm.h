/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_GM_H
#define ARQULATORS_GM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A General MIDI synthesizer of 64 voices that plays a SoundFont 2's instruments, at 48,000 samples a second. It isn't any real
// one: how it sounds is the file's. The file is the host's; struct Gm is flat, for a machine's save states.

enum { GM_RATE = 48000, GM_VOICES = 64, GM_CHANNELS = 16, GM_BLOCK = 64, GM_ECHO = 8192, GM_NAME = 21 };

// The file, checked once as it is opened: everything in it that is used later is within it. The bytes stay the caller's, and have
// to stay where they are, at an even address.
struct GmFont {
	const uint8_t* data;
	const int16_t* samples;
	uint32_t sampleCount;
	const uint8_t* part[9];           // phdr, pbag, pmod, pgen, inst, ibag, imod, igen, shdr
	uint32_t count[9];                // each one's entries without the last, which only ends it
	char name[GM_NAME * 2];
};
bool gmOpen(struct GmFont* f, const void* data, size_t size);

struct GmEnvelope {
	float level;                      // of the volume's: 1 to 0 as the attack goes, and then 96 dB down in the same; the other's as it is
	float attack, decay, sustain, release;   // how far in a block
	int32_t delay, hold;              // blocks to go
	uint8_t stage;
	uint8_t reserved[3];
};
struct GmWave { float at, by; int32_t delay; };

struct GmVoice {
	uint32_t at, part;                // the sample and how far it is to the next one, in 2^32ths
	uint32_t end, loop, loopEnd;
	uint32_t age;
	float cents;                      // from the sample's own pitch at 48 kHz
	float down;                       // dB
	float pan;                        // -1 to 1
	float cutoff, resonance;          // cents, dB
	float vibrato, bend, sweep;       // cents, by the two waves and the second envelope
	float cutoffWave, cutoffSweep, tremolo;
	float echo;
	float gain[3], fade[3];           // left, right and echo, and what each sample adds
	float a1, a2, b0, z1, z2;         // the filter
	struct GmEnvelope volume, other;
	struct GmWave wave, second;       // the modulation's and the vibrato's
	uint32_t step;                    // a sample's, the lower bits
	uint32_t whole;                   // and its samples
	uint8_t on, channel, key, group;
	uint8_t loops;                    // 0 no, 1 always, 3 until it is let go
	uint8_t released, held, filtered;
};

struct GmChannel {
	uint8_t program, bank, volume, expression, pan, wheel, pressure, echo;
	uint8_t pedal, drums;
	uint8_t rpn[2];
	uint16_t bend;                    // 8192 in the middle
	uint8_t range, rangeFine;         // of the bend, in semitones and cents
	uint16_t fine;                    // 8192 in the middle
	uint8_t coarse;                   // 64 in the middle
	uint8_t reserved;
};

struct Gm {
	struct GmVoice voices[GM_VOICES];
	struct GmChannel channels[GM_CHANNELS];
	uint32_t age;
	uint32_t into;                    // of the running block, samples
	float master;
	uint8_t status, have, bytes[2];   // the message so far
	uint8_t inSystem, systemCount, system[62];
	uint16_t echoAt[6];               // each one's place
	int16_t echo[GM_ECHO];            // what the echo's delays have, one behind the other
	float echoLow[4];
};

void gmPower(struct Gm* g);
// A state's numbers brought into the range a machine gives them
void gmLoaded(struct Gm* g, const struct GmFont* f);
// The next byte of the MIDI cable
void gmByte(struct Gm* g, const struct GmFont* f, uint8_t data);
// The next samples, left and right, added to what is there: 32768 is full
void gmRender(struct Gm* g, const struct GmFont* f, int32_t* out, unsigned count);

#endif
