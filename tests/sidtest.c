/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Runs two SIDs with the same random writes: one runs its voices one after the other where it can, the other (sidwhole.c) does all of them
// a cycle at a time. What comes out and all of the state have to stay the same.
//   sidtest [rounds] [seed]
#include "sid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void wholePower(struct Sid* s, enum SidModel model);
void wholeReset(struct Sid* s);
uint8_t wholeRead(struct Sid* s, unsigned reg);
void wholeWrite(struct Sid* s, unsigned reg, uint8_t data);
size_t wholeRun(struct Sid* s, uint32_t cycles, int16_t* out, size_t most);

static uint64_t seed = 1;
static unsigned any(unsigned below) {
	seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
	return (unsigned) (seed >> 20) % below;
}

static bool same(const struct Sid* a, const struct Sid* b) {
	bool alike = a->low == b->low && a->band == b->band && a->high == b->high && a->sum == b->sum && a->cycles == b->cycles &&
		a->taps == b->taps && a->next == b->next && a->steady == b->steady && a->bus == b->bus && a->busAge == b->busAge &&
		!memcmp(a->past, b->past, sizeof(a->past)) && !memcmp(a->reg, b->reg, sizeof(a->reg));
	for (int i = 0; i < 3; i++) {
		const struct SidVoice *v = a->voice + i, *w = b->voice + i;
		alike = alike && v->phase == w->phase && v->noise == w->noise && v->rate == w->rate && v->slow == w->slow && v->slowness == w->slowness &&
			v->level == w->level && v->stage == w->stage && v->idle == w->idle && v->times == w->times && v->up == w->up && v->busy == w->busy &&
			v->gated == w->gated && v->step == w->step && v->move == w->move && v->fall == w->fall && v->rose == w->rose && v->shift == w->shift &&
			v->wave == w->wave && v->late == w->late && v->high == w->high && v->still == w->still && v->control == w->control;
	}
	return alike;
}

int main(int count, char** args) {
	unsigned const rounds = count > 1 ? (unsigned) atoi(args[1]) : 400;
	seed = count > 2 ? (uint64_t) atoll(args[2]) | 1 : 1;
	enum { STEPS = 600, MOST = 20000 };
	static int16_t one[MOST], two[MOST];
	uint64_t cycles = 0;
	for (unsigned round = 0; round < rounds; round++) {
		struct Sid a, b;
		enum SidModel const model = (enum SidModel) (round & 1);
		sidPower(&a, model), wholePower(&b, model);
		// (Rounds differ in what they use: some leave sync and ring modulation out, some have voices that stand still, one waveform or many)
		unsigned const ties = any(3), still = any(3), plain = any(2), longest = any(2) ? 40000 : 700;
		for (unsigned step = 0; step < STEPS; step++) {
			unsigned const reg = any(0x19), voice = reg % 7;
			uint8_t v = (uint8_t) any(256);
			if (reg < 0x15 && voice == 4) {
				v &= (uint8_t) (ties ? ~6u : 0xFFu);
				v &= (uint8_t) (any(8) ? ~8u : 0xFFu);
				v = plain ? (uint8_t) ((v & 15) | (any(5) ? 16u << any(4) : 0)) : v;
			} else if (reg < 0x15 && voice < 2 && still) {
				v = any(still + 1) ? 0 : v;
			} else if (reg < 0x15 && voice > 4 && any(2)) {
				v &= 0x33;  // (quick envelopes)
			}
			if (any(200) == 0) {
				sidReset(&a), wholeReset(&b);
			}
			if (any(50) == 0) {
				a.muted = b.muted = (uint8_t) any(8);
			}
			sidWrite(&a, reg, v), wholeWrite(&b, reg, v);
			uint32_t const n = any(4) ? any(300) : any(longest);
			size_t const made = sidRun(&a, n, one, MOST), other = wholeRun(&b, n, two, MOST);
			cycles += n;
			if (made != other || memcmp(one, two, made * sizeof(*one)) || !same(&a, &b) || sidRead(&a, 0x1B) != wholeRead(&b, 0x1B) ||
				sidRead(&a, 0x1C) != wholeRead(&b, 0x1C)) {
				printf("round %u step %u: not the same after %02X to %02X and %u cycles\n", round, step, v, reg, n);
				return 1;
			}
		}
	}
	printf("%u rounds, %llu cycles: all the same\n", rounds, (unsigned long long) cycles);
	return 0;
}
