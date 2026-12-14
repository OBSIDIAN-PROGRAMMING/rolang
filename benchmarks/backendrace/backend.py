#!/usr/bin/env python3
"""backend.py -- the BackendRace service in Python (http.server stdlib).
Same routes as backend.c. Usage: python3 backend.py <port>"""
import socket
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def setup(self):
        # Disable Nagle: header and body are separate small writes, and
        # delayed ACK turns that into ~10ms/req on loopback.
        self.request.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        super().setup()

    def log_message(self, *args):
        pass

    def reply(self, ct, body):
        if isinstance(body, str):
            body = body.encode()
        self.send_response(200)
        self.send_header("Content-Type", ct)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/health":
            self.reply("application/json", '{"status":"ok"}')
        elif path == "/fast":
            self.reply("text/plain", "ok")
        elif path.startswith("/users/") and path[7:] and "/" not in path[7:]:
            uid = path[7:]
            self.reply("application/json", '{"id":"%s","name":"user-%s"}' % (uid, uid))
        else:
            self.reply("application/json", '{"error":"not found"}')

    def do_POST(self):
        path = self.path.split("?", 1)[0]
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length else b""
        if path == "/echo":
            self.reply("application/json", body)
        else:
            self.reply("application/json", '{"error":"not found"}')


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 18081
    ThreadingHTTPServer(("0.0.0.0", port), Handler).serve_forever()
