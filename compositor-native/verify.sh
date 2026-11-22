#!/bin/bash
# WJZOS Native Compositor — verify.sh
# 验证所有模块的完整性
#
# 检查:
#   1. 文件完整性
#   2. 头文件依赖
#   3. 符号引用
#   4. 协议实现

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PASS=0
FAIL=0

check() {
    if eval "$2" >/dev/null 2>&1; then
        echo "  ✅ $1"
        PASS=$((PASS + 1))
    else
        echo "  ❌ $1"
        FAIL=$((FAIL + 1))
    fi
    return 0
}

echo "═══════════════════════════════════════════════"
echo "  WJZOS Native Compositor — 验证报告"
echo "═══════════════════════════════════════════════"
echo ""

# ── 1. 文件完整性 ──
echo "📁 文件完整性"
check "compositor.h 存在" "test -f $SCRIPT_DIR/compositor.h"
check "main.c 存在" "test -f $SCRIPT_DIR/main.c"
check "drm/drm.c 存在" "test -f $SCRIPT_DIR/drm/drm.c"
check "drm/gbm.c 存在" "test -f $SCRIPT_DIR/drm/gbm.c"
check "render/egl.c 存在" "test -f $SCRIPT_DIR/render/egl.c"
check "render/animation.c 存在" "test -f $SCRIPT_DIR/render/animation.c"
check "input/input.c 存在" "test -f $SCRIPT_DIR/input/input.c"
check "input/seat.c 存在" "test -f $SCRIPT_DIR/input/seat.c"
check "input/gesture.c 存在" "test -f $SCRIPT_DIR/input/gesture.c"
check "protocol/xdg_shell.c 存在" "test -f $SCRIPT_DIR/protocol/xdg_shell.c"
check "protocol/xdg_toplevel.c 存在" "test -f $SCRIPT_DIR/protocol/xdg_toplevel.c"
check "protocol/surface.c 存在" "test -f $SCRIPT_DIR/protocol/surface.c"
check "protocol/layer_shell.c 存在" "test -f $SCRIPT_DIR/protocol/layer_shell.c"
check "wm/window_manager.c 存在" "test -f $SCRIPT_DIR/wm/window_manager.c"
check "meson.build 存在" "test -f $SCRIPT_DIR/meson.build"
check "test/test-client.c 存在" "test -f $SCRIPT_DIR/test/test-client.c"
check "test.sh 存在" "test -f $SCRIPT_DIR/test.sh"
check "Dockerfile 存在" "test -f $SCRIPT_DIR/Dockerfile"
echo ""

# ── 2. 代码行数 ──
echo "📊 代码统计"
TOTAL=0
for f in $(find "$SCRIPT_DIR" -name "*.c" -o -name "*.h" | sort); do
    LINES=$(wc -l < "$f")
    TOTAL=$((TOTAL + LINES))
done
check "总行数 > 4000" "[ $TOTAL -gt 4000 ]"
echo "  总计: $TOTAL 行 C 代码"
echo ""

# ── 3. 关键符号检查 ──
echo "🔍 关键符号"
check "DRM 函数 (drmModeGetResources)" "grep -q drmModeGetResources $SCRIPT_DIR/drm/drm.c"
check "GBM 函数 (gbm_surface_create)" "grep -q gbm_surface_create $SCRIPT_DIR/drm/gbm.c"
check "EGL 函数 (eglCreateContext)" "grep -q eglCreateContext $SCRIPT_DIR/render/egl.c"
check "GLES2 函数 (glTexImage2D)" "grep -q glTexImage2D $SCRIPT_DIR/render/egl.c"
check "libinput 函数 (libinput_dispatch)" "grep -q libinput_dispatch $SCRIPT_DIR/input/input.c"
check "Wayland 函数 (wl_display_create)" "grep -q wl_display_create $SCRIPT_DIR/main.c"
check "xdg_wm_base 全局" "grep -q xdg_wm_base $SCRIPT_DIR/protocol/xdg_shell.c"
check "wl_keyboard.send_key" "grep -q wl_keyboard_send_key $SCRIPT_DIR/input/seat.c"
check "wl_touch.send_down" "grep -q wl_touch_send_down $SCRIPT_DIR/input/seat.c"
check "wl_pointer.send_motion" "grep -q wl_pointer_send_motion $SCRIPT_DIR/input/seat.c"
echo ""

# ── 4. 协议实现检查 ──
echo "📋 协议实现"
check "wl_compositor 接口" "grep -q wl_compositor_interface $SCRIPT_DIR/protocol/xdg_shell.c"
check "wl_shm 接口" "grep -q wl_shm_interface $SCRIPT_DIR/protocol/xdg_shell.c"
check "wl_surface 接口" "grep -q wl_surface_interface $SCRIPT_DIR/protocol/surface.c"
check "xdg_wm_base 接口" "grep -q xdg_wm_base_interface $SCRIPT_DIR/protocol/xdg_shell.c"
check "xdg_toplevel 接口" "grep -q xdg_toplevel_interface $SCRIPT_DIR/protocol/xdg_toplevel.c"
check "wl_seat 接口" "grep -q wl_seat_interface $SCRIPT_DIR/protocol/xdg_shell.c"
check "wl_keyboard 接口" "grep -q wl_keyboard_interface $SCRIPT_DIR/protocol/xdg_shell.c"
check "wl_touch 事件转发" "grep -q wl_touch_send_down $SCRIPT_DIR/input/seat.c"
check "wl_pointer 事件转发" "grep -q wl_pointer_send_motion $SCRIPT_DIR/input/seat.c"
check "wl_callback 接口" "grep -q wl_callback_interface $SCRIPT_DIR/protocol/surface.c"
check "zwlr_layer_shell 接口" "grep -q zwlr_layer_shell_v1_interface $SCRIPT_DIR/protocol/layer_shell.c"
echo ""

# ── 5. Surface 状态机检查 ──
echo "🔄 Surface 状态机"
check "pending state 结构" "grep -q wjz_pending_state $SCRIPT_DIR/protocol/surface.c"
check "surface_attach 实现" "grep -q surface_attach $SCRIPT_DIR/protocol/surface.c"
check "surface_damage 实现" "grep -q surface_damage $SCRIPT_DIR/protocol/surface.c"
check "surface_commit 实现" "grep -q surface_commit $SCRIPT_DIR/protocol/surface.c"
check "surface_frame 实现" "grep -q surface_frame $SCRIPT_DIR/protocol/surface.c"
check "buffer release 发送" "grep -q wl_buffer_send_release $SCRIPT_DIR/protocol/surface.c"
check "frame callback 发送" "grep -q wl_callback_send_done $SCRIPT_DIR/protocol/surface.c"
check "configure serial 管理" "grep -q xdg_configure_store $SCRIPT_DIR/protocol/surface.c"
echo ""

# ── 6. 动画系统检查 ──
echo "🎬 动画系统"
check "缓动函数 (ease_out_cubic)" "grep -q ease_out_cubic $SCRIPT_DIR/render/animation.c"
check "缓动函数 (ease_in_cubic)" "grep -q ease_in_cubic $SCRIPT_DIR/render/animation.c"
check "缓动函数 (ease_out_elastic)" "grep -q ease_out_elastic $SCRIPT_DIR/render/animation.c"
check "缓动函数 (ease_out_bounce)" "grep -q ease_out_bounce $SCRIPT_DIR/render/animation.c"
check "打开动画" "grep -q wjz_anim_open $SCRIPT_DIR/render/animation.c"
check "关闭动画" "grep -q wjz_anim_close $SCRIPT_DIR/render/animation.c"
check "切换动画" "grep -q wjz_anim_switch_to $SCRIPT_DIR/render/animation.c"
check "最小化动画" "grep -q wjz_anim_minimize $SCRIPT_DIR/render/animation.c"
echo ""

# ── 7. 手势系统检查 ──
echo "👆 手势系统"
check "边缘滑动" "grep -q GESTURE_EDGE_LEFT $SCRIPT_DIR/input/gesture.c"
check "捏合缩放" "grep -q GESTURE_PINCH $SCRIPT_DIR/input/gesture.c"
check "长按检测" "grep -q GESTURE_LONG_PRESS $SCRIPT_DIR/input/gesture.c"
check "双击检测" "grep -q GESTURE_DOUBLE_TAP $SCRIPT_DIR/input/gesture.c"
check "惯性滚动" "grep -q GESTURE_FLING $SCRIPT_DIR/input/gesture.c"
check "速度计算" "grep -q velocity $SCRIPT_DIR/input/gesture.c"
echo ""

# ── 总结 ──
echo "═══════════════════════════════════════════════"
echo "  结果: $PASS 通过, $FAIL 失败"
echo "═══════════════════════════════════════════════"

if [ $FAIL -gt 0 ]; then
    exit 1
fi
