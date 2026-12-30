import os, socket, subprocess, time, json, sys, threading
BASE = r"E:\wjzos\build-test"
PROMO = r"E:\wjzos\promo"
FRAMES = os.path.join(PROMO, "frames")
os.makedirs(FRAMES, exist_ok=True)
for f in os.listdir(FRAMES):
    try: os.remove(os.path.join(FRAMES, f))
    except Exception: pass
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = os.path.join(BASE, "wjzos-0.1.22.iso")
PORT = 4671
LOG = os.path.join(PROMO, "serial_demo.log")
META = os.path.join(PROMO, "frames_meta.jsonl")
if os.path.exists(LOG): os.remove(LOG)
if os.path.exists(META): os.remove(META)
W, H = 1024, 768
p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", "512", "-cdrom", ISO,
    "-device", "usb-kbd", "-device", "usb-tablet", "-vga", "std",
    "-serial", "file:" + LOG, "-no-reboot", "-display", "none",
    "-qmp", "tcp:127.0.0.1:%d,server,nowait" % PORT], cwd=BASE,
    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
s = None; f = None
t0 = time.time(); idx = 0
def log(*a):
    print(round(time.time()-t0,1), *a, flush=True)
def connect():
    global s, f
    while time.time()-t0 < 20:
        try:
            s = socket.create_connection(("127.0.0.1", PORT), 2); f = s.makefile("rw"); f.readline()
            f.write(json.dumps({"execute":"qmp_capabilities"})+"\n"); f.flush(); f.readline(); return
        except Exception: time.sleep(0.2)
    raise RuntimeError("qmp connect failed")
def q(o):
    f.write(json.dumps(o)+"\n"); f.flush(); return json.loads(f.readline())
def shot(phase, label=""):
    global idx
    name = "f_%04d.ppm" % idx
    path = os.path.join(FRAMES, name)
    try:
        q({"execute":"screendump","arguments":{"filename":path}})
    except Exception as e:
        log("shot error", e); return
    rec = {"i": idx, "file": name, "t": round(time.time()-t0,3), "phase": phase, "label": label}
    with open(META, "a", encoding="utf-8") as mf: mf.write(json.dumps(rec, ensure_ascii=False)+"\n")
    idx += 1
def move(x,y,pause=0.15):
    q({"execute":"input-send-event","arguments":{"events":[{"type":"abs","data":{"axis":"x","value":int(x*32767/W)}},{"type":"abs","data":{"axis":"y","value":int(y*32767/H)}}]}}); time.sleep(pause)
def btn(b,down,pause=0.1):
    q({"execute":"input-send-event","arguments":{"events":[{"type":"btn","data":{"down":down,"button":b}}]}}); time.sleep(pause)
def click(x,y,b="left",pause=0.3):
    move(x,y,0.2); btn(b,True,0.1); btn(b,False,pause)
KEYMAP = {' ':['spc'],'/':['slash'],'.':['dot'],'-':['minus'],',':['comma'],'=':['equal'],';':['semicolon'],"'":['apostrophe'],'[':['bracket_left'],']':['bracket_right'],'\\':['backslash'],'`':['grave_accent'],'\n':['ret'],':':['shift','semicolon'],'"':['shift','apostrophe'],'(':['shift','9'],')':['shift','0'],'+':['shift','equal'],'_':['shift','minus'],'!':['shift','1'],'*':['shift','8'],'%':['shift','5'],'<':['shift','comma'],'>':['shift','dot'],'{':['shift','bracket_left'],'}':['shift','bracket_right'],'|':['shift','backslash'],'?':['shift','slash'],'#':['shift','3'],'$':['shift','4'],'&':['shift','7'],'@':['shift','2'],'^':['shift','6'],'~':['shift','grave_accent']}
def sendkey(k, hold=30):
    q({"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":k}],"hold-time":hold}})
def typ(txt, per=0.16, phase="typing"):
    for c in txt:
        keys = KEYMAP[c] if c in KEYMAP else (['shift', c.lower()] if c.isupper() else [c])
        q({"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":k} for k in keys],"hold-time":30}})
        time.sleep(per); shot(phase, "key:"+c)
def readlog():
    try: return open(LOG, errors="replace").read()
    except Exception: return ""
def wait_for(sub, start=0, timeout=90, phase="waiting", shot_interval=1.0, after_shot=0.12):
    t1=time.time(); lastshot=0
    while time.time()-t1 < timeout:
        txt=readlog()[start:]
        if sub in txt:
            return txt
        if time.time()-lastshot>=shot_interval:
            shot(phase, "wait"); lastshot=time.time()
        time.sleep(0.05)
    return None
def burst(n, dt=0.14, phase="output"):
    for _ in range(n):
        shot(phase); time.sleep(dt)

try:
    connect(); log("qmp ready")
    # boot phase: capture 2.5 fps until start_mode seen
    tb=time.time(); last=0
    while time.time()-tb < 120:
        txt=readlog()
        if time.time()-last>=0.4:
            shot("boot"); last=time.time()
        if "start_mode=" in txt or "内核终端" in txt:
            break
        time.sleep(0.05)
    log("boot detected", "bootsec", round(time.time()-tb,1))
    # desktop settle
    for _ in range(30):
        shot("desktop"); time.sleep(0.35)
    log("desktop captured")
    # click Dock terminal
    move(677,719,0.3); shot("click_terminal","hover"); btn("left",True,0.08); shot("click_terminal","down"); btn("left",False,0.1)
    for _ in range(34):
        shot("terminal_open"); time.sleep(0.12)
    log("terminal opened")
    time.sleep(2.0); shot("terminal_idle","before")
    # wake
    sendkey("shift",20); time.sleep(0.6); shot("terminal_idle","wake")
    # cmd 1 hello.py
    pos=len(readlog())
    typ("python /etc/hello.py\n", 0.16, "typing_hello")
    ok=wait_for("中文输出正常", max(0,pos-200), timeout=100, phase="waiting_hello", shot_interval=1.1)
    log("hello output seen", bool(ok))
    burst(18, 0.15, "output_hello")
    # wait shell prompt after hello
    wait_for("wjz@os:/#", max(0,pos+3), timeout=20, phase="waiting_hello_prompt", shot_interval=0.5)
    burst(10, 0.2, "output_hello_prompt")
    log("hello done")
    # cmd 2 interactive python
    pos=len(readlog()); sendkey("shift",20); time.sleep(0.4); shot("idle2","wake")
    typ("python\n", 0.18, "typing_python")
    ok=wait_for(">>> ", pos, timeout=110, phase="waiting_repl", shot_interval=1.3)
    log("repl seen", bool(ok))
    burst(12, 0.15, "repl_ready")
    # type 42
    typ("42\n", 0.24, "typing_42")
    time.sleep(0.5); burst(14, 0.18, "output_42")
    log("repl 42 done")
    # ctrl-d to exit
    pos=len(readlog()); q({"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":"ctrl"},{"type":"qcode","data":"d"}],"hold-time":30}})
    burst(12, 0.25, "ctrl_d")
    wait_for("wjz@os:/#", pos, timeout=15, phase="after_exit", shot_interval=0.3)
    burst(8, 0.2, "after_exit")
    log("all done, frames", idx)
finally:
    try: p.terminate()
    except Exception: pass
    try:
        if s: s.close()
    except Exception: pass
