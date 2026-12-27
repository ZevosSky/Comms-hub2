#!/bin/sh
# Prints the AppArmor profile that a copy of Comms Hub outside the packages' folders needs on Ubuntu 23.10 and later.
#   apparmor-profile.sh <profile name> <program>...
# It holds for whatever lies at these paths, so do not use it for a folder that others can write to. To load it:
#   apparmor-profile.sh comms-hub-build build/comms-hub | sudo tee /etc/apparmor.d/comms-hub-build
#   sudo apparmor_parser -r /etc/apparmor.d/comms-hub-build
set -eu
name=$1
shift
programs=
for program; do
    path=$(realpath -e "$program") # The kernel looks at the path without links.
    case $path in
        *[]\"\\,*?{}^@\#\&\|[]*) echo "AppArmor cannot use this path because of its special characters: $path" >&2; exit 1 ;;
    esac
    programs="$programs \"$path\""
done
sed -e "s|^@{comms_hub} =.*|@{comms_hub} =$programs|" -e "s|comms-hub-native|$name|" "$(dirname "$0")/apparmor-comms-hub-native"
