/*
 * device.c — 设备注册表 (设备驱动框架)
 *
 * display.c / input.c / storage.c 各自 probe 之后挂到这里,
 * 上层用 WJZKernel_device_find() 按类型取第一个匹配设备。
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

static WJZKernel_device_t *g_devices = NULL;

int WJZKernel_device_register(WJZKernel_device_t *dev) {
    if (!dev) return WJZKERNEL_ERR_INVAL;

    dev->next = g_devices;
    g_devices = dev;
    return WJZKERNEL_OK;
}

WJZKernel_device_t *WJZKernel_device_find(WJZKernel_dev_type_t type, int index) {
    if (index < 0) return NULL;

    int seen = 0;
    for (WJZKernel_device_t *d = g_devices; d; d = d->next) {
        if (d->type != type) continue;
        if (seen == index) return d;
        seen++;
    }
    return NULL;
}
