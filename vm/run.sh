#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
DISK="${1:-$SCRIPT_DIR/../build/wjzos.qcow2}"
ISO="${2:-$SCRIPT_DIR/../build/wjzos-*.iso}"
RAM="${3:-4G}"
CORES="${4:-4}"

[[ ! -f "$DISK" ]] && { echo "错误: 磁盘不存在: $DISK"; echo "运行: ./create-disk.sh"; exit 1; }

ISO_FILE=$(ls $ISO 2>/dev/null | head -1)
BOOT_ARGS=""
if [[ -n "$ISO_FILE" && -f "$ISO_FILE" ]]; then
    echo "  从 ISO 启动: $ISO_FILE"
    BOOT_ARGS="-cdrom $ISO_FILE -boot d"
else
    echo "  从磁盘启动"
fi

# [FIX] 检测 KVM 可用性，不可用时回退到 TCG
KVM_ARGS=""
if [[ -r /dev/kvm ]] && grep -q vmx /proc/cpuinfo 2>/dev/null || grep -q svm /proc/cpuinfo 2>/dev/null; then
    KVM_ARGS="-enable-kvm -cpu host"
    echo "  KVM: 已启用"
else
    KVM_ARGS="-cpu qemu64"
    echo "  KVM: 不可用，使用 TCG 模拟 (性能较低)"
fi

echo "  内存: $RAM  CPU: $CORES"
echo "  按 Ctrl+C 退出"

qemu-system-x86_64 \
    $KVM_ARGS \
    -m "$RAM" \
    -smp "$CORES" \
    -device virtio-vga-gl \
    -display gtk,gl=on \
    -device virtio-net-pci,netdev=net0 \
    -netdev user,id=net0,hostfwd=tcp::2222-:22 \
    -device virtio-keyboard-pci \
    -device virtio-mouse-pci \
    -drive file="$DISK",format=qcow2,if=virtio \
    $BOOT_ARGS \
    "$@"






全部工程代码已发送完毕。总结：



目录	文件数	说明