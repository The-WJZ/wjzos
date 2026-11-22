/* libc/sys/stat.h — 只需要编译通过, 内核里没有真正的文件属性 */

#ifndef WJZ_LIBC_SYS_STAT_H
#define WJZ_LIBC_SYS_STAT_H

#include <sys/types.h>

#define S_IRWXU 0700

struct stat {
    unsigned long st_size;
    mode_t        st_mode;
};

int stat(const char *path, struct stat *st);
int mkdir(const char *path, mode_t mode);

#endif /* WJZ_LIBC_SYS_STAT_H */
