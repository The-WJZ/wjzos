s = 'Hello, World'
print(s.upper())
print(s.lower())
print(s.split(','))
print(len(s), s[0], s[0:5], s[-5:])
print(s.replace('World', 'WJZOS'))
print(s.find('World'), s.startswith('Hello'), s.endswith('x'))
print('a,b,c'.split(','), '-'.join(['x', 'y']))

xs = [5, 3, 9]
xs.append(4)
xs.insert(0, 1)
print(xs, len(xs), xs.pop(), xs)
xs.remove(9)
print(xs, 3 in xs, 9 in xs)
for v in xs:
    print('item', v)

d = {}
d['a'] = 1
d['b'] = 2
print(d, d.get('a'), d.get('zz', 'def'))
print(d.keys(), d.values())
for k in d:
    print(k, d[k])

i = 0
total = 0
while i < 10:
    i += 1
    if i % 2 == 0:
        continue
    if i > 7:
        break
    total += i
print('while total =', total)

def add(a, b=10):
    return a + b
print(add(1), add(1, 2))

def fact(n):
    if n <= 1:
        return 1
    return n * fact(n - 1)
print('5! =', fact(5))

print(7 // 2, -7 // 2, 7 % 3, -7 % 3, 2 ** 8)
print(1.5 + 2, 10 / 4, int(3.9), float(2), abs(-5))
print(min([3, 1, 2]), max(1, 5, 3), sum([1, 2, 3]), sorted([3, 1, 2]))
print('abc' < 'abd', 'a' in 'abc', 3 == 3.0, 1 < 2 < 3)
print(type(1), type('x'), type([1]), type({}), type(1.0))
print(not 0, not 1, True and False, True or False)

s2 = ''
for c in 'abc':
    s2 = c + s2
print(s2)
print(len(range(5)), range(3)[1])

n = 0
for a in range(3):
    for b in range(3):
        n += 1
print('nested loops:', n)

print('done')
