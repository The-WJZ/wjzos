# WJZOS 图标资源说明

本目录包含 WJZOS 系统的所有 .ico 图标文件（32x32 PNG 格式打包为 ICO）。

代码中通过 `WJZ_ICON("名称")` 获取图标路径，例如：
```c
GtkWidget *img = gtk_image_new_from_file(WJZ_ICON("battery"));
```

---

## 图标总览（172 个）

### 电池与电源

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `battery.ico` | 电池 | 电池状态、电源管理 |
| `charging.ico` | 充电中 | 充电状态指示 |
| `flash.ico` | 闪电 | 快充指示、高性能模式 |
| `power.ico` | 电源 | 电源按钮、关机 |
| `sleep.ico` | 休眠 | 休眠/睡眠模式 |

### 网络与连接

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `wifi.ico` | Wi-Fi | Wi-Fi 开关、连接状态 |
| `network.ico` | 网络 | 网络设置、通用网络 |
| `signal.ico` | 信号 | 信号强度指示 |
| `hotspot.ico` | 热点 | 个人热点 |
| `airplane.ico` | 飞机 | 飞行模式 |
| `cellular.ico` | 蜂窝 | 移动数据、4G/5G |
| `link.ico` | 链接 | 链接、URL |
| `bluetooth.ico` | 蓝牙 | 蓝牙开关、设备 |

### 安全与锁

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `lock.ico` | 锁定 | 锁屏、加密 |
| `unlock.ico` | 解锁 | 解锁状态 |
| `security.ico` | 安全 | 安全设置、防护 |
| `permission.ico` | 权限 | 应用权限管理 |
| `password.ico` | 密码 | 密码输入、验证 |
| `fingerprint.ico` | 指纹 | 指纹识别 |
| `key.ico` | 钥匙 | 密钥、API Key |
| `vpn.ico` | VPN | VPN 连接 |
| `firewall.ico` | 防火墙 | 网络防火墙 |

### 文件与存储

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `folder.ico` | 文件夹 | 文件管理器、目录 |
| `file.ico` | 文件 | 通用文件 |
| `file_text.ico` | 文本文件 | .txt .md 等 |
| `file_code.ico` | 代码文件 | .c .py .js 等 |
| `file_image.ico` | 图片文件 | .png .jpg 等 |
| `file_video.ico` | 视频文件 | .mp4 .mkv 等 |
| `file_pdf.ico` | PDF 文件 | .pdf |
| `archive.ico` | 压缩包 | .zip .tar .7z |
| `download.ico` | 下载 | 下载操作 |
| `upload.ico` | 上传 | 上传操作 |
| `delete.ico` | 删除 | 删除操作 |
| `clipboard.ico` | 剪贴板 | 复制/粘贴 |
| `storage.ico` | 存储 | 磁盘、存储空间 |
| `save.ico` | 保存 | 保存文件 |

### 通信

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `phone.ico` | 电话 | 电话应用 |
| `call.ico` | 通话 | 拨号、接听 |
| `message.ico` | 短信 | 短信应用 |
| `mail.ico` | 邮件 | 邮件应用 |
| `chat.ico` | 聊天 | 即时通讯 |
| `contacts.ico` | 联系人 | 通讯录 |
| `person.ico` | 人物 | 通用用户头像 |
| `person_man.ico` | 男性 | 联系人性别 |
| `person_woman.ico` | 女性 | 联系人性别 |
| `bell.ico` | 铃铛 | 通知、提醒 |
| `broadcast.ico` | 广播 | 广播通知 |
| `notification.ico` | 通知 | 推送通知 |
| `thumb_up.ico` | 点赞 | 好评、喜欢 |

### 多媒体

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `camera.ico` | 相机 | 拍照 |
| `photo.ico` | 照片 | 图片浏览 |
| `gallery.ico` | 相册 | 图片/视频管理 |
| `video.ico` | 视频 | 视频播放 |
| `music.ico` | 音乐 | 音乐播放 |
| `play.ico` | 播放 | 播放按钮 |
| `record.ico` | 录制 | 录制按钮（红点） |
| `recording.ico` | 录屏 | 屏幕录制 |
| `mic.ico` | 麦克风 | 录音、语音输入 |
| `headphones.ico` | 耳机 | 音频输出 |
| `speaker.ico` | 扬声器 | 外放 |
| `volume.ico` | 音量 | 音量控制 |
| `mute.ico` | 静音 | 静音状态 |

### 系统与设置

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `settings.ico` | 设置 | 系统设置 |
| `gear.ico` | 齿轮 | 设置、配置 |
| `search.ico` | 搜索 | 搜索功能 |
| `info.ico` | 信息 | 信息提示 |
| `warning.ico` | 警告 | 警告提示 |
| `error.ico` | 错误 | 错误提示 |
| `check.ico` | 勾选 | 成功、确认 |
| `close.ico` | 关闭 | 关闭、取消 |
| `refresh.ico` | 刷新 | 刷新、重试 |
| `update.ico` | 更新 | 系统更新 |
| `add.ico` | 添加 | 新增项目 |
| `time.ico` | 时间 | 时间相关 |
| `clock.ico` | 时钟 | 时钟应用 |
| `timer.ico` | 计时器 | 秒表、倒计时 |
| `alarm.ico` | 闹钟 | 闹钟应用 |
| `calendar.ico` | 日历 | 日历应用 |
| `location.ico` | 定位 | GPS 定位 |
| `compass.ico` | 指南针 | 方向导航 |
| `eye.ico` | 眼睛 | 可见性、查看 |
| `chart.ico` | 图表 | 数据统计 |

### 显示与输入

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `display.ico` | 显示器 | 显示设置 |
| `brightness.ico` | 亮度 | 屏幕亮度 |
| `dark_mode.ico` | 深色模式 | 暗色主题 |
| `wallpaper.ico` | 壁纸 | 桌面壁纸 |
| `font.ico` | 字体 | 字体大小、语言 |
| `keyboard.ico` | 键盘 | 输入法 |
| `input_method.ico` | 输入法 | 输入法切换 |
| `monitor.ico` | 显示屏 | 外接显示器 |
| `tv.ico` | 电视 | 投屏、TV |
| `text.ico` | 文本 | 文本编辑 |

### 天气

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `sun.ico` | 太阳 | 晴天 |
| `cloud_sun.ico` | 多云转晴 | 多云天气 |
| `cloud.ico` | 云 | 阴天 |
| `rain.ico` | 雨 | 下雨 |
| `snow.ico` | 雪 | 下雪 |
| `storm.ico` | 雷暴 | 雷雨天气 |
| `fog.ico` | 雾 | 雾天 |
| `wind.ico` | 风 | 大风 |
| `thermometer.ico` | 温度计 | 温度 |
| `drop.ico` | 水滴 | 湿度、雨滴 |
| `sunrise.ico` | 日出 | 日出/日落 |
| `weather.ico` | 天气 | 天气应用 |

### 应用与功能

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `home.ico` | 主页 | 首页、桌面 |
| `shop.ico` | 购物 | 应用商店、购物 |
| `game.ico` | 游戏 | 游戏应用 |
| `calculator.ico` | 计算器 | 计算器应用 |
| `editor.ico` | 编辑器 | 代码编辑器 |
| `terminal.ico` | 终端 | 终端模拟器 |
| `book.ico` | 书 | 阅读、文档 |
| `books.ico` | 多本书 | 书架、文库 |
| `news.ico` | 新闻 | 新闻应用 |
| `work.ico` | 工作 | 办公应用 |
| `map.ico` | 地图 | 地图应用 |
| `store.ico` | 商店 | 应用商店 |
| `app.ico` | 应用 | 通用应用图标 |
| `browser.ico` | 浏览器 | 网页浏览器 |

### AI 与状态

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `ai.ico` | AI | AI 助手 |
| `robot.ico` | 机器人 | 自动化、机器人 |
| `bug.ico` | 虫子 | 错误、调试 |
| `sparkle.ico` | 闪光 | 新功能、更新 |
| `star.ico` | 星星 | 收藏、评分 |
| `heart.ico` | 心形 | 喜欢、收藏 |

### 操作

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `copy.ico` | 复制 | 复制操作 |
| `paste.ico` | 粘贴 | 粘贴操作 |
| `cut.ico` | 剪切 | 剪切操作 |
| `undo.ico` | 撤销 | 撤销操作 |
| `redo.ico` | 重做 | 重做操作 |
| `share.ico` | 分享 | 分享操作 |
| `send.ico` | 发送 | 发送消息 |
| `reply.ico` | 回复 | 回复消息 |
| `forward.ico` | 转发 | 转发消息 |
| `pin.ico` | 图钉 | 固定、置顶 |
| `filter.ico` | 筛选 | 过滤、筛选 |
| `sort.ico` | 排序 | 排序操作 |
| `expand.ico` | 展开 | 展开内容 |
| `collapse.ico` | 折叠 | 折叠内容 |
| `attach.ico` | 附件 | 添加附件 |
| `edit.ico` | 编辑 | 编辑操作 |
| `write.ico` | 书写 | 写入、笔记 |

### 硬件

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `mobile.ico` | 手机 | 手机设备 |
| `laptop.ico` | 笔记本 | 笔记本电脑 |
| `watch.ico` | 手表 | 智能手表 |
| `printer.ico` | 打印机 | 打印功能 |
| `penguin.ico` | 企鹅 | Linux 系统 |
| `apple.ico` | 苹果 | macOS/iOS |
| `docker.ico` | 鲸鱼 | Docker 容器 |
| `cpu.ico` | CPU | 处理器 |
| `memory.ico` | 内存 | 内存使用 |
| `disk.ico` | 磁盘 | 硬盘存储 |

### 动作

| 文件名 | 说明 | 使用场景 |
|--------|------|----------|
| `cursor.ico` | 光标 | 鼠标指针 |
| `scan.ico` | 扫描 | 扫码、扫描 |
| `screenshot.ico` | 截屏 | 屏幕截图 |
| `focus.ico` | 专注 | 专注模式 |
| `mode.ico` | 模式 | 模式切换 |
| `record.ico` | 录制 | 录制功能 |
| `today.ico` | 今天 | 当前日期 |
| `history.ico` | 历史 | 历史记录 |
| `question.ico` | 问号 | 帮助、疑问 |
| `flag.ico` | 旗帜 | 标记、旗标 |
| `bookmark.ico` | 书签 | 收藏夹 |
| `tag.ico` | 标签 | 分类标签 |
| `gift.ico` | 礼物 | 礼品、奖励 |
| `eco.ico` | 叶子 | 省电、环保 |
| `balance.ico` | 天平 | 均衡模式 |
| `accessibility.ico` | 无障碍 | 辅助功能 |
| `emoji.ico` | 表情 | 表情输入 |
| `voice.ico` | 语音 | 语音功能 |
| `speak.ico` | 说话 | 语音播报 |
| `speed.ico` | 速度 | 网速、性能 |

---

## 使用方法

### 在 C 代码中使用

```c
#include "icos/wjz-icons.h"

// 初始化图标目录（在 main() 中调用一次）
wjz_icons_init("/opt/wjzos");

// 加载图标
GtkWidget *img = gtk_image_new_from_file(WJZ_ICON("battery"));

// 创建带图标的水平排列
GtkWidget *box = wjz_icon_box("wifi", "Wi-Fi");
```

### 在 manifest.toml 中引用

```toml
[package]
icon = "battery"  # 对应 icos/battery.ico
```

### 文件格式

- 格式：ICO（内嵌 PNG）
- 尺寸：32x32 像素
- 色深：32 位 RGBA
- 风格：彩色圆形底 + 白色符号
