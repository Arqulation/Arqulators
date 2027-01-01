/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef ARQULATORS_OSK_H
#define ARQULATORS_OSK_H

// The on-screen keyboard, from arqCLSC's keypads: a machine's keyboard or keypads drawn over the bottom of
// its picture, for a player with only a pad. Its keys are laid out on pages, which the core makes; the core
// gives it those the machine has and the pad's buttons each frame, and presses each key it reports held.
// The D-pad moves one highlight and A presses it. The sticks move two, one on each half of the keyboard, and
// L2 and R2 press theirs, so two thumbs type. (A page with fewer than six keys in its longest row, a keypad,
// has the one highlight, which either stick moves and either trigger presses.)
// Without sticks, oskPadThumbs has two thumbs type on the buttons: the D-pad moves the left highlight and the
// face buttons the right one, by where they are, and L and R press them. On a touch screen two fingers type on the
// keys themselves, one holding Shift while the other types.
// A finger holds the key it came down on until it lifts, wherever it slides. Two taps on Shift, Ctrl or the like,
// with a finger or a button, hold it, as Y does, and the next lets it go; which keys those are is told by their
// labels (isModifier in osk.c lists them) and the Shifts' marks.
// Everything it keeps between frames is in OSK_STATE_SIZE bytes of the save states, so run-ahead, rewind and
// netplay replay it.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libretro.h"

// A key: its label (capitals, digits and signs; ^ ~ { } are the arrows up, down, left and right), its row, where it
// is across the row and how wide, in half keys (or any unit the page keeps to), and what it presses: a target
// (which keyboard or keypad) and its code there, both the core's own.
// A label can say something else while a Shift is held: "1\n!" is 1, and ! with Shift; a second Shift's (Symbol
// Shift, say) comes after another \n, and "A\n\nDEL" has only that one. The Shifts themselves are the keys marked
// "SHIFT\n\1" and "SYM\n\2". \3 \4 \5 \6 are the signs whose own characters are arrows here: caret, tilde, { and }.
struct OskKey {
	const char* label;
	uint8_t row, x, width;
	uint8_t target;
	uint32_t code;
};

struct OskPage {
	const char* title;
	const struct OskKey* keys;
	unsigned count;
	// The labels of the keys X and Start press wherever the highlight is, or NULL: the one that deletes and
	// the one that enters
	const char* erase;
	const char* enter;
};

// The pad's buttons as the keypad reads them
enum {
	OSK_UP = 1 << 0, OSK_DOWN = 1 << 1, OSK_LEFT = 1 << 2, OSK_RIGHT = 1 << 3, OSK_PRESS = 1 << 4,
	OSK_LATCH = 1 << 5, OSK_PREVIOUS = 1 << 6, OSK_NEXT = 1 << 7, OSK_TOGGLE = 1 << 8,
	// A button of the toggle held (one of the two of a chord): pad 1 isn't the game's again until it's let go
	OSK_HOLDING = 1 << 9,
	// R3 or the handle: to the picture's other end
	OSK_MOVE = 1 << 14,
	// L2 and R2, X and Start
	OSK_LEFT_PRESS = 1 << 10, OSK_RIGHT_PRESS = 1 << 11, OSK_ERASE = 1 << 12, OSK_ENTER = 1 << 13,
	// The left stick's four ways as OSK_UP to OSK_RIGHT, then the right one's
	OSK_LEFT_STICK = 16, OSK_RIGHT_STICK = 20,
};

// A PC's US keyboard, for a core that reads the player's as one: two pages, whose keys' target is OSK_PC and
// codes libretro's (RETROK_*)
enum { OSK_PC = 0xFF };
extern const struct OskPage oskPcKeyboard, oskPcNumbers;

// The key a frontend of ours opens and closes it with, from its menu or a button on a touch screen: a key no machine
// has, asked for with index 1, by which that frontend knows that there's a keyboard to open. (Others take no notice
// of a key's index: a player with this key can open it too.) oskButtons asks for it.
// With the same index it asks for OSK_TOP_KEY while the keypad is at the top of the picture, for that frontend to know;
// the answer is of no use.
enum { OSK_OPEN_KEY = RETROK_EURO, OSK_TOP_KEY = RETROK_UNDO, OSK_OPEN_INDEX = 1 };

enum { OSK_PAGES_MOST = 8, OSK_KEYS_MOST = 128, OSK_STATE_SIZE = 40 };

// The console's pages (none for a console without a keypad); the keypad starts closed unless the pages
// are the ones it already has
void oskUse(const struct OskPage* const* pages, unsigned count);
bool oskHas(void);
// Whether two thumbs type on the D-pad and the face buttons (an option of the core's; off at first)
void oskPadThumbs(bool on);
// Which buttons press the highlighted keys; the other two then do what these did (the pages with sticks; delete and
// hold with two thumbs on the buttons). Auto is L2 and R2 with sticks, L and R on the buttons. The option is
// <core>_osk_type, "Keyboard Typing Buttons": auto "Auto" (the default), l_r "L and R" and l2_r2 "L2 and R2".
enum OskType { OSK_TYPE_AUTO, OSK_TYPE_L_R, OSK_TYPE_L2_R2 };
void oskTypeWith(enum OskType buttons);
// Pad port's buttons and sticks, and the fingers on the picture (as last drawn), as oskUpdate takes them;
// toggle is whether the core's button that opens the keyboard is held. Only the toggle counts while the game
// has the pad.
unsigned oskButtons(retro_input_state_t state, unsigned port, bool toggle);
// The page it opens on from the next frame's buttons, for a core with a button for each; -1, as at first, for the one it
// was left on. (Not in the state: the core says it anew each frame, by the buttons.)
void oskStartOn(int page);
// The page that is open, or -1
int oskPage(void);
// The core's L closes the first page, which its line of buttons then says. On the others L is the keyboard's as ever
void oskFirstOnL(bool on);
// A frame's buttons (OSK_*): opens or closes the keypad, moves its highlight, presses and latches keys
void oskUpdate(unsigned buttons);
// Whether the keypad is open, or closed but waiting for its buttons to be let go (the game gets no
// pad 1 then)
bool oskOpen(void);
bool oskTakesPad(void);
// Calls press for each key held (the one pressed and those latched)
void oskForEachDown(void (*press)(const struct OskKey*));
// Whether a key with this target and code is held
bool oskHeld(uint8_t target, uint32_t code);
// How much of the picture the keys hide, in percent: 50 unless set, 100 for keys nothing shows through. The option is
// <core>_osk_opacity, "Keyboard Opacity", with these values (the default "50").
#define OSK_OPACITY_VALUES \
	{ "10", "10%" }, { "20", "20%" }, { "30", "30%" }, { "40", "40%" }, { "50", "50%" }, \
	{ "60", "60%" }, { "70", "70%" }, { "80", "80%" }, { "90", "90%" }, { "100", "100%" }
void oskOpacity(unsigned percent);
// Whether the picture's pixels are square whatever its size, as on a phone or a toy with a panel of its own.
// Unless set, a picture 480 or more wide but under 400 high is taken for an old computer's, whose pixels are
// narrow, and gets keys and letters of double width.
void oskSquarePixels(bool square);
// Whether it's over the top of the picture, for what a game or a machine shows at the bottom. The option is named
// <core>_osk_place, "Keyboard Position", with the values bottom (the default) and top. The player moves it to the other
// end with R3 or a finger on the handle in the title's right corner, until the game is closed; the app's touch controls
// keep out of the keys' way. oskDraw then returns the first row under the keypad, 0 when it's
// closed, and every pixel above that row is drawn.
void oskAtTop(bool top);
// Whether it's there now, by the option or moved: what the row oskDraw returns means
bool oskIsAtTop(void);
// Draws the keypad over the bottom of a frame (RGB565, or XRGB8888 with its top byte 0xFF; its rows stride
// pixels apart) and returns the first row it covers, height when it's closed. The picture shows through, so
// the frame has to be drawn anew each time; a core whose picture is on the GPU sets oskOpacity(100), when every
// pixel from there down is drawn, draws into a buffer of its own and blends those rows on top itself.
unsigned oskDraw(uint16_t* frame, unsigned stride, unsigned width, unsigned height);
unsigned oskDraw32(uint32_t* frame, unsigned stride, unsigned width, unsigned height);
// The state, OSK_STATE_SIZE bytes; loading from fewer (an older state's) leaves the keypad closed
void oskSave(uint8_t* out);
void oskLoad(const uint8_t* in, size_t size);

#endif
