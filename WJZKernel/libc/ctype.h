/* libc/ctype.h — 最小字符分类 (libchewing 只用 isdigit/isspace 等) */

#ifndef WJZ_LIBC_CTYPE_H
#define WJZ_LIBC_CTYPE_H

int isdigit(int c);
int isxdigit(int c);
int isalpha(int c);
int isalnum(int c);
int isspace(int c);
int isupper(int c);
int islower(int c);
int isprint(int c);
int iscntrl(int c);
int ispunct(int c);
int isgraph(int c);
int isblank(int c);
int toupper(int c);
int tolower(int c);

#endif /* WJZ_LIBC_CTYPE_H */
