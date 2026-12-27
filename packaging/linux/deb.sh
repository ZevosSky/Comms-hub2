# Shared by the scripts that pack a .deb. Sourced, not run. Needs $here (this folder), $native (the source folder) and
# $out (the output folder).
name=comms-hub-native
version=$(sed -n 's/^project(CommsHub VERSION \([0-9.]*\).*/\1/p' "$native/CMakeLists.txt")
maintainer='Gary Yang <ZevosSky@users.noreply.github.com>'

# make_deb <folder with the files to install> <package file> <version> <dependencies>
make_deb() {
    local deb
    deb=$(mktemp -d "$out/deb-stage.XXXXXX") # A new one each time; it stays next to the other build output.
    cp -a "$1/." "$deb/"
    chmod 755 "$deb"
    mkdir -p "$deb/DEBIAN" "$deb/etc/apparmor.d"
    install -m 644 "$here/apparmor-comms-hub-native" "$deb/etc/apparmor.d/comms-hub-native"
    cat > "$deb/DEBIAN/control" <<EOF
Package: $name
Version: $3
Architecture: amd64
Maintainer: $maintainer
Section: net
Priority: optional
Installed-Size: $(du -sk "$deb" | cut -f1)
Depends: $4
Recommends: ca-certificates, xdg-desktop-portal
Homepage: https://github.com/ZevosSky/Comms-hub2
Description: Your messaging apps in one light window
 Gmail, Discord, Messenger, Slack, Teams and any other web app side by side,
 each with its own sign-in. Idle apps sleep to free memory.
EOF
    echo /etc/apparmor.d/comms-hub-native > "$deb/DEBIAN/conffiles"
    cat > "$deb/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
# Load the profile only where the kernel restricts user namespaces and the parser knows the rule.
if [ "$1" = configure ] && [ -e /proc/sys/kernel/apparmor_restrict_unprivileged_userns ] && command -v apparmor_parser >/dev/null; then
    apparmor_parser -r -T -W /etc/apparmor.d/comms-hub-native || echo "comms-hub: could not load the AppArmor profile; the browser sandbox may refuse to start." >&2
fi
EOF
    cat > "$deb/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = purge ] || [ "$1" = remove ]; then
    if [ -e /sys/kernel/security/apparmor/profiles ] && grep -q '^comms-hub-native ' /sys/kernel/security/apparmor/profiles 2>/dev/null; then
        echo -n comms-hub-native > /sys/kernel/security/apparmor/.remove 2>/dev/null || true
    fi
fi
EOF
    chmod 755 "$deb/DEBIAN/postinst" "$deb/DEBIAN/postrm"
    dpkg-deb --root-owner-group -Zxz -b "$deb" "$2"
}
