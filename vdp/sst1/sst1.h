/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_SST1_H
#define ARQULATORS_SST1_H

// 3Dfx's SST-1, the Voodoo Graphics: the FBI and one TREX, from their specification (revision 1.61). It is a card of 16 MB of addresses and
// nothing else: 4 MB of registers, 4 of the frame buffer and 8 to write textures to.
//
// Its time is its own clock's, 50 MHz, and only goes forward. What is written waits in its FIFO until the engine has done all before it, so
// that a program that draws after asking for the buffers to be swapped draws into the right one. Every pixel goes through the pipeline's
// arithmetic as the diagrams have it, to the bit; what they don't say (the dither's order, how the edges and the level of detail are rounded)
// is what the mathematics gives, and not checked against a card.
//
// struct Sst1 is a save state's: nothing in it points outside. The memory is the machine's, SST1_MEMORY bytes, and is one too.
//
// Not here: interleaved cards, triple buffering, a second TREX, the video filter, 24-bit video.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	SST1_CLOCK = 50000000,
	SST1_FRAME_SIZE = 2 << 20, SST1_TEXTURE_SIZE = 2 << 20,
	SST1_ENTRIES = 1 << 16,              // the FIFO's, eight bytes each
	SST1_TEXTURES = SST1_FRAME_SIZE, SST1_FIFO = SST1_TEXTURES + SST1_TEXTURE_SIZE,
	SST1_MEMORY = SST1_FIFO + SST1_ENTRIES * 8,
	SST1_PAGE = 12,
	SST1_WIDTH = 800, SST1_HEIGHT = 600,  // the most of a picture
};
enum { SST1_R, SST1_G, SST1_B, SST1_Z, SST1_A, SST1_S, SST1_T, SST1_W, SST1_TW, SST1_PARAMETERS };   // (1/W is in both chips)

struct Sst1 {
	uint64_t now;                    // as far as it has been run
	uint64_t free;                   // when the engine is done with what it has
	uint64_t retrace;                // when the next vertical sync starts
	uint64_t synced;                 // and the last one did
	uint32_t period, active;         // a picture's clocks, and its sync's
	uint32_t first, count;           // the FIFO's
	uint32_t regs[256];              // as written, by address
	int32_t vertex[3][2];            // in sixteenths
	int32_t start[SST1_PARAMETERS], dx[SST1_PARAMETERS], dy[SST1_PARAMETERS];
	uint32_t counted[5];             // pixels in, failed by colour, depth and alpha, and out
	uint32_t texture[40];            // the TREX's registers, from textureMode on
	uint32_t palette[256];
	uint32_t clut[33];
	uint32_t init, base;             // initEnable and memBaseAddr of the configuration
	uint8_t pll[16][2];              // the DAC's clocks
	uint8_t dac[8];
	uint8_t dacRead, half;           // what was read of it, and which half of a clock is next
	uint8_t front;                   // the buffer shown
	uint8_t pending;                 // the swaps asked for
	uint8_t waiting;                 // the engine is at one
	uint8_t retraces;                // since the last swap
	uint8_t command, line;           // the configuration's memory enable and interrupt line
	uint8_t shown;                   // pictures so far
	uint8_t reserved[3];
};

// The memory, and a byte for each page of it that is set to 0xff when it is written
struct Sst1Memory {
	uint8_t* bytes;
	uint8_t* touched;
	uint32_t* picture;               // where each picture is drawn at its sync, SST1_WIDTH to a row, or NULL
};

void sst1Power(struct Sst1* s, const struct Sst1Memory* m);
// Up to a time
void sst1Run(struct Sst1* s, const struct Sst1Memory* m, uint64_t now);
// An access of 1, 2 or 4 bytes at an offset into its addresses. `now` is when, and becomes when it is over: the bus waits while the FIFO is
// full, and to read the frame buffer until all has been drawn
void sst1Write(struct Sst1* s, const struct Sst1Memory* m, uint32_t at, unsigned bytes, uint32_t data, uint64_t* now);
uint32_t sst1Read(struct Sst1* s, const struct Sst1Memory* m, uint32_t at, unsigned bytes, uint64_t* now);
// Whether the next access could wait
static inline bool sst1CouldWait(const struct Sst1* s, uint32_t at) {
	return s->count >= 48 || (((at >> 22) & 3) == 1 && (s->count || s->waiting || s->free > s->now));
}
uint32_t sst1Config(struct Sst1* s, uint64_t now, unsigned at);
void sst1SetConfig(struct Sst1* s, unsigned at, unsigned bytes, uint32_t data);
// Whether it has the monitor, and not the VGA whose picture goes through it, and its picture's size
static inline bool sst1Shows(const struct Sst1* s) { return s->regs[0x210 / 4] & 1; }
unsigned sst1Width(const struct Sst1* s);
unsigned sst1Height(const struct Sst1* s);
// After a save state's registers are put back: what it says brought into range. (Its memory may come after)
void sst1Loaded(struct Sst1* s, const struct Sst1Memory* m);

// Drawing on a thread of its own, or not, from the next sst1Power or sst1Loaded on. What it all comes to is the same, but only for one card at
// a time, and the machine has to ask before it looks:
void sst1Thread(bool wanted);
// at the memory, or to save the state or put one back, until all has been drawn,
void sst1Settle(struct Sst1* s);
// or at the picture, until the last one has
void sst1Shown(struct Sst1* s);

#endif
