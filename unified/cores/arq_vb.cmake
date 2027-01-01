# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_vb)
set(APP_NAME arqVB)
set(APP_WORDMARK ARQVB)
set(APP_ACCENT Red)
set(APP_JAVA_PACKAGE org.arq_vb.app)
set(APP_JAVA_CLASS Arq_vb)
set(APP_VERSION 1.0)
set(APP_BUILD_OPTION ARQ_VB_APP)
set(APP_BUILD_TARGET arq_vb-app)
set(APP_COMMENT "Nintendo Virtual Boy emulator")
set(APP_MIME application/zip)
# The console's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 384 224)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS vb vboy bin u1 zip 7z)
set(APP_ARCHIVED vb vboy bin u1)
set(APP_SYSTEMS virtualboy)
set(APP_SYSTEM_virtualboy "Virtual Boy" vb vboy "nintendo virtual boy" "nintendo - virtual boy")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3; then each stick's up, down, left and right. The right
# stick is the second D-pad.
set(APP_KEYS Z NONE BACKSPACE RETURN UP DOWN LEFT RIGHT X NONE Q W NONE NONE NONE NONE
	NONE NONE NONE NONE I K J L)
# The names in the menus, - for one the core doesn't use, all 24: without a name, a binding made there isn't read back.
# X, Y, L2 and R2 are for Right D-Pad on Face Buttons and the Face Buttons layout.
set(APP_BUTTON_NAMES B Y Select Start "Left D-Pad Up" "Left D-Pad Down" "Left D-Pad Left" "Left D-Pad Right" A X L R L2 R2 - -
	"Left Stick Up" "Left Stick Down" "Left Stick Left" "Left Stick Right" "Right D-Pad Up" "Right D-Pad Down" "Right D-Pad Left" "Right D-Pad Right")
# The order they're listed in, all 16
set(APP_BUTTON_ORDER 4 5 6 7 8 0 10 11 2 3 9 1 12 13 14 15)
set(APP_HELP_SWAP "Off: the buttons as the console has them. On: A and B swap, and X and Y.")
