#!/usr/bin/env python3
"""The model pages for tests/windows/memory.py. Only on 127.0.0.1.

They stand for a chat, a mailbox and something light: pictures, a long list, objects of a script, a worker, a database. Each keeps one
connection open, as a messenger does, and gets a message every three seconds. It answers with what can be seen of it, so the server
knows which pages live, which one is on the screen and whether everything in them has come.
"""
import http.server
import json
import queue
import struct
import threading
import time
import zlib

GAP = 3 # Seconds between two messages.

PAGE = """<!doctype html><meta charset="utf-8"><title>Page</title>
<style>body{font:14px sans-serif;margin:0;background:#fff;color:#222}.row{padding:8px;border-bottom:1px solid #ddd;display:flex;gap:8px}
i{width:32px;height:32px;border-radius:50%;flex:none}p{margin:2px 0}img{width:230px;height:150px;margin:3px}img.small{width:64px;height:64px}
textarea{width:90%}iframe{width:300px;height:120px}</style>
<textarea></textarea><div id="pictures"></div><div id="list"></div>
<script>
"use strict";
const wants = new URLSearchParams(location.search), app = wants.get("app"), inner = wants.has("inner");
const kinds = {
    chat: { objects: 126000, rows: 400, pictures: 14, moving: 6, worker: 16800, stored: 12 },
    mail: { objects: 84000, rows: 300, pictures: 2, frame: true },
    light: { objects: 16800, rows: 60 },
    inner: { objects: 21000, rows: 20 } };
const has = kinds[inner ? "inner" : wants.get("kind")], list = document.getElementById("list"), pictures = document.getElementById("pictures");
const store = [], kept = [];
let unread = 0, problem = "";
addEventListener("error", event => { problem = String(event.message || "a picture did not come"); }, true);
function row(number, text) {
    const one = document.createElement("div");
    one.className = "row";
    one.innerHTML = `<i style="background:hsl(${number * 37 % 360},60%,50%)"></i><div><b>User ${number % 97}</b><p>${text}</p></div>`;
    list.append(one);
}
function picture(address, name) {
    const one = new Image();
    one.className = name;
    one.src = address;
    pictures.append(one);
}
for (let i = 0; i < has.objects; i++) {
    store.push({ id: i, text: "message body number " + i + " of the model page, long enough to matter", user: { id: i % 97, name: "u" + i % 97 }, at: i * 1.5, seen: [i, i + 1] });
}
for (let i = 0; i < has.rows; i++) { row(i, "Message number " + i + " lorem ipsum dolor sit amet consectetur"); }
for (let i = 0; i < (has.pictures || 0); i++) { picture("/picture?" + i, ""); }
for (let i = 0; i < (has.moving || 0); i++) { picture("/moving?" + i, "small"); }
if (has.worker) {
    const work = "onmessage = event => { self.all = []; for (let i = 0; i < event.data; i++) { self.all.push({ i, text: 'worker ' + i, user: { i } }); } };";
    const worker = new Worker(URL.createObjectURL(new Blob([work])));
    worker.postMessage(has.worker);
    kept.push(worker);
}
if (has.stored) {
    const ask = indexedDB.open("pages", 1);
    ask.onupgradeneeded = () => ask.result.createObjectStore("all");
    ask.onsuccess = () => {
        const all = ask.result.transaction("all", "readwrite").objectStore("all");
        for (let i = 0; i < has.stored; i++) { all.put("x".repeat(250000) + i, i); }
    };
}
if (has.frame) {
    const frame = document.createElement("iframe");
    frame.src = "/page?inner&app=" + app;
    document.body.prepend(frame);
}
function garbage() {
    const all = [];
    for (let i = 0; i < 4200; i++) { all.push({ i, text: "garbage " + i, user: { i } }); }
    return JSON.stringify(all).length;
}
function say(number) {
    const images = [...document.images], come = images.filter(one => one.complete && one.naturalWidth > 0).length;
    const isWhole = document.readyState === "complete" && come === images.length && store.length === has.objects && !problem;
    fetch("/say", { method: "POST", body: JSON.stringify({ app, number, whole: isWhole, problem, seen: document.visibilityState === "visible",
        width: innerWidth, height: innerHeight, ratio: devicePixelRatio, pictures: come, rows: list.children.length }) }).catch(() => {});
}
if (!inner) {
    let last = 0;
    document.title = app;
    new EventSource("/messages?app=" + app).onmessage = event => {
        last = Number(event.data);
        unread++;
        document.title = "(" + unread + ") " + app;
        row(last, "live message " + last);
        if (list.children.length > 900) { list.firstChild.remove(); }
        garbage();
        say(last);
    };
    addEventListener("load", () => say(last));
    document.addEventListener("visibilitychange", () => say(last));
}
</script>
"""


def picture(number):
    """A PNG of 1000 x 700. What is in it does not matter: unpacked they are all of the same size."""
    wave = bytes((x * 7 // 5 + number * 40) & 255 for x in range(3000 + 256))
    rows = b"".join(b"\0" + wave[y % 256:y % 256 + 3000] for y in range(700))

    def part(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    return b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", 1000, 700, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(rows, 1)) + part(b"IEND", b"")


def moving_picture():
    """A GIF of 64 x 64 with eight pictures, ten a second. The packing is told to forget everything so often that a code stays one byte."""
    data = b"GIF89a" + struct.pack("<HHBBB", 64, 64, 0xF6, 0, 0) + bytes(v for i in range(128) for v in (i * 2, 255 - i * 2, 128))
    data += b"\x21\xFF\x0BNETSCAPE2.0\x03\x01\x00\x00\x00"
    for turn in range(8):
        dots = bytes((x + y + turn * 16) % 128 for y in range(64) for x in range(64))
        codes = b"".join(b"\x80" + dots[at:at + 100] for at in range(0, len(dots), 100)) + b"\x81"
        blocks = b"".join(bytes([len(codes[at:at + 255])]) + codes[at:at + 255] for at in range(0, len(codes), 255))
        data += b"\x21\xF9\x04\x00\x0A\x00\x00\x00\x2C" + struct.pack("<HHHHB", 0, 0, 64, 64, 0) + b"\x07" + blocks + b"\x00"
    return data + b"\x3B"


class Server(http.server.ThreadingHTTPServer):
    request_queue_size = 100                                # Five by default. Windows turns the next one away, and a page without a picture is not whole.


class Pages:
    """The server, and what the pages have said."""

    def __init__(self):
        self.changed = threading.Condition()
        self.connections = {}                               # The queues of the pages that are connected, by app.
        self.said = {}                                      # The last answer of each app, with its time.
        self.engine = ""
        self.files = {"picture": [picture(i) for i in range(14)], "moving": [moving_picture()]}
        pages = self

        class Answers(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                name, _, rest = self.path.lstrip("/").partition("?")
                if name == "messages":
                    pages.serve(self, rest.partition("app=")[2])
                elif name == "page":
                    pages.engine = self.headers.get("User-Agent", "")
                    self.reply(PAGE.encode(), "text/html; charset=utf-8")
                elif name in pages.files and rest.isdigit():
                    self.reply(pages.files[name][int(rest) % len(pages.files[name])], "image/png" if name == "picture" else "image/gif", "max-age=3600")
                else:
                    self.send_error(404)

            def do_POST(self):
                said = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
                if self.path != "/say" or "app" not in said:
                    self.send_error(404)
                    return
                with pages.changed:
                    pages.said[said["app"]] = said | {"when": time.monotonic()}
                    pages.changed.notify_all()
                self.reply(b"", "text/plain")

            def reply(self, data, kind, keep="no-store"):
                self.send_response(200)
                self.send_header("Content-Type", kind)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Cache-Control", keep)
                self.end_headers()
                self.wfile.write(data)

            def log_message(self, *_):
                pass

        self.server = Server(("127.0.0.1", 0), Answers)
        self.server.handle_error = lambda *_: None          # A page that is closed breaks its connection off.
        self.port = self.server.server_address[1]
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        threading.Thread(target=self.send, daemon=True).start()

    def send(self):
        number = 0
        while True:
            time.sleep(GAP)
            number += 1
            with self.changed:
                for line in [line for lines in self.connections.values() for line in lines]:
                    line.put(number)

    def serve(self, request, app):
        """Until the page is gone, which shows when something is written to it."""
        line = queue.Queue()
        with self.changed:
            self.connections.setdefault(app, []).append(line)
            self.changed.notify_all()
        try:
            request.send_response(200)
            request.send_header("Content-Type", "text/event-stream")
            request.send_header("Cache-Control", "no-store")
            request.end_headers()
            while True:
                request.wfile.write(f"data: {line.get()}\n\n".encode())
        except OSError:
            pass
        finally:
            with self.changed:
                lines = self.connections[app]
                lines.remove(line)
                if not lines:
                    del self.connections[app]
                    self.said.pop(app, None)
                self.changed.notify_all()

    def address(self, app, kind):
        return f"http://127.0.0.1:{self.port}/page?app={app}&kind={kind}"

    def awake(self):
        with self.changed:
            return set(self.connections)

    def last(self, app):
        """What the page said last, with "age" in seconds, or nothing."""
        with self.changed:
            said = self.said.get(app)
            return said | {"age": time.monotonic() - said["when"]} if said else None

    def close(self):
        self.server.shutdown()
        self.server.server_close()
