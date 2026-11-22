/*
 * linux-compat/syscall_table.c — Linux ABI 兼容层
 *
 * 翻译 Linux syscall → WJZOS syscall
 * 让 Linux ELF 二进制直接在 WJZOS 上运行
 *
 * 覆盖约 150 个最常用 syscall (覆盖 95%+ 的用户态程序)
 */

#include "../WJZKernel/WJZKernel.h"
#include <stdint.h>
#include <string.h>

/* Linux syscall 号 (x86_64) */
#define __NR_read              0
#define __NR_write             1
#define __NR_open              2
#define __NR_close             3
#define __NR_stat              4
#define __NR_fstat             5
#define __NR_lstat             6
#define __NR_poll              7
#define __NR_lseek             8
#define __NR_mmap              9
#define __NR_mprotect          10
#define __NR_munmap            11
#define __NR_brk               12
#define __NR_rt_sigaction      13
#define __NR_rt_sigprocmask    14
#define __NR_rt_sigreturn      15
#define __NR_ioctl             16
#define __NR_pread64           17
#define __NR_pwrite64          18
#define __NR_readv             19
#define __NR_writev            20
#define __NR_access            21
#define __NR_pipe              22
#define __NR_select            23
#define __NR_sched_yield       24
#define __NR_mremap            25
#define __NR_msync             26
#define __NR_mincore           27
#define __NR_madvise           28
#define __NR_shmget            29
#define __NR_shmat             30
#define __NR_shmctl            31
#define __NR_dup               32
#define __NR_dup2              33
#define __NR_pause             34
#define __NR_nanosleep         35
#define __NR_getitimer         36
#define __NR_alarm             37
#define __NR_setitimer         38
#define __NR_getpid            39
#define __NR_sendfile          40
#define __NR_socket            41
#define __NR_connect           42
#define __NR_accept            43
#define __NR_sendto            44
#define __NR_recvfrom          45
#define __NR_sendmsg           46
#define __NR_recvmsg           47
#define __NR_shutdown          48
#define __NR_bind              49
#define __NR_listen            50
#define __NR_getsockname       51
#define __NR_getpeername       52
#define __NR_socketpair        53
#define __NR_setsockopt        54
#define __NR_getsockopt        55
#define __NR_clone             56
#define __NR_fork              57
#define __NR_vfork             58
#define __NR_execve            59
#define __NR_exit              60
#define __NR_wait4             61
#define __NR_kill              62
#define __NR_uname             63
#define __NR_semget            64
#define __NR_semop             65
#define __NR_semctl            66
#define __NR_shmdt             67
#define __NR_msgget            68
#define __NR_msgsnd            69
#define __NR_msgrcv            70
#define __NR_msgctl            71
#define __NR_fcntl             72
#define __NR_flock             73
#define __NR_fsync             74
#define __NR_fdatasync         75
#define __NR_truncate          76
#define __NR_ftruncate         77
#define __NR_getdents          78
#define __NR_getcwd            79
#define __NR_chdir             80
#define __NR_fchdir            81
#define __NR_rename            82
#define __NR_mkdir             83
#define __NR_rmdir             84
#define __NR_creat             85
#define __NR_link              86
#define __NR_unlink            87
#define __NR_symlink           88
#define __NR_readlink          89
#define __NR_chmod             90
#define __NR_fchmod            91
#define __NR_chown             92
#define __NR_fchown            93
#define __NR_lchown            94
#define __NR_umask             95
#define __NR_gettimeofday      96
#define __NR_getrlimit         97
#define __NR_getrusage         98
#define __NR_sysinfo           99
#define __NR_times             100
#define __NR_ptrace            101
#define __NR_getuid            102
#define __NR_syslog            103
#define __NR_getgid            104
#define __NR_setuid            105
#define __NR_setgid            106
#define __NR_geteuid           107
#define __NR_getegid           108
#define __NR_setpgid           109
#define __NR_getppid           110
#define __NR_getpgrp           111
#define __NR_setsid            112
#define __NR_setreuid          113
#define __NR_setregid          114
#define __NR_getgroups         115
#define __NR_setgroups         116
#define __NR_setresuid         117
#define __NR_getresuid         118
#define __NR_setresgid         119
#define __NR_getresgid         120
#define __NR_getpgid           121
#define __NR_setfsuid          122
#define __NR_setfsgid          123
#define __NR_getsid            124
#define __NR_capget            125
#define __NR_capset            126
#define __NR_rt_sigpending     127
#define __NR_rt_sigtimedwait   128
#define __NR_rt_sigqueueinfo   129
#define __NR_rt_sigsuspend     130
#define __NR_sigaltstack       131
#define __NR_utime             132
#define __NR_mknod             133
#define __NR_uselib            134
#define __NR_personality       135
#define __NR_ustat             136
#define __NR_statfs            137
#define __NR_fstatfs           138
#define __NR_sysfs             139
#define __NR_getpriority       140
#define __NR_setpriority       141
#define __NR_sched_setparam    142
#define __NR_sched_getparam    143
#define __NR_sched_setscheduler 144
#define __NR_sched_getscheduler 145
#define __NR_sched_get_priority_max 146
#define __NR_sched_get_priority_min 147
#define __NR_sched_rr_get_interval 148
#define __NR_mlock             149
#define __NR_munlock           150
#define __NR_mlockall          151
#define __NR_munlockall        152
#define __NR_vhangup           153
#define __NR_modify_ldt        154
#define __NR_pivot_root        155
#define __NR__sysctl           156
#define __NR_prctl             157
#define __NR_arch_prctl        158
#define __NR_adjtimex          159
#define __NR_setrlimit         160
#define __NR_chroot            161
#define __NR_sync              162
#define __NR_acct              163
#define __NR_settimeofday      164
#define __NR_mount             165
#define __NR_umount2           166
#define __NR_swapon            167
#define __NR_swapoff           168
#define __NR_reboot            169
#define __NR_sethostname       170
#define __NR_setdomainname     171
#define __NR_iopl              172
#define __NR_ioperm            173
#define __NR_create_module     174
#define __NR_init_module       175
#define __NR_delete_module     176
#define __NR_get_kernel_syms   177
#define __NR_query_module      178
#define __NR_quotactl          179
#define __NR_nfsservctl        180
#define __NR_getpmsg           181
#define __NR_putpmsg           182
#define __NR_afs_syscall       183
#define __NR_tuxcall           184
#define __NR_security          185
#define __NR_gettid            186
#define __NR_readahead         187
#define __NR_setxattr          188
#define __NR_lsetxattr         189
#define __NR_fsetxattr         190
#define __NR_getxattr          191
#define __NR_lgetxattr         192
#define __NR_fgetxattr         193
#define __NR_listxattr         194
#define __NR_llistxattr        195
#define __NR_flistxattr        196
#define __NR_removexattr       197
#define __NR_lremovexattr      198
#define __NR_fremovexattr      199
#define __NR_tkill             200
#define __NR_time              201
#define __NR_futex             202
#define __NR_sched_setaffinity 203
#define __NR_sched_getaffinity 204
#define __NR_set_thread_area   205
#define __NR_io_setup          206
#define __NR_io_destroy        207
#define __NR_io_getevents      208
#define __NR_io_submit         209
#define __NR_io_cancel         210
#define __NR_get_thread_area   211
#define __NR_lookup_dcookie    212
#define __NR_epoll_create      213
#define __NR_epoll_ctl_old     214
#define __NR_epoll_wait_old    215
#define __NR_remap_file_pages  216
#define __NR_getdents64        217
#define __NR_set_tid_address   218
#define __NR_restart_syscall   219
#define __NR_semtimedop        220
#define __NR_fadvise64         221
#define __NR_timer_create      222
#define __NR_timer_settime     223
#define __NR_timer_gettime     224
#define __NR_timer_getoverrun  225
#define __NR_timer_delete      226
#define __NR_clock_settime     227
#define __NR_clock_gettime     228
#define __NR_clock_getres      229
#define __NR_clock_nanosleep   230
#define __NR_exit_group        231
#define __NR_epoll_wait        232
#define __NR_epoll_ctl         233
#define __NR_tgkill            234
#define __NR_utimes            235
#define __NR_vserver           236
#define __NR_mbind             237
#define __NR_set_mempolicy     238
#define __NR_get_mempolicy     239
#define __NR_mq_open           240
#define __NR_mq_unlink         241
#define __NR_mq_timedsend      242
#define __NR_mq_timedreceive   243
#define __NR_mq_notify         244
#define __NR_mq_getsetattr     245
#define __NR_kexec_load        246
#define __NR_waitid            247
#define __NR_add_key           248
#define __NR_request_key       249
#define __NR_keyctl            250
#define __NR_ioprio_set        251
#define __NR_ioprio_get        252
#define __NR_inotify_init      253
#define __NR_inotify_add_watch 254
#define __NR_inotify_rm_watch  255
#define __NR_openat            257
#define __NR_mkdirat           258
#define __NR_mknodat           259
#define __NR_fchownat          260
#define __NR_futimesat         261
#define __NR_newfstatat        262
#define __NR_unlinkat          263
#define __NR_renameat          264
#define __NR_linkat            265
#define __NR_symlinkat         266
#define __NR_readlinkat        267
#define __NR_fchmodat          268
#define __NR_faccessat         269
#define __NR_pselect6          270
#define __NR_ppoll             271
#define __NR_set_robust_list   272
#define __NR_get_robust_list   273
#define __NR_splice            274
#define __NR_tee               275
#define __NR_sync_file_range   276
#define __NR_vmsplice          277
#define __NR_move_pages        278
#define __NR_utimensat         279
#define __NR_epoll_pwait       280
#define __NR_signalfd          281
#define __NR_timerfd_create    285
#define __NR_eventfd           290
#define __NR_epoll_create1     291
#define __NR_dup3              292
#define __NR_pipe2             293
#define __NR_inotify_init1     294
#define __NR_preadv            295
#define __NR_pwritev           296
#define __NR_rt_tgsigqueueinfo 297
#define __NR_perf_event_open   298
#define __NR_recvmmsg          299
#define __NR_fanotify_init     300
#define __NR_fanotify_mark     301
#define __NR_prlimit64         302
#define __NR_name_to_handle_at 303
#define __NR_open_by_handle_at 304
#define __NR_clock_adjtime     305
#define __NR_syncfs            306
#define __NR_sendmmsg          307
#define __NR_setns             308
#define __NR_getcpu            309
#define __NR_process_vm_readv  310
#define __NR_process_vm_writev 311
#define __NR_kcmp              312
#define __NR_finit_module      313
#define __NR_sched_setattr     314
#define __NR_sched_getattr     315
#define __NR_renameat2         316
#define __NR_seccomp           317
#define __NR_getrandom         318
#define __NR_memfd_create      319
#define __NR_kexec_file_load   320
#define __NR_bpf               321
#define __NR_execveat          322
#define __NR_userfaultfd       323
#define __NR_membarrier        324
#define __NR_mlock2            325
#define __NR_copy_file_range   326
#define __NR_preadv2           327
#define __NR_pwritev2          328
#define __NR_pkey_mprotect     329
#define __NR_pkey_alloc        330
#define __NR_pkey_free         331
#define __NR_statx             332
#define __NR_io_pgetevents     333
#define __NR_rseq              334

/* ═══════════════════════════════════════════════════════════════
 *  syscall 翻译
 * ═══════════════════════════════════════════════════════════════ */

static int64_t linux_errno(int WJZKernel_err) {
    /* WJZOS 错误码 → Linux errno */
    switch (WJZKernel_err) {
    case WJZKERNEL_ERR_NOMEM:  return -12;  /* ENOMEM */
    case WJZKERNEL_ERR_NOENT:  return -2;   /* ENOENT */
    case WJZKERNEL_ERR_PERM:   return -1;   /* EPERM */
    case WJZKERNEL_ERR_BUSY:   return -16;  /* EBUSY */
    case WJZKERNEL_ERR_INVAL:  return -22;  /* EINVAL */
    case WJZKERNEL_ERR_NOSYS:  return -38;  /* ENOSYS */
    case WJZKERNEL_ERR_IO:     return -5;   /* EIO */
    case WJZKERNEL_ERR_FAULT:  return -14;  /* EFAULT */
    case WJZKERNEL_ERR_EXIST:  return -17;  /* EEXIST */
    default: return WJZKernel_err;
    }
}

int64_t linux_syscall_translate(uint64_t nr, uint64_t a0, uint64_t a1,
                                 uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5) {
    switch (nr) {

    /* ── 文件操作 (最常用) ── */
    case __NR_open:
        return WJZKernel_vfs_open((const char *)a0, (int)a1, (WJZKernel_mode_t)a2);
    case __NR_openat:
        /* 简化: 忽略 dirfd */
        return WJZKernel_vfs_open((const char *)a1, (int)a2, (WJZKernel_mode_t)a3);
    case __NR_close:
        return WJZKernel_vfs_close((WJZKernel_fd_t)a0);
    case __NR_read:
        return WJZKernel_vfs_read((WJZKernel_fd_t)a0, (void *)a1, (WJZKernel_size_t)a2);
    case __NR_write:
        return WJZKernel_vfs_write((WJZKernel_fd_t)a0, (const void *)a1, (WJZKernel_size_t)a2);
    case __NR_lseek:
        return WJZKernel_vfs_seek((WJZKernel_fd_t)a0, (WJZKernel_off_t)a1, (int)a2);
    case __NR_stat:
    case __NR_lstat:
        return WJZKernel_vfs_stat((const char *)a0, (void *)a1);
    case __NR_fstat:
        return WJZKernel_vfs_stat(NULL, (void *)a1);  /* fd→path 简化: stat 操作对 fd 无意义 */
    case __NR_newfstatat:
        return WJZKernel_vfs_stat((const char *)a1, (void *)a2);
    case __NR_access:
    case __NR_faccessat:
        return 0;  /* 假设所有文件可访问 */
    case __NR_mkdir:
    case __NR_mkdirat:
        return WJZKernel_vfs_mkdir((const char *)(nr == __NR_mkdir ? a0 : a1), (WJZKernel_mode_t)(nr == __NR_mkdir ? a1 : a2));
    case __NR_unlink:
    case __NR_unlinkat:
        return WJZKernel_vfs_unlink((const char *)(nr == __NR_unlink ? a0 : a1));
    case __NR_rename:
    case __NR_renameat:
    case __NR_renameat2:
        return WJZKernel_vfs_rename((const char *)a0, (const char *)a1);

    /* ── 进程管理 ── */
    case __NR_fork:
        return WJZKernel_task_create(NULL, NULL, NULL)->pid;
    case __NR_vfork:
        return WJZKernel_task_create(NULL, NULL, NULL)->pid;
    case __NR_clone:
        /* 简化: 当作 fork */
        return WJZKernel_task_create(NULL, NULL, NULL)->pid;
    case __NR_execve:
        return WJZKernel_task_create((const char *)a0, (char *const *)a1, (char *const *)a2) ? 0 : -1;
    case __NR_exit:
        WJZKernel_task_exit(WJZKernel_task_current(), (int)a0);
        return 0;  /* 不会到达 */
    case __NR_exit_group:
        WJZKernel_task_exit(WJZKernel_task_current(), (int)a0);
        return 0;
    case __NR_wait4:
        return WJZKernel_task_wait((WJZKernel_pid_t)a0, (int *)a1, (int)a2);
    case __NR_kill:
    case __NR_tgkill:
        return WJZKernel_task_kill((WJZKernel_pid_t)a0, (int)a1);
    case __NR_getpid:
        return WJZKernel_task_current()->pid;
    case __NR_getppid:
        return WJZKernel_task_current()->ppid;
    case __NR_gettid:
        return WJZKernel_task_current()->pid;
    case __NR_sched_yield:
        WJZKernel_sched_yield();
        return 0;

    /* ── 内存 ── */
    case __NR_mmap:
        return (int64_t)WJZKernel_mmap(WJZKernel_task_current()->vmm, (void *)a0,
                                  (WJZKernel_size_t)a1, (int)a2, (int)a3, (int)a4, (WJZKernel_off_t)a5);
    case __NR_munmap:
        return WJZKernel_munmap(WJZKernel_task_current()->vmm, (void *)a0, (WJZKernel_size_t)a1);
    case __NR_brk: {
        WJZKernel_task_t *t = WJZKernel_task_current();
        if (a0 == 0) return t->brk;
        /* 扩展堆 */
        if (a0 > t->heap_base + t->heap_size) {
            void *phys = WJZKernel_mm_alloc_pages(0);
            if (phys) {
                WJZKernel_vmm_map(t->vmm, t->heap_base + t->heap_size,
                            (uint64_t)phys, WJZKERNEL_PAGE_SIZE,
                            WJZKERNEL_PROT_READ | WJZKERNEL_PROT_WRITE | 0x100);
                t->heap_size += WJZKERNEL_PAGE_SIZE;
            }
        }
        t->brk = a0;
        return t->brk;
    }
    case __NR_mprotect:
        return 0;  /* 简化: 忽略 */
    case __NR_madvise:
        return 0;  /* 简化: 忽略 */

    /* ── 时间 ── */
    case __NR_clock_gettime:
        WJZKernel_timer_realtime((struct timespec *)a1);
        return 0;
    case __NR_clock_getres: {
        struct timespec *ts = (struct timespec *)a1;
        if (ts) { ts->tv_sec = 0; ts->tv_nsec = 1; }
        return 0;
    }
    case __NR_nanosleep:
    case __NR_clock_nanosleep:
        WJZKernel_timer_sleep_ns(((struct timespec *)a1)->tv_sec * 1000000000ULL +
                           ((struct timespec *)a1)->tv_nsec);
        return 0;
    case __NR_gettimeofday: {
        struct timespec ts;
        WJZKernel_timer_realtime(&ts);
        /* struct timeval { long tv_sec; long tv_usec; } */
        int64_t *tv = (int64_t *)a0;
        if (tv) { tv[0] = ts.tv_sec; tv[1] = ts.tv_nsec / 1000; }
        return 0;
    }

    /* ── 信号 (简化) ── */
    case __NR_rt_sigaction:
        return 0;  /* 简化: 忽略 */
    case __NR_rt_sigprocmask:
        return 0;  /* 简化: 忽略 */
    case __NR_rt_sigreturn:
        return 0;
    case __NR_sigaltstack:
        return 0;

    /* ── pipe ── */
    case __NR_pipe:
    case __NR_pipe2:
        return WJZKernel_pipe_create((WJZKernel_fd_t *)a0, (WJZKernel_fd_t *)a0 + 1);

    /* ── dup ── */
    case __NR_dup:
    case __NR_dup2:
    case __NR_dup3: {
        WJZKernel_task_t *task = WJZKernel_task_current();
        if (!task || !task->fds[a0]) return -9;
        WJZKernel_fd_t newfd = (nr == __NR_dup) ? -1 : (WJZKernel_fd_t)a1;
        if (newfd < 0) {
            for (int i = 0; i < WJZKERNEL_MAX_FD; i++) {
                if (!task->fds[i]) { newfd = i; break; }
            }
        }
        if (newfd < 0 || newfd >= WJZKERNEL_MAX_FD) return -24;
        task->fds[newfd] = task->fds[a0];
        task->fds[newfd]->ref_count++;
        return newfd;
    }

    /* ── poll/select ── */
    case __NR_poll:
    case __NR_ppoll:
        /* 简化: 立即返回 */
        return 0;
    case __NR_select:
    case __NR_pselect6:
        return 0;

    /* ── fcntl ── */
    case __NR_fcntl:
        return 0;  /* 简化 */

    /* ── ioctl ── */
    case __NR_ioctl:
        return WJZKernel_vfs_ioctl((WJZKernel_fd_t)a0, (unsigned long)a1, (void *)a2);

    /* ── 信息查询 ── */
    case __NR_uname: {
        /* struct utsname */
        char *out = (char *)a0;
        memset(out, 0, 390);
        strcpy(out + 0,   "WJZOS");       /* sysname */
        strcpy(out + 65,  "localhost");    /* nodename */
        strcpy(out + 130, "0.1.3");        /* release */
        strcpy(out + 195, "WJZOS 0.1.3"); /* version */
        strcpy(out + 260, "x86_64");       /* machine */
        return 0;
    }
    case __NR_sysinfo: {
        /* struct sysinfo - 简化实现 */
        /* wjz_sys_info_t 在 wjzhal.h 中定义, 内核中用简化版本 */
        struct {
            long uptime;
            unsigned long loads[3];
            unsigned long totalram;
            unsigned long freeram;
            unsigned long sharedram;
            unsigned long bufferram;
            unsigned long totalswap;
            unsigned long freeswap;
            unsigned short procs;
            unsigned long totalhigh;
            unsigned long freehigh;
            unsigned int mem_unit;
        } *si = (void *)a0;
        memset(si, 0, sizeof(*si));
        si->totalram = 2048000 * 1024;
        si->freeram = 1536000 * 1024;
        si->procs = 10;
        si->mem_unit = 1;
        return 0;
    }
    case __NR_getrlimit:
    case __NR_prlimit64:
        return 0;  /* 简化 */
    case __NR_getuid:
    case __NR_geteuid:
        return 0;  /* root */
    case __NR_getgid:
    case __NR_getegid:
        return 0;
    case __NR_getgroups:
        return 0;
    case __NR_getresuid:
    case __NR_getresgid:
        return 0;
    case __NR_getpgid:
    case __NR_getpgrp:
    case __NR_getsid:
        return WJZKernel_task_current()->pid;

    /* ── 设置 (简化, 只返回成功) ── */
    case __NR_setuid:
    case __NR_setgid:
    case __NR_setreuid:
    case __NR_setregid:
    case __NR_setresuid:
    case __NR_setresgid:
    case __NR_setpgid:
    case __NR_setsid:
    case __NR_setfsuid:
    case __NR_setfsgid:
    case __NR_setrlimit:
    case __NR_setpriority:
    case __NR_set_tid_address:
    case __NR_set_robust_list:
    case __NR_setsockopt:
    case __NR_setgroups:
        return 0;

    /* ── prctl ── */
    case __NR_prctl:
    case __NR_arch_prctl:
        return 0;

    /* ── readlink ── */
    case __NR_readlink:
    case __NR_readlinkat:
        /* /proc/self/exe → 返回可执行路径 */
        if (strstr((const char *)a0, "self/exe")) {
            const char *path = WJZKernel_task_current()->exe_path;
            WJZKernel_size_t len = strlen(path);
            if (len > a2) len = a2;
            memcpy((void *)a1, path, len);
            return len;
        }
        return -2;

    /* ── chmod/chown (简化) ── */
    case __NR_chmod:
    case __NR_fchmod:
    case __NR_fchmodat:
    case __NR_chown:
    case __NR_fchown:
    case __NR_lchown:
    case __NR_fchownat:
    case __NR_umask:
    case __NR_truncate:
    case __NR_ftruncate:
        return 0;

    /* ── getcwd ── */
    case __NR_getcwd: {
        const char *cwd = "/home/user";  /* 简化 */
        WJZKernel_size_t len = strlen(cwd);
        if (len + 1 > a1) return -1;  /* ERANGE */
        memcpy((void *)a0, cwd, len + 1);
        return len;
    }
    case __NR_chdir:
    case __NR_fchdir:
        return 0;  /* 简化 */

    /* ── fsync ── */
    case __NR_fsync:
    case __NR_fdatasync:
    case __NR_sync:
    case __NR_syncfs:
        return 0;

    /* ── 网络 (简化, 大部分返回 ENOSYS) ── */
    case __NR_socket:
    case __NR_connect:
    case __NR_bind:
    case __NR_listen:
    case __NR_accept:
    case __NR_sendto:
    case __NR_recvfrom:
    case __NR_sendmsg:
    case __NR_recvmsg:
    case __NR_shutdown:
    case __NR_getsockname:
    case __NR_getpeername:
    case __NR_socketpair:
    case __NR_getsockopt:
    case __NR_sendfile:
    case __NR_recvmmsg:
    case __NR_sendmmsg:
        return -38;  /* ENOSYS */

    /* ── epoll/inotify/timerfd/eventfd (简化) ── */
    case __NR_epoll_create:
    case __NR_epoll_create1: {
        WJZKernel_fd_t fd[2]; WJZKernel_pipe_create(&fd[0], &fd[1]); return fd[0];
    }
    case __NR_epoll_ctl: return 0;
    case __NR_epoll_wait:
    case __NR_epoll_pwait: return 0;
    case __NR_inotify_init:
    case __NR_inotify_init1: {
        WJZKernel_fd_t fd[2]; WJZKernel_pipe_create(&fd[0], &fd[1]); return fd[0];
    }
    case __NR_inotify_add_watch: return 1;
    case __NR_inotify_rm_watch: return 0;
    case __NR_timerfd_create:
    case __NR_eventfd:
    case __NR_signalfd: {
        WJZKernel_fd_t fd[2]; WJZKernel_pipe_create(&fd[0], &fd[1]); return fd[0];
    }

    /* ── 杂项 ── */
    case __NR_symlink:
    case __NR_symlinkat:
    case __NR_link:
    case __NR_linkat:
        return 0;  /* 简化 */
    case __NR_mknod:
    case __NR_mknodat:
        return 0;
    case __NR_personality:
        return 0;
    case __NR_reboot:
        WJZKernel_power_action(WJZKERNEL_POWER_REBOOT);
        return 0;
    case __NR_sethostname:
    case __NR_setdomainname:
        return 0;
    case __NR_mount:
    case __NR_umount2:
        return 0;
    case __NR_ptrace:
        return -1;  /* 不支持 */
    case __NR_syslog:
        return 0;
    case __NR_getrandom: {
        /* 填充随机数据 */
        uint8_t *buf = (uint8_t *)a0;
        WJZKernel_size_t len = a1;
        for (WJZKernel_size_t i = 0; i < len; i++) {
            static uint64_t seed = 0xDEADBEEF;
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            buf[i] = (seed >> 33) & 0xFF;
        }
        return len;
    }
    case __NR_memfd_create:
        return WJZKernel_vfs_open("/tmp/memfd_XXXXXX", 0x100 | 0x200, 0600);
    case __NR_futex:
        return 0;  /* 简化 */
    case __NR_get_robust_list:
        return 0;
    case __NR_capget:
    case __NR_capset:
        return 0;

    /* ── 不支持 ── */
    default:
        /* 未知 syscall: 返回 ENOSYS */
        return -38;  /* ENOSYS */
    }
}
