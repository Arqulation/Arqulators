# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_cmdr)
set(APP_NAME arqCMDR)
set(APP_WORDMARK ARQCMDR)
set(APP_ACCENT Brown)
set(APP_JAVA_PACKAGE org.arq_cmdr.app)
set(APP_JAVA_CLASS Arq_cmdr)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 0.1)
set(APP_BUILD_OPTION ARQ_CMDR_APP)
set(APP_BUILD_TARGET arq_cmdr-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "Commodore 64 emulator")
set(APP_MIME application/zip)
# The computer's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 352 232)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS crt bin prg t64 tap d64 g64 nib m3u zip 7z)
set(APP_ARCHIVED crt bin prg t64 tap d64 g64 nib)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
set(APP_SYSTEMS c64)
set(APP_SYSTEM_c64 "Commodore 64" commodore64 "commodore 64" "commodore - commodore 64" "commodore - 64")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. The rest of the keyboard is the C64's own.
# APP_BUTTON_NAMES names them in the menus, and APP_BUTTON_ORDER lists them by libretro's numbers.
set(APP_KEYS NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE)
set(APP_BUTTON_NAMES "Key B" "Key Y" "Keyboard" "Key Start" Up Down Left Right Fire "Key X" "Key L" "Key R"
	"Key L2" "Key R2" "Key L3" "Key R3")
set(APP_BUTTON_ORDER 8 0 4 5 6 7 3 2 9 1 10 11 12 13 14 15)
# Help texts that name the computer's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: A is fire. On: B is, and A presses B's key; X and Y swap too.")
