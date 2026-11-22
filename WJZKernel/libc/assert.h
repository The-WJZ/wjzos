/* libc/assert.h — 断言失败时打印位置并停机, 比静默跑飞好查 */

#ifndef WJZ_LIBC_ASSERT_H
#define WJZ_LIBC_ASSERT_H

void __wjz_assert_fail(const char *expr, const char *file, int line);

#define assert(expr) \
    ((expr) ? (void)0 : __wjz_assert_fail(#expr, __FILE__, __LINE__))

#endif /* WJZ_LIBC_ASSERT_H */
