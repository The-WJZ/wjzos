/*
 * WJZOS Shell — dialog.h
 *
 * 系统提示对话框组件
 * - 从底部弹出，圆角，淡化后方内容
 * - 3个以上选项：一行一个
 * - 2个选项：左边取消，右边确认
 * - 支持10秒超时自动恢复
 */

#ifndef WJZ_DIALOG_H
#define WJZ_DIALOG_H

#include <gtk/gtk.h>

#define WJZ_TYPE_DIALOG (wjz_dialog_get_type())
G_DECLARE_FINAL_TYPE(WjzDialog, wjz_dialog, WJZ, DIALOG, GtkWidget)

/* 对话框按钮选项 */
typedef struct {
    char    *label;         /* 按钮文字 */
    char    *style_class;   /* CSS 类名 (可选) */
    void   (*callback)(int button_index, gpointer user_data);
    gpointer user_data;
} WjzDialogOption;

/* 对话框配置 */
typedef struct {
    const char  *title;             /* 标题 */
    const char  *body;              /* 正文 (可选) */
    const char  *icon_name;         /* 图标 (可选) */
    WjzDialogOption *options;       /* 选项数组 */
    int          num_options;       /* 选项数量 */
    gboolean     show_cancel;       /* 是否显示取消按钮 (仅3+选项时) */
    int          timeout_seconds;   /* 超时秒数, 0=不超时 */
    int          default_button;    /* 超时后自动选择的按钮索引 */
    void       (*on_timeout)(gpointer user_data);  /* 超时回调 (可选) */
    gpointer     timeout_data;
} WjzDialogConfig;

/* 创建对话框 */
WjzDialog *wjz_dialog_new(void);

/* 显示对话框 */
void wjz_dialog_show(WjzDialog *self, GtkWindow *parent, const WjzDialogConfig *config);

/* 关闭对话框 */
void wjz_dialog_close(WjzDialog *self);

/* 获取是否正在显示 */
gboolean wjz_dialog_is_visible(WjzDialog *self);

#endif /* WJZ_DIALOG_H */
