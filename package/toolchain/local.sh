#!/bin/sh
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# local.sh <folder>: puts the container's ARM compilers in a folder on this computer, for building
# without Docker. Then, in an emulator's folder:
#
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=<folder>/aarch64.cmake -DCMAKE_BUILD_TYPE=Release
#
# (or armv7.cmake). They use ccache if it's installed. The folder can be moved. Takes about 2 GB.
set -e
here=$(cd "$(dirname "$0")" && pwd)
[ $# = 1 ] || { echo "usage: $0 <folder>" >&2; exit 2; }
[ ! -e "$1/root" ] || { echo "$1/root is there already" >&2; exit 1; }
mkdir -p "$1/root" "$1/bin"
R=$(cd "$1" && pwd)
docker build -q -t arqulators-appimage "$here/../appimage" > /dev/null
docker run --rm arqulators-appimage sh -c 'cd / && tar -cf - usr/aarch64-linux-gnu usr/arm-linux-gnueabihf usr/include \
	usr/lib/gcc-cross usr/lib/aarch64-linux-gnu usr/lib/arm-linux-gnueabihf usr/lib/x86_64-linux-gnu usr/share/pkgconfig \
	lib/aarch64-linux-gnu lib/arm-linux-gnueabihf lib/x86_64-linux-gnu opt/sdl2-aarch64 \
	$(ls -d usr/bin/aarch64-linux-gnu* usr/bin/arm-linux-gnueabihf*)' | tar -C "$R/root" -xf -
# Links to /... would leave the folder: make them relative.
find "$R/root" -type l -lname '/*' | while read -r l; do
	t=$(readlink "$l")
	if [ -e "$R/root$t" ]; then ln -sfnr "$R/root$t" "$l"; else rm "$l"; fi
done
# A launcher for each tool, so that it uses the libraries and headers in root/ alone.
for t in "$R"/root/usr/bin/*; do
	n=${t##*/} sysroot=
	case $n in *-gcc | *-g++ | *-cpp | *-gcc-10 | *-g++-10 | *-cpp-10) sysroot=' --sysroot="$R/root"' ;; esac
	{
		echo '#!/bin/sh'
		echo 'R=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)'
		case $n in
		*-pkg-config)
			a=${n%-pkg-config}
			echo "export PKG_CONFIG_LIBDIR=\"\$R/root/usr/lib/$a/pkgconfig:\$R/root/usr/share/pkgconfig\" PKG_CONFIG_SYSROOT_DIR=\"\$R/root\""
			echo 'exec pkg-config "$@"' ;;
		*) echo "LD_LIBRARY_PATH=\"\$R/root/usr/lib/x86_64-linux-gnu\" exec \"\$R/root/usr/bin/$n\"$sysroot \"\$@\"" ;;
		esac
	} > "$R/bin/$n"
	chmod +x "$R/bin/$n"
done
cp "$here/local-aarch64.cmake" "$R/aarch64.cmake"
cp "$here/local-armv7.cmake" "$R/armv7.cmake"
cp "$here/local.cmake" "$R/local.cmake"
echo "$R is ready"
