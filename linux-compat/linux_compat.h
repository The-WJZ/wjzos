/*
 * linux_compat.h — Linux ABI 兼容层公共接口
 *
 * 让 Linux ELF 二进制在 WJZKernel 上直接运行
 */

#ifndef LINUX_COMPAT_H
#define LINUX_COMPAT_H

#include "../WJZKernel/WJZKernel.h"
#include <stdint.h>

/* ═══════════════════════════════════════════════════════════════
 *  ELF 加载器
 * ═══════════════════════════════════════════════════════════════ */

/* 加载 Linux ELF64 二进制 */
int linux_elf_load(const char *path, WJZKernel_task_t *task);

/* 加载动态链接的 ELF (处理 PT_INTERP) */
int linux_elf_load_dynamic(const char *path, WJZKernel_task_t *task);

/* 设置 ELF 辅助向量 (AT_PHDR, AT_PHNUM 等) */
int linux_elf_setup_auxv(WJZKernel_task_t *task, const char *interp_path);

/* ═══════════════════════════════════════════════════════════════
 *  syscall 翻译
 * ═══════════════════════════════════════════════════════════════ */

/* Linux syscall → WJZOS syscall 翻译 */
int64_t linux_syscall_translate(uint64_t nr, uint64_t a0, uint64_t a1,
                                 uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5);

/* 错误码转换: WJZOS → Linux errno */
int64_t linux_errno(int WJZKernel_err);

/* ═══════════════════════════════════════════════════════════════
 *  虚拟文件系统 (/proc /sys /dev)
 * ═══════════════════════════════════════════════════════════════ */

/* 初始化 Linux 兼容虚拟文件系统 */
void linux_compat_virtfs_init(void);

/* ═══════════════════════════════════════════════════════════════
 *  Linux 类型定义
 * ═══════════════════════════════════════════════════════════════ */

/* Linux struct stat (简化) */
typedef struct {
    uint64_t st_dev;
    uint64_t st_ino;
    uint64_t st_nlink;
    uint32_t st_mode;
    uint32_t st_uid;
    uint32_t st_gid;
    uint32_t __pad0;
    uint64_t st_rdev;
    int64_t  st_size;
    int64_t  st_blksize;
    int64_t  st_blocks;
    int64_t  st_atime_sec;
    int64_t  st_atime_nsec;
    int64_t  st_mtime_sec;
    int64_t  st_mtime_nsec;
    int64_t  st_ctime_sec;
    int64_t  st_ctime_nsec;
} linux_stat_t;

/* Linux struct timespec */
typedef struct {
    int64_t tv_sec;
    int64_t tv_nsec;
} linux_timespec_t;

/* Linux struct timeval */
typedef struct {
    int64_t tv_sec;
    int64_t tv_usec;
} linux_timeval_t;

/* Linux struct rusage (简化) */
typedef struct {
    linux_timeval_t ru_utime;
    linux_timeval_t ru_stime;
    int64_t ru_maxrss;
    int64_t ru_ixrss;
    int64_t ru_idrss;
    int64_t ru_isrss;
    int64_t ru_minflt;
    int64_t ru_majflt;
    int64_t ru_nswap;
    int64_t ru_inblock;
    int64_t ru_oublock;
    int64_t ru_msgsnd;
    int64_t ru_msgrcv;
    int64_t ru_nsignals;
    int64_t ru_nvcsw;
    int64_t ru_nivcsw;
} linux_rusage_t;

/* Linux struct rlimit */
typedef struct {
    uint64_t rlim_cur;
    uint64_t rlim_max;
} linux_rlimit_t;

/* Linux struct sysinfo */
typedef struct {
    int64_t  uptime;
    uint64_t loads[3];
    uint64_t totalram;
    uint64_t freeram;
    uint64_t sharedram;
    uint64_t bufferram;
    uint64_t totalswap;
    uint64_t freeswap;
    uint16_t procs;
    uint16_t pad;
    uint64_t totalhigh;
    uint64_t freehigh;
    uint32_t mem_unit;
    char     __f[8];
} linux_sysinfo_t;

/* Linux struct utsname */
typedef struct {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
} linux_utsname_t;

/* Linux AT_* 辅助向量类型 */
#define AT_NULL     0
#define AT_IGNORE   1
#define AT_EXECFD   2
#define AT_PHDR     3
#define AT_PHENT    4
#define AT_PHNUM    5
#define AT_PAGESZ   6
#define AT_BASE     7
#define AT_FLAGS    8
#define AT_ENTRY    9
#define AT_NOTELF   10
#define AT_UID      11
#define AT_EUID     12
#define AT_GID      13
#define AT_EGID     14
#define AT_CLKTCK   17
#define AT_PLATFORM 15
#define AT_HWCAP    16
#define AT_FPUCW    18
#define AT_DCACHEBSIZE  19
#define AT_ICACHEBSIZE  20
#define AT_UCACHEBSIZE  21
#define AT_SECURE   23
#define AT_BASE_PLATFORM 24
#define AT_RANDOM   25
#define AT_HWCAP2   26
#define AT_EXECFN   31
#define AT_SYSINFO_EHDR 33

#endif /* LINUX_COMPAT_H */
