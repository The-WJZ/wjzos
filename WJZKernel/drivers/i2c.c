/*
 * drivers/i2c.c — I2C 控制器读取 (骨架)
 *
 * 目标硬件上的触摸屏挂在 I2C 总线上 (地址 0x38/0x5D)。
 * 尚未实现具体控制器 (Intel INT33C3 / DesignWare / bit-bang),
 * 因此读取一律失败。
 *
 * 关键约定: 失败时必须把缓冲区清零。
 * drivers/input.c 的 touch_isr 里 data 是未初始化的栈数组, 直接
 * parse 未清零的垃圾数据会产生假触摸事件 (num_points 会读到随机值)。
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

int i2c_read(uint8_t addr, uint8_t *buf, size_t len) {
    (void)addr;

    if (buf && len) memset(buf, 0, len);

    /* TODO: 枚举 I2C 适配器并按 addr 发起一次读事务。
     * 失败路径保持返回 -1 (无适配器 / 设备无应答)。 */
    return -1;
}
