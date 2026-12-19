import io, sys

P = r"E:\wjzos\WJZKernel"

pairs = {
 "account.c": [
  ('"  会发送: 设备 ID、用户名、邮箱、系统版本 (0.1.7)、开机次数。\\n"',
   '"  会发送: 设备 ID、用户名、邮箱、系统版本 (" WJZ_VERSION ")、开机次数。\\n"'),
  ('"%s/api/register?device=%s&name=%s&email=%s&ver=0.1.7&boots=%d",',
   '"%s/api/register?device=%s&name=%s&email=%s&ver=" WJZ_VERSION "&boots=%d",'),
  ('"%s/api/latest?ver=0.1.7&device=%s"',
   '"%s/api/latest?ver=" WJZ_VERSION "&device=%s"'),
  ('if (strcmp(srv, "0.1.7") == 0) {',
   'if (WJZKernel_version_cmp(srv, WJZ_VERSION) <= 0) {'),
  ('"  已是最新版本 (0.1.7)。\\n"',
   '"  已是最新版本 (" WJZ_VERSION ")。\\n"'),
  ('"  有新版本 %s (当前 0.1.7)。\\n"',
   '"  有新版本 %s (当前 " WJZ_VERSION ")。\\n"'),
  ('if (strcmp(ver, "0.1.7") == 0) {',
   'if (WJZKernel_version_cmp(ver, WJZ_VERSION) <= 0) {'),
 ],
 "bootanim.c": [
  ('const char *sub = "0.1.7   x86_64  microkernel";',
   'const char *sub = WJZ_VERSION "   x86_64  microkernel";'),
 ],
 "main.c": [
  ('"WJZOS 0.1.7  ·  明亮主题 (此前的开机日志已清屏, 串口仍保留)\\n\\n"',
   '"WJZOS " WJZ_VERSION "  ·  明亮主题 (此前的开机日志已清屏, 串口仍保留)\\n\\n"'),
  ('"WJZOS 0.1.7  正在启动...\\n"',
   '"WJZOS " WJZ_VERSION "  正在启动...\\n"'),
  ('"          WJZOS v0.1.7  自制微内核\\n"',
   '"          WJZOS v" WJZ_VERSION "  自制微内核\\n"'),
 ],
 "settings.c": [
  ('{ "版本",      "WJZOS 0.1.7" },',
   '{ "版本",      "WJZOS " WJZ_VERSION },'),
  ('if (strcmp(ver, "0.1.7") == 0) {',
   'if (WJZKernel_version_cmp(ver, WJZ_VERSION) <= 0) {'),
  ('"已是最新版本 0.1.7。"',
   '"已是最新版本 " WJZ_VERSION "。"'),
  ('"发现新版本 %s\\n当前版本 0.1.7\\n\\n下载到 /mnt 并校验 SHA256？"',
   '"发现新版本 %s\\n当前版本 " WJZ_VERSION "\\n\\n下载到 /mnt 并校验 SHA256？"'),
 ],
 "shell.c": [
  ('"WJZOS 0.1.7 x86_64\\n"',
   '"WJZOS " WJZ_VERSION " x86_64\\n"'),
  ('"  内核      WJZOS 0.1.7 (x86_64)\\n"',
   '"  内核      WJZOS " WJZ_VERSION " (x86_64)\\n"'),
  ('WJZKernel_console_puts("WJZOS 0.1.7");',
   'WJZKernel_console_puts("WJZOS " WJZ_VERSION);'),
 ],
}

for f, reps in pairs.items():
    path = P + "\\" + f
    t = io.open(path, encoding="utf-8").read()
    for old, new in reps:
        n = t.count(old)
        if n == 0:
            print("MISS", f, old)
            continue
        t = t.replace(old, new)
        print("ok", f, n, old[:40])
    io.open(path, "w", encoding="utf-8", newline="").write(t)
print("done")
