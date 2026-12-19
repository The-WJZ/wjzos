main_cfg = """serial --unit=0 --speed=115200
terminal_input console serial
terminal_output console serial
insmod all_video
insmod multiboot2
configfile /boot/grub/menu.cfg
"""

# 2KB 固定大小, 内核切槽时会原地重写 (GRUB 没有 $(...) 取值, 只能改菜单)
menu = """set timeout=3
set default=0
menuentry "WJZOS A (previous kernel)" {
    multiboot2 /boot/WJZKernel-a.elf wjzos.slot=a
    module2 /boot/initrd-a.cpio
    boot
}
menuentry "WJZOS B (updated kernel)" {
    multiboot2 /boot/WJZKernel-b.elf wjzos.slot=b
    module2 /boot/initrd-b.cpio
    boot
}
menuentry "WJZOS ISO fallback" {
    multiboot2 /boot/WJZKernel.elf wjzos.slot=a
    module2 /boot/initrd.cpio
    boot
}
"""
menu = menu + " " * (2048 - len(menu))

open(r"E:\wjzos\build-test\grub.cfg", "w", encoding="ascii", newline="\n").write(main_cfg)
open(r"E:\wjzos\build-test\menu.cfg", "w", encoding="ascii", newline="\n").write(menu)
print("ok")
