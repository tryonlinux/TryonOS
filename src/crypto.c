// Cryptography: see crypto.h. Written from the standards; each part says which.
#include "crypto.h"

typedef uint8_t u8_;
typedef uint32_t u32_;
typedef uint64_t u64_;

static void copy(void *d, const void *s, size_t n) { u8_ *a = d; const u8_ *b = s; while (n--) *a++ = *b++; }
void wipe(void *p, size_t n) { volatile u8_ *a = p; while (n--) *a++ = 0; }
int same_bytes(const void *a, const void *b, size_t n) {
    const u8_ *x = a, *y = b;
    u8_ d = 0;
    for (size_t i = 0; i < n; i++) d |= x[i] ^ y[i];
    return d == 0;
}
static u64_ ld64be(const u8_ *p) { u64_ v = 0; for (int i = 0; i < 8; i++) v = v << 8 | p[i]; return v; }
static void st64be(u8_ *p, u64_ v) { for (int i = 7; i >= 0; i--) { p[i] = (u8_)v; v >>= 8; } }
static u64_ ld64le(const u8_ *p) { u64_ v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | p[i]; return v; }
static void st64le(u8_ *p, u64_ v) { for (int i = 0; i < 8; i++) { p[i] = (u8_)v; v >>= 8; } }
static u32_ ld32le(const u8_ *p) { return (u32_)p[0] | (u32_)p[1] << 8 | (u32_)p[2] << 16 | (u32_)p[3] << 24; }
static void st32le(u8_ *p, u32_ v) { p[0] = (u8_)v; p[1] = (u8_)(v >> 8); p[2] = (u8_)(v >> 16); p[3] = (u8_)(v >> 24); }
static u64_ rotr64(u64_ x, int n) { return x >> n | x << (64 - n); }
static u32_ rotl32(u32_ x, int n) { return x << n | x >> (32 - n); }

// ================================================================ SHA-512 (FIPS 180-4)
static const u64_ K512[80] = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
    0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
    0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
    0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
    0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
    0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
    0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
    0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
    0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
    0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
    0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
    0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
    0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
    0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
    0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
    0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
    0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull };
static const u64_ IV512[8] = {
    0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
    0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull };

static void sha512_block(SHA512 *c, const u8_ *p) {
    u64_ w[80], s[8];
    for (int i = 0; i < 16; i++) w[i] = ld64be(p + i * 8);
    for (int i = 16; i < 80; i++) {
        u64_ s0 = rotr64(w[i - 15], 1) ^ rotr64(w[i - 15], 8) ^ w[i - 15] >> 7;
        u64_ s1 = rotr64(w[i - 2], 19) ^ rotr64(w[i - 2], 61) ^ w[i - 2] >> 6;
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    for (int i = 0; i < 8; i++) s[i] = c->h[i];
    for (int i = 0; i < 80; i++) {
        u64_ e = s[4], a = s[0];
        u64_ t1 = s[7] + (rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41)) + ((e & s[5]) ^ (~e & s[6])) + K512[i] + w[i];
        u64_ t2 = (rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39)) + ((a & s[1]) ^ (a & s[2]) ^ (s[1] & s[2]));
        s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + t1;
        s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) c->h[i] += s[i];
    wipe(w, sizeof w); wipe(s, sizeof s);
}
void sha512_init(SHA512 *c) { for (int i = 0; i < 8; i++) c->h[i] = IV512[i]; c->len = 0; }
void sha512_update(SHA512 *c, const void *data, size_t n) {
    const u8_ *p = data;
    while (n) {
        size_t used = c->len % 128, k = 128 - used < n ? 128 - used : n;
        copy(c->buf + used, p, k);
        c->len += k; p += k; n -= k;
        if (c->len % 128 == 0) sha512_block(c, c->buf);
    }
}
void sha512_final(SHA512 *c, u8_ out[64]) {
    u64_ bits = c->len * 8;
    size_t used = c->len % 128;
    c->buf[used++] = 0x80;
    if (used > 112) { while (used < 128) c->buf[used++] = 0; sha512_block(c, c->buf); used = 0; }
    while (used < 120) c->buf[used++] = 0;                 // (lengths over 2^64 bits: never)
    st64be(c->buf + 120, bits);
    sha512_block(c, c->buf);
    for (int i = 0; i < 8; i++) st64be(out + i * 8, c->h[i]);
    wipe(c, sizeof *c);
}
void sha512(const void *data, size_t n, u8_ out[64]) { SHA512 c; sha512_init(&c); sha512_update(&c, data, n); sha512_final(&c, out); }

// ================================================================ HMAC-SHA-512 (RFC 2104)
void hmac512_init(HMAC512 *c, const void *key, size_t klen) {
    u8_ k[128] = { 0 }, pad[128];
    if (klen > 128) sha512(key, klen, k); else copy(k, key, klen);
    for (int i = 0; i < 128; i++) pad[i] = k[i] ^ 0x36;
    sha512_init(&c->inner); sha512_update(&c->inner, pad, 128);
    for (int i = 0; i < 128; i++) pad[i] = k[i] ^ 0x5c;
    sha512_init(&c->outer); sha512_update(&c->outer, pad, 128);
    wipe(k, sizeof k); wipe(pad, sizeof pad);
}
void hmac512_update(HMAC512 *c, const void *data, size_t n) { sha512_update(&c->inner, data, n); }
void hmac512_final(HMAC512 *c, u8_ out[64]) {
    u8_ h[64];
    sha512_final(&c->inner, h);
    sha512_update(&c->outer, h, 64);
    sha512_final(&c->outer, out);
    wipe(h, sizeof h);
}

// ================================================================ BLAKE2b (RFC 7693)
static const u8_ SIGMA[12][16] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, { 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 },
    { 11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4 }, { 7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8 },
    { 9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13 }, { 2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9 },
    { 12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11 }, { 13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10 },
    { 6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5 }, { 10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0 },
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, { 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 } };
#define B2G(a, b, c, d, x, y) do { \
    v[a] = v[a] + v[b] + (x); v[d] = rotr64(v[d] ^ v[a], 32); v[c] = v[c] + v[d]; v[b] = rotr64(v[b] ^ v[c], 24); \
    v[a] = v[a] + v[b] + (y); v[d] = rotr64(v[d] ^ v[a], 16); v[c] = v[c] + v[d]; v[b] = rotr64(v[b] ^ v[c], 63); } while (0)
static void blake2b_compress(BLAKE2B *c, int last) {
    u64_ v[16], m[16];
    for (int i = 0; i < 16; i++) m[i] = ld64le(c->buf + i * 8);
    for (int i = 0; i < 8; i++) { v[i] = c->h[i]; v[i + 8] = IV512[i]; }
    v[12] ^= c->t;                                          // (messages under 2^64 bytes)
    if (last) v[14] = ~v[14];
    for (int r = 0; r < 12; r++) {
        const u8_ *s = SIGMA[r];
        B2G(0, 4, 8, 12, m[s[0]], m[s[1]]);  B2G(1, 5, 9, 13, m[s[2]], m[s[3]]);
        B2G(2, 6, 10, 14, m[s[4]], m[s[5]]); B2G(3, 7, 11, 15, m[s[6]], m[s[7]]);
        B2G(0, 5, 10, 15, m[s[8]], m[s[9]]); B2G(1, 6, 11, 12, m[s[10]], m[s[11]]);
        B2G(2, 7, 8, 13, m[s[12]], m[s[13]]); B2G(3, 4, 9, 14, m[s[14]], m[s[15]]);
    }
    for (int i = 0; i < 8; i++) c->h[i] ^= v[i] ^ v[i + 8];
}
void blake2b_init(BLAKE2B *c, size_t outlen) {
    for (int i = 0; i < 8; i++) c->h[i] = IV512[i];
    c->h[0] ^= 0x01010000ull ^ outlen;
    c->t = 0; c->n = 0; c->outlen = outlen;
}
void blake2b_update(BLAKE2B *c, const void *data, size_t n) {
    const u8_ *p = data;
    while (n) {
        if (c->n == 128) { c->t += 128; blake2b_compress(c, 0); c->n = 0; }   // only when more follows
        size_t k = 128 - c->n < n ? 128 - c->n : n;
        copy(c->buf + c->n, p, k);
        c->n += k; p += k; n -= k;
    }
}
void blake2b_final(BLAKE2B *c, u8_ *out) {
    c->t += c->n;
    for (size_t i = c->n; i < 128; i++) c->buf[i] = 0;
    blake2b_compress(c, 1);
    u8_ h[64];
    for (int i = 0; i < 8; i++) st64le(h + i * 8, c->h[i]);
    copy(out, h, c->outlen);
    wipe(h, sizeof h); wipe(c, sizeof *c);
}

// ================================================================ Argon2id (RFC 9106)
// Memory is a grid of 1 KiB blocks: lanes rows of q columns, in 4 slices. Each block is made
// from the one before it and one picked from earlier ones (by a secret-independent sequence in
// the first half of the first pass, by the data itself after that), with a compression
// function G built from BLAKE2b's rounds. Then it's done again, passes times.
typedef struct { u64_ v[128]; } BLOCK;

static u64_ fBlaMka(u64_ x, u64_ y) { return x + y + 2 * (u64_)(u32_)x * (u32_)y; }
#define AG(a, b, c, d) do { \
    a = fBlaMka(a, b); d = rotr64(d ^ a, 32); c = fBlaMka(c, d); b = rotr64(b ^ c, 24); \
    a = fBlaMka(a, b); d = rotr64(d ^ a, 16); c = fBlaMka(c, d); b = rotr64(b ^ c, 63); } while (0)
#define AROUND(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15) do { \
    AG(v0, v4, v8, v12); AG(v1, v5, v9, v13); AG(v2, v6, v10, v14); AG(v3, v7, v11, v15); \
    AG(v0, v5, v10, v15); AG(v1, v6, v11, v12); AG(v2, v7, v8, v13); AG(v3, v4, v9, v14); } while (0)

// next = G(prev, ref), or (from the second pass) G(prev, ref) ^ next
static void fill(const BLOCK *prev, const BLOCK *ref, BLOCK *next, int with_xor) {
    BLOCK r, t;
    for (int i = 0; i < 128; i++) r.v[i] = prev->v[i] ^ ref->v[i];
    t = r;
    if (with_xor) for (int i = 0; i < 128; i++) t.v[i] ^= next->v[i];
    u64_ *v = r.v;
    for (int i = 0; i < 8; i++)
        AROUND(v[16 * i], v[16 * i + 1], v[16 * i + 2], v[16 * i + 3], v[16 * i + 4], v[16 * i + 5], v[16 * i + 6], v[16 * i + 7],
               v[16 * i + 8], v[16 * i + 9], v[16 * i + 10], v[16 * i + 11], v[16 * i + 12], v[16 * i + 13], v[16 * i + 14], v[16 * i + 15]);
    for (int i = 0; i < 8; i++)
        AROUND(v[2 * i], v[2 * i + 1], v[2 * i + 16], v[2 * i + 17], v[2 * i + 32], v[2 * i + 33], v[2 * i + 48], v[2 * i + 49],
               v[2 * i + 64], v[2 * i + 65], v[2 * i + 80], v[2 * i + 81], v[2 * i + 96], v[2 * i + 97], v[2 * i + 112], v[2 * i + 113]);
    for (int i = 0; i < 128; i++) next->v[i] = t.v[i] ^ r.v[i];
}

// H': BLAKE2b stretched to any length (RFC 9106, 3.3)
static void hprime(u8_ *out, size_t outlen, const void *in, size_t inlen) {
    BLAKE2B c;
    u8_ len[4], v[64];
    st32le(len, (u32_)outlen);
    if (outlen <= 64) {
        blake2b_init(&c, outlen); blake2b_update(&c, len, 4); blake2b_update(&c, in, inlen); blake2b_final(&c, out);
        return;
    }
    blake2b_init(&c, 64); blake2b_update(&c, len, 4); blake2b_update(&c, in, inlen); blake2b_final(&c, v);
    copy(out, v, 32); out += 32; outlen -= 32;
    while (outlen > 64) {
        blake2b_init(&c, 64); blake2b_update(&c, v, 64); blake2b_final(&c, v);
        copy(out, v, 32); out += 32; outlen -= 32;
    }
    blake2b_init(&c, outlen); blake2b_update(&c, v, 64); blake2b_final(&c, out);
    wipe(v, sizeof v);
}

static void block_from(BLOCK *b, const u8_ *p) { for (int i = 0; i < 128; i++) b->v[i] = ld64le(p + i * 8); }
static void block_to(u8_ *p, const BLOCK *b) { for (int i = 0; i < 128; i++) st64le(p + i * 8, b->v[i]); }

void argon2id(const void *pass, size_t plen, const void *salt, size_t slen,
              const void *secret, size_t klen, const void *ad, size_t adlen,
              u32_ m_kib, u32_ passes, u32_ lanes, void *work, u8_ *out, size_t outlen) {
    BLOCK *mem = work;
    u32_ blocks = m_kib / (4 * lanes) * 4 * lanes, q = blocks / lanes, seg = q / 4;
    u8_ h0[72], le[4], bytes[1024];

    BLAKE2B c;                                  // H0: everything about this run, hashed
    blake2b_init(&c, 64);
    u32_ head[6] = { lanes, (u32_)outlen, m_kib, passes, 0x13, 2 };
    for (int i = 0; i < 6; i++) { st32le(le, head[i]); blake2b_update(&c, le, 4); }
    st32le(le, (u32_)plen); blake2b_update(&c, le, 4); blake2b_update(&c, pass, plen);
    st32le(le, (u32_)slen); blake2b_update(&c, le, 4); blake2b_update(&c, salt, slen);
    st32le(le, (u32_)klen); blake2b_update(&c, le, 4); if (klen) blake2b_update(&c, secret, klen);
    st32le(le, (u32_)adlen); blake2b_update(&c, le, 4); if (adlen) blake2b_update(&c, ad, adlen);
    blake2b_final(&c, h0);

    for (u32_ l = 0; l < lanes; l++)            // each lane's first two blocks
        for (u32_ k = 0; k < 2; k++) {
            st32le(h0 + 64, k); st32le(h0 + 68, l);
            hprime(bytes, 1024, h0, 72);
            block_from(&mem[l * q + k], bytes);
        }

    BLOCK zero, input, addr;
    for (u32_ pass_ = 0; pass_ < passes; pass_++)
        for (u32_ slice = 0; slice < 4; slice++)
            for (u32_ lane = 0; lane < lanes; lane++) {
                int independent = pass_ == 0 && slice < 2;
                if (independent) {
                    for (int i = 0; i < 128; i++) zero.v[i] = input.v[i] = 0;
                    input.v[0] = pass_; input.v[1] = lane; input.v[2] = slice;
                    input.v[3] = blocks; input.v[4] = passes; input.v[5] = 2;
                }
                u32_ start = 0;
                if (pass_ == 0 && slice == 0) {
                    start = 2;
                    if (independent) { input.v[6]++; fill(&zero, &input, &addr, 0); fill(&zero, &addr, &addr, 0); }
                }
                u32_ cur = lane * q + slice * seg + start;
                u32_ prev = cur % q == 0 ? cur + q - 1 : cur - 1;
                for (u32_ i = start; i < seg; i++, cur++, prev++) {
                    if (cur % q == 1) prev = cur - 1;
                    u64_ rnd;
                    if (independent) {
                        if (i % 128 == 0) { input.v[6]++; fill(&zero, &input, &addr, 0); fill(&zero, &addr, &addr, 0); }
                        rnd = addr.v[i % 128];
                    } else rnd = mem[prev].v[0];
                    u32_ ref_lane = (u32_)(rnd >> 32) % lanes;
                    if (pass_ == 0 && slice == 0) ref_lane = lane;
                    int same = ref_lane == lane;
                    u32_ area;                  // how many blocks it may pick from
                    if (pass_ == 0) {
                        if (slice == 0) area = i - 1;
                        else area = same ? slice * seg + i - 1 : slice * seg - (i == 0);
                    } else area = same ? q - seg + i - 1 : q - seg - (i == 0);
                    u64_ x = (u64_)(u32_)rnd;
                    x = x * x >> 32;
                    u32_ rel = area - 1 - (u32_)((u64_)area * x >> 32);
                    u32_ from = pass_ == 0 ? 0 : (slice == 3 ? 0 : (slice + 1) * seg);
                    u32_ ref = (from + rel) % q;
                    fill(&mem[prev], &mem[ref_lane * q + ref], &mem[cur], pass_ != 0);
                }
            }

    BLOCK last = mem[q - 1];                    // the last column, XORed, stretched to outlen
    for (u32_ l = 1; l < lanes; l++) for (int i = 0; i < 128; i++) last.v[i] ^= mem[l * q + q - 1].v[i];
    block_to(bytes, &last);
    hprime(out, outlen, bytes, 1024);
    wipe(bytes, sizeof bytes); wipe(h0, sizeof h0); wipe(&last, sizeof last);
    wipe(&addr, sizeof addr); wipe(&input, sizeof input);
    wipe(mem, (size_t)blocks * 1024);
}

// ================================================================ AES-256 (FIPS 197)
// The S-box is worked out from its definition (the inverse in GF(2^8), then an affine map)
// rather than typed in.
static u8_ sbox[256];
static u8_ xtime(u8_ x) { return (u8_)(x << 1 ^ (x >> 7) * 0x1b); }
static void make_sbox(void) {
    if (sbox[0]) return;                        // (sbox[0] is 0x63 once made)
    u8_ p = 1, q = 1;
    do {
        p = p ^ xtime(p);                       // p times 3: runs through every non-zero byte
        q ^= q << 1; q ^= q << 2; q ^= q << 4;  // q divided by 3: so q = 1/p
        if (q & 0x80) q ^= 0x09;
        u8_ x = q ^ (u8_)(q << 1 | q >> 7) ^ (u8_)(q << 2 | q >> 6) ^ (u8_)(q << 3 | q >> 5) ^ (u8_)(q << 4 | q >> 4);
        sbox[p] = x ^ 0x63;
    } while (p != 1);
    sbox[0] = 0x63;
}
void aes256_init(AES256 *c, const u8_ key[32]) {
    make_sbox();
    copy(c->rk, key, 32);
    u8_ rcon = 1;
    for (int i = 8; i < 60; i++) {
        u8_ t[4];
        copy(t, c->rk + (i - 1) * 4, 4);
        if (i % 8 == 0) {
            u8_ t0 = t[0];
            t[0] = sbox[t[1]] ^ rcon; t[1] = sbox[t[2]]; t[2] = sbox[t[3]]; t[3] = sbox[t0];
            rcon = xtime(rcon);
        } else if (i % 8 == 4) for (int j = 0; j < 4; j++) t[j] = sbox[t[j]];
        for (int j = 0; j < 4; j++) c->rk[i * 4 + j] = c->rk[(i - 8) * 4 + j] ^ t[j];
    }
}
void aes256_block(const AES256 *c, const u8_ in[16], u8_ out[16]) {
    u8_ s[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ c->rk[i];
    for (int round = 1; round <= 14; round++) {
        u8_ t[16];
        for (int i = 0; i < 16; i++) t[i] = sbox[s[(i + 4 * (i % 4)) % 16]];   // SubBytes, ShiftRows
        if (round < 14)
            for (int col = 0; col < 4; col++) {                            // MixColumns
                u8_ *a = t + col * 4, a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3], all = a0 ^ a1 ^ a2 ^ a3;
                a[0] ^= all ^ xtime(a0 ^ a1); a[1] ^= all ^ xtime(a1 ^ a2);
                a[2] ^= all ^ xtime(a2 ^ a3); a[3] ^= all ^ xtime(a3 ^ a0);
            }
        for (int i = 0; i < 16; i++) s[i] = t[i] ^ c->rk[round * 16 + i];
    }
    copy(out, s, 16);
    wipe(s, sizeof s);
}
void aes256_ctr(const u8_ key[32], const u8_ iv[16], u8_ *data, size_t n) {
    AES256 c;
    u8_ ctr[16], ks[16];
    aes256_init(&c, key);
    copy(ctr, iv, 16);
    for (size_t at = 0; at < n; at += 16) {
        aes256_block(&c, ctr, ks);
        for (size_t i = 0; i < 16 && at + i < n; i++) data[at + i] ^= ks[i];
        for (int i = 15; i >= 0 && ++ctr[i] == 0; i--) ;
    }
    wipe(&c, sizeof c); wipe(ks, sizeof ks);
}

// ================================================================ ChaCha20 (RFC 8439)
#define QR(a, b, c, d) do { \
    x[a] += x[b]; x[d] = rotl32(x[d] ^ x[a], 16); x[c] += x[d]; x[b] = rotl32(x[b] ^ x[c], 12); \
    x[a] += x[b]; x[d] = rotl32(x[d] ^ x[a], 8);  x[c] += x[d]; x[b] = rotl32(x[b] ^ x[c], 7); } while (0)
void chacha20(const u8_ key[32], const u8_ nonce[12], u32_ counter, u8_ *data, size_t n) {
    u32_ s[16], x[16];
    u8_ ks[64];
    s[0] = 0x61707865; s[1] = 0x3320646e; s[2] = 0x79622d32; s[3] = 0x6b206574;   // "expand 32-byte k"
    for (int i = 0; i < 8; i++) s[4 + i] = ld32le(key + i * 4);
    for (int i = 0; i < 3; i++) s[13 + i] = ld32le(nonce + i * 4);
    for (size_t at = 0; at < n; at += 64) {
        s[12] = counter++;
        for (int i = 0; i < 16; i++) x[i] = s[i];
        for (int i = 0; i < 10; i++) {
            QR(0, 4, 8, 12); QR(1, 5, 9, 13); QR(2, 6, 10, 14); QR(3, 7, 11, 15);
            QR(0, 5, 10, 15); QR(1, 6, 11, 12); QR(2, 7, 8, 13); QR(3, 4, 9, 14);
        }
        for (int i = 0; i < 16; i++) st32le(ks + i * 4, x[i] + s[i]);
        for (size_t i = 0; i < 64 && at + i < n; i++) data[at + i] ^= ks[i];
    }
    wipe(s, sizeof s); wipe(x, sizeof x); wipe(ks, sizeof ks);
}
