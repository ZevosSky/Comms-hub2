#!/usr/bin/env python3
"""For the build machine only: how much memory the program needs on Windows, beside the Electron version that it replaces.

  memory.py round <number> <installer of 1.4.0> <new comms-hub.exe> <folder for the figures>
  memory.py table <folder with the figures of all rounds>

A round installs the old program into a folder of its own and runs both, one after the other, with the same ten model pages from this
computer, the same window, the same keys and the same waiting times. Every second round begins with the other program. Neither touches the
settings of a user: each run has a new folder, which is deleted afterwards. The old program has no updater that exchanges it. At its start it
asks GitHub which version is the newest, and would only offer a download. The new one looks for no updates with a folder of its own. The
old installer also makes a shortcut and an entry in the list of programs. Its uninstaller takes them away at the end.

THE STATES. "1 app": only the first page has been opened. "5 awake", "10 awake": so many have been opened, one after the other, and the first
one is shown again. "10, one awake": the others have fallen asleep by themselves, by the shortest setting of both, five minutes.

THE FIGURES are in MB (1024 x 1024 bytes). Each is the middle of 15 looks in 45 seconds, with the smallest and the largest behind it.
  private    What lies in the memory and belongs to one process alone, of all processes of the program together (private working set). The
             task manager shows this one. Windows and Edge can take pages of a process out of the memory that are not in use. They are missing
             here then, but not in the next one. The new program asks Edge to do that with pages that nobody sees.
  asked for  What all processes have asked for and Windows has to have room for, in the memory or in its page file (private bytes, commit).
  shared     Memory that several of them have together, counted once. One look, at the end. Windows counts those that have a page only up to
             seven: what more of them have comes out too large, and what another program has as well counts only in part.
  together   "private" and "shared": the closest to what the figures from Linux say.
  files      Program files and others that lie in the memory for them, counted once. One look. Many are Windows' own, which other programs
             need as well, and Windows can drop them at any time. So they are in no other figure.
  whole PC   How much more of the memory of the whole PC is in use than just before the start. Whatever else Windows does at that time is
             in it, so it is no result. But it shows whether processes were forgotten, and pages that were only taken from a process and
             not yet written away still count here.
  whole PC asked for  The same of what was asked for, with the shared memory in it. Nothing is missing here because it was moved out of the
             memory, so it says whether "private" of the one that keeps its hidden pages small is too good.
All processes count: what the program has started and what names its folder on the command line. Those of Edge are not all its children.

Lines begin with "run" for a figure, "draws" for what a program draws with, "note" for what is only told, and "WRONG". There is no figure
if a page did not come up, does not answer, is not the one that is shown, or if a process is missing, and then the exit code is not 0.
At the end of a "run", and in the table, stands each kind of process with its number and its "private/asked for".
Beside the figures lies a picture of the screen for each program, with ten pages awake, or of the moment when something was wrong.

What it cannot say: the build machine has no graphics card. With one, memory of its driver is added in both programs, and nobody has
measured here how much that is.
"""
import hashlib
import json
import os
import platform
import re
import secrets
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from memory_pages import Pages

OLD_SETUP = "99b9043d486fb34d1188b478b45b47aee181bd8e9e12989b75e66206ffe37ebd" # Comms.Hub.Setup.1.4.0.exe
ROUNDS = 3
SCREEN = (1920, 1080)
WINDOW = {"x": 60, "y": 40, "width": 1200, "height": 800}
APPS = [f"a{i}" for i in range(10)]
KINDS = ("chat", "mail", "light")                           # In turn.
STATES = ("1 app", "5 awake", "10 awake", "10, one awake")
FIGURES = ("private", "asked for", "shared", "together", "files", "whole PC", "whole PC asked for")
PROGRAMS = ("old", "new")
SLEEP_MINUTES = 5                                           # The shortest that both offer.

# Seconds, with the looks at their end. The two in the middle together, with the way between them, have to be over before the first apps sleep.
SETTLE = {"1 app": 75, "5 awake": 100, "10 awake": 100, "10, one awake": 75}
LOOKS, LOOK_EVERY = 15, 3
START_SECONDS, PAGE_SECONDS, ANSWER_SECONDS = 90, 40, 30
END_SECONDS = 40


class Wrong(Exception):
    pass


def say(kind, text):
    print(f"{kind} {text}", flush=True)


def wait_until(what, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if found := what():
            return found
        time.sleep(0.1)
    return what()


def settings(program, pages):
    """The name and the text of the settings file: the same for both, each in its own words."""
    apps = [(app, f"App {i + 1}", pages.address(app, KINDS[i % len(KINDS)])) for i, app in enumerate(APPS)]
    if program == "old":
        built_in = [{"id": name, "isEnabled": False} for name in ("gmail", "discord", "messenger", "slack", "teams")]
        return "comms-app-config.json", {
            "configVersion": 2,
            "services": built_in + [{"id": app, "name": name, "url": url, "isEnabled": True, "keepAliveInBackground": False} for app, name, url in apps],
            "ui": {"activeServiceId": APPS[0], "memorySaverEnabled": True, "memorySaverTimeoutMinutes": SLEEP_MINUTES, "sidebarCollapsed": True,
                   "windowMode": "full", "closeToTray": False, "launchAtLogin": False, "startMinimized": False},
            "mainWindowState": WINDOW | {"isMaximized": False}}
    built_in = [{"id": name, "enabled": False} for name in ("gmail", "calendar", "tasks", "discord", "messenger", "slack", "teams")]
    return "hub-config.json", {
        "version": 1,
        "services": built_in + [{"id": app, "name": name, "url": url, "icon": "builtin:globe", "enabled": True, "keepAlive": False} for app, name, url in apps],
        "settings": {"activeServiceId": APPS[0], "memorySaver": True, "sleepAfterMinutes": SLEEP_MINUTES, "sidebarCollapsed": True,
                     "windowMode": "full", "closeToTray": False, "launchAtLogin": False, "startMinimized": False, "installUpdates": False},
        "mainWindow": WINDOW | {"maximized": False}}


class Run:
    """One program, from its start to its end."""

    def __init__(self, ask, pages, program, number, file, folder, out):
        self.ask, self.pages, self.program, self.number, self.out = ask, pages, program, number, out
        name, text = settings(program, pages)
        folder.mkdir()
        (folder / name).write_text(json.dumps(text, indent=1), encoding="utf-8")
        self.before = ask.whole()
        self.figures, self.draws = {}, {}
        command = [file, f"--user-data-dir={folder}"] if program == "old" else [file, "--profile-dir", folder]
        self.process = subprocess.Popen(command, cwd=folder.parent, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.group = ask.Group(self.process.pid, folder.name) # Without the way to it, which Edge may write in another form.

    def window(self):
        if self.process.poll() is not None:
            raise Wrong(f"the program has ended by itself, with code {self.process.returncode}")
        return self.ask.main_window(self.process.pid)[0]

    def is_shown(self, app):
        said = self.pages.last(app)
        return said and said["whole"] and said["seen"]

    def open(self, index):
        """By the keys that both have: Ctrl with a digit, and for the tenth Ctrl+Tab from the ninth."""
        app = APPS[index]
        for _ in range(3):
            window = self.window()
            if not window or not self.ask.bring_to_front(window):
                time.sleep(1)
                continue
            for key in [0x31 + index] if index < 9 else [0x39, 0x09]:
                self.ask.press_control(key)
                time.sleep(0.5)
            if wait_until(lambda: self.is_shown(app), PAGE_SECONDS):
                return
            say("note", f"{self.program}: the keys for page {index + 1} once more. The page says: {self.pages.last(app)}")
        raise Wrong(f"page {index + 1} did not come up")

    def check(self, awake):
        """That these pages live and no others, and that the first one is what the user sees."""
        self.window()
        found = self.pages.awake()
        if found != set(awake):
            raise Wrong(f"awake are {sorted(found)} and not {sorted(awake)}")
        for app in awake:
            said = self.pages.last(app)
            if not said or said["age"] > ANSWER_SECONDS:
                raise Wrong(f"page {app} does not answer" + (f" since {said['age']:.0f} s" if said else ""))
            if not said["whole"]:
                raise Wrong(f"page {app} is not complete: {said}")
            if said["seen"] != (app == APPS[0]):
                raise Wrong(f"page {app} says that it is {'seen' if said['seen'] else 'hidden'}")

    def look(self):
        kinds = self.group.look()
        return {"kinds": kinds, "private": sum(one[1] for one in kinds.values()), "asked for": sum(one[2] for one in kinds.values()),
                "whole": self.ask.whole()}

    def figure(self, state, awake, since):
        """Waits until the state is old enough and takes its figures."""
        time.sleep(max(0, since + SETTLE[state] - LOOKS * LOOK_EVERY - time.monotonic()))
        self.check(awake)
        looks = []
        for _ in range(LOOKS):
            looks.append(self.look())
            time.sleep(LOOK_EVERY)
        self.check(awake)
        shared, files = self.group.shared()
        if self.process.poll() is not None:
            raise Wrong("the program has ended by itself")
        middle = {name: statistics.median(look[name] for look in looks) for name in ("private", "asked for")}
        kinds = {}
        for kind in sorted({kind for look in looks for kind in look["kinds"]}):
            ones = [look["kinds"].get(kind, [0, 0, 0]) for look in looks]
            kinds[kind] = [statistics.median(one[i] for one in ones) for i in range(3)]
        # A process that is not found makes the figure only smaller. The old program's own surface is a page as well, the new one has Edge below it.
        needed = {"program": 1, "gpu-process": 1} | ({"renderer": len(awake) + 1} if self.program == "old" else {"renderer": len(awake), "browser": 1})
        for kind, least in needed.items():
            if kinds.get(kind, [0])[0] < least:
                raise Wrong(f"of the kind {kind} there are {kinds.get(kind, [0])[0]:.0f} processes and not {least} or more")
        one = middle | {"shared": shared, "files": files, "together": middle["private"] + shared, "kinds": kinds,
                        "least": min(look["private"] for look in looks), "most": max(look["private"] for look in looks),
                        "whole PC": statistics.median(look["whole"]["used"] for look in looks) - self.before["used"],
                        "whole PC asked for": statistics.median(look["whole"]["commit"] for look in looks) - self.before["commit"],
                        "page": [self.pages.last(APPS[0])[name] for name in ("width", "height")]}
        self.figures[state] = one
        say("run", f"{self.number} {self.program}, {state:13s} private {one['private']:6.1f} ({one['least']:.1f}-{one['most']:.1f}), asked for {one['asked for']:6.1f}, "
            f"shared {shared:5.1f}, together {one['together']:6.1f}, files {files:5.1f}; whole PC {one['whole PC']:+.0f}, asked for {one['whole PC asked for']:+.0f}; "
            f"page {one['page'][0]}x{one['page'][1]}; " + ", ".join(f"{count:.0f} {kind} {private:.1f}/{asked:.1f}" for kind, (count, private, asked) in kinds.items()))

    def ladder(self):
        # In front from the beginning: a page behind another window counts as hidden.
        if not wait_until(lambda: (window := self.window()) and self.ask.bring_to_front(window) and self.is_shown(APPS[0]), START_SECONDS):
            raise Wrong(f"the first page did not come up. Window: {bool(self.window())}, the page says: {self.pages.last(APPS[0])}")
        since = time.monotonic()
        self.figure("1 app", APPS[:1], since)
        for state, first, end in ("5 awake", 1, 5), ("10 awake", 5, 10):
            for index in range(first, end):
                self.open(index)
            self.open(0)
            since = time.monotonic()
            self.figure(state, APPS[:end], since)
        self.tell_drawing()
        self.ask.picture(self.out / f"memory-{self.number}-{self.program}.png")
        if not wait_until(lambda: self.pages.awake() == {APPS[0]}, SLEEP_MINUTES * 60 + 60):
            raise Wrong(f"after more than {SLEEP_MINUTES} minutes awake are still {sorted(self.pages.awake())}")
        self.figure("10, one awake", APPS[:1], time.monotonic())

    def tell_drawing(self):
        engine = re.search(r"Chrome/(\d+)", self.pages.engine)
        self.draws = {"engine": engine[1] if engine else "?", "with": self.group.drawing(),
                      "only by command line": sum(not process.is_child for process in self.group.alive()) - 1}
        parts = [f"{kind}: {' '.join(names) or 'none of the libraries'}; {' '.join(switches) or 'no switch'}" for kind, (names, switches) in self.draws["with"].items()]
        say("draws", f"{self.number} {self.program}, engine {self.draws['engine']}, {way_of_drawing(self.draws)}: " + " | ".join(parts))
        say("note", f"{self.program}: {self.draws['only by command line']} of its processes are no children of it or of each other")

    def end(self):
        """As a user does it, by closing the window. Then nothing of it may be left, or the next one would not be alone."""
        try:
            window = self.ask.main_window(self.process.pid)[0]
            if window:
                self.ask.close_window(window)
            if not wait_until(lambda: not self.group.alive(), END_SECONDS if window else 1):
                say("note", f"{self.program}: {self.group.end()} processes had to be ended by force")
        finally:
            self.group.end()
            self.process.wait(10)
            self.group.close()


def way_of_drawing(draws):
    """Chromium tells its pages when no graphics card is used. The first one can have been started before it knew."""
    if any("--disable-gpu-compositing" in switches for _, switches in draws["with"].values()):
        return "without hardware acceleration, the processor puts the pages together"
    libraries = {name for names, _ in draws["with"].values() for name in names}
    return "with hardware acceleration" + (", or Windows' simulation of it (d3d10warp.dll is loaded)" if "d3d10warp.dll" in libraries else "")


def install(setup, folder):
    """Without a window, for this user. /D has to come last and knows no quotation marks."""
    if hashlib.sha256(setup.read_bytes()).hexdigest() != OLD_SETUP:
        raise Wrong("this is not the installer of 1.4.0 that was written down")
    subprocess.run(f'"{setup}" /S /currentuser /D={folder}', check=True, timeout=300)
    found = wait_until(lambda: list(folder.rglob("Comms Hub.exe")), 30)
    if not found:
        raise Wrong("the old program was not installed into the folder that was asked for")
    return found[0]


def remove(folder):
    for uninstall in list(folder.rglob("Uninstall Comms Hub.exe")):
        subprocess.run(f'"{uninstall}" /S /currentuser', check=False, timeout=120)
        wait_until(lambda: not list(folder.rglob("Comms Hub.exe")), 60) # It goes on from a copy of itself.


def wait_for_calm(ask):
    """Whatever Windows still has to do after its start is not to be in the figures. Nor is it to stop us."""
    end = time.monotonic() + 180
    while (busy := ask.busy(10)) > 0.08 and time.monotonic() < end:
        pass
    say("note", f"processors busy before the start: {busy * 100:.0f} %")
    return busy


def one_round(number, setup, new, out):
    import memory_processes as ask

    # Not by mkdtemp(): only administrators may look into what that makes, and the sandbox of a browser takes that from its processes.
    work = Path(tempfile.gettempdir()).resolve() / f"hub-memory-{secrets.token_hex(4)}"
    work.mkdir()
    out.mkdir(parents=True, exist_ok=True)
    result = {"round": number, "runs": {}}
    wrong = 0
    ask.may_look_everywhere()
    pages = Pages()
    old = work / "old-program"
    try:
        say("note", "64 MB private, the same asked for and 32 MB shared show up as " + ", ".join(f"{found:.1f}" for found in ask.prove()))
        screen = ask.set_screen(*SCREEN)
        if screen != SCREEN:
            raise Wrong(f"the screen has {screen} and not {SCREEN}, which the window needs")
        result["machine"] = {"system": platform.platform(), "processors": os.cpu_count(), "memory": round(ask.whole()["all"]), "screen": screen,
                             "cards": ask.cards()}
        say("note", "machine: " + json.dumps(result["machine"]))
        files = {"old": install(setup, old), "new": new}
        for program in PROGRAMS if number % 2 else PROGRAMS[::-1]:
            folder = work / f"{work.name}-{program}"
            busy = wait_for_calm(ask)
            run = None
            try:
                run = Run(ask, pages, program, number, files[program], folder, out)
                run.ladder()
                result["runs"][program] = {"states": run.figures, "draws": run.draws, "busy": busy}
                (out / f"memory-{number}.json").write_text(json.dumps(result, indent=1), encoding="utf-8")
            except (Wrong, ask.Unknown) as error:
                wrong += 1
                say("WRONG", f"{number} {program}: {error}")
                ask.picture(out / f"memory-{number}-{program}-wrong.png")
            finally:
                if run:
                    run.end()
                wait_until(lambda: not pages.awake(), 15)
                wait_until(lambda: shutil.rmtree(folder, ignore_errors=True) or not folder.exists(), 30)
    finally:
        pages.close()
        remove(old)
        shutil.rmtree(work, ignore_errors=True)
    return wrong


def spread(values, sign=""):
    between = " to " if sign else "-"
    return f"{statistics.median(values):{sign}.0f} ({min(values):{sign}.0f}{between}{max(values):{sign}.0f})"


def table(folder):
    rounds = [json.loads(file.read_text(encoding="utf-8")) for file in sorted(folder.rglob("memory-*.json"))]
    runs = {program: [one["runs"][program] for one in rounds if program in one["runs"]] for program in PROGRAMS}
    counts = {program: len(runs[program]) for program in PROGRAMS}
    if min(counts.values()) == 0:
        say("WRONG", f"there are no figures of both programs: {counts}")
        return 1
    commit = os.environ.get("GITHUB_SHA", "")[:7] or "not known"
    print(f"Comms Hub on Windows, MB: the middle of {counts['old']} runs of 1.4.0 (old) and {counts['new']} of commit {commit} (new), smallest and largest behind it.")
    for machine in {json.dumps(one["machine"], sort_keys=True) for one in rounds}:
        print(f"Machine: {machine}")
    print()
    print(f"{'':14s} {'':18s} {'old':>18s} {'new':>18s} {'new - old':>18s}")
    for state in STATES:
        for name in FIGURES:
            values = {program: [run["states"][state][name] for run in runs[program]] for program in PROGRAMS}
            # Within a round, so on the same machine.
            more = [one["runs"]["new"]["states"][state][name] - one["runs"]["old"]["states"][state][name] for one in rounds if len(one["runs"]) == 2]
            print(f"{state if name == FIGURES[0] else '':14s} {name:18s} {spread(values['old']):>18s} {spread(values['new']):>18s} {spread(more, '+') if more else '-':>18s}")
        print()
    print("By the kind of process, private/asked for, the middle of the runs. \"program\" is the one that was started, \"browser\" Edge's own.")
    for state in STATES:
        for program in PROGRAMS:
            kinds = sorted({kind for run in runs[program] for kind in run["states"][state]["kinds"]})
            parts = []
            for kind in kinds:
                ones = [run["states"][state]["kinds"].get(kind, [0, 0, 0]) for run in runs[program]]
                count, private, asked = (statistics.median(one[i] for one in ones) for i in range(3))
                parts.append(f"{count:.0f} {kind} {private:.0f}/{asked:.0f}")
            print(f"{state:14s} {program} {', '.join(parts)}")
    print()
    print("What they draw with. There is no graphics card in this machine. d3d10warp.dll is Windows' simulation of one, vk_swiftshader.dll the browser's.")
    for program in PROGRAMS:
        for told in sorted({f"engine {run['draws']['engine']}, {way_of_drawing(run['draws'])}. {json.dumps(run['draws']['with'], sort_keys=True)}" for run in runs[program]}):
            print(f"{program} {told}")
    if len({way_of_drawing(run["draws"]) for program in PROGRAMS for run in runs[program]}) > 1:
        print("They do NOT all draw the same way. A part of the difference comes from that and not from the programs.")
    print()
    print("private: in the memory, of one process alone (private working set). asked for: also what Windows has moved out of it (private bytes, commit).")
    print("shared: common to several of them, once. together: private and shared. files: program files in the memory, once, in no other figure.")
    print("whole PC: how much more is in use than before the start, with whatever else Windows did. The top of tests/windows/memory.py says more.")
    sizes = {program: sorted({tuple(state["page"]) for run in runs[program] for state in run["states"].values()}) for program in PROGRAMS}
    print("The page in view: " + ", ".join(f"{program} {' and '.join(f'{width}x{height}' for width, height in sizes[program])}" for program in PROGRAMS))
    wrong = []
    areas = [width * height for program in PROGRAMS for width, height in sizes[program]]
    if min(areas) < 0.9 * max(areas):
        wrong.append("the pages were not of the same size")
    missing = [f"{ROUNDS - counts[program]} of {program}" for program in PROGRAMS if counts[program] < ROUNDS]
    if missing:
        wrong.append(f"runs are missing: {', '.join(missing)}")
    for one in wrong:
        say("WRONG", one)
    return 1 if wrong else 0


def main():
    arguments = sys.argv[1:]
    if len(arguments) == 5 and arguments[0] == "round":
        if not os.environ.get("GITHUB_ACTIONS"):
            sys.exit("Only for the build machine: it installs the old Comms Hub over whichever is there, and removes it.")
        return one_round(int(arguments[1]), Path(arguments[2]).resolve(), Path(arguments[3]).resolve(), Path(arguments[4]).resolve())
    if len(arguments) == 2 and arguments[0] == "table":
        return table(Path(arguments[1]))
    sys.exit(__doc__)


if __name__ == "__main__":
    sys.exit(main())
