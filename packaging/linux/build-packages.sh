#!/usr/bin/env bash
# Builds comms-hub with a bundled Qt WebEngine and packs it as .tar.gz, .deb and .rpm.
#   build-packages.sh <output folder> [conda environment]
# Needs: micromamba (or an existing environment), readelf, strip, dpkg-deb, rpmbuild.
# The bundle carries its own Qt, so one build runs on any distribution with glibc 2.28 or later.
# That Qt cannot play H.264 video or AAC sound. Where the distribution's Qt is new enough, build-deb-system.sh makes the
# better and smaller package.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../.." && pwd)
out=$(mkdir -p "$1" && cd "$1" && pwd)
env=${2:-$out/qt}
. "$here/deb.sh"

if [ ! -x "$env/bin/cmake" ]; then
    micromamba create -y -p "$env" --override-channels -c conda-forge \
        qt6-main=6.12.1 qt6-webengine=6.140.1 gxx_linux-64 cmake ninja patchelf
fi
jobs=${JOBS:-$(nproc)}
"$env/bin/cmake" -G Ninja -S "$native" -B "$out/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$env" \
    -DCMAKE_MAKE_PROGRAM="$env/bin/ninja" -DCMAKE_CXX_COMPILER="$env/bin/x86_64-conda-linux-gnu-g++" -DBUILD_TESTING=OFF
"$env/bin/ninja" -C "$out/build" -j"$jobs" comms-hub

root=$out/root
rm -rf "$root" "$out/$name-$version"
mkdir -p "$root/opt" "$root/usr/bin" "$root/usr/share/applications" "$root/usr/share/icons/hicolor/scalable/apps"
python3 "$here/bundle.py" "$out/build/comms-hub" "$env" "$root/opt/comms-hub"
mkdir -p "$root/opt/comms-hub/licenses"
cp "$here/THIRD-PARTY.md" "$root/opt/comms-hub/licenses/"
ln -s ../../opt/comms-hub/bin/comms-hub "$root/usr/bin/comms-hub"
cp "$here/com.garyyang.commshub.native.desktop" "$root/usr/share/applications/"
cp "$native/resources/icon.svg" "$root/usr/share/icons/hicolor/scalable/apps/com.garyyang.commshub.native.svg"
chmod -R u=rwX,go=rX "$root"

# Portable archive: just the folder, plus its launcher files.
cp -r "$root/opt/comms-hub" "$out/$name-$version"
cp "$here/com.garyyang.commshub.native.desktop" "$native/resources/icon.svg" "$out/$name-$version/"
tar -C "$out" --owner=0 --group=0 -czf "$out/$name-$version-linux-x86_64.tar.gz" "$name-$version"
rm -rf "$out/$name-$version"

# Debian and Ubuntu. Libraries that must match the user's desktop are dependencies (see bundle.py).
make_deb "$root" "$out/${name}_${version}_amd64.deb" "$version" \
    "libc6 (>= 2.28), libasound2t64 | libasound2, libdbus-1-3, libegl1, libfontconfig1, libfreetype6, libgbm1, libgl1, libglib2.0-0t64 | libglib2.0-0, libglx0, libice6, libopengl0, libsm6, libudev1, libwayland-client0, libwayland-cursor0, libwayland-egl1, libx11-6, libxcb-cursor0, libxcb-dri3-0, libxcb-glx0, libxcb-icccm4, libxcb-image0, libxcb-keysyms1, libxcb-randr0, libxcb-render-util0, libxcb-render0, libxcb-shape0, libxcb-shm0, libxcb-sync1, libxcb-xfixes0, libxcb-xkb1, libxcb1, libxcomposite1, libxdamage1, libxext6, libxfixes3, libxkbcommon-x11-0, libxkbcommon0, libxkbfile1, libxrandr2, libxtst6"

# Fedora and openSUSE. rpmbuild derives the library dependencies; the bundled ones are filtered out both ways.
bundled=$( (cd "$root/opt/comms-hub/lib" && ls) | sed 's/[.+]/\\\\&/g' | paste -sd'|')
cat > "$out/$name.spec" <<EOF
Name: $name
Version: $version
Release: 1
Summary: Your messaging apps in one light window
License: LicenseRef-Comms-Hub AND LGPL-3.0-only AND BSD-3-Clause
URL: https://github.com/ZevosSky/Comms-hub2
AutoProv: no
%global __requires_exclude ^($bundled)
%global __os_install_post %{nil}
%global _build_id_links none
%description
Gmail, Discord, Messenger, Slack, Teams and any other web app side by side, each with its own sign-in.
Idle apps sleep to free memory.
%install
cp -a "$root/." "%{buildroot}/"
%files
/opt/comms-hub
/usr/bin/comms-hub
/usr/share/applications/com.garyyang.commshub.native.desktop
/usr/share/icons/hicolor/scalable/apps/com.garyyang.commshub.native.svg
EOF
rpmbuild -bb --quiet --define "_topdir $out/rpm" --define "_rpmdir $out" --define "_binary_payload w19.zstdio" \
    --define "_rpmfilename $name-$version-1.x86_64.rpm" "$out/$name.spec"
rm -rf "$out/rpm"
ls -lh "$out"/*.deb "$out"/*.rpm "$out"/*.tar.gz
