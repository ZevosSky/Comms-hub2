#!/usr/bin/env python3
"""A page with a sign-in, for tests/windows/over.ps1. Only on 127.0.0.1.

  signin_page.py <port>

Who comes without the cookie gets one, for a year, and one that ends with the browser. Writes a line for each question, "signed in" or
"not signed in", and whether the second one was there.
"""
import http.server
import sys


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != "/page":
            self.send_error(404)
            return
        cookies = self.headers.get("Cookie", "")
        signed_in, session = "stays=practice" in cookies, "ends=practice" in cookies
        body = f"<!doctype html><title>Page</title><p>{'Signed in' if signed_in else 'Not signed in until now'}.".encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        if not signed_in:
            self.send_header("Set-Cookie", "stays=practice; Max-Age=31536000; HttpOnly; SameSite=Lax")
        if not session:
            self.send_header("Set-Cookie", "ends=practice; HttpOnly; SameSite=Lax")
        self.end_headers()
        self.wfile.write(body)
        print(f"{'signed in' if signed_in else 'not signed in'}, the session cookie {'too' if session else 'not'}", flush=True)

    def log_message(self, *_):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Page).serve_forever()
