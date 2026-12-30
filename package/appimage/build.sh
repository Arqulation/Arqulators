#!/bin/sh

# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# build.sh [emulator]: builds an emulator's standalone app (by default the one this is a submodule of)
# for x86-64 and 64-bit ARM in the Debian 11 container (Dockerfile), into build-appimage/<arch>/ in
# the emulator's folder. package.sh then makes the AppImages. COMPILER=clang builds with clang 19.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "${1:-$here/../../..}" && pwd)
out=$root/build-appimage
# The app for every emulator is this repository's own: pass its folder.
app=$root
[ -f "$root/app.cmake" ] || app=$root/unified
mkdir -p "$out"
cmake -DDESCRIPTOR="$app/app.cmake" -DOUT="$out/app.sh" -P "$here/../describe.cmake"
. "$out/app.sh"
docker build -q --build-arg COMPILER="${COMPILER:-gcc}" -t arqulators-appimage "$here" > /dev/null
docker run --rm -u "$(id -u):$(id -g)" -v "$root:/src" -w /src -e APP_ID="$APP_ID" -e SOURCE="./${app#"$root"}" -e OPTION="$APP_BUILD_OPTION" \
	-e TARGET="$APP_BUILD_TARGET" -e ARGS="$APP_BUILD_ARGS" -e TOOLCHAIN="/src/${here#"$root"/}/aarch64.cmake" -e COMPILER="${COMPILER:-gcc}" arqulators-appimage sh -c '
	set -e
	for arch in x86_64 aarch64; do
		toolchain=
		[ "$COMPILER" = clang ] && toolchain="-DCMAKE_C_COMPILER=clang-19 -DCMAKE_CXX_COMPILER=clang++-19"
		[ $arch = aarch64 ] && toolchain=-DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN
		[ $arch = aarch64 ] && [ "$COMPILER" = clang ] && toolchain=-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN%.cmake}-clang.cmake
		cmake -S "$SOURCE" -B build-appimage/build-$arch $toolchain -DCMAKE_BUILD_TYPE=Release -D$OPTION=ON $ARGS \
			-DSDL2_INCLUDE_DIR=/opt/sdl2-$arch/include/SDL2 \
			"-DSDL2_LIBRARY=/opt/sdl2-$arch/lib/libSDL2.a;-ldl;-lrt;-lpthread;-static-libstdc++;-static-libgcc" > /dev/null
		cmake --build build-appimage/build-$arch -j"$(nproc)" --target $TARGET > build-appimage/build-$arch.log 2>&1 || { tail -20 build-appimage/build-$arch.log; exit 1; }
		mkdir -p build-appimage/$arch
		cp build-appimage/build-$arch/$APP_ID build-appimage/$arch/$APP_ID
		strip -s build-appimage/$arch/$APP_ID 2>/dev/null || $([ $arch = aarch64 ] && echo aarch64-linux-gnu-strip) -s build-appimage/$arch/$APP_ID
		echo "$arch: $(file -b build-appimage/$arch/$APP_ID | cut -c1-80)"
	done
'
