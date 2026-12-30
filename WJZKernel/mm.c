/*
 * mm.c — WJZOS 内核内存管理
 * 页分配器 + 虚拟内存管理
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

/* ═══════════════════════════════════════════════════════════════
 *  页分配器 (Buddy System)
 * ═══════════════════════════════════════════════════════════════ */

#define MAX_ORDER 13  /* 最大 2^13 = 8192 页 = 32MB (完整 CPython 二进制/标准库 zip 需要) */

static struct {
    /* 空闲链表: free_list[order] → 该 order 的空闲块链表 */
    struct free_block {
        struct free_block *next;
        uint64_t           order;
    } *free_list[MAX_ORDER + 1];

    /* 位图: 记录每对 buddy 的合并状态 */
    uint64_t *bitmap;

    uint64_t base_addr;      /* 物理内存起始 */
    uint64_t total_pages;
    uint64_t free_pages;
    uint64_t bitmap_size;
} mm;

/* 页对齐 */
static uint64_t page_align(uint64_t addr) {
    return (addr + WJZKERNEL_PAGE_SIZE - 1) & ~(WJZKERNEL_PAGE_SIZE - 1);
}

/* 获取 buddy 地址 */
static uint64_t buddy_addr(uint64_t addr, int order) {
    uint64_t size = WJZKERNEL_PAGE_SIZE << order;
    return addr ^ size;
}

/* 从位图获取/设置 buddy 状态 */
static bool buddy_is_split(uint64_t addr, int order) {
    uint64_t idx = (addr - mm.base_addr) / (WJZKERNEL_PAGE_SIZE << order);
    return (mm.bitmap[idx / 64] >> (idx % 64)) & 1;
}

static void buddy_set_split(uint64_t addr, int order) {
    uint64_t idx = (addr - mm.base_addr) / (WJZKERNEL_PAGE_SIZE << order);
    mm.bitmap[idx / 64] |= (1ULL << (idx % 64));
}

static void buddy_clear_split(uint64_t addr, int order) {
    uint64_t idx = (addr - mm.base_addr) / (WJZKERNEL_PAGE_SIZE << order);
    mm.bitmap[idx / 64] &= ~(1ULL << (idx % 64));
}

/* ═══════════════════════════════════════════════════════════════
 *  物理内存区域 (来自 multiboot2 内存图)
 *
 *  以前这里硬性只管理低 128MB —— 因为建空闲链的方式是"从 mem_base
 *  起每 1MB 盲写一个 free_block", 真机内存图在高地址有 MMIO 空洞,
 *  写进去就踩设备。所以那时候"最高只认到 128MB 内存"。
 *
 *  现在改成按内存图里真正可用的区段分别建链:
 *    - 每个可用区段各自从 1MB 块对齐处开始切成 2^MAX_ORDER 的块
 *    - 回收合并时只允许和同一区段内的 buddy 合并, 绝不跨空洞
 *    - 上界仍然是 4GB, 因为 boot.S 只 identity map 了 4GB
 * ═══════════════════════════════════════════════════════════════ */

#define MM_MAX_REGIONS 16
#define MM_MAX_PHYS    0x100000000ULL      /* 4GB: 页表直映射上限 */

static WJZKernel_mem_region_t g_regions[MM_MAX_REGIONS];
static int      g_nregions;
static uint64_t g_span_end;                /* 位图覆盖到的最高地址 */

/* ── 保留区 ──
 * GRUB 把 initrd 当 module 放在可用内存里; 分配器建空闲链时会往每个
 * 1MB 块的头部写 {next, order} (16 字节), 而且随后可以把这块直接发出去。
 * 所以在 mm_init_regions 之前登记保留区, 建链时整块跳过:
 * initrd 的数据在被读走之前一个字都不会被踩。 */
#define MM_MAX_RESERVE 4

typedef struct { uint64_t base, size; } mm_reserve_t;

static mm_reserve_t g_reserved[MM_MAX_RESERVE];
static int          g_nreserved;

void WJZKernel_mm_reserve(uint64_t base, uint64_t size) {
    if (!size || g_nreserved >= MM_MAX_RESERVE) return;
    if (base >= MM_MAX_PHYS) return;
    if (size > MM_MAX_PHYS - base) size = MM_MAX_PHYS - base;

    g_reserved[g_nreserved].base = base & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);
    g_reserved[g_nreserved].size = (size + WJZKERNEL_PAGE_SIZE - 1) &
                                   ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);
    g_nreserved++;
}

static int mm_is_reserved(uint64_t start, uint64_t end) {
    for (int i = 0; i < g_nreserved; i++) {
        uint64_t lo = g_reserved[i].base;
        uint64_t hi = lo + g_reserved[i].size;
        if (start < hi && lo < end) return 1;
    }
    return 0;
}

/* 判断两个物理地址是否落在同一个连续可用区段里。
 * buddy 合并必须过这一关, 否则会把空洞另一侧的内存并进来。 */
static int same_region(uint64_t a, uint64_t b) {
    for (int i = 0; i < g_nregions; i++) {
        uint64_t lo = g_regions[i].base;
        uint64_t hi = lo + g_regions[i].size;
        if (a >= lo && a < hi) return (b >= lo && b < hi);
    }
    return 0;
}

void WJZKernel_mm_init(uint64_t mem_base, uint64_t mem_size) {
    WJZKernel_mem_region_t r;
    r.base = mem_base;
    r.size = mem_size;
    WJZKernel_mm_init_regions(&r, 1);
}

void WJZKernel_mm_init_regions(const WJZKernel_mem_region_t *regions, int n) {
    extern char _end[];  /* 链接器符号: 内核映像结束 */

    g_nregions = 0;
    g_span_end = 0;

    for (int i = 0; i < n && g_nregions < MM_MAX_REGIONS; i++) {
        uint64_t base = regions[i].base & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);
        uint64_t size = regions[i].size & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);
        if (!size) continue;

        /* 低 1MB 是 BIOS/实模式/VGA 的保留区, 不能用 */
        if (base < 0x100000) {
            uint64_t cut = 0x100000 - base;
            if (cut >= size) continue;
            base += cut;
            size -= cut;
        }
        if (base >= MM_MAX_PHYS) continue;
        if (size > MM_MAX_PHYS - base) size = MM_MAX_PHYS - base;

        /* 太小的碎片不要 (连一个 1MB 块都放不下) */
        if (size < (WJZKERNEL_PAGE_SIZE << MAX_ORDER)) continue;

        g_regions[g_nregions].base = base;
        g_regions[g_nregions].size = size;
        g_nregions++;
        if (base + size > g_span_end) g_span_end = base + size;
    }

    /* 内存图拿不到 (老 bootloader / 解析失败): 退回 64MB */
    if (g_nregions == 0) {
        g_regions[0].base = 0x100000;
        g_regions[0].size = 64ULL * 1024 * 1024;
        g_nregions = 1;
        g_span_end = g_regions[0].base + g_regions[0].size;
    }

    /* 内存图通常按地址升序, 但不能依赖: 位图下标是 (addr - base_addr),
     * 万一出现更低地址的区段, 减法会下溢成巨大下标写坏内存。取最小值。 */
    mm.base_addr = g_regions[0].base;
    for (int i = 1; i < g_nregions; i++)
        if (g_regions[i].base < mm.base_addr) mm.base_addr = g_regions[i].base;

    /* 位图覆盖 [base_addr, span_end) 整个跨度 (含空洞), 这样下标就是
     * 纯地址运算, 不必为区段编号另建映射。 */
    uint64_t span_pages = (g_span_end - mm.base_addr) / WJZKERNEL_PAGE_SIZE;
    mm.bitmap_size = (span_pages / 8 + WJZKERNEL_PAGE_SIZE - 1)
                   & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);
    mm.bitmap = (uint64_t *)page_align((uint64_t)_end);
    memset(mm.bitmap, 0, mm.bitmap_size);

    for (int i = 0; i <= MAX_ORDER; i++)
        mm.free_list[i] = NULL;

    /* /proc/meminfo 和 info 里的"总量"按真正可用的页数算 */
    mm.total_pages = 0;
    for (int i = 0; i < g_nregions; i++)
        mm.total_pages += g_regions[i].size / WJZKERNEL_PAGE_SIZE;
    mm.free_pages = 0;

    /* 空闲链从"内核映像 + 位图"之后开始, 否则第一次分配就会把内核
     * 自己的代码当空闲页发出去。 */
    uint64_t max_block  = WJZKERNEL_PAGE_SIZE << MAX_ORDER;
    uint64_t kernel_end = page_align((uint64_t)_end) + mm.bitmap_size;

    for (int i = 0; i < g_nregions; i++) {
        uint64_t start = g_regions[i].base;
        uint64_t end   = g_regions[i].base + g_regions[i].size;

        if (start < kernel_end) start = kernel_end;
        /* 块必须按块大小对齐: buddy_addr() 是按块大小做异或的 */
        start = (start + max_block - 1) & ~(max_block - 1);
        end   = end & ~(max_block - 1);

        for (uint64_t addr = start; addr + max_block <= end; addr += max_block) {
            /* 保留区 (initrd / module) 整块不给分配器, 连链头都不写 */
            if (mm_is_reserved(addr, addr + max_block)) {
                mm.total_pages -= max_block / WJZKERNEL_PAGE_SIZE;
                continue;
            }

            struct free_block *blk = (struct free_block *)addr;
            blk->next = mm.free_list[MAX_ORDER];
            blk->order = MAX_ORDER;
            mm.free_list[MAX_ORDER] = blk;
            mm.free_pages += (WJZKERNEL_PAGE_SIZE << MAX_ORDER) / WJZKERNEL_PAGE_SIZE;
        }
    }
}

int WJZKernel_mm_region_count(void) { return g_nregions; }

int WJZKernel_mm_region_info(int i, uint64_t *base, uint64_t *size) {
    if (i < 0 || i >= g_nregions) return -1;
    if (base) *base = g_regions[i].base;
    if (size) *size = g_regions[i].size;
    return 0;
}


/* 供 /proc/meminfo 读取 (main.c 中以 extern 声明) */
uint64_t WJZKernel_mm_total_pages(void) {
    return mm.total_pages;
}

uint64_t WJZKernel_mm_free_pages_count(void) {
    return mm.free_pages;
}

void *WJZKernel_mm_alloc_pages(int order) {
    if (order < 0 || order > MAX_ORDER) return NULL;

    /* 查找最小的有空闲块的 order */
    int o = order;
    while (o <= MAX_ORDER && !mm.free_list[o]) o++;
    if (o > MAX_ORDER) return NULL;

    /* 取出一个块 */
    struct free_block *blk = mm.free_list[o];
    mm.free_list[o] = blk->next;

    /* 拆分到目标 order */
    while (o > order) {
        o--;
        uint64_t buddy = buddy_addr((uint64_t)blk, o);
        struct free_block *b = (struct free_block *)buddy;
        b->next = mm.free_list[o];
        b->order = o;
        mm.free_list[o] = b;
        buddy_set_split((uint64_t)blk, o);
    }

    mm.free_pages -= (1 << order);
    return (void *)blk;
}

void WJZKernel_mm_free_pages(void *addr, int order) {
    if (!addr || order < 0 || order > MAX_ORDER) return;

    uint64_t a = (uint64_t)addr;

    /* 向上合并 buddy */
    while (order < MAX_ORDER) {
        uint64_t buddy = buddy_addr(a, order);
        /* 跨内存空洞不合并: 空洞里根本没有对应的物理页 */
        if (!same_region(a, buddy)) break;
        if (!buddy_is_split(a, order)) break;

        /* 从空闲链表中移除 buddy */
        struct free_block **pp = &mm.free_list[order];
        while (*pp && (uint64_t)*pp != buddy) pp = &(*pp)->next;
        if (!*pp) break;  /* buddy 不在空闲链表中，不合并 */
        *pp = (*pp)->next;

        /* 合并 */
        if (buddy < a) a = buddy;
        order++;
        buddy_clear_split(a, order);
    }

    /* 加入空闲链表 */
    struct free_block *blk = (struct free_block *)a;
    blk->next = mm.free_list[order];
    blk->order = order;
    mm.free_list[order] = blk;

    mm.free_pages += (1 << order);
}

/* ═══════════════════════════════════════════════════════════════
 *  虚拟内存 (页表管理)
 * ═══════════════════════════════════════════════════════════════ */

#define PTE_PRESENT   (1 << 0)
#define PTE_WRITABLE  (1 << 1)
#define PTE_USER      (1 << 2)
#define PTE_NX        (1 << 63)

WJZKernel_vmm_t *WJZKernel_vmm_create(void) {
    WJZKernel_vmm_t *vmm = WJZKernel_mm_alloc_pages(0);  /* 1 页 = 4KB */
    if (!vmm) return NULL;

    /* 分配 PML4 */
    vmm->pml4 = WJZKernel_mm_alloc_pages(0);
    if (!vmm->pml4) { WJZKernel_mm_free_pages(vmm, 0); return NULL; }
    memset(vmm->pml4, 0, WJZKERNEL_PAGE_SIZE);

    /* 复制内核的 PML4[0] (0..512GB 直映射)。
     * 少了这一项, 一切 CR3 内核代码/数据/帧缓冲全部消失, 切过去立刻
     * 三重故障。用户空间从 PML4[1] (512GB) 开始, 不与它冲突。 */
    vmm->pml4[0] = WJZKernel_kernel_pml4_entry0();

    vmm->brk = 0x8500000000ULL;   /* 匿名 mmap 区: 远离 ELF (0x8000400000) 与栈 (0x8800000000) */
    vmm->stack_top = 0;
    return vmm;
}

/* 获取/创建页表项
 *
 * 已有表项要**补权限**, 不能只保住它原来的 flags: x86 对 4KB 页的写权限
 * 要求 PML4/PDPT/PD/PT 每一级的 W 都是 1。先映射了只读页 (比如 ELF 的
 * .text), 上层表项就是按"不可写"建的; 之后同一区间再映射可写页, 只把
 * 叶子改成可写, 上层仍然是 W=0, 用户一写就吃 #PF(错误码 7 = 存在+写+
 * 用户态, 却只能读) —— 看着像页表配好了, 其实是权限没提上去。
 * 权限只能加不能减: 一个子树里有任何一个可写页, 上层就必须可写。 */
static uint64_t *get_or_create_pte(uint64_t *table, int idx, uint64_t flags) {
    if (!(table[idx] & PTE_PRESENT)) {
        uint64_t *new_page = WJZKernel_mm_alloc_pages(0);
        if (!new_page) return NULL;
        memset(new_page, 0, WJZKERNEL_PAGE_SIZE);
        table[idx] = (uint64_t)new_page | flags | PTE_PRESENT;
    } else {
        /* 只提升, 不降级 */
        table[idx] |= (flags & (PTE_WRITABLE | PTE_USER));
    }
    return (uint64_t *)(table[idx] & ~0xFFFULL);
}

int WJZKernel_vmm_map(WJZKernel_vmm_t *vmm, uint64_t virt, uint64_t phys,
                uint64_t size, uint32_t flags) {
    uint64_t pml4_idx = (virt >> 39) & 0x1FF;
    uint64_t pdpt_idx = (virt >> 30) & 0x1FF;
    uint64_t pd_idx   = (virt >> 21) & 0x1FF;
    uint64_t pt_idx   = (virt >> 12) & 0x1FF;

    uint64_t pages = (size + WJZKERNEL_PAGE_SIZE - 1) / WJZKERNEL_PAGE_SIZE;
    uint64_t f = PTE_PRESENT;
    if (flags & WJZKERNEL_PROT_WRITE) f |= PTE_WRITABLE;
    if (flags & 0x100) f |= PTE_USER;  /* 用户态 */

    for (uint64_t i = 0; i < pages; i++) {
        uint64_t *pdpt = get_or_create_pte(vmm->pml4, pml4_idx, f);
        if (!pdpt) return -1;
        uint64_t *pd = get_or_create_pte(pdpt, pdpt_idx, f);
        if (!pd) return -1;
        uint64_t *pt = get_or_create_pte(pd, pd_idx, f);
        if (!pt) return -1;

        pt[pt_idx] = (phys & ~0xFFFULL) | f;

        /* 下一页 */
        phys += WJZKERNEL_PAGE_SIZE;
        pt_idx++;
        if (pt_idx >= 512) { pt_idx = 0; pd_idx++;
            if (pd_idx >= 512) { pd_idx = 0; pdpt_idx++;
                if (pdpt_idx >= 512) return -1;
            }
        }
    }

    /* 刷新 TLB */
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    return 0;
}

int WJZKernel_vmm_unmap(WJZKernel_vmm_t *vmm, uint64_t virt, uint64_t size) {
    uint64_t pages = (size + WJZKERNEL_PAGE_SIZE - 1) / WJZKERNEL_PAGE_SIZE;
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t pml4_idx = (virt >> 39) & 0x1FF;
        uint64_t pdpt_idx = (virt >> 30) & 0x1FF;
        uint64_t pd_idx   = (virt >> 21) & 0x1FF;
        uint64_t pt_idx   = (virt >> 12) & 0x1FF;

        if (vmm->pml4[pml4_idx] & PTE_PRESENT) {
            uint64_t *pdpt = (uint64_t *)(vmm->pml4[pml4_idx] & ~0xFFFULL);
            if (pdpt[pdpt_idx] & PTE_PRESENT) {
                uint64_t *pd = (uint64_t *)(pdpt[pdpt_idx] & ~0xFFFULL);
                if (pd[pd_idx] & PTE_PRESENT) {
                    uint64_t *pt = (uint64_t *)(pd[pd_idx] & ~0xFFFULL);
                    pt[pt_idx] = 0;
                }
            }
        }

        __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
        virt += WJZKERNEL_PAGE_SIZE;
    }
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  用户态 mmap / munmap
 * ═══════════════════════════════════════════════════════════════ */

/* 释放一段虚拟地址背后的物理页 (WJZKernel_vmm_unmap 只清 PTE, 不回收物理页,
 * 直接用它会导致物理内存泄漏)。 */
static void free_virt_range(WJZKernel_vmm_t *vmm, uint64_t virt, uint64_t size) {
    for (uint64_t off = 0; off < size; off += WJZKERNEL_PAGE_SIZE) {
        uint64_t va = virt + off;
        uint64_t pml4_idx = (va >> 39) & 0x1FF;
        uint64_t pdpt_idx = (va >> 30) & 0x1FF;
        uint64_t pd_idx   = (va >> 21) & 0x1FF;
        uint64_t pt_idx   = (va >> 12) & 0x1FF;

        if (!(vmm->pml4[pml4_idx] & PTE_PRESENT)) continue;
        uint64_t *pdpt = (uint64_t *)(vmm->pml4[pml4_idx] & ~0xFFFULL);
        if (!(pdpt[pdpt_idx] & PTE_PRESENT)) continue;
        uint64_t *pd = (uint64_t *)(pdpt[pdpt_idx] & ~0xFFFULL);
        if (!(pd[pd_idx] & PTE_PRESENT)) continue;
        uint64_t *pt = (uint64_t *)(pd[pd_idx] & ~0xFFFULL);
        if (!(pt[pt_idx] & PTE_PRESENT)) continue;

        void *phys = (void *)(uintptr_t)(pt[pt_idx] & ~0xFFFULL);
        pt[pt_idx] = 0;
        if (phys) WJZKernel_mm_free_pages(phys, 0);
    }
}

void *WJZKernel_mmap(WJZKernel_vmm_t *vmm, void *addr, WJZKernel_size_t len,
                int prot, int flags, int fd, WJZKernel_off_t offset) {
    /* 目前只支持匿名映射; 有后备文件的映射需接 VFS 页缓存 */
    (void)fd;
    (void)offset;

    if (!vmm || len == 0 || !vmm->pml4) return NULL;
    if (!(flags & WJZKERNEL_MAP_ANONYMOUS)) return NULL;

    uint64_t size = (len + WJZKERNEL_PAGE_SIZE - 1)
                  & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);

    uint64_t va;
    if ((flags & WJZKERNEL_MAP_FIXED) && addr) {
        va = (uint64_t)(uintptr_t)addr;
    } else {
        va = vmm->brk;
        if (va < 0x8000000000ULL) va = 0x8500000000ULL;
    }
    va &= ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);

    /* 不许碰内核 4GB 直映射区, 也不许撞到用户栈顶 */
    if (va < 0x8000000000ULL || va + size > 0x87F0000000ULL) return NULL;

    /* vmm_map 的 flags 约定: WJZKERNEL_PROT_WRITE 表示可写, 0x100 表示用户态 */
    uint32_t f = (uint32_t)prot | 0x100;

    uint64_t mapped = 0;
    for (; mapped < size; mapped += WJZKERNEL_PAGE_SIZE) {
        void *page = WJZKernel_mm_alloc_pages(0);
        if (!page) break;
        memset(page, 0, WJZKERNEL_PAGE_SIZE);
        if (WJZKernel_vmm_map(vmm, va + mapped, (uint64_t)(uintptr_t)page,
                              WJZKERNEL_PAGE_SIZE, f) != 0) {
            WJZKernel_mm_free_pages(page, 0);
            break;
        }
    }

    /* 部分成功不算成功: 回滚已映射部分, 免得调用方拿到半截内存 */
    if (mapped != size) {
        if (mapped) {
            free_virt_range(vmm, va, mapped);
            WJZKernel_vmm_unmap(vmm, va, mapped);
        }
        return NULL;
    }

    if (va + mapped > vmm->brk) vmm->brk = va + mapped;
    return (void *)(uintptr_t)va;
}

int WJZKernel_munmap(WJZKernel_vmm_t *vmm, void *addr, WJZKernel_size_t len) {
    if (!vmm || !addr || len == 0 || !vmm->pml4) return WJZKERNEL_ERR_INVAL;

    uint64_t va = (uint64_t)(uintptr_t)addr
                & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);
    uint64_t size = (len + WJZKERNEL_PAGE_SIZE - 1)
                  & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);

    free_virt_range(vmm, va, size);

    if (WJZKernel_vmm_unmap(vmm, va, size) != 0) return WJZKERNEL_ERR_FAULT;

    if (va + size == vmm->brk) vmm->brk = va;         /* 回收堆顶 */
    return WJZKERNEL_OK;
}
