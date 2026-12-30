/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The 6845's interlaced frames, with the registers the BBC Micro's firmware gives it: two of them have 625 lines
#include "mc6845.h"

#include <stdio.h>

static const struct {
	const char* what;
	uint8_t regs[14];
	unsigned lines;    // in two frames
} modes[] = {
	{ "mode 0", { 127, 80, 98, 0x28, 38, 0, 32, 34, 1, 7, 0x67, 8, 6, 0 }, 625 },
	{ "mode 3", { 127, 80, 98, 0x28, 30, 2, 25, 27, 1, 9, 0x67, 9, 8, 0 }, 625 },
	{ "mode 4", { 63, 40, 49, 0x24, 38, 0, 32, 34, 1, 7, 0x67, 8, 11, 0 }, 625 },
	{ "mode 7, every other line", { 63, 40, 51, 0x24, 30, 2, 25, 27, 0x93, 18, 0x72, 19, 0x28, 0 }, 625 },
	{ "mode 7 with more lines added", { 63, 40, 51, 0x24, 30, 6, 25, 27, 0x93, 18, 0x72, 19, 0x28, 0 }, 633 },
	{ "mode 7, not interlaced", { 63, 40, 51, 0x24, 30, 2, 25, 27, 0x90, 9, 0x72, 19, 0x28, 0 }, 624 },
};

static unsigned toVsync(struct Mc6845* c) {
	unsigned n = 0;
	for (; n < 200000 && c->vsync; n++) {
		mc6845Step(c);
	}
	for (; n < 200000 && !c->vsync; n++) {
		mc6845Step(c);
	}
	return n;
}

int main(void) {
	int failures = 0;
	for (unsigned type = 0; type < MC6845_TYPES; type++) {
		for (unsigned i = 0; i < sizeof(modes) / sizeof(*modes); i++) {
			struct Mc6845 c;
			mc6845Power(&c, type);
			for (unsigned r = 0; r < 14; r++) {
				mc6845Address(&c, (uint8_t) r);
				mc6845Write(&c, modes[i].regs[r]);
			}
			toVsync(&c);
			toVsync(&c);
			unsigned const first = toVsync(&c), lines = (first + toVsync(&c)) / (modes[i].regs[0] + 1u);
			if (lines != modes[i].lines) {
				failures++;
				printf("make %u, %s: %u lines in two frames, not %u\n", type, modes[i].what, lines, modes[i].lines);
			}
		}
	}
	printf("%d failed\n", failures);
	return failures != 0;
}
