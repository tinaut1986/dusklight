#!/usr/bin/env python3
"""Serves res/web/guide.html without the game, with what test_guide_data wrote and a made-up save.

    python tools/web_guide/serve.py <folder with data.json and icons.bin> [port]

/set?s=F_SP121&r=0&x=1000&y=0&z=2000&a=16384 moves the made-up Link.
"""
import http.server
import json
import pathlib
import sys
import time
import urllib.parse

DATA = pathlib.Path(sys.argv[1])
PAGE = pathlib.Path(__file__).resolve().parents[2] / "res" / "web" / "guide.html"
FLAGS = (DATA / "flags.txt").read_text().split("\n")[:-1]
bits = bytearray((len(FLAGS) + 7) // 8)
for i in range(0, len(FLAGS), 3):
    bits[i >> 3] |= 1 << (i & 7)
first = bytearray(32)
for item in (0x20, 0x21, 0x28, 0x29, 0x2A, 0x2C, 0x2E, 0x2F, 0x31, 0x32, 0x35, 0x3F, 0x40, 0x43, 0x44, 0x45, 0x48, 0x4A, 0x4B, 0x60, 0xC0, 0xC1, 0xC6):
    first[item >> 3] |= 1 << (item & 7)
position = dict(game=True, s="F_SP103", r=0, x=0, y=0, z=0, a=0)
state = dict(game=True, life=22, lifeMax=37, rupees=214, rupeesMax=600, poes=12, keys=1, items=[0x40, 0x48, 0x43, 0x44, 0x45, 0x4B, 0x4A, 0x60, 0x61],
             arrows=[24, 30], seeds=40, first=first.hex(), bits=bits.hex())


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def reply(self, body, kind):
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        if url.path == "/":
            self.reply(PAGE.read_bytes(), "text/html; charset=utf-8")
        elif url.path == "/data":
            self.reply((DATA / "data.json").read_bytes(), "application/json")
        elif url.path == "/icons":
            self.reply((DATA / "icons.bin").read_bytes(), "application/octet-stream")
        elif url.path == "/set":
            for key, value in urllib.parse.parse_qsl(url.query):
                position[key] = value if key == "s" else int(value)
            self.reply(b"ok", "text/plain")
        elif url.path == "/events":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            sent = {}
            try:
                while True:
                    for name, value in (("meta", dict(version="test", disc="GZ2P", lang="es")), ("state", state), ("position", position)):
                        text = json.dumps(value)
                        if sent.get(name) != text:
                            sent[name] = text
                            self.wfile.write(f"event: {name}\ndata: {text}\n\n".encode())
                    self.wfile.flush()
                    time.sleep(0.25)
            except OSError:
                self.close_connection = True
        else:
            self.send_error(404)


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[2]) if len(sys.argv) > 2 else 8089), Handler).serve_forever()
