# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_pckt)
set(APP_NAME arqPCKT)
set(APP_WORDMARK ARQPCKT)
set(APP_ACCENT Lime)
set(APP_JAVA_PACKAGE org.arq_pckt.app)
set(APP_JAVA_CLASS Arq_pckt)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 1.2.1)
set(APP_BUILD_OPTION ARQ_PCKT_APP)
set(APP_BUILD_TARGET arq_pckt-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "WonderSwan, Neo Geo Pocket, Pokemon Mini, Game Master and Game.com emulator")
set(APP_MIME application/zip)
# The console's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 224 144)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS ws wsc pc2 ngp ngc npc min bin tgc zip 7z)
set(APP_ARCHIVED ws wsc pc2 ngp ngc npc min bin tgc)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
set(APP_SYSTEMS wonderswan wonderswancolor pocketchallengev2 ngp ngpc pokemini gmaster gamecom)
set(APP_SYSTEM_wonderswan "WonderSwan" ws "bandai wonderswan")
set(APP_SYSTEM_wonderswancolor "WonderSwan Color" wsc "bandai wonderswan color")
set(APP_SYSTEM_pocketchallengev2 "Pocket Challenge V2" pcv2 "benesse pocket challenge v2")
set(APP_SYSTEM_ngp "Neo Geo Pocket" neogeopocket "snk neo geo pocket")
set(APP_SYSTEM_ngpc "Neo Geo Pocket Color" neogeopocketcolor "snk neo geo pocket color")
set(APP_SYSTEM_pokemini "Pokemon Mini" pokemonmini "nintendo pokemon mini")
set(APP_SYSTEM_gmaster "Game Master" gamemaster "hartung game master")
set(APP_SYSTEM_gamecom "Game.com" tgc "tiger game.com")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# - for one the core doesn't use, and APP_BUTTON_ORDER lists them by libretro's numbers.
# For now the RetroPad's own names: each system's buttons get theirs as each system is mapped.
set(APP_KEYS Z A BACKSPACE RETURN UP DOWN LEFT RIGHT X S Q W NONE NONE NONE NONE)
set(APP_BUTTON_NAMES B Y Select Start "D-Pad Up" "D-Pad Down" "D-Pad Left" "D-Pad Right" A X L R - - - -)
# A, B, X, Y, Start, Select, the D-pad, then L and R.
set(APP_BUTTON_ORDER 8 0 9 1 3 2 4 5 6 7 10 11 12 13 14 15)
# Help texts that name the console's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: A is the right button, as on the consoles. On: A and B swap, and X and Y.")
