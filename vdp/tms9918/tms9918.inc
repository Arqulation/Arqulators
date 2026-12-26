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
//   TMS9918_ACCESS(m)      (optional) the machine's struct Tms9918Access: then accesses to the video RAM and the
//                          status register take the time they do in the chip, with what goes wrong when the CPU
//                          doesn't wait for them. With it:
//   TMS9918_TOO_FAST(m)    whether what's written or read too soon goes wrong. Programs that do it were often only
//                          tried on a chip that keeps up (Toshiba's T6950 does from 25 T-states on, a V9938 long
//                          before), and look damaged on this one
//   TMS9918_AHEAD(m)       the clocks the VDP has got ahead of the CPU, after TMS9918_SYNC
//   TMS9918_ALL_SPRITES(m) (optional) whether Dots also draws a line's sprites past its fourth, which the chip doesn't.
//                          Its status, collisions and state stay the chip's
// and gets:
//   TMS9918_NAME(Step)(m)    runs the VDP's next stage (a dot, the rest of a line or a line's start or
//                            end) and gives the clocks it took (two a dot, 684 a line; 0 for a start or
//                            end): the machine runs it until it is ahead of the CPU.
//   TMS9918_NAME(Dots)(m, clocks)  from stage 1, the dots Step would run until these clocks (1 or more) are over,
//                            drawn together, for speed, and the clocks they took: a machine may run them so.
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

#include <stdbool.h>
#include <string.h>

#define TMS9918_BIT(x, n) ((unsigned) ((x) >> (n)) & 1u)

static inline uint8_t TMS9918_NAME(VramRead)(struct Tms9918* v, uint32_t address) {
	return v->vram[address & 0x3fff];
}

static inline void TMS9918_NAME(Poll)(TMS9918_BUS* m) {
	struct Tms9918* v = &TMS9918_STATE(m);
	TMS9918_IRQ(m, v->irqFrame.pending && v->irqFrame.enable);
}

// The background. Its mode is three bits: 1 for text, 2 for multicolor and 4 for graphics 2. The manual has only one at a
// time; what the others do was found on the chip, by Sean Young's "TMS9918A" (1999), 3.5 to 3.7. With graphics 2's, text and
// multicolor have a pattern table for each third of the screen as it does. With text's and multicolor's together the video
// RAM isn't shown at all, only stripes.

// Graphics 2's patterns: the third of the screen is the address's bits 12-11, ANDed with the register's low two
static inline uint32_t TMS9918_NAME(ThirdsPattern)(const struct Tms9918* v, uint32_t address, uint32_t voffset) {
	uint32_t const patterns = v->background.io.patternTableAddress;
	return ((address | (voffset >> 6) << 11) & ((patterns & 3u) << 11 | 0x7ff)) | TMS9918_BIT(patterns, 2) << 13;
}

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
	case 1:  // text 1
	case 5: {  // text 1 in thirds
		// 40 characters of 6 dots, 240 in all, 6 dots further in than the other modes' 256 (the data
		// manual's horizontal timing: 19 dots of left border to their 13, 25 of right border to their 15)
		hoffset -= 6;
		if (hoffset >= 240) {
			return;
		}
		nameAddress = (((voffset >> 3) * 40 + hoffset / 6) & 0x3ff) | (uint32_t) v->background.io.nameTableAddress << 10;
		pattern = TMS9918_NAME(VramRead)(v, nameAddress);
		patternAddress = (voffset & 7) | pattern << 3;
		patternAddress = v->io.videoMode & 4 ? TMS9918_NAME(ThirdsPattern)(v, patternAddress, voffset) :
			patternAddress | (uint32_t) v->background.io.patternTableAddress << 11;
		uint32_t index = (7 - hoffset % 6) & 7;
		if (TMS9918_BIT(TMS9918_NAME(VramRead)(v, patternAddress), index)) {
			v->background.color = v->dac.io.colorForeground;
		}
		return;
	}
	case 3:  // text 1 and multicolor, with graphics 2 or without: each character is 4 dots of the text's color and 2 of the backdrop
	case 7:
		hoffset -= 6;
		if (hoffset < 240 && hoffset % 6 < 4) {
			v->background.color = v->dac.io.colorForeground;
		}
		return;
	case 2:  // multicolor
	case 6: {  // multicolor in thirds
		nameAddress = (hoffset >> 3) | (voffset >> 3) << 5 | (uint32_t) v->background.io.nameTableAddress << 10;
		pattern = TMS9918_NAME(VramRead)(v, nameAddress);
		patternAddress = (voffset >> 2 & 7) | pattern << 3;
		patternAddress = v->io.videoMode & 4 ? TMS9918_NAME(ThirdsPattern)(v, patternAddress, voffset) :
			patternAddress | (uint32_t) v->background.io.patternTableAddress << 11;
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
		patternAddress = TMS9918_NAME(ThirdsPattern)(v, patternAddress, voffset);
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
	// Text mode has no sprites, whatever it's mixed with.
	if (v->io.videoMode & 1) {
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
#ifdef TMS9918_ACCESS
		if (TMS9918_ACCESS(m).age && !--TMS9918_ACCESS(m).age) {
			TMS9918_ACCESS(m).kind = 0;
		}
#endif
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
#ifdef TMS9918_ACCESS
			v->irqFrame.pending = !TMS9918_ACCESS(m).lost;
			TMS9918_ACCESS(m).lost = 0;
#endif
			TMS9918_NAME(Poll)(m);
			TMS9918_FRAME(m);
		}
		return 0;
	}
}

#ifdef TMS9918_ALL_SPRITES
// The line's sprites past its fourth, into the dots of front that have none
static void TMS9918_NAME(MoreSprites)(struct Tms9918 const* v, uint32_t voffset, uint32_t from, uint32_t end, uint8_t* front) {
	int const zoom = v->sprite.io.zoom, size = 8 << v->sprite.io.size;
	uint8_t const* const at = v->vram + ((uint32_t) v->sprite.io.attributeTableAddress << 7);
	for (int n = 0, found = 0; n < 32 && at[n * 4] != 0xd0; ++n) {
		int const top = at[n * 4] >= 0xe0 ? at[n * 4] - 0x100 : at[n * 4];
		int const row = ((int) voffset - top - 1) >> zoom;
		if (row < 0 || row >= size || ++found <= 4) {
			continue;
		}
		uint8_t const color = at[n * 4 + 3] & 15;
		int const left = at[n * 4 + 1] - (at[n * 4 + 3] & 0x80 ? 32 : 0);
		unsigned const pattern = size == 16 ? at[n * 4 + 2] & 0xfcu : at[n * 4 + 2];
		uint8_t const* const shape = v->vram + ((uint32_t) v->sprite.io.patternTableAddress << 11 | pattern << 3 | (unsigned) row);
		unsigned const bits = (unsigned) shape[0] << 8 | (size == 16 ? shape[16] : 0);
		for (int i = 0; color && i < size << zoom; ++i) {
			int const x = left + i;
			if (x >= (int) from && x < (int) end && bits >> (15 - (i >> zoom)) & 1 && !front[x]) {
				front[x] = color;
			}
		}
	}
}
#endif

// As many of a line's dots as the next clocks hold (from stage 1), drawn together: what Step would do for each, with a
// character's bytes read once. Returns the clocks they take.
static inline uint32_t TMS9918_NAME(Dots)(TMS9918_BUS* m, uint32_t clocks) {
	struct Tms9918* v = &TMS9918_STATE(m);
	uint32_t const from = v->x, voffset = v->io.vcounter, left = 256 - from, wanted = (clocks + 1) / 2;
	uint32_t const count = wanted < left ? wanted : left, end = from + count;
	uint8_t back[256], front[256];
	if (!count) {
		return 0;
	}
	if (v->io.videoMode & 1) {
		for (uint32_t x = from; x < end; ++x) {
			TMS9918_NAME(BackgroundRun)(v, x, voffset);
			back[x] = v->background.color;
		}
	} else {
		// A character at a time: its dots, as bits, and their two colors
		uint32_t const nameAddress = (voffset >> 3) << 5 | (uint32_t) v->background.io.nameTableAddress << 10;
		uint32_t const patterns = v->background.io.patternTableAddress, colors = v->background.io.colorTableAddress;
		uint8_t dot = 0;
		for (uint32_t x = from; x < end;) {
			uint32_t const pattern = TMS9918_NAME(VramRead)(v, nameAddress | x >> 3);
			uint32_t const next = (x | 7) + 1 < end ? (x | 7) + 1 : end;
			uint8_t bits = 0, color = 0;
			if (v->io.videoMode == 0) {
				bits = TMS9918_NAME(VramRead)(v, (voffset & 7) | pattern << 3 | patterns << 11);
				color = TMS9918_NAME(VramRead)(v, pattern >> 3 | colors << 6);
			} else if (v->io.videoMode == 2) {
				bits = 0xf0;
				color = TMS9918_NAME(VramRead)(v, (voffset >> 2 & 7) | pattern << 3 | patterns << 11);
			} else if (v->io.videoMode == 6) {
				bits = 0xf0;
				color = TMS9918_NAME(VramRead)(v, TMS9918_NAME(ThirdsPattern)(v, (voffset >> 2 & 7) | pattern << 3, voffset));
			} else if (v->io.videoMode == 4) {
				uint32_t const address = (voffset & 7) | pattern << 3 | (voffset >> 6) << 11;
				bits = TMS9918_NAME(VramRead)(v, TMS9918_NAME(ThirdsPattern)(v, address, voffset));
				color = TMS9918_NAME(VramRead)(v, (address & ((colors & 0x7fu) << 6 | 0x3f)) | TMS9918_BIT(colors, 7) << 13);
			}
			for (; x < next; ++x) {
				back[x] = dot = bits >> (~x & 7) & 1 ? color >> 4 : color & 15;
			}
		}
		v->background.color = dot;
	}
	// The sprites, only where one of the line's reaches
	int32_t first = 256, last = -1;
	int32_t const reach = ((8 << v->sprite.io.zoom << v->sprite.io.size) - 1) & 31;
	for (int n = 0; n < 4 && !(v->io.videoMode & 1); ++n) {
		if (v->sprite.objects[n].y != 0xd0) {
			int32_t const x = v->sprite.objects[n].x;
			first = x < first ? x : first;
			last = x + reach > last ? x + reach : last;
		}
	}
	uint32_t const begin = first > (int32_t) from ? (uint32_t) first : from, stop = last + 1 < (int32_t) end ? (uint32_t) (last + 1) : end;
	bool sprites = first <= last && begin < stop && last >= (int32_t) from;
	if (sprites) {
		memset(front + from, 0, count);
		for (uint32_t x = begin; x < stop; ++x) {
			TMS9918_NAME(SpriteRun)(v, x, voffset);
			front[x] = v->sprite.color;
		}
	}
	v->sprite.color = sprites ? front[end - 1] : 0;
#ifdef TMS9918_ALL_SPRITES
	if (TMS9918_ALL_SPRITES(m) && v->sprite.objects[3].y != 0xd0 && !(v->io.videoMode & 1)) {
		if (!sprites) {
			memset(front + from, 0, count);
			sprites = true;
		}
		TMS9918_NAME(MoreSprites)(v, voffset, from, end, front);
	}
#endif
	TMS9918_DOT* const row = TMS9918_PICTURE(m) + v->dac.output;
	uint8_t const backdrop = v->dac.io.colorBackground;
	bool const shown = v->dac.io.displayEnable;
	for (uint32_t x = from; x < end; ++x) {
		uint8_t const behind = back[x] ? back[x] : backdrop;
		row[(x + TMS9918_LEFT) % TMS9918_DOTS] = (TMS9918_DOT) (!shown ? backdrop : sprites && front[x] ? front[x] : behind);
	}
	v->x = end;
	if (end == 256) {
		v->stage = 2;
	}
	return count * 2;
}

static inline uint32_t TMS9918_NAME(Quiet)(TMS9918_BUS* m) {
	struct Tms9918* v = &TMS9918_STATE(m);
	uint32_t clocks = v->stage == 1 ? 2 * (256 - v->x) + 172 : v->stage == 2 ? 172 : 0;
	return clocks + 684 * ((191u + v->lines - v->io.vcounter) % v->lines);
}

// The ports.

#ifdef TMS9918_ACCESS
// The CPU gets at the video RAM in memory cycles that the display leaves it. In graphics 1 and 2 with the display on
// there are 19 of a line's 171: one in each 16 of the 128 the characters are fetched in (what the sprites' vertical
// positions leave, by the data manual's 2.1.5), and 11 around the sprites'. The other modes have so many, one in each
// 3 or 4, and the lines not displayed all of them, that no program on a Z80 is too soon.
//
// What a too fast one does was measured on Toshiba's HX-21 (TMS9928A) and HX-10D (TMS9918A) by openMSX's people, and
// is in their doc/internal/tms99x8-too-fast-writes, as are the times here: an access is seen to 28 of these after
// it's asked for, at the earliest. (They have reads 9 later than their own, which 28 is here, by the counts of wrong bytes.)
// The places of the 11 are what fits those counts and VATT's of a Casio PV-7 (69, 90 and 93% of writes 12, 19 and 22
// T-states apart arrive).
static int32_t TMS9918_NAME(Now)(TMS9918_BUS* m) {
	const struct Tms9918* const v = &TMS9918_STATE(m);
	int32_t const at = v->stage == 0 ? 0 : v->stage == 1 ? (int32_t) v->x * 2 : v->stage == 2 ? 512 : 684;
	int32_t const now = (v->io.vcounter * 684 + at - (int32_t) TMS9918_AHEAD(m)) * 2, frame = v->lines * 1368;
	return now < 0 ? now + frame : now;
}

static int32_t TMS9918_NAME(Slot)(TMS9918_BUS* m, int32_t time) {
	static const int16_t slots[] = { 90, 218, 346, 474, 602, 730, 858, 978, 986, 1106, 1114, 1122, 1130, 1138, 1226, 1234, 1242, 1250, 1330, 1458 };
	const struct Tms9918* const v = &TMS9918_STATE(m);
	int32_t const line = time / 1368, at = time % 1368;
	if (!v->dac.io.displayEnable || (v->io.videoMode & 3) || line >= 192) {
		return time;
	}
	int i = 0;
	while (slots[i] < at) {
		i++;
	}
	return line * 1368 + slots[i];
}

// The time since the last access was done (before now), or until it is (after it, below 0)
static int32_t TMS9918_NAME(Since)(TMS9918_BUS* m, int32_t now) {
	int32_t const frame = TMS9918_STATE(m).lines * 1368, since = now - TMS9918_ACCESS(m).done;
	return since > frame / 2 ? since - frame : since < -frame / 2 ? since + frame : since;
}

static void TMS9918_NAME(Accessed)(TMS9918_BUS* m, uint8_t kind, uint32_t address, int32_t done) {
	struct Tms9918Access* const a = &TMS9918_ACCESS(m);
	int32_t const frame = TMS9918_STATE(m).lines * 1368;
	a->kind = kind;
	a->address = (uint16_t) (address & 0x3fff);
	a->done = done >= frame ? done - frame : done;
	a->age = 3;
}
#endif

static uint8_t TMS9918_NAME(Status)(TMS9918_BUS* m) {
	TMS9918_SYNC(m);
	struct Tms9918* v = &TMS9918_STATE(m);
	v->io.controlLatch = 0;
#ifdef TMS9918_ACCESS
	// The flags are cleared a little after they're read: 3 clocks (measured on the HX-10D; 5 on a TMS9928A), and a
	// frame's that is set between is never seen
	int32_t const left = (int32_t) TMS9918_NAME(Quiet)(m) + (int32_t) TMS9918_AHEAD(m);
	if (left > 0 && left <= 3) {
		TMS9918_ACCESS(m).lost = 1;
	}
#endif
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
#ifdef TMS9918_ACCESS
	struct Tms9918Access* const a = &TMS9918_ACCESS(m);
	int32_t const now = TMS9918_NAME(Now)(m), since = a->kind == 2 && TMS9918_TOO_FAST(m) ? TMS9918_NAME(Since)(m, now) : 0;
	if (since < 0 && ((a->address + 1) & 0x3fff) == (v->io.controlValue & 0x3fff)) {
		// The last byte is still to come: the one before it is had again. The new fetch takes the waiting one's place,
		// or, just before that is done, moves it on to the next address
		if (since >= -11) {
			a->address = (uint16_t) TMS9918_NAME(NextAddress)(v);
			v->io.vramLatch = TMS9918_NAME(VramRead)(v, a->address);
		} else {
			TMS9918_NAME(Accessed)(m, 2, a->address, TMS9918_NAME(Slot)(m, now + 28));
		}
		return a->latch;
	}
	a->latch = v->io.vramLatch;
	TMS9918_NAME(Accessed)(m, 2, v->io.controlValue, TMS9918_NAME(Slot)(m, now + 28));
#endif
	uint32_t address = TMS9918_NAME(NextAddress)(v);
	uint8_t data = v->io.vramLatch;
	v->io.vramLatch = TMS9918_NAME(VramRead)(v, address);
	return data;
}

static void TMS9918_NAME(DataWrite)(TMS9918_BUS* m, uint8_t data) {
	TMS9918_SYNC(m);
	struct Tms9918* v = &TMS9918_STATE(m);
	v->io.controlLatch = 0;
#ifdef TMS9918_ACCESS
	struct Tms9918Access* const a = &TMS9918_ACCESS(m);
	int32_t const now = TMS9918_NAME(Now)(m), since = a->kind == 1 && TMS9918_TOO_FAST(m) ? TMS9918_NAME(Since)(m, now) : 7;
	if (since < 7 && ((a->address + 1) & 0x3fff) == (v->io.controlValue & 0x3fff)) {
		// The last byte still waits, or has only just been written: this one goes in its place. If it waited, both are
		// done with that, and the address goes on for both
		v->vram[a->address] = data;
		if (since < 0) {
			TMS9918_NAME(NextAddress)(v);
			a->kind = 0;
			return;
		}
	}
	TMS9918_NAME(Accessed)(m, 1, v->io.controlValue, TMS9918_NAME(Slot)(m, now + 28));
#endif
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
#ifdef TMS9918_ACCESS
	struct Tms9918Access* const a = &TMS9918_ACCESS(m);
	a->done = a->done < 0 || a->done >= v->lines * 1368 ? 0 : a->done;
	a->address &= 0x3fff;
	a->kind = (uint8_t) (a->kind < 3 && a->age ? a->kind : 0);
	a->lost = a->lost != 0;
#endif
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
#ifdef TMS9918_ACCESS
	memset(&TMS9918_ACCESS(m), 0, sizeof(struct Tms9918Access));
#endif
	if (v->lines != TMS9918_LINES_PAL) {
		v->lines = TMS9918_LINES_NTSC;
	}
}

#undef TMS9918_BIT
