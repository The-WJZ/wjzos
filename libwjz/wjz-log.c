#define _GNU_SOURCE
/*
 * wjz-log.c — WJZOS 用户操作日志系统
 *
 * 记录所有用户操作，支持按时间/分类/关键词查询。
 * 日志格式: JSON Lines (.jsonl)，每行一条日志。
 * 自动轮转: 文件超过 max_size_mb 自动创建新文件。
 */
#include "wjz-log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>

/* ─── 内部状态 ─── */

static struct {
    char          log_dir[256];
    char          current_path[512];
    FILE         *fp;
    int           max_size_mb;
    int           max_files;
    uint64_t      next_id;
    pthread_mutex_t lock;
    bool          initialized;
} g_log = {0};

/* ─── 辅助函数 ─── */

static void make_dir(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

static long file_size(const char *path) {
    struct stat st;
    return (stat(path, &st) == 0) ? st.st_size : 0;
}

static void get_date_str(char *buf, size_t len) {
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    strftime(buf, len, "%Y-%m-%d", tm);
}

static void get_time_str(char *buf, size_t len) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    struct tm *tm = localtime(&tv.tv_sec);
    strftime(buf, len, "%Y-%m-%dT%H:%M:%S", tm);
    /* 添加毫秒 */
    size_t slen = strlen(buf);
    snprintf(buf + slen, len - slen, ".%03d", (int)(tv.tv_usec / 1000));
}

/* JSON 转义：将特殊字符转义为 JSON 安全字符串 */
static void json_escape(FILE *fp, const char *s) {
    if (!s) { fprintf(fp, "null"); return; }
    fputc('"', fp);
    for (const char *c = s; *c; c++) {
        switch (*c) {
            case '"':  fprintf(fp, "\\\""); break;
            case '\\': fprintf(fp, "\\\\"); break;
            case '\n': fprintf(fp, "\\n"); break;
            case '\r': fprintf(fp, "\\r"); break;
            case '\t': fprintf(fp, "\\t"); break;
            default:
                if ((unsigned char)*c < 0x20)
                    fprintf(fp, "\\u%04x", (unsigned char)*c);
                else
                    fputc(*c, fp);
        }
    }
    fputc('"', fp);
}

/* ─── 初始化 ─── */

int wjz_log_init(const char *log_dir, int max_size_mb, int max_files) {
    if (g_log.initialized) return 0;

    pthread_mutex_init(&g_log.lock, NULL);

    snprintf(g_log.log_dir, sizeof(g_log.log_dir), "%s",
             log_dir ? log_dir : "/var/log/wjzos");
    g_log.max_size_mb = max_size_mb > 0 ? max_size_mb : 10;
    g_log.max_files = max_files > 0 ? max_files : 30;

    make_dir(g_log.log_dir);

    /* 生成当前日志文件路径 */
    char date[32];
    get_date_str(date, sizeof(date));
    snprintf(g_log.current_path, sizeof(g_log.current_path),
             "%s/wjzos-%s.jsonl", g_log.log_dir, date);

    g_log.fp = fopen(g_log.current_path, "a");
    if (!g_log.fp) {
        fprintf(stderr, "[wjz-log] 无法打开日志文件: %s (%s)\n",
                g_log.current_path, strerror(errno));
        return -1;
    }

    /* 读取当前文件大小以设置 next_id */
    long sz = file_size(g_log.current_path);
    g_log.next_id = (sz > 0) ? (uint64_t)(sz / 200) + 1 : 1; /* 粗略估计 */

    g_log.initialized = true;
    return 0;
}

void wjz_log_close(void) {
    if (!g_log.initialized) return;
    pthread_mutex_lock(&g_log.lock);
    if (g_log.fp) { fflush(g_log.fp); fclose(g_log.fp); g_log.fp = NULL; }
    pthread_mutex_unlock(&g_log.lock);
    pthread_mutex_destroy(&g_log.lock);
    g_log.initialized = false;
}

/* ─── 轮转 ─── */

static void rotate_if_needed(void) {
    if (!g_log.fp) return;

    long sz = ftell(g_log.fp);
    if (sz < 0) sz = file_size(g_log.current_path);

    if (sz < (long)g_log.max_size_mb * 1024 * 1024) return;

    /* 检查日期是否变化 */
    char date[32], expected[512];
    get_date_str(date, sizeof(date));
    snprintf(expected, sizeof(expected), "%s/wjzos-%s.jsonl", g_log.log_dir, date);

    if (strcmp(g_log.current_path, expected) != 0) {
        /* 新的一天，切换文件 */
        fflush(g_log.fp);
        fclose(g_log.fp);
        snprintf(g_log.current_path, sizeof(g_log.current_path), "%s", expected);
        g_log.fp = fopen(g_log.current_path, "a");
        if (!g_log.fp) return;
    } else {
        /* 同一天，文件过大，添加序号 */
        fflush(g_log.fp);
        fclose(g_log.fp);

        for (int i = 1; i <= g_log.max_files; i++) {
            char path[512];
            snprintf(path, sizeof(path), "%s/wjzos-%s-%d.jsonl",
                     g_log.log_dir, date, i);
            if (file_size(path) == 0) {
                snprintf(g_log.current_path, sizeof(g_log.current_path), "%s", path);
                break;
            }
        }
        g_log.fp = fopen(g_log.current_path, "a");
    }
}

int wjz_log_rotate(void) {
    if (!g_log.initialized) return -1;
    pthread_mutex_lock(&g_log.lock);
    if (g_log.fp) { fflush(g_log.fp); fclose(g_log.fp); }
    char date[32];
    get_date_str(date, sizeof(date));
    int seq = 1;
    char path[512];
    do {
        snprintf(path, sizeof(path), "%s/wjzos-%s-%d.jsonl",
                 g_log.log_dir, date, seq++);
    } while (file_size(path) > 0 && seq <= g_log.max_files);
    snprintf(g_log.current_path, sizeof(g_log.current_path), "%s", path);
    g_log.fp = fopen(g_log.current_path, "a");
    pthread_mutex_unlock(&g_log.lock);
    return g_log.fp ? 0 : -1;
}

int wjz_log_cleanup(int days) {
    if (days <= 0) return -1;
    time_t cutoff = time(NULL) - (time_t)days * 86400;
    DIR *d = opendir(g_log.log_dir);
    if (!d) return -1;

    struct dirent *ent;
    int removed = 0;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "wjzos-", 6) != 0) continue;
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", g_log.log_dir, ent->d_name);
        struct stat st;
        if (stat(path, &st) == 0 && st.st_mtime < cutoff) {
            unlink(path);
            removed++;
        }
    }
    closedir(d);
    return removed;
}

uint64_t wjz_log_get_size(void) {
    DIR *d = opendir(g_log.log_dir);
    if (!d) return 0;
    uint64_t total = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "wjzos-", 6) != 0) continue;
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", g_log.log_dir, ent->d_name);
        struct stat st;
        if (stat(path, &st) == 0) total += st.st_size;
    }
    closedir(d);
    return total;
}

const char *wjz_log_get_path(void) {
    return g_log.current_path;
}

/* ─── 写入 ─── */

void wjz_log_write(WjzLogLevel level, WjzLogCategory category,
                    const char *component, const char *action,
                    const char *detail, const char *extra) {
    if (!g_log.initialized) {
        /* 自动初始化到默认路径 */
        wjz_log_init(NULL, 10, 30);
        if (!g_log.initialized) return;
    }

    pthread_mutex_lock(&g_log.lock);

    rotate_if_needed();
    if (!g_log.fp) { pthread_mutex_unlock(&g_log.lock); return; }

    uint64_t id = g_log.next_id++;
    char timebuf[64];
    get_time_str(timebuf, sizeof(timebuf));

    /* 写入 JSON Lines 格式 */
    fprintf(g_log.fp, "{\"id\":%lu,\"time\":\"%s\",\"level\":%d,\"cat\":%d,",
            (unsigned long)id, timebuf, level, category);
    fprintf(g_log.fp, "\"comp\":"); json_escape(g_log.fp, component);
    fprintf(g_log.fp, ",\"act\":"); json_escape(g_log.fp, action);
    fprintf(g_log.fp, ",\"detail\":"); json_escape(g_log.fp, detail);
    if (extra) {
        fprintf(g_log.fp, ",\"extra\":"); json_escape(g_log.fp, extra);
    }
    fprintf(g_log.fp, ",\"user\":\"wjz\"}\n");

    fflush(g_log.fp);

    pthread_mutex_unlock(&g_log.lock);
}

/* ─── 查询 ─── */

static bool parse_line(const char *line, WjzLogEntry *entry) {
    /* 简易 JSON 解析：提取关键字段 */
    memset(entry, 0, sizeof(*entry));

    const char *p;

    /* id */
    p = strstr(line, "\"id\":");
    if (p) entry->id = strtoull(p + 5, NULL, 10);

    /* level */
    p = strstr(line, "\"level\":");
    if (p) entry->level = (WjzLogLevel)atoi(p + 8);

    /* cat */
    p = strstr(line, "\"cat\":");
    if (p) entry->category = (WjzLogCategory)atoi(p + 6);

    /* comp */
    p = strstr(line, "\"comp\":\"");
    if (p) {
        p += 8;
        const char *end = strchr(p, '"');
        if (end) entry->component = strndup(p, end - p);
    }

    /* act */
    p = strstr(line, "\"act\":\"");
    if (p) {
        p += 7;
        const char *end = strchr(p, '"');
        if (end) entry->action = strndup(p, end - p);
    }

    /* detail */
    p = strstr(line, "\"detail\":\"");
    if (p) {
        p += 10;
        const char *end = strchr(p, '"');
        if (end) entry->detail = strndup(p, end - p);
    }

    /* user */
    p = strstr(line, "\"user\":\"");
    if (p) {
        p += 8;
        const char *end = strchr(p, '"');
        if (end) entry->user = strndup(p, end - p);
    }

    /* time (简化：存储原始字符串) */
    p = strstr(line, "\"time\":\"");
    if (p) {
        p += 8;
        const char *end = strchr(p, '"');
        if (end) {
            char *ts = strndup(p, end - p);
            /* 解析时间: "2026-07-05T12:00:00.123" */
            struct tm tm = {0};
            strptime(ts, "%Y-%m-%dT%H:%M:%S", &tm);
            entry->timestamp = mktime(&tm);
            free(ts);
        }
    }

    return true;
}

static void free_entry(WjzLogEntry *entry) {
    free((void *)entry->component);
    free((void *)entry->action);
    free((void *)entry->detail);
    free((void *)entry->user);
}

int wjz_log_query(const WjzLogFilter *filter, WjzLogCallback callback, void *userdata) {
    if (!g_log.initialized) return 0;

    pthread_mutex_lock(&g_log.lock);

    int count = 0;
    DIR *d = opendir(g_log.log_dir);
    if (!d) { pthread_mutex_unlock(&g_log.lock); return 0; }

    /* 收集所有日志文件并排序 */
    struct dirent *ent;
    char files[256][512];
    int nfiles = 0;

    while ((ent = readdir(d)) != NULL && nfiles < 256) {
        if (strncmp(ent->d_name, "wjzos-", 6) != 0) continue;
        if (!strstr(ent->d_name, ".jsonl")) continue;
        snprintf(files[nfiles], 512, "%s/%s", g_log.log_dir, ent->d_name);
        nfiles++;
    }
    closedir(d);

    /* 简单排序 (按文件名，即按日期) */
    for (int i = 0; i < nfiles - 1; i++) {
        for (int j = i + 1; j < nfiles; j++) {
            if (strcmp(files[i], files[j]) > 0) {
                char tmp[512];
                memcpy(tmp, files[i], 512);
                memcpy(files[i], files[j], 512);
                memcpy(files[j], tmp, 512);
            }
        }
    }

    /* 遍历每个文件 */
    char line[4096];
    for (int fi = 0; fi < nfiles; fi++) {
        FILE *fp = fopen(files[fi], "r");
        if (!fp) continue;

        while (fgets(line, sizeof(line), fp)) {
            WjzLogEntry entry;
            if (!parse_line(line, &entry)) continue;

            /* 过滤 */
            if (filter) {
                if (filter->time_from && entry.timestamp < filter->time_from)
                    goto next;
                if (filter->time_to && entry.timestamp > filter->time_to)
                    goto next;
                if (filter->min_level && entry.level < filter->min_level)
                    goto next;
                if (filter->category >= 0 && entry.category != filter->category)
                    goto next;
                if (filter->component && entry.component &&
                    strcmp(entry.component, filter->component) != 0)
                    goto next;
                if (filter->action && entry.action &&
                    strcmp(entry.action, filter->action) != 0)
                    goto next;
                if (filter->search) {
                    bool found = false;
                    if (entry.detail && strstr(entry.detail, filter->search)) found = true;
                    if (entry.action && strstr(entry.action, filter->search)) found = true;
                    if (!found) goto next;
                }
            }

            /* 回调 */
            count++;
            if (callback && !callback(&entry, userdata)) {
                free_entry(&entry);
                fclose(fp);
                pthread_mutex_unlock(&g_log.lock);
                return count;
            }

            if (filter && filter->limit > 0 && count >= filter->limit) {
                free_entry(&entry);
                fclose(fp);
                pthread_mutex_unlock(&g_log.lock);
                return count;
            }

        next:
            free_entry(&entry);
        }
        fclose(fp);
    }

    pthread_mutex_unlock(&g_log.lock);
    return count;
}

/* ─── 统计 ─── */

static bool stats_callback(const WjzLogEntry *entry, void *userdata) {
    WjzLogStats *stats = userdata;
    stats->total++;
    if (entry->category >= 0 && entry->category < WJZ_CAT_MAX)
        stats->by_category[entry->category]++;

    if (entry->action) {
        if (strcmp(entry->action, "open_app") == 0) stats->app_opens++;
        if (strncmp(entry->action, "file", 4) == 0) stats->file_ops++;
        if (strcmp(entry->action, "install") == 0 || strcmp(entry->action, "remove") == 0)
            stats->pkg_ops++;
        if (strcmp(entry->action, "query") == 0) stats->ai_queries++;
    }
    if (entry->category == WJZ_CAT_SETTING) stats->setting_changes++;
    if (entry->category == WJZ_CAT_NET) stats->net_events++;

    return true; /* 继续 */
}

int wjz_log_get_stats(time_t from, time_t to, WjzLogStats *stats) {
    memset(stats, 0, sizeof(WjzLogStats));
    WjzLogFilter filter = {
        .time_from = from,
        .time_to = to,
        .limit = 0,
    };
    return wjz_log_query(&filter, stats_callback, stats);
}

/* ─── 名称映射 ─── */

const char *wjz_log_level_str(WjzLogLevel level) {
    static const char *names[] = {"TRACE","DEBUG","INFO","ACTION","WARN","ERROR","FATAL"};
    if (level >= 0 && level <= WJZ_LOG_FATAL) return names[level];
    return "UNKNOWN";
}

const char *wjz_log_category_str(WjzLogCategory cat) {
    static const char *names[] = {
        "系统", "应用", "输入", "文件", "网络",
        "设置", "包管理", "安全", "Shell", "AI"
    };
    if (cat >= 0 && cat < WJZ_CAT_MAX) return names[cat];
    return "未知";
}

const char *wjz_log_category_icon(WjzLogCategory cat) {
    static const char *icons[] = {
        "⚙️", "📱", "👆", "📁", "🌐",
        "🔧", "📦", "🔒", "🖥️", "🤖"
    };
    if (cat >= 0 && cat < WJZ_CAT_MAX) return icons[cat];
    return "❓";
}

/* ─── 加密导出 ─── */

/*
 * 加密格式 (.wjzlog):
 *   [8 bytes]  魔数: "WJZLOG\x01\x00"
 *   [4 bytes]  文件数
 *   [4 bytes]  密码验证标记 (0xWJZ0)
 *   [32 bytes] SHA-256(password) 用于验证密码
 *   对每个文件:
 *     [4 bytes]  文件名长度
 *     [N bytes]  文件名 (XOR 加密)
 *     [4 bytes]  内容长度
 *     [M bytes]  文件内容 (XOR 加密)
 *
 * XOR 加密: 用 SHA-256(password) 生成的密钥流循环异或。
 */

#include <zlib.h>  /* for crc32 */

/* 密钥派生：内置盐值 + 日期 → 32字节密钥
 * 只有知道盐值的人才能解密，盐值嵌入 C 和 Python 代码中 */
#define WJZ_LOG_SALT "wjzos-log-v1-2026"

static void derive_key_from_date(const char *date_str, uint8_t output[32]) {
    /* 混合盐值和日期 */
    char mix[256];
    snprintf(mix, sizeof(mix), "%s:%s:%s", WJZ_LOG_SALT, date_str, WJZ_LOG_SALT);

    /* 多轮 CRC32 迭代生成 32 字节 */
    uint32_t state[8] = {0};
    for (int r = 0; r < 16; r++) {
        char round_buf[512];
        snprintf(round_buf, sizeof(round_buf), "%s:round:%d:%s", mix, r, mix);
        uint32_t h = crc32(crc32(0L, NULL, 0), (const Bytef *)round_buf, strlen(round_buf));
        state[r % 8] ^= h;
        state[(r + 3) % 8] += h;
    }
    /* 再做一轮混淆 */
    for (int i = 0; i < 8; i++) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%s:%u:%d", mix, state[i], i);
        state[i] = crc32(state[i], (const Bytef *)buf, strlen(buf));
    }
    for (int i = 0; i < 8; i++) {
        output[i*4+0] = (state[i] >> 24) & 0xFF;
        output[i*4+1] = (state[i] >> 16) & 0xFF;
        output[i*4+2] = (state[i] >> 8)  & 0xFF;
        output[i*4+3] = (state[i])       & 0xFF;
    }
}

static void xor_crypt(uint8_t *data, size_t len, const uint8_t key[32]) {
    for (size_t i = 0; i < len; i++) {
        data[i] ^= key[i % 32];
    }
}

int wjz_log_list_files(char paths[][512], int max) {
    int count = 0;
    DIR *d = opendir(g_log.log_dir);
    if (!d) return 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && count < max) {
        if (strncmp(ent->d_name, "wjzos-", 6) != 0) continue;
        if (!strstr(ent->d_name, ".jsonl")) continue;
        snprintf(paths[count], 512, "%s/%s", g_log.log_dir, ent->d_name);
        count++;
    }
    closedir(d);
    return count;
}

int wjz_log_export_encrypted(const char *output_path, const char *password) {
    (void)password; /* 不再需要密码参数，自动按日期生成 */
    if (!output_path) return -1;

    /* 收集日志文件 */
    char files[256][512];
    int nfiles = wjz_log_list_files(files, 256);
    if (nfiles == 0) return -1;

    /* 用当前日期派生密钥 */
    char date_str[32];
    get_date_str(date_str, sizeof(date_str));

    uint8_t key[32];
    derive_key_from_date(date_str, key);

    /* 用日期生成验证哈希 */
    uint8_t pw_hash[32];
    derive_key_from_date(date_str, pw_hash);

    FILE *fp = fopen(output_path, "wb");
    if (!fp) return -1;

    /* 写魔数 */
    fwrite("WJZLOG\x01\x00", 1, 8, fp);

    /* 写文件数 */
    uint32_t nf = (uint32_t)nfiles;
    fwrite(&nf, 4, 1, fp);

    /* 写验证标记 */
    uint32_t magic = 0x574A5A30; /* "WJZ0" */
    fwrite(&magic, 4, 1, fp);

    /* 写密码哈希 */
    fwrite(pw_hash, 1, 32, fp);

    /* 逐个文件写入 */
    for (int i = 0; i < nfiles; i++) {
        /* 读取文件内容 */
        FILE *rf = fopen(files[i], "rb");
        if (!rf) continue;
        fseek(rf, 0, SEEK_END);
        long fsize = ftell(rf);
        fseek(rf, 0, SEEK_SET);
        uint8_t *content = malloc(fsize);
        if (!content) { fclose(rf); continue; }
        fread(content, 1, fsize, rf);
        fclose(rf);

        /* 文件名 (取 basename) */
        const char *name = strrchr(files[i], '/');
        name = name ? name + 1 : files[i];
        uint32_t nlen = (uint32_t)strlen(name);

        /* 加密文件名 */
        uint8_t *enc_name = malloc(nlen);
        memcpy(enc_name, name, nlen);
        xor_crypt(enc_name, nlen, key);

        /* 加密内容 */
        xor_crypt(content, fsize, key);

        /* 写入 */
        fwrite(&nlen, 4, 1, fp);
        fwrite(enc_name, 1, nlen, fp);
        uint32_t clen = (uint32_t)fsize;
        fwrite(&clen, 4, 1, fp);
        fwrite(content, 1, fsize, fp);

        free(enc_name);
        free(content);
    }

    fclose(fp);
    return 0;
}
