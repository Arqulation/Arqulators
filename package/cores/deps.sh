#!/bin/sh
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# What build.sh needs, in a debian:bullseye container: a compiler for x86-64 and one for 64-bit ARM,
# with zlib for each (and clang, with COMPILER=clang; and one for 32-bit ARM, with armv7 in ARCHES). Bullseye is in Debian's archive now, whose Release files have expired.
set -eu
printf 'deb http://archive.debian.org/debian bullseye main\ndeb http://archive.debian.org/debian-security bullseye-security main\n' > /etc/apt/sources.list
dpkg --add-architecture arm64
apt-get -o Acquire::Check-Valid-Until=false update
apt-get install -y --no-install-recommends build-essential cmake git ca-certificates zip \
	zlib1g-dev crossbuild-essential-arm64 zlib1g-dev:arm64
case " ${ARCHES:-} " in
*" armv7 "*)
	dpkg --add-architecture armhf
	apt-get -o Acquire::Check-Valid-Until=false update
	apt-get install -y --no-install-recommends crossbuild-essential-armhf zlib1g-dev:armhf ;;
esac
[ "${COMPILER:-gcc}" = clang ] && "$(dirname "$0")/../appimage/clang.sh"
exit 0
