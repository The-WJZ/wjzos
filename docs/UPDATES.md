# 更新 (update)

## 现在能做什么

第二档完成: 查到新版本后可以直接把完整 ISO 下载到 `/mnt`, 下载完用 SHA256 校验。

| 入口 | 行为 |
| --- | --- |
| 终端 `update` | 查版本, 打印服务器清单里的版本/地址 |
| 终端 `update -d` | 查版本 → 有新版本就下载 → 校验 → 报路径 |
| 设置 → 账户 → 检查更新 | 页内弹窗: 已最新 / 发现新版本 → 下载 / 稍后 → 进度条 → 下载完成或失败 |

下载文件固定落在 `/mnt/wjzos-<版本>.iso`。同名旧文件会先删掉再写，失败时半成品也会删掉，不会留一个读不完的空壳。

## 服务端要求

`GET /api/latest?ver=<当前版本>&device=<设备ID>` 返回 JSON:

```json
{"version":"0.1.8","size":21266432,"sha256":"ABC...","url":"http://host/wjzos-0.1.8.iso","notes":"..."}
```

- `url` 必须是 `http://`。`https` 和 `chunked` 暂不支持（会直接报错，不会悄悄写坏文件）。
- 必须给 `Content-Length`；下载上限 512MB。
- `sha256` 可以留空：留空就只下载不校验，界面会注明「清单没给 SHA256」。
- 官网服务 `build-test/reg_server.py` 会按请求的 `Host` 头拼 `url`，从 `127.0.0.1` 或局域网 IP 访问都能下。

## 实现要点

- `WJZKernel/http.c` 新增 `WJZKernel_http_download()`：头部读 4KB，正文按 16KB 流式交给回调，ISO 不整体进内存（内核堆只有 4MB）。
- `WJZKernel/ext2.c` 新增增量写：`ext2_write_begin/chunk/end/abort`，边下边分配块，支持一级/二级间接（1KB 块约 64MB，4KB 块约 256MB）。
- 下载期间把块位图、块组、超级块和间接表缓存在内存，结束/失败时一次性落盘；否则每写一个 1KB 块要读写 6 次元数据，21MB 镜像会慢到不可用。
- `WJZKernel/sha256.c` 是公开的流式 SHA-256（与 `tls.c` 内部的 static 版互不影响）。
- 删除文件现在会真正回收直接块、一级和二级间接块，并修正空闲块计数；重复下载同一个版本不会把磁盘吃光。

## 还没做（第三档）

- 写 `/boot` 替换内核、A/B 分区回滚、GRUB 引导新内核；
- 下载完自动重启 / 自动安装；
- 断点续传（现在失败要从 0 重来）。

## 测试

```powershell
python build-test/dl_server.py          # 假 0.1.8 + 6MB 镜像, 端口 8081
python build-test/dl_test.py console    # update / update -d, 下载两遍验证覆盖
python build-test/dl_test.py ui         # 设置页进度条截图
python build-test/ext2read.py build-test/testdisk_dl.ext2 /wjzos-0.1.8.iso out.bin
```

## 0.1.7 追加：A/B 自更新与文本光标

### A/B 自更新（第三档）

- ISO 作为可写 virtio 磁盘启动时，内核把新内核 / initrd 写进 ISO 里预留的另一槽（内核 8MB、initrd 4MB 各一份）。
- `update -i`：拉清单 → 下载 kernel / initrd 到非当前槽 → 校验 SHA256（不通过就不切槽）→ 写槽标记并重写 `/boot/grub/menu.cfg` 的 default。
- 重启后 GRUB 默认进新槽；回滚在 GRUB 菜单里手选 A（目前没有失败计数自动回滚）。
- 只有从可写 ISO 盘启动时才能用；CD / 只读方式只能检查更新，不能 `-i`。
- 数据盘用 `build-test/wjzos-data.ext2`（64MB ext2，第二块 virtio 盘挂 `/mnt`），`settings.conf` / `account.conf` 优先读这份。

### 文本光标

- 图形帧缓冲没有硬件光标，`console.c` 自己在当前字符格底部画 2px 横杠；等键盘时每 500ms 闪一次。
- 浏览器 / 设置页 / 开机动画进入时调用 `WJZKernel_console_caret(0)`，退出恢复，免得横杠浮在界面上。
- 等输入改成自己轮询 + `sti; hlt`：原来的 `WJZKernel_input_read` 是阻塞的，光标会一直亮着不闪。
### 弹窗遮罩

- 弹窗 / 等待框 / 进度框画之前先用 `WJZKernel_fb_dim()` 把整块屏幕压暗到 58%，页面退到后面，弹窗才像"当前能点的那个"。
- 进度框一秒重画多次，只在第一帧（0%）压暗一次，不然背景会越叠越黑。
- 阴影从浅灰改成近黑：背景已经暗了，浅灰阴影会变成一圈亮框。
- 弹窗关闭后由调用方 `redraw()` 重画自己的页面恢复亮度（设置页每个分支都这么做了）。