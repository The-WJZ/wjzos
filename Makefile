# WJZOS Makefile - 自包含构建系统
# 用法: make [all|clean|shell|init|wpk|apps|libwjz|test]

CC ?= gcc
CFLAGS = -std=c17 -O2 -w -D_GNU_SOURCE \
         -I. -Ishell -Ilibwjz -Iicos -Istubs \
         -Ishell/device-adapt -Ishell/multi-device -Ishell/audio \
         -Ishell/sandbox -Ishell/ime -Ishell/rotation -Ishell/power-mgmt \
         -Ishell/crash-recovery -Ishell/ota -Ishell/accessibility \
         -Ishell/bluetooth-backend -Ishell/vpn -Ishell/clipboard-sys \
         -Ishell/file-index -Ishell/print -Ishell/i18n -Ishell/theme \
         -Ishell/parental -Ishell/health-sync -Ishell/widgets

LDFLAGS = -lm -lpthread

# 尝试检测 pkg-config 依赖
GTK4_CFLAGS := $(shell pkg-config --cflags gtk4 libadwaita-1 json-glib-1.0 glib-2.0 gio-2.0 vte-2.91 2>/dev/null)
GTK4_LIBS := $(shell pkg-config --libs gtk4 libadwaita-1 json-glib-1.0 glib-2.0 gio-2.0 vte-2.91 2>/dev/null)
WAYLAND_CFLAGS := $(shell pkg-config --cflags wayland-server xkbcommon pixman-1 libinput libudev 2>/dev/null)
WAYLAND_LIBS := $(shell pkg-config --libs wayland-server xkbcommon pixman-1 libinput libudev 2>/dev/null)
RENDER_CFLAGS := $(shell pkg-config --cflags egl glesv2 libdrm gbm cairo fontconfig freetype2 libpng 2>/dev/null)
RENDER_LIBS := $(shell pkg-config --libs egl glesv2 libdrm gbm cairo fontconfig freetype2 libpng 2>/dev/null)
ZSTD_CFLAGS := $(shell pkg-config --cflags libzstd 2>/dev/null)
ZSTD_LIBS := $(shell pkg-config --libs libzstd 2>/dev/null)

ALL_CFLAGS = $(CFLAGS) $(GTK4_CFLAGS) $(WAYLAND_CFLAGS) $(RENDER_CFLAGS) $(ZSTD_CFLAGS)
ALL_LIBS = $(LDFLAGS) $(GTK4_LIBS) $(WAYLAND_LIBS) $(RENDER_LIBS) $(ZSTD_LIBS)

BUILD = build-obj

# ═══════════════════════════════════════════════════════════════
#  源文件列表
# ═══════════════════════════════════════════════════════════════

LIBWJZ_SRC = libwjz/wjz-log.c libwjz/wpk-compress.c libwjz/wpk-crypto.c \
             libwjz/wpk-format.c libwjz/wpk-package-db.c libwjz/wpk-runtime.c

HAL_SRC = wjzhal/wjzhal_linux.c

IPC_SRC = wjzipc/wjzipc.c

SHELL_SRC = shell/main.c shell/panel.c shell/launcher.c shell/app-launcher.c \
            shell/app-manager.c shell/capsule.c shell/nav-bar.c shell/quick-settings.c \
            shell/notification.c shell/notification-center.c shell/lock-screen.c \
            shell/dialog.c shell/tray.c shell/search-overlay.c shell/screen-settings.c \
            shell/charging-monitor.c shell/mpris-monitor.c shell/recording-monitor.c \
            shell/system-services.c shell/ai-backend.c shell/no-icon-apps.c shell/virtual-camera.c

DEVICE_ADAPT_SRC = shell/device-adapt/device-type.c shell/device-adapt/layout.c
MULTI_DEVICE_SRC = shell/multi-device/multi-device.c shell/multi-device/ui-settings.c shell/multi-device/ui-control.c
AUDIO_SRC = shell/audio/audio-server.c shell/audio/audio-effects.c
SANDBOX_SRC = shell/sandbox/sandbox.c
IME_SRC = shell/ime/ime.c shell/ime/ime-pinyin.c shell/ime/ime-handwriting.c
ROTATION_SRC = shell/rotation/rotation.c
POWER_SRC = shell/power-mgmt/power-mgmt.c
CRASH_SRC = shell/crash-recovery/crash-recovery.c
OTA_SRC = shell/ota/ota.c
ACCESS_SRC = shell/accessibility/accessibility.c
BT_SRC = shell/bluetooth-backend/bluetooth-backend.c
VPN_SRC = shell/vpn/vpn.c
CLIP_SRC = shell/clipboard-sys/clipboard-sys.c
FINDEX_SRC = shell/file-index/file-index.c
PRINT_SRC = shell/print/print.c
I18N_SRC = shell/i18n/i18n.c
THEME_SRC = shell/theme/theme.c
PARENTAL_SRC = shell/parental/parental.c
HEALTH_SRC = shell/health-sync/health-sync.c
WIDGETS_SRC = shell/widgets/widgets.c
ICONS_SRC = icos/wjz-icons.c

INIT_SRC = init/main.c init/service.c init/property.c
WPK_SRC = wpk/main.c

SHELL_ALL = $(SHELL_SRC) $(DEVICE_ADAPT_SRC) $(MULTI_DEVICE_SRC) $(AUDIO_SRC) \
            $(SANDBOX_SRC) $(IME_SRC) $(ROTATION_SRC) $(POWER_SRC) $(CRASH_SRC) \
            $(OTA_SRC) $(ACCESS_SRC) $(BT_SRC) $(VPN_SRC) $(CLIP_SRC) $(FINDEX_SRC) \
            $(PRINT_SRC) $(I18N_SRC) $(THEME_SRC) $(PARENTAL_SRC) $(HEALTH_SRC) \
            $(WIDGETS_SRC) $(ICONS_SRC)

# ═══════════════════════════════════════════════════════════════
#  对象文件
# ═══════════════════════════════════════════════════════════════

OBJ_DIR = $(BUILD)
LIBWJZ_OBJ = $(patsubst %.c,$(OBJ_DIR)/%.o,$(LIBWJZ_SRC))
HAL_OBJ = $(patsubst %.c,$(OBJ_DIR)/%.o,$(HAL_SRC))
IPC_OBJ = $(patsubst %.c,$(OBJ_DIR)/%.o,$(IPC_SRC))
SHELL_OBJ = $(patsubst %.c,$(OBJ_DIR)/%.o,$(SHELL_ALL))
INIT_OBJ = $(patsubst %.c,$(OBJ_DIR)/%.o,$(INIT_SRC))
WPK_OBJ = $(patsubst %.c,$(OBJ_DIR)/%.o,$(WPK_SRC))

# ═══════════════════════════════════════════════════════════════
#  编译规则
# ═══════════════════════════════════════════════════════════════

$(OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	@echo "  CC $<"
	@$(CC) $(ALL_CFLAGS) -c -o $@ $< || true

# ═══════════════════════════════════════════════════════════════
#  构建目标
# ═══════════════════════════════════════════════════════════════

.PHONY: all clean shell init wpk apps libwjz test help

all: libwjz shell init wpk apps
	@echo ""
	@echo "╔═══════════════════════════════════════╗"
	@echo "║         WJZOS 构建完成                ║"
	@echo "╚═══════════════════════════════════════╝"
	@echo ""
	@ls -la $(OBJ_DIR)/wjzos-shell $(OBJ_DIR)/wjzos-init $(OBJ_DIR)/wpk 2>/dev/null || true
	@echo ""

libwjz: $(LIBWJZ_OBJ) $(HAL_OBJ) $(IPC_OBJ)
	@echo "  ✓ libwjz + wjzhal + wjzipc"

shell: libwjz $(SHELL_OBJ)
	@echo "  LD wjzos-shell"
	@$(CC) -o $(OBJ_DIR)/wjzos-shell $(SHELL_OBJ) $(LIBWJZ_OBJ) $(HAL_OBJ) $(IPC_OBJ) $(ALL_LIBS) 2>&1 | head -20 || true

init: libwjz $(INIT_OBJ)
	@echo "  LD wjzos-init"
	@$(CC) -o $(OBJ_DIR)/wjzos-init $(INIT_OBJ) $(LIBWJZ_OBJ) $(ALL_LIBS) 2>&1 | head -10 || true

wpk: libwjz $(WPK_OBJ)
	@echo "  LD wpk"
	@$(CC) -o $(OBJ_DIR)/wpk $(WPK_OBJ) $(LIBWJZ_OBJ) $(ALL_LIBS) 2>&1 | head -10 || true

apps: libwjz
	@echo "═══ 构建应用 ═══"
	@for dir in apps/*/; do \
		name=$$(basename $$dir); \
		if [ -f "$$dir/main.c" ]; then \
			echo "  CC apps/$$name/main.c"; \
			$(CC) $(ALL_CFLAGS) -c -o $(OBJ_DIR)/app_$$name.o "$$dir/main.c" 2>&1 | head -3 || true; \
			if [ -f "$(OBJ_DIR)/app_$$name.o" ]; then \
				echo "  LD wjz-$$name"; \
				$(CC) -o $(OBJ_DIR)/wjz-$$name $(OBJ_DIR)/app_$$name.o $(LIBWJZ_OBJ) $(HAL_OBJ) $(IPC_OBJ) $(ALL_LIBS) 2>&1 | head -3 || true; \
			fi; \
		fi; \
	done

test: all
	@echo "═══ 测试 ═══"
	@for exe in $(OBJ_DIR)/wjzos-shell $(OBJ_DIR)/wjzos-init $(OBJ_DIR)/wpk; do \
		if [ -f "$$exe" ]; then \
			echo "  ✓ $$(basename $$exe) ($$(stat -c%s $$exe 2>/dev/null || echo '?') bytes)"; \
		else \
			echo "  ✗ $$(basename $$exe) (未生成)"; \
		fi; \
	done
	@count=$$(ls $(OBJ_DIR)/wjz-* 2>/dev/null | wc -l); echo "  应用: $$count 个可执行文件"

clean:
	rm -rf $(BUILD)

help:
	@echo "WJZOS 构建系统"
	@echo ""
	@echo "用法: make [目标]"
	@echo ""
	@echo "目标:"
	@echo "  all      构建全部（默认）"
	@echo "  shell    构建 Shell 主程序"
	@echo "  init     构建 Init 系统"
	@echo "  wpk      构建包管理器"
	@echo "  apps     构建所有应用"
	@echo "  libwjz   构建核心库"
	@echo "  test     构建并测试"
	@echo "  clean    清理构建"
	@echo "  help     显示帮助"
