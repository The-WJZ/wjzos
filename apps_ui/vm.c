/*
 * vm.c — WJZOS 虚拟机管理器 (美化版)
 * 虚拟机列表、创建、控制、资源监控
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.vm-window { background: @theme_bg_color; }
.vm-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.vm-desc { font-size: 14px; opacity: 0.6; padding: 0 16px 16px; }
.vm-stats { margin: 0 16px 16px; padding: 16px; background: @card_bg_color; border-radius: 16px; }
.vm-stat { text-align: center; }
.vm-stat-value { font-size: 24px; font-weight: 700; color: @accent_bg_color; }
.vm-stat-label { font-size: 12px; opacity: 0.6; margin-top: 2px; }
.vm-section { font-size: 13px; font-weight: 600; opacity: 0.5; padding: 20px 16px 6px; text-transform: uppercase; letter-spacing: 1px; }
.vm-card { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 16px; transition: box-shadow 0.2s; }
.vm-card:hover { box-shadow: 0 2px 12px rgba(0,0,0,0.1); }
.vm-card-header { margin-bottom: 12px; }
.vm-card-icon { font-size: 36px; min-width: 56px; min-height: 56px; border-radius: 14px; margin-right: 14px; display: flex; align-items: center; justify-content: center; }
.vm-card-name { font-size: 18px; font-weight: 700; }
.vm-card-os { font-size: 13px; opacity: 0.6; margin-top: 2px; }
.vm-status-badge { font-size: 11px; padding: 3px 10px; border-radius: 10px; font-weight: 600; }
.vm-status-running { background: alpha(#34C759, 0.15); color: #34C759; }
.vm-status-stopped { background: alpha(#8E8E93, 0.15); color: #8E8E93; }
.vm-status-paused { background: alpha(#FF9F0A, 0.15); color: #FF9F0A; }
.vm-status-saved { background: alpha(@accent_bg_color, 0.15); color: @accent_bg_color; }
.vm-resources { margin-top: 12px; padding-top: 12px; border-top: 1px solid alpha(@borders, 0.15); }
.vm-resource-row { padding: 4px 0; }
.vm-resource-label { font-size: 12px; opacity: 0.6; min-width: 60px; }
.vm-resource-bar { min-height: 6px; border-radius: 3px; background: alpha(@borders, 0.15); flex: 1; margin: 0 10px; }
.vm-resource-fill { min-height: 6px; border-radius: 3px; }
.vm-resource-fill-cpu { background: @accent_bg_color; }
.vm-resource-fill-mem { background: #FF9F0A; }
.vm-resource-fill-disk { background: #5856D6; }
.vm-resource-value { font-size: 12px; font-weight: 600; min-width: 48px; text-align: right; }
.vm-actions { margin-top: 12px; display: flex; gap: 8px; }
.vm-action-btn { padding: 8px 16px; border-radius: 10px; font-size: 13px; font-weight: 600; flex: 1; }
.vm-action-start { background: alpha(#34C759, 0.15); color: #34C759; }
.vm-action-start:hover { background: alpha(#34C759, 0.25); }
.vm-action-stop { background: alpha(#FF3B30, 0.15); color: #FF3B30; }
.vm-action-stop:hover { background: alpha(#FF3B30, 0.25); }
.vm-action-pause { background: alpha(#FF9F0A, 0.15); color: #FF9F0A; }
.vm-action-pause:hover { background: alpha(#FF9F0A, 0.25); }
.vm-action-settings { background: alpha(@borders, 0.15); }
.vm-action-settings:hover { background: alpha(@borders, 0.25); }
.vm-action-connect { background: @accent_bg_color; color: @accent_fg_color; }
.vm-action-connect:hover { opacity: 0.9; }
.vm-create-btn { margin: 16px; padding: 16px; border-radius: 16px; border: 2px dashed alpha(@borders, 0.3); text-align: center; }
.vm-create-btn:hover { border-color: @accent_bg_color; background: alpha(@accent_bg_color, 0.05); }
.vm-create-icon { font-size: 32px; margin-bottom: 8px; opacity: 0.5; }
.vm-create-text { font-size: 16px; font-weight: 600; color: @accent_bg_color; }
.vm-create-desc { font-size: 13px; opacity: 0.5; margin-top: 4px; }
.vm-snapshots { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.vm-snapshot { padding: 10px 0; border-bottom: 1px solid alpha(@borders, 0.1); }
.vm-snapshot:last-child { border-bottom: none; }
.vm-snapshot-name { font-size: 14px; font-weight: 600; }
.vm-snapshot-time { font-size: 12px; opacity: 0.5; }
.vm-quick { margin: 16px; }
.vm-quick-title { font-size: 18px; font-weight: 600; padding: 0 16px 12px; }
.vm-quick-card { padding: 16px; border-radius: 12px; margin: 4px 16px; background: @card_bg_color; display: flex; align-items: center; gap: 12px; }
.vm-quick-card:hover { background: alpha(@accent_bg_color, 0.08); }
.vm-quick-icon { font-size: 28px; min-width: 44px; min-height: 44px; border-radius: 12px; display: flex; align-items: center; justify-content: center; }
.vm-quick-name { font-size: 15px; font-weight: 600; }
.vm-quick-desc { font-size: 12px; opacity: 0.5; margin-top: 2px; }
"

/* ═══════════ 虚拟机数据 ═══════════ */

typedef enum { VM_RUNNING, VM_STOPPED, VM_PAUSED, VM_SAVED } VMStatus;

typedef struct {
    const char *icon;
    const char *name;
    const char *os;
    const char *icon_bg;
    VMStatus status;
    int cpu_pct;
    int mem_pct;
    int mem_total_gb;
    int mem_used_gb;
    int disk_total_gb;
    int disk_used_gb;
    int cpu_cores;
    const char *ip;
    const char *uptime;
} VMachine;

static VMachine vms[] = {
    {"🐧", "Ubuntu 24.04",  "Linux · QEMU/KVM",  "#E95420", VM_RUNNING, 23, 45, 8, 3, 50, 28, 4, "192.168.122.10", "3天 12小时"},
    {"🪟", "Windows 11",    "Windows · QEMU",     "#0078D4", VM_STOPPED, 0, 0, 16, 0, 100, 65, 8, NULL, NULL},
    {"🍎", "macOS Sonoma",  "macOS · QEMU",       "#000000", VM_PAUSED, 0, 32, 8, 2, 80, 45, 4, NULL, NULL},
    {"🐧", "Arch Linux",    "Linux · QEMU/KVM",   "#1793D1", VM_RUNNING, 8, 22, 4, 1, 30, 12, 2, "192.168.122.11", "1天 5小时"},
    {"🤖", "Android 14",    "Android · WayDroid",  "#3DDC84", VM_SAVED, 0, 0, 4, 0, 20, 15, 2, NULL, NULL},
    {"🐳", "Docker Host",   "Linux · Containerd",  "#2496ED", VM_RUNNING, 35, 68, 8, 5, 60, 42, 4, "192.168.122.12", "7天 2小时"},
};

/* ═══════════ 创建虚拟机行 ═══════════ */

static const char *status_text(VMStatus s) {
    switch (s) {
    case VM_RUNNING: return "运行中";
    case VM_STOPPED: return "已停止";
    case VM_PAUSED:  return "已暂停";
    case VM_SAVED:   return "已保存";
    default: return "未知";
    }
}

static const char *status_class(VMStatus s) {
    switch (s) {
    case VM_RUNNING: return "vm-status-running";
    case VM_STOPPED: return "vm-status-stopped";
    case VM_PAUSED:  return "vm-status-paused";
    case VM_SAVED:   return "vm-status-saved";
    default: return "";
    }
}

static GtkWidget *create_resource_bar(const char *label, int pct, const char *fill_class, const char *value) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(row, "vm-resource-row");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    GtkWidget *l = gtk_label_new(label);
    gtk_widget_add_css_class(l, "vm-resource-label");
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_box_append(GTK_BOX(row), l);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(bar, "vm-resource-bar");
    GtkWidget *fill = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(fill, "vm-resource-fill");
    gtk_widget_add_css_class(fill, fill_class);
    char css[128];
    snprintf(css, sizeof(css), "min-width: %d%%;", pct);
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(fill),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
    gtk_box_append(GTK_BOX(bar), fill);
    gtk_box_append(GTK_BOX(row), bar);

    GtkWidget *v = gtk_label_new(value);
    gtk_widget_add_css_class(v, "vm-resource-value");
    gtk_box_append(GTK_BOX(row), v);

    return row;
}

static GtkWidget *create_vm_card(const VMachine *vm) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "vm-card");

    /* 头部: 图标 + 名称 + 状态 */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(header, "vm-card-header");
    gtk_widget_set_valign(header, GTK_ALIGN_CENTER);

    /* 图标 */
    GtkWidget *icon_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(icon_box, "vm-card-icon");
    char icon_css[128];
    snprintf(icon_css, sizeof(icon_css), "background: alpha(%s, 0.12); color: %s;", vm->icon_bg, vm->icon_bg);
    GtkCssProvider *ip = gtk_css_provider_new();
    gtk_css_provider_load_from_data(ip, icon_css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(icon_box),
        GTK_STYLE_PROVIDER(ip), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(ip);
    gtk_box_append(GTK_BOX(icon_box), gtk_label_new(vm->icon));
    gtk_box_append(GTK_BOX(header), icon_box);

    /* 名称 */
    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    GtkWidget *name = gtk_label_new(vm->name);
    gtk_widget_add_css_class(name, "vm-card-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);
    GtkWidget *os = gtk_label_new(vm->os);
    gtk_widget_add_css_class(os, "vm-card-os");
    gtk_label_set_xalign(GTK_LABEL(os), 0);
    gtk_box_append(GTK_BOX(info), os);
    gtk_box_append(GTK_BOX(header), info);

    /* 状态徽章 */
    GtkWidget *badge = gtk_label_new(status_text(vm->status));
    gtk_widget_add_css_class(badge, "vm-status-badge");
    gtk_widget_add_css_class(badge, status_class(vm->status));
    gtk_widget_set_valign(badge, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(header), badge);

    gtk_box_append(GTK_BOX(card), header);

    /* 资源监控 (仅运行中/已暂停) */
    if (vm->status == VM_RUNNING || vm->status == VM_PAUSED) {
        GtkWidget *resources = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_add_css_class(resources, "vm-resources");

        char cpu_val[16], mem_val[16], disk_val[16];
        snprintf(cpu_val, sizeof(cpu_val), "%d%%", vm->cpu_pct);
        snprintf(mem_val, sizeof(mem_val), "%d/%d GB", vm->mem_used_gb, vm->mem_total_gb);
        snprintf(disk_val, sizeof(disk_val), "%d/%d GB", vm->disk_used_gb, vm->disk_total_gb);

        gtk_box_append(GTK_BOX(resources), create_resource_bar("CPU", vm->cpu_pct, "vm-resource-fill-cpu", cpu_val));
        gtk_box_append(GTK_BOX(resources), create_resource_bar("内存", vm->mem_pct, "vm-resource-fill-mem", mem_val));
        gtk_box_append(GTK_BOX(resources), create_resource_bar("磁盘", vm->disk_used_gb * 100 / vm->disk_total_gb, "vm-resource-fill-disk", disk_val));

        if (vm->ip) {
            GtkWidget *ip_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
            gtk_widget_add_css_class(ip_row, "vm-resource-row");
            GtkWidget *ip_label = gtk_label_new("IP");
            gtk_widget_add_css_class(ip_label, "vm-resource-label");
            gtk_label_set_xalign(GTK_LABEL(ip_label), 0);
            gtk_box_append(GTK_BOX(ip_row), ip_label);
            GtkWidget *ip_value = gtk_label_new(vm->ip);
            gtk_widget_add_css_class(ip_value, "vm-resource-value");
            gtk_label_set_xalign(GTK_LABEL(ip_value), 0);
            gtk_widget_set_hexpand(ip_value, TRUE);
            gtk_box_append(GTK_BOX(ip_row), ip_value);
            char uptime[64];
            snprintf(uptime, sizeof(uptime), "⏱ %s", vm->uptime);
            GtkWidget *uptime_label = gtk_label_new(uptime);
            gtk_widget_add_css_class(uptime_label, "vm-resource-label");
            gtk_label_set_xalign(GTK_LABEL(uptime_label), 1.0);
            gtk_box_append(GTK_BOX(ip_row), uptime_label);
            gtk_box_append(GTK_BOX(resources), ip_row);
        }

        gtk_box_append(GTK_BOX(card), resources);
    }

    /* 操作按钮 */
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(actions, "vm-actions");

    if (vm->status == VM_RUNNING) {
        GtkWidget *connect = gtk_button_new_with_label("🖥 连接");
        gtk_widget_add_css_class(connect, "vm-action-btn vm-action-connect");
        gtk_box_append(GTK_BOX(actions), connect);

        GtkWidget *pause = gtk_button_new_with_label("⏸ 暂停");
        gtk_widget_add_css_class(pause, "vm-action-btn vm-action-pause");
        gtk_box_append(GTK_BOX(actions), pause);

        GtkWidget *stop = gtk_button_new_with_label("⏹ 停止");
        gtk_widget_add_css_class(stop, "vm-action-btn vm-action-stop");
        gtk_box_append(GTK_BOX(actions), stop);
    } else if (vm->status == VM_PAUSED) {
        GtkWidget *resume = gtk_button_new_with_label("▶ 恢复");
        gtk_widget_add_css_class(resume, "vm-action-btn vm-action-start");
        gtk_box_append(GTK_BOX(actions), resume);

        GtkWidget *stop = gtk_button_new_with_label("⏹ 停止");
        gtk_widget_add_css_class(stop, "vm-action-btn vm-action-stop");
        gtk_box_append(GTK_BOX(actions), stop);
    } else {
        GtkWidget *start = gtk_button_new_with_label("▶ 启动");
        gtk_widget_add_css_class(start, "vm-action-btn vm-action-start");
        gtk_box_append(GTK_BOX(actions), start);
    }

    GtkWidget *settings = gtk_button_new_with_label("⚙");
    gtk_widget_add_css_class(settings, "vm-action-btn vm-action-settings");
    gtk_box_append(GTK_BOX(actions), settings);

    gtk_box_append(GTK_BOX(card), actions);

    return card;
}

/* ═══════════ 快速操作 ═══════════ */

static GtkWidget *create_quick_card(const char *icon, const char *icon_bg, const char *name, const char *desc) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(card, "vm-quick-card");
    gtk_widget_set_valign(card, GTK_ALIGN_CENTER);

    GtkWidget *icon_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(icon_box, "vm-quick-icon");
    char css[128];
    snprintf(css, sizeof(css), "background: alpha(%s, 0.12); color: %s;", icon_bg, icon_bg);
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(icon_box),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
    gtk_box_append(GTK_BOX(icon_box), gtk_label_new(icon));
    gtk_box_append(GTK_BOX(card), icon_box);

    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    GtkWidget *n = gtk_label_new(name);
    gtk_widget_add_css_class(n, "vm-quick-name");
    gtk_label_set_xalign(GTK_LABEL(n), 0);
    gtk_box_append(GTK_BOX(info), n);
    GtkWidget *d = gtk_label_new(desc);
    gtk_widget_add_css_class(d, "vm-quick-desc");
    gtk_label_set_xalign(GTK_LABEL(d), 0);
    gtk_box_append(GTK_BOX(info), d);
    gtk_box_append(GTK_BOX(card), info);

    GtkWidget *arrow = gtk_label_new("›");
    gtk_widget_set_opacity(arrow, 0.3);
    gtk_box_append(GTK_BOX(card), arrow);

    return card;
}

/* ═══════════ 快照列表 ═══════════ */

typedef struct { const char *name; const char *time; } Snapshot;

static Snapshot snapshots[] = {
    {"初始安装", "2026-06-15 10:00"},
    {"开发环境配置完成", "2026-06-20 14:30"},
    {"系统更新前", "2026-07-08 09:00"},
    {"稳定版", "2026-07-10 12:00"},
};

/* ═══════════ 主函数 ═══════════ */

int main(int argc, char *argv[]) {
    adw_init();

    /* CSS */
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    /* 窗口 */
    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "虚拟机");
    gtk_window_set_default_size(GTK_WINDOW(win), 420, 800);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "vm-window");

    /* ═══ 标题 ═══ */
    GtkWidget *header = gtk_label_new("虚拟机");
    gtk_widget_add_css_class(header, "vm-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    GtkWidget *desc = gtk_label_new("管理 QEMU/KVM 虚拟机、WayDroid 容器");
    gtk_widget_add_css_class(desc, "vm-desc");
    gtk_label_set_xalign(GTK_LABEL(desc), 0);
    gtk_label_set_wrap(GTK_LABEL(desc), TRUE);
    gtk_box_append(GTK_BOX(vbox), desc);

    /* ═══ 统计卡片 ═══ */
    int running = 0, total = sizeof(vms)/sizeof(vms[0]);
    for (int i = 0; i < total; i++) if (vms[i].status == VM_RUNNING) running++;

    GtkWidget *stats = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(stats, "vm-stats");
    gtk_widget_set_homogeneous(stats, TRUE);

    struct { const char *value; const char *label; } stat_items[] = {
        {NULL, "运行中"}, {NULL, "已停止"}, {NULL, "总计"}, {"32 GB", "总内存"},
    };
    char val_bufs[4][8];
    snprintf(val_bufs[0], 8, "%d", running);
    snprintf(val_bufs[1], 8, "%d", total - running);
    snprintf(val_bufs[2], 8, "%d", total);
    stat_items[0].value = val_bufs[0];
    stat_items[1].value = val_bufs[1];
    stat_items[2].value = val_bufs[2];

    for (int i = 0; i < 4; i++) {
        GtkWidget *stat = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_add_css_class(stat, "vm-stat");
        GtkWidget *val = gtk_label_new(stat_items[i].value);
        gtk_widget_add_css_class(val, "vm-stat-value");
        gtk_box_append(GTK_BOX(stat), val);
        GtkWidget *lab = gtk_label_new(stat_items[i].label);
        gtk_widget_add_css_class(lab, "vm-stat-label");
        gtk_box_append(GTK_BOX(stat), lab);
        gtk_box_append(GTK_BOX(stats), stat);
    }
    gtk_box_append(GTK_BOX(vbox), stats);

    /* ═══ 快速操作 ═══ */
    GtkWidget *quick_title = gtk_label_new("快速操作");
    gtk_widget_add_css_class(quick_title, "vm-quick-title");
    gtk_label_set_xalign(GTK_LABEL(quick_title), 0);
    gtk_box_append(GTK_BOX(vbox), quick_title);

    gtk_box_append(GTK_BOX(vbox), create_quick_card("🆕", "#34C759", "创建新虚拟机", "从 ISO 镜像或模板创建"));
    gtk_box_append(GTK_BOX(vbox), create_quick_card("📥", "#007AFF", "导入虚拟机", "导入 OVA/OVF/QCOW2 文件"));
    gtk_box_append(GTK_BOX(vbox), create_quick_card("📦", "#FF9F0A", "模板库", "预配置的系统模板"));
    gtk_box_append(GTK_BOX(vbox), create_quick_card("🔧", "#8E8E93", "全局设置", "网络、存储、性能配置"));

    /* ═══ 虚拟机列表 ═══ */
    GtkWidget *vm_section = gtk_label_new("我的虚拟机");
    gtk_widget_add_css_class(vm_section, "vm-section");
    gtk_label_set_xalign(GTK_LABEL(vm_section), 0);
    gtk_box_append(GTK_BOX(vbox), vm_section);

    for (int i = 0; i < total; i++)
        gtk_box_append(GTK_BOX(vbox), create_vm_card(&vms[i]));

    /* ═══ 创建新虚拟机 ═══ */
    GtkWidget *create = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(create, "vm-create-btn");
    gtk_box_append(GTK_BOX(create), gtk_label_new("➕"));
    GtkWidget *create_icon = gtk_widget_get_last_child(create);
    gtk_widget_add_css_class(create_icon, "vm-create-icon");
    gtk_box_append(GTK_BOX(create), gtk_label_new("创建新虚拟机"));
    GtkWidget *create_text = gtk_widget_get_last_child(create);
    gtk_widget_add_css_class(create_text, "vm-create-text");
    gtk_box_append(GTK_BOX(create), gtk_label_new("从 ISO 镜像、模板或现有磁盘创建"));
    GtkWidget *create_desc = gtk_widget_get_last_child(create);
    gtk_widget_add_css_class(create_desc, "vm-create-desc");
    gtk_box_append(GTK_BOX(vbox), create);

    /* ═══ Ubuntu 24.04 快照 ═══ */
    GtkWidget *snap_title = gtk_label_new("Ubuntu 24.04 快照");
    gtk_widget_add_css_class(snap_title, "vm-section");
    gtk_label_set_xalign(GTK_LABEL(snap_title), 0);
    gtk_box_append(GTK_BOX(vbox), snap_title);

    GtkWidget *snapshots_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(snapshots_card, "vm-snapshots");

    for (int i = 0; i < 4; i++) {
        GtkWidget *snap = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(snap, "vm-snapshot");

        GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(info, TRUE);
        GtkWidget *name = gtk_label_new(snapshots[i].name);
        gtk_widget_add_css_class(name, "vm-snapshot-name");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_box_append(GTK_BOX(info), name);
        GtkWidget *time = gtk_label_new(snapshots[i].time);
        gtk_widget_add_css_class(time, "vm-snapshot-time");
        gtk_label_set_xalign(GTK_LABEL(time), 0);
        gtk_box_append(GTK_BOX(info), time);
        gtk_box_append(GTK_BOX(snap), info);

        /* 恢复按钮 */
        GtkWidget *restore = gtk_button_new_with_label("恢复");
        gtk_widget_set_valign(restore, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(snap), restore);

        gtk_box_append(GTK_BOX(snapshots_card), snap);
    }
    gtk_box_append(GTK_BOX(vbox), snapshots_card);

    /* ═══ 底部间距 ═══ */
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_size_request(spacer, -1, 32);
    gtk_box_append(GTK_BOX(vbox), spacer);

    /* ═══ 组装 ═══ */
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));

    return 0;
}
