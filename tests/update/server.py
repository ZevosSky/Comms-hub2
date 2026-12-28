#!/usr/bin/env python3
"""Plays GitHub for whole updates of a test build (COMMSHUB_UPDATE_TEST, see src/update/Module.cmake). Only on 127.0.0.1.

  server.py <folder>

<folder>/source.txt names the port. <folder>/release.txt, read anew at every question, names what is out:

  90.0.2                 the version, whose files lie in <folder>/90.0.2/ with their proof.json
  hours 48               so old it is. 48 if left out. A proof is always from today, so the clock here is three days ahead
  fault cut|slow|other   the file is cut off, comes slowly, or is another one than the proof says

Without that file there is no release. /page is a page for the program to show, so that it asks nobody else. Writes a line for each
question.
"""
import datetime
import email.utils
import http.server
import json
import re
import sys
import time
from pathlib import Path



def clock():
    return datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(days=3)


class Release:
    def __init__(self, folder):
        lines = (folder / "release.txt").read_text().split("\n")
        self.version = lines[0].strip()
        words = dict(line.split(" ", 1) for line in lines[1:] if " " in line)
        self.hours, self.fault = float(words.get("hours", 48)), words.get("fault", "").strip()


class Answers(http.server.BaseHTTPRequestHandler):
    folder = Path()

    def date_time_string(self, timestamp=None): # For the header "Date".
        return email.utils.format_datetime(clock(), usegmt=True)

    def do_GET(self):
        if self.path.startswith("/page"):
            self.say(b"<!doctype html><title>Page</title>A page.")
            return
        try:
            release = Release(self.folder)
        except FileNotFoundError:
            self.send_error(404)
            return
        if self.path == "/latest":
            at = clock() - datetime.timedelta(hours=release.hours)
            page = f"https://github.com/ZevosSky/Comms-hub2/releases/tag/v{release.version}"
            self.say(json.dumps({"tag_name": f"v{release.version}", "html_url": page, "published_at": at.strftime("%Y-%m-%dT%H:%M:%SZ")}).encode())
            return
        # GitHub, too, sends whoever wants a file on to another address.
        if wanted := re.fullmatch(r"/download/v([0-9.]+)/([A-Za-z0-9._-]+)", self.path):
            self.send_response(302)
            self.send_header("Location", f"/files/{wanted[1]}/{wanted[2]}")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        wanted = re.fullmatch(r"/files/([0-9.]+)/([A-Za-z0-9._-]+)", self.path)
        file = self.folder / wanted[1] / wanted[2] if wanted and ".." not in wanted[1] + wanted[2] else None
        if not file or not file.is_file():
            self.send_error(404)
            return
        self.say(file.read_bytes(), "" if file.name == "proof.json" else release.fault)

    def say(self, data, fault=""):
        if fault == "other":
            data = data[:-1] + bytes([data[-1] ^ 1])
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if fault == "cut":
            data = data[:len(data) // 2]
        step = 1024 * 1024
        for start in range(0, len(data), step):
            self.wfile.write(data[start:start + step])
            if fault == "slow":
                time.sleep(1)

    def log_message(self, form, *values):
        print(form % values, flush=True)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    Answers.folder = Path(sys.argv[1]).resolve()
    port = int((Answers.folder / "source.txt").read_text().split()[1].rsplit(":", 1)[1])
    http.server.ThreadingHTTPServer(("127.0.0.1", port), Answers).serve_forever()


main()
