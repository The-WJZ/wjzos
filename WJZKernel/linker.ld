/* linker.ld — WJZOS 微内核链接脚本 (x86_64) */

OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

SECTIONS
{
    . = 0x100000;  /* 内核加载地址 (1MB 以上) */

    .text : AT(0x100000) {
        _text_start = .;
        *(.multiboot)
        *(.text)
        *(.text.*)
        _text_end = .;
    }

    .rodata : ALIGN(4096) {
        _rodata_start = .;
        *(.rodata)
        *(.rodata.*)
        _rodata_end = .;
    }

    .data : ALIGN(4096) {
        _data_start = .;
        *(.data)
        *(.data.*)
        _data_end = .;
    }

    /* (NOLOAD): .bss 不占镜像体积。缺了它 lld 会把这一大段 (term.c 的
     * 标签栏快照 g_tabs 12MB + browser.c 的整屏备份 3MB + 各静态缓冲)
     * 当成有内容的段写进文件, 内核镜像从 ~4MB 涨到 24MB, GRUB 还要
     * 老老实实把 20MB 的 0 读进来。运行时行为不变: 这些段由 boot.S
     * 清 BSS 时置零。 */
    .bss (NOLOAD) : ALIGN(4096) {
        _bss_start = .;
        *(.bss)
        *(.bss.*)
        *(COMMON)
        _bss_end = .;
    }

    _end = .;

    /* 内核堆区 (紧跟 BSS 之后，按需扩展)。同样不占镜像体积。 */
    .heap (NOLOAD) : ALIGN(4096) {
        _heap_start = .;
        . += 0x100000;  /* 初始 1MB 堆 */
        _heap_end = .;
    }

    /DISCARD/ : {
        *(.comment)
        *(.note.*)
        *(.eh_frame*)
    }
}
