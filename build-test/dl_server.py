#!/usr/bin/env python3
"""dl_server.py — 更新下载测试用: 假 0.1.8 清单 + 6MB 镜像 (端口 8081)"""
import hashlib
import http.server
import json
import os
import socketserver

BASE = os.path.dirname(os.path.abspath(__file__))
FAKE = os.path.join(BASE, "fake-0.1.8.iso")

if not os.path.exists(FAKE):
    n = 6 * 1000 * 1000
    with open(FAKE, "wb") as f:
        f.write(bytes(((i * 37 + 11) & 0xFF) for i in range(n)))

DATA = open(FAKE, "rb").read()
SHA = hashlib.sha256(DATA).hexdigest()
MANIFEST = {
    "version": "0.1.8",
    "size": len(DATA),
    "sha256": SHA,
    "url": "http://10.0.2.2:8081/fake.iso",
    "notes": "下载测试用假镜像",
}


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path.startswith("/api/latest"):
            body = json.dumps(MANIFEST, ensure_ascii=False).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path.startswith("/fake.iso"):
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(DATA)))
            self.end_headers()
            self.wfile.write(DATA)
        else:
            self.send_error(404)


socketserver.TCPServer.allow_reuse_address = True
with socketserver.TCPServer(("0.0.0.0", 8081), H) as s:
    print("listening 8081, sha", SHA, "size", len(DATA), flush=True)
    s.serve_forever()
