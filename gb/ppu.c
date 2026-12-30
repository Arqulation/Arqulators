/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.
 *
 * The STAT logic and the line timing follow SameBoy (Copyright (c) Lior Halphon), under the Expat (MIT) license:
 * see LICENSES/SameBoy.txt. */
#include "dots.h"
#include "gb.h"

#include <stddef.h>
#include <string.h>

// The PPU (Pan Docs, "Rendering" and "STAT"). A line is 456 dots: OAM scan (mode 2) for 80, drawing
// (mode 3) for 172 dots or more, then H-blank (mode 0); lines 144 to 153 are V-blank (mode 1). The
// PPU moves from step to step by an event, and draws a whole line where mode 3 ends.
//
// When within a line LY, STAT's mode and the LY=LYC comparison change, and when the STAT interrupt
// line sees them, follow SameBoy's PPU (Lior Halphon, MIT; Core/display.c), which measured them.

enum {
	// Lines 0 to 143.
	STEP_OAM_WRITE,
	STEP_LY,
	STEP_OAM,
	STEP_OAM_LATE,
	STEP_MODE3,
	STEP_DRAW,
	STEP_MODE0,
	STEP_HBLANK_INT,
	STEP_PRE_OAM,
	STEP_LINE_END,
	// The first line after the LCD is switched on.
	STEP_FIRST,
	STEP_FIRST_OAM_WRITE,
	STEP_FIRST_MODE3,
	STEP_FIRST_VRAM,
	// Lines 144 to 152.
	STEP_V_START,
	STEP_V_LY,
	STEP_V_COMPARE,
	STEP_V_BLANK,
	// Line 153.
	STEP_L153_LY,
	STEP_L153_ZERO,
	STEP_L153_LYC0,
	STEP_L153_COMPARE,
	// Mode 0's interrupt before mode 3's end (after the rest, so that old states keep their numbers).
	STEP_EARLY_INT,
};

enum {
	LCDC_BG = 0x01,
	LCDC_OBJ = 0x02,
	LCDC_TALL = 0x04,
	LCDC_BG_MAP = 0x08,
	LCDC_TILES = 0x10,
	LCDC_WINDOW = 0x20,
	LCDC_WINDOW_MAP = 0x40,
	LCDC_ON = 0x80,
};

enum { SCANNED = 0xC0 };

// The objects on the line, in OAM order, at most ten: those the scan passes before object to, by the height now.
static void scanObjects(struct GB* gb, int to) {
	struct GBPpu* ppu = &gb->ppu;
	int const from = ppu->scanned >= SCANNED ? ppu->scanned - SCANNED : 0;
	int count = from ? ppu->objectCount : 0;
	uint64_t found = gbFindObjects(gb->oam, ppu->line, ppu->lcdc & LCDC_TALL ? 16 : 8);
	found &= ((1ull << to) - 1) & ~((1ull << from) - 1);
	for (; found && count < 10; found &= found - 1) {
		ppu->objects[count++] = __builtin_ctzll(found);
	}
	ppu->objectCount = count;
	ppu->scanned = SCANNED + to;
}

static void findObjects(struct GB* gb) {
	scanObjects(gb, 40);
	gb->ppu.scanned = 0;
}

// The window shows from the line where WY matches LY with the window on, for the rest of the frame
// (SameBoy's wy_check): checked as each line's OAM scan starts, and when WY or LCDC is written.
static void checkWindow(struct GB* gb) {
	struct GBPpu* ppu = &gb->ppu;
	if (!(ppu->lcdc & LCDC_ON) || !(ppu->lcdc & LCDC_WINDOW)) {
		return;
	}
	int line = (!gbColor(gb) || gb->doubleSpeed) && ppu->lyCompare >= 0 ? ppu->lyCompare : ppu->line;
	if (ppu->wy == line) {
		ppu->windowSeen = true;
	}
}

static bool windowOnLine(const struct GB* gb) {
	const struct GBPpu* ppu = &gb->ppu;
	return (ppu->lcdc & LCDC_WINDOW) && (gb->cgbMode || (ppu->lcdc & LCDC_BG)) && ppu->windowSeen && ppu->wx <= 166;
}

// The window is fetched, and mode 3 waits for it, even where it isn't shown (the original's background
// off): up to WX 165 on the original, 166 on the Color.
static bool windowWaits(const struct GB* gb) {
	const struct GBPpu* ppu = &gb->ppu;
	return (ppu->lcdc & LCDC_WINDOW) && ppu->windowSeen && ppu->wx <= (gbColor(gb) ? 166 : 165);
}

// Where mode 3 waits on the line, and for how long: for the window's fetch (6 dots), and each object's
// (Pan Docs, "Mode 3 length"). at[] holds the pixel the LCD waits before, below 0 off the left edge; returns
// how many waits, the window's first.
static int lineWaits(const struct GB* gb, int at[11], unsigned dots[11]) {
	const struct GBPpu* ppu = &gb->ppu;
	int n = 0;
	// The window's 6 dots, and one more at WX 0 with a fine scroll (AGE's stat-mode-window tests).
	bool window = windowWaits(gb);
	if (window) {
		at[n] = ppu->wx - 7;
		dots[n++] = 6 + (!ppu->wx && ppu->fineScroll);
	}
	if (!(ppu->lcdc & LCDC_OBJ) && !gbColor(gb)) {
		return n;
	}
	// The objects are reached from left to right: the first in a background tile waits for its fetch.
	uint8_t xs[10];
	int count = ppu->objectCount;
	for (int i = 0; i < count; ++i) {
		uint8_t x = gb->oam[ppu->objects[i] * 4 + 1];
		int j = i;
		for (; j > 0 && xs[j - 1] > x; --j) {
			xs[j] = xs[j - 1];
		}
		xs[j] = x;
	}
	// Background tiles 0-31, the window's from 32.
	bool tileSeen[64] = { false }, leftSeen = false;
	for (int i = 0; i < count; ++i) {
		int x = xs[i];
		if (x >= 168) {
			continue;
		}
		// Wholly off the left edge: the first waits 5 dots for the fetch, as if at its tile's start,
		// which then has no wait for the objects after it.
		if (x == 0) {
			at[n] = -8;
			dots[n++] = leftSeen ? 6 : 11;
			leftSeen = true;
			tileSeen[((ppu->fineScroll - 8) >> 3) & 31] = true;
			continue;
		}
		bool inWindow = window && x - 1 >= ppu->wx;
		int pixel = inWindow ? x - 1 - ppu->wx : x - 8 + ppu->fineScroll;
		int tile = inWindow ? 32 + (pixel >> 3) : (pixel >> 3) & 31;
		unsigned wait = 6;
		if (!tileSeen[tile]) {
			tileSeen[tile] = true;
			int right = 7 - (pixel & 7) - 2;
			if (right > 0) {
				wait += right;
			}
		}
		at[n] = x - 8;
		dots[n++] = wait;
	}
	return n;
}

// How long mode 3 lasts: 172 dots, the fine scroll's, and the waits, early of them at the last pixel.
static unsigned drawLength(struct GB* gb, unsigned* early) {
	findObjects(gb);
	int at[11];
	unsigned dots[11];
	unsigned length = 172 + gb->ppu.fineScroll;
	*early = 0;
	for (int i = lineWaits(gb, at, dots); i--;) {
		length += dots[i];
		*early += at[i] == GB_WIDTH - 1 ? dots[i] : 0;
	}
	return length;
}

// A background tile's address in VRAM. LCDC bit 4 off makes the tile number signed from 0x1000,
// which is the number with its top bit flipped from 0x800: tileFlip is 0 or 0x80, for the line.
static inline uint16_t tileAt(unsigned tileFlip, uint8_t tile) {
	return (uint16_t) (((tile ^ tileFlip) << 4) + (tileFlip << 4));
}

static inline unsigned tileFlipOf(const struct GBPpu* ppu) {
	return ppu->lcdc & LCDC_TILES ? 0 : 0x80;
}

// A tile row's two bytes to eight colour indices, a byte each, leftmost first.
static uint64_t spread[256];

static void initSpread(void) {
	if (spread[1]) {
		return;
	}
	for (int b = 0; b < 256; ++b) {
		uint64_t v = 0;
		for (int i = 0; i < 8; ++i) {
			v |= (uint64_t) (b >> (7 - i) & 1) << (i * 8);
		}
		spread[b] = v;
	}
}

static inline uint64_t tileRow(const struct GB* gb, uint16_t address) {
	return spread[gb->vram[address]] | spread[gb->vram[address + 1]] << 1;
}

// A line's 21 tiles of pixels, from the first tile's left edge, to out[0] to out[GB_WIDTH - 1] with the
// first skip (the fine scroll) left off: the tiles wholly on the line straight there, the two at its
// edges through a tile's room, so nothing outside the line is written. info gets every tile's.
static void expandLine(uint32_t* out, uint8_t* info, const uint64_t* pixels, const uint32_t* const* colors, const uint8_t* front, unsigned skip) {
	uint32_t edge[8];
	gbExpandTiles(edge, info, pixels, colors, front, 1);
	memcpy(out, edge + skip, (8 - skip) * sizeof(uint32_t));
	gbExpandTiles(out + 8 - skip, info + 8, pixels + 1, colors + 1, front + 1, 19);
	if (skip) {
		gbExpandTiles(edge, info + 160, pixels + 20, colors + 20, front + 20, 1);
		memcpy(out + 160 - skip, edge, skip * sizeof(uint32_t));
	}
}

// Draws the line whole: background and window a tile at a time, then the objects.
static inline __attribute__((always_inline)) void drawLineDmg(struct GB* gb, uint16_t* out, uint32_t* video) {
	struct GBPpu* ppu = &gb->ppu;
	int y = ppu->line;
	// A Super Game Boy takes the lines of the first frame after the LCD is switched on, which the LCD
	// doesn't show.
	if (y >= GB_HEIGHT || (ppu->hiddenFrame && !gb->sgbLine)) {
		return;
	}
	initSpread();
	// Each pixel's colour index, from the first tile's left edge; index is the line's own.
	uint8_t row[21 * 8];
	uint8_t* const index = row + ppu->fineScroll;
	unsigned const tileFlip = tileFlipOf(ppu);
	// Taken first: the byte stores below could otherwise be rereading it.
	bool const hideWindow = gb->layersHidden & GB_LAYER_WINDOW;
	if (ppu->lcdc & LCDC_BG) {
		uint16_t map = (ppu->lcdc & LCDC_BG_MAP ? 0x1C00 : 0x1800) + ((ppu->scy + y) & 0xFF) / 8 * 32;
		unsigned fineY = (ppu->scy + y) & 7;
		unsigned column = ppu->scx >> 3;
		for (int t = 0; t < 21; ++t) {
			uint8_t tile = gb->vram[map + ((column + t) & 31)];
			uint64_t pixels = tileRow(gb, tileAt(tileFlip, tile) + fineY * 2);
			memcpy(&row[t * 8], &pixels, 8);
		}
		// Layer Selection: a hidden background is colour 0; a hidden window isn't drawn, though its
		// line still counts.
		if (gb->layersHidden & GB_LAYER_BG) {
			memset(index, 0, GB_WIDTH);
		}
		if (windowOnLine(gb)) {
			uint16_t wmap = (ppu->lcdc & LCDC_WINDOW_MAP ? 0x1C00 : 0x1800) + ppu->windowLine / 8 * 32;
			unsigned wfine = ppu->windowLine & 7;
			int start = ppu->wx - 7;
			int first = start < 0 ? 0 : start;
			// The window's tiles from its first one on the line, then copied in from where it starts.
			int firstTile = (first - start) / 8;
			uint8_t window[21 * 8];
			int tiles = 0;
			for (int t = firstTile; !hideWindow && t * 8 + start < GB_WIDTH; ++t, ++tiles) {
				uint8_t tile = gb->vram[wmap + t];
				uint64_t pixels = tileRow(gb, tileAt(tileFlip, tile) + wfine * 2);
				memcpy(&window[tiles * 8], &pixels, 8);
			}
			if (tiles) {
				memcpy(&index[first], &window[first - (firstTile * 8 + start)], GB_WIDTH - first);
			}
			++ppu->windowLine;
		}
	} else {
		memset(index, 0, GB_WIDTH);
	}
	// With a frontend's picture, its colors go there; otherwise the shades go to the frame.
	if (video) {
		uint32_t lut[4];
		for (int i = 0; i < 4; ++i) {
			lut[i] = gb->videoColors[ppu->bgp >> (i * 2) & 3];
		}
		gbShadeLine(video, index, lut, GB_WIDTH);
	} else {
		uint16_t lut[4] = { ppu->bgp & 3, ppu->bgp >> 2 & 3, ppu->bgp >> 4 & 3, ppu->bgp >> 6 & 3 };
		for (int x = 0; x < GB_WIDTH; ++x) {
			out[x] = lut[index[x]];
		}
	}
	if (!(ppu->lcdc & LCDC_OBJ) || (gb->layersHidden & GB_LAYER_OBJ)) {
		return;
	}
	int height = ppu->lcdc & LCDC_TALL ? 16 : 8;
	// Which object owns each pixel: the one with the smallest X, then the first in OAM.
	uint8_t ownerX[GB_WIDTH];
	memset(ownerX, 0xFF, sizeof(ownerX));
	for (int i = 0; i < ppu->objectCount; ++i) {
		const uint8_t* object = &gb->oam[ppu->objects[i] * 4];
		int left = object[1] - 8;
		if (left <= -8 || left >= GB_WIDTH) {
			continue;
		}
		uint8_t flags = object[3];
		int line = y - (object[0] - 16);
		if (line & ~15) {
			// A DMA has moved it off the line since the scan.
			continue;
		}
		line &= height - 1;
		if (flags & 0x40) {
			line = height - 1 - line;
		}
		uint8_t tile = height == 16 ? object[2] & 0xFE : object[2];
		// Within VRAM: the object was found on this line, but OAM (by DMA) or LCDC's height may have
		// changed since, or a state given any objects, leaving the row outside it.
		uint64_t pixels = tileRow(gb, (tile * 16 + line * 2) & 0x1FFE);
		uint8_t colors[8];
		memcpy(colors, &pixels, 8);
		uint8_t palette = flags & 0x10 ? ppu->obp1 : ppu->obp0;
		for (int px = 0; px < 8; ++px) {
			int x = left + px;
			if (x < 0 || x >= GB_WIDTH || ownerX[x] <= object[1]) {
				continue;
			}
			int color = colors[flags & 0x20 ? 7 - px : px];
			if (!color) {
				continue;
			}
			ownerX[x] = object[1];
			if ((flags & 0x80) && index[x]) {
				continue;
			}
			if (video) {
				video[x] = gb->videoColors[palette >> (color * 2) & 3];
			} else {
				out[x] = palette >> (color * 2) & 3;
			}
		}
	}
}

// A tile row's eight colour indices, flipped left to right if asked.
static inline uint64_t flipRow(uint64_t pixels, bool flip) {
	return flip ? __builtin_bswap64(pixels) : pixels;
}

// The Game Boy Color's line. A Color game: tiles with attributes (palette, VRAM bank, flips, priority
// over objects) and colour palettes; LCDC bit 0 only takes the background's priority away. An
// original Game Boy game on a Color: drawn as on the original, its shades through the colour
// palettes the boot ROM left.
// A palette entry as the frame stores it: 15-bit RGB, or the frontend's colour.
static inline uint32_t paletteColor(const struct GB* gb, const uint8_t* palettes, unsigned entry) {
	uint16_t rgb = palettes[entry * 2] | (palettes[entry * 2 + 1] & 0x7F) << 8;
	return gb->video && gb->videoTable ? gb->videoTable[rgb] : rgb;
}

// Eight palettes' colours for a line: a Color game's own, or for an original Game Boy game palette 0
// (or 0 and 1 for objects) through its BGP, OBP0 and OBP1 shades.
static void lineColors(const struct GB* gb, const uint8_t* palettes, int count, const uint8_t* shades, uint32_t colors[8][4]) {
	// With no boot ROM to choose colors, the frontend's shades.
	bool const own = shades && gb->cgb.compatShades && gb->video;
	for (int p = 0; p < count; ++p) {
		for (int i = 0; i < 4; ++i) {
			unsigned shade = shades ? shades[p] >> (i * 2) & 3 : (unsigned) i;
			colors[p][i] = own ? gb->videoColors[shade] : paletteColor(gb, palettes, p * 4 + shade);
		}
	}
}

static inline __attribute__((always_inline)) void drawLineCgb(struct GB* gb, uint16_t* frameLine, uint32_t* videoLine) {
	struct GBPpu* ppu = &gb->ppu;
	struct GBCgb* cgb = &gb->cgb;
	int y = ppu->line;
	if (y >= GB_HEIGHT || ppu->hiddenFrame) {
		return;
	}
	initSpread();
	bool const color = gb->cgbMode;
	// Each pixel's colour: in the frontend's picture when there is one, else here for the frame. And
	// from the first tile's left edge, its colour index with bit 2 set where the tile is in front of
	// objects.
	uint32_t line[GB_WIDTH];
	bool const direct = gb->video && gb->videoTable;
	uint32_t* const out = direct ? videoLine : line;
	uint8_t info[21 * 8];
	unsigned const o = ppu->fineScroll;
	unsigned const tileFlip = tileFlipOf(ppu);
	// A Color game's palettes change rarely: built once until they do. An original game's go through
	// BGP, OBP0 and OBP1, which change often, so they're built for each line.
	uint32_t compatBg[8][4];
	uint8_t const bgShades[1] = { ppu->bgp };
	if (color && !gb->colorsBuilt) {
		lineColors(gb, cgb->bgPalette, 8, NULL, gb->bgColors);
		lineColors(gb, cgb->objPalette, 8, NULL, gb->objColors);
		gb->colorsBuilt = true;
	} else if (!color) {
		lineColors(gb, cgb->bgPalette, 1, bgShades, compatBg);
	}
	uint32_t (*const bg)[4] = color ? gb->bgColors : compatBg;
	bool const hideBg = gb->layersHidden & GB_LAYER_BG, hideWindow = gb->layersHidden & GB_LAYER_WINDOW;
	if (color || (ppu->lcdc & LCDC_BG)) {
		uint16_t map = (ppu->lcdc & LCDC_BG_MAP ? 0x1C00 : 0x1800) + ((ppu->scy + y) & 0xFF) / 8 * 32;
		unsigned fineY = (ppu->scy + y) & 7;
		unsigned column = ppu->scx >> 3;
		uint64_t pixels[21];
		const uint32_t* colors[21];
		uint8_t front[21];
		for (int t = 0; t < 21; ++t) {
			uint16_t at = map + ((column + t) & 31);
			uint8_t tile = gb->vram[at];
			uint8_t a = color ? gb->vram[0x2000 + at] : 0;
			unsigned row = a & 0x40 ? 7 - fineY : fineY;
			pixels[t] = flipRow(tileRow(gb, (a & 0x08 ? 0x2000 : 0) + tileAt(tileFlip, tile) + row * 2), a & 0x20);
			colors[t] = bg[a & 7];
			front[t] = a & 0x80 ? 4 : 0;
		}
		expandLine(out, info, pixels, colors, front, o);
		// Layer Selection: a hidden background is colour 0 of each tile's palette, drawn over
		// afterwards so the loop above stays as it is.
		for (int x = 0; hideBg && x < GB_WIDTH; ++x) {
			uint8_t a = color ? gb->vram[0x2000 + map + ((column + (o + x) / 8) & 31)] : 0;
			out[x] = bg[a & 7][0];
			info[o + x] = a & 0x80 ? 4 : 0;
		}
		if (windowOnLine(gb)) {
			uint16_t wmap = (ppu->lcdc & LCDC_WINDOW_MAP ? 0x1C00 : 0x1800) + ppu->windowLine / 8 * 32;
			unsigned wfine = ppu->windowLine & 7;
			int start = ppu->wx - 7;
			int first = start < 0 ? 0 : start;
			// The window's tiles from its first one on screen, drawn apart and copied in from where
			// it starts.
			int firstTile = (first - start) / 8;
			int tiles = 0;
			uint64_t pixels[21];
			const uint32_t* colors[21];
			uint8_t front[21];
			for (int t = firstTile; !hideWindow && t * 8 + start < GB_WIDTH; ++t, ++tiles) {
				uint8_t tile = gb->vram[wmap + t];
				uint8_t a = color ? gb->vram[0x2000 + wmap + t] : 0;
				unsigned row = a & 0x40 ? 7 - wfine : wfine;
				pixels[tiles] = flipRow(tileRow(gb, (a & 0x08 ? 0x2000 : 0) + tileAt(tileFlip, tile) + row * 2), a & 0x20);
				colors[tiles] = bg[a & 7];
				front[tiles] = a & 0x80 ? 4 : 0;
			}
			if (tiles) {
				uint32_t windowLine[21 * 8];
				uint8_t windowInfo[21 * 8];
				gbExpandTiles(windowLine, windowInfo, pixels, colors, front, tiles);
				int from = first - (firstTile * 8 + start);
				memcpy(&out[first], &windowLine[from], (GB_WIDTH - first) * sizeof(uint32_t));
				memcpy(&info[o + first], &windowInfo[from], GB_WIDTH - first);
			}
			++ppu->windowLine;
		}
	} else {
		for (int x = 0; x < GB_WIDTH; ++x) {
			out[x] = bg[0][0];
			info[o + x] = 0;
		}
	}
	if ((ppu->lcdc & LCDC_OBJ) && ppu->objectCount && !(gb->layersHidden & GB_LAYER_OBJ)) {
		uint32_t compatObj[8][4];
		uint8_t const objShades[2] = { ppu->obp0, ppu->obp1 };
		if (!color) {
			lineColors(gb, cgb->objPalette, 2, objShades, compatObj);
		}
		uint32_t (*const obj)[4] = color ? gb->objColors : compatObj;
		int height = ppu->lcdc & LCDC_TALL ? 16 : 8;
		// Which object has each pixel: by OAM position in a Color game (unless OPRI says by X), else
		// the smallest X, then the first in OAM.
		bool byPosition = color && !(cgb->opri & 1);
		uint8_t ownerX[GB_WIDTH];
		bool taken[GB_WIDTH];
		memset(ownerX, 0xFF, sizeof(ownerX));
		memset(taken, 0, sizeof(taken));
		for (int i = 0; i < ppu->objectCount; ++i) {
			const uint8_t* object = &gb->oam[ppu->objects[i] * 4];
			int left = object[1] - 8;
			if (left <= -8 || left >= GB_WIDTH) {
				continue;
			}
			uint8_t flags = object[3];
			int row = y - (object[0] - 16);
			if (row & ~15) {
				continue;
			}
			row &= height - 1;
			if (flags & 0x40) {
				row = height - 1 - row;
			}
			uint8_t tile = height == 16 ? object[2] & 0xFE : object[2];
			uint16_t bank = color && (flags & 0x08) ? 0x2000 : 0;
			// Within the bank, as on the original.
			uint64_t pixels = flipRow(tileRow(gb, bank + ((tile * 16 + row * 2) & 0x1FFE)), flags & 0x20);
			uint8_t indices[8];
			memcpy(indices, &pixels, 8);
			const uint32_t* colors = obj[color ? flags & 7 : flags >> 4 & 1];
			for (int px = 0; px < 8; ++px) {
				int x = left + px;
				if (x < 0 || x >= GB_WIDTH || (byPosition ? taken[x] : ownerX[x] <= object[1])) {
					continue;
				}
				int c = indices[px];
				if (!c) {
					continue;
				}
				taken[x] = true;
				ownerX[x] = object[1];
				// Behind the background's colours 1 to 3: by the object's flag, or the tile's in a
				// Color game; LCDC bit 0 off in a Color game puts objects in front regardless.
				uint8_t under = info[o + x];
				bool behind = (under & 3) && ((flags & 0x80) || (under & 4));
				if (behind && !(color && !(ppu->lcdc & LCDC_BG))) {
					continue;
				}
				out[x] = colors[c];
			}
		}
	}
	if (!direct) {
		for (int x = 0; x < GB_WIDTH; ++x) {
			frameLine[x] = line[x];
		}
	}
}

// Mode 3 ends: the line, or what's left of one being drawn dot by dot.
static void drawLine(struct GB* gb) {
	struct GBPpu* ppu = &gb->ppu;
	if (gb->dots.active) {
		gbDotsFinish(gb);
		return;
	}
	int const y = ppu->line;
	// A frame no one will see (Frame Skip, a frame run again): only the window's line count moves.
	if (gb->noDraw) {
		if (y < GB_HEIGHT && !ppu->hiddenFrame && windowOnLine(gb)) {
			++ppu->windowLine;
		}
		return;
	}
	if (y >= GB_HEIGHT) {
		return;
	}
	uint32_t* const video = gb->video ? gb->video + y * GB_WIDTH : NULL;
	if (gbColor(gb)) {
		drawLineCgb(gb, gb->frame[y], video);
	} else {
		drawLineDmg(gb, gb->frame[y], video);
	}
}

// SameBoy's GB_STAT_update: the coincidence bit and the STAT interrupt line, from the comparison
// LY and the mode the interrupt goes by.
static void updateStat(struct GB* gb) {
	struct GBPpu* ppu = &gb->ppu;
	if (!(ppu->lcdc & LCDC_ON)) {
		return;
	}
	if (gb->dma.active && ppu->mode == 2) {
		ppu->mode = 0;
	}
	bool single = !gbColor(gb) || !gb->doubleSpeed;
	if (ppu->lyCompare >= 0 || single) {
		if (ppu->lyCompare == ppu->lyc) {
			ppu->lycLine = true;
			ppu->coincidence = true;
		} else {
			if (ppu->lyCompare >= 0) {
				ppu->lycLine = false;
			}
			ppu->coincidence = false;
		}
	}
	bool line;
	switch (ppu->modeForInterrupt) {
	case 0:
		line = ppu->stat & 0x08;
		break;
	case 1:
		line = ppu->stat & 0x10;
		break;
	case 2:
		line = ppu->stat & 0x20;
		break;
	default:
		line = false;
		break;
	}
	if ((ppu->stat & 0x40) && ppu->lycLine) {
		line = true;
	}
	if (line && !ppu->statLine) {
		gbRequest(gb, GB_IRQ_STAT);
	}
	ppu->statLine = line;
}

// A Color half a dot late after its return to normal speed (gbStop): its times are counted a whole dot late,
// as its interrupts and LY are, but STAT's mode 0 comes as if it weren't late at all.
static bool halfLate(const struct GB* gb) {
	return gbColor(gb) && gb->ppu.carried;
}

// How many dots STEP_MODE0 comes sooner for that. (At double speed it is in time as it is: STAT otherwise
// waits for STEP_HBLANK_INT then.)
static unsigned sooner(const struct GB* gb) {
	return halfLate(gb) && !gb->doubleSpeed;
}

static void next(struct GB* gb, int step, uint32_t at) {
	struct GBPpu* ppu = &gb->ppu;
	ppu->step = step;
	ppu->nextAt = at;
}

// A new line starts, at time start.
static void beginLine(struct GB* gb, uint32_t start) {
	struct GBPpu* ppu = &gb->ppu;
	ppu->lineStart = start;
	ppu->lineEnd = start + GB_LINE_DOTS;
	if (ppu->line < GB_HEIGHT) {
		bool cgb = gbColor(gb);
		ppu->oamWriteBlocked = cgb && !gb->doubleSpeed;
		next(gb, STEP_OAM_WRITE, start + 2);
	} else {
		ppu->lyCompare = -1;
		updateStat(gb);
		next(gb, ppu->line == GB_LINES - 1 ? STEP_L153_LY : STEP_V_LY, start + 2);
	}
}

// Mode 3 is to end at time end. Its last early dots are waits at the last pixel, for a window at WX 166 or
// objects at X 167, and mode 0's interrupt doesn't wait for them (Gambatte's m2int_wxA6 and 10xposA7 tests).
static void endDrawing(struct GB* gb, uint32_t end, unsigned early) {
	struct GBPpu* ppu = &gb->ppu;
	ppu->mode3Length = gbSince(end, ppu->drawStart) + 5;
	uint32_t const at = end + 1 - early;
	if (early > 1 && ppu->modeForInterrupt) {
		next(gb, STEP_EARLY_INT, at);
	} else {
		next(gb, STEP_MODE0, end - sooner(gb));
	}
}

// Mode 3 has begun to fetch: the line is drawn as a whole where it ends.
static void startDrawing(struct GB* gb, uint32_t at) {
	struct GBPpu* ppu = &gb->ppu;
	gb->dots.active = false;
	ppu->drawStart = at;
	ppu->fineScroll = ppu->scx & 7;
	unsigned early;
	uint32_t end = at + drawLength(gb, &early) - 5;
	if (!gbColor(gb) && ppu->carried) {
		ppu->carried = false;
		if (ppu->lcdc & LCDC_WINDOW) {
			gbDotsWindow(gb);
			end = at + gbDotsEnd(gb, &early) - 1;
		}
	}
	endDrawing(gb, end, early);
}

// Whether the Color's palettes are out of the CPU's reach: from 3 dots into mode 3, 2 at double speed or on
// the first line after the LCD is switched on, until 4 dots after its end, 3 at double speed (SameBoy;
// Gambatte's cgbpal_m3 tests).
bool gbPpuPalettesLocked(const struct GB* gb) {
	const struct GBPpu* ppu = &gb->ppu;
	if (!(ppu->lcdc & LCDC_ON)) {
		return false;
	}
	if (ppu->mode == 3) {
		int const left = gbSince(ppu->nextAt, gb->now);
		return ppu->step == STEP_DRAW ? left <= (gb->doubleSpeed ? 3 + halfLate(gb) : 2) : ppu->step == STEP_FIRST_VRAM ? left <= 3 : true;
	}
	int const since = gbSince(gb->now, ppu->drawStart + ppu->mode3Length - 5);
	return ppu->mode == 0 && ppu->line < GB_HEIGHT && since >= 0 && since < (gb->doubleSpeed ? 3 : 4);
}

// Runs the step due now.
static void advance(struct GB* gb) {
	struct GBPpu* ppu = &gb->ppu;
	bool single = !gbColor(gb) || !gb->doubleSpeed;
	switch (ppu->step) {
	case STEP_OAM_WRITE:
		ppu->oamWriteBlocked = gbColor(gb);
		next(gb, STEP_LY, ppu->lineStart + 3);
		break;
	case STEP_LY:
		ppu->oamReadBlocked = true;
		ppu->ly = ppu->line;
		ppu->lyCompare = ppu->line ? -1 : 0;
		if (ppu->line) {
			ppu->modeForInterrupt = 2;
			ppu->mode = 0;
		} else if (!gbColor(gb)) {
			ppu->mode = 0;
		}
		updateStat(gb);
		next(gb, STEP_OAM, ppu->lineStart + 4);
		break;
	case STEP_OAM:
		ppu->oamReadBlocked = true;
		ppu->oamWriteBlocked = true;
		ppu->mode = 2;
		ppu->modeForInterrupt = 2;
		ppu->lyCompare = ppu->line;
		checkWindow(gb);
		updateStat(gb);
		ppu->modeForInterrupt = -1;
		updateStat(gb);
		next(gb, STEP_OAM_LATE, ppu->lineStart + 80);
		break;
	case STEP_OAM_LATE:
		// Near the scan's end, VRAM writes open for a moment, and reads close on the original.
		ppu->vramReadBlocked = !gbColor(gb);
		ppu->vramWriteBlocked = false;
		ppu->oamWriteBlocked = gbColor(gb);
		next(gb, STEP_MODE3, ppu->lineStart + 84);
		break;
	case STEP_MODE3:
		ppu->mode = 3;
		ppu->modeForInterrupt = 3;
		ppu->vramReadBlocked = true;
		ppu->vramWriteBlocked = true;
		ppu->oamReadBlocked = true;
		ppu->oamWriteBlocked = true;
		updateStat(gb);
		next(gb, STEP_DRAW, ppu->lineStart + 89);
		break;
	case STEP_DRAW:
		startDrawing(gb, ppu->nextAt);
		break;
	case STEP_EARLY_INT:
		ppu->modeForInterrupt = 0;
		updateStat(gb);
		next(gb, STEP_MODE0, ppu->drawStart + ppu->mode3Length - 5 - sooner(gb));
		break;
	case STEP_MODE0:
		// Mode 3 ends: STAT shows mode 0 now, and its interrupt comes a dot later.
		ppu->mode3Length = gbSince(ppu->nextAt, ppu->drawStart) + 5 + sooner(gb);
		drawLine(gb);
		// Even with the window off: it need only be on as the next line begins.
		if (!gbColor(gb)) {
			ppu->carried = ppu->windowSeen && ppu->wx == 166;
		}
		if (gb->sgbLine && ppu->line < GB_HEIGHT) {
			gb->sgbLine(gb->user, ppu->line, gb->frame[ppu->line]);
		}
		if (gb->cgb.hdmaHblank) {
			gbHdmaHblank(gb, ppu->nextAt + 3 + sooner(gb));
		}
		if (single || halfLate(gb)) {
			ppu->mode = 0;
			ppu->modeForInterrupt = 0;
			// The Color (E) keeps OAM from the CPU's reads a dot longer (SameBoy).
			ppu->oamReadBlocked = gbColor(gb);
			ppu->vramReadBlocked = false;
			ppu->oamWriteBlocked = false;
			ppu->vramWriteBlocked = false;
		}
		next(gb, STEP_HBLANK_INT, ppu->nextAt + 1 + sooner(gb));
		break;
	case STEP_HBLANK_INT:
		ppu->oamReadBlocked = false;
		ppu->vramReadBlocked = false;
		ppu->oamWriteBlocked = false;
		ppu->vramWriteBlocked = false;
		ppu->mode = 0;
		ppu->modeForInterrupt = 0;
		updateStat(gb);
		next(gb, STEP_PRE_OAM, ppu->lineEnd - 2);
		break;
	case STEP_PRE_OAM:
		if (ppu->line != GB_HEIGHT - 1) {
			ppu->modeForInterrupt = 2;
		}
		next(gb, STEP_LINE_END, ppu->lineEnd);
		break;
	case STEP_LINE_END:
		if (++ppu->line == GB_LINES) {
			ppu->line = 0;
			ppu->hiddenFrame = false;
			ppu->windowLine = 0;
			ppu->windowSeen = false;
		}
		ppu->firstLine = false;
		beginLine(gb, ppu->lineEnd);
		break;
	case STEP_FIRST:
		// SameBoy's line 0 after the LCD is switched on: mode 0 instead of the OAM scan.
		ppu->mode = 0;
		ppu->lyCompare = 0;
		ppu->modeForInterrupt = -1;
		ppu->oamReadBlocked = false;
		ppu->vramReadBlocked = false;
		ppu->oamWriteBlocked = false;
		ppu->vramWriteBlocked = false;
		updateStat(gb);
		next(gb, STEP_FIRST_OAM_WRITE, ppu->nextAt + 76);
		break;
	case STEP_FIRST_OAM_WRITE:
		ppu->oamWriteBlocked = true;
		next(gb, STEP_FIRST_MODE3, ppu->nextAt + 2);
		break;
	case STEP_FIRST_MODE3:
		ppu->mode = 3;
		ppu->modeForInterrupt = 3;
		ppu->oamWriteBlocked = true;
		ppu->oamReadBlocked = true;
		ppu->vramReadBlocked = !gbColor(gb) || gb->doubleSpeed;
		ppu->vramWriteBlocked = ppu->vramReadBlocked;
		next(gb, STEP_FIRST_VRAM, ppu->nextAt + 5);
		break;
	case STEP_FIRST_VRAM:
		ppu->vramReadBlocked = true;
		ppu->vramWriteBlocked = true;
		startDrawing(gb, ppu->nextAt);
		break;
	case STEP_V_LY:
		ppu->ly = ppu->line;
		if (ppu->line == GB_HEIGHT && !ppu->statLine && (ppu->stat & 0x20)) {
			gbRequest(gb, GB_IRQ_STAT);
		}
		next(gb, STEP_V_COMPARE, ppu->lineStart + 4);
		break;
	case STEP_V_COMPARE:
		ppu->lyCompare = ppu->line;
		updateStat(gb);
		if (ppu->line == GB_HEIGHT) {
			next(gb, STEP_V_BLANK, ppu->lineStart + 5);
		} else {
			next(gb, STEP_LINE_END, ppu->lineEnd);
		}
		break;
	case STEP_V_BLANK:
		ppu->mode = 1;
		gbRequest(gb, GB_IRQ_VBLANK);
		if (!ppu->statLine && (ppu->stat & 0x20)) {
			gbRequest(gb, GB_IRQ_STAT);
		}
		ppu->modeForInterrupt = 1;
		updateStat(gb);
		gb->frameEnded = true;
		gb->attention = true;
		++gb->frameCount;
		next(gb, STEP_LINE_END, ppu->lineEnd);
		break;
	case STEP_L153_LY:
		ppu->ly = 153;
		next(gb, STEP_L153_ZERO, ppu->lineStart + (gbColor(gb) ? 4 : 6));
		break;
	case STEP_L153_ZERO:
		if (single && !gbColor(gb)) {
			ppu->ly = 0;
		}
		ppu->lyCompare = 153;
		updateStat(gb);
		next(gb, STEP_L153_LYC0, ppu->lineStart + 8);
		break;
	case STEP_L153_LYC0:
		ppu->ly = 0;
		ppu->lyCompare = gbColor(gb) && gb->doubleSpeed ? 153 : -1;
		updateStat(gb);
		next(gb, STEP_L153_COMPARE, ppu->lineStart + 12);
		break;
	case STEP_L153_COMPARE:
		ppu->lyCompare = 0;
		updateStat(gb);
		next(gb, STEP_LINE_END, ppu->lineEnd);
		break;
	}
}

// Whether a step can request an interrupt, as STAT and LYC stand: only such steps are events. The
// others run when something reads or writes the PPU, or on the way to one that is.
static bool interrupting(const struct GB* gb, int step, int line) {
	const struct GBPpu* ppu = &gb->ppu;
	bool lyc = ppu->stat & 0x40;
	switch (step) {
	case STEP_LY:
		return (line && (ppu->stat & 0x20)) || (!line && lyc && ppu->lyc == 0);
	case STEP_OAM:
		return (ppu->stat & 0x20) || (lyc && ppu->lyc == line);
	case STEP_DRAW:
	case STEP_FIRST_VRAM:
		// Where mode 3 ends is worked out here.
		return (ppu->stat & 0x08) || gb->cgb.hdmaHblank || gb->sgbLine;
	case STEP_MODE0:
		// An H-blank DMA moves a block then, and a Super Game Boy takes the line.
		return gb->cgb.hdmaHblank || gb->sgbLine;
	case STEP_EARLY_INT:
	case STEP_HBLANK_INT:
		return ppu->stat & 0x08;
	case STEP_FIRST:
		return lyc && ppu->lyc == 0;
	case STEP_V_LY:
		return line == GB_HEIGHT && (ppu->stat & 0x20);
	case STEP_V_COMPARE:
		return lyc && ppu->lyc == line;
	case STEP_V_BLANK:
		return true;
	case STEP_L153_ZERO:
		return lyc && ppu->lyc == 153;
	case STEP_L153_COMPARE:
		return lyc && ppu->lyc == 0;
	default:
		return false;
	}
}

// Schedules the PPU's event at the first step from here that can request an interrupt, following the
// steps' times as advance() takes them without running them. Past the start of mode 3, where its
// length is not yet known, it goes on from the line's end.
static void plan(struct GB* gb) {
	const struct GBPpu* ppu = &gb->ppu;
	if (!(ppu->lcdc & LCDC_ON)) {
		gbUnschedule(gb, GB_EVENT_PPU);
		return;
	}
	int step = ppu->step;
	int line = ppu->line;
	uint32_t at = ppu->nextAt;
	uint32_t lineStart = ppu->lineStart;
	uint32_t lineEnd = ppu->lineEnd;
	unsigned late153 = gbColor(gb) ? 4 : 6;
	for (int guard = 0; guard < 2400; ++guard) {
		if (interrupting(gb, step, line)) {
			break;
		}
		switch (step) {
		case STEP_OAM_WRITE:
			step = STEP_LY;
			at = lineStart + 3;
			break;
		case STEP_LY:
			step = STEP_OAM;
			at = lineStart + 4;
			break;
		case STEP_OAM:
			step = STEP_OAM_LATE;
			at = lineStart + 80;
			break;
		case STEP_OAM_LATE:
			step = STEP_MODE3;
			at = lineStart + 84;
			break;
		case STEP_MODE3:
			step = STEP_DRAW;
			at = lineStart + 89;
			break;
		case STEP_FIRST:
			step = STEP_FIRST_OAM_WRITE;
			at += 76;
			break;
		case STEP_FIRST_OAM_WRITE:
			step = STEP_FIRST_MODE3;
			at += 2;
			break;
		case STEP_FIRST_MODE3:
			step = STEP_FIRST_VRAM;
			at += 5;
			break;
		case STEP_EARLY_INT:
			step = STEP_MODE0;
			at = ppu->drawStart + ppu->mode3Length - 5 - sooner(gb);
			break;
		case STEP_MODE0:
			// Mode 3's end is known once it has started.
			step = STEP_HBLANK_INT;
			at += 1 + sooner(gb);
			break;
		case STEP_DRAW:
		case STEP_FIRST_VRAM:
		case STEP_HBLANK_INT:
			step = STEP_PRE_OAM;
			at = lineEnd - 2;
			break;
		case STEP_PRE_OAM:
			step = STEP_LINE_END;
			at = lineEnd;
			break;
		case STEP_LINE_END:
			line = line + 1 == GB_LINES ? 0 : line + 1;
			lineStart = lineEnd;
			lineEnd = lineStart + GB_LINE_DOTS;
			step = line < GB_HEIGHT ? STEP_OAM_WRITE : line == GB_LINES - 1 ? STEP_L153_LY : STEP_V_LY;
			at = lineStart + 2;
			break;
		case STEP_V_LY:
			step = STEP_V_COMPARE;
			at = lineStart + 4;
			break;
		case STEP_V_COMPARE:
			step = line == GB_HEIGHT ? STEP_V_BLANK : STEP_LINE_END;
			at = line == GB_HEIGHT ? lineStart + 5 : lineEnd;
			break;
		case STEP_V_BLANK:
		case STEP_L153_COMPARE:
			step = STEP_LINE_END;
			at = lineEnd;
			break;
		case STEP_L153_LY:
			step = STEP_L153_ZERO;
			at = lineStart + late153;
			break;
		case STEP_L153_ZERO:
			step = STEP_L153_LYC0;
			at = lineStart + 8;
			break;
		case STEP_L153_LYC0:
			step = STEP_L153_COMPARE;
			at = lineStart + 12;
			break;
		}
	}
	gbSchedule(gb, GB_EVENT_PPU, at);
}

static void catchUp(struct GB* gb) {
	while (gb->ppu.lcdc & LCDC_ON && gbSince(gb->now, gb->ppu.nextAt) >= 0) {
		advance(gb);
	}
}

void gbPpuEvent(struct GB* gb) {
	catchUp(gb);
	plan(gb);
}

void gbPpuSync(struct GB* gb) {
	catchUp(gb);
}

// The PPU stands still for some dots (a speed switch freezes it): its timeline moves on by that much.
void gbPpuFreeze(struct GB* gb, uint32_t dots) {
	struct GBPpu* ppu = &gb->ppu;
	catchUp(gb);
	if (!(ppu->lcdc & LCDC_ON)) {
		return;
	}
	ppu->lineStart += dots;
	ppu->lineEnd += dots;
	ppu->drawStart += dots;
	ppu->nextAt += dots;
	plan(gb);
}

// Whether the PPU is in an H-blank for a DMA started now: mode 0 on a visible line, though not in the

// The OAM bug (Pan Docs, "OAM Corruption Bug"). On the original Game Boy, an access to OAM (FE00-FEFF),
// or a 16-bit register there stepping up or down, while mode 2 scans OAM corrupts the 8-byte row the
// scan reads in that M-cycle: rows from the first word of each and the row before it, 16-bit words.
static uint16_t oamWord(const struct GB* gb, int row, int word) {
	return gb->oam[row * 8 + word * 2] | gb->oam[row * 8 + word * 2 + 1] << 8;
}

static void setOamWord(struct GB* gb, int row, int word, uint16_t value) {
	gb->oam[row * 8 + word * 2] = value;
	gb->oam[row * 8 + word * 2 + 1] = value >> 8;
}

// The row's first word becomes first, and the rest are the row before's.
static void oamRowFrom(struct GB* gb, int row, uint16_t first) {
	setOamWord(gb, row, 0, first);
	memcpy(&gb->oam[row * 8 + 2], &gb->oam[(row - 1) * 8 + 2], 6);
}

void gbOamBug(struct GB* gb, uint16_t address, enum GBOamBug kind) {
	struct GBPpu* ppu = &gb->ppu;
	gbPpuSync(gb);
	if (!(ppu->lcdc & LCDC_ON) || ppu->line >= GB_HEIGHT || ppu->firstLine || gb->dma.active) {
		return;
	}
	// Row by M-cycle from the line's start (blargg's oam_bug tests).
	int32_t dots = gbSince(gb->now, ppu->lineStart);
	int row = dots / 4;
	if (dots < 0 || row >= 20 || !row) {
		return;
	}
	uint16_t a = oamWord(gb, row, 0), b = oamWord(gb, row - 1, 0), c = oamWord(gb, row - 1, 2);
	switch (kind) {
	case GB_OAM_WRITE:
		oamRowFrom(gb, row, ((a ^ c) & (b ^ c)) ^ c);
		break;
	case GB_OAM_READ_STEP:
		// A read and a write in one M-cycle: first the row before is mixed from the two before it and
		// this one, and copied over both; then a read's corruption as usual. Not in the first four rows
		// or the last.
		if (row >= 4 && row < 19) {
			uint16_t a2 = oamWord(gb, row - 2, 0), d = oamWord(gb, row - 1, 2);
			setOamWord(gb, row - 1, 0, (b & (a2 | a | d)) | (a2 & a & d));
			memcpy(&gb->oam[row * 8], &gb->oam[(row - 1) * 8], 8);
			memcpy(&gb->oam[(row - 2) * 8], &gb->oam[(row - 1) * 8], 8);
			a = oamWord(gb, row, 0);
			b = oamWord(gb, row - 1, 0);
			c = oamWord(gb, row - 1, 2);
		}
		// Fall through.
	case GB_OAM_READ:
		oamRowFrom(gb, row, b | (a & c));
		break;
	}
}

// dot before mode 2 shows (SameBoy's display state 7).
bool gbPpuInHblank(struct GB* gb) {
	const struct GBPpu* ppu = &gb->ppu;
	return ppu->mode == 0 && ppu->line < GB_HEIGHT && ppu->step != STEP_OAM;
}

void gbPpuReplan(struct GB* gb) {
	catchUp(gb);
	plan(gb);
}

static void lcdOn(struct GB* gb) {
	struct GBPpu* ppu = &gb->ppu;
	ppu->line = 0;
	ppu->ly = 0;
	ppu->scanned = 0;
	ppu->carried = false;
	ppu->firstLine = true;
	ppu->hiddenFrame = true;
	ppu->windowLine = 0;
	ppu->windowSeen = false;
	// The first line is 8 dots short, and starts a dot late: on the Color at double speed, LCDC's enable
	// bit lands 2 T-cycles into the write (SameBoy); at single speed, half a dot late reads the same
	// (AGE's stat-mode and ly tests).
	unsigned late = 1;
	ppu->halfDotLate = gbColor(gb) && !gb->doubleSpeed;
	ppu->lineStart = gb->now + late;
	ppu->lineEnd = gb->now + late + GB_LINE_DOTS - 8;
	next(gb, STEP_FIRST, gb->now + late);
	plan(gb);
}

static void lcdOff(struct GB* gb) {
	struct GBPpu* ppu = &gb->ppu;
	// An H-blank DMA waiting outside an H-blank moves a block as the LCD goes off (SameBoy).
	if (gb->cgb.hdmaHblank && gb->cgb.hdmaBlocks && ppu->mode != 0) {
		gbHdmaHblank(gb, gb->now);
	}
	gb->dots.active = false;
	// The screen shows nothing while the LCD is off.
	gbBlankFrame(gb);
	ppu->oamReadBlocked = false;
	ppu->vramReadBlocked = false;
	ppu->oamWriteBlocked = false;
	ppu->vramWriteBlocked = false;
	ppu->ly = 0;
	ppu->line = 0;
	ppu->mode = 0;
	ppu->windowLine = 0;
	ppu->windowSeen = false;
	gbUnschedule(gb, GB_EVENT_PPU);
}

void gbPpuReset(struct GB* gb) {
	struct GBPpu* ppu = &gb->ppu;
	memset(ppu, 0, sizeof(*ppu));
	ppu->lcdc = 0x91;
	ppu->bgp = 0xFC;
	ppu->modeForInterrupt = -1;
	lcdOn(gb);
}

// Whether the step to come is where the steps before it put it, offset dots into a line length long:
// each of a line's steps at its own dot, mode 3's end anywhere before the line's last steps.
static bool stepPlaced(const struct GB* gb, uint32_t offset, uint32_t length) {
	switch (gb->ppu.step) {
	case STEP_OAM_WRITE:
	case STEP_V_LY:
	case STEP_L153_LY:
		return offset == 2;
	case STEP_LY:
		return offset == 3;
	case STEP_OAM:
	case STEP_V_COMPARE:
		return offset == 4;
	case STEP_OAM_LATE:
		return offset == 80;
	case STEP_MODE3:
		return offset == 84;
	case STEP_DRAW:
		return offset == 89;
	case STEP_EARLY_INT:
	case STEP_MODE0:
		return offset <= length - 3;
	case STEP_HBLANK_INT:
		return offset <= length - 2;
	case STEP_PRE_OAM:
		return offset == length - 2;
	case STEP_LINE_END:
		return offset == length;
	case STEP_FIRST:
		return offset == 0;
	case STEP_FIRST_OAM_WRITE:
		return offset == 76;
	case STEP_FIRST_MODE3:
		return offset == 78;
	case STEP_FIRST_VRAM:
		return offset == 83;
	case STEP_V_BLANK:
		return offset == 5;
	case STEP_L153_ZERO:
		return offset == (gbColor(gb) ? 4u : 6u);
	case STEP_L153_LYC0:
		return offset == 8;
	case STEP_L153_COMPARE:
		return offset == 12;
	default:
		return false;
	}
}

void gbPpuChecked(struct GB* gb) {
	struct GBPpu* ppu = &gb->ppu;
	// A line there is, and the objects found on the line, which drawing reads OAM by: ten at most, of
	// 40. (A step there is not, which advance() would never move on from, is out of place below.)
	if (ppu->line >= GB_LINES) {
		ppu->line = 0;
	}
	if (ppu->objectCount > 10) {
		ppu->objectCount = 10;
	}
	if (ppu->step != STEP_OAM_LATE && ppu->step != STEP_MODE3 && ppu->step != STEP_DRAW) {
		ppu->scanned = 0;
	} else if (ppu->scanned < SCANNED || ppu->scanned > SCANNED + 40) {
		ppu->scanned = 0;
	}
	for (int i = 0; i < 10; ++i) {
		if (ppu->objects[i] >= GB_SIZE_OAM / 4) {
			ppu->objects[i] = 0;
		}
	}
	if (!(ppu->lcdc & LCDC_ON)) {
		return;
	}
	// With the LCD on, its times as the steps keep them: a line GB_LINE_DOTS long (the first after the
	// LCD goes on 8 short), and the next step where the ones before put it. Otherwise catching up, or
	// the event planned from there (plan()), could go back in time and never end: a step out of place
	// ends the line instead. Then all of them near now.
	uint32_t length = ppu->lineEnd - ppu->lineStart;
	if (length != GB_LINE_DOTS && length != GB_LINE_DOTS - 8) {
		length = GB_LINE_DOTS;
		ppu->lineEnd = ppu->lineStart + length;
	}
	// (Mode 0's early interrupt also needs mode 3's end after it, in the line.)
	uint32_t const end = ppu->drawStart + ppu->mode3Length - 5;
	bool const lost = ppu->step == STEP_EARLY_INT && (gbSince(end, ppu->nextAt) < 0 || gbSince(end, ppu->lineEnd - 3) > 0);
	if (lost || !stepPlaced(gb, ppu->nextAt - ppu->lineStart, length)) {
		ppu->step = STEP_LINE_END;
		ppu->nextAt = ppu->lineEnd;
		}
	if (!gbNearNow(gb, ppu->nextAt)) {
		uint32_t by = gb->now - ppu->nextAt;
		ppu->lineStart += by;
		ppu->lineEnd += by;
		ppu->drawStart += by;
		ppu->nextAt += by;
	}
}

uint8_t gbPpuRead(struct GB* gb, uint8_t reg) {
	struct GBPpu* ppu = &gb->ppu;
	gbPpuSync(gb);
	switch (reg) {
	case 0x40:
		return ppu->lcdc;
	case 0x41:
		if (gb->cpuQuarters != 4) {
			gb->cpuPaced = 2 * GB_LINE_DOTS;
		}
		return 0x80 | (ppu->stat & 0x78) | (ppu->coincidence ? 4 : 0) | (ppu->lcdc & LCDC_ON ? ppu->mode : 0);
	case 0x42:
		return ppu->scy;
	case 0x43:
		return ppu->scx;
	case 0x44:
		if (gb->cpuQuarters != 4) {
			gb->cpuPaced = 2 * GB_LINE_DOTS;
		}
		return ppu->ly;
	case 0x45:
		return ppu->lyc;
	case 0x46:
		return ppu->dma;
	case 0x47:
		return ppu->bgp;
	case 0x48:
		return ppu->obp0;
	case 0x49:
		return ppu->obp1;
	case 0x4A:
		return ppu->wy;
	default:
		return ppu->wx;
	}
}

static void writeRegister(struct GB* gb, uint8_t reg, uint8_t value) {
	struct GBPpu* ppu = &gb->ppu;
	switch (reg) {
	case 0x40: {
		uint8_t old = ppu->lcdc;
		ppu->lcdc = value;
		if ((old & LCDC_ON) && !(value & LCDC_ON)) {
			lcdOff(gb);
		} else if (!(old & LCDC_ON) && (value & LCDC_ON)) {
			lcdOn(gb);
		} else {
			// Switched on between WX 166 and the line it begins, the window goes on a row.
			ppu->windowLine += !gbColor(gb) && ppu->carried && (value & ~old & LCDC_WINDOW);
			checkWindow(gb);
		}
		break;
	}
	case 0x41:
		ppu->stat = value & 0x78;
		updateStat(gb);
		plan(gb);
		break;
	case 0x42:
		ppu->scy = value;
		break;
	case 0x43:
		ppu->scx = value;
		break;
	case 0x44:
		break;
	case 0x45:
		// On a Color it counts 2 dots after the write; at double speed at once, unless half a dot late
		// (Gambatte's lycEnable tests).
		if (gbColor(gb) && (ppu->lcdc & LCDC_ON) && (!gb->doubleSpeed || halfLate(gb))) {
			uint32_t const written = gb->now;
			gb->now += 2;
			catchUp(gb);
			gb->now = written;
		}
		ppu->lyc = value;
		updateStat(gb);
		plan(gb);
		break;
	case 0x46:
		ppu->dma = value;
		gbDmaStart(gb, value);
		break;
	case 0x47:
		ppu->bgp = value;
		break;
	case 0x48:
		ppu->obp0 = value;
		break;
	case 0x49:
		ppu->obp1 = value;
		break;
	case 0x4A:
		ppu->wy = value;
		checkWindow(gb);
		break;
	default:
		ppu->wx = value;
		break;
	}
}

void gbPpuWrite(struct GB* gb, uint8_t reg, uint8_t value) {
	struct GBPpu* ppu = &gb->ppu;
	gbPpuSync(gb);
	// What the picture is made from, written while mode 3 draws a line: from there, that line goes dot by dot.
	const uint8_t* now;
	switch (reg) {
	case 0x40:
		now = &ppu->lcdc;
		break;
	case 0x42:
		now = &ppu->scy;
		break;
	case 0x43:
		now = &ppu->scx;
		break;
	case 0x47:
		now = &ppu->bgp;
		break;
	case 0x48:
		now = &ppu->obp0;
		break;
	case 0x49:
		now = &ppu->obp1;
		break;
	case 0x4A:
		now = &ppu->wy;
		break;
	case 0x4B:
		now = &ppu->wx;
		break;
	default:
		now = NULL;
		break;
	}
	bool const drawing = (ppu->step == STEP_MODE0 || ppu->step == STEP_EARLY_INT) && ppu->line < GB_HEIGHT && (ppu->lcdc & LCDC_ON) && now && *now != value;
	// The scan looks at an object every 2 dots, by the height at the time.
	if (reg == 0x40 && (ppu->lcdc & value & LCDC_ON) && (ppu->lcdc ^ value) & LCDC_TALL
		&& (ppu->step == STEP_OAM_LATE || ppu->step == STEP_MODE3 || ppu->step == STEP_DRAW)) {
		// (A Color at normal speed goes by the taller of the two for a dot more.)
		int const late = gbColor(gb) && !gb->doubleSpeed && !(value & LCDC_TALL) ? 3 : 5;
		int const passed = (gbSince(gb->now, ppu->lineStart) - late) / 2;
		int const from = ppu->scanned >= SCANNED ? ppu->scanned - SCANNED : 0;
		int const to = passed > 40 ? 40 : passed;
		if (to > from) {
			scanObjects(gb, to);
		}
	}
	if (!drawing || (reg == 0x40 && !(value & LCDC_ON))) {
		writeRegister(gb, reg, value);
		return;
	}
	gbDotsWrite(gb, reg, value);
	writeRegister(gb, reg, value);
	gb->dots.windowSeen = ppu->windowSeen;
	// The palettes and SCY don't change how long the line takes.
	if (reg == 0x40 || reg == 0x43 || reg >= 0x4A) {
		unsigned early;
		uint32_t const end = ppu->drawStart + gbDotsEnd(gb, &early) - 1, last = ppu->lineEnd - 4;
		endDrawing(gb, gbSince(end, last) > 0 ? last : end, early);
		plan(gb);
	}
}
