#ifndef WPK_FORMAT_H
#define WPK_FORMAT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define WPK_MAGIC        "WPK\x00"
#define WPK_FORMAT_V1    1
#define WPK_HEADER_SIZE  64

#define WPK_FLAG_COMPRESS_ZSTD  (0 << 0)
#define WPK_FLAG_COMPRESS_LZ4   (1 << 0)
#define WPK_FLAG_COMPRESS_7Z    (2 << 0)   /* LZMA2 (7-Zip 内核) */
#define WPK_FLAG_COMPRESS_MASK  (3 << 0)
#define WPK_FLAG_ENCRYPTED      (1 << 1)
#define WPK_FLAG_SIGNED         (1 << 2)

typedef enum {
    WPK_TYPE_NATIVE  = 0,
    WPK_TYPE_ANDROID = 1,
    WPK_TYPE_WINDOWS = 2,
    WPK_TYPE_HYBRID  = 3,
} WpkType;

#ifdef _MSC_VER
#pragma pack(push, 1)
#endif
typedef struct
#ifdef _MSC_VER
#else
    __attribute__((packed))
#endif
{
    char     magic[4];
    uint8_t  version;
    uint8_t  flags;
    uint16_t reserved;
    uint64_t manifest_offset;
    uint64_t manifest_length;
    uint64_t payload_offset;
    uint64_t payload_length;
    uint64_t signature_offset;
    uint64_t signature_length;
    uint32_t header_crc32;
    uint8_t  _pad[4];
} WpkHeader;
#ifdef _MSC_VER
#pragma pack(pop)
#endif

_Static_assert(sizeof(WpkHeader) == 64, "WpkHeader must be 64 bytes");

typedef struct {
    char     *name;
    char     *version;
    int       release;
    char     *description;
    char     *author;
    char     *license;
    char     *homepage;
    char     *arch;
    WpkType   type;
    char     *exec_cmd;
    char     *working_dir;
    char     *apk_path;
    char     *package_id;
    int       min_sdk;
    char     *exe_path;
    char     *wine_prefix;
    /* ─── 多语言运行时字段 ─── */
    char     *language;       /* 语言名称: python, node, ruby, go, rust, ... */
    char     *interpreter;    /* 自定义解释器路径 (可选, 覆盖默认) */
    char     *args;           /* 额外启动参数 (可选) */
    char     *min_version;    /* 最低语言版本要求 (可选) */
} WpkManifest;

typedef struct {
    char        *filepath;
    WpkHeader    header;
    uint8_t     *manifest_data;
    size_t       manifest_len;
    uint8_t     *payload_data;
    size_t       payload_len;
    uint8_t     *signature_data;
    size_t       signature_len;
    WpkManifest  manifest;
} WpkPackage;

/* ═══════ 旧版兼容类型 (供 wpk-format.c 使用) ═══════ */

#define WPK_COMP_NONE   0
#define WPK_COMP_ZSTD   1
#define WPK_COMP_GZIP   2

typedef struct {
    char     *name;
    char     *version;
    int       release;
    char     *description;
    char     *author;
    char     *license;
    char     *arch;
    int       type;
    char     *exec_cmd;
    char     *compression_method;
    int       compression;
    bool      signed_package;
    char     *privkey_path;
    char     *language;
    char     *interpreter;
    char     *args;
    char     *min_version;
} wpk_manifest_t;

typedef struct {
    char *path;
    char *archive_name;
} wpk_file_entry_t;

typedef struct {
    char     magic[4];
    uint8_t  version;
    uint8_t  flags;
    uint16_t reserved;
    uint64_t manifest_offset;
    uint64_t manifest_length;
    uint64_t payload_offset;
    uint64_t payload_length;
    uint64_t signature_offset;
    uint64_t signature_length;
    uint32_t header_crc32;
    uint8_t  _pad[4];
} wpk_header_t;

int  wpk_manifest_serialize(const wpk_manifest_t *m, char *buf, size_t buf_size);
int  wpk_pack(const char *output_path,
              const wpk_manifest_t *manifest,
              const wpk_file_entry_t *files, int file_count);
int  wpk_unpack(const char *wpk_path, const char *output_dir);

/* ═══════ 新版 API ═══════ */

WpkPackage  *wpk_open(const char *path, char **error);
void         wpk_free(WpkPackage *pkg);
int          wpk_build(const char *source_dir, const char *output,
                        bool sign, char **error);
int          wpk_build_ex(const char *source_dir, const char *output,
                            bool sign, int compress_mode, char **error);
int          wpk_verify(const char *path, char **error);
void         wpk_print_info(const WpkPackage *pkg);
const char  *wpk_type_str(WpkType type);
void         manifest_free(WpkManifest *m);

#endif