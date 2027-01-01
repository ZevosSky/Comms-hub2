#!/usr/bin/env bash
# Builds comms-hub with a web engine of its own and packs it as .tar.xz, .deb and .rpm. These are the packages for users: their
# engine is as new as the release. What it lacks is in README.md, "Packages".
#   build-packages.sh <output folder> [conda environment]
# Needs: python3, readelf, strip, xz, dpkg-deb, rpmbuild. Not root.
# The bundle carries its own Qt, so one build runs on any distribution whose C library is as new as $glibc. All of that Qt and the
# compiler are named in conda.lock, each package with its hash. ../renew.py renews that file.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../.." && pwd)
out=$(mkdir -p "$1" && cd "$1" && pwd)
env=${2:-$out/qt}
glibc=2.28 # As in ../renew.py.
. "$here/deb.sh"

need python3 readelf strip xz dpkg-deb rpmbuild
if [ ! -x "$env/bin/cmake" ]; then
    # Not one that may be installed here: it is micromamba that compares the hashes.
    [ -x "$out/micromamba/bin/micromamba" ] || python3 "$here/../fetch.py" micromamba "$out/micromamba"
    "$out/micromamba/bin/micromamba" create -y --no-rc -r "$out/conda" -p "$env" --override-channels -f "$here/conda.lock"
fi
jobs=${JOBS:-$(nproc)}
"$env/bin/cmake" -G Ninja -S "$native" -B "$out/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$env" \
    -DCMAKE_MAKE_PROGRAM="$env/bin/ninja" -DCMAKE_CXX_COMPILER="$env/bin/x86_64-conda-linux-gnu-g++" -DBUILD_TESTING=OFF
"$env/bin/ninja" -C "$out/build" -j"$jobs" comms-hub install-update
fixes=$(engine_fixes "$out/build/comms-hub")
if [ "$fixes" != "$(minimum_fixes)" ]; then
    echo "The engine has the security fixes up to Chromium $fixes, and ../engine-minimum.txt says $(minimum_fixes)." >&2
    echo "That file and conda.lock belong together: run packaging/renew.py." >&2
    exit 1
fi

root=$(mktemp -d "$out/root.XXXXXX") # A new one each time, like every work folder here.
mkdir -p "$root/opt" "$root/usr/bin" "$root/usr/share/applications" "$root/usr/share/icons/hicolor/scalable/apps"
python3 "$here/bundle.py" "$out/build/comms-hub" "$env" "$root/opt/comms-hub"
newest=$(find "$root/opt/comms-hub" -type f -perm -u+x -exec readelf -VW {} + | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1)
if [ "$(printf 'GLIBC_%s\n' "$glibc" "${newest#GLIBC_}" | sort -V | tail -1)" != "GLIBC_$glibc" ]; then
    echo "The bundle needs $newest, but it is meant for glibc $glibc and later." >&2
    exit 1
fi
python3 "$here/../check-protections.py" "$root"/opt/comms-hub/bin/comms-hub "$root"/opt/comms-hub/bin/*.so --others "$root/opt/comms-hub"
ln -s ../../opt/comms-hub/bin/comms-hub "$root/usr/bin/comms-hub"
cp "$here/com.garyyang.commshub.native.desktop" "$root/usr/share/applications/"
cp "$native/resources/icon.svg" "$root/usr/share/icons/hicolor/scalable/apps/com.garyyang.commshub.native.svg"
chmod -R u=rwX,go=rX "$root"

# Portable archive: just the folder, plus what the packages do when they are installed.
archive=$(mktemp -d "$out/archive.XXXXXX")
cp -r "$root/opt/comms-hub" "$archive/$name-$version"
rm -r "$archive/$name-$version/libexec/$name" # It does nothing for files that belong to the user.
cp "$here/com.garyyang.commshub.native.desktop" "$here/install-launcher.sh" "$here/apparmor-comms-hub-native" \
    "$here/apparmor-profile.sh" "$archive/$name-$version/"
cp "$native/resources/icon.svg" "$archive/$name-$version/com.garyyang.commshub.native.svg"
cp "$here/archive-readme.txt" "$archive/$name-$version/README.txt"
echo archive > "$archive/$name-$version/bin/package.txt" # How a copy renews itself, it reads there: src/update/Copy.h.
if [ -n "$(find "$archive/$name-$version" -type l)" ]; then echo "files.txt cannot name a link." >&2; exit 1; fi
(cd "$archive/$name-$version" && find . -type f -printf '%P\0' | sort -z | xargs -0 sha256sum) | sed 's/^\([0-9a-f]*\)  /\1 /' > "$archive/files.txt"
mv "$archive/files.txt" "$archive/$name-$version/"
# In the archive the folder has no version in its name, because the program replaces it with the next one. The list comes first:
# whatever ends the unpacking, by it the rest can be cleared away.
mv "$archive/$name-$version" "$archive/$name"
# -T1: in one piece. Newer versions of xz cut it for several threads, and then unpacking takes 600 MB of memory in place of 70.
tar -C "$archive" --owner=0 --group=0 -I "xz -9e -T1" -cf "$out/$name-$version-linux-x86_64.tar.xz" "$name/files.txt" --exclude="$name/files.txt" "$name"
read -r first < <(tar -tJf "$out/$name-$version-linux-x86_64.tar.xz" 2> /dev/null)
if [ "$first" != "$name/files.txt" ]; then echo "files.txt is not the first in the archive, but $first." >&2; exit 1; fi

# The question that polkit asks before it lets install-update run as root.
install -D -m 644 "$native/src/update/root/com.garyyang.commshub.native.policy" "$root/usr/share/polkit-1/actions/com.garyyang.commshub.native.policy"

# From here on root owns the files. Other programs of the user are kept out of the pages only if the user can't read this one.
chmod 711 "$root/opt/comms-hub/libexec/$name/QtWebEngineProcess"

# Debian and Ubuntu. Libraries that must match the user's desktop are dependencies (see bundle.py). The bundled engine
# plays sound through ALSA only, which these packages connect to PipeWire or PulseAudio. fuse3 is for whoever turns on the encryption. An
# update must not fail for want of it, so it is only recommended.
echo deb > "$root/opt/comms-hub/bin/package.txt"
make_deb "$name" "$other" "$root" "$out/${name}_${version}_amd64.deb" "$version" \
    "libc6 (>= $glibc), libasound2t64 | libasound2, libcups2t64 | libcups2, libdbus-1-3, libegl1, libfontconfig1, libfreetype6, libgbm1, libgl1, libglib2.0-0t64 | libglib2.0-0, libglx0, libice6, libopengl0, libsm6, libudev1, libwayland-client0, libwayland-cursor0, libwayland-egl1, libx11-6, libxcb-cursor0, libxcb-dri3-0, libxcb-glx0, libxcb-icccm4, libxcb-image0, libxcb-keysyms1, libxcb-randr0, libxcb-render-util0, libxcb-render0, libxcb-shape0, libxcb-shm0, libxcb-sync1, libxcb-xfixes0, libxcb-xkb1, libxcb1, libxcomposite1, libxdamage1, libxext6, libxfixes3, libxkbcommon-x11-0, libxkbcommon0, libxkbfile1, libxrandr2, libxtst6" \
    "fuse3, pipewire-alsa | pulseaudio, libasound2-plugins"

echo rpm > "$root/opt/comms-hub/bin/package.txt"
# Fedora and openSUSE. rpmbuild derives the library dependencies; the bundled ones are filtered out both ways.
bundled=$( (cd "$root/opt/comms-hub/lib" && ls) | sed 's/[.+]/\\\\&/g' | paste -sd'|')
cat > "$out/$name.spec" <<EOF
Name: $name
Version: $version
Release: 1
Summary: Your messaging apps in one light window
License: LicenseRef-Comms-Hub AND LGPL-3.0-only AND BSD-3-Clause AND OFL-1.1
URL: https://github.com/ZevosSky/Comms-hub2
Recommends: /usr/bin/fusermount3, ca-certificates, xdg-desktop-portal, (pipewire-alsa or alsa-plugins-pulseaudio or alsa-plugins-pulse)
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
/usr/share/polkit-1/actions/com.garyyang.commshub.native.policy
EOF
rpmbuild -bb --quiet --define "_topdir $(mktemp -d "$out/rpm.XXXXXX")" --define "_rpmdir $out" --define "_binary_payload w9.xzdio" \
    --define "_rpmfilename $name-$version-1.x86_64.rpm" "$out/$name.spec"
ls -lh "$out"/*.deb "$out"/*.rpm "$out"/*.tar.xz
