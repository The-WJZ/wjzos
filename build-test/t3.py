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
print('tail ok')
