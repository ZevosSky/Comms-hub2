#!/usr/bin/env python3
"""Looks into finished files for the protections that compiler and linker were asked for, and fails when one is missing.

  check-protections.py [--cet] <our program or library>... [--others <folder>...]

For the files of others below those folders it asks only for what every build should have. --cet asks a Windows program for
/CETCOMPAT as well. Needs readelf for Linux files, and nothing for those of Windows.
"""
import re
import struct
import subprocess
import sys
from pathlib import Path


def elf_faults(path, ours, _cet):
    def read(option):
        return subprocess.run(["readelf", "-W", option, path], capture_output=True, text=True, errors="replace", check=True).stdout
    head, parts, dynamic = read("-h"), read("-l"), read("-d")
    if not re.search(r"Type:\s+DYN", head):
        yield "always lies at the same address"
    stack = re.search(r"GNU_STACK(?:\s+0x\w+){5}\s+([RWE ]+?)\s+0x", parts)
    if not stack or "E" in stack[1]:
        yield "its stack can hold code"
    if re.search(r"LOAD(?:\s+0x\w+){5}\s+RWE", parts):
        yield "has memory that can be written and run"
    if "TEXTREL" in dynamic:
        yield "its code is changed when it is loaded"
    if "GNU_RELRO" not in parts:
        yield "its tables stay writable"
    paths = re.findall(r"\((?:RPATH|RUNPATH)\).*\[(.*)\]", dynamic)
    if any(not entry.startswith("$ORIGIN") for path in paths for entry in path.split(":")):
        yield f"looks for libraries in {paths}"
    if not ours:
        return
    if not re.search(r"BIND_NOW|FLAGS_1.*\bNOW\b", dynamic):
        yield "its table of functions stays writable"
    symbols = read("--dyn-syms")
    if "__stack_chk_fail" not in symbols:
        yield "does not guard its stack"
    if not re.search(r"\b__(?!stack_chk)\w+_chk@", symbols):
        yield "has no checked copies (_FORTIFY_SOURCE)"


def pe_faults(path, ours, cet):
    data = path.read_bytes()
    header = struct.unpack_from("<I", data, 0x3C)[0]
    sections, optional_size, flags = *struct.unpack_from("<H12xH", data, header + 6), struct.unpack_from("<H", data, header + 22)[0]
    optional = header + 24
    if struct.unpack_from("<H", data, optional)[0] != 0x20B:
        yield "is not a 64-bit program"
        return
    has = struct.unpack_from("<H", data, optional + 70)[0]
    wanted = {0x0040: "/DYNAMICBASE", 0x0020: "/HIGHENTROPYVA", 0x0100: "/NXCOMPAT"} | ({0x4000: "/guard:cf"} if ours else {})
    for bit, name in wanted.items():
        if not has & bit:
            yield f"was not linked with {name}"
    if flags & 1:
        yield "cannot be moved to another address"
    if not (cet and ours):
        return
    # The mark is one of the entries of the debug directory: type 20, and in its data bit 0.
    address, size = struct.unpack_from("<II", data, optional + 112 + 6 * 8)
    marked = False
    for number in range(sections):
        size_there, start, _, place = struct.unpack_from("<4I", data, optional + optional_size + number * 40 + 8)
        if start <= address < start + size_there:
            for entry in range(place + address - start, place + address - start + size, 28):
                if struct.unpack_from("<I", data, entry + 12)[0] == 20:
                    marked = bool(struct.unpack_from("<I", data, struct.unpack_from("<I", data, entry + 24)[0])[0] & 1)
    if not marked:
        yield "was not linked with /CETCOMPAT"


KINDS = {b"\x7fELF": elf_faults, b"MZ": pe_faults}


def look(path, ours, cet):
    """The faults of one file, or None if it is no program and no library."""
    with path.open("rb") as file:
        start = file.read(4)
    for magic, faults in KINDS.items():
        if start.startswith(magic):
            return list(faults(path, ours, cet))
    return None


def main():
    arguments = sys.argv[1:]
    cet = "--cet" in arguments
    arguments = [a for a in arguments if a != "--cet"]
    split = arguments.index("--others") if "--others" in arguments else len(arguments)
    ours = [Path(a) for a in arguments[:split]]
    if not ours:
        sys.exit(__doc__)
    same = {path.resolve() for path in ours}
    others = [p for folder in arguments[split + 1:] for p in sorted(Path(folder).rglob("*")) if p.is_file() and not p.is_symlink() and p.resolve() not in same]
    bad = looked = 0
    for path, is_ours in [(p, True) for p in ours] + [(p, False) for p in others]:
        faults = look(path, is_ours, cet)
        if faults is None and is_ours:
            faults = ["is neither a program nor a library"]
        if faults is None:
            continue
        looked += 1
        for fault in faults:
            bad += 1
            print(f"{path}: {fault}", file=sys.stderr)
    if bad:
        sys.exit(1)
    print(f"{looked} files have their protections")


if __name__ == "__main__":
    main()
