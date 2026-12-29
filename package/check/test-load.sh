#!/bin/bash
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# load.py's test: tiny cores built here, each right or wrong in one way. Needs a C compiler.
#
#   package/check/test-load.sh
set -uo pipefail
load=$(cd "$(dirname "$0")" && pwd)/load.py
tmp=$(mktemp -d) || exit 2
trap 'find "${tmp:?}" -mindepth 1 -delete; rmdir "${tmp:?}"' EXIT
cd "$tmp" || exit 2
passed=0 failed=0

# core <name> <api version> <library name> <library version> [<C to add>]
core() {
	cat > "$1.c" <<-END
	struct retro_system_info { const char *library_name, *library_version, *valid_extensions; _Bool need_fullpath, block_extract; };
	unsigned retro_api_version(void) { return $2; }
	void retro_get_system_info(struct retro_system_info *info)
	{
		info->library_name = $3;
		info->library_version = $4;
		info->valid_extensions = "rom|dsk";
	}
	${5:-}
	END
	"${CC:-cc}" -shared -fPIC -O0 -o "$1.so" "$1.c" || exit 2
	printf 'corename = "Test"\nsupported_extensions = "dsk|rom"\n' > "$1.info"
}

# check <name> <core> <exit status> <pattern its output must match>
check() {
	local out status
	out=$("$load" "$2.so" "$2.info" 2>&1)
	status=$?
	if [ $status = "$3" ] && grep -qE -- "$4" <<< "$out"; then
		passed=$((passed + 1))
		echo "ok   $1"
	else
		failed=$((failed + 1))
		echo "FAIL $1: exit $status, expected $3, saying '$4'"
		printf '%s\n' "$out" | sed 's/^/     /'
	fi
}

core good 1 '"Test"' '"1.0"'
check 'a good core' good 0 '^good.so: Test 1.0$'

core missing 1 '"Test"' '"1.0"' 'extern void nowhere(void); void retro_run(void) { nowhere(); }'
check 'a symbol nothing has' missing 1 '^::error::missing.so: .*nowhere'

core unnamed 1 '""' '"1.0"'
check 'an empty name' unnamed 1 '^::error::unnamed.so: .*name'

core unversioned 1 '"Test"' 0
check 'no version' unversioned 1 '^::error::unversioned.so: .*version'

core api 2 '"Test"' '"1.0"'
check 'another API version' api 1 '^::error::api.so: .*retro_api_version.* 2'

core bare 1 '"Test"' '"1.0"'
"${CC:-cc}" -shared -fPIC -x c -o bare.so - <<< 'int nothing;' || exit 2
check 'a library that is no core' bare 1 '^::error::bare.so: .*retro_api_version'

core other 1 '"Test"' '"1.0"'
printf 'supported_extensions = "rom|cas"\n' > other.info
check 'other extensions than the .info only warn' other 0 '^::warning::other.so: .*takes dsk.rom, other.info says cas.rom$'

core silent 1 '"Test"' '"1.0"'
printf 'corename = "Test"\n' > silent.info
check 'a .info with no extensions warns' silent 0 '^::warning::silent.so: '

core noinfo 1 '"Test"' '"1.0"'
rm noinfo.info
check 'no .info' noinfo 1 '^::error::noinfo.so: .*noinfo.info'

check 'no such core' absent 1 '^::error::absent.so: '

echo "$passed passed, $failed failed"
[ $failed = 0 ]
