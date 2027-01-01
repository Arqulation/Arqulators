# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_j2me)
set(APP_NAME arqJ2ME)
set(APP_WORDMARK ARQJ2ME)
set(APP_ACCENT Orange)
set(APP_JAVA_PACKAGE org.arq_j2me.app)
set(APP_JAVA_CLASS Arq_j2me)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 1.0)
set(APP_BUILD_OPTION ARQ_J2ME_APP)
set(APP_BUILD_TARGET arq_j2me-app)
# What goes into every download beside it: the license, and those of what it has by others
set(APP_LICENSES LICENSE LICENSES/THIRD-PARTY.txt LICENSES/GPL-2.0.txt LICENSES/Apache-2.0-opencore-amr.txt
	arqulators/LICENSES/OFL-1.1.txt)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "Java phone game emulator")
set(APP_MIME application/java-archive)
# The phone's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 240 320)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS jar jad zip)
set(APP_ARCHIVED jar)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
set(APP_SYSTEMS j2me)
set(APP_SYSTEM_j2me "Java Phones" java "java me" "mobile - j2me")
# The keyboard's default keys, as SDL_scancode.h names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3.
# APP_BUTTON_NAMES names them in the menus, and APP_BUTTON_ORDER lists them by libretro's numbers.
set(APP_KEYS 0 KP_MULTIPLY F4 F1 UP DOWN LEFT RIGHT RETURN KP_DIVIDE 1 3 7 9 5 F10)
set(APP_BUTTON_NAMES "Key 0" "Key *" "Right Soft Key" "Left Soft Key" Up Down Left Right "Fire" "Key #" "Key 1" "Key 3"
	"Key 7" "Key 9" "Key 5" "On-Screen Keyboard")
set(APP_BUTTON_ORDER 4 5 6 7 8 3 2 10 11 14 12 13 0 1 9 15)
# Help texts that name the console's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: A is fire and B is 0. On: A and B swap, and X and Y.")
