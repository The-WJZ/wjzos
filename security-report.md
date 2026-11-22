# WJZOS 安全漏洞报告

**审查时间**: 2026-07-26  
**审查范围**: 内核 + 网络栈 + OTA + 文件系统

---

## 🔴 已修复的严重漏洞

### VULN-001: 内核任意读写 (main.c)
- **类型**: 提权 / 信息泄露
- **CVSS**: 9.8 (Critical)
- **攻击方式**: 用户态程序通过 syscall 传入内核地址作为指针参数
  - `VFS_READ(fd, kernel_addr, size)` → 读取内核内存
  - `VFS_WRITE(fd, kernel_addr, size)` → 写入内核内存
  - `TASK_CREATE(kernel_string, ...)` → 读取内核字符串
- **修复**: 添加 `USER_PTR_VALID()` 宏，验证所有用户态指针 < `KERNEL_BASE`

### VULN-002: DHCP 选项解析越界 (net/dhcp.c)
- **类型**: 远程代码执行 / 内核崩溃
- **CVSS**: 9.1 (Critical)
- **攻击方式**: 发送畸形 DHCP 包，`opts_len` 为负或选项长度为 0
  - `opts_len = len - sizeof(dhcp_header_t)` — 如果 `len < sizeof(...)` 则为负
  - `opts[i + 1] == 0` → 无限循环
  - `opts[i + 2]` 越界读取
- **修复**: 添加负值检查、零长度检查、边界检查

### VULN-003: IP 分片重组炸弹 (net/ip.c)
- **类型**: 拒绝服务 (DoS)
- **CVSS**: 7.5 (High)
- **攻击方式**: 发送大量畸形分片包耗尽内存
  - 无分片大小上限 → `expected_total` 可达 131064
  - 无分片数量限制 → 每个重组可有无限分片
- **修复**: 添加 `MAX_REASSEMBLY_SIZE=65535`、`MAX_FRAGMENTS_PER_REASSEMBLY=64`

### VULN-004: TCP ISN 可预测 (net/tcp.c)
- **类型**: 连接劫持 / 数据注入
- **CVSS**: 7.5 (High)
- **攻击方式**: 预测 TCP 初始序列号，伪造 RST/ACK 包
  - 旧: `sys_get_tick() * constant` — 线性可预测
- **修复**: 混合 tick + PCB 地址 + 端口 + IP 的哈希

### VULN-005: VFS 路径穿越 (vfs.c)
- **类型**: 任意文件访问
- **CVSS**: 7.0 (High)
- **攻击方式**: 打开 `../../etc/shadow` 访问任意文件
- **修复**: 拒绝包含 `..` 的路径

---

## 🟡 已知风险（需要后续修复）

### VULN-006: OTA 证书未锁定 (shell/ota/ota.c)
- **风险**: MITM 攻击可替换更新包
- **缓解**: 已有 SHA256 + RSA 签名验证
- **建议**: 启用 `cert_pinning` + 证书指纹验证

### VULN-007: DNS 响应缓存投毒 (net/dns.c)
- **风险**: 伪造 DNS 响应重定向流量
- **缓解**: 无 DNSSEC 支持
- **建议**: 实现 DNS 响应源验证

### VULN-008: 信号处理栈写入 (signal.c)
- **风险**: 用户态信号处理器可操纵内核栈
- **缓解**: 已添加栈指针验证
- **建议**: 使用安全的 copy_to_user 函数

---

## 修复汇总

| 漏洞 | 严重程度 | 文件 | 状态 |
|------|---------|------|------|
| VULN-001 | 🔴 Critical | main.c | ✅ 已修复 |
| VULN-002 | 🔴 Critical | net/dhcp.c | ✅ 已修复 |
| VULN-003 | 🟠 High | net/ip.c | ✅ 已修复 |
| VULN-004 | 🟠 High | net/tcp.c | ✅ 已修复 |
| VULN-005 | 🟠 High | vfs.c | ✅ 已修复 |
| VULN-006 | 🟡 Medium | ota.c | ⚠️ 部分缓解 |
| VULN-007 | 🟡 Medium | dns.c | ⚠️ 待修复 |
| VULN-008 | 🟡 Medium | signal.c | ⚠️ 部分缓解 |
