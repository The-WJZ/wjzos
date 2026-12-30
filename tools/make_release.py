#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
make_release.py — WJZOS 0.1.22 发布包打包脚本

把最终 ISO 与随包文档/许可整理到发布目录，并生成 SHA256SUMS.txt 与
release-info.json；同时把 ISO 的字节数 / SHA-256 填进发布包内的发布说明占位。

用法:
  python tools/make_release.py \
      --iso E:\\wjzos\\build-test\\wjzos-0.1.22.iso \
      --out E:\\wjzos\\release\\0.1.22 \
      --release-date 2027-01-01

参数:
  --iso           最终 ISO 路径（必填）
  --out           发布包输出目录（默认 E:\\wjzos\\release\\<version>）
  --release-date  发布日期（YYYY-MM-DD，默认 2027-01-01）
  --root          仓库根目录（默认 E:\\wjzos）

发布包布局:
  <out>/
    wjzos-<version>.iso
    README.md
    THIRD-PARTY-NOTICES.md
    docs/RELEASE-0.1.22.md
    licenses/
    SHA256SUMS.txt
    release-info.json

仅依赖标准库；不上传任何公网服务。
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import sys
from datetime import datetime

DEFAULT_ROOT = r"E:\wjzos"
DEFAULT_RELEASE_DATE = "2027-01-01"

# 发布说明里的占位（与 docs/RELEASE-0.1.22.md 保持一致）
PLACEHOLDER_SIZE = "__ISO_SIZE_BYTES__"
PLACEHOLDER_SHA = "__ISO_SHA256__"


def read_version(root):
    header = os.path.join(root, "WJZKernel", "WJZKernel.h")
    try:
        with open(header, "r", encoding="utf-8") as f:
            m = re.search(r'WJZ_VERSION\s+"([^"]+)"', f.read())
        if m:
            return m.group(1)
    except OSError:
        pass
    return "0.1.22"


def sha256_file(path, chunk=1 << 20):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            buf = f.read(chunk)
            if not buf:
                break
            h.update(buf)
    return h.hexdigest()


def rel_posix(path, root):
    return os.path.relpath(path, root).replace(os.sep, "/")


def copy_file(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)


def collect_files(out_dir):
    """遍历发布目录，返回 [(rel_posix, abs_path, size, sha256), ...]（不含校验清单自身）。"""
    result = []
    for dirpath, _dn, filenames in os.walk(out_dir):
        for fn in filenames:
            if fn in ("SHA256SUMS.txt", "release-info.json"):
                continue
            ap = os.path.join(dirpath, fn)
            rel = rel_posix(ap, out_dir)
            result.append((rel, ap, os.path.getsize(ap), sha256_file(ap)))
    result.sort(key=lambda e: e[0])
    return result


def main():
    ap = argparse.ArgumentParser(description="WJZOS 发布包打包")
    ap.add_argument("--iso", required=True, help="最终 ISO 路径")
    ap.add_argument("--out", default=None, help="发布包输出目录")
    ap.add_argument("--release-date", default=DEFAULT_RELEASE_DATE, help="发布日期 YYYY-MM-DD")
    ap.add_argument("--root", default=DEFAULT_ROOT, help="仓库根目录")
    args = ap.parse_args()

    root = os.path.abspath(args.root)
    version = read_version(root)
    release_date = args.release_date
    iso_src = os.path.abspath(args.iso)
    out_dir = os.path.abspath(args.out or os.path.join(root, "release", version))

    if not os.path.isfile(iso_src):
        print(f"!! ISO 不存在: {iso_src}", file=sys.stderr)
        return 1

    iso_name = f"wjzos-{version}.iso"
    iso_dst = os.path.join(out_dir, iso_name)

    # 1. 准备输出目录并复制 ISO
    os.makedirs(out_dir, exist_ok=True)
    print(f"[1/5] 复制 ISO: {iso_src}")
    shutil.copy2(iso_src, iso_dst)

    # 2. 复制随包文档与许可
    print("[2/5] 复制文档与许可")
    copy_file(os.path.join(root, "README.md"), os.path.join(out_dir, "README.md"))
    copy_file(
        os.path.join(root, "THIRD-PARTY-NOTICES.md"),
        os.path.join(out_dir, "THIRD-PARTY-NOTICES.md"),
    )
    release_doc_src = os.path.join(root, "docs", "RELEASE-0.1.22.md")
    release_doc_dst = os.path.join(out_dir, "docs", "RELEASE-0.1.22.md")
    copy_file(release_doc_src, release_doc_dst)

    licenses_src = os.path.join(root, "licenses")
    licenses_dst = os.path.join(out_dir, "licenses")
    if os.path.isdir(licenses_dst):
        shutil.rmtree(licenses_dst)
    if os.path.isdir(licenses_src):
        shutil.copytree(licenses_src, licenses_dst)

    # 3. 计算 ISO 校验和，并回填发布说明占位
    iso_size = os.path.getsize(iso_dst)
    iso_sha = sha256_file(iso_dst)
    print(f"[3/5] ISO: {iso_name}  {iso_size:,} bytes  SHA256={iso_sha}")

    with open(release_doc_dst, "r", encoding="utf-8") as f:
        doc_text = f.read()
    doc_text = doc_text.replace(PLACEHOLDER_SIZE, str(iso_size))
    doc_text = doc_text.replace(PLACEHOLDER_SHA, iso_sha)
    with open(release_doc_dst, "w", encoding="utf-8") as f:
        f.write(doc_text)

    # 4. 汇总发布目录内所有文件（ISO / 文档 / 许可），写 SHA256SUMS.txt
    print("[4/5] 生成 SHA256SUMS.txt")
    files = collect_files(out_dir)
    sums_lines = [f"{sha}  {rel}" for rel, _ap, _size, sha in files]
    sums_path = os.path.join(out_dir, "SHA256SUMS.txt")
    with open(sums_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(sums_lines) + "\n")

    # 5. 写 release-info.json
    print("[5/5] 生成 release-info.json")
    info = {
        "version": version,
        "release_date": release_date,
        "generated_at": datetime.now().astimezone().strftime("%Y-%m-%d %H:%M:%S %z"),
        "iso": {
            "name": iso_name,
            "size_bytes": iso_size,
            "sha256": iso_sha,
        },
        "files": [
            {"path": rel, "size_bytes": size, "sha256": sha}
            for rel, _ap, size, sha in files
        ],
    }
    info_path = os.path.join(out_dir, "release-info.json")
    with open(info_path, "w", encoding="utf-8") as f:
        json.dump(info, f, ensure_ascii=False, indent=2)
        f.write("\n")

    print("\n===== 发布包完成 =====")
    print(f"  输出目录  : {out_dir}")
    print(f"  版本      : {version}")
    print(f"  发布日期  : {release_date}")
    print(f"  文件数    : {len(files)}")
    for rel, _ap, size, sha in files:
        print(f"  {size:>12,d}  {sha[:16]}…  {rel}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
