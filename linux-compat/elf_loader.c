/*
 * linux-compat/elf_loader.c — Linux ELF 加载器
 *
 * 加载 Linux ELF64 二进制到 WJZOS 地址空间
 * 支持静态链接和动态链接 (PT_INTERP)
 * 设置 Linux 兼容的辅助向量 (auxval)
 */

#include "linux_compat.h"
#include <stdint.h>
#include <string.h>

/* ═══════════════════════════════════════════════════════════════
 *  ELF 常量
 * ═══════════════════════════════════════════════════════════════ */

#define ELFMAG0 0x7F
#define ELFMAG1 'E'
#define ELFMAG2 'L'
#define ELFMAG3 'F'

#define ELFCLASS64 2
#define ELFDATA2LSB 1
#define EM_X86_64 62
#define EM_AARCH64 183

#define ET_EXEC 2
#define ET_DYN  3

#define PT_LOAD    1
#define PT_DYNAMIC 2
#define PT_INTERP  3
#define PT_NOTE    4
#define PT_GNU_EH_FRAME 0x6474e550
#define PT_GNU_STACK    0x6474e551
#define PT_GNU_RELRO    0x6474e552

#define PF_X 0x01
#define PF_W 0x02
#define PF_R 0x04

/* ═══════════════════════════════════════════════════════════════
 *  ELF 结构体
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

/* ═══════════════════════════════════════════════════════════════
 *  ELF 验证
 * ═══════════════════════════════════════════════════════════════ */

static int elf_validate(const Elf64_Ehdr *ehdr) {
    if (ehdr->e_ident[0] != ELFMAG0 || ehdr->e_ident[1] != ELFMAG1 ||
        ehdr->e_ident[2] != ELFMAG2 || ehdr->e_ident[3] != ELFMAG3)
        return -1;
    if (ehdr->e_ident[4] != ELFCLASS64)
        return -1;
    if (ehdr->e_ident[5] != ELFDATA2LSB)
        return -1;
    if (ehdr->e_type != ET_EXEC && ehdr->e_type != ET_DYN)
        return -1;
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  加载 PT_LOAD 段
 * ═══════════════════════════════════════════════════════════════ */

static int load_pt_load_segments(WJZKernel_fd_t fd, const Elf64_Ehdr *ehdr, WJZKernel_task_t *task) {
    for (int i = 0; i < ehdr->e_phnum; i++) {
        Elf64_Phdr phdr;
        WJZKernel_vfs_seek(fd, ehdr->e_phoff + i * ehdr->e_phentsize, 0);
        if (WJZKernel_vfs_read(fd, &phdr, sizeof(phdr)) != sizeof(phdr))
            return -1;

        if (phdr.p_type != PT_LOAD)
            continue;

        /* 计算需要的页数 */
        uint64_t start_page = phdr.p_vaddr & ~0xFFFULL;
        uint64_t end_page = (phdr.p_vaddr + phdr.p_memsz + 0xFFF) & ~0xFFFULL;
        uint64_t num_pages = (end_page - start_page) / WJZKERNEL_PAGE_SIZE;

        /* 分配物理页并映射 */
        for (uint64_t p = 0; p < num_pages; p++) {
            void *phys = WJZKernel_mm_alloc_pages(0);
            if (!phys)
                return -1;
            memset(phys, 0, WJZKERNEL_PAGE_SIZE);

            uint32_t prot = 0;
            if (phdr.p_flags & PF_R) prot |= WJZKERNEL_PROT_READ;
            if (phdr.p_flags & PF_W) prot |= WJZKERNEL_PROT_WRITE;
            if (phdr.p_flags & PF_X) prot |= WJZKERNEL_PROT_EXEC;
            prot |= 0x100;  /* 用户态 */

            WJZKernel_vmm_map(task->vmm, start_page + p * WJZKERNEL_PAGE_SIZE,
                        (uint64_t)phys, WJZKERNEL_PAGE_SIZE, prot);
        }

        /* 读取文件内容到临时缓冲区，再复制到映射的物理地址 */
        if (phdr.p_filesz > 0) {
            void *tmp = WJZKernel_mm_alloc_pages(0);
            if (!tmp)
                return -1;

            WJZKernel_vfs_seek(fd, phdr.p_offset, 0);
            WJZKernel_vfs_read(fd, tmp, phdr.p_filesz);

            /* 通过页表遍历找到物理地址并复制 */
            uint64_t file_remaining = phdr.p_filesz;
            for (uint64_t p = 0; p < num_pages && file_remaining > 0; p++) {
                uint64_t vaddr = (phdr.p_vaddr & ~0xFFFULL) + p * WJZKERNEL_PAGE_SIZE;
                uint64_t pml4_i = (vaddr >> 39) & 0x1FF;
                uint64_t pdpt_i = (vaddr >> 30) & 0x1FF;
                uint64_t pd_i = (vaddr >> 21) & 0x1FF;
                uint64_t pt_i = (vaddr >> 12) & 0x1FF;

                if (!(task->vmm->pml4[pml4_i] & 1)) continue;
                uint64_t *pdpt = (uint64_t *)(task->vmm->pml4[pml4_i] & ~0xFFFULL);
                if (!(pdpt[pdpt_i] & 1)) continue;
                uint64_t *pd = (uint64_t *)(pdpt[pdpt_i] & ~0xFFFULL);
                if (!(pd[pd_i] & 1)) continue;
                uint64_t *pt = (uint64_t *)(pd[pd_i] & ~0xFFFULL);
                if (!(pt[pt_i] & 1)) continue;

                void *phys = (void *)(pt[pt_i] & ~0xFFFULL);

                /* 计算页内偏移和复制大小 */
                uint64_t offset_in_page = 0;
                if (p == 0)
                    offset_in_page = phdr.p_vaddr - vaddr;

                uint64_t to_copy = WJZKERNEL_PAGE_SIZE - offset_in_page;
                if (to_copy > file_remaining)
                    to_copy = file_remaining;

                memcpy((char *)phys + offset_in_page,
                       (char *)tmp + p * WJZKERNEL_PAGE_SIZE, to_copy);
                file_remaining -= to_copy;
            }
            WJZKernel_mm_free_pages(tmp, 0);
        }
    }

    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  查找 PT_INTERP (动态链接器路径)
 * ═══════════════════════════════════════════════════════════════ */

static int find_interp(WJZKernel_fd_t fd, const Elf64_Ehdr *ehdr, char *interp_path, int max_len) {
    for (int i = 0; i < ehdr->e_phnum; i++) {
        Elf64_Phdr phdr;
        WJZKernel_vfs_seek(fd, ehdr->e_phoff + i * ehdr->e_phentsize, 0);
        if (WJZKernel_vfs_read(fd, &phdr, sizeof(phdr)) != sizeof(phdr))
            return -1;

        if (phdr.p_type == PT_INTERP) {
            WJZKernel_vfs_seek(fd, phdr.p_offset, 0);
            int len = phdr.p_filesz;
            if (len > max_len - 1) len = max_len - 1;
            WJZKernel_vfs_read(fd, interp_path, len);
            interp_path[len] = '\0';
            return 0;
        }
    }
    return -1;  /* 无 PT_INTERP，静态链接 */
}

/* ═══════════════════════════════════════════════════════════════
 *  设置辅助向量 (Linux 兼容)
 * ═══════════════════════════════════════════════════════════════ */

/*
 * Linux 内核在用户栈顶布局:
 *   [argc] [argv[0]...argv[argc-1]] [NULL]
 *   [envp[0]...envp[n]] [NULL]
 *   [auxv[0]...auxv[m]] [AT_NULL]
 *
 * 我们在用户栈顶设置这些值
 */

static int setup_stack(WJZKernel_task_t *task, const char *interp_path,
                        uint64_t phdr_addr, uint16_t phnum, uint16_t phentsize) {
    /* 用户栈布局 (从高地址向低地址增长) */
    uint64_t stack_top = task->stack_base;

    /* 辅助向量 */
    typedef struct { uint64_t type; uint64_t val; } auxv_t;

    /* 在栈顶放置随机字节 (16 字节) */
    stack_top -= 16;
    uint8_t *random_bytes = (uint8_t *)stack_top;
    /* 简单随机数 */
    uint64_t seed = WJZKernel_timer_monotonic_ns();
    for (int i = 0; i < 16; i++) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        random_bytes[i] = (seed >> 33) & 0xFF;
    }

    /* 辅助向量 */
    auxv_t auxv[16];
    int auxv_count = 0;

    auxv[auxv_count++] = (auxv_t){AT_PHDR, phdr_addr};
    auxv[auxv_count++] = (auxv_t){AT_PHENT, phentsize};
    auxv[auxv_count++] = (auxv_t){AT_PHNUM, phnum};
    auxv[auxv_count++] = (auxv_t){AT_PAGESZ, 4096};
    auxv[auxv_count++] = (auxv_t){AT_BASE, 0};  /* 动态链接器基址 */
    auxv[auxv_count++] = (auxv_t){AT_FLAGS, 0};
    auxv[auxv_count++] = (auxv_t){AT_ENTRY, 0};  /* 入口点 */
    auxv[auxv_count++] = (auxv_t){AT_UID, 0};
    auxv[auxv_count++] = (auxv_t){AT_EUID, 0};
    auxv[auxv_count++] = (auxv_t){AT_GID, 0};
    auxv[auxv_count++] = (auxv_t){AT_EGID, 0};
    auxv[auxv_count++] = (auxv_t){AT_CLKTCK, 100};
    auxv[auxv_count++] = (auxv_t){AT_SECURE, 0};
    auxv[auxv_count++] = (auxv_t){AT_RANDOM, stack_top};
    auxv[auxv_count++] = (auxv_t){AT_NULL, 0};

    /* 复制辅助向量到栈 */
    stack_top -= auxv_count * sizeof(auxv_t);
    memcpy((void *)stack_top, auxv, auxv_count * sizeof(auxv_t));

    /* 环境变量 (空) */
    uint64_t null_ptr = 0;
    stack_top -= sizeof(uint64_t);
    memcpy((void *)stack_top, &null_ptr, sizeof(uint64_t));

    /* argv (只有 argv[0] = 程序名) */
    const char *prog_name = "app";
    uint64_t prog_name_addr = stack_top - 16;
    strcpy((char *)prog_name_addr, prog_name);

    stack_top -= sizeof(uint64_t);
    memcpy((void *)stack_top, &prog_name_addr, sizeof(uint64_t));

    /* argc = 1 */
    uint64_t argc = 1;
    stack_top -= sizeof(uint64_t);
    memcpy((void *)stack_top, &argc, sizeof(uint64_t));

    /* 更新 rsp */
    task->regs.rsp = stack_top;

    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  加载静态链接的 ELF
 * ═══════════════════════════════════════════════════════════════ */

/* 把 main.c 的通用寄存器帧适配成 linux_syscall_translate 的调用约定。
 * boot.S 先 push rax 最后 push r15, 栈底是 r15, 故 regs[0]=r15, 于是
 * rax=14  rdi=9  rsi=10  rdx=11  r10=5  r8=7  r9=6。
 * 这正好也是 x86_64 Linux 的 syscall ABI:
 *   nr=rax, 参数依次 rdi/rsi/rdx/r10/r8/r9, 返回值在 rax。 */
static void linux_syscall_trampoline(uint64_t *regs) {
    int64_t ret = linux_syscall_translate(regs[14], regs[9], regs[10],
                                           regs[11], regs[5], regs[7], regs[6]);
    regs[14] = (uint64_t)ret;   /* 返回值写回 rax */
}

int linux_elf_load(const char *path, WJZKernel_task_t *task) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -1;

    /* 读取并验证 ELF 头 */
    Elf64_Ehdr ehdr;
    if (WJZKernel_vfs_read(fd, &ehdr, sizeof(ehdr)) != sizeof(ehdr)) {
        WJZKernel_vfs_close(fd);
        return -1;
    }
    if (elf_validate(&ehdr) != 0) {
        WJZKernel_vfs_close(fd);
        return -1;
    }

    /* 加载 PT_LOAD 段 */
    if (load_pt_load_segments(fd, &ehdr, task) != 0) {
        WJZKernel_vfs_close(fd);
        return -1;
    }

    /* 查找 PT_INTERP */
    char interp_path[256] = {0};
    int has_interp = find_interp(fd, &ehdr, interp_path, sizeof(interp_path));

    /* 设置任务属性 */
    task->is_linux_elf = (ehdr.e_machine == EM_X86_64 || ehdr.e_machine == EM_AARCH64);
    task->regs.rip = ehdr.e_entry;

    /* 挂上系统调用入口。main.c 的 0x80 分支只在该字段非空时才调用,
     * 此前全仓从未赋值过它, 结果 Linux ELF 程序一条系统调用都发不出去。 */
    task->linux_syscall_handler = (void *)linux_syscall_trampoline;

    /* 计算 phdr 在用户空间的地址 */
    uint64_t phdr_addr = 0;
    for (int i = 0; i < ehdr.e_phnum; i++) {
        Elf64_Phdr phdr;
        WJZKernel_vfs_seek(fd, ehdr.e_phoff + i * ehdr.e_phentsize, 0);
        WJZKernel_vfs_read(fd, &phdr, sizeof(phdr));
        /* PT_LOAD 段的第一个包含 phdr 信息 */
        if (phdr.p_type == PT_LOAD) {
            phdr_addr = ehdr.e_phoff + i * ehdr.e_phentsize;
            /* 加上段的虚拟地址偏移 */
            phdr_addr += phdr.p_vaddr - phdr.p_offset;
            break;
        }
    }

    /* 设置栈 (argc, argv, envp, auxv) */
    setup_stack(task, has_interp == 0 ? interp_path : NULL,
                phdr_addr, ehdr.e_phnum, ehdr.e_phentsize);

    WJZKernel_vfs_close(fd);
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  加载动态链接的 ELF
 * ═══════════════════════════════════════════════════════════════ */

int linux_elf_load_dynamic(const char *path, WJZKernel_task_t *task) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -1;

    Elf64_Ehdr ehdr;
    if (WJZKernel_vfs_read(fd, &ehdr, sizeof(ehdr)) != sizeof(ehdr)) {
        WJZKernel_vfs_close(fd);
        return -1;
    }
    if (elf_validate(&ehdr) != 0) {
        WJZKernel_vfs_close(fd);
        return -1;
    }

    /* 检查是否有 PT_INTERP (动态链接器) */
    char interp_path[256] = {0};
    int has_interp = find_interp(fd, &ehdr, interp_path, sizeof(interp_path));
    WJZKernel_vfs_close(fd);

    if (has_interp == 0 && interp_path[0]) {
        /*
         * 动态链接程序:
         * 1. 先加载动态链接器 (ld-linux-x86-64.so.2)
         * 2. 设置 AT_BASE = 链接器基址
         * 3. 设置 AT_ENTRY = 程序入口
         * 4. 跳转到链接器入口
         *
         * 简化实现: 当前只支持静态链接
         * 完整实现需要:
         * - 在用户空间加载 ld.so
         * - 设置 GOT/PLT
         * - 处理重定位
         *
         * 临时方案: 尝试用静态链接方式加载
         */
        /* 返回错误，提示需要静态编译 */
        return -1;
    }

    /* 静态链接: 直接加载 */
    return linux_elf_load(path, task);
}
