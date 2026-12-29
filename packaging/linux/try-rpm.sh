#!/usr/bin/env bash
# Installs the .rpm on a bare Fedora or openSUSE, looks whether anything is missing there, and removes it again.
#   docker run --rm -v "$PWD:/from:ro" <image> /from/packaging/linux/try-rpm.sh /from/<the .rpm>
# As root, and only in a container that is thrown away. No page is opened: that needs a screen, and a sandbox inside the container's own.
set -euo pipefail
rpm=$1
name=$(rpm -qp --qf '%{NAME}' "$rpm")
version=$(rpm -qp --qf '%{VERSION}' "$rpm")

# It is done as well with 102 and 103, something wants a restart, and with 106, a source of other packages did not answer.
zypper_yes() { zypper --non-interactive "$@" || [[ $? =~ ^10[236]$ ]]; }

# Nothing that is only recommended: it could bring a library that the package forgets to ask for.
if command -v dnf > /dev/null; then
    dnf install -y --setopt=install_weak_deps=False "$rpm"
    remove=(dnf remove -y)
else
    zypper_yes install --no-recommends --allow-unsigned-rpm "$rpm"
    remove=(zypper_yes remove)
fi
rpm -q "$name"

# As a user without a name, without rights and without a home.
said=$(chroot --userspec=65534:65534 / env -i PATH=/usr/bin HOME=/nonexistent LANG=C.UTF-8 comms-hub --version)
echo "$said"
grep -qxF "Comms Hub $version" <<< "$said"
grep -q "security fixes up to" <<< "$said" # So the engine and all below it could be loaded.

mapfile -t held < <(rpm -ql "$name")
looked=0 missing=
for file in "${held[@]}"; do
    if [ ! -f "$file" ] || [ -L "$file" ] || [ "$(head -c 4 "$file" | tr -d '\0')" != $'\x7fELF' ]; then continue; fi
    looked=$((looked + 1))
    if lacks=$(ldd "$file" 2>&1 | grep "not found"); then missing+="$file:"$'\n'"$lacks"$'\n'; fi
done
echo "$looked programs and libraries looked at"
if [ "$looked" = 0 ] || [ -n "$missing" ]; then echo "::error::Libraries are missing"; echo "$missing"; exit 1; fi

"${remove[@]}" "$name"
left=()
for file in "${held[@]}"; do if [ -e "$file" ] || [ -L "$file" ]; then left+=("$file"); fi; done
# And whatever has our name without being on that list.
shopt -s globstar dotglob nullglob nocaseglob
left+=(/{etc,home,opt,root,run,srv,tmp,usr,var}/**/*comms*hub*)
if [ ${#left[@]} != 0 ]; then echo "::error::This stays behind"; printf '%s\n' "${left[@]}"; exit 1; fi
echo "Installed, complete, and removed without a trace"
