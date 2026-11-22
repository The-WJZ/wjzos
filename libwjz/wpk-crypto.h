#ifndef WPK_CRYPTO_H
#define WPK_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

int       wpk_generate_keys(const char *priv_path, const char *pub_path);
int       wpk_sign(const char *privkey_path,
                   const void *data, size_t data_len,
                   uint8_t *sig, size_t *sig_len);
int       wpk_verify_sig(const char *pubkey_path,
                         const void *data, size_t data_len,
                         const uint8_t *sig, size_t sig_len);
int       wpk_sha256(const void *data, size_t len, uint8_t hash[32]);
int       wpk_hmac_sha256(const void *key, size_t key_len,
                         const void *data, size_t data_len,
                         uint8_t mac[32]);
#endif
