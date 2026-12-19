import re, sys
p = sys.argv[1]
d = open(p, 'rb').read()
print("size", len(d))
# ASCII strings >= 6
for m in re.finditer(rb'[\x20-\x7e]{6,}', d):
    s = m.group().decode()
    if any(k in s for k in ('search', 'prefix', 'uuid', 'fs_uuid', 'set ', 'configfile', 'multiboot', 'all_video', 'terminal', 'insmod', 'mod', '/boot', 'EFI', 'grub')):
        print(m.start(), s[:160])
# UTF-16LE strings (EFI device paths / config often stored as UTF-16)
print("--- utf16 ---")
for m in re.finditer(rb'(?:[\x20-\x7e]\x00){6,}', d):
    s = m.group().decode('utf-16le')
    if any(k in s for k in ('search', 'prefix', 'uuid', 'set ', 'configfile', 'multiboot', '/boot', 'EFI', 'grub', 'cd', 'hd')):
        print(m.start(), s[:160])
