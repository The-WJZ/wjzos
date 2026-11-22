#ifndef WJZ_CAPSULE_H
#define WJZ_CAPSULE_H

#include <gtk/gtk.h>

#define WJZ_TYPE_CAPSULE (wjz_capsule_get_type())
G_DECLARE_FINAL_TYPE(WjzCapsule, wjz_capsule, WJZ, CAPSULE, GtkWidget)

WjzCapsule *wjz_capsule_new(void);

/* ── 岛位置 ── */
typedef enum {
    WJZ_ISLAND_LEFT = 0,
    WJZ_ISLAND_CENTER,
    WJZ_ISLAND_RIGHT,
    WJZ_ISLAND_COUNT,
} WjzIslandPos;

/* ── 岛内容模式 ── */
typedef enum {
    WJZ_ISLAND_MODE_IDLE = 0,
    WJZ_ISLAND_MODE_NOTIFICATION,
    WJZ_ISLAND_MODE_MUSIC,
    WJZ_ISLAND_MODE_TIMER,
    WJZ_ISLAND_MODE_CALL,
    WJZ_ISLAND_MODE_CHARGING,
    WJZ_ISLAND_MODE_RECORDING,
    WJZ_ISLAND_MODE_HOTSPOT,
    WJZ_ISLAND_MODE_EXERCISE,
    WJZ_ISLAND_MODE_AI_PROGRESS,
} WjzIslandMode;

/* ── 岛视觉状态 ── */
typedef enum {
    WJZ_ISLAND_STATE_COLLAPSED = 0,
    WJZ_ISLAND_STATE_COMPACT,
    WJZ_ISLAND_STATE_EXPANDED,
} WjzIslandState;

/* ── 兼容旧枚举名 ── */
#define WJZ_CAPSULE_MODE_IDLE           WJZ_ISLAND_MODE_IDLE
#define WJZ_CAPSULE_MODE_NOTIFICATION   WJZ_ISLAND_MODE_NOTIFICATION
#define WJZ_CAPSULE_MODE_MUSIC          WJZ_ISLAND_MODE_MUSIC
#define WJZ_CAPSULE_MODE_TIMER          WJZ_ISLAND_MODE_TIMER
#define WJZ_CAPSULE_MODE_CALL           WJZ_ISLAND_MODE_CALL
#define WJZ_CAPSULE_MODE_CHARGING       WJZ_ISLAND_MODE_CHARGING
#define WJZ_CAPSULE_MODE_RECORDING      WJZ_ISLAND_MODE_RECORDING
#define WJZ_CAPSULE_MODE_HOTSPOT        WJZ_ISLAND_MODE_HOTSPOT
#define WJZ_CAPSULE_MODE_EXERCISE       WJZ_ISLAND_MODE_EXERCISE
#define WJZ_CAPSULE_MODE_AI_PROGRESS    WJZ_ISLAND_MODE_AI_PROGRESS

typedef struct {
    char *title, *artist, *album, *art_url, *player_name;
    double progress;
    int64_t position_us, duration_us;
    gboolean playing;
} WjzCapsuleMusicInfo;

typedef struct {
    int steps, calories, duration_min;
    float distance_km;
} WjzCapsuleExercise;

/* ── 公共 API（向后兼容） ── */
void wjz_capsule_push_notification(WjzCapsule *s, const char *app_name,
    const char *app_icon, const char *title, const char *body);
void wjz_capsule_set_music(WjzCapsule *s, const WjzCapsuleMusicInfo *info);
void wjz_capsule_clear_music(WjzCapsule *s);
void wjz_capsule_set_timer(WjzCapsule *s, int remaining_seconds, const char *label);
void wjz_capsule_clear_timer(WjzCapsule *s);
void wjz_capsule_set_call(WjzCapsule *s, const char *caller, const char *avatar, gboolean incoming);
void wjz_capsule_clear_call(WjzCapsule *s);
void wjz_capsule_set_charging(WjzCapsule *s, int pct, gboolean charging);
void wjz_capsule_set_recording(WjzCapsule *s, int elapsed);
void wjz_capsule_clear_recording(WjzCapsule *s);
void wjz_capsule_set_hotspot(WjzCapsule *s, int connected);
void wjz_capsule_clear_hotspot(WjzCapsule *s);
void wjz_capsule_set_exercise(WjzCapsule *s, const WjzCapsuleExercise *info);
void wjz_capsule_clear_exercise(WjzCapsule *s);
void wjz_capsule_set_ai_progress(WjzCapsule *s, const char *title,
                                   const char *detail, int progress_pct);
void wjz_capsule_clear_ai_progress(WjzCapsule *s);
void wjz_capsule_expand(WjzCapsule *s);
void wjz_capsule_collapse(WjzCapsule *s);
void wjz_capsule_dismiss(WjzCapsule *s);
void wjz_capsule_dismiss_all(WjzCapsule *s);
gboolean wjz_capsule_is_expanded(WjzCapsule *s);

/* ── 三岛共存新 API ── */
void wjz_island_set(WjzCapsule *s, WjzIslandPos pos, WjzIslandMode mode);
void wjz_island_clear(WjzCapsule *s, WjzIslandPos pos);
void wjz_island_expand(WjzCapsule *s, WjzIslandPos pos);
void wjz_island_collapse(WjzCapsule *s, WjzIslandPos pos);

#endif
