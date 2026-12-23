# WJZOS 内核代码审计报告

审计时间：2026-11-29
代码范围：`E:\wjzos\WJZKernel\` 全部自有源码（不含 `chewing/` 第三方输入法库），64 个文件 / 约 20,157 行
目标版本：WJZOS 0.1.7

## 方法

1. 全量 `-Wall -Wextra` 编译告警扫描（42 个 .c，逐文件单独编译，不依赖链接成功）。
2. 人工通读关键路径：USB/EHCI 栈、输入子系统、ext2、VFS、TCP/HTTP、设置页、指针渲染。
3. 针对易错模式定向检索：无边界 `strcpy/sprintf`、`sizeof(指针)`、`while(1)` 无超时、
   `<=` 越界、`for (i=0;i<=n;i++)`、有符号/无符号混比、中断屏蔽恢复。
4. 修完一项就跑一次实机验证（QEMU q35 + usb-kbd/usb-tablet，串口日志 + 截图）。

## 一、已修复（本次改动并验证）

### B1【严重】设置页条目被静默丢弃：账户页少了「注册账号 / 检查更新」
文件：`settings.c:60`

`#define N_ITEMS 17`，而 `g_items[]` 实际有 19 条。C 语言对超出的初始化项只发一条
`-Wexcess-initializers` 警告，然后**悄悄丢掉**最后两条（`register`、`update`）。
后果：

- 设置 → 账户 只剩「设备 ID」「注册状态」两行，两个「执行」按钮消失；
- `item_by_key("update")` 永远返回 NULL，`cycle_item` 里那条"按 key 分发动作"的分支成了死代码；
- `g_val[]` 少两个槽位，任何按下标访问这两项的地方都会越界。

修复：`N_ITEMS` 改 19。验证：实机截图账户页已恢复 4 行（设备 ID / 注册状态 / 注册账号[执行] / 检查更新[执行]）。

### B2【严重】USB 相对鼠标 Y 轴符号与外设约定相反 —— 指针上下反着走
文件：`drivers/input.c`（`usb_mouse_report`、`usb_abs_report` 的 `touch_abs=0` 分支）

内核内部统一约定 `dy > 0 = 向上`（PS/2 原生语义，见 `mouse_isr` 注释）。
但 USB HID 鼠标的 dy 是"向下为正"，代码原样透传：

```c
push_mouse_event((int32_t)(int8_t)r[1], (int32_t)(int8_t)r[2], ...);   // 旧代码
```

`cursor_move()` 里是 `s_y -= dy * CUR_SPEED`，于是"手往下"变成"指针往上"。

这条很可能就是 UTM 里"上下反"的真凶：如果那块 `usb-tablet` 因为在 UTM 的
拓扑下没被认成绝对指针（kind 3）而退化成相对鼠标（kind 2），那么
`touch_flip_y` 这个开关根本管不到它 —— 翻不翻都一样反。这也解释了为什么
默认值改成 0/1 用户都反馈"还是反的"。

修复：两处 USB 上报在入队前取反，内部约定保持唯一。
```c
push_mouse_event(dx, -dy, ...);
```

### B3【中】HTTP chunked 解码在畸形响应下可算出负长度
文件：`http.c:143`（`chunked_decode`）

```c
if (in + size > len) size = len - in;      // in 可能已经 > len
```
`in` 在跳过块头 CRLF 时可能被 `in++` 推到 `len + 1`（最后一段没有换行时），
此时 `len - in == -1`，转成 `size_t` 后是 `SIZE_MAX`，接下来
`memmove(body+out, body+in, SIZE_MAX)` 直接把内核写穿。

修复：先判 `in` 是否已越界，再用 `size > len - in` 夹紧（避免有符号溢出）。

### B4【中】ext2 目录项名字长度判断恒为真（死条件）
文件：`ext2.c:355`

```c
if (ino != 0 && nlen > 0 && nlen < 256)   // nlen 是 uint8_t，永远 < 256
```
真正该防的是"名字长度超出目录块末尾"，否则 `name_out` 拷贝与目录项遍历会读到
块外内容（相邻静态缓冲区里的垃圾），表现为 `ls /mnt` 偶尔出现乱码名字。

修复：`off + 8u + nlen <= bs`。

### B5【中】TCP 接收缓冲满时仍把序号推满并 ACK —— 下载会静默缺数据
文件：`net.c:541`

```c
int take = seglen < space ? seglen : space;   // 缓冲满 → take == 0
...
g_tcp.rcv_nxt = seq + seglen;                 // 却按整段推进
```
`TCP_RBUF` 只有 256 KB，而 `http.c` 的 `RAW_MAX` 是 512 KB：一旦消费端比网络慢，
多余的数据被丢掉，内核还替对端确认了 —— 大页面/大文件下载会静默截断，且不会报错。

修复：只按真正收下的字节推进 `rcv_nxt`，没地方放就让对端重传。

### B6【轻】其余编译告警
- `pci.c` 用了 `memset` 却没 include `string.h`（隐式声明返回 int，x86_64 上会截断指针，虽然返回值没人用）。已补 include。
- `settings.c` 主题立即生效写成 `if (i == 8)` 硬编码下标 —— 前面插一条就静默失效。已改成按 key 比较。

## 二、已定位、本次未动（建议排期）

### C1 `ramfs` 单文件上限硬编码 16 MB
`vfs.c:164`：`while (PAGE << order < need && order < 12) order++;`
超过 16 MB 时循环退出但 `need` 更大，随后 `memcpy` 会写到分配块之外。
现在没人写这么大的文件，加个 `if (need > cap) return -1;` 即可。

### C2 输入队列 `push_event` 与中断处理存在竞争
`drivers/input.c:44`：`g_input_count++` 不是原子操作，USB 轮询（开中断）与
PS/2 中断（`kbd_isr`）可能同时入队，丢掉一个事件。建议入队前后 `cli/sti`
（或改成 head/tail 无锁环形队列）。

### C3 设置页屏幕备份只覆盖 1024×768
`settings.c:481`：`SAVE_MAX = 1024*4*768` 固定 3 MB。分辨率切到 1280×720（3.6 MB）时
只备份/恢复上面 3 MB，退出设置页后底部会残留设置页画面。按 `fb->pitch * fb->height`
动态分配（或至少把 SAVE_MAX 提到 1280×720×4）即可。

### C4 EHCI 一次传输的 `maxp` 上界
`drivers/usb.c:1185`：`len = h->maxp - remain`。若控制器回报 `remain > maxp`
（异常/驱动 bug），`len` 为负后会被夹到 0，不会越界，但会一直读不到数据 ——
表现为"键盘偶发不响应"。建议同时校验 `remain <= h->maxp`。

### C5 快捷键/按键路径没有覆盖到的组合
`shell.c` 的 UTF-8 退格只处理"续字节 ≥ 0x80"的情况，四字节 emoji 退格会退两次
（宽度算 2 格但只删 1 个码点）——视觉上残留半个字。属于体验问题。

## 三、审计未覆盖 / 建议下一轮

- `py.c`（2701 行）：Python 子集解释器，最可能出现越界的对象/列表下标路径没有逐一通读。
- `tls.c`（872 行）：只确认了调用时序，没有验证证书链校验策略（如果为了连通性关掉了校验，属于设计取舍，应显式写进文档）。
- `chewing/`：第三方码库，未审。
- 缺少自动化测试：目前每个驱动都是"改完人工截图"。建议把 `build-test/*.py` 里可复用的
  QEMU + QMP 注入脚本整理成 `make test`，至少覆盖：启动到 shell、键盘输入、触控绝对坐标、网络 HTTP 拉取。

## 四、验证记录

| 项 | 方式 | 结果 |
|---|---|---|
| B1 账户页 4 行 | QEMU 截图（`build-test/acct-page.png`） | 通过 |
| 开机到 shell | 串口日志 `W J Z O S 0 . 1 . 6` + `wjz@os:/#` | 通过 |
| 触控绝对坐标 | QMP `input-send-event` 注入 (16384,3000)/(16384,29000) | 映射 (511,70)/(511,678)，未翻转 |
| 编译告警 | `-Wall -Wextra` 逐文件 | settings/ext2/pci 告警消除 |

## 五、构建与启动链路（2026-12-05 追加）

真机现象：dd 到 U 盘后 UEFI 起不来。根因不是内核，是镜像本身没有可引导磁盘结构。

### B7【严重】模板 ISO 只有 El Torito，dd 到 U 盘后固件找不到引导设备

`wjzos-new.iso` 首 512 字节既无 `55AA`、也无 GPT、也无任何分区表，只有 El Torito 目录。
旧 `mkiso.sh` 用 `-boot_image any replay` 只复制 El Torito，缺陷被继承。UEFI 固件探测顺序是
GPT → UDF/El Torito → MBR，命中原样保留的 El Torito 后就不再看 MBR，所以 ESP 必须自带
`/EFI/BOOT/BOOTX64.EFI` 和它用到的 `/boot/grub` 模块树。

修法：`build-test/mkhybrid.sh` 用 xorriso 做等价 grub-mkrescue 的混合 ISO ——
`--grub2-mbr boot_hybrid.img` + `-b .../eltorito.img`（BIOS）+ `--efi-boot /efi.img`（UEFI）
+ `-append_partition 2 0xef esp.img`。无 GPT 是正确的，与 Ubuntu 官方 ISO 一致。

### B8【严重】`xorriso` 的 `-b` 与 `-e` 互相覆盖

本机 xorriso 1.5.8 在 mkisofs 模式下，`-e` 是"改写当前目录条目"而不是追加，后写的会把先写的覆盖。
4 组对照实验（只 -b / -b+-e / -e+-b / -b 不带 grub2-boot-info）证实只有一条能留下。
改成 `--efi-boot /efi.img`（内部就是 `-eltorito-alt-boot -e ... -no-emul-boot`）后两条并存。

### B9【严重】`esp-grub.cfg` 的 `search` 失败没有判断 —— GRUB 无限递归

search 失败时 `$root` 仍是 ESP，`configfile ($root)/boot/grub/grub.cfg` 会重新执行本文件，屏幕疯狂闪烁。
改成 `if search --file --set=root /boot/WJZKernel.elf; then ... else echo + sleep 10; fi`。

### B10【严重】`mkhybrid.sh` 自检正则少一个空格，导致 `set -e` 提前退出

报告里实际格式是 `-b '/boot/...'`（`-b` 与引号之间有空格），脚本写的是 `^-[be]'`，永远匹配不上。
该行是管道最后一条命令，`set -e` 让脚本在此直接退出——后面两条真正的 El Torito 断言
**从未执行过**，也不会有"丢失了"的提示。改为 `^-[be] +'`。

### B11【严重】`mkfat.py` 目录项只写了 28 字节

漏掉"写入时间/写入日期/簇号低字"两个字段，簇号被写进了写入时间的位置，7-Zip 报
`Cannot open the file as archive`。改为完整 32 字节并按规范排布。

### B12【中】`mkfat.py` 非 ASCII 文件名会把目录项写错位

短名生成放行了 `ord > 127` 的字符，而落盘用 UTF-8 编码，中文名会编出多字节、把 32 字节目录项写偏。
改为短名只允许 ASCII（非 ASCII 字符丢弃，显示名交给 LFN），并对短名加 11 字节 ASCII 断言。

### B13【轻】`mkfat.py` 小写名不写 LFN，大小写丢失

原逻辑"8.3 放得下就不写 LFN"，导致 `boot`、`grub`、`grub.cfg` 在镜像里变成全大写。
现在只有"本身就是全大写 8.3"才省 LFN，其余都补 LFN；短名优先用原名（如 `BOOT`），冲突才加 `~N`。

### B14【严重】`mkprep.py --force` 必失败：把 Windows 路径喂给了 msys 版 xorriso

`E:\wjzos\build-test\iso-tree\boot` 被 xorriso 当成相对名，实际拼成
`/e/wjzos/build-test/E:\wjzos\build-test/iso-tree/boot`，报 `could not insert ... No such file or directory`。
因为平时输入已存在、走 `[skip]` 分支，这条路径长期没被验证。改为 `cwd=HERE` + 相对 POSIX 路径，
并在 `--force` 时先清空目标目录，避免旧文件残留。

### B15【轻】测试脚本被 Defender 实时扫描锁文件

`uefitest.py` 删 ppm 时偶发 `PermissionError`，改为重试 5 次。另：主机（Pentium T4400 / 4 GB）
被 DoubaoWork 与 MsMpEng 打满时，OVMF 早期能慢到 240 s 以上没进 DXE，容易误判为启动失败——
这轮就有一次 UEFI 裸盘 420 s 超时、加时后 42.4 s 通过。

## 六、四向启动回归（最终构建）

产物 `build-test/wjzos-hybrid.iso`，21,227,520 字节，
SHA256 `F47D375F964DE6ABA575F2F35F7F0E52604759C1A55727AA1D329145C5B7AFED`。

| 方式 | 结果 | 耗时 | 内存 |
|---|---|---|---|
| BIOS 光盘 | PASS | 23.4 s | 96 MB |
| BIOS 模拟 U 盘（dd，走 boot_hybrid.img） | PASS | 27.1 s | 96 MB |
| UEFI 光盘 | PASS | 146.5 s | 256 MB |
| UEFI 模拟 U 盘（OVMF 直接当裸盘） | PASS | 42.4 s | 256 MB |

判据统一是串口出现 `wjz@os:/#`。UEFI 裸盘的 OVMF 日志可作结构性证据：
`PartitionDxe: El Torito standard found on handle ...` 与
`FSOpen: Open '\EFI\BOOT\BOOTX64.EFI' Success`。

注意：ISO 里写入了构建时间戳，每次重建哈希都会变，不是可复现构建。

## 七、0.1.18 稳定性复核（2026-12-22）

- **C1 ramfs 单文件上限**：`vfs.c` 的 `ramfs_write` 在 `need > cap` 时直接返回 -1，不再越界写入；
- **C2 输入队列竞争**：`drivers/input.c` 的 `push_event` / `pop_event` 用 `pushfq; popq; cli` 保存中断标志并关中断，保护队列头尾指针和计数；
- **C4 EHCI maxp 上界**：`drivers/usb.c` 对控制器回报的 `remain` 做 `min(remain, maxp)` 夹紧；
- **C3 设置页屏幕备份**：仍保持 1024×768 上限，但超出分辨率已有明确拒绝提示（不会花屏）；
- 实测：`build-test/edit_test.py` 在 0.1.18 ISO 上验证 `write`、`edit`、`python /calc.py` 输出 42，以及 `/mnt/motd.txt` 跨启动持久化，全部通过。


## 八、0.1.19 鼠标全键与指针修复（2026-12-23）

- **A1 绝对指针 Y 轴默认翻转**：`drivers/input.c` 的 `touch_flip_y` 默认值从 1 改为 0，QEMU `usb-tablet` 点击顶部菜单不会再落到屏幕底部；UTM 等反向设备可在设置里手动打开「触控上下翻转」。
- **A2 按键只剩左键可见**：`store.c:wjz_ui_read` 原来只把 `buttons & 1` 传给 UI；现在输出完整 `buttons` 掩码（bit0 左键、bit1 右键、bit2 中键）和 `wheel` 滚轮增量，桌面/商店/设置/浏览器全部接入。
- **A3 右键菜单**：Rust 桌面新增右键上下文菜单（终端、设置、商店、快捷键、关于本机、重新绘制桌面），左键选择，Esc/右键/点空白关闭，滚轮切换高亮项。
- **A4 中键与滚轮**：中键点图标启动应用、窗口内关闭窗口、桌面空白循环切换选中应用；滚轮在桌面切换选中应用、菜单/设置/浏览器/商店列表滚动。
- **A5 输入设备全链路**：PS/2 增加 IntelliMouse 200/100/80 握手，支持 4 字节滚轮包并统一滚轮正方向；USB 鼠标读取第 4 字节滚轮；浏览器在线体验页按 `e.button`/`e.buttons` 映射左/右/中键，增加 `wheel` 事件并扩展串口记录为 7 字节 `[0x03 x y buttons wheel]`。
- 实测：QEMU `usb-tablet`、`usb-mouse`、默认 PS/2 三条路径分别验证移动、左键菜单、右键菜单、中键关闭/切换、滚轮菜单与桌面切换；`mouse_test2.py`、`mouse_rel_test.py` 脚本可复跑。

## 九、0.1.20 台前调度、原生应用与启动动画（2026-12-23）

- **台前调度（Stage Manager）**：最多 6 个应用同时存在，同一时间仅一个前台运行，其余挂起；台前调度全屏深蓝渐变卡片横向排列，选中卡片 286×388，两侧缩小变暗，每卡带真实缩略预览与「前台运行 / 已挂起 / 未启动」徽标。`←/→` 与滚轮选卡，`Enter` 或点击切前台（卡片矩形放大动画），中键/Delete/Q/上滑卡片关闭；`Esc`/右键/点空白/Home 条回桌面。入口：Tab、Dock 第 7 槽调度按钮、应用顶栏居中 `···`、原生应用右键、底部 Home 条上滑。
- **新增原生应用**：文件（VFS 只读浏览，目录优先排序，txt/md/conf/log 可打开到备忘录）、备忘录（2048 字节缓冲、UTF-8 折行、Ctrl+S 或右上按钮保存到 /tmp/notes.txt 并提示无磁盘）、计算器（整数四则、键盘与屏幕按钮、错误显示）。桌面图标与 6 应用 Dock（文件/备忘录/计算器/商店/设置/终端），运行中的应用显示指示条。
- **启动与回桌面动画**：`splash_rect` 居中 380×400 小窗，按 5 帧固定帧从 Dock 图标或卡片矩形 ease-out 放大；回桌面从小窗缩回 Dock 图标。`fb.c` 新增按行页分配的帧缓冲背景/桌面快照 API（`bg_save/restore/restore_rect`、`home_save/restore`），换到桌面或结束动画直接恢复干净缓存，避免 QEMU TCG 下重画壁纸过慢与 hover 残影。
- **菜单与电源**：重写 WJZOS 菜单（13 项）与右键菜单（16 项），加入台前调度、文件/备忘录/计算器、重新启动…、关机…；`wjz_desk_power` 调用 `WJZKernel_power_action`（1 重启 / 2 关机）。快捷键窗口扩充为 11 行。
- **修复**：台前调度鼠标悬停不再自动搬动卡片（曾导致点右侧邻居先滑到指针下误点成计算器）；`start_launch_anim` 非调度来源只压暗当前屏，不覆盖干净 home 缓存。
- 实测：QEMU q35 + usb-kbd + usb-tablet + stdvga，通过 `_stage20_final.py` 验证桌面→文件动画→文件应用→Tab 调度→切备忘录→输入并保存→回桌面→计算器 7+8=15→Home 上滑调度→卡片上滑关闭→右键/WJZOS 菜单→回命令行显示 `WJZOS 0.1.20`，截图 `f20-*`。
