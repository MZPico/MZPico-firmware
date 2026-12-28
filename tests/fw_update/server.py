#!/usr/bin/env python3
"""A firmware update server for trying the update over the air without a
release: the same answers as api.mzpico.com (mz-catalog,
workers/api-shim/firmware.js), from .uf2 files in a directory. For a card built
with -DFW_SERVER=<this PC's address>:8080 (docs/design/firmware-update.md).

  server.py DIRECTORY [PORT]

The file names are the release's: mzpico_deluxe_2m_w_v0.9.0.uf2. The latest is
the highest version there. --lose N drops every N-th answer.
"""
import argparse, os, re, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
a.add_argument("directory")
a.add_argument("port", nargs="?", type=int, default=8080)
a.add_argument("--lose", type=int, default=0)
a = a.parse_args()
count = 0


def path(board, version):
    return os.path.join(a.directory, "mzpico_%s_%s.uf2" % (board, version))


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def reply(self, body, status=200):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)
        self.close_connection = True

    def do_GET(self):
        global count
        count += 1
        if a.lose and count % a.lose == 0:
            time.sleep(12)
            self.close_connection = True
            return
        u = urlparse(self.path)
        q = {k: v[0] for k, v in parse_qs(u.query).items()}
        board, version = q.get("board", ""), q.get("version", "")
        if not re.fullmatch(r"(deluxe|frugal)_(2m|16m)_w", board):
            return self.reply(b"no such board\n", 404)
        if u.path == "/firmware/latest":
            found = [m[1] for m in (re.fullmatch(r"mzpico_%s_(v\d+\.\d+\.\d+)\.uf2" % board, f) for f in os.listdir(a.directory)) if m]
            if not found:
                return self.reply(b"no file for this board\n", 404)
            v = max(found, key=lambda s: [int(x) for x in s[1:].split(".")])
            return self.reply(("%s %d\n" % (v, os.path.getsize(path(board, v)))).encode())
        if u.path == "/firmware/file" and re.fullmatch(r"v\d+\.\d+\.\d+", version) and os.path.exists(path(board, version)):
            start, n = int(q.get("from", 0)), int(q.get("len", 0))
            with open(path(board, version), "rb") as f:
                f.seek(start)
                return self.reply(f.read(n))
        self.reply(b"not found\n", 404)


print("serving %s on port %d" % (a.directory, a.port))
ThreadingHTTPServer(("", a.port), Handler).serve_forever()
