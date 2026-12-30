#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# add.sh's test: throwaway emulators, by their tags, and what each is given.
#
#   package/check/test-add.sh
set -uo pipefail
add=$(cd "$(dirname "$0")" && pwd)/add.sh
tmp=$(mktemp -d) || exit 2
trap 'find "${tmp:?}" -mindepth 1 -delete; rmdir "${tmp:?}"' EXIT
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
export GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.invalid
export GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.invalid
cd "$tmp" || exit 2
passed=0 failed=0
file=.github/workflows/check.yml

# emulator <folder> [<tag>...]
emulator() {
	local dir=$1
	shift
	git init -q -b main "$dir"
	git -C "$dir" commit -qm base --allow-empty
	for tag; do
		git -C "$dir" tag "$tag"
	done
}

ok() {
	passed=$((passed + 1))
	echo "ok   $1"
}

no() {
	failed=$((failed + 1))
	echo "FAIL $1"
	printf '%s\n' "${2:-}" | sed 's/^/     /'
}

# run <name> <exit status> <pattern its output must match> <folder>...
run() {
	local name=$1 expected=$2 pattern=$3 out status
	shift 3
	out=$("$add" "$@" 2>&1)
	status=$?
	if [ $status = "$expected" ] && grep -qE -- "$pattern" <<< "$out"; then
		ok "$name"
	else
		no "$name: exit $status, expected $expected, saying '$pattern'" "$out"
	fi
}

# has <name> <folder> <the lines of its with:, or nothing for no with:>
has() {
	local expected
	expected=$(
		cat <<-'END'
		name: check
		on: pull_request
		permissions:
		  contents: read
		concurrency:
		  group: check-${{ github.ref }}
		  cancel-in-progress: true
		jobs:
		  check:
		    uses: Arqulation/Arqulators/.github/workflows/check.yml@main
		END
		[ -z "$3" ] || printf '    with:\n%s\n' "$3"
	)
	if [ -f "$2/$file" ] && diff <(printf '%s\n' "$expected") <(grep -v '^#' "$2/$file") > diff.txt; then
		ok "$1"
	else
		no "$1" "$(cat diff.txt 2>/dev/null || echo "no $2/$file")"
	fi
}

# refused <name> <folder> <what it says>: exit 1, and no file.
refused() {
	local out status
	out=$("$add" "$2" 2>&1)
	status=$?
	if [ $status = 1 ] && grep -qE -- "$3" <<< "$out" && [ ! -e "$2/$file" ]; then
		ok "$1"
	else
		no "$1: exit $status, expected 1 and no file, saying '$3'" "$out"
	fi
}

emulator untagged
refused 'no tag' untagged '^untagged: no v1\.0 or later'

emulator early v0.1 v0.9 v0.1a
refused 'v0 only' early '^early: no v1\.0 or later'

emulator nightly-only nightly
refused 'nightly only' nightly-only '^nightly-only: no v1\.0 or later'

emulator candidate v1.0-rc1
refused 'a release candidate' candidate '^candidate: no v1\.0 or later'

emulator arqNDS v1.0
run 'v1.0 gets one' 0 '^arqNDS: wrote' arqNDS
has 'no tests, no with:' arqNDS ''
if [ "$(git -C arqNDS rev-list --count HEAD)" = 1 ] && [ "$(git -C arqNDS status --porcelain)" = '?? .github/' ]; then
	ok 'nothing is committed or staged'
else
	no 'nothing is committed or staged' "$(git -C arqNDS status --porcelain)"
fi

emulator arqMSX v0.1a v1.10 nightly
run 'v1.10 gets one' 0 '^arqMSX: wrote' arqMSX
has 'its tests' arqMSX '      tests: all'

emulator arqPSX v2.6.1
mkdir -p arqPSX/.github/workflows
printf 'jobs:\n  nightly:\n    with:\n      cores: arq_psx\n      # clang 19: faster\n      compiler: clang\n' > arqPSX/.github/workflows/nightly.yml
run 'v2.6.1 gets one' 0 '^arqPSX: wrote' arqPSX
has "the nightly's compiler, and the list of tests" arqPSX '      compiler: clang
      tests: all bios-options-test controller-options-test gpu-progressive-test hardware-unload-test jit-handlers-test openbios-card-test cd-speed-test delay-slot-exception-test state-check-test jit-diff-test arcade-sets-test'

emulator elsewhere v1.0
git -C elsewhere remote add origin https://github.com/Arqulation/arqNEO.git
run 'a folder of another name' 0 '^arqNEO: wrote' elsewhere
has 'is known by where it came from' elsewhere '      tests: all'

emulator kept v1.0
mkdir -p kept/.github/workflows
echo mine > kept/$file
run 'a check.yml already there' 0 '^kept: .*already' kept
[ "$(cat kept/$file)" = mine ] || no 'a check.yml already there is left alone'

emulator arqDC v1.1
emulator arqN64 v1.0
run 'several folders, one refused' 1 '^arqN64: wrote' arqDC untagged arqN64
has 'the first of them' arqDC '      tests: all'

mkdir plain
refused 'a folder that is no repository' plain '^plain: not'
run 'no such folder' 1 '^absent: not' absent
run 'no folder' 2 '^usage:'

echo "$passed passed, $failed failed"
[ $failed = 0 ]
