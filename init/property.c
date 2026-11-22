/*
 * WJZOS Init — property.c
 *
 * 系统属性管理：键值对存储。
 * 使用哈希表实现，线程安全（单线程 init 无需锁）。
 */

#include "property.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>

/* 属性存储：使用 GLib 哈希表 */
static GHashTable *prop_table = NULL;

void prop_init(void) {
    if (prop_table) g_hash_table_destroy(prop_table);
    prop_table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

    /* 设置默认属性 */
    prop_set("wjzos.version", "0.1.3");
    prop_set("wjzos.build.type", "userdebug");
    prop_set("wjzos.product.model", "WJZOS Phone");
    prop_set("wjzos.display.density", "420");
    prop_set("wjzos.locale", "zh_CN");
    prop_set("wjzos.timezone", "Asia/Shanghai");
    prop_set("wjzos.boot.completed", "0");
    prop_set("wjzos.sys.boot_completed", "0");
    prop_set("wjzos.boot.stage", "0");

    g_print("[property] 初始化完成\n");
}

void prop_set(const char *key, const char *value) {
    if (!prop_table || !key || !value) return;
    g_hash_table_insert(prop_table, g_strdup(key), g_strdup(value));
}

const char *prop_get(const char *key) {
    if (!prop_table || !key) return NULL;
    return g_hash_table_lookup(prop_table, key);
}

const char *prop_get_default(const char *key, const char *default_val) {
    const char *val = prop_get(key);
    return val ? val : default_val;
}
