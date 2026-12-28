#!/usr/bin/env python3
"""Fetches Qt for Visual C++ 2022: get-qt.py <version> <folder>. Needs what aqtinstall.txt lists.

Since Qt 6.11 the packages for Windows lie in a folder for each compiler (qt6_6112/qt6_6112_msvc2022_64). aqtinstall 3.3.0,
its newest release, looks one name short of that and finds nothing. When a newer release knows the folders, this file can
go and the workflow call "python -m aqt install-qt" itself.
"""
import sys

from aqt.archives import QtArchives
from aqt.installer import Cli

ARCH = "win64_msvc2022_64"


def add_compiler_folder() -> None:
    known = QtArchives._arch_ext

    def with_compiler(archives: QtArchives) -> str:
        found = known(archives)
        is_new = archives.os_name == "windows" and (archives.version.major, archives.version.minor) >= (6, 11)
        return "_" + archives.arch.removeprefix("win64_") if is_new and not found else found

    QtArchives._arch_ext = with_compiler


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    version, folder = sys.argv[1:]
    add_compiler_folder()
    # Never another version instead: what is tested has to be what is shipped.
    result = Cli().run(["install-qt", "windows", "desktop", version, ARCH, "-m", "qtimageformats", "-O", folder])
    if result:
        print(f"::error title=No Qt {version}::Qt's server did not answer, or does not have this version where it is expected. The lines above say which.")
    return result


if __name__ == "__main__": # aqtinstall starts helpers that read this file again.
    sys.exit(main())
