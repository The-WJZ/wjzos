/*
 * ai-backend.c — 改造版
 * 原: system("curl -s ...") / popen("curl ...")
 * 改: wjz_hal_http_post() + wjz_hal_exec()
 */
#define _GNU_SOURCE
#include "ai-backend.h"
#include "wjzhal.h"
#include <gtk/gtk.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <json-glib/json-glib.h>

struct _WjzAiBackend {
    GObject parent;
    char endpoint[256];
    char api_key[256];
    char model[64];
    char system_prompt[1024];
};

G_DEFINE_TYPE(WjzAiBackend, wjz_ai_backend, G_TYPE_OBJECT)

static void wjz_ai_backend_class_init(WjzAiBackendClass *c) { (void)c; }
static void wjz_ai_backend_init(WjzAiBackend *ai) {
    memset(ai->endpoint, 0, sizeof(ai->endpoint));
    memset(ai->api_key, 0, sizeof(ai->api_key));
    strncpy(ai->model, "gpt-4o", sizeof(ai->model) - 1);
    strncpy(ai->system_prompt, "你是 WJZOS 手机上的 AI 助手", sizeof(ai->system_prompt) - 1);

    JsonParser *p = json_parser_new();
    if (json_parser_load_from_file(p, "/opt/wjzos/config/ai.json", NULL)) {
        JsonObject *obj = json_node_get_object(json_parser_get_root(p));
        const char *ep = json_object_get_string_member(obj, "endpoint");
        const char *key = json_object_get_string_member(obj, "api_key");
        const char *model = json_object_get_string_member(obj, "model");
        const char *sp = json_object_get_string_member(obj, "system_prompt");
        if (ep) strncpy(ai->endpoint, ep, 255);
        if (key) strncpy(ai->api_key, key, 255);
        if (model) strncpy(ai->model, model, 63);
        if (sp) strncpy(ai->system_prompt, sp, 1023);
    }
    g_object_unref(p);
}

WjzAiBackend *wjz_ai_backend_new(void) { return g_object_new(WJZ_TYPE_AI_BACKEND, NULL); }

char *wjz_ai_backend_get_endpoint(WjzAiBackend *self) { return strdup(self->endpoint); }
char *wjz_ai_backend_get_api_key(WjzAiBackend *self) { return strdup(self->api_key); }
char *wjz_ai_backend_get_model(WjzAiBackend *self) { return strdup(self->model); }
gboolean wjz_ai_backend_is_configured(WjzAiBackend *self) {
    return self->endpoint[0] && self->api_key[0];
}

/* ── Chat Message ── */

WjzChatMessage *wjz_chat_message_new(const char *content, gboolean is_user) {
    WjzChatMessage *msg = g_new0(WjzChatMessage, 1);
    msg->content = g_strdup(content);
    msg->is_user = is_user;
    msg->action_progress = -1;
    return msg;
}

void wjz_chat_message_free(WjzChatMessage *msg) {
    if (!msg) return;
    g_free(msg->content);
    g_free(msg->action_type);
    g_free(msg->action_desc);
    g_free(msg->action_result);
    g_free(msg);
}

/* ── 构建请求 JSON ── */

static char *build_request_json(WjzAiBackend *ai, GPtrArray *messages) {
    JsonBuilder *b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "model");
    json_builder_add_string_value(b, ai->model);
    json_builder_set_member_name(b, "messages");
    json_builder_begin_array(b);
    /* system prompt */
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "role"); json_builder_add_string_value(b, "system");
    json_builder_set_member_name(b, "content"); json_builder_add_string_value(b, ai->system_prompt);
    json_builder_end_object(b);
    /* 对话历史 */
    for (guint i = 0; i < messages->len; i++) {
        WjzChatMessage *m = g_ptr_array_index(messages, i);
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "role");
        json_builder_add_string_value(b, m->is_user ? "user" : "assistant");
        json_builder_set_member_name(b, "content");
        json_builder_add_string_value(b, m->content ? m->content : "");
        json_builder_end_object(b);
    }
    json_builder_end_array(b);
    /* tools */
    json_builder_set_member_name(b, "tools");
    json_builder_begin_array(b);
    /* run_command */
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "function");
    json_builder_set_member_name(b, "function");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "name"); json_builder_add_string_value(b, "run_command");
    json_builder_set_member_name(b, "description"); json_builder_add_string_value(b, "执行 shell 命令");
    json_builder_set_member_name(b, "parameters");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "object");
    json_builder_set_member_name(b, "properties");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "command");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "string");
    json_builder_end_object(b);
    json_builder_end_object(b);
    json_builder_set_member_name(b, "required");
    json_builder_begin_array(b); json_builder_add_string_value(b, "command"); json_builder_end_array(b);
    json_builder_end_object(b);
    json_builder_end_object(b);
    json_builder_end_object(b);
    /* open_app */
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "function");
    json_builder_set_member_name(b, "function");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "name"); json_builder_add_string_value(b, "open_app");
    json_builder_set_member_name(b, "description"); json_builder_add_string_value(b, "打开应用");
    json_builder_set_member_name(b, "parameters");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "object");
    json_builder_set_member_name(b, "properties");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "app_id");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "string");
    json_builder_end_object(b);
    json_builder_end_object(b);
    json_builder_set_member_name(b, "required");
    json_builder_begin_array(b); json_builder_add_string_value(b, "app_id"); json_builder_end_array(b);
    json_builder_end_object(b);
    json_builder_end_object(b);
    json_builder_end_object(b);
    json_builder_end_array(b);
    json_builder_end_object(b);

    JsonGenerator *gen = json_generator_new();
    json_generator_set_root(gen, json_builder_get_root(b));
    char *json = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    g_object_unref(b);
    return json;
}

/* ── 执行 function call ── */

static char *execute_function_call(const char *name, JsonObject *args) {
    if (strcmp(name, "run_command") == 0) {
        const char *cmd = json_object_get_string_member(args, "command");
        char buf[4096];
        wjz_hal_exec_capture(cmd, buf, sizeof(buf));
        return strdup(buf);
    } else if (strcmp(name, "open_app") == 0) {
        const char *app_id = json_object_get_string_member(args, "app_id");
        wjz_hal_app_launch(app_id);
        return strdup("已打开应用");
    } else if (strcmp(name, "read_file") == 0) {
        const char *path = json_object_get_string_member(args, "path");
        char buf[65536];
        FILE *f = fopen(path, "r");
        if (f) { size_t n = fread(buf, 1, sizeof(buf) - 1, f); fclose(f); buf[n] = '\0'; }
        else buf[0] = '\0';
        return strdup(buf);
    } else if (strcmp(name, "list_files") == 0) {
        const char *path = json_object_get_string_member(args, "path");
        char cmd[512];
        snprintf(cmd, sizeof(cmd), "ls %s", path ? path : ".");
        char buf[4096];
        wjz_hal_exec_capture(cmd, buf, sizeof(buf));
        return strdup(buf);
    }
    return strdup("未知操作");
}

/* ── 发送对话请求 ── */

void wjz_ai_backend_send(WjzAiBackend *self,
                          GPtrArray *messages,
                          WjzChatMessage *reply_msg,
                          WjzAiActionCallback on_action,
                          WjzAiDoneCallback on_done,
                          WjzAiStreamCallback on_stream,
                          gpointer user_data) {
    (void)on_stream;
    if (!self || !reply_msg) return;

    char *json = build_request_json(self, messages);

    wjz_http_response_t resp;
    if (wjz_hal_http_post(self->endpoint, "application/json", json, strlen(json), &resp) != 0) {
        free(json);
        reply_msg->content = strdup("请求失败");
        if (on_done) on_done(reply_msg, user_data);
        return;
    }
    free(json);

    if (resp.status_code != 200 || !resp.body) {
        wjz_hal_http_free(&resp);
        reply_msg->content = strdup("API 错误");
        if (on_done) on_done(reply_msg, user_data);
        return;
    }

    JsonParser *p = json_parser_new();
    if (!json_parser_load_from_data(p, resp.body, -1, NULL)) {
        g_object_unref(p);
        wjz_hal_http_free(&resp);
        reply_msg->content = strdup("解析失败");
        if (on_done) on_done(reply_msg, user_data);
        return;
    }

    JsonObject *root = json_node_get_object(json_parser_get_root(p));
    JsonArray *choices = json_object_get_array_member(root, "choices");
    JsonObject *choice = json_array_get_object_element(choices, 0);
    JsonObject *msg = json_object_get_object_member(choice, "message");

    if (json_object_has_member(msg, "tool_calls")) {
        JsonArray *calls = json_object_get_array_member(msg, "tool_calls");
        JsonObject *call = json_array_get_object_element(calls, 0);
        JsonObject *func = json_object_get_object_member(call, "function");
        const char *fname = json_object_get_string_member(func, "name");
        const char *fargs = json_object_get_string_member(func, "arguments");

        JsonParser *ap = json_parser_new();
        json_parser_load_from_data(ap, fargs, -1, NULL);
        JsonObject *args = json_node_get_object(json_parser_get_root(ap));

        char *result = execute_function_call(fname, args);

        reply_msg->action_type = strdup(fname);
        reply_msg->action_desc = strdup("执行操作");
        reply_msg->action_result = result;
        reply_msg->content = strdup(result);
        reply_msg->action_progress = 100;

        if (on_action) on_action(reply_msg, user_data);

        g_object_unref(ap);
        g_object_unref(p);
        wjz_hal_http_free(&resp);
        if (on_done) on_done(reply_msg, user_data);
        return;
    }

    const char *content = json_object_get_string_member(msg, "content");
    reply_msg->content = strdup(content ? content : "无回复");

    g_object_unref(p);
    wjz_hal_http_free(&resp);
    if (on_done) on_done(reply_msg, user_data);
}

/* ── 执行 AI 指定的操作 ── */

gboolean wjz_ai_execute_action(const char *action_type,
                                const char *action_data,
                                char **result) {
    if (!action_type || !result) return FALSE;
    JsonParser *p = json_parser_new();
    if (!json_parser_load_from_data(p, action_data, -1, NULL)) {
        g_object_unref(p);
        *result = strdup("无效参数");
        return FALSE;
    }
    JsonObject *args = json_node_get_object(json_parser_get_root(p));
    *result = execute_function_call(action_type, args);
    g_object_unref(p);
    return TRUE;
}
