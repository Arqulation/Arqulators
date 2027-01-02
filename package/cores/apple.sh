#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# An emulator's libretro cores for macOS and iOS, on 64-bit ARM, each zipped with its .info, its LICENSE
# and the license files its app.cmake lists in APP_LICENSES. Run from the emulator's repository, on a Mac
# with Xcode:
#
#   apple.sh <version> macos <core>...   files/<core>_libretro-<version>-macos-arm64.zip (macOS 11 or later)
#   apple.sh <version> ios <core>...     files/<core>_libretro-<version>-ios.xcframework.zip (iOS 17 or
#                                        later, device and simulator)
#
# iOS lets no app make code at run time: IOS_CMAKE_ARGS is what turns an emulator's recompilers off.
# TOOLS is Arqulators' folder (by default the emulator's arqulators submodule).
set -euo pipefail
[ $# -ge 3 ] || { echo "usage: $0 <version> macos|ios <core>..." >&2; exit 2; }
version=$1 platform=$2
shift 2
case $platform in macos | ios) ;; *) echo "macos or ios?" >&2; exit 2 ;; esac
root=$PWD
tools=${TOOLS:-$root/arqulators}
mkdir -p files
APP_LICENSES=
if [ -f app.cmake ]; then
	cmake -DDESCRIPTOR="$root/app.cmake" -DOUT="$root/files/app.sh" -P "$tools/package/describe.cmake"
	. files/app.sh
	rm files/app.sh
fi
licenses=$(printf '%s\n' LICENSE $APP_LICENSES | sort -u)

build() { # folder core cmake-args...
	local dir=$1 core=$2
	shift 2
	cmake -S . -B "$dir" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 "$@"
	cmake --build "$dir" -j"${JOBS:-$(sysctl -n hw.ncpu)}" --target "${core}_libretro"
}

for core; do
	name=${core}_libretro
	stage=$(mktemp -d)
	if [ "$platform" = macos ]; then
		build build-macos-arm64 "$core" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
		lib=$stage/$name.dylib
		cp "$(find build-macos-arm64 -name "$name.dylib" | head -1)" "$lib"
		strip -x "$lib"
		codesign --force --sign - "$lib"
		out=$root/files/$name-$version-macos-arm64.zip
	else
		slices=$(mktemp -d)
		frameworks=()
		for sdk in iphoneos iphonesimulator; do
			# shellcheck disable=SC2086  # one word per option
			build "build-$sdk" "$core" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=$sdk -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 \
				${IOS_CMAKE_ARGS:-}
			fw=$slices/$sdk/$name.framework
			mkdir -p "$fw"
			cp "$(find "build-$sdk" -name "$name.dylib" | head -1)" "$fw/$name"
			install_name_tool -id "@rpath/$name.framework/$name" "$fw/$name"
			strip -x "$fw/$name"
			# A library that changes a page's protection makes code, so it isn't an iOS core. This
			# can't see memory mapped as executable from the start.
			if nm -u "$fw/$name" | grep -E '^_(mprotect|pthread_jit_write_protect_np)$'; then
				echo "::error::$name for $sdk makes memory executable: turn its recompiler off" >&2
				exit 1
			fi
			plist=$fw/Info.plist
			supported=iPhoneOS
			[ $sdk = iphoneos ] || supported=iPhoneSimulator
			plutil -create xml1 "$plist"
			plutil -insert CFBundleExecutable -string "$name" "$plist"
			plutil -insert CFBundleIdentifier -string "org.arqulation.${core//_/-}" "$plist"
			plutil -insert CFBundlePackageType -string FMWK "$plist"
			plutil -insert CFBundleShortVersionString -string "$(echo "$version" | grep -oE '^[0-9]+(\.[0-9]+)*' || echo 0)" "$plist"
			plutil -insert CFBundleVersion -string 1 "$plist"
			plutil -insert CFBundleSupportedPlatforms -json "[\"$supported\"]" "$plist"
			plutil -insert MinimumOSVersion -string 17.0 "$plist"
			codesign --force --sign - "$fw"
			frameworks+=(-framework "$fw")
		done
		xcodebuild -create-xcframework "${frameworks[@]}" -output "$stage/$name.xcframework"
		find "$slices" -delete
		cat > "$stage/README-iOS.txt" <<EOF
For iOS 17.0 or later, device and simulator, 64-bit ARM. The signature is ad hoc: add the framework to an app
with "Embed & Sign", so that it is signed as the app is. iOS loads no code downloaded after that.
EOF
		out=$root/files/$name-$version-ios.xcframework.zip
	fi
	cp "libretro/$name.info" "$stage/"
	# shellcheck disable=SC2086  # one word per file
	cp $licenses "$stage/"
	rm -f "$out"
	(cd "$stage" && zip -qry "$out" .)
	find "$stage" -delete
	echo "$out"
done
