#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# An emulator's libretro cores for the web, each zipped with its .info as
# files/<core>_libretro_emscripten-<version>.zip holding <core>_libretro_emscripten.a. Run from the
# emulator's repository, whose arqulators submodule this is, with emsdk's environment active (emcmake
# on PATH):
#
#   arqulators/package/cores/build-emscripten.sh <version> arq_nes arq_nes_arcade
set -euo pipefail
[ $# -ge 2 ] || { echo "usage: $0 <version> <core>..." >&2; exit 2; }
version=$1
shift
root=$PWD
mkdir -p files
emcmake cmake -S . -B build-emscripten -DCMAKE_BUILD_TYPE=Release -DARQULATORS_STATIC_ZLIB=ON
cmake --build build-emscripten -j"$(nproc)" --target "${@/%/_libretro_emscripten}"
for core; do
	rm -f "files/${core}_libretro_emscripten-$version.zip"
	zip -j "files/${core}_libretro_emscripten-$version.zip" "build-emscripten/${core}_libretro_emscripten.a" "$root/libretro/${core}_libretro.info"
done
