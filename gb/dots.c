/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "dots.h"

#include <stddef.h>
#include <string.h>

// Mode 3 as the PPU goes through it, a dot at a time (Pan Docs, "Pixel FIFO"; mealybug-tearoom's notes
// and photos): a fetcher reads tiles into a queue of eight pixels, from which one goes to the LCD each
// dot. ppu.c draws most lines whole; one is drawn here from the first register written while it's being
// drawn, by going through it again from its start with the registers as they were until then.

enum {
	LCDC_BG = 0x01,
	LCDC_OBJ = 0x02,
	LCDC_TALL = 0x04,
	LCDC_BG_MAP = 0x08,
	LCDC_TILES = 0x10,
	LCDC_WINDOW = 0x20,
	LCDC_WINDOW_MAP = 0x40,
};

// The dots of an object's fetch, once the background's is out of its way.
#define OBJ_DOTS 6
// More than the longest line has: a line's end is found before it.
#define MOST_DOTS 456

static void fetch(struct GB* gb, struct GBDots* d) {
	bool const color = gb->cgbMode;
	switch (d->step) {
	case 0: {
		if (d->window && !(d->lcdc & LCDC_WINDOW)) {
			d->window = false;
		}
		uint8_t const y = d->window ? d->windowRow : (uint8_t) (gb->ppu.line + d->scy);
		unsigned const column = d->window ? d->windowTile : (uint8_t) (d->scx + (d->x < -8 ? 0 : d->from + 8)) >> 3;
		bool const high = d->lcdc & (d->window ? LCDC_WINDOW_MAP : LCDC_BG_MAP);
		uint16_t const at = (high ? 0x1C00 : 0x1800) + y / 8 * 32 + (column & 31);
		d->tile = gb->vram[at];
		d->attributes = color ? gb->vram[0x2000 + at] : 0;
		d->row = y & 7;
		break;
	}
	case 2:
	case 4: {
		// The original reads SCY again with each of the tile's bytes.
		unsigned row = d->window || gbColor(gb) ? d->row : (gb->ppu.line + d->scy) & 7;
		row = d->attributes & 0x40 ? 7 - row : row;
		unsigned const flip = d->lcdc & LCDC_TILES ? 0 : 0x80;
		uint16_t const at = (d->attributes & 0x08 ? 0x2000 : 0) + ((d->tile ^ flip) << 4) + (flip << 4) + row * 2;
		uint8_t byte = gb->vram[at + (d->step == 4)];
		// A Color, LCDC bit 4 written on the very dot of a read (as the CPU CGB D does it; the revisions
		// differ): going on, the byte is the second one of the last object's, or else of the last tile
		// read with it off; going off, the tile's second byte is its first again.
		if (d->tilesAt == d->at && gbColor(gb)) {
			if (!flip) {
				byte = d->fetched ? d->objectHigh : d->lastHigh;
			} else if (d->step == 4) {
				byte = gb->vram[at];
			}
		}
		if (flip && d->step == 4) {
			d->lastHigh = byte;
		}
		if (d->step == 2) {
			d->low = byte;
		} else {
			d->high = byte;
			d->windowTile += d->window;
		}
		break;
	}
	default:
		break;
	}
	if (d->step >= 5 && !d->count) {
		d->count = 8;
		d->windowKept = 0;
		d->queueLow = d->low;
		d->queueHigh = d->high;
		d->queueAttributes = d->attributes;
		d->step = 0;
		return;
	}
	d->step += d->step < 7;
}

// The next object at the pixel the LCD waits at, or -1.
static int objectHere(const struct GB* gb, const struct GBDots* d) {
	if ((!d->objectsOn && !gbColor(gb)) || d->x < -8) {
		return -1;
	}
	for (int i = 0; i < gb->ppu.objectCount; ++i) {
		if (!(d->fetched >> i & 1) && gb->oam[gb->ppu.objects[i] * 4 + 1] == d->x + 8) {
			return i;
		}
	}
	return -1;
}

static void objectByte(struct GB* gb, struct GBDots* d, bool high) {
	const uint8_t* object = &gb->oam[gb->ppu.objects[d->object] * 4];
	int const height = d->lcdc & LCDC_TALL ? 16 : 8;
	int row = gb->ppu.line - (object[0] - 16);
	if (row & ~15) {
		// A DMA has moved it off the line since the scan.
		*(high ? &d->objectHigh : &d->objectLow) = 0;
		return;
	}
	row &= height - 1;
	if (object[3] & 0x40) {
		row = height - 1 - row;
	}
	uint8_t const tile = height == 16 ? object[2] & 0xFE : object[2];
	uint8_t const v = gb->vram[(gb->cgbMode && (object[3] & 0x08) ? 0x2000 : 0) + ((tile * 16 + row * 2) & 0x1FFE) + high];
	*(high ? &d->objectHigh : &d->objectLow) = v;
}

// The object's pixels go over those already waiting: under them where they aren't transparent, unless a
// Color game's objects are ordered by their place in OAM.
static void queueObject(struct GB* gb, struct GBDots* d) {
	const uint8_t* object = &gb->oam[gb->ppu.objects[d->object] * 4];
	bool const byPosition = gb->cgbMode && !(gb->cgb.opri & 1);
	for (int i = 0; i < 8; ++i) {
		int const bit = object[3] & 0x20 ? i : 7 - i;
		uint8_t const c = (d->objectLow >> bit & 1) | (d->objectHigh >> bit & 1) << 1;
		uint8_t* const to = &d->objects[(d->objectAt + i) & 7];
		if (c && (!(*to & 3) || (byPosition && *to >> 2 > d->object))) {
			*to = c | d->object << 2;
		}
	}
}

static uint32_t shaded(const struct GB* gb, const uint8_t* palettes, unsigned palette, unsigned shade) {
	if (gb->cgb.compatShades && gb->video) {
		return gb->videoColors[shade];
	}
	unsigned const at = (palette * 4 + shade) * 2;
	uint16_t const rgb = palettes[at] | (palettes[at + 1] & 0x7F) << 8;
	return gb->video && gb->videoTable ? gb->videoTable[rgb] : rgb;
}

// The background's color at a pixel, looked up, with its tile's attributes: under a hidden window.
static unsigned under(const struct GB* gb, const struct GBDots* d, int x, uint8_t* attributes) {
	uint8_t const y = gb->ppu.line + d->scy, column = x + d->scx;
	uint16_t const map = (d->lcdc & LCDC_BG_MAP ? 0x1C00 : 0x1800) + y / 8 * 32 + column / 8;
	uint8_t const a = gb->cgbMode ? gb->vram[0x2000 + map] : 0;
	unsigned const flip = d->lcdc & LCDC_TILES ? 0 : 0x80;
	uint16_t const at = (a & 0x08 ? 0x2000 : 0) + ((gb->vram[map] ^ flip) << 4) + (flip << 4) + (a & 0x40 ? 7 - (y & 7) : y & 7) * 2;
	unsigned const bit = a & 0x20 ? column & 7 : 7 - (column & 7);
	*attributes = a;
	return (gb->vram[at] >> bit & 1) | (gb->vram[at + 1] >> bit & 1) << 1;
}

static void put(struct GB* gb, const struct GBDots* d, unsigned c, uint8_t attributes, uint8_t object) {
	int const x = d->x, y = gb->ppu.line;
	bool const color = gb->cgbMode;
	// Layer Selection, as ppu.c has it: a hidden window shows the background, and that hidden is color 0.
	if (d->window && (gb->layersHidden & GB_LAYER_WINDOW)) {
		c = under(gb, d, x, &attributes);
	}
	if (gb->layersHidden & GB_LAYER_BG && (!d->window || (gb->layersHidden & GB_LAYER_WINDOW))) {
		c = 0;
	}
	if (!color && !(d->lcdc & LCDC_BG)) {
		c = 0;
	}
	unsigned const o = object & 3;
	uint8_t const flags = o ? gb->oam[gb->ppu.objects[object >> 2] * 4 + 3] : 0;
	bool const behind = c && ((flags | attributes) & 0x80) && !(color && !(d->lcdc & LCDC_BG));
	bool const front = o && (d->lcdc & LCDC_OBJ) && !behind && !(gb->layersHidden & GB_LAYER_OBJ);
	if (!gbColor(gb)) {
		uint8_t const palette = !front ? d->bgp : flags & 0x10 ? d->obp1 : d->obp0;
		unsigned const shade = palette >> ((front ? o : c) * 2) & 3;
		if (gb->video) {
			gb->video[y * GB_WIDTH + x] = gb->videoColors[shade];
		} else {
			gb->frame[y][x] = shade;
		}
		return;
	}
	uint32_t out;
	if (color) {
		const uint8_t* const palettes = front ? gb->cgb.objPalette : gb->cgb.bgPalette;
		unsigned const at = ((front ? flags : attributes) & 7) * 8 + (front ? o : c) * 2;
		uint16_t const rgb = palettes[at] | (palettes[at + 1] & 0x7F) << 8;
		out = gb->video && gb->videoTable ? gb->videoTable[rgb] : rgb;
	} else if (front) {
		out = shaded(gb, gb->cgb.objPalette, flags >> 4 & 1, (flags & 0x10 ? d->obp1 : d->obp0) >> (o * 2) & 3);
	} else {
		out = shaded(gb, gb->cgb.bgPalette, 0, d->bgp >> (c * 2) & 3);
	}
	if (gb->video && gb->videoTable) {
		gb->video[y * GB_WIDTH + x] = out;
	} else {
		gb->frame[y][x] = out;
	}
}

static void startWindow(struct GB* gb, struct GBDots* d) {
	d->window = true;
	d->windowTile = 0;
	d->windowRow = d->windowLine;
	d->windowLine += gb->cgbMode || (d->lcdc & LCDC_BG);
	d->windowCut &= !d->windowHeld;
	d->windowKept = 0x80 | d->step << 4 | d->count;
	memcpy(d->keptTile, (uint8_t[]) { d->tile, d->attributes, d->row, d->low, d->high }, sizeof(d->keptTile));
	d->count = 0;
	d->step = 0;
}

// One dot.
static void dot(struct GB* gb, struct GBDots* d, bool draw) {
	++d->at;
	// The fine scroll: pixels are dropped until as many have gone as SCX's low bits say.
	uint8_t const fine = (d->at <= d->fineAt ? d->fineWas : d->scx) & 7;
	if (d->x < -8 && ((d->x + 16) & 7) == fine) {
		d->fine = fine;
		d->x = -8;
	}
	d->from = d->x;
	// Switched off while its first tile is fetched, on a Color the window doesn't start after all.
	if (d->windowKept && gbColor(gb) && !(d->lcdc & LCDC_WINDOW)) {
		d->window = false;
		d->count = d->windowKept & 0xF;
		d->step = d->windowKept >> 4 & 7;
		d->tile = d->keptTile[0];
		d->attributes = d->keptTile[1];
		d->row = d->keptTile[2];
		d->low = d->keptTile[3];
		d->high = d->keptTile[4];
		d->windowKept = 0;
	}
	if (!d->waiting) {
		if (!d->window && d->windowSeen && ((d->lcdc & LCDC_WINDOW) || d->windowHeld)) {
			int const last = gbColor(gb) ? 166 : 165;
			// The original also starts it a pixel late, when it was switched on just then.
			bool const late = !gbColor(gb) && d->windowCut && d->x > 0 && d->wx == d->x + 6;
			if (d->x >= -7 && d->wx <= last && (d->wx == d->x + 7 || late)) {
				startWindow(gb, d);
				// With a fine scroll, one dot more at WX 0.
				d->hold = !d->wx && d->fine;
			} else if (!gbColor(gb) && d->wx == 166 && d->x == GB_WIDTH - 1) {
				d->windowLine += (d->lcdc & LCDC_BG) != 0;
			}
		}
		int const object = objectHere(gb, d);
		if (object >= 0) {
			d->object = object;
			d->fetched |= 1u << object;
			d->waiting = OBJ_DOTS + 1;
			// Off the left edge, the first waits as if at its tile's start.
			if (d->x == -8 && !d->leftSeen) {
				d->leftSeen = true;
				d->hold = d->step < 5 ? d->step : 5;
			}
		}
	}
	if (d->hold) {
		--d->hold;
		return;
	}
	if (d->waiting) {
		if (!gbColor(gb) && !d->objectsOn) {
			// Objects switched off: the wait for this one ends.
			d->waiting = 0;
		} else if (d->waiting > OBJ_DOTS && (d->step < 5 || !d->count)) {
			fetch(gb, d);
			return;
		} else {
			d->waiting = d->waiting > OBJ_DOTS ? OBJ_DOTS : d->waiting;
			int const n = OBJ_DOTS - d->waiting, low = gbColor(gb) ? 2 : 3;
			if (!n) {
				fetch(gb, d);
			}
			if (n == low) {
				objectByte(gb, d, false);
			}
			if (n == low + 2) {
				objectByte(gb, d, true);
			}
			if (!--d->waiting) {
				queueObject(gb, d);
			}
			return;
		}
	}
	// WX met again as a tile begins, with the window shown already or (the original) switched on or off on
	// this line: a pixel of color 0 comes before the tile. (The original does so with the window off for the
	// whole line too, as Pan Docs has it, but ppu.c draws those lines without.)
	bool const again = d->windowTile > d->window || (d->windowCut && d->windowSeen && !d->window && !(d->lcdc & LCDC_WINDOW));
	if (again && !d->step && d->count == 8 && d->wx == d->x + 7) {
		if (draw && d->x >= 0) {
			put(gb, d, 0, 0, d->objects[d->objectAt]);
		}
		d->objects[d->objectAt] = 0;
		d->objectAt = (d->objectAt + 1) & 7;
		++d->x;
	} else if (d->count) {
		unsigned const bit = d->queueAttributes & 0x20 ? 8 - d->count : d->count - 1;
		unsigned const c = (d->queueLow >> bit & 1) | (d->queueHigh >> bit & 1) << 1;
		--d->count;
		if (d->x < -8) {
			d->x = d->x == -9 ? -16 : d->x + 1;
		} else {
			uint8_t* const object = &d->objects[d->objectAt];
			if (draw && d->x >= 0) {
				put(gb, d, c, d->queueAttributes, *object);
			}
			*object = 0;
			d->objectAt = (d->objectAt + 1) & 7;
			++d->x;
		}
	}
	// On a Color the fetcher counts from the pixel before this dot's went.
	if (!gbColor(gb)) {
		d->from = d->x;
	}
	fetch(gb, d);
}

static bool drawn(const struct GB* gb) {
	return !gb->noDraw && !gb->ppu.hiddenFrame;
}

// Goes through the line up to a dot, counted from where mode 3 began to draw.
static void runTo(struct GB* gb, int to) {
	struct GBDots* d = &gb->dots;
	bool const draw = drawn(gb);
	while (d->at < to && d->x < GB_WIDTH) {
		dot(gb, d, draw);
	}
}

static void start(struct GB* gb) {
	const struct GBPpu* ppu = &gb->ppu;
	struct GBDots* d = &gb->dots;
	memset(d, 0, sizeof(*d));
	d->active = true;
	d->x = -16;
	// The queue starts with a tile's worth of pixels that are never seen.
	d->count = 8;
	d->lcdc = ppu->lcdc;
	d->objectsOn = d->lcdc & LCDC_OBJ;
	d->scx = ppu->scx;
	d->scy = ppu->scy;
	d->wx = ppu->wx;
	d->bgp = ppu->bgp;
	d->obp0 = ppu->obp0;
	d->obp1 = ppu->obp1;
	d->windowLine = ppu->windowLine;
	d->windowSeen = ppu->windowSeen;
	// The first tile is fetched twice, the first time for nothing; its second byte is the last one read.
	if (!(d->lcdc & LCDC_TILES)) {
		struct GBDots before = *d;
		before.at = -1;
		while (before.step < 5) {
			fetch(gb, &before);
		}
		d->lastHigh = before.high;
	}
}

// A line that is window from its start: on the original, WX 166 is only met as a line ends.
void gbDotsWindow(struct GB* gb) {
	start(gb);
	startWindow(gb, &gb->dots);
	// Its first tile goes by off the left edge.
	gb->dots.windowTile = 1;
	gb->dots.count = 8;
	gb->dots.windowKept = 0;
}

// The dot the line ends at, should nothing more be written.
int gbDotsEnd(const struct GB* gb, unsigned* early) {
	struct GBDots d = gb->dots;
	int edge = 0;
	while (d.x < GB_WIDTH && d.at < MOST_DOTS) {
		if (d.x == GB_WIDTH - 1 && !edge) {
			edge = d.at + 1;
		}
		dot((struct GB*) gb, &d, false);
	}
	*early = edge ? d.at - edge : 0;
	return d.at;
}

// A register is about to be written while mode 3 draws.
void gbDotsWrite(struct GB* gb, uint8_t reg, uint8_t value) {
	struct GBDots* d = &gb->dots;
	if (!d->active) {
		start(gb);
	}
	int const now = gbSince(gb->now, gb->ppu.drawStart);
	bool const color = gbColor(gb);
	// Where each write reaches the drawing: on the original, a dot sooner for most; on a Color, a dot
	// later for what the fetcher reads. (Worked out from the photos, which are all at normal speed. At
	// double speed it's at the write itself, as SameBoy has it.)
	int const lcd = now - 1, fetched = now + (color ? !gb->doubleSpeed : -1);
	switch (reg) {
	case 0x40: {
		if (color) {
			runTo(gb, fetched - 1);
			if ((d->lcdc ^ value) & LCDC_TILES) {
				d->tilesAt = d->at + 1;
			}
			uint8_t const off = value & (~LCDC_WINDOW | d->lcdc);
			d->lcdc = (d->lcdc & ~LCDC_TILES) | (value & LCDC_TILES);
			runTo(gb, fetched);
			// The window goes on a dot later.
			d->lcdc = off;
			runTo(gb, fetched + 1);
			d->lcdc = value;
			break;
		}
		runTo(gb, fetched);
		uint8_t const was = d->lcdc, shown = LCDC_BG | LCDC_OBJ;
		d->objectsOn = value & LCDC_OBJ;
		d->windowCut |= (was ^ value) & LCDC_WINDOW;
		// The LCD has the background and object bits a dot later than the fetcher, but for the line's first
		// pixel; the window goes on a dot later too, but off at once.
		d->lcdc = d->x ? (value & ~shown) | (was & shown) : value;
		d->lcdc &= ~LCDC_WINDOW | was;
		d->windowHeld = was & LCDC_WINDOW;
		runTo(gb, now);
		d->windowHeld = false;
		d->lcdc = value;
		break;
	}
	case 0x42:
		runTo(gb, fetched);
		d->scy = value;
		break;
	case 0x43:
		runTo(gb, fetched);
		// The original compares the fine scroll with the old value for a dot more, but for the first dot.
		d->fineWas = d->scx;
		d->fineAt = color || !d->at ? 0 : d->at + 1;
		d->scx = value;
		break;
	case 0x47:
	case 0x48:
	case 0x49: {
		uint8_t* const palette = reg == 0x47 ? &d->bgp : reg == 0x48 ? &d->obp0 : &d->obp1;
		runTo(gb, lcd);
		if (!color) {
			// On the original, the dot of the write sees both values together.
			*palette |= value;
			runTo(gb, now);
		}
		*palette = value;
		break;
	}
	case 0x4A:
		// gbPpuWrite has whether it's the window's line, from here on.
		runTo(gb, now + (color && !gb->doubleSpeed ? 6 : 2));
		break;
	case 0x4B:
		runTo(gb, now + (color && !gb->doubleSpeed ? 2 : 1));
		d->wx = value;
		break;
	default:
		break;
	}
}

// Mode 3 ends: what's left of the line.
void gbDotsFinish(struct GB* gb) {
	runTo(gb, MOST_DOTS);
	gb->ppu.windowLine = gb->dots.windowLine;
	gb->dots.active = false;
}

// A state taken partway through such a line (consoles on a link, or in a Super Nintendo, run in parts of a
// frame) keeps it in the frame's next line, which is drawn over before anything looks at it, or isn't used
// while the frontend has its own picture. So states are as long as they were, and one from before this,
// which hasn't the mark there (no pixel has its top bit set), goes on with the line drawn whole.
#define DOTS_MARK 0xD075D075u
_Static_assert(sizeof(uint32_t) + sizeof(struct GBDots) <= sizeof(((struct GB*) 0)->frame[0]), "room for it");

static size_t savedAt(const struct GB* gb) {
	return offsetof(struct GB, frame) + (gb->ppu.line + 1) % GB_HEIGHT * sizeof(gb->frame[0]);
}

void gbDotsSave(const struct GB* gb, void* data) {
	uint8_t* const to = (uint8_t*) data + savedAt(gb);
	uint32_t mark;
	memcpy(&mark, to, sizeof(mark));
	if (gb->dots.active) {
		mark = DOTS_MARK;
		memcpy(to + sizeof(mark), &gb->dots, sizeof(gb->dots));
	} else if (mark == DOTS_MARK) {
		mark = 0;
	}
	memcpy(to, &mark, sizeof(mark));
}

// Every value as the drawing can use it, whatever the state holds: indices within their tables, bools 0 or 1.
void gbDotsLoaded(struct GB* gb) {
	struct GBDots* d = &gb->dots;
	uint8_t* const from = (uint8_t*) gb + savedAt(gb);
	uint32_t mark;
	memcpy(&mark, from, sizeof(mark));
	d->active = false;
	if (mark != DOTS_MARK) {
		return;
	}
	uint8_t bytes[sizeof(*d)];
	memcpy(bytes, from + sizeof(mark), sizeof(bytes));
	memset(from, 0, sizeof(mark) + sizeof(bytes));
	static const uint8_t bools[] = {
		offsetof(struct GBDots, active), offsetof(struct GBDots, objectsOn), offsetof(struct GBDots, leftSeen),
		offsetof(struct GBDots, window), offsetof(struct GBDots, windowSeen), offsetof(struct GBDots, windowCut),
		offsetof(struct GBDots, windowHeld),
	};
	for (size_t i = 0; i < sizeof(bools); ++i) {
		bytes[bools[i]] = bytes[bools[i]] != 0;
	}
	memcpy(d, bytes, sizeof(*d));
	d->at = d->at < 0 || d->at > MOST_DOTS ? 0 : d->at;
	d->x = d->x < -16 || d->x > GB_WIDTH ? GB_WIDTH : d->x;
	d->fine &= 7;
	d->step &= 7;
	d->row &= 7;
	d->count = d->count > 8 ? 8 : d->count;
	d->windowKept = (d->windowKept & 0xF) > 8 || !(d->windowKept & 0x80) ? 0 : d->windowKept;
	d->keptTile[2] &= 7;
	d->objectAt &= 7;
	d->object = d->object > 9 ? 0 : d->object;
	d->waiting = d->waiting > OBJ_DOTS + 1 ? 0 : d->waiting;
	d->hold = d->hold > 5 ? 5 : d->hold;
	for (int i = 0; i < 8; ++i) {
		d->objects[i] = d->objects[i] >> 2 > 9 ? 0 : d->objects[i];
	}
}
