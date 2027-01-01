#!/bin/sh

# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# build.sh [emulator]: builds build-android/<name>-arm64.apk in the emulator's folder (by default the
# one this is a submodule of): SDL2 and its standalone app with the core for arm64-v8a with the NDK,
# then SDL's Java and the app's, packed and signed with the Android SDK's tools, without Gradle. The
# icon is the emulator's app/android-res, and app/android-java may have more of its Java; the licenses of
# the app's fonts and those app.cmake lists are in assets/licenses. ANDROID_NDK and ANDROID_HOME say where they are;
# SDL2_SOURCE, SDL2's source, else its release is downloaded. The signing key is kept in
# ~/.android/<id>.keystore (or KEYSTORE), so each build installs over the last.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "${1:-$here/../../..}" && pwd)
out=$root/build-android
ndk=${ANDROID_NDK:-$HOME/android-ndk-r27c}
sdk=${ANDROID_HOME:-$HOME/Android/Sdk}
tools=$sdk/build-tools/34.0.0
platform=$sdk/platforms/android-34/android.jar
abi=arm64-v8a
api=24
mkdir -p "$out"
describe() {
	cmake -DDESCRIPTOR="$root/app.cmake" "$@" -P "$here/../describe.cmake"
}
describe -DOUT="$out/app.sh"
. "$out/app.sh"

if [ -z "$SDL2_SOURCE" ]; then
	SDL2_SOURCE=$out/SDL2-2.32.10
	if [ ! -d "$SDL2_SOURCE" ]; then
		curl -sSfL -o "$out/SDL2-2.32.10.tar.gz" https://www.libsdl.org/release/SDL2-2.32.10.tar.gz
		echo "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165  $out/SDL2-2.32.10.tar.gz" | sha256sum -c - > /dev/null
		tar -xzf "$out/SDL2-2.32.10.tar.gz" -C "$out"
	fi
fi

# SDL2, then the app as libmain.so.
# SDL2 is aligned for 16 KB memory pages as the app is; the libraries are extracted as the app
# installs, so only their own alignment counts.
android="-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake -DANDROID_ABI=$abi -DANDROID_PLATFORM=$api -DCMAKE_BUILD_TYPE=Release -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON"
cmake -S "$SDL2_SOURCE" -B "$out/sdl-$abi" -G Ninja $android -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF > /dev/null
cmake --build "$out/sdl-$abi" > "$out/sdl-$abi.log" 2>&1 || { tail -20 "$out/sdl-$abi.log"; exit 1; }
cmake -S "$root" -B "$out/app-$abi" -G Ninja $android -D$APP_BUILD_OPTION=ON $APP_BUILD_ARGS \
	"-DSDL2_INCLUDE_DIR=$SDL2_SOURCE/include;$out/sdl-$abi/include;$out/sdl-$abi/include-config-release/SDL2" \
	"-DSDL2_LIBRARY=$out/sdl-$abi/libSDL2.so;log;android" > /dev/null
cmake --build "$out/app-$abi" --target $APP_BUILD_TARGET > "$out/app-$abi.log" 2>&1 || { tail -20 "$out/app-$abi.log"; exit 1; }

# The Java: SDL's activity and the app's, named by app.cmake, as dex, by the command-line tools' d8
# (build-tools 34's fails on SDL's classes).
rm -rf "$out/java" "$out/classes" "$out/dex" "$out/apk"
mkdir -p "$out/java/$APP_JAVA_PATH" "$out/classes" "$out/dex" "$out/apk/lib/$abi"
describe -DIN="$here/java/Start.java.in" -DOUT="$out/java/$APP_JAVA_PATH/Start.java"
describe -DIN="$here/java/Http.java.in" -DOUT="$out/java/$APP_JAVA_PATH/Http.java"
describe -DIN="$here/java/Second.java.in" -DOUT="$out/java/$APP_JAVA_PATH/Second.java"
describe -DIN="$here/java/App.java.in" -DOUT="$out/java/$APP_JAVA_PATH/$APP_JAVA_CLASS.java"
for file in "$root"/app/android-java/*.java.in; do
	[ ! -f "$file" ] || describe -DIN="$file" -DOUT="$out/java/$APP_JAVA_PATH/$(basename "$file" .in)"
done
describe -DIN="$here/AndroidManifest.xml.in" -DOUT="$out/AndroidManifest.xml"
javac -nowarn --release 8 -classpath "$platform" -d "$out/classes" \
	$(find "$SDL2_SOURCE/android-project/app/src/main/java" "$out/java" -name '*.java') 2> "$out/javac.log" || { cat "$out/javac.log"; exit 1; }
# The newest command-line tools installed (sdkmanager puts an update beside the running copy).
d8=$(ls "$sdk"/cmdline-tools/*/bin/d8 2>/dev/null | sort -V | tail -1)
[ -n "$d8" ] || { echo "no d8: install the Android SDK's command-line tools"; exit 1; }
"$d8" --release --lib "$platform" --min-api $api --output "$out/dex" $(find "$out/classes" -name '*.class')

# The package: manifest and icon, then the code and libraries, aligned and signed.
version=$(git -C "$root" rev-list --count HEAD)
name="$APP_VERSION-$(git -C "$root" rev-parse --short HEAD)"
"$tools/aapt2" compile --dir "$root/app/android-res" -o "$out/res.zip"
"$tools/aapt2" link -I "$platform" --manifest "$out/AndroidManifest.xml" -o "$out/apk/base.apk" "$out/res.zip" \
	--min-sdk-version $api --target-sdk-version 34 --version-code "$version" --version-name "$name"
cp "$out/dex/classes.dex" "$out/apk/"
cp "$out/sdl-$abi/libSDL2.so" "$out/app-$abi/libmain.so" "$out/apk/lib/$abi/"
"$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" "$out/apk/lib/$abi/"*.so
mkdir -p "$out/apk/assets/licenses"
cp "$here/../../LICENSES/OFL-1.1.txt" "$out/apk/assets/licenses/"
for file in $APP_LICENSES; do
	cp "$root/$file" "$out/apk/assets/licenses/"
done
(cd "$out/apk" && zip -q -r base.apk classes.dex assets && zip -q -0 base.apk lib/$abi/*.so)
"$tools/zipalign" -p -f 4 "$out/apk/base.apk" "$out/apk/aligned.apk"
key=${KEYSTORE:-$HOME/.android/$APP_ID.keystore}
if [ ! -f "$key" ]; then
	mkdir -p "$(dirname "$key")"
	keytool -genkeypair -keystore "$key" -storepass android -keypass android -alias $APP_ID -keyalg RSA -keysize 2048 \
		-validity 10000 -dname "CN=$APP_NAME" > /dev/null 2>&1
fi
"$tools/apksigner" sign --ks "$key" --ks-pass pass:android --key-pass pass:android --out "$out/$APP_NAME-arm64.apk" "$out/apk/aligned.apk"
echo "$(ls -la "$out/$APP_NAME-arm64.apk" | awk '{print $5}') bytes  $APP_NAME-arm64.apk  ($name)"
