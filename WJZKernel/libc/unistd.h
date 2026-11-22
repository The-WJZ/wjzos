/* libc/unistd.h — libchewing 只用到 access/unlink/getpagesize 这几个 */

#ifndef WJZ_LIBC_UNISTD_H
#define WJZ_LIBC_UNISTD_H

#include <stddef.h>
#include <sys/types.h>

#define R_OK 4
#define W_OK 2
#define X_OK 1
#define F_OK 0

int access(const char *path, int mode);
int unlink(const char *path);
int close(int fd);
unsigned int getpagesize(void);

#endif /* WJZ_LIBC_UNISTD_H */
