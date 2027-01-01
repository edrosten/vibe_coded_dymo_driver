#!/bin/bash
# Get the development headers this project needs WITHOUT root, on Debian/Ubuntu.
#
# The normal way is simply:
#   sudo apt install libcups2-dev libcupsimage2-dev libusb-1.0-0-dev libavahi-client-dev
# Use this script only when that is not possible. It downloads the same -dev
# packages from the distro archive with "apt-get download", unpacks them into
# deps/sysroot, and writes pkg-config files that point there. The runtime
# libraries themselves are already installed on any desktop with CUPS.
#
# The Makefile picks deps/ up automatically when it exists.
set -euo pipefail

here=$(cd "$(dirname "$0")/.." && pwd)
deps=$here/deps
sysroot=$deps/sysroot
arch=$(dpkg-architecture -qDEB_HOST_MULTIARCH 2>/dev/null || gcc -dumpmachine)
syslib=/usr/lib/$arch

packages="libcups2-dev libcupsimage2-dev libusb-1.0-0-dev libavahi-client-dev libavahi-common-dev libdbus-1-dev"

mkdir -p "$deps/debs" "$sysroot" "$deps/pkgconfig"
(cd "$deps/debs" && apt-get download $packages)
for deb in "$deps"/debs/*.deb; do
	dpkg -x "$deb" "$sysroot"
done

# The -dev packages carry "libfoo.so -> libfoo.so.N" links whose targets live
# in the runtime packages, which are installed system-wide and not in the
# sysroot. Point each dangling link at the installed library.
libdir=$sysroot/usr/lib/$arch
find "$libdir" -maxdepth 1 -type l | while read -r link; do
	if [ ! -e "$link" ]; then
		target=$(basename "$(readlink "$link")")
		if [ -e "$syslib/$target" ]; then
			ln -sf "$syslib/$target" "$link"
		else
			echo "warning: $target is not installed in $syslib" >&2
		fi
	fi
done

# pkg-config files with the prefix moved into the sysroot.
for pc in "$libdir"/pkgconfig/*.pc "$sysroot"/usr/share/pkgconfig/*.pc; do
	[ -e "$pc" ] || continue
	sed -e "s|^prefix=/usr\$|prefix=$sysroot/usr|" \
	    -e "s|^libdir=/usr/|libdir=$sysroot/usr/|" \
	    -e "s|^includedir=/usr/|includedir=$sysroot/usr/|" \
	    "$pc" > "$deps/pkgconfig/$(basename "$pc")"
done

# This CUPS release ships cups-config and no cups.pc; write one.
cups_version=$(sed -n 's/^VERSION="\(.*\)"/\1/p' "$sysroot/usr/bin/cups-config")
cat > "$deps/pkgconfig/cups.pc" <<EOF
prefix=$sysroot/usr
libdir=$libdir
includedir=\${prefix}/include
cups_serverroot=/etc/cups

Name: cups
Description: CUPS (headers from a local sysroot)
Version: $cups_version
Libs: -L\${libdir} -lcupsimage -lcups
Cflags: -I\${includedir}
EOF

echo "Headers are in $sysroot; pkg-config files in $deps/pkgconfig"
PKG_CONFIG_PATH=$deps/pkgconfig pkg-config --modversion cups libusb-1.0 avahi-client
