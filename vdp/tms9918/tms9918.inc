/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */

// The TMS9918's steps and ports (tms9918.h has its state). Included by each machine after it defines:
//   TMS9918_NAME(x)        a prefix for the functions made here (e.g. sgVdp##x)
//   TMS9918_BUS            the machine's type, passed through to the hooks
//   TMS9918_STATE(m)       the machine's struct Tms9918
//   TMS9918_DOT            the type of a dot of the machine's picture, which gets a colour (0 to 15)
//   TMS9918_PICTURE(m)     the picture drawn on, an array of TMS9918_DOT
//   TMS9918_ROW(m, y)      where line y (0 the first of the 192 displayed) is drawn: an offset into the
//                          picture, TMS9918_DOTS dots long (a spare row for a line not shown). Asked as
//                          each line begins.
//   TMS9918_IRQ(m, level)  the interrupt output now (1 asserted), told each time it may have changed
//   TMS9918_FRAME(m)       the last displayed line ended (the frame's interrupt has just been raised)
//   TMS9918_SYNC(m)        (optional) brings the VDP up to the CPU before a port is read or written
// and gets:
//   TMS9918_NAME(Step)(m)    runs the VDP's next stage (a dot, the rest of a line or a line's start or
//                            end) and gives the clocks it took (two a dot, 684 a line; 0 for a start or
//                            end): the machine runs it until it is ahead of the CPU.
//   TMS9918_NAME(Quiet)(m)   the clocks until the next thing anything but the picture could see, the
//                            frame's interrupt: a machine may leave the VDP behind until then, unless
//                            its ports are used.
//   TMS9918_NAME(Status)(m), TMS9918_NAME(DataRead)(m), TMS9918_NAME(DataWrite)(m, data),
//   TMS9918_NAME(Control)(m, data): its two ports, read and written.
//   TMS9918_NAME(Power)(m), which keeps the video RAM and the frame's lines.
//   TMS9918_NAME(Loaded)(m): after a save state is put back into the machine's struct Tms9918, to bring
//                            what it says into range (it asks TMS9918_ROW again).

#ifndef TMS9918_SYNC
#define TMS9918_SYNC(m) ((void) 0)
#endif

#include <string.h>

#define TMS9918_BIT(x, n) ((unsigned) ((x) >> (n)) & 1u)

static inline uint8_t TMS9918_NAME(VramRead)(struct Tms9918* v, uint32_t address) {
	return v->vram[address & 0x3fff];
}

static inline void TMS9918_NAME(Poll)(TMS9918_BUS* m) {
	struct Tms9918* v = &TMS9918_STATE(m);
	TMS9918_IRQ(m, v->irqFrame.pending && v->irqFrame.enable);
}

// The background.

static inline void TMS9918_NAME(BackgroundRun)(struct Tms9918* v, uint32_t hoffset, uint32_t voffset) {
	v->background.color = 0;
	uint32_t nameAddress, patternAddress, pattern;
	switch (v->io.videoMode) {
	case 0: {  // graphics 1
		nameAddress = (hoffset >> 3) | (voffset >> 3) << 5 | (uint32_t) v->background.io.nameTableAddress << 10;
		pattern = TMS9918_NAME(VramRead)(v, nameAddress);
		patternAddress = (voffset & 7) | pattern << 3 | (uint32_t) v->background.io.patternTableAddress << 11;
		uint32_t colorAddress = (pattern >> 3) | (uint32_t) v->background.io.colorTableAddress << 6;
		uint8_t color = TMS9918_NAME(VramRead)(v, colorAddress);
		uint32_t index = (hoffset ^ 7) & 7;
		v->background.color = !TMS9918_BIT(TMS9918_NAME(VramRead)(v, patternAddress), index) ? color & 15 : color >> 4;
		return;
	}
	case 1: {  // text 1
		// 40 characters of 6 dots, 240 in all, 6 dots further in than the other modes' 256 (the data
		// manual's horizontal timing: 19 dots of left border to their 13, 25 of right border to their 15)
		hoffset -= 6;
		if (hoffset >= 240) {
			return;
		}
		nameAddress = (((voffset >> 3) * 40 + hoffset / 6) & 0x3ff) | (uint32_t) v->background.io.nameTableAddress << 10;
		pattern = TMS9918_NAME(VramRead)(v, nameAddress);
		patternAddress = (voffset & 7) | pattern << 3 | (uint32_t) v->background.io.patternTableAddress << 11;
		uint32_t index = (7 - hoffset % 6) & 7;
		if (TMS9918_BIT(TMS9918_NAME(VramRead)(v, patternAddress), index)) {
			v->background.color = v->dac.io.colorForeground;
		}
		return;
	}
	case 2: {  // multicolor
		nameAddress = (hoffset >> 3) | (voffset >> 3) << 5 | (uint32_t) v->background.io.nameTableAddress << 10;
		pattern = TMS9918_NAME(VramRead)(v, nameAddress);
		patternAddress = (voffset >> 2 & 7) | pattern << 3 | (uint32_t) v->background.io.patternTableAddress << 11;
		uint8_t color = TMS9918_NAME(VramRead)(v, patternAddress);
		v->background.color = TMS9918_BIT(hoffset, 2) ? color & 15 : color >> 4;
		return;
	}
	case 4: {  // graphics 2
		nameAddress = (hoffset >> 3) | (voffset >> 3) << 5 | (uint32_t) v->background.io.nameTableAddress << 10;
		pattern = TMS9918_NAME(VramRead)(v, nameAddress);
		// The third of the screen is the address's bits 12-11. The registers' low bits are ANDed with the
		// address, the pattern's two with the third, the colour's seven with bits 12-6: the data manual says
		// to set them all, and programs clear some to have the thirds share a table.
		patternAddress = (voffset & 7) | pattern << 3 | (voffset >> 6) << 11;
		uint32_t colorAddress = patternAddress & ((v->background.io.colorTableAddress & 0x7fu) << 6 | 0x3f);
		patternAddress &= (v->background.io.patternTableAddress & 3u) << 11 | 0x7ff;
		patternAddress |= TMS9918_BIT(v->background.io.patternTableAddress, 2) << 13;
		colorAddress |= TMS9918_BIT(v->background.io.colorTableAddress, 7) << 13;
		uint8_t color = TMS9918_NAME(VramRead)(v, colorAddress);
		uint32_t index = (hoffset ^ 7) & 7;
		v->background.color = !TMS9918_BIT(TMS9918_NAME(VramRead)(v, patternAddress), index) ? color & 15 : color >> 4;
		return;
	}
	}
}

// Sprites.

static void TMS9918_NAME(SpriteSetup)(struct Tms9918* v, uint32_t voffset) {
	uint32_t valid = 0;
	int32_t vlimit = ((8 << v->sprite.io.zoom << v->sprite.io.size) - 1) & 31;
	for (int n = 0; n < 4; ++n) {
		v->sprite.objects[n].y = 0xd0;
	}
	uint32_t attributeAddress = (uint32_t) v->sprite.io.attributeTableAddress << 7;
	for (uint32_t index = 0; index < 32; ++index) {
		int32_t y = TMS9918_NAME(VramRead)(v, attributeAddress++);
		if (y == 0xd0) {
			break;
		}
		if (y >= 0xe0) {
			y -= 0x100;
		}
		int32_t x = TMS9918_NAME(VramRead)(v, attributeAddress++);
		uint8_t pattern = TMS9918_NAME(VramRead)(v, attributeAddress++);
		uint8_t extra = TMS9918_NAME(VramRead)(v, attributeAddress++);
		if (TMS9918_BIT(extra, 7)) {
			x -= 32;
		}
		y += 1;
		if ((int32_t) voffset < y) {
			continue;
		}
		if ((int32_t) voffset > y + vlimit) {
			continue;
		}
		if (vlimit == (v->sprite.io.zoom ? 31 : 15)) {
			pattern &= ~3;
		}
		if (valid == 4) {
			v->sprite.io.overflow = 1;
			v->sprite.io.overflowIndex = (uint8_t) index;
			break;
		}
		v->sprite.objects[valid].x = x;
		v->sprite.objects[valid].y = y;
		v->sprite.objects[valid].pattern = pattern;
		v->sprite.objects[valid].color = extra & 15;
		valid++;
	}
}

static inline void TMS9918_NAME(SpriteRun)(struct Tms9918* v, uint32_t hoffset, uint32_t voffset) {
	v->sprite.color = 0;
	// Text mode has no sprites.
	if (v->io.videoMode == 1) {
		return;
	}
	uint32_t color = 0;
	int32_t hlimit = ((8 << v->sprite.io.zoom << v->sprite.io.size) - 1) & 31, vlimit = hlimit;
	for (int n = 0; n < 4; ++n) {
		int32_t ox = v->sprite.objects[n].x, oy = v->sprite.objects[n].y;
		if (oy == 0xd0) {
			continue;
		}
		if ((int32_t) hoffset < ox) {
			continue;
		}
		if ((int32_t) hoffset > ox + hlimit) {
			continue;
		}
		uint32_t x = (uint32_t) (((int32_t) hoffset - ox) >> v->sprite.io.zoom);
		uint32_t y = (uint32_t) (((int32_t) voffset - oy) >> v->sprite.io.zoom);
		uint32_t address = ((((uint32_t) v->sprite.objects[n].pattern << 3) + (x >> 3 << 4) + (y & (uint32_t) vlimit)) & 0x7ff) | (uint32_t) v->sprite.io.patternTableAddress << 11;
		uint32_t index = (x ^ 7) & 7;
		if (TMS9918_BIT(TMS9918_NAME(VramRead)(v, address), index)) {
			if (color) {
				v->sprite.io.collision = 1;
				break;
			}
			color = v->sprite.objects[n].color;
		}
	}
	if (color) {
		v->sprite.color = (uint8_t) color;
	}
}

// The picture.

static void TMS9918_NAME(DacSetup)(TMS9918_BUS* m, uint32_t y) {
	struct Tms9918* v = &TMS9918_STATE(m);
	v->dac.output = (int32_t) (TMS9918_ROW(m, y));
	TMS9918_DOT* row = TMS9918_PICTURE(m) + v->dac.output;
	for (uint32_t x = 0; x < TMS9918_DOTS; ++x) {
		row[x] = v->dac.io.colorBackground;
	}
}

static inline void TMS9918_NAME(DacRun)(TMS9918_BUS* m, uint32_t x) {
	struct Tms9918* v = &TMS9918_STATE(m);
	uint32_t color = v->dac.io.colorBackground;
	if (v->dac.io.displayEnable) {
		if (v->background.color) {
			color = v->background.color;
		}
		if (v->sprite.color) {
			color = v->sprite.color;
		}
	}
	TMS9918_PICTURE(m)[v->dac.output + (int32_t) ((x + TMS9918_LEFT) % TMS9918_DOTS)] = (TMS9918_DOT) color;
}

static inline uint32_t TMS9918_NAME(Step)(TMS9918_BUS* m) {
	struct Tms9918* v = &TMS9918_STATE(m);
	switch (v->stage) {
	case 0:
		TMS9918_NAME(DacSetup)(m, v->io.vcounter);
		if (v->io.vcounter < 192) {
			TMS9918_NAME(SpriteSetup)(v, v->io.vcounter);
			v->x = 0;
			v->stage = 1;
			return 0;
		}
		v->stage = 3;
		return 684;
	case 1:
		TMS9918_NAME(BackgroundRun)(v, v->x, v->io.vcounter);
		TMS9918_NAME(SpriteRun)(v, v->x, v->io.vcounter);
		TMS9918_NAME(DacRun)(m, v->x);
		if (++v->x == 256) {
			v->stage = 2;
		}
		return 2;
	case 2:
		v->stage = 3;
		return 172;
	default:
		v->stage = 0;
		v->io.vcounter++;
		if (v->io.vcounter == v->lines) {
			v->io.vcounter = 0;
		}
		if (v->io.vcounter == 192) {
			v->irqFrame.pending = 1;
			TMS9918_NAME(Poll)(m);
			TMS9918_FRAME(m);
		}
		return 0;
	}
}

static inline uint32_t TMS9918_NAME(Quiet)(TMS9918_BUS* m) {
	struct Tms9918* v = &TMS9918_STATE(m);
	uint32_t clocks = v->stage == 1 ? 2 * (256 - v->x) + 172 : v->stage == 2 ? 172 : 0;
	return clocks + 684 * ((191u + v->lines - v->io.vcounter) % v->lines);
}

// The ports.

static uint8_t TMS9918_NAME(Status)(TMS9918_BUS* m) {
	TMS9918_SYNC(m);
	struct Tms9918* v = &TMS9918_STATE(m);
	v->io.controlLatch = 0;
	uint8_t data = (uint8_t) (v->sprite.io.overflowIndex | v->sprite.io.collision << 5 | v->sprite.io.overflow << 6 | v->irqFrame.pending << 7);
	v->sprite.io.overflowIndex = 31;
	v->sprite.io.collision = 0;
	v->sprite.io.overflow = 0;
	v->irqFrame.pending = 0;
	TMS9918_NAME(Poll)(m);
	return data;
}

static inline uint32_t TMS9918_NAME(NextAddress)(struct Tms9918* v) {
	uint32_t address = v->io.controlValue & 0x3fff;
	v->io.controlValue = (uint16_t) ((v->io.controlValue & 0xc000) | ((address + 1) & 0x3fff));
	return address;
}

static uint8_t TMS9918_NAME(DataRead)(TMS9918_BUS* m) {
	TMS9918_SYNC(m);
	struct Tms9918* v = &TMS9918_STATE(m);
	v->io.controlLatch = 0;
	uint32_t address = TMS9918_NAME(NextAddress)(v);
	uint8_t data = v->io.vramLatch;
	v->io.vramLatch = TMS9918_NAME(VramRead)(v, address);
	return data;
}

static void TMS9918_NAME(DataWrite)(TMS9918_BUS* m, uint8_t data) {
	TMS9918_SYNC(m);
	struct Tms9918* v = &TMS9918_STATE(m);
	v->io.controlLatch = 0;
	v->vram[TMS9918_NAME(NextAddress)(v)] = data;
}

static void TMS9918_NAME(Control)(TMS9918_BUS* m, uint8_t data) {
	TMS9918_SYNC(m);
	struct Tms9918* v = &TMS9918_STATE(m);
	if (!v->io.controlLatch) {
		v->io.controlValue = (uint16_t) ((v->io.controlValue & 0xff00) | data);
		v->io.controlLatch = 1;
		return;
	}
	v->io.controlValue = (uint16_t) ((v->io.controlValue & 0x00ff) | data << 8);
	v->io.controlLatch = 0;
	if (TMS9918_BIT(v->io.controlValue, 15)) {
		data = (uint8_t) v->io.controlValue;
		switch (v->io.controlValue >> 8 & 7) {
		case 0:
			v->dac.io.externalSync = TMS9918_BIT(data, 0);
			v->io.videoMode = (uint8_t) ((v->io.videoMode & ~4) | TMS9918_BIT(data, 1) << 2);
			break;
		case 1:
			v->sprite.io.zoom = TMS9918_BIT(data, 0);
			v->sprite.io.size = TMS9918_BIT(data, 1);
			v->io.videoMode = (uint8_t) ((v->io.videoMode & ~3) | TMS9918_BIT(data, 3) << 1 | TMS9918_BIT(data, 4));
			v->irqFrame.enable = TMS9918_BIT(data, 5);
			v->dac.io.displayEnable = TMS9918_BIT(data, 6);
			v->io.vramMode = TMS9918_BIT(data, 7);
			TMS9918_NAME(Poll)(m);
			break;
		case 2:
			v->background.io.nameTableAddress = data & 15;
			break;
		case 3:
			v->background.io.colorTableAddress = data;
			break;
		case 4:
			v->background.io.patternTableAddress = data & 7;
			break;
		case 5:
			v->sprite.io.attributeTableAddress = data & 0x7f;
			break;
		case 6:
			v->sprite.io.patternTableAddress = data & 7;
			break;
		case 7:
			v->dac.io.colorBackground = data & 15;
			v->dac.io.colorForeground = data >> 4;
			break;
		}
		return;
	}
	if (!TMS9918_BIT(v->io.controlValue, 14)) {
		TMS9918_NAME(DataRead)(m);  // read ahead
	}
}

// After a save state is put back: the frame's lines, the line, the stage and the dot to where the VDP
// can be, the sprites' size bits (shifts) to one bit, the colours to 0 to 15, and the line being drawn
// asked for again, so that a state from
// elsewhere can't draw outside the picture or stop the lines going round. (No-ops for any state the
// VDP saved itself, as long as TMS9918_ROW gives the same rows.)
static inline void TMS9918_NAME(Loaded)(TMS9918_BUS* m) {
	struct Tms9918* v = &TMS9918_STATE(m);
	if (v->lines != TMS9918_LINES_PAL) {
		v->lines = TMS9918_LINES_NTSC;
	}
	v->io.vcounter %= v->lines;
	v->io.videoMode &= 7;
	v->sprite.io.zoom &= 1;
	v->sprite.io.size &= 1;
	v->stage &= 3;
	if (v->x > 256) {
		v->x = 256;
	}
	if (v->stage == 1 && v->x == 256) {
		v->stage = 2;
	}
	v->background.color &= 15;
	v->sprite.color &= 15;
	v->dac.io.colorBackground &= 15;
	v->dac.io.colorForeground &= 15;
	// (Before a line's start the row isn't used: it's asked for then.)
	if (v->stage) {
		v->dac.output = (int32_t) (TMS9918_ROW(m, v->io.vcounter));
	}
}

static void TMS9918_NAME(Power)(TMS9918_BUS* m) {
	struct Tms9918* v = &TMS9918_STATE(m);
	// (The video RAM is kept: ares clears it only when the system is loaded.)
	v->stage = 0;
	memset(&v->background, 0, sizeof(v->background));
	memset(&v->sprite, 0, sizeof(v->sprite));
	for (int n = 0; n < 4; ++n) {
		v->sprite.objects[n].y = 0xd0;
	}
	v->sprite.io.overflowIndex = 31;
	v->dac.output = -1;
	memset(&v->irqFrame, 0, sizeof(v->irqFrame));
	memset(&v->io, 0, sizeof(v->io));
	v->io.vramMode = 1;
	if (v->lines != TMS9918_LINES_PAL) {
		v->lines = TMS9918_LINES_NTSC;
	}
}

#undef TMS9918_BIT
