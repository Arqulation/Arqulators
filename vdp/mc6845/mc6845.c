/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mc6845.h"

#include <string.h>

// The bits each register keeps
static const uint8_t kept[18] = {
	0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x1F, 0x7F, 0x7F, 0xFF, 0x1F, 0x7F, 0x1F, 0x3F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF,
};

void mc6845Power(struct Mc6845* c, unsigned type) {
	memset(c, 0, sizeof(*c));
	c->type = (uint8_t) (type < MC6845_TYPES ? type : 0);
}

void mc6845Write(struct Mc6845* c, uint8_t value) {
	// R16 and R17, the light pen's, are only read
	if (c->type == MC6845_UM6845R) {
		if (c->address == 5 && !c->regs[5] && value & 31 && c->column == c->regs[0]) {
			// Lines asked for in a line's last character: "rupture for dummies"
			c->matched |= MC6845_FRESH | MC6845_PARITY;
		} else if (c->address == 8 && (value & 3) == 3 && c->regs[9] & 1) {
			c->frames &= (uint8_t) ~1u;
		}
	}
	if (c->address < 16) {
		c->regs[c->address] = value & kept[c->address];
	}
	if (c->type == MC6845_MC6845 && (c->address == 4 || c->address == 9) && !(c->matched & MC6845_CLOSED) && !c->hsync && !c->adjusting &&
		c->row == c->regs[4] && mc6845Last(c)) {
		c->matched |= MC6845_DECIDED;
	}
}

uint8_t mc6845Read(const struct Mc6845* c) {
	unsigned const r = c->address;
	switch (c->type) {
	case MC6845_HD6845S:
		return r >= 12 && r < 18 ? c->regs[r] : 0;
	case MC6845_UM6845R:
		return r >= 14 && r < 18 ? c->regs[r] : r == 31 ? 0xFF : 0;
	case MC6845_MC6845:
		return r >= 14 && r < 18 ? c->regs[r] : 0;
	default: {
		// Amstrad's decode three bits of the address
		static const uint8_t which[8] = { 16, 17, 10, 11, 12, 13, 14, 15 };
		return c->regs[which[r & 7]];
	}
	}
}

uint8_t mc6845Status(const struct Mc6845* c) {
	// The UM6845R's bit 5: outside the displayed rows. Amstrad's read a register here too.
	return c->type == MC6845_UM6845R ? (c->down ? 0 : 0x20) : c->type >= MC6845_AMS40489 ? mc6845Read(c) : 0xFF;
}

void mc6845Loaded(struct Mc6845* c) {
	c->type = c->type < MC6845_TYPES ? c->type : 0;
	c->address &= 31;
	for (unsigned i = 0; i < 18; i++) {
		c->regs[i] &= kept[i];
	}
	c->line &= 31;
	c->row &= 127;
	c->adjust &= 31;
	c->hsyncCount &= 15;
	c->vsyncCount &= 15;
	c->start &= 0x3FFF;
	c->next &= 0x3FFF;
	if (c->type == MC6845_HD6845S && c->column > 1 && !(c->matched & MC6845_COUNTS)) {
		// From before Hitachi's decided early in a line how it ends: what it would have by now
		c->matched |= MC6845_COUNTS | (c->column > 2 ? MC6845_MAY_SYNC : 0);
		if (!c->adjusting && c->row == c->regs[4] && mc6845Last(c)) {
			if (c->column == 2) {
				c->matched |= MC6845_UNSETTLED;
			} else if ((c->regs[5] + mc6845Field(c)) & 31) {
				c->adjusting = 1;
			} else {
				c->matched |= MC6845_LAST;
			}
		}
	}
}
