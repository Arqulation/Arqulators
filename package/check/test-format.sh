#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# format.sh's test: a throwaway repository, a change per case, and what format.sh says about it.
#
#   package/check/test-format.sh
set -uo pipefail
format=$(cd "$(dirname "$0")" && pwd)/format.sh
tmp=$(mktemp -d) || exit 2
trap 'find "${tmp:?}" -mindepth 1 -delete; rmdir "${tmp:?}"' EXIT
# Not the machine's settings: a case must read the same everywhere.
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
export GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.invalid
export GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.invalid
passed=0 failed=0

# A repository with one commit, whose old.c is untidy already, tagged base.
repo() {
	dir=$(mktemp -d "$tmp/XXXXXX")
	cd "$dir" || exit 2
	git init -q -b main
	printf 'int a;\n  int untidy; \nint b;\n' > old.c
	git add -A
	git commit -qm base
	git tag base
}

commit() {
	git add -A
	git commit -qm change
}

# check <name> <exit status> [<output>]: format.sh against base says just that.
check() {
	local out status
	out=$("$format" "${base-base}" 2>/dev/null)
	status=$?
	if [ $status = "$2" ] && [ "$out" = "${3:-}" ]; then
		passed=$((passed + 1))
		echo "ok   $1"
	else
		failed=$((failed + 1))
		echo "FAIL $1: exit $status, expected $2"
		diff <(printf '%s' "${3:-}") <(printf '%s' "$out") | sed 's/^/     /'
	fi
}

tabs='indent with tabs'
spaces='no trailing spaces'
newline='ends with a newline'
crlf='LF line endings'

repo
printf 'int f(void)\n{\n\treturn 0;\n}\n' > new.c
commit
check 'a tidy file passes' 0

repo
printf 'int f(void)\n{\n  return 0;\n}\n' > new.c
commit
check 'two spaces of indent' 1 "::error file=new.c,line=3::$tabs"

repo
printf 'int a;  \nint b;\t\n\t\n' > new.c
commit
check 'spaces or tabs at the end' 1 "::error file=new.c,line=1::$spaces
::error file=new.c,line=2::$spaces
::error file=new.c,line=3::$spaces"

repo
printf 'int a;\nint b;' > new.c
commit
check 'no newline at the end' 1 "::error file=new.c,line=2::$newline"

repo
printf 'int a;\r\nint b;\n' > new.c
commit
check 'a CRLF line' 1 "::error file=new.c,line=1::$crlf"

repo
printf '  int a; ' > new.c
commit
check 'one line, each rule it breaks' 1 "::error file=new.c,line=1::$tabs
::error file=new.c,line=1::$spaces
::error file=new.c,line=1::$newline"

repo
printf 'int x = f(a,\n\t  b);\n\t\t    c();\n' > new.c
commit
check 'tabs then spaces, to align' 0

repo
printf '/*\n * a block comment\n *   and its list\n */\n\t/*\n\t * indented\n\t */\n' > new.c
commit
check 'a block comment' 0

repo
printf 'int a;\n  int untidy; \nint b;\nint c;\n' > old.c
commit
check 'an old untidy line beside a new one' 0

repo
printf 'int a;\n  int untidy; \nint b;\n  int c;\n' > old.c
commit
check 'a new untidy line, by its number' 1 "::error file=old.c,line=4::$tabs"

repo
mkdir -p deps/x third_party/y gfx/third_party gfx/deps arqulators
for f in deps/x/a.c third_party/y/a.h gfx/third_party/a.c gfx/deps/a.c; do
	printf '  int a; \r\n' > $f
done
# The submodule: a gitlink, whose diff is only the commit it pins.
git update-index --add --cacheinfo 160000,"$(git rev-parse HEAD)",arqulators
commit
check 'code from elsewhere' 0

repo
printf '  text  \r\n' > README.md
printf '  x = 1  \n' > tool.py
commit
check 'other files' 0

repo
for e in c h cpp hpp cc glsl vert frag comp; do
	printf '  x;\n' > "new.$e"
done
commit
check 'every kind of source' 1 "$(for e in c cc comp cpp frag glsl h hpp vert; do
	echo "::error file=new.$e,line=1::$tabs"
done)"

repo
git mv old.c moved.c
commit
check 'a moved file keeps its old lines' 0

repo
git switch -qc topic
printf 'int a;\n' > new.c
commit
git switch -q main
printf '  int theirs; \n' > theirs.c
commit
git tag moved-on
git switch -q topic
base=moved-on check "the base branch's own lines, since it moved on" 0

repo
printf '++ i; \n-- j; \n@@ k \n' > 'a new, file.c'
commit
check 'lines like diff headers, and a name with a space' 1 "::error file=a new%2C file.c,line=1::$spaces
::error file=a new%2C file.c,line=2::$spaces
::error file=a new%2C file.c,line=3::$spaces"

repo
git config diff.noprefix true
git config diff.interHunkContext 3
printf '  int z;\nint a;\n  int untidy; \nint b;\n  int y;\n' > old.c
commit
check "the user's diff settings" 1 "::error file=old.c,line=1::$tabs
::error file=old.c,line=5::$tabs"

repo
printf '  int a;\n' > new.c
git add new.c
check 'a change not committed yet' 1 "::error file=new.c,line=1::$tabs"

repo
printf 'int a;' > end.c
commit
git tag no-newline
printf 'int a;\nint b;\n' > end.c
commit
base=no-newline check 'an old end without a newline, mended' 0

repo
printf 'static void f(int a, int b,\n              int c[2],\n              int d)\n{\n}\n_Static_assert(sizeof(int) == 4 &&\n               sizeof(char) == 1, "sizes");\n' > new.c
commit
check 'a wrapped line, aligned under its bracket' 0

repo
printf 'static const int t[sizeof(int) +\n                   1];\n' > new.c
commit
check 'a wrapped line under a square bracket' 0

repo
printf 'static void f(int a,\n              int b)\n{\n  g(a,\n    b);\n}\n' > new.c
commit
check 'a space indent stays one after a wrapped signature' 1 "::error file=new.c,line=4::$tabs"

repo
printf 'static void f(int a)\n{\n\tputs("(");  // (\n  x = %s;\n\t/* ( */ /* [\n\t( */\n  y();\n}\n' "'('" > new.c
commit
check 'a bracket in a string or comment opens nothing' 1 "::error file=new.c,line=4::$tabs
::error file=new.c,line=7::$tabs"

repo
printf 'static void f(int a,\n' > wrap.c
commit
git tag wrap-head
printf 'static void f(int a,\n              int b);\n' > wrap.c
commit
base=wrap-head check 'the bracket may be on an old line' 0

repo
mkdir sub
printf '  int a;\n' > new.c
commit
cd sub || exit 2
check 'run from a folder inside' 1 "::error file=new.c,line=1::$tabs"

repo
base=0123456789012345678901234567890123456789 check 'a base commit that is not there' 2

repo
git switch -q --orphan other
git commit -qm unrelated --allow-empty
base=main check 'a base with no commit in common' 2

repo
base='' check 'no base' 2

echo "$passed passed, $failed failed"
[ $failed = 0 ]
