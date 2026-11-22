/* libc/errno.h — 内核里没有真正的 errno, 给个变量占位 */

#ifndef WJZ_LIBC_ERRNO_H
#define WJZ_LIBC_ERRNO_H

extern int errno;

#define EPERM   1
#define ENOENT  2
#define EIO     5
#define EBADF   9
#define ENOMEM 12
#define EACCES 13
#define EEXIST 17
#define EINVAL 22
#define ENOSPC 28

#endif /* WJZ_LIBC_ERRNO_H */
