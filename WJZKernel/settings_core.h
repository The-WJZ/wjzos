#ifndef WJZOS_SETTINGS_CORE_H
#define WJZOS_SETTINGS_CORE_H
/* settings_core.h —— 设置数据模型与配置存储（无 UI，可在启动早期/命令行调用）。 */
#include <stdint.h>

typedef enum { K_SWITCH, K_CHOICE, K_ACTION, K_INFO } KKind;
typedef struct {
    const char *key;
    const char *label;
    const char *desc;
    KKind kind;
    const char *opts[6];
    int nopts;
    int sec;
    int def;
} KItem;

#define N_ITEMS 22
#define N_SEC   7
#define DEV_UNLOCK_IDX (N_ITEMS - 1)
#define DEV_SEC        6

extern const char *SEC_NAME[N_SEC];
extern KItem g_items[N_ITEMS];
extern int g_val[N_ITEMS];
extern int g_dark;
extern int g_dev;
extern char g_status[64];

void settings_load_all(void);
void settings_save_all(void);
KItem *settings_item_by_key(const char *key);
#endif
