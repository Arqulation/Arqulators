/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_UPD7220_H
#define ARQULATORS_UPD7220_H

// NEC's uPD7220A graphics display controller, for the PC-98 and any other machine with one: its queue of commands, its syncs, where each
// line of the picture is from, and its lines, arcs, rectangles and fills. The memory is the machine's: each of the chip's cycles that changes a
// word is handed to it, so that whatever stands between the two on a board has its say, and the machine makes the picture.
//
// From NEC's data sheet (Intelligent Peripheral Devices, 1989), its user's manual (1985) and its design manual (1982). Checked by
// tests/upd7220test.c with what those work out; not against a chip yet.
//
// Time is in the chip's own clocks (2xWCLK), two to a word displayed and four to a word changed. struct Upd7220 is a save state's: nothing in
// it points outside.
//
// Not here: DMA (its commands do nothing), the light pen, interlaced fields, and the time a command takes to be understood, which the manuals
// don't give.

#include <stdbool.h>
#include <stdint.h>

enum { UPD7220_QUEUE = 16 };
enum Upd7220Logic { UPD7220_REPLACE, UPD7220_COMPLEMENT, UPD7220_RESET, UPD7220_SET };
enum Upd7220Status {
	UPD7220_READY = 1, UPD7220_FULL = 2, UPD7220_EMPTY = 4, UPD7220_DRAWING = 8, UPD7220_DMA = 0x10, UPD7220_VSYNC = 0x20, UPD7220_BLANK = 0x40, UPD7220_PEN = 0x80,
};

struct Upd7220 {
	// The queue: commands and parameters, or what is read
	uint8_t queue[UPD7220_QUEUE], isCommand[UPD7220_QUEUE];
	uint8_t first, count, reading;
	uint8_t command, given;          // the command that is being followed, and how many parameters it has had
	uint8_t parameters[16];
	uint8_t memory[16];              // its parameter RAM
	// SYNC's and what else is set
	uint8_t mode;                    // P1 as it is
	uint8_t shown, master;
	uint8_t blankIsVertical;         // of which blanking the status tells
	uint8_t zoom;
	uint8_t cursor[3];               // CCHAR's
	uint8_t wide, repeated;          // a word written as it is; WDAT's DC is of the first one only
	uint8_t twice;                   // the machine's: 1 when a word has two of the display's cycles, which the pitch counts
	uint16_t across, front, sync, back;      // a line's words: displayed, and after them
	uint16_t down, below, syncLines, above;  // a frame's lines, the same way
	uint16_t pitch;
	// The figure's
	uint8_t figure, direction;       // FIGS' first parameter: which, and which way
	uint8_t logic, type;             // the last WDAT's or RDAT's
	uint8_t drawing;                 // 0 none, else enum in upd7220.c
	uint8_t pixels;                  // GD: in mixed mode the figure is of dots
	uint16_t dc, d, d2, d1, dm;
	uint16_t mask, pattern;
	uint16_t reserved;
	uint32_t place;                  // EAD
	uint32_t step, side, row;        // how far it has got
	// The beam's
	uint32_t column;                 // the words of the line so far
	uint32_t line;                   // from the first displayed
	uint32_t part;                   // clocks that were too few for a word
	uint32_t spare;                  // and for a cycle of the drawing
	uint32_t frames;
};

// What the machine does with a word: change the bits of `mask` by `logic` as `pattern` has them, or only give it
typedef uint16_t Upd7220Access(void* on, uint32_t place, uint16_t mask, uint16_t pattern, enum Upd7220Logic logic, bool reads);
static inline uint16_t upd7220Change(uint16_t was, uint16_t mask, uint16_t pattern, enum Upd7220Logic logic) {
	unsigned const set = pattern & mask;
	return (uint16_t) (logic == UPD7220_REPLACE ? (was & ~mask) | set : logic == UPD7220_COMPLEMENT ? was ^ set : logic == UPD7220_RESET ? was & ~set : was | set);
}

void upd7220Power(struct Upd7220* g);
// Its two addresses: the status and a parameter at 0, what it gives and a command at 1
uint8_t upd7220Status(const struct Upd7220* g);
uint8_t upd7220Read(struct Upd7220* g);
void upd7220Write(struct Upd7220* g, bool command, uint8_t data);
// So many clocks go by
void upd7220Run(struct Upd7220* g, uint32_t clocks, Upd7220Access* access, void* on);
// The clocks until its vertical sync begins or ends or a line does, whichever is first; UINT32_MAX when it has no syncs
uint32_t upd7220Next(const struct Upd7220* g);
uint32_t upd7220NextSync(const struct Upd7220* g);   // the same to the end of the line that the picture's sync comes after
bool upd7220InSync(const struct Upd7220* g);
// The other chip's vertical sync begins, which one that isn't the master follows
void upd7220Follow(struct Upd7220* g);

// What a displayed line is from
struct Upd7220Line {
	uint32_t place;                  // its first word
	uint8_t scan;                    // which line of its row of characters
	uint8_t image, wide;             // the partition's two bits
	bool shown;
};
struct Upd7220Line upd7220Line(const struct Upd7220* g, unsigned line);
// After a save state is put back: what it says brought into range
void upd7220Loaded(struct Upd7220* g);

#endif
