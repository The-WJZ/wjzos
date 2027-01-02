# WJZOS 0.1.22 发布说明

- **版本**：0.1.22（`WJZKernel/WJZKernel.h`：`WJZ_VERSION "0.1.22"`）
- **计划发布日期**：2027-01-01（Asia/Shanghai）；**资产刷新**：2027-01-02（浏览器 v6 → v7 图形化渲染引擎 + JPEG 解码）
- **打包脚本**：`tools/make_release.py`；源码备份脚本：`tools/backup_source.py`

> ISO 字节数与 SHA-256 已按最终候选 ISO 填入；`tools/make_release.py` 打包时会复算并写入发布包副本与 `SHA256SUMS.txt`。

## 一、亮点

- **终端集成完整 CPython 3.15.3**：终端 `python` 命令，musl static-pie，标准库以 zip 随包附带，可直接跑脚本与 REPL。
- **修复 CPython `os.mkdir` 挂起**：补齐 linux_abi `mkdirat`（258）并修复终端点击映射；`python -c "import os;os.mkdir('pyabc')"` 正常返回，点击 `ls` 目录项（含中文目录）可 `cd` 进入，空白区域不误触。
- **控制台回滚缓冲（scrollback）**：滚轮上下翻看历史、历史行可点击映射同步、表满后仍可点击、空白不误触；修复 USB HID 滚轮 usage 0x38 解析与回看历史时行坐标对齐。
- **内置浏览器 v5**：在 v4 基础上新增外链脚本与外部样式表支持——`<script src>` 自动按页面 URL 解析相对路径（含 `../`、`./` 与查询串）并通过 HTTP/HTTPS 下载（3500ms 超时），与内联脚本按文档顺序交给 QuickJS + 最小 DOM 桥执行，外链加载失败或脚本异常显示红色错误且不阻断正文；`<link rel="stylesheet" href>` 最多加载 6 个外部样式表，扩展后代选择器（空格与 `>` 均按后代近似）、复合 `.a.b`/tag.class/#id 精确 class 匹配，新增 background 简写、rgb() 颜色、visibility/opacity、任意方向 padding/margin/border 前缀、display:inline/flex 近似，以及 document.title/querySelector(#id)/createElement/addEventListener(DOMContentLoaded/load)/style 对象与 setAttribute/getAttribute/appendChild 等最小 DOM API。非 200 状态码可见（404/500 红横幅、302→200 与 204 绿横幅、204 空正文专用提示）；支持 `<style>`/内联样式基础 CSS（color / font-weight / font-size px / text-align:center；tag、.class、tag.class、body、* 选择器）、`hr` 分隔线、`<img>` 带真实尺寸的占位框、h1–h6 排版与底部状态栏截断；v4 续增强：CSS 新增 background-color、display:none(含 class/id)、padding/margin 缩进、border、text-decoration:underline、font-style:italic(近似) 与 #id/.a.b 复合选择器；`<img>` 从 HTTP 真实下载并解码 BMP 24/32 位与 PNG 8-bit RGB/RGBA（zlib stored 块，含 5 种行滤波），按 32×16 网格真实着色绘制，失败保留占位；内联 `<script>` 已用 QuickJS 执行（内核新增 syscall 53 `JS_EVAL`，捕获 `/bin/quickjs -e` stdout；最小 DOM 桥支持 `document.write`、`getElementById` 的 `textContent`/`innerHTML`、`console.log`；脚本异常以红字 `JS 错误:` 显示且不阻断正文渲染）；HTTPS 新增真实 X.509 证书链校验（`tls_x509.c` + `tls_roots.h`）：内置 6 个根 CA（DigiCert Global Root G2、GTS Root R1、ISRG Root X1/X2、SSL.com TLS ECC/RSA Root CA 2022），解析 DER/ASN.1 证书链，支持 ECDSA P-256/P-384（SHA-256/SHA-384）与 RSA PKCS#1 v1.5（SHA-256/SHA-384）验签、有效期、BasicConstraints CA 约束、SAN/CN 主机名（含通配符与交叉签名链回退到内置根）；校验失败阻断握手并在浏览器显示“证书校验失败: …”，成功时横幅标注“HTTPS: TLS1.2 证书链已校验”。已实测 `https://example.com/` 正例通过、自签证书负例报证书错误。明确边界：不校验证书吊销（CRL/OCSP）与证书透明（CT），不支持 RSA-PSS/SHA-1/Ed25519 与名称约束。
- **内置浏览器 v6（TLS 1.3 + 真实 HTTP/2 + HPACK 完整化 + CSS/JS 增强）**：
  - 传输层：TLS 1.3 与 TLS 1.2 并存；ClientHello 的 `key_share` 同时携带 X25519 与 secp256r1（P-256），修复部分边缘节点只接受 P-256 导致 TCP RST/握手失败；TLS 1.3 CertificateVerify 支持 RSA-PSS-SHA256 与 ECDSA P-256/P-384 真实验签；内置 6 个根 CA、有效期/CA 约束/SAN 主机名校验，失败阻断并显示证书错误；页面横幅标注实际 TLS 版本（`HTTPS: TLS1.3 证书链已校验`）与重定向状态（`HTTP 302 跳转（已跟随）→ HTTP 200 OK`）。
  - HTTP/2：ALPN h2 协商后走真实 HTTP/2（连接前言、SETTINGS ACK、HEADERS/CONTINUATION/DATA、HPACK 静态表 62 项 + 增量动态表 + Huffman 头值解码、流/连接 WINDOW_UPDATE、PING/RST_STREAM/GOAWAY），对必应不再回退 HTTP/1.1；主文档接收缓冲提升到 256 KB（`RAW_CAP`）。
  - 实测（单 QEMU）：`browser https://cn.bing.com/` 主文档 226,177 字节经真实 HTTP/2 取回（串口 `[http] done rc=0 status=200 bytes=226177 h2=1`），页面完整渲染（蓝色链接列表、绿色 `HTTP 200 OK · HTTPS: TLS1.3 证书链已校验` 横幅、底部 `已加载 226177 字节 · 63 行`）；点击正文链接（图片）→ 新页面 302→200、主文档 262,142 字节经 HTTP/2，地址栏同步为链接目标 URL；后退 / 前进均再次经真实 HTTP/2 取回并渲染，地址栏随历史恢复（地址栏区域像素签名与首页 / 第二页一致）。
  - CSS 增强：选择器优先级按 `#id` > `.class`/后代 > `tag` 三档分层应用（同元素 `#id` 规则不再被后面的 `.class` 覆盖）；`border` 颜色支持任意 hex / `rgb()` / 命名颜色（此前仅 red/blue）；`border-radius` 不再被误当边框绘制；`background: linear-gradient(...)` 取第一个颜色作纯色兜底；伪类选择器（`:hover`/`:focus` 等）按前缀基础选择器近似。
  - JS/DOM 增强：`className` / `setAttribute('class', …)` 真正回写 DOM class 属性（后续 CSS 立即生效）；`querySelector` 支持 `#id` / `.class` / `tag` / `tag.class`，`querySelectorAll` / `getElementsByClassName` 返回匹配元素数组；新增 `innerText`、`getAttribute('class')`。
  - 边界（如实）：浏览器仍是同步单线程（页面加载/渲染期间界面不响应点击，加载完成后才重绘）；HTTP/2 未实现多流并发与服务器推送，HPACK 动态表按序处理；DOM 元素索引只收录带 `id` 的元素（无 id 元素不能通过 `querySelectorAll` 返回）；无完整盒模型 / 浮动 / flex / grid 布局与事件冒泡；内核内部跟随的 3xx 最终地址不回填地址栏（地址栏显示用户请求/点击的 URL）；JS 对同一元素多次 `style` 回写只应用第一次；`document.createElement` 产生的节点不进入 DOM 树。
- **内置浏览器 v7（图形化渲染引擎 + JPEG/PNG/BMP 真实解码）**：
  - 新增 `build-test/user/browser_gfx.c` 图形化布局/绘制引擎：内联 `<style>` 或外链 CSS ≥4096 字节且 ≥25 条规则时启用（小 CSS 页保持文本管线以兼容既有 COLOR_PROBES 回归）；DOM 树 1400 节点、三档特指度 CSS（#id > .class/后代 > tag）、@media 1024×768、var() 展开；块/行内/flex 行/absolute/fixed 布局、min-height/max-height 夹紧、z-index 层叠（含继承）、圆角矩形、rgba 半透明混色、线性渐变、边框环、input 占位、图标（放大镜/麦克风/相机/微软四色方块）、真实位图显示。
  - `build-test/user/img_decode.c` JPEG baseline 解码修复：DHT 建表按表内位置排序并映射真实符号（修复乱序 AC 表导致色度 DC Huffman 失步）、EXTEND 负数公式 `-(1<<n)+1`、AC 反量化按 zigzag 序下标、ZRL 推进 16、YCbCr→RGB 系数、PNG 输出放大/缩小像素区间映射；主机自测 `test_decode.exe` ALL PASS，tmb.jpg(1366×768 4:2:0) 0.131–0.142s、wall.jpg(1920×1200 4:4:4) 0.410–0.425s（≤0.5s，DCT 域缩放至 188 宽）。
  - 内核新增 `OP_IMG`(WJZ_GUI_OP_IMG=9) 合成显示原语 `WJZKernel_fb_blit_565`（`WJZKernel/fb.c`，修复非零偏移采样绝对坐标 bug 改为相对坐标）。
  - 实测（单 QEMU，最终 ISO）：`browser https://cn.bing.com/` 主文档 222,501 B、外链 CSS 14,708 B、资源 1,194 B、壁纸 JPEG 185,571 B 共 4 笔经真实 HTTP/2（`h2=1`，无回退/失败）取回；像素断言：绿色横幅 757、白搜索框 34,808、天空 102,499、暗山 58,712、雪 45,452、导航白字 705、四色 logo 各 121 像素；点击“图片”→302→200 新页面 262,142 B 经 HTTP/2、地址栏差 175，后退 226,205 B 图形化恢复地址栏差 0、前进恢复第二页差 0（`worklines/final/verify/only_https-v9.out` → `RESULT PASS`）；本地 `/gfx` 确定性测页像素探针覆盖渐变/搜索框/红色 PNG 解码显示/两张半透明圆角卡片/黄描边/蓝链接/四色 logo（`browser22-final.out` → `RESULT PASS`）。
  - 边界（如实）：图形化引擎为子集实现，未达 iPad Safari 级还原；未实现圆角裁剪、overflow 裁剪、滚动、box-shadow、粗体字重、grid、float、伪类与 SVG 路径解析；必应首页仍有零星斜线状黑点残影与搜索框右侧“?”残影，首屏之下的热点卡片/底栏未呈现；progressive JPEG(SOF2)、WebP/AVIF/GIF/TIFF、12bit/算术编码不支持；同步单线程加载，节点上限 1400。
- **QuickJS 单线程 JS 引擎（不是 Node.js）**：新增终端 `quickjs [脚本.js | -e 表达式]`，initrd `/bin/quickjs`（1,239,480 B，static-pie），附示例 `/etc/hello.js` 与 `/etc/nodeshim.js`，上机实测旧脚本、`-e` 与 Node 风格兼容层均通过；兼容层提供 console.error/warn、process.argv/env/exit/cwd/platform、CommonJS module.exports 及 require('fs') 的 readFileSync/writeFileSync/existsSync/readdirSync、require('os') 的 platform/cwd（仍明确不是 Node.js，无 npm/多线程）；应用商店同步上架 `quickjs`（可 `store install quickjs`）。内核 linux_abi readv/writev 补齐普通文件支持（musl stdio `fread` 依赖）。
- **应用商店扩容**：可下载安装的独立 ring-3 应用共 10 项（`build-test/reg_server.py` 的 `STORE_APPS`）：
  - files（文件）、notes（备忘录）、calc（计算器）、browser（浏览器 v5）
  - monitor（系统监视器，Rust）：只读统计 syscall 48 取任务/内存快照；终端 `ps` 增加 RSS，新增 `top`
  - keyboard（中文拼音虚拟键盘）：无声调拼音 + 容错、中英切换、候选词点选、地球菜单，已 QEMU 端到端验证通过
  - quickjs（QuickJS 单线程 JS 引擎，**不是 Node.js**）、sysinfo、hello、vm
- **7-Zip 25.01**：终端内 `7zz`（static PIE，已做 IRELATIVE→RELATIVE 重打），可压缩 / 列表 / 完整性测试 / 解压；CPython 逐文件 SHA-256 比对 ALL_MATCH（7zz 绝对路径 `/bin/7zz` 回归通过）。
- **内核与 ABI**：3 个新 syscall（48 / 49 / 50：COMMIT / FOCUS_GET / FOCUS_SET，虚拟键盘使用）；VFS 偏移写 / rename；linux_abi 接通 rename / mkdir / mkdirat / rmdir / unlink / readv / writev（普通文件）等；`http.c` 修复相对 302 重定向丢端口。
- **第三方许可随包附带**：ISO 内 `/licenses/` 与 initrd `/licenses/` 各 17 个文件（16 份许可文本 + README）：CPython PSF、GRUB GPL-3.0、libchewing / 7-Zip LGPL-2.1、7-Zip 多许可、QuickJS MIT、OFL 字体、Unifont、MIT 图标字体，以及 CPython 内建 zlib/expat/bzip2/liblzma/sqlite3/libffi/zstd 许可；官网 `#licenses` 区块列出第三方源码地址。

## 二、升级说明（0.1.20 → 0.1.22）

- 终端内置完整 CPython 3.15.3，替代早期内嵌 Python 子集。
- 桌面应用分层调整：带 UI 的应用从镜像内置改为经应用商店下载安装；本版新增系统监视器、中文拼音虚拟键盘、`7zz` 归档工具。
- 新增 syscall 48 / 49 / 50；VFS 偏移写与 rename；linux_abi 文件操作类系统调用接通。
- 第三方许可文本随 ISO / initrd 一并附带。
- **升级方式**：本版为 Live ISO 发行；在 QEMU 或真机上直接启动新 ISO 即可。应用与设置的持久化依赖外置 ext2 磁盘，未挂盘时装入内存盘、重启丢失。

## 三、验证摘要（已实测项与证据）

### 3.1 已闭环

| 项目 | 结果 | 证据路径（相对仓库根） |
|---|---|---|
| 7-Zip 25.01：版本 / 压缩 / 列表 / 测试 / 解压 / SHA-256 一致 | 全部通过，CPython 比对 ALL_MATCH | `worklines/7zip/verify/qemu_7zz_run.log`；完整串口 `worklines/7zip/verify/7zz-session.log`；分段 `worklines/7zip/verify/segments/` |
| 商店应用安装与运行（files / notes / calc / browser / sysinfo / hello / vm） | 通过 | `worklines/apps/verify/qemu_apps_run.log`、`worklines/apps/verify/apps-session.log`、`worklines/apps/verify/gui-store-session.log`；截图 `worklines/apps/verify/segments/` |
| 系统监视器 monitor：任务 / 内存只读快照 | 通过 | `worklines/apps/verify/qemu_monitor_run.log` |
| 中文拼音虚拟键盘 keyboard：nihao→你好、zaijian→再见、容错 niaho、候选点选、English 切换、退格、保存、重启持久化 | 阶段 B+C 端到端通过；主线回归通过（store install keyboard/monitor、notes 输入、7-Zip ALL_MATCH、CPython hello.py、ps/top/mem、二次启动持久化） | `worklines/apps/verify/REPORT-keyboard.md`；串口 `worklines/apps/verify/keyboard-session-a.log`、`worklines/apps/verify/keyboard-session-b.log` |
| 终端可点击交互：`help` 命令名点击填入并执行；`ls` 目录项（含 `..`）点击 `cd`（含空格路径自动加引号）并清屏刷新；普通文件不触发；与桌面/键盘不冲突 | 通过（A/B/C/D 空格/F + 输入修复） | `worklines/regression/REPORT-main-0.1.22.md` 第八章；`worklines/click/REPORT.md` §8/§9 |
| 内置浏览器 v6 必应端到端：首页 226,177 B 经真实 HTTP/2（h2=1）取回并完整渲染（绿色 TLS1.3 横幅 / 蓝色链接 / 底部 `已加载 226177 字节 · 63 行`）；点击链接→302→200 新页面经 HTTP/2 渲染、地址栏同步；后退 / 前进再次经 HTTP/2 并恢复地址栏（像素签名一致） | `ONLY_HTTPS` 全项通过 | `worklines/final/verify/bing-assert4.out`、`bing-final-01-home.png`、`bing-final-02-clicked.png`、`bing-final-03-back.png`、`bing-final-04-forward.png`、串口 `browser3.log` |
| 内置浏览器 v6 CSS/JS 增强：选择器优先级（#id > .class > tag）、hex 边框色、渐变取首色兜底、radius 不误画边框、伪类前缀、className 回写、querySelector/querySelectorAll 索引 | 全部通过（像素探针 + JS 日志，见 `b3-v6.png`） | `worklines/final/verify/browser21.out`（`css_v6`）、`b3-v6.png` |
| 内置浏览器 v7 图形化必应端到端（ONLY_HTTPS）：壁纸 JPEG(185,571 B)/外链 CSS/主文档 4 笔真实 HTTP/2（h2=1 无回退），壁纸/白圆角搜索框/白字导航/四色 logo 像素断言通过；点击“图片”→302→200→HTTP/2 渲染、后退/前进图形化恢复 | `RESULT PASS`（`only_https-v9.out`） | `worklines/final/verify/only_https-v9.out`、`bing-final-01-home.png`、`bing-final-02-clicked.png`、`bing-final-03-back.png`、`bing-final-04-forward.png`、`gfx-bing9-final.png` |
| 内置浏览器 v7 本地 `/gfx` 图形化测页（渐变/白圆角搜索框/红色 64×32 PNG 解码为 120×60 显示/半透明圆角卡片/#ffd54f 描边/#4fc3f7 链接/四色 logo） + 全量回归 `RESULT PASS` | 通过（像素探针） | `worklines/final/verify/browser22-final.out`、`b3-gfx.png`、`gfx-gfx8-final.png`；主机解码 `verify/imgdecode_test/td.out`（ALL PASS） |
| 内置浏览器 v5：外链脚本/外部样式表、复杂 CSS 页面与外网 HTTPS 正例均通过（`browser17.out` RESULT PASS；`b3-extscript.png` 可见外链 JS 日志与样式生效，`b3-complex.png` 可见后代选择器/盒模型/rgb 背景） | `RESULT PASS` | `worklines/final/verify/browser17.out`、`b3-extscript.png`、`b3-complex.png` |
| 内置浏览器 v4：404/500 红横幅、302→200 绿横幅、204 专属提示、`/page`、CSS 样式页、内联脚本/DOM/图片、公网 `example.com` HTTP 200 与 HTTPS 200（横幅 `HTTPS: TLS1.2 证书链已校验`）、本地自签 HTTPS 负例阻断并显示 `证书校验失败: …`；QuickJS 旧测试与 Node 兼容层通过 | `RESULT PASS`，逐张截图核对通过 | `worklines/final/verify/browser9.out`、`b3-example_https.png`、`b3-badhttps.png`、`b3-script.png`；主机单测 `worklines/final/verify/certs/x509test.exe`（example.com 链 verify=0；错误主机名 `证书主机名不匹配`；域名匹配的自签证书 `证书链签发者不受信任`） |
| CPython `os.mkdir` 与中文目录点击端到端：`os.mkdir('pyabc')`→`PYABC`、点击 ASCII 目录进入 `/pyabc`、中文 `测试目录` 点击 `cd "测试目录"`、空白不误触 | 通过 | `worklines/mkdirfix/REPORT.md`、`worklines/final/verify/browser7d.out` |
| 控制台 scrollback：滚轮上下、回看历史行点击命中、表满后仍可点、空白不误触 | 通过 | `worklines/scrollback/REPORT.md`、`worklines/final/verify/scroll3.out`、`s3-*.png` |
| QuickJS 单线程 JS 引擎（不是 Node.js）：`quickjs /etc/hello.js` 输出 `sum(1..100)=5050`、`fib(15)=610`、`QUICKJS_OK`；`quickjs -e "print(6*7)"`→`42`；商店安装 `quickjs.elf` 校验通过 | 通过（依据用户确认采用 QuickJS 替代 Node.js 交付） | `worklines/final/verify/browser7d.out`、`b3-02b-quickjs.png`；`worklines/node/REPORT-continue.md` |
| 7-Zip `/bin/7zz` 打包/测试/解压 + `python /etc/cmp7z.py` | 通过，ALL_MATCH | `worklines/final/verify/browser7d.out`、`b3-02a-7zz.png`、`b3-02-cmp7z.png` |
| 输入符号表修复：`drivers/input.c` Shift 数字符号表顺序（`)!@#$%^&*(` → `!@#$%^&*()`） | 通过；实测 `python -c "print((1+2)*3)"` 输出 9 | `worklines/regression/REPORT-main-0.1.22.md` 第八章 |

### 3.2 明确未交付 / 替代方案与限制（如实）

- **Node.js**：本版不交付 Node.js；用户已确认改用 **QuickJS 单线程脚本引擎**作为脚本运行时交付（**不是 Node.js**，仅支持 ES2023 语言核心、无 Node 标准库与 npm），已上机实测通过并上架应用商店。
- **Firefox / Gecko**：当前 0.1.22 基线不可行（动态 ELF 装载、BSD socket 网络层、真实线程、图形 / 内存预算四道硬缺口），用户已确认改为打磨自有内置浏览器 v4 路线；见 `worklines/firefox/REPORT-continue.md`。
- **观察项**：全量回归中监视器应用曾出现 1 次用户态异常帧（RIP=0），本轮重试与最终回归未复现；静态审查 syscall 48/monitor 无越界，风险评级中低。见 `worklines/monitorfix/REPORT.md`。
- **内置浏览器 v7 限制**：图形化引擎仅在内联 <style>/外链 CSS 足够大时启用，是 CSS/布局子集（无圆角裁剪/overflow/滚动/box-shadow/粗体/grid/float/伪类/SVG 路径）；必应首页仍有零星点阵/“?”残影，首屏下热点卡片与底栏未绘制；JPEG 仅 baseline（SOF0/1，8bit），不支持 SOF2/12bit/算术编码、WebP/AVIF/GIF/TIFF；单线程同步加载。
- **内置浏览器 v6 限制**：JS 仍是最小 DOM 桥（内联与外链脚本、document.write、getElementById/querySelector(#id/.class/tag)、querySelectorAll/getElementsByClassName（仅索引带 id 的元素）、textContent/innerText/innerHTML、className、console.log/error/warn、style/属性/事件回调与 DOMContentLoaded/load 触发），不是完整 DOM 运行时，无完整事件冒泡、布局引擎、canvas 或 `document.createElement` 入树；外部样式表最多 6 个且各截断 2048 字节；CSS 仍为子集（无浮动/flex/grid 完整布局，`>`/`+`/`~` 与属性/伪类选择器按近似语义处理，优先级只分 id/class/tag 三档）；**传输层 TLS 1.3 与 TLS 1.2 并存（ClientHello supported_versions/key_share X25519+P-256、HKDF、AES-128-GCM、EncryptedExtensions/Certificate/CertificateVerify/Finished，RSA-PSS-SHA256 / ECDSA P-256/P-384 验签，内置根 CA/主机名/SAN/有效期/CA 约束校验；失败阻断并显示证书错误）；HTTP/2 客户端（ALPN h2、Connection Preface/SETTINGS ACK、HEADERS/CONTINUATION/DATA、HPACK 静态表 62 项+增量动态表+Huffman 头值解码、流/连接 WINDOW_UPDATE、PING/RST_STREAM/GOAWAY，失败新连接回退 HTTP/1.1；未支持多流并发与服务器推送，主文档缓冲 256 KB 超限截断）；不支持 CRL/OCSP/CT、Ed25519、SHA-1**。浏览器为同步单线程加载，页面未加载完成前界面不响应点击；内核内部跟随 3xx 的最终 URL 不回填地址栏（地址栏显示请求/点击的 URL，横幅注明 302 已跟随）；同一元素多次 JS `style` 回写只应用第一次。图片仅支持 BMP 24/32 与 PNG 8-bit RGB/RGBA（zlib stored 块）。

## 四、ISO 校验和

- ISO 文件：`wjzos-0.1.22.iso`
- 字节数：`137443328`（约 131.1 MB）
- SHA-256：`85102bdb068ce3cb9eb192dd575d46cef9b460cdcbf17b595c23505d8d631283`
- 资产更新时间：2027-01-02（v0.1.22 标签资产刷新，含浏览器 v7：图形化渲染引擎 + JPEG/PNG/BMP 真实解码 + TLS1.3 + 真实 HTTP/2 + HPACK 完整化）
- 引导：BIOS + EFI 双 El Torito（`-b /boot/grub/i386-pc/eltorito.img`、`-e /efi.img` 校验通过）
- 校验方式：在发布包目录执行 `sha256sum -c SHA256SUMS.txt`（Windows 可用 `certutil -hashfile wjzos-0.1.22.iso SHA256` 人工核对）。

## 五、第三方许可

- 组件清单与义务说明：`THIRD-PARTY-NOTICES.md`（§9 打包核对与源码对应已勾选）
- 许可全文目录：`licenses/` 共 17 个文件（16 份许可文本 + `README.md`），ISO `/licenses/` 与 initrd `/licenses/` 同步各 17 个文件：
  - 运行时 / 工具链 / 字体：CPython PSF、GRUB GPL-3.0、libchewing / 7-Zip LGPL-2.1、7-Zip 多许可、QuickJS MIT（**不是 Node.js**）、OFL-1.1 Noto Sans SC、MIT Fluent 图标字体、GNU Unifont OFL-1.1 / GPLv2+ 字体例外
  - CPython 内建第三方库：zlib、expat、bzip2、liblzma、sqlite3、libffi、zstd
- 内嵌点阵字体 `font_cjk.bin` 已改用 **GNU Unifont 18.0.02** 生成（`tools/genfont_open.py`）。
- 官网第三方组件源码地址区块：`site/index.html` `#licenses`（GRUB、CPython、libchewing、7-Zip、Unifont、QuickJS、Fluent 图标、WJZOS 源码），同步生成到 `site-public/dist/index.html`；WJZOS 源码仓库：`https://github.com/The-WJZ/wjzos`（0.1.22 已推送 `master`）。

## 六、发布包内容（`make_release.py` 产出）

```
release/0.1.22/
  wjzos-0.1.22.iso              # 启动 ISO
  README.md
  docs/RELEASE-0.1.22.md        # 本文件（ISO size / sha256 占位已填入）
  THIRD-PARTY-NOTICES.md
  licenses/                      # 第三方许可全文
  SHA256SUMS.txt                 # ISO、许可文件、文档的 SHA-256
  release-info.json              # 版本 / 日期 / size / sha256 / 文件清单
```
