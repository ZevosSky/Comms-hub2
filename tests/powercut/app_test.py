"""Comms Hub itself, plain beside encrypted, with a page that writes into every kind of storage (page.html) and a server on this machine.

    run.sh app_test.py record <name> <plain|vault> <image to begin with, or new> <seconds to write> [mount options]
    run.sh app_test.py cut <name> <phase> <cuts> <seed> [part/parts]

Leaves the disk as it was at the end as <name>.end.img, for the next one to begin with. Phases: starting (until the page is there: the key is
made, profiles are taken over), opening (starting and three seconds of writing), writing, ending (from the signal on). After a cut Comms Hub is
started on the copy and the page says what it finds. Then it signs in anew, in every kind of storage, Comms Hub ends, and every other time a
second start has to find that again.

LOST: what the last ordinary end had left, what a transaction or a flush has confirmed, or a cookie older than a minute is not there, a
database does not open, there is no page, or a new sign-in is not kept. The engine itself loses some of that on a plain folder, too. So
what counts is app_sum.py: whether the encrypted folder has more of any kind.
"""
import fcntl
import http.server
import json
import os
import random
import shutil
import signal
import subprocess
import sys
import threading
import time

import rig

PORT = 39811
HERE = os.path.dirname(os.path.abspath(__file__))
DATA = rig.DISK + "/data"
WAYS = os.environ.get("POWERCUT_WAYS", "none none some some torn torn late all").split()
COOKIE_SECONDS = 60                                         # The engine writes them every 30 s, ext4 its journal every 5
START_SECONDS = 60
# For the control: a folder with a damaged comms-hub-vault beside a copy of comms-hub, only for the recording.
PROGRAM = os.environ.get("POWERCUT_PROGRAM", rig.BIN + "/comms-hub") if "record" in sys.argv else rig.BIN + "/comms-hub"


class Site:
    """Serves the page, and notes what it says: into the record of the practice disk, if there is one."""

    def __init__(self, go, probe="", disk=None):
        self.go, self.probe, self.disk = go, probe, disk
        self.found = self.probed = self.failed = None
        self.count = 0
        self.news = threading.Condition()
        site = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *_):
                pass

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
                        site.mark("at sid 1")
                elif self.path == "/worker.js":
                    with open(HERE + "/worker.js", "rb") as file:
                        self.reply(file.read(), "text/javascript")
                else:
                    self.send_error(404)

            def do_POST(self):
                said = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode()
                cookies = []
                if self.path == "/at":
                    site.mark("at " + said)
                    if said.startswith("strict "):
                        cookies = ["srv=" + said.split()[1]]
                elif self.path == "/probed":
                    cookies = ["srvprobe=" + site.probe]
                self.reply(b"ok", "text/plain", cookies)
                if cookies and self.path == "/at":
                    site.mark("at cookie " + said.split()[1])
                with site.news:
                    if self.path == "/found":
                        site.found = json.loads(said)
                        site.mark("found")
                    elif self.path == "/failed":
                        site.failed = said
                        site.mark("failed " + said[:200].replace("\n", " "))
                    elif self.path == "/probed":
                        site.probed = True
                    site.count += 1
                    site.news.notify_all()

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
        self.server.daemon_threads = True
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def mark(self, text):
        if self.disk:
            self.disk.mark(text)

    def wait_for(self, what, seconds, process):
        """False: it did not come in time, or the program has gone."""
        end = time.monotonic() + seconds
        with self.news:
            while not getattr(self, what) and not self.failed:
                left = end - time.monotonic()
                if left <= 0 or process.poll() is not None:
                    return False
                self.news.wait(min(left, 0.2))
        return bool(getattr(self, what))

    def close(self):
        self.server.shutdown()
        self.server.server_close()


class Hub:
    """Comms Hub, running on the disk. What does not outlive the power is elsewhere, and new for each start."""

    last = None                                             # Whatever goes wrong here, it must not go on running.

    def __init__(self, run_folder):
        self.run = run_folder
        shutil.rmtree(self.run, ignore_errors=True)
        for folder in (self.run, self.run + "/run", self.run + "/tmp"):
            rig.run("install", "-d", "-o", rig.USER, "-g", rig.USER, "-m", "700", folder)
        env = {"HOME": rig.DISK + "/home", "XDG_RUNTIME_DIR": self.run + "/run", "TMPDIR": self.run + "/tmp", "QT_QPA_PLATFORM": "offscreen",
               "BROWSER": "/bin/true"}
        if os.environ.get("POWERCUT_QT_PLUGINS"):
            env["QT_PLUGIN_PATH"] = os.environ["POWERCUT_QT_PLUGINS"]
        Hub.last = self
        self.log = open(self.run + "/log", "wb")
        self.process = rig.as_user(PROGRAM, "--profile-dir", DATA, env=env, stdout=self.log, stderr=self.log, cwd=self.run)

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


def write_settings():
    off = [{"enabled": False, "id": one} for one in "gmail calendar tasks discord messenger slack teams".split()]
    settings = {"mainWindow": {"height": 800, "maximized": False, "width": 1200, "x": 20, "y": 20}, "permissions": {},
                "services": [{"id": "web1", "name": "Web One", "url": f"http://localhost:{PORT}/"}, *off],
                "settings": {"activeServiceId": "web1", "askWhereToSave": False, "closeToTray": False, "memorySaver": True,
                             "notificationsEnabled": True, "sidebarCollapsed": False, "sleepAfterMinutes": 10,
                             "startMinimized": False, "windowMode": "full"}, "version": 1}
    for folder in (DATA, rig.DISK + "/home"):
        rig.run("install", "-d", "-o", rig.USER, "-g", rig.USER, "-m", "700", folder)
    with open(DATA + "/hub-config.json", "w") as file:
        json.dump(settings, file)
    rig.run("chown", rig.USER, DATA + "/hub-config.json")


def turn_encryption_on():
    """As the switch in the settings: there is a vault. One that nothing can be read from, and with nothing in it, is made anew at the start."""
    folder = DATA + "/vault"
    if os.path.isdir(folder):
        return
    rig.run("install", "-d", "-o", rig.USER, "-g", rig.USER, "-m", "700", folder)
    rig.run("install", "-o", rig.USER, "-g", rig.USER, "-m", "600", "/dev/null", folder + "/vault.json")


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
    with rig.PracticeDisk(image, log, options) as disk:
        site = Site("write", disk=disk)
        disk.mark("begin")
        hub = Hub(f"{rig.HOME}/run/{name}")
        try:
            there = site.wait_for("found", START_SECONDS, hub.process)
            time.sleep(seconds if there else 0)
            disk.mark("signal")
        finally:
            ended = hub.end()
        disk.mark("gone")
        wait_for_helper()
        disk.mark("helper gone")
        time.sleep(7)                                       # Longer than ext4 keeps its journal for itself
        site.close()
        said = hub.said()
    # Or two plain ones would be compared.
    is_right = ("The profiles are encrypted." in said) == (kind == "vault")
    if not there or not ended or site.failed or not is_right:
        raise RuntimeError(f"page {there}, ended {ended}, failed {site.failed}, right kind {is_right}\n{said[-3000:]}")
    rig.finish_image(image, log, f"{rig.WORK}/{name}.end.img")
    with rig.Copy(f"{rig.WORK}/{name}.end.img"):
        folders = {one: sorted(os.listdir(DATA + one)) for one in ("/profiles", "/vault", "/vault/profiles") if os.path.isdir(DATA + one)}
    with open(f"{rig.WORK}/{name}.json", "w") as file:
        json.dump({"kind": kind, "options": options, "found": site.found, "folders": folders}, file)
    shutil.rmtree(hub.run, ignore_errors=True)
    seen = rig.Record(log)
    ats = {}
    for event, at, text in seen.marks:
        if text.startswith("at "):
            ats[text.split()[1]] = text.split()[2]
        else:
            print(f"  {event:7} {at:7.2f} s  {text}")
    print(f"{name}: {len(seen)} events, {seen.flushes} flushes, {seen.written / 1e6:.1f} MB,"
          f" {sum(1 for one in seen.open if one)} with something open, at {ats}, {folders}")


def number_in(jar, name):
    return next((int(one.split("=")[1]) for one in jar.split("; ") if one.startswith(name + "=") and one.split("=")[1].isdigit()), 0)


def numbers(found):
    """What the page has found, in one number for each kind."""
    return {"sid": int("sid=signed-in" in found["jar"]), "cookie": number_in(found["jar"], "srv"),
            **{kind: found[kind]["n"] for kind in ("strict", "relaxed", "opfs", "local", "cache")}}


def of(found, kind):
    """Of a storage. The cookies are only text."""
    return found[kind] if kind in ("strict", "relaxed", "opfs", "local", "cache") else {}


def judge(given, seen, event, found):
    """(what is lost, how many seconds of each kind are missing)"""
    lost = []
    there = numbers(found)
    before = numbers(given["found"])
    now = max((at for one, at, _ in seen.marks if one < event), default=0.0)
    told = {}
    for one, at, text in seen.marks:
        if one < event and text.startswith("at "):
            _, kind, number = text.split()
            told.setdefault(kind, []).append((at, int(number)))
    missing = {}
    for kind in there:
        if of(found, kind).get("error"):
            lost.append(f"{kind}: {found[kind]['error']}")
            continue
        if there[kind] < before[kind]:
            lost.append(f"{kind}: {before[kind]} from the last time, {there[kind]} there")
        patience = 0 if kind in ("strict", "opfs") else COOKIE_SECONDS if kind in ("sid", "cookie") else None
        promised = max((n for at, n in told.get(kind, []) if patience is not None and at < now - patience), default=0) if patience else \
            max((n for _, n in told.get(kind, [])), default=0) if patience == 0 else 0
        if there[kind] < promised:
            lost.append(f"{kind}: {promised} promised, {there[kind]} there")
        first = next((at for at, n in told.get(kind, []) if n > there[kind]), None)
        missing[kind] = round(now - first, 2) if first is not None else 0
        # Where the page began behind the last number of this storage, it has left out the ones between.
        left_out = range(before["opfs"] + 1, max(before.values()) + 1)
        holes = [one for one in of(found, kind).get("holes", []) if one not in left_out]
        if holes:
            lost.append(f"{kind}: nothing at {holes[:5]}, {len(holes)}")
        wrong = of(found, kind).get("wrong")
        if wrong:
            real = [one for one in wrong if not str(one).startswith("no ")] if kind == "relaxed" else wrong
            if real:
                lost.append(f"{kind}: wrong {wrong[:5]}, {found[kind].get('wrongs')}")
    return lost, missing


def cut(name, phase, cuts, seed, part, parts):
    with open(f"{rig.WORK}/{name}.json") as file:
        given = json.load(file)
    seen = rig.Record(f"{rig.WORK}/{name}.rec")
    at = {text: event for event, _, text in seen.marks if not text.startswith("at ")}
    when = {event: seconds for event, seconds, _ in seen.marks}
    opened = next(event for event, seconds, _ in seen.marks if seconds > when[at["found"]] + 3)
    first, end = {"starting": (at["begin"], at["found"]), "opening": (at["begin"], opened), "writing": (opened, at["signal"]),
                  "ending": (at["signal"], len(seen))}[phase]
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
                places = [e + 1 for e, _, _ in seen.marks if first <= e < end] or [first]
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
    site = Site("look", probe)
    hub = Hub(f"{rig.HOME}/run/{name}")
    begun = time.monotonic()
    lost, line = [], {}
    if not site.wait_for("found", START_SECONDS, hub.process):
        lost.append(f"no page: {site.failed}")
    else:
        line["seconds"] = round(time.monotonic() - begun, 2)
        lost, line["missing"] = judge(given, seen, event, site.found)
        line["there"] = numbers(site.found)
        if not site.wait_for("probed", 20, hub.process):
            lost.append(f"nothing new can be stored: {site.failed}")
        time.sleep(0.1)
    if not hub.end():
        lost.append("does not end")
    wait_for_helper()
    site.close()
    said = hub.said()
    line["emptied"] = said.count("lost its first block")
    if given["kind"] == "vault" and os.path.isdir(DATA + "/profiles") and any("." not in one for one in os.listdir(DATA + "/profiles")):
        line["left in the clear"] = os.listdir(DATA + "/profiles")
    if number % 2 == 0 and line.get("seconds"):
        site = Site("look", probe + "b")
        hub = Hub(f"{rig.HOME}/run/{name}")
        if not site.wait_for("found", START_SECONDS, hub.process):
            lost.append(f"no page at the second start: {site.failed}")
        else:
            found = site.found
            kept = {"cookie": f"probe={probe}" in found["cookie"], "http cookie": f"srvprobe={probe}" in found["jar"],
                    **{one: found[one].get("probe") == probe for one in ("strict", "relaxed", "local", "opfs")}}
            line["kept"] = kept
            lost += [f"new and not kept: {one}" for one, is_kept in kept.items() if not is_kept]
        site.wait_for("probed", 20, hub.process)
        if not hub.end():
            lost.append("does not end at the second start")
        wait_for_helper()
        site.close()
        said += hub.said()
    if lost:
        line["log"] = said[-2500:]
        line["found"] = site.found
    shutil.rmtree(hub.run, ignore_errors=True)
    line["lost"] = lost
    return line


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
