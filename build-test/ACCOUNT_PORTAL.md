# WJZOS 账号门户

`reg_server.py` 在原有设备注册/统计服务上集成了账号注册与管理门户，逻辑在 `account_portal.py`，页面在 `../site/`。

## 启动

```powershell
cd E:\wjzos\build-test
E:\toolchain\msys64\clang64\bin\python.exe reg_server.py 80 8080
```

- 局域网访问：`http://<电脑局域网IP>/`（本机当前为 `http://192.168.1.221/`）
- 本机访问：`http://127.0.0.1/`
- 注册页：`/register.html`（别名 `/register`）
- 我的账号：`/account.html`（别名 `/account`）
- 管理后台：`/admin.html`（别名 `/admin`）

## 访问限制

- 注册页 `/register.html`、我的账号 `/account.html` 及 `/api/account/*` 对公网开放（前提是服务器能从公网访问）；管理后台 `/admin.html` 及 `/api/admin/*` 只允许客户端 IP 属于局域网/回环/链路本地时访问，公网 IP 访问会返回 403 页面或 JSON。
- 写操作校验 `Origin` 与 `Host` 同源，降低跨站请求伪造风险。
- 用户会话 Cookie：`wjz_user_session`（HttpOnly、SameSite=Lax，7 天有效）。
- 管理员会话 Cookie：`wjz_admin_session`（HttpOnly、SameSite=Lax，12 小时有效）。
- 公网入口：本机服务仍监听 80/8080，用本机 SSH 隧道转发到公网 HTTPS。当前实际使用 `serveo.net` 免费隧道：`ssh -o ServerAliveInterval=30 -o ExitOnForwardFailure=yes -R 80:127.0.0.1:80 serveo.net`，启动脚本为 `start_tunnel.ps1`，当前地址写入 `tunnel-url.txt`（免费地址重连后会变化，且子域名包含当前公网 IP 数字）。`cloudflared` 已安装到 `E:\toolchain\cloudflared\cloudflared.exe`，但 Cloudflare Quick Tunnel 当前对本站 IP 返回 429，`localhost.run` 免费隧道又会把请求延迟数十秒，均未采用。
- 隧道来源识别：隧道连接来自 `127.0.0.1`，服务不会仅凭回环地址放行后台——只有「本机直连 + Host 为 `127.0.0.1`/`localhost`/`::1` + 无代理头」才算本机；其他经隧道进入的请求一律按公网处理。Cloudflare 官方隧道优先取 `CF-Connecting-IP`；普通隧道优先取 `X-Real-IP`，其次取 `X-Forwarded-For` 最后一跳，解析结果若是内网/回环地址或无法确认则统一回退为 `1.1.1.1`（公网），防止伪造来源绕过 `/admin*`、`/api/admin/*` 的管理后台限制；公网在未配置 SMTP 时仍禁止本地模式发码。

## 验证码与发信邮箱

- 注册使用 6 位数字验证码，10 分钟有效；同一邮箱 60 秒冷却，每小时最多 8 次，同一 IP 每小时最多 20 次，验证码最多尝试 5 次。
- 全站每日发送上限默认 280 封（配置项 `global_daily_limit`，按自然日重置），仅统计 SMTP 成功发送的验证码；达到上限后公网发码返回 503「今日注册验证码发送额度已用完，请明天再试」，为 Brevo 免费版 300 封/天留出余量。
- 公网客户端在未配置可用 SMTP 发信邮箱时禁止注册（返回 503），不会回退到本地临时邮箱模式或返回 `dev_code`，防止绕过邮箱验证；本地局域网仍可使用本地临时邮箱测试。
- 静态文件访问已用 `os.path.commonpath` 限制在 `site/` 目录内，防止 `../site*` 前缀路径穿越。
- 默认启用 3 个本地临时邮箱：`temp1@wjzos.local`、`temp2@wjzos.local`、`temp3@wjzos.local`。未配置 SMTP 时，验证码写入管理后台“本地收件箱”，注册页也会返回测试验证码（`dev_code`），适合局域网内测试。
- 管理员在后台“发信邮箱”中添加真实 SMTP 邮箱（QQ 邮箱、163 邮箱、Gmail 等，需填写 SMTP 授权码）并启用后，系统按当天发信量最少自动轮换发信；连续失败会回退尝试下一个，并记录错误。停用全部 SMTP 后自动回到本地临时邮箱模式。
- 支持 QQ/163 等常见 SMTP：SSL（465）、STARTTLS（587）或明文（25），可在后台选择。
- 后台「发信邮箱」表单提供 **SMTP2GO 免费版** 和 **Brevo 免费版** 快速预设，选中后自动填好：
  - SMTP2GO：`mail.smtp2go.com` / `587` / `STARTTLS` / 每日上限 `200`（免费额度 1000 封/月，SMTP 用户名密码在平台 `Sending → SMTP Users` 创建，发件地址在 `Sending → Verified Senders` 验证）。注意：SMTP2GO 注册只接受自有域名/企业域名的邮箱，163、QQ、Gmail、Outlook 等免费邮箱会被拒绝（错误代码 6）。
  - Brevo：`smtp-relay.brevo.com` / `587` / `STARTTLS` / 每日上限 `300`（密码是 SMTP key，不是 API key）
  - 平台注册需要邮箱（及可能的手机）验证，需由用户自行在平台官网完成；注册后在后台填入 SMTP 凭据、点「测试」通过即可启用，系统自动从本地临时邮箱模式切换为真实发信。

## 防止临时邮箱注册

- 内置常见一次性/临时邮箱域名黑名单，同时匹配子域名。
- 对包含 `temp-mail`、`tempmail`、`10minute`、`guerrilla`、`mailinator`、`yopmail`、`trashmail`、`throwaway`、`disposable`、`fakeinbox`、`mintemail`、`sharklasers`、`grr.la` 等关键词的域名进行拦截。
- 管理员可在后台“拦截名单”继续添加/移除自定义域名；后台手动新增或修改邮箱时同样执行拦截校验。

## 管理后台功能

默认管理员密码：`wjzos-admin-2026`。首次初始化配置时可通过环境变量 `WJZOS_ADMIN_PASSWORD` 覆盖；登录后请在“设置”里立即修改（修改后所有后台会话失效）。

后台可以：

- 查看账号列表、注册数、验证状态、封禁状态、最近登录时间等概览；
- 新增账号（直接创建已验证账号）、编辑用户名/邮箱、重置密码（同时踢下线）、封禁/解封、标记邮箱已验证/未验证、强制下线、注销账号、导出 CSV（不含密码和哈希）；
- 管理发信邮箱：添加、编辑、启用/停用、删除、重置今日发信配额、发送测试邮件；
- 查看本地收件箱（本地临时邮箱收到的验证码）；
- 管理临时邮箱拦截名单；
- 查看操作日志（审计日志）；
- 修改管理员密码。

## 账号自助功能

- 注册：邮箱验证码 + 用户名 + 密码；用户名 2–20 位中文/字母/数字/下划线；密码 8–128 位且同时包含字母和数字。
- 登录：支持用户名或邮箱 + 密码。
- 我的账号：修改用户名、修改邮箱（需要新邮箱验证码，同样拦截临时邮箱）、修改密码（需原密码，修改后其他会话全部失效）、退出登录、注销自己的账号（需密码确认）。

## 账号时间与 IP 记录

- 每个账号保存：注册时间 `created_at`、注册 IP `register_ip`、最近登录时间 `last_login`、最近登录 IP `last_login_ip`、登录次数 `login_count`，以及最近 100 条登录记录 `login_history`（每次登录时间和 IP）。
- 管理后台账号列表显示注册时间、注册 IP、最近登录时间和登录 IP；点「编辑」可查看完整登录记录。
- 导出的 CSV 包含注册时间、注册 IP、最近登录、最近登录 IP、登录次数（仍不包含密码和密码哈希）。

## 官网访问统计

- 记录官网首页 `/`、`/index.html`、下载页 `/download.html`、文档页 `/docs.html` 的访问：每次页面加载记 1 次，保存访问时间、来源 IP、页面路径。
- 保存累计访问次数、今日访问次数、每日访问统计、独立 IP 数、来源 IP 统计，以及最近 2000 条访问明细。
- 管理后台「官网访问」标签页可查看最近访问记录（时间 / 页面 / IP）、每日访问统计和来源 IP 统计；顶部概览卡片也会显示累计访问、今日访问和独立 IP。

## 运行数据

- `accounts-config.json`：发信邮箱配置、管理员密码哈希、自定义拦截名单、本地临时邮箱轮换指针（已在 `.gitignore` 中忽略，不提交）。
- `accounts-store.json`：账号、验证码、会话、本地收件箱、审计日志、限流记录（已在 `.gitignore` 中忽略，不提交）。
- 两个文件均保存在 `build-test/` 下，请勿上传到公开仓库或公开目录；删除后重启服务会按默认配置重新生成。