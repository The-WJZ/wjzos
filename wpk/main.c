#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>
#include "wpk-format.h"
#include "wpk-package-db.h"
#include "wpk-runtime.h"
#include "wjz-log.h"
#include <glib.h>

#define WPK_ROOT "/opt/wpk"

/* [FIX] Shell 转义辅助函数，防止命令注入 */
static char *wpk_shell_escape(const char *s) {
    if (!s) return strdup("''");
    size_t len = strlen(s);
    char *out = malloc(len * 4 + 3);
    char *p = out;
    *p++ = '\'';
    for (const char *c = s; *c; c++) {
        if (*c == '\'') { memcpy(p, "'\\''", 4); p += 4; }
        else *p++ = *c;
    }
    *p++ = '\'';
    *p = '\0';
    return out;
}
#define C_CYAN  "\033[36m"
#define C_GREEN "\033[32m"
#define C_YELLOW "\033[33m"
#define C_RED   "\033[31m"
#define C_BOLD  "\033[1m"
#define C_RESET "\033[0m"

static char *ts(void) { static char b[16]; time_t t = time(NULL); struct tm *tm = localtime(&t); strftime(b, 16, "%H:%M:%S", tm); return b; }
#define INFO(m) printf("  " C_CYAN "%s" C_RESET " %s\n", ts(), m)
#define OK(m)   printf("  " C_GREEN "✓" C_RESET " %s\n", m)
#define WARN(m) printf("  " C_YELLOW "⚠" C_RESET " %s\n", m)
#define ERR(m)  fprintf(stderr, "  " C_RED "✗" C_RESET " %s\n", m)

static void banner(const char *t) { printf("\n" C_BOLD "══════════════════════════════════════════\n  %s\n══════════════════════════════════════════" C_RESET "\n\n", t); }
static void usage(void) { printf("用法: wpk <命令> [选项]\n\n  init <目录>  build <目录> [-o 文件] [--7z] [--no-sign]  install <file.wpk>\n  remove <name>  list [-v]  info <file.wpk>  verify <file.wpk>\n  keys generate\n  runtime list [-v]  runtime detect <语言>  runtime install <语言>\n\n压缩选项:\n  --7z    使用 7z (LZMA2) 极限压缩（压缩比最高，速度较慢）\n"); }

static int cmd_init(int argc, char **argv) {
    if (argc < 1) { ERR("用法: wpk init <目录>"); return 1; }
    const char *dir = argv[0]; const char *name = strrchr(dir, '/'); name = name ? name + 1 : dir;
    mkdir(dir, 0755); char path[512];
    const char *subs[] = {"bin","lib","share","app","hooks","assets",NULL};
    for (int i = 0; subs[i]; i++) { snprintf(path, sizeof(path), "%s/%s", dir, subs[i]); mkdir(path, 0755); }
    snprintf(path, sizeof(path), "%s/manifest.toml", dir); FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "# WPK Manifest\n\n[package]\nname = \"%s\"\nversion = \"0.1.0\"\nrelease = 1\ndescription = \"%s\"\nauthor = \"dev\"\nlicense = \"MIT\"\narch = \"x86_64\"\ntype = \"native\"\n\n[runtime]\nexec = \"bin/%s\"\n", name, name, name); fclose(f); }
    const char *hooks[] = {"pre_install","post_install","pre_remove","post_remove",NULL};
    for (int i = 0; hooks[i]; i++) { snprintf(path, sizeof(path), "%s/hooks/%s.sh", dir, hooks[i]);
        f = fopen(path, "w"); if (f) { fprintf(f, "#!/bin/bash\n# %s\n", hooks[i]); fclose(f); } chmod(path, 0755); }
    char msg[256]; snprintf(msg, sizeof(msg), "项目已初始化: %s", dir); OK(msg); return 0;
}

static int cmd_build(int argc, char **argv) {
    if (argc < 1) { ERR("用法: wpk build <目录> [-o 文件] [--7z] [--no-sign]"); return 1; }
    const char *src = argv[0]; const char *out = NULL; bool sign = true; int cmode = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i],"-o")==0 && i+1<argc) out=argv[i+1];
        if (strcmp(argv[i],"--no-sign")==0) sign=false;
        if (strcmp(argv[i],"--7z")==0) cmode=2;
    }
    if (cmode == 2) INFO("使用 7z (LZMA2) 极限压缩");
    char *err = NULL; int rc = wpk_build_ex(src, out, sign, cmode, &err);
    if (rc != 0 && err) { ERR(err); free(err); } return rc;
}

static int cmd_install(int argc, char **argv) {
    if (argc < 1) { ERR("用法: wpk install <file.wpk>"); return 1; }
    char *err = NULL; WpkPackage *pkg = wpk_open(argv[0], &err);
    if (!pkg) { if (err) { ERR(err); free(err); } return 1; }
    const WpkManifest *m = &pkg->manifest; char msg[256];

    /* 打开已安装数据库 */
    char dbp[512]; snprintf(dbp, sizeof(dbp), "%s/db/installed.json", WPK_ROOT);
    PackageDB *db = pkgdb_open(dbp);

    /* 检查是否已安装同名包 */
    const InstalledPkg *existing = pkgdb_get(db, m->name);
    bool is_update = (existing != NULL);

    if (is_update) {
        banner("更新 WPK 包");
        snprintf(msg, sizeof(msg), "检测到已安装: %s v%s-%d", existing->name, existing->version, existing->release);
        WARN(msg);
        snprintf(msg, sizeof(msg), "即将更新到: %s v%s-%d", m->name, m->version, m->release);
        INFO(msg);

        /* 清理旧版本文件 */
        char old_dir[512]; snprintf(old_dir, sizeof(old_dir), "%s/apps/%s", WPK_ROOT, m->name);
        char *esc_old = wpk_shell_escape(old_dir);
        char *rm_cmd = g_strdup_printf("rm -rf %s", esc_old);
        system(rm_cmd); free(esc_old); g_free(rm_cmd);

        /* 移除旧 desktop 文件 */
        const char *home = getenv("HOME");
        if (home) {
            char dt[512]; snprintf(dt, sizeof(dt), "%s/.local/share/applications/wpk-%s.desktop", home, m->name);
            unlink(dt);
        }

        /* 如果旧版是 Android 类型，尝试通知运行时清理 */
        if (existing->type && strcmp(existing->type, "android") == 0) {
            char *esc_name = wpk_shell_escape(m->name);
            /* 尝试所有已知运行时，静默失败 */
            char *rm_cmd = g_strdup_printf(
                "waydroid app remove %s 2>/dev/null; "
                "adb uninstall %s 2>/dev/null; "
                "true",
                esc_name, esc_name);
            system(rm_cmd); free(esc_name); g_free(rm_cmd);
        }

        /* 从数据库移除旧记录 */
        pkgdb_remove(db, m->name);
        OK("旧版本已清理");
    } else {
        banner("安装 WPK 包");
    }

    snprintf(msg, sizeof(msg), "包名: %s", m->name); INFO(msg);
    snprintf(msg, sizeof(msg), "版本: %s-%d", m->version, m->release); INFO(msg);
    snprintf(msg, sizeof(msg), "类型: %s", wpk_type_str(m->type)); INFO(msg);

    /* 创建安装目录 */
    char id[512]; snprintf(id, sizeof(id), "%s/apps/%s", WPK_ROOT, m->name);
    char *esc_id = wpk_shell_escape(id);
    char *mkdir_cmd = g_strdup_printf("mkdir -p %s", esc_id);
    system(mkdir_cmd); free(esc_id); g_free(mkdir_cmd);

    /* 解压 payload */
    size_t pl; uint8_t *py = wpk_decompress(pkg->payload_data, pkg->payload_len, &pl, &err);
    if (py) {
        char tt[] = "/tmp/wjzos_install_XXXXXX"; int fd = mkstemp(tt);
        FILE *f = fdopen(fd, "wb"); fwrite(py, 1, pl, f); fclose(f); free(py);
        char *esc_tt = wpk_shell_escape(tt); char *esc_id2 = wpk_shell_escape(id);
        char *tar_cmd = g_strdup_printf("tar xf %s -C %s 2>/dev/null", esc_tt, esc_id2);
        system(tar_cmd); unlink(tt); free(esc_tt); free(esc_id2); g_free(tar_cmd);
        OK("文件已解压");
    }

    /* Android APK 安装 — 不绑定特定运行时，由系统自行调度 */
    if (m->type == WPK_TYPE_ANDROID && m->apk_path) {
        char ap[512]; snprintf(ap, sizeof(ap), "%s/%s", id, m->apk_path);
        INFO("APK 就绪");

        /* 生成统一启动脚本，由系统决定运行时 */
        char rs[512]; snprintf(rs, sizeof(rs), "%s/run.sh", id); FILE *f = fopen(rs, "w");
        if (f) {
            fprintf(f,
                "#!/bin/bash\n"
                "# WJZOS Android APK launcher — runtime agnostic\n"
                "APK=\"%s\"\n"
                "PKG=\"%s\"\n"
                "\n"
                "# 优先使用系统指定的运行时\n"
                "if [ -n \"$WJZOS_ANDROID_RUNTIME\" ]; then\n"
                "    exec \"$WJZOS_ANDROID_RUNTIME\" \"$APK\" \"$@\"\n"
                "fi\n"
                "\n"
                "# 自动探测可用运行时\n"
                "if command -v waydroid &>/dev/null; then\n"
                "    exec waydroid app launch \"$PKG\" 2>/dev/null\n"
                "elif command -v adb &>/dev/null; then\n"
                "    exec adb shell am start -n \"$PKG/.MainActivity\" 2>/dev/null\n"
                "fi\n"
                "\n"
                "echo \"错误: 未找到可用的 Android 运行时\"\n"
                "exit 1\n",
                ap, m->package_id ? m->package_id : "");
            fclose(f);
        }
        chmod(rs, 0755);
        OK("APK 已就绪");
    }

    /* Windows EXE 启动脚本 */
    if (m->type == WPK_TYPE_WINDOWS && m->exe_path) {
        char wp[512]; snprintf(wp, sizeof(wp), "%s/wine/%s", WPK_ROOT, m->wine_prefix ? m->wine_prefix : "default");
        char rs[512]; snprintf(rs, sizeof(rs), "%s/run.sh", id); FILE *f = fopen(rs, "w");
        if (f) {
            fprintf(f, "#!/bin/bash\nexport WINEPREFIX=\"%s\"\nexport WINEARCH=\"win64\"\nwine \"%s/%s\" \"$@\"\n", wp, id, m->exe_path);
            fclose(f);
        }
        chmod(rs, 0755);
    }

    /* ─── 多语言运行时包安装 ─── */
    if (m->language) {
        WpkLanguage lang = wpk_language_from_string(m->language);
        if (lang != WPK_LANG_NONE) {
            char msg2[256];
            snprintf(msg2, sizeof(msg2), "语言: %s", m->language);
            INFO(msg2);

            /* 检查运行时是否可用 */
            int chk = wpk_runtime_check_requirement(m->language, m->min_version);
            if (chk == -1) {
                WARN("运行时未安装，尝试自动安装...");
                int irc = wpk_runtime_install(lang);
                if (irc != 0) {
                    snprintf(msg2, sizeof(msg2), "自动安装失败，请手动运行: wpk runtime install %s", m->language);
                    WARN(msg2);
                }
            } else if (chk == -2) {
                WARN("运行时版本过低，包可能无法正常运行");
            }

            /* 确定入口文件 */
            const char *entry = m->exec_cmd ? m->exec_cmd : NULL;
            char auto_entry[256];
            if (!entry) {
                /* 自动推断入口: 包名 + 语言扩展名 */
                const WpkRuntimeInfo *ri = wpk_runtime_get(lang);
                if (ri && ri->file_ext) {
                    snprintf(auto_entry, sizeof(auto_entry), "main%s", ri->file_ext);
                    entry = auto_entry;
                }
            }

            if (entry) {
                char launcher[512];
                snprintf(launcher, sizeof(launcher), "%s/run.sh", id);
                if (wpk_runtime_generate_launcher(m->name, lang, entry, m->args, launcher) == 0) {
                    OK("语言启动器已生成");
                } else {
                    WARN("启动器生成失败");
                }
            }
        } else {
            char msg2[256];
            snprintf(msg2, sizeof(msg2), "未知语言: %s", m->language);
            WARN(msg2);
        }
    }

    /* 写入安装记录 */
    time_t now = time(NULL); struct tm *tm = localtime(&now);
    char ts2[32]; strftime(ts2, sizeof(ts2), "%Y-%m-%dT%H:%M:%S", tm);
    InstalledPkg ip = {
        .name = m->name, .version = m->version, .release = m->release,
        .type = (char *)wpk_type_str(m->type), .arch = m->arch ? m->arch : "any",
        .description = m->description ? m->description : "",
        .installed_at = ts2, .install_dir = id, .source = pkg->filepath
    };
    pkgdb_add(db, &ip);

    if (is_update) {
        snprintf(msg, sizeof(msg), "%s v%s 更新完成!", m->name, m->version);
        wjz_log_pkg_install(m->name);
    } else {
        snprintf(msg, sizeof(msg), "%s v%s 安装完成!", m->name, m->version);
        wjz_log_pkg_install(m->name);
    }
    OK(msg);

    pkgdb_free(db); wpk_free(pkg); return 0;
}

static int cmd_remove(int argc, char **argv) {
    if (argc < 1) { ERR("用法: wpk remove <name>"); return 1; }
    char dbp[512]; snprintf(dbp, sizeof(dbp), "%s/db/installed.json", WPK_ROOT);
    PackageDB *db = pkgdb_open(dbp);
    const InstalledPkg *pkg = pkgdb_get(db, argv[0]);
    if (!pkg) { ERR("未安装"); pkgdb_free(db); return 1; }
    banner("卸载");
    if (strcmp(pkg->type,"android")==0) {
        char *esc = wpk_shell_escape(argv[0]);
        /* 尝试所有已知运行时，静默失败 */
        char *c = g_strdup_printf(
            "waydroid app remove %s 2>/dev/null; "
            "adb uninstall %s 2>/dev/null; "
            "true",
            esc, esc);
        system(c); free(esc); g_free(c);
    }
    if (pkg->install_dir[0]) {
        char *esc = wpk_shell_escape(pkg->install_dir);
        char *c = g_strdup_printf("rm -rf %s", esc);
        system(c); free(esc); g_free(c);
    }
    const char *home = getenv("HOME");
    if (home) {
        char dt[512]; snprintf(dt, sizeof(dt), "%s/.local/share/applications/wpk-%s.desktop", home, argv[0]); unlink(dt);
    }
    pkgdb_remove(db, argv[0]); wjz_log_pkg_remove(argv[0]); char msg[256]; snprintf(msg, sizeof(msg), "%s 已卸载", argv[0]); OK(msg);
    pkgdb_free(db); return 0;
}

static int cmd_list(int argc, char **argv) {
    bool v = false; for (int i=0;i<argc;i++) if(strcmp(argv[i],"-v")==0) v=true;
    char dbp[512]; snprintf(dbp, sizeof(dbp), "%s/db/installed.json", WPK_ROOT);
    PackageDB *db = pkgdb_open(dbp); banner("已安装"); pkgdb_list(db, v); pkgdb_free(db); return 0;
}

static int cmd_info(int argc, char **argv) {
    if (argc<1) { ERR("用法: wpk info <file.wpk>"); return 1; }
    char *err=NULL; WpkPackage *p=wpk_open(argv[0],&err);
    if (!p) { if(err){ERR(err);free(err);} return 1; } wpk_print_info(p); wpk_free(p); return 0;
}

static int cmd_verify(int argc, char **argv) {
    if (argc<1) { ERR("用法: wpk verify <file.wpk>"); return 1; }
    char *err=NULL; banner("验证"); int rc=wpk_verify(argv[0],&err);
    if (rc!=0 && err) { ERR(err); free(err); } return rc;
}

static int cmd_runtime(int argc, char **argv) {
    if (argc < 1) {
        wpk_runtime_list(false);
        return 0;
    }
    const char *sub = argv[0];
    if (strcmp(sub, "list") == 0) {
        bool verbose = (argc > 1 && strcmp(argv[1], "-v") == 0);
        wpk_runtime_list(verbose);
        return 0;
    }
    if (strcmp(sub, "detect") == 0) {
        if (argc < 2) { ERR("用法: wpk runtime detect <语言>"); return 1; }
        WpkLanguage lang = wpk_language_from_string(argv[1]);
        if (lang == WPK_LANG_NONE) { char m[256]; snprintf(m, sizeof(m), "未知语言: %s", argv[1]); ERR(m); return 1; }
        bool avail = false; char ver[256] = {0};
        wpk_runtime_detect(lang, &avail, ver, sizeof(ver));
        const WpkRuntimeInfo *info = wpk_runtime_get(lang);
        if (avail) {
            char msg[512]; snprintf(msg, sizeof(msg), "%s: 已安装 — %s", info->display_name, ver[0] ? ver : "(版本未知)");
            OK(msg);
            char *path = wpk_runtime_which(lang);
            if (path) { snprintf(msg, sizeof(msg), "路径: %s", path); INFO(msg); free(path); }
        } else {
            char msg[256]; snprintf(msg, sizeof(msg), "%s: 未安装", info->display_name); WARN(msg);
            if (info->install_cmd) { snprintf(msg, sizeof(msg), "安装: wpk runtime install %s", info->name); INFO(msg); }
        }
        return avail ? 0 : 1;
    }
    if (strcmp(sub, "install") == 0) {
        if (argc < 2) { ERR("用法: wpk runtime install <语言>"); return 1; }
        WpkLanguage lang = wpk_language_from_string(argv[1]);
        if (lang == WPK_LANG_NONE) { char m[256]; snprintf(m, sizeof(m), "未知语言: %s", argv[1]); ERR(m); return 1; }
        banner("安装运行时");
        return wpk_runtime_install(lang) == 0 ? 0 : 1;
    }
    if (strcmp(sub, "help") == 0 || strcmp(sub, "--help") == 0) {
        printf("用法: wpk runtime [list [-v]] [detect <语言>] [install <语言>]\n\n"
               "  list          列出所有支持的运行时及其状态\n"
               "  list -v       详细模式（显示解释器路径、扩展名、包管理器）\n"
               "  detect <语言>  检测指定语言的运行时\n"
               "  install <语言> 尝试安装指定语言的运行时\n\n"
               "支持的语言: python, node, ruby, go, rust, java, lua, php, perl,\n"
               "  dotnet, haskell, elixir, swift, bash, r, julia, scala, kotlin,\n"
               "  dart, zig, nim, crystal, v, odin, mojo\n");
        return 0;
    }
    char msg[256]; snprintf(msg, sizeof(msg), "未知子命令: %s", sub); ERR(msg);
    return 1;
}

static int cmd_keys(int argc, char **argv) {
    if (argc<1||strcmp(argv[0],"generate")!=0) { ERR("用法: wpk keys generate"); return 1; }
    char priv[512],pub[512]; snprintf(priv,sizeof(priv),"%s/keys/builder.key",WPK_ROOT);
    snprintf(pub,sizeof(pub),"%s/keys/builder.pub",WPK_ROOT);
    char c[512]; snprintf(c,sizeof(c),"mkdir -p '%s/keys'",WPK_ROOT); system(c);
    if (access(priv,F_OK)==0) { WARN("已存在"); return 0; }
    if (wpk_generate_keys(priv,pub)==0) { char m[256]; snprintf(m,sizeof(m),"已生成: %s",priv); OK(m); }
    else { ERR("生成失败"); return 1; } return 0;
}

int main(int argc, char **argv) {
    if (argc<2) { usage(); return 1; }
    const char *c = argv[1];
    if (strcmp(c,"init")==0)    return cmd_init(argc-2,argv+2);
    if (strcmp(c,"build")==0)   return cmd_build(argc-2,argv+2);
    if (strcmp(c,"install")==0) return cmd_install(argc-2,argv+2);
    if (strcmp(c,"remove")==0)  return cmd_remove(argc-2,argv+2);
    if (strcmp(c,"list")==0)    return cmd_list(argc-2,argv+2);
    if (strcmp(c,"info")==0)    return cmd_info(argc-2,argv+2);
    if (strcmp(c,"verify")==0)  return cmd_verify(argc-2,argv+2);
    if (strcmp(c,"keys")==0)    return cmd_keys(argc-2,argv+2);
    if (strcmp(c,"runtime")==0) return cmd_runtime(argc-2,argv+2);
    ERR("未知命令"); usage(); return 1;
}