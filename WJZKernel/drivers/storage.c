/*
 * drivers/storage.c — WJZOS 存储驱动
 * eMMC/SD 卡驱动 + ext2/ext4 文件系统支持
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

/* ═══════════════════════════════════════════════════════════════
 *  eMMC/SD 驱动 (简化版)
 * ═══════════════════════════════════════════════════════════════ */

/* SD/MMC 寄存器 (以常见的 SDHCI 为例) */
#define SDHCI_DMA_ADDRESS     0x00
#define SDHCI_BLOCK_SIZE      0x04
#define SDHCI_BLOCK_COUNT     0x06
#define SDHCI_ARGUMENT        0x08
#define SDHCI_TRANSFER_MODE   0x0C
#define SDHCI_COMMAND         0x0E
#define SDHCI_RESPONSE        0x10
#define SDHCI_BUFFER          0x20
#define SDHCI_PRESENT_STATE   0x24
#define SDHCI_HOST_CONTROL    0x28
#define SDHCI_POWER_CONTROL   0x29
#define SDHCI_CLOCK_CONTROL   0x2C
#define SDHCI_INT_STATUS      0x30
#define SDHCI_INT_ENABLE      0x34
#define SDHCI_HOST_VERSION    0xFE

typedef struct {
    void     *base;        /* MMIO 基址 */
    uint32_t  version;
    uint32_t  ocr;         /* 操作条件寄存器 */
    uint32_t  rca;         /* 相对卡地址 */
    uint64_t  capacity;    /* 卡容量 (字节) */
    uint32_t  block_size;
    bool      is_sdhc;
} sdhci_t;

static sdhci_t g_mmc;

static void sdhci_write32(sdhci_t *mmc, int reg, uint32_t val) {
    volatile uint32_t *addr = (volatile uint32_t *)((char *)mmc->base + reg);
    *addr = val;
}

static uint32_t sdhci_read32(sdhci_t *mmc, int reg) {
    volatile uint32_t *addr = (volatile uint32_t *)((char *)mmc->base + reg);
    return *addr;
}

static void sdhci_write8(sdhci_t *mmc, int reg, uint8_t val) {
    volatile uint8_t *addr = (volatile uint8_t *)((char *)mmc->base + reg);
    *addr = val;
}

/* 发送 SD 命令 */
static int sdhci_send_cmd(sdhci_t *mmc, uint32_t cmd, uint32_t arg, uint32_t *resp) {
    /* 等待命令线空闲 */
    int timeout = 100000;
    while (timeout-- > 0) {
        if (!(sdhci_read32(mmc, SDHCI_PRESENT_STATE) & (1 << 24))) break;
    }
    if (timeout <= 0) return -1;

    /* 设置参数 */
    sdhci_write32(mmc, SDHCI_ARGUMENT, arg);

    /* 发送命令 */
    uint16_t cmd_reg = cmd & 0x3F;
    if (resp) cmd_reg |= (1 << 5);  /* 需要响应 */
    sdhci_write32(mmc, SDHCI_COMMAND, cmd_reg);

    /* 等待完成 */
    timeout = 100000;
    while (timeout-- > 0) {
        uint32_t status = sdhci_read32(mmc, SDHCI_INT_STATUS);
        if (status & (1 << 0)) {  /* 命令完成 */
            sdhci_write32(mmc, SDHCI_INT_STATUS, status);
            if (resp) {
                *resp = sdhci_read32(mmc, SDHCI_RESPONSE);
            }
            return 0;
        }
        if (status & (1 << 16)) {  /* 错误 */
            sdhci_write32(mmc, SDHCI_INT_STATUS, status);
            return -1;
        }
    }

    return -1;
}

/* 初始化 SD 卡 */
int sd_init(sdhci_t *mmc) {
    /* 重置 */
    sdhci_write8(mmc, SDHCI_POWER_CONTROL, 0);
    /* ... */

    /* CMD0: GO_IDLE_STATE */
    sdhci_send_cmd(mmc, 0, 0, NULL);

    /* CMD8: SEND_IF_COND */
    uint32_t resp;
    if (sdhci_send_cmd(mmc, 8, 0x000001AA, &resp) == 0) {
        mmc->is_sdhc = true;
    }

    /* ACMD41: 发送操作条件 */
    for (int i = 0; i < 100; i++) {
        sdhci_send_cmd(mmc, 55, 0, NULL);  /* CMD55: APP_CMD */
        if (sdhci_send_cmd(mmc, 41, 0x40FF8000, &resp) == 0) {
            if (resp & (1 << 31)) {  /* 卡就绪 */
                mmc->ocr = resp;
                break;
            }
        }
    }

    /* CMD2: ALL_SEND_CID */
    sdhci_send_cmd(mmc, 2, 0, NULL);

    /* CMD3: SEND_RELATIVE_ADDR */
    if (sdhci_send_cmd(mmc, 3, 0, &resp) == 0) {
        mmc->rca = resp >> 16;
    }

    /* CMD7: SELECT_CARD */
    sdhci_send_cmd(mmc, 7, mmc->rca << 16, NULL);

    /* CMD9: SEND_CSD — 获取卡容量 */
    /* ... */

    mmc->block_size = 512;
    return 0;
}

/* 读取扇区 */
int sd_read(sdhci_t *mmc, uint64_t sector, void *buf, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        uint32_t lba = mmc->is_sdhc ? (sector + i) : (sector + i) * 512;

        /* 设置块大小 */
        sdhci_write32(mmc, SDHCI_BLOCK_SIZE, 512);
        sdhci_write32(mmc, SDHCI_BLOCK_COUNT, 1);

        /* CMD17: READ_SINGLE_BLOCK */
        if (sdhci_send_cmd(mmc, 17, lba, NULL) != 0) return -1;

        /* 等待数据 */
        int timeout = 100000;
        while (timeout-- > 0) {
            uint32_t status = sdhci_read32(mmc, SDHCI_INT_STATUS);
            if (status & (1 << 5)) {  /* 缓冲区就绪 */
                sdhci_write32(mmc, SDHCI_INT_STATUS, status);
                break;
            }
        }

        /* 读取数据 */
        uint32_t *p = (uint32_t *)((char *)buf + i * 512);
        for (int j = 0; j < 128; j++) {  /* 512 / 4 = 128 */
            p[j] = sdhci_read32(mmc, SDHCI_BUFFER);
        }
    }

    return 0;
}

/* 写入扇区 */
int sd_write(sdhci_t *mmc, uint64_t sector, const void *buf, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        uint32_t lba = mmc->is_sdhc ? (sector + i) : (sector + i) * 512;

        sdhci_write32(mmc, SDHCI_BLOCK_SIZE, 512);
        sdhci_write32(mmc, SDHCI_BLOCK_COUNT, 1);

        /* CMD24: WRITE_BLOCK */
        if (sdhci_send_cmd(mmc, 24, lba, NULL) != 0) return -1;

        /* 等待缓冲区就绪 */
        int timeout = 100000;
        while (timeout-- > 0) {
            uint32_t status = sdhci_read32(mmc, SDHCI_INT_STATUS);
            if (status & (1 << 4)) {  /* 缓冲区写就绪 */
                sdhci_write32(mmc, SDHCI_INT_STATUS, status);
                break;
            }
        }

        /* 写入数据 */
        const uint32_t *p = (const uint32_t *)((const char *)buf + i * 512);
        for (int j = 0; j < 128; j++) {
            sdhci_write32(mmc, SDHCI_BUFFER, p[j]);
        }

        /* 等待写完成 */
        timeout = 100000;
        while (timeout-- > 0) {
            uint32_t status = sdhci_read32(mmc, SDHCI_INT_STATUS);
            if (status & (1 << 1)) {
                sdhci_write32(mmc, SDHCI_INT_STATUS, status);
                break;
            }
        }
    }

    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  ext2/ext4 文件系统 (最小化读取支持)
 * ═══════════════════════════════════════════════════════════════ */

/* ext2 超级块 */
typedef struct __attribute__((packed)) {
    uint32_t s_inodes_count;
    uint32_t s_blocks_count;
    uint32_t s_r_blocks_count;
    uint32_t s_free_blocks_count;
    uint32_t s_free_inodes_count;
    uint32_t s_first_data_block;
    uint32_t s_log_block_size;
    uint32_t s_log_frag_size;
    uint32_t s_blocks_per_group;
    uint32_t s_frags_per_group;
    uint32_t s_inodes_per_group;
    uint32_t s_mtime;
    uint32_t s_wtime;
    uint16_t s_mnt_count;
    uint16_t s_max_mnt_count;
    uint16_t s_magic;
    uint16_t s_state;
    uint16_t s_errors;
    uint16_t s_minor_rev_level;
    uint32_t s_lastcheck;
    uint32_t s_checkinterval;
    uint32_t s_creator_os;
    uint32_t s_rev_level;
    uint16_t s_def_resuid;
    uint16_t s_def_resgid;
    /* ... */
} ext2_superblock_t;

/* ext2 inode */
typedef struct __attribute__((packed)) {
    uint16_t i_mode;
    uint16_t i_uid;
    uint32_t i_size;
    uint32_t i_atime;
    uint32_t i_ctime;
    uint32_t i_mtime;
    uint32_t i_dtime;
    uint16_t i_gid;
    uint16_t i_links_count;
    uint32_t i_blocks;
    uint32_t i_flags;
    uint32_t i_osd1;
    uint32_t i_block[15];  /* 0-11: 直接, 12: 间接, 13: 双间接, 14: 三间接 */
    /* ... */
} ext2_inode_t;

#define EXT2_SUPERBLOCK_OFFSET 1024
#define EXT2_MAGIC 0xEF53

static struct {
    sdhci_t *disk;
    uint32_t block_size;
    uint32_t inodes_per_group;
    uint32_t blocks_per_group;
    uint32_t inode_size;
    uint32_t group_count;
} g_ext2;

int ext2_mount(sdhci_t *disk) {
    g_ext2.disk = disk;

    /* 读取超级块 */
    uint8_t buf[1024];
    sd_read(disk, EXT2_SUPERBLOCK_OFFSET / 512, buf, 2);

    ext2_superblock_t *sb = (ext2_superblock_t *)buf;
    if (sb->s_magic != EXT2_MAGIC) return -1;

    g_ext2.block_size = 1024 << sb->s_log_block_size;
    g_ext2.inodes_per_group = sb->s_inodes_per_group;
    g_ext2.blocks_per_group = sb->s_blocks_per_group;
    g_ext2.inode_size = (sb->s_rev_level >= 1) ? *((uint16_t *)(buf + 88)) : 128;
    g_ext2.group_count = (sb->s_blocks_count + sb->s_blocks_per_group - 1) / sb->s_blocks_per_group;

    return 0;
}

/* 读取 inode */
static int ext2_read_inode(uint32_t inode_num, ext2_inode_t *inode) {
    /* 计算 inode 所在的块组和偏移 */
    uint32_t group = (inode_num - 1) / g_ext2.inodes_per_group;
    uint32_t index = (inode_num - 1) % g_ext2.inodes_per_group;

    /* 读取 inode 表 */
    /* 读取块组描述符获取 inode 表位置 */
    /* 块组描述符在超级块之后的第一个块 */
    uint8_t gd_buf[512];
    uint64_t gd_block = (EXT2_SUPERBLOCK_OFFSET / g_ext2.block_size) + 1;
    sd_read(g_ext2.disk, gd_block * g_ext2.block_size / 512, gd_buf, 1);

    /* 块组描述符: { bg_block_bitmap, bg_inode_bitmap, bg_inode_table, ... } */
    uint32_t *gd = (uint32_t *)gd_buf;
    uint64_t inode_table_block = gd[2];  /* bg_inode_table */
    uint64_t byte_offset = inode_table_block * g_ext2.block_size + index * g_ext2.inode_size;
    uint64_t sector = byte_offset / 512;

    uint8_t buf[512];
    sd_read(g_ext2.disk, sector, buf, 1);

    uint32_t offset_in_sector = byte_offset % 512;
    memcpy(inode, buf + offset_in_sector, sizeof(ext2_inode_t));

    return 0;
}

/* 从 inode 读取文件数据 */
int ext2_read_file(uint32_t inode_num, void *buf, uint64_t size) {
    ext2_inode_t inode;
    if (ext2_read_inode(inode_num, &inode) != 0) return -1;

    uint64_t bytes_read = 0;
    uint8_t *out = buf;

    /* 读取直接块 */
    for (int i = 0; i < 12 && bytes_read < size; i++) {
        if (inode.i_block[i] == 0) break;
        uint32_t to_read = g_ext2.block_size;
        if (bytes_read + to_read > size) to_read = size - bytes_read;
        sd_read(g_ext2.disk, inode.i_block[i] * g_ext2.block_size / 512,
                out + bytes_read, to_read / 512);
        bytes_read += to_read;
    }

    /* 读取间接块 (12号块) */
    if (inode.i_block[12] && bytes_read < size) {
        uint32_t indirect[WJZKERNEL_PAGE_SIZE / 4];
        sd_read(g_ext2.disk, inode.i_block[12] * g_ext2.block_size / 512,
                indirect, g_ext2.block_size / 512);
        for (int i = 0; i < g_ext2.block_size / 4 && bytes_read < size; i++) {
            if (indirect[i] == 0) break;
            uint32_t to_read = g_ext2.block_size;
            if (bytes_read + to_read > size) to_read = size - bytes_read;
            sd_read(g_ext2.disk, indirect[i] * g_ext2.block_size / 512,
                    out + bytes_read, to_read / 512);
            bytes_read += to_read;
        }
    }

    /* 读取双间接块 (13号块) */
    if (inode.i_block[13] && bytes_read < size) {
        uint32_t dindirect[WJZKERNEL_PAGE_SIZE / 4];
        sd_read(g_ext2.disk, inode.i_block[13] * g_ext2.block_size / 512,
                dindirect, g_ext2.block_size / 512);
        for (int i = 0; i < g_ext2.block_size / 4 && bytes_read < size; i++) {
            if (dindirect[i] == 0) break;
            uint32_t indirect[WJZKERNEL_PAGE_SIZE / 4];
            sd_read(g_ext2.disk, dindirect[i] * g_ext2.block_size / 512,
                    indirect, g_ext2.block_size / 512);
            for (int j = 0; j < g_ext2.block_size / 4 && bytes_read < size; j++) {
                if (indirect[j] == 0) break;
                uint32_t to_read = g_ext2.block_size;
                if (bytes_read + to_read > size) to_read = size - bytes_read;
                sd_read(g_ext2.disk, indirect[j] * g_ext2.block_size / 512,
                        out + bytes_read, to_read / 512);
                bytes_read += to_read;
            }
        }
    }

    return bytes_read;
}
