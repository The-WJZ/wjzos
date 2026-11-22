/*
 * WJZOS — ai-backend.h
 *
 * AI 后端集成
 * - 支持 OpenAI 兼容 API（可配置 endpoint + key）
 * - 流式响应
 * - 操作手机能力（执行命令、编辑文件等）
 */

#ifndef WJZ_AI_BACKEND_H
#define WJZ_AI_BACKEND_H

#include <glib.h>
#include <gtk/gtk.h>

G_BEGIN_DECLS

#define WJZ_TYPE_AI_BACKEND (wjz_ai_backend_get_type())
G_DECLARE_FINAL_TYPE(WjzAiBackend, wjz_ai_backend, WJZ, AI_BACKEND, GObject)

/* ── 对话消息 ── */
typedef struct {
    char    *content;
    gboolean is_user;
    char    *action_type;      /* AI 执行的操作类型: "run_cmd", "edit_file", etc. */
    char    *action_desc;      /* 操作描述 */
    char    *action_result;    /* 操作结果 */
    int      action_progress;  /* 0-100, -1 表示无进度 */
} WjzChatMessage;

WjzChatMessage *wjz_chat_message_new(const char *content, gboolean is_user);
void            wjz_chat_message_free(WjzChatMessage *msg);

/* ── 回调类型 ── */
typedef void (*WjzAiActionCallback)(WjzChatMessage *msg, gpointer data);
typedef void (*WjzAiDoneCallback)(WjzChatMessage *msg, gpointer data);
typedef void (*WjzAiStreamCallback)(const char *chunk, gpointer data);

/* ── AI 后端 ── */
WjzAiBackend *wjz_ai_backend_new(void);

/* 读取配置 (从 /opt/wjzos/config/ai.json) */
char *wjz_ai_backend_get_endpoint(WjzAiBackend *self);
char *wjz_ai_backend_get_api_key(WjzAiBackend *self);
char *wjz_ai_backend_get_model(WjzAiBackend *self);
gboolean wjz_ai_backend_is_configured(WjzAiBackend *self);

/* 发送对话请求 */
void wjz_ai_backend_send(WjzAiBackend *self,
                          GPtrArray *messages,          /* WjzChatMessage* 数组 */
                          WjzChatMessage *reply_msg,    /* 预分配的回复消息 */
                          WjzAiActionCallback on_action,
                          WjzAiDoneCallback on_done,
                          WjzAiStreamCallback on_stream,
                          gpointer user_data);

/* 执行 AI 指定的操作 */
gboolean wjz_ai_execute_action(const char *action_type,
                                const char *action_data,
                                char **result);

G_END_DECLS

#endif
