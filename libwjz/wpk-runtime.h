#ifndef WPK_RUNTIME_H
#define WPK_RUNTIME_H

#include <stdbool.h>
#include <stddef.h>

/* ─── 支持的语言运行时 ─── */
typedef enum {
    WPK_LANG_NONE     = 0,
    WPK_LANG_PYTHON   = 1,
    WPK_LANG_NODE     = 2,
    WPK_LANG_RUBY     = 3,
    WPK_LANG_GO       = 4,
    WPK_LANG_RUST     = 5,
    WPK_LANG_JAVA     = 6,
    WPK_LANG_LUA      = 7,
    WPK_LANG_PHP      = 8,
    WPK_LANG_PERL     = 9,
    WPK_LANG_DOTNET   = 10,
    WPK_LANG_HASKELL  = 11,
    WPK_LANG_ELIXIR   = 12,
    WPK_LANG_SWIFT    = 13,
    WPK_LANG_BASH     = 14,
    WPK_LANG_R        = 15,
    WPK_LANG_JULIA    = 16,
    WPK_LANG_SCALA    = 17,
    WPK_LANG_KOTLIN   = 18,
    WPK_LANG_DART     = 19,
    WPK_LANG_ZIG      = 20,
    WPK_LANG_NIM      = 21,
    WPK_LANG_CRYSTAL  = 22,
    WPK_LANG_V        = 23,
    WPK_LANG_ODIN     = 24,
    WPK_LANG_MOJO     = 25,
    WPK_LANG_MAX      = 26,
} WpkLanguage;

/* ─── 运行时信息 ─── */
typedef struct {
    WpkLanguage   lang;            /* 语言枚举 */
    const char   *name;            /* 语言名称 (小写) */
    const char   *display_name;    /* 显示名称 */
    const char   *interpreter;     /* 默认解释器/编译器命令 */
    const char   *alt_interpreter; /* 备用命令 (如 python3 vs python) */
    const char   *file_ext;        /* 源文件扩展名 (如 ".py") */
    const char   *version_cmd;     /* 版本查询命令 */
    const char   *pkg_manager;     /* 包管理器命令 */
    const char   *install_cmd;     /* 安装运行时的系统命令 */
    const char   *compile_cmd;     /* 编译命令 (编译型语言, NULL=解释型) */
    bool          compiled;        /* true=编译型, false=解释型 */
    bool          needs_jvm;       /* true=需要 JVM (如 Kotlin, Scala) */
} WpkRuntimeInfo;

/* ─── API ─── */

/**
 * 根据语言名称字符串获取语言枚举。
 * 支持别名: "python3"→PYTHON, "nodejs"→NODE, "csharp"→DOTNET, 等。
 * 返回 WPK_LANG_NONE 表示未识别。
 */
WpkLanguage wpk_language_from_string(const char *name);

/**
 * 根据语言枚举获取运行时信息。
 * 返回 NULL 表示无效枚举。
 */
const WpkRuntimeInfo *wpk_runtime_get(WpkLanguage lang);

/**
 * 根据文件扩展名推断语言。
 * 如 ".py" → PYTHON, ".js" → NODE, 等。
 * 返回 WPK_LANG_NONE 表示未识别。
 */
WpkLanguage wpk_language_from_ext(const char *ext);

/**
 * 检测指定语言的运行时是否可用。
 * 如果 available != NULL, 写入 true/false。
 * 如果 version_buf != NULL 且 size > 0, 写入检测到的版本字符串。
 * 返回 0=可用, -1=不可用。
 */
int wpk_runtime_detect(WpkLanguage lang, bool *available,
                       char *version_buf, size_t version_buf_size);

/**
 * 检测指定语言的运行时并返回完整路径。
 * 如 "/usr/bin/python3"。需要 free()。
 * 返回 NULL 表示不可用。
 */
char *wpk_runtime_which(WpkLanguage lang);

/**
 * 生成语言包的启动脚本。
 * pkg_name: 包名
 * lang: 语言
 * entry_point: 入口文件路径 (相对于安装目录)
 * extra_args: 额外启动参数 (可为 NULL)
 * 输出写入 out_path。
 * 返回 0=成功, -1=失败。
 */
int wpk_runtime_generate_launcher(const char *pkg_name, WpkLanguage lang,
                                   const char *entry_point,
                                   const char *extra_args,
                                   const char *out_path);

/**
 * 列出所有支持的运行时及其检测状态。
 * verbose=true 时显示版本详情。
 */
void wpk_runtime_list(bool verbose);

/**
 * 获取语言枚举的字符串名称。
 * 返回 "unknown" 表示无效枚举。
 */
const char *wpk_language_str(WpkLanguage lang);

/**
 * 尝试自动安装指定语言的运行时。
 * 需要 root/sudo 权限。
 * 返回 0=成功, -1=失败, -2=不支持自动安装。
 */
int wpk_runtime_install(WpkLanguage lang);

/**
 * 检查 manifest 中指定的语言/版本是否满足要求。
 * lang_str: manifest 中的 language 字段
 * min_version: manifest 中的 min_version 字段 (可为 NULL)
 * 返回 0=满足, -1=运行时不可用, -2=版本过低。
 */
int wpk_runtime_check_requirement(const char *lang_str,
                                   const char *min_version);

#endif /* WPK_RUNTIME_H */
