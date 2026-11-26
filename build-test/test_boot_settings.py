#!/usr/bin/env python3
"""test_boot_settings.py — 开机是否按 settings.conf 生效 (boot_log)
第一轮: 挂 disk, 进 settings 把「显示内核日志」关掉(写进 /mnt)
第二轮: 用同一块盘重启, 看串口日志有没有被静音
"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

DISK = os.path.join(T.BASE, "testdisk.ext2")
RUN = os.path.join(T.BASE, "bootlog_disk.ext2")


def boot(tag, port, drive):
    ser = os.path.join(T.BASE, tag + "-serial.log")
    if os.path.exists(ser):
        os.remove(ser)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-drive", "id=disk0,file=" + drive.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + ser,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % port, "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    return p, ser


def main():
    shutil.copyfile(DISK, RUN)

    # 第一轮: 关掉内核日志
    p, ser = boot("bl1", 5571, RUN)
    try:
        if not T.wait_prompt(ser):
            print("round1 没起来")
            return 2
        m = T.Mon(5571)
        time.sleep(1)
        m.type("settings\n"); time.sleep(6)
        m.key("down"); time.sleep(1.5)      # 选到「显示内核日志」
        m.key("ret"); time.sleep(4)         # 关掉
        m.shot("boot-settings-offlog")
        m.key("esc"); time.sleep(2)
        m.type("cat /mnt/settings.conf\n"); time.sleep(3)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()

    # 第二轮: 同一块盘, 看开机日志
    p, ser = boot("bl2", 5572, RUN)
    try:
        if not T.wait_prompt(ser, timeout=240):
            print("round2 没起来")
            return 2
        m = T.Mon(5572)
        time.sleep(2)
        m.shot("boot-silent")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()

    print("=== 第二轮串口日志 ===")
    print(open(ser, "rb").read().decode("utf-8", "replace")[:2500])
    return 0


if __name__ == "__main__":
    sys.exit(main())
