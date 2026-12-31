# Makefile — WJZOS 微内核构建
#
# 用法:
#   make              # 构建内核
#   make clean        # 清理
#   make run          # QEMU 启动
#   make debug        # QEMU + GDB 调试
#   make iso          # 构建可启动 ISO

CC      = gcc
# boot.S 是 GAS/AT&T 语法 (非 NASM)，用 gcc 驱动汇编
AS      = gcc
LD      = ld
OBJCOPY = objcopy

# 内存优化: -Os 编译，减小内核体积
#
# -mcmodel=small (原为 kernel, 已修正):
#   kernel model 是给"链接在地址空间顶部 2GB"的内核用的 (Linux 在
#   0xFFFFFFFF8...)。本内核由 linker.ld 链接在 0x100000 (1MB), 符号全在
#   低 4GB, small model 的 ±2GB 绝对寻址正好覆盖 —— kernel model 反而会
#   按"高地址"去生成符号扩展, 是错的。
#
# -fno-pic -fno-pie: 两者都要。内核没有 GOT/加载器, 留着 PIC 会生成
#   依赖动态链接器的重定位。同时 -mcmodel=kernel 与 PIC 互斥, 少了这
#   两条 MinGW 会直接报 "code model kernel does not support PIC mode"。
CFLAGS  = -std=gnu17 -ffreestanding -O2 -Wall -Wextra -include string.h \
           -Ilibc -I. -Ichewing/include -Ichewing/include/internal -Ichewing/src \
           -DUNDER_POSIX -DHAVE_STDINT_H=1 -DHAVE_INTTYPES_H=1 \
           -mcmodel=small -mno-red-zone -mno-sse -mno-sse2 \
           -fno-exceptions -fno-stack-protector -fno-pic -fno-pie \
           -ffunction-sections -fdata-sections
ASFLAGS = -c
LDFLAGS = -T linker.ld -nostdlib -gc-sections --no-dynamic-linker

# 内核内存预算 (目标 < 128MB 启动占用)
# 内核代码+数据: < 2MB
# 页表+位图:     < 1MB
# 堆(初始):     < 4MB
# 进程表:        < 1MB
# 总内核静态:    < 8MB (用户空间另算)
KERNEL_HEAP_SIZE = 0x400000  # 4MB 初始堆
# 源文件
# libchewing 0.5.1 (纯 C 分支, 不含 sqlite)
CHEW_SRC = chewing/src/compat.c chewing/src/chewingio.c \
           chewing/src/chewingutil.c chewing/src/choice.c \
           chewing/src/dict.c chewing/src/tree.c \
           chewing/src/bopomofo.c chewing/src/pinyin.c \
           chewing/src/mod_aux.c chewing/src/userphrase.c \
           chewing/src/hash.c chewing/src/userphrase-hash.c \
           chewing/src/common/chewing-utf8-util.c \
           chewing/src/common/key2pho.c

C_SRC = main.c klib.c mm.c sched.c task.c vfs.c ipc.c \
        idt.c timer.c device.c console.c shell.c click.c \
        fb.c font.c cursor.c cpu.c usermode.c term.c settings_core.c account.c \
        dialog.c bootanim.c sha256.c desktop.c gui.c heap.c snap.c chewing_port.c ime.c libc/shim.c pci.c net.c http.c html.c tls.c tls_x509.c \
        dhcp.c py.c initrd.c virtio_blk.c ext2.c store.c iso9660.c bootslot.c linux_abi.c \
        $(CHEW_SRC) \
        drivers/display.c drivers/input.c drivers/storage.c \
        drivers/i2c.c drivers/usb.c drivers/net.c drivers/marvell.c drivers/marvell_net.c
ASM_SRC = boot.S font_data.S userprog.S chewing_data.S

# 目标
OBJ_C   = $(C_SRC:.c=.o)
OBJ_ASM = $(ASM_SRC:.S=.o)
OBJ     = $(OBJ_ASM) $(OBJ_C)
ELF     = WJZKernel.elf
BIN     = WJZKernel.bin

.PHONY: all clean run debug iso

all: $(BIN)

$(ELF): $(OBJ)
	$(LD) $(LDFLAGS) -o $@ $^

$(BIN): $(ELF)
	$(OBJCOPY) -O binary $< $@

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

%.o: %.S
	$(AS) $(ASFLAGS) -o $@ $<

# font_data.S 用 .incbin 内嵌 font_cjk.bin, 但 make 看不到这个隐式依赖,
# 单独生成字模后不会重编汇编 —— 必须显式声明。
font_data.o: font_data.S font_cjk.bin
	$(AS) $(ASFLAGS) -o $@ $<

# 词库同理: .incbin 的文件变了要重编汇编
chewing_data.o: chewing_data.S $(wildcard chewing_data/*.dat) chewing_data/pinyin.tab
	$(AS) $(ASFLAGS) -o $@ $<

clean:
	rm -f $(OBJ) $(ELF) $(BIN) WJZKernel.iso

# QEMU 启动
#
# 注意 -netdev/-device: 之前的 run 目标完全没给 QEMU 加网卡, 于是启动后
# 一定是 "没有可用网卡", 浏览器和 net 命令全是死的。这里补上 e1000
# (本内核唯一完整驱动)。想要用户态 NAT 上网就保持 user 模式;
# 想接真实局域网就换成 -netdev tap,...
#
#   内存大小: 用 MEM= 覆盖, 例如 `make run MEM=2G`
#   (以前写死 -m 128M, 所以 info 里永远只看到 128MB)
MEM   ?= 512M
NIC    ?= -netdev user,id=n0 -device e1000,netdev=n0

run: $(BIN)
	qemu-system-x86_64 -kernel $(ELF) \
		-m $(MEM) \
		-serial stdio \
		-display gtk \
		-no-reboot \
		$(NIC) \
		-enable-kvm 2>/dev/null || \
	qemu-system-x86_64 -kernel $(ELF) \
		-m $(MEM) \
		-serial stdio \
		-no-reboot \
		$(NIC)

# QEMU 调试模式
debug: $(BIN)
	qemu-system-x86_64 -kernel $(ELF) \
		-m $(MEM) \
		-serial stdio \
		-s -S \
		$(NIC) \
		-no-reboot &
	@echo "GDB: target remote :1234"

# 构建可启动 ISO (BIOS + UEFI 双引导)
#
# 之前做出来的 ISO 只能在 BIOS 上启动, 根子不在内核而在打包: grub-mkrescue
# 只有在主机装了 GRUB 的 EFI 平台模块时, 才会往镜像里塞
# /EFI/BOOT/BOOTX64.EFI。缺了那套模块, 生成的就是纯 BIOS 镜像 ——
# UEFI 机器上根本看不到启动项。
#
#   Ubuntu/Debian: sudo apt install grub-efi-amd64-bin mtools xorriso
#   Arch:          sudo pacman -S grub-efi-x86_64 mtools libisoburn
#
# 内核侧不用改: multiboot2 头里已经请求了 framebuffer tag, GRUB(EFI)
# 会切到 1024x768x32 并把线性帧缓冲交给内核 (fb.c 直接用它)。
# UEFI 机器上记得关 Secure Boot —— 这个 ISO 没有签名。
GRUB_EFI_DIR := $(firstword $(wildcard /usr/lib/grub/x86_64-efi /usr/share/grub/x86_64-efi))

iso: $(BIN)
	rm -rf iso_root
	mkdir -p iso_root/boot/grub
	cp $(ELF) iso_root/boot/WJZKernel.elf
	echo 'set timeout=0'                >  iso_root/boot/grub/grub.cfg
	echo 'set default=0'                >> iso_root/boot/grub/grub.cfg
	echo 'insmod all_video'             >> iso_root/boot/grub/grub.cfg
	echo 'insmod multiboot2'            >> iso_root/boot/grub/grub.cfg
	echo 'menuentry "WJZOS" {'          >> iso_root/boot/grub/grub.cfg
	echo '    multiboot2 /boot/WJZKernel.elf' >> iso_root/boot/grub/grub.cfg
	echo '    boot'                     >> iso_root/boot/grub/grub.cfg
	echo '}'                            >> iso_root/boot/grub/grub.cfg
	@if [ -z "$(GRUB_EFI_DIR)" ]; then \
	  echo ""; \
	  echo "⚠  没找到 GRUB 的 EFI 模块 ($(GRUB_EFI_DIR))"; \
	  echo "   这样生成的 ISO 只能 BIOS 启动, UEFI 机器上看不到启动项。"; \
	  echo "   Ubuntu: sudo apt install grub-efi-amd64-bin mtools xorriso"; \
	  echo "   Arch:   sudo pacman -S grub-efi-x86_64 mtools libisoburn"; \
	  echo ""; \
	fi
	grub-mkrescue -o WJZKernel.iso iso_root
	rm -rf iso_root
	@echo ""
	@echo "ISO 已生成: WJZKernel.iso"
	@echo "  BIOS: qemu-system-x86_64 -m 1G -cdrom WJZKernel.iso"
	@echo "  UEFI: qemu-system-x86_64 -m 1G -cdrom WJZKernel.iso -bios /usr/share/ovmf/OVMF.fd"
	@echo ""

# 依赖
$(OBJ): WJZKernel.h
