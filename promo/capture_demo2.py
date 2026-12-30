import os, socket, subprocess, time, json, sys, threading, re

BASE = r"E:\wjzos\build-test"
PROMO = r"E:\wjzos\promo"
TAG = "2"
FRAMES = os.path.join(PROMO, "frames" + TAG)
os.makedirs(FRAMES, exist_ok=True)
for f in os.listdir(FRAMES):
    try:
        if f.lower().endswith(".ppm"):
            os.remove(os.path.join(FRAMES, f))
    except Exception:
        pass

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = os.path.join(BASE, "wjzos-0.1.22.iso")
PORT = 4672
LOG = os.path.join(PROMO, "serial_demo" + TAG + ".log")
META = os.path.join(PROMO, "frames_meta" + TAG + ".jsonl")
CAPLOG = os.path.join(PROMO, "capture" + TAG + ".log")
for path in (LOG, META, CAPLOG):
    if os.path.exists(path):
        try:
            os.remove(path)
        except Exception:
            pass

W, H = 1024, 768
t0 = time.time()
idx = 0
s = None
f = None
p = None
logf = open(CAPLOG, "a", encoding="utf-8", buffering=1)


def log(*a):
    line = " ".join(str(x) for x in (round(time.time() - t0, 1),) + a)
    print(line, flush=True)
    logf.write(line + "\n")


ERRFILE = os.path.join(PROMO, "qemu2.err")
errf = open(ERRFILE, "wb")


def qmp_connect():
    global s, f
    deadline = time.time() + 120
    while time.time() < deadline:
        if p is not None and p.poll() is not None:
            log("qemu exited early", p.returncode)
            return False
        try:
            s = socket.create_connection(("127.0.0.1", PORT), 5)
            s.settimeout(120)
            f = s.makefile("rw")
            greeting = f.readline()
            if not greeting:
                raise RuntimeError("empty greeting")
            f.write(json.dumps({"execute": "qmp_capabilities"}) + "\n")
            f.flush()
            f.readline()
            return
        except Exception as e:
            log("qmp retry", type(e).__name__, str(e)[:80])
            time.sleep(0.4)
    raise RuntimeError("qmp connect failed")


def q(o):
    f.write(json.dumps(o) + "\n")
    f.flush()
    line = f.readline()
    if not line:
        raise RuntimeError("qmp closed")
    return json.loads(line)


def shot(phase, label=""):
    global idx
    name = "f_%04d.ppm" % idx
    path = os.path.join(FRAMES, name)
    try:
        q({"execute": "screendump", "arguments": {"filename": path}})
    except Exception as e:
        log("shot error", type(e).__name__, str(e)[:100])
        time.sleep(1.0)
        return
    rec = {"i": idx, "file": name, "t": round(time.time() - t0, 3), "phase": phase, "label": label}
    with open(META, "a", encoding="utf-8") as mf:
        mf.write(json.dumps(rec, ensure_ascii=False) + "\n")
    idx += 1


def move(x, y, pause=0.15):
    q({"execute": "input-send-event", "arguments": {"events": [
        {"type": "abs", "data": {"axis": "x", "value": int(x * 32767 / W)}},
        {"type": "abs", "data": {"axis": "y", "value": int(y * 32767 / H)}}]}})
    time.sleep(pause)


def btn(b, down, pause=0.1):
    q({"execute": "input-send-event", "arguments": {"events": [
        {"type": "btn", "data": {"down": down, "button": b}}]}})
    time.sleep(pause)


def click(x, y, b="left", pause=0.3):
    move(x, y, 0.2)
    btn(b, True, 0.08)
    btn(b, False, pause)


KEYMAP = {
    ' ': ['spc'], '/': ['slash'], '.': ['dot'], '-': ['minus'], ',': ['comma'],
    '=': ['equal'], ';': ['semicolon'], "'": ['apostrophe'], '[': ['bracket_left'],
    ']': ['bracket_right'], '\\': ['backslash'], '`': ['grave_accent'], '\n': ['ret'],
    ':': ['shift', 'semicolon'], '"': ['shift', 'apostrophe'], '(': ['shift', '9'],
    ')': ['shift', '0'], '+': ['shift', 'equal'], '_': ['shift', 'minus'],
    '!': ['shift', '1'], '*': ['shift', '8'], '%': ['shift', '5'],
    '<': ['shift', 'comma'], '>': ['shift', 'dot'], '{': ['shift', 'bracket_left'],
    '}': ['shift', 'bracket_right'], '|': ['shift', 'backslash'], '?': ['shift', 'slash'],
    '#': ['shift', '3'], '$': ['shift', '4'], '&': ['shift', '7'], '@': ['shift', '2'],
    '^': ['shift', '6'], '~': ['shift', 'grave_accent']
}


def sendkey(k, hold=30):
    q({"execute": "send-key", "arguments": {"keys": [{"type": "qcode", "data": k}], "hold-time": hold}})


def typ(txt, per=0.16, phase="typing", shoot_every=0):
    k = 0
    for c in txt:
        keys = KEYMAP[c] if c in KEYMAP else (['shift', c.lower()] if c.isupper() else [c])
        q({"execute": "send-key", "arguments": {"keys": [{"type": "qcode", "data": kk} for kk in keys], "hold-time": 30}})
        k += 1
        time.sleep(per)
        if shoot_every and (k % shoot_every == 0 or c == '\n'):
            shot(phase, "key:" + c)


def readlog():
    try:
        with open(LOG, errors="replace") as lf:
            return lf.read()
    except Exception:
        return ""


def wait_for(sub, start=0, timeout=90, phase="waiting", interval=4.0, burst_after=0, burst_dt=0.25):
    t1 = time.time()
    lastshot = 0
    while time.time() - t1 < timeout:
        txt = readlog()[start:]
        if sub in txt:
            log("found", repr(sub), "after", round(time.time() - t1, 1))
            for _ in range(burst_after):
                shot(phase + "_hit")
                time.sleep(burst_dt)
            return txt
        if time.time() - lastshot >= interval:
            shot(phase, "wait")
            lastshot = time.time()
        time.sleep(0.08)
    log("timeout waiting", repr(sub), "after", round(time.time() - t1, 1))
    return None


def burst(n, dt=0.2, phase="output"):
    for _ in range(n):
        shot(phase)
        time.sleep(dt)


def watchdog():
    # hard stop after 11 minutes to avoid orphaned QEMU
    time.sleep(660)
    try:
        if p and p.poll() is None:
            log("watchdog terminating qemu")
            p.terminate()
    except Exception:
        pass


threading.Thread(target=watchdog, daemon=True).start()

try:
    p = subprocess.Popen([
        QEMU, "-M", "q35,usb=on", "-m", "512", "-cdrom", ISO,
        "-device", "usb-kbd", "-device", "usb-tablet", "-vga", "std",
        "-serial", "file:" + LOG, "-no-reboot", "-display", "none",
        "-qmp", "tcp:127.0.0.1:%d,server,nowait" % PORT
    ], cwd=BASE, stdout=subprocess.DEVNULL, stderr=errf)
    log("qemu pid", p.pid)
    qmp_connect()
    log("qmp ready")

    # 1) boot frames until desktop start marker
    tb = time.time()
    last = 0
    while time.time() - tb < 150:
        txt = readlog()
        if time.time() - last >= 0.5:
            shot("boot")
            last = time.time()
        if "start_mode=" in txt or "内核终端" in txt:
            break
        time.sleep(0.08)
    log("boot detected after", round(time.time() - tb, 1))

    # 2) desktop settle
    for _ in range(12):
        shot("desktop")
        time.sleep(0.28)
    log("desktop captured")

    # 3) click Dock terminal
    move(677, 719, 0.35)
    shot("click_terminal", "hover")
    btn("left", True, 0.08)
    shot("click_terminal", "down")
    btn("left", False, 0.08)
    for _ in range(12):
        shot("terminal_open")
        time.sleep(0.12)
    log("terminal launched")
    time.sleep(3.0)
    shot("terminal_idle", "before")
    sendkey("shift", 20)
    time.sleep(0.8)
    shot("terminal_idle", "wake")

    # 4) hello.py
    pos = len(readlog())
    typ("python /etc/hello.py\n", 0.22, "typing_hello", shoot_every=4)
    shot("hello_sent")
    ok = wait_for("中文输出正常", max(0, pos - 200), timeout=300, phase="waiting_hello",
                  interval=5.0, burst_after=10, burst_dt=0.35)
    log("hello output seen", bool(ok))
    wait_for("wjz@os:/#", max(0, pos + 3), timeout=30, phase="hello_prompt", interval=1.5, burst_after=4)
    burst(4, 0.25, "after_hello")
    log("hello stage done")

    # 5) interactive Python REPL
    pos = len(readlog())
    sendkey("shift", 20)
    time.sleep(0.5)
    shot("idle2", "wake")
    typ("python\n", 0.25, "typing_python", shoot_every=3)
    shot("python_sent")
    ok = wait_for(">>> ", pos, timeout=300, phase="waiting_repl", interval=5.0, burst_after=8, burst_dt=0.3)
    log("repl seen", bool(ok))

    # 6) 42 -> 42
    pos2 = len(readlog())
    typ("42\n", 0.35, "typing_42", shoot_every=1)
    time.sleep(1.0)
    # wait for two 42s after the entered command
    t1 = time.time()
    lastshot = 0
    while time.time() - t1 < 60:
        tail = readlog()[pos2:]
        if len(re.findall(r"(?m)^\s*42\s*$", tail)) >= 2 or tail.count("42") >= 3:
            log("repl 42 seen", repr(tail[-80:]))
            break
        if time.time() - lastshot >= 2.0:
            shot("waiting_42")
            lastshot = time.time()
        time.sleep(0.1)
    burst(8, 0.3, "output_42")

    # 7) ctrl-d exit
    pos = len(readlog())
    q({"execute": "send-key", "arguments": {"keys": [{"type": "qcode", "data": "ctrl"}, {"type": "qcode", "data": "d"}], "hold-time": 30}})
    burst(5, 0.25, "ctrl_d")
    wait_for("wjz@os:/#", pos, timeout=20, phase="after_exit", interval=1.0, burst_after=4)
    burst(4, 0.25, "after_exit")
    log("all done, frames", idx)
except Exception as e:
    import traceback
    log("FATAL", type(e).__name__, str(e)[:200])
    traceback.print_exc(file=logf)
finally:
    try:
        if p and p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=8)
            except Exception:
                p.kill()
    except Exception:
        pass
    try:
        if s:
            s.close()
    except Exception:
        pass
    log("finished")
    logf.close()
    try:
        errf.close()
    except Exception:
        pass