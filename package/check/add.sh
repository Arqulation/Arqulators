#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# Gives an emulator the pull request checks: writes its .github/workflows/check.yml and commits nothing.
#
#   package/check/add.sh <emulator folder>...
#
# Only one with a v1.0 or later tag gets them (v0.9 and nightly don't count), and a check.yml that is
# already there is left alone. The compiler is its nightly's; its tests are listed below. Exit 1 if a
# folder was refused.
set -uo pipefail
[ $# -gt 0 ] || { echo "usage: $0 <emulator folder>..." >&2; exit 2; }

# The targets that build an emulator's tests, for those whose tests pass with no file of their own.
tests_of() {
	case $1 in
	arqDC | arqJAG | arqMDL | arqMSX | arqNEO) echo all ;;
	arqPSX) echo "all bios-options-test controller-options-test gpu-progressive-test hardware-unload-test jit-handlers-test openbios-card-test cd-speed-test delay-slot-exception-test state-check-test jit-diff-test arcade-sets-test" ;;
	esac
}

# add <folder>: non-zero when it is refused.
add() {
	local dir name url file compiler tests
	dir=$(cd "$1" 2>/dev/null && pwd) && [ -e "$dir/.git" ] || { echo "$1: not an emulator's repository"; return 1; }
	# By where it was cloned from, since a folder may be called anything.
	url=$(git -C "$dir" config --get remote.origin.url)
	url=${url%/}
	url=${url%.git}
	name=${url##*[/:]}
	name=${name:-${dir##*/}}
	git -C "$dir" tag -l 'v*' | grep -qE '^v[1-9][0-9]*(\.[0-9]+)+$' ||
		{ echo "$name: no v1.0 or later tag, so no checks"; return 1; }
	file=$dir/.github/workflows/check.yml
	[ ! -e "$file" ] || { echo "$name: it already has a check.yml, left as it is"; return 0; }

	compiler=$(sed -n 's/^[[:space:]]*compiler:[[:space:]]*\([a-z0-9]*\).*/\1/p' "$dir/.github/workflows/nightly.yml" 2>/dev/null | head -n1)
	tests=$(tests_of "$name")
	mkdir -p "${file%/*}" || return 1
	{
		cat <<-'END'
		# Each pull request: the added lines are tidy, the libretro cores build, the tests pass and each core
		# loads, by Arqulators' check workflow. It only reads, and publishes nothing.
		name: check
		on: pull_request
		permissions:
		  contents: read
		# One at a time for each pull request; a new push stops the check of the last.
		concurrency:
		  group: check-${{ github.ref }}
		  cancel-in-progress: true
		jobs:
		  check:
		    uses: Arqulation/Arqulators/.github/workflows/check.yml@main
		END
		[ -z "$compiler$tests" ] || echo '    with:'
		[ -z "$compiler" ] || echo "      compiler: $compiler"
		[ -z "$tests" ] || echo "      tests: $tests"
	} > "$file" || return 1
	echo "$name: wrote $file (compiler: ${compiler:-gcc}, tests: ${tests:-none})"
}

status=0
for folder; do
	add "$folder" || status=1
done
exit $status
