/* Copyright (C) 2003-2026 Dean Beeler, Jerome Fisher, Sergey V. Mikayev (Munt's mt32emu)
 * Copyright (c) 2026 Magnominus (this port)
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef ARQULATORS_MT32_H
#define ARQULATORS_MT32_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Roland's MT-32, and the CM-32L and its relatives, ported to C from Munt's mt32emu 2 (https://github.com/munt/munt): its 16-bit
// model of the LA32, the firmware's work in C, the Boss chip's reverb and the analogue filter, out at 48,000 samples a second.
// The ROMs are the user's; struct Mt32 is flat, for a machine's save states.

enum {
	MT32_PARTIALS = 32, MT32_PARTS = 9, MT32_QUEUE = 4096, MT32_SYSTEM = 4096, MT32_ECHO = 16004, MT32_LINE = 16,
	MT32_CONTROL_MOST = 131072, MT32_PCM_MOST = 1048576, MT32_NONE = 0xff,
};

// --- What can be set by MIDI, as it is in the machine's memory: bytes only

struct Mt32Slice {                    // a quarter of a timbre
	uint8_t coarse, fine, pitchFollow, bender, waveform, pcm, width, widthVelocity;
	uint8_t pitchDepth, pitchVelocity, pitchTimeFollow, pitchTime[4], pitchLevel[5];
	uint8_t lfoRate, lfoDepth, lfoModulation;
	uint8_t cutoff, resonance, cutoffFollow, cutoffBias, cutoffBiasLevel, cutoffDepth, cutoffVelocity, cutoffDepthFollow, cutoffTimeFollow;
	uint8_t cutoffTime[5], cutoffLevel[4];
	uint8_t level, levelVelocity, bias1, biasLevel1, bias2, biasLevel2, timeFollow, timeVelocity, time[5], levels[4];
};
struct Mt32Tone {
	uint8_t name[10], structure12, structure34, mute, noSustain;
	struct Mt32Slice slices[4];
};
struct Mt32Patch { uint8_t group, tone, keyShift, fine, benderRange, assign, echo, unused; };
struct Mt32PartSetup { struct Mt32Patch patch; uint8_t level, pan, unused[6]; };
struct Mt32Drum { uint8_t tone, level, pan, echo; };
struct Mt32System { uint8_t tune, echoMode, echoTime, echoLevel, reserve[9], channel[9], volume; };
struct Mt32Memory {
	struct Mt32PartSetup parts[MT32_PARTS];
	struct Mt32Drum drums[85];
	struct Mt32Tone tones[8];
	struct Mt32Patch patches[128];
	struct { struct Mt32Tone tone; uint8_t unused[10]; } own[64];
	struct Mt32System system;
	uint8_t reserved;
};

// --- The ROMs, taken apart once: the host's. The samples are too, and have to stay where they are

struct Mt32Roms {
	const int16_t* samples;
	struct { uint32_t at, length; uint16_t pitch; uint8_t loops, untuned; } waves[256];
	struct Mt32Tone tones[192];       // groups A, B and rhythm
	uint32_t waveCount;
	uint8_t toneMost[256], partMost[16], drumMost[4], systemMost[23];
	uint8_t drums[85 * 4], reserve[9], pans[9], programs[8];
	uint8_t old;                      // the first MT-32, with its own ways
	uint8_t fast;                     // the CM-32LN's quicker processor
	uint8_t drumTones;                // that it can play, the 64 of one's own too
	uint8_t levelDown[101], volumeDown[101], width[101], logTime[256];
	uint16_t exponent[512], logSine[512];
	int32_t pan[15];
};
// Which one a control ROM is, by its SHA-1: -1 for none of those known
int mt32Version(const void* control, size_t size);
const char* mt32Name(int version);
size_t mt32PcmSize(int version);      // the PCM ROM's, in bytes
bool mt32IsPcm(int version, const void* pcm, size_t size);
// samples has room for mt32PcmSize() bytes. false: they don't hold together
bool mt32Open(struct Mt32Roms* r, int version, const void* control, size_t size, const void* pcm, int16_t* samples);

// --- The machine

struct Mt32Ramp { uint32_t now, target, step; uint8_t down, countdown, raised, reserved; };
struct Mt32Wave {
	uint32_t amp, step, at;
	uint32_t squareAt, sineAt;        // within the square's and the resonance's part
	uint32_t resonanceDown, decay;
	uint32_t high, low, factor;       // the straight parts' lengths, and how the wave is stretched
	uint32_t squareFade, resonanceFade;
	uint16_t logs[2];
	uint16_t pcm;                     // 0xffff: it makes its own
	uint8_t minus[2];
	uint8_t active, saw, width, part, sinePart, between, plain, reserved[3];
};
struct Mt32Partial {
	struct Mt32Ramp amp, cutoff;
	struct Mt32Wave wave;
	uint32_t lastAmp, lastCutoff;
	uint32_t elapsed, basePitch, shifts, random;
	int32_t pitchTarget, pitchNow, counter, increment;
	int32_t left, right;
	int32_t biasDown, velocityDown, keyDown, cutoffKeyDown;
	uint32_t cutoffMultiple;
	int16_t lfo, pitchStep;
	uint16_t pitchDue, pitch, lastPitch;
	uint16_t tone;                    // 0 to 255 as the machine counts them, from 256 on the parts' own
	int8_t pitchKeyDown;
	uint8_t slice, drum, owner, poly, pair, mix, position;
	uint8_t ampTarget, ampPhase, playing, cutoffBase, cutoffTarget, cutoffPhase, pitchPhase;
	uint8_t echo;
	uint8_t reserved[6];
};
struct Mt32Poly { uint8_t part, key, velocity, count, sustain, state, partials[4], next, reserved; };
struct Mt32Part {
	int32_t bend;
	uint16_t bendRange, rpn;
	uint8_t pedal, count, first, last, modulation, expression, nrpn, reserved;
};

struct Mt32 {
	struct Mt32Memory memory;
	struct Mt32Partial partials[MT32_PARTIALS];
	struct Mt32Poly polys[MT32_PARTIALS];
	struct Mt32Part parts[MT32_PARTS];
	uint8_t channels[16][9];          // the parts on each
	uint8_t idle[MT32_PARTIALS];
	uint8_t idleCount;
	uint8_t aborting, abortingAt;     // a note that is cut off for the message that waits, and how far that is
	uint8_t waiting;
	int32_t tune;
	uint32_t queueAt, queueCount;
	uint8_t queue[MT32_QUEUE];        // from the cable
	uint32_t systemCount;             // 0 none, else with its F0h
	uint8_t system[MT32_SYSTEM];
	uint8_t status, have, bytes[2];
	uint8_t echoMode, echoDry, echoWet, echoBack[3];
	uint16_t echoAt[7];
	int16_t echo[MT32_ECHO];
	float lines[2][MT32_LINE];
	uint32_t lineAt, linePhase;
};

void mt32Power(struct Mt32* m, const struct Mt32Roms* r);
// A state that can't be one of the machine's starts it anew
void mt32Loaded(struct Mt32* m, const struct Mt32Roms* r);
// The next byte of the MIDI cable
void mt32Byte(struct Mt32* m, uint8_t data);
// The next samples, left and right, added to what is there: 32768 is full
void mt32Render(struct Mt32* m, const struct Mt32Roms* r, int32_t* out, unsigned count);
// What the reverb and the filter are given, at 32,000 samples a second, for tests: left, right, left and right for the reverb, and the reverb's
enum { MT32_BLOCK = 64 };
struct Mt32Streams { int16_t dry[2][MT32_BLOCK], send[2][MT32_BLOCK], wet[2][MT32_BLOCK]; };
void mt32Streams(struct Mt32* m, const struct Mt32Roms* r, struct Mt32Streams* s, unsigned count);

#endif
