# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_palm)
set(APP_NAME arqPALM)
set(APP_WORDMARK ARQPALM)
set(APP_ACCENT Green)
set(APP_JAVA_PACKAGE org.arq_palm.app)
set(APP_JAVA_CLASS Arq_palm)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 1.0)
set(APP_BUILD_OPTION ARQ_PALM_APP)
set(APP_BUILD_TARGET arq_palm-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "Palm OS handheld emulator")
set(APP_MIME application/zip)
# The console's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 160 220)
# The game list's files (archives too), and what's looked for inside an archive: nothing, since a zip's
# program and data belong together and the core takes them all.
set(APP_EXTENSIONS prc pdb pqa bin img zip)
set(APP_ARCHIVED)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
set(APP_SYSTEMS palm)
set(APP_SYSTEM_palm "Palm OS" palmos "palm - palm os")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# - for one the core doesn't use, and APP_BUTTON_ORDER lists them by libretro's numbers.
# A, S, Z and X are the four application buttons, and the Zodiac's ring of four. The machines differ in the
# rest: L is the middle of the Tungsten T3's pad and a trigger of the Zodiac's, and R its other one, which
# puts its stylus down with R2.
set(APP_KEYS Z A BACKSPACE RETURN UP DOWN LEFT RIGHT X S Q W TAB E NONE NONE)
set(APP_BUTTON_NAMES "To Do" "Date Book" "Function" Power Up Down Left Right "Memo Pad" "Address Book" "Centre, Left Trigger" "Stylus, Right Trigger"
	"Stick Press" "Stylus (Zodiac)" "Stick Press" Home)
set(APP_BUTTON_ORDER 4 5 6 7 1 9 0 8 10 11 12 14 13 2 3 15)
# Help texts that name the console's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: A is Memo Pad and B To Do. On: A and B swap, and X and Y.")
