"""mkprep.py — 从模板 ISO / Debian 包里重新生成混合 ISO 所需的构建输入

解决的是这样一类问题: mkhybrid.sh 需要 iso-tree/、esp-tree/、boot_hybrid.img,
它们都是从 wjzos-new.iso 和 grub-pc-bin 里手工抽出来的。清空 build-test 或换台
机器就构建不了了。这个脚本把这些抽取动作变成可重复的。

用法: python mkprep.py            只补缺失的
      python mkprep.py --force    全部重抽

需要的输入: wjzos-new.iso (模板), xorriso, 7z (解 FAT 镜像)
boot_hybrid.img 从 grub-pc-bin 里取: 先找本地缓存 deb, 没有再下 (清华镜像)。
"""
import os, sys, subprocess, urllib.request, tarfile, io

HERE = r"E:\wjzos\build-test"
TEMPLATE = os.path.join(HERE, "wjzos-new.iso")
XORRISO = r"E:\toolchain\msys64\usr\bin\xorriso.exe"
SEVENZIP = r"C:\Program Files\7-Zip\7z.exe"
DEB_CACHE = r"E:\toolchain\msys64\tmp\grubpc\grub-pc-bin.deb"
DEB_URLS = [
    "https://mirrors.tuna.tsinghua.edu.cn/debian/pool/main/g/grub2/grub-pc-bin_2.06-13+deb12u2_amd64.deb",
    "https://mirrors.ustc.edu.cn/debian/pool/main/g/grub2/grub-pc-bin_2.06-13+deb12u2_amd64.deb",
]
FORCE = "--force" in sys.argv


def need(path):
    return FORCE or not os.path.exists(path)


def run(*args, cwd=None):
    r = subprocess.run(args, capture_output=True, text=True, errors="replace", cwd=cwd)
    if r.returncode != 0:
        raise SystemExit("失败: %s\n%s\n%s" % (args[0], r.stdout[-800:], r.stderr[-800:]))
    return r.stdout


def fresh(path):
    """--force 时先删干净, 免得旧文件残留混进新树"""
    if FORCE and os.path.exists(path):
        import shutil
        if os.path.isdir(path):
            shutil.rmtree(path, ignore_errors=True)
        else:
            os.remove(path)


def prep_iso_tree():
    dst = os.path.join(HERE, "iso-tree", "boot")
    if not need(os.path.join(HERE, "iso-tree", "boot", "grub", "i386-pc", "eltorito.img")):
        print("[skip] iso-tree/boot 已存在")
        return
    if not os.path.exists(TEMPLATE):
        raise SystemExit("缺少模板 %s" % TEMPLATE)
    fresh(dst)
    os.makedirs(dst, exist_ok=True)
    # xorriso 是 msys 构建, 只认 POSIX 路径; 传 Windows 路径会被拼上 cwd 变成
    # "/e/wjzos/build-test/E:\wjzos\..." 这种怪物。统一 cwd=HERE + 相对路径。
    run(XORRISO, "-osirrox", "on", "-indev", "wjzos-new.iso",
        "-extract", "/boot", "iso-tree/boot", cwd=HERE)
    print("[ok] iso-tree/boot  <- %s:/boot" % os.path.basename(TEMPLATE))


def prep_esp_tree():
    mods = os.path.join(HERE, "esp-tree", "boot", "grub", "x86_64-efi")
    efi = os.path.join(HERE, "esp-tree", "EFI", "BOOT", "BOOTX64.EFI")
    if not need(os.path.join(mods, "normal.mod")):
        print("[skip] esp-tree/boot/grub/x86_64-efi 已存在")
    else:
        fresh(mods)
        os.makedirs(mods, exist_ok=True)
        run(XORRISO, "-osirrox", "on", "-indev", "wjzos-new.iso",
            "-extract", "/boot/grub/x86_64-efi", "esp-tree/boot/grub/x86_64-efi", cwd=HERE)
        print("[ok] esp-tree/boot/grub/x86_64-efi")
    if not need(efi):
        print("[skip] ESP 里的 BOOTX64.EFI 已存在")
        return
    # BOOTX64.EFI 在模板的 /efi.img (FAT12) 里, 用 7z 解出来
    os.makedirs(os.path.dirname(efi), exist_ok=True)
    tmp_img = os.path.join(HERE, "efi-src.img")
    tmp_dir = os.path.join(HERE, ".efi-src")
    run(XORRISO, "-osirrox", "on", "-indev", "wjzos-new.iso",
        "-extract", "/efi.img", "efi-src.img", cwd=HERE)
    run(SEVENZIP, "x", "-y", "-o" + tmp_dir, tmp_img)
    src = os.path.join(tmp_dir, "efi", "boot", "bootx64.efi")
    if not os.path.exists(src):
        raise SystemExit("模板的 efi.img 里没有 efi/boot/bootx64.efi")
    with open(src, "rb") as f, open(efi, "wb") as g:
        g.write(f.read())
    print("[ok] esp-tree/EFI/BOOT/BOOTX64.EFI")


def prep_boot_hybrid():
    dst = os.path.join(HERE, "boot_hybrid.img")
    if not need(dst):
        print("[skip] boot_hybrid.img 已存在")
        return
    if not os.path.exists(DEB_CACHE):
        os.makedirs(os.path.dirname(DEB_CACHE), exist_ok=True)
        for url in DEB_URLS:
            try:
                print("[dl ]", url)
                urllib.request.urlretrieve(url, DEB_CACHE)
                break
            except Exception as e:
                print("      失败:", e)
        else:
            raise SystemExit("下载 grub-pc-bin 失败; 请手工放到 %s" % DEB_CACHE)
    raw = open(DEB_CACHE, "rb").read()
    if raw[:8] != b"!<arch>\n":
        raise SystemExit("%s 不是 .deb (ar 归档)" % DEB_CACHE)
    off, data = 8, None
    while off + 60 <= len(raw):
        name = raw[off:off + 16].decode(errors="replace").strip()
        size = int(raw[off + 48:off + 58])
        body = raw[off + 60:off + 60 + size]
        if name.startswith("data.tar"):
            data = body
        off += 60 + size + (size & 1)
    if data is None:
        raise SystemExit("deb 里没有 data.tar")
    tf = tarfile.open(fileobj=io.BytesIO(data), mode="r:*")
    for m in tf.getmembers():
        if m.name.endswith("/boot_hybrid.img"):
            b = tf.extractfile(m).read()
            if len(b) != 512:
                raise SystemExit("boot_hybrid.img 大小异常: %d" % len(b))
            open(dst, "wb").write(b)
            print("[ok] boot_hybrid.img  <- %s" % m.name)
            return
    raise SystemExit("deb 里没有 boot_hybrid.img")


if __name__ == "__main__":
    prep_iso_tree()
    prep_esp_tree()
    prep_boot_hybrid()
    print("构建输入就绪。")
