#!/usr/bin/env python3
"""
apk2wpk.py — 将 Android APK 直接转换为 WJZOS .wpk 包

用法:
  python3 apk2wpk.py <input.apk> [-o output.wpk] [--name 包名] [--author 作者]

支持:
  - 自动从 APK 中提取包名、版本号、应用名
  - 无需 aapt/aapt2，纯 Python 解析 AndroidManifest.xml
  - 生成符合 WPK v1 格式的 .wpk 文件（type=android）
"""
import struct
import zlib
import subprocess
import sys
import os
import tempfile
import zipfile
import re
import argparse


# ─── WPK 常量 ────────────────────────────────────────────────────────────────

WPK_MAGIC = b"WPK\x00"
WPK_V1    = 1
HDR_SIZE  = 64

MAGIC_ZSTD = b"ZSTD"
MAGIC_ZLIB = b"ZLIB"


# ─── APK 解析 ────────────────────────────────────────────────────────────────

# Android Binary XML 字符串表解析
# 参考: https://android.googlesource.com/platform/frameworks/base/+/master/libs/androidfw/include/androidfw/ResourceTypes.h

RES_NULL_TYPE               = 0x0000
RES_STRING_POOL_TYPE        = 0x0001
RES_TABLE_TYPE              = 0x0002
RES_XML_TYPE                = 0x0003
RES_XML_START_NAMESPACE_TYPE = 0x0100
RES_XML_END_NAMESPACE_TYPE   = 0x0101
RES_XML_START_ELEMENT_TYPE  = 0x0102
RES_XML_END_ELEMENT_TYPE    = 0x0103
RES_XML_CDATA_TYPE          = 0x0104
RES_XML_RESOURCE_MAP_TYPE   = 0x0180

# Android 属性 resource ID
ATTR_NAMESPACE   = 0x01010000
ATTR_PACKAGE     = 0x0101021b  # 不直接用，从 manifest 解析
ATTR_VERSIONCODE = 0x0101021b
ATTR_VERSIONNAME = 0x0101021c


class ApkInfo:
    """从 APK 中提取的应用信息"""
    def __init__(self):
        self.package_name = ""
        self.version_code = "1"
        self.version_name = "1.0.0"
        self.app_label = ""
        self.min_sdk = ""
        self.target_sdk = ""


def _read_u16(data, off):
    return struct.unpack_from("<H", data, off)[0]

def _read_u32(data, off):
    return struct.unpack_from("<I", data, off)[0]

def _read_i32(data, off):
    return struct.unpack_from("<i", data, off)[0]


def _parse_string_pool(data, offset):
    """
    解析 Android Binary XML 中的 StringPool chunk。
    返回字符串列表。
    """
    type_id = _read_u16(data, offset)
    if type_id != RES_STRING_POOL_TYPE:
        return []

    header_size = _read_u16(data, offset + 2)
    chunk_size = _read_u32(data, offset + 4)
    string_count = _read_u32(data, offset + 8)
    style_count = _read_u32(data, offset + 12)
    flags = _read_u32(data, offset + 16)
    strings_start = _read_u32(data, offset + 20)
    styles_start = _read_u32(data, offset + 24)

    is_utf8 = (flags & (1 << 8)) != 0

    # 字符串偏移表
    offsets_start = offset + 28
    strings_data_start = offset + strings_start

    result = []
    for i in range(string_count):
        str_offset = _read_u32(data, offsets_start + i * 4)
        abs_off = strings_data_start + str_offset

        if is_utf8:
            # UTF-8: charsize(1byte) + bytelen(1or2bytes) + data + null
            char_len = data[abs_off]
            abs_off += 1
            if char_len & 0x80:
                char_len = ((char_len & 0x7F) << 8) | data[abs_off]
                abs_off += 1
            byte_len = data[abs_off]
            abs_off += 1
            if byte_len & 0x80:
                byte_len = ((byte_len & 0x7F) << 8) | data[abs_off]
                abs_off += 1
            try:
                s = data[abs_off:abs_off + byte_len].decode("utf-8", errors="replace")
            except:
                s = ""
        else:
            # UTF-16: bytelen(2bytes) + data(UTF-16LE) + null(2bytes)
            char_len = _read_u16(data, abs_off)
            abs_off += 2
            if char_len & 0x8000:
                char_len = ((char_len & 0x7FFF) << 16) | _read_u16(data, abs_off)
                abs_off += 2
            try:
                s = data[abs_off:abs_off + char_len * 2].decode("utf-16-le", errors="replace")
            except:
                s = ""

        result.append(s)

    return result


def _parse_resource_map(data, offset, count):
    """解析 ResourceMap，返回 resource ID 列表"""
    type_id = _read_u16(data, offset)
    if type_id != RES_XML_RESOURCE_MAP_TYPE:
        return []
    ids = []
    for i in range(count):
        ids.append(_read_u32(data, offset + 8 + i * 4))
    return ids


def parse_apk_manifest(apk_path):
    """
    解析 APK 中的 AndroidManifest.xml（二进制格式），
    提取 package、versionCode、versionName、application label。
    """
    info = ApkInfo()

    with zipfile.ZipFile(apk_path, 'r') as zf:
        # 读取二进制 AndroidManifest.xml
        manifest_data = zf.read("AndroidManifest.xml")

        # 尝试用 aapt2 获取信息（如果可用）
        if _try_aapt2(apk_path, info):
            return info

        # 尝试用 aapt 获取信息（如果可用）
        if _try_aapt(apk_path, info):
            return info

        # 纯 Python 解析二进制 XML
        _parse_binary_manifest(manifest_data, info)

        # 尝试从 APK 文件名推断应用名
        if not info.app_label:
            basename = os.path.splitext(os.path.basename(apk_path))[0]
            info.app_label = basename

    return info


def _try_aapt2(apk_path, info):
    """尝试用 aapt2 解析"""
    try:
        result = subprocess.run(
            ["aapt2", "dump", "badging", apk_path],
            capture_output=True, text=True, timeout=10
        )
        if result.returncode != 0:
            return False

        for line in result.stdout.splitlines():
            if line.startswith("package:"):
                # package: name='com.example' versionCode='1' versionName='1.0'
                m = re.search(r"name='([^']*)'", line)
                if m:
                    info.package_name = m.group(1)
                m = re.search(r"versionCode='([^']*)'", line)
                if m:
                    info.version_code = m.group(1)
                m = re.search(r"versionName='([^']*)'", line)
                if m:
                    info.version_name = m.group(1)
            elif line.startswith("application-label:"):
                info.app_label = line.split(":", 1)[1].strip().strip("'")
            elif line.startswith("sdkVersion:"):
                info.min_sdk = line.split(":", 1)[1].strip().strip("'")
            elif line.startswith("targetSdkVersion:"):
                info.target_sdk = line.split(":", 1)[1].strip().strip("'")

        return bool(info.package_name)
    except (FileNotFoundError, subprocess.TimeoutExpired):
        return False


def _try_aapt(apk_path, info):
    """尝试用 aapt 解析"""
    try:
        result = subprocess.run(
            ["aapt", "dump", "badging", apk_path],
            capture_output=True, text=True, timeout=10
        )
        if result.returncode != 0:
            return False

        for line in result.stdout.splitlines():
            if line.startswith("package:"):
                m = re.search(r"name='([^']*)'", line)
                if m:
                    info.package_name = m.group(1)
                m = re.search(r"versionCode='([^']*)'", line)
                if m:
                    info.version_code = m.group(1)
                m = re.search(r"versionName='([^']*)'", line)
                if m:
                    info.version_name = m.group(1)
            elif line.startswith("application-label:"):
                info.app_label = line.split(":", 1)[1].strip().strip("'")
            elif line.startswith("sdkVersion:"):
                info.min_sdk = line.split(":", 1)[1].strip().strip("'")
            elif line.startswith("targetSdkVersion:"):
                info.target_sdk = line.split(":", 1)[1].strip().strip("'")

        return bool(info.package_name)
    except (FileNotFoundError, subprocess.TimeoutExpired):
        return False


def _parse_text_manifest(text, info):
    """解析文本格式的 AndroidManifest.xml（用于测试 APK 或非标准打包）"""
    # 提取 package 属性
    m = re.search(r'<manifest[^>]*\bpackage\s*=\s*"([^"]*)"', text)
    if m:
        info.package_name = m.group(1)

    # 提取 versionCode
    m = re.search(r'android:versionCode\s*=\s*"([^"]*)"', text)
    if m:
        info.version_code = m.group(1)

    # 提取 versionName
    m = re.search(r'android:versionName\s*=\s*"([^"]*)"', text)
    if m:
        info.version_name = m.group(1)

    # 提取 application label
    m = re.search(r'<application[^>]*android:label\s*=\s*"([^"]*)"', text)
    if m:
        val = m.group(1)
        if not val.startswith("@"):
            info.app_label = val

    # 提取 minSdkVersion
    m = re.search(r'android:minSdkVersion\s*=\s*"([^"]*)"', text)
    if m:
        info.min_sdk = m.group(1)

    # 提取 targetSdkVersion
    m = re.search(r'android:targetSdkVersion\s*=\s*"([^"]*)"', text)
    if m:
        info.target_sdk = m.group(1)


def _parse_binary_manifest(data, info):
    """
    纯 Python 解析 Android Binary XML 格式的 AndroidManifest.xml。
    提取 manifest 标签的 package、android:versionCode、android:versionName
    和 application 标签的 android:label。
    """
    if len(data) < 8:
        return

    # 先检查是否是文本 XML（某些测试 APK 可能使用文本格式）
    try:
        text = data.decode("utf-8", errors="strict")
        if "<manifest" in text:
            _parse_text_manifest(text, info)
            return
    except (UnicodeDecodeError, ValueError):
        pass

    # 解析 XML header
    type_id = _read_u16(data, 0)
    header_size = _read_u16(data, 2)
    chunk_size = _read_u32(data, 4)

    if type_id != RES_XML_TYPE:
        return

    offset = 8  # 跳过 XML header
    strings = []
    resource_ids = []

    while offset < len(data) - 4:
        if offset + 8 > len(data):
            break

        chunk_type = _read_u16(data, offset)
        chunk_header_size = _read_u16(data, offset + 2)
        chunk_total_size = _read_u32(data, offset + 4)

        if chunk_total_size < 8 or offset + chunk_total_size > len(data):
            break

        if chunk_type == RES_STRING_POOL_TYPE:
            strings = _parse_string_pool(data, offset)

        elif chunk_type == RES_XML_RESOURCE_MAP_TYPE:
            # 计算 resource map 中的条目数
            attr_count = (chunk_total_size - chunk_header_size) // 4
            # resource map 之后紧跟的 string 数量
            # 我们需要从 string pool 的 count 推算
            if strings:
                resource_ids = _parse_resource_map(data, offset, min(attr_count, len(strings)))

        elif chunk_type == RES_XML_START_ELEMENT_TYPE:
            # 解析元素
            if chunk_header_size < 20:
                offset += chunk_total_size
                continue

            # line number (4) + comment (4) + ns (4) + name (4) + attrStart (2) + attrSize (2) + attrCount (2) + idIndex (2) + classIndex (2) + styleIndex (2)
            elem_start = offset + chunk_header_size
            if elem_start + 20 > len(data):
                break

            ns_index = _read_i32(data, offset + 16)    # namespace string index (-1 = none)
            name_index = _read_i32(data, offset + 20)   # element name string index
            attr_start = _read_u16(data, offset + 24)
            attr_size = _read_u16(data, offset + 26)
            attr_count = _read_u16(data, offset + 28)

            elem_name = strings[name_index] if 0 <= name_index < len(strings) else ""

            # 解析属性
            attrs = {}
            attr_base = offset + chunk_header_size + attr_start
            for i in range(attr_count):
                a_off = attr_base + i * attr_size
                if a_off + 20 > len(data):
                    break
                a_ns = _read_i32(data, a_off)        # namespace string index
                a_name = _read_i32(data, a_off + 4)  # name string index
                a_raw = _read_i32(data, a_off + 8)   # rawValue string index
                a_type = _read_u16(data, a_off + 16)  # typed value type
                a_data = _read_i32(data, a_off + 18)  # typed value data

                attr_name = strings[a_name] if 0 <= a_name < len(strings) else ""

                # 获取值
                if a_raw >= 0 and a_raw < len(strings):
                    attr_val = strings[a_raw]
                elif a_type == 3:  # TYPE_STRING
                    attr_val = strings[a_data] if 0 <= a_data < len(strings) else ""
                elif a_type == 0x10:  # TYPE_INT_DEC
                    attr_val = str(a_data)
                elif a_type == 0x11:  # TYPE_INT_HEX
                    attr_val = str(a_data)
                else:
                    attr_val = str(a_data)

                attrs[attr_name] = attr_val

            # 从 manifest 标签提取信息
            if elem_name == "manifest":
                if "package" in attrs:
                    info.package_name = attrs["package"]
                if "versionCode" in attrs:
                    info.version_code = attrs["versionCode"]
                if "versionName" in attrs:
                    info.version_name = attrs["versionName"]
                # android:versionCode 的完整命名空间形式
                for k, v in attrs.items():
                    if "versionCode" in k:
                        info.version_code = v
                    elif "versionName" in k:
                        info.version_name = v

            # 从 application 标签提取 label
            if elem_name == "application":
                for k, v in attrs.items():
                    if "label" in k.lower():
                        # 可能是 @resource 或字符串
                        if not v.startswith("@"):
                            info.app_label = v
                        break

        elif chunk_type == RES_XML_START_NAMESPACE_TYPE:
            pass  # 跳过 namespace
        elif chunk_type == RES_XML_END_NAMESPACE_TYPE:
            pass
        elif chunk_type == RES_XML_END_ELEMENT_TYPE:
            pass

        offset += chunk_total_size


# ─── WPK 打包 ────────────────────────────────────────────────────────────────

def zstd_compress(data):
    """用 zstd CLI 压缩"""
    src = None
    dst = None
    try:
        with tempfile.NamedTemporaryFile(delete=False, suffix=".bin") as f:
            f.write(data)
            src = f.name
        dst = src + ".zst"
        subprocess.run(["zstd", "-19", "-f", "-o", dst, src],
                       check=True, capture_output=True)
        with open(dst, "rb") as f:
            compressed = f.read()
        return MAGIC_ZSTD + compressed
    finally:
        if src and os.path.exists(src):
            os.unlink(src)
        if dst and os.path.exists(dst):
            os.unlink(dst)


def zlib_compress(data):
    """Python 内置 zlib 压缩（无需外部工具）"""
    compressed = zlib.compress(data, zlib.Z_BEST_COMPRESSION)
    return MAGIC_ZLIB + compressed


def compress_data(data):
    """压缩数据，优先 zstd，不可用时回退到 zlib"""
    try:
        return zstd_compress(data)
    except (FileNotFoundError, subprocess.CalledProcessError):
        return zlib_compress(data)


def crc32_header(hdr_bytes):
    """CRC32 of header bytes 0..0x37"""
    return zlib.crc32(hdr_bytes[:0x38]) & 0xFFFFFFFF


def sanitize_name(name):
    """将包名转换为合法的 WPK 包名（只保留字母数字和点）"""
    # 去掉非法字符，只保留字母、数字、点、下划线
    clean = re.sub(r'[^a-zA-Z0-9._]', '', name)
    # 如果太短，用 app 前缀
    if len(clean) < 3:
        clean = "app" + clean
    return clean


def apk_to_wpk(apk_path, output=None, pkg_name=None, author=None, compress_mode="zlib"):
    """
    将 APK 文件转换为 WPK 包。

    参数:
      apk_path:     APK 文件路径
      output:       输出 .wpk 文件路径（可选，自动生成）
      pkg_name:     自定义包名（可选，从 APK 提取）
      author:       开发者名称（可选）
      compress_mode: 压缩模式 "zstd" 或 "zlib"（默认 zlib，兼容性更好）
    """
    if not os.path.isfile(apk_path):
        print(f"✗ 文件不存在: {apk_path}")
        return False

    print(f"\n{'='*40}")
    print(f"  APK → WPK 转换工具")
    print(f"{'='*40}\n")

    # 1. 解析 APK 信息
    print("  正在解析 APK...")
    info = parse_apk_manifest(apk_path)

    if not info.package_name:
        # 从文件名推断
        basename = os.path.splitext(os.path.basename(apk_path))[0]
        info.package_name = sanitize_name(basename)
        print(f"  ⚠ 无法从 APK 提取包名，使用: {info.package_name}")
    else:
        print(f"  ✓ 包名: {info.package_name}")

    print(f"  ✓ 版本: {info.version_name} (code={info.version_code})")
    if info.app_label:
        print(f"  ✓ 应用名: {info.app_label}")
    if info.min_sdk:
        print(f"  ✓ 最低 SDK: {info.min_sdk}")

    # 2. 确定包名
    if pkg_name:
        name = pkg_name
    else:
        # 将 com.example.app 转换为 comexampleapp
        name = sanitize_name(info.package_name.replace(".", ""))

    if len(name) <= 10:
        # WPK 要求包名 > 10 字符
        name = "android" + name
    if len(name) <= 10:
        name = "appandroid" + name

    # 3. 准备 manifest.toml
    manifest_lines = [
        '[package]',
        f'name = "{name}"',
        f'version = "{info.version_name}"',
        f'release = {info.version_code}',
        f'description = "Android 应用: {info.app_label or info.package_name}"',
        f'author = "{author or "unknown"}"',
        'license = "proprietary"',
        'arch = "any"',
        'type = "android"',
        '',
        '[runtime]',
        f'exec = "bin/run-apk.sh"',
        '',
        '[android]',
        f'apk_path = "app.apk"',
        f'package_id = "{info.package_name}"',
    ]
    if info.min_sdk:
        manifest_lines.append(f'min_sdk = {info.min_sdk}')

    manifest_content = "\n".join(manifest_lines) + "\n"
    manifest_raw = manifest_content.encode("utf-8")

    # 4. 准备 payload: 将 APK 打包为 tar
    print("  正在打包 payload...")
    tar_path = None
    try:
        with tempfile.NamedTemporaryFile(delete=False, suffix=".tar", dir=".") as f:
            tar_path = f.name

        # 创建临时目录结构
        with tempfile.TemporaryDirectory() as tmpdir:
            # 复制 APK
            import shutil
            apk_dest = os.path.join(tmpdir, "app.apk")
            shutil.copy2(apk_path, apk_dest)

            # 创建启动脚本 - 不依赖特定运行时，由系统自行调度
            run_script = os.path.join(tmpdir, "bin", "run-apk.sh")
            os.makedirs(os.path.dirname(run_script), exist_ok=True)
            with open(run_script, "w") as f:
                f.write(f"""#!/bin/bash
# WJZOS Android APK 启动脚本
# 由 apk2wpk 自动生成，不绑定任何特定运行时
APK_DIR="$(cd "$(dirname "$0")/.." && pwd)"
APK="$APK_DIR/app.apk"
PKG="{info.package_name}"

# 由系统调度器统一管理，此脚本仅作为入口占位
# WJZOS 的 app-manager / launcher 会根据系统配置选择运行方式
if [ -n "$WJZOS_ANDROID_RUNTIME" ]; then
    exec "$WJZOS_ANDROID_RUNTIME" "$APK" "$@"
fi

echo "WPK Android package: $APK"
echo "Package: $PKG"
echo "APK path: $APK"
""")
            os.chmod(run_script, 0o755)

            # 打 tar
            subprocess.run(
                ["tar", "cf", tar_path, "-C", tmpdir, "."],
                check=True, capture_output=True
            )

        with open(tar_path, "rb") as f:
            tar_data = f.read()
    finally:
        if tar_path and os.path.exists(tar_path):
            os.unlink(tar_path)

    print(f"  ✓ Payload: {len(tar_data)} bytes")

    # 5. 压缩
    print(f"  正在压缩 (模式: {compress_mode})...")
    if compress_mode == "zstd":
        m_compressed = zstd_compress(manifest_raw)
        p_compressed = zstd_compress(tar_data)
    else:
        m_compressed = zlib_compress(manifest_raw)
        p_compressed = zlib_compress(tar_data)

    print(f"  ✓ Manifest: {len(manifest_raw)} → {len(m_compressed)} bytes")
    print(f"  ✓ Payload:  {len(tar_data)} → {len(p_compressed)} bytes")

    # 6. 构建 WPK header
    m_off = HDR_SIZE
    p_off = m_off + len(m_compressed)
    s_off = p_off + len(p_compressed)

    flags = 0 if compress_mode == "zstd" else 1  # 0=zstd, 1=zlib(非标准，但与 mkwpk.py 一致)
    header = struct.pack("<4sBBH", WPK_MAGIC, WPK_V1, flags, 0)
    header += struct.pack("<Q", m_off)
    header += struct.pack("<Q", len(m_compressed))
    header += struct.pack("<Q", p_off)
    header += struct.pack("<Q", len(p_compressed))
    header += struct.pack("<Q", s_off)   # signature_offset
    header += struct.pack("<Q", 0)       # signature_length
    crc = crc32_header(header)
    header += struct.pack("<I", crc)
    header += b"\x00" * 4  # padding to 64 bytes

    assert len(header) == HDR_SIZE, f"Header size mismatch: {len(header)}"

    # 7. 确定输出文件名
    if not output:
        safe_name = sanitize_name(info.package_name)
        output = f"{safe_name}-{info.version_name}.wpk"

    # 8. 写入文件
    with open(output, "wb") as f:
        f.write(header)
        f.write(m_compressed)
        f.write(p_compressed)

    file_size = os.path.getsize(output)
    apk_size = os.path.getsize(apk_path)
    ratio = (1 - file_size / apk_size) * 100 if apk_size > 0 else 0

    print(f"\n  ✓ 转换完成!")
    print(f"    输入: {apk_path} ({apk_size:,} bytes)")
    print(f"    输出: {output} ({file_size:,} bytes)")
    print(f"    压缩率: {ratio:.1f}%")
    print(f"    包名: {name}")
    print(f"    类型: android")
    print(f"    Android 包名: {info.package_name}")
    print()

    return True


# ─── 命令行入口 ──────────────────────────────────────────────────────────────

def main():
    parser = argparse.ArgumentParser(
        description="将 Android APK 转换为 WJZOS .wpk 包",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
示例:
  %(prog)s app.apk                    # 基本转换
  %(prog)s app.apk -o myapp.wpk       # 指定输出文件
  %(prog)s app.apk --name myandroidapp --author dev
  %(prog)s app.apk --compress zstd    # 使用 zstd 高压缩

说明:
  生成的 .wpk 包可通过 'wpk install <file.wpk>' 安装到 WJZOS。
  安装后由系统自动选择运行时运行 Android 应用。
"""
    )
    parser.add_argument("apk", help="输入的 APK 文件路径")
    parser.add_argument("-o", "--output", help="输出 .wpk 文件路径")
    parser.add_argument("--name", help="自定义 WPK 包名（默认从 APK 包名生成）")
    parser.add_argument("--author", default="unknown", help="开发者名称")
    parser.add_argument("--compress", choices=["zstd", "zlib"], default="zlib",
                        help="压缩模式: zlib(默认,兼容性好) 或 zstd(高压缩比)")

    args = parser.parse_args()

    if not os.path.isfile(args.apk):
        print(f"✗ 文件不存在: {args.apk}")
        sys.exit(1)

    success = apk_to_wpk(
        apk_path=args.apk,
        output=args.output,
        pkg_name=args.name,
        author=args.author,
        compress_mode=args.compress,
    )
    sys.exit(0 if success else 1)


if __name__ == "__main__":
    main()
