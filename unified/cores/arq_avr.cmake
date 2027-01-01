# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_avr)
set(APP_NAME arqAVR)
set(APP_WORDMARK ARQAVR)
set(APP_ACCENT Tan)
set(APP_JAVA_PACKAGE org.arq_avr.app)
set(APP_JAVA_CLASS Arq_avr)
set(APP_VERSION 1.0.1)
set(APP_BUILD_OPTION ARQ_AVR_APP)
set(APP_BUILD_TARGET arq_avr-app)
set(APP_COMMENT "Arduboy and Uzebox emulator")
set(APP_MIME application/zip)
# The console's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 128 64)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS hex arduboy uze zip 7z)
set(APP_ARCHIVED hex arduboy uze)
set(APP_SYSTEMS arduboy uzebox)
set(APP_SYSTEM_arduboy "Arduboy" "arduboy miniature game system" "arduboy fx")
set(APP_SYSTEM_uzebox "Uzebox" "belogic uzebox")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3.
set(APP_KEYS Z A BACKSPACE RETURN UP DOWN LEFT RIGHT X S Q W NONE NONE NONE NONE)
set(APP_BUTTON_NAMES "B (Arduboy A)" Y Select Start Up Down Left Right "A (Arduboy B)" X L R - - - -)
set(APP_BUTTON_ORDER 4 5 6 7 0 8 1 9 10 11 2 3 12 13 14 15)
set(APP_HELP_SWAP "Off: the buttons as the console has them. On: A and B swap, and X and Y.")
