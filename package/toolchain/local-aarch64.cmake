# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# 64-bit ARM Linux, with the compilers local.sh put beside this file.
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(ARQ_TRIPLE aarch64-linux-gnu)
set(CMAKE_FIND_ROOT_PATH ${CMAKE_CURRENT_LIST_DIR}/root/opt/sdl2-aarch64)
include(${CMAKE_CURRENT_LIST_DIR}/local.cmake)
# The container's static SDL2, for the standalone apps.
set(SDL2_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/root/opt/sdl2-aarch64/include/SDL2 CACHE PATH "")
set(SDL2_LIBRARY "${CMAKE_CURRENT_LIST_DIR}/root/opt/sdl2-aarch64/lib/libSDL2.a;-ldl;-lrt;-lpthread;-static-libstdc++;-static-libgcc" CACHE STRING "")
