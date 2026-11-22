#define _GNU_SOURCE
/*
 * wpk-runtime.c — WJZOS 多语言运行时管理
 *
 * 支持 25 种语言运行时的检测、版本查询、启动脚本生成。
 * 每种运行时有主/备两个命令路径，优先检测主命令。
 */
#include "wpk-runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>

/* ─── 颜色定义 ─── */
#define C_CYAN  "\033[36m"
#define C_GREEN "\033[32m"
#define C_YELLOW "\033[33m"
#define C_RED   "\033[31m"
#define C_BOLD  "\033[1m"
#define C_DIM   "\033[2m"
#define C_RESET "\033[0m"

/* ─── 运行时注册表 ─── */
static const WpkRuntimeInfo RUNTIME_TABLE[WPK_LANG_MAX] = {
    [WPK_LANG_NONE]     = {0},

    [WPK_LANG_PYTHON] = {
        .lang = WPK_LANG_PYTHON,
        .name = "python", .display_name = "Python",
        .interpreter = "python3", .alt_interpreter = "python",
        .file_ext = ".py",
        .version_cmd = "python3 --version 2>&1",
        .pkg_manager = "pip3",
        .install_cmd = "apt install -y python3 python3-pip || pacman -S --noconfirm python python-pip",
        .compiled = false,
    },

    [WPK_LANG_NODE] = {
        .lang = WPK_LANG_NODE,
        .name = "node", .display_name = "Node.js",
        .interpreter = "node", .alt_interpreter = "nodejs",
        .file_ext = ".js",
        .version_cmd = "node --version 2>&1",
        .pkg_manager = "npm",
        .install_cmd = "apt install -y nodejs npm || pacman -S --noconfirm nodejs npm",
        .compiled = false,
    },

    [WPK_LANG_RUBY] = {
        .lang = WPK_LANG_RUBY,
        .name = "ruby", .display_name = "Ruby",
        .interpreter = "ruby", .alt_interpreter = NULL,
        .file_ext = ".rb",
        .version_cmd = "ruby --version 2>&1",
        .pkg_manager = "gem",
        .install_cmd = "apt install -y ruby || pacman -S --noconfirm ruby",
        .compiled = false,
    },

    [WPK_LANG_GO] = {
        .lang = WPK_LANG_GO,
        .name = "go", .display_name = "Go",
        .interpreter = "go", .alt_interpreter = NULL,
        .file_ext = ".go",
        .version_cmd = "go version 2>&1",
        .pkg_manager = "go",
        .install_cmd = "apt install -y golang || pacman -S --noconfirm go",
        .compile_cmd = "go build -o",
        .compiled = true,
    },

    [WPK_LANG_RUST] = {
        .lang = WPK_LANG_RUST,
        .name = "rust", .display_name = "Rust",
        .interpreter = "rustc", .alt_interpreter = NULL,
        .file_ext = ".rs",
        .version_cmd = "rustc --version 2>&1",
        .pkg_manager = "cargo",
        .install_cmd = "curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y",
        .compile_cmd = "rustc -o",
        .compiled = true,
    },

    [WPK_LANG_JAVA] = {
        .lang = WPK_LANG_JAVA,
        .name = "java", .display_name = "Java",
        .interpreter = "java", .alt_interpreter = NULL,
        .file_ext = ".java",
        .version_cmd = "java -version 2>&1",
        .pkg_manager = "mvn",
        .install_cmd = "apt install -y default-jdk || pacman -S --noconfirm jdk-openjdk",
        .compile_cmd = "javac",
        .compiled = true,
        .needs_jvm = false,
    },

    [WPK_LANG_LUA] = {
        .lang = WPK_LANG_LUA,
        .name = "lua", .display_name = "Lua",
        .interpreter = "lua", .alt_interpreter = "lua5.4",
        .file_ext = ".lua",
        .version_cmd = "lua -v 2>&1 || lua5.4 -v 2>&1",
        .pkg_manager = "luarocks",
        .install_cmd = "apt install -y lua5.4 luarocks || pacman -S --noconfirm lua luarocks",
        .compiled = false,
    },

    [WPK_LANG_PHP] = {
        .lang = WPK_LANG_PHP,
        .name = "php", .display_name = "PHP",
        .interpreter = "php", .alt_interpreter = NULL,
        .file_ext = ".php",
        .version_cmd = "php --version 2>&1",
        .pkg_manager = "composer",
        .install_cmd = "apt install -y php-cli || pacman -S --noconfirm php",
        .compiled = false,
    },

    [WPK_LANG_PERL] = {
        .lang = WPK_LANG_PERL,
        .name = "perl", .display_name = "Perl",
        .interpreter = "perl", .alt_interpreter = NULL,
        .file_ext = ".pl",
        .version_cmd = "perl -v 2>&1 | head -2",
        .pkg_manager = "cpanm",
        .install_cmd = "apt install -y perl cpanminus || pacman -S --noconfirm perl",
        .compiled = false,
    },

    [WPK_LANG_DOTNET] = {
        .lang = WPK_LANG_DOTNET,
        .name = "dotnet", .display_name = ".NET (C#)",
        .interpreter = "dotnet", .alt_interpreter = NULL,
        .file_ext = ".cs",
        .version_cmd = "dotnet --version 2>&1",
        .pkg_manager = "dotnet",
        .install_cmd = "apt install -y dotnet-sdk-8.0 || pacman -S --noconfirm dotnet-sdk",
        .compile_cmd = "dotnet build",
        .compiled = true,
    },

    [WPK_LANG_HASKELL] = {
        .lang = WPK_LANG_HASKELL,
        .name = "haskell", .display_name = "Haskell",
        .interpreter = "runhaskell", .alt_interpreter = "ghc",
        .file_ext = ".hs",
        .version_cmd = "ghc --version 2>&1",
        .pkg_manager = "cabal",
        .install_cmd = "apt install -y ghc cabal-install || pacman -S --noconfirm ghc cabal-install",
        .compile_cmd = "ghc -o",
        .compiled = true,
    },

    [WPK_LANG_ELIXIR] = {
        .lang = WPK_LANG_ELIXIR,
        .name = "elixir", .display_name = "Elixir",
        .interpreter = "elixir", .alt_interpreter = NULL,
        .file_ext = ".exs",
        .version_cmd = "elixir --version 2>&1",
        .pkg_manager = "mix",
        .install_cmd = "apt install -y elixir || pacman -S --noconfirm elixir",
        .compiled = false,
    },

    [WPK_LANG_SWIFT] = {
        .lang = WPK_LANG_SWIFT,
        .name = "swift", .display_name = "Swift",
        .interpreter = "swift", .alt_interpreter = NULL,
        .file_ext = ".swift",
        .version_cmd = "swift --version 2>&1",
        .pkg_manager = "swift",
        .install_cmd = "echo '请从 https://swift.org/download 安装 Swift'",
        .compile_cmd = "swiftc -o",
        .compiled = true,
    },

    [WPK_LANG_BASH] = {
        .lang = WPK_LANG_BASH,
        .name = "bash", .display_name = "Bash/Shell",
        .interpreter = "bash", .alt_interpreter = "sh",
        .file_ext = ".sh",
        .version_cmd = "bash --version 2>&1 | head -1",
        .pkg_manager = NULL,
        .install_cmd = NULL,
        .compiled = false,
    },

    [WPK_LANG_R] = {
        .lang = WPK_LANG_R,
        .name = "r", .display_name = "R",
        .interpreter = "Rscript", .alt_interpreter = "R",
        .file_ext = ".r",
        .version_cmd = "Rscript --version 2>&1",
        .pkg_manager = "R",
        .install_cmd = "apt install -y r-base || pacman -S --noconfirm r",
        .compiled = false,
    },

    [WPK_LANG_JULIA] = {
        .lang = WPK_LANG_JULIA,
        .name = "julia", .display_name = "Julia",
        .interpreter = "julia", .alt_interpreter = NULL,
        .file_ext = ".jl",
        .version_cmd = "julia --version 2>&1",
        .pkg_manager = "julia",
        .install_cmd = "echo '请从 https://julialang.org/downloads 安装 Julia'",
        .compiled = false,
    },

    [WPK_LANG_SCALA] = {
        .lang = WPK_LANG_SCALA,
        .name = "scala", .display_name = "Scala",
        .interpreter = "scala", .alt_interpreter = NULL,
        .file_ext = ".scala",
        .version_cmd = "scala -version 2>&1",
        .pkg_manager = "sbt",
        .install_cmd = "apt install -y scala || pacman -S --noconfirm scala",
        .compile_cmd = "scalac",
        .compiled = true,
        .needs_jvm = true,
    },

    [WPK_LANG_KOTLIN] = {
        .lang = WPK_LANG_KOTLIN,
        .name = "kotlin", .display_name = "Kotlin",
        .interpreter = "kotlin", .alt_interpreter = NULL,
        .file_ext = ".kt",
        .version_cmd = "kotlin -version 2>&1",
        .pkg_manager = "gradle",
        .install_cmd = "apt install -y kotlin || pacman -S --noconfirm kotlin",
        .compile_cmd = "kotlinc",
        .compiled = true,
        .needs_jvm = true,
    },

    [WPK_LANG_DART] = {
        .lang = WPK_LANG_DART,
        .name = "dart", .display_name = "Dart",
        .interpreter = "dart", .alt_interpreter = NULL,
        .file_ext = ".dart",
        .version_cmd = "dart --version 2>&1",
        .pkg_manager = "dart",
        .install_cmd = "apt install -y dart || echo '请从 https://dart.dev/get-dart 安装 Dart'",
        .compile_cmd = "dart compile exe -o",
        .compiled = true,
    },

    [WPK_LANG_ZIG] = {
        .lang = WPK_LANG_ZIG,
        .name = "zig", .display_name = "Zig",
        .interpreter = "zig", .alt_interpreter = NULL,
        .file_ext = ".zig",
        .version_cmd = "zig version 2>&1",
        .pkg_manager = NULL,
        .install_cmd = "echo '请从 https://ziglang.org/download 安装 Zig'",
        .compile_cmd = "zig build-exe",
        .compiled = true,
    },

    [WPK_LANG_NIM] = {
        .lang = WPK_LANG_NIM,
        .name = "nim", .display_name = "Nim",
        .interpreter = "nim", .alt_interpreter = NULL,
        .file_ext = ".nim",
        .version_cmd = "nim --version 2>&1 | head -1",
        .pkg_manager = "nimble",
        .install_cmd = "curl https://nim-lang.org/choosenim/init.sh -sSf | sh -s -- -y",
        .compile_cmd = "nim c -o:",
        .compiled = true,
    },

    [WPK_LANG_CRYSTAL] = {
        .lang = WPK_LANG_CRYSTAL,
        .name = "crystal", .display_name = "Crystal",
        .interpreter = "crystal", .alt_interpreter = NULL,
        .file_ext = ".cr",
        .version_cmd = "crystal --version 2>&1 | head -1",
        .pkg_manager = "shards",
        .install_cmd = "apt install -y crystal || pacman -S --noconfirm crystal",
        .compile_cmd = "crystal build -o",
        .compiled = true,
    },

    [WPK_LANG_V] = {
        .lang = WPK_LANG_V,
        .name = "v", .display_name = "V",
        .interpreter = "v", .alt_interpreter = NULL,
        .file_ext = ".v",
        .version_cmd = "v version 2>&1",
        .pkg_manager = "v",
        .install_cmd = "echo '请从 https://vlang.io 安装 V'",
        .compile_cmd = "v -o",
        .compiled = true,
    },

    [WPK_LANG_ODIN] = {
        .lang = WPK_LANG_ODIN,
        .name = "odin", .display_name = "Odin",
        .interpreter = "odin", .alt_interpreter = NULL,
        .file_ext = ".odin",
        .version_cmd = "odin version 2>&1",
        .pkg_manager = NULL,
        .install_cmd = "echo '请从 https://odin-lang.org 安装 Odin'",
        .compile_cmd = "odin build",
        .compiled = true,
    },

    [WPK_LANG_MOJO] = {
        .lang = WPK_LANG_MOJO,
        .name = "mojo", .display_name = "Mojo",
        .interpreter = "mojo", .alt_interpreter = NULL,
        .file_ext = ".mojo",
        .version_cmd = "mojo --version 2>&1",
        .pkg_manager = "magic",
        .install_cmd = "echo '请从 https://modular.com/download 安装 Mojo'",
        .compile_cmd = "mojo build",
        .compiled = true,
    },
};

/* ─── 语言名称别名表 ─── */
static const struct { const char *alias; WpkLanguage lang; } LANG_ALIASES[] = {
    {"python",    WPK_LANG_PYTHON},  {"python3",   WPK_LANG_PYTHON},  {"py",     WPK_LANG_PYTHON},
    {"node",      WPK_LANG_NODE},    {"nodejs",    WPK_LANG_NODE},    {"js",     WPK_LANG_NODE},
    {"javascript",WPK_LANG_NODE},    {"npm",       WPK_LANG_NODE},
    {"ruby",      WPK_LANG_RUBY},    {"rb",        WPK_LANG_RUBY},
    {"go",        WPK_LANG_GO},      {"golang",    WPK_LANG_GO},
    {"rust",      WPK_LANG_RUST},    {"rs",        WPK_LANG_RUST},    {"cargo",  WPK_LANG_RUST},
    {"java",      WPK_LANG_JAVA},    {"jdk",       WPK_LANG_JAVA},    {"jvm",    WPK_LANG_JAVA},
    {"lua",       WPK_LANG_LUA},
    {"php",       WPK_LANG_PHP},
    {"perl",      WPK_LANG_PERL},    {"pl",        WPK_LANG_PERL},
    {"dotnet",    WPK_LANG_DOTNET},  {"csharp",    WPK_LANG_DOTNET},  {"cs",     WPK_LANG_DOTNET},
    {"c#",        WPK_LANG_DOTNET},  {".net",      WPK_LANG_DOTNET},
    {"haskell",   WPK_LANG_HASKELL}, {"hs",        WPK_LANG_HASKELL}, {"ghc",    WPK_LANG_HASKELL},
    {"elixir",    WPK_LANG_ELIXIR},  {"ex",        WPK_LANG_ELIXIR},  {"exs",    WPK_LANG_ELIXIR},
    {"swift",     WPK_LANG_SWIFT},
    {"bash",      WPK_LANG_BASH},    {"sh",        WPK_LANG_BASH},    {"shell",  WPK_LANG_BASH},
    {"r",         WPK_LANG_R},
    {"julia",     WPK_LANG_JULIA},   {"jl",        WPK_LANG_JULIA},
    {"scala",     WPK_LANG_SCALA},
    {"kotlin",    WPK_LANG_KOTLIN},  {"kt",        WPK_LANG_KOTLIN},
    {"dart",      WPK_LANG_DART},
    {"zig",       WPK_LANG_ZIG},
    {"nim",       WPK_LANG_NIM},
    {"crystal",   WPK_LANG_CRYSTAL}, {"cr",        WPK_LANG_CRYSTAL},
    {"v",         WPK_LANG_V},
    {"odin",      WPK_LANG_ODIN},
    {"mojo",      WPK_LANG_MOJO},
    {NULL, 0}
};

/* ─── 扩展名 → 语言映射 ─── */
static const struct { const char *ext; WpkLanguage lang; } EXT_MAP[] = {
    {".py",    WPK_LANG_PYTHON},  {".pyw",  WPK_LANG_PYTHON},
    {".js",    WPK_LANG_NODE},    {".mjs",  WPK_LANG_NODE},  {".cjs",  WPK_LANG_NODE},
    {".ts",    WPK_LANG_NODE},    /* TypeScript 也走 Node */
    {".rb",    WPK_LANG_RUBY},
    {".go",    WPK_LANG_GO},
    {".rs",    WPK_LANG_RUST},
    {".java",  WPK_LANG_JAVA},    {".class", WPK_LANG_JAVA}, {".jar",  WPK_LANG_JAVA},
    {".lua",   WPK_LANG_LUA},
    {".php",   WPK_LANG_PHP},
    {".pl",    WPK_LANG_PERL},    {".pm",   WPK_LANG_PERL},
    {".cs",    WPK_LANG_DOTNET},  {".csproj", WPK_LANG_DOTNET}, {".sln", WPK_LANG_DOTNET},
    {".hs",    WPK_LANG_HASKELL},
    {".ex",    WPK_LANG_ELIXIR},  {".exs",  WPK_LANG_ELIXIR},
    {".swift", WPK_LANG_SWIFT},
    {".sh",    WPK_LANG_BASH},    {".bash", WPK_LANG_BASH},  {".zsh",  WPK_LANG_BASH},
    {".r",     WPK_LANG_R},       {".R",    WPK_LANG_R},
    {".jl",    WPK_LANG_JULIA},
    {".scala", WPK_LANG_SCALA},
    {".kt",    WPK_LANG_KOTLIN},  {".kts",  WPK_LANG_KOTLIN},
    {".dart",  WPK_LANG_DART},
    {".zig",   WPK_LANG_ZIG},
    {".nim",   WPK_LANG_NIM},
    {".cr",    WPK_LANG_CRYSTAL},
    {".v",     WPK_LANG_V},
    {".odin",  WPK_LANG_ODIN},
    {".mojo",  WPK_LANG_MOJO},
    {NULL, 0}
};

/* ─── 内部辅助 ─── */

static char *run_cmd_capture(const char *cmd) {
    FILE *p = popen(cmd, "r");
    if (!p) return NULL;
    static char buf[1024];
    if (!fgets(buf, sizeof(buf), p)) { pclose(p); return NULL; }
    pclose(p);
    /* 去除尾部换行 */
    size_t len = strlen(buf);
    while (len > 0 && (buf[len-1] == '\n' || buf[len-1] == '\r')) buf[--len] = '\0';
    return buf[0] ? buf : NULL;
}

static bool cmd_exists(const char *cmd) {
    char check[256];
    snprintf(check, sizeof(check), "command -v %s >/dev/null 2>&1", cmd);
    return system(check) == 0;
}

/* 从版本字符串中提取版本号进行比较 */
/* 返回: 1=a>b, 0=a==b, -1=a<b, -2=无法比较 */
static int version_compare(const char *a, const char *b) {
    if (!a || !b) return -2;
    /* 跳过非数字前缀 (如 "Python 3.11.0" → "3.11.0") */
    while (*a && !isdigit(*a)) a++;
    while (*b && !isdigit(*b)) b++;

    while (*a || *b) {
        int na = 0, nb = 0;
        while (*a && *a != '.') { if (isdigit(*a)) na = na * 10 + (*a - '0'); a++; }
        while (*b && *b != '.') { if (isdigit(*b)) nb = nb * 10 + (*b - '0'); b++; }
        if (na > nb) return 1;
        if (na < nb) return -1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}

/* ─── 公开 API ─── */

WpkLanguage wpk_language_from_string(const char *name) {
    if (!name) return WPK_LANG_NONE;
    /* 转小写比较 */
    char lower[64];
    size_t i;
    for (i = 0; i < sizeof(lower) - 1 && name[i]; i++)
        lower[i] = tolower(name[i]);
    lower[i] = '\0';

    for (int j = 0; LANG_ALIASES[j].alias; j++) {
        if (strcmp(lower, LANG_ALIASES[j].alias) == 0)
            return LANG_ALIASES[j].lang;
    }
    return WPK_LANG_NONE;
}

const WpkRuntimeInfo *wpk_runtime_get(WpkLanguage lang) {
    if (lang <= WPK_LANG_NONE || lang >= WPK_LANG_MAX) return NULL;
    return &RUNTIME_TABLE[lang];
}

WpkLanguage wpk_language_from_ext(const char *ext) {
    if (!ext) return WPK_LANG_NONE;
    /* 确保以 . 开头 */
    char buf[16];
    if (ext[0] != '.') {
        snprintf(buf, sizeof(buf), ".%s", ext);
        ext = buf;
    }
    for (int i = 0; EXT_MAP[i].ext; i++) {
        if (strcasecmp(ext, EXT_MAP[i].ext) == 0)
            return EXT_MAP[i].lang;
    }
    return WPK_LANG_NONE;
}

int wpk_runtime_detect(WpkLanguage lang, bool *available,
                       char *version_buf, size_t version_buf_size) {
    const WpkRuntimeInfo *info = wpk_runtime_get(lang);
    if (!info) {
        if (available) *available = false;
        return -1;
    }

    /* 检测主命令 */
    bool found = cmd_exists(info->interpreter);
    const char *used_cmd = info->interpreter;

    /* 检测备用命令 */
    if (!found && info->alt_interpreter) {
        found = cmd_exists(info->alt_interpreter);
        if (found) used_cmd = info->alt_interpreter;
    }

    if (available) *available = found;

    /* 获取版本 */
    if (found && version_buf && version_buf_size > 0) {
        /* 用检测到的命令替换版本查询中的默认命令 */
        char cmd[512];
        /* 如果 version_cmd 包含主命令名，用实际检测到的命令替换 */
        if (info->alt_interpreter && strcmp(used_cmd, info->alt_interpreter) == 0) {
            /* 备用命令被使用，构造新的版本查询 */
            snprintf(cmd, sizeof(cmd), "%s --version 2>&1", used_cmd);
        } else {
            snprintf(cmd, sizeof(cmd), "%s", info->version_cmd);
        }
        char *ver = run_cmd_capture(cmd);
        if (ver) {
            strncpy(version_buf, ver, version_buf_size - 1);
            version_buf[version_buf_size - 1] = '\0';
        } else {
            version_buf[0] = '\0';
        }
    }

    return found ? 0 : -1;
}

char *wpk_runtime_which(WpkLanguage lang) {
    const WpkRuntimeInfo *info = wpk_runtime_get(lang);
    if (!info) return NULL;

    char cmd[256];
    snprintf(cmd, sizeof(cmd), "command -v %s 2>/dev/null", info->interpreter);
    char *path = run_cmd_capture(cmd);
    if (path) return strdup(path);

    if (info->alt_interpreter) {
        snprintf(cmd, sizeof(cmd), "command -v %s 2>/dev/null", info->alt_interpreter);
        path = run_cmd_capture(cmd);
        if (path) return strdup(path);
    }
    return NULL;
}

int wpk_runtime_generate_launcher(const char *pkg_name, WpkLanguage lang,
                                   const char *entry_point,
                                   const char *extra_args,
                                   const char *out_path) {
    const WpkRuntimeInfo *info = wpk_runtime_get(lang);
    if (!info) return -1;

    FILE *f = fopen(out_path, "w");
    if (!f) return -1;

    fprintf(f,
        "#!/bin/bash\n"
        "# WJZOS Language Package Launcher\n"
        "# Package: %s\n"
        "# Language: %s\n"
        "# Auto-generated by wpk runtime\n"
        "\n"
        "set -euo pipefail\n"
        "\n"
        "PKG_DIR=\"$(cd \"$(dirname \"$0\")\" && pwd)\"\n"
        "cd \"$PKG_DIR\"\n"
        "\n",
        pkg_name, info->display_name);

    /* 编译型语言的特殊处理 */
    if (info->compiled) {
        if (lang == WPK_LANG_GO) {
            /* Go: 如果有源码但没有二进制，先编译 */
            fprintf(f,
                "ENTRY=\"%s\"\n"
                "BIN_NAME=\"${ENTRY%%.go}\"\n"
                "\n"
                "if [ ! -f \"$BIN_NAME\" ] || [ \"$ENTRY\" -nt \"$BIN_NAME\" ]; then\n"
                "    echo \"[WPK] 编译 %s 源码...\"\n"
                "    if ! command -v go &>/dev/null; then\n"
                "        echo \"错误: 未安装 Go 运行时\" >&2\n"
                "        echo \"运行: wpk runtime install go\" >&2\n"
                "        exit 1\n"
                "    fi\n"
                "    go build -o \"$BIN_NAME\" \"$ENTRY\"\n"
                "fi\n"
                "exec \"./$BIN_NAME\" \"$@\"\n",
                entry_point, info->display_name);
        } else if (lang == WPK_LANG_RUST) {
            fprintf(f,
                "ENTRY=\"%s\"\n"
                "BIN_NAME=\"${ENTRY%%.rs}\"\n"
                "\n"
                "if [ ! -f \"$BIN_NAME\" ] || [ \"$ENTRY\" -nt \"$BIN_NAME\" ]; then\n"
                "    echo \"[WPK] 编译 %s 源码...\"\n"
                "    if ! command -v rustc &>/dev/null; then\n"
                "        echo \"错误: 未安装 Rust 编译器\" >&2\n"
                "        echo \"运行: wpk runtime install rust\" >&2\n"
                "        exit 1\n"
                "    fi\n"
                "    rustc -o \"$BIN_NAME\" \"$ENTRY\"\n"
                "fi\n"
                "exec \"./$BIN_NAME\" \"$@\"\n",
                entry_point, info->display_name);
        } else if (lang == WPK_LANG_JAVA) {
            fprintf(f,
                "ENTRY=\"%s\"\n"
                "CLASS_NAME=\"${ENTRY%%.java}\"\n"
                "\n"
                "if ! command -v java &>/dev/null; then\n"
                "    echo \"错误: 未安装 Java 运行时\" >&2\n"
                "    echo \"运行: wpk runtime install java\" >&2\n"
                "    exit 1\n"
                "fi\n"
                "\n"
                "if [ ! -f \"$CLASS_NAME.class\" ] || [ \"$ENTRY\" -nt \"$CLASS_NAME.class\" ]; then\n"
                "    echo \"[WPK] 编译 Java 源码...\"\n"
                "    javac \"$ENTRY\"\n"
                "fi\n"
                "exec java \"$CLASS_NAME\" \"$@\"\n",
                entry_point);
        } else if (lang == WPK_LANG_DART) {
            fprintf(f,
                "ENTRY=\"%s\"\n"
                "BIN_NAME=\"${ENTRY%%.dart}\"\n"
                "\n"
                "if ! command -v dart &>/dev/null; then\n"
                "    echo \"错误: 未安装 Dart 运行时\" >&2\n"
                "    exit 1\n"
                "fi\n"
                "\n"
                "if [ ! -f \"$BIN_NAME\" ] || [ \"$ENTRY\" -nt \"$BIN_NAME\" ]; then\n"
                "    echo \"[WPK] 编译 Dart 源码...\"\n"
                "    dart compile exe -o \"$BIN_NAME\" \"$ENTRY\"\n"
                "fi\n"
                "exec \"./$BIN_NAME\" \"$@\"\n",
                entry_point);
        } else {
            /* 通用编译型 */
            fprintf(f,
                "ENTRY=\"%s\"\n"
                "BIN_NAME=\"wpk_bin_$(basename \"$ENTRY\")\"\n"
                "BIN_NAME=\"${BIN_NAME%%.*}\"\n"
                "\n"
                "INTERPRETER=\"%s\"\n"
                "if ! command -v \"$INTERPRETER\" &>/dev/null; then\n"
                "    echo \"错误: 未安装 %s 运行时 ($INTERPRETER)\" >&2\n"
                "    echo \"运行: wpk runtime install %s\" >&2\n"
                "    exit 1\n"
                "fi\n"
                "\n"
                "if [ ! -f \"$BIN_NAME\" ] || [ \"$ENTRY\" -nt \"$BIN_NAME\" ]; then\n"
                "    echo \"[WPK] 编译 %s 源码...\"\n"
                "    %s \"$BIN_NAME\" \"$ENTRY\"\n"
                "fi\n"
                "exec \"./$BIN_NAME\" \"$@\"\n",
                entry_point, info->interpreter, info->display_name,
                info->name, info->display_name,
                info->compile_cmd ? info->compile_cmd : info->interpreter);
        }
    } else {
        /* 解释型语言 */
        fprintf(f,
            "ENTRY=\"%s\"\n"
            "\n"
            "# 优先使用 WJZOS 系统指定的运行时\n"
            "if [ -n \"$WJZOS_%s_RUNTIME\" ]; then\n"
            "    exec \"$WJZOS_%s_RUNTIME\" %s \"$ENTRY\" \"$@\"\n"
            "fi\n"
            "\n",
            entry_point,
            /* 环境变量名: 如 WJZOS_PYTHON_RUNTIME */
            info->name, info->name,
            extra_args ? extra_args : "");

        /* 特殊处理: Node.js 可能需要 npm install */
        if (lang == WPK_LANG_NODE) {
            fprintf(f,
                "# 自动安装依赖\n"
                "if [ -f \"package.json\" ] && [ ! -d \"node_modules\" ]; then\n"
                "    echo \"[WPK] 安装 Node.js 依赖...\"\n"
                "    npm install --production 2>/dev/null || true\n"
                "fi\n"
                "\n");
        }
        /* 特殊处理: Python 可能需要 pip install */
        if (lang == WPK_LANG_PYTHON) {
            fprintf(f,
                "# 自动安装依赖\n"
                "if [ -f \"requirements.txt\" ]; then\n"
                "    echo \"[WPK] 安装 Python 依赖...\"\n"
                "    pip3 install -r requirements.txt 2>/dev/null || true\n"
                "fi\n"
                "\n");
        }
        /* 特殊处理: Ruby 可能需要 bundle install */
        if (lang == WPK_LANG_RUBY) {
            fprintf(f,
                "# 自动安装依赖\n"
                "if [ -f \"Gemfile\" ] && [ ! -d \"vendor/bundle\" ]; then\n"
                "    echo \"[WPK] 安装 Ruby 依赖...\"\n"
                "    bundle install --path vendor/bundle 2>/dev/null || true\n"
                "fi\n"
                "\n");
        }
        /* 特殊处理: PHP 可能需要 composer install */
        if (lang == WPK_LANG_PHP) {
            fprintf(f,
                "# 自动安装依赖\n"
                "if [ -f \"composer.json\" ] && [ ! -d \"vendor\" ]; then\n"
                "    echo \"[WPK] 安装 PHP 依赖...\"\n"
                "    composer install --no-dev 2>/dev/null || true\n"
                "fi\n"
                "\n");
        }

        /* 通用探测逻辑 */
        fprintf(f,
            "# 自动探测可用运行时\n"
            "detect_and_run() {\n"
            "    local cmd\n");

        /* 主命令 */
        fprintf(f,
            "    if command -v %s &>/dev/null; then\n"
            "        cmd=\"%s\"\n",
            info->interpreter, info->interpreter);

        /* 备用命令 */
        if (info->alt_interpreter) {
            fprintf(f,
                "    elif command -v %s &>/dev/null; then\n"
                "        cmd=\"%s\"\n",
                info->alt_interpreter, info->alt_interpreter);
        }

        fprintf(f,
            "    else\n"
            "        echo \"错误: 未安装 %s 运行时\" >&2\n"
            "        echo \"运行: wpk runtime install %s\" >&2\n"
            "        exit 1\n"
            "    fi\n"
            "    exec \"$cmd\" %s \"$ENTRY\" \"$@\"\n"
            "}\n"
            "\n"
            "detect_and_run\n",
            info->display_name, info->name,
            extra_args ? extra_args : "");
    }

    fclose(f);
    chmod(out_path, 0755);
    return 0;
}

void wpk_runtime_list(bool verbose) {
    printf("\n" C_BOLD "══════════════════════════════════════════\n"
           "  WJZOS 语言运行时 (%d 种)\n"
           "══════════════════════════════════════════" C_RESET "\n\n",
           WPK_LANG_MAX - 1);

    for (int i = 1; i < WPK_LANG_MAX; i++) {
        const WpkRuntimeInfo *info = &RUNTIME_TABLE[i];
        bool available = false;
        char version[256] = {0};

        wpk_runtime_detect(info->lang, &available, version, sizeof(version));

        const char *status_icon = available ? C_GREEN "✓" C_RESET : C_RED "✗" C_RESET;
        const char *type_str = info->compiled ? "编译" : "解释";

        printf("  %s %-14s " C_DIM "%s" C_RESET,
               status_icon, info->display_name, type_str);

        if (available) {
            /* 截取版本字符串的前 40 字符 */
            char short_ver[42] = {0};
            strncpy(short_ver, version, 40);
            if (strlen(version) > 40) strcat(short_ver, "...");
            printf("  " C_GREEN "%s" C_RESET, short_ver);
        } else {
            printf("  " C_DIM "未安装" C_RESET);
        }

        if (verbose) {
            printf("\n    解释器: %s", info->interpreter);
            if (info->alt_interpreter)
                printf(" / %s", info->alt_interpreter);
            printf("\n    扩展名: %s", info->file_ext);
            if (info->pkg_manager)
                printf("  包管理: %s", info->pkg_manager);
        }
        printf("\n");
    }
    printf("\n");
}

const char *wpk_language_str(WpkLanguage lang) {
    const WpkRuntimeInfo *info = wpk_runtime_get(lang);
    return info ? info->name : "unknown";
}

int wpk_runtime_install(WpkLanguage lang) {
    const WpkRuntimeInfo *info = wpk_runtime_get(lang);
    if (!info) return -1;
    if (!info->install_cmd) return -2;

    printf("  安装 %s 运行时...\n", info->display_name);
    printf("  命令: %s\n", info->install_cmd);

    int rc = system(info->install_cmd);
    if (rc == 0) {
        printf("  " C_GREEN "✓ %s 安装完成" C_RESET "\n", info->display_name);
        return 0;
    }
    printf("  " C_RED "✗ 安装失败 (exit %d)" C_RESET "\n", rc);
    return -1;
}

int wpk_runtime_check_requirement(const char *lang_str,
                                   const char *min_version) {
    if (!lang_str) return -1;

    WpkLanguage lang = wpk_language_from_string(lang_str);
    if (lang == WPK_LANG_NONE) {
        fprintf(stderr, "  ⚠ 未知语言: %s\n", lang_str);
        return -1;
    }

    bool available = false;
    char version[256] = {0};
    wpk_runtime_detect(lang, &available, version, sizeof(version));

    if (!available) return -1;

    if (min_version) {
        int cmp = version_compare(version, min_version);
        if (cmp == -2) return 0; /* 无法比较，放行 */
        if (cmp < 0) {
            fprintf(stderr, "  ⚠ %s 版本过低: 需要 >= %s, 当前 %s\n",
                    wpk_language_str(lang), min_version, version);
            return -2;
        }
    }

    return 0;
}
