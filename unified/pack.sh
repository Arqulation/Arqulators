#!/bin/sh

# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# pack.sh <folder>: from the folder's Arqulators-<arch>.AppImage, makes Arqulators-<arch>.tar beside it: the
# AppImage with every emulator in cores/, each one's newest release, or its nightly build while it has no
# release. The app installs them from the emulators folder next to it, and its Download All gets the same
# file. emulators.txt lists them, a line each: id, channel, version, SHA-256 and date, PC's, then ARM's, then
# Android's.
# An emulator that can't be had, or isn't the file GitHub lists, stops it. Android's tar is for the app's
# Download All there: it takes the nightly build where the release has none for Android, and leaves out an
# emulator with neither. Needs gh, logged in, and curl.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(cd "$1" && pwd)
android=android-arm64-v8a

# A release's file for an architecture: version, digest, date and address. Status 4 when there's no release,
# or no file in it for Android.
build() {
	if ! json=$(gh api "repos/Arqulation/$1/releases/$3" --jq ".assets[] | select(.name | test(\"^$2_libretro-[^-]+-$4[.]zip\$\")) |
		[(.name | ltrimstr(\"$2_libretro-\") | rtrimstr(\"-$4.zip\")), (.digest | ltrimstr(\"sha256:\")), .updated_at[:10], .browser_download_url] | join(\" \")" 2> "$5"); then
		grep -q 'HTTP 404' "$5" && return 4
		cat "$5" >&2
		return 1
	fi
	[ -n "$json" ] || [ "$4" != "$android" ] || return 4
	[ "$(echo "$json" | wc -w)" = 4 ] || { echo "$1: its $3 has no file for $4" >&2; return 1; }
	echo "$json"
}

pack() {
	arch=$1
	stage=$out/pack-$arch
	rm -rf "$stage"
	mkdir -p "$stage/Arqulators/emulators"
	cp "$here/../LICENSE" "$stage/Arqulators/"
	start="Every emulator for Arqulators on Android, which gets this file itself: Emulators, then Download All."
	if [ "$arch" != $android ]; then
		cp "$out/Arqulators-$arch.AppImage" "$stage/Arqulators/"
		start="Arqulators with every emulator. Start Arqulators-$arch.AppImage: it installs them from the emulators folder."
	fi
	list=$stage/Arqulators/emulators/emulators.txt
	{
		echo "$start"
		echo "Each is a libretro core too: its .zip in that folder works in RetroArch."
		echo
		echo "Their source code and licenses:"
	} > "$stage/Arqulators/README.txt"
	for file in "$here"/cores/*.cmake; do
		id=$(sed -n 's/^set(APP_ID \(.*\))$/\1/p' "$file")
		name=$(sed -n 's/^set(APP_NAME \(.*\))$/\1/p' "$file")
		channel=stable
		status=0
		found=$(build "$name" "$id" latest "$arch" "$stage/error") || status=$?
		if [ $status = 4 ]; then
			channel=nightly
			status=0
			found=$(build "$name" "$id" tags/nightly "$arch" "$stage/error") || status=$?
			if [ $status = 4 ] && [ "$arch" = $android ]; then
				continue
			elif [ $status != 0 ]; then
				echo "$name: nothing to pack" >&2
				return 1
			fi
		elif [ $status != 0 ]; then
			return 1
		fi
		set -- $found
		zip=$stage/Arqulators/emulators/${id}_libretro.zip
		curl -fsSL --retry 3 "$4" -o "$zip"
		[ "$(sha256sum < "$zip" | cut -d' ' -f1)" = "$2" ] || { echo "$name: the download isn't the file GitHub lists" >&2; return 1; }
		echo "$id $channel $1 $2 $3" >> "$list"
		echo "$name $([ $channel = stable ] && echo "$1" || echo "nightly $1"): https://github.com/Arqulation/$name" >> "$stage/Arqulators/README.txt"
	done
	rm -f "$stage/error"
	if [ ! -s "$list" ]; then
		rm -rf "$stage"
		echo "No emulator has a build for $arch yet"
		return
	fi
	tar --format=ustar --sort=name --owner=0 --group=0 --numeric-owner --mtime="$(tail -qn +1 "$list" | cut -d' ' -f5 | sort | tail -1)" \
		-cf "$out/Arqulators-$arch.tar" -C "$stage" Arqulators
	cp "$list" "$out/emulators-$arch.txt"
	rm -rf "$stage"
	echo "$(wc -c < "$out/Arqulators-$arch.tar") bytes, $(wc -l < "$out/emulators-$arch.txt") emulators: Arqulators-$arch.tar"
}

rm -f "$out/emulators.txt"
pack x86_64 &
first=$!
pack aarch64
wait $first
rm -f "$out/Arqulators-$android.tar"
: > "$out/emulators-$android.txt"
pack $android
cat "$out/emulators-x86_64.txt" "$out/emulators-aarch64.txt" "$out/emulators-$android.txt" > "$out/emulators.txt"
rm "$out/emulators-x86_64.txt" "$out/emulators-aarch64.txt" "$out/emulators-$android.txt"
