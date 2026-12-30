/* qjs_node.c —— WJZOS QuickJS 最小 Node 风格兼容层（不是 Node.js）
 * 提供 console.error/warn、process.argv/env/exit/platform/cwd、
 * CommonJS 全局 module/exports 与 require('fs'|'os')。
 * 仅依赖 libc，无 npm、无多线程、无网络模块。 */
#include "quickjs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <errno.h>

extern char **environ;

static JSValue js_log_common(JSContext *ctx, int argc, JSValueConst *argv, FILE *fp, const char *prefix) {
    if (prefix && prefix[0]) fputs(prefix, fp);
    for (int i = 0; i < argc; i++) {
        if (i) fputc(' ', fp);
        const char *s = JS_ToCString(ctx, argv[i]);
        if (s) { fputs(s, fp); JS_FreeCString(ctx, s); }
    }
    fputc('\n', fp);
    fflush(fp);
    return JS_UNDEFINED;
}
static JSValue js_console_error(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val; return js_log_common(ctx, argc, argv, stderr, "[error] ");
}
static JSValue js_console_warn(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val; return js_log_common(ctx, argc, argv, stderr, "[warn] ");
}
static JSValue js_process_exit(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    int code = 0;
    if (argc > 0) JS_ToInt32(ctx, &code, argv[0]);
    fflush(stdout); fflush(stderr);
    exit(code);
    return JS_UNDEFINED;
}
static JSValue js_process_cwd(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val; (void)argc; (void)argv;
    char buf[512];
    if (!getcwd(buf, sizeof(buf))) buf[0] = 0;
    return JS_NewString(ctx, buf[0] ? buf : "/");
}

static JSValue js_fs_readFileSync(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 1) return JS_ThrowTypeError(ctx, "readFileSync(path) requires path");
    const char *path = JS_ToCString(ctx, argv[0]);
    if (!path) return JS_EXCEPTION;
    FILE *f = fopen(path, "rb");
    if (!f) { JS_FreeCString(ctx, path); return JS_ThrowReferenceError(ctx, "ENOENT: cannot open file"); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0) n = 0;
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); JS_FreeCString(ctx, path); return JS_ThrowOutOfMemory(ctx); }
    size_t rd = fread(buf, 1, (size_t)n, f);
    fclose(f); JS_FreeCString(ctx, path);
    buf[rd] = 0;
    JSValue v = JS_NewStringLen(ctx, buf, rd);
    free(buf);
    return v;
}
static JSValue js_fs_writeFileSync(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 2) return JS_ThrowTypeError(ctx, "writeFileSync(path, data) requires 2 args");
    const char *path = JS_ToCString(ctx, argv[0]);
    const char *data = JS_ToCString(ctx, argv[1]);
    if (!path || !data) { if (path) JS_FreeCString(ctx, path); if (data) JS_FreeCString(ctx, data); return JS_EXCEPTION; }
    FILE *f = fopen(path, "wb");
    if (!f) { JS_FreeCString(ctx, path); JS_FreeCString(ctx, data); return JS_ThrowReferenceError(ctx, "EACCES: cannot write file"); }
    size_t len = strlen(data);
    size_t wr = fwrite(data, 1, len, f);
    fclose(f); JS_FreeCString(ctx, path); JS_FreeCString(ctx, data);
    return JS_NewInt32(ctx, (int)wr);
}
static JSValue js_fs_existsSync(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 1) return JS_FALSE;
    const char *path = JS_ToCString(ctx, argv[0]);
    if (!path) return JS_EXCEPTION;
    int ok = (access(path, F_OK) == 0);
    JS_FreeCString(ctx, path);
    return JS_NewBool(ctx, ok);
}
static JSValue js_fs_readdirSync(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 1) return JS_ThrowTypeError(ctx, "readdirSync(path) requires path");
    const char *path = JS_ToCString(ctx, argv[0]);
    if (!path) return JS_EXCEPTION;
    DIR *d = opendir(path);
    JS_FreeCString(ctx, path);
    if (!d) return JS_ThrowReferenceError(ctx, "ENOENT: cannot open dir");
    JSValue arr = JS_NewArray(ctx);
    uint32_t idx = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        JS_SetPropertyUint32(ctx, arr, idx++, JS_NewString(ctx, de->d_name));
    }
    closedir(d);
    return arr;
}

static JSValue js_os_platform(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val; (void)argc; (void)argv;
    return JS_NewString(ctx, "wjzos");
}

static JSValue js_require(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 1) return JS_ThrowTypeError(ctx, "require(name) requires name");
    const char *name = JS_ToCString(ctx, argv[0]);
    if (!name) return JS_EXCEPTION;
    JSValue mod = JS_UNDEFINED;
    if (strcmp(name, "fs") == 0) {
        mod = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, mod, "readFileSync", JS_NewCFunction(ctx, js_fs_readFileSync, "readFileSync", 2));
        JS_SetPropertyStr(ctx, mod, "writeFileSync", JS_NewCFunction(ctx, js_fs_writeFileSync, "writeFileSync", 2));
        JS_SetPropertyStr(ctx, mod, "existsSync", JS_NewCFunction(ctx, js_fs_existsSync, "existsSync", 1));
        JS_SetPropertyStr(ctx, mod, "readdirSync", JS_NewCFunction(ctx, js_fs_readdirSync, "readdirSync", 1));
    } else if (strcmp(name, "os") == 0) {
        mod = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, mod, "platform", JS_NewCFunction(ctx, js_os_platform, "platform", 0));
        JS_SetPropertyStr(ctx, mod, "cwd", JS_NewCFunction(ctx, js_process_cwd, "cwd", 0));
        JS_SetPropertyStr(ctx, mod, "EOL", JS_NewString(ctx, "\n"));
    } else {
        JSValue ex = JS_ThrowReferenceError(ctx, "Cannot find module '%s' (built-ins: fs, os)", name);
        JS_FreeCString(ctx, name);
        return ex;
    }
    JS_FreeCString(ctx, name);
    return mod;
}

void qjs_install_node_compat(JSContext *ctx, int argc, char **argv) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue console = JS_GetPropertyStr(ctx, global, "console");
    if (JS_IsObject(console)) {
        JS_SetPropertyStr(ctx, console, "error", JS_NewCFunction(ctx, js_console_error, "error", 1));
        JS_SetPropertyStr(ctx, console, "warn", JS_NewCFunction(ctx, js_console_warn, "warn", 1));
    }
    JS_FreeValue(ctx, console);

    JSValue proc = JS_NewObject(ctx);
    JSValue pa = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, pa, 0, JS_NewString(ctx, "quickjs"));
    for (int i = 0; i < argc; i++)
        JS_SetPropertyUint32(ctx, pa, (uint32_t)(i + 1), JS_NewString(ctx, argv[i]));
    JS_SetPropertyStr(ctx, proc, "argv", pa);
    JSValue env = JS_NewObject(ctx);
    if (environ) {
        for (char **e = environ; *e; e++) {
            const char *eq = strchr(*e, '=');
            if (!eq) continue;
            char k[96];
            size_t kl = (size_t)(eq - *e);
            if (kl >= sizeof(k)) kl = sizeof(k) - 1;
            memcpy(k, *e, kl); k[kl] = 0;
            JS_SetPropertyStr(ctx, env, k, JS_NewString(ctx, eq + 1));
        }
    }
    JS_SetPropertyStr(ctx, env, "WJZOS", JS_NewString(ctx, "1"));
    JS_SetPropertyStr(ctx, env, "PLATFORM", JS_NewString(ctx, "wjzos"));
    JS_SetPropertyStr(ctx, proc, "env", env);
    JS_SetPropertyStr(ctx, proc, "exit", JS_NewCFunction(ctx, js_process_exit, "exit", 1));
    JS_SetPropertyStr(ctx, proc, "cwd", JS_NewCFunction(ctx, js_process_cwd, "cwd", 0));
    JS_SetPropertyStr(ctx, proc, "platform", JS_NewString(ctx, "wjzos"));
    JS_SetPropertyStr(ctx, proc, "version", JS_NewString(ctx, "quickjs-2026-06-04-wjzos"));
    JS_SetPropertyStr(ctx, global, "process", proc);

    JS_SetPropertyStr(ctx, global, "require", JS_NewCFunction(ctx, js_require, "require", 1));
    JSValue module = JS_NewObject(ctx);
    JSValue exports = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, module, "exports", exports);
    JS_SetPropertyStr(ctx, global, "module", module);
    JSValue m2 = JS_GetPropertyStr(ctx, global, "module");
    JSValue ex2 = JS_GetPropertyStr(ctx, m2, "exports");
    JS_SetPropertyStr(ctx, global, "exports", ex2);
    JS_FreeValue(ctx, m2);
    JS_FreeValue(ctx, global);
}
