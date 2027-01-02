/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_M6520_H
#define ARQULATORS_M6520_H

// The 6520 PIA (and Motorola's 6821, which is the same to a program), after MOS Technology's data sheet: two halves, each with a port of
// eight lines, two control lines and an interrupt. The machine gives each half's pins as it reads them, and looks at out, ways and c2.
// struct M6520Half is a save state's: nothing in it points outside, and any bytes loaded into it are safe to run.

#include <stdbool.h>
#include <stdint.h>

enum { M6520_A, M6520_B };
// The control register: C1's interrupt and its edge (1 rising), the port or its directions, C2's three bits, and the two flags
enum { M6520_C1_ASKS = 1, M6520_C1_RISES = 2, M6520_PORT = 4, M6520_C2_ASKS = 8, M6520_C2_RISES = 0x10, M6520_C2_OUT = 0x20, M6520_FLAG2 = 0x40, M6520_FLAG1 = 0x80 };

struct M6520Half {
	uint8_t out, ways, control;
	uint8_t in1, in2;          // the control lines as they last were from outside
	uint8_t c2;                // C2 as an output: its level. 1 while it's an input
};

static inline void m6520Reset(struct M6520Half* h) {
	h->out = h->ways = h->control = 0;
	h->c2 = 1;
}

static inline bool m6520Irq(const struct M6520Half* h) {
	return (h->control & (M6520_FLAG1 | M6520_C1_ASKS)) == (M6520_FLAG1 | M6520_C1_ASKS) ||
		(h->control & (M6520_FLAG2 | M6520_C2_OUT | M6520_C2_ASKS)) == (M6520_FLAG2 | M6520_C2_ASKS);
}

static inline void m6520In1(struct M6520Half* h, bool level) {
	if (level != (h->in1 != 0) && level == ((h->control & M6520_C1_RISES) != 0)) {
		h->control |= M6520_FLAG1;
		if ((h->control & (M6520_C2_OUT | M6520_C2_RISES | M6520_C2_ASKS)) == M6520_C2_OUT) {
			h->c2 = 1;  // (the handshake's answer)
		}
	}
	h->in1 = level;
}

static inline void m6520In2(struct M6520Half* h, bool level) {
	if (level != (h->in2 != 0) && level == ((h->control & M6520_C2_RISES) != 0) && !(h->control & M6520_C2_OUT)) {
		h->control |= M6520_FLAG2;
	}
	h->in2 = level;
}

// C2 goes low for the handshake with a read of A or a write of B (its pulse, which lasts a cycle, isn't shown)
static inline void m6520Shakes(struct M6520Half* h) {
	if ((h->control & (M6520_C2_OUT | M6520_C2_RISES | M6520_C2_ASKS)) == M6520_C2_OUT) {
		h->c2 = 0;
	}
}

// Register 0 or 1 of a half. pins are its lines as the rest of the machine leaves them: A reads the lines themselves, B what it drives
static inline uint8_t m6520Read(struct M6520Half* h, unsigned half, unsigned reg, uint8_t pins) {
	if (reg) {
		return h->control;
	}
	if (!(h->control & M6520_PORT)) {
		return h->ways;
	}
	h->control &= (uint8_t) ~(M6520_FLAG1 | M6520_FLAG2);
	if (half == M6520_A) {
		m6520Shakes(h);
	}
	return (uint8_t) ((h->out & h->ways) | (pins & ~h->ways));
}

static inline void m6520Write(struct M6520Half* h, unsigned half, unsigned reg, uint8_t v) {
	if (reg) {
		h->control = (uint8_t) ((h->control & (M6520_FLAG1 | M6520_FLAG2)) | (v & 0x3F));
		if (v & M6520_C2_OUT) {
			h->control &= (uint8_t) ~M6520_FLAG2;
			h->c2 = v & M6520_C2_RISES ? (v & M6520_C2_ASKS) != 0 : 1;
		} else {
			h->c2 = 1;
		}
	} else if (h->control & M6520_PORT) {
		h->out = v;
		if (half == M6520_B) {
			m6520Shakes(h);
		}
	} else {
		h->ways = v;
	}
}

// What a half's lines are at, an input 1
static inline uint8_t m6520Out(const struct M6520Half* h) { return (uint8_t) (h->out | ~h->ways); }

#endif
