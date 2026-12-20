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
import http.server, socketserver, sys, os, json, datetime, urllib.parse, hashlib, threading, socket

try:
    import account_portal
except Exception as _e:
    account_portal = None
    print("account_portal 加载失败:", _e, flush=True)

BASE = os.path.dirname(os.path.abspath(__file__))
STORE = os.path.join(BASE, "reg-store.json")
ACCESS_LOG = os.path.join(BASE, "reg-access.log")
SITE = os.path.join(os.path.dirname(BASE), "site")   # E:\wjzos\site
MIME = {".html": "text/html; charset=utf-8",
        ".css": "text/css; charset=utf-8",
        ".js": "application/javascript; charset=utf-8",
        ".svg": "image/svg+xml",
        ".png": "image/png",
        ".jpg": "image/jpeg",
        ".ico": "image/x-icon",
        ".txt": "text/plain; charset=utf-8",
        ".json": "application/json; charset=utf-8",
        ".iso": "application/octet-stream"}
def read_version():
    """版本号只认 build-test/version.txt, 改版本不用动这个脚本。"""
    fn = os.path.join(BASE, "version.txt")
    try:
        with open(fn, "r", encoding="utf-8") as f:
            v = f.read().strip()
        return v or "0.1.8"
    except OSError:
        return "0.1.8"


LATEST = {"version": read_version(),
          "size": 0,
          "sha256": "",
          "url": "http://192.168.1.221/wjzos-%s.iso" % read_version(),
          "notes": "桌面改为 Rust 重写、类 macOS 风格：毛玻璃菜单栏与 Dock、下拉菜单、关于本机与快捷键窗口；保留应用商店 / 设置 / 终端启动链"}

# 应用商店: /store/index 给清单, /store/<id>.elf 给包。
# 只有这里列了、并且 wwwroot/store 里真有文件的包才会出现在清单里,
# 免得商店里看得见、点安装 404。
STORE_DIR = os.path.join(BASE, "wwwroot", "store")
STORE_APPS = [
    {"id": "sysinfo", "name": "系统信息", "ver": "0.1.0", "desc": "内存、任务与时钟概览"},
    {"id": "hello",   "name": "Hello",   "ver": "0.1.0", "desc": "最小的用户态程序"},
    {"id": "vm",      "name": "虚拟机面板", "ver": "0.1.0", "desc": "读 CPUID 与文件, 看自己跑在哪"},
]



def iso_path():
    """发布用的镜像: 优先 wjzos-<版本>.iso, 没有再退回固定名 wjzos.iso。"""
    fn = os.path.join(BASE, "wjzos-%s.iso" % LATEST["version"])
    return fn if os.path.exists(fn) else os.path.join(BASE, "wjzos.iso")


_iso_cache = {"key": None, "size": 0, "sha256": ""}


def file_info(path):
    """返回 (size, sha256大写); 文件不存在返回 (0, "")。"""
    try:
        st = os.stat(path)
    except OSError:
        return 0, ""
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return st.st_size, h.hexdigest().upper()


def iso_info():
    """按 mtime 缓存: 重新构建 ISO 后不用重启服务也能报出新的 size/sha256。"""
    global _iso_cache
    fn = iso_path()
    try:
        st = os.stat(fn)
    except OSError:
        return 0, ""
    key = (fn, st.st_mtime, st.st_size)
    if _iso_cache["key"] != key:
        h = hashlib.sha256()
        with open(fn, "rb") as f:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
        _iso_cache = {"key": key, "size": st.st_size, "sha256": h.hexdigest().upper()}
    return _iso_cache["size"], _iso_cache["sha256"]


def now():
    return datetime.datetime.now().isoformat(timespec="seconds")


def access(msg):
    """记一行请求日志: 排查 iPad/手机连不上时, 先看请求有没有到这台机器。"""
    try:
        with open(ACCESS_LOG, "a", encoding="utf-8") as f:
            f.write("%s %s\n" % (now(), msg))
    except OSError:
        pass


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

    def row(k, v):
        ver = v.get("ver", "")
        newer = ""
        try:
            if ver and ver != LATEST["version"]:
                newer = " <span style='color:#c00'>[有新版本 %s]</span>" % LATEST["version"]
        except Exception:
            pass
        return ("<tr><td>%s</td><td>%s</td><td>%s</td><td>%s%s</td><td align=right>%s</td><td>%s</td></tr>"
                % (k, v.get("name", ""), v.get("email", ""), ver, newer,
                   v.get("boots", 0), v.get("last_seen", "")))

    rows = "".join(row(k, v) for k, v in devs)
    total_boots = sum(int(v.get("boots", 0) or 0) for _, v in devs)
    pending = sum(1 for _, v in devs if v.get("ver") and v.get("ver") != LATEST["version"])
    return ("<html><meta charset=utf-8><title>WJZOS 使用统计</title>"
            "<body style='font:14px/1.6 sans-serif;padding:24px'>"
            "<h2>WJZOS 使用统计</h2>"
            "<p>设备数 <b>%d</b> · 累计开机 <b>%d</b> 次 · 待更新 <b>%d</b> 台 · 更新时间 %s</p>"
            "<p>当前发布版本 <b>%s</b> (%s) · ISO: <a href='/%s'>%s</a></p>"
            "<table border=1 cellpadding=6 cellspacing=0 style='border-collapse:collapse'>"
            "<tr><th>设备 ID</th><th>用户名</th><th>邮箱</th><th>版本</th>"
            "<th>开机次数</th><th>最近上报</th></tr>%s</table>"
            "<p style='color:#666'>接口: /api/register /api/latest</p></body></html>"
            % (len(devs), total_boots, pending, now(),
               LATEST["version"], LATEST["notes"],
               os.path.basename(LATEST["url"]), os.path.basename(LATEST["url"]),
               rows or "<tr><td colspan=6>还没有设备注册</td></tr>"))


class H(http.server.BaseHTTPRequestHandler):
    # Safari (尤其 iOS/iPadOS 新版) 对 HTTP/1.0 + keep-alive 边缘情况很挑:
    # 统一用 HTTP/1.1, 但每次都 Connection: close, 有 Content-Length, 不再吊着连接。
    protocol_version = "HTTP/1.1"
    server_version = "WJZOS-Site/1.0"

    def version_string(self):
        return self.server_version

    def _reply(self, code, body, ctype="application/json; charset=utf-8", extra=None):
        self.close_connection = True
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.send_header("X-Content-Type-Options", "nosniff")
        cache = "no-store" if (ctype.startswith("text/html") or ctype.startswith("application/json")
                               or ctype.startswith("text/plain") or ctype.startswith("text/csv")) else "max-age=3600"
        self.send_header("Cache-Control", cache)
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD" and body:
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

    def _send_file(self, path, download_name=None):
        if not os.path.isfile(path):
            self._reply(404, json.dumps({"error": "not found", "path": os.path.basename(path)}).encode())
            return
        ext = os.path.splitext(path)[1].lower()
        size = os.path.getsize(path)
        start, end, status = 0, size - 1, 200
        rng = self.headers.get("Range")
        if rng and size > 0 and rng.lower().startswith("bytes="):
            spec = rng[6:].split(",")[0].strip()
            if "-" in spec:
                a, b = spec.split("-", 1)
                try:
                    if a == "":
                        start = max(0, size - int(b)); end = size - 1
                    else:
                        start = int(a); end = int(b) if b else size - 1
                    if start > end or start >= size:
                        self._reply(416, b"", "text/plain; charset=utf-8",
                                    {"Content-Range": "bytes */%d" % size})
                        return
                    end = min(end, size - 1)
                    status = 206
                except ValueError:
                    start, end, status = 0, size - 1, 200
        length = (end - start + 1) if size else 0
        self.close_connection = True
        self.send_response(status)
        self.send_header("Content-Type", MIME.get(ext, "application/octet-stream"))
        self.send_header("Content-Length", str(length))
        self.send_header("Accept-Ranges", "bytes")
        if status == 206:
            self.send_header("Content-Range", "bytes %d-%d/%d" % (start, end, size))
        if download_name or ext == ".iso":
            self.send_header("Content-Disposition", 'attachment; filename="%s"' % (download_name or os.path.basename(path)))
        self.send_header("Cache-Control", "no-store" if ext in (".html", ".css", ".js") else "max-age=3600")
        self.send_header("Connection", "close")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        if self.command == "HEAD" or length == 0:
            return
        try:
            with open(path, "rb") as f:
                if start:
                    f.seek(start)
                left = length
                while left > 0:
                    chunk = f.read(min(65536, left))
                    if not chunk:
                        break
                    self.wfile.write(chunk)
                    left -= len(chunk)
        except (BrokenPipeError, ConnectionResetError):
            return
        print("[static]", self.path, length, "bytes", flush=True)
        access("static %s %d bytes range=%s" % (self.path, length, rng or "-"))

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        access("GET %s from=%s ua=%s" % (self.path[:200], self.client_address[0],
              (self.headers.get("User-Agent") or "")[:120]))
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        d = load()
        p = urllib.parse.unquote(u.path)

        if account_portal and account_portal.handle_get(self, p, q):
            return

        if p.startswith("/api/register"):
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

        elif p.startswith("/api/latest"):
            print("[update]", (q.get("device") or [""])[0], "ver=", (q.get("ver") or [""])[0])
            size, sha = iso_info()
            info = dict(LATEST, size=size, sha256=sha)
            # 用请求里的 Host 拼下载地址: 从 127.0.0.1 / 192.168.x.x 访问都能下
            host = self.headers.get("Host") or "127.0.0.1"
            info["url"] = "http://%s/wjzos-%s.iso" % (host, LATEST["version"])
            # A/B 自更新用的小包: 内核 + initrd, 不走整 ISO
            kfn = os.path.join(BASE, "wjzos-kernel.elf")
            ifn = os.path.join(BASE, "wjzos-initrd.cpio")
            ksz, ksha = file_info(kfn)
            isz, isha = file_info(ifn)
            info["kernel_url"] = "http://%s/download/wjzos-kernel.elf" % host
            info["kernel_size"] = ksz
            info["kernel_sha256"] = ksha
            info["initrd_url"] = "http://%s/download/wjzos-initrd.cpio" % host
            info["initrd_size"] = isz
            info["initrd_sha256"] = isha
            self._reply(200, json.dumps(info, ensure_ascii=False).encode())

        elif p == "/store/index":
            lines = []
            for app in STORE_APPS:
                fn = os.path.join(STORE_DIR, app["id"] + ".elf")
                if not os.path.isfile(fn):
                    continue
                kb = os.path.getsize(fn) / 1024.0
                lines.append("%s|%s|%s|%.1f KB|%s" % (app["id"], app["name"],
                                                      app["ver"], kb, app["desc"]))
            body = ("\n".join(lines) + "\n").encode()
            self._reply(200, body, "text/plain; charset=utf-8")
            print("[store] index", len(lines), "apps")

        elif p.startswith("/store/"):
            name = os.path.basename(p)
            fn = os.path.join(STORE_DIR, name)
            if os.path.isfile(fn):
                print("[store]", name)
                self._send_file(fn, download_name=name)
            else:
                self._reply(404, b'{"error":"no such app"}')

        elif p == "/wjzos.iso":
            # 固定地址: 永远发最新版, iPad 上存成同名文件就能直接覆盖
            fn = os.path.join(BASE, "wjzos-%s.iso" % LATEST["version"])
            if not os.path.exists(fn):
                fn = os.path.join(BASE, "wjzos.iso")
            print("[iso]", p, "->", os.path.basename(fn))
            self._send_file(fn, download_name="wjzos.iso")

        elif p.startswith("/download/"):
            # 官网下载按钮走这里: /download/wjzos-0.1.7.iso
            self._send_file(os.path.join(BASE, os.path.basename(p)))

        elif p.startswith("/wjzos-") and p.endswith(".iso"):
            # 直接把 ISO 发出去: 客户端 update 拿到 url 后可以 net get 下来
            self._send_file(os.path.join(BASE, os.path.basename(p)))

        elif p in ("/stats", "/stats/"):
            self._reply(200, stats_html(d).encode(), "text/html; charset=utf-8")

        elif p == "/healthz":
            self._reply(200, b"ok", "text/plain; charset=utf-8")

        elif p in ("/simple", "/simple.html"):
            self._reply(200, ("<!doctype html><html lang='zh-CN'><meta charset=utf-8>"
                              "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                              "<title>WJZOS 本地测试</title>"
                              "<body style='font:18px/1.7 sans-serif;padding:28px'>"
                              "<h1>WJZOS 本地页面正常</h1>"
                              "<p>能看到这行字，说明 iPad 到电脑的网络和 Safari 都正常。</p>"
                              "<p><a href='/'>打开官网首页</a></p></body></html>").encode("utf-8"),
                        "text/html; charset=utf-8")

        elif p == "/favicon.ico":
            self._reply(204, b"", "image/x-icon")

        elif p in ("/", "/index.html", "/download.html", "/docs.html", "/style.css", "/main.js"):
            name = "index.html" if p == "/" else p.lstrip("/")
            fn = os.path.join(SITE, name)
            if account_portal and name.endswith(".html") and getattr(self, "command", "GET") != "HEAD":
                if os.path.isfile(fn):
                    try:
                        account_portal.record_site_visit(self, "/" if name == "index.html" else "/" + name)
                    except Exception as e:
                        access("visit-record-error %s" % e)
            if account_portal and name.endswith(".html"):
                try:
                    with open(fn, "r", encoding="utf-8") as f:
                        html = account_portal.inject_local_nav(f.read())
                    self._reply(200, html.encode("utf-8"), "text/html; charset=utf-8")
                    return
                except OSError:
                    pass
            self._send_file(fn)

        else:
            # site/ 下的其他静态资源（用 commonpath 防止 ../site2 这类前缀绕过）
            site_root = os.path.normpath(SITE)
            cand = os.path.normpath(os.path.join(site_root, p.lstrip("/")))
            try:
                inside = (os.path.commonpath([site_root, cand]) == site_root and cand != site_root)
            except ValueError:
                inside = False
            if inside and os.path.isfile(cand):
                self._send_file(cand)
            else:
                self._reply(404, b'{"error":"not found"}')

    def do_POST(self):
        # 也接受 POST (JSON 里带字段), 方便以后换成真正的表单/账户接口
        access("POST %s from=%s" % (self.path[:200], self.client_address[0]))
        n = int(self.headers.get("Content-Length", 0) or 0)
        raw = self.rfile.read(n) if n else b"{}"
        u = urllib.parse.urlparse(self.path)
        p = urllib.parse.unquote(u.path)
        if account_portal and account_portal.handle_post(self, p, raw):
            return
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

    def log_error(self, fmt, *args):
        access("ERR " + (fmt % args))


class S(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True
    request_queue_size = 64


class S6(S):
    address_family = socket.AF_INET6

    def server_bind(self):
        self.socket.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
        super().server_bind()


if __name__ == "__main__":
    # 可以一次监听多个端口: python reg_server.py 80 8080
    # 每个端口同时监听 IPv4 和 IPv6 (公网 IPv6 可用时, 外网能直接连)
    ports = [int(a) for a in sys.argv[1:]] or [8080]
    servers = []
    for port in ports:
        try:
            servers.append(("v4", port, S(("0.0.0.0", port), H)))
        except OSError as e:
            print("端口 %d (IPv4) 绑定失败: %s" % (port, e), flush=True)
        try:
            servers.append(("v6", port, S6(("::", port), H)))
        except OSError as e:
            print("端口 %d (IPv6) 绑定失败: %s" % (port, e), flush=True)
    if not servers:
        sys.exit(1)
    print("数据文件:", STORE, flush=True)
    print("请求日志:", ACCESS_LOG, flush=True)
    for fam, port, s in servers:
        print("WJZOS 站点 [%s]: 端口 %d  (统计页 /stats, 主页 /)" % (fam, port), flush=True)
    if len(servers) == 1:
        servers[0][2].serve_forever()
    else:
        threads = []
        for fam, port, s in servers:
            t = threading.Thread(target=s.serve_forever, daemon=True)
            t.start()
            threads.append(t)
        for t in threads:
            t.join()
