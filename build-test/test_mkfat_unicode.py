import os, shutil, subprocess, sys, tempfile
sys.path.insert(0, r"E:\wjzos\build-test")
import mkfat

tmp = tempfile.mkdtemp()
tree = os.path.join(tmp, "tree")
os.makedirs(os.path.join(tree, "EFI", "BOOT"))
os.makedirs(os.path.join(tree, "中文目录"), exist_ok=True)
names = ["BOOTX64.EFI", "中文说明.txt", "很长的文件名用来测试LFN支持情况abcdefgh.txt",
         "readme", "READMEX.1", "a.b.c.d"]
for n in names:
    p = os.path.join(tree, n if n != "中文说明.txt" else os.path.join("中文目录", n))
    open(p, "wb").write(("content of " + n).encode() * 10)
open(os.path.join(tree, "EFI", "BOOT", "BOOTX64.EFI"), "wb").write(b"MZ fake efi" * 100)

t = mkfat.scan_tree([tree])
img, n, spc = mkfat.build_fat16(t, 4 * 1024 * 1024)
out = os.path.join(tmp, "t.img")
open(out, "wb").write(img)
print("built %d bytes spc=%d clusters=%d" % (len(img), spc, n))

r = subprocess.run([r"C:\Program Files\7-Zip\7z.exe", "l", "-ba", out],
                   capture_output=True, text=True, encoding="utf-8", errors="replace")
print("7z rc =", r.returncode)
print(r.stdout)
r2 = subprocess.run([r"C:\Program Files\7-Zip\7z.exe", "t", out],
                    capture_output=True, text=True, encoding="utf-8", errors="replace")
print("7z test rc =", r2.returncode, r2.stdout.strip().splitlines()[-1] if r2.stdout.strip() else "")

# 往返校验: 解出中文名文件, 比对内容
ext = os.path.join(tmp, "x")
subprocess.run([r"C:\Program Files\7-Zip\7z.exe", "x", "-y", "-o" + ext, out], capture_output=True)
want = set(names) | {"BOOTX64.EFI"}
got = set()
for base, dirs, files in os.walk(ext):
    for f in files:
        got.add(f)
print("missing:", sorted(want - got))
print("unexpected:", sorted(got - want))
print("tmp:", tmp)
