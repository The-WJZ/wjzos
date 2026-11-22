/*
 * font.S - 内嵌 CJK 点阵字体数据
 *
 * 数据由 tools/genfont.ps1 生成。.incbin 路径相对于汇编器工作目录，
 * 即 WJZKernel/，因此这里直接写 "font_cjk.bin"。
 */

.section .rodata
.balign 16

.global font_cjk_blob
.global font_cjk_blob_end

font_cjk_blob:
    .incbin "font_cjk.bin"
font_cjk_blob_end:
