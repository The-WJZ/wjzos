#!/usr/bin/env python3
"""注册/更新的假服务器: 监听 8080, 记录收到什么, 回 JSON。
QEMU 用户网络里 10.0.2.2 就是宿主机。"""
import http.server, socketserver, sys, json, datetime

LOG = sys.argv[1] if len(sys.argv) > 1 else r"E:\wjzos\build-test\reg-server.log"


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(LOG, "a", encoding="utf-8") as f:
            f.write("%s %s\n" % (datetime.datetime.now().isoformat(timespec="seconds"), self.path))
        if self.path.startswith("/api/register"):
            body = json.dumps({"ok": True, "user": "wjz-test", "msg": "registered, thanks"}).encode()
        elif self.path.startswith("/api/latest"):
            body = json.dumps({"version": "0.1.4", "url": "http://example/wjzos.iso",
                               "notes": "theme fix, login removed"}).encode()
        else:
            body = b'{"ok":true}'
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


class S(socketserver.ThreadingTCPServer):
    allow_reuse_address = True


with S(("0.0.0.0", 8080), H) as s:
    print("reg server on :8080")
    s.serve_forever()
