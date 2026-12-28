/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "upd7220.h"

#include <string.h>

enum { NONE, FIGURE, FILL, WRITE, READ };            // what `drawing` is
enum { LINE = 8, FILLED = 16, ARC = 32, RECTANGLE = 64, SLANTED = 128 };   // FIGS' first parameter
enum { PLACES = 0x3ffff, NUMBER = 0x3fff, SIGN = 0x2000 };
enum { NO_COMMAND = 0xff };

static bool isDots(const struct Upd7220* g) { return (g->mode & 0x22) == 2 || (!(g->mode & 0x22) && g->pixels); }

// As each figure ends, and when another is specified
static void initial(struct Upd7220* g) {
	g->dc = 0;
	g->d = g->d2 = 8;
	g->d1 = g->dm = NUMBER;
	g->step = g->side = g->row = 0;
}

void upd7220Power(struct Upd7220* g) {
	memset(g, 0, sizeof(*g));
	g->command = NO_COMMAND;
	initial(g);
}

uint8_t upd7220Status(const struct Upd7220* g) {
	bool const blank = g->blankIsVertical ? g->line >= g->down : g->column >= g->across;
	return (uint8_t) ((g->reading && g->count ? UPD7220_READY : 0) | (!g->reading && g->count == UPD7220_QUEUE ? UPD7220_FULL : 0) | (g->reading || !g->count ? UPD7220_EMPTY : 0) |
		(g->drawing ? UPD7220_DRAWING : 0) | (upd7220InSync(g) ? UPD7220_VSYNC : 0) | (blank ? UPD7220_BLANK : 0));
}

static void push(struct Upd7220* g, bool command, uint8_t data) {
	if (g->count < UPD7220_QUEUE) {
		unsigned const at = (g->first + g->count++) % UPD7220_QUEUE;
		g->queue[at] = data;
		g->isCommand[at] = command;
	}
}
static uint8_t pull(struct Upd7220* g) {
	uint8_t const data = g->queue[g->first];
	g->first = (uint8_t) ((g->first + 1) % UPD7220_QUEUE);
	g->count--;
	return data;
}

uint8_t upd7220Read(struct Upd7220* g) { return g->reading && g->count ? pull(g) : 0xff; }

// --- The commands

static void turn(struct Upd7220* g, bool reads) {
	g->reading = reads;
	g->first = g->count = 0;
}

static void sync(struct Upd7220* g, unsigned n, uint8_t data) {
	switch (n) {
	case 0: g->mode = data; break;
	case 1:
		g->across = (uint16_t) (data + 2);
		g->pitch = (uint16_t) ((g->pitch & 0x100) | ((data + 2) & 0xff));
		break;
	case 2:
		g->sync = (data & 31) + 1;
		g->syncLines = (g->syncLines & 0x18) | data >> 5;
		break;
	case 3:
		g->front = (data >> 2) + 1;
		g->syncLines = (uint16_t) ((g->syncLines & 7) | (data & 3) << 3);
		break;
	case 4:
		g->back = (data & 63) + 1;
		g->pitch = (uint16_t) ((g->pitch & 0xff) | (data & 0x40) << 2);
		break;
	case 5:
		g->below = data & 63;
		g->blankIsVertical = data >> 7;
		break;
	case 6: g->down = (g->down & 0x300) | data; break;
	case 7:
		g->down = (uint16_t) ((g->down & 0xff) | (data & 3) << 8);
		g->above = data >> 2;
		break;
	default: break;
	}
}

// Its bytes to the parameter they are of, 14 bits each
static void figs(struct Upd7220* g, unsigned n, uint8_t data) {
	if (!n) {
		g->figure = data & 0xf8;
		g->direction = data & 7;
		return;
	}
	uint16_t* const all[5] = { &g->dc, &g->d, &g->d2, &g->d1, &g->dm };
	if (n > 10) {
		return;
	}
	uint16_t* const to = all[(n - 1) / 2];
	*to = n & 1 ? (*to & 0x3f00) | data : (uint16_t) ((*to & 0xff) | (data & 0x3f) << 8);
	g->pixels = n == 2 ? data >> 6 & 1 : g->pixels;
}

static void parameter(struct Upd7220* g, uint8_t data) {
	unsigned const n = g->given;
	g->given = (uint8_t) (g->given + (g->given < 255));
	switch (g->command) {
	case 0x00: case 0x01: case 0x09: case 0x0e: case 0x0f: sync(g, n, data); return;
	case 0x46: g->zoom = n ? g->zoom : data; return;
	case 0x47: g->pitch = n ? g->pitch : (uint16_t) ((g->pitch & 0x100) | data); return;
	case 0x49:
		if (n < 2) {
			g->place = (g->place & ~(0xffu << 8 * n)) | (uint32_t) data << 8 * n;
		} else if (n == 2) {
			g->place = (g->place & 0xffff) | (uint32_t) (data & 3) << 16;
			g->mask = (uint16_t) (1u << (data >> 4));
			g->wide = data >> 3 & 1;
		}
		return;
	case 0x4a:
		if (n < 2) {
			g->mask = n ? (uint16_t) ((g->mask & 0xff) | data << 8) : (uint16_t) ((g->mask & 0xff00) | data);
		}
		return;
	case 0x4b:
		if (n < 3) {
			g->cursor[n] = data;
		}
		return;
	case 0x4c: figs(g, n, data); return;
	default: break;
	}
	if ((g->command & 0xf0) == 0x70) {
		if ((g->command & 15) + n < 16) {
			g->memory[(g->command & 15) + n] = data;
		}
	} else if ((g->command & 0xe4) == 0x20) {
		// (A word's two bytes, or one of them with nothing in the other)
		bool const word = !g->type;
		g->parameters[n & 1] = data;
		if (word && !(n & 1)) {
			return;
		}
		uint8_t low = word ? g->parameters[0] : g->type == 2 ? data : 0, high = word ? g->parameters[1] : g->type == 3 ? data : 0;
		if (isDots(g) && !g->wide) {
			low = low & 1 ? 0xff : 0;
			high = high & 1 ? 0xff : 0;
		}
		g->pattern = (uint16_t) (low | high << 8);
		g->step = 0;
		g->drawing = WRITE;
		g->given = 0;
	}
}

static void command(struct Upd7220* g, uint8_t data) {
	g->command = data;
	g->given = 0;
	if ((data & 0xe4) == 0x20 || (data & 0xe4) == 0xa0) {
		g->logic = data & 3;
		g->type = data >> 3 & 3;
	}
	if ((data & 0xe4) == 0xa0) {
		turn(g, true);
		g->drawing = READ;
		g->step = 0;
		return;
	}
	switch (data) {
	case 0x00: case 0x01: case 0x09:
		// (All of them end what goes on; the last leaves the picture)
		g->shown = data == 0x09;
		g->drawing = NONE;
		initial(g);
		turn(g, false);
		break;
	case 0x04: case 0x05: case 0x0c: case 0x0d: case 0x0e: case 0x0f: g->shown = data & 1; break;
	case 0x6b: g->shown = 1; break;
	case 0x6e: case 0x6f: g->master = data & 1; break;
	case 0x4c: initial(g); break;
	case 0x6c: case 0x68:
		g->drawing = data == 0x6c ? FIGURE : FILL;
		g->pattern = (uint16_t) (g->memory[8] | g->memory[9] << 8);
		g->step = g->side = g->row = 0;
		break;
	case 0xe0:
		turn(g, true);
		push(g, false, (uint8_t) g->place);
		push(g, false, (uint8_t) (g->place >> 8));
		push(g, false, (uint8_t) (g->place >> 16));
		push(g, false, (uint8_t) g->mask);
		push(g, false, (uint8_t) (g->mask >> 8));
		break;
	case 0xc0:
		turn(g, true);
		for (unsigned n = 0; n < 3; n++) {
			push(g, false, 0);
		}
		break;
	default: break;
	}
}

// What waits in the queue, as far as nothing is being drawn
static void follow(struct Upd7220* g) {
	while (!g->reading && g->count && !g->drawing) {
		bool const isCommand = g->isCommand[g->first];
		uint8_t const data = pull(g);
		if (isCommand) {
			command(g, data);
		} else {
			parameter(g, data);
		}
	}
}

void upd7220Write(struct Upd7220* g, bool isCommand, uint8_t data) {
	if (isCommand && (data == 0x00 || data == 0x01 || data == 0x09)) {
		command(g, data);                // (at once, whatever it is doing)
		return;
	}
	if (g->reading) {
		// (A command turns the queue round, and what was being read is lost)
		if (!isCommand) {
			return;
		}
		turn(g, false);
		if (g->drawing == READ) {
			g->drawing = NONE;
			initial(g);
		}
	}
	push(g, isCommand, data);
	follow(g);
}

// --- The drawing

// To the dot beside: 0 is down, and on from there against the clock. The word is the next when the mask's last bit goes round
static void move(struct Upd7220* g, unsigned way) {
	way &= 7;
	if (way == 0 || way == 1 || way == 7) {
		g->place += g->pitch >> g->twice;
	} else if (way >= 3 && way <= 5) {
		g->place -= g->pitch >> g->twice;
	}
	if (way >= 1 && way <= 3) {
		g->place += g->mask >> 15;
		g->mask = (uint16_t) (g->mask << 1 | g->mask >> 15);
	} else if (way >= 5) {
		g->place -= g->mask & 1;
		g->mask = (uint16_t) (g->mask >> 1 | g->mask << 15);
	}
	g->place &= PLACES;
}

static void end(struct Upd7220* g) {
	g->drawing = NONE;
	initial(g);
}

// One cycle of a line, an arc, a rectangle or a dot
static void figure(struct Upd7220* g, Upd7220Access* access, void* on) {
	unsigned const way = g->direction, straight = (way + 1) & 6, aslant = way | 1;
	uint16_t const pattern = !isDots(g) ? g->pattern : g->pattern >> (g->step & 15) & 1 ? 0xffff : 0;
	if (!(g->figure & ARC) || g->dm == NUMBER || g->step >= g->dm) {
		access(on, g->place, g->mask, pattern, g->logic, false);
	}
	uint32_t const step = g->step++;
	if (g->figure & RECTANGLE) {
		// (Each side is the dots to its corner, which is the next one's first)
		unsigned const length = g->side & 1 ? g->d2 : g->d;
		if (length) {
			move(g, way + 2 * g->side);
			g->row++;
		}
		while (g->side < 4 && g->row >= (g->side & 1 ? g->d2 : g->d)) {
			g->side++;
			g->row = 0;
		}
		if (g->side >= 4) {
			end(g);
		}
		return;
	}
	if (g->figure & LINE) {
		bool const both = !(g->d & SIGN);
		move(g, both ? aslant : straight);
		g->d = (g->d + (both ? g->d2 : g->d1)) & NUMBER;
	} else if (g->figure & ARC) {
		// (By this order NEC's own circles have no gap; with the sign seen before, those of 6 and 204 do)
		g->d = (g->d + g->d1) & NUMBER;
		g->d1 = (g->d1 - 2) & NUMBER;
		bool const both = g->d & SIGN;
		move(g, both ? aslant : straight);
		if (both) {
			g->d = (g->d + g->d2) & NUMBER;
			g->d2 = (g->d2 - 2) & NUMBER;
		}
	} else {
		move(g, way);
	}
	if (step >= g->dc) {
		end(g);
	}
}

// One of an area's: along it, then to the next row and back again, with the pattern's bits as they are beside each other
static void fill(struct Upd7220* g, Upd7220Access* access, void* on) {
	unsigned const zoom = (g->zoom & 15) + 1, wide = (g->d ? g->d : 1u) * zoom, high = (g->dc + 1u) * zoom;
	bool const back = g->row & 1;
	unsigned const x = back ? wide - 1 - g->step : g->step;
	bool const set = g->memory[15 - (g->row / zoom & 7)] >> (x / zoom & 7) & 1;
	access(on, g->place, g->mask, set ? 0xffff : 0, g->logic, false);
	if (++g->step < wide) {
		move(g, g->direction + (back ? 4u : 0u));
		return;
	}
	move(g, g->direction + (g->figure & SLANTED ? 1u : 2u));
	g->step = 0;
	if (++g->row >= high) {
		end(g);
	}
}

static void draw(struct Upd7220* g, Upd7220Access* access, void* on) {
	switch (g->drawing) {
	case FIGURE: figure(g, access, on); break;
	case FILL: fill(g, access, on); break;
	case WRITE:
		access(on, g->place, g->mask, g->pattern, g->logic, false);
		move(g, g->direction);
		if (g->step++ >= g->dc) {
			g->dc = 0;                   // (what comes after it is one each)
			g->step = 0;
			g->drawing = NONE;
		}
		break;
	case READ: {
		if (g->count > UPD7220_QUEUE - 2) {
			break;                       // (it waits until there is room)
		}
		uint16_t const word = access(on, g->place, g->mask, 0, g->logic, true);
		if (g->type != 3) {
			push(g, false, (uint8_t) word);
		}
		if (g->type != 2) {
			push(g, false, (uint8_t) (word >> 8));
		}
		move(g, g->direction);
		if (g->step++ >= g->dc) {
			end(g);
		}
		break;
	}
	default: break;
	}
	follow(g);
}

// --- Its time

static uint32_t words(const struct Upd7220* g) { return (uint32_t) g->across + g->front + g->sync + g->back; }
static uint32_t linesOf(unsigned n, unsigned none) { return n ? n : none; }   // (nothing is all there could be)
static uint32_t downTo(const struct Upd7220* g, unsigned part) {
	uint32_t at = linesOf(g->down, 1024);
	at += part > 0 ? linesOf(g->below, 64) : 0;
	at += part > 1 ? linesOf(g->syncLines, 32) : 0;
	return at + (part > 2 ? linesOf(g->above, 64) : 0);
}

bool upd7220InSync(const struct Upd7220* g) { return g->across && g->line >= downTo(g, 1) && g->line < downTo(g, 2); }

uint32_t upd7220Next(const struct Upd7220* g) { return g->across ? (words(g) - g->column) * 2 - g->part : UINT32_MAX; }
uint32_t upd7220NextSync(const struct Upd7220* g) {
	if (!g->across) {
		return UINT32_MAX;
	}
	uint32_t const sync = downTo(g, 1), all = downTo(g, 3), lines = g->line < sync ? sync - g->line : g->line < all ? all - g->line + sync : 1;
	return upd7220Next(g) + (lines ? lines - 1 : 0) * words(g) * 2;
}

void upd7220Follow(struct Upd7220* g) {
	if (!g->master && g->across) {
		g->line = downTo(g, 1);
		g->column = 0;
	}
}

// Where the line's next change of who has the memory is, and whether it is the drawing's until then
static uint32_t until(const struct Upd7220* g, bool* free) {
	uint32_t const shown = g->across, front = shown + g->front, sync = front + g->sync;
	bool const blank = g->line >= downTo(g, 0) || !g->shown;
	if (g->column < shown) {
		*free = blank || !(g->mode & 0x10);
		return shown;
	}
	if (g->column < front) {
		*free = true;
		return front;
	}
	*free = g->column >= sync || !(g->mode & 4);  // (the memory is refreshed during the sync)
	return g->column < sync ? sync : sync + g->back;
}

void upd7220Run(struct Upd7220* g, uint32_t clocks, Upd7220Access* access, void* on) {
	follow(g);
	if (!g->across) {
		// (Without syncs nothing is displayed, and it has all the time)
		g->spare += clocks;
		for (; g->spare >= 4 && g->drawing; g->spare -= 4) {
			draw(g, access, on);
		}
		g->spare &= 3;
		return;
	}
	g->part += clocks;
	while (g->part >= 2) {
		bool free;
		uint32_t const to = until(g, &free), rest = to - g->column, some = g->part / 2 < rest ? g->part / 2 : rest;
		g->part -= some * 2;
		if (free && g->drawing) {
			g->spare += some * 2;
			for (; g->spare >= 4 && g->drawing; g->spare -= 4) {
				draw(g, access, on);
			}
		}
		g->spare = free && g->drawing ? g->spare & 3 : 0;
		g->column += some;
		if (g->column >= words(g)) {
			g->column = 0;
			if (++g->line >= downTo(g, 3)) {
				g->line = 0;
				g->frames++;
			}
		}
	}
}

// --- The picture

struct Upd7220Line upd7220Line(const struct Upd7220* g, unsigned line) {
	bool const characters = (g->mode & 0x22) == 0x20;
	unsigned const areas = characters ? 4 : 2, times = (g->zoom >> 4) + 1u;
	struct Upd7220Line is = { .shown = g->shown };
	unsigned from = 0;
	for (unsigned n = 0; ; n = (n + 1) % areas) {
		uint8_t const* const m = g->memory + 4 * n;
		unsigned const length = linesOf((unsigned) (m[2] >> 4 | (m[3] & 63) << 4), 1024);
		if (line - from >= length) {
			from += length;
			continue;
		}
		uint32_t const start = m[0] | (uint32_t) m[1] << 8 | (characters ? 0 : (uint32_t) (m[2] & 3) << 16);
		// (In mixed mode a partition of dots has a line to a row)
		unsigned const image = m[3] >> 6 & 1, rows = !(g->mode & 0x22) && image ? 1 : (g->cursor[0] & 31) + 1u;
		unsigned const y = (line - from) / times;
		is.place = ((start & (characters ? 0x1fff : PLACES)) + y / rows * (g->pitch >> g->twice)) & PLACES;
		is.scan = (uint8_t) (y % rows);
		is.image = (uint8_t) image;
		is.wide = m[3] >> 7;
		return is;
	}
}

void upd7220Loaded(struct Upd7220* g) {
	g->first %= UPD7220_QUEUE;
	g->count = g->count > UPD7220_QUEUE ? 0 : g->count;
	g->drawing = g->drawing > READ ? NONE : g->drawing;
	g->logic &= 3;
	g->type &= 3;
	g->direction &= 7;
	g->place &= PLACES;
	g->pitch &= 0x1ff;
	g->twice &= 1;
	g->dc &= NUMBER;
	g->d &= NUMBER;
	g->d2 &= NUMBER;
	g->d1 &= NUMBER;
	g->dm &= NUMBER;
	g->across = g->across > 257 ? 0 : g->across;
	g->down &= 1023;
	g->below &= 63;
	g->syncLines &= 31;
	g->above &= 63;
	g->front = g->front > 64 ? 64 : g->front;
	g->sync = g->sync > 32 ? 32 : g->sync;
	g->back = g->back > 64 ? 64 : g->back;
	g->part &= 3;
	g->spare &= 3;
	if (g->across && (g->column >= words(g) || g->line >= downTo(g, 3))) {
		g->column = g->line = 0;
	}
}
