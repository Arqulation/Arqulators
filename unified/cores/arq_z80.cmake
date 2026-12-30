# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_z80)
set(APP_NAME arqZ80)
set(APP_WORDMARK ARQZ80)
set(APP_ACCENT Tan)
set(APP_JAVA_PACKAGE org.arq_z80.app)
set(APP_JAVA_CLASS Arq_z80)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 0.1)
set(APP_BUILD_OPTION ARQ_Z80_APP)
set(APP_BUILD_TARGET arq_z80-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "Sinclair ZX Spectrum emulator")
set(APP_MIME application/zip)
# The console's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 320 240)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS tap tzx z80 sna dsk ipf m3u rom zip 7z)
set(APP_ARCHIVED tap tzx z80 sna dsk ipf rom)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
set(APP_SYSTEMS spectrum)
set(APP_SYSTEM_spectrum "ZX Spectrum" zxspectrum "zx spectrum" "sinclair zx spectrum" "sinclair - zx spectrum")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# - for one the core doesn't use, and APP_BUTTON_ORDER lists them by libretro's numbers.
# The keyboard is the Spectrum's own, so the pad's buttons have few keys: the arrows and Right Alt for the
# joystick, and the F keys for the keyboard on the screen.
set(APP_KEYS RALT NONE F9 NONE UP DOWN LEFT RIGHT NONE NONE NONE NONE NONE NONE NONE NONE)
set(APP_BUTTON_NAMES "Joystick Fire" "Key Y" "On-Screen Keyboard" "Key Start" Up Down Left Right "Key A" "Key X"
	"Key L" "Key R" "Key L2" "Key R2" "Key L3" "Key R3")
set(APP_BUTTON_ORDER 4 5 6 7 0 8 9 1 3 2 10 11 12 13 14 15)
# Help texts that name the console's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: B is the joystick's fire and A a key. On: A and B swap, and X and Y.")
