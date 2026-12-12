// chat: talk with an AI language model that runs on this computer's own CPU.
//
// The model is a GGUF file in /models (the file format llama.cpp uses), for example
// Qwen3-0.6B for testing or Qwen3-8B for real use. Everything is in this one file:
//
//   1. Reading the model file: its settings, its vocabulary, and where each weight table is
//   2. Weights: stored as 8-bit numbers in blocks of 32 (called Q8_0), and the math on them
//   3. The model: turns one token into scores for every possible next token
//   4. The tokenizer: text <-> token numbers
//   5. Sampling: picking the next token from those scores
//   6. Tools: the model can run commands and read and write files, if you allow it
//   7. The chat itself
//
// How a language model works, in short: text is cut into tokens (word pieces, about 150,000
// different ones). The model reads tokens one at a time and, after each one, gives every
// possible next token a score. We pick one of the likely ones, print it, feed it back in,
// and repeat. While reading, the model keeps notes about every token so far (the "KV cache")
// so it never has to re-read the conversation.
#include "../../lib.h"
#include "../../voice/settings.h"
#include "../../voice/voice.h"

// gpuchat (gpuchat.c) is this same program with the model run on the NVIDIA GPU instead: it
// defines GPU_CHAT and FORWARD, and the parts marked GPU_CHAT below change.
#if !defined(GPU_CHAT) && !defined(CHAT_DAEMON)      // (chatd builds this file too: src/bin/system/chatd.c)
ABOUT("[model] [-list] [-p prompt]", "chat with an AI that runs on the CPU; it can use files and commands")
#endif

typedef signed char i8;

// ================================================================ 1. the model file
// A GGUF file starts with settings (name = value), then a list of weight tables
// ("tensors": name, size, number format, where it is), then the numbers themselves.
static u8 *file, *file_end;         // the whole file, in memory
static u8 *at;                      // where we are while reading the start of it
// A model that was only half copied (or is damaged) must give an error, not crash: every
// read checks that it stays inside the file. Past the end, reads give 0 and short is set.
static int short_file;
static int room(u64 n) {
    if (short_file || n > (u64)(file_end - at)) { short_file = 1; at = file_end; return 0; }
    return 1;
}

typedef struct { const char *s; int len; } Str;     // the file's strings have no 0 at the end
static u32 rd32(void) { u32 v = 0; if (room(4)) { memcpy(&v, at, 4); at += 4; } return v; }
static u64 rd64(void) { u64 v = 0; if (room(8)) { memcpy(&v, at, 8); at += 8; } return v; }
static Str rdstr(void) {
    Str s; u64 n = rd64();
    s.s = (const char *)at; s.len = 0;
    if (n < (1u << 30) && room(n)) { s.len = (int)n; at += n; } else short_file = 1;
    return s;
}
static int is(Str s, const char *c) { return s.len == slen(c) && memeq(s.s, c, s.len); }
static int ends(Str s, const char *c) { int n = slen(c); return s.len >= n && memeq(s.s + s.len - n, c, n); }

enum { V_U8, V_I8, V_U16, V_I16, V_U32, V_I32, V_F32, V_BOOL, V_STR, V_ARRAY, V_U64, V_I64, V_F64 };
static double rdnum(u32 type) {
    static const u8 size[13] = { 1, 1, 2, 2, 4, 4, 4, 1, 0, 0, 8, 8, 8 };
    double v = 0;
    if (type > 12 || type == V_STR || type == V_ARRAY) { short_file = 1; return 0; }   // not a number
    if (!room(size[type])) return 0;
    switch (type) {
    case V_U8: case V_BOOL: v = *at; at += 1; break;
    case V_I8:  v = *(i8 *)at; at += 1; break;
    case V_U16: { u16 x; memcpy(&x, at, 2); v = x; at += 2; break; }
    case V_I16: { i16 x; memcpy(&x, at, 2); v = x; at += 2; break; }
    case V_U32: { u32 x; memcpy(&x, at, 4); v = x; at += 4; break; }
    case V_I32: { i32 x; memcpy(&x, at, 4); v = x; at += 4; break; }
    case V_F32: { float x; memcpy(&x, at, 4); v = x; at += 4; break; }
    case V_U64: { u64 x; memcpy(&x, at, 8); v = (double)x; at += 8; break; }
    case V_I64: { i64 x; memcpy(&x, at, 8); v = (double)x; at += 8; break; }
    case V_F64: memcpy(&v, at, 8); at += 8; break;
    }
    return v;
}
static void skip(u32 type) {
    if (type == V_STR) rdstr();
    else if (type == V_ARRAY) { u32 t = rd32(); u64 n = rd64(); for (u64 i = 0; i < n && !short_file; i++) skip(t); }
    else rdnum(type);
}

static struct {
    int dim;            // numbers that describe each token inside the model (1024 for 0.6B)
    int hidden;         // size of the feed-forward layer (3072)
    int layers;         // how many layers the token passes through (28)
    int heads;          // attention heads (16)
    int kv_heads;       // heads that keep notes in the KV cache (8; heads share them)
    int head_dim;       // numbers per head (128)
    int vocab;          // how many different tokens there are (151,936)
    int max_ctx;        // longest conversation the model was trained for, in tokens
    int eos;            // the "end of text" token
    double eps;         // tiny number that keeps the normalising step from dividing by 0
    double rope_base;   // sets how the model tells token positions apart
} cfg;
static Str model_name;
static u8 *vocab_at, *types_at;     // where the vocabulary lists start in the file

typedef struct { Str name; u32 type; u64 cols, rows, offset; } Tensor;
static Tensor *tensors;
static int ntensors;
static u8 *data;                    // where the numbers start
static u64 tensor_bytes(const Tensor *t);

static const char *CUT = "the model file is cut short or damaged (was it copied completely?)";
static const char *read_header(void) {      // returns what went wrong, or 0
    at = file;
    u64 ntypes = 0;
    if (file_end - file < 24 || !memeq(at, "GGUF", 4)) return "this is not a GGUF model file";
    at += 4;
    rd32();                                 // format version
    u64 nt = rd64(), nkv = rd64(), align = 32;
    Str arch = { "", 0 };
    cfg.eps = 1e-6; cfg.rope_base = 10000; cfg.eos = -1;
    for (u64 i = 0; i < nkv && !short_file; i++) {
        Str key = rdstr();
        u32 type = rd32();
        if (type == V_ARRAY) {
            u32 t = rd32(); u64 n = rd64();
            if (is(key, "tokenizer.ggml.tokens") && t == V_STR) { vocab_at = at; cfg.vocab = (int)n; }
            if (is(key, "tokenizer.ggml.token_type") && (t == V_I32 || t == V_U32)) { types_at = at; ntypes = n; }
            for (u64 j = 0; j < n && !short_file; j++) skip(t);
        } else if (type == V_STR) {
            Str v = rdstr();
            if (is(key, "general.architecture")) arch = v;
            if (is(key, "general.name")) model_name = v;
        } else {
            double v = rdnum(type);
            if (ends(key, ".embedding_length")) cfg.dim = (int)v;
            if (ends(key, ".feed_forward_length")) cfg.hidden = (int)v;
            if (ends(key, ".block_count")) cfg.layers = (int)v;
            if (ends(key, ".attention.head_count")) cfg.heads = (int)v;
            if (ends(key, ".attention.head_count_kv")) cfg.kv_heads = (int)v;
            if (ends(key, ".attention.key_length")) cfg.head_dim = (int)v;
            if (ends(key, ".context_length")) cfg.max_ctx = (int)v;
            if (ends(key, ".layer_norm_rms_epsilon")) cfg.eps = v;
            if (ends(key, ".rope.freq_base")) cfg.rope_base = v;
            if (is(key, "tokenizer.ggml.eos_token_id")) cfg.eos = (int)v;
            if (is(key, "general.alignment")) align = (u64)v;
        }
    }
    if (short_file) return CUT;
    if (!is(arch, "qwen3") && !is(arch, "qwen2")) return "only Qwen2 and Qwen3 models are supported";
    if (!vocab_at || !types_at || cfg.vocab < 256 || ntypes != (u64)cfg.vocab) return "the model has no vocabulary";
    if (cfg.eos >= cfg.vocab) cfg.eos = -1;
    if (cfg.dim <= 0 || cfg.dim % 32 || cfg.heads <= 0 || cfg.layers <= 0 || cfg.layers > 1000 || cfg.hidden <= 0 ||
        cfg.dim > 65536 || cfg.hidden > 262144)
        return "the model's settings are missing or don't make sense";
    if (!cfg.kv_heads) cfg.kv_heads = cfg.heads;
    if (!cfg.head_dim) cfg.head_dim = cfg.dim / cfg.heads;
    if (cfg.kv_heads <= 0 || cfg.heads % cfg.kv_heads || cfg.head_dim <= 0 || cfg.head_dim % 2 || cfg.head_dim > 1024)
        return "the model's settings are missing or don't make sense";
    if (nt > 100000 || align == 0 || align > 4096) return CUT;

    ntensors = (int)nt;
    tensors = malloc(nt * sizeof(Tensor));
    if (!tensors) return "not enough memory";
    for (int i = 0; i < ntensors && !short_file; i++) {
        Tensor *t = &tensors[i];
        t->name = rdstr();
        u32 dims = rd32();
        if (dims < 1 || dims > 4) { short_file = 1; break; }
        t->cols = rd64();
        t->rows = 1;
        for (u32 d = 1; d < dims; d++) t->rows *= rd64();
        t->type = rd32();
        t->offset = rd64();
    }
    if (short_file) return CUT;
    data = file + ((u64)(at - file) + align - 1) / align * align;
    if (data > file_end) return CUT;
    // Every weight table must be inside the file: a half-copied file ends early.
    u64 room_left = (u64)(file_end - data);
    for (int i = 0; i < ntensors; i++) {
        Tensor *t = &tensors[i];
        u64 n = tensor_bytes(t);
        if (t->cols > (1u << 30) || t->rows > (1u << 30) || t->offset > room_left || n > room_left - t->offset) {
            static char why[200];
            scpy(why, CUT); scat(why, ": the weight table ");
            int l = slen(why);
            for (int j = 0; j < t->name.len && j < 60; j++) why[l++] = t->name.s[j];
            why[l] = 0;
            scat(why, " goes past its end");
            return why;
        }
    }
    return 0;
}

static Tensor *find(const char *name) {
    for (int i = 0; i < ntensors; i++) if (is(tensors[i].name, name)) return &tensors[i];
    return 0;
}

// ================================================================ 2. weights
// Most weights are Q8_0: blocks of 32 numbers, each block stored as one scale (a 16-bit
// float) and 32 small whole numbers from -127 to 127. Weight = scale * small number.
// That is a quarter of the size of ordinary 32-bit floats, and almost as accurate.
// "Q4_K_M" models are about half that size again (so about twice as fast: reading the
// weights from memory is what takes the time), with two more formats, in blocks of 256:
//   Q4_K: 4-bit numbers 0..15, in 8 groups of 32, each group with its own scale and an
//         amount to take away (min): weight = d * scale * q - dmin * min. 144 bytes.
//   Q6_K: 6-bit numbers -32..31, in 16 groups of 16, each with a scale: weight = d * scale
//         * q. 210 bytes. (Used for the tables that matter most.)
enum { F32 = 0, F16 = 1, Q8_0 = 8, Q4_K = 12, Q6_K = 14 };  // the number formats we understand
typedef struct { const u8 *w; u32 type; int cols, rows; } Matrix;   // cols = numbers per row

static float f16[65536];                    // every 16-bit float, worked out once
static void init_f16(void) {
    for (int h = 0; h < 65536; h++) {
        int sign = h >> 15, exp = (h >> 10) & 31, man = h & 1023;
        double v = exp == 0 ? m_ldexp(man, -24)                         // very small numbers
                 : exp == 31 ? (man ? 0 : 1e308 * 10)                    // infinity
                 : m_ldexp(1024 + man, exp - 25);
        f16[h] = (float)(sign ? -v : v);
    }
}

static u64 type_bytes(u32 type, u64 cols) {        // one row; 0 for a format we don't know
    switch (type) {
    case F32: return cols * 4;
    case F16: return cols * 2;
    case Q8_0: return cols / 32 * 34;
    case Q4_K: return cols / 256 * 144;
    case Q6_K: return cols / 256 * 210;
    case 2: case 3: return cols / 32 * (type == 2 ? 18 : 20);      // (Q4_0, Q4_1: sizes only)
    case 6: case 7: return cols / 32 * (type == 6 ? 22 : 24);      // (Q5_0, Q5_1)
    case 10: case 11: case 13: return cols / 256 * (type == 10 ? 84 : type == 11 ? 110 : 176);  // (Q2_K, Q3_K, Q5_K)
    case 30: return cols * 2;                                       // (BF16)
    }
    return 0;
}
static u64 tensor_bytes(const Tensor *t) { return type_bytes(t->type, t->cols) * t->rows; }
static u64 row_bytes(const Matrix *m) { return type_bytes(m->type, (u64)m->cols); }
static float element(const Matrix *m, const u8 *row, int j) {          // F32 and F16 only
    if (m->type == F32) { float v; memcpy(&v, row + j * 4, 4); return v; }
    u16 h; memcpy(&h, row + j * 2, 2); return f16[h];
}

// Q4_K: group j's scale and min, 6 bits each, packed into 12 bytes for the 8 groups.
static void scale_min(int j, const u8 *q, int *sc, int *mn) {
    if (j < 4) { *sc = q[j] & 63; *mn = q[j + 4] & 63; }
    else { *sc = (q[j + 4] & 15) | (q[j - 4] >> 6) << 4; *mn = (q[j + 4] >> 4) | (q[j] >> 6) << 4; }
}
static float half(const u8 *p) { u16 h; memcpy(&h, p, 2); return f16[h]; }

// Copies one row out as ordinary floats (used to look up a token's starting numbers).
static void get_row(float *out, const Matrix *m, int r) {
    const u8 *row = m->w + (u64)r * row_bytes(m);
    if (m->type == Q4_K) {
        for (int b = 0; b < m->cols / 256; b++, out += 256) {
            const u8 *blk = row + b * 144, *qs = blk + 16;
            float d = half(blk), dmin = half(blk + 2);
            for (int c = 0; c < 4; c++) {
                int sc1, m1, sc2, m2;
                scale_min(2 * c, blk + 4, &sc1, &m1);
                scale_min(2 * c + 1, blk + 4, &sc2, &m2);
                for (int l = 0; l < 32; l++) {
                    out[64 * c + l] = d * sc1 * (qs[32 * c + l] & 15) - dmin * m1;
                    out[64 * c + 32 + l] = d * sc2 * (qs[32 * c + l] >> 4) - dmin * m2;
                }
            }
        }
        return;
    }
    if (m->type == Q6_K) {
        for (int b = 0; b < m->cols / 256; b++) {
            const u8 *blk = row + b * 210;
            float d = half(blk + 208);
            for (int h = 0; h < 2; h++, out += 128) {
                const u8 *ql = blk + 64 * h, *qh = blk + 128 + 32 * h;
                const i8 *sc = (const i8 *)(blk + 192 + 8 * h);
                for (int l = 0; l < 32; l++) {
                    int g = l / 16;
                    out[l]      = d * sc[g]     * (((ql[l] & 15)      | (qh[l] >> 0 & 3) << 4) - 32);
                    out[l + 32] = d * sc[g + 2] * (((ql[l + 32] & 15) | (qh[l] >> 2 & 3) << 4) - 32);
                    out[l + 64] = d * sc[g + 4] * (((ql[l] >> 4)      | (qh[l] >> 4 & 3) << 4) - 32);
                    out[l + 96] = d * sc[g + 6] * (((ql[l + 32] >> 4) | (qh[l] >> 6 & 3) << 4) - 32);
                }
            }
        }
        return;
    }
    if (m->type != Q8_0) { for (int j = 0; j < m->cols; j++) out[j] = element(m, row, j); return; }
    for (int b = 0; b < m->cols / 32; b++) {
        const u8 *blk = row + b * 34;
        u16 d; memcpy(&d, blk, 2);
        for (int j = 0; j < 32; j++) out[b * 32 + j] = f16[d] * (i8)blk[2 + j];
    }
}

// The model's main operation: out[r] = (row r of the matrix) . x, for every row, and for
// each of n tokens at once (reading a prompt). Each row is fetched from memory once and used
// for all n tokens: fetching the weights, not multiplying, is what takes the time.
// x is first turned into 8-bit blocks too, so the inner loop multiplies small whole
// numbers, which CPUs do very fast. The rows are shared out between all the CPU's cores.
#ifdef GPU_CHAT
enum { BATCH = 512 };                       // the most tokens read in one pass
#else
enum { BATCH = 16 };
#endif
static i8 *xq;                              // x as small whole numbers
static float *xs;                           // and the scale of each block of 32
static i16 *xsum;                           // and the sum of each 16 of them (for Q4_K, Q6_K)
static int cores = 1;

static int avx2;                            // the CPU's fast vector math is on

#ifdef __x86_64__
#include <immintrin.h>
// The same as the plain loop in dot_row, 32 numbers at a time with AVX2. The CPU only
// multiplies unsigned by signed bytes, so we move each weight's sign onto x first.
__attribute__((target("avx2,fma")))
static float dot_q8_avx2(const u8 *row, const i8 *q8, const float *s8, int blocks) {
    __m256 acc = _mm256_setzero_ps();
    __m256i ones = _mm256_set1_epi16(1);
    for (int b = 0; b < blocks; b++) {
        const u8 *blk = row + b * 34;
        u16 d; memcpy(&d, blk, 2);
        __m256i w = _mm256_loadu_si256((const __m256i *)(blk + 2));
        __m256i xv = _mm256_loadu_si256((const __m256i *)(q8 + b * 32));
        __m256i pairs = _mm256_maddubs_epi16(_mm256_sign_epi8(w, w), _mm256_sign_epi8(xv, w));
        __m256i sums = _mm256_madd_epi16(pairs, ones);              // 8 sums of 4 products
        acc = _mm256_fmadd_ps(_mm256_set1_ps(f16[d] * s8[b]), _mm256_cvtepi32_ps(sums), acc);
    }
    __m128 s = _mm_add_ps(_mm256_castps256_ps128(acc), _mm256_extractf128_ps(acc, 1));
    s = _mm_hadd_ps(s, s);
    s = _mm_hadd_ps(s, s);
    return _mm_cvtss_f32(s);
}
__attribute__((target("avx2,fma")))
static float hsum8(__m256 v) {
    __m128 s = _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
    s = _mm_hadd_ps(s, s);
    s = _mm_hadd_ps(s, s);
    return _mm_cvtss_f32(s);
}
// Q4_K: the 4-bit numbers are unsigned, so they multiply x's bytes directly. The mins are
// taken away at the end: dmin * min * (sum of x's numbers in the group).
__attribute__((target("avx2,fma")))
static float dot_q4k_avx2(const u8 *row, const i8 *q8, const float *s8, const i16 *sum, int blocks) {
    __m256 acc = _mm256_setzero_ps();
    __m256i ones = _mm256_set1_epi16(1), low = _mm256_set1_epi8(15);
    float mins = 0;
    for (int b = 0; b < blocks; b++, q8 += 256, s8 += 8, sum += 16) {
        const u8 *blk = row + b * 144, *qs = blk + 16;
        float d = half(blk), dmin = half(blk + 2);
        for (int c = 0; c < 4; c++) {
            int sc1, m1, sc2, m2;
            scale_min(2 * c, blk + 4, &sc1, &m1);
            scale_min(2 * c + 1, blk + 4, &sc2, &m2);
            __m256i raw = _mm256_loadu_si256((const __m256i *)(qs + 32 * c));
            __m256i lo = _mm256_and_si256(raw, low), hi = _mm256_and_si256(_mm256_srli_epi16(raw, 4), low);
            __m256i p1 = _mm256_madd_epi16(_mm256_maddubs_epi16(lo, _mm256_loadu_si256((const __m256i *)(q8 + 64 * c))), ones);
            __m256i p2 = _mm256_madd_epi16(_mm256_maddubs_epi16(hi, _mm256_loadu_si256((const __m256i *)(q8 + 64 * c + 32))), ones);
            acc = _mm256_fmadd_ps(_mm256_set1_ps(d * sc1 * s8[2 * c]), _mm256_cvtepi32_ps(p1), acc);
            acc = _mm256_fmadd_ps(_mm256_set1_ps(d * sc2 * s8[2 * c + 1]), _mm256_cvtepi32_ps(p2), acc);
            mins += dmin * (m1 * s8[2 * c] * (sum[4 * c] + sum[4 * c + 1]) + m2 * s8[2 * c + 1] * (sum[4 * c + 2] + sum[4 * c + 3]));
        }
    }
    return hsum8(acc) - mins;
}
// Q6_K: the 6-bit numbers are stored as 0..63 (unsigned, again); the 32 is taken away at
// the end. Each 32 numbers are two groups of 16 with their own scales: the low and high
// halves of the vector.
__attribute__((target("avx2,fma")))
static float dot_q6k_avx2(const u8 *row, const i8 *q8, const float *s8, const i16 *sum, int blocks) {
    __m256 acc = _mm256_setzero_ps();
    __m256i ones = _mm256_set1_epi16(1), low = _mm256_set1_epi8(15), two = _mm256_set1_epi8(0x30);
    float offset = 0;
    for (int b = 0; b < blocks; b++) {
        const u8 *blk = row + b * 210;
        float d = half(blk + 208);
        for (int h = 0; h < 2; h++, q8 += 128, s8 += 4, sum += 8) {
            const u8 *ql = blk + 64 * h, *qh = blk + 128 + 32 * h;
            const i8 *sc = (const i8 *)(blk + 192 + 8 * h);
            __m256i l0 = _mm256_loadu_si256((const __m256i *)ql), l1 = _mm256_loadu_si256((const __m256i *)(ql + 32));
            __m256i hb = _mm256_loadu_si256((const __m256i *)qh);
            __m256i q[4] = {
                _mm256_or_si256(_mm256_and_si256(l0, low), _mm256_and_si256(_mm256_slli_epi16(hb, 4), two)),
                _mm256_or_si256(_mm256_and_si256(l1, low), _mm256_and_si256(_mm256_slli_epi16(hb, 2), two)),
                _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi16(l0, 4), low), _mm256_and_si256(hb, two)),
                _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi16(l1, 4), low), _mm256_and_si256(_mm256_srli_epi16(hb, 2), two)) };
            for (int k = 0; k < 4; k++) {
                __m256i p = _mm256_madd_epi16(_mm256_maddubs_epi16(q[k], _mm256_loadu_si256((const __m256i *)(q8 + 32 * k))), ones);
                p = _mm256_mullo_epi32(p, _mm256_setr_epi32(sc[2 * k], sc[2 * k], sc[2 * k], sc[2 * k],
                                                            sc[2 * k + 1], sc[2 * k + 1], sc[2 * k + 1], sc[2 * k + 1]));
                acc = _mm256_fmadd_ps(_mm256_set1_ps(d * s8[k]), _mm256_cvtepi32_ps(p), acc);
                offset += d * s8[k] * 32 * (sc[2 * k] * sum[2 * k] + sc[2 * k + 1] * sum[2 * k + 1]);
            }
        }
    }
    return hsum8(acc) - offset;
}
#endif

// The same in plain C.
static float dot_q4k(const u8 *row, const i8 *q8, const float *s8, const i16 *sum, int blocks) {
    float total = 0;
    for (int b = 0; b < blocks; b++, q8 += 256, s8 += 8, sum += 16) {
        const u8 *blk = row + b * 144, *qs = blk + 16;
        float d = half(blk), dmin = half(blk + 2);
        for (int c = 0; c < 4; c++) {
            int sc1, m1, sc2, m2, s1 = 0, s2 = 0;
            scale_min(2 * c, blk + 4, &sc1, &m1);
            scale_min(2 * c + 1, blk + 4, &sc2, &m2);
            for (int l = 0; l < 32; l++) {
                s1 += (qs[32 * c + l] & 15) * q8[64 * c + l];
                s2 += (qs[32 * c + l] >> 4) * q8[64 * c + 32 + l];
            }
            total += s8[2 * c] * (d * sc1 * s1 - dmin * m1 * (sum[4 * c] + sum[4 * c + 1]));
            total += s8[2 * c + 1] * (d * sc2 * s2 - dmin * m2 * (sum[4 * c + 2] + sum[4 * c + 3]));
        }
    }
    return total;
}
static float dot_q6k(const u8 *row, const i8 *q8, const float *s8, const i16 *sum, int blocks) {
    float total = 0;
    for (int b = 0; b < blocks; b++) {
        const u8 *blk = row + b * 210;
        float d = half(blk + 208);
        for (int h = 0; h < 2; h++, q8 += 128, s8 += 4, sum += 8) {
            const u8 *ql = blk + 64 * h, *qh = blk + 128 + 32 * h;
            const i8 *sc = (const i8 *)(blk + 192 + 8 * h);
            int g[8] = { 0 };                   // each group of 16: sum of q * x
            for (int l = 0; l < 32; l++) {
                int k = l / 16;
                g[k]     += ((ql[l] & 15)      | (qh[l] >> 0 & 3) << 4) * q8[l];
                g[2 + k] += ((ql[l + 32] & 15) | (qh[l] >> 2 & 3) << 4) * q8[32 + l];
                g[4 + k] += ((ql[l] >> 4)      | (qh[l] >> 4 & 3) << 4) * q8[64 + l];
                g[6 + k] += ((ql[l + 32] >> 4) | (qh[l] >> 6 & 3) << 4) * q8[96 + l];
            }
            for (int k = 0; k < 8; k++) total += d * s8[k / 2] * sc[k] * (g[k] - 32 * sum[k]);
        }
    }
    return total;
}

static float dot_row(const Matrix *m, const u8 *row, const float *x, const i8 *q8, const float *s8, const i16 *s16) {
    float sum = 0;
#ifdef __x86_64__
    if (avx2 && m->type == Q8_0) return dot_q8_avx2(row, q8, s8, m->cols / 32);
    if (avx2 && m->type == Q4_K) return dot_q4k_avx2(row, q8, s8, s16, m->cols / 256);
    if (avx2 && m->type == Q6_K) return dot_q6k_avx2(row, q8, s8, s16, m->cols / 256);
#endif
    if (m->type == Q4_K) return dot_q4k(row, q8, s8, s16, m->cols / 256);
    if (m->type == Q6_K) return dot_q6k(row, q8, s8, s16, m->cols / 256);
    if (m->type != Q8_0) {
        for (int j = 0; j < m->cols; j++) sum += element(m, row, j) * x[j];
        return sum;
    }
    for (int b = 0; b < m->cols / 32; b++) {
        const u8 *blk = row + b * 34;
        const i8 *w = (const i8 *)(blk + 2), *xb = q8 + b * 32;
        int s = 0;
        for (int j = 0; j < 32; j++) s += w[j] * xb[j];
        u16 d; memcpy(&d, blk, 2);
        sum += s * f16[d] * s8[b];
    }
    return sum;
}

static struct { float *out; const Matrix *m; const float *x; int n, chunk; } mm;
static void matmul_part(int part, void *unused) {           // one core's share of the rows
    (void)unused;
    const Matrix *m = mm.m;
    int r = part * mm.chunk, end = r + mm.chunk;
    if (end > m->rows) end = m->rows;
    for (; r < end; r++) {
        const u8 *row = m->w + (u64)r * row_bytes(m);
        for (int t = 0; t < mm.n; t++)
            mm.out[(u64)t * m->rows + r] = dot_row(m, row, mm.x + (u64)t * m->cols, xq + (u64)t * m->cols,
                                                    xs + (u64)t * m->cols / 32, xsum + (u64)t * m->cols / 16);
    }
}

// out holds n lists of m->rows numbers; x holds n lists of m->cols numbers.
static void matmul(float *out, const Matrix *m, const float *x, int n) {
    if (m->type >= Q8_0) for (int b = 0; b < n * m->cols / 32; b++) {    // x into blocks
        float big = 0;
        for (int j = 0; j < 32; j++) { float a = x[b * 32 + j]; if (a < 0) a = -a; if (a > big) big = a; }
        float inv = big ? 127 / big : 0;
        xs[b] = big / 127;
        int s0 = 0, s1 = 0;
        for (int j = 0; j < 32; j++) {
            float v = x[b * 32 + j] * inv;
            i8 c = (i8)(v < 0 ? v - 0.5f : v + 0.5f);
            xq[b * 32 + j] = c;
            if (j < 16) s0 += c; else s1 += c;
        }
        xsum[b * 2] = (i16)s0; xsum[b * 2 + 1] = (i16)s1;
    }
    // About 4 shares per core, so a core that finishes early can take another.
    mm.out = out; mm.m = m; mm.x = x; mm.n = n;
    mm.chunk = m->rows / (cores * 4);
    if (mm.chunk < 16) mm.chunk = 16;
    parallel(matmul_part, (m->rows + mm.chunk - 1) / mm.chunk, 0);
}

// ================================================================ 3. the model
// Each layer does two things to the token's numbers:
//   attention:    look back at earlier tokens (through the KV cache) and mix in what matters
//   feed-forward: a big two-step calculation on the token on its own
// Each adds its result onto the token's numbers, so information flows straight through.
typedef struct {
    Matrix q, k, v, o;                      // attention
    Matrix gate, up, down;                  // feed-forward
    float *attn_norm, *ffn_norm;
    float *q_norm, *k_norm;                 // Qwen3 only
    float *q_bias, *k_bias, *v_bias;        // Qwen2 only
} Layer;
static Layer *layer;
static Matrix embed, output;                // token -> starting numbers, and numbers -> scores
static float *out_norm;
static const char *missing;                 // the name of a weight table we couldn't use

static char tname[80];
static const char *layer_name(int l, const char *what) {
    char num[12]; int n = 0;
    do { num[n++] = '0' + l % 10; l /= 10; } while (l);
    scpy(tname, "blk.");
    int k = 4;
    while (n) tname[k++] = num[--n];
    tname[k] = 0;
    scat(tname, "."); scat(tname, what);
    return tname;
}
static int matrix(Matrix *m, const char *name) {
    Tensor *t = find(name);
    if (!t || (t->type != F32 && t->type != F16 && t->type != Q8_0 && t->type != Q4_K && t->type != Q6_K) ||
        (t->type == Q8_0 && t->cols % 32) || (t->type >= Q4_K && t->cols % 256)) {
        missing = name; return 0;
    }
    m->w = data + t->offset; m->type = t->type; m->cols = (int)t->cols; m->rows = (int)t->rows;
    return 1;
}
static float *vector(const char *name) {    // a list of plain numbers; 0 if there is none
    Tensor *t = find(name);
    if (!t) return 0;
    if (t->type == F32) return (float *)(data + t->offset);
    if (t->type != F16) return 0;
    float *v = malloc(t->cols * sizeof(float));
    for (u64 i = 0; i < t->cols; i++) { u16 h; memcpy(&h, data + t->offset + i * 2, 2); v[i] = f16[h]; }
    return v;
}
static int find_weights(void) {
    if (!matrix(&embed, "token_embd.weight")) return 0;
    if (!find("output.weight")) output = embed;            // small models share this table
    else if (!matrix(&output, "output.weight")) return 0;
    if (!(out_norm = vector("output_norm.weight"))) { missing = "output_norm.weight"; return 0; }
    layer = malloc(cfg.layers * sizeof(Layer));
    for (int l = 0; l < cfg.layers; l++) {
        Layer *L = &layer[l];
        if (!matrix(&L->q, layer_name(l, "attn_q.weight")) || !matrix(&L->k, layer_name(l, "attn_k.weight")) ||
            !matrix(&L->v, layer_name(l, "attn_v.weight")) || !matrix(&L->o, layer_name(l, "attn_output.weight")) ||
            !matrix(&L->gate, layer_name(l, "ffn_gate.weight")) || !matrix(&L->up, layer_name(l, "ffn_up.weight")) ||
            !matrix(&L->down, layer_name(l, "ffn_down.weight"))) return 0;
        if (!(L->attn_norm = vector(layer_name(l, "attn_norm.weight"))) ||
            !(L->ffn_norm = vector(layer_name(l, "ffn_norm.weight")))) { missing = tname; return 0; }
        L->q_norm = vector(layer_name(l, "attn_q_norm.weight"));
        L->k_norm = vector(layer_name(l, "attn_k_norm.weight"));
        L->q_bias = vector(layer_name(l, "attn_q.bias"));
        L->k_bias = vector(layer_name(l, "attn_k.bias"));
        L->v_bias = vector(layer_name(l, "attn_v.bias"));
    }
    return 1;
}

static int ctx;                             // how many tokens the KV cache has room for
static float *kcache, *vcache;              // [layer][position][kv_heads * head_dim]
// Work space, with room for BATCH tokens each: x is the tokens' numbers as they pass
// through the layers; the others hold in-between results.
static float *x, *xb, *xb2, *q, *k, *v, *att, *hb, *hb2, *logits, *inv_freq, *rcos, *rsin;

static int make_buffers(void) {
    int kvd = cfg.kv_heads * cfg.head_dim, qd = cfg.heads * cfg.head_dim, hd = cfg.head_dim;
    int big = cfg.dim > cfg.hidden ? cfg.dim : cfg.hidden;
    if (qd > big) big = qd;
    u64 cache = (u64)cfg.layers * ctx * kvd * sizeof(float);
    kcache = alloc_big(cache);
    vcache = alloc_big(cache);
    x = malloc(BATCH * cfg.dim * 4); xb = malloc(BATCH * cfg.dim * 4); xb2 = malloc(BATCH * qd * 4);
    q = malloc(BATCH * qd * 4); k = malloc(BATCH * kvd * 4); v = malloc(BATCH * kvd * 4);
    hb = malloc(BATCH * cfg.hidden * 4); hb2 = malloc(BATCH * cfg.hidden * 4);
    att = alloc_big((u64)BATCH * cfg.heads * ctx * 4);
    logits = malloc((u64)cfg.vocab * 4);
    xq = malloc(BATCH * big); xs = malloc(BATCH * (big / 32) * 4); xsum = malloc(BATCH * (big / 16) * 2);
    inv_freq = malloc(hd * 2); rcos = malloc(BATCH * hd * 2); rsin = malloc(BATCH * hd * 2);
    if (!kcache || !vcache || !att || !logits || !xs || !xsum || !rsin) return 0;
    for (int i = 0; i < hd / 2; i++)
        inv_freq[i] = (float)(1 / m_pow(cfg.rope_base, 2.0 * i / hd));
    return 1;
}

// e^x, quickly, to float accuracy (about 1 part in a million): e^x = 2^i * e^y, where i is
// a whole number and y is small, so a short series gives e^y. The model needs this tens of
// thousands of times per token; math.c's m_exp is exact to double precision but slower.
static float fast_exp(float x) {
    if (x < -87) return 0;
    if (x > 88) x = 88;
    float t = x * 1.44269504f;                          // x / ln 2
    int i = (int)t - (t < 0);                           // round down
    float y = (t - i) * 0.69314718f;                    // 0 <= y < ln 2
    float p = 1 + y * (1 + y * (1.0f / 2 + y * (1.0f / 6 + y * (1.0f / 24 + y * (1.0f / 120 +
              y * (1.0f / 720 + y * (1.0f / 5040)))))));
    union { float f; u32 u; } two_i = { .u = (u32)(i + 127) << 23 };
    return p * two_i.f;
}

// Scales a list of numbers so their average square is 1, then by learned weights.
static void rmsnorm(float *out, const float *in, const float *w, int n) {
    double ss = 0;
    for (int i = 0; i < n; i++) ss += in[i] * in[i];
    float s = (float)(1 / m_sqrt(ss / n + cfg.eps));
    for (int i = 0; i < n; i++) out[i] = in[i] * s * w[i];
}
// Turns scores into chances that add up to 1.
static void softmax(float *a, int n) {
    float max = a[0], sum = 0;
    for (int i = 1; i < n; i++) if (a[i] > max) max = a[i];
    for (int i = 0; i < n; i++) { a[i] = fast_exp(a[i] - max); sum += a[i]; }
    for (int i = 0; i < n; i++) a[i] /= sum;
}
// Rotary position: turns pairs of numbers by an angle that depends on the token's position,
// so attention can tell how far apart two tokens are. t = which token of the batch.
static void rope(float *h, int t) {
    int half = cfg.head_dim / 2;
    const float *c = rcos + t * half, *s = rsin + t * half;
    for (int i = 0; i < half; i++) {
        float a = h[i], b = h[i + half];
        h[i] = a * c[i] - b * s[i];
        h[i + half] = a * s[i] + b * c[i];
    }
}

// Attention for one head of one token: score every earlier token's key against this head's
// question, turn the scores into shares, and mix the tokens' values in those shares.
// Each (token, head) pair has its own row of att, so they can be worked out on different cores.
static struct { int layer, pos; } now;      // pos = position of the batch's first token
static void attend(int item, void *unused) {
    (void)unused;
    int hd = cfg.head_dim, kvd = cfg.kv_heads * hd, qd = cfg.heads * hd;
    int t = item / cfg.heads, h = item % cfg.heads, kvh = h / (cfg.heads / cfg.kv_heads);
    int last = now.pos + t;                 // this token sees itself and every token before it
    const float *kc = kcache + (u64)now.layer * ctx * kvd, *vc = vcache + (u64)now.layer * ctx * kvd;
    float *qh = q + t * qd + h * hd, *out = xb2 + t * qd + h * hd, *a = att + (u64)item * ctx;
    float scale = (float)(1 / m_sqrt(hd));
    for (int p = 0; p <= last; p++) {
        const float *kp = kc + (u64)p * kvd + kvh * hd;
        float s = 0;
        for (int i = 0; i < hd; i++) s += qh[i] * kp[i];
        a[p] = s * scale;
    }
    softmax(a, last + 1);
    for (int i = 0; i < hd; i++) out[i] = 0;
    for (int p = 0; p <= last; p++) {
        const float *vp = vc + (u64)p * kvd + kvh * hd;
        float w = a[p];
        for (int i = 0; i < hd; i++) out[i] += w * vp[i];
    }
}

// gpuchat with a model too big for the GPU: the GPU runs the layers before cpu_from and
// leaves the tokens' numbers in x; forward then goes on from layer cpu_from.
static int cpu_from;

// Reads n tokens (n <= BATCH), the first at position pos. If want_scores, returns a score for
// every possible token to come after the last one.
static float *forward(const int *tokens, int n, int pos, int want_scores) {
    int dim = cfg.dim, hd = cfg.head_dim, kvd = cfg.kv_heads * hd, qd = cfg.heads * hd, hid = cfg.hidden;
    for (int t = 0; t < n; t++) {
        if (!cpu_from) get_row(x + t * dim, &embed, tokens[t]);
        for (int i = 0; i < hd / 2; i++) {
            double angle = (pos + t) * (double)inv_freq[i];
            rcos[t * hd / 2 + i] = (float)m_cos(angle);
            rsin[t * hd / 2 + i] = (float)m_sin(angle);
        }
    }

    for (int l = cpu_from; l < cfg.layers; l++) {
        Layer *L = &layer[l];
        // attention: every head asks a question (q); every earlier token offered a key (k)
        // and a value (v). Heads mix the values of the tokens whose keys match best.
        // (Heads come in groups that share one set of keys and values.)
        for (int t = 0; t < n; t++) rmsnorm(xb + t * dim, x + t * dim, L->attn_norm, dim);
        matmul(q, &L->q, xb, n);
        matmul(k, &L->k, xb, n);
        matmul(v, &L->v, xb, n);
        for (int t = 0; t < n; t++) {
            float *qt = q + t * qd, *kt = k + t * kvd, *vt = v + t * kvd;
            if (L->q_bias) for (int i = 0; i < qd; i++) qt[i] += L->q_bias[i];
            if (L->k_bias) for (int i = 0; i < kvd; i++) { kt[i] += L->k_bias[i]; vt[i] += L->v_bias[i]; }
            for (int h = 0; h < cfg.heads; h++) {
                if (L->q_norm) rmsnorm(qt + h * hd, qt + h * hd, L->q_norm, hd);
                rope(qt + h * hd, t);
            }
            for (int h = 0; h < cfg.kv_heads; h++) {
                if (L->k_norm) rmsnorm(kt + h * hd, kt + h * hd, L->k_norm, hd);
                rope(kt + h * hd, t);
            }
            memcpy(kcache + ((u64)l * ctx + pos + t) * kvd, kt, kvd * 4);    // keep the notes
            memcpy(vcache + ((u64)l * ctx + pos + t) * kvd, vt, kvd * 4);
        }
        now.layer = l; now.pos = pos;
        parallel(attend, n * cfg.heads, 0);
        matmul(xb, &L->o, xb2, n);
        for (int i = 0; i < n * dim; i++) x[i] += xb[i];

        // feed-forward: down( silu(gate(x)) * up(x) )
        for (int t = 0; t < n; t++) rmsnorm(xb + t * dim, x + t * dim, L->ffn_norm, dim);
        matmul(hb, &L->gate, xb, n);
        matmul(hb2, &L->up, xb, n);
        for (int i = 0; i < n * hid; i++) hb[i] = hb[i] / (1 + fast_exp(-hb[i])) * hb2[i];
        matmul(xb, &L->down, hb, n);
        for (int i = 0; i < n * dim; i++) x[i] += xb[i];
    }
    if (!want_scores) return 0;
    float *last = x + (n - 1) * dim;        // only the last token's next-token scores are needed
    rmsnorm(last, last, out_norm, dim);
    matmul(logits, &output, last, 1);
    return logits;
}

#ifndef FORWARD
#define FORWARD forward
#endif

// ================================================================ 4. the tokenizer
// Every token is a piece of text. To store any byte in printable form, GPT-2-style models
// write bytes as characters: letters stay as they are, a space becomes 'Ġ', a new line 'Ċ'.
// To cut text into tokens we start from single bytes and keep joining the neighbouring pair
// that makes the most common token (the one with the lowest number), until no pair is a token.
static Str *vocab;                          // each token's text, bytes written as characters
static u8 *vtype;                           // 1 = normal, 3 = control like <|im_end|>, 4 = like <think>
static int *specials, nspecials;            // tokens with names like <|im_start|>, matched by name
static int *table;                          // finds a token by its text
enum { TABLE = 1 << 20 };
static int byte_char[256], char_byte[512];  // byte -> the character that stands for it, and back
static int tok_im_start, tok_im_end, tok_think, tok_think_end;

static u32 hash(const char *s, int n) { u32 h = 2166136261u; while (n--) h = (h ^ (u8)*s++) * 16777619u; return h; }
static int lookup(const char *s, int n) {
    for (u32 i = hash(s, n) & (TABLE - 1); table[i] >= 0; i = (i + 1) & (TABLE - 1))
        if (vocab[table[i]].len == n && memeq(vocab[table[i]].s, s, n)) return table[i];
    return -1;
}
static int special(const char *name) {
    for (int i = 0; i < nspecials; i++) if (is(vocab[specials[i]], name)) return specials[i];
    return -1;
}

static void init_tokenizer(void) {
    vocab = alloc_big(cfg.vocab * sizeof(Str));
    vtype = alloc_big(cfg.vocab);
    specials = alloc_big(4096 * sizeof(int));
    table = alloc_big(TABLE * sizeof(int));
    memset(table, 0xff, TABLE * sizeof(int));
    at = vocab_at;
    for (int i = 0; i < cfg.vocab; i++) vocab[i] = rdstr();
    for (int i = 0; i < cfg.vocab; i++) {
        i32 t; memcpy(&t, types_at + i * 4, 4);
        vtype[i] = (u8)t;
        if (t == 1) {
            u32 h = hash(vocab[i].s, vocab[i].len) & (TABLE - 1);
            while (table[h] >= 0) h = (h + 1) & (TABLE - 1);
            table[h] = i;
        } else if ((t == 3 || t == 4) && nspecials < 4096) specials[nspecials++] = i;
    }
    for (int b = 0, n = 0; b < 256; b++) {
        int plain = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174;
        byte_char[b] = plain ? b : 256 + n++;
        char_byte[byte_char[b]] = b;
    }
    tok_im_start = special("<|im_start|>");
    tok_im_end = special("<|im_end|>");
    tok_think = special("<think>"); tok_think_end = special("</think>");
    if (cfg.eos < 0) cfg.eos = tok_im_end;
}

static int is_letter(int c) { return ((c | 32) >= 'a' && (c | 32) <= 'z') || c >= 0x80; }
static int is_digit(int c) { return c >= '0' && c <= '9'; }
static int is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 11 || c == 12; }
static int is_nl(int c) { return c == '\n' || c == '\r'; }

// Before joining pairs, text is cut into pieces that never share a token: words (with the
// space before them), single digits, runs of punctuation, runs of spaces.
static int piece(const u8 *s, int n) {
    if (s[0] == '\'' && n > 1) {                                // 's 't 're 've 'm 'll 'd
        int a = s[1] | 32, b = n > 2 ? s[2] | 32 : 0;
        if (a == 's' || a == 't' || a == 'm' || a == 'd') return 2;
        if ((a == 'r' && b == 'e') || (a == 'v' && b == 'e') || (a == 'l' && b == 'l')) return 3;
    }
    int i = (!is_letter(s[0]) && !is_digit(s[0]) && !is_nl(s[0]) && n > 1 && is_letter(s[1])) ? 1 : 0;
    if (is_letter(s[i])) { while (i < n && is_letter(s[i])) i++; return i; }      // " word"
    if (is_digit(s[0])) return 1;                                                  // "7"
    i = (s[0] == ' ' && n > 1 && !is_space(s[1]) && !is_digit(s[1])) ? 1 : 0;
    if (!is_space(s[i])) {                                                         // " ...!?"
        while (i < n && !is_space(s[i]) && !is_letter(s[i]) && !is_digit(s[i])) i++;
        while (i < n && is_nl(s[i])) i++;
        return i;
    }
    int end = 0, last_nl = -1;                                                     // spaces
    while (end < n && is_space(s[end])) { if (is_nl(s[end])) last_nl = end; end++; }
    if (last_nl >= 0) return last_nl + 1;
    if (end == n || end == 1) return end;
    return end - 1;                     // leave one space to go with the next word
}

static int bpe(const u8 *s, int len, int *out, int n, int max) {
    static char buf[600];
    static int start[256], size[256];
    int k = 0, b = 0;
    for (int i = 0; i < len; i++) {                             // each byte as its character
        int c = byte_char[s[i]];
        start[k] = b;
        if (c < 128) buf[b++] = (char)c;
        else { buf[b++] = (char)(0xC0 | c >> 6); buf[b++] = (char)(0x80 | (c & 63)); }
        size[k] = b - start[k];
        k++;
    }
    for (;;) {                                                  // join the best pair, again and again
        int best = -1, at_ = 0;
        for (int i = 0; i + 1 < k; i++) {
            int id = lookup(buf + start[i], size[i] + size[i + 1]);
            if (id >= 0 && (best < 0 || id < best)) { best = id; at_ = i; }
        }
        if (best < 0) break;
        size[at_] += size[at_ + 1];
        for (int i = at_ + 1; i + 1 < k; i++) { start[i] = start[i + 1]; size[i] = size[i + 1]; }
        k--;
    }
    for (int i = 0; i < k && n < max; i++) {
        int id = lookup(buf + start[i], size[i]);
        if (id >= 0) out[n++] = id;
    }
    return n;
}

// Text -> tokens. If specials, names like <|im_start|> become their own token.
static int encode(const char *text, int specials_ok, int *out, int max) {
    const u8 *s = (const u8 *)text;
    int len = slen(text), n = 0, i = 0;
    while (i < len && n < max) {
        int sp = -1, splen = 0;
        if (specials_ok && s[i] == '<')
            for (int j = 0; j < nspecials; j++) {
                Str t = vocab[specials[j]];
                if (t.len > splen && t.len <= len - i && memeq(s + i, t.s, t.len)) { sp = specials[j]; splen = t.len; }
            }
        if (sp >= 0) { out[n++] = sp; i += splen; continue; }
        int end = i + 1;                                        // up to the next special name
        while (end < len && !(specials_ok && s[end] == '<')) end++;
        while (i < end && n < max) {
            int p = piece(s + i, end - i);
            if (p > 256) p = 256;
            n = bpe(s + i, p, out, n, max);
            i += p;
        }
    }
    return n;
}

// Token -> the bytes of its text.
static int token_bytes(int id, u8 *out) {
    Str t = vocab[id];
    if (vtype[id] != 1) { memcpy(out, t.s, t.len); return t.len; }
    int n = 0;
    for (int i = 0; i < t.len;) {
        int c = (u8)t.s[i], cp;
        if (c < 0x80) { cp = c; i++; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < t.len) { cp = (c & 31) << 6 | (t.s[i + 1] & 63); i += 2; }
        else { i++; continue; }
        out[n++] = cp < 512 ? (u8)char_byte[cp] : '?';
    }
    return n;
}

// Prints UTF-8 text, which can arrive split between tokens.
static void show(const u8 *b, int n) {
    static u32 cp;
    static int need;
    for (int i = 0; i < n; i++) {
        int c = b[i];
        if (need) {
            cp = cp << 6 | (c & 63);
            if (--need == 0) putw(cp < 0x10000 ? (CHAR16)cp : '?');
        } else if (c < 0x80) {
            if (c == '\t') puts_("    ");
            else putch(c);
        } else if ((c & 0xE0) == 0xC0) { cp = c & 31; need = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 15; need = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 7; need = 3; }
    }
}

// Finds text inside a string; 0 if it isn't there.
static const char *find_text(const char *s, const char *what) {
    int n = slen(what);
    for (; *s; s++) {
        int i = 0;
        while (i < n && s[i] == what[i]) i++;
        if (i == n) return s;
    }
    return 0;
}

// ================================================================ 5. sampling
// Picking the top-scoring token every time makes a model repeat itself. Instead we take the
// 20 best, turn their scores into chances (temperature: lower = safer), drop the unlikely
// tail (top_p), and pick one at random by those chances.
static double temperature = 0.7, top_p = 0.8;
static u64 seed = 1;
static double rnd(void) {
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    return (seed >> 11) * (1.0 / 9007199254740992.0);
}
static int sample(const float *scores) {
    enum { TOP = 20 };
    int id[TOP], n = 0;
    for (int i = 0; i < cfg.vocab; i++) {                       // keep the 20 best, in order
        if (n == TOP && scores[i] <= scores[id[TOP - 1]]) continue;
        int j = n < TOP ? n++ : TOP - 1;
        while (j > 0 && scores[id[j - 1]] < scores[i]) { id[j] = id[j - 1]; j--; }
        id[j] = i;
    }
    if (temperature <= 0) return id[0];
    double p[TOP], sum = 0;
    for (int i = 0; i < n; i++) { p[i] = m_exp((scores[id[i]] - scores[id[0]]) / temperature); sum += p[i]; }
    double kept = 0;
    int m = 0;
    while (m < n && kept < top_p * sum) kept += p[m++];
    double r = rnd() * kept;
    for (int i = 0; i < m; i++) { r -= p[i]; if (r <= 0) return id[i]; }
    return id[0];
}

// ================================================================ 6. tools
// The model asks for a tool by writing <tool_call>{"name": ..., "arguments": {...}}</tool_call>.
// We do what it asks (after you say yes), and give it the result to read.
static int allow_all;
static char content[65536];                 // a file the model wants to write

// Asks you whether the model may do something. y = yes, n = no, a = yes from now on.
static int allowed(void) {
    if (allow_all) return 1;
    con_attr(0x0e);
    print("  allow? (y)es / (n)o / (a)lways: ");
    con_attr(0x07);
    for (;;) {
        int c = getkey() | 32;
        if (c == 'y' || c == 'n' || c == 'a') { print("%c\n", c); allow_all = c == 'a'; return c != 'n'; }
    }
}

// Finds "key": "text" in the model's request and copies the text out, undoing \n \" \\.
static int json_get(const char *j, const char *key, char *out, int max) {
    int kl = slen(key);
    for (const char *p = j; *p; p++) {
        if (*p != '"') continue;
        int i = 0;
        while (i < kl && p[1 + i] == key[i]) i++;
        if (i < kl || p[1 + kl] != '"') continue;
        const char *s = p + kl + 2;
        while (is_space(*s)) s++;
        if (*s++ != ':') continue;
        while (is_space(*s)) s++;
        if (*s++ != '"') continue;
        int n = 0;
        while (*s && *s != '"') {
            int c = (u8)*s++;
            if (c == '\\' && *s) {
                c = (u8)*s++;
                if (c == 'n') c = '\n';
                else if (c == 't') c = '\t';
                else if (c == 'r') c = '\r';
                else if (c == 'u') {                            // é: a character by number
                    c = 0;
                    for (int h = 0; h < 4 && *s; h++, s++)
                        c = c * 16 + (*s <= '9' ? *s - '0' : (*s | 32) - 'a' + 10);
                    if (c >= 0x80 && n + 3 < max) {
                        if (c >= 0x800) { out[n++] = (char)(0xE0 | c >> 12); out[n++] = (char)(0x80 | ((c >> 6) & 63)); }
                        else out[n++] = (char)(0xC0 | c >> 6);
                        c = 0x80 | (c & 63);
                    }
                }
            }
            if (n < max - 1) out[n++] = (char)c;
        }
        out[n] = 0;
        return 1;
    }
    return 0;
}

static void show_cwd(char *out) {
    scpy(out, "/");
    int n = 1;
    for (int i = 1; cwd[0] && cwd[i]; i++) out[n++] = cwd[i] == '\\' ? '/' : cwd[i];
    out[n] = 0;
}

// Programs the AI mustn't run: they need a person at the keyboard (the games too).
static int needs_person(const char *name) {
    static const char *const no[] = { "texty", "basic", "chat", "gpuchat", "diary", "bible", "screen" };
    name = real_name(name);
    for (unsigned i = 0; i < sizeof no / sizeof *no; i++) if (seq(name, no[i])) return 1;
    char path[160];
    return find_program(name, path) && memeq(path, "/bin/games/", 11);
}
static void tool_run(const char *command, char *out, int max) {
    char name[70], *a;
    int i = 0;
    while (command[i] == ' ') command++;
    while (command[i] && command[i] != ' ' && i < 69) { name[i] = command[i]; i++; }
    name[i] = 0;
    a = (char *)command + i;
    while (*a == ' ') a++;
    con_attr(0x0b); print("  > %s\n", command); con_attr(0x07);

    if (seq(name, "cd")) {                                      // cd is part of the shell, so do it here
        char n[400], here[400];
        if (!a[0] || seq(a, "~")) scpy(cwd, "\\home");
        else if (kind(a) != 2) { scpy(out, "cd: no such directory"); return; }
        else { full_path(a, n); scpy(cwd, n); }
        show_cwd(here);
        scpy(out, "the current directory is now "); scat(out, here);
        return;
    }
    if (needs_person(name)) {
        scpy(out, "that program needs a person at the keyboard; use read_file and write_file instead");
        return;
    }
    if (!allowed()) { scpy(out, "the user did not allow this command"); return; }
    con_attr(0x08);
    if (!run_program(name, a, out, max)) {
        scpy(out, "unknown command: "); scat(out, name);
    } else if (!out[0]) scpy(out, "(done, no output)");
    con_attr(0x07);
}

static void tool_read(const char *path, char *out, int max) {
    UINTN len = 0;
    con_attr(0x0b); print("  > read %s\n", path); con_attr(0x07);
    char *t = read_file(path, &len);
    if (!t) { scpy(out, "cannot read that file (it may not exist; use ls to see what is there)"); return; }
    if ((int)len > max - 60) { len = max - 60; t[len] = 0; scpy(out, t); scat(out, "\n... (the rest of the file is cut off)"); }
    else scpy(out, t);
    free(t);
}

static int lines_in(const char *s) { int n = 0; for (; *s; s++) n += *s == '\n'; return n; }
static void tool_write(const char *path, const char *text, char *out) {
    con_attr(0x0b); print("  > write %s (%d bytes)\n", path, slen(text)); con_attr(0x07);
    if (!allowed()) { scpy(out, "the user did not allow writing this file"); return; }
    int ok = !is_protected(path) && write_file(path, text, slen(text));
    scpy(out, ok ? "saved" : "could not save the file (/EFI is protected, and the folder must exist)");
}

// Saves a BASIC program and runs it (basic -run: it stops by itself after 20 seconds), so
// the model can see what it printed or which line has an error, and fix it.
static void tool_basic(const char *path, const char *program, char *out, int max) {
    int n = slen(program), lines = lines_in(program) + (n && program[n - 1] != '\n');
    con_attr(0x0b); print("  > run BASIC program %s (%d lines)\n", path, lines); con_attr(0x07);
    if (!allowed()) { scpy(out, "the user did not allow running this program"); return; }
    if (is_protected(path) || !write_file(path, program, slen(program))) { scpy(out, "could not save the program (the folder must exist)"); return; }
    char a[420] = "-run ";
    scat(a, path);
    con_attr(0x08);
    if (!run_program("basic", a, out, max)) scpy(out, "BASIC isn't on this stick (/bin/basic.efi)");
    else if (!out[0]) scpy(out, "(it ran and printed nothing)");
    con_attr(0x07);
}

// Saves a C program and runs it with tcc (compiled in memory; stopped after 20 seconds; the
// keyboard reads as empty), so the model sees what it printed or the compiler's errors.
static void tool_c(const char *path, const char *program, char *out, int max) {
    int n = slen(program), lines = lines_in(program) + (n && program[n - 1] != '\n');
    con_attr(0x0b); print("  > run C program %s (%d lines)\n", path, lines); con_attr(0x07);
    if (!allowed()) { scpy(out, "the user did not allow running this program"); return; }
    if (is_protected(path) || !write_file(path, program, n)) { scpy(out, "could not save the program (the folder must exist)"); return; }
    char a[420] = "-t 20 ";
    scat(a, path);
    con_attr(0x08);
    if (!run_piped("tcc", a, "", 0, out, max)) scpy(out, "the C compiler isn't on this stick (/bin/tcc/tcc.efi)");
    else if (!out[0]) scpy(out, "(it compiled, ran and printed nothing)");
    con_attr(0x07);
}

static void run_tool(const char *call, char *out, int max) {
    char name[64], s[400];
    if (!json_get(call, "name", name, sizeof name)) { scpy(out, "could not read the tool call"); return; }
    if (seq(name, "run_basic")) {
        if (!json_get(call, "program", content, sizeof content)) { scpy(out, "run_basic needs the program"); return; }
        if (!json_get(call, "path", s, sizeof s) || !s[0]) scpy(s, "/home/program.bas");
        tool_basic(s, content, out, max);
    } else if (seq(name, "run_c")) {
        if (!json_get(call, "program", content, sizeof content)) { scpy(out, "run_c needs the program"); return; }
        if (!json_get(call, "path", s, sizeof s) || !s[0]) scpy(s, "/home/program.c");
        tool_c(s, content, out, max);
    } else if (seq(name, "run_command") && json_get(call, "command", s, sizeof s)) tool_run(s, out, max);
    else if (seq(name, "read_file") && json_get(call, "path", s, sizeof s)) tool_read(s, out, max);
    else if (seq(name, "write_file") && json_get(call, "path", s, sizeof s)) {
        if (!json_get(call, "content", content, sizeof content)) content[0] = 0;
        tool_write(s, content, out);
    } else if (valid_name(name) && slen(name) < 60) {
        // Small models sometimes call a command as if it were a tool, like {"name": "ls",
        // "arguments": {"path": "/home"}}. Run it as that command, with what it gave.
        char cmd[480];
        scpy(cmd, name);
        if (json_get(call, "path", s, sizeof s) || json_get(call, "command", s, sizeof s) ||
            json_get(call, "args", s, sizeof s))
            if (s[0] && !seq(s, name)) { scat(cmd, " "); scat(cmd, s); }
        tool_run(cmd, out, max);
    } else { scpy(out, "unknown tool: "); scat(out, name); scat(out, ". Use run_command, read_file, write_file, run_basic or run_c."); }
}

// A tool call is {"name": ..., "arguments": ...}. Models are meant to put it inside
// <tool_call> tags, but small ones get the tags wrong, so we look for the call itself.
static const char *next_call(const char *p) {
    while ((p = find_text(p, "\"name\""))) {
        const char *a = find_text(p, "\"arguments\"");
        if (a && a - p < 200) return p;
        p += 6;
    }
    return 0;
}

// ================================================================ 7. the chat
static int pos;                             // how many tokens the model has read
static int toks[16384];
static float *scores;                       // scores for the next token, after the last one read
static int full;                            // the KV cache is full

static int *hist;                           // every token read so far (hist[p]: the token at p)
static int kept;                            // the instructions: tokens never forgotten
static int forgot;                          // the oldest part was forgotten (to say so)

// When the conversation is about to fill the KV cache, the oldest turns are forgotten
// (the instructions stay): about half of the room is freed, cutting where a turn starts.
// The KV cache holds each token's key turned by its position (rope), so the kept tokens'
// keys are moved down and turned back by the distance; values just move. On the GPU
// (gpuchat), whose cache is llm.asm's, the kept tokens are read again instead (fast there).
static int make_room(int need) {
    if (pos + need <= ctx) return 1;
    int allowed = (ctx - kept) / 2;             // tokens to keep, besides the instructions
    if (allowed > ctx - kept - need) allowed = ctx - kept - need;
    if (allowed < 0 || kept == 0) return 0;     // a message longer than the whole cache
    int from = pos - allowed;
    if (from < kept) from = kept;
    int c = from;
    while (c < pos && hist[c] != tok_im_start) c++;
    if (c == pos) c = from;                     // one turn longer than that: cut inside it
    int d = c - kept, n = pos - c;
    if (d <= 0) return 0;
#ifdef GPU_CHAT
    memcpy(hist + kept, hist + c, (u64)n * 4);
    pos = kept;
    for (int i = 0; i < n; ) {
        int k = n - i < BATCH ? n - i : BATCH;
        scores = FORWARD(hist + kept + i, k, pos, i + k == n);
        pos += k; i += k;
    }
#else
    int hd = cfg.head_dim, kvd = cfg.kv_heads * hd, half_ = hd / 2;
    static float rc[512], rs[512];
    for (int i = 0; i < half_; i++) {
        double a = d * (double)inv_freq[i];
        rc[i] = (float)m_cos(a); rs[i] = (float)m_sin(a);
    }
    for (int l = cpu_from; l < cfg.layers; l++)
        for (int p = c; p < pos; p++) {
            float *ks = kcache + ((u64)l * ctx + p) * kvd, *kd = kcache + ((u64)l * ctx + p - d) * kvd;
            for (int h = 0; h < cfg.kv_heads; h++)
                for (int i = 0; i < half_; i++) {
                    float a = ks[h * hd + i], b = ks[h * hd + i + half_];
                    kd[h * hd + i] = a * rc[i] + b * rs[i];
                    kd[h * hd + i + half_] = b * rc[i] - a * rs[i];
                }
            memcpy(vcache + ((u64)l * ctx + p - d) * kvd, vcache + ((u64)l * ctx + p) * kvd, kvd * 4);
        }
    memcpy(hist + kept, hist + c, (u64)n * 4);
    pos -= d;
#endif
    forgot = 1;
    return 1;
}

static void step(int tok, int want) {
    if (!make_room(1)) { full = 1; return; }
    hist[pos] = tok;
    scores = FORWARD(&tok, 1, pos++, want);
}
static void print_rate(const char *what, int count, u64 us) {
#ifdef CHAT_DAEMON
    (void)what; (void)count; (void)us; return;          // (chatd: just the answer)
#endif
    int tenths = us ? (int)((u64)count * 10000000 / us) : 0;
    con_attr(0x08); print("  [%s %d tokens, %d.%d per second]\n", what, count, tenths / 10, tenths % 10); con_attr(0x07);
}

// Reads text into the model, up to BATCH tokens at a time.
static void feed(const char *text, int specials_ok, int show_progress) {
    int n = encode(text, specials_ok, toks, sizeof toks / sizeof *toks);
    u64 t0 = time_us();
    cores_start();
    for (int i = 0; i < n && !full; ) {
        int count = n - i < BATCH ? n - i : BATCH;
        if (!make_room(count)) { full = 1; break; }
        memcpy(hist + pos, toks + i, (u64)count * 4);
        scores = FORWARD(toks + i, count, pos, i + count == n);
        pos += count;
        i += count;
        if (show_progress) {
            con_attr(0x08); print("\r  reading the instructions: %d of %d tokens ", i, n); con_attr(0x07);
        }
    }
    cores_stop();
    if (show_progress) {
        print("\r                                                      \r");
        print_rate("read", n, time_us() - t0);
    }
}

static int thinking;                        // let the model think before it answers (slower, smarter)
static char reply[32768];
static int spoken_replies;
static char speech_voice[32];
static void speak_reply(void) {
    if (!reply[0]) { print("No reply to speak yet.\n"); return; }
    // A child image keeps speech allocations separate from the live LLM cache.
    char options[80]="";
    if (speech_voice[0]) { scpy(options,"-voice "); scat(options,speech_voice); scat(options," "); }
    scat(options,"-stdin");
    if (!run_piped("say", options, reply, slen(reply), 0, 0))
        print("chat: install say to enable spoken replies (help say).\n");
}


// Spoken replies, as they're written: with the voice kept loaded (voiced), each sentence of what
// appears on the screen is spoken while the next one is written. Without it, the whole reply is
// spoken at the end (speak_reply).
static VOICE_SERVICE *vs;                       // speaking as it's written (this turn), or 0
static char said_text[4096], said_voice[32];
static int said_n, streamed;
static void stream_start(void) {
    VOICE_SERVICE *v = config_table(&VOICE_SERVICE_ID);
    vs = 0; said_n = 0;
    if (!spoken_replies || thinking || !v || v->magic != VOICE_SERVICE_MAGIC || v->state(0) <= 0) return;
    vs = v;
    if (speech_voice[0]) scpy(said_voice, speech_voice); else voice_default(said_voice);
}
static void stream_add(const char *s, int n) {
    for (int i = 0; i < n && said_n < (int)sizeof said_text - 1; i++) said_text[said_n++] = s[i];
}
static void stream_speak(int all) {             // the finished sentences (all: everything left)
    if (!vs || !said_n) return;
    int cut = all ? said_n : 0;
    for (int i = 0; !all && i + 1 < said_n; i++) {
        char c = said_text[i], next = said_text[i + 1];
        int end = ((c == '.' || c == '!' || c == '?' || c == ':' || c == ';') && (next == ' ' || next == '\n')) || c == '\n';
        if (!streamed && c == ',' && next == ' ' && i >= 20) end = 1;   // the first piece: a comma will do
        if (end) cut = i + 1;
    }
    int k = 0;
    while (k < cut && (said_text[k] == ' ' || said_text[k] == '\n')) k++;
    if (k == cut) { if (all) said_n = 0; return; }
    char piece[4096];
    memcpy(piece, said_text + k, (u64)(cut - k)); piece[cut - k] = 0;
    memmove(said_text, said_text + cut, (u64)(said_n - cut)); said_n -= cut;
    cores_stop();                               // (the voice uses every core too)
    if (!vs->part(piece, said_voice)) vs = 0;   // Esc, or it failed: no more this turn
    cores_start();
    streamed = 1;
}

// Shows the part of the reply that is new since last time, except tool calls: those are kept
// off the screen (we show what they do instead). Text that might be the start of a
// "<tool_call>" tag waits until we know.
static int shown, in_call, started;
static void show_reply(int len, int done) {
    while (shown < len) {
        const char *f = find_text(reply + shown, in_call ? "</tool" : "<tool");
        if (in_call) {                                  // skip to the end of the closing tag
            const char *e = f ? find_text(f, ">") : 0;
            if (!e) return;
            shown = (int)(e - reply) + 1; in_call = 0;
            continue;
        }
        int upto = f ? (int)(f - reply) : len;
        if (!f && !done)                    // hold back a '<' near the end: it may start a tag
            for (int i = len - 1; i >= shown && i > len - 6; i--) if (reply[i] == '<') { upto = i; break; }
        if (!started) while (shown < upto && (reply[shown] == '\n' || reply[shown] == ' ')) shown++;
        if (shown < upto) started = 1;
        show((const u8 *)reply + shown, upto - shown);
        if (vs) stream_add(reply + shown, upto - shown);
        shown = upto;
        if (!f) return;
        shown += 5; in_call = 1;
    }
}

// Lets the model write until it says it is done. Its words appear as they come, and its
// thinking is shown dim.
static void generate(void) {
    int len = 0, count = 0;
    u64 t0 = time_us();
    static u8 b[256];
    reply[0] = 0;
    shown = in_call = started = 0;
    cores_start();
    while (!full) {
        int key = pollkey();
        if (key == CTRL('c') || key == K_ESC) { con_attr(0x0c); print(" [stopped]"); break; }
        int t = sample(scores);
        if (t == tok_im_end || t == cfg.eos) break;
        int n = token_bytes(t, b);
        if (t == tok_think || t == tok_think_end) {
            show_reply(len, 1);
            con_attr(t == tok_think ? 0x08 : 0x07);
        }
        if (len + n < (int)sizeof reply - 1) { memcpy(reply + len, b, n); reply[len += n] = 0; }
        if (t == tok_think || t == tok_think_end) shown = len;
        else show_reply(len, 0);
        if (vs) { stream_speak(0); if (vs) vs->pump(); }
        count++;
        step(t, 1);
    }
    cores_stop();
    show_reply(len, 1);
    if (vs) { cores_start(); stream_speak(1); cores_stop(); }
    con_attr(0x07);
    if (con_col() != 0) putch('\n');
    if (full) { con_attr(0x0c); print("  [the conversation is full: type /reset to start again]\n"); con_attr(0x07); }
    if (forgot) { con_attr(0x08); print("  [the conversation got long: its oldest part was forgotten to make room]\n"); con_attr(0x07); forgot = 0; }
    print_rate("wrote", count, time_us() - t0);
    step(tok_im_end, 0);                    // close the model's turn
    feed("\n", 0, 0);
}

static const char *NO_THINK = "<think>\n\n</think>\n\n";

// One message from you, then as many rounds of tool use as the model needs.
static void turn(const char *text) {
    static char out[8192];
    feed("<|im_start|>user\n", 1, 0);
    feed(text, 0, 0);
    feed("<|im_end|>\n<|im_start|>assistant\n", 1, 0);
    if (!thinking) feed(NO_THINK, 1, 0);
    streamed = 0;
    stream_start();
    for (int round = 0; round < 10 && !full; round++) {
        generate();
        const char *c = reply;
        int calls = 0;
        while ((c = next_call(c))) {
            if (!calls++) feed("<|im_start|>user", 1, 0);
            run_tool(c, out, sizeof out);
            const char *e = find_text(c, "</tool");
            c = e ? e : c + 6;
            feed("\n<tool_response>\n", 1, 0);
            feed(out, 0, 0);
            feed("\n</tool_response>", 1, 0);
        }
        if (!calls) {
            if (streamed) { VOICE_SERVICE *v = config_table(&VOICE_SERVICE_ID); if (v) v->wait(); }   // the rest of it
            else if (spoken_replies && !vs) speak_reply();
            break;
        }
        feed("<|im_end|>\n<|im_start|>assistant\n", 1, 0);
        if (!thinking) feed(NO_THINK, 1, 0);
    }
}

// What the model is told before you say anything. The tool descriptions follow the exact
// format Qwen models were trained on.
static char instructions[12288];
// -paddy: answering "hey paddy" (the shell runs chat -paddy -say -p "what was said"). The answer
// is spoken, so it's short and plain; no tools. /home/.paddy.txt, if there, replaces the guidance.
// "(It is Friday, December 11, 2026, and the time is 11:09 PM.) " before what was said: in the
// question rather than the instructions, so chatd reads the instructions only once
static void paddy_question(const char *said, char *out, int max) {
    static const char *const days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *const months[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    char b[120] = "";
    EFI_TIME t;
    if (get_time(&t)) {
        int y = t.Year, m = t.Month, d = t.Day;              // the day of the week (Sakamoto)
        static const int k[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
        if (m < 3) y--;
        int wd = (y + y / 4 - y / 100 + y / 400 + k[m - 1] + d) % 7;
        char n[8];
        scpy(b, "(It is "); scat(b, days[wd]); scat(b, ", "); scat(b, months[t.Month - 1]); scat(b, " ");
        n[0] = 0; if (d >= 10) { n[0] = '0' + d / 10; n[1] = '0' + d % 10; n[2] = 0; } else { n[0] = '0' + d; n[1] = 0; }
        scat(b, n); scat(b, ", ");
        n[0] = '0' + t.Year / 1000 % 10; n[1] = '0' + t.Year / 100 % 10; n[2] = '0' + t.Year / 10 % 10; n[3] = '0' + t.Year % 10; n[4] = 0;
        scat(b, n); scat(b, ", and the time is ");
        int h = t.Hour % 12 ? t.Hour % 12 : 12;
        n[0] = 0; if (h >= 10) { n[0] = '1'; n[1] = '0' + h % 10; n[2] = 0; } else { n[0] = '0' + h; n[1] = 0; }
        scat(b, n); scat(b, ":");
        n[0] = '0' + t.Minute / 10; n[1] = '0' + t.Minute % 10; n[2] = 0;
        scat(b, n); scat(b, t.Hour < 12 ? " AM.) " : " PM.) ");
    }
    if (slen(b) + slen(said) < max) { scpy(out, b); scat(out, said); } else scpy(out, "");
}
static void make_paddy(void) {
    scpy(instructions, "<|im_start|>system\n");
    UINTN len;
    char *own = read_file("/home/.paddy.txt", &len);
    if (own && len < 8000) { int l = slen(instructions); memcpy(instructions + l, own, len); instructions[l + len] = 0; }
    else scat(instructions,
        "You are Paddy, the voice assistant built into TryonOS, a small operating system that runs from "
        "a USB stick on the user's laptop. The user talks to you out loud: their words reach you through "
        "speech recognition, which sometimes gets words wrong, so if something sounds odd, answer what "
        "they most likely meant. Your answer is read aloud by a text-to-speech voice, so:\n"
        "- Answer in one to three short, natural spoken sentences. Give the answer first.\n"
        "- Plain words only: no lists, headings, markdown, asterisks, emoji, code or URLs.\n"
        "- Write numbers, units and symbols as they are said (\"twenty degrees\", \"five percent\").\n"
        "- If you don't know, say so in a few words. Don't make up facts.\n"
        "- You can't run programs, browse the internet or change settings; there is no internet. "
        "If asked to, say briefly that you can't yet.\n"
        "- If the request is unclear, ask one short question.\n"
        "Each question starts with the date and time in brackets: use it when it's asked for.");
    free(own);
    scat(instructions, "<|im_end|>\n");
}
static void make_instructions(void) {
    static char names[64][64];
    char progs[1200] = "", here[100];
    static const char *const folders[] = { "/bin", "/bin/apps", "/bin/system" };   // not the games
    for (int f = 0; f < 3; f++) {
        int n = list_dir_abs(folders[f], names, 64);
        for (int i = 0; i < n; i++) {
            int l = slen(names[i]);
            if (l < 5 || !sieq(names[i] + l - 4, ".efi")) continue;
            names[i][l - 4] = 0;
            for (int j = 0; names[i][j]; j++) names[i][j] = names[i][j] | 32;
            if (needs_person(names[i])) continue;
            if (progs[0]) scat(progs, ", ");
            scat(progs, names[i]);
        }
    }
    scat(progs, ", cd");
    show_cwd(here);
    scpy(instructions, "<|im_start|>system\n"
        "You are a helpful assistant inside TryonOS, a tiny operating system that runs from a USB stick. "
        "Use your tools to run commands and to read and write files on the stick: "
        "never guess what is in a folder or a file, look first. "
        "When you are asked to write, create, make or save a program, code or any other file, "
        "save it with write_file (pick a fitting file name if none is given) and then say where "
        "you saved it: don't only show it. This computer is the user's computer; its files are "
        "on the stick. TryonOS can run programs written in BASIC or C (not Python): run_basic and "
        "run_c save and run one, so you can check that it works and fix any error it shows. The current directory is ");
    scat(instructions, here);
    scat(instructions, ". Keep answers short.\n\n# Tools\n\n"
        "You may call one or more functions to assist with the user query.\n\n"
        "You are provided with function signatures within <tools></tools> XML tags:\n<tools>\n"
        "{\"type\": \"function\", \"function\": {\"name\": \"run_command\", \"description\": \"Run a TryonOS command and get what it prints. Commands: ");
    scat(instructions, progs);
    scat(instructions, "\", \"parameters\": {\"type\": \"object\", \"properties\": {\"command\": {\"type\": \"string\", \"description\": \"for example: ls /home\"}}, \"required\": [\"command\"]}}}\n"
        "{\"type\": \"function\", \"function\": {\"name\": \"read_file\", \"description\": \"Read a text file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\"}}, \"required\": [\"path\"]}}}\n"
        "{\"type\": \"function\", \"function\": {\"name\": \"write_file\", \"description\": \"Create or replace a text file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\"}, \"content\": {\"type\": \"string\"}}, \"required\": [\"path\", \"content\"]}}}\n"
        "{\"type\": \"function\", \"function\": {\"name\": \"run_basic\", \"description\": \"Save a BASIC program (Microsoft BASIC / GW-BASIC: numbered lines, PRINT, INPUT, FOR, IF, GOTO) to a file and run it. Returns what it printed, or the error and its line. It is stopped after 20 seconds.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\", \"description\": \"for example /home/guess.bas\"}, \"program\": {\"type\": \"string\"}}, \"required\": [\"path\", \"program\"]}}}\n"
        "{\"type\": \"function\", \"function\": {\"name\": \"run_c\", \"description\": \"Save a C program to a file, compile it with tcc and run it. It has the standard C library (stdio.h, stdlib.h, string.h, math.h, time.h) and tryonos.h (getkey, gfx_start, gfx_rect, gfx_show, sound_play). Returns what it printed, or the compiler's errors with their lines. It can't read the keyboard here, and is stopped after 20 seconds.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\", \"description\": \"for example /home/primes.c\"}, \"program\": {\"type\": \"string\"}}, \"required\": [\"path\", \"program\"]}}}\n"
        "</tools>\n\n"
        "For each function call, return a json object with function name and arguments within <tool_call></tool_call> XML tags:\n"
        "<tool_call>\n{\"name\": <function-name>, \"arguments\": <args-json-object>}\n</tool_call><|im_end|>\n");
}

// ---------------------------------------------------------------- finding and loading the model
// Models live in /models. A model over 4 GB is split into parts (name.gguf.000, .001, ...)
// because FAT32 can't hold bigger files; we read the parts back to back into one block.
// With more than one model there, chat asks which to use.
static char model_path[200];
static struct { char name[64]; int split; u64 size; } models[32];
static int nmodels;

static u64 parts_size(const char *path, int split, int *count) {
    char p[220];
    if (!split) { *count = 1; i64 n = file_size_abs(path); return n < 0 ? 0 : (u64)n; }
    u64 total = 0;
    int i = 0;
    for (;; i++) {
        scpy(p, path); scat(p, ".");
        int l = slen(p); p[l] = '0' + i / 100; p[l + 1] = '0' + i / 10 % 10; p[l + 2] = '0' + i % 10; p[l + 3] = 0;
        i64 n = file_size_abs(p);
        if (n < 0) break;
        total += (u64)n;
    }
    *count = i;
    return total;
}

// Finds the models in /models (whole files, or the first part of a split one), smallest first.
static void list_models(void) {
    static char names[64][64];
    int n = list_dir_abs("/models", names, 64);
    nmodels = 0;
    for (int i = 0; i < n && nmodels < 32; i++) {
        int l = slen(names[i]);
        int whole = l > 5 && sieq(names[i] + l - 5, ".gguf");
        int part = l > 9 && sieq(names[i] + l - 9, ".gguf.000");
        if (!whole && !part) continue;
        scpy(models[nmodels].name, names[i]);
        if (part) models[nmodels].name[l - 4] = 0;         // keep it without the .000
        models[nmodels].split = part;
        char path[200] = "/models/";
        scat(path, models[nmodels].name);
        int count;
        models[nmodels].size = parts_size(path, part, &count);
        nmodels++;
    }
    for (int i = 1; i < nmodels; i++)                       // smallest first
        for (int j = i; j > 0 && models[j].size < models[j - 1].size; j--) {
            __typeof__(models[0]) t = models[j]; models[j] = models[j - 1]; models[j - 1] = t;
        }
}

static int has(const char *text, const char *word) {          // contains, ignoring case
    for (; *text; text++) {
        int j = 0;
        while (word[j] && upper(text[j]) == upper(word[j])) j++;
        if (!word[j]) return 1;
    }
    return 0;
}

// Chooses the model: the one you named (any part of its name, like "8b"), the only one there
// is, or the one you pick from a list. Returns 1 for a whole file, 2 for a split one, 0 for none.
static int find_model(const char *want) {
    list_models();
    if (!nmodels) return 0;
    int pick = -1;
    if (want[0]) {
        for (int i = 0; i < nmodels && pick < 0; i++) if (has(models[i].name, want)) pick = i;
        if (pick < 0) return 0;
    } else if (nmodels == 1) pick = 0;
    else {
        // Memory: a model has to fit in one free block, with about 1.5 GB to spare for the
        // conversation. Enter picks the biggest one that fits.
        u64 total_mem, avail, largest;
        memory_info(&total_mem, &avail, &largest);
        int best = 0;
        print("Which model?\n");
        for (int i = 0; i < nmodels; i++) {
            int fits = models[i].size + (1536ull << 20) <= largest;
            if (fits) best = i;
            print("  %d  %s  ", i + 1, models[i].name);
            for (int k = slen(models[i].name); k < 24; k++) print(" ");
            print_size(models[i].size);
            if (!fits) { con_attr(0x08); print("   (too big for the free memory)"); con_attr(0x07); }
            print("\n");
        }
        for (;;) {
            char line[16];
            print("Number (Enter = %d): ", best + 1);
            if (readline(line, sizeof line) < 0) return -1;
            if (!line[0]) { pick = best; break; }
            int v = 0;
            for (char *c = line; *c >= '0' && *c <= '9'; c++) v = v * 10 + *c - '0';
            if (v >= 1 && v <= nmodels) { pick = v - 1; break; }
        }
    }
    scpy(model_path, "/models/");
    scat(model_path, models[pick].name);
    return models[pick].split ? 2 : 1;
}

// chat -list: the models on the stick, smallest first, and what to type to use each.
static void show_models(void) {
    list_models();
#ifdef GPU_CHAT
    const char *prog = "gpuchat";
#else
    const char *prog = "chat";
#endif
    if (!nmodels) { print("No models in /models. Put a GGUF model there (for example Qwen3-0.6B-Q8_0.gguf).\n"); return; }
    u64 total_mem, avail, largest;
    memory_info(&total_mem, &avail, &largest);
    print("Models in /models (use one with: %s <any part of its name>, like %s 4b):\n", prog, prog);
    for (int i = 0; i < nmodels; i++) {
        print("  %s  ", models[i].name);
        for (int k = slen(models[i].name); k < 34; k++) print(" ");
        print_size(models[i].size);
        con_attr(0x08);
        if (models[i].split) { int count; char path[200] = "/models/"; scat(path, models[i].name); parts_size(path, 1, &count); print("   in %d parts", count); }
        if (models[i].size + (1536ull << 20) > largest) print("   (too big for the free memory)");
        con_attr(0x07);
        print("\n");
    }
}

static u64 loaded, total;
static void progress(u64 done) {
    static int last = -1;
    int pct = (int)((loaded + done) * 100 / total);
    if (pct != last) { print("\r  loading %s: %d%% ", model_path, pct); last = pct; }
}
static int load_model(int parts) {
    char p[220];
    total = 0;
    int count = 0;
    if (parts == 1) total = file_size_abs(model_path);
    else for (;; count++) {
        scpy(p, model_path); scat(p, "."); 
        int l = slen(p); p[l] = '0' + count / 100; p[l + 1] = '0' + count / 10 % 10; p[l + 2] = '0' + count % 10; p[l + 3] = 0;
        i64 size = file_size_abs(p);
        if (size < 0) break;
        total += size;
    }
#if defined(GPU_CHAT) && !defined(CHAT_DAEMON)
    {                                                       // gpuchatd has it in memory already: borrow it
        CHAT_SERVICE *cs = config_table(&GPUCHAT_SERVICE_ID);
        const char *path;
        u64 size;
        const u8 *f = cs && cs->magic == CHAT_SERVICE_MAGIC && cs->file ? cs->file(&size, &path) : 0;
        if (f && size == total && sieq(path, model_path)) { file = (u8 *)f; return 1; }
    }
#endif
    file = alloc_big(total);
    if (!file) { print("not enough memory to load %s (%u MB)\n", model_path, total >> 20); return 0; }
    loaded = 0;
    for (int i = 0; i < (parts == 1 ? 1 : count); i++) {
        scpy(p, model_path);
        if (parts == 2) { scat(p, "."); int l = slen(p); p[l] = '0' + i / 100; p[l + 1] = '0' + i / 10 % 10; p[l + 2] = '0' + i % 10; p[l + 3] = 0; }
        i64 size = file_size_abs(p);
        if (!read_abs(p, file + loaded, size, progress)) { print("\ncould not read %s\n", p); return 0; }
        loaded += size;
    }
    print("\r                                                                 \r");
    return 1;
}

// ---------------------------------------------------------------- start
static int number(const char **a) {
    int n = 0;
    while (**a == ' ') (*a)++;
    while (**a >= '0' && **a <= '9') n = n * 10 + *(*a)++ - '0';
    return n;
}

#ifndef CHAT_DAEMON
EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;

    // chat [model] [-list] [-c context] [-t temperature%] [-s seed] [-raw] [-n tokens] [-ids] [-say] [-paddy] [-p prompt...]
    char want[64] = "";
    const char *prompt = 0, *a = args;
    int raw = 0, max_new = 64, ids = 0, paddy = 0;
    ctx = 4096;
    seed = time_us() * 2654435761u + 1;
    while (*a) {
        while (*a == ' ') a++;
        if (!*a) break;
        if (a[0] == '-' && a[1] == 'p' && (a[2] == ' ' || !a[2])) { prompt = a[2] ? a + 3 : a + 2; break; }
        if (memeq(a, "-say", 4) && (a[4] == ' ' || !a[4])) { spoken_replies = 1; a += 4; continue; }   // speak replies (/say on)
        if (memeq(a, "-paddy", 6) && (a[6] == ' ' || !a[6])) { paddy = 1; a += 6; continue; }          // answering hey paddy
        if (a[0] == '-' && a[1] == 'c' && a[2] == ' ') { a += 2; ctx = number(&a); continue; }
        if (a[0] == '-' && a[1] == 'n' && a[2] == ' ') { a += 2; max_new = number(&a); continue; }
        if (a[0] == '-' && a[1] == 's' && a[2] == ' ') { a += 2; seed = number(&a) * 2654435761u + 1; continue; }
        if (a[0] == '-' && a[1] == 't' && a[2] == ' ') { a += 2; temperature = number(&a) / 100.0; continue; }
        if (a[0] == '-' && a[1] == 'l') { show_models(); return 0; }
        if (a[0] == '-' && a[1] == 'i') { ids = 1; while (*a && *a != ' ') a++; continue; }
        if (a[0] == '-' && a[1] == 'r') { raw = 1; temperature = 0; while (*a && *a != ' ') a++; continue; }
        int i = 0;
        while (*a && *a != ' ') { if (i < 63) want[i++] = *a; a++; }
        want[i] = 0;
    }

    int parts;
#ifdef GPU_CHAT
    if (!want[0]) {                                         // gpuchat: 4b unless another is named
        scpy(want, "4b");
        if (!(parts = find_model(want))) { want[0] = 0; parts = find_model(want); }
    } else
#endif
    parts = find_model(want);
    if (parts < 0) return 0;                                // Ctrl+C at the menu
    if (!parts) {
        print(want[0] ? "chat: no model called %s in /models\n" : "chat: no model in /models%s\n", want);
        print("Put a GGUF model there (for example Qwen3-0.6B-Q8_0.gguf from huggingface.co).\n");
        return 1;
    }
    if (!load_model(parts)) return 1;
    file_end = file + total;
    init_f16();
    const char *err = read_header();
    if (err) { print("chat: %s\n", err); return 1; }
    if (ctx < 64) ctx = 64;
    if (cfg.max_ctx && ctx > cfg.max_ctx) ctx = cfg.max_ctx;
#ifdef GPU_CHAT
    if (!gpu_start()) return 1;                 // the GPU reads the model file itself
#else
    if (!find_weights()) {
        print("chat: the model's weight table %s is missing or in a number format TryonOS can't read.\n", missing);
        print("TryonOS reads F32, F16, Q8_0, Q4_K and Q6_K: download the Q8_0 or Q4_K_M version of the model.\n");
        return 1;
    }
    if (!make_buffers()) { print("chat: not enough memory for a %d-token conversation (try -c 2048)\n", ctx); return 1; }
#endif
    init_tokenizer();

    con_attr(0x0f);
    for (int i = 0; i < model_name.len; i++) putch(model_name.s[i]);
    avx2 = enable_avx2();
    cores = cores_start();
    cores_stop();
    con_attr(0x08);
#ifdef GPU_CHAT
    print("  (%d layers, room for %d tokens, on the NVIDIA GPU)\n", cfg.layers, ctx);
#else
    print("  (%d layers, room for %d tokens, %d CPU cores%s)\n", cfg.layers, ctx, cores, avx2 ? ", AVX2" : "");
#endif
    con_attr(0x07);

    if (ids) {                              // show the token numbers for the prompt (for testing)
        int n = encode(prompt ? prompt : "", 1, toks, 16384);
        for (int i = 0; i < n; i++) print(i ? ", %d" : "[%d", toks[i]);
        print("]\n");
        return 0;
    }
    if (raw) {                              // just continue the text, without the chat format
        hist = alloc_big((u64)ctx * sizeof *hist);
        if (!hist) return 1;
        feed(prompt ? prompt : "", 1, 0);
        show((const u8 *)(prompt ? prompt : ""), slen(prompt ? prompt : ""));
        u64 t0 = time_us();
        int count = 0;
        static u8 b[256];
        cores_start();
        while (count < max_new && !full) {
            int t = sample(scores);
            if (t == cfg.eos || t == tok_im_end) break;
            show(b, token_bytes(t, b));
            count++;
            step(t, 1);
        }
        cores_stop();
        putch('\n');
        print_rate("wrote", count, time_us() - t0);
        return 0;
    }

    hist = alloc_big((u64)ctx * sizeof *hist);
    if (!hist) { print("chat: no memory\n"); return 1; }
    if (paddy) make_paddy(); else make_instructions();
    feed(instructions, 1, 1);
    kept = pos;
    if (prompt && paddy) { static char q[2200]; paddy_question(prompt, q, sizeof q); turn(q); return 0; }
    if (prompt) { turn(prompt); return 0; }

    print("Type a message. /think turns thinking on or off, /reset starts over, /bye leaves (/help: more).\n");
    static char line[2000];
    for (;;) {
        con_attr(0x0a); print("you> "); con_attr(0x07);
        if (readline(line, sizeof line) < 0) { putch('\n'); break; }
        if (!line[0]) continue;
        if (seq(line, "/bye") || seq(line, "/exit") || seq(line, "/quit")) break;
        if (seq(line, "/voices")) { run_program("say", "-list", 0, 0); continue; }
        if (seq(line, "/voice default")) { speech_voice[0]=0; print("Using the shared default voice.\n"); continue; }
        if (memeq(line,"/voice ",7)) {
            if (voice_known(line+7)) { scpy(speech_voice,line+7); print("Voice: %s (this session)\n",speech_voice); }
            else print("Unknown voice; use /voices.\n");
            continue;
        }
        if (seq(line, "/say on")) { spoken_replies = 1; print("Spoken replies on.\n"); continue; }
        if (seq(line, "/say off")) { spoken_replies = 0; print("Spoken replies off.\n"); continue; }
        if (seq(line, "/say")) { speak_reply(); continue; }
        if (seq(line, "/think")) { thinking = !thinking; print(thinking ? "thinking on\n" : "thinking off\n"); continue; }
        if (seq(line, "/reset")) { pos = 0; full = 0; reply[0]=0; make_instructions(); feed(instructions, 1, 1); kept = pos; print("starting over\n"); continue; }
        if (seq(line, "/turbo")) { static char r[400]; cpu_turbo(r); print("%s\n", r); continue; }
        if (line[0] == '/' && line[1] == 't' && line[2] == 'o' && line[3] == 'k' && line[4] == 'e' && line[5] == 'n' && line[6] == 's') {
            const char *s = line + 7;
            while (*s == ' ') s++;
            int n = encode(s, 1, toks, sizeof toks / sizeof *toks);
            print("%d token%s", n, n == 1 ? "" : "s");
            con_attr(0x08); print("   (the conversation so far: %d of %d)\n", pos, ctx);
            static u8 b[256];
            for (int i = 0; i < n; i++) {               // the pieces, in turn dim and bright
                con_attr(i & 1 ? 0x07 : 0x0b);
                show(b, token_bytes(toks[i], b));
            }
            con_attr(0x07);
            if (n) print("\n");
            continue;
        }
        if (line[0] == '/') {
            print("  /say          speak the last reply\n"
                  "  /say on|off   enable or disable spoken replies\n"
                  "  /voices       list voices and the shared default\n"
                  "  /voice NAME   override voice for this session; default restores shared setting\n"
                  "  /think        let the model think before answering (slower, smarter), or not\n"
                  "  /reset        start the conversation again\n"
                  "  /tokens text  how many tokens a text is (the model reads tokens: word pieces)\n"
                  "  /turbo        run the CPU at full speed (it may stay slow without an OS asking)\n"
                  "  /bye          leave\n");
            continue;
        }
        con_attr(0x0f); print("ai> "); con_attr(0x07);
        turn(line);
    }
    return 0;
}
#endif
