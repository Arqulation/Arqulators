#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# An emulator's libretro cores for Android, each zipped with its .info and licenses as
# files/<core>_libretro-<version>-android-<abi>.zip, holding <core>_libretro_android.so, the name RetroArch
# looks for. Run from the emulator's repository, with the NDK's folder in ANDROID_NDK:
#
#   arqulators/package/cores/android.sh <version> arq_nes arq_nes_arcade
#
# ABIS (default arm64-v8a; or also armeabi-v7a and x86_64) says which processors.
set -euo pipefail
[ $# -ge 2 ] || { echo "usage: $0 <version> <core>..." >&2; exit 2; }
version=$1
shift
here=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p files
APP_LICENSES=
if [ -f app.cmake ]; then
	cmake -DDESCRIPTOR="$PWD/app.cmake" -DOUT="$PWD/files/app.sh" -P "$here/describe.cmake"
	. files/app.sh
	rm files/app.sh
fi
licenses=$(printf '%s\n' LICENSE $APP_LICENSES | sort -u)
for abi in ${ABIS:-arm64-v8a}; do
	build=build-android-$abi
	cmake -S . -B "$build" -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI="$abi" \
		-DANDROID_PLATFORM=24 -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DCMAKE_BUILD_TYPE=Release
	cmake --build "$build" -j"${JOBS:-$(nproc)}" --target "${@/%/_libretro}"
	for core; do
		# Some emulators' builds give it its Android name already
		built=$(find "$build" -name "${core}_libretro.so" -o -name "${core}_libretro_android.so" | head -1)
		so=files/${core}_libretro_android.so
		cp "$built" "$so"
		"$ANDROID_NDK"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip -s "$so"
		zip=files/${core}_libretro-$version-android-$abi.zip
		rm -f "$zip"
		zip -j "$zip" "$so" "libretro/${core}_libretro.info" $licenses
		rm "$so"
	done
done
