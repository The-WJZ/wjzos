# linux-compat/meson.build — Linux ABI 兼容层
#
# 让 Linux ELF 二进制在 WJZKernel 上直接运行
# 翻译 Linux syscall → WJZOS syscall

linux_compat_sources = files(
    'elf_loader.c',
    'syscall_table.c',
    'virtfs.c',
)

linux_compat_cargs = [
    '-ffreestanding',
    '-mcmodel=kernel',
    '-mno-red-zone',
    '-mno-sse',
    '-mno-sse2',
    '-fno-exceptions',
    '-fno-stack-protector',
    '-fno-PIC',
]

liblinuxcompat = static_library('linux-compat',
    linux_compat_sources,
    c_args: linux_compat_cargs,
    include_directories: include_directories('../WJZKernel'),
    install: false,
)
