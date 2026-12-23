# WJZKernel 使用指南（网络 / 内存 / UEFI / Python）

> 对应改动：2026-11 这次修复
> 涉及文件：`WJZKernel/{net.c,dhcp.c,drivers/net.c,pci.c,mm.c,main.c,py.c,py.h,shell.c,Makefile}`
> 构建脚本：`build-test/*.sh`（Windows + MSYS2 用，见文末）

---

## 1. 网络：插了网线却上不了网

### 之前为什么不通（四个独立原因）

| # | 原因 | 位置 | 现象 |
|---|------|------|------|
| 1 | `make run` 根本没给 QEMU 加网卡 | `WJZKernel/Makefile` | 启动即报"没有可用网卡" |
| 2 | 只扫 PCI bus 0 | `pci.c` | 真机网卡在 PCIe 根端口后面（bus 1/2）时"看不到网卡" |
| 3 | 只认 Intel 82540EM(8086:100E) | `drivers/net.c` | 真机（Realtek/Intel I219）报"未驱动" |
| 4 | **没有 DHCP，地址写死 10.0.2.15** | `net.c` | 插上网线也没有 IP/网关/DNS，浏览器必然打不开 |

第 4 条是"插网线也不通"的根子：`10.0.2.0/24` 是 QEMU 用户态网络（slirp）专用的网段，
真实局域网里没有这个网段，也没有谁替你做 NAT。

### 现在的行为

1. 启动时用 `pci_scan()` **扫描全部 PCI 总线**（遇到 PCI-to-PCI 桥就递归进次级总线），
   收集所有 `class=02/00` 的网络设备，再逐个交给驱动表 probe。
2. 网卡就绪后**先跑一次 DHCP**（`WJZKernel_dhcp_run(4000)`，4 秒超时）：
   `DHCPDISCOVER`（0.0.0.0:68 → 255.255.255.255:67）→ `DHCPOFFER` → `DHCPREQUEST` → `DHCPACK`，
   拿到 IP / 子网掩码 / 网关 / DNS。
3. DHCP 失败就退回静态 `10.0.2.15 / 10.0.2.2 / 10.0.2.3`，**保证 QEMU 用户态网络照旧可用**。

### 新命令

```
net info      # 网卡型号、MAC、链路状态、IP/掩码/网关/DNS、地址来源(DHCP/静态)
net dhcp      # 手动重新要地址（6 秒超时）
net test      # 网关 ping -> DNS -> GET example.com 全链路自检
net ping/dns/get
lspci         # 列出所有 PCI 设备（排查"网卡到底在不在"）
```

`net info` 的输出就是排障入口：链路显示"未连接"说明物理层没起来（网线/交换机），
IP 来源显示"静态回退"说明 DHCP 没回应。

### 支持的网卡

| 型号 | vendor:device | 状态 |
|------|---------------|------|
| Intel 82540EM (QEMU e1000) | 8086:100e | ✅ 完整驱动 |
| Intel 82545EM / 82540EP / 82541 / 82542 | 8086:100f/1015/1016/1017 | ✅ 同族 |
| Intel 82574L | 8086:10d3 | ✅ 同族 |
| Intel I217-LM | 8086:153a | ⚠️ 按 e1000 处理，部分机器可用 |
| Marvell Yukon-2 全家族（88E8040/8055/8070…） | 11ab:434x/435x/436x | ⚠️ 只读识别（`net probe`），收发未实现 |
| 其它（Realtek RTL8111/8168、Intel I219/I225、Atheros 无线…） | — | ❌ 未驱动，开机打印型号 |

**认不出来的网卡不会静默失败**：启动日志和 `net` 命令会打印 `vendor:device`
（认得出家族的会直接写型号，例如 `Marvell Yukon-2 FE+ (88E8040 系列) 驱动未实现`）。
补驱动就是往 `drivers/net.c` 的 `g_drivers[]` 里加一项。

### 这台机器上的两块网卡（2026-11-10 确认）

| 网卡 | ID | 现状 |
|------|----|------|
| 有线 Marvell Yukon 88E8040（PCIe） | `11ab:4354` | 已实现**只读识别**（芯片型号/MAC/链路速率），**收发驱动未实现** |
| 无线 Atheros AR9285 | `168c:002b` | 未支持；需要完整 802.11 协议栈，不在当前范围内 |

`net probe` 会做识别并把结果打出来：

```
wjz@os:/# net probe
识别 Marvell Yukon-2 网卡 (只读, 不做 DMA)...
型号      Yukon-2 FE+ (88E8040 系列)
芯片 ID   0xb8
MAC       00:24:54:9c:80:f5
链路      已连接
速率      100 Mbps, 全双工
```

识别走的是 Linux `sky2` 驱动里的真实寄存器偏移（不是猜的）：
`B2_CHIP_ID 0x011b`、`B2_MAC_1 0x0100`、GMAC 端口 0 基址 `0x2800` 上的
`GM_SMI_CTRL/DATA`，全程有界循环、只读，**最多一次有界软复位**，所以即使
芯片不响应也只会打印"读不到"，绝不会把启动挂死。

### 为什么收发还没写

Yukon-2 的收发需要配三套东西：TX 描述符环、RX 描述符环 + 芯片内部 SRAM
缓冲、状态环（`struct sky2_tx_le/rx_le/status_le` 都是 8 字节），还要做
PHY/MAC 初始化。写错一个地址，设备就会 DMA 到内核内存 —— 而这块网卡
既没有硬件可测，QEMU 也不模拟。

**2026-11-13 更新：收发已经写了**（`drivers/marvell_net.c`），在真机上待验证：

| 阶段 | 内容 | 状态 |
|------|------|------|
| PHY 上电 + 自协商 | `net up` 的前 6 步 | ✅ 真机验证：88E8040，100M 全双工链路起来了 |
| MAC 地址 | 读 `B2_MAC_1` 起的 6 个连续字节 | ✅ 已修（之前读 0x0108 导致后两字节错） |
| 队列 RAM 划分 | `B2_E_0` → `sky2_ramset` 公式 | ⏳ 待真机验证 |
| BMU / 预取单元 | `Q_CSR`、`PREF_UNIT_*` | ⏳ |
| RX 描述符环 | 64 块 2KB 缓冲，整帧 DMA | ⏳ |
| TX 描述符环 | `OP_PACKET\|HW_OWNER` + `EOP` | ⏳ |
| 状态环 | `STAT_*` 寄存器 + `OP_RXSTAT` | ⏳ |

`net up` 现在一次做完：PHY → 队列 RAM → 描述符环 → 接管网卡 → DHCP。
失败会明确打印是哪一段（PHY 第几步 / `-101` 内存不足 / `-102` 环分配失败 /
"DHCP 没回应"）。

### 补完 Yukon-2 收发需要做什么（照 Linux sky2 抄）

参考源码已放在 `E:\toolchain\ref\sky2.{c,h}`（Linux 主线，用 GitHub contents
API 拉的）。需要移植的函数与寄存器：

| 步骤 | sky2 函数 | 关键寄存器 |
|------|-----------|-----------|
| 1 上电 | `sky2_power_on` | `B0_POWER_CTRL(0x0007)`、`B2_Y2_CLK_CTRL(0x0120)`、`B2_Y2_CLK_GATE(0x011d)` |
| 2 复位 GMAC | `sky2_gmac_reset` | `SK_REG(port,GMAC_IRQ_MSK)=0x0f0c`、`GM_RX_CTRL=0x0c` |
| 3 MAC 初始化 | `sky2_mac_init` | `GPHY_CTRL 0x0f04`、`GMAC_CTRL 0x0f00`、`GM_TX_CTRL 0x08`、`GM_SRC_ADDR_*`、`RX_GMF_CTRL_T 0x0c48`、`TX_GMF_CTRL_T 0x0d48` |
| 4 PHY 起链路 | `sky2_phy_power_up` + `sky2_phy_init`（**370 行的分支矩阵，按 chip_id=0xb8 精简**） | MDIO：`GM_SMI_CTRL/DATA`（GMAC 基址 0x2800），PHY 寄存器 0x00/0x04/0x01/0x11 |
| 5 队列 RAM | `sky2_ramset` / `sky2_qset` | `RB_ADDR(q,0x28)`、`RB_START/END/WP/RP`、`Q_ADDR(q,Q_CSR)=0x34` |
| 6 预取单元 | `sky2_prefetch_init` | `Y2_QADDR(q,PREF_UNIT_*)`，环地址必须 8 字节对齐、物理地址 <4GB |
| 7 收包 | `sky2_rx_add` + 状态环 | 状态环 `sky2_status_le`，`OP_RXSTAT=0x60`，`GMR_FS_LEN=0x7fff<<16`，`GMR_FS_RX_OK=1<<8` |
| 8 发包 | `sky2_tx` | `sky2_tx_le` 的 `opcode=0`，写完 `Q_ADDR(txq,Q_DONE)` |
| 9 轮询 | `sky2_status_intr` | 不用中断，直接查状态环 `status` 字段非 0 |

做法建议（按阶段打进度，每步一行）：

```
net up          -> [1/9] 上电 ... [2/9] GMAC 复位 ... 卡在第几步就报哪步
```

这样一次真机启动就能定位到具体阶段，不需要猜。**这一步需要真机配合**：
每次改完在你机器上 `net up`，把最后一行贴回来。

### 今天就能用上的路径

1. **QEMU + e1000**（推荐先跑通）：`make run` 已经内置网卡，DHCP 能拿到地址；
2. 换一块本内核已支持的网卡（Intel 8254x 或 e1000 兼容卡）；
3. 继续补 Yukon-2 收发驱动（需要你在真机上配合跑几次）。

### QEMU 里的三种用法

```bash
# 1) 用户态 NAT（默认，能上外网，10.0.2.x 会被 DHCP 忽略）
make run                     # 已内置 -netdev user,id=n0 -device e1000,netdev=n0

# 2) 桥接到真实局域网（需要主机装 tun/tap，Linux）
qemu-system-x86_64 -kernel WJZKernel.elf -m 1G \
  -netdev tap,id=n0,ifname=tap0,script=no -device e1000,netdev=n0

# 3) 换网卡型号
make run NIC="-netdev user,id=n0 -device rtl8139,netdev=n0"   # 该型号暂未驱动，仅作对照
```

---

## 2. 内存：以前最高只认 128MB

### 原因

`mm.c` 里写死了 `MM_MAPPED_LIMIT = 128MB`。当时的理由很实在：空闲链是"从 1MB 起每 1MB
盲写一个 free_block"建起来的，真机内存图在高地址有 MMIO 空洞，盲写会踩到设备。
所以干脆只管理低 128MB —— 这就是"最高只认到 128MB"。

### 现在的做法

- `main.c` 完整解析 multiboot2 的**内存映射表**（tag type 6），把所有可用区段收进
  `WJZKernel_mem_region_t[]`（低 1MB 和 4GB 以上裁掉，太碎的段丢掉）。
- `WJZKernel_mm_init_regions()` 按区段分别建空闲链；位图按 `[最低地址, 最高地址)`
  整个跨度建（空洞也占位图，下标就是纯地址运算）。
- **回收合并时只允许和同一区段内的 buddy 合并**（`same_region()`），绝不跨空洞。

上界仍是 4GB，因为 `boot.S` 只 identity map 了 4GB（2048 个 2MB 大页）。
要支持 4GB 以上，得把页表扩到 4 级更多项或改成按需映射。

### 验证

```bash
qemu-system-x86_64 -kernel WJZKernel.elf -m 2G ...   # 现在 info 里应显示约 2GB
```
启动日志会打印每个可用区段（基址 + MB 数），`info` 命令显示总量/空闲。

---

## 3. UEFI：以前只能 BIOS 启动

### 原因

**不在内核，在打包**。`grub-mkrescue` 只有在主机装了 GRUB 的 EFI 平台模块时，
才会往 ISO 里塞 `/EFI/BOOT/BOOTX64.EFI`。缺了它，生成的 ISO 就是纯 BIOS 镜像，
UEFI 机器上的启动菜单里根本看不到这个盘。

内核侧其实早就准备好了：`boot.S` 的 multiboot2 头里请求了 framebuffer tag
（1024x768x32），`fb.c` 拿到线性帧缓冲就直接用，不依赖 VGA 文本模式。

### 现在的做法

`make iso` 会先检查 `/usr/lib/grub/x86_64-efi`（或 `/usr/share/grub/x86_64-efi`）
是否存在，不存在就**明确告警并给出安装命令**，不再默默产出纯 BIOS 镜像。

```bash
# Ubuntu/Debian
sudo apt install grub-efi-amd64-bin mtools xorriso
# Arch
sudo pacman -S grub-efi-x86_64 mtools libisoburn

make iso
# BIOS 机器
qemu-system-x86_64 -m 1G -cdrom WJZKernel.iso
# UEFI 机器（QEMU 用 OVMF 模拟）
qemu-system-x86_64 -m 1G -cdrom WJZKernel.iso -bios /usr/share/ovmf/OVMF.fd
```

**注意**：这个 ISO 没有签名，UEFI 机器上必须在固件里**关闭 Secure Boot**，否则
固件会直接拒绝加载 GRUB。

---

## 4. Python：内核里直接跑 .py

### 为什么不是移植 CPython

CPython 需要 pthread / mmap / 动态链接 / 完整 libc，裸金属内核里没有这些。
所以写了一个自包含的 Python 子集解释器 `WJZKernel/py.c`（MiniPy），
编译进内核镜像，只依赖内核自带的 `malloc`（`heap.c`）、console 和 VFS。

### 用法

```bash
python                 # 没参数: 跑内置演示脚本
python /tmp/hello.py   # 跑 VFS 里的脚本
python -c "print(1+1)" # 直接执行一段代码
py ...                 # 同 python
```

### 支持的语法子集

- 变量、注释、空行；整数（十进制/0x/0b）、浮点、字符串（含 `\n \t \\` 转义）、
  `True/False/None`
- 运算符 `+ - * / // % **`、比较 `== != < <= > >=`、`and/or/not/in`
- `if/elif/else`、`while`、`for x in ...`、`break/continue/pass`
- `def`（位置参数 + 默认值）、`return`、递归（深度上限 60 层）
- `list` / `dict` / `tuple` 字面量、下标 `a[i]`、切片 `a[a:b]`
- 内置函数：`print/len/range/str/int/float/abs/min/max/sum/type/sorted/chr/ord/round/divmod/repr`
- 方法：`str.upper/lower/strip/lstrip/rstrip/split/join/replace/find/startswith/endswith/isdigit`，
  `list.append/pop/insert/remove/sort/reverse/extend/index/count/clear`，
  `dict.get/keys/values/items/update/pop`

### 不支持（会给出明确报错，不会静默算错）

`import`、`class`、`try/except`、`with`、`lambda`、生成器、f-string、文件 I/O、
元组解包、浮点高精度格式。

### 内存模型与限制

解释器所有对象从一次性 arena 分配（块链表），脚本结束/出错时统一释放，
因此没有引用计数也没有悬垂指针。代价：**长循环里产生的临时对象不会中途回收**，
占用超过 12MB 会报"内存不足"并停止脚本。跑脚本、算数、字符串处理足够，
别拿它跑百万次迭代。

### 脚本怎么放进系统

VFS 的根是 ramfs，开机是空的。目前三种办法：

1. `python`（无参数）跑内置演示；
2. `python -c "代码"` 直接执行；
3. 直接在内核里写文件：
   - `write <路径> <一行文字>`：覆盖写入并自动补换行；
   - `edit <路径>`：逐行输入，单独一行 `.` 保存，`Ctrl-C` 取消（单文件上限 24 KB）；
   - 写到 `/mnt/...` 会落到 ext2 磁盘，重启后仍在。示例：
     ```
     edit /calc.py
     x = 20
     y = 22
     print(x + y)
     .
     python /calc.py
     ```
4. 需要复杂脚本时仍可把文件放进 initrd。

---

## 5. 构建与验证

### 在 Windows 上真的跑起来了（2026-11-10 验证）

`build-test/wjzos-new.iso` 是用旧 ISO 里的 GRUB 引导链 + 新内核重新打包的
BIOS 可引导镜像，在 QEMU 11.1.3 里实测通过：

```
[内核] 启动协议 Multiboot 2 (GRUB)
[内核] 内存: 可用 2046 MB (1 个可用区段)      ← -m 2G，128MB 上限已消失
[内核] 显示模式: 1024x768x32
[内核] 网络: e1000 52:54:00:12:34:56 (10.0.2.15)   ← DHCP 拿到了地址
[内核] 输入法: 就绪 (Ctrl+Space)

wjz@os:/# net info
网卡      e1000
链路      网线已连接
IP        10.0.2.15   网关 10.0.2.2   DNS 10.0.2.3
地址来源  DHCP

wjz@os:/# net test
[1/3] ping 网关 10.0.2.2 ... 通, 0 毫秒
[2/3] DNS example.com ... 104.20.23.154
[3/3] GET http://example.com/ ... HTTP 200, 577 字节
标题: Example Domain (1 块)
网络全链路 OK

wjz@os:/# python
== MiniPy 演示 ==
a = 7
sorted: [1, 2, 3] len = 3
fib(10) = 55
...
```

复现步骤（脚本都在 `build-test/`）：

```bash
bash build-test/kernel.sh            # clang 编目标文件 + zig lld 链接
bash build-test/isoextract.sh        # 从旧 ISO 抠出 GRUB 引导链 (只跑一次)
bash build-test/isobuild.sh          # 换上新内核重新打包 ISO
python build-test/qboot.py 40 "net test"    # 启动 + 敲命令 + 串口日志 + 截图
```

### 验证过程中挖出的两个真 bug

| bug | 表现 | 根因 |
|-----|------|------|
| `strtok_r_local` 空指针解引用 | 挂载 `/dev` 时无限建节点，把 2GB 内存吃光；之后 libchewing、网卡驱动全部初始化失败 | `if (!str) str = *saveptr;` 在 `saveptr == NULL` 时解引用空指针（UB）。**clang -O2 借此把调用方的 `while (token)` 优化成死循环** |
| 内核镜像 24MB | GRUB 要把 18MB 的 0 读进来 | `.bss`/`.heap` 没标 `(NOLOAD)`，lld 把它们写进了文件 |

### 关于 `qemu -kernel`

QEMU 的 `-kernel` 只支持 Multiboot 1 **且只认 ELF32**，实测报
`Cannot load x86-64 image, give a 32bit one`。所以本内核在 QEMU 里必须走
GRUB（ISO），`boot.S` 里加的 Multiboot1 头对其它支持 ELF64 的 MB1
加载器有用，但救不了 QEMU。

### 写到 U 盘（Rufus 弹"需要下载 GRUB"怎么选）

**点「是」**，让它联网下载匹配的 GRUB 2.06。

原因：这个 ISO 是拿旧镜像里的 GRUB 引导链重打的（`build-test/isobuild.sh`），
里面只有 **El Torito（光盘引导）**。U 盘在 BIOS 眼里是一块硬盘，走的是 MBR 代码；
我实测把 ISO 当硬盘喂给 QEMU 时，MBR 里的 GRUB 只打出 `GRUB` 三个字母就报
Read Error —— 因为那份 MBR 里没有可用的 core.img 定位信息（xorriso 的
`--grub2-mbr` 需要 GRUB 原厂的 `boot_hybrid.img` 模板，手上没有）。

所以 U 盘能启动，靠的正是 Rufus 把引导器**重写**一遍；它按镜像里的 GRUB 版本
去找 2.06 的安装文件，版本对上才能引导。选「否」（用 Rufus 自带的 2.14）
大概率版本不兼容。选「取消」就什么都不写。

另外两条更省事的路（不走 Rufus）：

- **Ventoy**：U 盘装一次 Ventoy，之后把 ISO 直接拷进去即可，BIOS/UEFI 都能起，不需要管 GRUB 版本；
- **VMware / QEMU / VirtualBox**：直接挂 ISO，和我在 QEMU 里验证的方式一样。

UEFI 机器记得**关 Secure Boot**（镜像没签名）。



### Linux（正式构建 ISO）

```bash
cd WJZKernel && make && make iso
```

### 本次验证结果

| 项目 | 结果 |
|------|------|
| 全部 59 个目标文件编译（clang 23, `--target=x86_64-unknown-elf`） | ✅ 0 error |
| ELF 链接（zig/lld） | ✅ 0 error，无未定义符号 |
| 产物 | `WJZKernel.elf` 4,309,168 B；`.bin` 4,264,524 B |
| multiboot2 头（前 32KB、校验和、framebuffer tag） | ✅ `elfcheck.py` 验过 |
| **QEMU 启动到 shell（GRUB + BIOS）** | ✅ 见上文 |
| **内存 >128MB** | ✅ `-m 2G` 报 2046 MB |
| **e1000 + DHCP + ping + DNS + HTTP** | ✅ `net test` 全链路 OK |
| **MiniPy 在内核里跑** | ✅ 演示输出正确 |
| `lspci` / `net probe` / 键盘输入 | ✅ 实测可用 |
| UEFI 引导 | ⚠️ ISO 带 UEFI 引导项，但没有 OVMF 固件，未实测 |
| Marvell Yukon-2 收发包 | ⚠️ 未实现（见第 1 节），真机待验证 |


