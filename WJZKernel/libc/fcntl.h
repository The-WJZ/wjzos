/* libc/fcntl.h — 打开标志 (词库走 mmap 垫片, 不会真用到这些) */

#ifndef WJZ_LIBC_FCNTL_H
#define WJZ_LIBC_FCNTL_H

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR   2
#define O_CREAT  0100
#define O_TRUNC  01000

int open(const char *path, int flags, ...);

#endif /* WJZ_LIBC_FCNTL_H */
