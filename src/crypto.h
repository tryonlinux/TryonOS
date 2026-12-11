// Cryptography for the diary (and later the encrypted stick): plain, portable C (32-bit
// CPUs too), no library calls, checked on the Mac against official test vectors and
// Python's hashlib (tests/crypto_test.c, tools/diary.py).
//   SHA-512, HMAC-SHA-512      FIPS 180-4, RFC 2104
//   BLAKE2b                    RFC 7693 (used by Argon2)
//   Argon2id                   RFC 9106: a passphrase into keys, slowly and with lots of
//                              memory, so guessing passphrases is slow even for big computers
//   AES-256 in CTR mode        FIPS 197, NIST SP 800-38A
//   ChaCha20                   RFC 8439
#ifndef CRYPTO_H
#define CRYPTO_H
#include <stdint.h>
#include <stddef.h>

typedef struct { uint64_t h[8]; uint8_t buf[128]; uint64_t len; } SHA512;
void sha512_init(SHA512 *c);
void sha512_update(SHA512 *c, const void *data, size_t n);
void sha512_final(SHA512 *c, uint8_t out[64]);
void sha512(const void *data, size_t n, uint8_t out[64]);

typedef struct { SHA512 inner, outer; } HMAC512;
void hmac512_init(HMAC512 *c, const void *key, size_t klen);
void hmac512_update(HMAC512 *c, const void *data, size_t n);
void hmac512_final(HMAC512 *c, uint8_t out[64]);

typedef struct { uint64_t h[8], t; uint8_t buf[128]; size_t n, outlen; } BLAKE2B;
void blake2b_init(BLAKE2B *c, size_t outlen);           // outlen 1..64, no key
void blake2b_update(BLAKE2B *c, const void *data, size_t n);
void blake2b_final(BLAKE2B *c, uint8_t *out);

// Argon2id, version 1.3. m_kib: memory in KiB (at least 8 * lanes); passes: t; lanes: p.
// work must hold m_kib KiB (rounded down to a multiple of 4 * lanes). secret and ad may be 0.
void argon2id(const void *pass, size_t plen, const void *salt, size_t slen,
              const void *secret, size_t klen, const void *ad, size_t adlen,
              uint32_t m_kib, uint32_t passes, uint32_t lanes, void *work,
              uint8_t *out, size_t outlen);

typedef struct { uint8_t rk[240]; } AES256;
void aes256_init(AES256 *c, const uint8_t key[32]);
void aes256_block(const AES256 *c, const uint8_t in[16], uint8_t out[16]);
// XORs data with AES-256-CTR's stream: the counter block starts at iv and counts up (big-endian)
void aes256_ctr(const uint8_t key[32], const uint8_t iv[16], uint8_t *data, size_t n);
// XORs data with ChaCha20's stream (nonce 12 bytes, the block counter starting at counter)
void chacha20(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t *data, size_t n);

void wipe(void *p, size_t n);                           // zeroes, and the compiler can't skip it
int same_bytes(const void *a, const void *b, size_t n); // compares in constant time: 1 if equal
#endif
