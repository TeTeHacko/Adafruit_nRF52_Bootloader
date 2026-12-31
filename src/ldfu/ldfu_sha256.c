/*
 * LDFU - SHA-256 and HMAC-SHA256 (FIPS 180-4, RFC 2104), small and portable.
 * MIT License, see LICENSE.
 *
 * The same two files build in the LDFU bootloader (C) and in the LDFU updater
 * (Arduino, C++): keep them identical (test/sim/sync_updater.sh checks it).
 */
#include "ldfu_sha256.h"

#include <string.h>

void ldfu_hmac_sha256(uint8_t const *key, uint32_t key_len, void const *msg, uint32_t msg_len,
                      uint8_t out[LDFU_SHA256_LEN])
{
  uint8_t pad[64];
  ldfu_sha256_t c;
  uint32_t i;

  memset(pad, 0x36, sizeof(pad));
  for (i = 0; i < key_len && i < 64; i++) pad[i] ^= key[i];
  ldfu_sha256_init(&c);
  ldfu_sha256_update(&c, pad, 64);
  ldfu_sha256_update(&c, msg, msg_len);
  ldfu_sha256_final(&c, out);

  for (i = 0; i < 64; i++) pad[i] ^= 0x36 ^ 0x5c;
  ldfu_sha256_init(&c);
  ldfu_sha256_update(&c, pad, 64);
  ldfu_sha256_update(&c, out, LDFU_SHA256_LEN);
  ldfu_sha256_final(&c, out);
}
