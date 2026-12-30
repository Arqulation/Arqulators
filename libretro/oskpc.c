/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A PC's US keyboard for the on-screen keyboard: the typing keys, then the number pad and what's round it
#include "osk.h"

static const struct OskKey typing[] = {
	{ "ESC", 0, 0, 3, OSK_PC, RETROK_ESCAPE }, { "F1", 0, 3, 2, OSK_PC, RETROK_F1 }, { "F2", 0, 5, 2, OSK_PC, RETROK_F2 },
	{ "F3", 0, 7, 2, OSK_PC, RETROK_F3 }, { "F4", 0, 9, 2, OSK_PC, RETROK_F4 }, { "F5", 0, 11, 2, OSK_PC, RETROK_F5 },
	{ "F6", 0, 13, 2, OSK_PC, RETROK_F6 }, { "F7", 0, 15, 2, OSK_PC, RETROK_F7 }, { "F8", 0, 17, 2, OSK_PC, RETROK_F8 },
	{ "F9", 0, 19, 2, OSK_PC, RETROK_F9 }, { "F10", 0, 21, 2, OSK_PC, RETROK_F10 },
	{ "F11", 0, 23, 2, OSK_PC, RETROK_F11 }, { "F12", 0, 25, 2, OSK_PC, RETROK_F12 },
	{ "DEL", 0, 27, 3, OSK_PC, RETROK_DELETE },
	{ "`\n\4", 1, 0, 2, OSK_PC, RETROK_BACKQUOTE }, { "1\n!", 1, 2, 2, OSK_PC, RETROK_1 }, { "2\n@", 1, 4, 2, OSK_PC, RETROK_2 },
	{ "3\n#", 1, 6, 2, OSK_PC, RETROK_3 }, { "4\n$", 1, 8, 2, OSK_PC, RETROK_4 }, { "5\n%", 1, 10, 2, OSK_PC, RETROK_5 },
	{ "6\n\3", 1, 12, 2, OSK_PC, RETROK_6 }, { "7\n&", 1, 14, 2, OSK_PC, RETROK_7 }, { "8\n*", 1, 16, 2, OSK_PC, RETROK_8 },
	{ "9\n(", 1, 18, 2, OSK_PC, RETROK_9 }, { "0\n)", 1, 20, 2, OSK_PC, RETROK_0 }, { "-\n_", 1, 22, 2, OSK_PC, RETROK_MINUS },
	{ "=\n+", 1, 24, 2, OSK_PC, RETROK_EQUALS }, { "BKSP", 1, 26, 4, OSK_PC, RETROK_BACKSPACE },
	{ "TAB", 2, 0, 3, OSK_PC, RETROK_TAB }, { "Q", 2, 3, 2, OSK_PC, RETROK_q }, { "W", 2, 5, 2, OSK_PC, RETROK_w },
	{ "E", 2, 7, 2, OSK_PC, RETROK_e }, { "R", 2, 9, 2, OSK_PC, RETROK_r }, { "T", 2, 11, 2, OSK_PC, RETROK_t },
	{ "Y", 2, 13, 2, OSK_PC, RETROK_y }, { "U", 2, 15, 2, OSK_PC, RETROK_u }, { "I", 2, 17, 2, OSK_PC, RETROK_i },
	{ "O", 2, 19, 2, OSK_PC, RETROK_o }, { "P", 2, 21, 2, OSK_PC, RETROK_p },
	{ "[\n\5", 2, 23, 2, OSK_PC, RETROK_LEFTBRACKET }, { "]\n\6", 2, 25, 2, OSK_PC, RETROK_RIGHTBRACKET },
	{ "\\\n|", 2, 27, 3, OSK_PC, RETROK_BACKSLASH },
	{ "CAPS", 3, 0, 4, OSK_PC, RETROK_CAPSLOCK }, { "A", 3, 4, 2, OSK_PC, RETROK_a }, { "S", 3, 6, 2, OSK_PC, RETROK_s },
	{ "D", 3, 8, 2, OSK_PC, RETROK_d }, { "F", 3, 10, 2, OSK_PC, RETROK_f }, { "G", 3, 12, 2, OSK_PC, RETROK_g },
	{ "H", 3, 14, 2, OSK_PC, RETROK_h }, { "J", 3, 16, 2, OSK_PC, RETROK_j }, { "K", 3, 18, 2, OSK_PC, RETROK_k },
	{ "L", 3, 20, 2, OSK_PC, RETROK_l }, { ";\n:", 3, 22, 2, OSK_PC, RETROK_SEMICOLON },
	{ "'\n\"", 3, 24, 2, OSK_PC, RETROK_QUOTE }, { "ENTER", 3, 26, 4, OSK_PC, RETROK_RETURN },
	{ "SHIFT\n\1", 4, 0, 5, OSK_PC, RETROK_LSHIFT }, { "Z", 4, 5, 2, OSK_PC, RETROK_z }, { "X", 4, 7, 2, OSK_PC, RETROK_x },
	{ "C", 4, 9, 2, OSK_PC, RETROK_c }, { "V", 4, 11, 2, OSK_PC, RETROK_v }, { "B", 4, 13, 2, OSK_PC, RETROK_b },
	{ "N", 4, 15, 2, OSK_PC, RETROK_n }, { "M", 4, 17, 2, OSK_PC, RETROK_m }, { ",\n<", 4, 19, 2, OSK_PC, RETROK_COMMA },
	{ ".\n>", 4, 21, 2, OSK_PC, RETROK_PERIOD }, { "/\n?", 4, 23, 2, OSK_PC, RETROK_SLASH },
	{ "^", 4, 25, 2, OSK_PC, RETROK_UP }, { "SHF\n\1", 4, 27, 3, OSK_PC, RETROK_RSHIFT },
	{ "CTRL", 5, 0, 4, OSK_PC, RETROK_LCTRL }, { "ALT", 5, 4, 4, OSK_PC, RETROK_LALT },
	{ "SPACE", 5, 8, 14, OSK_PC, RETROK_SPACE }, { "{", 5, 22, 2, OSK_PC, RETROK_LEFT },
	{ "~", 5, 24, 2, OSK_PC, RETROK_DOWN }, { "}", 5, 26, 2, OSK_PC, RETROK_RIGHT },
	{ "INS", 5, 28, 2, OSK_PC, RETROK_INSERT },
};

static const struct OskKey numbers[] = {
	{ "HOME", 0, 0, 3, OSK_PC, RETROK_HOME }, { "PGUP", 0, 3, 3, OSK_PC, RETROK_PAGEUP },
	{ "NUM", 0, 6, 3, OSK_PC, RETROK_NUMLOCK }, { "/", 0, 9, 2, OSK_PC, RETROK_KP_DIVIDE },
	{ "*", 0, 11, 2, OSK_PC, RETROK_KP_MULTIPLY }, { "-", 0, 13, 2, OSK_PC, RETROK_KP_MINUS },
	{ "END", 1, 0, 3, OSK_PC, RETROK_END }, { "PGDN", 1, 3, 3, OSK_PC, RETROK_PAGEDOWN },
	{ "7", 1, 6, 3, OSK_PC, RETROK_KP7 }, { "8", 1, 9, 2, OSK_PC, RETROK_KP8 }, { "9", 1, 11, 2, OSK_PC, RETROK_KP9 },
	{ "+", 1, 13, 2, OSK_PC, RETROK_KP_PLUS },
	{ "PRT", 2, 0, 3, OSK_PC, RETROK_PRINT }, { "SCRL", 2, 3, 3, OSK_PC, RETROK_SCROLLOCK },
	{ "4", 2, 6, 3, OSK_PC, RETROK_KP4 }, { "5", 2, 9, 2, OSK_PC, RETROK_KP5 }, { "6", 2, 11, 2, OSK_PC, RETROK_KP6 },
	{ "=", 2, 13, 2, OSK_PC, RETROK_KP_EQUALS },
	{ "PAUSE", 3, 0, 3, OSK_PC, RETROK_PAUSE }, { "MENU", 3, 3, 3, OSK_PC, RETROK_MENU },
	{ "1", 3, 6, 3, OSK_PC, RETROK_KP1 }, { "2", 3, 9, 2, OSK_PC, RETROK_KP2 }, { "3", 3, 11, 2, OSK_PC, RETROK_KP3 },
	{ ".", 3, 13, 2, OSK_PC, RETROK_KP_PERIOD },
	{ "GUI", 4, 0, 3, OSK_PC, RETROK_LSUPER }, { "ALTG", 4, 3, 3, OSK_PC, RETROK_RALT },
	{ "0", 4, 6, 5, OSK_PC, RETROK_KP0 }, { "ENTER", 4, 11, 4, OSK_PC, RETROK_KP_ENTER },
};

const struct OskPage oskPcKeyboard = { "KEYBOARD", typing, sizeof(typing) / sizeof(*typing), "BKSP", "ENTER" };
const struct OskPage oskPcNumbers = { "NUMBER PAD", numbers, sizeof(numbers) / sizeof(*numbers), NULL, "ENTER" };
