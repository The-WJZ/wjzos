#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
backup_source.py — WJZOS 0.1.22 源码备份打包脚本

把仓库源码打成 zip 到 E:\\wjzos-backup-<version>-<YYYYMMDD>.zip。

纳入范围:
  - 目录: WJZKernel, userapps, build-test, desktop, site, docs, tools, promo, licenses
  - 根文件: README.md, THIRD-PARTY-NOTICES.md, LICENSE
  - build-test 内保留目录(按原样打包, 不走扩展名排除):
      pyassets/  CPython 运行时资产(python 二进制 + 标准库 zip)
      assets/    归档测试样本
      licenses/  许可文本

排除:
  - 目录: .git, worklines, node_modules, target/, initrd-root/, iso-tree/,
          esp-tree/, ui-build/, __pycache__/, 以及测试截图/调试缓存/素材目录
  - 扩展名: 目标文件(*.o *.a *.d *.rlib *.rmeta)、镜像与编译产物(*.iso *.cpio
          *.img *.elf *.bin *.exe *.dll *.so *.efi *.mod *.pma *.wasm *.deb *.zst
          *.br *.gzpart)、归档(*.zip *.tgz *.tar *.gz *.7z *.rar)、磁盘镜像
          (*.ext2 *.ext4 *.vdi *.vmdk)、截图与音视频(*.ppm *.png *.bmp *.gif
          *.jpg *.jpeg *.wav *.mp3 *.mp4 *.ogg)、日志/临时/状态(*.log *.out *.err
          *.tmp *.fd *.db *.db-journal *.db-wal *.lock *.token *.jsonl)、GRUB 字体
          (*.pf2)
  - 任何 zip/tgz/tar/gz/7z/rar 归档

包内写入 manifest.txt: 版本号、生成时间、文件数、未压缩体积、文件清单。

用法:
  python tools/backup_source.py              # 自动从 WJZKernel/WJZKernel.h 读版本号
  python tools/backup_source.py --dry-run    # 只统计文件数与体积, 不写 zip
  python tools/backup_source.py --version 0.1.22 --out E:\\wjzos-backup-0.1.22.zip

仅依赖标准库。
"""

import argparse
import hashlib
import os
import re
import sys
import zipfile
from datetime import datetime

ROOT = r"E:\wjzos"

INCLUDE_DIRS = [
    "WJZKernel",
    "userapps",
    "build-test",
    "desktop",
    "site",
    "docs",
    "tools",
    "promo",
    "licenses",
]

INCLUDE_ROOT_FILES = [
    "README.md",
    "THIRD-PARTY-NOTICES.md",
    "LICENSE",
]

# 目录名整体排除（大小写不敏感）
EXCLUDE_DIR_NAMES = {
    # 版本/依赖/构建缓存
    ".git", "worklines", "node_modules", "target",
    "initrd-root", "iso-tree", "esp-tree", "ui-build", "__pycache__",
    # 测试截图 / 调试缓存 / 演示素材 / 隔离产物
    "chrome-demo-profile", "segments", "frames", "frames2", "frames-out",
    "frames16-out", "shots", "raw", "vo", "vo_fix", "cloudflared-parts",
    "tunnelmole", "webserve", "bootimg", "grubmod", "esp-chk",
    "backup_before_ui_split", "qw-xtermpty", "rustprobe", "fake", "archive",
    "isoroot",
}

# 按文件名排除（密钥 / 主机已知项 / 账号与邮件服务状态，大小写不敏感）
EXCLUDE_FILE_NAMES = {
    ".ssh_srv", ".ssh_srv.pub",
    "gh_key", "gh_key.pub", "gh_known_hosts_win",
    "brevo-account.txt", "brevo-mailtm.json", "brevo-mailtm.token",
    "accounts-config.json", "accounts-store.json", "reg-store.json",
}

# 保留目录（相对 ROOT，POSIX 风格）：目录内文件按原样打包，不做扩展名排除
PRESERVED_DIR_RELS = {
    "build-test/pyassets",
    "build-test/assets",
    "build-test/licenses",
}

# 保留文件（相对 ROOT，POSIX 风格）：按原样打包，不做扩展名排除
PRESERVED_FILE_RELS = {
    "WJZKernel/font_cjk.bin",
}

# 扩展名排除（小写，含点）
EXCLUDE_EXTENSIONS = {
    # 目标 / 中间产物
    ".o", ".a", ".d", ".rlib", ".rmeta",
    # 镜像 / 可执行 / 编译产物
    ".iso", ".cpio", ".img", ".elf", ".bin", ".exe", ".dll", ".so",
    ".efi", ".mod", ".pma", ".wasm", ".deb", ".zst", ".br", ".gzpart",
    # 归档
    ".zip", ".tgz", ".tar", ".gz", ".7z", ".rar",
    # 磁盘镜像
    ".ext2", ".ext4", ".vdi", ".vmdk",
    # 截图 / 音视频
    ".ppm", ".png", ".bmp", ".gif", ".jpg", ".jpeg",
    ".wav", ".mp3", ".mp4", ".ogg",
    # 日志 / 临时 / 状态 / OVMF 变量
    ".log", ".out", ".err", ".tmp", ".fd",
    ".db", ".db-journal", ".db-wal", ".lock", ".token", ".jsonl",
    # GRUB 字体
    ".pf2",
}

# 分段归档后缀（如 .part0 .part7）
PART_RE = re.compile(r"\.part\d+$")


def read_version(root):
    """从 WJZKernel/WJZKernel.h 读取 WJZ_VERSION，失败回退 0.1.22。"""
    header = os.path.join(root, "WJZKernel", "WJZKernel.h")
    try:
        with open(header, "r", encoding="utf-8") as f:
            m = re.search(r'WJZ_VERSION\s+"([^"]+)"', f.read())
        if m:
            return m.group(1)
    except OSError:
        pass
    return "0.1.22"


def is_excluded_dir(name):
    return name.lower() in EXCLUDE_DIR_NAMES


def is_excluded_file(name):
    if name.lower() in EXCLUDE_FILE_NAMES:
        return True
    low = name.lower()
    if PART_RE.search(low):
        return True
    _, ext = os.path.splitext(low)
    return ext in EXCLUDE_EXTENSIONS


def collect(root):
    """返回 [(arcname, abs_path, size, preserved), ...]。"""
    entries = []

    for fname in INCLUDE_ROOT_FILES:
        ap = os.path.join(root, fname)
        if os.path.isfile(ap):
            entries.append((fname.replace(os.sep, "/"), ap, os.path.getsize(ap), False))

    for dname in INCLUDE_DIRS:
        dpath = os.path.join(root, dname)
        if not os.path.isdir(dpath):
            continue
        for dirpath, dirnames, filenames in os.walk(dpath):
            dirnames[:] = [d for d in dirnames if not is_excluded_dir(d)]
            for fn in filenames:
                ap = os.path.join(dirpath, fn)
                if not os.path.isfile(ap):
                    continue
                rel = os.path.relpath(ap, root).replace(os.sep, "/")
                preserved = (
                    rel in PRESERVED_FILE_RELS
                    or any(rel == p or rel.startswith(p + "/") for p in PRESERVED_DIR_RELS)
                )
                if not preserved and is_excluded_file(fn):
                    continue
                entries.append((rel, ap, os.path.getsize(ap), preserved))

    entries.sort(key=lambda e: e[0])
    return entries


def sha256_file(path, chunk=1 << 20):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            buf = f.read(chunk)
            if not buf:
                break
            h.update(buf)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description="WJZOS 源码备份打包")
    ap.add_argument("--root", default=ROOT, help="仓库根目录")
    ap.add_argument("--version", default=None, help="版本号（默认自动读 WJZKernel.h）")
    ap.add_argument("--out", default=None, help="输出 zip 路径")
    ap.add_argument("--dry-run", action="store_true", help="只统计，不写 zip")
    args = ap.parse_args()

    root = os.path.abspath(args.root)
    version = args.version or read_version(root)
    today = datetime.now().strftime("%Y%m%d")

    if args.out:
        out_path = os.path.abspath(args.out)
    else:
        out_path = os.path.join(
            os.path.dirname(root.rstrip(os.sep)) or "E:\\",
            f"wjzos-backup-{version}-{today}.zip",
        )

    entries = collect(root)
    if not entries:
        print("!! 没有收集到任何文件，终止", file=sys.stderr)
        return 1

    total_uncompressed = sum(e[2] for e in entries)
    now = datetime.now().astimezone()
    gen_time = now.strftime("%Y-%m-%d %H:%M:%S %z")

    print("===== 源码备份统计 =====")
    print(f"  版本号      : {version}")
    print(f"  生成时间    : {gen_time}")
    print(f"  文件数      : {len(entries)}")
    print(f"  未压缩体积  : {total_uncompressed:,} bytes "
          f"({total_uncompressed / 1048576:.1f} MB)")

    if args.dry_run:
        preserved = [e for e in entries if e[3]]
        print(f"  其中保留目录文件: {len(preserved)}")
        print("  --dry-run: 未写入 zip")
        return 0

    manifest_lines = [
        "WJZOS 源码备份清单 (manifest.txt)",
        f"version: {version}",
        f"generated: {gen_time}",
        f"file_count: {len(entries)}",
        f"uncompressed_bytes: {total_uncompressed}",
        f"source_root: {root}",
        "",
        "files:",
    ]
    for rel, _ap, size, _pres in entries:
        manifest_lines.append(f"  {size:>10d}  {rel}")
    manifest_text = "\n".join(manifest_lines) + "\n"

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for rel, ap, _size, _pres in entries:
            zf.write(ap, rel)
        zf.writestr("manifest.txt", manifest_text.encode("utf-8"))

    zip_size = os.path.getsize(out_path)
    zip_sha = sha256_file(out_path)

    print("===== 源码备份完成 =====")
    print(f"  备份包路径  : {out_path}")
    print(f"  备份包体积  : {zip_size:,} bytes ({zip_size / 1048576:.1f} MB)")
    print(f"  备份包 SHA256: {zip_sha}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
