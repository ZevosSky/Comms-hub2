#!/usr/bin/env bash
# Asks install-update, the root program of the packages, for everything that it must do and refuse.
#   root.sh <install-update> <folder>
# <install-update> is a test build that says it is 90.0.1, see src/update/Module.cmake, and <folder> the one that it was built with.
# As root, on a Debian or Ubuntu that is thrown away afterwards: it installs a small package of its own, and puts a program that only
# writes down what it is asked for in the place of dnf.
set -eu # Not pipefail: install-update may end before it has read everything.
helper=$(realpath "$1") keys=$(realpath "$2")
here=$(cd "$(dirname "$0")" && pwd)
[ "$(id -u)" = 0 ] || { echo "root.sh has to run as root" >&2; exit 2; }
work=$(mktemp -d)
name=comms-hub-update-test
trap 'dpkg --purge "$name" > /dev/null 2>&1 || true; rm -rf "$work"' EXIT
wrong=0

# deb <version> [dependency]: a package under the name that programs look for. What is in it says which one it is.
deb() {
    local root=$work/$1.root
    rm -rf "$root"
    mkdir -p "$root/DEBIAN" "$root/etc"
    echo "settings of $1" > "$root/etc/$name.conf"
    echo "/etc/$name.conf" > "$root/DEBIAN/conffiles"
    printf 'Package: %s\nVersion: %s\nArchitecture: amd64\nMaintainer: nobody <nobody@example.com>\nDescription: test\n' "$name" "$1" > "$root/DEBIAN/control"
    [ -z "${2:-}" ] || echo "Depends: $2" >> "$root/DEBIAN/control"
    cat > "$root/DEBIAN/postinst" <<'END'
#!/bin/sh
env > /tmp/comms-hub-update-test.env
[ ! -e /tmp/comms-hub-update-test.slow ] || sleep 4
END
    chmod 755 "$root/DEBIAN/postinst"
    dpkg-deb --root-owner-group -b "$root" "$work/comms-hub-native_$1_amd64.deb" > /dev/null
}
prove() { python3 "$here/make_proof.py" prove "$keys" "$1" "${@:2}" > "$work/$1.json"; }
# ask <version> <proof> <package>: what the program writes to stdin
ask() {
    echo "$1"
    python3 -c 'import os, struct, sys; sys.stdout.buffer.write(struct.pack(">I", os.path.getsize(sys.argv[1])))' "$2"
    cat "$2" "$3"
} 2> /dev/null
installed() { dpkg-query -W -f '${Version}' "$name" 2> /dev/null || true; }
# expect <what> <exit code> <version that is installed afterwards>, and the input at stdin. Not behind a pipe: there it could not count.
expect() {
    local code=0
    "$helper" > "$work/said" 2>&1 || code=$?
    if [ "$code" != "$2" ] || [ "$(installed)" != "$3" ] || [ -e /var/cache/comms-hub-native-update ]; then
        echo "WRONG $1: code $code and not $2, installed '$(installed)' and not '$3'"
        ls -la /var/cache/comms-hub-native-update 2> /dev/null || true
        sed 's/^/      /' "$work/said"
        wrong=$((wrong + 1))
    else
        echo "right $1: code $code, $(tail -n 1 "$work/said")"
    fi
}

deb 90.0.0; deb 90.0.1; deb 90.0.2; deb 90.0.3; deb 90.0.4 "a-package-that-is-nowhere"
echo "this stands for an rpm" > "$work/comms-hub-native-90.0.5-1.x86_64.rpm"
for version in 90.0.0 90.0.1 90.0.2 90.0.3 90.0.4; do prove "$version" "$work/comms-hub-native_${version}_amd64.deb"; done
prove 90.0.5 "$work/comms-hub-native-90.0.5-1.x86_64.rpm"
two=$work/comms-hub-native_90.0.2_amd64.deb
dpkg -i "$work/comms-hub-native_90.0.1_amd64.deb" > /dev/null
now=90.0.1

{ cat "$two"; echo x; } > "$work/changed.deb"
expect "a changed package" 2 $now < <(ask 90.0.2 "$work/90.0.2.json" "$work/changed.deb")
expect "the package of another version" 2 $now < <(ask 90.0.2 "$work/90.0.2.json" "$work/comms-hub-native_90.0.3_amd64.deb")
expect "a newer version than the proof says" 2 $now < <(ask 90.0.3 "$work/90.0.2.json" "$two")
grep -q "another version" "$work/said" || { echo "WRONG it has read the package without a proof"; wrong=$((wrong + 1)); }
expect "a genuine older version" 3 $now < <(ask 90.0.0 "$work/90.0.0.json" "$work/comms-hub-native_90.0.0_amd64.deb")
expect "the same version" 3 $now < <(ask 90.0.1 "$work/90.0.1.json" "$work/comms-hub-native_90.0.1_amd64.deb")
expect "a version that is none" 2 $now < <(ask "90.0.2/../x" "$work/90.0.2.json" "$two")
expect "a long version" 1 $now < <(ask "$(printf '9%.0s' {1..40})" "$work/90.0.2.json" "$two")
expect "nothing" 1 $now < /dev/null
expect "half a proof" 1 $now < <(ask 90.0.2 "$work/90.0.2.json" "$two" | head -c 1000)
expect "no package" 1 $now < <(ask 90.0.2 "$work/90.0.2.json" /dev/null)
expect "a package without its end" 2 $now < <(ask 90.0.2 "$work/90.0.2.json" "$two" | head -c -100)
expect "a proof of 4 GB" 2 $now < <({ echo 90.0.2; printf '\377\377\377\377'; head -c 300000 /dev/zero; })
expect "a package that does not end" 1 $now < <({ ask 90.0.2 "$work/90.0.2.json" "$two"; head -c 600M /dev/zero; })
expect "a package that apt-get does not want" 4 $now < <(ask 90.0.4 "$work/90.0.4.json" "$work/comms-hub-native_90.0.4_amd64.deb")
grep -q a-package-that-is-nowhere "$work/said" || { echo "WRONG it does not say why"; wrong=$((wrong + 1)); }

# Its words reach nobody any more: it has to clean up all the same.
"$helper" < <(ask 90.0.2 "$work/90.0.2.json" "$work/changed.deb") 2>&1 | :
[ ! -e /var/cache/comms-hub-native-update ] || { echo "WRONG nobody listens: it leaves its folder"; wrong=$((wrong + 1)); }

echo "changed by the user" > "/etc/$name.conf"
mkdir -m 700 /var/cache/comms-hub-native-update # As a run that was ended leaves it.
for left in package package.deb package.rpm log; do echo old > /var/cache/comms-hub-native-update/$left; done
LD_BIND_NOW=1 APT_CONFIG=/nowhere FROM_THE_CALLER=1 expect "a newer version" 0 90.0.2 < <(ask 90.0.2 "$work/90.0.2.json" "$two")
grep -q "changed by the user" "/etc/$name.conf" || { echo "WRONG the user's settings file is gone"; wrong=$((wrong + 1)); }
if grep -E 'FROM_THE_CALLER|APT_CONFIG|LD_BIND_NOW' /tmp/$name.env; then echo "WRONG that came from the caller"; wrong=$((wrong + 1)); fi

# The caller goes away in the middle, and a second one comes meanwhile.
touch /tmp/$name.slow
ask 90.0.3 "$work/90.0.3.json" "$work/comms-hub-native_90.0.3_amd64.deb" > "$work/input"
(exec setsid bash -c '"$1" < "$2" 2>&1 | sleep 1.5' _ "$helper" "$work/input") &
sleep 2.5
code=0; ask 90.0.2 "$work/90.0.2.json" "$two" | "$helper" 2> "$work/said" || code=$?
[ "$code" = 4 ] || { echo "WRONG a second one at the same time: code $code, $(cat "$work/said")"; wrong=$((wrong + 1)); }
echo "right a second one at the same time: $(cat "$work/said")"
wait
rm /tmp/$name.slow
if [ "$(dpkg-query -W -f '${db:Status-Abbrev}${Version}' $name)" = "ii 90.0.3" ]; then echo "right the caller goes away: installed all the same"
else echo "WRONG the caller goes away: $(dpkg-query -W -f '${db:Status-Abbrev}${Version}' $name)"; wrong=$((wrong + 1)); fi

if [ ! -e /usr/bin/dnf ]; then
    printf '#!/bin/sh\necho "$(umask) $@" > /tmp/%s.dnf\ncat "$3" > /tmp/%s.rpm\n' $name $name > /usr/bin/dnf
    chmod 755 /usr/bin/dnf
expect "an rpm" 0 90.0.3 < <(ask 90.0.5 "$work/90.0.5.json" "$work/comms-hub-native-90.0.5-1.x86_64.rpm")
    rm /usr/bin/dnf
    [ "$(cat /tmp/$name.dnf)" = "0022 -y install /var/cache/comms-hub-native-update/package.rpm" ] && cmp "$work/comms-hub-native-90.0.5-1.x86_64.rpm" /tmp/$name.rpm \
        || { echo "WRONG dnf was asked for $(cat /tmp/$name.dnf)"; wrong=$((wrong + 1)); }
fi
code=0; "$helper" --help < /dev/null 2> /dev/null || code=$?
[ "$code" = 1 ] || { echo "WRONG with an argument: code $code"; wrong=$((wrong + 1)); }
rm -f /tmp/$name.*
echo "$wrong wrong"
[ $wrong = 0 ]
