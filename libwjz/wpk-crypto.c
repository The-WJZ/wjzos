/*
 * wpk-crypto.c — 改造版
 *
 * 原代码: system("openssl dgst -sha256 -sign ...")
 *         system("openssl dgst -sha256 -verify ...")
 * 改造:   wjz_hal_rsa_sign() / wjz_hal_rsa_verify()
 *
 * 过渡期仍通过 HAL 调用 openssl 命令行
 * 最终形态: 链接 mbedTLS 或自研 crypto 库
 */

#include "wpk-crypto.h"
#include "wjzhal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* ═══════════════════════════════════════════════════════════════
 *  SHA-256 哈希
 *  原代码: system("sha256sum ... | cut -d' ' -f1")
 *  改造:   wjz_hal_sha256()
 * ═══════════════════════════════════════════════════════════════ */

int wpk_sha256(const void *data, size_t len, uint8_t hash[32]) {
    return wjz_hal_sha256(data, len, hash);
}

/* ═══════════════════════════════════════════════════════════════
 *  HMAC-SHA256
 *  原代码: system("openssl dgst -sha256 -hmac ...")
 *  改造:   wjz_hal_hmac_sha256()
 * ═══════════════════════════════════════════════════════════════ */

int wpk_hmac_sha256(const void *key, size_t key_len,
                    const void *data, size_t data_len,
                    uint8_t mac[32]) {
    return wjz_hal_hmac_sha256(key, key_len, data, data_len, mac);
}

/* ═══════════════════════════════════════════════════════════════
 *  RSA 签名
 *  原代码:
 *    snprintf(cmd, sizeof(cmd),
 *      "openssl dgst -sha256 -sign '%s' -out %s %s",
 *      privkey_path, sig_path, data_path);
 *    if (system(cmd) != 0) return -1;
 *  改造:
 *    wjz_hal_rsa_sign(privkey_path, data, len, sig, &sig_len);
 * ═══════════════════════════════════════════════════════════════ */

int wpk_sign(const char *privkey_path,
             const void *data, size_t data_len,
             uint8_t *sig, size_t *sig_len) {
    return wjz_hal_rsa_sign(privkey_path, data, data_len, sig, sig_len);
}

/* ═══════════════════════════════════════════════════════════════
 *  RSA 验签
 *  原代码:
 *    snprintf(cmd, sizeof(cmd),
 *      "openssl dgst -sha256 -verify '%s' -signature %s %s",
 *      pubkey_path, sig_path, data_path);
 *    int rc = system(cmd);
 *  改造:
 *    wjz_hal_rsa_verify(pubkey_path, data, len, sig, sig_len);
 * ═══════════════════════════════════════════════════════════════ */

int wpk_verify_sig(const char *pubkey_path,
               const void *data, size_t data_len,
               const uint8_t *sig, size_t sig_len) {
    return wjz_hal_rsa_verify(pubkey_path, data, data_len, sig, sig_len);
}

/* ═══════════════════════════════════════════════════════════════
 *  密钥生成
 *  原代码: system("openssl genrsa -out ... 2048")
 *  改造:   仍通过 HAL exec (过渡期)
 * ═══════════════════════════════════════════════════════════════ */

int wpk_generate_keys(const char *privkey_path, const char *pubkey_path) {
    char cmd[512];

    /* 生成私钥 */
    snprintf(cmd, sizeof(cmd),
             "openssl genrsa -out '%s' 2048 2>/dev/null", privkey_path);
    if (wjz_hal_exec(cmd) != 0) return -1;

    /* 提取公钥 */
    snprintf(cmd, sizeof(cmd),
             "openssl rsa -in '%s' -pubout -out '%s' 2>/dev/null",
             privkey_path, pubkey_path);
    if (wjz_hal_exec(cmd) != 0) return -1;

    return 0;
}
