#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# An emulator's libretro cores for x86-64 and 64-bit ARM Linux, each zipped with its .info as
# files/<core>_libretro-<version>-<arch>.zip, and with its LICENSE and the license files its app.cmake
# lists in APP_LICENSES. Run from the emulator's repository, whose arqulators
# submodule this is, in the container deps.sh sets up (Debian 11, so the cores run on glibc 2.31 and
# later):
#
#   arqulators/package/cores/build.sh <version> arq_nes arq_nes_arcade
#
# ARCHES=armv7 (or any of x86_64, aarch64 and armv7) builds for those instead, in the container
# package/toolchain/run.sh starts; 32-bit ARM is always built with GCC.
#
# COMPILER=clang builds with clang 19 (deps.sh installs it) instead of Debian 11's GCC 10.
set -euo pipefail
[ $# -ge 2 ] || { echo "usage: $0 <version> <core>..." >&2; exit 2; }
version=$1
shift
root=$PWD
here=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p files
APP_LICENSES=
if [ -f app.cmake ]; then
	cmake -DDESCRIPTOR="$root/app.cmake" -DOUT="$root/files/app.sh" -P "$here/describe.cmake"
	. files/app.sh
	rm files/app.sh
fi
licenses=$(printf '%s\n' LICENSE $APP_LICENSES | sort -u)
for arch in ${ARCHES:-x86_64 aarch64}; do
	toolchain=() strip=strip
	if [ "${COMPILER:-gcc}" = clang ]; then
		toolchain=(-DCMAKE_C_COMPILER=clang-19 -DCMAKE_CXX_COMPILER=clang++-19)
	fi
	if [ $arch = aarch64 ]; then
		toolchain=(-DCMAKE_TOOLCHAIN_FILE="$here/appimage/aarch64.cmake")
		[ "${COMPILER:-gcc}" = clang ] && toolchain=(-DCMAKE_TOOLCHAIN_FILE="$here/appimage/aarch64-clang.cmake")
		strip=aarch64-linux-gnu-strip
	elif [ $arch = armv7 ]; then
		toolchain=(-DCMAKE_TOOLCHAIN_FILE="$here/appimage/armv7.cmake")
		strip=arm-linux-gnueabihf-strip
	fi
	cmake -S . -B "build-$arch" "${toolchain[@]}" -DCMAKE_BUILD_TYPE=Release
	cmake --build "build-$arch" -j"${JOBS:-$(nproc)}" --target "${@/%/_libretro}"
	for core; do
		$strip -s "build-$arch/${core}_libretro.so"
		rm -f "files/${core}_libretro-$version-$arch.zip"
		zip -j "files/${core}_libretro-$version-$arch.zip" "build-$arch/${core}_libretro.so" "$root/libretro/${core}_libretro.info" $licenses
	done
done
