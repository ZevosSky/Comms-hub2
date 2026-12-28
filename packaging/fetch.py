#!/usr/bin/env python3
"""Downloads something that downloads.txt names and unpacks it into a new folder: fetch.py <name> <folder>

Nothing is unpacked before its SHA-256 is the one written there. Works on Linux and Windows.
"""
import hashlib
import io
import shutil
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile
from pathlib import Path

LIST = Path(__file__).resolve().with_name("downloads.txt")
FILTER = {"filter": "data"} if hasattr(tarfile, "data_filter") else {} # Python before 3.12 may not know it.


def rows(name):
    """The lines of one name, each as (version, hash, address)."""
    lines = [line.split() for line in LIST.read_text(encoding="utf-8").splitlines() if line and not line.startswith("#")]
    found = [tuple(line[1:]) for line in lines if line[0] == name]
    if not found:
        sys.exit(f"{LIST} does not name {name}")
    return found


def download(address):
    for wait in (2, 10, None):
        try:
            with urllib.request.urlopen(address, timeout=60) as answer:
                return answer.read()
        except OSError as error:
            if wait is None:
                sys.exit(f"{address}: {error}")
            time.sleep(wait)


def checked(address, sha256):
    data = download(address)
    found = hashlib.sha256(data).hexdigest()
    if found != sha256:
        sys.exit(f"{address} is not the file that was written down.\n  written down: {sha256}\n  downloaded:   {found}")
    return data


def without_zstd(data):
    """Python has this since 3.14. For an older one aqtinstall brings it along, and a Linux has the program."""
    try:
        from compression import zstd
        return zstd.decompress(data)
    except ImportError:
        pass
    try:
        from backports import zstd
        return zstd.decompress(data)
    except ImportError:
        pass
    if not shutil.which("zstd"):
        sys.exit("Python 3.14, the module backports.zstd or the program zstd is needed")
    return subprocess.run(["zstd", "-dc"], input=data, stdout=subprocess.PIPE, check=True).stdout


def unpack(data, kind, folder):
    if kind.endswith(".tar.bz2"):
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:bz2") as archive:
            archive.extractall(folder, **FILTER)
        return
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        if not kind.endswith(".conda"):
            archive.extractall(folder)
            return
        # A zip file with two archives in it: the files, and what conda wants to know about them.
        inner = next(name for name in archive.namelist() if name.startswith("pkg-") and name.endswith(".tar.zst"))
        with tarfile.open(fileobj=io.BytesIO(without_zstd(archive.read(inner)))) as files:
            files.extractall(folder, **FILTER)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    name, folder = sys.argv[1], Path(sys.argv[2])
    if folder.exists():
        sys.exit(f"{folder} already exists")
    version, sha256, address = rows(name)[0]
    data = checked(address, sha256)
    folder.mkdir(parents=True)
    unpack(data, address, folder)
    print(f"{name} {version}, as written down")


if __name__ == "__main__":
    main()
