#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
genfont_open.py — 用可再分发的开源位图字体（GNU Unifont，双许可 OFL-1.1 /
GPLv2+ 字体嵌入例外）重新生成 WJZOS 内核内嵌字体 blob `font_cjk.bin`。

产物布局必须与 WJZKernel/font.c 完全一致（小端）：
  'W','J','Z','F' | u16 version=1 | u16 ascii_count=95 | u32 cjk_count
  95 * 16 字节 ASCII (0x20..0x7E)，8x16，1bpp，每行 1 字节，MSB 为最左像素
  cjk_count * { u32 codepoint; u8 bitmap[32] }，16x16，1bpp，每行 2 字节(BE)
  CJK 表按 codepoint 严格升序（font.c 用二分查找）。

字符集范围与原 tools/genfont.ps1 保持一致：
  ASCII 0x20..0x7E；CJK 为 GB2312/CP936 字节对 0xA1..0xF7 × 0xA1..0xFE，
  按 GBK 解码为 Unicode 码点，去重，跳过空字模与 U+003F/U+FFFD/<0x20。

只依赖 Python 标准库（Unifont .hex 本身就是点阵十六进制，无需 freetype/PIL 栅格化）。
"""

import gzip
import hashlib
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

FONT_META = {
    "name": "GNU Unifont",
    "version": "18.0.02",
    # 清华大学 TUNA 镜像（GNU 官方发布物镜像）；上游站点见 upstream_url
    "source_url": "https://mirrors.tuna.tsinghua.edu.cn/gnu/unifont/unifont-18.0.02/unifont-18.0.02.tar.gz",
    "upstream_url": "https://unifoundry.com/unifont/index.html",
    "license": "SIL Open Font License 1.1 (dual-licensed) / GPLv2-or-later with GNU font embedding exception",
    "license_files": ["OFL-1.1.txt", "COPYING"],
    "font_file_in_tarball": "font/precompiled/unifont-18.0.02.hex",
}

HEX_DEFAULT = os.path.join(
    HERE, "fonts", "extracted", "unifont-18.0.02", "font", "precompiled",
    "unifont-18.0.02.hex")

ASCII_BASE, ASCII_LAST, ASCII_COUNT = 0x20, 0x7E, 95
HEADER_SIZE = 12
ASCII_GLYPH_SIZE = 16
CJK_ENTRY_SIZE = 36
CJK_BITMAP_SIZE = 32


def hex_to_rows(h):
    """Unifont hex -> 16 行的 16 位行位图；无法识别宽度返回 None。"""
    h = h.strip()
    if len(h) == 32:  # 8 列半宽：每行 1 字节，左对齐到 16 位行
        return [int(h[2 * i:2 * i + 2], 16) << 8 for i in range(16)]
    if len(h) == 64:  # 16 列全宽
        return [int(h[4 * i:4 * i + 4], 16) for i in range(16)]
    return None


def load_unifont_hex(path):
    glyphs = {}
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rt", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            cp_s, h = line.split(":", 1)
            rows = hex_to_rows(h)
            if rows is not None:
                glyphs[int(cp_s, 16)] = rows
    return glyphs


def target_cjk_codepoints():
    """复刻 genfont.ps1 的 GB2312/CP936 字节对枚举，返回 {cp: (lead, trail)}。"""
    out = {}
    for lead in range(0xA1, 0xF8):
        for trail in range(0xA1, 0xFF):
            try:
                ch = bytes([lead, trail]).decode("gbk")
            except Exception:
                continue
            if len(ch) != 1:
                continue
            cp = ord(ch)
            if cp in (0x3F, 0xFFFD) or cp < 0x20:
                continue
            out.setdefault(cp, (lead, trail))
    return out


def rows_empty(rows):
    return all(r == 0 for r in rows)


def build(glyphs):
    # ---- ASCII 0x20..0x7E -> 8x16, 1 字节/行 -------------------------------
    ascii_glyphs = []
    ascii_missing = []
    for cp in range(ASCII_BASE, ASCII_LAST + 1):
        rows = glyphs.get(cp)
        if rows is None:
            rows = [0] * 16
            ascii_missing.append(cp)
        ascii_glyphs.append(rows)

    # ---- CJK GB2312 对 -> 16x16, 2 字节/行 BE ------------------------------
    target = target_cjk_codepoints()
    cjk_entries = []
    cjk_missing = []
    cjk_blank = []
    for cp in sorted(target):
        rows = glyphs.get(cp)
        if rows is None:
            cjk_missing.append(cp)
            continue
        if rows_empty(rows):
            cjk_blank.append(cp)
            continue
        cjk_entries.append((cp, rows))

    cjk_entries.sort(key=lambda e: e[0])
    return {
        "ascii_glyphs": ascii_glyphs,
        "ascii_missing": ascii_missing,
        "cjk_entries": cjk_entries,
        "cjk_missing": cjk_missing,
        "cjk_blank": cjk_blank,
        "target_count": len(target),
    }


def write_blob(out_path, built):
    ascii_glyphs = built["ascii_glyphs"]
    cjk_entries = built["cjk_entries"]
    buf = bytearray()
    buf += b"WJZF"
    buf += struct.pack("<HHI", 1, ASCII_COUNT, len(cjk_entries))

    for rows in ascii_glyphs:
        for r in rows:
            buf.append((r >> 8) & 0xFF)

    for cp, rows in cjk_entries:
        buf += struct.pack("<I", cp)
        for r in rows:
            buf += bytes([(r >> 8) & 0xFF, r & 0xFF])

    # ---- 自检：大小 / 严格升序 / 表头 ---------------------------------------
    need = HEADER_SIZE + ASCII_COUNT * ASCII_GLYPH_SIZE + len(cjk_entries) * CJK_ENTRY_SIZE
    assert len(buf) == need, "size mismatch: %d != %d" % (len(buf), need)
    cps = [cp for cp, _ in cjk_entries]
    assert all(cps[i] < cps[i + 1] for i in range(len(cps) - 1)), "not strictly ascending"
    assert bytes(buf[:4]) == b"WJZF"

    with open(out_path, "wb") as f:
        f.write(buf)
    return buf


def dump_preview(built, preview_path, sample_text):
    """把样例字模按 ASCII 艺术文本打印出来，供肉眼核对。"""
    cjk = dict(built["cjk_entries"])
    lines = []
    lines.append("== ASCII 0x20..0x7E ==")
    for cp, rows in zip(range(ASCII_BASE, ASCII_LAST + 1), built["ascii_glyphs"]):
        art = []
        for r in rows:
            byte = (r >> 8) & 0xFF  # 半宽位图存在 16 位行的高字节
            art.append("".join("#" if (byte >> (7 - b)) & 1 else "." for b in range(8)))
        lines.append("%02X '%s'" % (cp, chr(cp)))
        lines.extend(art)
    lines.append("")
    lines.append("== 样例 CJK ==")
    for ch in sample_text:
        cp = ord(ch)
        rows = cjk.get(cp)
        lines.append("U+%04X '%s'" % (cp, ch))
        if rows is None:
            lines.append("  <无字模>")
            continue
        for r in rows:
            lines.append("  " + "".join("#" if (r >> (15 - b)) & 1 else "." for b in range(16)))
    with open(preview_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def main():
    hex_path = sys.argv[sys.argv.index("--hex") + 1] if "--hex" in sys.argv else HEX_DEFAULT
    out_path = sys.argv[sys.argv.index("--out") + 1] if "--out" in sys.argv else os.path.join(HERE, "font_cjk.bin")
    report_path = sys.argv[sys.argv.index("--report") + 1] if "--report" in sys.argv else os.path.join(HERE, "verify", "gen_report.json")

    if not os.path.isfile(hex_path):
        sys.exit("Unifont hex 不存在: %s" % hex_path)

    glyphs = load_unifont_hex(hex_path)
    built = build(glyphs)
    blob = write_blob(out_path, built)

    sha = hashlib.sha256(blob).hexdigest()
    with open(out_path + ".sha256", "w", encoding="utf-8") as f:
        f.write("%s  %s\n" % (sha, os.path.basename(out_path)))

    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    report = {
        "font": FONT_META,
        "ascii_count": ASCII_COUNT,
        "ascii_missing": ["U+%04X" % c for c in built["ascii_missing"]],
        "cjk_target": built["target_count"],
        "cjk_packed": len(built["cjk_entries"]),
        "cjk_missing": ["U+%04X" % c for c in built["cjk_missing"]],
        "cjk_blank": ["U+%04X" % c for c in built["cjk_blank"]],
        "file_size": len(blob),
        "sha256": sha,
    }
    with open(report_path, "w", encoding="utf-8") as f:
        json.dump(report, f, ensure_ascii=False, indent=2)

    sample = "你好，WJZOS！中文输出正常：操作系统应用商店设置终端输入法键盘菜单文件笔记计算器浏览器监视器"
    dump_preview(built, os.path.join(HERE, "verify", "preview.txt"), sample)

    print("font: %s %s" % (FONT_META["name"], FONT_META["version"]))
    print("ascii packed: %d, missing: %d" % (ASCII_COUNT, len(built["ascii_missing"])))
    print("cjk target: %d, packed: %d, missing: %d, blank: %d" % (
        built["target_count"], len(built["cjk_entries"]),
        len(built["cjk_missing"]), len(built["cjk_blank"])))
    print("file: %s (%d bytes)" % (out_path, len(blob)))
    print("sha256: %s" % sha)


if __name__ == "__main__":
    main()
