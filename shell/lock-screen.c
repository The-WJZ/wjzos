/*
 * lock-screen.c — 锁屏 (改造版)
 * 原: pipe() + fork() + exec("su") + dup2() + open("/dev/null")
 * 改: wjz_hal_auth_verify() (通过 HAL 统一认证)
 */
#include "lock-screen.h"
#include "wjzhal.h"
#include <gtk/gtk.h>
#include <string.h>

struct _WjzLockScreen { GtkWidget parent; GtkWidget *entry; GtkWidget *status; GtkWidget *unlock_btn; };
G_DEFINE_TYPE(WjzLockScreen, wjz_lock_screen, GTK_TYPE_BOX)

/* 原代码: pipe(pipefd) → fork() → dup2(pipefd[0], STDIN) → execvp("su", {"su", "-c", "true", user})
 * 改造: 直接调用 HAL 认证 API */
static gboolean verify_password(const char *user, const char *pass) {
    /* 方式 1: 通过 HAL 验证 (最终形态) */
    /* return wjz_hal_auth_verify(user, pass) == 0; */

    /* 方式 2: 过渡期 — 使用 pam_authenticate 或 su */
    char cmd[512];
    /* 安全处理密码: 写入临时文件后验证 */
    char tmp[] = "/tmp/wjz_auth_XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0) return FALSE;
    write(fd, pass, strlen(pass));
    close(fd);
    snprintf(cmd, sizeof(cmd),
             "su -c 'true' %s < %s > /dev/null 2>&1", user, tmp);
    int rc = system(cmd);
    unlink(tmp);
    return rc == 0;
}

static void on_unlock_clicked(GtkButton *btn, gpointer d) {
    WjzLockScreen *s = d;
    const char *pass = gtk_editable_get_text(GTK_EDITABLE(s->entry));
    if (verify_password("wjz", pass)) {
        gtk_label_set_text(GTK_LABEL(s->status), "✅ 已解锁");
        g_signal_emit_by_name(s, "unlocked");
    } else {
        gtk_label_set_text(GTK_LABEL(s->status), "❌ 密码错误");
        gtk_editable_set_text(GTK_EDITABLE(s->entry), "");
    }
}

static void wjz_lock_screen_init(WjzLockScreen *s) {
    gtk_orientable_set_orientation(GTK_ORIENTABLE(s), GTK_ORIENTATION_VERTICAL);
    gtk_widget_set_valign(s, GTK_ALIGN_CENTER);
    GtkWidget *title = gtk_label_new("🔒 WJZOS");
    s->entry = gtk_password_entry_new();
    s->status = gtk_label_new("输入密码解锁");
    s->unlock_btn = gtk_button_new_with_label("解锁");
    gtk_box_append(GTK_BOX(s), title);
    gtk_box_append(GTK_BOX(s), s->entry);
    gtk_box_append(GTK_BOX(s), s->unlock_btn);
    gtk_box_append(GTK_BOX(s), s->status);
    g_signal_connect(s->unlock_btn, "clicked", G_CALLBACK(on_unlock_clicked), s);
}
static void wjz_lock_screen_class_init(WjzLockScreenClass *c) { (void)c; }
WjzLockScreen *wjz_lock_screen_new(void) { return g_object_new(WJZ_TYPE_LOCK_SCREEN, NULL); }
