#!/bin/bash
# run.sh <script.py> [arguments]: runs a part of the power-cut test as root in a mount and network space of its own. So nobody else sees its
# mounts, and nothing gets out. POWERCUT_FUSERMOUNT: a folder with fusermount3, where the system has none.
here=$(cd "$(dirname "$0")" && pwd)
exec unshare -m -n --propagation private python3 "$here/$1" "${@:2}"
