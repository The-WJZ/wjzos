# -*- coding: utf-8 -*-
"""把 E:\wjzos\site 的三页静态站打包成单文件 HTML（哈希路由），用于发布为公网可访问页面。

产物目录: E:\wjzos\site-public\dist\
  - index.html  单文件站点（入口）
  - wjzos.iso   0.1.16 镜像（固定最新下载地址）

用法: python E:\wjzos\site-public\build-public.py
发布: 在 E:\wjzos\site-public 下执行 lark-cli apps +deploy --dir ./dist --app-id app_17m933fq68b
"""
import io
import os
import re
import shutil

SITE = r"E:\wjzos\site"
OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "dist")
OUT = os.path.join(OUT_DIR, "index.html")
ISO_SRC = os.path.join(SITE, "download", "wjzos-0.1.16.iso")
ISO_DST = os.path.join(OUT_DIR, "wjzos.iso")


def read(name):
    with io.open(os.path.join(SITE, name), "r", encoding="utf-8") as f:
        return f.read()


def inner_main(html):
    m = re.search(r"<main[^>]*>(.*?)</main>", html, re.S)
    assert m, "main not found"
    return m.group(1).strip()


def strip_comments(s):
    return re.sub(r"\s*<!--.*?-->", "", s, flags=re.S)


def adapt_links(s):
    s = s.replace('href="index.html#about"', 'href="#about"')
    s = s.replace('href="index.html#features"', 'href="#features"')
    s = s.replace('href="index.html#run"', 'href="#run"')
    s = s.replace('href="index.html"', 'href="#/home"')
    s = s.replace('href="docs.html"', 'href="#/docs"')
    s = s.replace('href="download.html"', 'href="#/download"')
    return s


def wrap_copy_buttons(s):
    # 把裸文字包进 .copy-label，满足“flex 容器内文字用 span 包裹”，并让 JS 能记住原文
    return re.sub(
        r'(<button[^>]*class="[^"]*copy-button[^"]*"[^>]*>)([^<]+)(</button>)',
        r'\1<span class="copy-label">\2</span>\3',
        s,
    )


index = read("index.html")
docs = read("docs.html")
download = read("download.html")
css = read("style.css")
js = read("main.js")

# ---------- 首页片段 ----------
home = inner_main(index)
home = home.replace(
    '<a class="button button-primary" href="download.html">下载 0.1.16 <span>· 44.4 MB</span></a>',
    '<a class="button button-primary" href="#/download"><span class="btn-label">下载 0.1.16</span> <span class="btn-sub">· 44.4 MB</span></a>',
)
home = home.replace(
    '<a class="button button-secondary" href="#" aria-label="源码仓库地址待补充">查看源码 <span aria-hidden="true">↗</span></a>',
    '<a class="button button-secondary" href="#" aria-label="源码仓库地址待补充"><span>查看源码</span><span aria-hidden="true">↗</span></a>',
)
home = home.replace(
    '<a class="button button-primary" href="download.html">前往下载 <span>→</span></a>',
    '<a class="button button-primary" href="#/download"><span class="btn-label">前往下载</span> <span class="btn-sub">→</span></a>',
)
home = wrap_copy_buttons(home)
home = strip_comments(home)
home = adapt_links(home)

# ---------- 文档片段 ----------
docs_frag = strip_comments(inner_main(docs))
docs_frag = adapt_links(docs_frag)

# ---------- 下载片段 ----------
dl_frag = inner_main(download)
dl_frag = dl_frag.replace(
    '<a class="button button-primary download-button" href="/download/wjzos-0.1.16.iso" download>下载 WJZOS 0.1.16 <span>44.4 MB ↓</span></a>',
    '<a class="button button-primary download-button" href="./wjzos.iso" download="wjzos-0.1.16.iso"><span class="btn-label">下载 WJZOS 0.1.16</span> <span class="btn-sub">44.4 MB ↓</span></a>',
)
dl_frag = dl_frag.replace(
    '<p class="latest-url">固定最新地址：<a href="/wjzos.iso"><code>/wjzos.iso</code></a> 永远指向最新版本。可将此地址加入书签。</p>',
    '<p class="latest-url">固定最新地址：<a href="./wjzos.iso" download="wjzos-0.1.16.iso"><code>wjzos.iso</code></a> 永远指向最新版本。可将此地址加入书签。</p>',
)
dl_frag = dl_frag.replace(
    '<p><strong>暂无 GUI 桌面：</strong>启动后进入的是内核终端，不是图形桌面环境。</p>',
    '<p><strong>图形界面较新：</strong>已带图形桌面、应用商店与设置页，但仍在快速迭代，部分功能尚未稳定。</p>',
)
dl_frag = wrap_copy_buttons(strip_comments(dl_frag))
dl_frag = adapt_links(dl_frag)

# ---------- 样式：适配单文件路由 + 按钮主/副文字 ----------
old_rule = ".button-primary span { opacity: .8; font-size: 12px; }"
assert old_rule in css
css = css.replace(old_rule, ".button-primary .btn-sub { opacity: .8; font-size: 12px; }")
css += "\n/* 单页视图路由（公网单文件版新增） */\n.view[hidden] { display: none; }\n"
css += "\n/* 公网分片并行下载进度面板 */\n.dl-progress{position:fixed;right:16px;bottom:16px;z-index:9999;max-width:min(360px,calc(100vw - 32px));padding:14px 16px;border-radius:14px;background:rgba(17,24,39,.94);color:#e5e7eb;box-shadow:0 8px 24px rgba(0,0,0,.45);font:13px/1.5 -apple-system,BlinkMacSystemFont,\"Segoe UI\",sans-serif}\n.dl-progress[hidden]{display:none}\n.dl-progress strong{display:block;font-size:14px;margin-bottom:4px;color:#fff}\n.dl-progress .dl-bar{height:8px;border-radius:999px;background:rgba(255,255,255,.16);overflow:hidden;margin:8px 0}\n.dl-progress .dl-bar i{display:block;height:100%;width:0;background:#60a5fa;transition:width .2s}\n.dl-progress button{margin-top:6px;background:none;border:1px solid rgba(255,255,255,.35);color:#e5e7eb;border-radius:8px;padding:4px 10px;font-size:12px;cursor:pointer}\n"

# ---------- 脚本：复制按钮记住原文 + 哈希路由 ----------
old_copy = re.search(
    r'  document\.querySelectorAll\("\[data-copy\]"\)\.forEach\(\(button\) => \{.*?\n  \}\);\n',
    js,
    re.S,
)
assert old_copy, "copy block not found"
new_copy = '''  document.querySelectorAll("[data-copy]").forEach((button) => {
    const label = button.querySelector(".copy-label") || button;
    const idle = label.textContent;
    const icon = button.querySelector(".copy-icon");
    button.addEventListener("click", async () => {
      try {
        await copyText(button.dataset.copy);
        button.classList.add("copied");
        if (icon) icon.textContent = "\u2713";
        label.textContent = "\u5df2\u590d\u5236";
        window.setTimeout(() => {
          button.classList.remove("copied");
          if (icon) icon.textContent = "\u25a2";
          label.textContent = idle;
        }, 1400);
      } catch (_) {
        label.textContent = "\u590d\u5236\u5931\u8d25";
        window.setTimeout(() => { label.textContent = idle; }, 1400);
      }
    });
  });
'''
js = js[: old_copy.start()] + new_copy + js[old_copy.end():]

router = '''
  // 单页 hash 路由：#/home（默认）、#/docs、#/download；#about 等锚点留在首页内
  const views = [...document.querySelectorAll("[data-view]")];
  const pageLinks = [...document.querySelectorAll("[data-nav]")];

  function routeFromHash() {
    const hash = window.location.hash || "";
    if (hash.indexOf("#/docs") === 0) return "docs";
    if (hash.indexOf("#/download") === 0) return "download";
    return "home";
  }

  function renderRoute() {
    const route = routeFromHash();
    views.forEach((view) => { view.hidden = view.dataset.view !== route; });
    pageLinks.forEach((link) => {
      if (link.dataset.nav === route) link.setAttribute("aria-current", "page");
      else link.removeAttribute("aria-current");
    });
    const hash = window.location.hash || "";
    if (route === "home" && hash.length > 1 && hash.indexOf("#/") !== 0) {
      const target = document.getElementById(hash.slice(1));
      if (target) {
        window.requestAnimationFrame(() => target.scrollIntoView());
        return;
      }
    }
    if (route !== "home" || hash.indexOf("#/home") === 0) window.scrollTo(0, 0);
  }

  window.addEventListener("hashchange", renderRoute);
  renderRoute();
'''
parallel_dl = r'''
  // 公网 ISO 下载：浏览器单连接跨海速度慢，改为 8 路 Range 分片并发 + 重试，完成后打包成 Blob 触发保存
  (function initParallelDownload() {
    const links = document.querySelectorAll('a.download-button, .latest-url a');
    if (!links.length) return;
    if (!(window.fetch && window.AbortController && window.Blob && window.URL && URL.createObjectURL)) return;

    let active = null;
    const panel = document.createElement("div");
    panel.className = "dl-progress";
    panel.hidden = true;
    panel.innerHTML = '<strong>WJZOS ISO 下载</strong><div class="dl-status">准备中…</div><div class="dl-bar"><i></i></div><button type="button" class="dl-cancel">取消下载</button>';
    document.body.appendChild(panel);
    const statusEl = panel.querySelector(".dl-status");
    const barEl = panel.querySelector(".dl-bar i");
    const cancelBtn = panel.querySelector(".dl-cancel");
    let current = null;

    function setStatus(text) { statusEl.textContent = text; }
    function displayDone(bytes, total) {
      const pct = total ? Math.min(100, Math.round(bytes * 100 / total)) : 0;
      barEl.style.width = pct + "%";
      setStatus("已下载 " + (bytes / 1048576).toFixed(1) + " / " + (total / 1048576).toFixed(1) + " MB (" + pct + "%)，请保持页面打开");
    }
    cancelBtn.addEventListener("click", () => {
      if (current) current.controller.abort();
    });

    async function startParallel(href) {
      if (current) return;
      const controller = new AbortController();
      const my = { controller, panel };
      current = my;
      panel.hidden = false;
      barEl.style.width = "0%";
      setStatus("正在连接下载服务器…");
      let objectUrl = null;
      try {
        const head = await fetch(href, { headers: { Range: "bytes=0-0" }, cache: "no-store", signal: controller.signal });
        const contentRange = head.headers.get("Content-Range") || "";
        const m = contentRange.match(/\/(\d+)$/);
        const total = m ? parseInt(m[1], 10) : parseInt(head.headers.get("Content-Length") || "0", 10);
        if (head.status !== 206 || !total) throw new Error("server does not support range: " + head.status);
        const CHUNK = 1024 * 1024;
        const CONCURRENCY = 8;
        const count = Math.ceil(total / CHUNK);
        const chunks = new Array(count);
        let next = 0, doneBytes = 0, failed = false;
        async function worker() {
          while (!failed) {
            const idx = next++;
            if (idx >= count) return;
            const start = idx * CHUNK;
            const end = Math.min(total - 1, start + CHUNK - 1);
            let ok = false;
            for (let attempt = 0; attempt < 4 && !failed; attempt++) {
              try {
                const res = await fetch(href, { headers: { Range: "bytes=" + start + "-" + end }, cache: "no-store", signal: controller.signal });
                if (res.status !== 206) throw new Error("HTTP " + res.status);
                const buf = await res.arrayBuffer();
                if (buf.byteLength !== end - start + 1) throw new Error("short chunk");
                chunks[idx] = buf;
                doneBytes += buf.byteLength;
                displayDone(doneBytes, total);
                ok = true;
                break;
              } catch (err) {
                if (controller.signal.aborted) return;
                await new Promise((resolve) => setTimeout(resolve, 700 * (attempt + 1)));
              }
            }
            if (!ok) { failed = true; throw new Error("chunk download failed"); }
          }
        }
        displayDone(0, total);
        await Promise.all(Array.from({ length: CONCURRENCY }, worker));
        if (controller.signal.aborted) return;
        setStatus("下载完成，正在生成 ISO 文件…");
        barEl.style.width = "100%";
        const blob = new Blob(chunks, { type: "application/octet-stream" });
        objectUrl = URL.createObjectURL(blob);
        const a = document.createElement("a");
        a.href = objectUrl;
        a.download = "wjzos-0.1.16.iso";
        document.body.appendChild(a);
        a.click();
        a.remove();
        setStatus("已生成 wjzos-0.1.16.iso，保存窗口应已弹出。");
        window.setTimeout(() => { if (objectUrl) { URL.revokeObjectURL(objectUrl); objectUrl = null; } }, 120000);
        window.setTimeout(() => { if (!current) panel.hidden = true; }, 6000);
        if (current === my) current = null;
      } catch (err) {
        if (current !== my) return;
        if (controller.signal.aborted) {
          setStatus("已取消下载");
          window.setTimeout(() => { if (!current) panel.hidden = true; }, 1200);
          current = null;
          return;
        }
        console.warn("parallel download fallback:", err);
        panel.hidden = true;
        current = null;
        window.location.href = href;
      }
    }

    links.forEach((link) => {
      link.addEventListener("click", (event) => {
        event.preventDefault();
        if (current) {
          const old = current;
          current = null;
          old.controller.abort();
        }
        startParallel(link.getAttribute("href") || "./wjzos.iso");
      });
    });
  })();
'''
idx = js.rstrip().rfind("})();")
assert idx != -1
js = js[:idx] + router + parallel_dl + js[idx:]

# ---------- 组装 ----------
header = '''  <header class="site-header">
    <div class="container nav-wrap">
      <a class="brand" href="#/home" aria-label="WJZOS 首页"><span class="brand-mark">W</span><span>WJZOS</span><span class="version-tag">0.1.16</span></a>
      <nav class="main-nav" aria-label="主导航">
        <a href="#about">项目</a><a href="#features">能力</a><a href="#run">运行</a><a href="#/docs" data-nav="docs">文档</a><a href="#/download" data-nav="download">下载</a>
      </nav>
      <button class="theme-toggle" type="button" data-theme-toggle aria-label="切换浅色或深色主题"><span aria-hidden="true">◐</span><span class="theme-label">切换主题</span></button>
    </div>
  </header>'''

footer = '''  <footer class="site-footer"><div class="container footer-inner"><a class="brand" href="#/home"><span class="brand-mark">W</span><span>WJZOS</span></a><p>Independent x86_64 microkernel project.</p><div class="footer-links"><a href="#/docs">文档</a><a href="#/download">下载</a><a href="#/home">首页</a><a href="#" aria-label="联系邮箱待补充">联系邮箱</a></div><span class="license">MIT License · © 2026 WJZOS</span></div></footer>'''

doc = (
    '<!doctype html>\n<html lang="zh-CN">\n<head>\n'
    '  <meta charset="utf-8">\n'
    '  <meta name="viewport" content="width=device-width, initial-scale=1">\n'
    '  <meta name="theme-color" content="#0B0E14">\n'
    '  <meta name="description" content="WJZOS 0.1.16：x86_64 自研微内核操作系统。从引导到 Shell 全部自研。44.4 MB ISO，在 QEMU 或 UTM 中运行。">\n'
    '  <title>WJZOS — 一个 20 MB 的自研操作系统</title>\n'
    '  <style>\n' + css + '\n  </style>\n'
    '</head>\n<body>\n'
    '  <a class="skip-link" href="#main">跳到主要内容</a>\n'
    + header + '\n'
    '  <main id="main">\n'
    '    <!-- ===== 视图：首页 ===== -->\n'
    '    <div class="view" data-view="home">\n' + home + '\n    </div>\n\n'
    '    <!-- ===== 视图：文档 ===== -->\n'
    '    <div class="view" data-view="docs" hidden>\n'
    '      <div class="container page-main">\n' + docs_frag + '\n      </div>\n    </div>\n\n'
    '    <!-- ===== 视图：下载 ===== -->\n'
    '    <div class="view" data-view="download" hidden>\n'
    '      <div class="container page-main">\n' + dl_frag + '\n      </div>\n    </div>\n'
    '  </main>\n'
    + footer + '\n'
    '  <script>\n' + js + '\n  </script>\n'
    '</body>\n</html>\n'
)

# ---------- 自检断言 ----------
bad = []
for pat in ('href="index.html', 'href="docs.html', 'href="download.html', 'src="/', 'href="/download', 'href="/wjzos.iso', 'style.css', 'main.js'):
    if pat in doc:
        bad.append(pat)
assert not bad, "未清理的旧链接: %r" % bad
assert doc.count('data-view=') == 3
assert 'class="btn-label"' in doc and 'class="btn-sub"' in doc
assert old_rule not in doc
assert 'iso-availability' not in doc
assert doc.count('href="./wjzos.iso"') == 2, doc.count('href="./wjzos.iso"')
assert doc.count('download="wjzos-0.1.16.iso"') == 2
for marker in ('id="about"', 'id="features"', 'id="run"', 'id="versions"', 'data-tab="qemu"', 'data-tab="utm"'):
    assert marker in doc, marker

if not os.path.isdir(OUT_DIR):
    os.makedirs(OUT_DIR)
with io.open(OUT, "w", encoding="utf-8", newline="\n") as f:
    f.write(doc)
if (not os.path.exists(ISO_DST)) or os.path.getsize(ISO_DST) != os.path.getsize(ISO_SRC):
    shutil.copyfile(ISO_SRC, ISO_DST)

print("written:", OUT, len(doc.encode("utf-8")), "bytes")
print("copied :", ISO_DST, os.path.getsize(ISO_DST), "bytes")