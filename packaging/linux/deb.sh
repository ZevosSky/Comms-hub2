# Shared by the scripts that make packages. Sourced, not run. Needs $here (this folder), $native (the source folder) and
# $out (the output folder).
name=comms-hub-native
version=$(sed -n 's/^project(CommsHub VERSION \([0-9.]*\).*/\1/p' "$native/CMakeLists.txt")
maintainer='Gary Yang <ZevosSky@users.noreply.github.com>'

# need <tool>...: ends the script before it starts any work, with everything that is missing.
need() {
    local tool missing=
    for tool; do command -v "$tool" > /dev/null || missing="$missing $tool"; done
    [ -z "$missing" ] || { echo "Missing:$missing. README.md, \"Build on Linux\", says what to install." >&2; exit 1; }
}

# make_deb <folder with the files to install> <package file> <version> <dependencies> [more recommendations]
make_deb() {
    local deb
    deb=$(mktemp -d "$out/deb-stage.XXXXXX") # A new one each time; it stays next to the other build output.
    cp -a "$1/." "$deb/"
    chmod 755 "$deb"
    install -D -m 644 "$here/apparmor-comms-hub-native" "$deb/usr/share/comms-hub-native/apparmor-profile"
    mkdir "$deb/DEBIAN"
    cat > "$deb/DEBIAN/control" <<EOF
Package: $name
Version: $3
Architecture: amd64
Maintainer: $maintainer
Section: net
Priority: optional
Installed-Size: $(du -sk "$deb" | cut -f1)
Depends: $4
Recommends: ca-certificates, xdg-desktop-portal${5:+, $5}
Homepage: https://github.com/ZevosSky/Comms-hub2
Description: Your messaging apps in one light window
 Gmail, Discord, Messenger, Slack, Teams and any other web app side by side,
 each with its own sign-in. Idle apps sleep to free memory.
EOF
    # A newer release of the distribution brings a parser that knows the profile: this runs postinst again.
    echo "interest-noawait /etc/apparmor.d/abi" > "$deb/DEBIAN/triggers"
    cat > "$deb/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
case $1 in configure | triggered) ;; *) exit 0 ;; esac
new=/usr/share/comms-hub-native/apparmor-profile
profile=/etc/apparmor.d/comms-hub-native
restricted=$(cat /proc/sys/kernel/apparmor_restrict_unprivileged_userns 2>/dev/null || echo 0)
# The profile is written for AppArmor 4. An older one does not need it, and would report it as broken at every start.
if command -v apparmor_parser >/dev/null && apparmor_parser --skip-kernel-load --skip-cache "$new" >/dev/null 2>&1; then
    install -m 644 "$new" "$profile"
    if [ "$restricted" = 0 ] || apparmor_parser -r -T -W "$profile"; then exit 0; fi
fi
if [ "$restricted" != 0 ]; then
    echo "comms-hub: could not load the AppArmor profile, so the browser sandbox may refuse to start." >&2
fi
EOF
    cat > "$deb/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = purge ] || [ "$1" = remove ]; then
    rm -f /etc/apparmor.d/comms-hub-native # The copy that postinst made.
    if [ -e /sys/kernel/security/apparmor/profiles ] && grep -q '^comms-hub-native ' /sys/kernel/security/apparmor/profiles 2>/dev/null; then
        echo -n comms-hub-native > /sys/kernel/security/apparmor/.remove 2>/dev/null || true
    fi
fi
EOF
    chmod 755 "$deb/DEBIAN/postinst" "$deb/DEBIAN/postrm"
    dpkg-deb --root-owner-group -Zxz -b "$deb" "$2"
}

# make_dock_deb <folder with the files to install> <package file> <version> <dependencies>: the dock's part for Wayland
make_dock_deb() {
    local deb
    deb=$(mktemp -d "$out/deb-stage.XXXXXX")
    cp -a "$1/." "$deb/"
    chmod 755 "$deb"
    mkdir "$deb/DEBIAN"
    cat > "$deb/DEBIAN/control" <<EOF
Package: $name-dock-wayland
Version: $3
Architecture: amd64
Maintainer: $maintainer
Section: net
Priority: optional
Installed-Size: $(du -sk "$deb" | cut -f1)
Depends: $name (= $3), $4
Homepage: https://github.com/ZevosSky/Comms-hub2
Description: Comms Hub's dock on Wayland desktops
 The dock mode of Comms Hub on KDE Plasma, Sway and other Wayland desktops with
 wlr-layer-shell. It fits only the version of Qt it was built with, so it is a
 package of its own. The full window does not need it.
EOF
    dpkg-deb --root-owner-group -Zxz -b "$deb" "$2"
}
