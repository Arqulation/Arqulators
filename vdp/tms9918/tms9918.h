/* Copyright (c) 2004-2025 ares team, Near et al
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Ported from ares (ISC); see LICENSES/ISC-ares.txt. */
#ifndef ARQULATORS_TMS9918_H
#define ARQULATORS_TMS9918_H

#include <stdint.h>

// The Texas Instruments TMS9918A and TMS9929A video display processors, from arqGEN's SG-1000, a
// port of ares's (component/video/tms9918), for arqMOS's CreatiVision: its state. Its steps and ports
// are in tms9918.inc, which each machine includes with its hooks defined (tms9918.inc lists them).
//
// It draws a line at a time into the machine's picture, each line TMS9918_DOTS dots wide: the
// background colour's border, with the 256 dots of the display TMS9918_LEFT dots in.

enum { TMS9918_DOTS = 284, TMS9918_LEFT = 13 };
// The lines in a frame: the TMS9918A's (60 Hz) and the TMS9929A's (50 Hz)
enum { TMS9918_LINES_NTSC = 262, TMS9918_LINES_PAL = 313 };

struct Tms9918 {
	// Where it is in its line: 0 at the start, 1 before pixel x, 2 after the pixels, 3 at the end.
	uint8_t stage;
	uint32_t x;
	uint8_t vram[16384];
	struct {
		struct {
			uint8_t nameTableAddress, colorTableAddress, patternTableAddress;
		} io;
		uint8_t color;
	} background;
	struct {
		struct {
			int32_t x, y;
			uint8_t pattern, color;
		} objects[4];
		struct {
			uint8_t zoom, size, attributeTableAddress, patternTableAddress;
			uint8_t overflowIndex, overflow, collision;
		} io;
		uint8_t color;
	} sprite;
	struct {
		struct {
			uint8_t displayEnable, externalSync, colorBackground, colorForeground;
		} io;
		int32_t output;  // the line being drawn, as an offset into the picture (-1: none yet)
	} dac;
	struct {
		uint8_t enable, pending;
	} irqFrame;
	struct {
		uint16_t vcounter;
		uint8_t hcounter, controlLatch;
		uint16_t controlValue;
		uint8_t vramLatch, videoMode, vramMode;
	} io;
	// TMS9918_LINES_NTSC or TMS9918_LINES_PAL, set by the machine (Power keeps it)
	uint16_t lines;
};

// When the CPU's last access to the video RAM is done, for a machine that wants what comes of the next one being too
// soon (TMS9918_ACCESS in tms9918.inc). Apart from the rest, so that one that doesn't has the state it had.
struct Tms9918Access {
	int32_t done;      // twice a clock into the frame, 1368 a line
	uint16_t address;  // where it was
	uint8_t kind;      // 1 a write, 2 a read, 0 none that matters now
	uint8_t age;       // the lines until it can't any more
	uint8_t latch;     // the byte read before the one being fetched
	uint8_t lost;      // the frame's flag is to be cleared as it's set
};

#endif
