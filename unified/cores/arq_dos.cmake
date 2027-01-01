# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_dos)
set(APP_NAME arqDOS)
set(APP_WORDMARK ARQDOS)
set(APP_ACCENT Gray)
set(APP_JAVA_PACKAGE org.arq_dos.app)
set(APP_JAVA_CLASS Arq_dos)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 1.0.1)
# The license files that go in each download
set(APP_LICENSES LICENSE THIRD-PARTY.txt arqulators/LICENSES/LGPL-2.1-Munt.txt)
set(APP_BUILD_OPTION ARQ_DOS_APP)
set(APP_BUILD_TARGET arq_dos-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "DOS PC emulator")
set(APP_MIME application/zip)
# The screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 320 240)
# The game list's files, and what's looked for inside an archive: nothing, since a zip's files belong
# together and the core takes them all.
set(APP_EXTENSIONS zip 7z exe com bat img ima cue iso chd ccd mds ecm m3u d88 88d d98 98d fdi hdm fdd nfd hdi nhd)
set(APP_ARCHIVED)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
# (The core knows the PC-98's by the same names: inNecFolder in libretro/libretro.c)
set(APP_SYSTEMS dos pc98)
set(APP_SYSTEM_dos "DOS" pc msdos ms-dos "ms dos" "ibm pc")
set(APP_SYSTEM_pc98 "PC-98" pc-98 "pc 98" pc9801 pc9821 "nec pc-98" "nec - pc-98")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# - for one the core doesn't use, and APP_BUTTON_ORDER lists them by libretro's numbers.
# All none: the keyboard is the PC's own.
set(APP_KEYS NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE NONE)
set(APP_BUTTON_NAMES B Y Select Start Up Down Left Right A X L R L2 R2 L3 R3)
set(APP_BUTTON_ORDER 4 5 6 7 0 8 1 9 3 2 10 11 12 13 14 15)
# Help texts that name the console's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: A and B as the pad has them. On: A and B swap, and X and Y.")
