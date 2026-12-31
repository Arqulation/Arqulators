/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The 6845's counts, with the registers the Amstrad CPC's firmware gives it
#include "mc6845.h"

#include <stdio.h>
#include <string.h>

static int checks, failures;

static void check(const char* what, unsigned got, unsigned wanted) {
	checks++;
	if (got != wanted) {
		failures++;
		printf("%s: %u, not %u\n", what, got, wanted);
	}
}

static void set(struct Mc6845* c, unsigned r, uint8_t value) {
	mc6845Address(c, (uint8_t) r);
	mc6845WriteFields(c, value);
}

static void toVsync(struct Mc6845* c) {
	for (int i = 0; i < 200000 && c->vsync; i++) {
		mc6845Step(c);
	}
	for (int i = 0; i < 200000 && !c->vsync; i++) {
		mc6845Step(c);
	}
}

struct Counts {
	unsigned length, shown, hsyncs, hsync, vsync, cursor, first, last;
};

// One frame, from one vertical sync to the next
static struct Counts frame(struct Mc6845* c) {
	struct Counts n = { 0 };
	bool before = true, line = c->hsync;
	do {
		n.length++;
		n.first = c->de && !n.shown ? c->ma : n.first;
		n.last = c->de ? c->ma : n.last;
		n.shown += c->de;
		n.hsync += c->hsync;
		n.hsyncs += c->hsync && !line;
		n.vsync += c->vsync;
		n.cursor += c->cursor;
		before = c->vsync, line = c->hsync;
		mc6845Step(c);
	} while (n.length < 200000 && !(c->vsync && !before));
	return n;
}

static const uint8_t firmware[16] = { 63, 40, 46, 0x8E, 38, 0, 25, 30, 0, 7, 0, 7, 0x30, 0, 0x30, 5 };

// To a place in the frame
static void to(struct Mc6845* c, unsigned row, unsigned line, unsigned column) {
	for (int i = 0; i < 200000 && (c->row != row || c->line != line || c->column != column); i++) {
		mc6845Step(c);
	}
}

// What the makes do as registers change under their counts
static void changes(unsigned type) {
	struct Mc6845 c;
	mc6845Power(&c, type);
	for (unsigned r = 0; r < 16; r++) {
		set(&c, r, firmware[r]);
	}
	toVsync(&c);
	to(&c, 5, 3, 20);
	set(&c, 7, 5);
	mc6845Step(&c);
	check("a vertical sync asked for inside its row", c.vsync, type < 3);
	set(&c, 7, 7);
	to(&c, 6, 0, 0);
	to(&c, 7, 0, 0);
	check("and at the row's start", c.vsync, 1);
	set(&c, 7, 30);
	to(&c, 10, 2, 50);
	set(&c, 0, 40);
	mc6845Step(&c);
	check("a line past its end", c.column, type < 3 ? 51 : 0);
	set(&c, 0, 63);
	// A horizontal sync that goes on into the next line, and so into the vertical one's start
	set(&c, 2, 55);
	to(&c, 20, 0, 0);
	to(&c, 30, 0, 0);
	check("the horizontal sync goes on", c.hsync, 1);
	check("a vertical sync begun inside it", c.vsync, type != 2);
	// It lasts its lines all the same, so there's none for a row inside them
	to(&c, 30, 4, 20);
	set(&c, 7, 31);
	to(&c, 31, 0, 20);
	if (type == 2) {
		check("another while it lasts", c.vsync, 0);
	}
	set(&c, 2, 46);
	set(&c, 7, 33);
	to(&c, 33, 0, 0);
	check("and one after it", c.vsync, 1);
}

// How Hitachi's ends a frame, by when the registers change in its last line (the cases are the CRTC Compendium's, chapters 10 to 13)
static void hitachi(void) {
	static const struct {
		const char* what;
		uint8_t column, reg, value, row, line;    // the change, and where the next line is
	} cases[] = {
		{ "nothing changed", 20, 12, 0x30, 0, 0 },
		{ "R4 changed at 0", 0, 4, 50, 39, 0 },
		{ "R4 changed at 1", 1, 4, 50, 38, 8 },
		{ "R4 changed at 2", 2, 4, 50, 0, 0 },
		{ "R9 changed at 30", 30, 9, 3, 0, 0 },
		{ "R9 changed at 0", 0, 9, 9, 38, 8 },
		{ "R5 set at 1", 1, 5, 4, 39, 0 },
		{ "R5 set at 2", 2, 5, 4, 39, 0 },
		{ "R5 set at 3", 3, 5, 4, 0, 0 },
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
		struct Mc6845 c;
		mc6845Power(&c, MC6845_HD6845S);
		for (unsigned r = 0; r < 16; r++) {
			set(&c, r, firmware[r]);
		}
		toVsync(&c);
		to(&c, 38, 7, cases[i].column);
		set(&c, cases[i].reg, cases[i].value);
		do {
			mc6845Step(&c);
		} while (c.column);
		check(cases[i].what, c.row << 8 | c.line, cases[i].row << 8 | cases[i].line);
	}
	// Lines added, by R5: more than a row has
	struct Mc6845 c;
	mc6845Power(&c, MC6845_HD6845S);
	for (unsigned r = 0; r < 16; r++) {
		set(&c, r, firmware[r]);
	}
	set(&c, 5, 16);
	toVsync(&c);
	toVsync(&c);
	check("a frame of 16 more", frame(&c).length, 64 * 328);
	to(&c, 39, 15, 0);
	check("they are all of one row", c.adjusting, 1);
	// Lines of one character stand still
	set(&c, 5, 0);
	to(&c, 5, 3, 0);
	set(&c, 0, 0);
	for (int i = 0; i < 100; i++) {
		mc6845Step(&c);
	}
	check("frozen", c.row << 8 | c.line, 5 << 8 | 3);
	set(&c, 0, 63);
	to(&c, 6, 0, 1);
	set(&c, 7, 6);
	mc6845Step(&c);
	mc6845Step(&c);
	mc6845Step(&c);
	check("a vertical sync asked for at 1", c.vsync, 0);
	// States from before it decided early in a line, which say nothing of it, from every place in a line: the frame's last, the one
	// before, and a row's last. The frame is as long as it was
	for (unsigned added = 0; added < 3; added += 2) {
		static const struct { uint8_t row, line; } places[] = { { 38, 7 }, { 38, 6 }, { 12, 7 }, { 0, 0 } };
		for (unsigned i = 0; i < 4 * 64; i++) {
			mc6845Power(&c, MC6845_HD6845S);
			for (unsigned r = 0; r < 16; r++) {
				set(&c, r, firmware[r]);
			}
			set(&c, 5, (uint8_t) added);
			toVsync(&c);
			toVsync(&c);
			to(&c, places[i / 64].row, places[i / 64].line, i % 64);
			struct Mc6845 old = c;
			old.matched &= 7;
			if (old.row == 38 && old.line == 7) {
				old.adjusting = 0;  // (which it said with the next line)
			}
			mc6845Loaded(&old);
			unsigned length = 0;
			while (length < 200000 && !(c.vsync && !c.column && c.row == 30)) {
				mc6845Step(&c);
				mc6845Step(&old);
				length++;
			}
			check("an older state's place in the frame", old.row << 16 | old.line << 8 | old.column, c.row << 16 | c.line << 8 | c.column);
		}
	}
}

// Characters until a row's first line
static int until(struct Mc6845* c, unsigned row, int most) {
	int n = 0;
	do {
		mc6845Step(c);
		n++;
	} while (n < most && (c->row != row || c->line || c->column));
	return n;
}

// UMC's UM6845R: its added lines, and the start addresses it takes (the same, chapters 11 to 13)
static void umc(void) {
	static const struct {
		const char* what;
		uint8_t column, reg, value;    // the change in the last line of a frame that has 20 added
		int row39, row0;               // the lines to there from that one
	} cases[] = {
		{ "20 lines added", 20, 12, 0x30, 1, 21 },
		{ "called off by R4 in time", 62, 4, 50, 1, 117 },
		{ "and too late", 63, 4, 50, 1, 21 },
		{ "called off by R9 in time", 62, 9, 12, 6, 26 },
		{ "and too late", 63, 9, 12, 6, 21 },
		{ "none after all", 63, 5, 0, 0, 1 },
	};
	struct Mc6845 c;
	for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
		for (int first = 0; first < 2; first++) {
			mc6845Power(&c, MC6845_UM6845R);
			for (unsigned r = 0; r < 16; r++) {
				set(&c, r, firmware[r]);
			}
			set(&c, 5, 20);
			toVsync(&c);
			to(&c, 38, 7, cases[i].column);
			set(&c, cases[i].reg, cases[i].value);
			int const lines = first ? cases[i].row39 : cases[i].row0;
			if (lines) {
				check(cases[i].what, (unsigned) until(&c, first ? 39 : 0, 64 * 1000), (unsigned) (64 * lines - cases[i].column));
			}
		}
	}
	// None asked for any more while they are there: rows go on to 127
	mc6845Power(&c, MC6845_UM6845R);
	for (unsigned r = 0; r < 16; r++) {
		set(&c, r, firmware[r]);
	}
	set(&c, 5, 1);
	toVsync(&c);
	to(&c, 39, 0, 0);
	set(&c, 5, 0);
	check("lines without an end", (unsigned) until(&c, 0, 64 * 1000), 64 * 712);
	check("over when they come round", c.adjusting, 0);
	// A frame of one row, whose added lines take a new start address too
	set(&c, 4, 0);
	set(&c, 5, 8);
	to(&c, 1, 2, 10);
	set(&c, 12, 0x20);
	set(&c, 13, 0x55);
	to(&c, 1, 3, 0);
	check("a new address after one row", c.ma, 0x2055);
	// Lines asked for in a line's last character: every line of the frame can then have its own
	set(&c, 4, 38);
	set(&c, 5, 0);
	toVsync(&c);
	to(&c, 0, 2, 5);
	set(&c, 8, 3);
	set(&c, 8, 0);
	to(&c, 10, 3, 63);
	set(&c, 5, 1);
	set(&c, 5, 0);
	set(&c, 13, 0x77);
	mc6845Step(&c);
	check("a new address in the middle of a row", c.ma, 0x2077);
	to(&c, 12, 5, 10);
	set(&c, 13, 0x99);
	to(&c, 12, 6, 0);
	check("and two rows on", c.ma, 0x2099);
	check("with the rows still counted", (unsigned) until(&c, 0, 64 * 1000), 64 * (312 - 12 * 8 - 6));
}

// Motorola's own: when it takes a line for the frame's last, and what a horizontal sync keeps from it
static void startAt(struct Mc6845* c, unsigned type, unsigned row, unsigned line, unsigned column) {
	mc6845Power(c, type);
	for (unsigned r = 0; r < 16; r++) {
		set(c, r, firmware[r]);
	}
	toVsync(c);
	to(c, 0, 0, 0);
	to(c, row, line, column);
}

// On to the next line's start
static void line(struct Mc6845* c) {
	do {
		mc6845Step(c);
	} while (c->column);
}

static void motorola(void) {
	struct Mc6845 c;
	startAt(&c, MC6845_MC6845, 38, 7, 5);
	set(&c, 4, 10);
	set(&c, 9, 3);
	line(&c);
	check("a last line stays one, whatever's written", c.row << 8 | c.line, 0);
	startAt(&c, MC6845_MC6845, 38, 7, 0);
	set(&c, 4, 10);
	line(&c);
	check("but for R4 in its first character", c.row, 39);
	startAt(&c, MC6845_MC6845, 38, 7, 0);
	set(&c, 9, 3);
	line(&c);
	check("where R9 is too late", c.row << 8 | c.line, 0);
	startAt(&c, MC6845_MC6845, 5, 3, 20);
	set(&c, 4, 5);
	set(&c, 9, 3);
	set(&c, 4, 38);
	line(&c);
	check("a line made the last by a write", c.row << 8 | c.line, 0);
	startAt(&c, MC6845_MC6845, 5, 3, 50);
	set(&c, 4, 5);
	set(&c, 9, 3);
	line(&c);
	check("not by one during the horizontal sync", c.row << 8 | c.line, 6 << 8);
	// One line's frames
	startAt(&c, MC6845_MC6845, 0, 0, 10);
	set(&c, 4, 0);
	set(&c, 9, 0);
	line(&c);
	check("the first line can't be made the last", c.row, 1);
	startAt(&c, MC6845_MC6845, 0, 0, 62);
	set(&c, 4, 0);
	set(&c, 9, 0);
	line(&c);
	check("but after its horizontal sync", c.row << 8 | c.line, 0);
	line(&c);
	check("and the line after that begins as one", c.row << 8 | c.line, 0);
	line(&c);
	check("but no third", c.row, 1);
	startAt(&c, MC6845_MC6845, 0, 0, 62);
	set(&c, 4, 0);
	set(&c, 9, 0);
	for (int i = 0; i < 8; i++) {
		to(&c, 0, 0, 50);
		set(&c, 9, 7);
		to(&c, 0, 0, 62);
		set(&c, 9, 0);
		line(&c);
	}
	check("they all are with R9 changed during each sync", c.row << 8 | c.line, 0);
	// A horizontal sync where the line begins
	startAt(&c, MC6845_MC6845, 38, 6, 10);
	set(&c, 2, 0);
	to(&c, 38, 7, 0);
	check("the display stays off", c.de || c.across, 0);
	line(&c);
	check("and the frame goes on", c.row, 39);
	startAt(&c, MC6845_MC6845, 29, 7, 10);
	set(&c, 2, 50);
	to(&c, 30, 0, 1);
	check("no vertical sync right after a horizontal one", c.vsync, 0);
	startAt(&c, MC6845_MC6845, 29, 7, 10);
	set(&c, 2, 0);
	to(&c, 30, 0, 1);
	check("one that starts with it is given", c.vsync, 1);
	// The new address
	startAt(&c, MC6845_MC6845, 38, 7, 39);
	set(&c, 13, 0x55);
	line(&c);
	check("a new address before the display's end", c.start & 0xFF, 0x55);
	startAt(&c, MC6845_MC6845, 38, 7, 40);
	set(&c, 13, 0x55);
	line(&c);
	check("and after it", c.start & 0xFF, 0);
	startAt(&c, MC6845_MC6845, 38, 6, 50);
	set(&c, 1, 0);
	to(&c, 38, 7, 10);
	unsigned const was = c.start;
	set(&c, 12, 0x0F);
	set(&c, 13, 0xF5);
	line(&c);
	check("with nothing displayed only its 0 bits", c.start, was & 0x0FF5);
	// Added lines are counted apart, and in rows
	startAt(&c, MC6845_MC6845, 38, 6, 10);
	set(&c, 5, 10);
	to(&c, 39, 0, 0);
	for (int i = 0; i < 8; i++) {
		line(&c);
	}
	check("added lines go on into a second row", c.row << 8 | c.line, 40 << 8);
	line(&c), line(&c);
	check("and end after R5's", c.row << 8 | c.line, 0);
}

// Amstrad's: no count goes past its register, and the lines added are counted in the last row
static void amstrad(unsigned type) {
	struct Mc6845 c;
	startAt(&c, type, 5, 4, 20);
	set(&c, 9, 1);
	line(&c);
	check("a row ends when R9 is made less than its line", c.row << 8 | c.line, 6 << 8);
	startAt(&c, type, 38, 4, 20);
	set(&c, 9, 1);
	line(&c);
	check("and so does the frame", c.row << 8 | c.line, 0);
	startAt(&c, type, 20, 7, 20);
	set(&c, 4, 10);
	line(&c);
	check("but not when R4 is less than its row", c.row << 8 | c.line, 21 << 8);
	startAt(&c, type, 38, 6, 20);
	set(&c, 5, 12);
	line(&c), line(&c);
	check("added lines are in the last row", c.row << 8 | c.line, 38 << 8);
	uint16_t const start = c.start;
	for (int i = 0; i < 11; i++) {
		line(&c);
	}
	check("and don't start another", c.row << 8 | c.line, 38 << 8 | 11);
	check("nor take another address", c.start, start);
	line(&c);
	check("and end after R5's", c.row << 8 | c.line, 0);
	startAt(&c, type, 38, 6, 20);
	set(&c, 5, 12);
	line(&c), line(&c), line(&c), line(&c), line(&c);
	set(&c, 5, 2);
	line(&c);
	check("or at once when R5 is made less", c.row << 8 | c.line, 0);
	startAt(&c, type, 38, 7, 20);
	set(&c, 9, 12);
	set(&c, 5, 12);
	line(&c);
	check("a last line changed back in time isn't one", c.row << 8 | c.line, 38 << 8 | 8);
	// A vertical sync asked for where the added lines start again from 0
	startAt(&c, type, 38, 2, 20);
	set(&c, 7, 38);
	set(&c, 5, 4);
	line(&c);
	check("no vertical sync inside the row", c.vsync, 0);
	to(&c, 38, 0, 1);
	check("but as the added lines begin", c.vsync && c.adjusting, 1);
}

// A sync asked for where one ends: a line of one character, all of it a sync's
static void endless(unsigned type) {
	struct Mc6845 c;
	mc6845Power(&c, type);
	for (unsigned r = 0; r < 16; r++) {
		set(&c, r, firmware[r]);
	}
	toVsync(&c);
	set(&c, 0, 0);
	set(&c, 2, 0);
	set(&c, 3, 1);
	for (unsigned i = 0; i < 100; i++) {
		mc6845Step(&c);
	}
	unsigned on = 0, again = 0;
	for (unsigned i = 0; i < 160; i++) {
		mc6845Step(&c);
		on += c.hsync != 0;
		again += c.hsync == 2;
	}
	check("characters in a sync that begins where it ends", on, type ? 160 : 80);
	check("where the machine sees it begin again", again, type == MC6845_UM6845R ? 10 : 0);
	// With one that isn't asked for there, it ends
	set(&c, 2, 5);
	for (unsigned i = 0; i < 20; i++) {
		mc6845Step(&c);
	}
	check("and it ends", c.hsync, 0);
}

int main(void) {
	hitachi();
	umc();
	motorola();
	amstrad(MC6845_AMS40489);
	amstrad(MC6845_AMS40226);
	for (unsigned type = 0; type < MC6845_TYPES; type++) {
		endless(type);
		struct Mc6845 c;
		mc6845Power(&c, type);
		for (unsigned r = 0; r < 16; r++) {
			set(&c, r, firmware[r]);
		}
		toVsync(&c);
		toVsync(&c);
		struct Counts n = frame(&c);
		bool const has = type == 0 || type >= 3;
		check("a frame's characters", n.length, 64 * 312);
		check("shown", n.shown, 40 * 200);
		check("horizontal syncs", n.hsyncs, 312);
		check("their length", n.hsync, 312 * 14);
		check("vertical sync's length", n.vsync, (has ? 8 : 16) * 64);
		check("first address", n.first, 0x3000);
		check("last address", n.last, 0x3000 + 999);
		check("cursor's lines", n.cursor, 8);
		to(&c, 3, 2, 46);
		check("a horizontal sync at R2", c.hsync, type < 3);
		check("counted from there", mc6845InSync(&c), 1);
		mc6845Step(&c);
		check("and a character on", c.hsync, 1);
		to(&c, 3, 2, 60);
		check("its end", c.hsync, type >= 3);
		check("and the count's", mc6845InSync(&c), 0);
		mc6845Step(&c);
		check("and a character on from that", c.hsync, 0);
		// At the line's last character, and as long as the line
		set(&c, 2, 63);
		to(&c, 5, 0, 63);
		check("one at the line's end", c.hsync, type < 3);
		mc6845Step(&c);
		check("goes on in the next", c.hsync, 1);
		set(&c, 2, 46);
		to(&c, 6, 0, 40);
		set(&c, 0, 13);
		set(&c, 2, 5);
		to(&c, 9, 0, 0);
		// Each ends where the next would begin: that one's lost on Hitachi's, so every other line has one. On the others it goes on
		// until its count comes round, 16 later, and the next is a line after that: 30 characters of 42
		unsigned most = 0;
		for (int i = 0; i < 84; i++) {
			most += c.hsync != 0;
			mc6845Step(&c);
		}
		check("one as long as the line", most, type ? 60 : 42);
		set(&c, 0, 63);
		set(&c, 2, 46);
		set(&c, 5, 6);
		toVsync(&c);
		check("with six lines more", frame(&c).length, 64 * 318);
		// The extra lines cut to none while they're being counted
		for (int i = 0; i < 200000 && c.adjust != 2; i++) {
			mc6845Step(&c);
		}
		set(&c, 5, 0);
		toVsync(&c);
		check("extra lines cut short", frame(&c).length, 64 * 312);
		set(&c, 5, 0);
		set(&c, 3, 0);
		toVsync(&c);
		n = frame(&c);
		check("sync lengths of 0, across", n.hsync, type >= 2 ? 312 * 16 : 0);
		check("and down", n.vsync, 16 * 64);
		set(&c, 12, 0x3F);
		set(&c, 13, 0xF0);
		toVsync(&c);
		check("an address past the end comes round", frame(&c).last, (0x3FF0 + 999) & 0x3FFF);
		mc6845Address(&c, 12);
		check("R12 read", mc6845Read(&c), type == 0 || type >= 3 ? 0x3F : 0);
		struct Mc6845 const saved = c;
		mc6845Loaded(&c);
		check("a state loaded otherwise than saved", memcmp(&saved, &c, sizeof(c)) != 0, 0);
		changes(type);
	}
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
