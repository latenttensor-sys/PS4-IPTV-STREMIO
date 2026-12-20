#!/usr/bin/env python3
"""NEXT1-FIX1 F5: one local file over HTTP (byte ranges) at a controlled rate, for the preloading measurements
(tests/next1fix1/preload.cpp). Local only (127.0.0.1). The profile is the address:
  /steady/<mbit>/f              a constant rate
  /burst/<mbit>/<on_s>/<off_s>/f  <mbit> for on_s seconds, then nothing for off_s seconds, repeated (a clock shared by
                                every connection: the connection stalls, as Wi-Fi and busy servers do)
  /stall/<mbit>/<at_s>/<for_s>/f  a constant rate, then nothing from at_s for for_s seconds (once), then the rate again
Usage: shaped_server.py <file> <port>"""
import http.server
import os
import socketserver
import sys
import threading
import time

FILE = sys.argv[1]
PORT = int(sys.argv[2])
SIZE = os.path.getsize(FILE)
T0 = time.monotonic()
CHUNK = 16384


class Shaper:
    def __init__(self, parts):
        self.kind = parts[0]
        self.rate = float(parts[1]) * 1e6 / 8
        self.a = float(parts[2]) if len(parts) > 3 else 0
        self.b = float(parts[3]) if len(parts) > 4 else 0

    def allowed(self, now):
        t = now - T0
        if self.kind == "burst":
            return (t % (self.a + self.b)) < self.a
        if self.kind == "stall":
            return not (self.a <= t < self.a + self.b)
        return True


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def do_GET(self):
        parts = self.path.strip("/").split("/")
        if len(parts) < 3 or parts[0] not in ("steady", "burst", "stall"):
            self.send_error(404)
            return
        shaper = Shaper(parts)
        start, end = 0, SIZE - 1
        rng = self.headers.get("Range")
        if rng and rng.startswith("bytes="):
            a, _, b = rng[6:].partition("-")
            start = int(a) if a else 0
            end = int(b) if b else SIZE - 1
        if start >= SIZE:
            self.send_response(416)
            self.send_header("Content-Range", "bytes */%d" % SIZE)
            self.end_headers()
            return
        self.send_response(206 if rng else 200)
        self.send_header("Content-Type", "video/x-matroska")
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(end - start + 1))
        if rng:
            self.send_header("Content-Range", "bytes %d-%d/%d" % (start, end, SIZE))
        self.end_headers()
        sent = 0
        begun = time.monotonic()
        paused = 0.0
        with open(FILE, "rb") as f:
            f.seek(start)
            left = end - start + 1
            while left > 0:
                now = time.monotonic()
                if not shaper.allowed(now):
                    time.sleep(0.05)
                    paused += 0.05
                    continue
                due = begun + paused + sent / shaper.rate
                if due > now:
                    time.sleep(min(due - now, 0.05))
                    continue
                data = f.read(min(CHUNK, left))
                if not data:
                    break
                try:
                    self.wfile.write(data)
                except (BrokenPipeError, ConnectionResetError):
                    return
                sent += len(data)
                left -= len(data)


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


if __name__ == "__main__":
    srv = Server(("127.0.0.1", PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    print("serving %s (%d bytes) on 127.0.0.1:%d" % (os.path.basename(FILE), SIZE, PORT), flush=True)
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        pass
