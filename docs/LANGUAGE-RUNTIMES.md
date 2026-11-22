# WJZOS 多语言运行时系统

WPK 包管理器内置 25 种语言运行时支持，语言包无需手动安装运行时——系统自动检测、自动安装、自动生成启动器。

---

## 支持的语言

| 语言 | 类型 | 入口文件 | 包管理器 | 扩展名 |
|------|------|---------|---------|--------|
| 🐍 Python | 解释型 | `main.py` | pip3 | `.py` |
| 📦 Node.js | 解释型 | `main.js` | npm | `.js` |
| 💎 Ruby | 解释型 | `main.rb` | gem | `.rb` |
| 🐹 Go | 编译型 | `main.go` | go | `.go` |
| 🦀 Rust | 编译型 | `main.rs` | cargo | `.rs` |
| ☕ Java | 编译型 | `Main.java` | mvn | `.java` |
| 🌙 Lua | 解释型 | `main.lua` | luarocks | `.lua` |
| 🐘 PHP | 解释型 | `main.php` | composer | `.php` |
| 🐪 Perl | 解释型 | `main.pl` | cpanm | `.pl` |
| 🟣 .NET (C#) | 编译型 | `Program.cs` | dotnet | `.cs` |
| 🟪 Haskell | 编译型 | `Main.hs` | cabal | `.hs` |
| 💜 Elixir | 解释型 | `main.exs` | mix | `.exs` |
| 🐦 Swift | 编译型 | `main.swift` | swift | `.swift` |
| 🐚 Bash | 解释型 | `main.sh` | — | `.sh` |
| 📊 R | 解释型 | `main.r` | R | `.r` |
| 🔬 Julia | 解释型 | `main.jl` | julia | `.jl` |
| 🔴 Scala | 编译型 (JVM) | `Main.scala` | sbt | `.scala` |
| 🟡 Kotlin | 编译型 (JVM) | `Main.kt` | gradle | `.kt` |
| 🎯 Dart | 编译型 | `main.dart` | dart | `.dart` |
| ⚡ Zig | 编译型 | `main.zig` | — | `.zig` |
| 🟢 Nim | 编译型 | `main.nim` | nimble | `.nim` |
| 💎 Crystal | 编译型 | `main.cr` | shards | `.cr` |
| 🔷 V | 编译型 | `main.v` | — | `.v` |
| 🏗️ Odin | 编译型 | `main.odin` | — | `.odin` |
| 🔥 Mojo | 编译型 | `main.mojo` | magic | `.mojo` |

---

## 使用方法

### 查看运行时状态

```bash
# 列出所有运行时
wpk runtime list

# 详细模式（显示路径、版本、包管理器）
wpk runtime list -v

# 检测特定语言
wpk runtime detect python
wpk runtime detect rust
```

### 安装运行时

```bash
# 自动安装指定语言运行时
wpk runtime install python
wpk runtime install node
wpk runtime install go
wpk runtime install rust
```

### 打包语言应用

```bash
# 交互式打包（选择对应语言编号 7-31）
python3 mkwpk.py
# → 选择 7. .py.wpk — Python 解释型包
# → 选择源码目录 → 输入包名 → 输入开发者

# 或手动创建 manifest.toml
```

### 手动创建语言包

创建项目目录和 `manifest.toml`：

```toml
# manifest.toml — Python 示例包
[package]
name = "my-python-app"
version = "1.0.0"
release = 1
description = "我的 Python 应用"
author = "dev"
license = "MIT"
arch = "any"
type = "native"

[runtime]
language = "python"
exec = "main.py"
# interpreter = "python3"      # 可选：覆盖默认解释器
# args = "-u"                   # 可选：额外启动参数
# min_version = "3.8"           # 可选：最低版本要求
```

然后打包：

```bash
wpk build my-python-app/
wpk install my-python-app-1.0.0-1.wpk
```

### Manifest 字段说明

| 字段 | 必填 | 说明 |
|------|------|------|
| `language` | ✅ | 语言名称（小写，如 `python`, `node`, `go`） |
| `exec` | ❌ | 入口文件路径（默认 `main.<ext>`） |
| `interpreter` | ❌ | 自定义解释器路径（覆盖系统默认） |
| `args` | ❌ | 额外启动参数（如 `-u` for Python, `--experimental-vm-modules` for Node） |
| `min_version` | ❌ | 最低语言版本（如 `3.8`, `18.0`, `1.70`） |

---

## 工作原理

### 安装流程

```
wpk install myapp.py.wpk
  ├─ 解析 manifest.toml → 检测到 language = "python"
  ├─ wpk_runtime_check_requirement("python", "3.8")
  │   ├─ 检测 python3 命令 → 可用 ✓
  │   └─ 版本比较: 3.11 >= 3.8 → 满足 ✓
  ├─ 解压 payload 到 /opt/wpk/apps/myapp/
  └─ wpk_runtime_generate_launcher()
      └─ 生成 run.sh:
          ├─ 自动检测 python3/python
          ├─ 自动安装 requirements.txt 依赖
          └─ exec python3 main.py "$@"
```

### 编译型语言

对于 Go、Rust、Java 等编译型语言，启动器会在首次运行时自动编译：

```bash
# Go 示例 — run.sh 自动生成
ENTRY="main.go"
if [ ! -f "main" ] || [ "main.go" -nt "main" ]; then
    go build -o "main" "main.go"
fi
exec ./main "$@"
```

### 运行时优先级

1. **`WJZOS_<LANG>_RUNTIME` 环境变量** — 最高优先级，系统可指定特定运行时
2. **主命令** — 如 `python3`, `node`, `ruby`
3. **备用命令** — 如 `python` (当 `python3` 不可用时)
4. **自动安装** — 如果都不可用，尝试通过系统包管理器安装

---

## 添加新语言

要添加新的语言运行时支持：

1. 在 `libwjz/wpk-runtime.h` 中添加 `WPK_LANG_<NAME>` 枚举值
2. 在 `libwjz/wpk-runtime.c` 中：
   - 添加 `RUNTIME_TABLE` 条目
   - 添加 `LANG_ALIASES` 别名
   - 添加 `EXT_MAP` 扩展名映射
3. 在 `mkwpk.py` 的 `FILE_TYPES` 中添加打包选项
4. 在 `base/packages.txt` 中添加运行时依赖（可选）

---

## 示例包

### Python 示例

```
my-app/
├── manifest.toml
├── main.py
└── requirements.txt
```

### Node.js 示例

```
my-app/
├── manifest.toml
├── main.js
├── package.json
└── node_modules/   (自动安装)
```

### Go 示例

```
my-app/
├── manifest.toml
├── main.go
└── go.mod
```

### Rust 示例

```
my-app/
├── manifest.toml
├── Cargo.toml
└── src/
    └── main.rs
```
