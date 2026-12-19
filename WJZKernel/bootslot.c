/*
 * bootslot.c — ISO 启动盘上的 A/B 内核槽
 *
 * 背景: 机器可以从"混合 ISO 当作可写 virtio 硬盘"启动。ISO 里预留了两份
 * 8MB 内核 + 4MB initrd + 1 字节 slot 文件, 更新时把新内核/initrd 原地
 * 写进**非当前槽**, SHA256 通过后把 slot 改成新槽的字母, 重启即可。
 * 新内核起不来时, GRUB 菜单里还能手动选回旧槽。
 *
 * 槽位大小是 ISO 文件本身的大小 (xorriso 里就是 8MB/4MB 的填充文件),
 * 所以这里不需要编译期常量: 运行时用 ISO9660 目录项读 extent 和大小。
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

#define SLOT_SEC 2048

typedef struct {
    int      active;
    char     letter;        /* 'a' / 'b' */
    uint32_t lba;           /* 2048 字节扇区 */
    uint32_t limit;         /* 槽位字节数 (ISO 目录项大小) */
    uint32_t off;
    uint8_t  buf[16384];    /* 32 扇区一次写完, 避免 4MB 变成 8000 次请求 */
    uint32_t fill;
} slot_sink_t;

static int  g_ready;
static char g_running = 'a';
static char g_file_slot = 'a';
static uint32_t g_slot_lba, g_slot_size;
static slot_sink_t g_sink;

static const char *slot_path(char letter, int initrd) {
    /* 主卷 (非 Rock Ridge) 把 '-' 写成 '_'，所以内核按主卷名找 */
    if (initrd)
        return (letter == 'b') ? "/BOOT/INITRD_B.CPIO" : "/BOOT/INITRD_A.CPIO";
    return (letter == 'b') ? "/BOOT/WJZKERNEL_B.ELF" : "/BOOT/WJZKERNEL_A.ELF";
}

static int slot_write_raw(uint32_t lba, const void *buf, uint32_t bytes) {
    int dev = WJZKernel_blk_boot_dev();
    if (dev < 0) return -1;
    return WJZKernel_blk_write_dev(dev, (uint64_t)lba * (SLOT_SEC / 512), buf,
                                   (bytes + 511) / 512);
}

/* 重写 /BOOT/GRUB/MENU.CFG: GRUB 不支持 $(...) 取值, 所以默认项只能由
 * 内核在切槽时直接改写这份菜单。文件在 ISO 里固定 2KB, 用空格补齐。 */
static int slot_write_menu(char letter) {
    uint32_t lba, size;
    if (WJZKernel_iso_find("/BOOT/GRUB/MENU.CFG", &lba, &size) != 0) return -1;
    if (size < 512) return -1;

    static char buf[2048];
    if (size > sizeof(buf)) size = sizeof(buf);
    memset(buf, ' ', sizeof(buf));

    const char *head =
        "set timeout=3\n"
        "set default=%d\n"
        "menuentry \"WJZOS A (previous kernel)\" {\n"
        "    multiboot2 /boot/WJZKernel-a.elf wjzos.slot=a\n"
        "    module2 /boot/initrd-a.cpio\n"
        "    boot\n"
        "}\n"
        "menuentry \"WJZOS B (updated kernel)\" {\n"
        "    multiboot2 /boot/WJZKernel-b.elf wjzos.slot=b\n"
        "    module2 /boot/initrd-b.cpio\n"
        "    boot\n"
        "}\n"
        "menuentry \"WJZOS ISO fallback\" {\n"
        "    multiboot2 /boot/WJZKernel.elf wjzos.slot=a\n"
        "    module2 /boot/initrd.cpio\n"
        "    boot\n"
        "}\n";
    int n = snprintf(buf, sizeof(buf), head, letter == 'b' ? 1 : 0);
    if (n < 0) return -1;
    return slot_write_raw(lba, buf, size);
}

int WJZKernel_bootslot_init(void) {
    g_ready = 0;
    g_running = 'a';
    g_file_slot = 'a';

    if (WJZKernel_blk_boot_dev() < 0) return -1;
    if (WJZKernel_iso_find("/BOOT/SLOT", &g_slot_lba, &g_slot_size) != 0) return -2;

    uint8_t ch = 0;
    if (WJZKernel_iso_read(g_slot_lba, g_slot_size, 0, &ch, 1) != 0) return -3;
    if (ch == 'b' || ch == 'B') g_file_slot = 'b';
    else                        g_file_slot = 'a';

    g_ready = 1;
    return 0;
}

/* GRUB 通过 multiboot2 cmdline 告诉我们"这次实际从哪个槽启动"。
 * 用户在菜单里手选 A 回滚时, 这一句会把 slot 文件改回 a, 下次默认就是 A。 */
void WJZKernel_bootslot_set_running(char letter) {
    if (letter != 'a' && letter != 'b') return;
    g_running = letter;
    if (g_ready && g_file_slot != letter) {
        uint8_t ch = (uint8_t)letter;
        if (slot_write_raw(g_slot_lba, &ch, 1) == 0) {
            g_file_slot = letter;
            slot_write_menu(letter);
        }
    }
}

int  WJZKernel_bootslot_ready(void) { return g_ready; }
char WJZKernel_bootslot_running(void) { return g_running; }
char WJZKernel_bootslot_next(void) { return (g_running == 'a') ? 'b' : 'a'; }

/* 开始写某个槽: kind 0=内核 1=initrd */
int WJZKernel_bootslot_begin(char letter, int kind) {
    if (!g_ready) return -1;
    if (letter != 'a' && letter != 'b') return -1;

    uint32_t lba, size;
    if (WJZKernel_iso_find(slot_path(letter, kind), &lba, &size) != 0) return -1;
    if (size < 64 * 1024) return -1;

    memset(&g_sink, 0, sizeof(g_sink));
    g_sink.active = 1;
    g_sink.letter = letter;
    g_sink.lba = lba;
    g_sink.limit = size;
    return 0;
}

int WJZKernel_bootslot_write(const void *data, uint32_t len) {
    if (!g_sink.active) return -1;
    const uint8_t *p = (const uint8_t *)data;

    while (len > 0) {
        uint32_t room = (uint32_t)sizeof(g_sink.buf) - g_sink.fill;
        uint32_t n = (len < room) ? len : room;
        memcpy(g_sink.buf + g_sink.fill, p, n);
        g_sink.fill += n;
        p += n;
        len -= n;

        if (g_sink.fill == sizeof(g_sink.buf)) {
            if (g_sink.off + g_sink.fill > g_sink.limit) return -1;
            if (slot_write_raw(g_sink.lba + g_sink.off / SLOT_SEC, g_sink.buf,
                               g_sink.fill) != 0)
                return -1;
            g_sink.off += g_sink.fill;
            g_sink.fill = 0;
        }
    }
    return 0;
}

int WJZKernel_bootslot_end(void) {
    if (!g_sink.active) return -1;
    if (g_sink.fill > 0) {
        uint32_t n = g_sink.fill;
        /* 补齐到 512 的整数倍再写, 避免把栈上的垃圾写进槽 */
        while (n % 512) g_sink.buf[n++] = 0;
        if (g_sink.off + n > g_sink.limit) return -1;
        if (slot_write_raw(g_sink.lba + g_sink.off / SLOT_SEC, g_sink.buf, n) != 0)
            return -1;
        g_sink.off += n;
        g_sink.fill = 0;
    }
    g_sink.active = 0;
    return 0;
}

void WJZKernel_bootslot_abort(void) {
    g_sink.active = 0;
}

/* 切换 slot 文件; 1 字节, 但按 512 字节扇区写 */
int WJZKernel_bootslot_commit(char letter) {
    if (!g_ready) return -1;
    if (letter != 'a' && letter != 'b') return -1;
    uint8_t buf[512];
    memset(buf, 0, sizeof(buf));
    buf[0] = (uint8_t)letter;
    if (slot_write_raw(g_slot_lba, buf, 1) != 0) return -1;
    g_file_slot = letter;
    slot_write_menu(letter);
    return 0;
}
