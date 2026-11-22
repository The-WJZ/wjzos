/*
 * userprog.S — 用户态演示程序 (真实运行在环 3)
 *
 * 位置无关: 消息用栈上的两个字节构造, 不引用内核镜像地址。
 * 系统调用约定: rax=号, rdi/rsi/rdx 传参, int $0x80。
 *
 * 用户栈的 "红区" 在这里是安全的: 中断/系统调用会切到内核栈,
 * 不会踩到 rsp 下面这两个字节。
 */

.section .rodata

/* ── 演示程序: 每轮打印 "X\n", 忙等一会儿再来一轮 ── */
.global user_blob_start
.global user_blob_tag
.global user_blob_end
user_blob_start:
    mov $12, %r8                /* 打印 12 次后退出 */
1:
    movb user_blob_tag(%rip), %al
    movb %al, -2(%rsp)          /* 第 1 字节: 自己的字符 */
    movb $0x0A, -1(%rsp)        /* 第 2 字节: 换行 */
    lea -2(%rsp), %rsi

    xor %rax, %rax              /* SYS_WRITE */
    mov $2, %rdx                /* 2 字节 */
    mov $1, %rdi                /* fd 1 = 控制台 */
    int $0x80

    mov $600000, %rcx           /* 忙等: 只有定时器抢占才能让 A/B 交替 */
2:
    dec %rcx
    jnz 2b

    dec %r8
    jnz 1b

    mov $1, %rax                /* SYS_EXIT */
    xor %rdi, %rdi
    int $0x80
3:
    jmp 3b

/* 每个任务打印不同字符: 内核直接改这一字节为 'A'/'B' */
user_blob_tag:
    .byte '?'
user_blob_end:

/* ── 越权访问程序: 写内核地址, 应当被缺页异常终止 ── */
.global user_fault_start
.global user_fault_end
user_fault_start:
    mov $0x100000, %rbx         /* 1MB 处是内核代码, 页表项没有 U 位 */
    movb $0, (%rbx)
4:
    jmp 4b
user_fault_end:
