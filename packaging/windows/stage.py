#!/usr/bin/env python3
"""Collects comms-hub.exe, the comms-hub.dll beside it and everything that one loads into one folder.

  stage.py <comms-hub.exe> <Qt prefix> <WebView2 SDK> <output folder> [extra DLL folder ...]

The folder is what the .zip has in it, and what the installer unpacks as one version. files.txt in it names every file with its
SHA-256: by that a version is whole or not, and by that it is removed (src/update/Disk.h).
Works on Windows (MSVC) and for the MinGW cross-build: it follows the DLL import tables with objdump or dumpbin.
"""
import hashlib
import re
import shutil
import subprocess
import sys
from pathlib import Path

# All of them are needed. Without one the program still starts, and something small stops working without a word.
PLUGINS = {
    "platforms": ["qwindows"], "styles": ["qmodernwindowsstyle"], "tls": ["qschannelbackend"],
    "imageformats": ["qsvg", "qgif", "qico", "qjpeg", "qwebp"],  # qwebp is in Qt's extra module qtimageformats.
    "iconengines": ["qsvgicon"], "networkinformation": ["qnetworklistmanager"],
}


def imports(path):
    for tool in (["x86_64-w64-mingw32-objdump", "-p"], ["objdump", "-p"], ["dumpbin", "/nologo", "/dependents"]):
        if shutil.which(tool[0]):
            out = subprocess.run([*tool, str(path)], capture_output=True, text=True, check=True).stdout
            return set(re.findall(r"(?:DLL Name:\s*|^\s+)([\w.+-]+\.dll)\s*$", out, re.M | re.I))
    sys.exit("objdump or dumpbin is needed")


def main():
    exe, qt, sdk, out = (Path(a).resolve() for a in sys.argv[1:5])
    folders = [qt / "bin", *(Path(a) for a in sys.argv[5:])]
    if out.exists():
        sys.exit(f"{out} already exists")
    files = {exe: "comms-hub.exe", exe.with_suffix(".dll"): "comms-hub.dll", sdk / "build/native/x64/WebView2Loader.dll": "WebView2Loader.dll"}
    files |= {qt / "plugins" / kind / f"{name}.dll": f"plugins/{kind}/{name}.dll" for kind, names in PLUGINS.items() for name in names}
    # Texts that have to come along with Qt and with the loader.
    ours = Path(__file__).resolve().parents[1] / "licenses"
    texts = {ours / "GPL-3.0.txt": "GPL-3.0.txt", ours / "LGPL-3.0.txt": "LGPL-3.0.txt",
             ours / "OFL-HankenGrotesk.txt": "OFL-HankenGrotesk.txt", ours / "OFL-BarlowCondensed.txt": "OFL-BarlowCondensed.txt",
             sdk / "LICENSE.txt": "WebView2-LICENSE.txt", sdk / "NOTICE.txt": "WebView2-NOTICE.txt"}
    if missing := [str(f) for f in [*files, *texts] if not f.exists()]:
        sys.exit("Missing: " + ", ".join(missing))
    todo, seen = list(files), set()
    while todo:
        for name in imports(todo.pop()):
            if name.lower() in seen:
                continue
            seen.add(name.lower())
            source = next((f / name for f in folders if (f / name).exists()), None)
            if source:  # Anything else is part of Windows.
                files[source] = name
                todo.append(source)
    files |= {source: f"licenses/{name}" for source, name in texts.items()}
    for source, target in files.items():
        (out / target).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, out / target)
    (out / "qt.conf").write_text("[Paths]\nPrefix = .\nPlugins = plugins\n")
    (out / "THIRD-PARTY.md").write_text(
        "# Third-party software in this package\n\n"
        "| Part | Licence | Source |\n| --- | --- | --- |\n"
        "| Qt 6 (Core, Gui, Widgets, Network, Svg, Image Formats) | LGPL-3.0-only | https://download.qt.io |\n"
        "| libwebp, inside qwebp.dll | BSD-3-Clause | https://chromium.googlesource.com/webm/libwebp |\n"
        "| Hanken Grotesk, a font inside comms-hub.dll | OFL-1.1 | https://github.com/marcologous/hanken-grotesk |\n"
        "| Barlow Condensed, a font inside comms-hub.dll | OFL-1.1 | https://github.com/jpt/barlow |\n"
        "| WebView2Loader.dll | Microsoft WebView2 SDK licence (BSD-style) | https://www.nuget.org/packages/Microsoft.Web.WebView2 |\n\n"
        "The texts are in the folder licenses. Qt is linked dynamically: you may replace the Qt DLLs with your own build of\n"
        "the same version. Qt contains code of other projects, which it lists with their licences at\n"
        "https://doc.qt.io/qt-6/licenses-used-in-qt.html.\n")

    names = sorted(p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file())
    (out / "files.txt").write_bytes("".join(f"{hashlib.sha256((out / n).read_bytes()).hexdigest()} {n}\n" for n in names).encode("ascii"))
    print(f"{len(names)} files, {sum(p.stat().st_size for p in out.rglob('*') if p.is_file()) // 2**20} MB in {out}")
    unresolved = sorted(n for n in seen if re.match(r"(lib.*|qt6.*|msvcp.*|vcruntime.*)\.dll", n) and not (out / n).exists() and not any(n == t.lower() for t in map(str, names)))
    if unresolved:
        sys.exit("Not found, and not part of Windows: " + ", ".join(unresolved))


main()
