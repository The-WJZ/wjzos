/*
 * task.c — WJZOS 进程管理
 * 替代 Linux 的 fork/exec/waitpid/kill/signal
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

/* ═══════════════════════════════════════════════════════════════
 *  进程表
 * ═══════════════════════════════════════════════════════════════ */

#define MAX_TASKS 128    /* 内存优化: 最大进程数 (128 × ~2KB ≈ 256KB) */
#define KSTACK_ORDER 6   /* 每个任务的内核栈: 64 页 = 256KB
                          * (libchewing 的 chewing_Reset 单帧就有 132KB) */
#define KSTACK_PAGES (1 << KSTACK_ORDER)
#define TASK_HASH_SIZE 32  /* 内存优化: 哈希表缩小 */

static WJZKernel_task_t g_tasks[MAX_TASKS];
static int g_task_count = 0;
static WJZKernel_pid_t g_next_pid = 1;

/* 当前任务指针。sched.c 通过 extern 引用，故不能是 static。 */
WJZKernel_task_t *g_current = NULL;

/* 哈希表 (按 pid 查找) */
static WJZKernel_task_t *g_hash[TASK_HASH_SIZE];

static void hash_insert(WJZKernel_task_t *t) {
    uint32_t idx = t->pid % TASK_HASH_SIZE;
    t->hash_next = g_hash[idx];
    g_hash[idx] = t;
}

static void hash_remove(WJZKernel_task_t *t) {
    uint32_t idx = t->pid % TASK_HASH_SIZE;
    WJZKernel_task_t **pp = &g_hash[idx];
    while (*pp && *pp != t) pp = &(*pp)->hash_next;
    if (*pp) *pp = t->hash_next;
    t->hash_next = NULL;
}

WJZKernel_task_t *WJZKernel_task_find(WJZKernel_pid_t pid) {
    WJZKernel_task_t *t = g_hash[pid % TASK_HASH_SIZE];
    while (t && (t->pid != pid || t->state == WJZKERNEL_TASK_DEAD))
        t = t->hash_next;
    return t;
}

/* 把任务从父进程的子进程链表里摘掉（可重复调用）。 */
static void task_unlink(WJZKernel_task_t *task) {
    if (!task || !task->parent) return;
    WJZKernel_task_t **pp = &task->parent->first_child;
    while (*pp && *pp != task) pp = &(*pp)->next_sibling;
    if (*pp == task) *pp = task->next_sibling;
    task->next_sibling = NULL;
}

WJZKernel_task_t *WJZKernel_task_current(void) {
    return g_current;
}

/* 任务遍历 (供 shell 的 ps 命令使用)。
 * g_tasks 是静态数组, 用 index 遍历比暴露链表更安全。 */
int WJZKernel_task_count(void) {
    return g_task_count;
}

WJZKernel_task_t *WJZKernel_task_at(int index) {
    if (index < 0 || index >= g_task_count) return NULL;
    return &g_tasks[index];
}

/* ═══════════════════════════════════════════════════════════════
 *  ELF 加载
 *
 *  以前这里是"分配 1 页、按 p_memsz 整段映射":
 *      phys = mm_alloc_pages(0);            // 只有 4KB
 *      vmm_map(vaddr, phys, p_memsz, prot); // 映射了 p_memsz 那么多页
 *      vfs_read(phys, p_filesz);            // 把 p_filesz 字节写进那 4KB
 *  vmm_map 是按"phys 起连续物理页"去填页表的 (mm.c:307), 所以段一大就
 *  ①后面的页表项指向别人(或还没分配)的物理页 ②vfs_read 直接越界改写。
 *  内核是 4GB 直映射, 写坏别人的内存既不报错也不触发缺页, 症状是随机崩。
 *  用户栈那段 (task_create 里) 早就按"逐页分配、逐页映射"修过了, 这里
 *  是漏掉的那一份, 现在补上同样的做法。
 * ═══════════════════════════════════════════════════════════════ */

#include <elf.h>

/* 用户地址空间边界 (与 usermode.c 的 PML4[1] 布局对齐):
 *   代码/数据必须落在 0x0000008000000000 以上 —— 再往下就是内核的 4GB
 *   直映射 (PML4[0]), 让文件自己指定 vaddr 映射过去, 等于把内核内存交给用户;
 *   用户栈顶在 0x0000008800000000, 从这里往上留 16MB 缓冲, 段不许压到栈。
 *   (用户程序必须链接到 0x8000400000 以上, 见 WJZOS-link.ld) */
#define ELF_USER_MIN     0x0000008000000000ULL
#define ELF_USER_MAX     0x00000087F0000000ULL

/* ET_DYN (PIE / static-pie) 的固定装载基址: 镜像按 0 基编的, 搬到这儿 */
#define ELF_PIE_BIAS     WJZKERNEL_USER_CODE_BASE

#define ELF_MAX_PHNUM     64      /* e_phnum 是可被文件操控的, 必须有上限 */
#define ELF_MAX_DYN       64      /* 动态段条目上限 */
#define ELF_MAX_RELOC_SZ  (64ULL * 1024 * 1024)  /* 重定位表的合理上限 */

/* 页表位 (mm.c 里也是这几个, 那边是静态的, 这里不重复包含) */
#define ELF_PTE_PRESENT  (1ULL << 0)
#define ELF_PTE_WRITABLE (1ULL << 1)
#define ELF_PTE_USER     (1ULL << 2)

typedef struct { uint64_t tag; uint64_t val; } Elf64_Dyn;
typedef struct { uint64_t offset; uint64_t info; int64_t addend; } Elf64_Rela;
typedef struct { uint64_t offset; uint64_t info; } Elf64_Rel;

/* 装载失败为什么失败 —— 光返回 -1 的话用户只看得到"启动失败" */
static void elf_err(const char *what, const char *path) {
    WJZKernel_console_puts("[ELF] 装载失败: ");
    WJZKernel_console_puts(what);
    if (path) {
        WJZKernel_console_puts("  (");
        WJZKernel_console_puts(path);
        WJZKernel_console_puts(")");
    }
    WJZKernel_console_puts("\n");
}

/* 取这个虚拟地址所在的页表项。页表还没建到这一层就返回 NULL。 */
static uint64_t *elf_pte(WJZKernel_task_t *task, uint64_t va) {
    if (!task || !task->vmm || !task->vmm->pml4) return NULL;

    uint64_t *pml4 = task->vmm->pml4;

    uint64_t e = pml4[(va >> 39) & 0x1FF];
    if (!(e & ELF_PTE_PRESENT)) return NULL;
    uint64_t *pdpt = (uint64_t *)(uintptr_t)(e & ~0xFFFULL);

    e = pdpt[(va >> 30) & 0x1FF];
    if (!(e & ELF_PTE_PRESENT)) return NULL;
    uint64_t *pd = (uint64_t *)(uintptr_t)(e & ~0xFFFULL);

    e = pd[(va >> 21) & 0x1FF];
    if (!(e & ELF_PTE_PRESENT)) return NULL;
    if (e & 0x80) return NULL;              /* 2MB 大页: 本内核不用, 直接判没有 */

    uint64_t *pt = (uint64_t *)(uintptr_t)(e & ~0xFFFULL);
    return &pt[(va >> 12) & 0x1FF];
}

/* 把 va 这条页表链上各级的 W/U 位都补上 (只加不减)。
 * 叶级改完必须做这件事: 4KB 页的写权限要求每一级都为 1, 否则用户一写
 * 就 #PF, 错误码 7 —— "存在、可写、用户态"却是只读, 非常容易误判。 */
static void elf_grant_writable(WJZKernel_task_t *task, uint64_t va) {
    if (!task || !task->vmm || !task->vmm->pml4) return;

    uint64_t *pml4 = task->vmm->pml4;
    int i = (int)((va >> 39) & 0x1FF);
    if (!(pml4[i] & ELF_PTE_PRESENT)) return;
    pml4[i] |= ELF_PTE_WRITABLE | ELF_PTE_USER;

    uint64_t *pdpt = (uint64_t *)(uintptr_t)(pml4[i] & ~0xFFFULL);
    i = (int)((va >> 30) & 0x1FF);
    if (!(pdpt[i] & ELF_PTE_PRESENT)) return;
    pdpt[i] |= ELF_PTE_WRITABLE | ELF_PTE_USER;
    if (pdpt[i] & 0x80) return;                 /* 1GB 大页到这就够 */

    uint64_t *pd = (uint64_t *)(uintptr_t)(pdpt[i] & ~0xFFFULL);
    i = (int)((va >> 21) & 0x1FF);
    if (!(pd[i] & ELF_PTE_PRESENT)) return;
    pd[i] |= ELF_PTE_WRITABLE | ELF_PTE_USER;
    if (pd[i] & 0x80) return;                   /* 2MB 大页同上 */
}

/* 保证 va 所在的这一页存在, 返回它的内核可写指针 (直映射, 虚拟 == 物理)。
 * 已经映射过就复用: 两个 PT_LOAD 段经常共用一页 (.text 尾 / .data 头),
 * 重新分配会把前一段刚写进去的内容整页覆盖掉。 */
static void *elf_page(WJZKernel_task_t *task, uint64_t va, uint32_t prot) {
    uint64_t *pte = elf_pte(task, va);

    if (pte && (*pte & ELF_PTE_PRESENT)) {
        /* 复用已有页: 权限取并集 (任何一段要写就让它写) */
        if (prot & WJZKERNEL_PROT_WRITE) {
            *pte |= ELF_PTE_WRITABLE;
            elf_grant_writable(task, va);       /* 上层各级也要可写 */
            __asm__ volatile("invlpg (%0)" : : "r"(va) : "memory");
        }
        *pte |= ELF_PTE_USER;
        return (void *)(uintptr_t)(*pte & ~0xFFFULL);
    }

    void *page = WJZKernel_mm_alloc_pages(0);
    if (!page) return NULL;
    memset(page, 0, WJZKERNEL_PAGE_SIZE);   /* BSS 就是"分配出来本来就是 0" */

    if (WJZKernel_vmm_map(task->vmm, va, (uint64_t)(uintptr_t)page,
                          WJZKERNEL_PAGE_SIZE,
                          prot | WJZKERNEL_PROT_READ) != 0) {
        WJZKernel_mm_free_pages(page, 0);
        return NULL;
    }
    return page;
}

/* 按虚拟地址读一小段 (重定位表条目可能跨页, 所以按页拆着拷) */
static int elf_read_va(WJZKernel_task_t *task, void *dst, uint64_t va, uint64_t len) {
    uint8_t *d = (uint8_t *)dst;

    while (len > 0) {
        uint64_t *pte = elf_pte(task, va);
        if (!pte || !(*pte & ELF_PTE_PRESENT)) return -1;

        uint64_t off = va & 0xFFF;
        uint64_t n   = WJZKERNEL_PAGE_SIZE - off;
        if (n > len) n = len;

        memcpy(d, (const void *)(uintptr_t)((*pte & ~0xFFFULL) + off), n);
        d   += n;
        va  += n;
        len -= n;
    }
    return 0;
}

/* 往虚拟地址写 8 字节 (调用方保证 8 字节对齐, 4KB 页内不会跨页) */
static int elf_write_u64(WJZKernel_task_t *task, uint64_t va, uint64_t val) {
    uint64_t *pte = elf_pte(task, va);
    if (!pte || !(*pte & ELF_PTE_PRESENT)) return -1;
    *(uint64_t *)(uintptr_t)((*pte & ~0xFFFULL) | (va & 0xFFF)) = val;
    return 0;
}

/* ET_DYN 的重定位: 段是按 bias 搬过去的, 但镜像里写死的绝对地址
 * (函数指针表、字符串指针...) 还按 0 基算, 必须统一加上 bias。
 * 只处理 R_X86_64_RELATIVE —— 静态 PIE 的绝对地址几乎全是它;
 * R_X86_64_64 之类要查符号表, 静态链接程序里很少见, 跳过。 */
static int elf_relocate(WJZKernel_task_t *task, WJZKernel_fd_t fd,
                        const Elf64_Ehdr *ehdr, uint64_t bias) {
    uint64_t dyn_off = 0, dyn_size = 0;

    for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
        Elf64_Phdr ph;
        if (WJZKernel_vfs_seek(fd, (WJZKernel_off_t)(ehdr->e_phoff +
                                (uint64_t)i * ehdr->e_phentsize), 0) < 0) return -1;
        if (WJZKernel_vfs_read(fd, &ph, sizeof(ph)) != (WJZKernel_ssize_t)sizeof(ph))
            return -1;
        if (ph.p_type == PT_DYNAMIC) {
            dyn_off = ph.p_offset;
            dyn_size = ph.p_filesz;
            break;
        }
    }
    if (dyn_off == 0 || dyn_size < sizeof(Elf64_Dyn)) return 0;   /* 没有动态段 */

    int n = (int)(dyn_size / sizeof(Elf64_Dyn));
    if (n > ELF_MAX_DYN) n = ELF_MAX_DYN;

    Elf64_Dyn dyn[ELF_MAX_DYN];
    if (WJZKernel_vfs_seek(fd, (WJZKernel_off_t)dyn_off, 0) < 0) return -1;
    if (WJZKernel_vfs_read(fd, dyn, (WJZKernel_size_t)(n * sizeof(Elf64_Dyn)))
            != (WJZKernel_ssize_t)(n * sizeof(Elf64_Dyn))) return -1;

    uint64_t rela = 0, relasz = 0, relaent = sizeof(Elf64_Rela);
    uint64_t rel  = 0, relsz  = 0, relent  = sizeof(Elf64_Rel);

    for (int i = 0; i < n; i++) {
        switch (dyn[i].tag) {
        case DT_RELA:    rela    = dyn[i].val; break;
        case DT_RELASZ:  relasz  = dyn[i].val; break;
        case DT_RELAENT: relaent = dyn[i].val; break;
        case DT_REL:     rel     = dyn[i].val; break;
        case DT_RELSZ:   relsz   = dyn[i].val; break;
        case DT_RELENT:  relent  = dyn[i].val; break;
        case DT_NULL:    i = n;                break;   /* 结束标记 */
        default: break;
        }
    }

    if (relasz > ELF_MAX_RELOC_SZ || relsz > ELF_MAX_RELOC_SZ) return -1;

    /* RELA: 自带 addend, 最常见 */
    if (rela && relasz) {
        if (relaent < sizeof(Elf64_Rela)) return -1;
        for (uint64_t off = 0; off + sizeof(Elf64_Rela) <= relasz; off += relaent) {
            Elf64_Rela r;
            if (elf_read_va(task, &r, bias + rela + off, sizeof(r)) != 0) return -1;
            if ((uint32_t)(r.info & 0xFFFFFFFFu) == R_X86_64_RELATIVE) {
                if (elf_write_u64(task, bias + r.offset,
                                  bias + (uint64_t)r.addend) != 0) return -1;
            }
        }
    }

    /* REL: addend 藏在目标位置里, 是"就地加上 bias" */
    if (rel && relsz) {
        if (relent < sizeof(Elf64_Rel)) return -1;
        for (uint64_t off = 0; off + sizeof(Elf64_Rel) <= relsz; off += relent) {
            Elf64_Rel r;
            if (elf_read_va(task, &r, bias + rel + off, sizeof(r)) != 0) return -1;
            if ((uint32_t)(r.info & 0xFFFFFFFFu) == R_X86_64_RELATIVE) {
                uint64_t cur = 0;
                if (elf_read_va(task, &cur, bias + r.offset, sizeof(cur)) != 0) return -1;
                if (elf_write_u64(task, bias + r.offset, cur + bias) != 0) return -1;
            }
        }
    }

    return 0;
}

static int load_elf(WJZKernel_task_t *task, const char *path) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0 /* O_RDONLY */, 0);
    if (fd < 0) { elf_err("打不开文件", path); return -1; }

    int rc = -1;
    Elf64_Ehdr ehdr;

    if (WJZKernel_vfs_read(fd, &ehdr, sizeof(ehdr)) != (WJZKernel_ssize_t)sizeof(ehdr)) {
        elf_err("读不到 ELF 头 (文件太短或不是 ELF)", path);
        goto done;
    }

    /* ── 文件头校验: 后面所有解析都建立在这儿, 一个字段都不能含糊 ── */
    if (memcmp(ehdr.e_ident, ELFMAG, SELFMAG) != 0) {
        elf_err("ELF 魔数不对", path); goto done;
    }
    if (ehdr.e_ident[EI_CLASS] != ELFCLASS64) {
        elf_err("不是 ELF64 (32 位程序装载不了)", path); goto done;
    }
    if (ehdr.e_ident[EI_DATA] != ELFDATA2LSB) {
        elf_err("不是小端 ELF", path); goto done;
    }
    if (ehdr.e_machine != EM_X86_64) {
        elf_err("架构不是 x86_64", path); goto done;
    }
    if (ehdr.e_type != ET_EXEC && ehdr.e_type != ET_DYN) {
        elf_err("e_type 既不是 ET_EXEC 也不是 ET_DYN", path); goto done;
    }
    if (ehdr.e_phentsize != sizeof(Elf64_Phdr)) {
        elf_err("程序头大小不是 56 字节", path); goto done;
    }
    if (ehdr.e_phnum == 0 || ehdr.e_phnum > ELF_MAX_PHNUM) {
        elf_err("程序头数量异常", path); goto done;
    }
    if (ehdr.e_phoff < sizeof(Elf64_Ehdr)) {
        elf_err("程序头表偏移异常", path); goto done;
    }

    /* ET_DYN 搬到固定基址; ET_EXEC 用文件里的绝对地址 */
    uint64_t bias  = (ehdr.e_type == ET_DYN) ? ELF_PIE_BIAS : 0;
    uint64_t entry = bias + ehdr.e_entry;

    int loaded_seg = 0, has_interp = 0, entry_ok = 0;
    uint64_t phdr_va = 0, max_end = 0;

    /* ── 逐段装载 ── */
    for (uint16_t i = 0; i < ehdr.e_phnum; i++) {
        Elf64_Phdr ph;

        if (WJZKernel_vfs_seek(fd, (WJZKernel_off_t)(ehdr.e_phoff +
                                (uint64_t)i * ehdr.e_phentsize), 0) < 0) {
            elf_err("定位程序头失败", path); goto done;
        }
        if (WJZKernel_vfs_read(fd, &ph, sizeof(ph)) != (WJZKernel_ssize_t)sizeof(ph)) {
            elf_err("程序头读不全", path); goto done;
        }

        if (ph.p_type == PT_INTERP) { has_interp = 1; continue; }
        if (ph.p_type != PT_LOAD || ph.p_memsz == 0) continue;

        if (ph.p_filesz > ph.p_memsz) {
            elf_err("p_filesz > p_memsz (文件被改过?)", path); goto done;
        }

        /* 段地址必须在用户空间内: 否则等于让文件指定映射内核的哪片内存 */
        if (bias + ph.p_vaddr < ph.p_vaddr) {           /* 加 bias 溢出 */
            elf_err("段地址溢出", path); goto done;
        }
        uint64_t seg_va = bias + ph.p_vaddr;
        if (seg_va < ELF_USER_MIN || seg_va >= ELF_USER_MAX ||
            ph.p_memsz > ELF_USER_MAX - seg_va) {
            elf_err("段不在用户地址空间 (用户程序要链接到 0x8000400000 以上)", path);
            goto done;
        }

        uint32_t prot = 0x100;                          /* 用户态 */
        if (ph.p_flags & PF_R) prot |= WJZKERNEL_PROT_READ;
        if (ph.p_flags & PF_W) prot |= WJZKERNEL_PROT_WRITE;
        if (ph.p_flags & PF_X) prot |= WJZKERNEL_PROT_EXEC;

        uint64_t seg_end  = seg_va + ph.p_memsz;
        if (seg_end > max_end) max_end = seg_end;
        uint64_t file_end = seg_va + ph.p_filesz;       /* 有文件数据的那部分 */

        if (!phdr_va && ehdr.e_phoff >= ph.p_offset &&
            ehdr.e_phoff < ph.p_offset + ph.p_filesz) {
            phdr_va = bias + ph.p_vaddr + (ehdr.e_phoff - ph.p_offset);
        }

        if (entry >= seg_va && entry < seg_end) entry_ok = 1;

        /* 逐页: 分配 → 清 0 → 按页内偏移拷文件数据 → 映射 */
        for (uint64_t page_va = seg_va & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);
             page_va < seg_end;
             page_va += WJZKERNEL_PAGE_SIZE) {

            void *page = elf_page(task, page_va, prot);
            if (!page) {
                elf_err("分配/映射用户页失败 (物理内存不足?)", path); goto done;
            }

            /* 这一页和"文件里真的有数据"的范围求交, 只拷交叠的那一段。
             * 段的头和尾通常都不对齐页, 照 p_vaddr 直接整页拷会错位。 */
            uint64_t from = (page_va > seg_va) ? page_va : seg_va;
            uint64_t to   = (page_va + WJZKERNEL_PAGE_SIZE < file_end)
                            ? page_va + WJZKERNEL_PAGE_SIZE : file_end;

            if (to > from) {
                uint64_t len  = to - from;
                uint64_t dst  = (uint64_t)(uintptr_t)page + (from - page_va);
                uint64_t foff = ph.p_offset + (from - seg_va);

                if (WJZKernel_vfs_seek(fd, (WJZKernel_off_t)foff, 0) < 0) {
                    elf_err("定位段数据偏移失败", path); goto done;
                }
                if (WJZKernel_vfs_read(fd, (void *)(uintptr_t)dst, len)
                        != (WJZKernel_ssize_t)len) {
                    elf_err("段数据读不全 (文件被截断?)", path); goto done;
                }
            }
        }

        loaded_seg++;
    }

    if (loaded_seg == 0) { elf_err("没有可装载的 PT_LOAD 段", path); goto done; }
    if (!entry_ok)       { elf_err("入口地址不在任何可装载段里", path); goto done; }

    /* 堆必须从 ELF 镜像结束之后开始: 完整 CPython 的 BSS 远大于旧版固定的
     * 4MB 偏移, 还从 0x8000800000 起 brk 会直接和镜像数据打架。 */
    uint64_t heap_min = (max_end + 0xFFFFFULL) & ~0xFFFFFULL;
    if (heap_min < WJZKERNEL_USER_CODE_BASE + 0x400000)
        heap_min = WJZKERNEL_USER_CODE_BASE + 0x400000;
    task->heap_base = heap_min;
    task->heap_size = 0;
    task->brk = task->heap_base;

    /* ── PIE 的重定位 (ET_EXEC 不需要) ── */
    if (ehdr.e_type == ET_DYN) {
        if (elf_relocate(task, fd, &ehdr, bias) != 0) {
            elf_err("重定位表处理失败", path); goto done;
        }
    }

    /* 装载成功: 入口 + "是不是 Linux 程序" */
    task->regs.rip   = entry;
    task->user_entry = entry;

    /* 判断依据是 EI_OSABI (目标 OS ABI), 或者带 PT_INTERP (要动态链接器)。
     * 以前用的是 e_machine == x86_64 —— 那判的是"目标架构", 我们自己编的
     * 程序全会被标成 Linux ELF; 反过来 AArch64 的在这儿根本跑不起来。 */
    task->is_linux_elf = (ehdr.e_ident[EI_OSABI] == ELFOSABI_LINUX) ||
                           has_interp || (ehdr.e_type == ET_DYN);
    task->elf_phdr = phdr_va;
    task->elf_phent = ehdr.e_phentsize;
    task->elf_phnum = ehdr.e_phnum;

    if (task->is_linux_elf) {
        extern uint64_t wjz_linux_syscall_handler(uint64_t *regs);
        task->linux_syscall_handler = (void *)(uintptr_t)wjz_linux_syscall_handler;
    }

    rc = 0;

done:
    WJZKernel_vfs_close(fd);
    return rc;
}

/* 给装载好的 ELF 任务伪造"进环 3"的中断帧 —— 没有这一帧, 任务切上来
 * 也没有返回现场, sched_switch 只能拿回旧的 rsp, 程序永远起不来。
 * 栈布局必须与 boot.S 的 isr_common / usermode.c 的 build_user_frame 一致:
 *   低地址 [15 个通用寄存器][int_no][error_code][rip][cs][rflags][rsp][ss] 高地址 */
static void elf_build_frame(WJZKernel_task_t *task) {
    uint64_t *sp = (uint64_t *)(uintptr_t)task->kstack_top;

    *--sp = 0x23;                       /* ss     = 用户数据段 | RPL3 */
    *--sp = task->user_stack_top;       /* rsp */
    *--sp = 0x202;                      /* rflags: IF=1, bit1 恒 1 */
    *--sp = 0x1B;                       /* cs     = 用户代码段 | RPL3 */
    *--sp = task->user_entry;           /* rip    = ELF 入口 */
    *--sp = 0;                          /* error_code */
    *--sp = 0;                          /* int_no */
    for (int i = 0; i < 15; i++)
        *--sp = 0;                      /* rax..r15 */

    task->kstack_rsp = (uint64_t)(uintptr_t)sp;
}

/* 把一段数据写到用户虚拟地址 (通过该任务的页表找到物理页, 用直映射写) */
static int task_write_va(WJZKernel_task_t *task, uint64_t va, const void *src, uint64_t len) {
    const uint8_t *s = (const uint8_t *)src;
    while (len > 0) {
        uint64_t *pte = elf_pte(task, va);
        if (!pte || !(*pte & ELF_PTE_PRESENT)) return -1;
        uint64_t off = va & 0xFFF;
        uint64_t n = WJZKERNEL_PAGE_SIZE - off;
        if (n > len) n = len;
        memcpy((void *)(uintptr_t)((*pte & ~0xFFFULL) + off), s, n);
        s += n; va += n; len -= n;
    }
    return 0;
}

/* 给任务用户栈留出空间并逐页映射; 失败时返回 -1 */
static int task_alloc_user_stack(WJZKernel_task_t *task, uint64_t size) {
    task->stack_base = WJZKERNEL_USER_STACK_TOP;
    task->stack_size = size;
    uint64_t mapped = 0;
    for (uint64_t off = 0; off < size; off += WJZKERNEL_PAGE_SIZE) {
        void *page = WJZKernel_mm_alloc_pages(0);
        if (!page) return -1;
        memset(page, 0, WJZKERNEL_PAGE_SIZE);
        if (WJZKernel_vmm_map(task->vmm,
                              task->stack_base - size + off,
                              (uint64_t)(uintptr_t)page,
                              WJZKERNEL_PAGE_SIZE,
                              WJZKERNEL_PROT_READ | WJZKERNEL_PROT_WRITE | 0x100) != 0) {
            WJZKernel_mm_free_pages(page, 0);
            return -1;
        }
        mapped += WJZKERNEL_PAGE_SIZE;
    }
    (void)mapped;
    task->user_stack_top = task->stack_base;
    task->regs.rsp = task->user_stack_top;
    return 0;
}

/* 按 Linux 进程启动栈格式写: argc, argv[], NULL, envp[], NULL, auxv[]。
 * 这是 musl static-pie 的 _start / _dlstart 能拿到 AT_PHDR、AT_RANDOM 与
 * sys.argv 的前提。返回初始用户 RSP, 0 表示失败。 */
static uint64_t task_build_startup_stack(WJZKernel_task_t *task, const char *path,
                                         char *const argv[], char *const envp[]) {
    int argc = 0;
    while (argv && argv[argc] && argc < 32) argc++;
    int envc = 0;
    while (envp && envp[envc] && envc < 32) envc++;

    uint64_t sp = task->user_stack_top;
    uint64_t arg_va[32], env_va[32];

    /* 先放 16 字节随机数 (AT_RANDOM), 再放字符串; 都在栈顶附近 */
    uint8_t rnd[16];
    uint64_t seed = WJZKernel_timer_monotonic_ns() ^ ((uint64_t)task->pid << 32);
    for (int i = 0; i < 16; i++) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        rnd[i] = (uint8_t)(seed >> 33);
    }
    sp -= 16;
    uint64_t rnd_va = sp;
    if (task_write_va(task, sp, rnd, 16) != 0) return 0;

#define PUSH_CSTR(dst_va, str) do { \
        const char *_s = (str); \
        size_t _n = strlen(_s) + 1; \
        sp -= (uint64_t)_n; \
        if (task_write_va(task, sp, _s, _n) != 0) return 0; \
        (dst_va) = sp; \
    } while (0)

    uint64_t execfn_va = 0, platform_va = 0;
    PUSH_CSTR(execfn_va, path ? path : "/python/python");
    PUSH_CSTR(platform_va, "x86_64");

    for (int i = envc - 1; i >= 0; i--) PUSH_CSTR(env_va[i], envp[i]);
    for (int i = argc - 1; i >= 0; i--) PUSH_CSTR(arg_va[i], argv[i]);
#undef PUSH_CSTR

    sp &= ~0xFULL;

    typedef struct { uint64_t key, val; } aux_t;
    aux_t aux[20];
    int na = 0;
#define ADD_AUX(_k, _v) do { aux[na].key = (_k); aux[na].val = (_v); na++; } while (0)
    ADD_AUX(3, task->elf_phdr);          /* AT_PHDR */
    ADD_AUX(4, task->elf_phent);         /* AT_PHENT */
    ADD_AUX(5, task->elf_phnum);         /* AT_PHNUM */
    ADD_AUX(6, WJZKERNEL_PAGE_SIZE);     /* AT_PAGESZ */
    ADD_AUX(7, 0);                       /* AT_BASE */
    ADD_AUX(8, 0);                       /* AT_FLAGS */
    ADD_AUX(9, task->user_entry);        /* AT_ENTRY */
    ADD_AUX(11, 0); ADD_AUX(12, 0);      /* UID / EUID */
    ADD_AUX(13, 0); ADD_AUX(14, 0);      /* GID / EGID */
    ADD_AUX(15, platform_va);            /* AT_PLATFORM */
    ADD_AUX(16, 0); ADD_AUX(26, 0);      /* HWCAP / HWCAP2 */
    ADD_AUX(17, 100);                    /* AT_CLKTCK */
    ADD_AUX(23, 0);                      /* AT_SECURE */
    ADD_AUX(25, rnd_va);                 /* AT_RANDOM */
    ADD_AUX(31, execfn_va);              /* AT_EXECFN */
    ADD_AUX(0, 0);                       /* AT_NULL */
#undef ADD_AUX

    /* 整个启动表 (auxv/envp/argv/argc) 的总字节数按 16 对齐补齐:
     * 入口处 %rsp 必须 16 字节对齐, 但 argc 为奇数时表长是 8 mod 16。
     * 以前直接在压完 argc 后 `sp &= ~0xF`, 会把 sp 往下挪 8 字节,
     * 导致 _start 从 argc 前面读值 —— argc=2 时刚好对齐才没暴露,
     * `python -c ...` (argc=3) 和交互式 `python` (argc=1) 一启动就在
     * musl __init_libc 里把 argv[0] 读成 1/3 然后崩溃。 */
    uint64_t tail = (uint64_t)na * 16 + 8 + (uint64_t)envc * 8 + 8
                  + (uint64_t)argc * 8 + 8;
    sp -= (16 - (tail & 15)) & 15;

    /* 从高地址往低地址压下 auxv, envp NULL, envp[], argv NULL, argv[], argc */
    for (int i = na - 1; i >= 0; i--) {
        sp -= 16;
        if (task_write_va(task, sp, &aux[i], 16) != 0) return 0;
    }
    uint64_t zero = 0;
    sp -= 8; if (task_write_va(task, sp, &zero, 8) != 0) return 0;       /* envp NULL */
    for (int i = envc - 1; i >= 0; i--) {
        sp -= 8; if (task_write_va(task, sp, &env_va[i], 8) != 0) return 0;
    }
    sp -= 8; if (task_write_va(task, sp, &zero, 8) != 0) return 0;       /* argv NULL */
    for (int i = argc - 1; i >= 0; i--) {
        sp -= 8; if (task_write_va(task, sp, &arg_va[i], 8) != 0) return 0;
    }
    uint64_t argc64 = (uint64_t)argc;
    sp -= 8; if (task_write_va(task, sp, &argc64, 8) != 0) return 0;

    return sp;
}

/* 默认 x87/SSE 状态: FCW=0x037F, MXCSR=0x1F80, 其余清零 */
static void task_fpu_reset(WJZKernel_task_t *task) {
    memset(task->fpu_state, 0, sizeof(task->fpu_state));
    task->fpu_state[0] = 0x7F;
    task->fpu_state[1] = 0x03;
    task->fpu_state[24] = 0x80;
    task->fpu_state[25] = 0x1F;
}

/* ═══════════════════════════════════════════════════════════════
 *  创建进程 (替代 fork + exec)
 * ═══════════════════════════════════════════════════════════════ */

WJZKernel_task_t *WJZKernel_task_create(const char *path, char *const argv[],
                             char *const envp[]) {
    /* 复用已经回收的槽位：反复开关 GUI 应用不能把 128 个任务槽用光 */
    WJZKernel_task_t *task = NULL;
    int appended = 0;
    for (int i = 1; i < g_task_count; i++) {
        if (g_tasks[i].state == WJZKERNEL_TASK_DEAD && !g_tasks[i].vmm &&
            !g_tasks[i].kstack_top) {
            task = &g_tasks[i];
            task_unlink(task);
            break;
        }
    }
    if (!task) {
        if (g_task_count >= MAX_TASKS) return NULL;
        task = &g_tasks[g_task_count++];
        appended = 1;
    }
    memset(task, 0, sizeof(*task));

    task->pid = g_next_pid++;
    task->ppid = g_current ? g_current->pid : 0;
    task->state = WJZKERNEL_TASK_READY;
    /* memset 之后 sched_state 是 0 (RUNNING); sched_add 会以为它正在跑
     * 而拒绝入队。新建任务一律从 BLOCKED 起步。 */
    task->sched_state = WJZKERNEL_TASK_BLOCKED;
    task->priority = 16;  /* 默认优先级 */

    if (path) {
        strncpy(task->exe_path, path, sizeof(task->exe_path) - 1);
        /* 从路径提取名称 */
        const char *name = strrchr(path, '/');
        strncpy(task->name, name ? name + 1 : path, sizeof(task->name) - 1);
    }

    /* 创建地址空间 */
    task->vmm = WJZKernel_vmm_create();
    if (!task->vmm) {
        if (appended) g_task_count--;
        else task->state = WJZKERNEL_TASK_DEAD;
        return NULL;
    }

    /* 内核栈: 从环 3 进来时的落脚点 (16 页 = 64KB)。
     * 16KB 不够: 用户程序走系统调用时可能深到 libchewing 的栈帧。
     * 必须物理连续, 且要高地址向下用 —— 这里直接拿物理地址当栈顶
     * (直映射, 虚拟 == 物理)。 */
    void *kstk = WJZKernel_mm_alloc_pages(KSTACK_ORDER);
    if (kstk) {
        task->kstack_top = (uint64_t)(uintptr_t)kstk + KSTACK_PAGES * WJZKERNEL_PAGE_SIZE;
        task->kstack_top &= ~0xFULL;
        task->kstack_rsp = 0;
    }

    task->fs_base = 0;
    {
        WJZKernel_task_t *cur = WJZKernel_task_current();
        if (cur && cur->cwd[0]) {
            strncpy(task->cwd, cur->cwd, sizeof(task->cwd) - 1);
            task->cwd[sizeof(task->cwd) - 1] = '\0';
        } else {
            task->cwd[0] = '/';
            task->cwd[1] = '\0';
        }
    }
    task_fpu_reset(task);

    /* 默认堆 (加载 ELF 后会被抬到镜像末尾之后) */
    task->heap_base = WJZKERNEL_USER_CODE_BASE + 0x400000;
    task->heap_size = 0;
    task->brk = task->heap_base;

    if (path) {
        if (load_elf(task, path) != 0) {
            /* 段页、页表、用户栈、内核栈都已经分配出去了, 统一交给 reap 收。 */
            WJZKernel_task_reap(task);
            if (appended) g_task_count--;
            return NULL;
        }
        /* 装载成功: 变成一个真能跑起来的环 3 任务 */
        task->is_user = true;

        /* Linux 程序 (尤其 CPython) 需要大得多的用户栈; 原生小应用保持 256KB */
        uint64_t stksz = task->is_linux_elf ? (4ULL * 1024 * 1024) : (256ULL * 1024);
        if (task_alloc_user_stack(task, stksz) != 0) {
            WJZKernel_task_reap(task);
            if (appended) g_task_count--;
            return NULL;
        }

        uint64_t sp = task->user_stack_top;
        if (task->is_linux_elf) {
            char *defargv[2];
            char *defenv[12];
            if (!argv) { defargv[0] = (char *)path; defargv[1] = NULL; argv = defargv; }
            if (!envp) {
                defenv[0] = "PYTHONHOME=/python";
                defenv[1] = "PYTHONPATH=/python/lib/python315.zip";
                defenv[2] = "PYTHONUTF8=1";
                defenv[3] = "PYTHONIOENCODING=utf-8";
                defenv[4] = "PYTHON_BASIC_REPL=1";
                defenv[5] = "PYTHONBASIC_REPL=1";
                defenv[6] = "PYTHONUNBUFFERED=1";
                defenv[7] = "PYTHONDONTWRITEBYTECODE=1";
                defenv[8] = "HOME=/";
                defenv[9] = "TERM=dumb";
                defenv[10] = "PATH=/bin:/python/bin";
                defenv[11] = NULL;
                envp = defenv;
            }
            sp = task_build_startup_stack(task, path, argv, envp);
            if (!sp) {
                WJZKernel_task_reap(task);
                if (appended) g_task_count--;
                return NULL;
            }
        }
        task->user_stack_top = sp;
        task->regs.rsp    = task->user_stack_top;
        task->regs.cs     = 0x1B;
        task->regs.ss     = 0x23;
        task->regs.rflags = 0x202;
        elf_build_frame(task);
    } else {
        /* fork 占位: 给一个普通大小的用户栈, 避免旧逻辑空指针 */
        if (task_alloc_user_stack(task, 256ULL * 1024) != 0) {
            WJZKernel_task_reap(task);
            if (appended) g_task_count--;
            return NULL;
        }
    }

    /* 复制父进程的文件描述符 */
    if (g_current) {
        for (int i = 0; i < WJZKERNEL_MAX_FD; i++) {
            task->fds[i] = g_current->fds[i];
            if (task->fds[i]) task->fds[i]->ref_count++;
        }
    }

    /* 建立父子关系 */
    if (g_current) {
        task->next_sibling = g_current->first_child;
        g_current->first_child = task;
    }
    task->parent = g_current;

    /* 创建时间 */
    task->create_time = WJZKernel_timer_monotonic_ns();

    hash_insert(task);
    return task;
}

/* ═══════════════════════════════════════════════════════════════
 *  资源回收
 * ═══════════════════════════════════════════════════════════════ */

/* 释放一个不再运行的任务的用户页、页表、内核栈。
 * 绝不能在任务自己的内核栈上调用 —— 最后一行会把脚下的栈还给分配器。 */
void WJZKernel_task_reap(WJZKernel_task_t *task) {
    if (!task) return;

    if (task->vmm && task->vmm->pml4) {
        /* 从 PML4[1] 开始: PML4[0] 是内核共享的 4GB 直映射,
         * 那些页表在 boot.S 的 .bss 里, 释放它们等于毁掉内核。 */
        for (int p4 = 1; p4 < 512; p4++) {
            if (!(task->vmm->pml4[p4] & 1)) continue;
            uint64_t *pdpt = (uint64_t *)(task->vmm->pml4[p4] & ~0xFFFULL);
            for (int p3 = 0; p3 < 512; p3++) {
                if (!(pdpt[p3] & 1)) continue;
                uint64_t *pd = (uint64_t *)(pdpt[p3] & ~0xFFFULL);
                for (int p2 = 0; p2 < 512; p2++) {
                    if (!(pd[p2] & 1)) continue;
                    if (pd[p2] & 0x80) {           /* 2MB 大页 */
                        WJZKernel_mm_free_pages((void *)(pd[p2] & ~0x1FFFFF), 0);
                    } else {
                        uint64_t *pt = (uint64_t *)(pd[p2] & ~0xFFFULL);
                        for (int p1 = 0; p1 < 512; p1++) {
                            if (pt[p1] & 1)
                                WJZKernel_mm_free_pages((void *)(pt[p1] & ~0xFFFULL), 0);
                        }
                        WJZKernel_mm_free_pages(pt, 0);
                    }
                }
                WJZKernel_mm_free_pages(pd, 0);
            }
            WJZKernel_mm_free_pages(pdpt, 0);
        }
        WJZKernel_mm_free_pages(task->vmm->pml4, 0);
        WJZKernel_mm_free_pages(task->vmm, 0);
        task->vmm = NULL;
    }

    if (task->kstack_top) {
        WJZKernel_mm_free_pages((void *)(uintptr_t)(task->kstack_top
                                  - KSTACK_PAGES * WJZKERNEL_PAGE_SIZE), KSTACK_ORDER);
        task->kstack_top = 0;
        task->kstack_rsp = 0;
    }

    task->state = WJZKERNEL_TASK_DEAD;
    task->sched_state = WJZKERNEL_TASK_DEAD;
    /* 已回收的任务不再可查找，也不再挂在父进程的子进程链表里；
     * 槽位可以在下一次 task_create 时安全复用。 */
    hash_remove(task);
    task_unlink(task);
}

/* ═══════════════════════════════════════════════════════════════
 *  退出进程 (替代 exit)
 * ═══════════════════════════════════════════════════════════════ */

/* 子进程下线时叫醒可能在等它的父进程。
 * 正常退出走 task_exit, 异常退出走 idt.c 的故障处理 —— 两条路径都得调,
 * 否则"用户程序崩了"会变成"shell 也一起卡死"。 */
void WJZKernel_task_notify_parent(WJZKernel_task_t *task) {
    if (!task || !task->parent) return;
    task->parent->signal_pending |= (1ULL << 17);
    if (task->parent->state == WJZKERNEL_TASK_BLOCKED) {
        task->parent->state = WJZKERNEL_TASK_READY;
        WJZKernel_sched_add(task->parent);
    }
}

void WJZKernel_task_exit(WJZKernel_task_t *task, int exit_code) {
    if (!task) return;
    if (task->state == WJZKERNEL_TASK_ZOMBIE ||
        task->state == WJZKERNEL_TASK_DEAD) return;

    task->state = WJZKERNEL_TASK_ZOMBIE;
    task->exit_code = exit_code;

    /* 关闭所有文件描述符 */
    for (int i = 0; i < WJZKERNEL_MAX_FD; i++) {
        if (task->fds[i]) {
            WJZKernel_vfs_close(i);
            task->fds[i] = NULL;
        }
    }

    /* 它可能还排在就绪队列里 (被 kill 的时候) —— 先摘出来,
     * 否则调度器会挑到一个已经退出的任务。 */
    if (task->sched_state == WJZKERNEL_TASK_READY)
        WJZKernel_sched_remove(task);

    /* 别人退出: 现在就能回收。
     * 自己退出: 还在这条内核栈上跑, 页表和栈必须等父进程 wait 时再收,
     * 否则等于把自己脚下的地板拆了。 */
    if (task != g_current)
        WJZKernel_task_reap(task);

    /* 通知父进程 (SIGCHLD) */
    WJZKernel_task_notify_parent(task);

    /* 当前任务退出: 只置标志, 由系统调用入口在返回时切走 */
    if (task == g_current)
        WJZKernel_sched_need_resched();
}

/* ═══════════════════════════════════════════════════════════════
 *  0 号任务: 正在跑的内核态代码 (shell)
 * ═══════════════════════════════════════════════════════════════ */

WJZKernel_task_t *WJZKernel_task_register_kernel(const char *name) {
    if (g_task_count >= MAX_TASKS) return NULL;

    WJZKernel_task_t *task = &g_tasks[g_task_count++];
    memset(task, 0, sizeof(*task));

    task->pid = 0;                    /* 0 号固定给内核/shell */
    task->ppid = 0;
    task->state = WJZKERNEL_TASK_RUNNING;
    task->sched_state = WJZKERNEL_TASK_RUNNING;
    task->priority = 16;
    task->is_user = false;
    task->fs_base = 0;
    task_fpu_reset(task);
    if (name) strncpy(task->name, name, sizeof(task->name) - 1);

    void *kstk = WJZKernel_mm_alloc_pages(KSTACK_ORDER);
    if (kstk) {
        task->kstack_top = (uint64_t)(uintptr_t)kstk + KSTACK_PAGES * WJZKERNEL_PAGE_SIZE;
        task->kstack_top &= ~0xFULL;
    }

    task->create_time = WJZKernel_timer_monotonic_ns();

    g_current = task;
    hash_insert(task);
    return task;
}

/* ═══════════════════════════════════════════════════════════════
 *  等待所有子进程结束
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_task_wait_all(void) {
    WJZKernel_task_t *self = g_current;
    if (!self) return;

    for (;;) {
        int alive = 0;
        WJZKernel_task_t *child = self->first_child;
        while (child) {
            WJZKernel_task_t *next = child->next_sibling;
            if (child->state == WJZKERNEL_TASK_ZOMBIE) {
                WJZKernel_task_reap(child);   /* 已切走, 栈/页表可以收了 */
            } else if (child->state != WJZKERNEL_TASK_DEAD) {
                alive++;
            }
            child = next;
        }
        if (!alive) break;

        /* 阻塞自己, 让出 CPU (走 int 0x20, 返回时已被切回) */
        self->state = WJZKERNEL_TASK_BLOCKED;
        WJZKernel_sched_yield();
        self->state = WJZKERNEL_TASK_RUNNING;
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  等待子进程 (替代 waitpid)
 * ═══════════════════════════════════════════════════════════════ */

WJZKernel_pid_t WJZKernel_task_wait(WJZKernel_pid_t pid, int *status, int options) {
    WJZKernel_task_t *self = WJZKernel_task_current();
    if (!self) return -1;

    /* WNOHANG = 1 */
    bool nohang = (options & 1);

    WJZKernel_task_t *child;
retry:
    /* 查找匹配的僵尸子进程 */
    child = self->first_child;
    while (child) {
        if (child->state == WJZKERNEL_TASK_ZOMBIE) {
            if (pid == -1 || pid == child->pid) {
                if (status) *status = (int)child->exit_code;
                WJZKernel_pid_t cpid = child->pid;

                /* 清理子进程: 释放内核栈和页表 */
                if (child->vmm) {
                    /* 页表已在 WJZKernel_task_exit 中释放 */
                }
                /* 标记任务槽为可用 */
                task_unlink(child);
                hash_remove(child);
                memset(child, 0, sizeof(WJZKernel_task_t));
                child->state = WJZKERNEL_TASK_DEAD;

                return cpid;
            }
        }
        child = child->next_sibling;
    }

    /* 没有僵尸子进程 */
    if (nohang) return 0;

    /* 阻塞等待 */
    self->state = WJZKERNEL_TASK_BLOCKED;
    WJZKernel_sched_remove(self);
    WJZKernel_sched_yield();

    /* 被唤醒后重试 */
    goto retry;
}

/* ═══════════════════════════════════════════════════════════════
 *  发送信号 (替代 kill)
 * ═══════════════════════════════════════════════════════════════ */

int WJZKernel_task_kill(WJZKernel_pid_t pid, int signal) {
    WJZKernel_task_t *task = WJZKernel_task_find(pid);
    if (!task) return -1;

    if (signal == 9) {  /* SIGKILL */
        WJZKernel_task_exit(task, 128 + signal);
    } else {
        task->signal_pending |= (1ULL << signal);
        /* 如果任务在阻塞中，唤醒它 */
        if (task->state == WJZKERNEL_TASK_BLOCKED) {
            task->state = WJZKERNEL_TASK_READY;
            WJZKernel_sched_add(task);
        }
    }

    return 0;
}
