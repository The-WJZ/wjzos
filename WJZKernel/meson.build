# WJZKernel/meson.build — WJZOS 微内核构建
#
# 内存目标: 启动占用 < 128MB
# - 内核静态: < 8MB (代码+数据+BSS+堆)
# - 用户空间: 按需分配

WJZKernel_sources = files(
    'main.c',
    'klib.c',
    'mm.c',
    'sched.c',
    'task.c',
    'vfs.c',
    'ipc.c',
    'idt.c',
    'timer.c',
    'device.c',
    'console.c',
    'shell.c',
    'fb.c',
    'font.c',
    'cursor.c',
    'cpu.c',
    'usermode.c',
    'browser.c',
    'term.c',
    'settings.c',
    'account.c',
    'dialog.c',
    'bootanim.c',
    'sha256.c',
    'heap.c',
    'chewing_port.c',
    'ime.c',
    'pci.c',
    'net.c',
    'dhcp.c',
    'http.c',
    'html.c',
    'tls.c',
    'py.c',
    'virtio_blk.c',
    'ext2.c',
    'iso9660.c',
    'bootslot.c',
    'libc/shim.c',
    'drivers/display.c',
    'drivers/input.c',
    'drivers/storage.c',
    'drivers/i2c.c',
    'drivers/usb.c',
    'drivers/net.c',
    'drivers/marvell.c',
    'drivers/marvell_net.c',
)

# freestanding C flags (无 libc 依赖)
WJZKernel_cargs = [
    '-ffreestanding',
    # 必须是 small: 内核由 linker.ld 链接在 0x100000, 符号都在低 4GB,
    # kernel model 是给链接在地址空间顶部 2GB 的内核用的 (见 Makefile 注释)
    '-mcmodel=small',
    '-mno-red-zone',
    '-mno-sse',
    '-mno-sse2',
    '-fno-exceptions',
    '-fno-stack-protector',
    '-fno-pic',
    '-fno-PIC',
    '-ffunction-sections',
    '-fdata-sections',
    '-DKERNEL_HEAP_SIZE=0x400000',  # 4MB 初始堆
    '-DMAX_TASKS=128',               # 最大进程数 (节省内存)
    '-DMAX_FILES=512',               # 最大文件数
    '-DMAX_MOUNTS=8',                # 最大挂载点
    '-DUNDER_POSIX',
    '-I' + meson.current_source_dir() + '/libc',
    '-I' + meson.current_source_dir() + '/chewing/include',
    '-I' + meson.current_source_dir() + '/chewing/include/internal',
    '-I' + meson.current_source_dir() + '/chewing/src',
]

# 构建静态库 (供 initrd 打包)
libWJZKernel = static_library('WJZKernel',
    WJZKernel_sources,
    c_args: WJZKernel_cargs,
    include_directories: include_directories('.'),
    install: false,
)

# 注意: WJZKernel 不能直接作为 meson 子目录链接
# 需要独立的 Makefile + linker.ld 构建 ELF
# 这里只提供静态库供其他模块引用头文件
