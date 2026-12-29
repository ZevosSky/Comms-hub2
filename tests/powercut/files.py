#!/usr/bin/env python3
"""Writes files as browsers do, by a plan that a number decides, and says after a power cut whether what was synced is there.

    files.py write <plain|vault> <folder> <file for marks> <seed> <steps> [helper, place]
    files.py check <plain|vault> <folder> <seed> <steps that were done> [helper, place]

Both follow the same plan, so check knows what write has done up to any step. It prints one line of JSON.

LOST is what must never happen: something that a sync had promised is not there, or a database does not open. The rest is counted and only
compared between the two kinds of folder, because without a sync a plain disk promises nothing either.
"""
import json
import os
import random
import sqlite3
import sys
import time
import zlib

from vault_folder import VaultFolder


def content(number, length):
    """Tells which write it was, at every place."""
    return random.Random(number).randbytes(length)


def fsync_folder(path):
    folder = os.open(path, os.O_RDONLY | os.O_DIRECTORY)
    os.fsync(folder)
    os.close(folder)


class Doer:
    """One kind of program. do() is one step of it, with all that it needs from `draw`. With `real` False only what we know changes."""

    def __init__(self, folder, real):
        self.folder = folder
        self.real = real
        if real:
            os.makedirs(folder, exist_ok=True)
            fsync_folder(folder)
            fsync_folder(os.path.dirname(folder))

    def path(self, name):
        return os.path.join(self.folder, name)

    def do(self, number, draw):
        raise NotImplementedError

    def begin(self, number, draw):
        """This step was under way when the power went. Whoever compares every byte has to know what it may have done."""

    def check(self, said):
        raise NotImplementedError

    def close(self):
        pass


class Sqlite(Doer):
    """As the engine keeps its cookies. Every commit is a promise."""

    def __init__(self, folder, real, journal):
        super().__init__(folder, real)
        self.journal = journal
        self.done = 0
        self.at_least = 0
        self.base = None

    def open(self):
        base = sqlite3.connect(self.path("Cookies"), isolation_level=None)
        base.execute("PRAGMA locking_mode=EXCLUSIVE")
        base.execute(f"PRAGMA journal_mode={self.journal}")
        base.execute("PRAGMA synchronous=FULL")
        return base

    def do(self, number, draw):
        rows = draw.randrange(1, 12)
        size = draw.choice((50, 300, 3000))
        if self.real:
            if self.base is None:
                self.base = self.open()
                self.base.execute("CREATE TABLE IF NOT EXISTS c(k INTEGER PRIMARY KEY, n INTEGER, v BLOB)")
            self.base.execute("BEGIN IMMEDIATE")
            for i in range(rows):
                self.base.execute("REPLACE INTO c VALUES(?,?,?)", ((number * 7 + i) % 300 + 1, number, content(number * 100 + i, size)))
            self.base.execute("REPLACE INTO c VALUES(0,?,?)", (number, b""))
            self.base.execute("COMMIT")
        self.at_least = number

    def check(self, said):
        if not self.at_least and not os.path.exists(self.path("Cookies")):
            return
        try:
            base = self.open()
            good = base.execute("PRAGMA integrity_check").fetchone()[0]
            if good != "ok":
                said.lost(f"{self.journal}: {good[:80]}")
            row = base.execute("SELECT n FROM c WHERE k=0").fetchone() if base.execute("SELECT 1 FROM sqlite_master").fetchone() else None
            there = row[0] if row else 0
            if there < self.at_least:
                said.lost(f"{self.journal}: commit {self.at_least} promised, {there} there")
            for key, n, v in base.execute("SELECT k,n,v FROM c WHERE k>0") if there else ():
                i = next((i for i in range(12) if (n * 7 + i) % 300 + 1 == key), None)
                if i is None or v != content(n * 100 + i, len(v)):
                    said.lost(f"{self.journal}: row {key} is not what was written")
            base.close()
        except (sqlite3.Error, OSError) as error:
            said.lost(f"{self.journal}: {error}")

    def close(self):
        if self.base:
            self.base.close()


class Log(Doer):
    """As LevelDB keeps IndexedDB and localStorage: a log that grows, some records with a sync, and now and then a new one that a small file
    names. That file is replaced by renaming."""

    def __init__(self, folder, real):
        super().__init__(folder, real)
        self.records = []                                   # Since the last new log: number, length
        self.sure = 0                                       # How many of them were synced
        self.name = 0
        self.file = None

    def do(self, number, draw):
        fresh = self.name == 0 or (len(self.records) > 25 and draw.random() < 0.2)
        length = draw.choice((5, 40, 700, 5000, 70000))
        sync = draw.random() < 0.6
        if fresh:
            if self.real:
                if self.file is not None:
                    os.close(self.file)
                self.file = os.open(self.path(f"{number}.log"), os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_APPEND, 0o600)
                beside = os.open(self.path(f"{number}.tmp"), os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
                os.write(beside, b"%d\n" % number)
                os.fsync(beside)
                os.close(beside)
                os.rename(self.path(f"{number}.tmp"), self.path("CURRENT"))
                fsync_folder(self.folder)
                if self.name:
                    os.unlink(self.path(f"{self.name}.log"))
            self.name = number
            self.records = []
            self.sure = 0
        if self.real:
            body = content(number, length)
            os.write(self.file, b"%08x%08x" % (length, zlib.crc32(body)) + body)
            if sync:
                os.fdatasync(self.file)
        self.records.append((number, length))
        if sync:
            self.sure = len(self.records)

    def check(self, said):
        if not self.name:
            return
        try:
            with open(self.path("CURRENT"), "rb") as file:
                current = int(file.read())
        except (OSError, ValueError) as error:
            said.lost(f"log: CURRENT: {error}")
            return
        if current < self.name:
            said.lost(f"log: {self.name} was current, {current} is")
            return
        if current > self.name:                             # The step after the last mark had come so far.
            return
        try:
            with open(self.path(f"{current}.log"), "rb") as file:
                data = file.read()
        except OSError as error:
            if self.sure:
                said.lost(f"log: {error}")
            else:
                said.count("log: not there, nothing promised")
            return
        whole = b"".join(b"%08x%08x" % (n, zlib.crc32(content(k, n))) + content(k, n) for k, n in self.records)
        promised = sum(16 + n for _, n in self.records[:self.sure])
        if data[:promised] != whole[:promised]:
            said.lost(f"log: {promised} bytes promised, {len(data)} there, the same up to {len(os.path.commonprefix([data, whole]))}")
        elif data[:len(whole)] != whole[:len(data)]:
            said.count("log: garbage behind what was promised")
        elif len(data) < len(whole):
            said.count("log: the end is missing, nothing promised")

    def close(self):
        if self.file is not None:
            os.close(self.file)


class Replace(Doer):
    """A small file that is written anew beside itself and renamed over the old one. `careful`: with a sync before that."""

    LENGTHS = (3, 100, 4096, 9001)

    def __init__(self, folder, real, careful):
        super().__init__(folder, real)
        self.careful = careful
        self.versions = [None]                              # Those that may be there: from the last that was promised
        self.lengths = {}

    def do(self, number, draw):
        length = draw.choice(self.LENGTHS)
        whole = self.careful and draw.random() < 0.3
        self.lengths[number] = length
        if self.real:
            with open(self.path("Preferences.new"), "wb", buffering=0) as file:
                file.write(content(number, length))
                if self.careful:
                    os.fsync(file.fileno())
            os.rename(self.path("Preferences.new"), self.path("Preferences"))
            if whole:
                fsync_folder(self.folder)
        self.versions = [number] if whole else self.versions + [number]

    def check(self, said):
        name = "replaced" if self.careful else "replaced without a sync"
        try:
            with open(self.path("Preferences"), "rb") as file:
                data = file.read()
        except FileNotFoundError:
            data = None
        except OSError as error:
            said.lost(f"{name}: {error}")
            return
        if data is None:
            if self.careful and None not in self.versions:
                said.lost(f"{name}: not there")
            elif None not in self.versions:
                said.count(f"{name}: not there")
            return
        known = [v for v in self.versions if v is not None]
        if any(data == content(v, self.lengths[v]) for v in known):
            return
        # The step that was under way may have done its part.
        last = max(known or [0])
        later = len(data) in self.LENGTHS and any(data == content(v, len(data)) for v in range(last + 1, last + 400))
        if later:
            return
        what = "empty" if not data else "neither an old nor a new one"
        if self.careful:
            said.lost(f"{name}: {what}, {len(data)} bytes")
        else:
            said.count(f"{name}: {what}")


class Overwrite(Doer):
    """Some files that are written anywhere, cut and made longer, as a page does it with its own ones (OPFS). A sync now and then."""

    FILES = 4

    def __init__(self, folder, real):
        super().__init__(folder, real)
        self.states = {}                                    # name: the states that each byte may have, the one that was promised first

    def begin(self, number, draw):
        self.do(number, draw, False)

    def do(self, number, draw, is_done=True):
        name = f"f{draw.randrange(self.FILES)}"
        states = self.states.setdefault(name, [None])
        now = bytearray(states[-1] or b"")
        handle = os.open(self.path(name), os.O_RDWR | os.O_CREAT, 0o600) if self.real else None
        for i in range(draw.randrange(1, 4)):
            what = draw.random()
            if what < 0.15 and now:
                length = draw.randrange(len(now) + 1)
                del now[length:]
                if self.real:
                    os.ftruncate(handle, length)
            elif what < 0.2:
                length = min(len(now) + draw.randrange(1, 9000), 300000)
                now.extend(bytes(max(0, length - len(now))))
                if self.real:
                    os.ftruncate(handle, len(now))
            else:
                at = draw.randrange(len(now) + 1) if draw.random() < 0.7 else len(now)
                body = content(number * 10 + i, draw.choice((1, 15, 16, 17, 500, 4096, 12345)))
                if at + len(body) > 300000:
                    continue
                now[at:at + len(body)] = body
                if self.real:
                    os.pwrite(handle, body, at)
            states.append(bytes(now))
        if draw.random() < 0.5 and is_done:
            if self.real:
                os.fsync(handle)
            self.states[name] = [bytes(now)]
        if self.real:
            os.close(handle)

    def check(self, said):
        for name, states in self.states.items():
            try:
                with open(self.path(name), "rb") as file:
                    data = file.read()
            except FileNotFoundError:
                if states[0] is not None:
                    said.lost(f"overwritten: {name} is not there")
                continue
            except OSError as error:
                said.lost(f"overwritten: {name}: {error}")
                continue
            if data in [s if s is not None else b"" for s in states]:
                continue
            promised = states[0] or b""
            shortest = min(len(s or b"") for s in states)
            if len(data) < shortest:
                said.lost(f"overwritten: {name}: {len(data)} bytes, at least {shortest} promised")
                continue
            wrong = [i for i in range(min(len(data), shortest)) if not any(i < len(s or b"") and data[i] == s[i] for s in states)]
            if wrong:
                said.lost(f"overwritten: {name}: {len(wrong)} bytes are neither old nor new, from {wrong[0]}, of {len(data)}")
            elif len(states) == 1:
                said.lost(f"overwritten: {name}: {len(data)} bytes, {len(promised)} promised")
            else:
                behind = [i for i in range(shortest, len(data)) if not any(i < len(s or b"") and data[i] == s[i] for s in states)]
                said.count("overwritten: zeros or garbage at the end" if behind else "overwritten: a mixture of old and new")


class Many(Doer):
    """New files, each written once. With a sync they are a promise, also without one for the folder: that is how ext4 does it."""

    def __init__(self, folder, real, sync):
        super().__init__(folder, real)
        self.sync = sync
        self.files = []

    def do(self, number, draw):
        length = draw.choice((0, 1, 17, 900, 4096, 50000))
        if self.real:
            with open(self.path(str(number)), "xb", buffering=0) as file:
                file.write(content(number, length))
                if self.sync:
                    os.fsync(file.fileno())
        self.files.append((number, length))

    def check(self, said):
        for number, length in self.files:
            try:
                with open(self.path(str(number)), "rb") as file:
                    data = file.read()
            except FileNotFoundError:
                data = None
            except OSError as error:
                said.lost(f"new file {number}: {error}")
                continue
            if data == content(number, length):
                if not self.sync:
                    said.count("new without a sync: whole")
            elif self.sync:
                said.lost(f"new file {number}: {'not there' if data is None else len(data)} of {length} bytes")
            else:
                said.count("new without a sync: " + ("not there" if data is None else "empty" if not data
                                                     else "the beginning" if content(number, length).startswith(data) else "garbage"))


class Said:
    def __init__(self):
        self.losses = []
        self.counts = {}

    def lost(self, text):
        self.losses.append(text)

    def count(self, text):
        self.counts[text] = self.counts.get(text, 0) + 1


def doers(folder, real):
    return [Sqlite(folder + "/delete", real, "DELETE"), Sqlite(folder + "/wal", real, "WAL"), Log(folder + "/log", real),
            Log(folder + "/log2", real), Replace(folder + "/careful", real, True), Replace(folder + "/lazy", real, False),
            Overwrite(folder + "/random", real),
            Many(folder + "/new", real, True), Many(folder + "/never", real, False)]


def main():
    what, kind, folder = sys.argv[1:4]
    rest = sys.argv[4:]
    marks = rest.pop(0) if what == "write" else None
    seed, steps = int(rest[0]), int(rest[1])
    vault = VaultFolder(rest[2], folder + "/profiles", folder + "/lock", rest[3]) if kind == "vault" else None
    root = (vault.path if vault else folder) + "/files"
    said = Said()
    if what == "write":
        os.makedirs(root, exist_ok=True)
        fsync_folder(os.path.dirname(root))
    all_of_them = doers(root, what == "write") if what == "write" or os.path.isdir(root) else []
    if what == "write":
        note = os.open(marks, os.O_WRONLY)
        os.write(note, b"step 0\n")
    pause = random.Random(time.time())
    for number in range(1, steps + 1):
        draw = random.Random(seed * 1000003 + number)
        one = draw.choice(all_of_them) if all_of_them else None
        if one:
            one.do(number, draw)
        if what == "write":
            os.write(note, b"step %d\n" % number)
            time.sleep(pause.random() * 0.03)
    if what == "check":
        draw = random.Random(seed * 1000003 + steps + 1)
        if all_of_them:
            draw.choice(all_of_them).begin(steps + 1, draw)
        if steps and not all_of_them:
            said.lost("the folder is not there")
        for one in all_of_them:
            one.check(said)
        print(json.dumps({"lost": said.losses, "counts": said.counts}))
    for one in all_of_them:
        one.close()
    if vault:
        vault.close()
    if what == "write":
        os.write(note, b"closed\n")


if __name__ == "__main__":
    main()
