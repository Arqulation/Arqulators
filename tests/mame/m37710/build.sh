#!/bin/sh
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds a program that holds the shared M37702 (cpu/m37702) against MAME's: build.sh <MAME 0.289 source folder> <output folder>; then <output folder>/fuzz CASES SEED
set -e
here=$(cd "$(dirname "$0")" && pwd); repo=$here/../../..; mame=$1/src/devices/cpu/m37710; out=$2; mkdir -p "$out/mame"
cp "$mame"/m37710cm.h "$mame"/m37710il.h "$mame"/m37710op.h "$out/mame/"
python3 -I "$here/core.py" "$mame" "$out/mame"
gcc -std=gnu11 -O1 -g -Wall -Wextra -c -I"$repo/cpu/m37702" -o "$out/mine.o" "$here/mine.c"
for m in M0X0 M0X1 M1X0 M1X1; do
	printf '#include "emu.h"\n#include "m37710cm.h"\n#include "m37710il.h"\n#define EXECUTION_MODE EXECUTION_MODE_%s\n#include "m37710op.h"\n' $m > "$out/mame/$m.cpp"
	g++ -std=c++20 -O1 -w -Dprivate=public -Dprotected=public -I"$here/stub" -I"$out/mame" -c -o "$out/$m.o" "$out/mame/$m.cpp" &
done
wait
g++ -std=c++20 -O1 -g -w -I"$here/stub" -I"$out/mame" -I"$repo/cpu/m37702" -o "$out/fuzz" "$here/fuzz.cpp" "$out/mine.o" "$out"/M?X?.o
