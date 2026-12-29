#!/usr/bin/env python3
"""Runs the self-test of a finished Linux program with each way to draw, and says which graphics libraries it has loaded meanwhile.

  drawing_lab.py <comms-hub>

For .github/workflows/linux-lab.yml. The program chooses by itself (src/engine/qtwebengine/Processes.cpp), unless one of these variables is set.
A machine of GitHub has no graphics card. So "rhi" shows that the way over OpenGL works with Mesa, which then computes the pictures. It says
nothing about a real card and its driver.
Needs sudo without a password: the program lets nobody else of its user look into it. Fails when a self-test does.
"""
import collections
import os
import re
import subprocess
import sys
import threading

WAYS = [{}, {"QT_QUICK_BACKEND": "rhi"}, {"QT_QUICK_BACKEND": "software"}, {"QT_QUICK_BACKEND": "software", "QT_XCB_GL_INTEGRATION": "none"}]
SECONDS = 400                       # The self-test itself gives up after 300.
NAMES = {"comms-hub": "the program", "QtWebEngineProc": "its other processes"}  # As the kernel cuts them off.
# $1: the processes from before, such as those of a Comms Hub that somebody uses here.
LOOK = r"""for one in /proc/[0-9]*; do
    case " $1 " in *" ${one#/proc/} "*) continue ;; esac
    read -r name 2>/dev/null < "$one/comm" || continue
    case "$name" in comms-hub|QtWebEngineProc) sed -n "s|^[^/]*/.*/|$name |p" "$one/maps" 2>/dev/null ;; esac
done | sort -u"""
GRAPHICS = re.compile(r"(lib(GL|EGL|OpenGL|gbm|drm|gallium|glapi|vulkan|vk_|VkLayer|LLVM|nvidia|cuda|swrast)|.*_dri\.so|.*_gbm\.so)")


def look_until(ended, before, found):
    while not ended.wait(0.5):
        for line in subprocess.run(["sudo", "-n", "bash", "-c", LOOK, "look", before], capture_output=True, text=True).stdout.splitlines():
            name, library = line.split(" ", 1)
            found[name].add(library)


def main():
    program = sys.argv[1]
    failed = False
    for way in WAYS:
        words = " ".join(f"{key}={value}" for key, value in way.items()) or "as it chooses itself"
        print(f"\n======== {words}", flush=True)
        found = collections.defaultdict(set)
        before = " ".join(filter(str.isdigit, os.listdir("/proc")))
        ended = threading.Event()
        watcher = threading.Thread(target=look_until, args=(ended, before, found))
        watcher.start()
        try:
            code = subprocess.run([program, "--self-test"], env=os.environ | way, timeout=SECONDS).returncode
        except subprocess.TimeoutExpired:
            code = "none, it did not end"
        ended.set()
        watcher.join()
        print(f"exit code: {code}")
        for name, who in NAMES.items():
            graphics = sorted(one for one in found[name] if GRAPHICS.match(one))
            print(f"{who}, {len(found[name])} files, for graphics: {' '.join(graphics) or 'none'}", flush=True)
        failed = failed or code != 0 or not all(found[name] for name in NAMES)
    if failed:
        sys.exit("A self-test has failed, or nothing could be seen of its processes")


main()
