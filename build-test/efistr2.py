import re, sys
p = sys.argv[1]
start = int(sys.argv[2]) if len(sys.argv) > 2 else 0
d = open(p, 'rb').read()
print("size", len(d))
for m in re.finditer(rb'[\x20-\x7e\n\r\t]{4,}', d[start:]):
    s = m.group().decode()
    if len(s.strip()) >= 4:
        print(start + m.start(), repr(s[:200]))
