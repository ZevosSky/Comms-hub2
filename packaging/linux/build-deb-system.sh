#!/usr/bin/env bash
# Builds comms-hub with this distribution's own Qt WebEngine (6.8 or later) and packs it as a .deb for this release.
#   build-deb-system.sh <output folder>
# The better choice where it works: the engine comes with H.264 and AAC, which video calls and streams use, and gets its
# security fixes from the distribution. The package itself is only a few MB.
# Needs: cmake ninja-build g++ dpkg-dev qt6-base-dev qt6-svg-dev qt6-webengine-dev
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../.." && pwd)
out=$(mkdir -p "$1" && cd "$1" && pwd)
. "$here/deb.sh"
. <(sed -n 's/^\(ID\|VERSION_ID\)=/release_\1=/p' /etc/os-release) # Only these two: the file also sets VERSION and NAME.

cmake -G Ninja -S "$native" -B "$out/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=OFF
ninja -C "$out/build" -j"${JOBS:-$(nproc)}" comms-hub
root=$(mktemp -d "$out/root.XXXXXX")
DESTDIR=$root cmake --install "$out/build" --strip
chmod -R u=rwX,go=rX "$root"

# Reads the exact library packages out of the program. It insists on a source package around it.
source=$(mktemp -d "$out/shlibs.XXXXXX")
mkdir "$source/debian"
printf 'Source: %s\n\nPackage: %s\nArchitecture: amd64\n' "$name" "$name" > "$source/debian/control"
depends=$(cd "$source" && dpkg-shlibdeps -O "$root/usr/bin/comms-hub" | sed -n 's/^shlibs:Depends=//p')
[ -n "$depends" ]
# Loaded at run time, so nothing in the program names them: the X11 and Wayland plug-ins, the SVG icons and WebP pictures.
make_deb "$root" "$out/${name}_${version}_${release_ID}${release_VERSION_ID}_amd64.deb" "$version~$release_ID$release_VERSION_ID" \
    "$depends, qt6-qpa-plugins, qt6-wayland, qt6-svg-plugins, qt6-image-formats-plugins"
