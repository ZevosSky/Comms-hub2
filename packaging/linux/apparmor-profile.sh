#!/bin/sh
# Prints the AppArmor profiles that a copy of Comms Hub outside the packages' folders needs on Ubuntu 23.10 and later.
#   apparmor-profile.sh <profile name> <program>...
# They hold for whatever lies at these paths, so do not use them for a folder that others can write to. To load them:
#   apparmor-profile.sh comms-hub-build build/comms-hub | sudo tee /etc/apparmor.d/comms-hub-build
#   sudo apparmor_parser -r /etc/apparmor.d/comms-hub-build
set -eu
name=$1
shift
profiles=
number=1
for program; do
    path=$(realpath -e "$program") # The kernel looks at the path without links.
    case $path in
        *[]\"\\,*?{}^@\#\&\|[]*) echo "AppArmor cannot use this path because of its special characters: $path" >&2; exit 1 ;;
    esac
    [ $number = 1 ] && own=$name || own=$name-$number
    # One profile for each program. apparmor-comms-hub-native says why.
    profiles="$profiles
profile $own \"$path\" flags=(unconfined) {
  userns,
  include if exists <local/$name>
}
"
    number=$((number + 1))
done
cat <<EOF
# Lets Comms Hub build its browser sandbox. Grants that one right and restricts nothing else.
abi <abi/4.0>,
include <tunables/global>
$profiles
EOF
