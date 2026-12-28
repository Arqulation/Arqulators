/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The uPD7220 against what NEC's manuals work out: a line's cycles, circles without a gap by their own program, a character, and a picture's time.
#include "upd7220.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PITCH = 64, WORDS = PITCH * 1024 };
static uint16_t memory[WORDS];
static unsigned cycles, bad;
static struct Upd7220 g;

static uint16_t access(void* on, uint32_t place, uint16_t mask, uint16_t pattern, enum Upd7220Logic logic, bool reads) {
	(void) on;
	uint16_t* const at = &memory[place % WORDS];
	uint16_t const was = *at;
	cycles++;
	if (!reads) {
		*at = upd7220Change(was, mask, pattern, logic);
	}
	return was;
}
static void check(bool ok, const char* what, int a, int b) {
	if (!ok && bad++ < 20) {
		printf("%s: %d, %d\n", what, a, b);
	}
}
static void order(uint8_t command, unsigned n, const int* parameters) {
	upd7220Write(&g, true, command);
	for (unsigned i = 0; i < n; i++) {
		upd7220Write(&g, false, (uint8_t) parameters[i]);
	}
}
#define ORDER(command, ...) order(command, sizeof((int[]) { __VA_ARGS__ }) / sizeof(int), (int[]) { __VA_ARGS__ })
static void finish(void) {
	for (unsigned n = 0; n < 1000000 && upd7220Status(&g) & UPD7220_DRAWING; n++) {
		upd7220Run(&g, 4, access, NULL);
	}
}
static bool dot(int x, int y) { return memory[y * PITCH + (x >> 4)] >> (x & 15) & 1; }
static void at(int x, int y) {
	int const place = y * PITCH + (x >> 4);
	ORDER(0x49, place & 255, place >> 8 & 255, place >> 16 | (x & 15) << 4);
}
static void figs(int kind, int dc, int d, int d2, int d1, int dm) {
	ORDER(0x4c, kind, dc & 255, dc >> 8 & 63, d & 255, d >> 8 & 63, d2 & 255, d2 >> 8 & 63, d1 & 255, d1 >> 8 & 63, dm & 255, dm >> 8 & 63);
}
static void power(void) {
	upd7220Power(&g);
	memset(memory, 0, sizeof(memory));
	ORDER(0x00, 2);                      // (dots, not interlaced, drawing at any time)
	g.across = 0;                        // (no syncs: all the time is the drawing's)
	ORDER(0x47, PITCH);
	ORDER(0x78, 255, 255, 255, 255, 255, 255, 255, 255);
	upd7220Write(&g, true, 0x23);
	cycles = 0;
}

static void line(int x0, int y0, int x1, int y1) {
	int const dx = x1 - x0, dy = y1 - y0, ax = abs(dx), ay = abs(dy), i = ax > ay ? ax : ay, d = ax > ay ? ay : ax;
	int const way = dx >= 0 ? dy >= 0 ? (ax > ay ? 1 : 0) : (ax > ay ? 2 : 3) : dy >= 0 ? (ax > ay ? 6 : 7) : (ax > ay ? 5 : 4);
	power();
	at(x0, y0);
	figs(8 | way, i, 2 * d - i, 2 * (d - i), 2 * d, -1);
	upd7220Write(&g, true, 0x6c);
	finish();
	check(cycles == (unsigned) i + 1, "a line's cycles", (int) cycles, i + 1);
	// Each dot is within half of one from the line, and there are as many as steps
	int dots = 0;
	for (int y = 0; y < 256; y++) {
		for (int x = 0; x < 256; x++) {
			if (dot(x, y)) {
				dots++;
				check(i == 0 || 2 * abs((x - x0) * dy - (y - y0) * dx) <= i, "a dot beside the line", x, y);
			}
		}
	}
	check(dots == i + 1 && dot(x0, y0) && dot(x1, y1), "a line's dots", dots, i + 1);
}

// The user's manual's program (figure C-1): turned over once each, there is no gap in any circle
static void circle(int x, int y, int radius) {
	double const value = radius * 0.7071067812 + 0.25;
	int const dc = (int) value;
	bool const less = value - dc < 0.5;
	power();
	upd7220Write(&g, true, 0x21);
	for (int way = 0; way < 8; way++) {
		at(way == 0 || way == 3 ? x - radius : way == 4 || way == 7 ? x + radius : x, way == 1 || way == 6 ? y - radius : way == 2 || way == 5 ? y + radius : y);
		figs(0x20 | way, way & 1 ? dc - less : dc, radius - 1, 2 * (radius - 1), -1, way & 1 ? 0 : 1);
		upd7220Write(&g, true, 0x6c);
		finish();
	}
	static uint8_t seen[1024][1024];
	int dots = 0, count = 0, tail = 0;
	static int queue[1024 * 1024];
	memset(seen, 0, sizeof(seen));
	for (int r = y - radius; r <= y + radius; r++) {
		for (int c = x - radius; c <= x + radius; c++) {
			if (dot(c, r)) {
				dots++;
				double const off = fabs(sqrt((c - x) * (c - x) + (r - y) * (r - y)) - radius);
				check(off <= 0.75, "a dot beside the circle", radius, (int) (off * 1000));
				check(dot(2 * x - c, r) && dot(c, 2 * y - r), "a circle that isn't the same on all sides", c - x, r - y);
			}
		}
	}
	queue[count++] = y << 10 | (x + radius);
	seen[y][x + radius] = 1;
	while (tail < count) {
		int const c = queue[tail] & 1023, r = queue[tail] >> 10;
		tail++;
		int beside = 0;
		for (int k = 0; k < 9; k++) {
			int const nx = c + k % 3 - 1, ny = r + k / 3 - 1;
			if (k != 4 && dot(nx, ny)) {
				beside++;
				if (!seen[ny][nx]) {
					seen[ny][nx] = 1;
					queue[count++] = ny << 10 | nx;
				}
			}
		}
		check(beside >= 2, "a gap in a circle", radius, beside);
	}
	check(count == dots, "a circle in pieces", radius, dots - count);
}

int main(void) {
	// The manual's own line: from 100, 100 to 78, 34 in 67 cycles, and where the cursor is then
	line(100, 100, 78, 34);
	srand(1);
	for (unsigned n = 0; n < 400; n++) {
		line(rand() % 256, rand() % 256, rand() % 256, rand() % 256);
	}
	for (int way = 0; way < 8; way++) {
		static int const to[8][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 1, -1 }, { 0, -1 }, { -1, -1 }, { -1, 0 }, { -1, 1 } };
		line(100, 100, 100 + 40 * to[way][0], 100 + 40 * to[way][1]);
	}
	for (int radius = 2; radius <= 300; radius++) {
		circle(400, 400, radius);
	}
	// A rectangle of 9 by 27 (figure 4.23): down, right, up and back, each dot once
	power();
	upd7220Write(&g, true, 0x21);
	at(20, 30);
	figs(0x40, 3, 8, 26, -1, 8);
	upd7220Write(&g, true, 0x6c);
	finish();
	for (int y = 28; y < 42; y++) {
		for (int x = 18; x < 50; x++) {
			bool const in = x >= 20 && x <= 46 && y >= 30 && y <= 38, edge = in && (x == 20 || x == 46 || y == 30 || y == 38);
			check(dot(x, y) == edge, "a rectangle's dot", x, y);
		}
	}
	check(cycles == 68, "a rectangle's cycles", (int) cycles, 68);
	// A character of 5 by 7 (figure 4.26) in 35 cycles, and the pattern repeated in 19 by 21 and twice as large
	static uint8_t const letter[8] = { 0, 0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f };
	for (int zoom = 1; zoom <= 3; zoom++) {
		static int const sizes[2][2] = { { 5, 7 }, { 19, 21 } };
		for (int k = 0; k < 2; k++) {
			int const wide = sizes[k][0], high = sizes[k][1];
			power();
			ORDER(0x78, letter[0], letter[1], letter[2], letter[3], letter[4], letter[5], letter[6], letter[7]);
			upd7220Write(&g, true, 0x20);
			ORDER(0x46, zoom - 1);
			at(150, 50);
			figs(0x10 | 6, high - 1, wide, wide, -1, -1);
			upd7220Write(&g, true, 0x68);
			finish();
			check(cycles == (unsigned) (wide * high * zoom * zoom), "a character's cycles", (int) cycles, wide * high);
			for (int y = 0; y < high * zoom; y++) {
				for (int x = 0; x < wide * zoom; x++) {
					check(dot(150 - x, 50 + y) == (letter[7 - (y / zoom & 7)] >> (x / zoom & 7) & 1), "a character's dot", x, y);
				}
			}
		}
	}
	// Words written along and read back, whole ones and halves; and where the cursor is
	power();
	ORDER(0x49, 0x34, 0x02, 0x08);        // (as they are)
	ORDER(0x4a, 0xff, 0xff);
	ORDER(0x4c, 2, 0, 0);
	upd7220Write(&g, true, 0x20);
	for (int n = 0; n < 40; n++) {
		upd7220Write(&g, false, (uint8_t) (n * 7));
		finish();
		upd7220Write(&g, false, (uint8_t) (n * 11));
		finish();
		check(memory[0x234 + n] == (uint16_t) ((n * 7 & 255) | (n * 11 & 255) << 8), "a word written", n, memory[0x234 + n]);
	}
	upd7220Write(&g, true, 0xe0);
	int cursor = 0;
	for (int n = 0; n < 3; n++) {
		cursor |= upd7220Read(&g) << 8 * n;
	}
	check(cursor == 0x234 + 40, "where the cursor is", cursor, 0x234 + 40);
	ORDER(0x49, 0x34, 0x02, 0x08);
	ORDER(0x4a, 0xff, 0xff);
	ORDER(0x4c, 2, 39, 0);
	upd7220Write(&g, true, 0xa0);
	for (int n = 0; n < 80; n++) {
		for (int k = 0; k < 100 && !(upd7220Status(&g) & UPD7220_READY); k++) {
			upd7220Run(&g, 4, access, NULL);
		}
		check(upd7220Read(&g) == (uint8_t) (n / 2 * (n & 1 ? 11 : 7)), "a byte read", n, 0);
	}
	check(!(upd7220Status(&g) & UPD7220_DRAWING), "reading's end", 0, 0);
	// A picture of 640 by 400 dots: 40 words of 56 by 400 lines of 440, and its sync. And with the drawing only where nothing is displayed
	power();
	ORDER(0x0f, 0x12, 38, 3 | 0 << 5, 5 << 2 | 1, 5, 7, 400 & 255, 25 << 2 | 1);
	ORDER(0x70, 0, 0, 0, 0x19);
	uint32_t const frame = 56 * 2 * (400 + 7 + 8 + 25);
	uint32_t clocks = 0, syncs = 0, blank = 0, shown = 0, expected = 0;
	bool was = false;
	for (; clocks < 3 * frame; clocks += 2) {
		upd7220Run(&g, 2, access, NULL);
		uint8_t const status = upd7220Status(&g);
		syncs += status & UPD7220_VSYNC && !was;
		check(!(status & UPD7220_VSYNC && !was && expected) || clocks + 2 == expected, "when the sync comes", (int) clocks + 2, (int) expected);
		was = status & UPD7220_VSYNC;
		expected = clocks + 2 + upd7220NextSync(&g);
		blank += status & UPD7220_BLANK ? 2 : 0;
		check(upd7220Next(&g) <= 112, "when next", (int) upd7220Next(&g), 0);
	}
	check(syncs == 3 && g.frames == 3 && !g.line && !g.column, "a picture's time", (int) syncs, (int) g.line);
	check(blank == 3 * 16 * 2 * 440, "a line's blanking", (int) blank, 0);
	at(0, 0);
	figs(8, 5000, -5000, -10000, 0, -1);
	while (g.line != 10 || g.column) {
		upd7220Run(&g, 2, access, NULL);
	}
	cycles = 0;
	upd7220Write(&g, true, 0x6c);
	for (; g.line == 10; ) {
		uint32_t const column = g.column;
		unsigned const before = cycles;
		upd7220Run(&g, 2, access, NULL);
		shown += column < 40 && cycles != before;
	}
	check(!shown && cycles == 8, "drawing beside the picture", (int) shown, (int) cycles);
	finish();
	// Its lines: two partitions, and each line twice (SYNC has set the pitch to what is displayed)
	check(g.pitch == 40, "SYNC's pitch", g.pitch, 40);
	ORDER(0x47, PITCH);
	ORDER(0x70, 0x10, 0x27, 0x80, 0x0c, 0, 0, 0, 0x19);     // (200 lines from 2710h, then from nothing)
	check(upd7220Line(&g, 199).place == 0x2710 + 199 * PITCH && upd7220Line(&g, 200).place == 0 && upd7220Line(&g, 203).place == 3 * PITCH, "a line's place", 0, 0);
	ORDER(0x4b, 1);
	check(upd7220Line(&g, 7).place == 0x2710 + 3 * PITCH && upd7220Line(&g, 7).scan == 1, "a line that is there twice", 0, 0);
	// Whatever it is told, it goes on
	for (unsigned n = 0; n < 3000000; n++) {
		if (rand() % 3) {
			upd7220Write(&g, !(rand() % 6), (uint8_t) (rand() >> 7));
		} else if (rand() % 2) {
			upd7220Run(&g, (uint32_t) (rand() % 200), access, NULL);
		} else {
			upd7220Read(&g);
			upd7220Line(&g, (unsigned) (rand() % 1024));
		}
	}
	printf("%u wrong\n", bad);
	return bad != 0;
}
