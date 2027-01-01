/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQULATORS_TAPE_H
#define ARQULATORS_TAPE_H

// Cassette images as the pulses a computer's tape input hears: .tap (the ZX Spectrum's: the bytes of each
// block the ROM saves), .tzx (and .cdt, the Amstrad CPC's, and .tsx, the MSX's: the same file) by the TZX 1.20
// specification, .cas (the MSX's: the bytes after each header tone, at 1200 baud), .uef
// (Acorn's: the BBC Micro's, Electron's and Atom's) by the UEF 0.10 specification, Commodore's .tap (the C64's,
// VIC-20's and C16's: how long each wave on the tape lasts), Sharp's .tap (the X1's: the level so many times a second)
// and .wav recordings, and NEC's .t88 and .cmt (the PC-8801's and PC-8001's: the bytes a serial chip makes of the tape,
// with the tones between them or, in a .cmt, without). An image is a list of
// blocks. A machine plays one by asking for its pulses in turn, each a level and how long it lasts, or takes a
// standard block's bytes at once in place of its ROM's loader.
//
// Times are in clocks of 3.5 MHz, as those formats count them, but a Commodore .tap's are in its computer's own: each
// tape says how many a second in hz; those of samples count one each, and NEC's are 4800 a second.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { ARQ_TAPE_HZ = 3500000 };

enum ArqTapeKind {
	// A pilot tone, two sync pulses, bytes and a pause, any of them empty: a pure tone and pure data too
	ARQ_TAPE_DATA,
	ARQ_TAPE_PULSES,    // pulses of given lengths
	ARQ_TAPE_DIRECT,    // samples of the level, a bit each
	ARQ_TAPE_PAUSE,     // silence; the tape stops at one with no length
	ARQ_TAPE_STOP_48K,  // the tape stops if the machine is a 48K
	ARQ_TAPE_LEVEL,     // sets the level
	ARQ_TAPE_JUMP,      // goes on from another block
	ARQ_TAPE_LOOP,      // the start of blocks played several times over
	ARQ_TAPE_LOOP_END,
	ARQ_TAPE_NOTE,      // plays nothing: text, groups, hardware
	// A pilot tone, bytes and a pause, as an MSX and Acorn's computers have them: each byte is a 0, its bits from the
	// lowest, perhaps a parity bit and a 1 or two, a 0 being two pulses and a 1 four, or as many times that as slowed says
	ARQ_TAPE_FRAMED,
	ARQ_TAPE_DECODED,   // pulses decoded from the file when it was opened (.tzx's CSW and generalized data)
	ARQ_TAPE_UNKNOWN,   // plays nothing, though it should: a block this doesn't know
	// Commodore's: whole waves, each low and then high for half its time. Its falling edges, all these computers hear,
	// are then as far apart as the file says, with one where each wave starts and one at the end of the last
	ARQ_TAPE_WAVES,
	ARQ_TAPE_HALF_WAVES, // the same, but each length is one level's, from high: the C16 hears both edges
	// NEC's, which play no pulses. pilotPulses is how long each lasts, in the tape's clocks
	ARQ_TAPE_SERIAL,    // bytes, 11 bits long each. number: the clocks of one, or 0 when the image doesn't say
	ARQ_TAPE_TONE,      // the carrier alone. number: 1 for a 1's, 0 for a 0's
	ARQ_TAPE_SILENCE,
};

struct ArqTapeBlock {
	uint8_t kind, id;            // id: the .tzx block's (0x10 for a .tap's); FRAMED: the kind of file it's the header of, or 0;
	                             // WAVES and HALF_WAVES: the .tap's version
	uint8_t lastBits;            // the bits used of the last byte
	uint16_t pilot, sync[2], zero, one;  // the lengths of the pulses (DIRECT: zero is a sample's)
	uint32_t pilotPulses;
	uint32_t at, size;           // its bytes in the file (PULSES: 16-bit lengths; DECODED: in pulses)
	uint32_t pause;              // in milliseconds
	uint8_t bits, parity, stops, slowed;  // FRAMED: a byte's bits; 0, 1 for odd or 2 for even; its 1s after; 4 at 300 baud
	int32_t number;              // LOOP: how many times; JUMP: the block to go to; LEVEL: the level
};

// The computers a Commodore .tap says it's for, by its numbers
enum ArqTapeComputer { ARQ_TAPE_C64, ARQ_TAPE_VIC20, ARQ_TAPE_C16, ARQ_TAPE_PET, ARQ_TAPE_CBM2, ARQ_TAPE_CBM2_FAST };

struct ArqTape {
	uint8_t* file;
	size_t size;
	struct ArqTapeBlock* blocks;
	uint32_t count;
	uint32_t hz;                 // clocks a second: ARQ_TAPE_HZ, or a Commodore computer's, or the samples'
	bool samples;                // it is samples alone, hz a second: one DIRECT block, for a machine that winds it (arqTapeSample)
	bool serial;                 // NEC's: its blocks are the last three kinds
	uint8_t computer, video;     // a Commodore .tap's: the computer, and 0 for PAL, 1 NTSC, 2 the first NTSC, 3 PAL-N
	uint32_t* pulses;            // the DECODED blocks': each its clocks and, in the top two bits, its level
	uint32_t pulseCount, pulseRoom;
};

// Where a tape is, for a save state: nothing in it points outside.
struct ArqTapeAt {
	uint32_t block, pulse, byte;  // byte is 0 until the block's data starts
	uint32_t loopBlock, loopsLeft;
	uint8_t stage, bit, half, level;
};

enum ArqTapeEvent {
	ARQ_TAPE_PULSE,     // a pulse: *level for *clocks
	ARQ_TAPE_STOP,      // the tape stops here (*level is low), to go on from here
	ARQ_TAPE_END,       // nothing left (*level is low)
};

// A tape from an image's bytes (copied); NULL when they aren't one.
struct ArqTape* arqTapeOpen(const uint8_t* data, size_t size);
void arqTapeClose(struct ArqTape* tape);
// At the start of a block (0 for the tape's; past the last for its end).
void arqTapeSeek(struct ArqTapeAt* at, uint32_t block);
// The next pulse, moving on past it.
enum ArqTapeEvent arqTapeNext(const struct ArqTape* tape, struct ArqTapeAt* at, bool is48k, uint32_t* clocks, uint8_t* level);
// At a FRAMED block's first byte, with so many pulses of its pilot tone before it (at most all of them).
void arqTapeCue(const struct ArqTape* tape, struct ArqTapeAt* at, uint32_t block, uint32_t pilotPulses);
// The byte of a FRAMED block that comes next, from its pilot tone on, taken at once: false when that's past its last,
// in the middle of one (but for its stop bits, which are the end of it) or not in such a block.
bool arqTapeByte(const struct ArqTape* tape, struct ArqTapeAt* at, uint8_t* byte);
// How many samples a tape of them has, and the level of one (0 past its end).
uint32_t arqTapeSamples(const struct ArqTape* tape);
bool arqTapeSample(const struct ArqTape* tape, uint32_t which);
// For a machine that plays pulses: turns a tape of samples into a block of them for each part, with the silence after it.
// False, and the tape is of no use, when there's nothing on it. Any other tape stays as it is.
bool arqTapeToPulses(struct ArqTape* tape);
// The next block from one on that plays something, or tape->count. A jump ahead is followed; one back is passed over, as a
// tape of several programs has one after each, to its start, and the next program comes after it.
uint32_t arqTapePlays(const struct ArqTape* tape, uint32_t block);
// Whether a block is one the Spectrum's ROM can load: whole bytes at about its speed, after a pilot tone.
bool arqTapeStandard(const struct ArqTapeBlock* block);
// After a save state is put back: a position the tape hasn't got becomes its end.
void arqTapeLoaded(const struct ArqTape* tape, struct ArqTapeAt* at);

#endif
