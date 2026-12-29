#!/usr/bin/env python3
"""Collects comms-hub, Qt and Qt WebEngine into one relocatable folder.

  bundle.py <comms-hub binary> <Qt prefix> <output folder>

libdocklayer.so, the dock's part for Wayland, comms-hub-vault, which shows the encrypted profiles, and install-update have to lie
beside the binary, and our own QtWebEngineProcess in the folder page_process there. The one of Qt comes along, too: ours is of use
only in the packages, see build-packages.sh.

The Qt prefix is a conda-forge environment (see build-packages.sh). Libraries that carry the build prefix inside them
(font, keyboard, D-Bus, GL driver and sound configuration) or must match the running desktop come from the user's own
system instead; the packages list them as dependencies.
"""
import json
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
    "printsupport": None, # Only this knows printers. Without it, or without the system's CUPS, there is still "Print to file".
    "networkinformation": {"libqglib.so", "libqnetworkmanager.so"},
    "wayland-shell-integration": {"libxdg-shell.so"},
    "wayland-decoration-client": None,
    "wayland-graphics-integration-client": {"libqt-plugin-wayland-egl.so", "libdmabuf-server.so", "libdrm-egl-server.so"},
}
# NSS opens these by name when the first https page loads, so no file says that it needs them. Without them the program
# ends there, and parts of the system's NSS, of another version, may not fit the bundled ones.
NSS_MODULES = ("libsoftokn3.so", "libfreebl3.so", "libfreeblpriv3.so", "libnssckbi.so")
# Takes the place of the build folder inside the libraries. OpenSSL loads its configuration, and any module that names,
# from the folder it was built for: that must not be one that somebody else can make. In /proc nobody can, and there is no
# process 0.
NOWHERE = b"/proc/0"


def needed(path):
    out = subprocess.run(["readelf", "-d", path], capture_output=True, text=True, check=True).stdout
    return re.findall(r"\(NEEDED\).*\[(.+?)\]", out)


def without_prefix(data, prefix):
    """Moves a binary the way conda does: a shorter path, and NUL bytes up to the old end of that C string."""
    def shorter(text):
        return text.group().replace(prefix, NOWHERE).ljust(len(text.group()), b"\0")
    return re.sub(re.escape(prefix) + rb"[^\0]*\0", shorter, data)


def copy_licenses(qt, sources, out):
    """Copies the licence texts of every package that a bundled file came from, and lists the packages."""
    packages = [json.loads(p.read_text()) for p in sorted((qt / "conda-meta").glob("*.json"))]
    owner = {name: package for package in packages for name in package["files"]}
    used = {}
    for source in sources:
        name = str(source.relative_to(qt))
        if name not in owner:
            sys.exit(f"no package owns {name}, so its licence is unknown")
        used.setdefault(owner[name]["name"], (owner[name], []))[1].append(source.name)

    rows = []
    for name, (package, files) in sorted(used.items()):
        info = Path(package["extracted_package_dir"]) / "info"
        texts = [(p, p.relative_to(info / "licenses")) for p in (info / "licenses").rglob("*") if p.is_file()]
        texts += [(qt / p, Path(p).name) for p in package["files"] if p.startswith("share/licenses/")]
        if not texts and package["license"] != "blessing":  # SQLite's: public domain, so there is no text to pass on.
            sys.exit(f"no licence text for {name} (looked in {info} and share/licenses)")
        for text, place in texts:
            target = out / name / place
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(text, target)
        about = json.loads((info / "about.json").read_text())
        recipe = about.get("extra", {}).get("remote_url") or package["url"]
        rows.append(f"| {name} {package['version']} | {package['license']} | {about.get('home', '')} | {recipe} | {', '.join(sorted(files))} |\n")

    # The LGPL of Qt and the exception of the GCC libraries both build on this text, which those packages leave out.
    ours = Path(__file__).resolve().parents[1] / "licenses"
    shutil.copyfile(ours / "GPL-3.0.txt", out / "GPL-3.0.txt")
    for font in ("OFL-HankenGrotesk.txt", "OFL-BarlowCondensed.txt"): # For the fonts inside the program.
        shutil.copyfile(ours / font, out / font)
    shutil.copyfile(ours / "wayland-protocols.txt", out / "wayland-protocols.txt") # For its module.
    notice = (Path(__file__).parent / "THIRD-PARTY.md").read_text(encoding="utf-8")
    (out / "THIRD-PARTY.md").write_text(notice + "".join(rows), encoding="utf-8")


def main():
    prefixes = {os.path.abspath(sys.argv[2]).encode(), os.path.realpath(sys.argv[2]).encode()}
    binary, qt, out = (Path(a).resolve() for a in sys.argv[1:4])
    if out.exists():
        sys.exit(f"{out} already exists")
    if any(len(prefix) < len(NOWHERE) for prefix in prefixes):
        sys.exit(f"the path of the Qt prefix has to be {len(NOWHERE)} characters or longer")
    lib = qt / "lib"
    for folder in ("bin", "lib", "libexec/comms-hub-native", "plugins", "resources", "translations/qtwebengine_locales"):
        (out / folder).mkdir(parents=True)

    # It uses private parts of Qt, so it has to come from the same build as the program and stay with this very Qt.
    module = binary.with_name("libdocklayer.so")
    if not module.exists():
        sys.exit(f"{module} is missing: the build has not found Qt's Wayland headers or wayland-scanner")

    vault = binary.with_name("comms-hub-vault")
    if not vault.exists():
        sys.exit(f"{vault} is missing, and without it no profile would be encrypted")
    helper = binary.with_name("page_process") / "QtWebEngineProcess"
    updater = binary.with_name("install-update") # Runs as root. Like the helper, it is of use only in the packages.

    placed = {binary: out / "bin/comms-hub", module: out / "bin/libdocklayer.so", vault: out / "libexec/comms-hub-vault",
              lib / "qt6/QtWebEngineProcess": out / "libexec/QtWebEngineProcess",
              helper: out / "libexec/comms-hub-native/QtWebEngineProcess", updater: out / "libexec/comms-hub-native/install-update"}
    for kind, names in PLUGINS.items():
        source = lib / "qt6/plugins" / kind
        if kind == "printsupport" and not source.is_dir():
            sys.exit(f"{source} is missing, and with it every printer")
        if source.is_dir():
            (out / "plugins" / kind).mkdir()
            for item in source.iterdir():
                if names is None or item.name in names:
                    placed[item] = out / "plugins" / kind / item.name
    for name in NSS_MODULES:
        if not (lib / name).exists():
            sys.exit(f"{name} is not in {lib}")
        placed[(lib / name).resolve()] = out / "lib" / name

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
        data = target.read_bytes()
        for prefix in prefixes:
            data = without_prefix(data, prefix)
        # What is left would be text that is not a C string, and has to be looked at by a person.
        if any(prefix in data or prefix.decode().encode("utf-16-le") in data for prefix in prefixes):
            sys.exit(f"{target.name} still names the build folder")
        target.write_bytes(data)
    if b'OPENSSLDIR: "' + NOWHERE not in (out / "lib/libcrypto.so.3").read_bytes():
        sys.exit("libcrypto.so.3 does not say where it looks for its configuration")

    for item in (qt / "share/qt6/resources").iterdir():
        if item.name.startswith(("qtwebengine", "icudtl", "v8_context")) and "devtools" not in item.name and not item.name.endswith(".debug.bin"):
            shutil.copy(item, out / "resources")
    # Without the DevTools pak F12 opens an empty window, so it is kept although it is large.
    shutil.copy(qt / "share/qt6/resources/qtwebengine_devtools_resources.pak", out / "resources")
    locales = next((p for p in (qt / "share/qt6/translations/qtwebengine_locales", qt / "translations/qtwebengine_locales") if p.is_dir()), None)
    if locales is None:
        sys.exit("qtwebengine_locales not found")
    shutil.copytree(locales, out / "translations/qtwebengine_locales", dirs_exist_ok=True)

    conf = "[Paths]\nPrefix = {}\nLibraries = lib\nPlugins = plugins\nLibraryExecutables = libexec\nData = .\nTranslations = translations\n"
    for folder, up in (("bin", ".."), ("libexec", ".."), ("libexec/comms-hub-native", "../..")):
        (out / folder / "qt.conf").write_text(conf.format(up))

    copy_licenses(qt, [source for source in placed if source not in (binary, module, vault, helper, updater)], out / "licenses")
    print("From the user's system:", " ".join(sorted(system)))


main()
