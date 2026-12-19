import io, os, glob

S = r"E:\wjzos\site"
NEWVER = "0.1.8"
OLDHASH = "BF5EFD2AC6A931C5C4EC56541E490990543C70C0E3CEA668EC8DB2D930FACCBC"
NEWHASH = "61FC6DABABC4A26FBAECB3898678DA1075BB90BBFFE6D60FEAC0DE9DE753B6E7"

for p in glob.glob(os.path.join(S, "*.html")):
    t = io.open(p, encoding="utf-8").read()
    orig = t
    t = t.replace("0.1.7", NEWVER)
    t = t.replace(OLDHASH, NEWHASH)
    if t != orig:
        io.open(p, "w", encoding="utf-8", newline="").write(t)
        print("patched", os.path.basename(p))

# 版本记录: 0.1.8 置顶, 0.1.7 降为历史
p = os.path.join(S, "index.html")
t = io.open(p, encoding="utf-8").read()
old = ('<article class="release current"><div class="release-version">0.1.8 '
       '<span class="current-label">CURRENT</span></div><div class="release-body">'
       '<h3>稳定性修复</h3><p>修复 6 个缺陷。</p></div>'
       '<time datetime="2026-11-30">2026-11-30</time></article>')
new = ('<article class="release current"><div class="release-version">0.1.8 '
       '<span class="current-label">CURRENT</span></div><div class="release-body">'
       '<h3>A/B 自更新与界面修补</h3><p>双槽自更新、闪烁光标、弹窗遮罩，版本号改为 0.1.8。</p></div>'
       '<time datetime="2026-12-13">2026-12-13</time></article>\n'
       '        <article class="release"><div class="release-version">0.1.7</div>'
       '<div class="release-body"><h3>稳定性修复</h3><p>修复 6 个缺陷。</p></div>'
       '<span class="release-date">历史版本</span></article>')
assert old in t
t = t.replace(old, new)
io.open(p, "w", encoding="utf-8", newline="").write(t)
print("timeline ok")
