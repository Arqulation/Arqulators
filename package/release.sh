#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# The steps of .github/workflows/release.yml that aren't building. Run from the emulator's repository.
#
#   release.sh version <core>...           prints its version, once every place that has it agrees
#   release.sh check <folder> <core>...    gives the folder's files their release names, checks that each one
#                                          a release has is there and right, and writes SHA256SUMS
#
# ARM32=false: the emulator has no cores for 32-bit ARM, Linux or Android. MACOS=true or IOS=true: it has
# cores for macOS or iOS (package/cores/apple.sh). An emulator's own package/release-extras.sh
# <folder> <version>, if it has one, adds what only its releases have.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
fail() { echo "release: $*" >&2; exit 1; }
what=${1:-}
shift || true

described=$(mktemp)
trap 'rm -f "$described"' EXIT
cmake -DDESCRIPTOR="$PWD/app.cmake" -DOUT="$described" -P "$here/describe.cmake"
. "$described"
version=$APP_VERSION

case $what in
version)
	[ $# -ge 1 ] || fail "which cores?"
	echo "$version" | grep -qE '^[0-9]+(\.[0-9]+)+$' || fail "app.cmake's version is '$version'"
	for core; do
		info=$(sed -n 's/^display_version *= *"v\{0,1\}\(.*\)"/\1/p' "libretro/${core}_libretro.info")
		[ "$info" = "$version" ] || fail "${core}_libretro.info says version '$info', app.cmake '$version'"
	done
	echo "$version"
	;;
check)
	files=$1
	shift
	for arch in x86_64 aarch64; do
		[ ! -f "$files/$APP_NAME-$arch.AppImage" ] || mv "$files/$APP_NAME-$arch.AppImage" "$files/$APP_NAME-$version-$arch.AppImage"
	done
	[ ! -f "$files/$APP_NAME-arm64.apk" ] || mv "$files/$APP_NAME-arm64.apk" "$files/$APP_NAME-$version-android-arm64.apk"
	[ ! -f package/release-extras.sh ] || bash package/release-extras.sh "$files" "$version"

	# The processor each file is for, as readelf names it
	machine() { readelf -h "$1" | sed -n 's/^ *Machine: *//p'; }
	elf() {
		case $2 in
		x86_64 | android-x86_64) want='Advanced Micro Devices X86-64' ;;
		aarch64 | android-arm64-v8a) want=AArch64 ;;
		*) want=ARM ;;
		esac
		[ "$(machine "$1")" = "$want" ] || fail "$3 is for '$(machine "$1")', not $want"
	}
	part=$(mktemp -d)
	trap 'rm -rf "$described" "$part"' EXIT
	arches="x86_64 aarch64 android-arm64-v8a android-x86_64"
	[ "${ARM32:-true}" = false ] || arches="$arches armv7 android-armeabi-v7a"
	for core; do
		for arch in $arches; do
			name=${core}_libretro-$version-$arch.zip
			[ -s "$files/$name" ] || fail "$name is missing"
			so=${core}_libretro.so
			case $arch in android-*) so=${core}_libretro_android.so ;; esac
			unzip -qo "$files/$name" -d "$part/$core-$arch"
			for file in "$so" "${core}_libretro.info" LICENSE; do
				[ -s "$part/$core-$arch/$file" ] || fail "$name has no $file"
			done
			elf "$part/$core-$arch/$so" "$arch" "$name"
			nm -D --defined-only "$part/$core-$arch/$so" | grep -q ' retro_run$' || fail "$name isn't a libretro core"
		done
	done
	# macOS and iOS: each zip there with its core, every build of it for 64-bit ARM.
	apple() { # zip core library...
		local name=$1 core=$2 out=$part/${1%.zip} file
		shift 2
		[ -s "$files/$name" ] || fail "$name is missing"
		unzip -qo "$files/$name" -d "$out"
		for file in "$@" "${core}_libretro.info" LICENSE; do
			[ -s "$out/$file" ] || fail "$name has no $file"
		done
		for file; do
			file -b "$out/$file" | grep -q 'Mach-O 64-bit.*arm64' || fail "$name: $file isn't for 64-bit ARM"
		done
	}
	for core; do
		[ "${MACOS:-false}" = false ] || apple "${core}_libretro-$version-macos-arm64.zip" "$core" "${core}_libretro.dylib"
		[ "${IOS:-false}" = false ] || apple "${core}_libretro-$version-ios.xcframework.zip" "$core" \
			"${core}_libretro.xcframework/"ios-arm64{,-simulator}"/${core}_libretro.framework/${core}_libretro"
	done
	for arch in x86_64 aarch64; do
		name=$APP_NAME-$version-$arch.AppImage
		[ -s "$files/$name" ] || fail "$name is missing"
		elf "$files/$name" "$arch" "$name"
		chmod +x "$files/$name"
	done
	name=$APP_NAME-$version-android-arm64.apk
	[ -s "$files/$name" ] || fail "$name is missing"
	unzip -l "$files/$name" | grep -q 'lib/arm64-v8a/' || fail "$name has no 64-bit ARM code"
	(cd "$files" && rm -f SHA256SUMS && sha256sum -- * > "$part/SHA256SUMS" && mv "$part/SHA256SUMS" .)
	cat "$files/SHA256SUMS"
	;;
*) fail "version or check?" ;;
esac
