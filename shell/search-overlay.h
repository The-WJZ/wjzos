/*
 * WJZOS — search-overlay.h
 *
 * 全局搜索覆盖层
 * - 从桌面下滑调出
 * - 优先搜索本地 App 和设置
 * - 支持搜索引擎 / AI 模式切换
 * - AI 模式支持操作手机（与 OpenClaw 同级能力）
 */

#ifndef WJZ_SEARCH_OVERLAY_H
#define WJZ_SEARCH_OVERLAY_H

#include <gtk/gtk.h>
#include "app-manager.h"
#include "capsule.h"

#define WJZ_TYPE_SEARCH_OVERLAY (wjz_search_overlay_get_type())
G_DECLARE_FINAL_TYPE(WjzSearchOverlay, wjz_search_overlay, WJZ, SEARCH_OVERLAY, GtkWidget)

WjzSearchOverlay *wjz_search_overlay_new(WjzAppManager *mgr, WjzCapsule *capsule);

/* 显示/隐藏搜索覆盖层 */
void wjz_search_overlay_show(WjzSearchOverlay *self);
void wjz_search_overlay_hide(WjzSearchOverlay *self);
gboolean wjz_search_overlay_is_visible(WjzSearchOverlay *self);

/* 从外部注入文本（如语音输入） */
void wjz_search_overlay_set_text(WjzSearchOverlay *self, const char *text);

#endif
