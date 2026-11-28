#!/usr/bin/env python3
"""WJZOS 注册/统计服务器 (局域网可用)

用法:
    python reg_server.py [port]      # 默认 8080, 监听 0.0.0.0

浏览器打开 http://<本机IP>:8080/ 看统计: 多少台设备、各自开机次数、版本。

接口 (和内核 account.c 对得上):
    GET /api/register?device=..&name=..&email=..&ver=..&boots=..
    GET /api/latest?ver=..&device=..
数据落在同目录 reg-store.json, 重启不丢。
"""
import http.server, socketserver, sys, os, json, datetime, urllib.parse

BASE = os.path.dirname(os.path.abspath(__file__))
STORE = os.path.join(BASE, "reg-store.json")
LATEST = {"version": "0.1.4",
          "url": "http://192.168.1.221:8080/wjzos-0.1.4.iso",
          "notes": "theme 生效 / 移除登录 / 账号注册"}


def now():
    return datetime.datetime.now().isoformat(timespec="seconds")


def load():
    if not os.path.exists(STORE):
        return {"devices": {}}
    try:
        with open(STORE, encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return {"devices": {}}


def save(d):
    with open(STORE, "w", encoding="utf-8") as f:
        json.dump(d, f, ensure_ascii=False, indent=2)


def stats_html(d):
    devs = sorted(d["devices"].items(), key=lambda kv: kv[1].get("last_seen", ""), reverse=True)
    rows = "".join(
        "<tr><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td align=right>%s</td><td>%s</td></tr>"
        % (k, v.get("name", ""), v.get("email", ""), v.get("ver", ""),
           v.get("boots", 0), v.get("last_seen", ""))
        for k, v in devs)
    total_boots = sum(int(v.get("boots", 0) or 0) for _, v in devs)
    return ("<html><meta charset=utf-8><title>WJZOS 使用统计</title>"
            "<body style='font:14px/1.6 sans-serif;padding:24px'>"
            "<h2>WJZOS 使用统计</h2>"
            "<p>设备数 <b>%d</b> · 累计开机 <b>%d</b> 次 · 更新时间 %s</p>"
            "<table border=1 cellpadding=6 cellspacing=0 style='border-collapse:collapse'>"
            "<tr><th>设备 ID</th><th>用户名</th><th>邮箱</th><th>版本</th>"
            "<th>开机次数</th><th>最近上报</th></tr>%s</table>"
            "<p style='color:#666'>接口: /api/register /api/latest</p></body></html>"
            % (len(devs), total_boots, now(), rows or "<tr><td colspan=6>还没有设备注册</td></tr>"))


class H(http.server.BaseHTTPRequestHandler):
    def _reply(self, code, body, ctype="application/json; charset=utf-8"):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        d = load()

        if u.path.startswith("/api/register"):
            dev = (q.get("device") or [""])[0] or "unknown"
            rec = d["devices"].get(dev, {})
            rec.update(name=(q.get("name") or [""])[0],
                       email=(q.get("email") or [""])[0],
                       ver=(q.get("ver") or [""])[0],
                       boots=int((q.get("boots") or ["0"])[0] or 0),
                       last_seen=now())
            rec.setdefault("first_seen", now())
            d["devices"][dev] = rec
            save(d)
            print("[register]", dev, rec["name"], rec["email"], rec["ver"], "boots=%d" % rec["boots"])
            self._reply(200, json.dumps({"ok": True, "user": rec["name"],
                                         "devices": len(d["devices"])}).encode())

        elif u.path.startswith("/api/latest"):
            print("[update]", (q.get("device") or [""])[0], "ver=", (q.get("ver") or [""])[0])
            self._reply(200, json.dumps(LATEST, ensure_ascii=False).encode())

        elif u.path in ("/", "/index.html"):
            self._reply(200, stats_html(d).encode(), "text/html; charset=utf-8")

        else:
            self._reply(404, b'{"error":"not found"}')

    def do_POST(self):
        # 也接受 POST (JSON 里带字段), 方便以后换成真正的表单/账户接口
        n = int(self.headers.get("Content-Length", 0) or 0)
        raw = self.rfile.read(n) if n else b"{}"
        try:
            body = json.loads(raw.decode() or "{}")
        except Exception:
            body = {}
        q = {k: [str(v)] for k, v in body.items()}
        dev = q.get("device", ["unknown"])[0]
        d = load()
        rec = d["devices"].get(dev, {})
        rec.update(name=q.get("name", [""])[0], email=q.get("email", [""])[0],
                   ver=q.get("ver", [""])[0], boots=int(q.get("boots", ["0"])[0] or 0),
                   last_seen=now())
        rec.setdefault("first_seen", now())
        d["devices"][dev] = rec
        save(d)
        print("[register/POST]", dev, rec["name"])
        self._reply(200, json.dumps({"ok": True, "devices": len(d["devices"])}).encode())

    def log_message(self, *a):
        pass


class S(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    with S(("0.0.0.0", port), H) as s:
        print("WJZOS 注册服务器: http://0.0.0.0:%d  (统计页就打开 /)" % port)
        print("数据文件:", STORE)
        s.serve_forever()
