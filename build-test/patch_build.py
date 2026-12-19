import io, os

B = r"E:\wjzos\build-test"

# 1) 版本文件
with io.open(os.path.join(B, "version.txt"), "w", encoding="utf-8", newline="") as f:
    f.write("0.1.8\n")

# 2) do-build.sh: 发布链接跟着 version.txt 走
p = os.path.join(B, "do-build.sh")
t = io.open(p, encoding="utf-8").read()

old1 = "refresh_link /e/wjzos/build-test/wjzos-hybrid.iso /e/wjzos/build-test/wjzos-0.1.7.iso"
new1 = ('VER=$(cat /e/wjzos/build-test/version.txt | tr -d "\\r\\n")\n'
        'refresh_link /e/wjzos/build-test/wjzos-hybrid.iso "/e/wjzos/build-test/wjzos-$VER.iso"')
old2 = "refresh_link /e/wjzos/build-test/wjzos-hybrid.iso /e/wjzos/site/download/wjzos-0.1.7.iso"
new2 = 'refresh_link /e/wjzos/build-test/wjzos-hybrid.iso "/e/wjzos/site/download/wjzos-$VER.iso"'

assert old1 in t, "old1 missing"
t = t.replace(old1, new1)
assert old2 in t, "old2 missing"
t = t.replace(old2, new2)
io.open(p, "w", encoding="utf-8", newline="").write(t)

i = t.find("refresh_link /e/wjzos/build-test/wjzos-hybrid.iso /e/wjzos/build-test/wjzos.iso")
print(t[max(0, i - 60):t.find("copy -f")])
