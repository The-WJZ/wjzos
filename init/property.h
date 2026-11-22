/*
 * WJZOS Init — property.h
 *
 * 系统属性管理：类似 Android property service。
 * 键值对存储在内存中，可通过 prop_get/prop_set 访问。
 */

#ifndef WJZ_INIT_PROPERTY_H
#define WJZ_INIT_PROPERTY_H

/**
 * 初始化属性系统，设置默认值
 */
void prop_init(void);

/**
 * 设置属性值
 * @param key 属性名
 * @param value 属性值
 */
void prop_set(const char *key, const char *value);

/**
 * 获取属性值
 * @param key 属性名
 * @return 属性值，未找到返回 NULL
 */
const char *prop_get(const char *key);

/**
 * 获取属性值，带默认值
 * @param key 属性名
 * @param default_val 未找到时的默认值
 * @return 属性值或默认值
 */
const char *prop_get_default(const char *key, const char *default_val);

#endif /* WJZ_INIT_PROPERTY_H */
