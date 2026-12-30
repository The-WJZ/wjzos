# -*- coding: utf-8 -*-
"""WJZOS 账号门户后端（注册/登录公网可访问，管理后台仅同一局域网可访问）。

功能:
  - 邮箱验证码注册（可配置多个 SMTP 发信邮箱轮换；未配置时使用 3 个本地临时邮箱）
  - 临时邮箱 / 一次性邮箱域名拦截（默认名单 + 管理页自定义名单）
  - 账号登录 / 登出 / 修改密码
  - 局域网管理后台：账号增删改、重置密码、封禁/解封、验证状态、强制下线、导出 CSV，
    发信邮箱管理、本地收件箱、拦截名单、操作日志、修改管理员密码

被 reg_server.py 导入使用；数据落在本目录的 accounts-*.json（已加入 .gitignore）。
"""
import base64
import csv
import datetime
import hashlib
import hmac
import io
import ipaddress
import json
import os
import re
import secrets
import smtplib
import threading
import time
from email.message import EmailMessage
from email.utils import formataddr
from http.cookies import SimpleCookie
from urllib.parse import urlsplit

BASE = os.path.dirname(os.path.abspath(__file__))
SITE = os.path.normpath(os.path.join(BASE, "..", "site"))
STORE_FILE = os.path.join(BASE, "accounts-store.json")
CONFIG_FILE = os.path.join(BASE, "accounts-config.json")

DEFAULT_ADMIN_PASSWORD = "wjzos-admin-2026"
USER_COOKIE = "wjz_user_session"
ADMIN_COOKIE = "wjz_admin_session"
CODE_TTL = 600
SEND_COOLDOWN = 60
EMAIL_HOURLY_LIMIT = 8
IP_HOURLY_LIMIT = 20
MAX_CODE_ATTEMPTS = 5

PAGE_MAP = {
    "/demo": "demo.html",
    "/demo.html": "demo.html",
    "/register": "register.html",
    "/register.html": "register.html",
    "/account": "account.html",
    "/account.html": "account.html",
    "/admin": "admin.html",
    "/admin.html": "admin.html",
}

# 常见临时 / 一次性邮箱域名（拦截注册；管理页可再追加自定义域名）。
DISPOSABLE_DOMAINS = set("""
mailinator.com mailinator.net mailinator2.com mailinater.com mailinator.org mailinator.us mailincubator.com mailnator.com notmailinator.com
10minutemail.com 10minutemail.net 10minutemail.org 10minutemail.co.za 10minemail.com 20minutemail.com 30minutemail.com 10mail.org 10mail.xyz
guerrillamail.com guerrillamail.net guerrillamail.org guerrillamail.biz guerrillamail.de guerrillamailblock.com sharklasers.com grr.la pokemail.net spam4.me
tempmail.com tempmail.net tempmail.org temp-mail.org temp-mail.io tempmail.plus tempmailo.com tempmails.org tempmailaddress.com tempail.com tempinbox.com tempthe.net tmpeml.com tmpmail.org tmpmail.net tmpeml.info mytemp.email mytempemail.com
yopmail.com yopmail.fr yopmail.net yopmail.org yopmail.pp.ua
trashmail.com trashmail.net trashmail.org trashmail.de trash-mail.com trash-mail.de
maildrop.cc mailnesia.com mailcatch.com mailnull.com mailmetrash.com mailmoat.com mailnew.com mailorg.org mailpick.biz mailrock.biz mailscrap.com maileater.com mailexpire.com mailforspam.com mailfreeonline.com mailguard.me mailimate.com mailin8r.com mailinatar.com mailismagic.com mailme.ir mailme.lv mailme24.com mailms.com mailseal.de mailshell.com mailsiphon.com mailslite.com mailtemp.info mailtome.de mailtrash.net mailtv.net mailtv.tv mailzilla.com mailzilla.org mailde.de mailde.info maildx.com mail-easy.fr mail-temporaire.fr mailbidon.com mailblocks.com mailbucket.org mailc.net mail333.com
getnada.com nada.email nada.ltd inboxbear.com
dispostable.com discard.email discardmail.com discardmail.de
fakeinbox.com fakemailgenerator.com mintemail.com mohmal.com emailondeck.com emailfake.com emailfake.net
spamgourmet.com spamgourmet.net spamgourmet.org spamfree24.org spamfree24.de spamfree24.eu
throwawaymail.com throwaway.email throwawaymail.net getairmail.com burnermail.io burner.kiwi
mail.tm mail.gw 1secmail.com 1secmail.net 1secmail.org 1secmail.cc 1secmail.xyz
dropmail.me dropmail.cc
33mail.com anonymbox.com anonbox.net anonmail.fr antispam.de binkmail.com bobmail.info bogusmail.com deadaddress.com despam.it disposableaddress.com disposableemailaddresses.com disposablemail.com dontreg.com dontsendmespam.de dump-email.info dumpandjunk.com dumpmail.de e4ward.com emailigo.de emailinfive.com emailtemporario.com.br emailto.de emailwarden.com emz.net epicg.com evilmailbox.com filzmail.com fixmail.tk flew.co get1mail.com get2mail.fr getonemail.com getonemail.net gishpuppy.com haltospam.com hatespam.org hurify1.com imails.info inoutmail.de inoutmail.eu inoutmail.info inoutmail.net ipoo.org irish2me.com jetable.com jetable.fr.nf jetable.net jetable.org junk1e.com kasmail.com kaspop.com keepmymail.com killmail.com killmail.net kir.ch.tc klassmaster.com klassmaster.net klzlk.com koszmail.pl kutakutan.com lackmail.net letthemeatspam.com linshiyouxiang.net lortemail.dk mailsiphon.com mailzilla.org meltmail.com messagebeamer.de mezimages.net miserable.eu moncourrier.fr.nf monemail.fr.nf monmail.fr.nf mt2009.com mycleaninbox.net mytrashmail.com neverbox.com no-spam.ws nobulk.com noclickemail.com nogmailspam.info nowmymail.com objectmail.com obobbo.com oneoffemail.com onewaymail.com owlpic.com pjjkp.com pofmagic.com pookmail.com privacy.net proxymail.eu punkass.com putthisinyourspamdatabase.com quickinbox.com rcpt.at reallymymail.com recivemail.com
""".split())

# 额外按域名关键词拦截，覆盖名单之外的新临时邮箱站。
DISPOSABLE_KEYWORDS = (
    "tempmail", "temp-mail", "10minutemail", "10minemail", "guerrillamail",
    "mailinator", "yopmail", "trashmail", "throwaway", "sharklasers",
    "maildrop", "getnada", "dispostable", "mailnesia", "fakeinbox",
    "mohmal", "emailondeck", "spamgourmet", "burnermail", "burner.kiwi",
    "tmpmail", "tmpeml", "dropmail", "mailcatch", "mintemail", "1secmail",
    "dumpmail", "junkmail", "linshiyouxiang", "taikor", "mailsac.com",
)

_LOCK = threading.RLock()
_STORE = None
_CONFIG = None


class ApiError(Exception):
    def __init__(self, status, message):
        super().__init__(message)
        self.status = status
        self.message = message


def now_iso():
    return datetime.datetime.now().isoformat(timespec="seconds")


def today_str():
    return datetime.date.today().isoformat()


def b64e(raw):
    return base64.b64encode(raw).decode("ascii")


def hash_password(password, iterations=200000):
    salt = os.urandom(16)
    dk = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, iterations)
    return "pbkdf2_sha256$%d$%s$%s" % (iterations, b64e(salt), b64e(dk))


def verify_password(password, stored):
    try:
        algo, iters, salt_b64, hash_b64 = stored.split("$", 3)
        if algo != "pbkdf2_sha256":
            return False
        salt = base64.b64decode(salt_b64)
        expected = base64.b64decode(hash_b64)
        dk = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, int(iters))
        return hmac.compare_digest(dk, expected)
    except Exception:
        return False


def hash_code(code, salt):
    return hashlib.sha256((salt + ":" + code).encode("utf-8")).hexdigest()


def _default_local_senders():
    return [
        {"id": "local-1", "name": "本地临时邮箱 1", "email": "temp1@wjzos.local", "active": True, "mode": "local"},
        {"id": "local-2", "name": "本地临时邮箱 2", "email": "temp2@wjzos.local", "active": True, "mode": "local"},
        {"id": "local-3", "name": "本地临时邮箱 3", "email": "temp3@wjzos.local", "active": True, "mode": "local"},
    ]


def _default_config():
    pw = os.environ.get("WJZOS_ADMIN_PASSWORD") or DEFAULT_ADMIN_PASSWORD
    return {
        "admin_password_hash": hash_password(pw),
        "local_senders": _default_local_senders(),
        "smtp_senders": [],
        "custom_blocked_domains": [],
        "local_rr": 0,
    }


def _default_store():
    return {
        "accounts": {},
        "pending_codes": {},
        "sessions": {},
        "admin_sessions": {},
        "outbox": [],
        "audit": [],
        "rate": {},
        "site_visits": {"total": 0, "unique_ips": {}, "daily": {}, "recent": []},
    }


def _atomic_json(path, data):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)
    os.replace(tmp, path)


def _normalize_config():
    global _CONFIG
    c = _CONFIG
    if "local_senders" not in c or not isinstance(c["local_senders"], list):
        c["local_senders"] = _default_local_senders()
    if "smtp_senders" not in c or not isinstance(c["smtp_senders"], list):
        c["smtp_senders"] = []
    if "custom_blocked_domains" not in c or not isinstance(c["custom_blocked_domains"], list):
        c["custom_blocked_domains"] = []
    if "admin_password_hash" not in c:
        c["admin_password_hash"] = hash_password(os.environ.get("WJZOS_ADMIN_PASSWORD") or DEFAULT_ADMIN_PASSWORD)
    today = today_str()
    for s in c["smtp_senders"]:
        if s.get("sent_date") != today:
            s["sent_date"] = today
            s["sent_today"] = 0
    c.setdefault("local_rr", 0)
    c.setdefault("global_daily_limit", 280)
    if c.get("global_sent_date") != today:
        c["global_sent_date"] = today
        c["global_sent_today"] = 0


def _ensure_loaded():
    global _STORE, _CONFIG
    with _LOCK:
        if _STORE is None:
            if os.path.exists(STORE_FILE):
                try:
                    with open(STORE_FILE, encoding="utf-8") as f:
                        _STORE = json.load(f)
                except Exception:
                    try:
                        os.replace(STORE_FILE, STORE_FILE + ".broken")
                    except OSError:
                        pass
                    _STORE = _default_store()
            else:
                _STORE = _default_store()
            base = _default_store()
            for k, v in base.items():
                _STORE.setdefault(k, v)
            sv = _STORE.get("site_visits")
            if not isinstance(sv, dict):
                sv = {"total": 0, "unique_ips": {}, "daily": {}, "recent": []}
                _STORE["site_visits"] = sv
            sv.setdefault("total", 0)
            sv.setdefault("unique_ips", {})
            sv.setdefault("daily", {})
            sv.setdefault("recent", [])
        if _CONFIG is None:
            if os.path.exists(CONFIG_FILE):
                try:
                    with open(CONFIG_FILE, encoding="utf-8") as f:
                        _CONFIG = json.load(f)
                except Exception:
                    _CONFIG = _default_config()
            else:
                _CONFIG = _default_config()
            _normalize_config()
            _atomic_json(CONFIG_FILE, _CONFIG)
    return _STORE, _CONFIG


def save_store():
    with _LOCK:
        _atomic_json(STORE_FILE, _STORE)


def save_config():
    with _LOCK:
        _normalize_config()
        _atomic_json(CONFIG_FILE, _CONFIG)


def add_audit(store, actor, action, detail):
    store["audit"].append({"at": now_iso(), "actor": actor, "action": action, "detail": detail})
    if len(store["audit"]) > 500:
        store["audit"] = store["audit"][-500:]


def record_site_visit(handler, path):
    """记录官网页面访问次数、时间与来源 IP（每个 HTML 页面加载记 1 次）。"""
    with _LOCK:
        store, _ = _ensure_loaded()
        sv = store.setdefault("site_visits", {"total": 0, "unique_ips": {}, "daily": {}, "recent": []})
        sv.setdefault("total", 0)
        sv.setdefault("unique_ips", {})
        sv.setdefault("daily", {})
        sv.setdefault("recent", [])
        ip = client_ip(handler) or "unknown"
        now = now_iso()
        day = today_str()
        sv["total"] = int(sv.get("total", 0)) + 1
        sv["daily"][day] = int(sv["daily"].get(day, 0)) + 1
        rec = sv["unique_ips"].get(ip) or {"first_seen": now, "last_seen": now, "count": 0}
        rec["last_seen"] = now
        rec["count"] = int(rec.get("count", 0)) + 1
        sv["unique_ips"][ip] = rec
        sv["recent"].append({"at": now, "ip": ip, "path": path})
        if len(sv["recent"]) > 2000:
            sv["recent"] = sv["recent"][-2000:]
        save_store()


def site_visits_payload(store):
    sv = store.get("site_visits") or {}
    daily = sv.get("daily") or {}
    daily_list = [{"date": d, "count": int(c)} for d, c in sorted(daily.items(), reverse=True)]
    recent = list(reversed((sv.get("recent") or [])[-200:]))
    unique_ips = sv.get("unique_ips") or {}
    unique_recent = sorted(
        ({"ip": ip, "count": int(v.get("count", 0) or 0),
          "first_seen": v.get("first_seen", ""), "last_seen": v.get("last_seen", "")}
         for ip, v in unique_ips.items()),
        key=lambda x: x["last_seen"], reverse=True)
    return {
        "total": int(sv.get("total", 0) or 0),
        "today": int(daily.get(today_str(), 0) or 0),
        "unique_ips": len(unique_ips),
        "daily": daily_list[:60],
        "recent": recent,
        "visitors": unique_recent[:200],
    }


def normalize_domain(value):
    d = (value or "").strip().lower().strip(".")
    if d.startswith("www."):
        d = d[4:]
    if not re.match(r"^[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?(\.[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?)+$", d):
        raise ApiError(400, "域名格式不正确")
    return d


def is_disposable_email(email, custom_domains=None):
    try:
        domain = email.rsplit("@", 1)[1].lower().strip(".")
    except Exception:
        return True
    if domain in ("localhost",) or domain.endswith(".local"):
        return True
    blocked = set(DISPOSABLE_DOMAINS)
    if custom_domains:
        blocked.update(d.lower().strip(".") for d in custom_domains if d)
    parts = domain.split(".")
    for i in range(len(parts) - 1):
        if ".".join(parts[i:]) in blocked:
            return True
    for kw in DISPOSABLE_KEYWORDS:
        if kw in domain:
            return True
    return False


EMAIL_RE = re.compile(r"^[A-Za-z0-9.!#$%&'*+/=?^_`{|}~-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+$")
USERNAME_RE = re.compile(r"^[A-Za-z0-9_\u4e00-\u9fff]{2,20}$")


def validate_username(username):
    u = (username or "").strip()
    if not USERNAME_RE.match(u):
        raise ApiError(400, "用户名需为 2-20 位，只能包含中文、字母、数字、下划线")
    return u


def validate_email(email, config, check_disposable=True):
    e = (email or "").strip().lower()
    if len(e) > 254 or not EMAIL_RE.match(e) or ".." in e:
        raise ApiError(400, "邮箱格式不正确")
    domain = e.rsplit("@", 1)[1]
    if any(not part or len(part) > 63 for part in domain.split(".")):
        raise ApiError(400, "邮箱格式不正确")
    if check_disposable and is_disposable_email(e, config.get("custom_blocked_domains")):
        raise ApiError(400, "不支持临时邮箱 / 一次性邮箱注册，请使用常用邮箱")
    return e


def validate_password(password):
    pw = password or ""
    if len(pw) < 8 or len(pw) > 128:
        raise ApiError(400, "密码长度需为 8-128 位")
    if not re.search(r"[A-Za-z]", pw) or not re.search(r"\d", pw):
        raise ApiError(400, "密码需同时包含字母和数字")
    return pw


def find_account_by_login(store, login):
    key = (login or "").strip().lower()
    for a in store["accounts"].values():
        if a.get("username", "").lower() == key or a.get("email", "").lower() == key:
            return a
    return None


def account_public(a):
    return {
        "id": a.get("id", ""),
        "username": a.get("username", ""),
        "email": a.get("email", ""),
        "verified": bool(a.get("verified")),
        "status": a.get("status", "active"),
        "created_at": a.get("created_at", ""),
        "updated_at": a.get("updated_at", ""),
        "register_ip": a.get("register_ip", ""),
        "last_login": a.get("last_login", ""),
        "last_login_ip": a.get("last_login_ip", ""),
        "login_count": int(a.get("login_count", 0) or 0),
        "login_history": list((a.get("login_history") or [])[-20:]),
    }


def sender_public(s):
    out = {k: v for k, v in s.items() if k != "password"}
    out["has_password"] = bool(s.get("password"))
    out.setdefault("mode", "smtp")
    return out


def _host_name(value):
    value = (value or "").strip().lower()
    if value.startswith("["):
        return value.split("]", 1)[0].lstrip("[")
    if value.count(":") == 1:
        return value.split(":", 1)[0]
    return value


def client_ip(handler):
    raw = handler.client_address[0] if handler.client_address else ""
    if raw.startswith("::ffff:"):
        raw = raw[7:]
    # 本机内网穿透（cloudflared / SSH 隧道）连接来自回环地址，不能直接当成
    # 局域网管理员；只有“本机直连 + 回环 Host + 无代理头”才算本机。
    if raw in ("127.0.0.1", "::1") and getattr(handler, "headers", None):
        h = handler.headers
        host = _host_name(h.get("Host"))
        cf_ip = (h.get("CF-Connecting-IP") or "").strip()
        cf_ray = (h.get("CF-Ray") or "").strip()
        xff = h.get("X-Forwarded-For") or ""
        xreal = (h.get("X-Real-IP") or "").strip()
        forwarded = (h.get("Forwarded") or "").strip()
        via = (h.get("Via") or "").strip()
        xfp = (h.get("X-Forwarded-Proto") or "").strip()
        proxy_present = bool(cf_ip or cf_ray or xff or xreal or forwarded or via or xfp)
        local_host = host in ("127.0.0.1", "localhost", "::1")
        if local_host and not proxy_present:
            ip = raw
        else:
            ip = ""
            # Cloudflare 官方隧道会覆盖 CF 头，可信任其真实客户端 IP。
            if host.endswith(".trycloudflare.com") and (cf_ip or cf_ray):
                if cf_ip:
                    ip = cf_ip
                elif xff:
                    ip = xff.split(",")[0].strip()
            elif xreal:
                ip = xreal
            elif xff:
                # 取最后一跳（由隧道代理写入的真实来源），防止客户端伪造首项。
                ip = xff.split(",")[-1].strip()
            elif forwarded:
                first = forwarded.split(",", 1)[0]
                for part in first.split(";"):
                    if part.strip().lower().startswith("for="):
                        ip = part.split("=", 1)[1].strip().strip('"')
                        break
            # 非 Cloudflare 隧道或无法解析来源，一律按公网处理（拒绝管理后台）。
            if not ip or is_lan_ip(ip):
                ip = "1.1.1.1"
    else:
        ip = raw
    if ip.startswith("::ffff:"):
        ip = ip[7:]
    return ip


def is_lan_ip(ip):
    if not ip:
        return False
    try:
        addr = ipaddress.ip_address(ip.split("%")[0])
    except ValueError:
        return False
    return bool(addr.is_loopback or addr.is_private or addr.is_link_local)


def is_lan_client(handler):
    return is_lan_ip(client_ip(handler))


def is_admin_path(path):
    return path in ("/admin", "/admin.html") or path.startswith("/api/admin/")


def json_reply(handler, status, payload, extra_headers=None):
    body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
    handler._reply(status, body, "application/json; charset=utf-8", extra_headers)


def html_403():
    return ("<!doctype html><html lang='zh-CN'><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>管理后台仅限同一局域网访问</title>"
            "<body style='font:16px/1.8 -apple-system,sans-serif;padding:32px;background:#0B0E14;color:#E6E9EF'>"
            "<h2>管理后台仅限同一局域网访问</h2><p>账号注册与登录页面对所有用户开放；管理后台只允许在同一个局域网内打开（例如 192.168.x.x）。</p>"
            "<p><a style='color:#35D0A5' href='/'>返回首页</a></p></body></html>")


def get_cookie(handler, name):
    raw = handler.headers.get("Cookie") or ""
    if not raw:
        return ""
    try:
        jar = SimpleCookie()
        jar.load(raw)
        morsel = jar.get(name)
        return morsel.value if morsel else ""
    except Exception:
        return ""


def session_cookie(name, token, max_age):
    return "%s=%s; Path=/; HttpOnly; SameSite=Lax; Max-Age=%d" % (name, token, int(max_age))


def clear_cookie(name):
    return "%s=; Path=/; HttpOnly; SameSite=Lax; Max-Age=0" % name


def same_origin_ok(handler):
    origin = handler.headers.get("Origin")
    if not origin:
        return True
    try:
        o = urlsplit(origin)
        host = (handler.headers.get("Host") or "").lower()
        return o.netloc.lower() == host
    except Exception:
        return False


def read_json_body(raw):
    if not raw:
        return {}
    if len(raw) > 65536:
        raise ApiError(413, "请求内容过大")
    try:
        data = json.loads(raw.decode("utf-8"))
    except Exception:
        raise ApiError(400, "请求格式不正确")
    if not isinstance(data, dict):
        raise ApiError(400, "请求格式不正确")
    return data


def prune_rate(store, key, window=3600):
    now = time.time()
    arr = store["rate"].get(key, [])
    arr = [t for t in arr if now - t < window]
    if arr:
        store["rate"][key] = arr
    else:
        store["rate"].pop(key, None)
    return arr


def check_send_rate(store, email, ip):
    now = time.time()
    for key, limit in (("email:" + email, EMAIL_HOURLY_LIMIT), ("ip:" + ip, IP_HOURLY_LIMIT)):
        arr = prune_rate(store, key)
        if key.startswith("email:") and arr:
            wait = int(SEND_COOLDOWN - (now - arr[-1]))
            if wait > 0:
                raise ApiError(429, "发送太频繁，请 %d 秒后再试" % (wait + 1))
        if len(arr) >= limit:
            raise ApiError(429, "请求次数过多，请稍后再试")


def mark_send_rate(store, email, ip):
    now = time.time()
    for key in ("email:" + email, "ip:" + ip):
        arr = prune_rate(store, key)
        arr.append(now)
        store["rate"][key] = arr


def new_session(store, account_id, handler, max_age=7 * 24 * 3600):
    now = time.time()
    store["sessions"] = {k: v for k, v in store["sessions"].items() if v.get("expires_at", 0) > now}
    token = secrets.token_urlsafe(32)
    store["sessions"][token] = {
        "account_id": account_id,
        "created_at": now_iso(),
        "expires_at": now + max_age,
        "ip": client_ip(handler),
        "ua": (handler.headers.get("User-Agent") or "")[:200],
    }
    return token


def new_admin_session(store, handler, max_age=12 * 3600):
    now = time.time()
    store["admin_sessions"] = {k: v for k, v in store["admin_sessions"].items() if v.get("expires_at", 0) > now}
    token = secrets.token_urlsafe(32)
    store["admin_sessions"][token] = {"created_at": now_iso(), "expires_at": now + max_age, "ip": client_ip(handler)}
    return token


def current_account(store, handler):
    token = get_cookie(handler, USER_COOKIE)
    if not token:
        return None
    rec = store["sessions"].get(token)
    if not rec:
        return None
    if rec.get("expires_at", 0) <= time.time():
        store["sessions"].pop(token, None)
        save_store()
        return None
    acct = store["accounts"].get(rec.get("account_id"))
    if not acct or acct.get("status") != "active":
        return None
    return acct


def require_account(store, handler):
    acct = current_account(store, handler)
    if not acct:
        raise ApiError(401, "请先登录")
    return acct


def current_admin(store, handler):
    token = get_cookie(handler, ADMIN_COOKIE)
    if not token:
        return None
    rec = store["admin_sessions"].get(token)
    if not rec:
        return None
    if rec.get("expires_at", 0) <= time.time():
        store["admin_sessions"].pop(token, None)
        save_store()
        return None
    return rec


def require_admin(store, handler):
    if not current_admin(store, handler):
        raise ApiError(401, "请先登录管理后台")
    return True


def revoke_account_sessions(store, account_id):
    doomed = [k for k, v in store["sessions"].items() if v.get("account_id") == account_id]
    for k in doomed:
        store["sessions"].pop(k, None)
    return len(doomed)


def reset_smtp_daily_if_needed(config):
    today = today_str()
    for s in config.get("smtp_senders", []):
        if s.get("sent_date") != today:
            s["sent_date"] = today
            s["sent_today"] = 0


def active_smtp_senders(config):
    reset_smtp_daily_if_needed(config)
    return [s for s in config.get("smtp_senders", []) if s.get("active")]


def deliver_code(store, config, to_email, code):
    """返回 {mode, sender}; 本地模式不真正外发，SMTP 模式轮换发信邮箱。"""
    smtp_senders = active_smtp_senders(config)
    subject = "【WJZOS】注册验证码"
    body = ("你好，\n\n你正在注册 WJZOS 局域网账号，验证码是：%s\n\n"
            "验证码 10 分钟内有效，请勿转发给他人。如不是本人操作，请忽略本邮件。\n\n— WJZOS 账号门户\n" % code)
    if not smtp_senders:
        locals_ = [s for s in config.get("local_senders", []) if s.get("active")]
        if not locals_:
            raise ApiError(503, "暂无可用发信邮箱，请在管理后台启用或添加发信邮箱")
        idx = int(config.get("local_rr", 0)) % len(locals_)
        sender = locals_[idx]
        config["local_rr"] = (idx + 1) % max(1, len(locals_))
        return {"mode": "local", "sender": sender, "subject": subject, "body": body}

    today = today_str()
    if config.get("global_sent_date") != today:
        config["global_sent_date"] = today
        config["global_sent_today"] = 0
    global_limit = max(1, int(config.get("global_daily_limit") or 280))
    if int(config.get("global_sent_today", 0) or 0) >= global_limit:
        raise ApiError(503, "今日注册验证码发送额度已用完，请明天再试")

    candidates = [s for s in smtp_senders if int(s.get("sent_today", 0) or 0) < int(s.get("daily_limit", 100) or 100)]
    if not candidates:
        raise ApiError(503, "发信邮箱今日额度已用完，请联系管理员")
    candidates.sort(key=lambda s: (int(s.get("sent_today", 0) or 0), s.get("last_used_at") or ""))
    last_err = ""
    for sender in candidates:
        try:
            msg = EmailMessage()
            msg["Subject"] = subject
            msg["From"] = formataddr((sender.get("name") or "WJZOS", sender.get("email")))
            msg["To"] = to_email
            msg.set_content(body)
            host = sender.get("host", "").strip()
            port = int(sender.get("port") or 465)
            security = (sender.get("security") or "ssl").lower()
            if not host:
                raise RuntimeError("SMTP 主机为空")
            if security == "ssl":
                smtp = smtplib.SMTP_SSL(host, port, timeout=20)
            else:
                smtp = smtplib.SMTP(host, port, timeout=20)
                smtp.ehlo()
                if security == "starttls":
                    smtp.starttls()
                    smtp.ehlo()
            try:
                if sender.get("username"):
                    smtp.login(sender.get("username"), sender.get("password") or "")
                smtp.send_message(msg)
            finally:
                try:
                    smtp.quit()
                except Exception:
                    pass
            sender["sent_today"] = int(sender.get("sent_today", 0) or 0) + 1
            sender["sent_date"] = today_str()
            sender["last_used_at"] = now_iso()
            sender["last_error"] = ""
            config["global_sent_date"] = today_str()
            config["global_sent_today"] = int(config.get("global_sent_today", 0) or 0) + 1
            return {"mode": "smtp", "sender": sender, "subject": subject, "body": body}
        except Exception as e:
            last_err = str(e)[:180]
            sender["last_error"] = last_err
            continue
    raise ApiError(502, "验证码邮件发送失败，请联系管理员检查发信邮箱（%s）" % (last_err or "未知错误"))


def append_outbox(store, entry):
    store["outbox"].append(entry)
    if len(store["outbox"]) > 200:
        store["outbox"] = store["outbox"][-200:]


def build_csv(accounts):
    out = io.StringIO()
    out.write("\ufeff")
    w = csv.writer(out)
    w.writerow(["id", "用户名", "邮箱", "状态", "邮箱已验证", "注册时间", "注册IP", "最近登录", "最近登录IP", "登录次数", "更新时间"])
    for a in sorted(accounts, key=lambda x: x.get("created_at", ""), reverse=True):
        w.writerow([a.get("id", ""), a.get("username", ""), a.get("email", ""),
                    a.get("status", "active"), "是" if a.get("verified") else "否",
                    a.get("created_at", ""), a.get("register_ip", ""),
                    a.get("last_login", ""), a.get("last_login_ip", ""),
                    int(a.get("login_count", 0) or 0), a.get("updated_at", "")])
    return out.getvalue().encode("utf-8")


def overview_payload(store, config):
    accounts = sorted(store["accounts"].values(), key=lambda a: a.get("created_at", ""), reverse=True)
    today = today_str()
    stats = {
        "total": len(accounts),
        "verified": sum(1 for a in accounts if a.get("verified")),
        "disabled": sum(1 for a in accounts if a.get("status") != "active"),
        "today_registered": sum(1 for a in accounts if a.get("created_at", "").startswith(today)),
    }
    active_smtp = active_smtp_senders(config)
    local_mode = len(active_smtp) == 0
    # 清理过期 pending codes 展示
    now = time.time()
    pending = []
    for email, rec in store["pending_codes"].items():
        if rec.get("expires_at", 0) > now:
            pending.append({"email": email, "sent_at": rec.get("sent_at", ""), "expires_at": rec.get("expires_at", 0),
                            "expires_in": max(0, int(rec["expires_at"] - now))})
    pending.sort(key=lambda x: x["sent_at"], reverse=True)
    return {
        "ok": True,
        "accounts": [account_public(a) for a in accounts],
        "stats": stats,
        "local_senders": config.get("local_senders", []),
        "smtp_senders": [sender_public(s) for s in config.get("smtp_senders", [])],
        "local_mode": local_mode,
        "outbox": list(reversed(store["outbox"][-80:])),
        "audit": list(reversed(store["audit"][-120:])),
        "pending": pending[:20],
        "blocklist": {
            "custom": sorted(config.get("custom_blocked_domains", [])),
            "default_count": len(DISPOSABLE_DOMAINS),
            "defaults": sorted(DISPOSABLE_DOMAINS),
        },
        "admin_uses_default_password": verify_password(DEFAULT_ADMIN_PASSWORD, config.get("admin_password_hash", "")),
        "visits": site_visits_payload(store),
        "server_time": now_iso(),
    }


def inject_local_nav(html):
    """给局域网服务的官网页面注入账号入口；公网 GitHub Pages 页面不受影响。"""
    if 'href="register.html"' in html:
        return html
    links = ('<a href="register.html">注册帐号</a>'
             '<a href="account.html">登录 / 我的账号</a>'
             '<a href="admin.html">管理</a>')
    idx = html.find("</nav>")
    if idx < 0:
        return html
    return html[:idx] + links + html[idx:]


# ---------------------------------------------------------------------------
# GET 路由
# ---------------------------------------------------------------------------
def handle_get(handler, path, query):
    is_portal = path in PAGE_MAP or path.startswith("/api/account/") or path.startswith("/api/admin/")
    if not is_portal:
        return False
    if is_admin_path(path) and not is_lan_client(handler):
        if path.startswith("/api/"):
            json_reply(handler, 403, {"ok": False, "error": "管理后台仅同一局域网可访问"})
        else:
            handler._reply(403, html_403().encode("utf-8"), "text/html; charset=utf-8")
        return True
    try:
        with _LOCK:
            store, config = _ensure_loaded()
            if path in PAGE_MAP:
                fn = os.path.join(SITE, PAGE_MAP[path])
                if not os.path.isfile(fn):
                    handler._reply(404, b"page not found", "text/plain; charset=utf-8")
                else:
                    handler._send_file(fn)
                return True
            if path == "/api/account/me":
                acct = current_account(store, handler)
                json_reply(handler, 200, {
                    "ok": True,
                    "authenticated": bool(acct),
                    "user": account_public(acct) if acct else None,
                    "local_mode": len(active_smtp_senders(config)) == 0,
                })
                return True
            if path == "/api/admin/session":
                authed = bool(current_admin(store, handler))
                json_reply(handler, 200, {
                    "ok": True,
                    "authenticated": authed,
                    "local_mode": len(active_smtp_senders(config)) == 0,
                })
                return True
            if path == "/api/admin/export":
                require_admin(store, handler)
                data = build_csv(store["accounts"].values())
                handler._reply(200, data, "text/csv; charset=utf-8", {
                    "Content-Disposition": 'attachment; filename="wjzos-accounts.csv"',
                })
                return True
            if path == "/api/admin/overview":
                require_admin(store, handler)
                json_reply(handler, 200, overview_payload(store, config))
                return True
            raise ApiError(404, "接口不存在")
    except ApiError as e:
        json_reply(handler, e.status, {"ok": False, "error": e.message})
        return True
    except Exception as e:
        json_reply(handler, 500, {"ok": False, "error": "服务器内部错误：" + str(e)[:120]})
        return True


# ---------------------------------------------------------------------------
# POST 路由
# ---------------------------------------------------------------------------
def handle_post(handler, path, raw):
    is_portal = path.startswith("/api/account/") or path.startswith("/api/admin/")
    if not is_portal:
        return False
    if is_admin_path(path) and not is_lan_client(handler):
        json_reply(handler, 403, {"ok": False, "error": "管理后台仅同一局域网可访问"})
        return True
    if not same_origin_ok(handler):
        json_reply(handler, 403, {"ok": False, "error": "请求来源不合法"})
        return True
    try:
        body = read_json_body(raw)
        with _LOCK:
            store, config = _ensure_loaded()
            dispatch_post(handler, path, body, store, config)
    except ApiError as e:
        json_reply(handler, e.status, {"ok": False, "error": e.message})
    except Exception as e:
        json_reply(handler, 500, {"ok": False, "error": "服务器内部错误：" + str(e)[:120]})
    return True


def dispatch_post(handler, path, body, store, config):
    ip = client_ip(handler)
    # ---------------- 用户接口 ----------------
    if path == "/api/account/send-code":
        email = validate_email(body.get("email"), config, check_disposable=True)
        if any(a.get("email", "").lower() == email for a in store["accounts"].values()):
            raise ApiError(409, "该邮箱已注册，请直接登录")
        if not is_lan_client(handler) and not active_smtp_senders(config):
            raise ApiError(503, "发信邮箱尚未配置，暂时无法注册，请联系管理员")
        check_send_rate(store, email, ip)
        code = "%06d" % secrets.randbelow(1000000)
        sender_info = deliver_code(store, config, email, code)
        salt = secrets.token_hex(8)
        expires_at = time.time() + CODE_TTL
        store["pending_codes"][email] = {
            "salt": salt, "code_hash": hash_code(code, salt),
            "expires_at": expires_at, "attempts": 0,
            "sent_at": now_iso(), "sender": sender_info["sender"].get("email", ""),
            "mode": sender_info["mode"],
        }
        # 清理该邮箱过期/旧的其它状态
        append_outbox(store, {
            "id": secrets.token_hex(6),
            "to": email,
            "from": sender_info["sender"].get("email", ""),
            "sender_name": sender_info["sender"].get("name", ""),
            "subject": sender_info["subject"],
            "code": code if sender_info["mode"] == "local" else "",
            "mode": sender_info["mode"],
            "status": "captured" if sender_info["mode"] == "local" else "sent",
            "created_at": now_iso(),
            "expires_at": expires_at,
        })
        mark_send_rate(store, email, ip)
        add_audit(store, email, "send_code", "发送邮箱验证码（%s）" % ("本地临时邮箱" if sender_info["mode"] == "local" else "SMTP"))
        save_store()
        save_config()
        resp = {
            "ok": True,
            "mode": sender_info["mode"],
            "sender": sender_info["sender"].get("email", ""),
            "cooldown": SEND_COOLDOWN,
            "expires_in": CODE_TTL,
            "message": ("验证码已发送到邮箱，请查收（10 分钟内有效）" if sender_info["mode"] == "smtp"
                        else "本地测试模式：验证码已生成，请在管理后台的本地收件箱查看"),
        }
        if sender_info["mode"] == "local":
            resp["dev_code"] = code
        json_reply(handler, 200, resp)
        return

    if path == "/api/account/register":
        username = validate_username(body.get("username"))
        email = validate_email(body.get("email"), config, check_disposable=True)
        password = validate_password(body.get("password"))
        code = str(body.get("code") or "").strip()
        if not re.match(r"^\d{6}$", code):
            raise ApiError(400, "请输入 6 位数字验证码")
        pending = store["pending_codes"].get(email)
        if not pending:
            raise ApiError(400, "请先获取验证码")
        if pending.get("mode") == "local" and not is_lan_client(handler):
            raise ApiError(503, "公网注册需要真实邮箱验证码，请联系管理员配置发信邮箱")
        if time.time() > pending.get("expires_at", 0):
            store["pending_codes"].pop(email, None)
            save_store()
            raise ApiError(400, "验证码已过期，请重新获取")
        if pending.get("attempts", 0) >= MAX_CODE_ATTEMPTS:
            store["pending_codes"].pop(email, None)
            save_store()
            raise ApiError(400, "验证码错误次数过多，请重新获取")
        if not hmac.compare_digest(pending.get("code_hash", ""), hash_code(code, pending.get("salt", ""))):
            pending["attempts"] = int(pending.get("attempts", 0)) + 1
            save_store()
            raise ApiError(400, "验证码不正确")
        # 唯一性
        if any(a.get("username", "").lower() == username.lower() for a in store["accounts"].values()):
            raise ApiError(409, "用户名已被占用")
        if any(a.get("email", "").lower() == email.lower() for a in store["accounts"].values()):
            raise ApiError(409, "该邮箱已注册")
        aid = secrets.token_hex(8)
        now = now_iso()
        acct = {
            "id": aid, "username": username, "email": email,
            "password_hash": hash_password(password),
            "verified": True, "status": "active",
            "created_at": now, "updated_at": now,
            "register_ip": ip,
            "last_login": now, "last_login_ip": ip,
            "login_count": 1, "login_history": [{"at": now, "ip": ip}],
        }
        store["accounts"][aid] = acct
        store["pending_codes"].pop(email, None)
        token = new_session(store, aid, handler)
        add_audit(store, email, "register", "新账号注册：%s <%s>（IP %s）" % (username, email, ip))
        save_store()
        json_reply(handler, 200, {"ok": True, "user": account_public(acct), "message": "注册成功"},
                   {"Set-Cookie": session_cookie(USER_COOKIE, token, 7 * 24 * 3600)})
        return

    if path == "/api/account/login":
        login = (body.get("login") or "").strip()
        password = body.get("password") or ""
        if not login or not password:
            raise ApiError(400, "请输入账号和密码")
        fail_key = "login-fail:" + ip
        fails = prune_rate(store, fail_key, window=900)
        if len(fails) >= 10:
            raise ApiError(429, "登录失败次数过多，请 15 分钟后再试")
        acct = find_account_by_login(store, login)
        if not acct or not verify_password(password, acct.get("password_hash", "")):
            fails.append(time.time())
            store["rate"][fail_key] = fails
            save_store()
            raise ApiError(401, "账号或密码不正确")
        if acct.get("status") != "active":
            raise ApiError(403, "账号已被停用，请联系管理员")
        store["rate"].pop(fail_key, None)
        login_now = now_iso()
        acct["last_login"] = login_now
        acct["last_login_ip"] = ip
        acct["login_count"] = int(acct.get("login_count", 0) or 0) + 1
        hist = acct.setdefault("login_history", [])
        hist.append({"at": login_now, "ip": ip})
        if len(hist) > 100:
            acct["login_history"] = hist[-100:]
        token = new_session(store, acct["id"], handler)
        add_audit(store, acct.get("email", ""), "login", "账号登录：%s（IP %s）" % (acct.get("username", ""), ip))
        save_store()
        json_reply(handler, 200, {"ok": True, "user": account_public(acct)},
                   {"Set-Cookie": session_cookie(USER_COOKIE, token, 7 * 24 * 3600)})
        return

    if path == "/api/account/logout":
        token = get_cookie(handler, USER_COOKIE)
        if token:
            rec = store["sessions"].pop(token, None)
            if rec:
                add_audit(store, rec.get("account_id", ""), "logout", "账号退出登录")
            save_store()
        json_reply(handler, 200, {"ok": True}, {"Set-Cookie": clear_cookie(USER_COOKIE)})
        return

    if path == "/api/account/change-password":
        acct = require_account(store, handler)
        old_pw = body.get("old_password") or ""
        new_pw = validate_password(body.get("new_password") or "")
        if not verify_password(old_pw, acct.get("password_hash", "")):
            raise ApiError(400, "原密码不正确")
        if old_pw == new_pw:
            raise ApiError(400, "新密码不能与原密码相同")
        acct["password_hash"] = hash_password(new_pw)
        acct["updated_at"] = now_iso()
        revoke_account_sessions(store, acct["id"])
        token = new_session(store, acct["id"], handler)
        add_audit(store, acct.get("email", ""), "change_password", "用户修改密码：%s" % acct.get("username", ""))
        save_store()
        json_reply(handler, 200, {"ok": True, "message": "密码已修改"},
                   {"Set-Cookie": session_cookie(USER_COOKIE, token, 7 * 24 * 3600)})
        return

    if path == "/api/account/update-profile":
        acct = require_account(store, handler)
        new_username = validate_username(body.get("username") or acct.get("username", ""))
        new_email = validate_email(body.get("email") or acct.get("email", ""), config, check_disposable=True)
        changed = []
        if new_username != acct.get("username", ""):
            if any(a.get("id") != acct.get("id") and a.get("username", "").lower() == new_username.lower()
                   for a in store["accounts"].values()):
                raise ApiError(409, "用户名已被占用")
            acct["username"] = new_username
            changed.append("用户名")
        if new_email != acct.get("email", "").lower():
            if any(a.get("id") != acct.get("id") and a.get("email", "").lower() == new_email
                   for a in store["accounts"].values()):
                raise ApiError(409, "该邮箱已被其他账号使用")
            code = str(body.get("code") or "").strip()
            if not re.match(r"^\d{6}$", code):
                raise ApiError(400, "更换邮箱需要新邮箱的 6 位验证码")
            pending = store["pending_codes"].get(new_email)
            if not pending:
                raise ApiError(400, "请先向新邮箱发送验证码")
            if time.time() > pending.get("expires_at", 0):
                store["pending_codes"].pop(new_email, None)
                save_store()
                raise ApiError(400, "验证码已过期，请重新获取")
            if pending.get("attempts", 0) >= MAX_CODE_ATTEMPTS:
                store["pending_codes"].pop(new_email, None)
                save_store()
                raise ApiError(400, "验证码错误次数过多，请重新获取")
            if not hmac.compare_digest(pending.get("code_hash", ""), hash_code(code, pending.get("salt", ""))):
                pending["attempts"] = int(pending.get("attempts", 0)) + 1
                save_store()
                raise ApiError(400, "验证码不正确")
            store["pending_codes"].pop(new_email, None)
            acct["email"] = new_email
            acct["verified"] = True
            changed.append("邮箱")
        if not changed:
            json_reply(handler, 200, {"ok": True, "user": account_public(acct), "message": "没有需要修改的内容"})
            return
        acct["updated_at"] = now_iso()
        add_audit(store, acct.get("email", ""), "update_profile", "用户修改%s：%s" % ("、".join(changed), acct.get("username", "")))
        save_store()
        json_reply(handler, 200, {"ok": True, "user": account_public(acct), "message": "已更新" + "、".join(changed)})
        return

    if path == "/api/account/delete":
        acct = require_account(store, handler)
        pw = body.get("password") or ""
        if not verify_password(pw, acct.get("password_hash", "")):
            raise ApiError(400, "密码不正确，无法注销账号")
        aid = acct.get("id", "")
        email = acct.get("email", "")
        store["accounts"].pop(aid, None)
        store["pending_codes"].pop(email, None)
        revoke_account_sessions(store, aid)
        add_audit(store, email, "self_delete", "用户注销自己的账号：%s" % acct.get("username", ""))
        save_store()
        json_reply(handler, 200, {"ok": True, "message": "账号已注销"},
                   {"Set-Cookie": clear_cookie(USER_COOKIE)})
        return

    # ---------------- 管理员接口 ----------------
    if path == "/api/admin/login":
        fail_key = "admin-fail:" + ip
        fails = prune_rate(store, fail_key, window=900)
        if len(fails) >= 10:
            raise ApiError(429, "尝试次数过多，请稍后再试")
        pw = body.get("password") or ""
        if not verify_password(pw, config.get("admin_password_hash", "")):
            fails.append(time.time())
            store["rate"][fail_key] = fails
            save_store()
            raise ApiError(401, "管理员密码不正确")
        store["rate"].pop(fail_key, None)
        token = new_admin_session(store, handler)
        add_audit(store, "admin", "admin_login", "管理员登录（%s）" % ip)
        save_store()
        json_reply(handler, 200, {"ok": True}, {"Set-Cookie": session_cookie(ADMIN_COOKIE, token, 12 * 3600)})
        return

    if path == "/api/admin/logout":
        token = get_cookie(handler, ADMIN_COOKIE)
        if token:
            store["admin_sessions"].pop(token, None)
            save_store()
        json_reply(handler, 200, {"ok": True}, {"Set-Cookie": clear_cookie(ADMIN_COOKIE)})
        return

    # 以下全部要求管理员登录
    require_admin(store, handler)

    if path == "/api/admin/password":
        old_pw = body.get("old_password") or ""
        new_pw = body.get("new_password") or ""
        if not verify_password(old_pw, config.get("admin_password_hash", "")):
            raise ApiError(400, "原管理员密码不正确")
        validate_password(new_pw)
        config["admin_password_hash"] = hash_password(new_pw)
        store["admin_sessions"] = {}
        add_audit(store, "admin", "admin_password", "修改管理员密码")
        save_config()
        save_store()
        json_reply(handler, 200, {"ok": True, "message": "管理员密码已修改，请重新登录"},
                   {"Set-Cookie": clear_cookie(ADMIN_COOKIE)})
        return

    if path == "/api/admin/account":
        admin_account_action(body, store, config, client_ip(handler))
        save_store()
        json_reply(handler, 200, {"ok": True})
        return

    if path == "/api/admin/sender":
        admin_sender_action(handler, body, store, config)
        save_store()
        save_config()
        json_reply(handler, 200, {"ok": True})
        return

    if path == "/api/admin/blocklist":
        action = (body.get("action") or "").strip()
        domain = normalize_domain(body.get("domain") or "")
        custom = config.setdefault("custom_blocked_domains", [])
        if action == "add":
            if domain not in custom:
                custom.append(domain)
                custom.sort()
                add_audit(store, "admin", "blocklist_add", "添加临时邮箱拦截域名：" + domain)
        elif action == "remove":
            if domain in custom:
                custom.remove(domain)
                add_audit(store, "admin", "blocklist_remove", "移除拦截域名：" + domain)
            else:
                raise ApiError(404, "自定义名单里没有这个域名")
        else:
            raise ApiError(400, "未知操作")
        json_reply(handler, 200, {"ok": True, "custom": sorted(custom)})
        return

    raise ApiError(404, "接口不存在")


def admin_account_action(body, store, config, admin_ip=""):
    action = (body.get("action") or "").strip()
    accounts = store["accounts"]
    if action == "create":
        username = validate_username(body.get("username"))
        email = validate_email(body.get("email"), config, check_disposable=True)
        password = validate_password(body.get("password") or "")
        if any(a.get("username", "").lower() == username.lower() for a in accounts.values()):
            raise ApiError(409, "用户名已被占用")
        if any(a.get("email", "").lower() == email.lower() for a in accounts.values()):
            raise ApiError(409, "该邮箱已存在")
        aid = secrets.token_hex(8)
        now = now_iso()
        accounts[aid] = {
            "id": aid, "username": username, "email": email,
            "password_hash": hash_password(password),
            "verified": bool(body.get("verified", True)), "status": "active",
            "created_at": now, "updated_at": now,
            "register_ip": admin_ip or "admin",
            "last_login": "", "last_login_ip": "",
            "login_count": 0, "login_history": [],
        }
        add_audit(store, "admin", "account_create", "新增账号：%s <%s>（管理员 IP %s）" % (username, email, admin_ip or "unknown"))
        return

    aid = (body.get("id") or "").strip()
    acct = accounts.get(aid)
    if not acct:
        raise ApiError(404, "账号不存在")

    if action == "update":
        username = validate_username(body.get("username"))
        email = validate_email(body.get("email"), config, check_disposable=True)
        if any(a["id"] != aid and a.get("username", "").lower() == username.lower() for a in accounts.values()):
            raise ApiError(409, "用户名已被占用")
        if any(a["id"] != aid and a.get("email", "").lower() == email.lower() for a in accounts.values()):
            raise ApiError(409, "该邮箱已被其他账号使用")
        old = "%s <%s>" % (acct.get("username"), acct.get("email"))
        acct["username"] = username
        acct["email"] = email
        acct["updated_at"] = now_iso()
        add_audit(store, "admin", "account_update", "修改账号资料：%s -> %s <%s>" % (old, username, email))
    elif action == "reset_password":
        new_pw = validate_password(body.get("new_password") or "")
        acct["password_hash"] = hash_password(new_pw)
        acct["updated_at"] = now_iso()
        revoke_account_sessions(store, aid)
        add_audit(store, "admin", "account_reset_password", "重置密码：%s" % acct.get("username"))
    elif action == "set_status":
        status = (body.get("status") or "").strip()
        if status not in ("active", "disabled"):
            raise ApiError(400, "状态不正确")
        acct["status"] = status
        acct["updated_at"] = now_iso()
        if status == "disabled":
            revoke_account_sessions(store, aid)
        add_audit(store, "admin", "account_set_status", "%s账号：%s" % ("停用" if status == "disabled" else "启用", acct.get("username")))
    elif action == "set_verified":
        acct["verified"] = bool(body.get("verified"))
        acct["updated_at"] = now_iso()
        add_audit(store, "admin", "account_set_verified", "设置邮箱验证为 %s：%s" % ("已验证" if acct["verified"] else "未验证", acct.get("username")))
    elif action == "revoke_sessions":
        n = revoke_account_sessions(store, aid)
        add_audit(store, "admin", "account_revoke_sessions", "强制下线 %s（%d 个会话）" % (acct.get("username"), n))
    elif action == "delete":
        accounts.pop(aid, None)
        revoke_account_sessions(store, aid)
        # 清掉与该邮箱相关的待验证码
        store["pending_codes"].pop(acct.get("email", "").lower(), None)
        add_audit(store, "admin", "account_delete", "注销账号：%s <%s>" % (acct.get("username"), acct.get("email")))
    else:
        raise ApiError(400, "未知操作")


def admin_sender_action(handler, body, store, config):
    action = (body.get("action") or "").strip()
    sid = (body.get("id") or "").strip()
    smtp_list = config.setdefault("smtp_senders", [])
    local_list = config.setdefault("local_senders", [])

    def find_sender():
        for s in local_list:
            if s.get("id") == sid:
                return s, "local"
        for s in smtp_list:
            if s.get("id") == sid:
                return s, "smtp"
        raise ApiError(404, "发信邮箱不存在")

    if action == "add":
        email = validate_email(body.get("email"), config, check_disposable=False)
        host = (body.get("host") or "").strip()
        if not host:
            raise ApiError(400, "请填写 SMTP 主机")
        try:
            port = int(body.get("port") or 465)
        except ValueError:
            raise ApiError(400, "端口不正确")
        if not (1 <= port <= 65535):
            raise ApiError(400, "端口不正确")
        security = (body.get("security") or "ssl").lower()
        if security not in ("ssl", "starttls", "none"):
            raise ApiError(400, "加密方式不正确")
        try:
            daily_limit = max(1, min(10000, int(body.get("daily_limit") or 100)))
        except ValueError:
            raise ApiError(400, "每日上限不正确")
        item = {
            "id": "smtp-" + secrets.token_hex(4),
            "mode": "smtp",
            "name": (body.get("name") or "SMTP 邮箱").strip()[:40],
            "email": email,
            "host": host[:200],
            "port": port,
            "security": security,
            "username": (body.get("username") or email).strip()[:200],
            "password": body.get("password") or "",
            "daily_limit": daily_limit,
            "sent_today": 0,
            "sent_date": today_str(),
            "active": True,
            "last_used_at": "",
            "last_error": "",
        }
        if not item["password"]:
            raise ApiError(400, "请填写邮箱 SMTP 授权码 / 密码")
        smtp_list.append(item)
        add_audit(store, "admin", "sender_add", "新增 SMTP 发信邮箱：%s" % email)
        return

    if action == "reset_quota":
        sender, _ = find_sender()
        sender["sent_today"] = 0
        sender["sent_date"] = today_str()
        add_audit(store, "admin", "sender_reset_quota", "重置今日发信计数：%s" % sender.get("email"))
        return

    sender, kind = find_sender()

    if action == "toggle":
        sender["active"] = not bool(sender.get("active"))
        add_audit(store, "admin", "sender_toggle", "%s发信邮箱：%s" % ("启用" if sender["active"] else "停用", sender.get("email")))
    elif action == "delete":
        if kind != "smtp":
            raise ApiError(400, "本地临时邮箱不能删除，可以停用")
        smtp_list[:] = [s for s in smtp_list if s.get("id") != sid]
        add_audit(store, "admin", "sender_delete", "删除 SMTP 发信邮箱：%s" % sender.get("email"))
    elif action == "update":
        if kind != "smtp":
            raise ApiError(400, "本地临时邮箱不能编辑")
        email = validate_email(body.get("email") or sender.get("email"), config, check_disposable=False)
        host = (body.get("host") or "").strip()
        if not host:
            raise ApiError(400, "请填写 SMTP 主机")
        port = int(body.get("port") or sender.get("port") or 465)
        security = (body.get("security") or sender.get("security") or "ssl").lower()
        if security not in ("ssl", "starttls", "none"):
            raise ApiError(400, "加密方式不正确")
        sender["email"] = email
        sender["name"] = (body.get("name") or sender.get("name") or "SMTP 邮箱").strip()[:40]
        sender["host"] = host[:200]
        sender["port"] = max(1, min(65535, port))
        sender["security"] = security
        sender["username"] = (body.get("username") or sender.get("username") or email).strip()[:200]
        if body.get("password"):
            sender["password"] = body.get("password")
        try:
            sender["daily_limit"] = max(1, min(10000, int(body.get("daily_limit") or sender.get("daily_limit") or 100)))
        except ValueError:
            raise ApiError(400, "每日上限不正确")
        add_audit(store, "admin", "sender_update", "编辑 SMTP 发信邮箱：%s" % email)
    elif action == "test":
        # 测试发信：发给发信邮箱自己；本地邮箱则写入本地收件箱
        to_email = sender.get("email")
        code = "%06d" % secrets.randbelow(1000000)
        if kind == "local":
            append_outbox(store, {
                "id": secrets.token_hex(6), "to": to_email, "from": sender.get("email"),
                "sender_name": sender.get("name", ""), "subject": "【WJZOS】发信测试",
                "code": code, "mode": "local", "status": "test",
                "created_at": now_iso(), "expires_at": time.time() + 300,
            })
            add_audit(store, "admin", "sender_test", "测试本地临时邮箱：%s" % to_email)
        else:
            # 用指定 sender 发一封测试邮件
            tmp_cfg = {"smtp_senders": [sender], "local_senders": []}
            test_code = "TEST-" + code
            old_active = sender.get("active")
            old_limit = sender.get("daily_limit")
            sender["active"] = True
            sender["daily_limit"] = max(1, int(sender.get("daily_limit", 100) or 100))
            if int(sender.get("sent_today", 0) or 0) >= int(sender["daily_limit"]):
                sender["sent_today"] = 0
            try:
                info = deliver_code(store, tmp_cfg, to_email, test_code)
            finally:
                sender["active"] = old_active
                sender["daily_limit"] = old_limit
            append_outbox(store, {
                "id": secrets.token_hex(6), "to": to_email, "from": sender.get("email"),
                "sender_name": sender.get("name", ""), "subject": info.get("subject", "测试"),
                "code": test_code, "mode": "smtp", "status": "test-sent",
                "created_at": now_iso(), "expires_at": time.time() + 300,
            })
            add_audit(store, "admin", "sender_test", "测试 SMTP 发信：%s" % to_email)
    else:
        raise ApiError(400, "未知操作")