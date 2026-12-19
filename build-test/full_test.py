#!/usr/bin/env python3
"""
full_test.py — 0.1.13 全功能冒烟测试（一次开机走完）

覆盖: 桌面 → 商店(切页/安装/运行) → 回桌面 → 设置(翻页/切主题) → 回桌面
      → 终端(shell 命令一批) → 运行已装应用 → 浏览器 → desktop 命令 → 退出

截图 ft-*.png，串口日志 ft-serial.log。
"""
import os
import shutil
import subprocess
import sys
import time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
IMG = os.path.join(BASE, "ft-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "ft-serial.log")
PORT = 5580


def wait_boot(path, timeout=180):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if os.path.exists(path):
            with open(path, "rb") as f:
                if b"start_mode" in f.read():
                    return True
        time.sleep(0.3)
    return False


def main():
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    p = subprocess.Popen(
        [T.QEMU, "-M", "q35,usb=on", "-m", "512", "-display", "none",
         "-serial", "file:" + SERIAL,
         "-no-shutdown", "-drive", "file=%s,format=raw,if=virtio" % IMG,
         "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
         "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT],
        cwd=BASE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        if not wait_boot(SERIAL):
            print("启动超时")
            return 2
        time.sleep(5)
        T.KEYMAP[":"] = "shift-semicolon"
        m = T.Mon(PORT)
        time.sleep(0.5)
        m.shot("ft-01-desktop")

        # ── 商店 ─────────────────────────────────────────
        m.key("ret", 0.4)
        time.sleep(6)                      # 取清单
        m.shot("ft-02-store")
        m.key("tab", 0.4); time.sleep(1.2)
        m.shot("ft-03-tab-installed")
        m.key("tab", 0.4); time.sleep(1.0)  # 回「全部」
        m.key("down", 0.3); m.key("down", 0.3)
        time.sleep(0.6)
        m.key("ret", 0.4); time.sleep(7)    # 安装 vm.elf
        m.shot("ft-04-install")
        m.key("esc", 0.3); time.sleep(1.2)
        m.key("ret", 0.4); time.sleep(3)    # 已安装 → 运行
        m.shot("ft-05-run")
        m.key("esc", 0.3); time.sleep(1.0)
        m.key("esc", 0.3); time.sleep(2.0)  # 退商店
        m.shot("ft-06-desktop2")

        # ── 设置 ─────────────────────────────────────────
        m.key("right", 0.3); time.sleep(0.5)
        m.key("ret", 0.4); time.sleep(3)
        m.shot("ft-07-settings")
        m.key("tab", 0.3); time.sleep(0.8)
        m.shot("ft-08-settings-page2")
        m.key("tab", 0.3); time.sleep(0.8)
        m.shot("ft-09-settings-page3")
        m.key("esc", 0.4); time.sleep(2.0)
        m.shot("ft-10-desktop3")

        # ── 终端 ─────────────────────────────────────────
        m.key("right", 0.3); time.sleep(0.4)
        m.key("ret", 0.4); time.sleep(2)    # 终端图标 → 命令行
        m.shot("ft-11-shell")
        for cmd, shot, wait in [
            ("help\n",      "ft-12-help",   2.0),
            ("info\n",      "ft-13-info",   2.0),
            ("mem\n",       "ft-14-mem",    2.0),
            ("ps\n",        "ft-15-ps",     2.0),
            ("net info\n",  "ft-16-net",    3.0),
            ("net ping 10.0.2.2\n", "ft-17-ping", 6.0),
            ("ls /tmp\n",   "ft-18-ls",     2.0),
        ]:
            m.type(cmd, 0.08)
            time.sleep(wait)
            m.shot(shot)

        m.type("run /tmp/vm.elf\n", 0.05); time.sleep(4)
        m.shot("ft-19-app-run")

        m.type("browser http://10.0.2.2/\n", 0.05); time.sleep(8)
        m.shot("ft-20-browser")
        m.key("esc", 0.4); time.sleep(2)

        m.type("desktop\n", 0.05); time.sleep(3)
        m.shot("ft-21-desktop-cmd")

        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()

    print("--- 串口尾部 ---")
    with open(SERIAL, "rb") as f:
        log = f.read().decode("utf-8", "ignore")
    print(log[-1200:])


if __name__ == "__main__":
    sys.exit(main())