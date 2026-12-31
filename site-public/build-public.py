# -*- coding: utf-8 -*-
"""把 E:\\wjzos\\site 的三页静态站打包成单文件 HTML（哈希路由），用于发布为公网可访问页面。

产物目录: E:\\wjzos\\site-public\\dist\\
  - index.html  单文件站点（入口）
  - wjzos.iso   最新镜像（固定最新下载地址）

用法:
  python build-public.py
      站点中的 ISO 规格（大小 / SHA256 / 发布日期）先用“待发布”兜底占位填充，
      不复制最终 ISO（若 dist\\wjzos.iso 已存在则保留）。

  python build-public.py --iso <iso 路径>
      最终 ISO 就绪后执行一条命令：
        1. 读取 ISO，计算字节数、可读大小、SHA256、发布日期（取 ISO 修改时间，可用 --release-date 覆盖）；
        2. 复制 ISO 到 site\\download\\wjzos-0.1.22.iso 与 site\\wjzos.iso（旧 ISO 不删除）；
        3. 把真实数值替换进站点占位符，产出完整 dist\\index.html 与 dist\\wjzos.iso；
        4. 在 dist\\release-info.json 写入本次发布信息备查。

  可选: --release-date 2027-01-01   覆盖发布日期（YYYY-MM-DD）

发布: 在 E:\\wjzos\\site-public 下执行 lark-cli apps +deploy --dir ./dist --app-id app_17m933fq68b
"""
import argparse
import datetime
import hashlib
import io
import json
import os
import re
import shutil

VERSION = "0.1.22"
ISO_NAME = "wjzos-0.1.22.iso"

SITE = r"E:\wjzos\site"
OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "dist")
OUT = os.path.join(OUT_DIR, "index.html")
ISO_SITE_DL = os.path.join(SITE, "download", ISO_NAME)   # site\download\wjzos-0.1.22.iso
ISO_SITE_LATEST = os.path.join(SITE, "wjzos.iso")        # site\wjzos.iso（固定最新地址）
ISO_DST = os.path.join(OUT_DIR, "wjzos.iso")             # dist\wjzos.iso
RELEASE_INFO = os.path.join(OUT_DIR, "release-info.json")

# 占位兜底：最终 ISO 未就绪时，站点显示这些“待发布”文案；--iso 时会被真实值替换。
PENDING = {
    "__ISO_VERSION__": VERSION,
    "__ISO_FILE__": ISO_NAME,
    "__ISO_SIZE_BYTES__": "—",
    "__ISO_SIZE_HUMAN__": "131 MB 量级",
    "__ISO_SHA256__": "待最终 ISO 发布后公布",
    "__ISO_DATE__": "2027-01-01",
}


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


def sha256_file(path, block=1 << 20):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(block)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest().upper()


def human_size(num_bytes):
    mb = num_bytes / (1024 * 1024)
    return "%.1f MB" % mb


def fill_tokens(text, values):
    for token, value in values.items():
        text = text.replace(token, str(value))
    return text


def resolve_release_info(iso_path, release_date):
    """读取最终 ISO，返回发布信息；iso_path 为 None 时返回 None。"""
    if not iso_path:
        return None
    if not os.path.isfile(iso_path):
        raise SystemExit("找不到 ISO 文件: %s" % iso_path)
    size = os.path.getsize(iso_path)
    digest = sha256_file(iso_path)
    if release_date:
        date = release_date
    else:
        date = datetime.datetime.fromtimestamp(os.path.getmtime(iso_path)).strftime("%Y-%m-%d")
    return {
        "version": VERSION,
        "file": ISO_NAME,
        "iso_path": os.path.abspath(iso_path),
        "size_bytes": size,
        "size_bytes_human": "{:,}".format(size),
        "size_human": human_size(size),
        "sha256": digest,
        "release_date": date,
    }


def write_iso_copies(iso_path):
    """把最终 ISO 复制到 site/download/ 与 site/wjzos.iso（已有旧文件不删除）。"""
    targets = [ISO_SITE_DL, ISO_SITE_LATEST, ISO_DST]
    for dst in targets:
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(iso_path, dst)
        print("copied :", dst, os.path.getsize(dst), "bytes")


def main():
    ap = argparse.ArgumentParser(description="打包 WJZOS 公网站点")
    ap.add_argument("--iso", help="最终 ISO 路径；提供后计算大小 / SHA256 / 日期并填充占位")
    ap.add_argument("--release-date", help="发布日期 YYYY-MM-DD（默认取 ISO 修改时间）")
    args = ap.parse_args()

    info = resolve_release_info(args.iso, args.release_date)

    # 占位符填充值：有最终 ISO 用真实值，否则用 PENDING 兜底。
    values = dict(PENDING)
    if info:
        values.update({
            "__ISO_SIZE_BYTES__": info["size_bytes_human"],
            "__ISO_SIZE_HUMAN__": info["size_human"],
            "__ISO_SHA256__": info["sha256"],
            "__ISO_DATE__": info["release_date"],
        })

    def fill(text):
        return fill_tokens(text, values)

    index = read("index.html")
    docs = read("docs.html")
    download = read("download.html")
    css = read("style.css")
    js = read("main.js")

    # ---------- 首页片段 ----------
    home = inner_main(index)
    home = home.replace(
        '<a class="button button-primary" href="download.html">下载 0.1.22 <span>· __ISO_SIZE_HUMAN__</span></a>',
        '<a class="button button-primary" href="#/download"><span class="btn-label">下载 0.1.22</span> <span class="btn-sub">· __ISO_SIZE_HUMAN__</span></a>',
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
        '<a class="button button-primary download-button" href="/download/wjzos-0.1.22.iso" download>下载 WJZOS 0.1.22 <span>__ISO_SIZE_HUMAN__ ↓</span></a>',
        '<a class="button button-primary download-button" href="https://github.com/The-WJZ/wjzos/releases/download/v0.1.22/wjzos-0.1.22.iso" download="wjzos-0.1.22.iso"><span class="btn-label">下载 WJZOS 0.1.22</span> <span class="btn-sub">__ISO_SIZE_HUMAN__ ↓</span></a>',
    )
    dl_frag = dl_frag.replace(
        '<p class="latest-url">固定最新地址：<a href="/wjzos.iso"><code>/wjzos.iso</code></a> 永远指向最新版本。可将此地址加入书签。</p>',
        '<p class="latest-url">主按钮直连 GitHub Release 资产 <code>v0.1.22/wjzos-0.1.22.iso</code>；加速镜像：<a href="https://gh-proxy.org/https://github.com/The-WJZ/wjzos/releases/download/v0.1.22/wjzos-0.1.22.iso" download="wjzos-0.1.22.iso"><code>gh-proxy</code></a>；下载后请用上方 SHA256 校验。</p>',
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
        if (icon) icon.textContent = "\\u2713";
        label.textContent = "\\u5df2\\u590d\\u5236";
        window.setTimeout(() => {
          button.classList.remove("copied");
          if (icon) icon.textContent = "\\u25a2";
          label.textContent = idle;
        }, 1400);
      } catch (_) {
        label.textContent = "\\u590d\\u5236\\u5931\\u8d25";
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
      <a class="brand" href="#/home" aria-label="WJZOS 首页"><span class="brand-mark">W</span><span>WJZOS</span><span class="version-tag">__ISO_VERSION__</span></a>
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
        '  <meta name="description" content="WJZOS 0.1.22：x86_64 自研微内核操作系统。终端集成完整 CPython 3.15.3，应用商店可安装系统监视器、中文拼音键盘等应用，内置 7-Zip，在 QEMU 或 UTM 中运行。">\n'
        '  <title>WJZOS — 自研 x86_64 微内核操作系统</title>\n'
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

    # ---------- 占位符填充（片段 + 组装外壳统一替换） ----------
    doc = fill(doc)

    # ---------- 自检断言 ----------
    bad = []
    for pat in ('href="index.html', 'href="docs.html', 'href="download.html', 'href="demo.html"', 'src="/', 'href="/download', 'href="/wjzos.iso', 'style.css', 'main.js'):
        if pat in doc:
            bad.append(pat)
    assert not bad, "未清理的旧链接: %r" % bad
    assert doc.count('data-view=') == 3
    assert 'class="btn-label"' in doc and 'class="btn-sub"' in doc
    assert old_rule not in doc
    assert 'iso-availability' not in doc
    assert doc.count('href="https://github.com/The-WJZ/wjzos/releases/download/v0.1.22/wjzos-0.1.22.iso"') == 1
    assert doc.count('https://the-wjz.github.io/wjzos/demo/') >= 3
    assert doc.count('download="wjzos-0.1.22.iso"') == 2
    assert '44.4 MB' not in doc and '46,561,280' not in doc
    # 时间线中允许保留历史 0.1.20 条目；当前版本标签必须是 0.1.22
    assert doc.count('version-tag">0.1.22<') == 1
    assert '下载 0.1.22' in doc and 'wjzos-0.1.22.iso' in doc
    for marker in ('id="about"', 'id="features"', 'id="run"', 'id="versions"', 'data-tab="qemu"', 'data-tab="utm"'):
        assert marker in doc, marker

    if not os.path.isdir(OUT_DIR):
        os.makedirs(OUT_DIR)
    with io.open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(doc)

    # ---------- ISO 落盘：--iso 复制最终镜像；否则保留已有 dist\wjzos.iso ----------
    if info:
        write_iso_copies(info["iso_path"])
        with io.open(RELEASE_INFO, "w", encoding="utf-8", newline="\n") as f:
            json.dump(info, f, ensure_ascii=False, indent=2)
    else:
        # 无最终 ISO 时，兜底沿用 site 下已有的最新镜像（如有），不覆盖占位文案。
        fallback = ISO_SITE_DL if os.path.isfile(ISO_SITE_DL) else (ISO_SITE_LATEST if os.path.isfile(ISO_SITE_LATEST) else None)
        if fallback and (not os.path.exists(ISO_DST) or os.path.getsize(ISO_DST) != os.path.getsize(fallback)):
            shutil.copyfile(fallback, ISO_DST)

    print("written:", OUT, len(doc.encode("utf-8")), "bytes")
    if os.path.exists(ISO_DST):
        print("iso    :", ISO_DST, os.path.getsize(ISO_DST), "bytes")
    if info:
        print("release:", json.dumps(info, ensure_ascii=False))
    else:
        print("note   : 未提供 --iso，规格为待发布占位；最终 ISO 就绪后请用 --iso 重新构建。")


if __name__ == "__main__":
    main()
