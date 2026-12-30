# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# The app for every emulator (app/unified/), built on its own: it has no core in it, and downloads them.
#
#   cmake -S unified -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
cmake_minimum_required(VERSION 3.13)
project(arqulators-unified C CXX)
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
option(ARQULATORS_UNIFIED "The app" ON)
find_package(ZLIB REQUIRED)
set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
add_subdirectory(${ROOT} shared EXCLUDE_FROM_ALL)
arqulators_app(arqulators-app DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
	SOURCES ${ROOT}/app/unified/cores.c ${ROOT}/app/unified/corepage.c ${ROOT}/app/unified/hooks.c
	${ROOT}/app/hooks/cdreader.c ${ROOT}/app/hooks/gdreader.c ${ROOT}/disc/gdimage.c
	INCLUDES ${CMAKE_CURRENT_BINARY_DIR}/unified ${ROOT}/common ${ROOT}/libretro
	LIBS arqulators-disc miniz
	VULKAN_INCLUDE_DIR ${ROOT}/deps/vulkan/include)
target_compile_definitions(arqulators-app PRIVATE APP_UNIFIED="0.1")
target_compile_options(arqulators-app PRIVATE -Wall -Wextra)
