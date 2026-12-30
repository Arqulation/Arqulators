#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# Whether a frontend could load this libretro core, on the processor it was built for:
#
#   load.py <core.so> <core.info>
#
# Every symbol must be found as it loads, so one that only a game would have called for fails here.
# The core must speak libretro's API 1 and give its name and version. Extensions that differ from the
# .info's supported_extensions only warn. Each problem is one line for GitHub; exit 1 with an error.
# A symbol that Python's own libraries have (zlib's, libm's) counts as found.
import ctypes
import os
import re
import sys


class SystemInfo(ctypes.Structure):
	_fields_ = [("library_name", ctypes.c_char_p), ("library_version", ctypes.c_char_p),
		("valid_extensions", ctypes.c_char_p), ("need_fullpath", ctypes.c_bool),
		("block_extract", ctypes.c_bool)]


def fail(name, why):
	print(f"::error::{name}: {why}")
	sys.exit(1)


def extensions(text):
	return sorted(set(filter(None, text.lower().split("|"))))


def main():
	if len(sys.argv) != 3:
		print(f"usage: {sys.argv[0]} <core.so> <core.info>", file=sys.stderr)
		sys.exit(2)
	path, info_path = sys.argv[1:]
	name = os.path.basename(path)

	try:
		# A name with no folder would be looked for among the system's libraries.
		core = ctypes.CDLL(os.path.abspath(path), mode=os.RTLD_NOW)
		api = core.retro_api_version
		get_info = core.retro_get_system_info
	except (OSError, AttributeError) as error:
		fail(name, error)

	api.restype = ctypes.c_uint
	if api() != 1:
		fail(name, f"retro_api_version() is {api()}, not 1")
	info = SystemInfo()
	get_info.restype = None
	get_info(ctypes.byref(info))
	if not info.library_name:
		fail(name, "retro_get_system_info() gives no name")
	if not info.library_version:
		fail(name, "retro_get_system_info() gives no version")

	try:
		with open(info_path, encoding="utf-8") as file:
			listed = re.search(r'^supported_extensions\s*=\s*"([^"]*)"', file.read(), re.MULTILINE)
	except OSError as error:
		fail(name, error)
	core_has = extensions((info.valid_extensions or b"").decode(errors="replace"))
	if listed is None:
		print(f"::warning::{name}: {os.path.basename(info_path)} has no supported_extensions")
	elif extensions(listed[1]) != core_has:
		print(f"::warning::{name}: the core takes {'|'.join(core_has)}, "
			f"{os.path.basename(info_path)} says {'|'.join(extensions(listed[1]))}")

	print(f"{name}: {info.library_name.decode(errors='replace')} {info.library_version.decode(errors='replace')}")


if __name__ == "__main__":
	main()
