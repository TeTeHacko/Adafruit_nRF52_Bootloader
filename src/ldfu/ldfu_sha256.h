/*
 * LDFU - SHA-256 and HMAC-SHA256 (FIPS 180-4, RFC 2104), small and portable.
 * MIT License, see LICENSE.
 *
 * In this bootloader SHA-256 itself is tinycrypt's (the rollback and the signature
 * check use it, too); the HMAC is LDFU's.
 */
#ifndef LDFU_SHA256_H
#define LDFU_SHA256_H

#include <stdint.h>
#include "tinycrypt/sha256.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LDFU_SHA256_LEN 32u

typedef struct tc_sha256_state_struct ldfu_sha256_t;

static inline void ldfu_sha256_init(ldfu_sha256_t *c) { (void) tc_sha256_init(c); }
static inline void ldfu_sha256_update(ldfu_sha256_t *c, void const *data, uint32_t len) { (void) tc_sha256_update(c, (uint8_t const *) data, len); }
static inline void ldfu_sha256_final(ldfu_sha256_t *c, uint8_t out[LDFU_SHA256_LEN]) { (void) tc_sha256_final(out, c); }

// key: at most 64 bytes (LDFU uses the 8-byte session token).
void ldfu_hmac_sha256(uint8_t const *key, uint32_t key_len, void const *msg, uint32_t msg_len,
                      uint8_t out[LDFU_SHA256_LEN]);

#ifdef __cplusplus
}
#endif

#endif
