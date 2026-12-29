#!/usr/bin/env python3
"""Renews everything that the packages are made of, or says what is behind. On Linux:

  renew.py            writes the newest versions and their hashes into linux/conda.lock, engine-minimum.txt and downloads.txt.
                      It downloads about 350 MB, builds nothing, and needs the program zstd or Python 3.14.
                      Look at the difference, let the tests run, and commit it as a change of its own.
  renew.py --check    prints what is behind, as a list in Markdown, or nothing. It changes no file.
  renew.py --authorities
                      renews only src/update/authorities.inc, which the first one does as well: who may sign our releases.

The engine is Qt WebEngine from conda-forge, together with the Qt it was built for.
"""
import base64
import datetime
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import xml.etree.ElementTree as ElementTree
import zipfile
from pathlib import Path

import fetch

HERE = Path(__file__).resolve().parent
LOCK = HERE / "linux/conda.lock"
MINIMUM = HERE / "engine-minimum.txt"
CONDA = "https://conda.anaconda.org/conda-forge"
NUGET = "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2"
QT = "https://download.qt.io/online/qtsdkrepository/windows_x86/desktop"
QT_ARCH = "msvc2022_64"
# Who may sign our releases. A wrong entry would open every user's PC, so two places have to say the same: Sigstore's own packages
# for Python and for JavaScript, which lie on servers of different companies.
AUTHORITIES = HERE.parent / "src/update/authorities.inc"
SIGSTORE = "https://tuf-repo-cdn.sigstore.dev"
SIGSTORE_PYTHON = "https://pypi.org/pypi/sigstore/json"
SIGSTORE_JAVASCRIPT = "https://registry.npmjs.org/@sigstore/tuf/latest"
AUTHORITY_MONTHS = 18 # So long before the last one ends, --check begins to say so.
QT_LAST = (6, 12) # Qt says that no later one supports Windows 10, and we do. So renew.py goes no further, and --check tells.
# What the Linux bundle is built with. The sysroot decides which C library the program needs: without it the compiler brings the
# newest one. Keep its version the same as "glibc" in linux/build-packages.sh.
WANTED = ["qt6-webengine", "gxx_linux-64", "sysroot_linux-64=2.28", "cmake", "ninja", "patchelf"]
ENGINE_LIBRARY = "lib/libQt6WebEngineCore.so."


def numbers(version):
    return [int(part) for part in re.findall(r"\d+", version)]


def text(address):
    return fetch.download(address).decode("utf-8")


def conda_newest(system, *names):
    """The newest package of each name, by version and then by build."""
    known = json.loads(text(f"{CONDA}/{system}/current_repodata.json"))
    found = {}
    for kind in ("packages", "packages.conda"):
        for file, package in known[kind].items():
            # "log" is a variant of NSIS that writes a log file on the user's PC.
            if package["name"] in names and "_log_" not in package["build"]:
                key = (numbers(package["version"]), package["build_number"])
                if package["name"] not in found or key > found[package["name"]][0]:
                    found[package["name"]] = (key, package, f"{CONDA}/{system}/{file}")
    if missing := set(names) - set(found):
        sys.exit(f"conda-forge has no {', '.join(missing)} for {system}")
    return [found[name][1:] for name in names]


def webview2_newest():
    versions = [v for v in json.loads(text(f"{NUGET}/index.json"))["versions"] if "-" not in v]
    return max(versions, key=numbers)


def qt_newest(last=(6, 999)):
    """No later than `last`. Folders are named after the version without its dots: qt6_6121 is 6.12.1."""
    known = {(6, int(minor), int(patch)) for minor, patch in re.findall(r'href="qt6_6(\d+)(\d)/"', text(f"{QT}/"))}
    if not known:
        sys.exit(f"No Qt 6 at {QT}/")
    return ".".join(map(str, max(version for version in known if version[:2] <= last)))


def qt_lines(version):
    """A line for downloads.txt for each archive that get-qt.py takes: the base packages and the image formats."""
    short = version.replace(".", "")
    folder = f"{QT}/qt6_{short}/qt6_{short}_{QT_ARCH}"
    wanted = {f"qt.qt6.{short}.win64_{QT_ARCH}", f"qt.qt6.{short}.addons.qtimageformats.win64_{QT_ARCH}"}
    lines = []
    for package in ElementTree.fromstring(text(f"{folder}/Updates.xml")).iter("PackageUpdate"):
        name = package.findtext("Name")
        if name not in wanted:
            continue
        wanted.remove(name)
        for archive in re.split(r",\s*", package.findtext("DownloadableArchives").strip()):
            address = f"{folder}/{name}/{package.findtext('Version')}{archive}"
            lines.append(f"qt-windows {version} {text(address + '.sha256').split()[0]} {address}")
    if wanted or not lines:
        sys.exit(f"{folder} lacks {', '.join(wanted) or 'archives'}")
    return lines


def authorities_in(trusted_root):
    """The certificates that Sigstore signs with today or later, as DER. The first of each chain is the one that signs."""
    now = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    return {base64.b64decode(one["certChain"]["certificates"][0]["rawBytes"], validate=True)
            for one in json.loads(trusted_root)["certificateAuthorities"] if one["validFor"].get("end", "9999") > now}


def authorities_newest():
    """Those that both packages name, and those that only one does."""
    wheel = next(file for file in json.loads(text(SIGSTORE_PYTHON))["urls"] if file["packagetype"] == "bdist_wheel")
    folder = SIGSTORE.replace(":", "%3A").replace("/", "%2F")
    with zipfile.ZipFile(io.BytesIO(fetch.checked(wheel["url"], wheel["digests"]["sha256"]))) as files:
        python = authorities_in(files.read(f"sigstore/_store/{folder}/trusted_root.json"))
    with tarfile.open(fileobj=io.BytesIO(fetch.download(json.loads(text(SIGSTORE_JAVASCRIPT))["dist"]["tarball"]))) as files:
        seeds = json.load(files.extractfile("package/seeds.json"))
        javascript = authorities_in(base64.b64decode(seeds[SIGSTORE]["targets"]["trusted_root.json"]))
    if not python & javascript:
        sys.exit("Sigstore's packages for Python and JavaScript have no authority in common")
    return python & javascript, python ^ javascript


def authorities_ours():
    """DER -> the last day, as authorities.inc has them."""
    found = re.findall(r'^// \S+, until (\d{4}-\d\d-\d\d), SHA-256 ([0-9a-f]{64})\n((?:"[^"]*",?\n)+)', AUTHORITIES.read_text(encoding="utf-8"), re.MULTILINE)
    ours = {base64.b64decode("".join(re.findall('"([^"]*)"', lines)), validate=True): last for last, _, lines in found}
    if not ours or [sha256 for _, sha256, _ in found] != [hashlib.sha256(one).hexdigest() for one in ours]:
        sys.exit(f"{AUTHORITIES} is not as this program writes it")
    return ours


def check_authorities():
    lines = []
    both, one = authorities_newest()
    ours = authorities_ours()
    if new := both - set(ours):
        lines.append(f"- **Who signs our releases:** Sigstore has a new authority, SHA-256 `{', '.join(sorted(hashlib.sha256(n).hexdigest() for n in new))}`. "
                     "Programs that do not know it only point to the release page. `python3 packaging/renew.py --authorities` takes it up. Make "
                     "a release that knows both before GitHub signs with the new one.")
    if one - set(ours):
        lines.append("- Who signs our releases: only one of Sigstore's two packages names a new authority. Look again next week.")
    if gone := [last for der, last in ours.items() if der not in both]:
        lines.append(f"- Who signs our releases: Sigstore does not name one of ours any more, the one that ends {', '.join(gone)}.")
    left = datetime.date.fromisoformat(max(ours.values())) - datetime.date.today()
    if left.days < AUTHORITY_MONTHS * 30:
        lines.append(f"- **Who signs our releases:** the last authority that the program knows ends on {max(ours.values())}. After that no program updates itself.")
    return lines


def renew_authorities():
    both, _ = authorities_newest()
    lines = [line for line in AUTHORITIES.read_text(encoding="utf-8").splitlines() if line.startswith("//")][:1]
    entries = []
    for der in both:
        said = subprocess.run(["openssl", "x509", "-inform", "DER", "-noout", "-enddate", "-dateopt", "iso_8601", "-subject", "-nameopt", "multiline"],
                              input=der, stdout=subprocess.PIPE, check=True).stdout.decode()
        last, name = re.search(r"notAfter=(\d{4}-\d\d-\d\d)", said), re.search(r"commonName\s*= ([\w.-]+)$", said, re.MULTILINE)
        if not last or not name:
            sys.exit(f"openssl does not say what this is: {said}")
        body = base64.b64encode(der).decode()
        entries.append((last[1], [f"// {name[1]}, until {last[1]}, SHA-256 {hashlib.sha256(der).hexdigest()}",
                                  *(f'"{body[i:i + 100]}"' for i in range(0, len(body), 100))]))
    for _, entry in sorted(entries):
        lines += [*entry[:-1], entry[-1] + ","]
    AUTHORITIES.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"{len(entries)} {'authority' if len(entries) == 1 else 'authorities'} of Sigstore, until {max(last for last, _ in entries)}")


def locked_engine():
    return re.search(r"/qt6-webengine-([\d.]+)-", LOCK.read_text(encoding="utf-8")).group(1)


def check():
    lines = []
    (engine, address), = conda_newest("linux-64", "qt6-webengine")
    if numbers(engine["version"]) > numbers(locked_engine()):
        lines.append(f"- **The web engine of the Linux bundle:** ours is Qt WebEngine {locked_engine()}, conda-forge has {engine['version']}.")
    elif address not in LOCK.read_text(encoding="utf-8"):
        lines.append(f"- The web engine of the Linux bundle: conda-forge has built {engine['version']} again.")
    for what, name, newest in (("Qt for Windows", "qt-windows", qt_newest(QT_LAST)), ("The WebView2 SDK", "webview2", webview2_newest())):
        ours = fetch.rows(name)[0][0]
        if numbers(newest) > numbers(ours):
            lines.append(f"- **{what}:** ours is {ours}, there is {newest}.")
    lines += check_authorities()
    if lines:
        lines.append("\n`python3 packaging/renew.py` renews all of it, the other libraries of the bundle included. "
                     "Users get it only with a new release.")
    later = qt_newest()
    if numbers(later)[:2] > list(QT_LAST):
        lines.append(f"\nThere is also Qt {later} for Windows. Qt has said that no version after 6.12 supports Windows 10. If ours need "
                     "not either, raise `QT_LAST` in `packaging/renew.py`.")
    print("\n".join(lines).strip(), end="\n" if lines else "")


def solve(micromamba, root):
    """What conda would install today. Nothing is taken over from an environment or a settings file that may be here."""
    command = [micromamba, "create", "--dry-run", "--json", "-y", "--no-rc", "-r", root, "-p", f"{root}/none", "--override-channels",
               "-c", "conda-forge", "--platform", "linux-64", *WANTED]
    clean = {name: value for name, value in os.environ.items() if not name.startswith(("CONDA", "MAMBA"))}
    done = subprocess.run(command, stdout=subprocess.PIPE, env=clean, check=False)
    if done.returncode:
        sys.exit("conda-forge has no set of packages that fits together")
    return sorted(json.loads(done.stdout)["actions"]["LINK"], key=lambda package: package["name"])


def security_version(package):
    """Up to which Chromium the engine has the security fixes. The library holds this version beside its own."""
    data = fetch.checked(package["url"], package["sha256"])
    with zipfile.ZipFile(io.BytesIO(data)) as outer:
        inner = next(name for name in outer.namelist() if name.startswith("pkg-"))
        with tarfile.open(fileobj=io.BytesIO(fetch.without_zstd(outer.read(inner)))) as files:
            library = next(files.extractfile(f).read() for f in files if f.isfile() and f.name.startswith(ENGINE_LIBRARY))
    found = {m.decode() for m in re.findall(rb"\0(\d{3}\.0\.\d{4,5}\.\d{1,3})(?=\0)", library)}
    if len(found) not in (1, 2): # One: nothing had to be added yet.
        sys.exit(f"Which of these is the version of the security fixes? {found or 'None found.'}")
    return max(found, key=numbers)


def write(path, lines):
    """Keeps the comment at the top."""
    head = [line for line in path.read_text(encoding="utf-8").splitlines() if line.startswith("#")]
    path.write_text("\n".join([*head, *lines]) + "\n", encoding="utf-8")


def renew():
    (micromamba, address), = conda_newest("linux-64", "micromamba")
    (nsis, nsis_address), = conda_newest("win-64", "nsis")
    sdk = webview2_newest()
    sdk_address = f"{NUGET}/{sdk}/microsoft.web.webview2.{sdk}.nupkg"
    qt = qt_lines(qt_newest(QT_LAST))
    with tempfile.TemporaryDirectory() as work:
        fetch.unpack(fetch.checked(address, micromamba["sha256"]), address, Path(work, "micromamba"))
        packages = solve(f"{work}/micromamba/bin/micromamba", f"{work}/root")
    renew_authorities()
    engine = next(package for package in packages if package["name"] == "qt6-webengine")
    fixes = security_version(engine)
    # The day conda-forge built it. Seconds or milliseconds, depending on who wrote the list.
    stamp = engine["timestamp"] if engine["timestamp"] < 1e11 else engine["timestamp"] / 1000
    day = datetime.datetime.fromtimestamp(stamp, datetime.timezone.utc).date()
    sdk_hash = hashlib.sha256(fetch.download(sdk_address)).hexdigest()

    write(LOCK, ["@EXPLICIT", *(f"{package['url']}#sha256:{package['sha256']}" for package in packages)])
    write(MINIMUM, [f"{fixes} {day}"])
    write(fetch.LIST, [f"micromamba {micromamba['version']}-{micromamba['build_number']} {micromamba['sha256']} {address}",
                       f"nsis {nsis['version']} {nsis['sha256']} {nsis_address}", f"webview2 {sdk} {sdk_hash} {sdk_address}", *qt])
    print(f"Qt WebEngine {engine['version']} with security fixes up to {fixes}, {len(packages)} packages from conda-forge, "
          f"WebView2 SDK {sdk}, Qt {qt[0].split()[1]} for Windows")


if __name__ == "__main__":
    if sys.argv[1:] == ["--check"]:
        check()
    elif sys.argv[1:] == ["--authorities"]:
        renew_authorities()
    elif sys.argv[1:]:
        sys.exit(__doc__)
    else:
        renew()
