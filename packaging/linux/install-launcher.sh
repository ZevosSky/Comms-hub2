#!/bin/sh
# Adds this unpacked copy of Comms Hub to your desktop's menu, for your user only. Do not run it as root.
# It writes a menu entry and an icon below ~/.local/share. Run it again after you move the folder.
set -eu
here=$(cd "$(dirname "$0")" && pwd -P)
case $here in
    *[\"\'\\\`\$%\&\|]*) echo "The path of this folder has characters that a menu entry cannot hold: $here" >&2; exit 1 ;;
esac
id=com.garyyang.commshub.native
data=${XDG_DATA_HOME:-$HOME/.local/share}
mkdir -p "$data/applications" "$data/icons/hicolor/scalable/apps"
cp "$here/$id.svg" "$data/icons/hicolor/scalable/apps/"
sed "s|^Exec=.*|Exec=\"$here/bin/comms-hub\"|" "$here/$id.desktop" > "$data/applications/$id.desktop"
echo "Comms Hub is in your menu now: $data/applications/$id.desktop"

if [ "$(cat /proc/sys/kernel/apparmor_restrict_unprivileged_userns 2>/dev/null)" = 1 ]; then
    echo "This system does not let programs build a sandbox for web pages without a profile, and Comms Hub opens none without it. Run once:"
    echo "  sh '$here/apparmor-profile.sh' comms-hub-portable '$here/bin/comms-hub' '$here/libexec/QtWebEngineProcess' | sudo tee /etc/apparmor.d/comms-hub-portable"
    echo "  sudo apparmor_parser -r /etc/apparmor.d/comms-hub-portable"
fi
