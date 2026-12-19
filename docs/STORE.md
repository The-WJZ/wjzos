# 应用商店（store）

内核里的应用商店，逻辑用 Rust 写，链进内核当模块跑。

## 它是什么

不是独立进程、不是用户态程序，而是编译成 `staticlib` 后直接链进 `WJZKernel.elf` 的一段 `no_std` Rust 代码：

```
WJZKernel/ruststore/src/lib.rs   商店逻辑（Rust, no_std, ~500 行）
WJZKernel/store.c                C 胶水：把内核能力包成 wjz_http_get / wjz_save_file / wjz_run_file ...
WJZKernel/shell.c:1236           注册 `store` 命令 → wjz_store_run(argc, argv)
```

Rust 侧只依赖 9 个平坦的 C 函数（输出、HTTP、文件、ext2、列目录、跑 ELF），不知道 vfs/ext2/task 的任何细节，所以内核内部 ABI 变动不会牵连它重写。

编译目标是 `x86_64-unknown-none` + `-Z build-std=core,compiler_builtins`，产物 `libwjzstore.a` 约 900 KB，由 `build-test/kernel.sh` 自动构建并链接。机器上没有 cargo 时会自动跳过，内核退化成 `store` 命令只打一句提示。

## 命令

| 命令 | 作用 |
|---|---|
| `store` / `store help` | 用法 |
| `store list`（`ls`） | 列出清单里的应用，标出已装 |
| `store info <名字>` | 单条详情 + 安装命令 |
| `store install <名字>`（`get`） | 下载到 `/mnt/apps/<名字>.elf`，没有 ext2 盘时退到 `/tmp` |
| `store installed` | 看安装目录里有什么 |
| `store run <名字>` | 跑已安装的 ELF（走内核 `task_create` + 调度） |
| `store update` | 强制重拉清单 |

清单是纯文本，一行一个应用，`|` 分隔五个字段：

```
id|名字|版本|体积|一句话说明
sysinfo|系统信息|0.1.0|6.7 KB|内存、任务与时钟概览
```

商店请求 `http://10.0.2.2:8080/store/index`（QEMU 用户网络里 10.0.2.2 就是宿主机）和 `.../store/<id>.elf`。宿主机起一个静态服务即可：

```bash
cd build-test/wwwroot && python -m http.server 8080
```

## 下载流程做了什么

1. 没有网络就先提示 `net dhcp`，不硬失败；
2. `wjz_http_get` 把内容读进 64 KB 的静态缓冲（`.bss`，不占堆）；
3. **先验 ELF 魔数**（`7f 45 4c 46`）——服务器 404 时 HTTP 层可能把错误页当 200 交上来，不校验就会把垃圾写进磁盘；
4. 有 ext2 就写 `/mnt/apps/`，没盘就退到 `/tmp` 并明确告诉用户"内存盘，重启丢失"；
5. **写回读逐字节比对**，一致才算装好（ext2 的位图/间接块最容易出错）。

## 离线兜底

连不上服务器时用编进内核的 `BUILTIN` 清单。这份清单**只放服务器上真的挂着包的应用**——早先版本把 `shell`/`settings` 这类内建功能也列了进去，结果离线时用户能看见、点安装必然 404，比列表为空更糟。内建功能看 `help`。

## 怎么加一个应用

1. 写一个用户态 C 程序，`int 0x80` 直接调 syscall，链接到 `0x8000400000` 以上（`build-test/user/user.ld`，见 `hello.c` / `sysinfo.c` / `vm.c`）；
2. 编译：`clang --target=x86_64-unknown-elf -ffreestanding -nostdlib -mcmodel=large -T user/user.ld`；
3. 把 `.elf` 放进 `build-test/wwwroot/store/`，在 `store/index` 里加一行；
4. 内核里不用改任何东西。

## 已知限制

- **没有 ext2 盘时装进内存盘**，重启就没了。挂一块真的 ext2 磁盘才落到 `/mnt/apps`。
- 没有依赖解析、没有版本升级、没有签名校验（只验 ELF 魔数 + 写回读一致性）。
- 清单整体读进 16 KB 缓冲，条目很多时需要改成分页。
- 下载上限 64 KB，够放小工具，放不了大东西。

## 验证记录

`s2-vm`（QEMU + virtio 磁盘 + e1000，串口判据）：

```
wjz@os:/# store list
清单已更新（187 字节）
  sysinfo   系统信息   0.1.0  6.7 KB  -
  hello     Hello     0.1.0  4.8 KB  -
  vm        虚拟机面板  0.1.0  9.9 KB  -
  3 个应用
wjz@os:/# store install vm
收到 10152 字节，写入 /tmp/vm.elf ...
装好了: /tmp/vm.elf（写盘后已逐字节校验，内存盘，重启丢失）
wjz@os:/# store run vm
== WJZOS 虚拟机面板 ==
  CPU 厂商: AuthenticAMD   最大基础叶子: 13
  虚拟化: 在虚拟机里 (CPUID 置了 hypervisor 位)
  文件系统: 读到 /etc/welcome.txt 第一行 (43 字节)
进程已退出 (0)
```

截图 `build-test/s2-vm.png`。
