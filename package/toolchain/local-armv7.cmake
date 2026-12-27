# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# 32-bit ARM Linux (ARMv7 with NEON, hard float), with the compilers local.sh put beside this file.
set(CMAKE_SYSTEM_PROCESSOR armv7l)
set(ARQ_TRIPLE arm-linux-gnueabihf)
set(CMAKE_C_FLAGS_INIT "-march=armv7-a -mfpu=neon -mfloat-abi=hard")
set(CMAKE_CXX_FLAGS_INIT "-march=armv7-a -mfpu=neon -mfloat-abi=hard")
set(CMAKE_FIND_ROOT_PATH)
include(${CMAKE_CURRENT_LIST_DIR}/local.cmake)
