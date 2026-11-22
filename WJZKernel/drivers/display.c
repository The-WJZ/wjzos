/*
 * drivers/display.c — WJZOS 自研显示驱动
 * 替代 Linux DRM/KMS，直接操作 GPU 寄存器
 */

#include "WJZKernel.h"
#include "fb.h"
#include <stdint.h>
#include <string.h>

/* ═══════════════════════════════════════════════════════════════
 *  PCI 设备发现
 * ═══════════════════════════════════════════════════════════════ */

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static uint32_t pci_read(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off) {
    uint32_t addr = (1 << 31) | (bus << 16) | (dev << 11) | (func << 8) | (off & 0xFC);
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

/* 扫描 PCI 总线找 VGA 设备 */
static int find_gpu(uint8_t *bus, uint8_t *dev, uint8_t *func) {
    for (int b = 0; b < 256; b++) {
        for (int d = 0; d < 32; d++) {
            for (int f = 0; f < 8; f++) {
                uint32_t id = pci_read(b, d, f, 0);
                if (id == 0xFFFFFFFF) continue;
                uint32_t class_code = pci_read(b, d, f, 8) >> 8;
                /* 0x030000 = VGA 兼容控制器 */
                if ((class_code >> 8) == 0x0300) {
                    *bus = b; *dev = d; *func = f;
                    return 0;
                }
            }
        }
    }
    return -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  DRM 寄存器操作 (Intel VGA 兼容模式)
 * ═══════════════════════════════════════════════════════════════ */

/* VGA 寄存器 */
#define VGA_CRTC_INDEX   0x3D4
#define VGA_CRTC_DATA    0x3D5
#define VGA_SEQ_INDEX    0x3C4
#define VGA_SEQ_DATA     0x3C5
#define VGA_GC_INDEX     0x3CE
#define VGA_GC_DATA      0x3CF
#define VGA_ATTR_INDEX   0x3C0
#define VGA_MISC_READ    0x3CC
#define VGA_MISC_WRITE   0x3C2

/* 线性帧缓冲 (由 bootloader 或 EFI 设置) */
static void *g_fb_addr = NULL;
static uint32_t g_fb_width = 0;
static uint32_t g_fb_height = 0;
static uint32_t g_fb_pitch = 0;
static uint32_t g_fb_bpp = 32;

int WJZKernel_display_init(WJZKernel_display_t *disp) {
    memset(disp, 0, sizeof(*disp));

    /* 优先使用 GRUB 通过 multiboot2 framebuffer tag 给的线性帧缓冲 */
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (fb && fb->valid && fb->bpp >= 24) {
        g_fb_addr   = (void *)(uintptr_t)fb->addr;
        g_fb_width  = fb->width;
        g_fb_height = fb->height;
        g_fb_pitch  = fb->pitch;
        g_fb_bpp    = fb->bpp;

        disp->crtc_id = 1;
        disp->connector_id = 1;
        disp->current_fb = 0;
        disp->fb[0].width = g_fb_width;
        disp->fb[0].height = g_fb_height;
        disp->fb[0].stride = g_fb_pitch;
        disp->fb[0].format = 0x34325258;  /* XRGB8888 */
        disp->fb[0].map_addr = g_fb_addr;
        return 0;
    }

    /* 后备: VGA 文本模式 80x25 */
    g_fb_addr = (void *)0xB8000;
    g_fb_width = 80;
    g_fb_height = 25;
    g_fb_pitch = 160;  /* 80 字符 × 2 字节 */
    g_fb_bpp = 16;

    disp->crtc_id = 1;
    disp->connector_id = 1;
    disp->current_fb = 0;
    disp->fb[0].width = g_fb_width;
    disp->fb[0].height = g_fb_height;
    disp->fb[0].stride = g_fb_pitch;
    disp->fb[0].format = 0;  /* 文本模式 */
    disp->fb[0].map_addr = g_fb_addr;

    return 0;
}

int WJZKernel_display_set_mode(WJZKernel_display_t *disp, uint32_t w, uint32_t h, uint32_t hz) {
    /* 尚未接入 EFI GOP / VBE 模式设置, 因此无法真正切到图形模式。
     *
     * 这里绝对不能改写 g_fb_bpp/g_fb_pitch: display_init 把帧缓冲初始化
     * 成 VGA 文本模式 (0xB8000, bpp=16), 而 WJZKernel_fb_putchar 只在
     * bpp==16 时才写显存。以前这个函数无条件把 bpp 改成 32, 结果
     * main.c 启动流程里一调 set_mode, 后续所有屏幕输出都静默失效
     * (屏幕看起来像卡死, 其实只是每个字符都不写)。
     *
     * 等真正实现图形模式时, 这里再统一切换 bpp 并重设绘图原语。 */
    /* 真实图形模式已由 GRUB (multiboot2 framebuffer tag) 设定好。
     * 绝不能再用调用方传的 1080x1920 去覆盖 g_fb_*, 否则步长与实际
     * 帧缓冲不一致, 屏幕会花屏。 */
    if (g_fb_addr != (void *)0xB8000) {
        (void)w; (void)h; (void)hz;
        return 0;
    }

    /* 文本模式: 保持 80x25 文本帧缓冲不变 */
    disp->fb[0].width  = g_fb_width;
    disp->fb[0].height = g_fb_height;
    disp->fb[0].stride = g_fb_pitch;
    disp->fb[0].format = 0;
    return 0;
}

int WJZKernel_display_create_fb(WJZKernel_display_t *disp, WJZKernel_framebuffer_t *fb,
                          uint32_t w, uint32_t h) {
    /* 分配帧缓冲内存 */
    uint64_t size = w * h * 4;  /* 32bpp */
    uint64_t pages = (size + WJZKERNEL_PAGE_SIZE - 1) / WJZKERNEL_PAGE_SIZE;
    void *mem = WJZKernel_mm_alloc_pages(0);  /* 简化 */
    if (!mem) return -1;

    fb->width = w;
    fb->height = h;
    fb->stride = w * 4;
    fb->format = 0x34325258;  /* DRM_FORMAT_XRGB8888 */
    fb->map_addr = mem;
    fb->fb_id = 0;
    fb->handle = 0;

    return 0;
}

int WJZKernel_display_page_flip(WJZKernel_display_t *disp) {
    /* 切换双缓冲 */
    disp->current_fb ^= 1;

    /* 设置 CRTC 指向新的帧缓冲地址 */
    if (g_fb_bpp == 32 && disp->fb[disp->current_fb].map_addr) {
        /* 通过 VGA 寄存器或 MMIO 更新帧缓冲地址 */
        uint64_t fb_addr = (uint64_t)disp->fb[disp->current_fb].map_addr;
        /* 对于 VGA 兼容: 直接 memcpy 到显存 */
        if (g_fb_addr == (void *)0xB8000) {
            /* 文本模式: 不需要翻转 */
        } else {
            /* 图形模式: 设置 Start Address 寄存器 */
            outb(VGA_CRTC_INDEX, 0x0C);  /* Start Address High */
            outb(VGA_CRTC_DATA, (fb_addr >> 8) & 0xFF);
            outb(VGA_CRTC_INDEX, 0x0D);  /* Start Address Low */
            outb(VGA_CRTC_DATA, fb_addr & 0xFF);
        }
    }

    return 0;
}

/* 帧缓冲绘制原语已迁移到 fb.c
 * (WJZKernel_fb_putpixel / _fill / _blit_1bpp / _scroll_up)。
 * 这里不再重复定义, 否则会和 fb.c 的全局符号冲突导致链接失败。 */
