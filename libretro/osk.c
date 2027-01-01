/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "osk.h"

#include <string.h>

// --- What it keeps ---

enum { NONE = 0xFF, REPEAT_DELAY = 15, REPEAT_RATE = 4 };
// The sticks': a little sooner, as a thumb rolls from key to key
enum { STICK_DELAY = 11, STICK_RATE = 4 };
// The frames from a tap on Shift or the like to a second one, which holds it
enum { TAP = 18 };
// The frames the button that opens it has to be up before it counts again: a stick's click bounces
enum { SETTLE = 12 };
enum { WAYS = OSK_UP | OSK_DOWN | OSK_LEFT | OSK_RIGHT };
// A row this long is typed on with two thumbs
enum { TWO_HANDED = 6 };

static const struct OskPage* pages[OSK_PAGES_MOST];
static unsigned pageCount;
static unsigned firstKey[OSK_PAGES_MOST + 1];

// Whether it's open, its page, whether pad 1 waits to be let go after closing, the frames to a held
// direction's next step, the key pressed (from all pages' keys counted in order), the buttons held last
// frame, the highlighted key on each page and the keys latched; then for the two sticks, left and right:
// whether their highlights show, each one's key on this page, the key its trigger holds, the frames to its next
// step and its ways last frame. The highlight A presses is the one moved last. Then for two fingers on a touch
// screen, where each came down: 0 while it's up, 1 off the keys, a key's number and 2 on one.
// Last, the Shift or the like tapped and the frames left for its second tap, and whether what's pressed isn't a tap.
static struct {
	uint8_t open, page, swallow, repeat, pressing;
	uint16_t held;
	uint8_t cursor[OSK_PAGES_MOST];
	uint8_t latched[OSK_KEYS_MOST / 8];
	uint8_t hands, hand[2], handPressing[2], handRepeat[2], handWays[2];
	uint8_t touch[2];
	uint8_t tapped, tapLeft, used;
	// Whether it was moved to the other end of the picture from where the option has it
	uint8_t moved;
	// The frames left of SETTLE
	uint8_t settling;
} s;

// Not the state's, as each frame's input makes them anew: whether the D-pad and face buttons are two thumbs', the
// keys two fingers hold, and the size of the last picture drawn on, which says where the keys are
static bool padThumbs;
static enum OskType typeWith;
// Where the option has it
static bool atTop;
static uint8_t touched[2] = { NONE, NONE }, touchedLast[2] = { NONE, NONE };
static unsigned drawnWidth, drawnHeight;

static int startsOn = -1;            // the page it opens on, -1 for the one it was left on

void oskStartOn(int page) {
	startsOn = page;
}

static bool firstOnL;

void oskFirstOnL(bool on) {
	firstOnL = on;
}

int oskPage(void) {
	return s.open ? s.page : -1;
}

static bool isAtTop(void) {
	return atTop != (s.moved != 0);
}

bool oskIsAtTop(void) {
	return isAtTop();
}

static void closed(void) {
	memset(&s, 0, sizeof(s));
	s.pressing = s.handPressing[0] = s.handPressing[1] = NONE;
	touched[0] = touched[1] = touchedLast[0] = touchedLast[1] = NONE;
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

// The page's width in its units, and how many keys its longest row has
static int pageWidth(unsigned page, unsigned* longest) {
	int width = 0;
	unsigned most = 0, inRow = 0;
	for (unsigned i = 0; i < keysOn(page); i++) {
		const struct OskKey* const k = keyAt(page, i);
		width = k->x + k->width > width ? k->x + k->width : width;
		inRow = i && keyAt(page, i - 1)->row == k->row ? inRow + 1 : 1;
		most = inRow > most ? inRow : most;
	}
	if (longest) {
		*longest = most;
	}
	return width;
}

// Where a key is across its page, from 0 to ACROSS. A row that starts at the left edge and comes most of the way
// across has all its keys a little wider, to end at the right edge as the page's widest row does.
enum { ACROSS = 1 << 14 };
struct Place {
	int start, end;
};
static struct Place placeOf(unsigned page, unsigned i) {
	const struct OskKey* const k = keyAt(page, i);
	int width = pageWidth(page, NULL);
	unsigned first = i, last = i;
	while (first && keyAt(page, first - 1)->row == k->row) {
		first--;
	}
	while (last + 1 < keysOn(page) && keyAt(page, last + 1)->row == k->row) {
		last++;
	}
	int const end = keyAt(page, last)->x + keyAt(page, last)->width;
	if (!keyAt(page, first)->x && 4 * end >= 3 * width) {
		width = end;
	}
	width = width ? width : 1;
	return (struct Place) { k->x * ACROSS / width, (k->x + k->width) * ACROSS / width };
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
	struct Place const from = placeOf(page, at);
	int const middle = from.start + from.end;
	unsigned best = at;
	int bestDistance = 1 << 30;
	for (unsigned i = 0; i < n; i++) {
		const struct OskKey* const o = keyAt(page, i);
		struct Place const to = placeOf(page, i);
		int const d = to.start + to.end - middle;
		if (o->row == row && (d < 0 ? -d : d) < bestDistance) {
			best = i;
			bestDistance = d < 0 ? -d : d;
		}
	}
	return best;
}

static bool twoHanded(unsigned page) {
	unsigned longest;
	pageWidth(page, &longest);
	return longest >= TWO_HANDED;
}

// Whether a hand reaches a key: any of it is on its half (so both reach a space bar across the middle)
static bool reaches(unsigned page, unsigned side, unsigned i) {
	struct Place const k = placeOf(page, i);
	return side ? 2 * k.end > ACROSS : 2 * k.start < ACROSS;
}

// A hand's nearest key to a place: in a row (or any, -1) by its start and end added
static unsigned nearest(unsigned page, unsigned side, int row, int middle, unsigned otherwise) {
	unsigned best = otherwise;
	int bestDistance = 1 << 30;
	for (unsigned i = 0; i < keysOn(page); i++) {
		struct Place const k = placeOf(page, i);
		int d = k.start + k.end - middle;
		d = d < 0 ? -d : d;
		if (keyAt(page, i)->row == row && d < bestDistance && reaches(page, side, i)) {
			best = i;
			bestDistance = d;
		}
	}
	return best;
}

// Both hands to the middle of their halves, in the middle row
static void handsHome(void) {
	unsigned const page = s.page;
	int const row = (keyAt(page, keysOn(page) - 1)->row + 1) / 2;
	for (unsigned side = 0; side < 2; side++) {
		s.hand[side] = (uint8_t) nearest(page, side, row, side ? ACROSS * 3 / 2 : ACROSS / 2, 0);
		s.handPressing[side] = NONE;
	}
}

// A hand's step: along its row or to the nearest key in the next, no further than its half
static unsigned handStep(unsigned page, unsigned side, unsigned at, unsigned ways) {
	if (ways & (OSK_UP | OSK_DOWN)) {
		struct Place const k = placeOf(page, at);
		at = nearest(page, side, keyAt(page, at)->row + ((ways & OSK_UP) ? -1 : 1), k.start + k.end, at);
	}
	if (ways & (OSK_LEFT | OSK_RIGHT)) {
		unsigned const next = (ways & OSK_LEFT) ? at - 1 : at + 1;
		if (next < keysOn(page) && keyAt(page, next)->row == keyAt(page, at)->row && reaches(page, side, next)) {
			at = next;
		}
	}
	return at;
}

static bool isLatched(unsigned key) {
	return s.latched[key / 8] >> (key % 8) & 1;
}

static void updateHands(unsigned buttons, unsigned pressed) {
	unsigned const page = s.page;
	for (unsigned side = 0; side < 2; side++) {
		unsigned const ways = buttons >> (side ? OSK_RIGHT_STICK : OSK_LEFT_STICK) & WAYS;
		unsigned const trigger = side ? OSK_RIGHT_PRESS : OSK_LEFT_PRESS;
		bool step = false;
		if (ways & ~(unsigned) s.handWays[side]) {
			// (A roll to a diagonal steps only the new way)
			step = true;
			s.handRepeat[side] = STICK_DELAY;
		} else if (ways && s.handRepeat[side] && !--s.handRepeat[side]) {
			step = true;
			s.handRepeat[side] = STICK_RATE;
		}
		unsigned const moving = ways & ~(unsigned) s.handWays[side] ? ways & ~(unsigned) s.handWays[side] : ways;
		s.handWays[side] = (uint8_t) ways;
		if (step || (pressed & trigger)) {
			unsigned const from = s.cursor[page];
			if (!s.hands && firstKey[page] + from < OSK_KEYS_MOST && isLatched(firstKey[page] + from)) {
				// (A key the D-pad's highlight holds is its half's thumb's from here, for the same button to let go)
				struct Place const k = placeOf(page, from);
				s.hand[k.start + k.end > ACROSS] = (uint8_t) from;
			}
			s.hands = 1;
			if (step) {
				s.hand[side] = (uint8_t) handStep(page, side, s.hand[side], moving);
			}
			s.cursor[page] = s.hand[side];
		}
		unsigned const key = firstKey[page] + s.hand[side];
		if (!(buttons & trigger)) {
			s.handPressing[side] = NONE;
		} else if ((pressed & trigger) && key < OSK_KEYS_MOST) {
			s.handPressing[side] = (uint8_t) key;
		}
	}
}

void oskPadThumbs(bool on) {
	padThumbs = on;
}

void oskTypeWith(enum OskType buttons) {
	typeWith = buttons;
}

// Whether L and R are L2 and R2 and the other way round, from what they are by themselves
static bool shouldersSwapped(bool thumbs) {
	return typeWith == (thumbs ? OSK_TYPE_L2_R2 : OSK_TYPE_L_R);
}

static unsigned shoulder(unsigned id, bool swapped) {
	switch (swapped ? id : ~0u) {
	case RETRO_DEVICE_ID_JOYPAD_L: return RETRO_DEVICE_ID_JOYPAD_L2;
	case RETRO_DEVICE_ID_JOYPAD_R: return RETRO_DEVICE_ID_JOYPAD_R2;
	case RETRO_DEVICE_ID_JOYPAD_L2: return RETRO_DEVICE_ID_JOYPAD_L;
	case RETRO_DEVICE_ID_JOYPAD_R2: return RETRO_DEVICE_ID_JOYPAD_R;
	default: return id;
	}
}

static unsigned keyTouched(int x, int y);
static bool handleTouched(int x, int y);

// A finger that came down on the handle, where another has its key
enum { HANDLE = 254 };
static uint8_t keyHeldBy(unsigned finger) {
	return (uint8_t) (s.touch[finger] > 1 && s.touch[finger] != HANDLE ? s.touch[finger] - 2 : NONE);
}

// A finger holds the key it came down on until it lifts, wherever it slides, so one drawn across the keys types one.
static void touches(retro_input_state_t state, unsigned port) {
	uint8_t under[2] = { 0, 0 };
	for (unsigned finger = 0; s.open && finger < 2; finger++) {
		if (state(port, RETRO_DEVICE_POINTER, finger, RETRO_DEVICE_ID_POINTER_PRESSED)) {
			int const x = state(port, RETRO_DEVICE_POINTER, finger, RETRO_DEVICE_ID_POINTER_X);
			int const y = state(port, RETRO_DEVICE_POINTER, finger, RETRO_DEVICE_ID_POINTER_Y);
			unsigned const key = keyTouched(x, y);
			under[finger] = (uint8_t) (key != NONE ? key + 2 : handleTouched(x, y) ? HANDLE : 1);
		}
	}
	// Some frontends count the second finger as the first once that one lifts: it's still on its own key
	if (s.touch[0] && s.touch[1] && under[0] && !under[1] && under[0] == s.touch[1]) {
		s.touch[0] = s.touch[1];
		s.touch[1] = 0;
		touchedLast[0] = touchedLast[1];
		touchedLast[1] = NONE;
	}
	for (unsigned finger = 0; finger < 2; finger++) {
		s.touch[finger] = !under[finger] ? 0 : s.touch[finger] ? s.touch[finger] : under[finger];
		touched[finger] = keyHeldBy(finger);
	}
}

unsigned oskButtons(retro_input_state_t state, unsigned port, bool toggle) {
	static const struct {
		uint8_t id;
		uint16_t button;
	} pad[] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, OSK_UP }, { RETRO_DEVICE_ID_JOYPAD_DOWN, OSK_DOWN },
		{ RETRO_DEVICE_ID_JOYPAD_LEFT, OSK_LEFT }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, OSK_RIGHT },
		{ RETRO_DEVICE_ID_JOYPAD_A, OSK_PRESS }, { RETRO_DEVICE_ID_JOYPAD_B, OSK_PRESS },
		{ RETRO_DEVICE_ID_JOYPAD_Y, OSK_LATCH }, { RETRO_DEVICE_ID_JOYPAD_X, OSK_ERASE },
		{ RETRO_DEVICE_ID_JOYPAD_START, OSK_ENTER }, { RETRO_DEVICE_ID_JOYPAD_L, OSK_PREVIOUS },
		{ RETRO_DEVICE_ID_JOYPAD_R, OSK_NEXT }, { RETRO_DEVICE_ID_JOYPAD_L2, OSK_LEFT_PRESS },
		{ RETRO_DEVICE_ID_JOYPAD_R2, OSK_RIGHT_PRESS },
	};
	// Two thumbs without sticks: the right one's ways by where the buttons are, X at the top
	static const struct {
		uint8_t id;
		uint32_t button;
	} thumbs[] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, OSK_UP << OSK_LEFT_STICK }, { RETRO_DEVICE_ID_JOYPAD_DOWN, OSK_DOWN << OSK_LEFT_STICK },
		{ RETRO_DEVICE_ID_JOYPAD_LEFT, OSK_LEFT << OSK_LEFT_STICK }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, OSK_RIGHT << OSK_LEFT_STICK },
		{ RETRO_DEVICE_ID_JOYPAD_X, OSK_UP << OSK_RIGHT_STICK }, { RETRO_DEVICE_ID_JOYPAD_B, OSK_DOWN << OSK_RIGHT_STICK },
		{ RETRO_DEVICE_ID_JOYPAD_Y, OSK_LEFT << OSK_RIGHT_STICK }, { RETRO_DEVICE_ID_JOYPAD_A, OSK_RIGHT << OSK_RIGHT_STICK },
		{ RETRO_DEVICE_ID_JOYPAD_L, OSK_LEFT_PRESS }, { RETRO_DEVICE_ID_JOYPAD_R, OSK_RIGHT_PRESS },
		{ RETRO_DEVICE_ID_JOYPAD_L2, OSK_ERASE }, { RETRO_DEVICE_ID_JOYPAD_R2, OSK_LATCH },
	};
	toggle |= pageCount && state(port, RETRO_DEVICE_KEYBOARD, OSK_OPEN_INDEX, OSK_OPEN_KEY);
	unsigned held = toggle ? OSK_TOGGLE | OSK_HOLDING : 0u;
	for (unsigned finger = 0; finger < 2; finger++) {
		touchedLast[finger] = keyHeldBy(finger);
		touched[finger] = NONE;
	}
	if (!oskTakesPad()) {
		s.touch[0] = s.touch[1] = 0;
		return held;
	}
	touches(state, port);
	// (R3 opens it in some cores)
	if (s.open && ((!toggle && state(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3)) || s.touch[0] == HANDLE || s.touch[1] == HANDLE)) {
		held |= OSK_MOVE;
	}
	if (s.open && isAtTop()) {
		state(port, RETRO_DEVICE_KEYBOARD, OSK_OPEN_INDEX, OSK_TOP_KEY);
	}
	bool const two = padThumbs && s.open && twoHanded(s.page), swapped = shouldersSwapped(two);
	for (unsigned i = 0; two && i < sizeof(thumbs) / sizeof(*thumbs); i++) {
		held |= state(port, RETRO_DEVICE_JOYPAD, 0, shoulder(thumbs[i].id, swapped)) ? thumbs[i].button : 0u;
	}
	if (padThumbs && s.open) {
		// (L and R type, so Start turns the pages where there are any)
		held |= state(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START) ? (pageCount > 1 ? OSK_NEXT : OSK_ENTER) : 0u;
	}
	for (unsigned i = 0; !two && i < sizeof(pad) / sizeof(*pad); i++) {
		if (padThumbs && s.open && pad[i].id == RETRO_DEVICE_ID_JOYPAD_START) {
			continue;
		}
		held |= state(port, RETRO_DEVICE_JOYPAD, 0, shoulder(pad[i].id, swapped)) ? pad[i].button : 0u;
	}
	// (A stick clicked to open or close it is pushed a little too: that moves nothing)
	for (unsigned stick = 0; stick < 2 && !toggle && !s.settling; stick++) {
		unsigned const index = stick ? RETRO_DEVICE_INDEX_ANALOG_RIGHT : RETRO_DEVICE_INDEX_ANALOG_LEFT;
		int const x = state(port, RETRO_DEVICE_ANALOG, index, RETRO_DEVICE_ID_ANALOG_X);
		int const y = state(port, RETRO_DEVICE_ANALOG, index, RETRO_DEVICE_ID_ANALOG_Y);
		int const ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
		// Past 45%; a diagonal only near one, so a push along a row stays on it
		unsigned ways = 0;
		if (ax > 14746 && 5 * ax > 3 * ay) ways |= x < 0 ? OSK_LEFT : OSK_RIGHT;
		if (ay > 14746 && 5 * ay > 3 * ax) ways |= y < 0 ? OSK_UP : OSK_DOWN;
		held |= ways << (stick ? OSK_RIGHT_STICK : OSK_LEFT_STICK);
	}
	return held;
}

// Shift, Ctrl and the like, which do something with other keys: by their labels, as the cores name them
static bool isModifier(unsigned key) {
	static const char* const names[] = { "SHIFT", "SHF", "CTRL", "CONTROL", "ALT", "ALTG", "FN", "FUNC", "FUNCTION", "GRAPH", "GRPH", "CODE",
		"SYM", "SYMBOL", "META", "GUI", "C=", "AMIGA", "OPT1", "OPT2",
		"CTR", "CTL", "CNTL", "RPT", "OPEN", "SOLID" };
	for (unsigned page = 0; page < pageCount; page++) {
		if (key < firstKey[page] || key >= firstKey[page + 1]) {
			continue;
		}
		const char* const label = keyAt(page, key - firstKey[page])->label;
		size_t const n = strcspn(label, "\n");
		if (label[n] && (label[n + 1] == '\1' || label[n + 1] == '\2')) {
			return true;
		}
		for (unsigned i = 0; i < sizeof(names) / sizeof(*names); i++) {
			if (strlen(names[i]) == n && !memcmp(names[i], label, n)) {
				return true;
			}
		}
	}
	return false;
}

// Two taps on Shift or the like hold it, as the hold button does, and the next lets it go. A press that other keys
// were typed with isn't a tap.
static void taps(const uint8_t before[3]) {
	uint8_t const was[5] = { before[0], before[1], before[2], touchedLast[0], touchedLast[1] };
	uint8_t const is[5] = { s.pressing, s.handPressing[0], s.handPressing[1], touched[0], touched[1] };
	bool any = false, lifted = false;
	for (unsigned i = 0; i < 5; i++) {
		if (is[i] == NONE || is[i] == was[i]) {
			continue;
		}
		if (!isModifier(is[i])) {
			s.used = 1;
		} else if (isLatched(is[i]) || (s.tapLeft && s.tapped == is[i])) {
			s.latched[is[i] / 8] ^= (uint8_t) (1u << (is[i] % 8));
			s.used = 1;
		}
		s.tapLeft = 0;
	}
	for (unsigned i = 0; i < 5; i++) {
		any |= is[i] != NONE;
		// (The last key of all has no room in a state)
		if (was[i] != NONE && is[i] == NONE && !s.used && was[i] < 127 && isModifier(was[i])) {
			s.tapped = was[i];
			s.tapLeft = TAP;
			lifted = true;
		}
	}
	s.used = any && s.used;
	if (s.pressing != NONE || s.handPressing[0] != NONE) {
		s.tapLeft = 0;
	} else if (s.tapLeft && !lifted) {
		s.tapLeft--;
	}
	s.tapped = s.tapLeft ? s.tapped : 0;
}

void oskUpdate(unsigned buttons) {
	uint8_t const before[3] = { s.pressing, s.handPressing[0], s.handPressing[1] };
	unsigned pressed = buttons & ~(unsigned) s.held;
	s.held = (uint16_t) buttons;
	if (s.settling) {
		pressed &= ~(unsigned) OSK_TOGGLE;
	}
	s.settling = (uint8_t) ((buttons & OSK_TOGGLE) ? SETTLE : s.settling ? s.settling - 1 : 0);
	if (!s.open) {
		if (s.swallow && !buttons) {
			s.swallow = 0;
		}
		if ((pressed & OSK_TOGGLE) && !s.swallow) {
			s.open = 1;
			s.swallow = 0;
			s.pressing = NONE;
			s.hands = 0;
			s.page = startsOn >= 0 && (unsigned) startsOn < pageCount ? (uint8_t) startsOn : s.page;
			handsHome();
		}
		return;
	}
	if (pressed & OSK_TOGGLE) {
		// Closed: latched keys let go, and pad 1 the game's again once its buttons are let go
		s.open = 0;
		s.pressing = s.handPressing[0] = s.handPressing[1] = NONE;
		memset(s.latched, 0, sizeof(s.latched));
		s.tapped = s.tapLeft = s.used = 0;
		s.swallow = 1;
		return;
	}
	if (pressed & OSK_MOVE) {
		s.moved = !s.moved;
	}
	if (pressed & (OSK_PREVIOUS | OSK_NEXT)) {
		s.page = (uint8_t) ((s.page + pageCount + ((pressed & OSK_NEXT) ? 1u : pageCount - 1u)) % pageCount);
		handsHome();
	}
	if (twoHanded(s.page)) {
		updateHands(buttons, pressed & 0xFFFF);
	} else {
		// A keypad: one highlight, whatever moves or presses it
		s.hands = 0;
		buttons |= (buttons >> OSK_LEFT_STICK | buttons >> OSK_RIGHT_STICK) & WAYS;
		buttons |= (buttons & (OSK_LEFT_PRESS | OSK_RIGHT_PRESS)) ? OSK_PRESS : 0u;
	}
	unsigned const page = s.page;
	unsigned at = s.cursor[page];
	unsigned const ways = buttons & WAYS;
	bool step = false;
	// (The ways held last frame, the D-pad's and a keypad's sticks', are kept as the left hand's)
	unsigned const last = twoHanded(page) ? ways & ~pressed : s.handWays[0];
	if (!twoHanded(page)) {
		s.handWays[0] = (uint8_t) ways;
	}
	if (ways & ~last) {
		step = true;
		s.repeat = REPEAT_DELAY;
	} else if (ways && s.repeat && !--s.repeat) {
		step = true;
		s.repeat = REPEAT_RATE;
	}
	if (step) {
		s.hands = 0;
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
		// With two thumbs, a held key under either is let go first: one on Shift, the other having typed since
		unsigned latch = key;
		for (unsigned side = 0; s.hands && side < 2 && !isLatched(key); side++) {
			unsigned const under = firstKey[page] + s.hand[side];
			if (under < OSK_KEYS_MOST && isLatched(under)) {
				latch = under;
			}
		}
		s.latched[latch / 8] ^= (uint8_t) (1u << (latch % 8));
	}
	taps(before);
}

// What a key's label says in a layer (0 plain, 1 or 2 with that Shift held); one without its own says the plain one
enum { LABEL_SIZE = 40 };
static void labelIn(char out[LABEL_SIZE], const char* label, unsigned layer) {
	const char* part = label;
	for (unsigned i = 0; i < layer && part; i++) {
		part = strchr(part, '\n');
		part = part ? part + 1 : NULL;
	}
	// (A Shift's mark is none)
	if (!part || !*part || *part == '\n' || *part == '\1' || *part == '\2') {
		part = label;
	}
	size_t n = strcspn(part, "\n");
	n = n < LABEL_SIZE - 1 ? n : LABEL_SIZE - 1;
	memcpy(out, part, n);
	out[n] = 0;
}

// The number of the open page's key with a label, or NONE
static unsigned keyLabelled(const char* label) {
	char plain[LABEL_SIZE];
	for (unsigned i = 0; label && i < keysOn(s.page); i++) {
		labelIn(plain, keyAt(s.page, i)->label, 0);
		if (!strcmp(plain, label)) {
			return firstKey[s.page] + i;
		}
	}
	return NONE;
}

static bool isDown(unsigned key) {
	return key == s.pressing || key == touched[0] || key == touched[1] || key == s.handPressing[0] || key == s.handPressing[1] ||
		((s.held & OSK_ERASE) && key == keyLabelled(pages[s.page]->erase)) ||
		((s.held & OSK_ENTER) && key == keyLabelled(pages[s.page]->enter));
}

// The layer the open page's labels are in: that of the first Shift held
static unsigned layerHeld(void) {
	for (unsigned i = 0; i < keysOn(s.page); i++) {
		const char* const mark = strchr(keyAt(s.page, i)->label, '\n');
		unsigned const key = firstKey[s.page] + i;
		if (mark && (mark[1] == '\1' || mark[1] == '\2') && key < OSK_KEYS_MOST && (isLatched(key) || isDown(key))) {
			return (unsigned) mark[1];
		}
	}
	return 0;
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
		if (isLatched(key) || isDown(key)) {
			press(keyNumbered(key));
		}
	}
}

// (Asked key by key, as a core that reads the player's keyboard does)
bool oskHeld(uint8_t target, uint32_t code) {
	for (unsigned page = 0; s.open && page < pageCount; page++) {
		for (unsigned i = 0; i < keysOn(page); i++) {
			const struct OskKey* const k = keyAt(page, i);
			unsigned const key = firstKey[page] + i;
			if (k->target == target && k->code == code && (isLatched(key) || isDown(key))) {
				return true;
			}
		}
	}
	return false;
}

// The state's first bytes; version 1's had no sticks
static const uint8_t magic[4] = { 'O', 'S', 'K', 2 };

void oskSave(uint8_t* out) {
	_Static_assert(sizeof(magic) + 5 + 2 + OSK_PAGES_MOST + OSK_KEYS_MOST / 8 + 5 <= OSK_STATE_SIZE, "the keypad's state fits");
	memset(out, 0, OSK_STATE_SIZE);
	memcpy(out, magic, sizeof(magic));
	uint8_t* p = out + sizeof(magic);
	// The fingers' are in bits that were always 0: the second's halves here, and the first's above the highlights
	*p++ = (uint8_t) (s.open | s.hands << 1 | s.used << 2 | s.moved << 3 | (s.touch[1] & 15) << 4);
	*p++ = (uint8_t) (s.page | (s.settling & 1) << 3 | (s.touch[1] >> 4) << 4);
	*p++ = (uint8_t) (s.swallow | (s.settling >> 1) << 1 | s.handWays[0] << 4);
	*p++ = (uint8_t) (s.repeat | s.handWays[1] << 4);
	// (A tap is kept where no key pressed is)
	*p++ = s.tapLeft ? (uint8_t) (128 + s.tapped) : s.pressing;
	*p++ = (uint8_t) s.held;
	*p++ = (uint8_t) (s.held >> 8);
	for (unsigned i = 0; i < OSK_PAGES_MOST; i++) {
		*p++ = (uint8_t) (s.cursor[i] | (s.touch[0] >> i & 1) << 7);
	}
	memcpy(p, s.latched, sizeof(s.latched));
	p += sizeof(s.latched);
	*p++ = s.hand[0];
	*p++ = s.hand[1];
	*p++ = s.tapLeft ? (uint8_t) (128 + s.tapLeft) : s.handPressing[0];
	*p++ = s.handPressing[1];
	*p++ = (uint8_t) (s.handRepeat[0] | s.handRepeat[1] << 4);
}

void oskLoad(const uint8_t* in, size_t size) {
	closed();
	if (!pageCount || size < OSK_STATE_SIZE || memcmp(in, magic, sizeof(magic) - 1) || !in[3] || in[3] > magic[3]) {
		return;
	}
	bool const sticks = in[3] >= 2;
	const uint8_t* p = in + sizeof(magic);
	// Kept in range, for a crafted state
	unsigned const total = firstKey[pageCount];
	s.open = sticks ? p[0] & 1 : p[0] != 0;
	s.hands = sticks && (p[0] & 2);
	unsigned const page = sticks ? p[1] & 7u : p[1];
	unsigned const settling = sticks ? (p[1] >> 3 & 1u) | (p[2] & 14u) : 0;
	s.settling = (uint8_t) (settling <= SETTLE ? settling : SETTLE);
	s.page = (uint8_t) (page < pageCount ? page : 0);
	s.used = sticks && (p[0] & 4);
	s.moved = sticks && (p[0] & 8);
	uint8_t const tapped = p[4];
	s.touch[1] = sticks ? (uint8_t) (p[0] >> 4 | (p[1] & 0xF0)) : 0;
	s.swallow = sticks ? p[2] & 1 : p[2] != 0;
	s.handWays[0] = sticks ? p[2] >> 4 : 0;
	unsigned const repeat = sticks ? p[3] & 15u : p[3];
	s.repeat = (uint8_t) (repeat <= REPEAT_DELAY ? repeat : REPEAT_DELAY);
	s.handWays[1] = sticks ? p[3] >> 4 : 0;
	s.pressing = (uint8_t) (p[4] < total ? p[4] : NONE);
	s.held = (uint16_t) (p[5] | p[6] << 8);
	p += 7;
	for (unsigned i = 0; i < OSK_PAGES_MOST; i++) {
		unsigned const key = sticks ? p[i] & 127u : p[i];
		s.cursor[i] = (uint8_t) (i < pageCount && key < keysOn(i) ? key : 0);
		s.touch[0] |= sticks ? (uint8_t) ((p[i] >> 7) << i) : 0;
	}
	for (unsigned finger = 0; finger < 2; finger++) {
		s.touch[finger] = s.open && (s.touch[finger] < total + 2 || s.touch[finger] == HANDLE) ? s.touch[finger] : 0;
	}
	p += OSK_PAGES_MOST;
	for (unsigned key = 0; key < total; key++) {
		s.latched[key / 8] |= (uint8_t) (p[key / 8] & (1u << (key % 8)));
	}
	if (s.open) {
		handsHome();
	}
	if (sticks) {
		p += OSK_KEYS_MOST / 8;
		for (unsigned side = 0; side < 2; side++) {
			s.hand[side] = (uint8_t) (p[side] < keysOn(s.page) ? p[side] : 0);
			s.handPressing[side] = (uint8_t) (p[2 + side] < total ? p[2 + side] : NONE);
			s.handRepeat[side] = side ? p[4] >> 4 : p[4] & 15;
		}
		if (s.open && tapped >= 128 && tapped - 128u < total && p[2] > 128 && p[2] <= 128 + TAP) {
			s.tapped = tapped - 128;
			s.tapLeft = p[2] - 128;
		}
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
	['`'] = { 0x00, 0x01, 0x02, 0x04, 0x00 },
	['{'] = { 0x08, 0x1C, 0x2A, 0x08, 0x08 }, ['}'] = { 0x08, 0x08, 0x2A, 0x1C, 0x08 },
	['\3'] = { 0x04, 0x02, 0x01, 0x02, 0x04 }, ['\4'] = { 0x08, 0x04, 0x08, 0x10, 0x08 },
	['\5'] = { 0x00, 0x08, 0x36, 0x41, 0x00 }, ['\6'] = { 0x00, 0x41, 0x36, 0x08, 0x00 },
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
	['^'] = T(2, 7, 2, 2, 2), ['~'] = T(2, 2, 2, 7, 2), ['`'] = T(4, 2, 0, 0, 0), ['{'] = T(1, 3, 7, 3, 1), ['}'] = T(4, 6, 7, 6, 4),
	['!'] = T(2, 2, 2, 0, 2), ['$'] = T(3, 6, 2, 3, 6), ['('] = T(1, 2, 2, 2, 1), [')'] = T(4, 2, 2, 2, 4),
	['@'] = T(2, 5, 7, 4, 3), ['_'] = T(0, 0, 0, 0, 7), ['\\'] = T(4, 4, 2, 1, 1),
	['\3'] = T(2, 5, 0, 0, 0), ['\4'] = T(0, 1, 7, 4, 0), ['\5'] = T(3, 2, 6, 2, 3), ['\6'] = T(6, 2, 3, 2, 6),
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

// A frame's pixels, each of the keyboard's own drawn sx by sy of them: a picture 480 or more wide or 400 or
// more high has small ones
struct Canvas {
	uint16_t* frame;
	uint32_t* frame32;
	int stride, sx, sy;
};

// How much of the picture the keys hide, in percent, and what each of the two layers there (the panel, then
// a key on it) covers of what is under it, of 256
static unsigned opacity = 50, layer = 75;
enum { HIGHLIGHT = 164 };   // of 256: how much a highlight's color covers of its key

void oskOpacity(unsigned percent) {
	opacity = percent < 100 ? percent : 100;
	// (The two together hide 1 - (1 - layer)^2)
	layer = 0;
	while (layer < 256 && 65536 - (256 - layer) * (256 - layer) < opacity * 65536 / 100) {
		layer++;
	}
}

// Fills over what is there, which shows through but for `layer` of 256
static void shade(const struct Canvas* c, int x0, int y0, int x1, int y1, uint16_t color, unsigned layer) {
	uint32_t const r = color >> 11, g = color >> 5 & 63, b = color & 31, rest = 256 - layer;
	uint32_t const r8 = r << 3 | r >> 2, g8 = g << 2 | g >> 4, b8 = b << 3 | b >> 2;
	for (int y = y0 * c->sy; y < y1 * c->sy; y++) {
		for (int x = x0 * c->sx; x < x1 * c->sx; x++) {
			if (c->frame) {
				uint16_t* const p = &c->frame[y * c->stride + x];
				*p = (uint16_t) ((r * layer + (*p >> 11) * rest) >> 8 << 11 | (g * layer + (*p >> 5 & 63) * rest) >> 8 << 5 | (b * layer + (*p & 31) * rest) >> 8);
			} else {
				uint32_t* const p = &c->frame32[y * c->stride + x];
				*p = 0xFF000000 | (r8 * layer + (*p >> 16 & 255) * rest) >> 8 << 16 | (g8 * layer + (*p >> 8 & 255) * rest) >> 8 << 8 | (b8 * layer + (*p & 255) * rest) >> 8;
			}
		}
	}
}

static void fill(const struct Canvas* c, int x0, int y0, int x1, int y1, uint16_t color) {
	uint32_t const r = color >> 11, g = color >> 5 & 63, b = color & 31;
	uint32_t const wide = 0xFF000000 | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
	for (int y = y0 * c->sy; y < y1 * c->sy; y++) {
		for (int x = x0 * c->sx; x < x1 * c->sx; x++) {
			if (c->frame) {
				c->frame[y * c->stride + x] = color;
			} else {
				c->frame32[y * c->stride + x] = wide;
			}
		}
	}
}

static void text(const struct Canvas* c, int x, int y, const char* label, bool large, uint16_t color) {
	for (const char* l = label; *l; l++) {
		unsigned const ch = (unsigned char) *l < 128 ? (unsigned char) *l : '?';
		uint16_t const g = tiny[ch] ? tiny[ch] : tiny['?'];
		for (int r = 0; r < (large ? 7 : 5); r++) {
			for (int b = 0; b < (large ? 5 : 3); b++) {
				if (large ? big[ch][b] >> r & 1 : g >> (14 - r * 3 - b) & 1) {
					fill(c, x + b, y + r, x + b + 1, y + r + 1, color);
				}
			}
		}
		x += large ? 6 : 4;
	}
}

static int textWidth(const char* label, bool large) {
	int const n = (int) strlen(label);
	return large ? n * 6 - 1 : n * 4 - 1;
}

// The left thumb's highlight (and the only one) is yellow, the right's orange, a latched key cyan
enum { WHITE = 0xFFFF, BLACK = 0x0000, PANEL = 0x0841, FACE = 0x2967, EDGE = 0x5ACB, SOFT = 0xBDF7, YELLOW = 0xFFE0, ORANGE = 0xFD20, CYAN = 0x07FF };

// Where the open page's keys are on a picture, in the keyboard's own pixels (sx by sy of the picture's)
struct Layout {
	int sx, sy, width, height, span, rowHeight, left, top, bottom;
};
enum { TITLE_HEIGHT = 9 };

static bool squarePixels;

void oskAtTop(bool top) {
	atTop = top;
}

void oskSquarePixels(bool square) {
	squarePixels = square;
}

static struct Layout layoutOn(unsigned frameWidth, unsigned frameHeight) {
	// (As many times larger as the picture is than a small one's 256 by 240)
	struct Layout l = { .sx = (int) (frameWidth + 32) / 256, .sy = (int) (frameHeight + 80) / 240 };
	l.sx = l.sx ? l.sx : 1;
	l.sy = l.sy ? l.sy : 1;
	if (squarePixels) {
		l.sx = l.sy = l.sx < l.sy ? l.sx : l.sy;
	}
	l.width = (int) frameWidth / l.sx;
	l.height = (int) frameHeight / l.sy;
	unsigned const page = s.page, n = keysOn(page);
	// The widest row from edge to edge, but no unit wider than 30 pixels, or 40 on a wide picture's square ones
	int const units = pageWidth(page, NULL);
	int const rows = keyAt(page, n - 1)->row + 1;
	int const widest = squarePixels ? 40 : 30;
	l.span = l.width - 4 < widest * units ? l.width - 4 : widest * units;
	// The rows as high as leaves two fifths of the picture clear, from 24 down to 12 for the big letters;
	// lower than that only when 12 would cover more than two thirds
	bool anyBig = false;
	for (unsigned i = 0; i < n; i++) {
		char plain[LABEL_SIZE];
		labelIn(plain, keyAt(page, i)->label, 0);
		anyBig = anyBig || fitsBig(plain, keyAt(page, i)->width * l.span / (units ? units : 1));
	}
	l.rowHeight = 24;
	while (l.rowHeight > 12 && 5 * (TITLE_HEIGHT + rows * l.rowHeight + 2) > 3 * l.height) {
		l.rowHeight--;
	}
	if (3 * (TITLE_HEIGHT + rows * l.rowHeight + 2) > 2 * l.height || !anyBig) {
		l.rowHeight = 9;
	}
	int const panelHeight = TITLE_HEIGHT + rows * l.rowHeight + 2;
	l.left = (l.width - l.span) / 2;
	l.top = l.height - panelHeight > 0 && !isAtTop() ? l.height - panelHeight : 0;
	l.bottom = l.top + panelHeight < l.height ? l.top + panelHeight : l.height;
	return l;
}

// The key a finger is on, at libretro's place for it (-0x7FFF to 0x7FFF each way), or NONE
static unsigned keyTouched(int x, int y) {
	if (!drawnWidth || !drawnHeight) {
		return NONE;
	}
	struct Layout const l = layoutOn(drawnWidth, drawnHeight);
	int const px = (int) ((int64_t) (x + 0x7FFF) * (int) drawnWidth / 0xFFFF) / l.sx - l.left;
	int const py = (int) ((int64_t) (y + 0x7FFF) * (int) drawnHeight / 0xFFFF) / l.sy - l.top - TITLE_HEIGHT;
	for (unsigned i = 0; px >= 0 && py >= 0 && i < keysOn(s.page); i++) {
		const struct OskKey* const k = keyAt(s.page, i);
		struct Place const at = placeOf(s.page, i);
		if (py / l.rowHeight == k->row && px >= at.start * l.span / ACROSS && px < at.end * l.span / ACROSS) {
			return firstKey[s.page] + i;
		}
	}
	return NONE;
}

// The handle in the title's right corner, which moves the keypad to the picture's other end: a finger has more room
// than what's drawn, out over the picture
enum { HANDLE_WIDTH = 17, HANDLE_REACH = 36, HANDLE_OUT = 14 };
static bool handleTouched(int x, int y) {
	if (!drawnWidth || !drawnHeight) {
		return false;
	}
	struct Layout const l = layoutOn(drawnWidth, drawnHeight);
	int const px = (int) ((int64_t) (x + 0x7FFF) * (int) drawnWidth / 0xFFFF) / l.sx;
	int const py = (int) ((int64_t) (y + 0x7FFF) * (int) drawnHeight / 0xFFFF) / l.sy;
	return px >= l.width - HANDLE_REACH && py < l.top + TITLE_HEIGHT && py >= l.top - HANDLE_OUT;
}

// A highlight's color over a key's own, as one layer: what color that is, and how much it covers
static uint16_t tinted(uint16_t color, unsigned* covers) {
	unsigned const key = *covers * (256 - HIGHLIGHT) / 256, all = key + HIGHLIGHT;
	unsigned const r = ((FACE >> 11) * key + (color >> 11) * HIGHLIGHT) / all;
	unsigned const g = ((FACE >> 5 & 63) * key + (color >> 5 & 63) * HIGHLIGHT) / all;
	unsigned const b = ((FACE & 31) * key + (color & 31) * HIGHLIGHT) / all;
	*covers = all;
	return (uint16_t) (r << 11 | g << 5 | b);
}

static unsigned draw(uint16_t* frame, uint32_t* frame32, unsigned frameStride, unsigned frameWidth, unsigned frameHeight) {
	drawnWidth = frameWidth;
	drawnHeight = frameHeight;
	if (!s.open || !pageCount) {
		return isAtTop() ? 0 : frameHeight;
	}
	struct Layout const l = layoutOn(frameWidth, frameHeight);
	struct Canvas const c = { frame, frame32, (int) frameStride, l.sx, l.sy };
	int const width = l.width, height = l.height, rowHeight = l.rowHeight, left = l.left, top = l.top;
	unsigned const page = s.page;
	unsigned const n = keysOn(page);
	// (To the frame's very edges, an odd pixel over included)
	struct Canvas const whole = { frame, frame32, c.stride, 1, 1 };
	int const end = l.bottom < height ? l.bottom * c.sy : (int) frameHeight;
	shade(&whole, 0, top * c.sy, (int) frameWidth, end, PANEL, layer);
	// The title, which of how many pages, and what the buttons do, as many as fit
	char title[40];
	size_t length = strlen(pages[page]->title);
	length = length < 30 ? length : 30;
	memcpy(title, pages[page]->title, length);
	if (pageCount > 1) {
		title[length++] = ' ';
		title[length++] = (char) ('1' + page);
		title[length++] = '/';
		title[length++] = (char) ('0' + pageCount);
	}
	title[length] = 0;
	int x = left > 2 ? left : 2;
	// (Which page, only where the arrow leaves it room)
	if (pageCount > 1 && x + textWidth(title, false) > width - 2 - HANDLE_WIDTH) {
		title[length - 4] = 0;
	}
	if (x + textWidth(title, false) <= width) {
		text(&c, x, top + 2, title, false, WHITE);
	}
	x += textWidth(title, false) + 9;
	bool const thumbs = twoHanded(page), swapped = shouldersSwapped(padThumbs && thumbs);
	bool const closes = firstOnL && !page;
	const char* const enter = pages[page]->enter ? "START:ENTER" : NULL;
	const char* const buttons[] = {
		thumbs ? (swapped ? "L R:TYPE" : "L2 R2:TYPE") : "A:TYPE", pageCount > 1 ? (swapped ? "L2 R2:PAGE" : closes ? "R:PAGE" : "L R:PAGE") : NULL, "Y:HOLD", pages[page]->erase ? "X:DELETE" : NULL,
		closes ? "L:CLOSE" : enter,
	};
	const char* const byThumbs[] = {
		swapped ? "L2 R2:TYPE" : "L R:TYPE", pageCount > 1 ? "START:PAGE" : enter, swapped ? "R:HOLD" : "R2:HOLD", pages[page]->erase ? (swapped ? "L:DELETE" : "L2:DELETE") : NULL, NULL,
	};
	const char* const* const hints = padThumbs && thumbs ? byThumbs : buttons;
	for (unsigned i = 0; i < sizeof(buttons) / sizeof(*buttons); i++) {
		if (hints[i] && x + textWidth(hints[i], false) <= width - 2 - HANDLE_WIDTH) {
			text(&c, x, top + 2, hints[i], false, SOFT);
			x += textWidth(hints[i], false) + 7;
		}
	}
	bool const moving = s.touch[0] == HANDLE || s.touch[1] == HANDLE;
	fill(&c, width - HANDLE_WIDTH, top, width - 1, top + TITLE_HEIGHT - 1, moving ? WHITE : EDGE);
	int const middle = width - HANDLE_WIDTH / 2 - 1;
	for (int i = 0; i < 4; i++) {
		int const y = top + 2 + (isAtTop() ? 3 - i : i);
		fill(&c, middle - i, y, middle + i + 1, y + 1, moving ? BLACK : WHITE);
	}
	unsigned const layerShown = layerHeld();
	for (unsigned i = 0; i < n; i++) {
		const struct OskKey* const k = keyAt(page, i);
		unsigned const key = firstKey[page] + i;
		struct Place const at = placeOf(page, i);
		int const x0 = left + at.start * l.span / ACROSS, x1 = left + at.end * l.span / ACROSS - 1;
		int const y0 = top + TITLE_HEIGHT + k->row * rowHeight, y1 = y0 + rowHeight - 1;
		if (x1 >= width || y1 >= height || x0 < 0) {
			continue;
		}
		bool const latched = key < OSK_KEYS_MOST && isLatched(key);
		uint16_t cursor = 0;
		if (s.hands) {
			cursor = i == s.hand[0] ? YELLOW : i == s.hand[1] ? ORANGE : 0;
		} else if (i == s.cursor[page]) {
			cursor = YELLOW;
		}
		uint16_t const face = key < OSK_KEYS_MOST && isDown(key) ? WHITE : latched ? CYAN : cursor ? cursor : FACE;
		int const thick = cursor && rowHeight >= 12 ? 2 : 1;
		// (The edge a line on each side, so that nothing lies under the face but the panel)
		uint16_t const edge = cursor ? cursor : EDGE;
		fill(&c, x0, y0, x1, y0 + thick, edge);
		fill(&c, x0, y1 - thick, x1, y1, edge);
		fill(&c, x0, y0 + thick, x0 + thick, y1 - thick, edge);
		fill(&c, x1 - thick, y0 + thick, x1, y1 - thick, edge);
		// (A highlight tints the key within its solid edge; only a press fills it)
		if (face == WHITE) {
			fill(&c, x0 + thick, y0 + thick, x1 - thick, y1 - thick, face);
		} else {
			unsigned covers = layer;
			uint16_t const color = face == FACE ? face : tinted(face, &covers);
			shade(&c, x0 + thick, y0 + thick, x1 - thick, y1 - thick, color, covers);
		}
		char label[LABEL_SIZE];
		labelIn(label, k->label, layerShown);
		bool const large = rowHeight >= 12 && fitsBig(label, x1 - x0);
		// (A label too long for its key loses its end)
		size_t letters = strlen(label);
		while (!large && letters && (int) letters * 4 - 1 > x1 - x0 - 2) {
			letters--;
		}
		label[letters] = 0;
		int const w = textWidth(label, large), h = large ? 7 : 5;
		text(&c, x0 + (x1 - x0 - w) / 2, y0 + (rowHeight - 1 - h) / 2, label, large, face == FACE ? WHITE : BLACK);
	}
	return (unsigned) (isAtTop() ? end : top * c.sy);
}

unsigned oskDraw(uint16_t* frame, unsigned stride, unsigned width, unsigned height) {
	return draw(frame, NULL, stride, width, height);
}

unsigned oskDraw32(uint32_t* frame, unsigned stride, unsigned width, unsigned height) {
	return draw(NULL, frame, stride, width, height);
}
