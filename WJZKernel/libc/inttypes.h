/* libc/inttypes.h — 只是为了满足 include, 走 stdint 的定长类型 */

#ifndef WJZ_LIBC_INTTYPES_H
#define WJZ_LIBC_INTTYPES_H

#include <stdint.h>

#define PRId16 "d"
#define PRIu16 "u"
#define PRId32 "d"
#define PRIu32 "u"
#define PRId64 "lld"
#define PRIu64 "llu"
#define PRIx64 "llx"

#endif /* WJZ_LIBC_INTTYPES_H */
