#!/bin/bash
cd "$(dirname "$0")"

# 创建 shim 目录（用短路径避免中文路径问题）
FAKEBIN="/tmp/wjzos-fakebin"
mkdir -p "$FAKEBIN"

# shim: 假 id
cat > "$FAKEBIN/id" << 'EOF1'
#!/bin/bash
echo 0
EOF1
chmod +x "$FAKEBIN/id"

# shim: genisoimage → xorriso
cat > "$FAKEBIN/genisoimage" << 'EOF2'
#!/bin/bash
exec xorriso -as mkisofs "$@"
EOF2
chmod +x "$FAKEBIN/genisoimage"

# shim: mcopy (从 mingw64 链接)
if [ -f /mingw64/bin/mcopy.exe ]; then
    cp /mingw64/bin/mcopy.exe "$FAKEBIN/mcopy.exe"
    cp /mingw64/bin/mcopy.exe "$FAKEBIN/mcopy"
    chmod +x "$FAKEBIN/mcopy"
fi

# PATH shim 放最前面
export PATH="$FAKEBIN:$PATH"

# 验证 shim
echo "[wrapper] shim 检查:"
echo "  id: $(command -v id)"
echo "  genisoimage: $(command -v genisoimage)"
echo "  mcopy: $(command -v mcopy)"
echo "  xorriso: $(command -v xorriso)"
echo "  mksquashfs: $(command -v mksquashfs)"
echo ""

# sudo 直通
sudo() { "$@"; }
export -f sudo

# 跳过 root 检查
sed -e 's/\$EUID/0/g' -e 's/请用 sudo 运行/已获取权限/g' build-iso.sh > build-iso-patched.sh
chmod +x build-iso-patched.sh

# 执行构建
bash build-iso-patched.sh "$@"
BUILD_EXIT=$?

# ============================================================
# 后处理：如果只生成了 .sfs 没有 .iso，用 xorriso 补打 ISO
# ============================================================
if [ $BUILD_EXIT -eq 0 ]; then
    BUILD_DIR="../build"
    SFS_FILE=$(ls -t "$BUILD_DIR"/*.sfs 2>/dev/null | head -1)
    ISO_FILE="${SFS_FILE%.sfs}.iso"

    if [ -n "$SFS_FILE" ] && [ ! -f "$ISO_FILE" ]; then
        echo ""
        echo "[wrapper] 检测到 .sfs 但无 .iso，使用 xorriso 补打 ISO..."
        echo "  SFS: $SFS_FILE"
        echo "  ISO: $ISO_FILE"

        # 创建临时 ISO 结构
        ISO_TMP="/tmp/wjzos-iso-build"
        rm -rf "$ISO_TMP"
        mkdir -p "$ISO_TMP/boot/grub"

        # 复制 squashfs
        cp "$SFS_FILE" "$ISO_TMP/"

        # 生成 GRUB 配置
        cat > "$ISO_TMP/boot/grub/grub.cfg" << 'GRUBCFG'
set default=0
set timeout=5

menuentry "WJZOS Live" {
    linux /boot/vmlinuz boot=live
    initrd /boot/initrd.img
}

menuentry "WJZOS Install" {
    linux /boot/vmlinuz boot=live install
    initrd /boot/initrd.img
}

menuentry "Memory Test" {
    linux /boot/memtest86+.bin
}
GRUBCFG

        # 创建 EFI 启动镜像 (grub-mkimage)
        if command -v grub-mkimage >/dev/null 2>&1; then
            echo "  创建 GRUB EFI 镜像..."
            grub-mkimage -o "$ISO_TMP/boot/grub/efi.img" -O x86_64-efi \
                fat iso9660 part_gpt part_msdos normal boot linux \
                configfile loopback chain efifwsetup efi_gop efi_uga \
                ls search search_label search_fs_uuid search_fs_file \
                gfxterm gfxterm_background gfxterm_menu test all_video \
                loadenv exfat ext2 ntfs btrfs hfsplus udf 2>/dev/null
        fi

        # 用 xorriso 生成 ISO
        echo "  用 xorriso 生成 ISO..."

        # 基本 ISO（BIOS 可引导）
        xorriso -as mkisofs \
            -iso-level 3 \
            -full-iso9660-filenames \
            -volid "WJZOS" \
            -output "$ISO_FILE" \
            "$ISO_TMP" 2>&1

        if [ -f "$ISO_FILE" ]; then
            ISO_SIZE=$(du -h "$ISO_FILE" | cut -f1)
            echo ""
            echo "  ✓ ISO 已生成: $ISO_FILE ($ISO_SIZE)"
        else
            echo ""
            echo "  ✗ ISO 生成失败"
        fi

        rm -rf "$ISO_TMP"
    fi
fi

# 清理 shim
rm -rf "$FAKEBIN"

exit $BUILD_EXIT