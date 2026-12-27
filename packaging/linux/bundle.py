#!/usr/bin/env python3
"""Collects comms-hub, Qt and Qt WebEngine into one relocatable folder.

  bundle.py <comms-hub binary> <Qt prefix> <output folder>

The Qt prefix is a conda-forge environment (see build-packages.sh). Libraries that carry the build prefix inside them
(font, keyboard, D-Bus, GL driver and sound configuration) or must match the running desktop come from the user's own
system instead; the packages list them as dependencies.
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

FROM_SYSTEM = re.compile(
    r"^(ld-linux|lib(c|m|dl|rt|pthread|resolv|util|anl)\.so"
    r"|lib(EGL|GL|GLX|OpenGL|GLESv2|GLdispatch|gbm|drm\w*|vulkan)\.so"
    r"|libX\w+\.so|libxcb[\w-]*\.so|libxkbcommon[\w-]*\.so|libxkbfile\.so|libwayland-\w+\.so|libSM\.so|libICE\.so"
    r"|lib(asound|dbus-1|fontconfig|freetype|udev|uuid|cups)\.so"
    r"|lib(glib|gobject|gio|gmodule|gthread)-2\.0\.so)")
PLUGINS = {
    "platforms": {"libqxcb.so", "libqwayland.so", "libqoffscreen.so"},
    "xcbglintegrations": None,
    "tls": {"libqopensslbackend.so"},
    "imageformats": {"libqsvg.so", "libqgif.so", "libqico.so", "libqjpeg.so", "libqwebp.so"},
    "iconengines": None,
    "platformthemes": None,
    "platforminputcontexts": None,
    "networkinformation": {"libqglib.so", "libqnetworkmanager.so"},
    "wayland-shell-integration": {"libxdg-shell.so"},
    "wayland-decoration-client": None,
    "wayland-graphics-integration-client": {"libqt-plugin-wayland-egl.so", "libdmabuf-server.so", "libdrm-egl-server.so"},
}


def needed(path):
    out = subprocess.run(["readelf", "-d", path], capture_output=True, text=True, check=True).stdout
    return re.findall(r"\(NEEDED\).*\[(.+?)\]", out)


def main():
    binary, qt, out = (Path(a).resolve() for a in sys.argv[1:4])
    if out.exists():
        sys.exit(f"{out} already exists")
    lib = qt / "lib"
    for folder in ("bin", "lib", "libexec", "plugins", "resources", "translations/qtwebengine_locales"):
        (out / folder).mkdir(parents=True)

    placed = {binary: out / "bin/comms-hub", lib / "qt6/QtWebEngineProcess": out / "libexec/QtWebEngineProcess"}
    for kind, names in PLUGINS.items():
        source = lib / "qt6/plugins" / kind
        if source.is_dir():
            (out / "plugins" / kind).mkdir()
            for item in source.iterdir():
                if names is None or item.name in names:
                    placed[item] = out / "plugins" / kind / item.name

    system, todo, seen = set(), list(placed), set()
    while todo:
        for name in needed(todo.pop()):
            if FROM_SYSTEM.match(name):
                system.add(name)
            elif name not in seen:
                seen.add(name)
                source = lib / name
                if not source.exists():
                    sys.exit(f"{name} is neither in {lib} nor on the list of system libraries")
                placed[source.resolve()] = out / "lib" / name
                todo.append(source.resolve())

    for source, target in placed.items():
        shutil.copyfile(source, target)
        target.chmod(0o755)
        depth = os.path.relpath(out / "lib", target.parent)
        subprocess.run(["strip", "--strip-unneeded", target], check=False, stderr=subprocess.DEVNULL)
        subprocess.run([qt / "bin/patchelf", "--force-rpath", "--set-rpath", "$ORIGIN" if depth == "." else f"$ORIGIN/{depth}", target], check=True)

    for item in (qt / "share/qt6/resources").iterdir():
        if item.name.startswith(("qtwebengine", "icudtl", "v8_context")) and "devtools" not in item.name and not item.name.endswith(".debug.bin"):
            shutil.copy(item, out / "resources")
    # Without the DevTools pak F12 opens an empty window, so it is kept although it is large.
    shutil.copy(qt / "share/qt6/resources/qtwebengine_devtools_resources.pak", out / "resources")
    locales = next((p for p in (qt / "share/qt6/translations/qtwebengine_locales", qt / "translations/qtwebengine_locales") if p.is_dir()), None)
    if locales is None:
        sys.exit("qtwebengine_locales not found")
    shutil.copytree(locales, out / "translations/qtwebengine_locales", dirs_exist_ok=True)

    conf = "[Paths]\nPrefix = ..\nLibraries = lib\nPlugins = plugins\nLibraryExecutables = libexec\nData = .\nTranslations = translations\n"
    (out / "bin/qt.conf").write_text(conf)
    (out / "libexec/qt.conf").write_text(conf)

    leaks = [t.name for t in placed.values() if str(qt).encode() in t.read_bytes()]
    print("From the user's system:", " ".join(sorted(system)))
    print("Bundled files that mention the build prefix (check each is harmless):", " ".join(sorted(leaks)) or "none")


main()
