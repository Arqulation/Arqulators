#!/bin/sh
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# clang 19 from apt.llvm.org on Debian 11, for COMPILER=clang: it builds against Debian 11's libraries,
# so the cores and apps still run on glibc 2.29 and later, and its code runs faster than GCC 10's.
set -eu
apt-get -o Acquire::Check-Valid-Until=false update
apt-get install -y --no-install-recommends curl ca-certificates gnupg
curl -sSfL https://apt.llvm.org/llvm-snapshot.gpg.key | gpg --dearmor > /usr/share/keyrings/apt.llvm.org.gpg
echo 'deb [signed-by=/usr/share/keyrings/apt.llvm.org.gpg] http://apt.llvm.org/bullseye/ llvm-toolchain-bullseye-19 main' > /etc/apt/sources.list.d/llvm.list
apt-get -o Acquire::Check-Valid-Until=false update
apt-get install -y --no-install-recommends clang-19
