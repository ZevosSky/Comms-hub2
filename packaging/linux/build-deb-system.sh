#!/usr/bin/env bash
# Builds comms-hub with this distribution's own Qt WebEngine (6.8 or later) and packs it as a .deb for this release.
#   build-deb-system.sh <output folder> [--old-engine]
# That engine has H.264 and AAC, which some calls and streams use, and the package has about 1 MB. But the distribution decides
# when the engine gets its security fixes, and that can take long: Ubuntu 26.04 had brought none by the end of 2026.
# So this script ends when the engine is older than the one of the bundle. --old-engine builds the package all the same, for tests.
# Needs: cmake ninja-build g++ dpkg-dev python3 libssl-dev qt6-base-dev qt6-svg-dev qt6-webengine-dev. Not root.
# With qt6-base-private-dev and libwayland-dev it makes a second, small package: the dock on Wayland desktops. That one fits only the version of
# Qt it was built with. In the same package it would hold back every update of Qt, or go with the whole program.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../.." && pwd)
out=$(mkdir -p "$1" && cd "$1" && pwd)
. "$here/deb.sh"
need cmake ninja g++ dpkg-shlibdeps dpkg-deb python3 readelf
case ${2:-} in '' | --old-engine) ;; *) echo "build-deb-system.sh <output folder> [--old-engine]" >&2; exit 2 ;; esac
# Debian testing and unstable have a name but no number.
release=$(. /etc/os-release && echo "$ID${VERSION_ID:-${VERSION_CODENAME:-}}")

cmake -G Ninja -S "$native" -B "$out/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=OFF \
    -DCOMMSHUB_DOCK_MODULE_DIR="../lib/$name"
ninja -C "$out/build" -j"${JOBS:-$(nproc)}" comms-hub
fixes=$(engine_fixes "$out/build/comms-hub")
if [ "$(printf '%s\n' "$fixes" "$(minimum_fixes)" | sort -V | head -n 1)" != "$(minimum_fixes)" ]; then
    echo "The web engine of this system misses security fixes: it has those up to Chromium $fixes, and $(minimum_fixes) is wanted." >&2
    [ "${2:-}" = --old-engine ] || { echo "Use the package with its own engine, from build-packages.sh." >&2; exit 1; }
fi
root=$(mktemp -d "$out/root.XXXXXX")
DESTDIR=$root cmake --install "$out/build" --strip --component Unspecified
chmod -R u=rwX,go=rX "$root"
helper=$root/usr/libexec/$name/QtWebEngineProcess
chmod 711 "$helper" # Other programs of the user are kept out of the pages only if the user can't read this one.
python3 "$here/../check-protections.py" "$root/usr/bin/comms-hub" --others "$(dirname "$helper")"

# Reads the exact library packages out of the program. It insists on a source package around it.
source=$(mktemp -d "$out/shlibs.XXXXXX")
mkdir "$source/debian"
printf 'Source: %s\n\nPackage: %s\nArchitecture: amd64\n' "$other" "$other" > "$source/debian/control"
libraries() { (cd "$source" && dpkg-shlibdeps -O "$@" | sed -n 's/^shlibs:Depends=//p'); }
depends=$(libraries "$root/usr/bin/comms-hub" "$root/usr/lib/$name/comms-hub-vault" "$helper")
[ -n "$depends" ]

if [ -e "$out/build/libdocklayer.so" ]; then
    dock=$(mktemp -d "$out/dock.XXXXXX")
    DESTDIR=$dock cmake --install "$out/build" --strip --component dock-wayland
    chmod -R u=rwX,go=rX "$dock"
    python3 "$here/../check-protections.py" "$dock/usr/lib/$name/libdocklayer.so"
    dock_depends=$(libraries "$dock/usr/lib/$name/libdocklayer.so")
    case $dock_depends in
        *qt6-base-private-abi*) ;;
        *) echo "The package for the dock would not say which Qt it fits: $dock_depends" >&2; exit 1 ;;
    esac
    make_dock_deb "$dock" "$out/$name-dock-wayland_${version}_${release}_amd64.deb" "$version+$release" "$dock_depends"
else
    echo "No package for the dock on Wayland: that needs qt6-base-private-dev and libwayland-dev." >&2
fi

# Loaded at run time, so nothing in the program names them: the X11 and Wayland plug-ins, the SVG icons and WebP pictures. fuse3 has the
# program that mounts the encrypted profiles.
make_deb "$other" "$name" "$root" "$out/${other}_${version}_${release}_amd64.deb" "$version+$release" \
    "$depends, fuse3, qt6-qpa-plugins, qt6-wayland, qt6-svg-plugins, qt6-image-formats-plugins" "$name-dock-wayland, hunspell-en-us | hunspell-dictionary"
