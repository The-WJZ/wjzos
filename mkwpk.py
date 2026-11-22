#!/usr/bin/env python3
"""
mkwpk.py — WJZOS .wpk 打包工具
交互式运行，按提示依次选择打包类型、源码位置、包名和开发者名称。

按照 WPK v1 格式打包:
  Header (64B) + compress(manifest.toml) + compress(tar payload)

压缩数据格式与 C 端 libwjz 一致：
  每段压缩数据前有 4 字节魔数 ("ZSTD" 或 "ZLIB") + 实际压缩内容
"""
import struct, zlib, subprocess, sys, os, tempfile

WPK_MAGIC = b"WPK\x00"
WPK_V1    = 1
HDR_SIZE  = 64

# [FIX #1] 与 C 端 wpk-compress.c 一致的魔数前缀
MAGIC_ZSTD = b"ZSTD"
MAGIC_ZLIB = b"ZLIB"
MAGIC_7Z__ = b"7Z__"


def _check_src_dir(src_dir: str) -> bool:
    """[FIX #5] 验证源目录"""
    if not os.path.isdir(src_dir):
        print(f"错误: 源目录不存在或不是目录: {src_dir}")
        return False
    manifest = os.path.join(src_dir, "manifest.toml")
    if not os.path.exists(manifest):
        print(f"错误: 找不到 {manifest}")
        return False
    return True


def zstd_compress(data: bytes) -> bytes:
    """
    用 zstd CLI 压缩，返回格式: "ZSTD" + zstd_compressed_data
    与 C 端 wpk_compress() 输出格式一致。
    """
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
        # [FIX #1] 添加 "ZSTD" 魔数前缀，与 C 端 wpk_compress 一致
        return MAGIC_ZSTD + compressed
    finally:
        # [FIX #2] 确保临时文件被清理，即使发生异常
        if src and os.path.exists(src):
            os.unlink(src)
        if dst and os.path.exists(dst):
            os.unlink(dst)


def zlib_compress(data: bytes) -> bytes:
    """
    备用：用 Python 内置 zlib 压缩（无需外部 zstd 工具）。
    返回格式: "ZLIB" + zlib_compressed_data
    """
    compressed = zlib.compress(data, zlib.Z_BEST_COMPRESSION)
    return MAGIC_ZLIB + compressed


def compress_data(data: bytes) -> bytes:
    """压缩数据，优先 zstd，不可用时回退到 zlib"""
    try:
        return zstd_compress(data)
    except (FileNotFoundError, subprocess.CalledProcessError) as e:
        print(f"  zstd 不可用 ({e})，回退到 zlib 压缩")
        return zlib_compress(data)


def lzma_compress(data: bytes, level: int = 6) -> bytes:
    """
    用 LZMA2 (7-Zip 内核) 压缩，返回格式: "7Z__" + lzma2_compressed_data
    与 C 端 wpk_compress_7z() 输出格式一致。
    """
    import lzma
    # LZMA2 预设: 0-9 映射到压缩级别
    preset = min(max(level, 0), 9)
    compressed = lzma.compress(data, format=lzma.FORMAT_ALONE,
                                preset=preset)
    return MAGIC_7Z__ + compressed


def compress_data_7z(data: bytes, level: int = 6) -> bytes:
    """7z 压缩，失败时回退到 zlib"""
    try:
        return lzma_compress(data, level)
    except ImportError:
        print("  lzma 模块不可用，回退到 zlib 压缩")
        return zlib_compress(data)
    except Exception as e:
        print(f"  7z 压缩失败 ({e})，回退到 zlib 压缩")
        return zlib_compress(data)


def crc32_header(hdr_bytes: bytes) -> int:
    """CRC32 of header bytes 0..0x37 (前56字节)"""
    return zlib.crc32(hdr_bytes[:0x38]) & 0xFFFFFFFF


def make_tar(src_dir: str) -> bytes:
    """打包源目录为 tar (排除 manifest.toml 和 .git)"""
    tar_path = None
    try:
        with tempfile.NamedTemporaryFile(delete=False, suffix=".tar") as f:
            tar_path = f.name
        subprocess.run(
            ["tar", "cf", tar_path,
             "--exclude=manifest.toml", "--exclude=.git",
             "--exclude=__pycache__", "-C", src_dir, "."],
            check=True, capture_output=True)
        with open(tar_path, "rb") as f:
            return f.read()
    finally:
        # [FIX #2] 确保临时文件被清理
        if tar_path and os.path.exists(tar_path):
            os.unlink(tar_path)


def parse_manifest(manifest_raw: bytes):
    """
    [FIX #3][FIX #4] 安全解析 manifest.toml，容错处理。
    """
    name, version, release = "unknown", "0.0.0", 1
    try:
        text = manifest_raw.decode("utf-8", errors="replace")
    except Exception:
        return name, version, release

    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#") or line.startswith("["):
            continue
        if "=" not in line:
            continue
        key, val = line.split("=", 1)
        key = key.strip()
        val = val.strip().strip('"')
        if key == "name":
            name = val
        elif key == "version":
            version = val
        elif key == "release":
            try:
                release = int(val)
            except ValueError:
                pass  # [FIX #4] 非法整数时保持默认值 1
    return name, version, release


def build_wpk(src_dir: str, output: str = None) -> bool:
    # [FIX #5] 前置验证
    if not _check_src_dir(src_dir):
        return False

    manifest_path = os.path.join(src_dir, "manifest.toml")
    with open(manifest_path, "rb") as f:
        manifest_raw = f.read()

    name, version, release = parse_manifest(manifest_raw)

    if not output:
        output = f"{name}-{version}-{release}.wpk"

    # [FIX #5] 验证输出路径可写
    out_dir = os.path.dirname(output) or "."
    if not os.path.isdir(out_dir):
        print(f"错误: 输出目录不存在: {out_dir}")
        return False

    print(f"  打包: {name} v{version}-{release}")

    # 压缩 manifest
    m_compressed = compress_data(manifest_raw)
    print(f"  Manifest: {len(manifest_raw)} → {len(m_compressed)} bytes "
          f"(含4字节魔数头)")

    # 打包并压缩 payload
    tar_data = make_tar(src_dir)
    p_compressed = compress_data(tar_data)
    print(f"  Payload: {len(tar_data)} → {len(p_compressed)} bytes "
          f"(含4字节魔数头)")

    # 构建 header
    m_off = HDR_SIZE
    p_off = m_off + len(m_compressed)
    s_off = p_off + len(p_compressed)

    flags = 0  # WPK_FLAG_COMPRESS_ZSTD = 0
    header = struct.pack("<4sBBH", WPK_MAGIC, WPK_V1, flags, 0)
    header += struct.pack("<Q", m_off)
    header += struct.pack("<Q", len(m_compressed))
    header += struct.pack("<Q", p_off)
    header += struct.pack("<Q", len(p_compressed))
    header += struct.pack("<Q", s_off)   # signature_offset (无签名)
    header += struct.pack("<Q", 0)       # signature_length
    # CRC32 (基于前56字节，CRC 字段本身不在计算范围内)
    crc = crc32_header(header)
    header += struct.pack("<I", crc)
    header += b"\x00" * 4  # padding to 64 bytes

    assert len(header) == HDR_SIZE, f"Header size mismatch: {len(header)}"

    with open(output, "wb") as f:
        f.write(header)
        f.write(m_compressed)
        f.write(p_compressed)

    sz = os.path.getsize(output)
    print(f"  输出: {output} ({sz} bytes)")
    return True


FILE_TYPES = {
    "1":  ("C",        ".C.wpk",      "C 语言源码包（可编辑）"),
    "2":  ("J",        ".J.wpk",      "Java 源码包（可编辑）"),
    "3":  ("JS",       ".JS.wpk",     "JavaScript 源码包（可编辑）"),
    "4":  ("P",        ".P.wpk",      "Python 源码包（可编辑）"),
    "5":  ("bin",      ".wpk",        "编译成品包（禁止编辑）"),
    "6":  ("apk",      ".wpk",        "Android APK 转换为 WPK"),
    # ─── 多语言运行时包 ───
    "7":  ("python",   ".py.wpk",     "Python 解释型包"),
    "8":  ("node",     ".js.wpk",     "Node.js 解释型包"),
    "9":  ("ruby",     ".rb.wpk",     "Ruby 解释型包"),
    "10": ("go",       ".go.wpk",     "Go 编译型包"),
    "11": ("rust",     ".rs.wpk",     "Rust 编译型包"),
    "12": ("java",     ".java.wpk",   "Java 编译型包"),
    "13": ("lua",      ".lua.wpk",    "Lua 解释型包"),
    "14": ("php",      ".php.wpk",    "PHP 解释型包"),
    "15": ("perl",     ".pl.wpk",     "Perl 解释型包"),
    "16": ("dotnet",   ".cs.wpk",     ".NET (C#) 编译型包"),
    "17": ("haskell",  ".hs.wpk",     "Haskell 编译型包"),
    "18": ("elixir",   ".ex.wpk",     "Elixir 解释型包"),
    "19": ("swift",    ".swift.wpk",  "Swift 编译型包"),
    "20": ("bash",     ".sh.wpk",     "Bash/Shell 脚本包"),
    "21": ("r",        ".r.wpk",      "R 解释型包"),
    "22": ("julia",    ".jl.wpk",     "Julia 解释型包"),
    "23": ("scala",    ".scala.wpk",  "Scala 编译型包 (JVM)"),
    "24": ("kotlin",   ".kt.wpk",     "Kotlin 编译型包 (JVM)"),
    "25": ("dart",     ".dart.wpk",   "Dart 编译型包"),
    "26": ("zig",      ".zig.wpk",    "Zig 编译型包"),
    "27": ("nim",      ".nim.wpk",    "Nim 编译型包"),
    "28": ("crystal",  ".cr.wpk",     "Crystal 编译型包"),
    "29": ("v",        ".v.wpk",      "V 编译型包"),
    "30": ("odin",     ".odin.wpk",   "Odin 编译型包"),
    "31": ("mojo",     ".mojo.wpk",   "Mojo 编译型包"),
    # ─── 7z 压缩模式 ───
    "32": ("bin7z",    ".7z.wpk",     "编译成品包（7z 极限压缩）"),
}

BANNED_DEVELOPERS = {"the-wjz"}


def compile_source(src_dir: str) -> str:
    """
    编译源码，返回编译产物目录路径。
    优先使用 build-phone.sh，不存在则尝试 meson。
    """
    build_script = os.path.join(src_dir, "build-phone.sh")
    meson_build = os.path.join(src_dir, "meson.build")

    if os.path.exists(build_script):
        print("  正在编译 (build-phone.sh local)...")
        result = subprocess.run(
            ["bash", build_script, "local"],
            cwd=src_dir, capture_output=True, text=True
        )
        if result.returncode != 0:
            print(f"  ✗ 编译失败:\n{result.stderr}")
            sys.exit(1)
        print("  ✓ 编译完成")
        # 编译产物通常在 destdir-aarch64/
        destdir = os.path.join(src_dir, "destdir-aarch64")
        if os.path.isdir(destdir):
            return destdir
        return src_dir

    elif os.path.exists(meson_build):
        build_dir = os.path.join(src_dir, "builddir")
        print("  正在编译 (meson)...")
        # meson setup
        r1 = subprocess.run(
            ["meson", "setup", build_dir],
            cwd=src_dir, capture_output=True, text=True
        )
        if r1.returncode != 0:
            # builddir 可能已存在，尝试 reconfigure
            r1 = subprocess.run(
                ["meson", "setup", "--reconfigure", build_dir],
                cwd=src_dir, capture_output=True, text=True
            )
        # meson compile
        r2 = subprocess.run(
            ["meson", "compile", "-C", build_dir],
            cwd=src_dir, capture_output=True, text=True
        )
        if r2.returncode != 0:
            print(f"  ✗ 编译失败:\n{r2.stderr}")
            sys.exit(1)
        print("  ✓ 编译完成")
        return build_dir

    else:
        print("  ✗ 找不到编译脚本 (build-phone.sh 或 meson.build)")
        sys.exit(1)


def interactive_select_file_type() -> tuple:
    """步骤 1: 选择打包文件类型，返回 (类型标识, 文件扩展名)"""
    print("=" * 40)
    print("请选择打包文件类型:")
    print("=" * 40)
    for key, (typeid, ext, desc) in FILE_TYPES.items():
        print(f"  {key}. {ext} — {desc}")
    print()
    while True:
        choice = input("请输入选项编号: ").strip()
        if choice in FILE_TYPES:
            typeid, ext, desc = FILE_TYPES[choice]
            print(f"  ✓ 已选择: {ext} — {desc}\n")
            return typeid, ext
        print("  ✗ 无效选项，请重新输入。")


def interactive_select_source() -> str:
    """步骤 2: 选择源码位置（文件夹）"""
    print("=" * 40)
    print("请选择源码位置（文件夹）:")
    print("=" * 40)
    while True:
        path = input("请输入源码目录路径: ").strip()
        if not path:
            print("  ✗ 路径不能为空。")
            continue
        path = os.path.expanduser(path)
        if not os.path.isdir(path):
            print(f"  ✗ 目录不存在或不是目录: {path}")
            continue
        manifest = os.path.join(path, "manifest.toml")
        if not os.path.exists(manifest):
            print(f"  ✗ 该目录下找不到 manifest.toml: {manifest}")
            continue
        print(f"  ✓ 源码目录: {path}\n")
        return path


def interactive_input_package_name() -> str:
    """步骤 3: 输入包名（大于10个字母）"""
    print("=" * 40)
    print("请输入包名（大于10个字母）:")
    print("=" * 40)
    while True:
        name = input("包名: ").strip()
        if len(name) <= 10:
            print(f"  ✗ 包名长度必须大于10个字母，当前 {len(name)} 个。")
            continue
        if not name.isalpha():
            print("  ✗ 包名只能包含字母。")
            continue
        print(f"  ✓ 包名: {name}\n")
        return name


def interactive_input_developer() -> str:
    """步骤 4: 输入开发者名称（不能为 the-wjz）"""
    print("=" * 40)
    print("请输入开发者名称:")
    print("=" * 40)
    while True:
        dev = input("开发者名称: ").strip()
        if not dev:
            print("  ✗ 开发者名称不能为空。")
            continue
        if dev.lower() in BANNED_DEVELOPERS:
            print("  ✗ 该开发者名称已被禁止使用，请更换。")
            continue
        print(f"  ✓ 开发者: {dev}\n")
        return dev


def interactive_select_apk() -> str:
    """APK 模式: 选择 APK 文件"""
    print("=" * 40)
    print("请选择 APK 文件:")
    print("=" * 40)
    while True:
        path = input("请输入 APK 文件路径: ").strip()
        if not path:
            print("  ✗ 路径不能为空。")
            continue
        path = os.path.expanduser(path)
        if not os.path.isfile(path):
            print(f"  ✗ 文件不存在: {path}")
            continue
        if not path.lower().endswith(".apk"):
            print(f"  ⚠ 文件扩展名不是 .apk，是否继续？(y/n)")
            confirm = input("  > ").strip().lower()
            if confirm != "y":
                continue
        print(f"  ✓ APK 文件: {path}\n")
        return path


def build_wpk_interactive():
    """交互式打包流程"""
    print()
    print("╔══════════════════════════════════════╗")
    print("║     WJZOS .wpk 打包工具 v1.0        ║")
    print("╚══════════════════════════════════════╝")
    print()

    # 步骤 1: 选择打包文件类型
    type_id, file_ext = interactive_select_file_type()

    # APK 转换模式: 走独立流程
    if type_id == "apk":
        apk_path = interactive_select_apk()
        developer = interactive_input_developer()
        print("=" * 40)
        print("开始转换 APK → WPK...")
        print("=" * 40)

        # 导入 apk2wpk 模块
        import importlib.util
        apk2wpk_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "apk2wpk.py")
        if not os.path.exists(apk2wpk_path):
            print(f"  ✗ 找不到 apk2wpk.py: {apk2wpk_path}")
            sys.exit(1)
        spec = importlib.util.spec_from_file_location("apk2wpk", apk2wpk_path)
        apk2wpk = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(apk2wpk)

        success = apk2wpk.apk_to_wpk(
            apk_path=apk_path,
            author=developer,
            compress_mode="zlib",
        )
        if success:
            print("  ✓ APK 转换完成!")
        else:
            print("  ✗ APK 转换失败")
            sys.exit(1)
        return

    # 步骤 2: 选择源码位置
    src_dir = interactive_select_source()

    # 步骤 3: 输入包名
    pkg_name = interactive_input_package_name()

    # 步骤 4: 输入开发者名称
    developer = interactive_input_developer()

    # bin 类型需要先编译
    package_dir = src_dir
    if type_id == "bin":
        print("=" * 40)
        print("开始编译...")
        print("=" * 40)
        package_dir = compile_source(src_dir)
        print(f"  编译产物目录: {package_dir}")
        print()

    # 开始打包
    print("=" * 40)
    print("开始打包...")
    print("=" * 40)
    print(f"  包类型:    {file_ext}")
    print(f"  源码目录:  {src_dir}")
    if package_dir != src_dir:
        print(f"  产物目录:  {package_dir}")
    print(f"  包名:      {pkg_name}")
    print(f"  开发者:    {developer}")
    print()

    # 压缩策略: bin=zstd, bin7z=7z, 其他=zlib
    if type_id == "bin7z":
        compress_fn = lambda d: compress_data_7z(d, 9)
        type_id = "bin"  # 包类型仍是 bin
    elif type_id == "bin":
        compress_fn = zstd_compress
    else:
        compress_fn = zlib_compress

    # 读取 manifest 并更新包名和开发者
    manifest_path = os.path.join(src_dir, "manifest.toml")
    with open(manifest_path, "rb") as f:
        manifest_raw = f.read()

    # 更新 manifest 中的 name 字段
    manifest_text = manifest_raw.decode("utf-8", errors="replace")
    lines = manifest_text.splitlines()
    new_lines = []
    name_replaced = False
    for line in lines:
        stripped = line.strip()
        if stripped.startswith("name") and "=" in stripped:
            new_lines.append(f'name = "{pkg_name}"')
            name_replaced = True
        else:
            new_lines.append(line)
    if not name_replaced:
        new_lines.insert(0, f'name = "{pkg_name}"')
    # 添加 developer 和 type 字段
    new_lines.append(f'developer = "{developer}"')
    new_lines.append(f'type = "native"')

    # 多语言运行时包: 在 [runtime] section 中添加 language 字段
    LANG_RUNTIME_TYPES = {"python", "node", "ruby", "go", "rust", "java",
                          "lua", "php", "perl", "dotnet", "haskell",
                          "elixir", "swift", "bash", "r", "julia",
                          "scala", "kotlin", "dart", "zig", "nim",
                          "crystal", "v", "odin", "mojo"}
    if type_id in LANG_RUNTIME_TYPES:
        # 确保有 [runtime] section
        has_runtime = any('[' in l and 'runtime' in l.lower() for l in new_lines)
        if not has_runtime:
            new_lines.append('')
            new_lines.append('[runtime]')
        # 添加 language 字段（在 [runtime] section 末尾）
        # 查找 [runtime] section 的位置，在其后插入
        runtime_idx = -1
        for i, l in enumerate(new_lines):
            stripped = l.strip()
            if stripped == '[runtime]':
                runtime_idx = i
                break
        if runtime_idx >= 0:
            # 在 [runtime] section 的最后一个字段后插入
            insert_idx = runtime_idx + 1
            while insert_idx < len(new_lines):
                s = new_lines[insert_idx].strip()
                if not s or s.startswith('#') or s.startswith('['):
                    break
                insert_idx += 1
            new_lines.insert(insert_idx, f'language = "{type_id}"')
        else:
            new_lines.append(f'language = "{type_id}"')

    manifest_raw = "\n".join(new_lines).encode("utf-8")

    name, version, release = parse_manifest(manifest_raw)
    output = f"{pkg_name}-{version}-{release}{file_ext}"

    print(f"  打包: {name} v{version}-{release}")

    # 压缩 manifest
    m_compressed = compress_fn(manifest_raw)
    print(f"  Manifest: {len(manifest_raw)} → {len(m_compressed)} bytes")

    # 打包并压缩 payload（bin 模式使用编译产物目录）
    tar_data = make_tar(package_dir)
    p_compressed = compress_fn(tar_data)
    print(f"  Payload: {len(tar_data)} → {len(p_compressed)} bytes")

    # 构建 header
    m_off = HDR_SIZE
    p_off = m_off + len(m_compressed)
    s_off = p_off + len(p_compressed)

    # flags: 0=zstd, 1=lz4, 2=7z(LZMA2)
    if file_ext == ".7z.wpk":
        flags = 2  # WPK_FLAG_COMPRESS_7Z
    elif type_id == "bin":
        flags = 0  # WPK_FLAG_COMPRESS_ZSTD
    else:
        flags = 1  # WPK_FLAG_COMPRESS_LZ4
    header = struct.pack("<4sBBH", WPK_MAGIC, WPK_V1, flags, 0)
    header += struct.pack("<Q", m_off)
    header += struct.pack("<Q", len(m_compressed))
    header += struct.pack("<Q", p_off)
    header += struct.pack("<Q", len(p_compressed))
    header += struct.pack("<Q", s_off)
    header += struct.pack("<Q", 0)
    crc = crc32_header(header)
    header += struct.pack("<I", crc)
    header += b"\x00" * 4

    assert len(header) == HDR_SIZE

    with open(output, "wb") as f:
        f.write(header)
        f.write(m_compressed)
        f.write(p_compressed)

    sz = os.path.getsize(output)
    print()
    print(f"  ✓ 打包完成: {output} ({sz} bytes)")
    print()


if __name__ == "__main__":
    build_wpk_interactive()
