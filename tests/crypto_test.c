// Checks src/crypto.c on the Mac: make crypto-test. Prints results for tests/crypto_test.py,
// which compares them with Python's hashlib and with official test vectors.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../src/crypto.h"

static void hex(const char *label, const uint8_t *p, size_t n) {
    printf("%s ", label);
    for (size_t i = 0; i < n; i++) printf("%02x", p[i]);
    printf("\n");
}
static uint8_t msg[2000];

int main(void) {
    for (int i = 0; i < 2000; i++) msg[i] = (uint8_t)(i * 7 + 3);
    uint8_t out[1024];
    char label[64];
    // SHA-512 / HMAC / BLAKE2b at lengths around the block edges
    static const int lens[] = { 0, 1, 3, 55, 111, 112, 127, 128, 129, 200, 255, 256, 257, 1000, 2000 };
    for (unsigned i = 0; i < sizeof lens / sizeof *lens; i++) {
        int n = lens[i];
        sha512(msg, n, out); sprintf(label, "sha512 %d", n); hex(label, out, 64);
        HMAC512 h; hmac512_init(&h, msg + 5, n % 200); hmac512_update(&h, msg, n); hmac512_final(&h, out);
        sprintf(label, "hmac %d", n); hex(label, out, 64);
        for (int ol = 1; ol <= 64; ol += 21) {
            BLAKE2B b; blake2b_init(&b, ol); blake2b_update(&b, msg, n); blake2b_final(&b, out);
            sprintf(label, "blake2b %d %d", n, ol); hex(label, out, ol);
        }
    }
    // the same in pieces
    { SHA512 c; sha512_init(&c); for (int i = 0; i < 2000; i += 37) sha512_update(&c, msg + i, i + 37 > 2000 ? 2000 - i : 37);
      sha512_final(&c, out); hex("sha512pieces 2000", out, 64); }
    // Argon2id: RFC 9106, 5.3
    {
        uint8_t p[32], s[16], k[8], x[12];
        memset(p, 1, 32); memset(s, 2, 16); memset(k, 3, 8); memset(x, 4, 12);
        void *work = malloc(32 * 1024);
        argon2id(p, 32, s, 16, k, 8, x, 12, 32, 3, 4, work, out, 32);
        hex("argon2id-rfc", out, 32);
        void *big = malloc(65536ull * 1024);    // the diary's settings, 1 lane: for tools/diary.py
        argon2id("password", 8, "somesalt", 8, 0, 0, 0, 0, 65536, 2, 1, big, out, 32);
        hex("argon2id-64m", out, 32);
        argon2id("pw", 2, "saltsaltsaltsalt", 16, 0, 0, 0, 0, 64, 2, 1, big, out, 100);
        hex("argon2id-small", out, 100);
    }
    // AES-256: FIPS 197, C.3
    {
        uint8_t key[32], in[16], o[16];
        for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
        for (int i = 0; i < 16; i++) in[i] = (uint8_t)(i * 0x11);
        AES256 c; aes256_init(&c, key); aes256_block(&c, in, o);
        hex("aes256-fips", o, 16);
        uint8_t iv[16];
        for (int i = 0; i < 16; i++) iv[i] = (uint8_t)(0xf0 + i);
        iv[15] = 0xfe;                          // so the counter carries
        memcpy(out, msg, 100);
        aes256_ctr(key, iv, out, 100);
        hex("aes256-ctr", out, 100);
    }
    // ChaCha20: RFC 8439, 2.4.2
    {
        uint8_t key[32], nonce[12] = { 0, 0, 0, 0, 0, 0, 0, 0x4a, 0, 0, 0, 0 };
        for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
        const char *t = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
        size_t n = strlen(t);
        memcpy(out, t, n);
        chacha20(key, nonce, 1, out, n);
        hex("chacha20-rfc", out, n);
    }
    return 0;
}
