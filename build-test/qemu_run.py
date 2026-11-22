"""
qemu_run.py — 用 QEMU 启动 WJZKernel 并通过串口日志 + 屏幕截图 + sendkey 验证

用法:
  python qemu_run.py boot            # 启动, 等待 8 秒, 抓串口日志 + 截图
  python qemu_run.py run "net test"  # 启动后输入一条命令, 抓日志/截图

依赖: qemu-system-x86_64.exe 在 PATH 或 QEMU_EXE 环境变量里
"""
import os
import socket
import subprocess
import sys
import time

ROOT = r"E:\wjzos"
KERNEL = os.path.join(ROOT, "WJZKernel", "WJZKernel.elf")
OUT = os.path.join(ROOT, "build-test")
MON_PORT = 5556

QEMU = os.environ.get(
    "QEMU_EXE", r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe")

# QEMU sendkey 的键名映射 (只覆盖够用的部分)
KEYS = {
    " ": "spc", "\n": "ret", "-": "minus", "=": "equal", "/": "slash",
    ".": "dot", ",": "comma", ";": "semicolon", "'": "apostrophe",
    "\\": "backslash", "_": "shift-minus", ":": "shift-semicolon",
    '"': "shift-apostrophe", "(": "shift-9", ")": "shift-0",
    ">": "shift-dot", "<": "shift-comma", "*": "shift-8", "|": "shift-backslash",
}


def keyname(ch):
    if ch in KEYS:
        return KEYS[ch]
    if ch.isalpha() and ch.isupper():
        return "shift-" + ch.lower()
    return ch


class Monitor:
    def __init__(self, port=MON_PORT, timeout=30):
        self.sock = None
        for _ in range(timeout * 4):
            try:
                s = socket.create_connection(("127.0.0.1", port), timeout=2)
                s.settimeout(2)
                self.sock = s
                break
            except OSError:
                time.sleep(0.25)
        if not self.sock:
            raise RuntimeError("连不上 QEMU monitor")

    def pump(self, wait=0.15):
        time.sleep(wait)
        try:
            return self.sock.recv(65536).decode("latin-1", "replace")
        except socket.timeout:
            return ""

    def cmd(self, line, wait=0.25):
        self.sock.sendall((line + "\n").encode())
        return self.pump(wait)

    def type_text(self, text, per_key=0.06):
        for ch in text:
            self.cmd("sendkey " + keyname(ch), wait=per_key)


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "boot"
    command = sys.argv[2] if len(sys.argv) > 2 else None

    serial_path = os.path.join(OUT, "serial.log")
    if os.path.exists(serial_path):
        os.remove(serial_path)

    args = [
        QEMU,
        "-kernel", KERNEL,
        "-m", os.environ.get("QEMU_MEM", "2G"),
        "-netdev", "user,id=n0",
        "-device", "e1000,netdev=n0",
        "-display", "gtk",
        "-serial", "file:" + serial_path,
        "-monitor", "tcp:127.0.0.1:%d,server,nowait" % MON_PORT,
        "-no-reboot",
    ]
    print("启动:", " ".join(args[:4]))
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL,
                            stderr=subprocess.STDOUT)
    try:
        mon = Monitor()
        mon.pump(1.0)
        print("等内核启动 ...")
        time.sleep(8)

        if command:
            print("输入命令:", command)
            mon.type_text(command)
            time.sleep(0.3)
            mon.cmd("sendkey ret", wait=0.3)
            time.sleep(int(os.environ.get("WAIT_CMD", "12")))

        shot = os.path.join(OUT, "screen.ppm")
        if os.path.exists(shot):
            os.remove(shot)
        mon.cmd("screendump " + shot, wait=1.5)
        mon.cmd("quit", wait=0.2)
    finally:
        time.sleep(0.5)
        if proc.poll() is None:
            proc.kill()

    print("\n===== 串口日志 =====")
    if os.path.exists(serial_path):
        data = open(serial_path, "rb").read().decode("utf-8", "replace")
        print(data[-6000:])
    else:
        print("(没有串口日志)")
    print("\n截图:", shot, "存在" if os.path.exists(shot) else "缺失")


if __name__ == "__main__":
    main()
