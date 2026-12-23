# -*- coding: utf-8 -*-
"""把 E:\wjzos\site 的三页静态站打包成单文件 HTML（哈希路由），用于发布为公网可访问页面。

产物目录: E:\wjzos\site-public\dist\
  - index.html  单文件站点（入口）
  - wjzos.iso   0.1.20 镜像（固定最新下载地址）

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
ISO_SRC = os.path.join(SITE, "download", "wjzos-0.1.20.iso")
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
    s = s.replace('href="demo.html"', 'href="https://the-wjz.github.io/wjzos/demo/" target="_blank" rel="noopener"')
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
    '<a class="button button-primary" href="download.html">下载 0.1.20 <span>· 44.4 MB</span></a>',
    '<a class="button button-primary" href="#/download"><span class="btn-label">下载 0.1.20</span> <span class="btn-sub">· 44.4 MB</span></a>',
)
home = home.replace(
    '<a class="button button-secondary" href="https://github.com/The-WJZ/wjzos" target="_blank" rel="noopener">查看源码 <span aria-hidden="true">↗</span></a>',
    '<a class="button button-secondary" href="https://github.com/The-WJZ/wjzos" target="_blank" rel="noopener"><span>查看源码</span><span aria-hidden="true">↗</span></a>',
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
    '<a class="button button-primary download-button" href="/download/wjzos-0.1.20.iso" download>下载 WJZOS 0.1.20 <span>44.4 MB ↓</span></a>',
    '<a class="button button-primary download-button" href="https://gh-proxy.org/https://raw.githubusercontent.com/The-WJZ/wjzos/main/wjzos.iso" download="wjzos-0.1.20.iso"><span class="btn-label">下载 WJZOS 0.1.20</span> <span class="btn-sub">44.4 MB ↓</span></a>',
)
dl_frag = dl_frag.replace(
    '<p class="latest-url">固定最新地址：<a href="/wjzos.iso"><code>/wjzos.iso</code></a> 永远指向最新版本。可将此地址加入书签。</p>',
    '<p class="latest-url">主按钮使用国内加速镜像（第三方公益代理，指向 GitHub 上的同一文件）；如镜像失败，可改用 <a href="./wjzos.iso" download="wjzos-0.1.20.iso"><code>GitHub 直连</code></a>，下载后请用上方 SHA256 校验。</p>',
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
idx = js.rstrip().rfind("})();")
assert idx != -1
js = js[:idx] + router + js[idx:]

# ---------- 组装 ----------
header = '''  <header class="site-header">
    <div class="container nav-wrap">
      <a class="brand" href="#/home" aria-label="WJZOS 首页"><span class="brand-mark">W</span><span>WJZOS</span><span class="version-tag">0.1.20</span></a>
      <nav class="main-nav" aria-label="主导航">
        <a href="#about">项目</a><a href="#features">能力</a><a href="#run">运行</a><a href="https://the-wjz.github.io/wjzos/demo/" target="_blank" rel="noopener">在线体验</a><a href="#/docs" data-nav="docs">文档</a><a href="#/download" data-nav="download">下载</a>
      </nav>
      <button class="theme-toggle" type="button" data-theme-toggle aria-label="切换浅色或深色主题"><span aria-hidden="true">◐</span><span class="theme-label">切换主题</span></button>
    </div>
  </header>'''

footer = '''  <footer class="site-footer"><div class="container footer-inner"><a class="brand" href="#/home"><span class="brand-mark">W</span><span>WJZOS</span></a><p>Independent x86_64 microkernel project.</p><div class="footer-links"><a href="https://the-wjz.github.io/wjzos/demo/" target="_blank" rel="noopener">在线体验</a><a href="#/docs">文档</a><a href="#/download">下载</a><a href="#/home">首页</a><a href="https://afdian.com/a/Thewjz" target="_blank" rel="noopener">爱发电支持</a></div><span class="license">MIT License · © 2026 WJZOS</span></div></footer>'''

doc = (
    '<!doctype html>\n<html lang="zh-CN">\n<head>\n'
    '  <meta charset="utf-8">\n'
    '  <meta name="viewport" content="width=device-width, initial-scale=1">\n'
    '  <meta name="theme-color" content="#0B0E14">\n'
    '  <meta name="description" content="WJZOS 0.1.20：x86_64 自研微内核操作系统。从引导到 Shell 全部自研。44.4 MB ISO，在 QEMU 或 UTM 中运行。">\n'
    '  <title>WJZOS — 一个 44.4 MB 的自研操作系统</title>\n'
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
for pat in ('href="index.html', 'href="docs.html', 'href="download.html', 'href="demo.html', 'src="/', 'href="/download', 'href="/wjzos.iso', 'style.css', 'main.js'):
    if pat in doc:
        bad.append(pat)
assert not bad, "未清理的旧链接: %r" % bad
assert doc.count('data-view=') == 3
assert 'class="btn-label"' in doc and 'class="btn-sub"' in doc
assert old_rule not in doc
assert 'iso-availability' not in doc
assert doc.count('href="./wjzos.iso"') == 1, doc.count('href="./wjzos.iso"')
assert doc.count('href="https://gh-proxy.org/https://raw.githubusercontent.com/The-WJZ/wjzos/main/wjzos.iso"') == 1
assert doc.count('https://the-wjz.github.io/wjzos/demo/') >= 3
assert doc.count('download="wjzos-0.1.20.iso"') == 2
assert '20 MB' not in doc and '20.2 MB' not in doc
for marker in ('id="about"', 'id="features"', 'id="run"', 'id="versions"', 'data-tab="qemu"', 'data-tab="utm"'):
    assert marker in doc, marker

if not os.path.isdir(OUT_DIR):
    os.makedirs(OUT_DIR)
with io.open(OUT, "w", encoding="utf-8", newline="\n") as f:
    f.write(doc)
if (not os.path.exists(ISO_DST)) or os.path.getsize(ISO_DST) != os.path.getsize(ISO_SRC) \
        or open(ISO_DST, "rb").read(65536) != open(ISO_SRC, "rb").read(65536):
    shutil.copyfile(ISO_SRC, ISO_DST)

print("written:", OUT, len(doc.encode("utf-8")), "bytes")
print("copied :", ISO_DST, os.path.getsize(ISO_DST), "bytes")