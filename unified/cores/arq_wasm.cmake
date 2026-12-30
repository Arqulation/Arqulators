# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_wasm)
set(APP_NAME arqWASM)
set(APP_WORDMARK ARQWASM)
set(APP_ACCENT Green)
set(APP_JAVA_PACKAGE org.arq_wasm.app)
set(APP_JAVA_CLASS Arq_wasm)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 0.1)
set(APP_BUILD_OPTION ARQ_WASM_APP)
set(APP_BUILD_TARGET arq_wasm-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "WASM-4 fantasy console emulator")
set(APP_MIME application/wasm)
# The console's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 160 160)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS wasm zip 7z)
set(APP_ARCHIVED wasm)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
set(APP_SYSTEMS wasm4)
set(APP_SYSTEM_wasm4 "WASM-4" wasm-4)
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# - for one the core doesn't use, and APP_BUTTON_ORDER lists them by libretro's numbers.
set(APP_KEYS Z NONE NONE NONE UP DOWN LEFT RIGHT X NONE NONE NONE NONE NONE NONE NONE)
set(APP_BUTTON_NAMES "Button 2" - - - Up Down Left Right "Button 1" - "Right Click" "Left Click" - - - -)
set(APP_BUTTON_ORDER 4 5 6 7 8 0 11 10 1 2 3 9 12 13 14 15)
# Help texts that name the console's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: A is Button 1 and B Button 2. On: they swap.")
