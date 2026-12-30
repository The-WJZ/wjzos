/*
 * initrd.c — 把 bootloader 交给我们的 initrd (cpio newc) 解包进 ramfs
 *
 * 以前内核完全不解析 initrd: main.c 里 initrd_base/initrd_size 两个字段
 * 从来没人写过, parse_multiboot2 也不看 tag type 3 (module), 于是
 * build-initrd.sh 打出来的镜像永远是"打包了没人用"。
 *
 * 这里只认**未压缩**的 cpio newc (magic 070701/070702)。gzip 需要内核里
 * 有一个 inflate, 现在没有 —— 遇到 gzip 头就明确报出来, 不去猜。
 *
 * 格式 (newc, "SVR4 portable without CRC"):
 *   头部固定 110 字节: "070701" + 13 个 8 位十六进制字段
 *     ino mode uid gid nlink mtime filesize devmajor devminor
 *     rdevmajor rdevminor namesize check
 *   名字从偏移 110 开始, 长度 namesize (含结尾 NUL), 按 4 字节对齐
 *   文件内容紧跟在名字之后, 长度 filesize, 同样按 4 字节对齐
 *   "TRAILER!!!" 表示结束
 */

#include "WJZKernel.h"
#include <string.h>

#define CPIO_HDR        110
#define CPIO_NAME_OFF   110
#define CPIO_NAMESIZE_OFF 94
#define CPIO_FILESIZE_OFF 54
#define CPIO_MODE_OFF   14

#define CPIO_MODE_DIR   0040000     /* 目录 */
#define CPIO_MODE_FILE  0100000     /* 普通文件 */

#define INITRD_MAX_FILE (32 * 1024 * 1024)   /* 完整 CPython 二进制与标准库 zip */

/* 8 位十六进制 → 值; 遇到非法字符返回 0 (cpio 头损坏时当空字段处理) */
static uint32_t cpio_hex(const uint8_t *p, int n) {
    uint32_t v = 0;

    for (int i = 0; i < n; i++) {
        uint8_t c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9')      v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        else return 0;
    }
    return v;
}

static uint64_t align4(uint64_t v) { return (v + 3) & ~(uint64_t)3; }

/* 把 cpio 里的名字变成 VFS 绝对路径: 去掉前导 "./" 和 "/" */
static void cpio_to_path(const char *name, char *out, int out_size) {
    const char *p = name;

    while (p[0] == '.' && p[1] == '/') p += 2;
    while (p[0] == '/') p++;

    out[0] = '/';
    int i = 0;
    while (p[i] && i < out_size - 2) { out[i + 1] = p[i]; i++; }
    out[i + 1] = '\0';
}

/*
 * 从内存里的 cpio newc 解包到 ramfs。
 * 返回写入的文件数; <0 表示失败 (-1 参数/魔数不对, -2 gzip 压缩)。
 */
int WJZKernel_initrd_load(uint64_t base, uint64_t size) {
    const uint8_t *p   = (const uint8_t *)(uintptr_t)base;
    const uint8_t *end = p + size;

    int files = 0, dirs = 0, skipped = 0, failed = 0;

    if (!p || size < CPIO_HDR) return -1;

    /* gzip magic: 明确说清楚, 不要静默地"成功解包 0 个文件" */
    if (size > 2 && p[0] == 0x1F && p[1] == 0x8B) {
        WJZKernel_console_puts("[initrd] 镜像是 gzip 压缩的, 内核目前只认"
                               "未压缩的 cpio newc\n");
        WJZKernel_console_puts("[initrd] 用 `find . | cpio -o -H newc > initrd.cpio`"
                               " 打一份再交给 GRUB\n");
        return -2;
    }

    while (p + CPIO_HDR <= end) {
        if (memcmp(p, "070701", 6) != 0 && memcmp(p, "070702", 6) != 0) {
            WJZKernel_console_puts("[initrd] 头部不是 cpio newc, 停止解包\n");
            break;
        }

        uint32_t namesize = cpio_hex(p + CPIO_NAMESIZE_OFF, 8);
        uint32_t filesize = cpio_hex(p + CPIO_FILESIZE_OFF, 8);
        uint32_t mode     = cpio_hex(p + CPIO_MODE_OFF, 8);

        if (namesize == 0 || p + CPIO_HDR + namesize > end) break;

        const char *name = (const char *)(p + CPIO_NAME_OFF);
        if (strcmp(name, "TRAILER!!!") == 0) break;      /* 正常结束 */

        /* 名字之后的补位是相对"头部 + 名字"整段算的, 不是只补名字:
         * 头部 110 字节本身就不是 4 的倍数 (110 % 4 == 2)。
         * 只按 namesize 补的话, 第一个条目之后就会错位 2 字节,
         * 下一个头部自然不再是 070701 —— 表现为"解出一个目录就停"。 */
        uint64_t name_bytes = (uint64_t)CPIO_HDR + namesize;   /* 含结尾 NUL */
        uint64_t name_pad   = (4 - (name_bytes & 3)) & 3;

        const uint8_t *data = p + name_bytes + name_pad;
        if (data > end || (uint64_t)(end - data) < filesize) {
            WJZKernel_console_puts("[initrd] 条目越界, 停止解包\n");
            break;
        }

        /* "." / ".." 是目录自己, 不用建 */
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
            p = data + align4(filesize);
            continue;
        }

        char path[512];
        cpio_to_path(name, path, (int)sizeof(path));

        /* "" 或 "/" 就是根目录本身, 跳过 */
        if (path[0] == '/' && path[1] == '\0') {
            p = data + align4(filesize);
            continue;
        }

        if ((mode & 0170000) == CPIO_MODE_DIR) {
            /* vfs_mkdir 会把中间目录一起建出来 */
            if (WJZKernel_vfs_mkdir(path, 0755) == 0) dirs++;
            else failed++;
        } else if ((mode & 0170000) == CPIO_MODE_FILE) {
            if (filesize > INITRD_MAX_FILE) {
                WJZKernel_console_printf("[initrd] %s 太大 (%u 字节), 跳过\n",
                                         path, filesize);
                skipped++;
            } else {
                /* 0x100 = O_CREAT, 与 vfs.c 的 ramfs_open 约定一致 */
                WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0x100, 0644);
                if (fd < 0) {
                    WJZKernel_console_printf("[initrd] 建不了 %s, 跳过\n", path);
                    failed++;
                } else {
                    if (filesize > 0 &&
                        WJZKernel_vfs_write(fd, data, filesize) < 0) {
                        WJZKernel_console_printf("[initrd] 写 %s 失败 (内存不足?)\n",
                                                 path);
                        failed++;
                    } else {
                        files++;
                    }
                    WJZKernel_vfs_close(fd);
                }
            }
        } else {
            skipped++;      /* 符号链接/设备节点: ramfs 暂不支持, 跳过 */
        }

        p = data + align4(filesize);
    }

    /* 汇总行只在 boot_log 开着时打; 单个文件失败上面的报错仍然照打 */
    if (WJZKernel_settings_boot("boot_log", 0))
        WJZKernel_console_printf("[initrd] 解包完成: %d 个文件, %d 个目录"
                                 " (跳过 %d, 失败 %d)\n",
                                 files, dirs, skipped, failed);
    return files;
}
