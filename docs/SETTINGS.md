# wjz-settings — WJZOS 设置（Rust + Iced）

仿 [ClassIsland](https://github.com/ClassIsland/ClassIsland) 设置界面的版式与观感做的一版设置应用。

> **授权说明**：ClassIsland 是 **GPL-3.0**。这里**只参考了信息架构和视觉风格**
> （左侧分组导航、右侧「图标 + 标题 + 说明 + 右侧控件」的卡片、分节标题、
> 圆角卡片），代码全部用 Iced 从零写，没有复制它的任何 XAML / C# 代码或资源。
> 本项目保持 MIT。可以对照 `docs/REFACTOR-PLAN.md` 的 D7 条。

## 长什么样

浅色（默认）：

![浅色](images/settings-light.png)

深色 + 紫罗兰强调色（"主题与颜色"页）：

![深色](images/settings-dark.png)

```
┌───────────────────┬──────────────────────────────────────────────┐
│ 设置              │  显示                                        │
│ WJZOS             │  亮度、分辨率与缩放                          │
│                   │                                              │
│ 系统              │  屏幕                                        │
│ ▏屏 显示          │  ┌────────────────────────────────────────┐  │
│  音 声音          │  │ 亮  亮度                         [——●——] 72%│
│  电 电源          │  └────────────────────────────────────────┘  │
│                   │  ┌────────────────────────────────────────┐  │
│ 个性化            │  │ 夜  夜间模式                     [ ●  ]  │  │
│  色 主题与颜色    │  └────────────────────────────────────────┘  │
│  字 字体          │  ┌────────────────────────────────────────┐  │
│                   │  │ 分  分辨率              [1024 × 768 ▾]  │  │
│ 连接              │  └────────────────────────────────────────┘  │
│  网 网络          │                                              │
│                   │  外观                                        │
│ 其它              │  …                                           │
│  讯 关于本机      │                                              │
│                   │                                              │
│ WJZOS 0.1.3       │                                              │
└───────────────────┴──────────────────────────────────────────────┘
```

- 左侧 248px 固定栏：分组标题（小字、次要色）+ 导航项；选中项有 **3px 强调色竖条** + 14% 强调色底
- 右侧：页标题（26px 半粗）+ 副标题 + 滚动区；每页按「分节」分组，卡片之间 4px 间距
- 卡片：圆角（可调，默认 8px）+ 1px 细边框 + 极淡投影，左侧图标、标题 14px、说明 12px 次要色，右侧控件右对齐
- 控件：开关（toggler）、滑块（右侧显示 72% / 1.00× / 15 分钟）、下拉（pick_list）、只读值、小按钮、强调色圆点

## 主题

配色是自定的 Fluent 风格两套：

| 角色 | 浅色 | 深色 |
|------|------|------|
| 窗口底 | `#F3F3F3` | `#1F1F1F` |
| 侧栏 | `#EBEBEB` | `#252525` |
| 卡片 | `#FFFFFF` | `#2C2C2C` |
| 细边框 | `#E2E2E2` | `#3A3A3A` |
| 次要文字 | `#636363` | `#A6A6A6` |

强调色 6 选 1（蔚蓝 / 青碧 / 翠绿 / 暖橙 / 玫红 / 紫罗兰），切换后按钮、开关、选中态一起变。

## 目录

```
Cargo.toml                          # workspace
desktop/crates/wjz-settings/
├── Cargo.toml
└── src/
    ├── main.rs                     # App / Message / update / 持久化
    ├── model.rs                    # 导航结构、每页卡片定义、取值
    ├── theme.rs                    # 调色板 + 卡片/侧栏/导航样式
    └── view.rs                     # 界面组装
```

取值存在 `%APPDATA%\WJZOS\settings.json`（形如 `{"vals":{...},"accent":n,"page":n}`），改一下立即落盘。

## 内核里的设置页（`settings` 命令）

ISO 里没有 Windows 程序，设置页编在内核里：shell 敲 `settings` 就进一张
1024×768 全屏设置页（5 页：启动 / 显示 / 外观 / 输入 / 关于）。

- 数据文件：`/etc/settings.conf`，一行一个 `key=value`；键名与桌面端
  `wjz-settings` 完全一致（`start_mode`、`theme`、`resolution`、`touch_abs`…），
  值是选项序号（0 起）。
- 改动即时写回 `/etc`；如果 ext2 已经挂到 `/mnt`，再整份镜像一份
  `/mnt/settings.conf`，下次进设置页优先读 `/mnt` 那份，所以重启后设置还在。
  （ext2 的 vfs_ops 不支持 O_CREAT，镜像是 `ext2_unlink` + `ext2_create` 整文件写，
  注意 `ext2_create` 成功时返回新 inode 号而不是 0。）
- 操作：Esc 退出、Tab 或数字 1–5 切页、↑↓ 选择、Enter/←→ 改值、鼠标点右侧控件，
  右上角 `×` 关闭。
- 目前真正接进启动流程的键：
  - `boot_log=0`：initrd 解包之后的开机日志（驱动、网络、磁盘、调度、USB 枚举）
    全部静音；内存/VFS/initrd 这几行结构性日志保留，出问题时有线索。
  - `touch_abs=0`：USB 绝对坐标设备（UTM/usb-tablet、触控屏）改成按相对
    鼠标解释，发两次报告的差值，指针不再"跳到"按下的位置。
  - `selftest=1`：开机打印一段 `[自检]` 汇总（内存/显示/输入/磁盘/网络），
    没有网卡记一条警告；`selftest=0` 就不跑。
  - `start_mode`：会打印实际行为（`[启动] start_mode=桌面 …`），但桌面环境
    还没做，三种取值目前都落到终端——这是明说，不是配置没生效。
  - `theme=1`（明亮）：整块文本控制台换成黑字白底，标签栏换成浅灰栏底 +
    白色选中页签 + `#0078D4` 强调色，shell 横幅/提示符/index 里目录名同步
    换浅色取色；`theme=0/2` 保持原来的深色。
    读取时机放在 ext2 挂载成功、第二次 preload 之后（`/etc` 那份永远是
    initrd 默认值，磁盘上的 `/mnt/settings.conf` 才是改过的），在设置页里
    改完退出也会立刻换肤。像素已画上去的旧字没法改色，所以切明亮时会清屏
    （串口日志仍完整），随后打印一行 `WJZOS 0.1.3 · 明亮主题`。

源码 `WJZKernel/settings.c`，入口 `WJZKernel_settings_run()`；启动流程用
`WJZKernel_settings_preload()` + `WJZKernel_settings_boot(key, def)` 取键值。
`Makefile` 的 `C_SRC` 和 `build-test/kernel.sh` 的 `OBJS` 都要带上 `settings`。
initrd 的默认配置写在 `build-test/mkinitrd.sh` 里（`/etc/settings.conf`）。

## 账号注册 / 使用统计 / 检查更新（`account.c`）

和登录无关：没有密码、没有登录页。目的只有三个——统计有多少台机器在用、把
设备与版本上报、从服务器拉更新清单。

- 数据文件 `/etc/account.conf`（ext2 挂上后镜像 `/mnt/account.conf`）：

  ```
  device_id=<16 位十六进制>
  name=<用户名>
  email=<邮箱>
  registered=0/1
  boots=<开机次数>
  endpoint=http://192.168.1.221:8080
  ```

- 设备 ID：拿 e1000 的 MAC 做两轮 FNV 得到 16 位十六进制；没有网卡时用开机
  时间 + 固定盐，仍然稳定。首次启动自动生成，之后一直沿用。
- 开机计数：`main.c` 在磁盘挂载之后调 `WJZKernel_account_boot()`，读
  `/mnt` 优先、`/etc` 兜底，`boots+1` 后写回并镜像。
- 注册：`register` 命令（或设置页「账户 → 注册账号」）先打印"会发送哪些字段"，
  必须输 `y` 才发；上报走 HTTP GET 的查询参数（内核 http.c 只有 GET）：

  ```
  GET <endpoint>/api/register?device=..&name=..&email=..&ver=0.1.3&boots=..
  ```

  成功（HTTP 2xx）才把 `registered=1`；失败也保存本地，联网后再跑一次即可。
- 更新：`update` 命令 GET `<endpoint>/api/latest?ver=0.1.3&device=..`，
  把服务器返回的 JSON 正文打出来，版本号由人判断。
- 设置页第六页「账户」：设备 ID / 注册状态（只读）+「注册账号」「检查更新」
  两个动作按钮。按钮只把动作记下来并退出页面，由 shell 在页面外执行，
  否则向导输出会被设置页的帧缓冲盖住。

服务端只要按上面的路径回 200 + 一段 JSON 就行，参考
`build-test/reg_server.py`（局域网统计服务器，监听 `0.0.0.0:8080`，数据落
`build-test/reg-store.json`，浏览器打开 `http://<本机IP>:8080/` 就是统计页）。

### 同一局域网怎么用（含 UTM）

1. 服务器端（这台 Windows）：

   ```powershell
   E:\toolchain\msys64\clang64\bin\python.exe E:\wjzos\build-test\reg_server.py 8080
   ```

   还要放行 8080 入站，否则别的机器连不进来（需要管理员）：

   ```powershell
   New-NetFirewallRule -DisplayName "WJZOS reg server 8080" -Direction Inbound `
     -Protocol TCP -LocalPort 8080 -Action Allow -Profile Any
   ```

2. 系统这端：默认上报地址就是 `http://192.168.1.221:8080`，换机器/换网改它：

   ```
   wjz@os:# account server 192.168.1.100:8080
   wjz@os:# account            # 核对"上报地址"这一行
   ```

   不带协议时自动补 `http://`，改完写进 `account.conf`。

3. UTM 里网络模式决定能不能通：

   - **共享网络（Shared，默认）**：guest 是 `192.168.64.x`，网关 `192.168.64.1`，
     经宿主 NAT 出去，能访问宿主的 `192.168.1.221`。
   - **桥接（Bridged）**：guest 直接拿 `192.168.1.x`，此时宿主机防火墙必须放行 8080。

   内核默认静态地址是 QEMU 那套 `10.0.2.15/10.0.2.2`，在 UTM 下不动它就连不上，
   所以开机先 `net dhcp`，再 `register`。

4. 验证：`register` → 输用户名/邮箱 → `y`，出现"注册成功（HTTP 200）"；
   宿主浏览器开 `http://192.168.1.221:8080/`，设备数和累计开机各加一。

命令行里 `account` 随时看设备 ID、注册状态、开机次数和上报地址。


> 块设备/ ext2 挂载被挪到"设备驱动"之前：`/mnt/settings.conf` 只有早点挂上，
> 磁盘里那份配置才能管住驱动之后的日志。virtio-blk 只依赖 mm + PCI 直接端口
> 访问，提前初始化没有副作用（QEMU 实测正常）。

## 构建 / 运行

```bash
# Windows (MSYS2, 本机验证用)
bash build-test/rustbuild.sh          # 出 release 版
# 产物在【仓库根】的 target/ 下（因为是 workspace），不是在 crate 目录里
./target/release/wjz-settings.exe     # 21.6 MB，启动几乎瞬时
# 对比：debug 版 target/debug/wjz-settings.exe 有 250 MB，启动要 20 秒

# Linux
cd desktop/crates/wjz-settings && cargo run --release
```

> 本机 crates.io 直连会卡在 "Updating crates.io index"，已在
> `E:\toolchain\cargo-home\config.toml` 配了清华 TUNA 的 sparse 镜像。

## 踩过的坑（都修了）

1. **中文全是豆腐块**
   Iced 只认「显式加载进来」的字体，`Font::with_name("微软雅黑")` 并不会去
   找系统字体。修法：启动时按候选列表 `std::fs::read` 一个中文字体，用
   `application(..).font(bytes)` 加载，再把 `default_font` 设成它的族名。
2. **只有标题是豆腐块，正文正常**
   `Font { weight: Medium, ..Font::DEFAULT }` 把字体族留成了 SansSerif（内置
   Roboto，无汉字），一改字重就整片回退。修法：`theme::font(weight)` 一律
   带上 `Family::Name(加载到的族名)`。
3. **Medium/SemiBold 仍然缺字**
   `msyh.ttc` 里只有常规字重，500/600 匹配不到。修法：额外加载 `msyhbd.ttc`，
   标题直接用 `Weight::Bold`（700）。
4. **配置读不进去**
   `Set-Content -Encoding utf8` 会带 BOM，`serde_json` 直接解析失败并静默
   回退默认值。写配置要用不带 BOM 的 UTF-8。

## 还没做的

- 界面是**独立进程的桌面程序**，还没接 `wjzhal` / `wjzipc`（所以点按钮只会提示"还没接后端"）
- 响应式断点（窄屏收起侧栏、手机宽度改单列）还没做
- 国际化、搜索框、插件设置页（ClassIsland 那套 `SettingsExpander` 的扩展机制）
- Iced 的 debug 版启动要 20 秒左右（wgpu 初始化 + 250MB 二进制），日常用 release 版

