"""Comms Hub itself, plain beside encrypted, with two apps whose page writes into every kind of storage (page.html) and a server on this machine.

    run.sh app_test.py record <name> <kind> <image to begin with, or new> <seconds to write> [mount options]
    run.sh app_test.py cut <name> <phase> <cuts> <seed> [part/parts]

Kinds: plain and vault are to be compared. on and off begin as the image is, and after the seconds somebody presses "Encrypt sign-ins" in the
settings (press.cpp). Comms Hub starts again, takes the profiles over or brings them back, and the pages write for as long once more. restart is to
be compared with those two: in the clear, ended and started again, and nothing else. rest is for an image that `cut` has made out of one of them:
the start after a first cut, for a second one.

Leaves the disk as it was at the end as <name>.end.img, for the next one to begin with. Phases: starting (until the pages are there: the key is
made, profiles are taken over), opening (starting and three seconds of writing), writing, ending (from the signal on), and with on, off and
restart turning (from the press until a second after the pages are there again) and after (until the signal). After a cut Comms Hub is started on
the copy and the pages say what they find. Then they sign in anew, in every kind of storage, Comms Hub ends, and every other time a second start
has to find that again. In the end the profiles have to be encrypted, all of them and with nothing in the clear beside them, or in the clear, all
of them and with no vault. After every fifth cut that has left them encrypted, the switch is turned off once more, and that has to work.

LOST: what the last ordinary end had left, what a transaction or a flush has confirmed, or a cookie older than a minute is not there, a
database does not open, there is no page, or a new sign-in is not kept. The engine itself loses some of that on a plain folder, too. So
what counts is app_sum.py: whether the encrypted folder has more of any kind. But once the profiles have moved, and the ones from before are not
to be used any more, everything has to be there that Comms Hub had when it ended for that.
"""
import fcntl
import http.server
import json
import os
import random
import re
import shutil
import signal
import subprocess
import sys
import threading
import time

import rig

PORT = 39811
APPS = {"localhost": "web1", "127.0.0.1": "web2"}           # By the host in the address. Each has a profile of its own.
HERE = os.path.dirname(os.path.abspath(__file__))
DATA = rig.DISK + "/data"
KEYS = rig.DISK + "/home/.local/state/comms-hub-native"
REMOVED = "removed"                                         # A profile that no app has any more: 300 small files and a large one
WAYS = os.environ.get("POWERCUT_WAYS", "none none some some torn torn late all").split()
COOKIE_SECONDS = 60                                         # The engine writes them every 30 s, ext4 its journal every 5
START_SECONDS = 60
# For the control: a folder with a damaged comms-hub-vault beside a copy of comms-hub, only for the recording.
PROGRAM = os.environ.get("POWERCUT_PROGRAM", rig.BIN + "/comms-hub") if "record" in sys.argv else rig.BIN + "/comms-hub"


class Site:
    """Serves the page, and notes what it says: into the record of the practice disk, if there is one."""

    def __init__(self, go, probe="", disk=None):
        self.go, self.probe, self.disk = go, probe, disk
        self.failed = None
        self.found, self.probed = {}, {}                    # By app
        self.news = threading.Condition()
        site = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *_):
                pass

            def app(self):
                return APPS[self.headers["Host"].split(":")[0]]

            def reply(self, body, kind="text/html", cookies=()):
                self.send_response(200)
                self.send_header("Content-Type", kind)
                self.send_header("Cache-Control", "no-store")
                for cookie in cookies:
                    self.send_header("Set-Cookie", cookie + "; Max-Age=864000; HttpOnly; Path=/")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self):
                if self.path == "/":
                    jar = self.headers.get("Cookie", "")
                    with open(HERE + "/page.html", encoding="utf-8") as file:
                        body = file.read().replace("{jar}", jar).replace("{go}", site.go).replace("{probe}", site.probe)
                    cookies = [] if "sid=" in jar or site.go == "look" else ["sid=signed-in"]
                    self.reply(body.encode(), cookies=cookies)
                    if cookies:
                        site.mark(f"at {self.app()} sid 1")
                elif self.path == "/worker.js":
                    with open(HERE + "/worker.js", "rb") as file:
                        self.reply(file.read(), "text/javascript")
                else:
                    self.send_error(404)

            def do_POST(self):
                said = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode()
                app = self.app()
                cookies = []
                if self.path == "/at":
                    site.mark(f"at {app} {said}")
                    if said.startswith("strict "):
                        cookies = ["srv=" + said.split()[1]]
                elif self.path == "/probed":
                    cookies = ["srvprobe=" + site.probe]
                self.reply(b"ok", "text/plain", cookies)
                if cookies and self.path == "/at":
                    site.mark(f"at {app} cookie {said.split()[1]}")
                with site.news:
                    if self.path == "/found":
                        site.found[app] = json.loads(said)
                    elif self.path == "/failed":
                        site.failed = said
                        site.mark("failed " + said[:200].replace("\n", " "))
                    elif self.path == "/probed":
                        site.probed[app] = True
                    site.news.notify_all()

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
        self.server.daemon_threads = True
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def mark(self, text):
        if self.disk:
            self.disk.mark(text)

    def wait_for(self, what, seconds, process):
        """`what`: found or probed, by every app. False: it did not come in time, or the program has gone."""
        end = time.monotonic() + seconds
        with self.news:
            while len(getattr(self, what)) < len(APPS) and not self.failed:
                left = end - time.monotonic()
                if left <= 0 or process.poll() is not None:
                    return False
                self.news.wait(min(left, 0.2))
        return len(getattr(self, what)) == len(APPS)

    def close(self):
        self.server.shutdown()
        self.server.server_close()


class Hub:
    """Comms Hub, running on the disk. What does not outlive the power is elsewhere, and new for each start."""

    last = None                                             # Whatever goes wrong here, it must not go on running.

    def __init__(self, run_folder, can_press=False):
        self.run = run_folder
        shutil.rmtree(self.run, ignore_errors=True)
        for folder in (self.run, self.run + "/run", self.run + "/tmp"):
            rig.run("install", "-d", "-o", rig.USER, "-g", rig.USER, "-m", "700", folder)
        plugins = [rig.BIN + "/plugins", os.environ.get("POWERCUT_QT_PLUGINS")]
        env = {"HOME": rig.DISK + "/home", "XDG_RUNTIME_DIR": self.run + "/run", "TMPDIR": self.run + "/tmp", "QT_QPA_PLATFORM": "offscreen",
               "BROWSER": "/bin/true", "QT_PLUGIN_PATH": ":".join(one for one in plugins if one)}
        if can_press:
            env.update({"QT_QPA_GENERIC_PLUGINS": "powercutpress", "POWERCUT_PRESS": self.run + "/run/press"})
        Hub.last = self
        self.log = open(self.run + "/log", "wb")
        self.process = rig.as_user(PROGRAM, "--profile-dir", DATA, env=env, stdout=self.log, stderr=self.log, cwd=self.run)

    def turn(self, to):
        """"on" or "off": what somebody does in the settings. True: Comms Hub has been told so, and starts again."""
        path = self.run + "/run/press"
        with open(path + ".new", "w") as file:
            file.write(to)
        rig.run("chown", rig.USER, path + ".new")
        os.rename(path + ".new", path)
        for _ in range(600):
            if not os.path.exists(path):
                return True
            time.sleep(0.05)
        return False

    def end(self):
        """The signal at the end of a session. False: it had to be killed."""
        if self.process.poll() is None:
            self.process.send_signal(signal.SIGTERM)
        try:
            self.process.wait(30)
            return True
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
            return False
        finally:
            self.log.close()

    def said(self):
        with open(self.run + "/log", errors="replace") as file:
            return file.read()


def wait_for_helper():
    """It goes after Comms Hub, and holds a lock as long as it is there."""
    path = DATA + "/vault/lock"
    if os.path.exists(path):
        with open(path, "rb") as file:
            for _ in range(200):
                try:
                    fcntl.flock(file, fcntl.LOCK_SH | fcntl.LOCK_NB)
                    return
                except BlockingIOError:
                    time.sleep(0.05)
        raise RuntimeError("the helper does not end")


def files_of_removed():
    draw = random.Random(1)
    return {f"data/{number:03}": draw.randbytes(3_000_000 if number == 0 else 2000 + number) for number in range(301)}


def write_settings():
    off = [{"enabled": False, "id": one} for one in "gmail calendar tasks discord messenger slack teams".split()]
    ours = [{"id": app, "name": app, "url": f"http://{host}:{PORT}/", "keepAlive": True} for host, app in APPS.items()]
    settings = {"mainWindow": {"height": 800, "maximized": False, "width": 1200, "x": 20, "y": 20}, "permissions": {}, "services": [*ours, *off],
                "settings": {"activeServiceId": "web1", "askWhereToSave": False, "closeToTray": False, "memorySaver": True,
                             "notificationsEnabled": True, "sidebarCollapsed": False, "sleepAfterMinutes": 10,
                             "startMinimized": False, "windowMode": "full"}, "version": 1}
    removed = f"{DATA}/profiles/{REMOVED}"
    for folder in (DATA, rig.DISK + "/home", DATA + "/profiles", removed, removed + "/data"):
        rig.run("install", "-d", "-o", rig.USER, "-g", rig.USER, "-m", "700", folder)
    with open(DATA + "/hub-config.json", "w") as file:
        json.dump(settings, file)
    for name, contents in files_of_removed().items():
        with open(f"{removed}/{name}", "wb") as file:
            file.write(contents)
    rig.run("chown", "-R", rig.USER + ":" + rig.USER, DATA)


def turn_encryption_on():
    """As the switch in the settings: there is a vault. One that nothing can be read from, and with nothing in it, is made anew at the start."""
    folder = DATA + "/vault"
    if os.path.isdir(folder):
        return
    rig.run("install", "-d", "-o", rig.USER, "-g", rig.USER, "-m", "700", folder)
    rig.run("install", "-o", rig.USER, "-g", rig.USER, "-m", "600", "/dev/null", folder + "/vault.json")


def sizes_in(folder):
    """{name: bytes} of all files below it."""
    found = {}
    for path, _, names in os.walk(folder):
        for name in names:
            try:
                found[os.path.relpath(f"{path}/{name}", folder)] = os.lstat(f"{path}/{name}").st_size
            except FileNotFoundError:                       # Comms Hub is still at it.
                pass
    return found


def state():
    """Where the profiles are, by what lies on the disk. A folder without files is none."""
    def holding(folder):
        return sorted(one for one in (os.listdir(folder) if os.path.isdir(folder) else []) if sizes_in(f"{folder}/{one}"))
    vault = sorted(os.listdir(DATA + "/vault")) if os.path.isdir(DATA + "/vault") else None
    keys = sorted(os.listdir(KEYS)) if os.path.isdir(KEYS) else []
    return {"vault": vault, "clear": holding(DATA + "/profiles"), "sealed": holding(DATA + "/vault/profiles"), "keys": len(keys)}


def name_of(now):
    """encrypted, clear, or None: neither, or not yet."""
    all_of_them = sorted([*APPS.values(), REMOVED])
    vault = now["vault"]
    if vault is None:
        return "clear" if now["clear"] == all_of_them else None
    is_whole = "vault.json" in vault and "turn-off" not in vault and "turned-off" not in vault and now["keys"] > 0
    sealed = [one for one in now["sealed"] if ".aside-" not in one]  # A second one of the same name, see TakeOver.h
    return "encrypted" if is_whole and sealed == all_of_them and not now["clear"] else None


def wait_until_settled(seconds=15):
    """While Comms Hub runs: what nobody has to wait for is still to be done, and deleted."""
    end = time.monotonic() + seconds
    while not name_of(now := state()) and time.monotonic() < end:
        time.sleep(0.05)
    return now


CLEAR = re.compile(rb"signed-in|(\d+\|)\1{20}")


def faults_of(now):
    """What is wrong with that state of the disk."""
    kind = name_of(now)
    if not kind:
        return [f"neither encrypted nor in the clear: {now}"]
    wanted = files_of_removed()
    if kind == "clear":
        for name, contents in wanted.items():
            path = f"{DATA}/profiles/{REMOVED}/{name}"
            if not os.path.exists(path) or open(path, "rb").read() != contents:
                return [f"the removed app: {name} is not what it was"]
        return []
    there = sizes_in(f"{DATA}/vault/profiles/{REMOVED}")
    faults = [f"the removed app: {name} is too short" for name, contents in wanted.items() if there.get(name, 0) < len(contents)][:1]
    marks = [next(iter(wanted.values()))[:32], wanted["data/001"][:32]]
    for path, _, names in os.walk(rig.DISK):
        for name in names:
            try:
                with open(f"{path}/{name}", "rb") as file:
                    contents = file.read()
            except FileNotFoundError:
                continue
            if CLEAR.search(contents) or any(mark in contents for mark in marks):
                faults.append(f"can be read beside the vault: {os.path.relpath(path, rig.DISK)}/{name}")
    return faults


class Watch:
    """Marks in the record what comes and goes while the profiles move: there it hurts."""

    def __init__(self, disk):
        self.disk, self.is_over = disk, False
        places = [DATA + "/vault/" + one for one in ("vault.good.json", "vault.json", "turn-off", "turned-off", "profiles")]
        for app in (*APPS.values(), REMOVED):
            places += [f"{DATA}/profiles/{app}", f"{DATA}/profiles/.back/{app}"]
            places += [f"{DATA}/vault/profiles/{app}", f"{DATA}/vault/profiles/{app}.coming"]
        self.places = [*places, DATA + "/profiles/.back", DATA + "/profiles/.trash", DATA + "/vault"]
        self.there = {place: os.path.lexists(place) for place in self.places}
        self.keys = self.key_files()
        self.thread = threading.Thread(target=self.look)
        self.thread.start()

    def key_files(self):
        return set(os.listdir(KEYS)) if os.path.isdir(KEYS) else set()

    def look(self):
        while not self.is_over:
            for place in self.places:
                is_there = os.path.lexists(place)
                if is_there != self.there[place]:
                    self.there[place] = is_there
                    self.disk.mark(f"{'here' if is_there else 'gone'}: {os.path.relpath(place, DATA)}")
            if (keys := self.key_files()) != self.keys:
                self.disk.mark(f"keys: {len(self.keys)} to {len(keys)}, {len(keys - self.keys)} new")
                self.keys = keys
            time.sleep(0.0005)

    def end(self):
        self.is_over = True
        self.thread.join()


def record(name, kind, begin, seconds, options):
    image, log = f"{rig.WORK}/{name}.img", f"{rig.WORK}/{name}.rec"
    if begin == "new":
        rig.new_image(image)
        with rig.Copy(image):
            write_settings()
    else:
        rig.run("cp", "--sparse=always", begin, image)
    if kind == "vault":
        with rig.Copy(image):
            turn_encryption_on()
    is_turned = kind in ("on", "off", "restart")
    found = again = None
    with rig.PracticeDisk(image, log, options) as disk:
        site = Site("write", disk=disk)
        watch = Watch(disk)
        disk.mark("begin")
        hub = Hub(f"{rig.HOME}/run/{name}", kind in ("on", "off"))
        try:
            there = site.wait_for("found", START_SECONDS, hub.process)
            if there:
                disk.mark("found")
                time.sleep(seconds)
            found = site.found
            if there and is_turned:
                site.found = {}
                disk.mark("press")
                if kind == "restart":
                    there = hub.end()
                    hub = Hub(hub.run)
                else:
                    there = hub.turn(kind)
                disk.mark("pressed")
                there = there and site.wait_for("found", START_SECONDS, hub.process)
                if there:
                    disk.mark("again")
                    time.sleep(seconds)
                again = site.found
            disk.mark("signal")
        finally:
            ended = hub.end()
            watch.end()
        disk.mark("gone")
        wait_for_helper()
        disk.mark("helper gone")
        time.sleep(7)                                       # Longer than ext4 keeps its journal for itself
        site.close()
        said = hub.said()
    # Or two plain ones would be compared.
    is_right = {"plain": "encrypted" not in said, "restart": "encrypted" not in said, "rest": True,
                "vault": "The profiles are encrypted." in said, "on": "From now on the profiles are encrypted." in said,
                "off": "The profiles are not encrypted any more." in said}[kind]
    if not there or not ended or site.failed or not is_right:
        raise RuntimeError(f"page {there}, ended {ended}, failed {site.failed}, right kind {is_right}\n{said[-3000:]}")
    rig.finish_image(image, log, f"{rig.WORK}/{name}.end.img")
    with rig.Copy(f"{rig.WORK}/{name}.end.img"):
        now = state()
    with open(f"{rig.WORK}/{name}.json", "w") as file:
        json.dump({"kind": kind, "options": options, "found": found, "again": again, "end": now}, file)
    shutil.rmtree(hub.run, ignore_errors=True)
    seen = rig.Record(log)
    ats = {}
    for event, at, text in seen.marks:
        if text.startswith("at "):
            _, app, what, number = text.split()
            ats[f"{app} {what}"] = number
        else:
            print(f"  {event:7} {at:7.2f} s  {text}")
    print(f"{name}: {len(seen)} events, {seen.flushes} flushes, {seen.written / 1e6:.1f} MB,"
          f" {sum(1 for one in seen.open if one)} with something open, at {ats}, {now}")


def number_in(jar, name):
    return next((int(one.split("=")[1]) for one in jar.split("; ") if one.startswith(name + "=") and one.split("=")[1].isdigit()), 0)


def numbers(found):
    """What the page has found, in one number for each kind."""
    return {"sid": int("sid=signed-in" in found["jar"]), "cookie": number_in(found["jar"], "srv"),
            **{kind: found[kind]["n"] for kind in ("strict", "relaxed", "opfs", "local", "cache")}}


def of(found, kind):
    """Of a storage. The cookies are only text."""
    return found[kind] if kind in ("strict", "relaxed", "opfs", "local", "cache") else {}


def has_moved(given, app, was):
    """The profile from before is not to be used any more, so the other one has to be whole. `was`: the state that the cut has left."""
    if given["kind"] == "off":
        return was["vault"] is None or "turned-off" in was["vault"]
    return given["kind"] == "on" and app in was["sealed"]


def judge(given, seen, event, app, found, was):
    """(what is lost, how many seconds of each kind are missing)"""
    lost = []
    there = numbers(found)
    before = numbers(given["found"][app])
    sure = before
    left_out = [before]
    if given.get("again"):
        left_out.append(numbers(given["again"][app]))
        if has_moved(given, app, was):
            sure = left_out[-1]
    now = max((at for one, at, _ in seen.marks if one < event), default=0.0)
    told = {}
    for one, at, text in seen.marks:
        if one < event and text.startswith(f"at {app} "):
            _, _, kind, number = text.split()
            told.setdefault(kind, []).append((at, int(number)))
    missing = {}
    for kind in there:
        if of(found, kind).get("error"):
            lost.append(f"{kind}: {found[kind]['error']}")
            continue
        if there[kind] < sure[kind]:
            lost.append(f"{kind}: {sure[kind]} from {'the last time' if sure is before else 'before the move'}, {there[kind]} there")
        patience = 0 if kind in ("strict", "opfs") else COOKIE_SECONDS if kind in ("sid", "cookie") else None
        promised = max((n for at, n in told.get(kind, []) if patience is not None and at < now - patience), default=0) if patience else \
            max((n for _, n in told.get(kind, [])), default=0) if patience == 0 else 0
        if there[kind] < promised:
            lost.append(f"{kind}: {promised} promised, {there[kind]} there")
        first = next((at for at, n in told.get(kind, []) if n > there[kind]), None)
        missing[kind] = round(now - first, 2) if first is not None else 0
        # Where the page began behind the last number of this storage, it has left out the ones between.
        holes = [one for one in of(found, kind).get("holes", []) if one not in of(given["found"][app], kind).get("holes", [])
                 and not any(start["opfs"] < one <= max(start.values()) for start in left_out)]
        if holes:
            lost.append(f"{kind}: nothing at {holes[:5]}, {len(holes)}")
        wrong = of(found, kind).get("wrong")
        if wrong:
            real = [one for one in wrong if not str(one).startswith("no ")] if kind == "relaxed" else wrong
            if real:
                # Its number is the last thing in each.
                is_old = sure is not before and any(int(re.sub(r".*\D", "", "0 " + str(one)) or 0) <= sure[kind] for one in real)
                lost.append(f"{kind}: {'from before the move, ' if is_old else ''}wrong {wrong[:5]}, {found[kind].get('wrongs')}")
    return [f"{app} {one}" for one in lost], missing


def cut(name, phase, cuts, seed, part, parts):
    with open(f"{rig.WORK}/{name}.json") as file:
        given = json.load(file)
    seen = rig.Record(f"{rig.WORK}/{name}.rec")
    at = {text: event for event, _, text in seen.marks if not text.startswith("at ")}
    when = {event: seconds for event, seconds, _ in seen.marks}
    opened = next(event for event, seconds, _ in seen.marks if seconds > when[at["found"]] + 3)
    # The last profile moves only when there is a page.
    turned = next(event for event, seconds, _ in seen.marks if seconds > when[at["again"]] + 1) if "again" in at else None
    first, end = {"starting": (at["begin"], at["found"]), "opening": (at["begin"], opened), "writing": (opened, at.get("press", at["signal"])),
                  "turning": (at.get("press"), turned), "after": (turned, at["signal"]), "ending": (at["signal"], len(seen))}[phase]
    if os.environ.get("POWERCUT_EVENTS"):                   # Only there: "from-to", numbers as `record` prints them
        first, end = (int(one) for one in os.environ["POWERCUT_EVENTS"].split("-"))
    draw = random.Random(seed)
    copy = f"{rig.WORK}/{name}.{phase}.{part}.copy"
    with open(f"{rig.WORK}/{name}.{phase}.{part}.jsonl", "a") as out:
        for number in range(cuts):
            share, in_a_gap, way = draw.random(), draw.random() < 2 / 3, draw.choice(WAYS)
            if number % parts != part:
                continue
            if in_a_gap:
                event = seen.between(first, end, share, True)
                event = first if event is None else event
            else:                                           # Right after something was promised
                places = [e + 1 for e, _, text in seen.marks if first <= e < end] or [first]
                event = places[int(share * len(places))]
            line = {"cut": number, "phase": phase, "event": event, "way": way, "gap": in_a_gap, "open": seen.open[event]}
            line["made"] = rig.run(rig.BIN + "/cut", "make", f"{rig.WORK}/{name}.img", f"{rig.WORK}/{name}.rec", copy, event, way,
                                   seed * 1000 + number).strip()
            try:
                with rig.Copy(copy):
                    try:
                        line.update(start_after(f"{name}.{phase}.{part}", given, seen, event, number))
                    finally:
                        Hub.last.end()
                        wait_for_helper()
            finally:
                os.unlink(copy)
            print(json.dumps(line), file=out, flush=True)


def start_after(name, given, seen, event, number):
    probe = f"new{number}x{event}"
    was = state()
    lost, line = [], {"was": was}
    site = Site("look", probe)
    hub = Hub(f"{rig.HOME}/run/{name}")
    begun = time.monotonic()
    if not site.wait_for("found", START_SECONDS, hub.process):
        lost.append(f"no page: {site.failed}, {sorted(site.found)}")
    else:
        line["seconds"] = round(time.monotonic() - begun, 2)
        line["missing"], line["there"] = {}, {}
        for app, found in site.found.items():
            less, line["missing"][app] = judge(given, seen, event, app, found, was)
            lost += less
            line["there"][app] = numbers(found)
        if not site.wait_for("probed", 20, hub.process):
            lost.append(f"nothing new can be stored: {site.failed}")
        time.sleep(0.1)
    is_even = number % 2 == 0
    now = state() if is_even else wait_until_settled()      # Every other time it ends in the middle of what is left to do.
    if not hub.end():
        lost.append("does not end")
    wait_for_helper()
    site.close()
    said = hub.said()
    line["emptied"] = said.count("lost its first block")
    line["thrown away"] = said.count("Corruption")          # A database, by the engine
    if is_even and line.get("seconds"):
        site = Site("look", probe + "b")
        hub = Hub(f"{rig.HOME}/run/{name}")
        if not site.wait_for("found", START_SECONDS, hub.process):
            lost.append(f"no page at the second start: {site.failed}, {sorted(site.found)}")
        else:
            line["kept"] = {app: kept_in(found, probe) for app, found in site.found.items()}
            lost += [f"{app} new and not kept: {one}" for app, kept in line["kept"].items() for one, is_kept in kept.items() if not is_kept]
        site.wait_for("probed", 20, hub.process)
        now = wait_until_settled()
        if not hub.end():
            lost.append("does not end at the second start")
        wait_for_helper()
        site.close()
        said += hub.said()
    line["now"], line["is"] = now, name_of(now)
    if given["kind"] in ("on", "off", "rest", "vault"):
        lost += faults_of(state())
    if number % 5 == 0 and line["is"] == "encrypted" and not lost:
        line["turned off"], less, more = turn_off_after(name, line["there"], probe)
        lost += less
        said += more
    if lost:
        line["log"] = said[-2500:]
        line["found"] = site.found
    shutil.rmtree(hub.run, ignore_errors=True)
    line["lost"] = lost
    return line


def kept_in(found, probe):
    return {"cookie": f"probe={probe}" in found["cookie"], "http cookie": f"srvprobe={probe}" in found["jar"],
            **{one: (found[one].get("probe") or "").startswith(probe) for one in ("strict", "relaxed", "local", "opfs")}}


def turn_off_after(name, there, probe):
    """Whether what a cut has left encrypted still gets out again. (state, what is lost, what Comms Hub has said)"""
    lost = []
    site = Site("look", probe + "c")
    hub = Hub(f"{rig.HOME}/run/{name}", True)
    if not site.wait_for("found", START_SECONDS, hub.process) or not site.wait_for("probed", 20, hub.process):
        lost.append(f"turning off: no page before it, {site.failed}")
    else:
        site.found = {}
        if not hub.turn("off"):
            lost.append("turning off: nobody answers the switch")
        elif not site.wait_for("found", START_SECONDS, hub.process):
            lost.append(f"turning off: no page after it, {site.failed}")
        else:
            for app, found in site.found.items():
                now = numbers(found)
                lost += [f"{app} turning off: {kind} {there[app][kind]} before, {now[kind]} now" for kind in now if now[kind] < there[app][kind]]
                lost += [f"{app} turning off: not kept: {kind}" for kind, is_kept in kept_in(found, probe + "c").items() if not is_kept]
    now = wait_until_settled()
    if not hub.end():
        lost.append("turning off: does not end")
    wait_for_helper()
    site.close()
    if name_of(now) != "clear":
        lost.append(f"turning off: still {now}")
    return name_of(now), lost + [f"turning off: {one}" for one in faults_of(state())], hub.said()


def main():
    what, name = sys.argv[1:3]
    if what == "record":
        kind, begin, seconds = sys.argv[3:6]
        rig.prepare_system(kind)
        record(name, kind, begin, float(seconds), sys.argv[6] if len(sys.argv) > 6 else "")
    else:
        with open(f"{rig.WORK}/{name}.json") as file:
            rig.prepare_system(json.load(file)["kind"])
        part, parts = (int(one) for one in (sys.argv[6] if len(sys.argv) > 6 else "0/1").split("/"))
        cut(name, sys.argv[3], int(sys.argv[4]), int(sys.argv[5]), part, parts)


if __name__ == "__main__":
    main()
