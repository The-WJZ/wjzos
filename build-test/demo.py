print('== MiniPy 演示 ==')
a = 1 + 2 * 3
print('a =', a)
name = 'WJZOS'
print('hello, ' + name)
xs = [3, 1, 2]
xs.sort()
print('sorted:', xs, 'len =', len(xs))
d = {'os': 'WJZOS', 'lang': 'C'}
for k in d:
    print('  ', k, '=>', d[k])
def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)
print('fib(10) =', fib(10))
total = 0
for i in range(1, 11):
    total += i
print('1..10 sum =', total)
print('浮点:', 1 / 3, 2 ** 10)
if total > 50 and name == 'WJZOS':
    print('条件判断 OK')
print('== 完 ==')
