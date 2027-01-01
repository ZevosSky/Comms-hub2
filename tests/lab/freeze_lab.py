#!/usr/bin/env python3
"""Runs freeze_lab in all its ways and prints a table: how often Qt WebEngine has frozen, and where the two threads were waiting.

  freeze_lab.py <freeze_lab> [--vulkan <icd.json>] [--here] [--only <word>,...] [--runs 1] [--seconds 30] [--minutes 15] [--stacks <folder>]

What is brought about, and how, is at the top of freeze_lab.cpp. Two ways of drawing have it on a machine without a graphics card, each on an X
server of its own (Xvfb):

  opengl   Xvfb has no DRI3, so there are no native buffers, and no Vulkan is to be found. The pages stay blank, but they freeze
  vulkan   as with Nvidia's own driver: no GBM, and Chromium draws through Vulkan. --vulkan names the description of Mesa's computed card,
           lvp_icd.json of the package mesa-vulkan-drivers. Without it this way is left out

--here leaves these out and runs on the screen and the graphics card that are there, which is what counts with Nvidia's driver.

"by chance" holds nothing. In the other rows the graphics thread, and no other, waits 300 ms before it asks for the lock. Where it is about to enter
a page, that freezes Qt's own views ("bare") within a few openings. Where it is about to take one out, it does not: Chromium closes a page with a
call that the main thread waits for, so nothing is drawn meanwhile. When such a row freezes all the same, it is by chance and against the next
"bind". The program's views ("ours") must not freeze in any row: src/engine/qtwebengine/OpeningGate.h says what they do about it.

Each row is run --runs times, as long as --minutes are not over. --only takes the rows that have all of these words in their name, such as
"--only vulkan,ours,chance". A freeze counts only when gdb has seen both threads in their waits; --stacks keeps what it saw.
Needs gdb, Xvfb unless --here, and a user other than root, because the sandbox stays on. Ends with 0 when every row of "bare" has frozen that holds
the thread before it enters a page, and none of "ours", and when the watch that the program has for this freeze has noticed each of them and nothing
else. Otherwise with 1.
"""
import argparse
import collections
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

MINUTES = 15
HOLD_MS = 300
STAY = 60                           # For gdb. The program is ended as soon as the stacks are there.
START_AND_END = 60
PROVES_NOTHING = 4                  # As freeze_lab.cpp has it, and so the next one.
NOTICED = "The program's watch has noticed a freeze"
ENOUGH_CLOSINGS = 30
# Between two openings in the program's views. Entries that are held must not queue up: it waits no longer than five seconds for a first picture.
CALM_MS = 1000
# Name, event, where it is held.
EVENTS = [
    ("opens a page", "open", "bind"),
    ("another site", "site", "bind"),
    ("list of a <select>", "select", "bind"),
    ("wakes a page", "empty", "bind"),
    ("closes a page", "open", "unbind"),
    ("empties a page", "empty", "unbind"),
]
# The library in the packages has lost the names of its inner functions. Then it can only be said that the engine waits for a mutex.
MAIN = re.compile(r"QBasicMutex::lockInternal\(\).*\n.* in (?:QtWebEngineCore::NativeSkiaOutputDevice::Buffer::(endPresent|skImage)\(\)"
                  r"|\?\? \(\) from \S*libQt6WebEngineCore)")
GRAPHICS = re.compile(r"QtWebEngineCore::Compositor::(bind|unbind)\(")
Row = collections.namedtuple("Row", "name way options ours must_freeze")
Outcome = collections.namedtuple("Outcome", "words openings waits way noticed")


def rows(ways):
    for way in ways:
        for views in ([], ["--ours"]):
            name = f"{way}, {'ours' if views else 'bare'}"
            yield Row(f"{name}, by chance", way, [*views, "--event", "open"], bool(views), False)
            for words, event, place in EVENTS:
                more = ["--openings", str(ENOUGH_CLOSINGS)] if place == "unbind" else ["--every", str(CALM_MS)] if views else []
                yield Row(f"{name}, {words}", way, [*views, "--event", event, "--hold", str(HOLD_MS), "--at", place, *more], bool(views),
                          place == "bind" and not views)


def surroundings(way, vulkan):
    """The program draws without a graphics card by itself where there is none, unless one of these is set."""
    if way == "here":
        return {}
    drawing = {"QT_QPA_PLATFORM": "xcb", "QT_QUICK_BACKEND": "rhi", "QT_XCB_GL_INTEGRATION": "xcb_glx"}
    if way == "vulkan":
        return drawing | {"QTWEBENGINE_FORCE_USE_GBM": "0", "VK_DRIVER_FILES": vulkan, "VK_ICD_FILENAMES": vulkan}
    return drawing | {"VK_DRIVER_FILES": "/nonexistent.json", "VK_ICD_FILENAMES": "/nonexistent.json"}


def plain():
    """For the programs of the system: they must not get the libraries that freeze_lab may need."""
    return {key: value for key, value in os.environ.items() if key != "LD_LIBRARY_PATH"}


class Screen:
    """An X server that chooses its own number."""

    def __enter__(self):
        reading, writing = os.pipe()
        command = ["Xvfb", "-displayfd", str(writing), "-screen", "0", "1600x1000x24", "-nolisten", "tcp"]
        self.server = subprocess.Popen(command, pass_fds=[writing], env=plain(), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        os.close(writing)
        with os.fdopen(reading) as number:
            self.name = ":" + number.readline().strip()
        return self

    def __exit__(self, *_):
        self.server.terminate()
        self.server.wait()


def stacks_of(process):
    """Only the libraries whose functions are asked for: the others take gdb many seconds."""
    commands = ["set pagination off", "set auto-solib-add off", f"attach {process}", "sharedlibrary libQt6WebEngineCore", "sharedlibrary libQt6Core",
                "sharedlibrary libc", "thread apply all bt 20", "detach"]
    arguments = [part for command in commands for part in ("-ex", command)]
    try:
        return subprocess.run(["gdb", "-nx", "-batch", *arguments], env=plain(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              timeout=STAY - 5).stdout
    except (OSError, subprocess.TimeoutExpired) as problem:
        return f"No stacks: {problem}"


def waits_in(stacks):
    """Both waits by name, or nothing when it is not this freeze."""
    threads = re.split(r"\n(?=Thread \d+ )", stacks)
    main = next((MAIN.search(one) for one in threads if one.startswith("Thread 1 ")), None)
    graphics = next((GRAPHICS.search(one) for one in threads if '"Chrome_InProcGp"' in one.split("\n", 1)[0] and "lockForWrite" in one), None)
    return f"{main[1] or 'a mutex without a name'} against {graphics[1]}" if main and graphics else ""


def run(program, row, options):
    command = [program, *row.options, "--seconds", str(options.seconds), "--stay", str(STAY)]
    with tempfile.TemporaryDirectory() as home:
        environment = os.environ | surroundings(row.way, options.vulkan) | {"HOME": home}
        if row.way == "here":
            return follow(command, environment, options, row.name)
        with Screen() as screen:
            return follow([*command, "--simulated"], environment | {"DISPLAY": screen.name}, options, row.name)


def follow(command, environment, options, name):
    way, openings, said = "", 0, []

    def outcome(words, waits=""):
        return Outcome(words, openings, waits, way, NOTICED in said)

    process = subprocess.Popen(command, env=environment, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                               start_new_session=True)
    signal.alarm(options.seconds + STAY + START_AND_END)    # Whoever waits for its next line must not wait for ever.
    try:
        for line in map(str.strip, process.stdout):
            said.append(line)
            if line.startswith("The engine "):
                way = line
            if found := re.match(r"frozen after (\d+) openings|(\d+) openings, not frozen", line):
                openings = int(found[1] or found[2])
            if not line.startswith("frozen after"):
                continue
            stacks = stacks_of(process.pid)
            waits = waits_in(stacks)
            if options.stacks:
                number = len(list(options.stacks.glob("*.txt"))) + 1
                (options.stacks / f"{number:03} {re.sub('[,<>]', '', name)}.txt").write_text("\n".join([*said, stacks]))
            return outcome(line + ("" if waits else ", but gdb has not seen this freeze"), waits)
        code = process.wait()
        if code == PROVES_NOTHING:
            return outcome(f"{said[-1]}, and it could not freeze")
        return outcome(said[-1] if code == 0 else f"ended with {code}: {' | '.join(said[-3:])}")
    except TimeoutError:
        return outcome("did not end")
    finally:
        signal.alarm(0)
        try:
            os.killpg(process.pid, signal.SIGKILL)          # With the processes of its pages.
        except ProcessLookupError:
            pass
        process.wait()


def too_late(*_):
    raise TimeoutError


def main():
    parser = argparse.ArgumentParser(formatter_class=argparse.RawDescriptionHelpFormatter, description=__doc__)
    parser.add_argument("program")
    parser.add_argument("--vulkan")
    parser.add_argument("--here", action="store_true")
    parser.add_argument("--only", default="")
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--seconds", type=int, default=30)
    parser.add_argument("--minutes", type=int, default=MINUTES)
    parser.add_argument("--stacks", type=Path)
    options = parser.parse_args()
    if os.geteuid() == 0:
        sys.exit("Not as root: the browser's sandbox would have to go")
    if missing := [one for one in ("gdb", *([] if options.here else ["Xvfb"])) if not shutil.which(one)]:
        sys.exit(f"Not here: {', '.join(missing)}")
    if options.stacks:
        options.stacks.mkdir(parents=True, exist_ok=True)
    signal.signal(signal.SIGALRM, too_late)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))   # Else what has been started would go on.

    ways = ["here"] if options.here else ["opengl", *(["vulkan"] if options.vulkan else [])]
    wanted = [row for row in rows(ways) if all(word in row.name for word in options.only.split(","))]
    if not wanted:
        sys.exit("No row has all of these words in its name")
    end = time.monotonic() + options.minutes * 60
    table = []
    for row in wanted:
        outcomes = []
        # A run that freezes only at its end still has to fit.
        while len(outcomes) < options.runs and time.monotonic() + options.seconds + START_AND_END / 2 < end:
            outcomes.append(run(options.program, row, options))
            print(f"{row.name}: {outcomes[-1].words}. {outcomes[-1].way}", flush=True)
        table.append((row, outcomes))

    width = max(len(row.name) for row in wanted)
    print(f"\n{'':{width}}  frozen    in openings  where")
    for row, outcomes in table:
        frozen = collections.Counter(one.waits for one in outcomes if one.waits)
        where = ", ".join(f"{waits} ({times})" if len(frozen) > 1 else waits for waits, times in frozen.items())
        others = ", ".join(dict.fromkeys(one.words for one in outcomes if not one.waits and not one.words.endswith("openings, not frozen")))
        count = f"{frozen.total()} of {len(outcomes)}" if outcomes else "no time"
        print(f"{row.name:{width}}  {count:<8}  {sum(one.openings for one in outcomes):>11}  {'; '.join(filter(None, [where, others]))}".rstrip())
    missed = [row.name for row, outcomes in table if row.must_freeze and outcomes and not any(one.waits for one in outcomes)]
    broken = [row.name for row, outcomes in table if row.ours and any(one.words.startswith("frozen") for one in outcomes)]
    print(f"\nQt's own views, held before they entered a page and not frozen: {'; '.join(missed) or 'none'}")
    print(f"The program's views, frozen: {'; '.join(broken) or 'none'}")
    wrong = [row.name for row, outcomes in table if any(bool(one.waits) != one.noticed for one in outcomes)]
    print(f"Frozen and not noticed by the program's watch, or noticed and not frozen: {'; '.join(wrong) or 'none'}")
    sys.exit(1 if missed or broken or wrong or not all(outcomes for _, outcomes in table) else 0)


if __name__ == "__main__":
    main()
