/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */

// The OPN's steps (opn.h has its state). Included by each machine after it defines:
//   OPN_NAME(x)                     a prefix for the functions made here (e.g. mdYm##x)
//   OPN_YM3438                      (optional) 1 for the YM3438: its DAC has no crossover distortion
//                                   (the YM2612's offset around zero, the "ladder effect"). 0, the
//                                   default, for the YM2612.
//   OPN_CHANNELS                    (optional) a mask of the FM channels the chip has, bit n for channel
//                                   n (0 to 5): 0x3f, the default, for all six. Those it lacks are silent.
//   OPN_DAC                         (optional) 1, the default, for the YM2612 and YM3438's DAC (registers
//                                   0x2a and 0x2b, in place of channel 6); 0 for a chip without it.
//   OPN_OPNB                        (optional) 1 for the YM2610's output, which goes out to a DAC of its
//                                   own (the YM3016) at full precision: each operator's 14 bits halved to
//                                   13 and summed, with neither the YM2612's 9-bit DAC nor its offset.
//                                   0, the default, for the YM2612 and YM3438.
//   OPN_WRITTEN(y, address, data)   (optional) told of each data byte written (address 0x000-0x1ff),
//                                   before the chip takes it
// and gets OPN_NAME(Power)(y), OPN_NAME(ReadStatus)(y), OPN_NAME(WriteAddress)(y, address) (9 bits: bit 8
// is the second port's), OPN_NAME(WriteData)(y, data), OPN_NAME(Write)(y, offset, data) (the chip's four
// ports: 0 and 2 the first and second address, 1 and 3 data) and OPN_NAME(Clock)(y, out): one sample,
// left and right, which the chip makes every 144 of its input clock's cycles. Its timers run with the
// samples. OPN_NAME(ClockWide)(y, out) makes the same sample without the final clamp to 16 bits, for a
// chip that mixes more in before its DAC (the YM2610's ADPCM). OPN_NAME(Csm)(y) keys the third
// channel's four operators on for the next sample, as timer A's overflow does in the CSM mode (register
// 0x27's bits 6-7 at 2): for a machine that runs the chip's timers itself. OPN_NAME(Loaded)(y): after a
// save state is put back into y, to bring what it says into range.

#ifndef OPN_YM3438
#define OPN_YM3438 0
#endif
#ifndef OPN_CHANNELS
#define OPN_CHANNELS 0x3f
#endif
#ifndef OPN_DAC
#define OPN_DAC 1
#endif
#ifndef OPN_OPNB
#define OPN_OPNB 0
#endif
#ifndef OPN_WRITTEN
#define OPN_WRITTEN(y, address, data) ((void) 0)
#endif

#include <math.h>
#include <stdbool.h>
#include <string.h>

#define OPN_BIT(x, n) ((unsigned) ((x) >> (n)) & 1u)

#ifndef ARQULATORS_OPN_TABLES
#define ARQULATORS_OPN_TABLES
enum { OPN_ATTACK, OPN_DECAY, OPN_SUSTAIN, OPN_RELEASE };
enum { OPN_SILENCE = 0x1a00 };  // the level from which on an operator gives nothing
static const uint8_t opnLfoDividers[8] = {108, 77, 71, 67, 62, 44, 8, 5};

static const uint8_t opnVibratos[8][16] = {
	{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	{0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0},
	{0, 0, 0, 1, 1, 1, 2, 2, 2, 2, 1, 1, 1, 0, 0, 0},
	{0, 0, 1, 1, 2, 2, 3, 3, 3, 3, 2, 2, 1, 1, 0, 0},
	{0, 0, 1, 2, 2, 2, 3, 4, 4, 3, 2, 2, 2, 1, 0, 0},
	{0, 0, 2, 3, 4, 4, 5, 6, 6, 5, 4, 4, 3, 2, 0, 0},
	{0, 0, 4, 6, 8, 8, 10, 12, 12, 10, 8, 8, 6, 4, 0, 0},
	{0, 0, 8, 12, 16, 16, 20, 24, 24, 20, 16, 16, 12, 8, 0, 0},
};

static const uint8_t opnTremolos[4] = {7, 3, 1, 0};

static const uint8_t opnDetunes[3][8] = {
	{5, 6, 6, 7, 8, 8, 9, 10},
	{11, 12, 13, 14, 16, 17, 18, 20},
	{16, 17, 19, 20, 22, 24, 26, 28},
};

static const struct {
	uint32_t divider;
	uint32_t steps[4];
} opnEnvelopeRates[16] = {
	{11, {0x00000000, 0x00000000, 0x01010101, 0x01010101}},
	{10, {0x01010101, 0x01010101, 0x01110111, 0x01110111}},
	{9, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{8, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{7, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{6, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{5, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{4, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{3, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{2, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{1, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{0, {0x01010101, 0x01011101, 0x01110111, 0x01111111}},
	{0, {0x11111111, 0x11121112, 0x12121212, 0x12221222}},
	{0, {0x22222222, 0x22242224, 0x24242424, 0x24442444}},
	{0, {0x44444444, 0x44484448, 0x48484848, 0x48884888}},
	{0, {0x88888888, 0x88888888, 0x88888888, 0x88888888}},
};

static uint16_t opnSine[0x400];
static int16_t opnPow2[0x200];
#endif

#define OPN_Y struct Opn* y
#define OPN_C struct OpnChannel* channel
#define OPN_O struct OpnOperator* op

static void OPN_NAME(UpdateEnvelope)(OPN_O) {
	uint32_t rate = 0;
	if (op->envelope.state == OPN_ATTACK) {
		rate += op->envelope.attackRate << 1;
	}
	if (op->envelope.state == OPN_DECAY) {
		rate += op->envelope.decayRate << 1;
	}
	if (op->envelope.state == OPN_SUSTAIN) {
		rate += op->envelope.sustainRate << 1;
	}
	if (op->envelope.state == OPN_RELEASE) {
		rate += op->envelope.releaseRate << 1;
	}
	rate += (uint32_t) (op->keyScale >> (3 - op->envelope.rateScaling)) * (rate > 0);
	if (rate > 63) {
		rate = 63;
	}
	op->envelope.rate = (int32_t) rate;
	op->envelope.divider = (int32_t) opnEnvelopeRates[rate >> 2].divider;
	op->envelope.steps = opnEnvelopeRates[rate >> 2].steps[rate & 3];
}

static void OPN_NAME(UpdatePhase)(OPN_Y, OPN_C, OPN_O) {
	uint32_t tuning = op->detune & 3 ? opnDetunes[(op->detune & 3) - 1][op->keyScale & 7] >> (3 - (op->keyScale >> 3)) : 0;
	uint32_t lfo = y->lfo.clock >> 2 & 0x1f;
	int32_t pm = (op->pitch.value * opnVibratos[channel->vibrato][lfo & 15] >> 9) * (lfo > 15 ? -1 : 1);
	uint32_t delta = (uint32_t) ((op->pitch.value + pm) << 6 >> (7 - op->octave.value)) & 0xfffff;
	delta = (!(op->detune & 4) ? delta + tuning : delta - tuning) & 0x1ffff;
	op->phase.delta = (op->multiple ? delta * op->multiple : delta >> 1) & 0xfffff;
}

static void OPN_NAME(UpdateLevel)(OPN_Y, OPN_C, OPN_O) {
	uint32_t lfo = y->lfo.clock & 0x40 ? y->lfo.clock & 0x3f : ~y->lfo.clock & 0x3f;
	uint32_t depth = opnTremolos[op->tremoloEnable * channel->tremolo];
	bool invert = op->ssg.attack != op->ssg.invert && op->envelope.state != OPN_RELEASE;
	uint32_t value = (op->ssg.enable && invert ? 0x200u - op->envelope.value : op->envelope.value) & 0x3ff;
	op->outputLevel = (uint16_t) ((((uint32_t) op->totalLevel << 3) + value + (lfo << 1 >> depth)) << 3);
}

static void OPN_NAME(UpdatePitch)(OPN_Y, OPN_C, OPN_O) {
	// Only the third channel has a frequency per operator; the others use the fourth operator's.
	op->pitch.value = channel->mode ? op->pitch.reload : channel->operators[3].pitch.reload;
	op->octave.value = channel->mode ? op->octave.reload : channel->operators[3].octave.reload;
	uint32_t key = op->pitch.value;
	key = key < 0x300 ? 0x300 : key > 0x4ff ? 0x4ff : key;
	op->keyScale = (uint8_t) (((op->octave.value << 2) + ((key - 0x300) >> 7)) & 0x1f);
	OPN_NAME(UpdatePhase)(y, channel, op);
	OPN_NAME(UpdateEnvelope)(op);
}

// (These parts, which few samples need, are kept out of the way of what each one does.)
static __attribute__((noinline)) void OPN_NAME(UpdateKeyState)(OPN_Y, OPN_C, OPN_O, uint8_t key) {
	op->keyOn = key;
	if (op->keyOn) {
		op->phase.value = 0;
		op->ssg.invert = 0;
		op->envelope.state = OPN_ATTACK;
		OPN_NAME(UpdateEnvelope)(op);
		if (op->envelope.rate >= 62) {
			op->envelope.value = 0;
		}
	} else {
		op->envelope.state = OPN_RELEASE;
		OPN_NAME(UpdateEnvelope)(op);
		if (op->ssg.enable && op->ssg.attack != op->ssg.invert) {
			op->envelope.value = (0x200 - op->envelope.value) & 0x3ff;
		}
	}
	OPN_NAME(UpdateLevel)(y, channel, op);
}

static __attribute__((noinline)) void OPN_NAME(RunEnvelope)(OPN_Y, OPN_C, OPN_O) {
	if (op->envelope.state == OPN_ATTACK && op->envelope.value == 0) {
		op->envelope.state = OPN_DECAY;
		OPN_NAME(UpdateEnvelope)(op);
	}
	uint32_t sustain = op->envelope.sustainLevel < 15 ? (uint32_t) op->envelope.sustainLevel << 5 : 0x1f << 5;
	if (op->envelope.state == OPN_DECAY && op->envelope.value >= sustain) {
		op->envelope.state = OPN_SUSTAIN;
		OPN_NAME(UpdateEnvelope)(op);
	}
	uint32_t value = (uint32_t) y->envelope.clock >> op->envelope.divider;
	uint32_t step = op->envelope.steps >> ((~value & 7) << 2) & 0xf;
	if (op->envelope.state == OPN_ATTACK) {
		// It stops if the attack rate is raised to the top during the attack.
		if (op->envelope.rate < 62) {
			op->envelope.value = (uint16_t) ((op->envelope.value + (~(uint32_t) op->envelope.value * step >> 4)) & 0x3ff);
		}
	}
	if (op->envelope.state != OPN_ATTACK) {
		if (op->ssg.enable) {
			step = op->envelope.value < 0x200 ? step << 2 : 0;
		}
		uint32_t next = op->envelope.value + step;
		op->envelope.value = (uint16_t) (next < 0x3ff ? next : 0x3ff);
	}
	OPN_NAME(UpdateLevel)(y, channel, op);
}

static __attribute__((noinline)) void OPN_NAME(RunSsg)(OPN_Y, OPN_C, OPN_O) {
	if (!op->ssg.hold && !op->ssg.alternate) {
		op->phase.value = 0;
	}
	if (!(op->ssg.hold && op->ssg.invert)) {
		op->ssg.invert ^= op->ssg.alternate;
	}
	if (op->envelope.state == OPN_ATTACK) {
		// SSG skips the attack.
	} else if (op->envelope.state != OPN_RELEASE && !op->ssg.hold) {
		op->envelope.state = OPN_ATTACK;
		OPN_NAME(UpdateEnvelope)(op);
		if (op->envelope.rate >= 62) {
			op->envelope.value = 0;
		}
	} else if (op->envelope.state == OPN_RELEASE || (op->ssg.hold && op->ssg.attack == op->ssg.invert)) {
		op->envelope.value = 0x3ff;
	}
	OPN_NAME(UpdateLevel)(y, channel, op);
}

static inline uint8_t OPN_NAME(ReadStatus)(const struct Opn* y) {
	return (uint8_t) (y->timerA.line << 0 | y->timerB.line << 1);
}

static inline void OPN_NAME(WriteAddress)(OPN_Y, uint16_t data) {
	y->io.address = data & 0x1ff;
}

static inline void OPN_NAME(WriteData)(OPN_Y, uint8_t data) {
	uint32_t address = y->io.address;
	OPN_WRITTEN(y, address, data);
	switch (address) {
	case 0x022:
		y->lfo.rate = data & 7;
		y->lfo.enable = OPN_BIT(data, 3);
		if (!y->lfo.enable) {
			y->lfo.clock = 0;
			y->lfo.divider = 0;
		}
		break;
	case 0x024:
		y->timerA.period = (uint16_t) ((y->timerA.period & 3) | data << 2);
		break;
	case 0x025:
		y->timerA.period = (uint16_t) ((y->timerA.period & ~3) | (data & 3));
		break;
	case 0x026:
		y->timerB.period = data;
		if (!y->timerB.enable) {
			y->timerB.divider = 0;
		}
		break;
	case 0x027:
		y->timerA.enable = OPN_BIT(data, 0);
		y->timerB.enable = OPN_BIT(data, 1);
		y->timerA.irq = OPN_BIT(data, 2);
		y->timerB.irq = OPN_BIT(data, 3);
		if (OPN_BIT(data, 4)) {
			y->timerA.line = 0;
		}
		if (OPN_BIT(data, 5)) {
			y->timerB.line = 0;
		}
		y->channels[2].mode = data >> 6;
		for (int n = 0; n < 4; ++n) {
			OPN_NAME(UpdatePitch)(y, &y->channels[2], &y->channels[2].operators[n]);
		}
		break;
	case 0x28: {
		uint32_t index = data & 7;
		if (index == 3 || index == 7) {
			break;
		}
		if (index >= 4) {
			index--;
		}
		y->channels[index].operators[0].keyLine = OPN_BIT(data, 4);
		y->channels[index].operators[1].keyLine = OPN_BIT(data, 5);
		y->channels[index].operators[2].keyLine = OPN_BIT(data, 6);
		y->channels[index].operators[3].keyLine = OPN_BIT(data, 7);
		break;
	}
#if OPN_DAC
	case 0x2a:
		y->dac.sample = data;
		break;
	case 0x2b:
		y->dac.enable = OPN_BIT(data, 7);
		break;
#endif
	}

	if ((address & 3) == 3) {
		return;
	}
	uint32_t voice = (address >> 8) * 3 + (address & 3);
	uint32_t index = ((address >> 2 & 3) >> 1 | (address >> 2 & 3) << 1) & 3;  // 0,1,2,3 are 0,2,1,3
	OPN_C = &y->channels[voice];
	OPN_O = &channel->operators[index];

	switch (address & 0x0f0) {
	case 0x030:
		op->multiple = data & 15;
		op->detune = data >> 4 & 7;
		OPN_NAME(UpdatePhase)(y, channel, op);
		break;
	case 0x040:
		op->totalLevel = data & 0x7f;
		OPN_NAME(UpdateLevel)(y, channel, op);
		break;
	case 0x050:
		op->envelope.attackRate = data & 0x1f;
		op->envelope.rateScaling = data >> 6;
		OPN_NAME(UpdateEnvelope)(op);
		OPN_NAME(UpdatePhase)(y, channel, op);
		break;
	case 0x060:
		op->envelope.decayRate = data & 0x1f;
		op->tremoloEnable = OPN_BIT(data, 7);
		OPN_NAME(UpdateEnvelope)(op);
		OPN_NAME(UpdateLevel)(y, channel, op);
		break;
	case 0x070:
		op->envelope.sustainRate = data & 0x1f;
		OPN_NAME(UpdateEnvelope)(op);
		break;
	case 0x080:
		op->envelope.releaseRate = (uint8_t) ((data & 15) << 1 | 1);
		op->envelope.sustainLevel = data >> 4;
		OPN_NAME(UpdateEnvelope)(op);
		break;
	case 0x090:
		op->ssg.enable = OPN_BIT(data, 3);
		op->ssg.hold = op->ssg.enable ? OPN_BIT(data, 0) : 0;
		op->ssg.alternate = op->ssg.enable ? OPN_BIT(data, 1) : 0;
		op->ssg.attack = op->ssg.enable ? OPN_BIT(data, 2) : 0;
		OPN_NAME(UpdateLevel)(y, channel, op);
		break;
	}

	switch (address & 0x0fc) {
	case 0x0a0:
		channel->operators[3].pitch.reload = channel->operators[3].pitch.latch | data;
		channel->operators[3].octave.reload = channel->operators[3].octave.latch;
		for (int n = 0; n < 4; ++n) {
			OPN_NAME(UpdatePitch)(y, channel, &channel->operators[n]);
		}
		break;
	case 0x0a4:
		channel->operators[3].pitch.latch = (uint16_t) (data << 8 & 0x7ff);
		channel->operators[3].octave.latch = data >> 3 & 7;
		break;
	case 0x0a8:
		if (address == 0x0a9) {
			index = 0;
		}
		if (address == 0x0aa) {
			index = 1;
		}
		if (address == 0x0a8) {
			index = 2;
		}
		op = &y->channels[2].operators[index];
		op->pitch.reload = op->pitch.latch | data;
		op->octave.reload = op->octave.latch;
		OPN_NAME(UpdatePitch)(y, &y->channels[2], op);
		break;
	case 0x0ac:
		if (address == 0x0ad) {
			index = 0;
		}
		if (address == 0x0ae) {
			index = 1;
		}
		if (address == 0x0ac) {
			index = 2;
		}
		op = &y->channels[2].operators[index];
		op->pitch.latch = (uint16_t) (data << 8 & 0x7ff);
		op->octave.latch = data >> 3 & 7;
		break;
	case 0x0b0:
		channel->algorithm = data & 7;
		channel->feedback = data >> 3 & 7;
		break;
	case 0x0b4:
		channel->vibrato = data & 7;
		channel->tremolo = data >> 4 & 3;
		channel->rightEnable = OPN_BIT(data, 6);
		channel->leftEnable = OPN_BIT(data, 7);
		for (int n = 0; n < 4; ++n) {
			OPN_NAME(UpdateLevel)(y, channel, &channel->operators[n]);
			OPN_NAME(UpdatePhase)(y, channel, &channel->operators[n]);
		}
		break;
	}
}

// The chip's ports (its A0 and A1 pins): an address for the first three channels' registers or the
// second three's, and data for the address last written.
static inline void OPN_NAME(Write)(OPN_Y, int offset, uint8_t data) {
	if (offset & 1) {
		OPN_NAME(WriteData)(y, data);
	} else {
		OPN_NAME(WriteAddress)(y, (uint16_t) ((offset & 2) << 7 | data));
	}
}

static inline int32_t OPN_NAME(Wave)(const struct OpnOperator* op, uint32_t modulation) {
	int32_t x = (int32_t) ((modulation >> 1) + (op->phase.value >> 10));
	int32_t y = opnSine[x & 0x3ff] + op->outputLevel;
	return y < OPN_SILENCE ? opnPow2[y & 0x1ff] * 4 >> (y >> 9) : 0;  // a floor of -78 dB
}

static inline int32_t OPN_NAME(ClampBits)(int32_t x, int32_t limit) {
	return x > limit - 1 ? limit - 1 : x < -limit ? -limit : x;
}

static inline void OPN_NAME(Csm)(OPN_Y) {
	y->csm = 1;
}

static inline void OPN_NAME(ClockWide)(OPN_Y, int32_t out[2]) {
	int32_t left = 0, right = 0;

	y->timerA.counter = (y->timerA.counter + 1) & 0x3ff;
	if (!y->timerA.counter) {
		y->timerA.line |= y->timerA.irq & y->timerA.enableLatch;
	}
	if (y->timerA.enableLatch < y->timerA.enable || !y->timerA.counter) {
		y->timerA.counter = y->timerA.period;
	}
	y->timerA.enableLatch = y->timerA.enable;

	y->timerB.divider = (y->timerB.divider + 1) & 15;
	if (!y->timerB.divider && !++y->timerB.counter) {
		y->timerB.line |= y->timerB.irq & y->timerB.enableLatch;
	}
	if (y->timerB.enableLatch < y->timerB.enable || (!y->timerB.counter && !y->timerB.divider)) {
		y->timerB.counter = y->timerB.period;  // the divider isn't reset
	}
	y->timerB.enableLatch = y->timerB.enable;

	if (++y->envelope.divider == 3) {
		y->envelope.divider = 0;
		// A 12-bit counter that skips zero.
		y->envelope.clock = (y->envelope.clock + 1) & 0xfff;
		if (!y->envelope.clock) {
			y->envelope.clock = 1;
		}
	}

	if (y->lfo.enable && ++y->lfo.divider >= opnLfoDividers[y->lfo.rate]) {
		y->lfo.divider = 0;
		y->lfo.clock++;
		for (int c = 0; c < 6; ++c) {
			for (int n = 0; n < 4; ++n) {
				OPN_NAME(UpdatePhase)(y, &y->channels[c], &y->channels[c].operators[n]);
				OPN_NAME(UpdateLevel)(y, &y->channels[c], &y->channels[c].operators[n]);
			}
		}
	}

	for (int c = 0; c < 6; ++c) {
		if (!((OPN_CHANNELS) >> c & 1)) {
			continue;
		}
		OPN_C = &y->channels[c];
		struct OpnOperator* op = channel->operators;
		uint8_t const csm = y->csm && c == 2;
		const int32_t modMask = -(1 << 1), sumMask = -(1 << 5), outMask = -(1 << 5);
#define old(n) (op[n].prior & modMask)
#define mod(n) (op[n].output & modMask)
#if OPN_OPNB
#define out(n) (op[n].output >> 1)
		(void) sumMask, (void) outMask;
#else
#define out(n) (op[n].output & sumMask)
#endif

		op[0].priorBuffer = op[0].prior;
		for (int n = 0; n < 4; ++n) {
			op[n].prior = op[n].output;
		}
		for (int n = 0; n < 4; ++n) {
			// The key register's line, or for one sample the CSM mode's.
			uint8_t const key = op[n].keyLine | csm;
			if (__builtin_expect(op[n].keyOn != key, 0)) {
				OPN_NAME(UpdateKeyState)(y, channel, &op[n], key);
			}
			op[n].phase.value = (op[n].phase.value + op[n].phase.delta) & 0xfffff;
			if (__builtin_expect(op[n].ssg.enable && op[n].envelope.value >= 0x200, 0)) {
				OPN_NAME(RunSsg)(y, channel, &op[n]);
			}
			if (!y->envelope.divider && !(y->envelope.clock & ((1 << op[n].envelope.divider) - 1))) {
				OPN_NAME(RunEnvelope)(y, channel, &op[n]);
			}
		}

		int32_t accumulator = 0;
		if (op[0].outputLevel >= OPN_SILENCE && op[1].outputLevel >= OPN_SILENCE && op[2].outputLevel >= OPN_SILENCE && op[3].outputLevel >= OPN_SILENCE) {
			op[0].output = op[1].output = op[2].output = op[3].output = 0;  // whatever modulates them
			goto made;
		}
		int32_t feedback = modMask & ((op[0].prior + op[0].priorBuffer) >> (9 - channel->feedback));
		op[0].output = (int16_t) OPN_NAME(Wave)(&op[0], (uint32_t) (feedback * (channel->feedback > 0)));

		// The operators run in the order 0-2-1-3, so one's new output isn't there for the next.
		switch (channel->algorithm) {
		case 0:
			op[1].output = (int16_t) OPN_NAME(Wave)(&op[1], (uint32_t) mod(0));
			op[2].output = (int16_t) OPN_NAME(Wave)(&op[2], (uint32_t) old(1));
			op[3].output = (int16_t) OPN_NAME(Wave)(&op[3], (uint32_t) mod(2));
			accumulator += out(3);
			break;
		case 1:
			op[1].output = (int16_t) OPN_NAME(Wave)(&op[1], 0);
			op[2].output = (int16_t) OPN_NAME(Wave)(&op[2], (uint32_t) (old(0) + old(1)));
			op[3].output = (int16_t) OPN_NAME(Wave)(&op[3], (uint32_t) mod(2));
			accumulator += out(3);
			break;
		case 2:
			op[1].output = (int16_t) OPN_NAME(Wave)(&op[1], 0);
			op[2].output = (int16_t) OPN_NAME(Wave)(&op[2], (uint32_t) old(1));
			op[3].output = (int16_t) OPN_NAME(Wave)(&op[3], (uint32_t) (mod(0) + mod(2)));
			accumulator += out(3);
			break;
		case 3:
			op[1].output = (int16_t) OPN_NAME(Wave)(&op[1], (uint32_t) mod(0));
			op[2].output = (int16_t) OPN_NAME(Wave)(&op[2], 0);
			op[3].output = (int16_t) OPN_NAME(Wave)(&op[3], (uint32_t) (old(1) + mod(2)));
			accumulator += out(3);
			break;
		case 4:
			op[1].output = (int16_t) OPN_NAME(Wave)(&op[1], (uint32_t) mod(0));
			op[2].output = (int16_t) OPN_NAME(Wave)(&op[2], 0);
			op[3].output = (int16_t) OPN_NAME(Wave)(&op[3], (uint32_t) mod(2));
			accumulator += out(1) + out(3);
			break;
		case 5:
			op[1].output = (int16_t) OPN_NAME(Wave)(&op[1], (uint32_t) mod(0));
			op[2].output = (int16_t) OPN_NAME(Wave)(&op[2], (uint32_t) old(0));
			op[3].output = (int16_t) OPN_NAME(Wave)(&op[3], (uint32_t) mod(0));
			accumulator += out(1) + out(2) + out(3);
			break;
		case 6:
			op[1].output = (int16_t) OPN_NAME(Wave)(&op[1], (uint32_t) mod(0));
			op[2].output = (int16_t) OPN_NAME(Wave)(&op[2], 0);
			op[3].output = (int16_t) OPN_NAME(Wave)(&op[3], 0);
			accumulator += out(1) + out(2) + out(3);
			break;
		case 7:
			op[1].output = (int16_t) OPN_NAME(Wave)(&op[1], 0);
			op[2].output = (int16_t) OPN_NAME(Wave)(&op[2], 0);
			op[3].output = (int16_t) OPN_NAME(Wave)(&op[3], 0);
			accumulator += out(0) + out(1) + out(2) + out(3);
			break;
		}
	made:;
#undef old
#undef mod
#undef out

#if OPN_OPNB
		int32_t voiceData = accumulator;
#else
		int32_t voiceData = OPN_NAME(ClampBits)(accumulator, 1 << 13) & outMask;
#endif
#if OPN_DAC
		if (y->dac.enable && c == 5) {
			voiceData = ((int32_t) y->dac.sample - 0x80) * 64;
		}
#endif
#if OPN_YM3438 || OPN_OPNB
		// The YM3438's DAC has no offset around zero; the YM2610's is outside it.
		int32_t voiceLeft = channel->leftEnable * voiceData;
		int32_t voiceRight = channel->rightEnable * voiceData;
#else
		// The YM2612's DAC: its output with its voltage offset (crossover distortion).
		int32_t voiceLeft, voiceRight;
		if (voiceData < 0) {
			voiceLeft = channel->leftEnable * (voiceData + (1 << 5)) - (4 << 5);
			voiceRight = channel->rightEnable * (voiceData + (1 << 5)) - (4 << 5);
		} else {
			voiceLeft = channel->leftEnable * (voiceData + (0 << 5)) + (4 << 5);
			voiceRight = channel->rightEnable * (voiceData + (0 << 5)) + (4 << 5);
		}
#endif
		if (y->gain[c] != 100) {
			voiceLeft = voiceLeft * y->gain[c] / 100;
			voiceRight = voiceRight * y->gain[c] / 100;
		}
		left += voiceLeft;
		right += voiceRight;
	}

	y->csm = 0;
	out[0] = left;
	out[1] = right;
}

static inline void OPN_NAME(Clock)(OPN_Y, int16_t out[2]) {
	int32_t wide[2];
	OPN_NAME(ClockWide)(y, wide);
	out[0] = (int16_t) OPN_NAME(ClampBits)(wide[0], 1 << 15);
	out[1] = (int16_t) OPN_NAME(ClampBits)(wide[1], 1 << 15);
}

// After a save state is put back: what picks from a table, sets a shift or counts up to a value it
// waits for, to the range the chip's registers give it, so that a state from elsewhere can't read past
// a table or stop the envelopes. (No-ops for any state the chip saved itself.)
static inline void OPN_NAME(Loaded)(OPN_Y) {
	y->io.address &= 0x1ff;
	y->lfo.rate &= 7;
	y->envelope.divider %= 3;
	for (int c = 0; c < 6; ++c) {
		OPN_C = &y->channels[c];
		channel->algorithm &= 7;
		channel->feedback &= 7;
		channel->vibrato &= 7;
		channel->tremolo &= 3;
		for (int n = 0; n < 4; ++n) {
			OPN_O = &channel->operators[n];
			op->tremoloEnable &= 1;
			op->keyScale &= 0x1f;
			op->octave.value &= 7;
			op->octave.reload &= 7;
			op->octave.latch &= 7;
			op->envelope.state &= 3;
			op->envelope.rateScaling &= 3;
			// (the shift each step of the envelope waits for: 0 to 11, from opnEnvelopeRates)
			if ((uint32_t) op->envelope.divider > 11) {
				op->envelope.divider = 11;
			}
		}
	}
}

static inline void OPN_NAME(Power)(OPN_Y) {
	memset(y->gain, 100, sizeof(y->gain));
	y->csm = 0;
	memset(&y->io, 0, sizeof(y->io));
	memset(&y->lfo, 0, sizeof(y->lfo));
	memset(&y->envelope, 0, sizeof(y->envelope));
	memset(&y->timerA, 0, sizeof(y->timerA));
	memset(&y->timerB, 0, sizeof(y->timerB));
	y->dac.enable = 0;
	y->dac.sample = 0x80;
	for (int c = 0; c < 6; ++c) {
		OPN_C = &y->channels[c];
		channel->leftEnable = 1;
		channel->rightEnable = 1;
		channel->algorithm = 0;
		channel->feedback = 0;
		channel->vibrato = 0;
		channel->tremolo = 0;
		channel->mode = 0;
		// One operator at a time, as ares does: on a restart the first three take the fourth's old pitch.
		for (int n = 0; n < 4; ++n) {
			OPN_O = &channel->operators[n];
			memset(op, 0, sizeof(*op));
			op->outputLevel = 0x1fff;
			op->envelope.state = OPN_RELEASE;
			op->envelope.divider = 11;
			op->envelope.value = 0x3ff;
			op->envelope.releaseRate = 1;
			OPN_NAME(UpdatePitch)(y, channel, op);
			OPN_NAME(UpdateLevel)(y, channel, op);
		}
	}

	// ares's own sums, long double where it uses one.
	static const long double pi = 3.14159265358979323846;
	const uint32_t positive = 0, negative = 1;
	for (int32_t x = 0; x <= 0xff; x++) {
		int32_t v = (int32_t) (-256 * logl(sinl((2 * x + 1) * pi / 1024)) / log(2) + 0.5);
		opnSine[0x000 + x] = (uint16_t) (positive + (uint32_t) (v << 1));
		opnSine[0x1ff - x] = (uint16_t) (positive + (uint32_t) (v << 1));
		opnSine[0x200 + x] = (uint16_t) (negative + (uint32_t) (v << 1));
		opnSine[0x3ff - x] = (uint16_t) (negative + (uint32_t) (v << 1));
	}
	for (int32_t v = 0; v <= 0xff; v++) {
		int32_t z = (int32_t) (1024 * pow(2, (0xff - v) / 256.0) + 0.5);
		opnPow2[positive + (uint32_t) (v << 1)] = (int16_t) +z;
		opnPow2[negative + (uint32_t) (v << 1)] = (int16_t) ~z;  // not -z
	}
}

#undef OPN_Y
#undef OPN_C
#undef OPN_O
#undef OPN_BIT
