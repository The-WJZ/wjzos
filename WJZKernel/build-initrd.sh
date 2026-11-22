#!/bin/bash
# build-initrd.sh — 构建 WJZOS 内核 initrd
#
# initrd 包含:
# - /sbin/wjz-init (PID 1)
# - /sbin/wjz-shell (桌面 Shell)
# - /sbin/wjz-compositor (合成器)
# - 基础配置文件
#
# 用法: ./build-initrd.sh [output_path]

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/../build"
INITRD_DIR="${BUILD_DIR}/initrd"
OUTPUT="${1:-${BUILD_DIR}/initrd.img}"

echo "╔═══════════════════════════════════╗"
echo "║    WJZOS initrd 构建              ║"
echo "╚═══════════════════════════════════╝"

# 清理并创建目录
rm -rf "${INITRD_DIR}"
mkdir -p "${INITRD_DIR}"/{sbin,bin,lib,etc,proc,sys,dev,tmp,var,opt}

# 复制编译产物
echo "[1/5] 复制系统二进制..."
if [ -d "${BUILD_DIR}/init" ]; then
    cp -f "${BUILD_DIR}"/init/wjz-init "${INITRD_DIR}/sbin/" 2>/dev/null || true
fi
if [ -d "${BUILD_DIR}/shell" ]; then
    cp -f "${BUILD_DIR}"/shell/wjz-shell "${INITRD_DIR}/sbin/" 2>/dev/null || true
fi
if [ -d "${BUILD_DIR}/compositor-native" ]; then
    cp -f "${BUILD_DIR}"/compositor-native/wjzos-compositor "${INITRD_DIR}/sbin/" 2>/dev/null || true
fi

# 复制应用
echo "[2/5] 复制应用..."
if [ -d "${BUILD_DIR}/apps" ]; then
    mkdir -p "${INITRD_DIR}/opt/wjzos/apps"
    for app_dir in "${BUILD_DIR}"/apps/*/; do
        app_name=$(basename "${app_dir}")
        if [ -f "${app_dir}/wjz-${app_name}" ]; then
            cp -f "${app_dir}/wjz-${app_name}" "${INITRD_DIR}/opt/wjzos/apps/"
        fi
    done
fi

# 复制配置文件
echo "[3/5] 复制配置文件..."
if [ -d "${SCRIPT_DIR}/../config" ]; then
    cp -rf "${SCRIPT_DIR}"/../config/* "${INITRD_DIR}/etc/wjzos/" 2>/dev/null || true
fi

# 复制字体
echo "[4/5] 复制字体..."
if [ -d "${SCRIPT_DIR}/../font" ]; then
    mkdir -p "${INITRD_DIR}/usr/share/fonts"
    cp -rf "${SCRIPT_DIR}"/../font/* "${INITRD_DIR}/usr/share/fonts/" 2>/dev/null || true
fi

# 创建 initrd
echo "[5/5] 打包 initrd..."
cd "${INITRD_DIR}"
find . | cpio -o -H newc 2>/dev/null | gzip > "${OUTPUT}"
cd "${SCRIPT_DIR}"

# 清理
rm -rf "${INITRD_DIR}"

# 报告大小
SIZE=$(stat -c%s "${OUTPUT}" 2>/dev/null || stat -f%z "${OUTPUT}" 2>/dev/null)
SIZE_MB=$(echo "scale=2; ${SIZE} / 1048576" | bc)

echo ""
echo "initrd 构建完成: ${OUTPUT}"
echo "大小: ${SIZE_MB} MB"
echo ""

# 内存预算检查
if [ "$(echo "${SIZE_MB} < 64" | bc)" -eq 1 ]; then
    echo "✅ initrd 大小 < 64MB，符合内存预算"
else
    echo "⚠️  initrd 大小 >= 64MB，可能超出内存预算"
fi
