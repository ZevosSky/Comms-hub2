#!/usr/bin/env python3
"""Runs the unit tests with ctest, and those that fail a second time.

    python tests/run.py [--ctest <program>] <build folder> [arguments for ctest]

GitHub's machines are sometimes so slow that a test runs out of time. So what fails gets a second chance, alone. If it passes
then, the run counts as passed, with a warning that names the test: it may also be a fault that comes and goes. A crash and a
memory error get no second chance, for no machine is slow enough to cause one.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

NOT_FOR_WANT_OF_TIME = re.compile(r"\*\*\*Exception|ERROR: (?:Address|Leak|Undefined\w*)Sanitizer|: runtime error: ")

TELLS = re.compile("FAIL!|QFATAL|QWARN")


def run(command):
    """Shows what the command prints while it runs. Returns its code and the text."""
    lines = []
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace") as process:
        for line in process.stdout:
            print(line, end="", flush=True)
            lines.append(line)
    return process.returncode, "".join(lines)


def show(folder, names):
    """What the tests have written into files, where they can't print."""
    for name in names:
        file = Path(folder, f"{name}.txt")
        lines = file.read_text(encoding="utf-8", errors="replace").splitlines() if file.exists() else []
        shown = {n for n, line in enumerate(lines) if n >= len(lines) - 3 or any(TELLS.match(one) for one in lines[max(n - 4, 0):n + 1])}
        print("\n".join([f"== {name}", *(lines[n] for n in sorted(shown))]) if lines else "", flush=True)


def main():
    arguments = sys.argv[1:]
    ctest = "ctest"
    if arguments[:1] == ["--ctest"]:
        ctest, arguments = arguments[1], arguments[2:]
    if not arguments:
        sys.exit(__doc__)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="replace")
    command = [ctest, "--test-dir", arguments[0], "--output-on-failure", "--no-tests=error", *arguments[1:]]
    failures = Path(arguments[0], "Testing", "Temporary", "LastTestsFailed.log")
    failures.unlink(missing_ok=True)

    def read_failed():
        return [line.split(":", 1)[1] for line in failures.read_text().splitlines() if ":" in line] if failures.exists() else []

    code, text = run(command)
    failed = read_failed()
    show(arguments[0], failed)
    if code == 0 or not failed or NOT_FOR_WANT_OF_TIME.search(text):
        return code
    print(f"\nOnce more: {', '.join(failed)}\n", flush=True)
    code, _ = run([*command, "--rerun-failed"])
    if code == 0:
        text = f"Failed at first and passed the second time: {', '.join(failed)}. A slow machine, or a fault that comes and goes."
        print(f"::warning title=Unit tests::{text}" if os.environ.get("GITHUB_ACTIONS") else text)
    else:
        show(arguments[0], read_failed())
    return code


if __name__ == "__main__":
    sys.exit(main())
