#!/bin/sh
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# run.sh <command>...: runs a command in the Debian 11 container (package/appimage/Dockerfile), in the
# current folder, with ccache in front of every CMake build. For a release core for 32-bit ARM:
#
#   ARCHES=armv7 arqulators/package/toolchain/run.sh arqulators/package/cores/build.sh 1.0 arq_nes
#
# MEM (default 4g) and CPUS (default 2) limit it. ARQ_CCACHE is the cache's folder.
set -e
here=$(cd "$(dirname "$0")" && pwd)
cache=${ARQ_CCACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/arqulators-container}
mkdir -p "$cache"
docker build -q --build-arg COMPILER="${COMPILER:-gcc}" -t arqulators-appimage "$here/../appimage" > /dev/null
exec docker run --rm --memory="${MEM:-4g}" --memory-swap="${MEM:-4g}" --cpus="${CPUS:-2}" -u "$(id -u):$(id -g)" \
	-v "$PWD:$PWD" -w "$PWD" -v "$cache:/ccache" -e CCACHE_DIR=/ccache -e CCACHE_MAXSIZE=5G -e HOME=/tmp \
	-e CMAKE_C_COMPILER_LAUNCHER=ccache -e CMAKE_CXX_COMPILER_LAUNCHER=ccache \
	-e ARCHES -e COMPILER -e JOBS="${JOBS:-${CPUS:-2}}" arqulators-appimage "$@"
