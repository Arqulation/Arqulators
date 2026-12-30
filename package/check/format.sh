#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# A few formatting rules, for the lines a change adds to C, C++ and shaders:
#
#   indent with tabs     spaces may align after the tabs, and under a ( or [ left open
#   no trailing spaces
#   ends with a newline
#   LF line endings
#
#   arqulators/package/check/format.sh <base-commit>
#
# Run in the emulator's repository. It looks at what is added since the branch left <base-commit>,
# committed or not, so old lines never fail a change; deps/, third_party/ and arqulators are other
# people's code. Each problem is one line that GitHub puts beside the code:
# ::error file=F,line=N::<rule>. Exit 0 when clean, 1 with problems, 2 when it can't tell.
set -uo pipefail
[ $# = 1 ] || { echo "usage: $0 <base-commit>" >&2; exit 2; }
# From the top, wherever it is run: the file names are the repository's.
top=$(git rev-parse --show-toplevel) && cd "$top" || exit 2
base=$(git merge-base "$1" HEAD) || { echo "$0: no commit in common with '$1'" >&2; exit 2; }
diff=$(mktemp) || exit 2
trap 'rm -f "${diff:?}"' EXIT

# Every setting that changes a diff's shape is set here, whatever the user's own are. To a file, not
# a pipe, so that a diff that fails is never read as a clean one.
git -c core.quotePath=false diff --no-color --no-ext-diff --no-textconv -M -U0 --inter-hunk-context=0 \
	--src-prefix=a/ --dst-prefix=b/ "$base" -- \
	'*.c' '*.h' '*.cpp' '*.hpp' '*.cc' '*.glsl' '*.vert' '*.frag' '*.comp' \
	':(exclude,glob)**/deps/**' ':(exclude,glob)**/third_party/**' ':(exclude)arqulators' \
	> "$diff" || exit 2

awk '
# The line without its strings and comments, where a bracket means nothing. comment says whether a
# block comment is still open.
function code(s,    out, two, q, i) {
	while (s != "") {
		if (comment) {
			if (!(i = index(s, "*/"))) break
			s = substr(s, i + 2)
			comment = 0
			continue
		}
		if (!match(s, /["\047\/]/)) return out s
		out = out substr(s, 1, RSTART - 1)
		s = substr(s, RSTART)
		two = substr(s, 1, 2)
		q = substr(s, 1, 1)
		if (two == "//") break
		if (two == "/*") {
			comment = 1
			s = substr(s, 3)
		} else if (q == "\"" && match(s, /^"([^"\\]|\\.)*"/))
			s = substr(s, RLENGTH + 1)
		else if (q == "\047" && match(s, /^\047([^\047\\]|\\.)*\047/))
			s = substr(s, RLENGTH + 1)
		else
			s = substr(s, 2)
	}
	return out
}
# Whether line n of the file goes on inside a ( or [: a long signature wrapped at the left margin is
# aligned with spaces and nothing before them. Counted from the nearest line above that does not start
# with a space.
function wrapped(n,    s, i, depth, lines) {
	if (path != loaded) {
		split("", source)
		split("", stripped)
		comment = 0
		while ((getline s < path) > 0) {
			source[++lines] = s
			stripped[lines] = code(s)
		}
		close(path)
		loaded = path
	}
	for (i = n - 1; i > 1 && source[i] ~ /^ /; i--);
	for (; i > 0 && i < n; i++) {
		s = stripped[i]
		depth += gsub(/[(\[]/, "", s)
		depth -= gsub(/[])]/, "", s)
	}
	return depth > 0
}
function problem(n, rule) {
	printf "::error file=%s,line=%d::%s\n", file, n, rule
	found = 1
}
/^diff --git / { hunk = 0; next }
# The new name, with the characters an annotation would read as its own written as their codes.
!hunk && /^\+\+\+ / {
	file = substr($0, 5)
	sub(/\t$/, "", file)
	sub(/^"/, "", file)
	sub(/"$/, "", file)
	sub(/^b\//, "", file)
	path = "./" file
	gsub(/%/, "%25", file)
	gsub(/:/, "%3A", file)
	gsub(/,/, "%2C", file)
	next
}
/^@@ / {
	hunk = 1
	split($3, at, ",")
	line = substr(at[1], 2) + 0
	added = 0
	next
}
hunk && /^\+/ {
	text = substr($0, 2)
	cr = sub(/\r$/, "", text)
	if (text ~ /^  / && !wrapped(line)) problem(line, "indent with tabs")
	if (text ~ /[ \t]$/) problem(line, "no trailing spaces")
	if (cr) problem(line, "LF line endings")
	line++
	added = 1
	next
}
# "\ No newline at end of file", of the line above it.
hunk && /^\\/ { if (added) problem(line - 1, "ends with a newline"); next }
{ added = 0 }
END { exit found }
' "$diff"
