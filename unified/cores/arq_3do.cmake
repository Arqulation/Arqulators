# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_3do)
set(APP_NAME arq3DO)
set(APP_WORDMARK ARQ3DO)
set(APP_ACCENT Yellow)
set(APP_JAVA_PACKAGE org.arq_3do.app)
set(APP_JAVA_CLASS Arq_3do)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 1.0.1)
set(APP_BUILD_OPTION ARQ_3DO_APP)
set(APP_BUILD_TARGET arq_3do-app)
# Licenses that go with every download: the Japanese characters in the BIOS.
set(APP_LICENSES src/bios/kanji/OFL.txt)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "3DO Interactive Multiplayer emulator")
set(APP_MIME application/x-cd-image)
# The console's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 320 240)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS cue chd ccd iso mds ecm m3u zip 7z)
set(APP_ARCHIVED cue chd ccd iso mds ecm m3u)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
set(APP_SYSTEMS 3do)
set(APP_SYSTEM_3do "3DO" 3do "3do interactive multiplayer" "the 3do company - 3do" "panasonic 3do")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# - for one the core doesn't use, and APP_BUTTON_ORDER lists them by libretro's numbers.
# Z, X and C are A, B and C, as they lie on the pad; Enter is Play/Pause and Backspace Stop.
set(APP_KEYS X Z BACKSPACE RETURN UP DOWN LEFT RIGHT C NONE A S NONE NONE NONE NONE)
set(APP_BUTTON_NAMES B A "X (Stop)" "P (Play/Pause)" Up Down Left Right C - "Left Shift" "Right Shift" - - - -)
set(APP_BUTTON_ORDER 1 0 8 3 2 4 5 6 7 10 11 9 12 13 14 15)
# Help texts that name the console's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: A is C and B is B. On: A and B swap, and X and Y.")
