# arqCADE has no app of its own to take this from (update.sh leaves it): its names, and the games it opens.
set(APP_ID arq_cade)
set(APP_NAME arqCADE)
set(APP_COMMENT "2D arcade board emulator")
set(APP_WINDOW 384 224)
# MAME's sets, whole: what is in one says which it is.
set(APP_EXTENSIONS zip 7z chd neo mvs)
set(APP_ARCHIVED)
set(APP_SYSTEMS arcade)
set(APP_SYSTEM_arcade "Arcade" mame fbneo fba fbn cps cps1 cps2 cps3 "final burn neo" "mame 0.289")
set(APP_KEYS Z A BACKSPACE RETURN UP DOWN LEFT RIGHT X S Q W 1 2 3 4)
# Its buttons are the board's: 1 to 8 by the libretro core's places for them.
set(APP_BUTTON_NAMES "Button 1" "Button 3" Coin Start "D-Pad Up" "D-Pad Down" "D-Pad Left" "D-Pad Right" "Button 2" "Button 4" "Button 5" "Button 6" "Button 7" "Button 8" Service Test)
set(APP_BUTTON_ORDER 0 8 1 9 10 11 12 13 2 3 4 5 6 7 14 15)
set(APP_HELP_SWAP "Off: Button 1 is the bottom button. On: 1 and 2 swap, and 3 and 4.")
