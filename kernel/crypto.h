#pragma once
#include "../arch/arch.h"
struct sha256 { u32 h[8]; u64 total; u8 block[64]; };
void sha256_start(struct sha256 *c);
void sha256_add(struct sha256 *c, const void *data, size_t n);
void sha256_end(struct sha256 *c, u8 out[32]);
void sha256(const void *data, size_t n, u8 out[32]);
void hmac(const u8 key[32], const void *data, size_t n, u8 out[32]);
void key_from_code(const char *code, u8 out[32]);
/* Encrypt in place; 16 extra bytes at the end of data receive the seal. */
void seal(const u8 key[32], const u8 nonce[12], const void *header, size_t header_n, u8 *data, size_t n);
/* Check the seal, then decrypt in place. False: forged or damaged, data untouched. */
bool unseal(const u8 key[32], const u8 nonce[12], const void *header, size_t header_n, u8 *data, size_t n);
