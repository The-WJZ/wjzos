#!/usr/bin/env python3
"""
wjz-log-decrypt.py — WJZOS 加密日志解密查看工具

用法:
  python3 wjz-log-decrypt.py <加密文件.wjzlog> [-o 输出目录] [--json] [--filter 分类] [--search 关键词]

密码自动从文件名中的日期推导，无需手动输入。

示例:
  python3 wjz-log-decrypt.py wjzos-logs-20260705-121300.wjzlog
  python3 wjz-log-decrypt.py wjzos-logs-20260705-121300.wjzlog --json
  python3 wjz-log-decrypt.py wjzos-logs-20260705-121300.wjzlog --filter 应用
  python3 wjz-log-decrypt.py wjzos-logs-20260705-121300.wjzlog --search "terminal"
  python3 wjz-log-decrypt.py wjzos-logs-20260705-121300.wjzlog -o ./decrypted/
"""
import struct
import zlib
import sys
import os
import re
import json
import argparse
from datetime import datetime

# ── 魔数 ──
MAGIC = b"WJZLOG\x01\x00"
VERIFY_MAGIC = 0x574A5A30  # "WJZ0"

# ── 与 C 端一致的盐值 ──
SALT = "wjzos-log-v1-2026"

# ── 日志分类 ──
CATEGORIES = {
    0: ("系统", "⚙️"),
    1: ("应用", "📱"),
    2: ("输入", "👆"),
    3: ("文件", "📁"),
    4: ("网络", "🌐"),
    5: ("设置", "🔧"),
    6: ("包管理", "📦"),
    7: ("安全", "🔒"),
    8: ("Shell", "🖥️"),
    9: ("AI", "🤖"),
}

LEVELS = {
    0: "TRACE",
    1: "DEBUG",
    2: "INFO",
    3: "ACTION",
    4: "WARN",
    5: "ERROR",
    6: "FATAL",
}


def derive_key_from_date(date_str: str) -> bytes:
    """与 C 端一致的密钥派生：盐值 + 日期 → 32字节密钥"""
    mix = f"{SALT}:{date_str}:{SALT}"

    state = [0] * 8
    for r in range(16):
        round_buf = f"{mix}:round:{r}:{mix}".encode("utf-8")
        h = zlib.crc32(round_buf) & 0xFFFFFFFF
        state[r % 8] ^= h
        state[(r + 3) % 8] = (state[(r + 3) % 8] + h) & 0xFFFFFFFF

    for i in range(8):
        buf = f"{mix}:{state[i]}:{i}".encode("utf-8")
        state[i] = zlib.crc32(buf, state[i]) & 0xFFFFFFFF

    result = bytearray()
    for s in state:
        result.extend(struct.pack(">I", s))
    return bytes(result)


def xor_crypt(data: bytes, key: bytes) -> bytes:
    """与 C 端一致的 XOR 解密"""
    result = bytearray(len(data))
    key_len = len(key)
    for i in range(len(data)):
        result[i] = data[i] ^ key[i % key_len]
    return bytes(result)


def extract_date_from_filename(filepath: str) -> str:
    """从文件名中提取日期，如 wjzos-logs-20260705-121300.wjzlog → 2026-07-05"""
    basename = os.path.basename(filepath)
    # 匹配 YYYYMMDD 格式
    m = re.search(r'(\d{8})', basename)
    if m:
        raw = m.group(1)
        return f"{raw[:4]}-{raw[4:6]}-{raw[6:8]}"
    # 如果找不到，用今天的日期
    return datetime.now().strftime("%Y-%m-%d")


def decrypt_log_file(filepath: str, date_override: str = None) -> list:
    """解密 .wjzlog 文件，返回 [(文件名, 内容), ...]"""
    with open(filepath, "rb") as f:
        data = f.read()

    offset = 0

    # 验证魔数
    if data[offset:offset+8] != MAGIC:
        raise ValueError("不是有效的 .wjzlog 文件")
    offset += 8

    # 读取文件数
    nfiles = struct.unpack("<I", data[offset:offset+4])[0]
    offset += 4

    # 读取验证标记
    verify = struct.unpack("<I", data[offset:offset+4])[0]
    offset += 4
    if verify != VERIFY_MAGIC:
        raise ValueError("文件格式错误")

    # 读取密码哈希
    stored_hash = data[offset:offset+32]
    offset += 32

    # 从文件名推导日期
    date_str = date_override or extract_date_from_filename(filepath)

    # 派生密钥
    key = derive_key_from_date(date_str)

    # 验证密码
    computed_hash = derive_key_from_date(date_str)
    if computed_hash != stored_hash:
        # 尝试前后一天（处理跨日导出的情况）
        from datetime import timedelta
        base_date = datetime.strptime(date_str, "%Y-%m-%d")
        for delta in [-1, 1]:
            try_date = (base_date + timedelta(days=delta)).strftime("%Y-%m-%d")
            try_key = derive_key_from_date(try_date)
            try_hash = derive_key_from_date(try_date)
            if try_hash == stored_hash:
                key = try_key
                date_str = try_date
                break
        else:
            raise ValueError(f"解密失败 (尝试日期: {date_str})")

    files = []
    for _ in range(nfiles):
        # 读取文件名
        nlen = struct.unpack("<I", data[offset:offset+4])[0]
        offset += 4
        enc_name = data[offset:offset+nlen]
        offset += nlen
        name = xor_crypt(enc_name, key).decode("utf-8", errors="replace")

        # 读取内容
        clen = struct.unpack("<I", data[offset:offset+4])[0]
        offset += 4
        enc_content = data[offset:offset+clen]
        offset += clen
        content = xor_crypt(enc_content, key).decode("utf-8", errors="replace")

        files.append((name, content))

    return files


def parse_log_line(line: str) -> dict:
    """解析单条 JSON 日志"""
    try:
        return json.loads(line.strip())
    except json.JSONDecodeError:
        return None


def format_log_entry(entry: dict) -> str:
    """格式化单条日志为可读字符串"""
    if not entry:
        return ""

    time_str = entry.get("time", "?")
    if "T" in time_str:
        time_str = time_str.split("T")[1][:12]

    cat_id = entry.get("cat", -1)
    cat_name, cat_icon = CATEGORIES.get(cat_id, ("未知", "❓"))

    action = entry.get("act", "—")
    detail = entry.get("detail", "")

    return f"{cat_icon} {time_str} [{cat_name}] {action} — {detail}"


def main():
    parser = argparse.ArgumentParser(
        description="WJZOS 加密日志解密查看工具（密码自动推导）",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
示例:
  %(prog)s wjzos-logs-20260705-121300.wjzlog
  %(prog)s wjzos-logs-20260705-121300.wjzlog --json
  %(prog)s wjzos-logs-20260705-121300.wjzlog --filter 应用
  %(prog)s wjzos-logs-20260705-121300.wjzlog --search "terminal"
  %(prog)s wjzos-logs-20260705-121300.wjzlog -o ./decrypted/
        """
    )
    parser.add_argument("file", help=".wjzlog 加密日志文件")
    parser.add_argument("-o", "--output", help="解密后文件输出目录")
    parser.add_argument("--json", action="store_true", help="输出原始 JSON 格式")
    parser.add_argument("--filter", help="按分类过滤 (如: 应用, 文件, 设置)")
    parser.add_argument("--search", help="关键词搜索")
    parser.add_argument("--level", default="ACTION",
                        choices=["TRACE","DEBUG","INFO","ACTION","WARN","ERROR","FATAL"],
                        help="最低日志级别 (默认: ACTION)")
    parser.add_argument("--from", dest="time_from", help="起始时间 (YYYY-MM-DD)")
    parser.add_argument("--to", dest="time_to", help="结束时间 (YYYY-MM-DD)")
    parser.add_argument("-n", "--limit", type=int, default=0, help="最多显示条数")
    parser.add_argument("--date", help="手动指定日期 (YYYY-MM-DD)，覆盖自动推导")

    args = parser.parse_args()

    if not os.path.exists(args.file):
        print(f"错误: 文件不存在: {args.file}", file=sys.stderr)
        sys.exit(1)

    # 解密
    try:
        files = decrypt_log_file(args.file, args.date)
    except ValueError as e:
        print(f"错误: {e}", file=sys.stderr)
        sys.exit(1)

    print(f"✓ 解密成功，包含 {len(files)} 个日志文件\n")

    # 如果指定了输出目录，保存解密文件
    if args.output:
        os.makedirs(args.output, exist_ok=True)
        for name, content in files:
            out_path = os.path.join(args.output, name)
            with open(out_path, "w", encoding="utf-8") as f:
                f.write(content)
            print(f"  已保存: {out_path}")
        print()

    # 解析所有日志条目
    level_min = list(LEVELS.values()).index(args.level)
    filter_cat = None
    if args.filter:
        for cid, (name, icon) in CATEGORIES.items():
            if args.filter in name or args.filter in icon:
                filter_cat = cid
                break

    all_entries = []
    for name, content in files:
        for line in content.splitlines():
            entry = parse_log_line(line)
            if not entry:
                continue

            if entry.get("level", 0) < level_min:
                continue
            if filter_cat is not None and entry.get("cat", -1) != filter_cat:
                continue
            if args.time_from:
                if entry.get("time", "")[:10] < args.time_from:
                    continue
            if args.time_to:
                if entry.get("time", "")[:10] > args.time_to:
                    continue
            if args.search:
                search_text = json.dumps(entry, ensure_ascii=False).lower()
                if args.search.lower() not in search_text:
                    continue

            all_entries.append(entry)

    all_entries.sort(key=lambda e: e.get("time", ""))
    if args.limit > 0:
        all_entries = all_entries[:args.limit]

    # 输出
    if args.json:
        print(json.dumps(all_entries, ensure_ascii=False, indent=2))
    else:
        if not all_entries:
            print("暂无匹配的操作记录")
            return

        stats = {}
        for e in all_entries:
            cat = e.get("cat", -1)
            stats[cat] = stats.get(cat, 0) + 1

        print(f"=== 操作记录 ({len(all_entries)} 条) ===\n")

        for cid in sorted(stats.keys()):
            name, icon = CATEGORIES.get(cid, ("未知", "❓"))
            print(f"  {icon} {name}: {stats[cid]} 条")
        print()

        current_date = None
        for entry in all_entries:
            entry_date = entry.get("time", "")[:10]
            if entry_date != current_date:
                current_date = entry_date
                print(f"\n--- {entry_date} ---\n")
            print(f"  {format_log_entry(entry)}")


if __name__ == "__main__":
    main()
