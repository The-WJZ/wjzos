/*
 * elf.h — WJZOS 自带的最小 ELF64 定义
 *
 * 为什么自己带一份而不是用系统头:
 *   内核是 -ffreestanding, 本来就不该依赖 libc 的头文件。
 *   Linux 上 <elf.h> 由 glibc 提供, 但 MinGW-w64 没有这个头 —— 结果是
 *   同一份源码在两个平台上编译结果不一致 (task.c 直接 fatal error)。
 *   放在 WJZKernel/ 目录下, 构建旗标里的 -I. 会让它在两边都优先命中,
 *   行为完全一致。
 *
 * 这里只保留 task.c / linux-compat 实际用到的字段与常量, 结构体布局
 * 严格按 System V gABI 规定 (ELF64 头 64 字节, 程序头 56 字节)——
 * 这些结构是**从文件里读出来的**, 布局错了就会解析出垃圾。
 */

#ifndef WJZKERNEL_ELF_H
#define WJZKERNEL_ELF_H

#include <stdint.h>

/* ── e_ident 下标 ── */
#define EI_NIDENT     16
#define EI_CLASS       4   /* 4: 文件字长 */
#define EI_DATA        5   /* 5: 字节序 */
#define EI_OSABI       7   /* 7: 目标 OS ABI (判"是不是 Linux ELF"看这里) */

/* ── EI_OSABI 取值 ── */
#define ELFOSABI_SYSV  0
#define ELFOSABI_LINUX 3

/* ── e_ident 魔数 ── */
#define ELFMAG0      0x7f
#define ELFMAG1      'E'
#define ELFMAG2      'L'
#define ELFMAG3      'F'
#define ELFMAG       "\177ELF"
#define SELFMAG      4

/* ── EI_CLASS 取值 ── */
#define ELFCLASSNONE  0
#define ELFCLASS32    1
#define ELFCLASS64    2

/* ── EI_DATA 取值 ── */
#define ELFDATANONE   0
#define ELFDATA2LSB   1   /* 小端 (x86_64) */
#define ELFDATA2MSB   2

/* ── e_type ── */
#define ET_NONE       0
#define ET_REL        1
#define ET_EXEC       2
#define ET_DYN        3
#define ET_CORE       4

/* ── e_machine ── */
#define EM_X86_64     62
#define EM_AARCH64   183

/* ── p_type ── */
#define PT_NULL       0
#define PT_LOAD       1
#define PT_DYNAMIC    2
#define PT_INTERP     3
#define PT_NOTE       4
#define PT_PHDR       6

/* ── p_flags ── */
#define PF_X          1   /* 可执行 */
#define PF_W          2   /* 可写 */
#define PF_R          4   /* 可读 */

/* ── 动态段 tag (PT_DYNAMIC 里的一条条 d_tag) ──
 * 只列 ET_DYN (PIE) 重定位真正用得到的几个。 */
#define DT_NULL        0
#define DT_RELA        7
#define DT_RELASZ      8
#define DT_RELAENT     9
#define DT_REL        17
#define DT_RELSZ      18
#define DT_RELENT     19

/* ── 重定位类型 (EM_X86_64) ── */
#define R_X86_64_64        1   /* 绝对地址, 需要查符号表 —— 静态程序里少见 */
#define R_X86_64_RELATIVE  8   /* "基址 + addend", 静态 PIE 的主力 */

/* ── ELF64 文件头 (64 字节) ── */
typedef struct {
    unsigned char e_ident[EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;       /* 入口虚拟地址 */
    uint64_t e_phoff;       /* 程序头表偏移 */
    uint64_t e_shoff;       /* 节头表偏移 */
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;       /* 程序头个数 */
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

/* ── ELF64 程序头 (56 字节) ──
 * 注意 flags 是**第二个**字段 (与 ELF32 不同, 32 位里 flags 在末尾)。 */
typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;      /* 文件中占多少字节 */
    uint64_t p_memsz;       /* 在内存中占多少字节 (>= p_filesz, 差值是 BSS) */
    uint64_t p_align;
} Elf64_Phdr;

#endif /* WJZKERNEL_ELF_H */
