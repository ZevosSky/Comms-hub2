#!/usr/bin/env python3
"""Asks the finished Linux program what it calls itself and what it can play, and looks at the sign-in pages of some services.

  linux_lab.py <comms-hub> [<pages_lab> <page>...]

For .github/workflows/linux-lab.yml. The program opens a page of this script, which asks the browser and sends the answers back here: nobody can
look into the program's pages from outside. It does so twice, in an app that was added by hand and in its own Slack, which is told another
version of the browser. Then pages_lab, see there, opens the same page in both ways, and after it the sign-in pages.
The log is the result. It fails when a page of ours does not come, or when the two do not say the same of themselves: then the sign-in
pages would not have seen what they see of the program. Needs an X server and a user other than root.
"""
import difflib
import http.server
import json
import os
import subprocess
import sys
import tempfile
import threading
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

SECONDS = 60
APPS = {"lab": "an app that was added by hand", "slack": "its own Slack"}
PAGE = r"""<!doctype html>
<meta charset="utf-8">
<title>What are you?</title>
<pre id="text"></pre>
<script>
"use strict";
const types = {
    "H.264 with AAC": 'video/mp4; codecs="avc1.42E01E, mp4a.40.2"',
    "H.264": 'video/mp4; codecs="avc1.42E01E"',
    "AAC": 'audio/mp4; codecs="mp4a.40.2"',
    "VP9": 'video/webm; codecs="vp9"',
    "AV1": 'video/mp4; codecs="av01.0.05M.08"',
    "Opus": 'audio/webm; codecs="opus"',
    "nothing that there is": 'video/mp4; codecs="none.1"',
};
const video = document.createElement("video");
const inCalls = (all) => (all?.codecs ?? []).map((one) => `  ${one.mimeType} ${one.sdpFmtpLine ?? ""}`);
(async () => {
    const lines = ["The request says:", ...SENT.map((line) => "  " + line), "Scripts see:", "  " + navigator.userAgent];
    try {
        const more = ["architecture", "bitness", "formFactors", "fullVersionList", "model", "platformVersion", "wow64"];
        const hints = await navigator.userAgentData.getHighEntropyValues(more);
        lines.push(...Object.entries(hints).map(([key, value]) => `  ${key}: ${JSON.stringify(value)}`));
        lines.push("canPlayType, and in brackets whether as a stream in pieces:");
        for (const [name, type] of Object.entries(types)) {
            lines.push(`  ${name}: ${video.canPlayType(type) || "no"} (${MediaSource.isTypeSupported(type) ? "yes" : "no"})`);
        }
        lines.push("Can send in a call:", ...inCalls(RTCRtpSender.getCapabilities("video")), ...inCalls(RTCRtpSender.getCapabilities("audio")));
    } catch (error) { lines.push("It went no further: " + error); }
    document.getElementById("text").textContent = lines.join("\n");
    await fetch("/said" + location.search, { method: "POST", body: lines.join("\n") });
})();
</script>
"""
said = {}
news = threading.Condition()


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def reply(self, body, kind):
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if urlsplit(self.path).path != "/":
            self.send_error(404)
            return
        sent = [f"{name}: {value}" for name, value in self.headers.items() if name != "Host"]
        self.reply(PAGE.replace("SENT", json.dumps(sent).replace("<", "\\u003c"), 1).encode(), "text/html")

    def do_POST(self):
        text = self.rfile.read(int(self.headers["Content-Length"])).decode()
        self.reply(b"", "text/plain")
        with news:
            said[parse_qs(urlsplit(self.path).query)["who"][0]] = text
            news.notify_all()


def ask_program(program, app, address, home):
    """Starts it with that page as the address of its only app, until the page has answered."""
    data = home / app
    data.mkdir(mode=0o700)
    others = [{"id": one, "enabled": False} for one in "gmail calendar tasks discord messenger slack teams".split() if one != app]
    page = {"id": app, "name": app, "url": f"{address}program-{app}", "enabled": True}
    (data / "hub-config.json").write_text(json.dumps({"version": 1, "services": [*others, page], "settings": {"activeServiceId": app}}))
    running = subprocess.Popen([program, "--profile-dir", data])
    with news:
        news.wait_for(lambda: f"program-{app}" in said, SECONDS)
    running.terminate()
    try:
        running.wait(30)
    except subprocess.TimeoutExpired:
        running.kill()
        running.wait()
    if f"program-{app}" not in said:
        sys.exit("The program has not opened our page as " + APPS[app])


def difference(one, other):
    return "\n".join(difflib.unified_diff(said.get(one, "").splitlines(), said.get(other, "").splitlines(), one, other, lineterm="", n=0))


def main():
    program, *lab = sys.argv[1:]
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    address = f"http://127.0.0.1:{server.server_port}/?who="
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as home:
        os.environ["HOME"] = home
        for app in APPS:
            ask_program(program, app, address, Path(home))
        print("What the finished program says of itself:", said["program-lab"], sep="\n")
        print("What it says otherwise in its own Slack:", difference("program-lab", "program-slack") or "nothing", sep="\n", flush=True)
        if not lab:
            return
        code = subprocess.run([lab[0], address + "pages-", *lab[1:]]).returncode
    if code:
        sys.exit(f"pages_lab has ended with {code}")
    for app in APPS:
        if wrong := difference(f"program-{app}", f"pages-{app}"):
            print(wrong)
            sys.exit(f"pages_lab does not say the same of itself as the program as {APPS[app]}, so the pages above have not seen the program's name")
    print("\npages_lab has said the same of itself, word for word")


main()
