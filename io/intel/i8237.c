/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "i8237.h"

// From Intel's 8237A data sheet

enum { COMMAND_OFF = 0x04, COMMAND_ROTATE = 0x10, MODE_AUTO = 0x10, MODE_DOWN = 0x20 };

static void clear(struct I8237* dma) {
	dma->command = dma->requests = dma->ended = dma->second = 0;
	dma->mask = 0x0f;
	dma->lowest = 3;
}

void i8237Power(struct I8237* dma) {
	*dma = (struct I8237) { .lines = 0 };
	clear(dma);
}

int i8237Next(const struct I8237* dma) {
	// (The software's requests can't be masked)
	unsigned const asked = (dma->lines & ~dma->mask) | dma->requests;
	if (dma->command & COMMAND_OFF || !asked) {
		return -1;
	}
	for (unsigned n = 1; n <= 4; n++) {
		unsigned const channel = (dma->lowest + n) & 3;
		if (asked >> channel & 1) {
			return (int) channel;
		}
	}
	return -1;
}

struct I8237Transfer i8237Transfer(struct I8237* dma, unsigned channel) {
	struct I8237Channel* const c = &dma->channels[channel];
	uint8_t const mode = dma->modes[channel], bit = (uint8_t) (1u << channel);
	unsigned const kind = mode >> 2 & 3;
	struct I8237Transfer const transfer = { c->address, kind == 3 ? I8237_VERIFY : (uint8_t) kind, !c->count };
	c->address = (uint16_t) (mode & MODE_DOWN ? c->address - 1 : c->address + 1);
	c->count--;
	if (dma->command & COMMAND_ROTATE) {
		dma->lowest = (uint8_t) channel;
	}
	if (transfer.last) {
		dma->ended |= bit;
		dma->requests &= (uint8_t) ~bit;
		if (mode & MODE_AUTO) {
			c->address = c->baseAddress;
			c->count = c->baseCount;
		} else {
			dma->mask |= bit;
		}
	}
	return transfer;
}

uint8_t i8237Read(struct I8237* dma, unsigned address) {
	if (address < 8) {
		struct I8237Channel const* const c = &dma->channels[address >> 1];
		uint16_t const value = address & 1 ? c->count : c->address;
		dma->second ^= 1;
		return (uint8_t) (dma->second ? value : value >> 8);
	}
	if (address == 8) {
		uint8_t const status = (uint8_t) ((dma->lines | dma->requests) << 4 | dma->ended);
		dma->ended = 0;
		return status;
	}
	return address == 13 ? 0 : 0xff;   // (13: the temporary register, for memory to memory)
}

void i8237Write(struct I8237* dma, unsigned address, uint8_t data) {
	uint8_t const bit = (uint8_t) (1u << (data & 3));
	switch (address) {
	case 8:
		dma->command = data;
		if (!(data & COMMAND_ROTATE)) {
			dma->lowest = 3;
		}
		break;
	case 9: dma->requests = (uint8_t) (data & 4 ? dma->requests | bit : dma->requests & ~bit); break;
	case 10: dma->mask = (uint8_t) (data & 4 ? dma->mask | bit : dma->mask & ~bit); break;
	case 11: dma->modes[data & 3] = data & 0xfc; break;
	case 12: dma->second = 0; break;
	case 13: clear(dma); break;
	case 14: dma->mask = 0; break;
	case 15: dma->mask = data & 0x0f; break;
	default: {
		struct I8237Channel* const c = &dma->channels[address >> 1 & 3];
		uint16_t* const now = address & 1 ? &c->count : &c->address;
		uint16_t* const base = address & 1 ? &c->baseCount : &c->baseAddress;
		*base = (uint16_t) (dma->second ? (*base & 0xff) | data << 8 : (*base & 0xff00) | data);
		*now = (uint16_t) (dma->second ? (*now & 0xff) | data << 8 : (*now & 0xff00) | data);
		dma->second ^= 1;
		break;
	}
	}
}

void i8237Loaded(struct I8237* dma) {
	for (unsigned n = 0; n < 4; n++) {
		dma->modes[n] &= 0xfc;
	}
	dma->lines &= 0x0f;
	dma->requests &= 0x0f;
	dma->mask &= 0x0f;
	dma->ended &= 0x0f;
	dma->second = dma->second != 0;
	dma->lowest &= 3;
	dma->reserved = 0;
}
