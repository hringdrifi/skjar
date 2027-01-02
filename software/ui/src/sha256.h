/* SHA-256 と HMAC-SHA256（画像の id の確認と、Wi-Fi の要求の署名。FIPS 180-4、RFC 2104） */
#ifndef SKJAR_DECK_SHA256_H
#define SKJAR_DECK_SHA256_H

#include <stddef.h>
#include <stdint.h>

void sha256(const void *data, size_t len, uint8_t out[32]);
void hmac_sha256(const void *key, size_t key_len, const void *data, size_t len, uint8_t out[32]);

#endif
