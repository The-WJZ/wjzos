import subprocess, time, socket, os, sys, json

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO  = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG  = r"E:\wjzos\build-test\y-serial.log"
PORT = 5621

if os.path.exists(LOG):
    os.remove(LOG)

args = [QEMU, "-M", "q35,usb=on", "-device", "usb-kbd", "-device", "usb-tablet",
        "-cdrom", ISO, "-m", "512", "-display", "none", "-vga", "std",
        "-serial", "file:" + LOG,
        "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT]
p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
time.sleep(15)
if p.poll() is not None:
    print("qemu exited:", p.returncode)
    print(p.stderr.read().decode(errors="replace")[:500])
    sys.exit(1)

class QMP:
    def __init__(self, port):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=30)
        self.f = self.s.makefile("rwb")
        try:
            self._read()
        except Exception as e:
            print("no greeting:", e)
        print(self.cmd("qmp_capabilities"))

    def _read(self):
        while True:
            line = self.f.readline()
            if not line:
                return None
            try:
                msg = json.loads(line)
            except Exception:
                continue
            if "return" in msg or "error" in msg:
                return msg

    def cmd(self, name, **args):
        req = {"execute": name}
        if args:
            req["arguments"] = args
        self.f.write((json.dumps(req) + "\n").encode())
        self.f.flush()
        return self._read()

    def abs(self, x, y):
        self.cmd("input-send-event", events=[
            {"type": "abs", "data": {"axis": "x", "value": x}},
            {"type": "abs", "data": {"axis": "y", "value": y}},
        ])

q = QMP(PORT)
print("qmp ok")
# 左上角附近 -> 右下角附近 -> 左下角 -> 右上角
q.abs(2000, 2000)
time.sleep(0.6)
q.abs(30000, 30000)
time.sleep(0.6)
q.abs(2000, 30000)
time.sleep(0.6)
q.abs(30000, 2000)
time.sleep(0.8)
p.terminate()
time.sleep(1)

print("--- serial ---")
for line in open(LOG, encoding="utf-8", errors="replace"):
    if "触控映射" in line or "绝对指针报告" in line:
        print(line.rstrip())
