# WJZOS 0.1.7 内存瘦身记录：28MB → 9.7MB，16MB 机器可启动

日期：2026-11-30

## 结论

| 指标 | 改之前 | 改之后 |
|---|---|---|
| 512MB 机器 `mem` 已用 | 约 28 MB | 约 10 MB |
| 最小可启动内存（QEMU `-m`） | 36 MB | 16 MB |
| 16MB 机器开机 `mem` 已用 | 起不来 | 9968 KB（9.7MB） |
| 内核 `.bss` | 21.7 MB | 3.28 MB |

最小可再往下探到 14MB 失败，卡在 GRUB 装载阶段（`error: out of memory`），
不是内核的问题：内核 ELF 的 LOAD 段（text + rodata 3.95MB + bss 3.28MB + 1MB
`.heap`）约 8.5MB，GRUB 自己还要留堆。下一步若继续压，得把 chewing 词库
（3.9MB rodata）搬到 initrd 里按需加载。

## 28MB 到底被谁吃了

用自写的 ELF 解析脚本按符号统计 `.bss`，前三名就占了 18MB：

- `g_tabs`（term.c）**12 MB** —— 4 个终端标签，每个存一份 1024×768×32 的整屏
  像素快照（3MB × 4）。
- `g_screen_save`（settings.c）**3 MB** —— 进设置页前备份整屏。
- `g_screen_save`（browser.c）**3 MB** —— 进浏览器前备份整屏。

另外 `.heap` 段固定 1MB、`.rodata` 3.95MB（chewing 词库 + 字体）。

## 怎么改的

1. **屏幕快照改成行程编码（RLE）压缩**，新增 `snap.c`：
   - 一屏 1024×768 压出来通常几十 KB，缓冲上限 352KB；
   - 压不下（极端花哨画面）或堆不够时返回 -1，调用方走"清屏 + 提示"退路，
     不会像原来那样越界写内存；
   - 快照缓冲改为用到才 `malloc`，退出时 `free` 还给内核堆。
2. **三个 3MB 静态数组全部删掉**，settings / browser / term 都改用 `snap.c`。
3. 顺带修掉一个潜在踩踏：原来 `malloc(3MB)` 会因为页分配器单块上限 1MB 而
   反复要块直到堆耗尽，然后把 1MB 块当 3MB 用 —— 现在按 352KB 申请，落在单块内。

## 回归验证（都在 `-m 16` 下真机跑过）

- 开机 → `mem`：`已用 9968 KB`；
- `settings` 进设置页、Esc 退出 → 原终端画面完整还原；
- 点 `+` 开第二个标签、来回切换 → 两个标签各自的画面都能正确还原；
- `net dhcp` + `browser http://10.0.2.2:8080/` → 页面 11042 字节正常渲染，
  Esc 退出后原画面还原。

截图：`build-test/mem16.png`、`tab16-b.png`、`tab16-c.png`、`br16-open.png`、
`br16-closed.png`、`r16-settings.png`、`r16-back.png`。

## 产物

`build-test/wjzos-0.1.7-mem16.iso`，15,859,712 字节，
SHA256 `E535739E5D43CDA32837671994E1E1688DD3EC9C8E7688BB361E7A4D09904522`。
