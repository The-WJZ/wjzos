#!/usr/bin/env python3
"""test_settings6.py — 挂 ext2 后: 输入页/关于页截图 + 改值跨重启式回读"""
import os, sys, time
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

SERIAL = os.path.join(T.BASE, "settings6-serial.log")
DISK = os.path.join(T.BASE, "testdisk.ext2")
DISK_RUN = os.path.join(T.BASE, "testdisk_run.ext2")


def main():
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    # 每轮用一份干净的 ext2 盘, 避免上一轮的 settings.conf 影响结论
    import shutil
    shutil.copyfile(DISK, DISK_RUN)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-drive", "id=disk0,file=" + DISK_RUN.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + SERIAL,
            "-monitor", "tcp:127.0.0.1:5565,server,nowait", "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    try:
        if not T.wait_prompt(SERIAL):
            print("no prompt")
            return 2
        m = T.Mon(5565)
        time.sleep(1.0)

        m.type("mount ext2 /mnt\n"); time.sleep(3)
        m.type("settings\n"); time.sleep(6)

        m.key("4"); time.sleep(3)          # 输入页
        m.shot("settings-input3")
        m.key("5"); time.sleep(3)          # 关于页
        m.shot("settings-about2")
        m.key("1"); time.sleep(2)          # 回启动页

        m.key("down"); m.key("down"); time.sleep(1.5)
        m.key("ret"); time.sleep(3)        # 关掉「开机自检」
        m.shot("settings-selftest-off")

        m.key("esc"); time.sleep(2)
        m.type("cat /mnt/settings.conf\n"); time.sleep(3)
        m.shot("settings-mnt-cat")

        m.type("settings\n"); time.sleep(6)
        m.shot("settings-reload")          # 重开: 应该读到 /mnt 里那份
        m.key("esc"); time.sleep(2)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    print(open(SERIAL, "rb").read()[-1200:].decode("utf-8", "replace"))


if __name__ == "__main__":
    sys.exit(main())
