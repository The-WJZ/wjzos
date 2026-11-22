/*
 * chewing_data.S — 把 libchewing 的数据文件嵌进内核镜像
 *
 * 内核没有文件系统也没有磁盘驱动可用, 所以词库直接跟着内核走。
 * 一共约 3.6MB, 由 GRUB 一起加载 (ISO 会大一点, 内存 128MB 无压力)。
 *
 * 导出成对符号 xxx / xxx_end, 方便 C 里算出长度。文件名表在
 * libc/shim.c 的 g_embed[] 里。
 */

.section .rodata.chewing, "a", @progbits

.balign 16
.global WJZKernel_chewing_dict_dat
WJZKernel_chewing_dict_dat:
.incbin "chewing_data/dictionary.dat"
.global WJZKernel_chewing_dict_dat_end
WJZKernel_chewing_dict_dat_end:

.balign 16
.global WJZKernel_chewing_tree_dat
WJZKernel_chewing_tree_dat:
.incbin "chewing_data/index_tree.dat"
.global WJZKernel_chewing_tree_dat_end
WJZKernel_chewing_tree_dat_end:

.balign 16
.global WJZKernel_chewing_pinyin_tab
WJZKernel_chewing_pinyin_tab:
.incbin "chewing_data/pinyin.tab"
.global WJZKernel_chewing_pinyin_tab_end
WJZKernel_chewing_pinyin_tab_end:

.balign 16
.global WJZKernel_chewing_symbols_dat
WJZKernel_chewing_symbols_dat:
.incbin "chewing_data/symbols.dat"
.global WJZKernel_chewing_symbols_dat_end
WJZKernel_chewing_symbols_dat_end:

.balign 16
.global WJZKernel_chewing_swkb_dat
WJZKernel_chewing_swkb_dat:
.incbin "chewing_data/swkb.dat"
.global WJZKernel_chewing_swkb_dat_end
WJZKernel_chewing_swkb_dat_end:

.section .note.GNU-stack, "", @progbits
