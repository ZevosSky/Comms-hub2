#!/usr/bin/env python3
"""Fetches Qt for Visual C++ 2022, the version and the archives in ../downloads.txt: get-qt.py <folder>. Needs what aqtinstall.txt lists.

On GitHub the later steps find it in QT_FOLDER. With COMMSHUB_RELEASE set, it ends if the hashes are not written down.

aqtinstall compares each archive with the hash that Qt's server gives. That is no help against a changed server, so the hashes
come from downloads.txt instead. And since Qt 6.11 the packages for Windows lie in a folder for each compiler
(qt6_6112/qt6_6112_msvc2022_64), of which aqtinstall 3.3.0, its newest release, knows nothing.
"""
import os
import sys
from pathlib import Path

import aqt.installer
from aqt.archives import QtArchives
from aqt.exceptions import ChecksumDownloadFailure

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import fetch # noqa: E402

ARCH = "win64_msvc2022_64"
WRITTEN = fetch.rows("qt-windows")
VERSION = WRITTEN[0][0]
HASHES = {address: sha256 for _, sha256, address in WRITTEN if sha256 != "-"}
SERVER = "https://download.qt.io/"

folder_of = QtArchives._arch_ext
hash_from_server = aqt.installer.get_hash


def with_compiler(archives: QtArchives) -> str:
    found = folder_of(archives)
    is_new = archives.os_name == "windows" and (archives.version.major, archives.version.minor) >= (6, 11)
    return "_" + archives.arch.removeprefix("win64_") if is_new and not found else found


def written_hash(path: str, algorithm: str, timeout: tuple[float, float]) -> bytes:
    address = SERVER + path
    if HASHES:
        if address not in HASHES:
            raise ChecksumDownloadFailure(f"{address} is not in downloads.txt. Run packaging/renew.py")
        return bytes.fromhex(HASHES[address])
    found = hash_from_server(path, algorithm, timeout)
    sys.stdout.write(f"qt-windows {VERSION} {found.hex()} {address}\n") # In one piece: several helpers write at the same time.
    sys.stdout.flush()
    return found


# Out here and not in main(): aqtinstall starts helpers that read this file again, and they do the downloading.
QtArchives._arch_ext = with_compiler
aqt.installer.get_hash = written_hash


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    if not HASHES:
        if os.environ.get("COMMSHUB_RELEASE"):
            print("::error title=Qt for Windows has no hashes::A release needs them in packaging/downloads.txt. Run packaging/renew.py")
            return 1
        print("::warning title=Qt for Windows has no hashes::Put the lines below that begin with qt-windows into packaging/downloads.txt")
    # Never another version instead: what is tested has to be what is shipped.
    result = aqt.installer.Cli().run(["install-qt", "windows", "desktop", VERSION, ARCH, "-m", "qtimageformats", "-O", sys.argv[1]])
    if result:
        print(f"::error title=No Qt {VERSION}::Qt's server did not answer, or has other files than expected. The lines above say which.")
    elif settings := os.environ.get("GITHUB_ENV"):
        with open(settings, "a", encoding="utf-8") as file:
            file.write(f"QT_FOLDER={Path(sys.argv[1]).resolve() / VERSION / 'msvc2022_64'}\n")
    return result


if __name__ == "__main__":
    sys.exit(main())
