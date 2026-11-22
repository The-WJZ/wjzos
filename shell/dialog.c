/*
 * WJZOS Shell — dialog.c
 *
 * 系统提示对话框实现
 * - 从底部弹出 (slide-up transition)
 * - 圆角外观
 * - 淡化后方内容 (backdrop overlay)
 * - 3+选项: 垂直列表，一行一个
 * - 2选项: 水平排列，左取消右确认
 * - 支持超时恢复机制
 */

#include "dialog.h"
#include <gtk/gtk.h>
#include <string.h>

/* GTK 4.12 compat: load_from_string → load_from_data */
#if !GTK_CHECK_VERSION(4,12,0)
#define gtk_css_provider_load_from_string(css, str) \
    gtk_css_provider_load_from_data(css, str, -1)
#endif

struct _WjzDialog {
    GtkWidget parent;

    /* UI 组件 */
    GtkWidget    *backdrop;        /* 半透明遮罩 */
    GtkWidget    *revealer;        /* 弹出动画容器 */
    GtkWidget    *card;            /* 主卡片 (圆角) */
    GtkWidget    *icon_img;        /* 图标 */
    GtkWidget    *title_lbl;       /* 标题 */
    GtkWidget    *body_lbl;        /* 正文 */
    GtkWidget    *button_box;      /* 按钮容器 */
    GtkWidget    *timeout_bar;     /* 超时进度条 */
    GtkWidget    *timeout_lbl;     /* 超时倒计时文字 */

    /* 状态 */
    gboolean      visible;
    guint         timeout_source;  /* 超时定时器 */
    guint         countdown_source;/* 倒计时更新 */
    int           remaining_secs;  /* 剩余秒数 */
    int           timeout_total;   /* 总超时秒数 */

    /* 当前配置 */
    WjzDialogOption *current_options;
    int              current_num_options;
    void           (*current_on_timeout)(gpointer);
    gpointer         current_timeout_data;
    int              default_button;
};

G_DEFINE_TYPE(WjzDialog, wjz_dialog, GTK_TYPE_WIDGET)

/* ── 前向声明 ── */
static void on_option_clicked(GtkButton *btn, gpointer d);
static void on_backdrop_click(GtkGestureClick *g, int n, double x, double y, gpointer d);
static gboolean on_timeout_tick(gpointer d);
static gboolean on_countdown_update(gpointer d);

/* ── 初始化 ── */
static void wjz_dialog_init(WjzDialog *self) {
    self->visible = FALSE;
    self->timeout_source = 0;
    self->countdown_source = 0;

    /* 半透明遮罩 */
    self->backdrop = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(self->backdrop, "dialog-backdrop");
    gtk_widget_set_vexpand(self->backdrop, TRUE);
    gtk_widget_set_hexpand(self->backdrop, TRUE);
    gtk_widget_set_visible(self->backdrop, FALSE);
    gtk_widget_set_parent(self->backdrop, GTK_WIDGET(self));

    /* 遮罩点击关闭 */
    GtkGestureClick *bd_click = GTK_GESTURE_CLICK(gtk_gesture_click_new());
    g_signal_connect(bd_click, "pressed", G_CALLBACK(on_backdrop_click), self);
    gtk_widget_add_controller(self->backdrop, GTK_EVENT_CONTROLLER(bd_click));

    /* Revealer — 从底部弹出 */
    self->revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(self->revealer),
        GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
    gtk_revealer_set_transition_duration(GTK_REVEALER(self->revealer), 350);
    gtk_widget_set_valign(self->revealer, GTK_ALIGN_END);
    gtk_widget_set_halign(self->revealer, GTK_ALIGN_CENTER);
    gtk_widget_set_parent(self->revealer, GTK_WIDGET(self));

    /* 主卡片容器 */
    self->card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(self->card, "dialog-card");
    gtk_widget_set_size_request(self->card, 360, -1);

    /* 图标 */
    self->icon_img = gtk_image_new_from_icon_name("dialog-information-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(self->icon_img), 40);
    gtk_widget_set_margin_top(self->icon_img, 20);
    gtk_widget_set_margin_bottom(self->icon_img, 8);
    gtk_widget_set_visible(self->icon_img, FALSE);
    gtk_box_append(GTK_BOX(self->card), self->icon_img);

    /* 标题 */
    self->title_lbl = gtk_label_new("");
    gtk_widget_add_css_class(self->title_lbl, "dialog-title");
    gtk_label_set_justify(GTK_LABEL(self->title_lbl), GTK_ALIGN_CENTER);
    gtk_label_set_wrap(GTK_LABEL(self->title_lbl), TRUE);
    gtk_widget_set_margin_start(self->title_lbl, 20);
    gtk_widget_set_margin_end(self->title_lbl, 20);
    gtk_widget_set_margin_bottom(self->title_lbl, 8);
    gtk_box_append(GTK_BOX(self->card), self->title_lbl);

    /* 正文 */
    self->body_lbl = gtk_label_new("");
    gtk_widget_add_css_class(self->body_lbl, "dialog-body");
    gtk_label_set_justify(GTK_LABEL(self->body_lbl), GTK_ALIGN_CENTER);
    gtk_label_set_wrap(GTK_LABEL(self->body_lbl), TRUE);
    gtk_label_set_lines(GTK_LABEL(self->body_lbl), 4);
    gtk_widget_set_margin_start(self->body_lbl, 20);
    gtk_widget_set_margin_end(self->body_lbl, 20);
    gtk_widget_set_margin_bottom(self->body_lbl, 16);
    gtk_widget_set_visible(self->body_lbl, FALSE);
    gtk_box_append(GTK_BOX(self->card), self->body_lbl);

    /* 按钮容器 */
    self->button_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_start(self->button_box, 16);
    gtk_widget_set_margin_end(self->button_box, 16);
    gtk_widget_set_margin_bottom(self->button_box, 8);
    gtk_box_append(GTK_BOX(self->card), self->button_box);

    /* 超时进度条 */
    self->timeout_bar = gtk_progress_bar_new();
    gtk_widget_add_css_class(self->timeout_bar, "dialog-timeout-bar");
    gtk_widget_set_visible(self->timeout_bar, FALSE);
    gtk_widget_set_margin_start(self->timeout_bar, 20);
    gtk_widget_set_margin_end(self->timeout_bar, 20);
    gtk_widget_set_margin_bottom(self->timeout_bar, 4);
    gtk_box_append(GTK_BOX(self->card), self->timeout_bar);

    /* 超时文字 */
    self->timeout_lbl = gtk_label_new("");
    gtk_widget_add_css_class(self->timeout_lbl, "dialog-timeout-label");
    gtk_widget_set_visible(self->timeout_lbl, FALSE);
    gtk_widget_set_margin_bottom(self->timeout_lbl, 12);
    gtk_box_append(GTK_BOX(self->card), self->timeout_lbl);

    /* 底部留白 */
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_bottom(spacer, 16);
    gtk_box_append(GTK_BOX(self->card), spacer);

    gtk_revealer_set_child(GTK_REVEALER(self->revealer), self->card);
}

/* ── 销毁 ── */
static void wjz_dialog_dispose(GObject *obj) {
    WjzDialog *self = WJZ_DIALOG(obj);

    if (self->timeout_source) {
        g_source_remove(self->timeout_source);
        self->timeout_source = 0;
    }
    if (self->countdown_source) {
        g_source_remove(self->countdown_source);
        self->countdown_source = 0;
    }

    if (self->backdrop) { gtk_widget_unparent(self->backdrop); self->backdrop = NULL; }
    if (self->revealer) { gtk_widget_unparent(self->revealer); self->revealer = NULL; }

    g_free(self->current_options);
    self->current_options = NULL;

    G_OBJECT_CLASS(wjz_dialog_parent_class)->dispose(obj);
}

static void wjz_dialog_class_init(WjzDialogClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = wjz_dialog_dispose;

    /* 添加 CSS */
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        /* 遮罩 */
        ".dialog-backdrop{background:alpha(black,0.55);}"
        /* 卡片 */
        ".dialog-card{background:alpha(#1e1e2a,0.98);"
        "border:1px solid alpha(white,0.1);"
        "border-radius:24px 24px 0 0;"
        "border-bottom:none;"
        "padding:0 0 4px 0;"
        "box-shadow:0 -4px 24px alpha(black,0.4);}"
        /* 标题 */
        ".dialog-title{font-size:17px;font-weight:700;color:#f0ece4;}"
        /* 正文 */
        ".dialog-body{font-size:13px;color:#a0a0b0;}"
        /* 通用按钮 */
        ".dialog-btn{background:transparent;border:none;"
        "border-radius:14px;padding:14px 16px;margin:2px 0;"
        "font-size:15px;font-weight:600;color:#e8e6e3;"
        "min-height:48px;}"
        ".dialog-btn:hover{background:alpha(white,0.06);}"
        ".dialog-btn:active{background:alpha(white,0.1);}"
        /* 确认按钮 */
        ".dialog-btn-confirm{background:alpha(#7eb8ff,0.18);color:#7eb8ff;"
        "border:1px solid alpha(#7eb8ff,0.25);}"
        ".dialog-btn-confirm:hover{background:alpha(#7eb8ff,0.28);}"
        /* 取消按钮 */
        ".dialog-btn-cancel{background:alpha(white,0.04);color:#a0a0b0;"
        "border:1px solid alpha(white,0.06);}"
        ".dialog-btn-cancel:hover{background:alpha(white,0.08);}"
        /* 破坏性按钮 */
        ".dialog-btn-destructive{background:alpha(#ff6b6b,0.15);color:#ff6b6b;"
        "border:1px solid alpha(#ff6b6b,0.2);}"
        ".dialog-btn-destructive:hover{background:alpha(#ff6b6b,0.25);}"
        /* 水平按钮容器 (2选项模式) */
        ".dialog-btn-row{spacing:12px;}"
        /* 水平按钮 */
        ".dialog-btn-h{background:transparent;border:none;"
        "border-radius:14px;padding:14px 16px;"
        "font-size:15px;font-weight:600;color:#e8e6e3;"
        "min-height:48px;min-width:140px;}"
        ".dialog-btn-h:hover{background:alpha(white,0.06);}"
        ".dialog-btn-h-confirm{background:alpha(#7eb8ff,0.18);color:#7eb8ff;"
        "border:1px solid alpha(#7eb8ff,0.25);}"
        ".dialog-btn-h-confirm:hover{background:alpha(#7eb8ff,0.28);}"
        ".dialog-btn-h-cancel{background:alpha(white,0.04);color:#a0a0b0;"
        "border:1px solid alpha(white,0.06);}"
        ".dialog-btn-h-cancel:hover{background:alpha(white,0.08);}"
        /* 分隔线 */
        ".dialog-sep{background:alpha(white,0.06);min-height:1px;max-height:1px;"
        "margin:0 16px;}"
        /* 超时进度条 */
        ".dialog-timeout-bar{min-height:3px;max-height:3px;}"
        ".dialog-timeout-bar trough{background:alpha(white,0.06);border-radius:1px;}"
        ".dialog-timeout-bar progress{background:#7eb8ff;border-radius:1px;}"
        /* 超时文字 */
        ".dialog-timeout-label{font-size:11px;color:#6a6a7a;}"
    );
    GdkDisplay *d = gdk_display_get_default();
    if (d) gtk_style_context_add_provider_for_display(d,
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 2);
    g_object_unref(css);
}

/* ── 创建 ── */
WjzDialog *wjz_dialog_new(void) {
    return g_object_new(WJZ_TYPE_DIALOG, NULL);
}

/* ── 清理按钮 ── */
static void clear_buttons(WjzDialog *self) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(self->button_box)) != NULL)
        gtk_box_remove(GTK_BOX(self->button_box), child);
}

/* ── 按钮点击回调 ── */
static void on_option_clicked(GtkButton *btn, gpointer d) {
    WjzDialog *self = WJZ_DIALOG(d);

    /* 获取按钮索引 */
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "option-index"));

    /* 取消超时 */
    if (self->timeout_source) {
        g_source_remove(self->timeout_source);
        self->timeout_source = 0;
    }
    if (self->countdown_source) {
        g_source_remove(self->countdown_source);
        self->countdown_source = 0;
    }

    /* 执行回调 */
    if (self->current_options && idx >= 0 && idx < self->current_num_options) {
        if (self->current_options[idx].callback)
            self->current_options[idx].callback(idx, self->current_options[idx].user_data);
    }

    /* 关闭 */
    wjz_dialog_close(self);
}

/* ── 遮罩点击 ── */
static void on_backdrop_click(GtkGestureClick *g, int n, double x, double y, gpointer d) {
    (void)g; (void)n; (void)x; (void)y;
    WjzDialog *self = WJZ_DIALOG(d);
    /* 遮罩点击等同于取消/第一个按钮 */
    if (self->current_options && self->current_num_options > 0) {
        if (self->timeout_source) { g_source_remove(self->timeout_source); self->timeout_source = 0; }
        if (self->countdown_source) { g_source_remove(self->countdown_source); self->countdown_source = 0; }

        if (self->current_options[0].callback)
            self->current_options[0].callback(0, self->current_options[0].user_data);
    }
    wjz_dialog_close(self);
}

/* ── 超时处理 ── */
static gboolean on_timeout_tick(gpointer d) {
    WjzDialog *self = WJZ_DIALOG(d);
    self->timeout_source = 0;

    /* 执行超时回调 */
    if (self->current_on_timeout)
        self->current_on_timeout(self->current_timeout_data);

    /* 自动选择默认按钮 */
    if (self->current_options && self->default_button >= 0
        && self->default_button < self->current_num_options) {
        if (self->current_options[self->default_button].callback)
            self->current_options[self->default_button].callback(
                self->default_button,
                self->current_options[self->default_button].user_data);
    }

    wjz_dialog_close(self);
    return G_SOURCE_REMOVE;
}

static gboolean on_countdown_update(gpointer d) {
    WjzDialog *self = WJZ_DIALOG(d);
    self->remaining_secs--;

    if (self->remaining_secs <= 0) {
        self->countdown_source = 0;
        return G_SOURCE_REMOVE;
    }

    /* 更新进度条 */
    double fraction = (double)self->remaining_secs / (double)self->timeout_total;
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(self->timeout_bar), fraction);

    /* 更新文字 */
    char buf[64];
    snprintf(buf, sizeof(buf), "%d 秒后自动恢复", self->remaining_secs);
    gtk_label_set_text(GTK_LABEL(self->timeout_lbl), buf);

    return G_SOURCE_CONTINUE;
}

/* ── 显示对话框 ── */
void wjz_dialog_show(WjzDialog *self, GtkWindow *parent, const WjzDialogConfig *config) {
    g_return_if_fail(WJZ_IS_DIALOG(self));
    g_return_if_fail(config != NULL);

    (void)parent;

    /* 如果正在显示，先关闭 */
    if (self->visible)
        wjz_dialog_close(self);

    /* 清理旧状态 */
    if (self->timeout_source) { g_source_remove(self->timeout_source); self->timeout_source = 0; }
    if (self->countdown_source) { g_source_remove(self->countdown_source); self->countdown_source = 0; }
    g_free(self->current_options);
    self->current_options = NULL;

    /* 设置内容 */
    if (config->icon_name && config->icon_name[0]) {
        gtk_image_set_from_icon_name(GTK_IMAGE(self->icon_img), config->icon_name);
        gtk_widget_set_visible(self->icon_img, TRUE);
    } else {
        gtk_widget_set_visible(self->icon_img, FALSE);
    }

    gtk_label_set_text(GTK_LABEL(self->title_lbl),
        config->title ? config->title : "");
    if (config->body && config->body[0]) {
        gtk_label_set_text(GTK_LABEL(self->body_lbl), config->body);
        gtk_widget_set_visible(self->body_lbl, TRUE);
    } else {
        gtk_widget_set_visible(self->body_lbl, FALSE);
    }

    /* 复制选项 */
    self->current_num_options = config->num_options;
    if (config->num_options > 0 && config->options) {
        self->current_options = g_memdup2(config->options,
            sizeof(WjzDialogOption) * config->num_options);
    }
    self->current_on_timeout = config->on_timeout;
    self->current_timeout_data = config->timeout_data;
    self->default_button = config->default_button;

    /* 清空旧按钮 */
    clear_buttons(self);

    /* 构建按钮布局 */
    if (config->num_options == 2 && !config->show_cancel) {
        /* ── 2选项模式: 水平排列 (左取消, 右确认) ── */
        GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        gtk_widget_add_css_class(hbox, "dialog-btn-row");
        gtk_widget_set_margin_start(hbox, 16);
        gtk_widget_set_margin_end(hbox, 16);
        gtk_widget_set_margin_bottom(hbox, 12);
        gtk_widget_set_halign(hbox, GTK_ALIGN_FILL);

        /* 左: 取消 */
        GtkWidget *left_btn = gtk_button_new_with_label(
            config->options[0].label ? config->options[0].label : "取消");
        gtk_widget_add_css_class(left_btn, "dialog-btn-h");
        gtk_widget_add_css_class(left_btn, "dialog-btn-h-cancel");
        gtk_widget_set_hexpand(left_btn, TRUE);
        g_object_set_data(G_OBJECT(left_btn), "option-index", GINT_TO_POINTER(0));
        g_signal_connect(left_btn, "clicked", G_CALLBACK(on_option_clicked), self);

        /* 右: 确认 */
        GtkWidget *right_btn = gtk_button_new_with_label(
            config->options[1].label ? config->options[1].label : "确认");
        gtk_widget_add_css_class(right_btn, "dialog-btn-h");
        gtk_widget_add_css_class(right_btn, "dialog-btn-h-confirm");
        gtk_widget_set_hexpand(right_btn, TRUE);
        g_object_set_data(G_OBJECT(right_btn), "option-index", GINT_TO_POINTER(1));
        g_signal_connect(right_btn, "clicked", G_CALLBACK(on_option_clicked), self);

        /* 如果有自定义样式类 */
        if (config->options[0].style_class)
            gtk_widget_add_css_class(left_btn, config->options[0].style_class);
        if (config->options[1].style_class)
            gtk_widget_add_css_class(right_btn, config->options[1].style_class);

        gtk_box_append(GTK_BOX(hbox), left_btn);
        gtk_box_append(GTK_BOX(hbox), right_btn);
        gtk_box_append(GTK_BOX(self->button_box), hbox);

    } else {
        /* ── 3+选项模式: 垂直列表，一行一个 ── */
        for (int i = 0; i < config->num_options; i++) {
            /* 分隔线 */
            if (i > 0) {
                GtkWidget *sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
                gtk_widget_add_css_class(sep, "dialog-sep");
                gtk_box_append(GTK_BOX(self->button_box), sep);
            }

            GtkWidget *btn = gtk_button_new_with_label(
                config->options[i].label ? config->options[i].label : "");
            gtk_widget_add_css_class(btn, "dialog-btn");
            gtk_widget_set_halign(btn, GTK_ALIGN_FILL);

            /* 根据位置/样式添加类 */
            if (config->options[i].style_class) {
                gtk_widget_add_css_class(btn, config->options[i].style_class);
            } else if (i == config->num_options - 1) {
                /* 最后一个默认为确认样式 */
                gtk_widget_add_css_class(btn, "dialog-btn-confirm");
            }

            g_object_set_data(G_OBJECT(btn), "option-index", GINT_TO_POINTER(i));
            g_signal_connect(btn, "clicked", G_CALLBACK(on_option_clicked), self);
            gtk_box_append(GTK_BOX(self->button_box), btn);
        }
    }

    /* 超时设置 */
    if (config->timeout_seconds > 0) {
        self->timeout_total = config->timeout_seconds;
        self->remaining_secs = config->timeout_seconds;

        /* 进度条 */
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(self->timeout_bar), 1.0);
        gtk_widget_set_visible(self->timeout_bar, TRUE);

        /* 倒计时文字 */
        char buf[64];
        snprintf(buf, sizeof(buf), "%d 秒后自动恢复", self->remaining_secs);
        gtk_label_set_text(GTK_LABEL(self->timeout_lbl), buf);
        gtk_widget_set_visible(self->timeout_lbl, TRUE);

        /* 启动定时器 */
        self->timeout_source = g_timeout_add_seconds(
            config->timeout_seconds, on_timeout_tick, self);
        self->countdown_source = g_timeout_add_seconds(1, on_countdown_update, self);
    } else {
        gtk_widget_set_visible(self->timeout_bar, FALSE);
        gtk_widget_set_visible(self->timeout_lbl, FALSE);
    }

    /* 显示动画 */
    gtk_widget_set_visible(self->backdrop, TRUE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(self->revealer), TRUE);
    self->visible = TRUE;
}

/* ── 关闭对话框 ── */
void wjz_dialog_close(WjzDialog *self) {
    g_return_if_fail(WJZ_IS_DIALOG(self));

    if (!self->visible) return;

    /* 停止超时 */
    if (self->timeout_source) {
        g_source_remove(self->timeout_source);
        self->timeout_source = 0;
    }
    if (self->countdown_source) {
        g_source_remove(self->countdown_source);
        self->countdown_source = 0;
    }

    /* 隐藏动画 */
    gtk_revealer_set_reveal_child(GTK_REVEALER(self->revealer), FALSE);
    gtk_widget_set_visible(self->backdrop, FALSE);
    self->visible = FALSE;
}

/* ── 查询状态 ── */
gboolean wjz_dialog_is_visible(WjzDialog *self) {
    g_return_val_if_fail(WJZ_IS_DIALOG(self), FALSE);
    return self->visible;
}
