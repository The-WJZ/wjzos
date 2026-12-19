#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "sha_only.c"

static void dump(const char *tag, const uint8_t *d) {
    printf("%s ", tag);
    for (int i = 0; i < 32; i++) printf("%02x", d[i]);
    printf("\n");
}

int main(int argc, char **argv) {
    uint8_t d[32];
    WJZKernel_sha256_ctx c;

    WJZKernel_sha256_init(&c);
    WJZKernel_sha256_final(&c, d);
    dump("empty", d);

    WJZKernel_sha256_init(&c);
    WJZKernel_sha256_update(&c, "abc", 3);
    WJZKernel_sha256_final(&c, d);
    dump("abc", d);

    WJZKernel_sha256_init(&c);
    static uint8_t a[1000];
    memset(a, 'a', sizeof(a));
    for (int i = 0; i < 1000; i++) WJZKernel_sha256_update(&c, a, sizeof(a));
    WJZKernel_sha256_final(&c, d);
    dump("million-a", d);

    if (argc > 1) {
        FILE *f = fopen(argv[1], "rb");
        if (!f) return 1;
        static uint8_t buf[4096];
        size_t n;
        WJZKernel_sha256_init(&c);
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
            WJZKernel_sha256_update(&c, buf, (uint32_t)n);
        fclose(f);
        WJZKernel_sha256_final(&c, d);
        dump("file", d);
    }
    return 0;
}
