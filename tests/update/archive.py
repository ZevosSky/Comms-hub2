#!/usr/bin/env python3
"""Whole updates of the .tar.xz: a program that updates itself again and again, and what goes wrong in between.

  archive.py <comms-hub> <folder> [ends]

<comms-hub> is a test build that says it is 90.0.1, and <folder> the one that it was built with (COMMSHUB_UPDATE_TEST, see
src/update/Module.cmake). Needs a display or QT_QPA_PLATFORM=offscreen, tar, xz and openssl, and as a user other than root what the
program itself needs. Everything happens in a new folder below TMPDIR, also the program's settings. [ends]: how often the program
is killed on its way, 10 if left out. Then it takes about ten minutes.
"""
import hashlib
import json
import os
import random
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRST = "90.0.1"
TRIAL = 30 # Seconds until a new version counts as one that works, and more until the first look for an update: see main.cpp, HubApp.h.
LOOK = 15


class Trial:
    def __init__(self, program, source, work):
        self.program, self.work, self.wrong = program.read_bytes(), work, 0
        self.releases = work / "releases"
        shutil.copytree(source, self.releases)
        self.port = int((self.releases / "source.txt").read_text().split()[1].rsplit(":", 1)[1])
        self.root = work / "programs" / "comms-hub-native"
        self.hidden = self.root.with_name(".comms-hub-native.update")
        self.make(FIRST, self.root)
        self.home = work / "home"
        settings = self.home / ".config" / "Comms Hub Native"
        settings.mkdir(parents=True, mode=0o700)
        known = [{"id": one, "enabled": False} for one in ("gmail", "calendar", "tasks", "discord", "messenger", "slack", "teams")]
        page = {"id": "main", "name": "Page", "url": f"http://127.0.0.1:{self.port}/page", "icon": "builtin:globe", "enabled": True}
        (settings / "hub-config.json").write_text(json.dumps({"version": 1, "services": [*known, page], "settings": {"activeServiceId": "main"}}))
        self.log = work / "server.txt"
        self.server = subprocess.Popen([sys.executable, HERE / "server.py", self.releases], stdout=self.log.open("w"), stderr=subprocess.STDOUT)
        self.running = None

    def make(self, version, folder, change=None):
        """The program under another number: that is one text in the file."""
        old, new = FIRST.encode() + b"\0", version.encode() + b"\0"
        assert len(old) == len(new) and old in self.program
        (folder / "bin").mkdir(parents=True)
        (folder / "bin/comms-hub").write_bytes(self.program.replace(old, new))
        (folder / "bin/comms-hub").chmod(0o755)
        (folder / "bin/package.txt").write_text("archive\n")
        if change:
            change(folder)
        lines = [f"{hashlib.sha256(p.read_bytes()).hexdigest()} {p.relative_to(folder).as_posix()}\n" for p in sorted(folder.rglob("*")) if p.is_file()]
        (folder / "files.txt").write_text("".join(lines))

    def publish(self, version, change=None, fault="", proof_of=None):
        out = self.releases / version
        out.mkdir()
        made = self.work / f"made-{version}" / "comms-hub-native"
        self.make(version, made, change)
        archive = out / f"comms-hub-native-{version}-linux-x86_64.tar.xz"
        subprocess.run(["tar", "-C", made.parent, "-I", "xz -0", "-cf", archive, "comms-hub-native"], check=True)
        prove = [sys.executable, HERE / "make_proof.py", "prove", self.releases, proof_of or version, archive]
        proof = subprocess.run(prove, capture_output=True, check=True).stdout
        (out / "proof.json").write_bytes(proof)
        self.release(version, fault)

    def release(self, version, fault=""):
        """In one step: the server may read it at any moment."""
        fresh = self.releases / "release.new"
        fresh.write_text(f"{version}\n" + (f"fault {fault}\n" if fault else ""))
        fresh.replace(self.releases / "release.txt")

    def start(self, **changed):
        # Without the last one a program that lacks its plugins could still find some.
        left_out = lambda name: name.startswith("XDG_") and name != "XDG_RUNTIME_DIR" or name == "QT_PLUGIN_PATH"
        environment = {name: value for name, value in os.environ.items() if not left_out(name)} | {"HOME": str(self.home)} | changed
        out = (self.work / "program.txt").open("a")
        self.running = subprocess.Popen([self.root / "bin/comms-hub"], env=environment, stdout=out, stderr=out, cwd=self.work)

    def end(self, how=signal.SIGTERM):
        self.running.send_signal(how)
        try:
            self.running.wait(30)
        except subprocess.TimeoutExpired:
            self.say(False, "the program ends when it is asked to")
            self.running.kill()
            self.running.wait()

    def runs(self):
        """The version that is running. A start exchanges the folders first, and nobody can ask the process itself: it is closed."""
        return self.version_in(self.root / "bin/comms-hub") if self.running.poll() is None else ""

    def version_in(self, program):
        found = re.search(rb"\x00(90\.0\.\d)\x00", program.read_bytes())
        return found[1].decode() if found else ""

    def state(self, folder=None):
        try:
            return dict(line.split(" ", 1) for line in ((folder or self.root) / "state.txt").read_text().splitlines())
        except FileNotFoundError:
            return {}

    def is_whole(self):
        for line in (self.root / "files.txt").read_text().splitlines():
            digest, name = line.split(" ", 1)
            if hashlib.sha256((self.root / name).read_bytes()).hexdigest() != digest:
                return False
        return True

    def until(self, what, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if what():
                return True
            time.sleep(0.1)
        return False

    def say(self, good, what):
        print(("right " if good else "WRONG ") + what, flush=True)
        if not good:
            self.wrong += 1
            print(f"      state: {self.state()}, beside it: {self.state(self.hidden)}")
        return good

    def is_prepared(self, version):
        return self.state(self.hidden).get("current") == version

    def asked(self):
        return len(re.findall("GET /download/", self.log.read_text()))


def try_all(t, ends):
    print("---- by itself, while it runs")
    t.publish("90.0.2")
    t.start()
    t.say(t.until(lambda: t.is_prepared("90.0.2"), LOOK + 90), "the new version is fetched, checked and laid beside the old one")
    t.say(t.runs() == FIRST and t.is_whole(), "the old one runs on, untouched")
    t.end()
    t.start()
    t.say(t.until(lambda: t.runs() == "90.0.2", 20), "the next start is the new version")
    counts = t.until(lambda: t.state().get("tries") == "1", 20) # It is there for a moment before it can count.
    t.say(counts and t.is_whole() and t.state().get("before") == FIRST, "that is counted, and the old one stays beside it")
    t.say(t.until(lambda: "tries" not in t.state(), TRIAL + 30), "after half a minute it counts as one that works")
    t.end()
    asked = t.asked()

    print("---- one that ends at every start")
    # Qt finds no part for the screen there and gives up, long after the start of main().
    t.publish("90.0.3", lambda folder: (folder / "bin/qt.conf").write_text("[Paths]\nPlugins = /nowhere\n"))
    t.start()
    t.say(t.until(lambda: t.is_prepared("90.0.3"), LOOK + 90), "it is prepared: it does answer")
    t.end()
    for attempt in (1, 2):
        t.start()
        has_ended = t.until(lambda: t.running.poll() is not None, 30)
        t.say(has_ended and t.state().get("tries") == str(attempt), f"start {attempt}: it ends by itself, and that is counted")
    t.start()
    t.say(t.until(lambda: t.runs() == "90.0.2", 20), "the third start is the old version")
    t.say(t.state().get("current") == "90.0.2" and t.state().get("failed") == "90.0.3", "and the new one is marked")
    asked = t.asked()
    time.sleep(LOOK + 10)
    t.say(t.asked() == asked and t.runs() == "90.0.2", "it is not fetched again")
    t.end()

    print("---- on a PC without xz")
    t.publish("90.0.4")
    t.start(PATH="/nowhere")
    t.say(t.until(lambda: t.asked() == asked + 1, LOOK + 30), "only the proof is fetched")
    time.sleep(5)
    t.say(t.asked() == asked + 1 and not t.is_prepared("90.0.4") and t.runs() == "90.0.2" and t.is_whole(), "and the old version goes on")
    t.end()

    print("---- one that no longer starts when its turn has come")
    t.publish("90.0.5")
    t.start()
    t.say(t.until(lambda: t.is_prepared("90.0.5"), LOOK + 90), "it is prepared")
    t.end()
    (t.hidden / "bin/comms-hub").write_text("#!/bin/sh\nexit 127\n") # As when the system has lost a library since then.
    t.start()
    t.say(t.until(lambda: t.state().get("failed") == "90.0.5", 20) and t.runs() == "90.0.2" and t.is_whole(), "the old version goes on")
    asked = t.asked()
    time.sleep(LOOK + 10)
    t.say(t.asked() == asked and t.runs() == "90.0.2", "and it is not fetched again")
    t.end()

    print("---- what is not genuine")
    t.publish("90.0.6", proof_of="90.0.7") # A real proof, but for another version.
    t.start()
    t.say(t.until(lambda: t.asked() == asked + 1, LOOK + 30), "only the proof is fetched")
    time.sleep(5)
    t.say(t.asked() == asked + 1 and not t.is_prepared("90.0.6"), "and the file is not")
    t.end()
    t.publish("90.0.8", fault="other")
    t.start()
    t.say(t.until(lambda: t.asked() == asked + 3, LOOK + 60), "the file is fetched")
    time.sleep(10)
    left = [p.name for p in t.hidden.iterdir()] if t.hidden.exists() else []
    t.say(not t.is_prepared("90.0.8") and "bin" not in left, "but not one byte of it is unpacked, because it is another file")
    t.end()
    t.release("90.0.1")
    t.start()
    time.sleep(LOOK + 5)
    t.say(t.runs() == "90.0.2" and t.asked() == asked + 3, "nothing older is fetched")
    t.end()

    print(f"---- killed {ends} times while the update comes")
    t.publish("90.0.9")
    whole = arrived = 0
    for _ in range(ends):
        t.start()
        time.sleep(LOOK + random.uniform(-0.5, 4))
        t.end(signal.SIGKILL)
        whole += t.is_whole() and t.version_in(t.root / "bin/comms-hub") == "90.0.2"
        arrived += t.is_prepared("90.0.9")
        (t.hidden / "state.txt").unlink(missing_ok=True) # So that the next start begins anew.
    t.say(whole == ends, f"the old version was whole after {whole} of {ends}. The new one had arrived in {arrived}")
    t.start()
    t.say(t.until(lambda: t.is_prepared("90.0.9"), LOOK + 90), "left alone, it arrives in spite of what was left there")
    t.end()

    print(f"---- killed {4 * ends} times in the first moments of the start that takes it")
    mark, before = (t.hidden / "state.txt").read_text(), (t.root / "state.txt").read_text()
    whole = taken = 0
    for _ in range(4 * ends):
        shutil.rmtree(t.root)
        shutil.rmtree(t.hidden)
        t.make("90.0.2", t.root)
        t.make("90.0.9", t.hidden)
        t.hidden.chmod(0o755)
        (t.root / "state.txt").write_text(before)
        (t.hidden / "state.txt").write_text(mark)
        t.start()
        time.sleep(random.uniform(0, 0.6))
        t.end(signal.SIGKILL)
        whole += t.is_whole()
        taken += t.version_in(t.root / "bin/comms-hub") == "90.0.9"
    t.say(whole == 4 * ends, f"a whole version lay there after {whole} of {4 * ends}, the new one after {taken}")
    t.start()
    t.say(t.until(lambda: t.runs() == "90.0.9" and "tries" not in t.state(), TRIAL + 30), "and the new version runs in the end")
    t.end()


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    work = Path(tempfile.mkdtemp(prefix="comms-hub-update-"))
    trial = Trial(Path(sys.argv[1]), Path(sys.argv[2]), work)
    try:
        try_all(trial, int(sys.argv[3]) if len(sys.argv) == 4 else 10)
    finally:
        if trial.running and trial.running.poll() is None:
            trial.running.kill()
        trial.server.terminate()
    if trial.wrong:
        print(f"{trial.wrong} wrong. What is left lies in {work}. The program has said:")
        print("\n".join((work / "program.txt").read_text(errors="replace").splitlines()[-40:]))
        sys.exit(1)
    shutil.rmtree(work)
    print("Everything is right.")


main()
