/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The on-screen keyboard's two thumbs, one highlight, delete and enter keys and states, old ones too. With a
// folder given, pictures of it there.
#include "osk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY(label, row, x, w) { label, row, x, w, 0, 0 }
static const struct OskKey keys[] = {
	KEY("ESC", 0, 0, 2), KEY("1", 0, 2, 2), KEY("2", 0, 4, 2), KEY("3", 0, 6, 2), KEY("4", 0, 8, 2), KEY("5", 0, 10, 2),
	KEY("6", 0, 12, 2), KEY("7", 0, 14, 2), KEY("8", 0, 16, 2), KEY("9", 0, 18, 2), KEY("0", 0, 20, 2), KEY("-", 0, 22, 2),
	KEY("BS", 0, 24, 3),
	KEY("TAB", 1, 0, 3), KEY("Q", 1, 3, 2), KEY("W", 1, 5, 2), KEY("E", 1, 7, 2), KEY("R", 1, 9, 2), KEY("T", 1, 11, 2),
	KEY("Y", 1, 13, 2), KEY("U", 1, 15, 2), KEY("I", 1, 17, 2), KEY("O", 1, 19, 2), KEY("P", 1, 21, 2), KEY("RETURN", 1, 23, 4),
	KEY("CTRL", 2, 0, 4), KEY("A", 2, 4, 2), KEY("S", 2, 6, 2), KEY("D", 2, 8, 2), KEY("F", 2, 10, 2), KEY("G", 2, 12, 2),
	KEY("H", 2, 14, 2), KEY("J", 2, 16, 2), KEY("K", 2, 18, 2), KEY("L", 2, 20, 2), KEY(";", 2, 22, 2), KEY("'", 2, 24, 2),
	KEY("SHIFT", 3, 0, 5), KEY("Z", 3, 5, 2), KEY("X", 3, 7, 2), KEY("C", 3, 9, 2), KEY("V", 3, 11, 2), KEY("B", 3, 13, 2),
	KEY("N", 3, 15, 2), KEY("M", 3, 17, 2), KEY(",", 3, 19, 2), KEY(".", 3, 21, 2), KEY("/", 3, 23, 2),
	KEY("SPACE", 4, 7, 13),
};
static const struct OskKey padKeys[] = {
	KEY("1", 0, 0, 2), KEY("2", 0, 2, 2), KEY("3", 0, 4, 2), KEY("4", 1, 0, 2), KEY("5", 1, 2, 2), KEY("6", 1, 4, 2),
	KEY("7", 2, 0, 2), KEY("8", 2, 2, 2), KEY("9", 2, 4, 2), KEY("*", 3, 0, 2), KEY("0", 3, 2, 2), KEY("#", 3, 4, 2),
};
static const struct OskPage board = { "KEYBOARD", keys, sizeof(keys) / sizeof(*keys), "BS", "RETURN" };
static const struct OskPage pad = { "KEYPAD", padKeys, sizeof(padKeys) / sizeof(*padKeys), NULL, NULL };
static const struct OskPage* const both[] = { &board, &pad };

static char down[1024];
static void press(const struct OskKey* k) { strcat(strcat(down, k->label), " "); }
static const char* held(unsigned buttons) {
	oskUpdate(buttons);
	down[0] = 0;
	oskForEachDown(press);
	return down;
}

static int failures;
static void want(const char* what, const char* got, const char* wanted) {
	if (strcmp(got, wanted)) {
		printf("%s: \"%s\", not \"%s\"\n", what, got, wanted);
		failures++;
	}
}

// A pad with some buttons held, by libretro's numbers, and two fingers
static unsigned padHeld;
static int fingers[2][3];
static bool openKey;
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id) {
	(void) port;
	if (device == RETRO_DEVICE_JOYPAD) return padHeld >> id & 1;
	if (device == RETRO_DEVICE_KEYBOARD) return openKey && index == OSK_OPEN_INDEX && id == OSK_OPEN_KEY;
	if (device != RETRO_DEVICE_POINTER || index > 1) return 0;
	return (int16_t) (id == RETRO_DEVICE_ID_POINTER_PRESSED ? fingers[index][0] : fingers[index][id == RETRO_DEVICE_ID_POINTER_X ? 1 : 2]);
}
static const char* padDown(unsigned buttons) { padHeld = buttons; return held(oskButtons(input, 0, false)); }
static void finger(unsigned which, int x, int y, int width, int height) {
	fingers[which][0] = 1;
	fingers[which][1] = (2 * x + 1) * 0x7FFF / width - 0x7FFF;
	fingers[which][2] = (2 * y + 1) * 0x7FFF / height - 0x7FFF;
}

static void toggle(void) {
	for (int i = 0; i < 12; i++) oskUpdate(0);
	oskUpdate(OSK_TOGGLE);
	for (int i = 0; i < 12; i++) oskUpdate(0);
}

static void picture(const char* folder, const char* name, unsigned w, unsigned h) {
	uint16_t* const frame = malloc(w * h * 2);
	for (unsigned i = 0; i < w * h; i++) frame[i] = (uint16_t) ((i / w / 8 + i % w / 8) % 2 ? 0x3A7F : 0x4C1F);
	oskDraw(frame, w, w, h);
	char path[512];
	snprintf(path, sizeof(path), "%s/%s-%ux%u.ppm", folder, name, w, h);
	FILE* const f = fopen(path, "wb");
	if (f) {
		fprintf(f, "P6 %u %u 255\n", w, h);
		for (unsigned i = 0; i < w * h; i++) {
			uint16_t const p = frame[i];
			unsigned char const rgb[3] = { (unsigned char) (p >> 11 << 3), (unsigned char) ((p >> 5 & 63) << 2), (unsigned char) ((p & 31) << 3) };
			fwrite(rgb, 1, 3, f);
		}
		fclose(f);
	}
	free(frame);
}

int main(int argc, char** argv) {
	unsigned const LR = OSK_RIGHT << OSK_LEFT_STICK, RL = OSK_LEFT << OSK_RIGHT_STICK, RU = OSK_UP << OSK_RIGHT_STICK;
	uint8_t state[OSK_STATE_SIZE], again[OSK_STATE_SIZE];
	// The frontend's own key opens and closes it, and does nothing on a console without a keyboard
	oskUse(NULL, 0);
	openKey = true;
	want("key without a keyboard", oskButtons(input, 0, false) ? "pressed" : "", "");
	oskUse(both, 2);
	padDown(0);
	padDown(0);
	want("opened by the key", oskOpen() ? "open" : "closed", "open");
	openKey = false;
	padDown(0);
	want("typing after the key", padDown(1u << RETRO_DEVICE_ID_JOYPAD_L2), "S ");
	padDown(0);
	for (int i = 0; i < 12; i++) padDown(0);
	openKey = true;
	padDown(0);
	want("closed by the key", oskOpen() ? "open" : "closed", "closed");
	want("the game's pad kept while it's held", oskTakesPad() ? "taken" : "given", "taken");
	openKey = false;
	padDown(0);
	want("the game's pad back", oskTakesPad() ? "taken" : "given", "given");
	toggle();
	// Each trigger types its own thumb's key, both at once too
	want("left home", held(OSK_LEFT_PRESS), "S ");
	want("let go", held(0), "");
	want("right home", held(OSK_RIGHT_PRESS), "K ");
	want("both", held(OSK_RIGHT_PRESS | OSK_LEFT_PRESS), "S K ");
	held(0);
	// A step each; the left thumb stops at its half's edge
	held(LR); held(0);
	want("left step", held(OSK_LEFT_PRESS), "D ");
	held(0);
	held(RU); held(0);
	want("right up", held(OSK_RIGHT_PRESS), "O ");
	held(0);
	for (int i = 0; i < 200; i++) held(LR);
	want("left's edge", held(LR | OSK_LEFT_PRESS), "G ");
	held(0);
	for (int i = 0; i < 200; i++) held(RL);
	want("right's edge", held(RL | OSK_RIGHT_PRESS), "Y ");
	held(0);
	// A key held stays the same while its stick moves on
	held(OSK_LEFT_PRESS); held(OSK_LEFT_PRESS | OSK_LEFT << OSK_LEFT_STICK);
	want("held while moving", held(OSK_LEFT_PRESS), "G ");
	held(0);
	// One thumb's key held, the other types, and the same button lets the held one go
	held(OSK_LATCH); held(0);
	want("held by one", held(OSK_RIGHT_PRESS), "Y F ");
	held(0); held(OSK_LATCH);
	want("let go after the other typed", held(0), "");
	held(OSK_LATCH);
	want("then the last one's is held", held(0), "Y ");
	held(OSK_LATCH);
	want("and let go", held(0), "");
	// A second key can be held once the thumb has left the first
	held(OSK_LEFT_PRESS); held(0); held(OSK_LATCH); held(OSK_LEFT << OSK_LEFT_STICK); held(0); held(OSK_LATCH);
	want("two held", held(0), "D F ");
	held(OSK_LATCH); held(LR); held(0); held(OSK_LATCH);
	want("both let go", held(0), "");
	// The state keeps it all, and reads back as saved
	held(OSK_RIGHT_PRESS | LR);
	oskSave(state); held(0); oskLoad(state, sizeof(state)); oskSave(again);
	if (memcmp(state, again, sizeof(state))) { printf("the state changed\n"); failures++; }
	want("after a load", held(OSK_RIGHT_PRESS | LR), "Y ");
	held(0);
	if (argc > 1) { picture(argv[1], "thumbs", 256, 192); picture(argv[1], "thumbs", 320, 240); picture(argv[1], "thumbs", 512, 212); picture(argv[1], "thumbs", 640, 480); picture(argv[1], "thumbs", 640, 200); picture(argv[1], "thumbs", 160, 192); }
	// X and Start, and a latch
	want("delete", held(OSK_ERASE), "BS "); held(0);
	want("enter", held(OSK_ENTER), "RETURN "); held(0);
	// The D-pad goes on from the thumb moved last, and rounds the row
	held(OSK_DOWN); held(0);
	want("d-pad", held(OSK_PRESS), "G "); held(0);
	held(OSK_LATCH); held(OSK_UP); held(0);
	want("latched and pressed", held(OSK_PRESS), "Y G "); held(0);
	if (argc > 1) picture(argv[1], "one", 256, 192);
	// A keypad: either stick, either trigger, one highlight
	held(OSK_NEXT); held(0); held(OSK_LATCH);
	want("page 2", held(OSK_RIGHT_PRESS), "G 1 "); held(0);
	held(OSK_LATCH); held(LR); held(0); held(RL << 1 | OSK_DOWN << OSK_RIGHT_STICK); held(0);
	if (argc > 1) picture(argv[1], "keypad", 160, 192), picture(argv[1], "keypad", 320, 240);
	// A key held with the D-pad is under its half's thumb once the thumbs type, for the same button to let go
	oskUse(NULL, 0); oskUse(both, 2); toggle();
	for (int i = 0; i < 3; i++) { held(OSK_DOWN); held(0); }
	held(OSK_LATCH);
	want("held with the D-pad", held(0), "SHIFT ");
	want("a thumb types with it", held(OSK_RIGHT_PRESS), "K SHIFT "); held(0); held(OSK_LATCH);
	want("and it is let go", held(0), "");
	held(OSK_LATCH);
	want("then the thumb's own is held", held(0), "K "); held(OSK_LATCH); held(0);
	// Version 1's state: open, page 1, on its key 5, one latched
	oskUse(NULL, 0); oskUse(both, 2);
	uint8_t old[OSK_STATE_SIZE] = { 'O', 'S', 'K', 1, 1, 0, 0, 0, 0xFF, 0, 0, 5 };
	old[19] = 2;
	oskLoad(old, sizeof(old));
	want("an old state", held(OSK_PRESS), "1 5 "); held(0);
	// Any bytes load without harm
	srand(1);
	for (int i = 0; i < 200000; i++) {
		for (unsigned b = 4; b < sizeof(state); b++) state[b] = (uint8_t) rand();
		memcpy(state, (uint8_t[4]) { 'O', 'S', 'K', (uint8_t) (1 + i % 2) }, 4);
		oskLoad(state, sizeof(state));
		for (int f = 0; f < 4; f++) held((unsigned) rand() ^ (unsigned) rand() << 12);
	}
	// The page a core asks for as it opens, or the one it was left on
	oskUse(NULL, 0); oskUse(both, 2); oskStartOn(1); toggle();
	want("opened on the second page", held(OSK_PRESS), "1 "); toggle();
	oskStartOn(-1); toggle();
	want("opened where it was left", held(OSK_PRESS), "1 "); toggle();
	want("its page", oskPage() < 0 ? "shut" : "open", "shut");
	oskStartOn(0); toggle();
	want("its page", oskPage() ? "another" : "first", "first");
	want("opened on the first page", held(OSK_LEFT_PRESS), "S "); toggle();
	oskStartOn(-1);
	// Two thumbs on the buttons: the D-pad and L, the face buttons by their places and R
	enum { UP = 1 << RETRO_DEVICE_ID_JOYPAD_UP, X = 1 << RETRO_DEVICE_ID_JOYPAD_X, A = 1 << RETRO_DEVICE_ID_JOYPAD_A, Y = 1 << RETRO_DEVICE_ID_JOYPAD_Y,
		L = 1 << RETRO_DEVICE_ID_JOYPAD_L, R = 1 << RETRO_DEVICE_ID_JOYPAD_R, L2 = 1 << RETRO_DEVICE_ID_JOYPAD_L2, START = 1 << RETRO_DEVICE_ID_JOYPAD_START };
	static const struct OskPage* const one[] = { &board };
	static uint16_t frame[256 * 192];
	oskUse(NULL, 0); oskUse(one, 1); oskPadThumbs(true); toggle();
	padDown(UP); padDown(0); padDown(X); padDown(0); padDown(A); padDown(0);
	want("thumbs on the buttons", padDown(L | R), "E P "); padDown(0);
	padDown(Y); padDown(0);
	want("Y is left", padDown(R), "O "); padDown(0);
	want("L2 deletes", padDown(L2), "BS "); padDown(0);
	// The two pairs the other way round, and back
	oskTypeWith(OSK_TYPE_L2_R2);
	want("R2 types", padDown(1u << RETRO_DEVICE_ID_JOYPAD_R2), "O "); padDown(0);
	want("L deletes", padDown(L), "BS "); padDown(0);
	oskPadThumbs(false);
	want("R2 types with sticks", padDown(1u << RETRO_DEVICE_ID_JOYPAD_R2), "O "); padDown(0);
	oskTypeWith(OSK_TYPE_L_R);
	want("R types with sticks", padDown(R), "O "); padDown(0);
	oskPadThumbs(true);
	want("R types on the buttons", padDown(R), "O "); padDown(0);
	oskTypeWith(OSK_TYPE_AUTO);
	want("Start enters", padDown(START), "RETURN "); padDown(0);
	if (argc > 1) picture(argv[1], "buttons", 256, 192);
	oskPadThumbs(false);
	// Two fingers: one holds Shift, the other types; off the keys nothing is
	unsigned const first = oskDraw(frame, 256, 256, 192);
	finger(0, 20, 192 - 25, 256, 192); finger(1, 128, 192 - 8, 256, 192);
	want("two fingers", padDown(0), "SHIFT SPACE ");
	fingers[1][0] = 0; padDown(0);
	finger(1, 128, (int) first - 4, 256, 192);
	want("a finger off the keys", padDown(0), "SHIFT ");
	fingers[0][0] = fingers[1][0] = 0;
	want("fingers lifted", padDown(0), "");
	// A finger drawn across the keys holds the one it came down on, also over a state loaded on the way; one that
	// came down off the keys types none
	finger(0, 20, 192 - 25, 256, 192);
	want("a finger comes down", padDown(0), "SHIFT ");
	for (int x = 40; x < 250; x += 15) {
		finger(0, x, 192 - 25 - x / 8, 256, 192);
		want("a finger drawn across", padDown(0), "SHIFT ");
		if (x == 100) { oskSave(state); fingers[0][0] = 0; padDown(0); oskLoad(state, sizeof(state)); }
	}
	fingers[0][0] = 0;
	want("a drawn finger lifted", padDown(0), "");
	finger(0, 128, (int) first - 4, 256, 192); padDown(0); finger(0, 128, 192 - 8, 256, 192);
	want("a finger drawn onto the keys", padDown(0), "");
	fingers[0][0] = 0; padDown(0);
	finger(0, 128, 192 - 8, 256, 192);
	want("and down again on one", padDown(0), "SPACE ");
	// The second counted as the first once that one lifts
	finger(0, 20, 192 - 25, 256, 192); fingers[1][0] = 0; fingers[0][0] = 0; padDown(0);
	finger(0, 20, 192 - 25, 256, 192); finger(1, 128, 192 - 8, 256, 192); padDown(0);
	finger(0, 128, 192 - 8, 256, 192); fingers[1][0] = 0;
	want("the other finger stays", padDown(0), "SPACE ");
	fingers[0][0] = 0; padDown(0);
	// The last key of a row reaches the right edge
	finger(0, 252, (int) first + 14, 256, 192);
	want("a finger at the right edge", padDown(0), "BS ");
	fingers[0][0] = 0; padDown(0);
	// Two taps on Shift hold it, also over a state between them, and a third lets it go; one tap doesn't, nor two
	// far apart, nor one that typed
	int const sx = 20, sy = 192 - 25;
	finger(0, sx, sy, 256, 192); padDown(0); fingers[0][0] = 0; want("one tap", padDown(0), "");
	oskSave(state); padDown(0); oskLoad(state, sizeof(state)); oskSave(again);
	if (memcmp(state, again, sizeof(state))) { printf("a tap's state changed\n"); failures++; }
	finger(0, sx, sy, 256, 192); padDown(0); fingers[0][0] = 0; want("two taps", padDown(0), "SHIFT ");
	finger(0, 128, 192 - 8, 256, 192); want("a key with it held", padDown(0), "SHIFT SPACE ");
	fingers[0][0] = 0; want("still held", padDown(0), "SHIFT ");
	finger(0, sx, sy, 256, 192); padDown(0); fingers[0][0] = 0; want("a third tap", padDown(0), "");
	for (int i = 0; i < 40; i++) padDown(0);
	finger(0, sx, sy, 256, 192); padDown(0); fingers[0][0] = 0; for (int i = 0; i < 30; i++) padDown(0);
	finger(0, sx, sy, 256, 192); padDown(0); fingers[0][0] = 0; want("two slow taps", padDown(0), "");
	for (int i = 0; i < 40; i++) padDown(0);
	finger(0, sx, sy, 256, 192); padDown(0); finger(1, 128, 192 - 8, 256, 192); padDown(0);
	fingers[0][0] = fingers[1][0] = 0; padDown(0);
	finger(0, sx, sy, 256, 192); padDown(0); fingers[0][0] = 0; want("a Shift that typed is no tap", padDown(0), "");
	for (int i = 0; i < 40; i++) padDown(0);
	finger(0, 128, 192 - 8, 256, 192); padDown(0); fingers[0][0] = 0; padDown(0);
	finger(0, 128, 192 - 8, 256, 192); padDown(0); fingers[0][0] = 0; want("two taps on Space", padDown(0), "");
	// At the top: it returns the first row under it, which stays the picture's, and fingers find the keys there
	oskAtTop(true);
	for (unsigned i = 0; i < 256 * 192; i++) frame[i] = 0x1234;
	unsigned const under = oskDraw(frame, 256, 256, 192);
	if (under != 192 - first || frame[under * 256] != 0x1234 || frame[(under - 1) * 256] == 0x1234 || frame[0] == 0x1234) {
		printf("at the top: %u rows, not %u\n", under, 192 - first);
		failures++;
	}
	finger(0, 128, (int) under - 8, 256, 192); want("a finger at the top", padDown(0), "SPACE ");
	finger(0, 128, 192 - 8, 256, 192); want("a finger under it", padDown(0), "SPACE ");
	fingers[0][0] = 0; padDown(0);
	finger(0, 128, 192 - 8, 256, 192); want("a finger down under it", padDown(0), "");
	fingers[0][0] = 0; padDown(0);
	if (argc > 1) picture(argv[1], "top", 256, 192);
	oskAtTop(false);
	// The handle and R3 move it to the other end; a finger near the handle over the picture has it too, and one drawn
	// off it moves it once. The state keeps where it is.
	finger(0, 250, (int) first - 8, 256, 192); want("a finger on the handle", padDown(0), "");
	padDown(0); padDown(0);
	if (!oskIsAtTop() || oskDraw(frame, 256, 256, 192) != under) { printf("the handle didn't move it to the top\n"); failures++; }
	if (argc > 1) picture(argv[1], "handle", 256, 192);
	oskSave(state); fingers[0][0] = 0; padDown(0);
	padDown(1u << RETRO_DEVICE_ID_JOYPAD_R3); padDown(0);
	if (oskDraw(frame, 256, 256, 192) != first) { printf("R3 didn't move it back\n"); failures++; }
	oskLoad(state, sizeof(state)); oskSave(again);
	if (memcmp(state, again, sizeof(state)) || oskDraw(frame, 256, 256, 192) != under) { printf("the state lost its place\n"); failures++; }
	padDown(0); fingers[0][0] = 0; padDown(0);
	finger(0, 250, 4, 256, 192); padDown(0); fingers[0][0] = 0; padDown(0);
	if (oskDraw(frame, 256, 256, 192) != first) { printf("the handle at the top didn't move it back\n"); failures++; }
	// The click that closes it bounces; it stays closed, and a later one opens it
	bool const was = oskOpen();
	oskUpdate(0); oskUpdate(OSK_TOGGLE); oskUpdate(0); oskUpdate(OSK_TOGGLE); oskUpdate(OSK_TOGGLE); oskUpdate(0); oskUpdate(0);
	oskSave(state); oskLoad(state, sizeof(state)); oskSave(again);
	if (memcmp(state, again, sizeof(state))) { printf("a click's state changed\n"); failures++; }
	oskUpdate(OSK_TOGGLE);
	if (!was || oskOpen()) { printf("a bouncing click opened it again\n"); failures++; }
	for (int i = 0; i < 12; i++) oskUpdate(0);
	toggle();
	if (!oskOpen()) { printf("the next click didn't open it\n"); failures++; }
	// The picture shows through the panel, unless the keys are to hide it all
	static uint16_t light[256 * 192], dark[256 * 192];
	for (unsigned through = 0; through < 2; through++) {
		oskOpacity(through ? 75 : 100);
		memset(light, 0xFF, sizeof(light)); memset(dark, 0, sizeof(dark));
		oskDraw(light, 256, 256, 192); oskDraw(dark, 256, 256, 192);
		bool const same = !memcmp(light + first * 256, dark + first * 256, (192 - first) * 256 * sizeof(*light));
		if (same == (through != 0)) { printf("opacity: the picture %s\n", through ? "is hidden" : "shows"); failures++; }
	}
	// The PC keyboard: held by libretro's codes; its 32-bit picture the 16-bit one's, to a step of rounding
	static const struct OskPage* const pc[] = { &oskPcKeyboard, &oskPcNumbers };
	oskUse(NULL, 0); oskUse(pc, 2); toggle();
	held(OSK_LEFT_PRESS | OSK_ERASE);
	if (!oskHeld(OSK_PC, RETROK_s) || !oskHeld(OSK_PC, RETROK_BACKSPACE) || oskHeld(OSK_PC, RETROK_d)) { printf("the PC keyboard: %s\n", down); failures++; }
	static uint16_t narrow[322 * 241];
	static uint32_t wide[322 * 241];
	unsigned const top = oskDraw(narrow, 322, 321, 241);
	if (oskDraw32(wide, 322, 321, 241) != top || top < 80 || top > 200) { printf("the panel's top: %u\n", top); failures++; }
	for (unsigned i = 0; i < 322 * 241; i++) {
		bool const inside = i / 322 >= top && i % 322 < 321;
		if ((wide[i] >> 24 == 0xFF) != inside || abs((int) (wide[i] >> 19 & 31) - (narrow[i] >> 11)) > 1 || abs((int) (wide[i] >> 10 & 63) - (narrow[i] >> 5 & 63)) > 1) { printf("pixel %u: %x %x\n", i, wide[i], narrow[i]); failures++; break; }
	}
	if (argc > 1) { held(0); picture(argv[1], "pc", 320, 240); picture(argv[1], "pc", 640, 480); held(OSK_NEXT); held(0); picture(argv[1], "pcnum", 320, 240); picture(argv[1], "pc2", 256, 224); }
	// 480 by 272: of double width for narrow pixels, not where they are square; a finger finds the key it is on in both
	static uint16_t panel[480 * 272];
	oskUse(NULL, 0); oskUse(pc, 2); toggle();
	for (unsigned square = 0; square < 2; square++) {
		oskSquarePixels(square != 0);
		memset(panel, 0, sizeof(panel));
		unsigned const from = oskDraw(panel, 480, 480, 272);
		bool doubled = true;
		for (unsigned i = from * 480; i < 480 * 272; i += 2) doubled = doubled && panel[i] == panel[i + 1];
		if (doubled == (square != 0)) { printf("square pixels %u: letters %s\n", square, doubled ? "of double width" : "not doubled"); failures++; }
		finger(0, 470, (int) from + 14, 480, 272); padDown(0);
		if (!oskHeld(OSK_PC, RETROK_DELETE)) { printf("square pixels %u, a finger at the right edge: %s\n", square, down); failures++; }
		fingers[0][0] = 0; padDown(0);
		if (argc > 1) picture(argv[1], square ? "pcsquare" : "pcnarrow", 480, 272);
	}
	oskSquarePixels(false);
	// Shift held shows its labels, as a keyboard with those alone looks; the other Shift its own, and one without any the plain
	static const struct OskKey layers[] = { KEY("SHIFT\n\1", 0, 0, 4), KEY("SYM\n\2", 0, 4, 4), KEY("1\n!", 0, 8, 2), KEY("6\n\3\n&", 0, 10, 2), KEY("A\n\nDEL", 0, 12, 4), KEY("B", 0, 16, 2) },
		said[3][6] = { { KEY("SHIFT", 0, 0, 4), KEY("SYM", 0, 4, 4), KEY("1", 0, 8, 2), KEY("6", 0, 10, 2), KEY("A", 0, 12, 4), KEY("B", 0, 16, 2) },
			{ KEY("SHIFT", 0, 0, 4), KEY("SYM", 0, 4, 4), KEY("!", 0, 8, 2), KEY("\3", 0, 10, 2), KEY("A", 0, 12, 4), KEY("B", 0, 16, 2) },
			{ KEY("SHIFT", 0, 0, 4), KEY("SYM", 0, 4, 4), KEY("1", 0, 8, 2), KEY("&", 0, 10, 2), KEY("DEL", 0, 12, 4), KEY("B", 0, 16, 2) } };
	for (unsigned layer = 0; layer < 3; layer++) {
		struct OskPage const pages[2] = { { "KEYS", layers, 6, "1", NULL }, { "KEYS", said[layer], 6, "1", NULL } };
		for (unsigned i = 0; i < 2; i++) {
			const struct OskPage* const use[] = { &pages[i] };
			oskUse(NULL, 0); oskUse(use, 1); toggle();
			for (int step = 0; step < 6; step++) { held(OSK_LEFT << OSK_LEFT_STICK); held(0); }
			for (unsigned step = 1; step < layer; step++) { held(OSK_RIGHT << OSK_LEFT_STICK); held(0); }
			if (layer) { held(OSK_LATCH); held(0); }
			memset(i ? dark : light, 0, sizeof(light));
			oskDraw(i ? dark : light, 256, 256, 192);
			if (!i) want("deletes by the plain label", held(OSK_ERASE), layer == 1 ? "SHIFT\n\1 1\n! " : layer ? "SYM\n\2 1\n! " : "1\n! ");
			held(0);
		}
		if (memcmp(light, dark, sizeof(light))) { printf("the labels of Shift %u\n", layer); failures++; }
	}
	oskUse(NULL, 0); oskUse(pc, 2); toggle();
	for (int step = 0; step < 9; step++) { held(step < 6 ? OSK_LEFT << OSK_LEFT_STICK : 0); held(0); }
	held(OSK_DOWN << OSK_LEFT_STICK); held(0); held(OSK_LATCH); held(0);
	if (argc > 1) { picture(argv[1], "pcshift", 320, 240); picture(argv[1], "pcshift", 640, 480); picture(argv[1], "pcshift", 160, 192); }
	printf(failures ? "%d wrong\n" : "the on-screen keyboard: right\n", failures);
	return failures != 0;
}
