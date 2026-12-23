/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "osk.h"

#include <string.h>

// --- What it keeps ---

enum { NONE = 0xFF, REPEAT_DELAY = 15, REPEAT_RATE = 4 };

static const struct OskPage* pages[OSK_PAGES_MOST];
static unsigned pageCount;
static unsigned firstKey[OSK_PAGES_MOST + 1];

// Whether it's open, its page, whether pad 1 waits to be let go after closing, the frames to a held
// direction's next step, the key pressed (from all pages' keys counted in order), the buttons held last
// frame, the highlighted key on each page and the keys latched
static struct {
	uint8_t open, page, swallow, repeat, pressing;
	uint16_t held;
	uint8_t cursor[OSK_PAGES_MOST];
	uint8_t latched[OSK_KEYS_MOST / 8];
} s;

static void closed(void) {
	memset(&s, 0, sizeof(s));
	s.pressing = NONE;
}

void oskUse(const struct OskPage* const* given, unsigned count) {
	count = count > OSK_PAGES_MOST ? OSK_PAGES_MOST : count;
	bool same = count == pageCount;
	for (unsigned i = 0; same && i < count; i++) {
		same = given[i] == pages[i];
	}
	for (unsigned i = 0; i < count; i++) {
		pages[i] = given[i];
	}
	pageCount = count;
	firstKey[0] = 0;
	for (unsigned i = 0; i < count; i++) {
		unsigned const next = firstKey[i] + pages[i]->count;
		firstKey[i + 1] = next > OSK_KEYS_MOST ? OSK_KEYS_MOST : next;
	}
	// A console without pages is closed too, so its state reads as it does after a load
	if (!same || !count) {
		closed();
	}
}

bool oskHas(void) {
	return pageCount != 0;
}

bool oskOpen(void) {
	return s.open;
}

bool oskTakesPad(void) {
	return s.open || s.swallow;
}

static unsigned keysOn(unsigned page) {
	return firstKey[page + 1] - firstKey[page];
}

static const struct OskKey* keyAt(unsigned page, unsigned i) {
	return &pages[page]->keys[i];
}

// The key beside the highlighted one: dx -1 or 1 along its row (round to the other end), dy -1 or 1 the
// nearest to its middle in the row above or below (round to the bottom or top)
static unsigned beside(unsigned page, unsigned at, int dx, int dy) {
	unsigned const n = keysOn(page);
	const struct OskKey* const k = keyAt(page, at);
	if (dx) {
		unsigned first = at, last = at;
		while (first > 0 && keyAt(page, first - 1)->row == k->row) first--;
		while (last + 1 < n && keyAt(page, last + 1)->row == k->row) last++;
		return dx < 0 ? (at == first ? last : at - 1) : (at == last ? first : at + 1);
	}
	unsigned rows = 0;
	for (unsigned i = 0; i < n; i++) {
		rows = keyAt(page, i)->row + 1u > rows ? keyAt(page, i)->row + 1u : rows;
	}
	unsigned const row = (k->row + rows + (unsigned) dy) % rows;
	int const middle = 2 * k->x + k->width;
	unsigned best = at;
	int bestDistance = 1 << 30;
	for (unsigned i = 0; i < n; i++) {
		const struct OskKey* const o = keyAt(page, i);
		int const d = 2 * o->x + o->width - middle;
		if (o->row == row && (d < 0 ? -d : d) < bestDistance) {
			best = i;
			bestDistance = d < 0 ? -d : d;
		}
	}
	return best;
}

void oskUpdate(unsigned buttons) {
	unsigned const pressed = buttons & ~(unsigned) s.held;
	s.held = (uint16_t) buttons;
	if (!s.open) {
		if (s.swallow && !buttons) {
			s.swallow = 0;
		}
		if ((pressed & OSK_TOGGLE) && !s.swallow) {
			s.open = 1;
			s.swallow = 0;
			s.pressing = NONE;
		}
		return;
	}
	if (pressed & OSK_TOGGLE) {
		// Closed: latched keys let go, and pad 1 the game's again once its buttons are let go
		s.open = 0;
		s.pressing = NONE;
		memset(s.latched, 0, sizeof(s.latched));
		s.swallow = 1;
		return;
	}
	if (pressed & (OSK_PREVIOUS | OSK_NEXT)) {
		s.page = (uint8_t) ((s.page + pageCount + ((pressed & OSK_NEXT) ? 1u : pageCount - 1u)) % pageCount);
	}
	unsigned const page = s.page;
	unsigned at = s.cursor[page];
	unsigned const ways = buttons & (OSK_UP | OSK_DOWN | OSK_LEFT | OSK_RIGHT);
	bool step = false;
	if (pressed & ways) {
		step = true;
		s.repeat = REPEAT_DELAY;
	} else if (ways && s.repeat && !--s.repeat) {
		step = true;
		s.repeat = REPEAT_RATE;
	}
	if (step) {
		if (ways & (OSK_UP | OSK_DOWN)) {
			at = beside(page, at, 0, (ways & OSK_UP) ? -1 : 1);
		}
		if (ways & (OSK_LEFT | OSK_RIGHT)) {
			at = beside(page, at, (ways & OSK_LEFT) ? -1 : 1, 0);
		}
		s.cursor[page] = (uint8_t) at;
	}
	unsigned const key = firstKey[page] + at;
	if (!(buttons & OSK_PRESS)) {
		s.pressing = NONE;
	} else if (s.pressing == NONE && key < OSK_KEYS_MOST) {
		s.pressing = (uint8_t) key;
	}
	if ((pressed & OSK_LATCH) && key < OSK_KEYS_MOST) {
		s.latched[key / 8] ^= (uint8_t) (1u << (key % 8));
	}
}

static const struct OskKey* keyNumbered(unsigned key) {
	for (unsigned page = 0; page < pageCount; page++) {
		if (key < firstKey[page + 1]) {
			return keyAt(page, key - firstKey[page]);
		}
	}
	return NULL;
}

void oskForEachDown(void (*press)(const struct OskKey*)) {
	if (!s.open) {
		return;
	}
	unsigned const total = firstKey[pageCount];
	for (unsigned key = 0; key < total; key++) {
		if ((s.latched[key / 8] >> (key % 8) & 1) || key == s.pressing) {
			press(keyNumbered(key));
		}
	}
}

static const uint8_t magic[4] = { 'O', 'S', 'K', 1 };

void oskSave(uint8_t* out) {
	_Static_assert(sizeof(magic) + 5 + 2 + OSK_PAGES_MOST + OSK_KEYS_MOST / 8 <= OSK_STATE_SIZE, "the keypad's state fits");
	memset(out, 0, OSK_STATE_SIZE);
	memcpy(out, magic, sizeof(magic));
	uint8_t* p = out + sizeof(magic);
	*p++ = s.open;
	*p++ = s.page;
	*p++ = s.swallow;
	*p++ = s.repeat;
	*p++ = s.pressing;
	*p++ = (uint8_t) s.held;
	*p++ = (uint8_t) (s.held >> 8);
	memcpy(p, s.cursor, sizeof(s.cursor));
	p += sizeof(s.cursor);
	memcpy(p, s.latched, sizeof(s.latched));
}

void oskLoad(const uint8_t* in, size_t size) {
	closed();
	if (!pageCount || size < OSK_STATE_SIZE || memcmp(in, magic, sizeof(magic))) {
		return;
	}
	const uint8_t* p = in + sizeof(magic);
	// Kept in range, for a crafted state
	unsigned const total = firstKey[pageCount];
	s.open = p[0] != 0;
	s.page = (uint8_t) (p[1] < pageCount ? p[1] : 0);
	s.swallow = p[2] != 0;
	s.repeat = (uint8_t) (p[3] <= REPEAT_DELAY ? p[3] : REPEAT_DELAY);
	s.pressing = (uint8_t) (p[4] < total ? p[4] : NONE);
	s.held = (uint16_t) (p[5] | p[6] << 8);
	p += 7;
	for (unsigned i = 0; i < OSK_PAGES_MOST; i++) {
		s.cursor[i] = (uint8_t) (i < pageCount && p[i] < keysOn(i) ? p[i] : 0);
	}
	p += OSK_PAGES_MOST;
	for (unsigned key = 0; key < total; key++) {
		s.latched[key / 8] |= (uint8_t) (p[key / 8] & (1u << (key % 8)));
	}
}

// --- Drawing ---

// The labels' two sizes: 5 by 7 (a column to a byte, its top row the lowest bit), and 3 by 5 for labels too long
// for their key
static const uint8_t big[128][5] = {
	[' '] = { 0x00, 0x00, 0x00, 0x00, 0x00 }, ['!'] = { 0x00, 0x00, 0x5F, 0x00, 0x00 }, ['"'] = { 0x00, 0x07, 0x00, 0x07, 0x00 },
	['#'] = { 0x14, 0x7F, 0x14, 0x7F, 0x14 }, ['$'] = { 0x24, 0x2A, 0x7F, 0x2A, 0x12 }, ['%'] = { 0x23, 0x13, 0x08, 0x64, 0x62 },
	['&'] = { 0x36, 0x49, 0x55, 0x22, 0x50 }, ['\''] = { 0x00, 0x00, 0x07, 0x00, 0x00 }, ['('] = { 0x00, 0x1C, 0x22, 0x41, 0x00 },
	[')'] = { 0x00, 0x41, 0x22, 0x1C, 0x00 }, ['*'] = { 0x2A, 0x1C, 0x7F, 0x1C, 0x2A }, ['+'] = { 0x08, 0x08, 0x3E, 0x08, 0x08 },
	[','] = { 0x00, 0x50, 0x30, 0x00, 0x00 }, ['-'] = { 0x08, 0x08, 0x08, 0x08, 0x08 }, ['.'] = { 0x00, 0x60, 0x60, 0x00, 0x00 },
	['/'] = { 0x20, 0x10, 0x08, 0x04, 0x02 }, ['0'] = { 0x3E, 0x51, 0x49, 0x45, 0x3E }, ['1'] = { 0x00, 0x42, 0x7F, 0x40, 0x00 },
	['2'] = { 0x42, 0x61, 0x51, 0x49, 0x46 }, ['3'] = { 0x21, 0x41, 0x45, 0x4B, 0x31 }, ['4'] = { 0x18, 0x14, 0x12, 0x7F, 0x10 },
	['5'] = { 0x27, 0x45, 0x45, 0x45, 0x39 }, ['6'] = { 0x3C, 0x4A, 0x49, 0x49, 0x30 }, ['7'] = { 0x01, 0x71, 0x09, 0x05, 0x03 },
	['8'] = { 0x36, 0x49, 0x49, 0x49, 0x36 }, ['9'] = { 0x06, 0x49, 0x49, 0x29, 0x1E }, [':'] = { 0x00, 0x36, 0x36, 0x00, 0x00 },
	[';'] = { 0x00, 0x56, 0x36, 0x00, 0x00 }, ['<'] = { 0x00, 0x08, 0x14, 0x22, 0x41 }, ['='] = { 0x14, 0x14, 0x14, 0x14, 0x14 },
	['>'] = { 0x41, 0x22, 0x14, 0x08, 0x00 }, ['?'] = { 0x02, 0x01, 0x51, 0x09, 0x06 }, ['@'] = { 0x32, 0x49, 0x79, 0x41, 0x3E },
	['A'] = { 0x7E, 0x11, 0x11, 0x11, 0x7E }, ['B'] = { 0x7F, 0x49, 0x49, 0x49, 0x36 }, ['C'] = { 0x3E, 0x41, 0x41, 0x41, 0x22 },
	['D'] = { 0x7F, 0x41, 0x41, 0x22, 0x1C }, ['E'] = { 0x7F, 0x49, 0x49, 0x49, 0x41 }, ['F'] = { 0x7F, 0x09, 0x09, 0x09, 0x01 },
	['G'] = { 0x3E, 0x41, 0x41, 0x51, 0x32 }, ['H'] = { 0x7F, 0x08, 0x08, 0x08, 0x7F }, ['I'] = { 0x00, 0x41, 0x7F, 0x41, 0x00 },
	['J'] = { 0x20, 0x40, 0x41, 0x3F, 0x01 }, ['K'] = { 0x7F, 0x08, 0x14, 0x22, 0x41 }, ['L'] = { 0x7F, 0x40, 0x40, 0x40, 0x40 },
	['M'] = { 0x7F, 0x02, 0x04, 0x02, 0x7F }, ['N'] = { 0x7F, 0x04, 0x08, 0x10, 0x7F }, ['O'] = { 0x3E, 0x41, 0x41, 0x41, 0x3E },
	['P'] = { 0x7F, 0x09, 0x09, 0x09, 0x06 }, ['Q'] = { 0x3E, 0x41, 0x51, 0x21, 0x5E }, ['R'] = { 0x7F, 0x09, 0x19, 0x29, 0x46 },
	['S'] = { 0x46, 0x49, 0x49, 0x49, 0x31 }, ['T'] = { 0x01, 0x01, 0x7F, 0x01, 0x01 }, ['U'] = { 0x3F, 0x40, 0x40, 0x40, 0x3F },
	['V'] = { 0x1F, 0x20, 0x40, 0x20, 0x1F }, ['W'] = { 0x7F, 0x20, 0x18, 0x20, 0x7F }, ['X'] = { 0x63, 0x14, 0x08, 0x14, 0x63 },
	['Y'] = { 0x03, 0x04, 0x78, 0x04, 0x03 }, ['Z'] = { 0x61, 0x51, 0x49, 0x45, 0x43 }, ['['] = { 0x00, 0x7F, 0x41, 0x41, 0x00 },
	['\\'] = { 0x02, 0x04, 0x08, 0x10, 0x20 }, [']'] = { 0x00, 0x41, 0x41, 0x7F, 0x00 }, ['^'] = { 0x04, 0x02, 0x7F, 0x02, 0x04 },
	['_'] = { 0x40, 0x40, 0x40, 0x40, 0x40 }, ['|'] = { 0x00, 0x00, 0x7F, 0x00, 0x00 }, ['~'] = { 0x10, 0x20, 0x7F, 0x20, 0x10 },
	['{'] = { 0x08, 0x1C, 0x2A, 0x08, 0x08 }, ['}'] = { 0x08, 0x08, 0x2A, 0x1C, 0x08 },
};

// 3 by 5: a row to each 3 bits, the top row highest
#define T(a, b, c, d, e) (uint16_t) (0x8000 | a << 12 | b << 9 | c << 6 | d << 3 | e)
static const uint16_t tiny[128] = {
	[' '] = T(0, 0, 0, 0, 0),
	['0'] = T(7, 5, 5, 5, 7), ['1'] = T(2, 6, 2, 2, 7), ['2'] = T(7, 1, 7, 4, 7), ['3'] = T(7, 1, 3, 1, 7),
	['4'] = T(5, 5, 7, 1, 1), ['5'] = T(7, 4, 7, 1, 7), ['6'] = T(7, 4, 7, 5, 7), ['7'] = T(7, 1, 1, 2, 2),
	['8'] = T(7, 5, 7, 5, 7), ['9'] = T(7, 5, 7, 1, 7),
	['A'] = T(2, 5, 7, 5, 5), ['B'] = T(6, 5, 6, 5, 6), ['C'] = T(3, 4, 4, 4, 3), ['D'] = T(6, 5, 5, 5, 6),
	['E'] = T(7, 4, 6, 4, 7), ['F'] = T(7, 4, 6, 4, 4), ['G'] = T(3, 4, 5, 5, 3), ['H'] = T(5, 5, 7, 5, 5),
	['I'] = T(7, 2, 2, 2, 7), ['J'] = T(1, 1, 1, 5, 2), ['K'] = T(5, 5, 6, 5, 5), ['L'] = T(4, 4, 4, 4, 7),
	['M'] = T(5, 7, 7, 5, 5), ['N'] = T(6, 5, 5, 5, 5), ['O'] = T(2, 5, 5, 5, 2), ['P'] = T(6, 5, 6, 4, 4),
	['Q'] = T(2, 5, 5, 6, 3), ['R'] = T(6, 5, 6, 5, 5), ['S'] = T(3, 4, 2, 1, 6), ['T'] = T(7, 2, 2, 2, 2),
	['U'] = T(5, 5, 5, 5, 7), ['V'] = T(5, 5, 5, 5, 2), ['W'] = T(5, 5, 7, 7, 5), ['X'] = T(5, 5, 2, 5, 5),
	['Y'] = T(5, 5, 2, 2, 2), ['Z'] = T(7, 1, 2, 4, 7),
	['.'] = T(0, 0, 0, 0, 2), [','] = T(0, 0, 0, 2, 4), ['+'] = T(0, 2, 7, 2, 0), ['-'] = T(0, 0, 7, 0, 0),
	['='] = T(0, 7, 0, 7, 0), ['/'] = T(1, 1, 2, 4, 4), ['*'] = T(0, 5, 2, 5, 0), ['&'] = T(2, 0, 7, 0, 2),
	['?'] = T(6, 1, 2, 0, 2), [':'] = T(0, 2, 0, 2, 0), [';'] = T(0, 2, 0, 2, 4), ['\''] = T(2, 2, 0, 0, 0),
	['"'] = T(5, 5, 0, 0, 0), ['['] = T(6, 4, 4, 4, 6), [']'] = T(3, 1, 1, 1, 3), ['<'] = T(1, 2, 4, 2, 1),
	['>'] = T(4, 2, 1, 2, 4), ['|'] = T(2, 2, 2, 2, 2), ['#'] = T(2, 7, 2, 7, 2), ['%'] = T(5, 1, 2, 4, 5),
	['^'] = T(2, 7, 2, 2, 2), ['~'] = T(2, 2, 2, 7, 2), ['{'] = T(1, 3, 7, 3, 1), ['}'] = T(4, 6, 7, 6, 4),
};
#undef T

// Whether a label can be drawn in the big characters in a key `width` wide
static bool fitsBig(const char* label, int width) {
	int n = 0;
	for (const char* c = label; *c; c++, n++) {
		if ((unsigned char) *c >= 128 || (*c != ' ' && !memcmp(big[(unsigned char) *c], big[' '], sizeof(*big)))) return false;
	}
	return n * 6 - 1 <= width - 4;
}

static void text(uint16_t* frame, int stride, int x, int y, const char* label, bool large, uint16_t color) {
	for (const char* c = label; *c; c++) {
		unsigned const ch = (unsigned char) *c < 128 ? (unsigned char) *c : '?';
		if (large) {
			for (int r = 0; r < 7; r++) {
				for (int b = 0; b < 5; b++) {
					if (big[ch][b] >> r & 1) frame[(y + r) * stride + x + b] = color;
				}
			}
			x += 6;
		} else {
			uint16_t const g = tiny[ch] ? tiny[ch] : tiny['?'];
			for (int r = 0; r < 5; r++) {
				for (int b = 0; b < 3; b++) {
					if (g >> (14 - r * 3 - b) & 1) frame[(y + r) * stride + x + b] = color;
				}
			}
			x += 4;
		}
	}
}

static int textWidth(const char* label, bool large) {
	int const n = (int) strlen(label);
	return large ? n * 6 - 1 : n * 4 - 1;
}

// Half and a quarter of a colour's brightness
static uint16_t half(uint16_t p) {
	return (uint16_t) ((p >> 1) & 0x7BEF);
}

enum { WHITE = 0xFFFF, BLACK = 0x0000, GREY = 0x8410, YELLOW = 0xFFE0, CYAN = 0x07FF, GREEN = 0x07E0 };

void oskDraw(uint16_t* frame, unsigned frameStride, unsigned frameWidth, unsigned frameHeight) {
	if (!s.open || !pageCount) {
		return;
	}
	int const stride = (int) frameStride, width = (int) frameWidth, height = (int) frameHeight;
	unsigned const page = s.page;
	unsigned const n = keysOn(page);
	// Half a key's width: as the frame's width allows, at most 22 pixels; the rows 12 high with a big
	// label in them, else (or when that would cover more than two thirds of the picture) 9
	int halves = 0, rows = 0;
	for (unsigned i = 0; i < n; i++) {
		const struct OskKey* const k = keyAt(page, i);
		halves = k->x + k->width > halves ? k->x + k->width : halves;
		rows = k->row + 1 > rows ? k->row + 1 : rows;
	}
	int unit = (width - 4) / (halves ? halves : 1);
	unit = unit > 22 ? 22 : unit;
	bool anyBig = false;
	for (unsigned i = 0; i < n; i++) {
		anyBig = anyBig || fitsBig(keyAt(page, i)->label, keyAt(page, i)->width * unit);
	}
	int const titleHeight = 8;
	int const rowHeight = anyBig && 3 * (titleHeight + rows * 12 + 2) <= 2 * height ? 12 : 9;
	int const panelHeight = titleHeight + rows * rowHeight + 2;
	int const left = (width - unit * halves) / 2;
	int const top = height - panelHeight > 0 ? height - panelHeight : 0;
	// The game through the panel at half brightness
	for (int y = top; y < height; y++) {
		for (int x = 0; x < width; x++) {
			frame[y * stride + x] = half(frame[y * stride + x]);
		}
	}
	// The title, and which of how many pages
	char title[40];
	const char* const name = pages[page]->title;
	if (pageCount > 1) {
		size_t const length = strlen(name) < 30 ? strlen(name) : 30;
		memcpy(title, name, length);
		title[length] = ' ';
		title[length + 1] = (char) ('1' + page);
		title[length + 2] = '/';
		title[length + 3] = (char) ('0' + pageCount);
		title[length + 4] = 0;
	} else {
		strncpy(title, name, sizeof(title) - 1);
		title[sizeof(title) - 1] = 0;
	}
	int const titleX = left > 2 ? left : 2;
	if (titleX + textWidth(title, false) <= width) {
		text(frame, stride, titleX, top + 2, title, false, WHITE);
	}
	for (unsigned i = 0; i < n; i++) {
		const struct OskKey* const k = keyAt(page, i);
		unsigned const key = firstKey[page] + i;
		bool const latched = key < OSK_KEYS_MOST && (s.latched[key / 8] >> (key % 8) & 1);
		bool const cursor = i == s.cursor[page];
		bool const down = key == s.pressing;
		int const x0 = left + k->x * unit, x1 = left + (k->x + k->width) * unit - 1;
		int const y0 = top + titleHeight + k->row * rowHeight, y1 = y0 + rowHeight - 1;
		if (x1 >= width || y1 >= height || x0 < 0) {
			continue;
		}
		uint16_t const face = down ? WHITE : cursor ? (latched ? GREEN : YELLOW) : latched ? CYAN : 0;
		for (int y = y0; y < y1; y++) {
			for (int x = x0; x < x1; x++) {
				uint16_t* const p = &frame[y * stride + x];
				bool const edge = y == y0 || y == y1 - 1 || x == x0 || x == x1 - 1;
				*p = edge ? (cursor ? YELLOW : GREY) : face ? face : half(*p);
			}
		}
		bool const large = rowHeight == 12 && fitsBig(k->label, x1 - x0);
		int const w = textWidth(k->label, large), h = large ? 7 : 5;
		if (w <= x1 - x0 - 2) {
			text(frame, stride, x0 + (x1 - x0 - w) / 2, y0 + (rowHeight - 1 - h) / 2, k->label, large, face ? BLACK : WHITE);
		}
	}
}
