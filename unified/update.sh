#!/bin/sh

# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# update.sh [emulator ...]: fetches the emulators' app.cmake from their main branches into cores/, by
# their names on GitHub (arqGBA); without any, those there already. A new one is all it takes for the
# app to have another emulator, if its core runs from a libretro frontend. arqCADE has no app, so its file
# is written here.
set -e
here=$(cd "$(dirname "$0")" && pwd)
[ $# -gt 0 ] || set -- $(sed -n 's/^set(APP_NAME \(.*\))$/\1/p' "$here"/cores/*.cmake | grep -vx arqCADE)
for name; do
	fresh=$here/cores/.fresh
	curl -fsSL "https://raw.githubusercontent.com/Arqulation/$name/main/app.cmake" -o "$fresh"
	id=$(sed -n 's/^set(APP_ID \(.*\))$/\1/p' "$fresh")
	[ -n "$id" ] || { echo "$name: no APP_ID in its app.cmake" >&2; rm -f "$fresh"; exit 1; }
	mv "$fresh" "$here/cores/$id.cmake"
	echo "$name: $id"
done
