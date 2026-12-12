// whisper: speech to text, on this computer. It runs OpenAI's Whisper speech models (MIT
// licence) from the files whisper.cpp uses (ggml-*.bin in /models), written again from the
// model's published design, the same way chat runs language models. Thanks to OpenAI (Whisper,
// MIT, Copyright (c) 2022 OpenAI) and to Georgi Gerganov and the ggml authors (whisper.cpp,
// MIT, Copyright (c) 2023-2026 The ggml authors), whose file format and output it matches.
//
//   whisper talk.wav                 the text appears as it's heard, and goes into talk.txt (or talk.mp3)
//   whisper -m large-v3 talk.wav     which model: tiny.en base.en small.en medium.en large-v3
//                                    (bigger: better and slower; .en: English only)
//   whisper -l es talk.wav           the language (large-v3 finds it itself), -translate: into English
//   whisper -o notes.txt talk.wav    where the text goes        whisper -list   the models
//   whisper -gpu talk.wav            on the NVIDIA GPU (the ThinkPad build)
//   whisper -greedy talk.wav         quick: no beam search (-beam N: 1 to 5 versions; 5 is the default)
// Esc or q stops it; the text so far stays in the file.
//
// How it works:
//   1. The sound is cut into 30-second windows, each turned into a picture of its pitches over
//      time (a "log-mel spectrogram": 80 or 128 pitch bands, 100 times a second).
//   2. The encoder reads the picture: two convolutions, then 4 to 32 transformer layers, giving
//      1,500 lists of numbers that describe the sound (one per 20 ms).
//   3. The decoder writes text one token at a time, like chat's model, but while looking at the
//      encoder's lists (cross attention). It also writes time stamps (<|4.20|>), which say where
//      each sentence starts and ends; the next window starts where the last whole sentence ended.
#include "../../lib.h"
#ifdef MP3
#include "../../mp3/mp3.h"
#endif

#ifndef WHISPER_DAEMON                     // (whisperd builds this file too: src/bin/system/whisperd.c)
ABOUT("[-m model] [-l lang] [-translate] [-o out.txt] [-gpu] [-list] file.wav|file.mp3",
      "turn speech in a .wav or .mp3 file into text, shown as it goes and saved (Whisper models)")
#endif

typedef signed char i8;
#define NEG_INF (-1e30f)

// ================================================================ numbers
static float f16[65536];                    // every 16-bit float, worked out once
static void init_f16(void) {
    for (int h = 0; h < 65536; h++) {
        int sign = h >> 15, exp = (h >> 10) & 31, man = h & 1023;
        double v = exp == 0 ? m_ldexp(man, -24) : exp == 31 ? (man ? 0 : 1e308 * 10) : m_ldexp(1024 + man, exp - 25);
        f16[h] = (float)(sign ? -v : v);
    }
}
static float fast_exp(float x) {
    if (x < -87) return 0;
    if (x > 88) x = 88;
    float t = x * 1.44269504f;
    int i = (int)t - (t < 0);
    float y = (t - i) * 0.69314718f;
    float p = 1 + y * (1 + y * (1.0f / 2 + y * (1.0f / 6 + y * (1.0f / 24 + y * (1.0f / 120 +
              y * (1.0f / 720 + y * (1.0f / 5040)))))));
    union { float f; u32 u; } two_i = { .u = (u32)(i + 127) << 23 };
    return p * two_i.f;
}
static float gelu(float x) {                // the tanh form, as ggml computes it
    float y = 0.7978845608f * x * (1 + 0.044715f * x * x);
    float t = y > 10 ? 1 : y < -10 ? -1 : 1 - 2 / (fast_exp(2 * y) + 1);
    return 0.5f * x * (1 + t);
}

// ================================================================ 1. the model file
// whisper.cpp's file: "ggml", 11 settings, the mel filters, the vocabulary, then the weight
// tables (each: its dimensions, name, number format and numbers), to the end of the file.
static struct {
    int vocab, audio_ctx, audio_state, audio_head, audio_layer;
    int text_ctx, text_state, text_head, text_layer, mels, ftype;
} hp;
static u8 *file, *file_end;
static float *filters;                      // [mels][201]: how much each FFT bin adds to each band
static int n_fft;
static int nwords;                          // the vocabulary in the file (the special tokens aren't)
static u32 *word_at;                        // each word: where its bytes start in the file, and
static u16 *word_len;                       //   how many

typedef struct { const char *name; int nlen, type, ne[4]; u8 *data; } Tensor;
static Tensor *tensors;
static int ntensors;

static const char *parse(void) {
    u8 *p = file;
#define NEED(n) if (p + (n) > file_end) return "the model file is cut short (was it copied completely?)"
    NEED(4 + 11 * 4);
    u32 magic; memcpy(&magic, p, 4); p += 4;
    if (magic != 0x67676d6c) return "not a whisper.cpp model file (ggml-*.bin)";
    memcpy(&hp, p, 11 * 4); p += 11 * 4;
    int nm, nf;
    NEED(8); memcpy(&nm, p, 4); memcpy(&nf, p + 4, 4); p += 8;
    NEED((u64)nm * nf * 4);
    filters = alloc_big((u64)nm * nf * 4);
    if (!filters) return "not enough memory";
    memcpy(filters, p, (u64)nm * nf * 4); p += (u64)nm * nf * 4;
    n_fft = nf;
    if (nm != hp.mels || nf != 201) return "the model's sound settings are not ones whisper knows";
    NEED(4); memcpy(&nwords, p, 4); p += 4;
    word_at = alloc_big((u64)nwords * 4 + 4);
    word_len = alloc_big((u64)nwords * 2 + 2);
    if (!word_at || !word_len) return "not enough memory";
    for (int i = 0; i < nwords; i++) {
        u32 len; NEED(4); memcpy(&len, p, 4); p += 4;
        NEED(len);
        word_at[i] = (u32)(p - file); word_len[i] = (u16)len; p += len;
    }
    int cap = 2000;
    tensors = alloc_big(cap * sizeof *tensors);
    while (p < file_end) {
        int nd, nl, type;
        NEED(12); memcpy(&nd, p, 4); memcpy(&nl, p + 4, 4); memcpy(&type, p + 8, 4); p += 12;
        if (nd < 1 || nd > 4 || nl < 1 || nl > 200) return "the model file is damaged";
        Tensor *t = &tensors[ntensors];
        u64 count = 1;
        for (int d = 0; d < 4; d++) t->ne[d] = 1;
        for (int d = 0; d < nd; d++) { NEED(4); memcpy(&t->ne[d], p, 4); p += 4; count *= (u64)t->ne[d]; }
        NEED(nl); t->name = (const char *)p; t->nlen = nl; p += nl;
        if (type != 0 && type != 1) return "this model is compressed (quantized): whisper reads the plain ones (f16), like ggml-small.en.bin";
        t->type = type;
        u64 bytes = count * (type ? 2 : 4);
        NEED(bytes); t->data = p; p += bytes;
        if (++ntensors == cap) return "the model file has too many weight tables";
    }
    return 0;
#undef NEED
}
static char missing_name[80];
static const char *missing;
static Tensor *get(const char *name) {
    int n = slen(name);
    for (int i = 0; i < ntensors; i++) if (tensors[i].nlen == n && memeq(tensors[i].name, name, n)) return &tensors[i];
    if (!missing && n < 80) { scpy(missing_name, name); missing = missing_name; }
    return 0;
}
static char nbuf[80];
static const char *lname(const char *part, int l, const char *what) {   // "encoder.blocks.3.attn.query.weight"
    scpy(nbuf, part); scat(nbuf, ".blocks.");
    int n = slen(nbuf);
    if (l >= 10) nbuf[n++] = (char)('0' + l / 10);
    nbuf[n++] = (char)('0' + l % 10); nbuf[n] = 0;
    scat(nbuf, "."); scat(nbuf, what);
    return nbuf;
}

// A weight table used as a matrix: rows of `cols` numbers (16-bit floats, or 32-bit)
typedef struct { const u8 *w; int type, cols, rows; u64 gva; int gpu; } Mat;  // gpu: its matmuls on the GPU, its copy at gva (-gpu)
static Mat mat(const char *name) {
    Mat m = { 0 };
    Tensor *t = get(name);
    if (t) { m.w = t->data; m.type = t->type; m.cols = t->ne[0]; m.rows = t->ne[1] * t->ne[2] * t->ne[3]; }
    return m;
}
static float *vec(const char *name) {       // a list of numbers, as 32-bit floats of our own
    Tensor *t = get(name);
    if (!t) return 0;
    u64 n = (u64)t->ne[0] * t->ne[1] * t->ne[2] * t->ne[3];
    float *v = alloc_big(n * 4);
    if (!v) { missing = "(not enough memory)"; return 0; }
    if (t->type == 0) memcpy(v, t->data, n * 4);
    else for (u64 i = 0; i < n; i++) { u16 h; memcpy(&h, t->data + i * 2, 2); v[i] = f16[h]; }
    return v;
}

typedef struct { float *w, *b; } Norm;
typedef struct { Mat w; float *b; } Lin;
typedef struct {
    Norm attn_ln, cross_ln, mlp_ln;
    Lin q, k, v, o, cq, ck, cv, co, m0, m2;
} Layer;
static Layer *enc, *dec;
static Lin conv1, conv2;
static float *enc_pos, *dec_pos;
static Norm ln_post, dec_ln;
static Mat tok_emb;

static Norm norm(const char *w, const char *b) { Norm n; n.w = vec(w); n.b = vec(b); return n; }
static Lin lin(const char *w, const char *b) {
    Lin l; l.w = mat(w); l.b = 0;
    if (b) { char bn[80]; scpy(bn, b); l.b = vec(bn); }
    return l;
}
static void layer_weights(Layer *L, const char *part, int l, int cross) {
    char w[80], b[80];
#define LN(f, n) scpy(w, lname(part, l, n ".weight")); scpy(b, lname(part, l, n ".bias")); L->f = norm(w, b)
#define LI(f, n, bias) scpy(w, lname(part, l, n ".weight")); scpy(b, lname(part, l, n ".bias")); L->f = lin(w, bias ? b : 0)
    LN(attn_ln, "attn_ln"); LN(mlp_ln, "mlp_ln");
    LI(q, "attn.query", 1); LI(k, "attn.key", 0); LI(v, "attn.value", 1); LI(o, "attn.out", 1);
    LI(m0, "mlp.0", 1); LI(m2, "mlp.2", 1);
    if (cross) {
        LN(cross_ln, "cross_attn_ln");
        LI(cq, "cross_attn.query", 1); LI(ck, "cross_attn.key", 0); LI(cv, "cross_attn.value", 1); LI(co, "cross_attn.out", 1);
    }
#undef LN
#undef LI
}
static int find_weights(void) {
    enc = alloc_big(sizeof(Layer) * hp.audio_layer);
    dec = alloc_big(sizeof(Layer) * hp.text_layer);
    if (!enc || !dec) return 0;
    conv1 = lin("encoder.conv1.weight", "encoder.conv1.bias");
    conv2 = lin("encoder.conv2.weight", "encoder.conv2.bias");
    // a convolution's weights: [out][in][3]: as a matrix, rows of in * 3
    conv1.w.cols = hp.mels * 3; conv1.w.rows = hp.audio_state;
    conv2.w.cols = hp.audio_state * 3; conv2.w.rows = hp.audio_state;
    enc_pos = vec("encoder.positional_embedding");
    ln_post = norm("encoder.ln_post.weight", "encoder.ln_post.bias");
    for (int l = 0; l < hp.audio_layer; l++) layer_weights(&enc[l], "encoder", l, 0);
    dec_pos = vec("decoder.positional_embedding");
    tok_emb = mat("decoder.token_embedding.weight");
    dec_ln = norm("decoder.ln.weight", "decoder.ln.bias");
    for (int l = 0; l < hp.text_layer; l++) layer_weights(&dec[l], "decoder", l, 1);
    return !missing;
}

// ================================================================ 2. the math
// matmul: out[t][r] = row r of W . x[t] (+ b[r]), for n lists x. The rows are shared out
// between the cores in blocks; with AVX2 each step takes 3 rows and 4 lists together, so each
// number fetched is used several times.
static int cores = 1, fast;                 // fast: AVX2 with 16-bit float conversion (F16C)
static struct { float *out; const Mat *m; const float *b, *x; int n, rblocks, tb; } mm;
enum { RB = 48 };                           // rows per block

static float dot_plain(const Mat *m, const u8 *row, const float *x) {
    float s = 0;
    if (m->type == 0) { for (int c = 0; c < m->cols; c++) { float w; memcpy(&w, row + c * 4, 4); s += w * x[c]; } }
    else for (int c = 0; c < m->cols; c++) { u16 h; memcpy(&h, row + c * 2, 2); s += f16[h] * x[c]; }
    return s;
}
#ifdef __x86_64__
#include <immintrin.h>
#define AVX __attribute__((target("avx2,fma,f16c")))
AVX static inline __m256 ld16(const u8 *p) { return _mm256_cvtph_ps(_mm_loadu_si128((const __m128i *)p)); }
AVX static inline float hsum(__m256 v) {
    __m128 a = _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
    a = _mm_add_ps(a, _mm_movehl_ps(a, a));
    a = _mm_add_ss(a, _mm_movehdup_ps(a));
    return _mm_cvtss_f32(a);
}
AVX static void k3x4(const u8 *w0, const u8 *w1, const u8 *w2, const float *x0, const float *x1,
                     const float *x2, const float *x3, int n, float *o) {
    __m256 a00 = _mm256_setzero_ps(), a01 = a00, a02 = a00, a03 = a00, a10 = a00, a11 = a00,
           a12 = a00, a13 = a00, a20 = a00, a21 = a00, a22 = a00, a23 = a00;
    for (int c = 0; c < n; c += 8) {
        __m256 v0 = ld16(w0 + c * 2), v1 = ld16(w1 + c * 2), v2 = ld16(w2 + c * 2), x;
        x = _mm256_loadu_ps(x0 + c); a00 = _mm256_fmadd_ps(v0, x, a00); a10 = _mm256_fmadd_ps(v1, x, a10); a20 = _mm256_fmadd_ps(v2, x, a20);
        x = _mm256_loadu_ps(x1 + c); a01 = _mm256_fmadd_ps(v0, x, a01); a11 = _mm256_fmadd_ps(v1, x, a11); a21 = _mm256_fmadd_ps(v2, x, a21);
        x = _mm256_loadu_ps(x2 + c); a02 = _mm256_fmadd_ps(v0, x, a02); a12 = _mm256_fmadd_ps(v1, x, a12); a22 = _mm256_fmadd_ps(v2, x, a22);
        x = _mm256_loadu_ps(x3 + c); a03 = _mm256_fmadd_ps(v0, x, a03); a13 = _mm256_fmadd_ps(v1, x, a13); a23 = _mm256_fmadd_ps(v2, x, a23);
    }
    o[0] = hsum(a00); o[1] = hsum(a01); o[2] = hsum(a02); o[3] = hsum(a03);
    o[4] = hsum(a10); o[5] = hsum(a11); o[6] = hsum(a12); o[7] = hsum(a13);
    o[8] = hsum(a20); o[9] = hsum(a21); o[10] = hsum(a22); o[11] = hsum(a23);
}
AVX static void k4x1(const u8 *w0, const u8 *w1, const u8 *w2, const u8 *w3, const float *x, int n, float *o) {
    __m256 a0 = _mm256_setzero_ps(), a1 = a0, a2 = a0, a3 = a0;
    for (int c = 0; c < n; c += 8) {
        __m256 xv = _mm256_loadu_ps(x + c);
        a0 = _mm256_fmadd_ps(ld16(w0 + c * 2), xv, a0);
        a1 = _mm256_fmadd_ps(ld16(w1 + c * 2), xv, a1);
        a2 = _mm256_fmadd_ps(ld16(w2 + c * 2), xv, a2);
        a3 = _mm256_fmadd_ps(ld16(w3 + c * 2), xv, a3);
    }
    o[0] = hsum(a0); o[1] = hsum(a1); o[2] = hsum(a2); o[3] = hsum(a3);
}
AVX static float k1x1(const u8 *w, const float *x, int n) {
    __m256 a = _mm256_setzero_ps();
    for (int c = 0; c < n; c += 8) a = _mm256_fmadd_ps(ld16(w + c * 2), _mm256_loadu_ps(x + c), a);
    return hsum(a);
}
AVX static float dot32(const float *a, const float *b, int n) {
    __m256 s = _mm256_setzero_ps();
    int i = 0;
    for (; i + 8 <= n; i += 8) s = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s);
    float r = hsum(s);
    for (; i < n; i++) r += a[i] * b[i];
    return r;
}
AVX static void axpy(float *y, float a, const float *x, int n) {
    __m256 av = _mm256_set1_ps(a);
    int i = 0;
    for (; i + 8 <= n; i += 8) _mm256_storeu_ps(y + i, _mm256_fmadd_ps(av, _mm256_loadu_ps(x + i), _mm256_loadu_ps(y + i)));
    for (; i < n; i++) y[i] += a * x[i];
}
#endif
static float dot(const float *a, const float *b, int n) {
#ifdef __x86_64__
    if (fast) return dot32(a, b, n);
#endif
    float s = 0;
    for (int i = 0; i < n; i++) s += a[i] * b[i];
    return s;
}
static void add_scaled(float *y, float a, const float *x, int n) {
#ifdef __x86_64__
    if (fast) { axpy(y, a, x, n); return; }
#endif
    for (int i = 0; i < n; i++) y[i] += a * x[i];
}

static void mm_part(int part, void *unused) {
    (void)unused;
    const Mat *m = mm.m;
    int rb = part % mm.rblocks, tblk = part / mm.rblocks;
    int r0 = rb * RB, r1 = r0 + RB < m->rows ? r0 + RB : m->rows;
    int t0 = tblk * mm.tb, t1 = t0 + mm.tb < mm.n ? t0 + mm.tb : mm.n;
    u64 rbytes = (u64)m->cols * (m->type ? 2 : 4), rows = (u64)m->rows;
    int cols = m->cols, t = t0;
#ifdef __x86_64__
    if (fast && m->type == 1 && cols % 8 == 0) {
        float o[12];
        for (; t + 4 <= t1; t += 4) {
            const float *x0 = mm.x + (u64)t * cols;
            int r = r0;
            for (; r + 3 <= r1; r += 3) {
                const u8 *w = m->w + r * rbytes;
                k3x4(w, w + rbytes, w + 2 * rbytes, x0, x0 + cols, x0 + 2 * cols, x0 + 3 * cols, cols, o);
                for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) mm.out[(t + j) * rows + r + i] = o[i * 4 + j];
            }
            for (; r < r1; r++) for (int j = 0; j < 4; j++) mm.out[(t + j) * rows + r] = k1x1(m->w + r * rbytes, x0 + (u64)j * cols, cols);
        }
        for (; t < t1; t++) {
            const float *x = mm.x + (u64)t * cols;
            int r = r0;
            for (; r + 4 <= r1; r += 4) {
                const u8 *w = m->w + r * rbytes;
                k4x1(w, w + rbytes, w + 2 * rbytes, w + 3 * rbytes, x, cols, o);
                for (int i = 0; i < 4; i++) mm.out[t * rows + r + i] = o[i];
            }
            for (; r < r1; r++) mm.out[t * rows + r] = k1x1(m->w + r * rbytes, x, cols);
        }
    }
#endif
    for (; t < t1; t++)
        for (int r = r0; r < r1; r++) mm.out[t * rows + r] = dot_plain(m, m->w + r * rbytes, mm.x + (u64)t * cols);
    if (mm.b) for (t = t0; t < t1; t++) for (int r = r0; r < r1; r++) mm.out[t * rows + r] += mm.b[r];
}
// For testing (-f16): round numbers to 16-bit floats where whisper.cpp keeps them that way
// (what goes into each matmul, and attention's keys, values and queries), so the two can be
// compared word for word. Normally everything stays in 32-bit floats, which is more exact.
static int emu16;
static float *emu_x;
static u16 to_f16(float f) {          // the nearest 16-bit float
    union { float f; u32 u; } v = { f };
    u32 sign = v.u >> 16 & 0x8000, e = v.u >> 23 & 255, man = v.u & 0x7fffff;
    int ex = (int)e - 127 + 15;
    u16 h;
    if (e == 255) h = (u16)(sign | 0x7c00 | (man ? 0x200 : 0));
    else if (ex >= 31) h = (u16)(sign | 0x7c00);
    else if (ex <= 0) {
        if (ex < -10) h = (u16)sign;
        else {
            man |= 0x800000;
            int shift = 14 - ex;
            u32 hm = man >> shift, rest = man & ((1u << shift) - 1), halfway = 1u << (shift - 1);
            if (rest > halfway || (rest == halfway && (hm & 1))) hm++;
            h = (u16)(sign | hm);
        }
    } else {
        u32 hm = man >> 13, rest = man & 0x1fff;
        u32 r = (u32)ex << 10 | hm;
        if (rest > 0x1000 || (rest == 0x1000 && (hm & 1))) r++;
        h = (u16)(sign | r);
    }
    return h;
}
static float r16(float f) { return f16[to_f16(f)]; }
static void round16(float *x, u64 n) { if (emu16) for (u64 i = 0; i < n; i++) x[i] = r16(x[i]); }

static int gpu_mode;                        // 0: the CPU; 1: matmuls on the GPU; 2: the GPU's math, on the CPU
static int gpu_matmul(float *out, const Mat *m, const float *b, const float *x, int n);
static void matmul(float *out, const Mat *m, const float *b, const float *x, int n) {
    if (gpu_mode && m->gpu && gpu_matmul(out, m, b, x, n)) return;
    if (emu16 && m->type == 1) {
        for (u64 i = 0; i < (u64)n * m->cols; i++) emu_x[i] = r16(x[i]);
        x = emu_x;
    }
    mm.out = out; mm.m = m; mm.b = b; mm.x = x; mm.n = n;
    mm.rblocks = (m->rows + RB - 1) / RB;
    mm.tb = 128;
    parallel(mm_part, mm.rblocks * ((n + mm.tb - 1) / mm.tb), 0);
}
static void linear(float *out, const Lin *l, const float *x, int n) { matmul(out, &l->w, l->b, x, n); }

// Layer norm: each list scaled to average 0 and spread 1, then by learned weights
static struct { float *out; const float *in; const Norm *nm; int d, n; } ln;
static void ln_part(int part, void *unused) {
    (void)unused;
    for (int t = part * 16; t < ln.n && t < part * 16 + 16; t++) {
        const float *x = ln.in + (u64)t * ln.d;
        float *o = ln.out + (u64)t * ln.d, mean = 0, var = 0;
        for (int i = 0; i < ln.d; i++) mean += x[i];
        mean /= ln.d;
        for (int i = 0; i < ln.d; i++) var += (x[i] - mean) * (x[i] - mean);
        float inv = (float)(1 / m_sqrt(var / ln.d + 1e-5));
        for (int i = 0; i < ln.d; i++) o[i] = (x[i] - mean) * inv * ln.nm->w[i] + ln.nm->b[i];
    }
}
static void layer_norm(float *out, const float *in, const Norm *nm, int d, int n) {
    ln.out = out; ln.in = in; ln.nm = nm; ln.d = d; ln.n = n;
    parallel(ln_part, (n + 15) / 16, 0);
}
static struct { float *x; u64 n; } gl;
static void gelu_part(int part, void *unused) {
    (void)unused;
    u64 a = (u64)part * 65536, b = a + 65536 < gl.n ? a + 65536 : gl.n;
    for (u64 i = a; i < b; i++) gl.x[i] = gelu(gl.x[i]);
}
static void gelu_all(float *x, u64 n) { gl.x = x; gl.n = n; parallel(gelu_part, (int)((n + 65535) / 65536), 0); }

// Attention, head by head: each query list q[i] scores every key k[j] (their dot product,
// scaled), the scores become shares adding up to 1 (softmax), and out[i] is the values v[j]
// mixed in those shares. causal >= 0: query i only sees keys up to causal + i.
enum { QB = 16 };
static float *scratch;                      // scores, for each part
static struct { float *out; const float *q, *k, *v; int nq, nk, heads, hd, d, causal; } at;
static void attn_part(int part, void *unused) {
    (void)unused;
    int qblocks = (at.nq + QB - 1) / QB, h = part / qblocks, qb = part % qblocks;
    float *s = scratch + (u64)part * (at.nk + 16), scale = (float)(1 / m_sqrt(at.hd));
    for (int i = qb * QB; i < at.nq && i < qb * QB + QB; i++) {
        const float *q = at.q + (u64)i * at.d + h * at.hd;
        float qr[256];
        if (emu16 && at.hd <= 256) { for (int c = 0; c < at.hd; c++) qr[c] = r16(q[c]); q = qr; }
        int nk = at.causal >= 0 ? at.causal + i + 1 : at.nk;
        float big = NEG_INF, sum = 0;
        for (int j = 0; j < nk; j++) { s[j] = dot(q, at.k + (u64)j * at.d + h * at.hd, at.hd) * scale; if (s[j] > big) big = s[j]; }
        for (int j = 0; j < nk; j++) { s[j] = fast_exp(s[j] - big); sum += s[j]; }
        float *o = at.out + (u64)i * at.d + h * at.hd;
        for (int c = 0; c < at.hd; c++) o[c] = 0;
        for (int j = 0; j < nk; j++) add_scaled(o, s[j] / sum, at.v + (u64)j * at.d + h * at.hd, at.hd);
    }
}
static void attention(float *out, const float *q, const float *k, const float *v, int nq, int nk, int heads, int d, int causal) {
    at.out = out; at.q = q; at.k = k; at.v = v; at.nq = nq; at.nk = nk; at.heads = heads;
    at.d = d; at.hd = d / heads; at.causal = causal;
    parallel(attn_part, heads * ((nq + QB - 1) / QB), 0);
}

// ================================================================ 2b. the GPU (-gpu)
// The matrix multiplies, nearly all of the work, run on the NVIDIA GPU with our tensor-core
// program k_gemm_f16_hmma (src/drivers/gpu/nvidia/whisper_sm86.asm, built on llm.asm's GEMM):
// the model's own 16-bit weights times the inputs rounded to 16 bits, summed in 32 bits, which
// is what whisper.cpp does on the CPU too. Everything else stays on our CPU. The weights are
// copied into video memory once, the encoder's first; any that don't fit stay on the CPU.
// -gpu-cpu does the same rounding on the CPU, to test without the GPU.
//   A row of weights, as the program wants it: K 16-bit numbers, K padded to a multiple of 32
//   with zeros; the rows padded to a multiple of 64. The inputs: B rows of K 32-bit floats.
static int kp32(int k) { return (k + 31) & ~31; }
static int mpad(int m) { return (m + 63) & ~63; }
static u64 wstride(int k) { return (u64)kp32(k) * 2; }
static u64 wbytes(const Mat *m) { return ((u64)mpad(m->rows) * wstride(m->cols) + 255) & ~255ull; }
static double gpu_secs;                     // time spent in matmuls on the GPU
static float *x_cpu;                        // (-gpu-cpu) the inputs, rounded to 16 bits

#ifdef WHISPER_GPU
#include "../../drivers/gpu/nvidia/nvidia.h"
extern u8 whisper_kernels_start[], whisper_kernels_end[], k_gemm_f16_hmma[];
static char logbuf[32768];                  // the driver's log: /home/gpu-log.txt
static UINTN loglen;
static int log_quiet;
void nv_say(const char *s) {
    if (!log_quiet) { con_attr(0x08); print("  %s\n", s); con_attr(0x07); }
    while (*s && loglen < sizeof logbuf - 2) logbuf[loglen++] = *s++;
    if (loglen < sizeof logbuf - 1) logbuf[loglen++] = '\n';
    write_file("/home/gpu-log.txt", logbuf, loglen);
}
void nv_val(const char *label, u64 v) {
    char line[200];
    int n = 0;
    while (*label && n < 170) line[n++] = *label++;
    line[n++] = ':'; line[n++] = ' '; line[n++] = '0'; line[n++] = 'x';
    int sh = 60;
    while (sh && !(v >> sh & 15)) sh -= 4;
    for (; sh >= 0; sh -= 4) line[n++] = "0123456789abcdef"[v >> sh & 15];
    line[n] = 0;
    nv_say(line);
}
static u64 prog_va, prog_size;              // the GEMM program, in video memory
static u8 *g_stage, *g_state;               // our memory the GPU reads and writes
static float *g_x, *g_y;
static u64 v_x, v_w, v_used, v_cap;         // video memory: the inputs; the weights
static u64 stage_bytes;
// Starts the GPU; room for the inputs and outputs, and for up to `weights` bytes of weights
static int gpu_start_hw(u64 weights, u64 max_x, u64 max_y) {
    static NV nv;
    static MSGQ q;
    con_attr(0x0f); print("Starting the NVIDIA GPU (log: /home/gpu-log.txt)\n"); con_attr(0x07);
    log_quiet = 1;
    nv_say("TryonOS whisper");
    if (!nv_open(&nv) || !nv_start(&nv, &q)) {
        print("whisper: the GPU didn't start (see /home/gpu-log.txt); turn the laptop fully off and on to try again\n");
        return 0;
    }
    u64 code = (u64)(whisper_kernels_end - whisper_kernels_start);
    stage_bytes = 64 << 20;
    g_stage = nv_sys_alloc(stage_bytes); g_state = nv_sys_alloc(4096);
    g_x = (float *)nv_sys_alloc(max_x); g_y = (float *)nv_sys_alloc(max_y);
    u64 v_code = nv_vram_alloc((code + 4095) & ~4095ull);
    v_x = nv_vram_alloc(max_x);
    if (!g_stage || !g_state || !g_x || !g_y || !v_code || !v_x) {
        print("whisper: not enough memory for the GPU's buffers\n");
        return 0;
    }
    u64 room = nv_vram_free(), spare = 64 << 20;  // (some left over, for the driver)
    v_cap = room > spare ? room - spare : 0;
    if (v_cap > weights) v_cap = weights;
    v_cap &= ~0xffffull;
    v_w = v_cap ? nv_vram_alloc(v_cap) : 0;
    if (!v_w) { print("whisper: the GPU has no memory left for the model\n"); return 0; }
    v_used = 0;
    memcpy(g_stage, whisper_kernels_start, code);
    if (!nv_copy(v_code, (u64)g_stage, (code + 255) & ~255ull)) return 0;
    u64 off = (u64)(k_gemm_f16_hmma - whisper_kernels_start);
    prog_va = v_code + off;
    prog_size = code - off < 16384 ? code - off : 16384;
    return 1;
}
// Rows r0..r1 of m as the program wants them, into dst
static void pack_rows(const Mat *m, int r0, int r1, u8 *dst) {
    u64 st = wstride(m->cols), rb = (u64)m->cols * (m->type ? 2 : 4);
    for (int r = r0; r < r1; r++) {
        u8 *row = dst + (u64)(r - r0) * st;
        memset(row, 0, st);
        if (r >= m->rows) continue;
        const u8 *src = m->w + (u64)r * rb;
        if (m->type == 1) { memcpy(row, src, (u64)m->cols * 2); continue; }
        for (int c = 0; c < m->cols; c++) { float w; memcpy(&w, src + c * 4, 4); u16 h = to_f16(w); memcpy(row + c * 2, &h, 2); }
    }
}
// m into video memory, through g_stage; 0 if it doesn't fit (then it stays on the CPU)
static int gpu_upload(Mat *m) {
    u64 st = wstride(m->cols), rows_per = stage_bytes / st;
    int mp = mpad(m->rows);
    if (v_used + wbytes(m) > v_cap) return 0;
    u64 at = v_w + v_used;
    for (int r = 0; r < mp; r += (int)rows_per) {
        int r1 = r + (int)rows_per < mp ? r + (int)rows_per : mp;
        pack_rows(m, r, r1, g_stage);
        if (!nv_copy(at + (u64)r * st, (u64)g_stage, (u64)(r1 - r) * st)) return 0;
    }
    m->gva = at; m->gpu = 1;
    v_used += wbytes(m);
    return 1;
}
#endif

static int gpu_matmul(float *out, const Mat *m, const float *b, const float *x, int n) {
    u64 t0 = time_us();
    if (gpu_mode == 2) {                    // -gpu-cpu: the GPU's rounding, our CPU's math
        for (u64 i = 0; i < (u64)n * m->cols; i++) x_cpu[i] = r16(x[i]);
        gpu_mode = 0; matmul(out, m, b, x_cpu, n); gpu_mode = 2;
        gpu_secs += (time_us() - t0) / 1e6;
        return 1;
    }
#ifdef WHISPER_GPU
    int kp = kp32(m->cols), mp = mpad(m->rows);
    if (kp == m->cols) memcpy(g_x, x, (u64)n * kp * 4);
    else for (int t = 0; t < n; t++) {
        memcpy(g_x + (u64)t * kp, x + (u64)t * m->cols, (u64)m->cols * 4);
        memset(g_x + (u64)t * kp + m->cols, 0, (u64)(kp - m->cols) * 4);
    }
    if (!nv_copy(v_x, (u64)g_x, ((u64)n * kp * 4 + 255) & ~255ull)) goto fail;
    *(volatile u32 *)(g_state + 16) = (u32)n;
    struct { u64 y, w, x, state; u32 m, k, stride, add, ldy, swizzle; } a = {
        (u64)g_y, m->gva, v_x, (u64)g_state, (u32)mp, (u32)kp, (u32)wstride(m->cols), 0, 0, 0 };
    if (!nv_launch(prog_va, (u32)prog_size, (u32)(mp / 64), (u32)((n + 63) / 64), 128, 128, 0x4000, 17, &a, sizeof a)) goto fail;
    for (int t = 0; t < n; t++) {
        const float *y = g_y + (u64)t * mp;
        float *o = out + (u64)t * m->rows;
        if (b) for (int r = 0; r < m->rows; r++) o[r] = y[r] + b[r];
        else memcpy(o, y, (u64)m->rows * 4);
    }
    gpu_secs += (time_us() - t0) / 1e6;
    return 1;
fail:
    print("\nwhisper: the GPU stopped answering (see /home/gpu-log.txt); going on with the CPU\n");
    gpu_mode = 0;
#endif
    return 0;
}

// ================================================================ 3. sound -> mel picture
enum { RATE = 16000, HOP = 160, FRAME = 400, WINDOW = 3000 };   // a window: 30 s, 3000 frames
static float *mel;                          // [mels][n_len]
static int n_len, n_len_org;                // frames, with the 30 s of quiet added; and without
static float hann[FRAME], cos_t[FRAME], sin_t[FRAME];
static float *pcm;                          // the sound, padded
static u64 npad;

static void dft(const float *in, int n, float *out) {
    int step = FRAME / n;
    for (int k = 0; k < n; k++) {
        float re = 0, im = 0;
        for (int j = 0; j < n; j++) { int a = (k * j * step) % FRAME; re += in[j] * cos_t[a]; im -= in[j] * sin_t[a]; }
        out[k * 2] = re; out[k * 2 + 1] = im;
    }
}
// The fast Fourier transform: halves while it can (400 -> 200 -> 100 -> 50 -> 25), then plain
static void fft(const float *in, int n, float *out, float *tmp) {
    if (n == 1) { out[0] = in[0]; out[1] = 0; return; }
    if (n % 2) { dft(in, n, out); return; }
    int h = n / 2, step = FRAME / n;
    float *even = tmp, *odd = tmp + h, *fe = tmp + n, *fo = tmp + 2 * n, *rest = tmp + 3 * n;
    for (int i = 0; i < h; i++) { even[i] = in[2 * i]; odd[i] = in[2 * i + 1]; }
    fft(even, h, fe, rest);
    fft(odd, h, fo, rest);
    for (int k = 0; k < h; k++) {
        float re = cos_t[k * step], im = -sin_t[k * step];
        float ro = fo[2 * k], io = fo[2 * k + 1];
        out[2 * k] = fe[2 * k] + re * ro - im * io;
        out[2 * k + 1] = fe[2 * k + 1] + re * io + im * ro;
        out[2 * (k + h)] = fe[2 * k] - re * ro + im * io;
        out[2 * (k + h) + 1] = fe[2 * k + 1] - re * io - im * ro;
    }
}
enum { MEL_PARTS = 256 };
static float *mel_tmp;                      // [MEL_PARTS][8192]
static void mel_part(int part, void *unused) {
    (void)unused;
    float *in = mel_tmp + (u64)part * 8192, *out = in + FRAME, *pw = out + 2 * FRAME, *tmp = pw + 256;
    int per = (n_len + MEL_PARTS - 1) / MEL_PARTS;
    for (int i = part * per; i < n_len && i < part * per + per; i++) {
        for (int j = 0; j < FRAME; j++) in[j] = hann[j] * pcm[(u64)i * HOP + j];
        fft(in, FRAME, out, tmp);
        for (int j = 0; j < n_fft; j++) pw[j] = out[2 * j] * out[2 * j] + out[2 * j + 1] * out[2 * j + 1];
        for (int m = 0; m < hp.mels; m++) {
            double s = 0;
            const float *f = filters + (u64)m * n_fft;
            for (int j = 0; j < n_fft; j++) s += pw[j] * f[j];
            mel[(u64)m * n_len + i] = (float)(m_log(s > 1e-10 ? s : 1e-10) * 0.4342944819);
        }
    }
}
static int make_mel(const float *s, u64 n) {
    for (int i = 0; i < FRAME; i++) {
        hann[i] = (float)(0.5 * (1 - m_cos(2 * 3.14159265358979 * i / FRAME)));
        cos_t[i] = (float)m_cos(2 * 3.14159265358979 * i / FRAME);
        sin_t[i] = (float)m_sin(2 * 3.14159265358979 * i / FRAME);
    }
    // 200 samples reflected at the start, then 30 s of quiet and 200 more at the end
    npad = n + RATE * 30 + FRAME;
    if (mel) { free_big(mel); mel = 0; }      // (whisperd makes one for each piece of speech)
    pcm = alloc_big(npad * 4);
    if (!pcm) return 0;
    memset(pcm, 0, npad * 4);
    memcpy(pcm + FRAME / 2, s, n * 4);
    for (int i = 0; i < FRAME / 2 && (u64)(i + 1) < n; i++) pcm[FRAME / 2 - 1 - i] = s[i + 1];
    n_len = (int)((npad - FRAME) / HOP);
    n_len_org = (int)(1 + (n + FRAME / 2 - FRAME) / HOP);
    mel = alloc_big((u64)hp.mels * n_len * 4);
    mel_tmp = alloc_big((u64)MEL_PARTS * 8192 * 4);
    if (!mel || !mel_tmp) return 0;
    parallel(mel_part, MEL_PARTS, 0);
    float big = NEG_INF;
    for (u64 i = 0; i < (u64)hp.mels * n_len; i++) if (mel[i] > big) big = mel[i];
    big -= 8;
    for (u64 i = 0; i < (u64)hp.mels * n_len; i++) mel[i] = ((mel[i] < big ? big : mel[i]) + 4) / 4;
    free_big(pcm); free_big(mel_tmp);
    return 1;
}

// ================================================================ 4. the encoder
static float *e_im, *e_c1, *e_x, *e_h, *e_q, *e_k, *e_v, *e_a, *e_m;   // working lists
static float **cross_k, **cross_v;          // per decoder layer: the encoder's output as keys and values

// The 30 s window from mel frame `seek`: into cross_k and cross_v for the decoder
static void encode(int seek) {
    int E = hp.audio_state, M = hp.mels, n1 = 2 * hp.audio_ctx, n = hp.audio_ctx;
    // conv1: each frame with its neighbours (3 frames of every band) -> E numbers; GELU
    for (int t = 0; t < n1; t++)
        for (int c = 0; c < M; c++)
            for (int k = 0; k < 3; k++) {
                int f = t + k - 1;
                e_im[((u64)t * M + c) * 3 + k] = f < 0 || f >= n1 || seek + f >= n_len ? 0 : mel[(u64)c * n_len + seek + f];
            }
    linear(e_c1, &conv1, e_im, n1);
    gelu_all(e_c1, (u64)n1 * E);
    // conv2: every second frame, with its neighbours -> E numbers; GELU; plus where it is
    for (int t = 0; t < n; t++)
        for (int c = 0; c < E; c++)
            for (int k = 0; k < 3; k++) {
                int f = 2 * t + k - 1;
                e_m[((u64)t * E + c) * 3 + k] = f < 0 || f >= n1 ? 0 : e_c1[(u64)f * E + c];
            }
    linear(e_x, &conv2, e_m, n);
    gelu_all(e_x, (u64)n * E);
    for (u64 i = 0; i < (u64)n * E; i++) e_x[i] += enc_pos[i];
    for (int l = 0; l < hp.audio_layer; l++) {
        Layer *L = &enc[l];
        layer_norm(e_h, e_x, &L->attn_ln, E, n);
        linear(e_q, &L->q, e_h, n);
        linear(e_k, &L->k, e_h, n);
        linear(e_v, &L->v, e_h, n); round16(e_k, (u64)n * E); round16(e_v, (u64)n * E);
        attention(e_a, e_q, e_k, e_v, n, n, hp.audio_head, E, -1);
        linear(e_h, &L->o, e_a, n);
        for (u64 i = 0; i < (u64)n * E; i++) e_x[i] += e_h[i];
        layer_norm(e_h, e_x, &L->mlp_ln, E, n);
        linear(e_m, &L->m0, e_h, n);
        gelu_all(e_m, (u64)n * 4 * E);
        linear(e_h, &L->m2, e_m, n);
        for (u64 i = 0; i < (u64)n * E; i++) e_x[i] += e_h[i];
    }
    layer_norm(e_h, e_x, &ln_post, E, n);
    for (int l = 0; l < hp.text_layer; l++) {
        linear(cross_k[l], &dec[l].ck, e_h, n);
        linear(cross_v[l], &dec[l].cv, e_h, n); round16(cross_k[l], (u64)n * hp.text_state); round16(cross_v[l], (u64)n * hp.text_state);
    }
}

// ================================================================ 5. the decoder
static float *d_x, *d_h, *d_q, *d_a, *d_m, *kc, *vc, *logits, *logits_sot, *d_last;

// Reads tokens tok[0..n) at positions pos..: leaves the scores for the next token after the
// last one in logits (and after token number `also` in logits_sot, if also >= 0)
static void decode(const int *tok, int n, int pos, int also) {
    int D = hp.text_state, C = hp.text_ctx;
    u64 rb = (u64)D * (tok_emb.type ? 2 : 4);
    for (int i = 0; i < n; i++) {
        const u8 *row = tok_emb.w + (u64)tok[i] * rb;
        for (int c = 0; c < D; c++) {
            float w;
            if (tok_emb.type) { u16 h; memcpy(&h, row + c * 2, 2); w = f16[h]; } else memcpy(&w, row + c * 4, 4);
            d_x[(u64)i * D + c] = w + dec_pos[(u64)(pos + i) * D + c];
        }
    }
    for (int l = 0; l < hp.text_layer; l++) {
        Layer *L = &dec[l];
        float *K = kc + (u64)l * C * D, *V = vc + (u64)l * C * D;
        layer_norm(d_h, d_x, &L->attn_ln, D, n);
        linear(d_q, &L->q, d_h, n);
        linear(K + (u64)pos * D, &L->k, d_h, n);
        linear(V + (u64)pos * D, &L->v, d_h, n); round16(K + (u64)pos * D, (u64)n * D); round16(V + (u64)pos * D, (u64)n * D);
        attention(d_a, d_q, K, V, n, pos + n, hp.text_head, D, pos);
        linear(d_h, &L->o, d_a, n);
        for (u64 i = 0; i < (u64)n * D; i++) d_x[i] += d_h[i];
        layer_norm(d_h, d_x, &L->cross_ln, D, n);
        linear(d_q, &L->cq, d_h, n);
        attention(d_a, d_q, cross_k[l], cross_v[l], n, hp.audio_ctx, hp.text_head, D, -1);
        linear(d_h, &L->co, d_a, n);
        for (u64 i = 0; i < (u64)n * D; i++) d_x[i] += d_h[i];
        layer_norm(d_h, d_x, &L->mlp_ln, D, n);
        linear(d_m, &L->m0, d_h, n);
        gelu_all(d_m, (u64)n * 4 * D);
        linear(d_h, &L->m2, d_m, n);
        for (u64 i = 0; i < (u64)n * D; i++) d_x[i] += d_h[i];
    }
    layer_norm(d_last, d_x + (u64)(n - 1) * D, &dec_ln, D, 1);
    matmul(logits, &tok_emb, 0, d_last, 1);
    if (also >= 0) {
        layer_norm(d_last, d_x + (u64)also * D, &dec_ln, D, 1);
        matmul(logits_sot, &tok_emb, 0, d_last, 1);
    }
}

// ================================================================ 6. tokens
// The special tokens come after the text ones; multilingual models have one more text token
// (and large-v3 one more language), which moves them along.
static int t_eot, t_sot, t_translate, t_transcribe, t_solm, t_prev, t_nosp, t_not, t_beg, t_space;
static int multilingual, nlangs;
static const char *langs[] = { "en", "zh", "de", "es", "ru", "ko", "fr", "ja", "pt", "tr", "pl", "ca", "nl",
    "ar", "sv", "it", "id", "hi", "fi", "vi", "he", "uk", "el", "ms", "cs", "ro", "da", "hu", "ta", "no",
    "th", "ur", "hr", "bg", "lt", "la", "mi", "ml", "cy", "sk", "te", "fa", "lv", "bn", "sr", "az", "sl",
    "kn", "et", "mk", "br", "eu", "is", "hy", "ne", "mn", "bs", "kk", "sq", "sw", "gl", "mr", "pa", "si",
    "km", "sn", "yo", "so", "af", "oc", "ka", "be", "tg", "sd", "gu", "am", "yi", "lo", "uz", "fo", "ht",
    "ps", "tk", "nn", "mt", "sa", "lb", "my", "bo", "tl", "mg", "as", "tt", "haw", "ln", "ha", "ba", "jw",
    "su", "yue" };
static void tokens_init(void) {
    multilingual = hp.vocab >= 51865;
    nlangs = hp.vocab - 51765 - multilingual;
    t_eot = 50256; t_sot = 50257; t_translate = 50357; t_transcribe = 50358;
    t_solm = 50359; t_prev = 50360; t_nosp = 50361; t_not = 50362; t_beg = 50363;
    if (multilingual) {
        int dt = nlangs - 98;
        t_eot++; t_sot++;
        t_translate += dt; t_transcribe += dt; t_solm += dt; t_prev += dt; t_nosp += dt; t_not += dt; t_beg += dt;
    }
    t_space = -1;
    for (int i = 0; i < nwords && i < t_eot; i++) if (word_len[i] == 1 && file[word_at[i]] == ' ') { t_space = i; break; }
}
static int lang_index(const char *code) {
    for (int i = 0; i < nlangs && i < (int)(sizeof langs / sizeof *langs); i++) if (seq(langs[i], code)) return i;
    return -1;
}

// ================================================================ 7. picking each token
static u64 seed = 1;
static double rnd(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (seed >> 11) * (1.0 / 9007199254740992.0); }

// The rules about time stamps (as OpenAI's and whisper.cpp's code have them), then the best
// token, or one picked by chance at temperature > 0. *lp: how sure it was (log of its chance).
// (applies the rules to l; the log of the sum of the chances, before text was ruled out)
static double rules(float *l, const int *got, int ngot) {
    int nv = hp.vocab;
    l[t_not] = l[t_sot] = l[t_solm] = l[t_prev] = l[t_nosp] = l[t_translate] = l[t_transcribe] = NEG_INF;
    if (multilingual) for (int i = 0; i < nlangs; i++) l[t_sot + 1 + i] = NEG_INF;
    if (!ngot) {                            // first: a time stamp, within the first second
        for (int i = 0; i < t_beg; i++) l[i] = NEG_INF;
        for (int i = t_beg + 51; i < nv; i++) l[i] = NEG_INF;
        if (t_space >= 0) l[t_space] = NEG_INF;
    }
    int last_ts = ngot > 0 && got[ngot - 1] >= t_beg, before_ts = ngot < 2 || got[ngot - 2] >= t_beg;
    if (last_ts) {
        if (before_ts) for (int i = t_beg; i < nv; i++) l[i] = NEG_INF;   // two in a row: now text
        else for (int i = 0; i < t_eot; i++) l[i] = NEG_INF;               // a sentence ended: a time next
    }
    for (int i = ngot - 1; i >= 0; i--) if (got[i] >= t_beg) {             // time never goes back
        for (int j = t_beg; j < got[i]; j++) l[j] = NEG_INF;
        break;
    }
    // When time stamps are likelier, all together, than any one text token: a time stamp
    float big = NEG_INF;
    for (int i = 0; i < nv; i++) if (l[i] > big) big = l[i];
    double sum = 0;
    for (int i = 0; i < nv; i++) sum += l[i] > NEG_INF / 2 ? fast_exp(l[i] - big) : 0;
    double lse = big + m_log(sum), ts_sum = 0;
    float text_best = NEG_INF;
    for (int i = t_beg; i < nv; i++) ts_sum += l[i] > NEG_INF / 2 ? fast_exp(l[i] - big) : 0;
    for (int i = 0; i < t_beg; i++) if (l[i] > text_best) text_best = l[i];
    if (ts_sum > 0 && big + m_log(ts_sum) > text_best) for (int i = 0; i < t_beg; i++) l[i] = NEG_INF;
    return lse;
}
static int pick(float *l, const int *got, int ngot, double temp, int window_end_ts, double *lp) {
    int nv = hp.vocab;
    (void)window_end_ts;
    double lse = rules(l, got, ngot);
    int best = 0;
    for (int i = 1; i < nv; i++) if (l[i] > l[best]) best = i;
    if (temp > 0) {                         // by chance, sharper the lower temp is
        double s = 0, r;
        for (int i = 0; i < nv; i++) s += l[i] > NEG_INF / 2 ? m_exp((l[i] - l[best]) / temp) : 0;
        r = rnd() * s;
        for (int i = 0; i < nv; i++) {
            if (l[i] <= NEG_INF / 2) continue;
            r -= m_exp((l[i] - l[best]) / temp);
            if (r <= 0) { best = i; break; }
        }
    }
    *lp = l[best] - lse;
    return best;
}

// ================================================================ 7b. beam search
// The default (-greedy turns it off): 5 versions of the window's text grow side by side; at
// each step the 5 likeliest go on, and the finished ones with the best average chance of their
// tokens wins. At temperature > 0 (when a window went wrong): 5 tries by chance, the best kept.
// Each version has its own self-attention cache; all are at the same position, so one decoder
// pass reads the 5 next tokens together.
enum { MAXB = 5, MAXT = 232 };
typedef struct { int tok[MAXT]; int n, last_ts, cache, parent, failed; double sum; } Seq;
static float *kcs[MAXB], *vcs[MAXB], *lgs;  // the caches; the scores for each version's next token
static int beam_size = MAXB;
static int quiet;                           // whisperd: nothing on the screen, keys left for the shell

// Reads token tok[i] of version i (cache cache[i]), all at position pos: scores into lgs
static void decode_multi(const int *tok, const int *cache, int ns, int pos) {
    int D = hp.text_state, C = hp.text_ctx;
    u64 rb = (u64)D * (tok_emb.type ? 2 : 4);
    for (int i = 0; i < ns; i++) {
        const u8 *row = tok_emb.w + (u64)tok[i] * rb;
        for (int c = 0; c < D; c++) {
            float w;
            if (tok_emb.type) { u16 h; memcpy(&h, row + c * 2, 2); w = f16[h]; } else memcpy(&w, row + c * 4, 4);
            d_x[(u64)i * D + c] = w + dec_pos[(u64)pos * D + c];
        }
    }
    for (int l = 0; l < hp.text_layer; l++) {
        Layer *L = &dec[l];
        u64 lo = (u64)l * C * D, at = lo + (u64)pos * D;
        layer_norm(d_h, d_x, &L->attn_ln, D, ns);
        linear(d_q, &L->q, d_h, ns);
        linear(d_a, &L->k, d_h, ns);
        for (int i = 0; i < ns; i++) { memcpy(kcs[cache[i]] + at, d_a + (u64)i * D, (u64)D * 4); round16(kcs[cache[i]] + at, D); }
        linear(d_a, &L->v, d_h, ns);
        for (int i = 0; i < ns; i++) { memcpy(vcs[cache[i]] + at, d_a + (u64)i * D, (u64)D * 4); round16(vcs[cache[i]] + at, D); }
        for (int i = 0; i < ns; i++)
            attention(d_a + (u64)i * D, d_q + (u64)i * D, kcs[cache[i]] + lo, vcs[cache[i]] + lo, 1, pos + 1, hp.text_head, D, pos);
        linear(d_h, &L->o, d_a, ns);
        for (u64 i = 0; i < (u64)ns * D; i++) d_x[i] += d_h[i];
        layer_norm(d_h, d_x, &L->cross_ln, D, ns);
        linear(d_q, &L->cq, d_h, ns);
        attention(d_a, d_q, cross_k[l], cross_v[l], ns, hp.audio_ctx, hp.text_head, D, -1);
        linear(d_h, &L->co, d_a, ns);
        for (u64 i = 0; i < (u64)ns * D; i++) d_x[i] += d_h[i];
        layer_norm(d_h, d_x, &L->mlp_ln, D, ns);
        linear(d_m, &L->m0, d_h, ns);
        gelu_all(d_m, (u64)ns * 4 * D);
        linear(d_h, &L->m2, d_m, ns);
        for (u64 i = 0; i < (u64)ns * D; i++) d_x[i] += d_h[i];
    }
    layer_norm(d_last, d_x, &dec_ln, D, ns);
    matmul(lgs, &tok_emb, 0, d_last, ns);
}
static void copy_cache(int to, int from, int rows) {
    int D = hp.text_state, C = hp.text_ctx;
    for (int l = 0; l < hp.text_layer; l++) {
        memcpy(kcs[to] + (u64)l * C * D, kcs[from] + (u64)l * C * D, (u64)rows * D * 4);
        memcpy(vcs[to] + (u64)l * C * D, vcs[from] + (u64)l * C * D, (u64)rows * D * 4);
    }
}
// Where the window's sentences end: result (tokens kept), delta (how far the window moves)
static void settle(const int *g, int n, int *result, int *delta) {
    *result = 0; *delta = WINDOW;
    for (int j = 0; j < n; j++) if (g[j] >= t_beg) { *delta = 2 * (g[j] - t_beg); *result = j + 1; }
    // text after the last time stamp with no sentence closed at all: keep it, as one sentence
    // to the end of the window
    int closed = 0;
    for (int j = 1; j < *result; j++) if (g[j] >= t_beg && g[j - 1] < t_beg) closed = 1;
    if (!closed && n > *result) { *result = n; *delta = WINDOW; }
}
// One window's text, by beam search (temp 0) or the best of 5 tries (temp > 0), after the
// prompt (np tokens, in cache 0, its scores in logits). 0: a key stopped it.
static Seq live_a[MAXB], live_b[MAXB], fin[16];
static int search(double temp, int np, int seek, int *got, int *ngot, double *sum_lp, int *failed) {
    int C = hp.text_ctx, nv = hp.vocab, max = C / 2 - 4, nb = beam_size, sample = temp > 0;
    Seq *live = live_a, *next = live_b;
    int nl = sample ? nb : 1, nf = 0;
    for (int s = 1; s < nl; s++) copy_cache(s, 0, np);
    for (int s = 0; s < nl; s++) { live[s].n = 0; live[s].last_ts = -1; live[s].cache = s; live[s].sum = 0; live[s].failed = 0; }
    for (int i = 0; i < max && nl > 0; i++) {
        int k = quiet ? -1 : pollkey();   // (whisperd: keys are the shell's)
        if (k == K_ESC || k == 'q' || k == CTRL('c')) return 0;
        int pos = np + i;
        if (i == 0) for (int s = 0; s < nl; s++) memcpy(lgs + (u64)s * nv, logits, (u64)nv * 4);
        else {
            int tk[MAXB], ca[MAXB];
            for (int s = 0; s < nl; s++) { tk[s] = live[s].tok[live[s].n - 1]; ca[s] = live[s].cache; }
            decode_multi(tk, ca, nl, pos - 1);
        }
        struct { double score; int parent, tok; } cand[MAXB * (MAXB + 1)];
        int nc = 0;
        for (int s = 0; s < nl; s++) {
            float *l = lgs + (u64)s * nv;
            if (sample) {
                double lp;
                int t = pick(l, live[s].tok, live[s].n, temp, 0, &lp);
                cand[nc].score = live[s].sum + lp; cand[nc].parent = s; cand[nc].tok = t; nc++;
                continue;
            }
            double lse = rules(l, live[s].tok, live[s].n);
            for (int j = 0; j < nb + 1; j++) {           // its nb + 1 likeliest tokens
                int best = -1;
                for (int t = 0; t < nv; t++) if (l[t] > NEG_INF / 2 && (best < 0 || l[t] > l[best])) best = t;
                if (best < 0) break;
                cand[nc].score = live[s].sum + (l[best] - lse); cand[nc].parent = s; cand[nc].tok = best; nc++;
                l[best] = NEG_INF;
            }
        }
        if (!sample)                                     // likeliest first
            for (int a = 1; a < nc; a++)
                for (int b = a; b > 0 && cand[b].score > cand[b - 1].score; b--) {
                    double sc = cand[b].score; int p = cand[b].parent, t = cand[b].tok;
                    cand[b] = cand[b - 1]; cand[b - 1].score = sc; cand[b - 1].parent = p; cand[b - 1].tok = t;
                }
        int nn = 0;
        for (int c = 0; c < nc && nn < nb; c++) {
            Seq *p = &live[cand[c].parent];
            int t = cand[c].tok, last = t >= t_beg ? t : p->last_ts;
            int end_eot = t == t_eot, end_audio = last >= 0 && seek + 2 * (last - t_beg) + 10 >= n_len_org;
            int end_max = i == max - 1 || pos + 1 >= C;
            Seq *q = end_eot || end_audio || end_max ? (nf < 16 ? &fin[nf++] : 0) : &next[nn++];
            if (!q) continue;
            memcpy(q->tok, p->tok, (u64)p->n * 4);
            q->n = p->n;
            if (!end_eot) q->tok[q->n++] = t;
            q->last_ts = last; q->sum = cand[c].score; q->failed = end_max; q->parent = cand[c].parent;
        }
        // The caches: a version keeps its parent's, or a copy if its parent has another child
        int claimed[MAXB] = { 0 };
        for (int s = 0; s < nn; s++) {
            int pc = live[next[s].parent].cache;
            if (!claimed[pc]) { claimed[pc] = 1; next[s].cache = pc; } else next[s].cache = -1;
        }
        for (int s = 0; s < nn; s++) if (next[s].cache < 0) {
            int f = 0;
            while (claimed[f]) f++;
            claimed[f] = 1;
            copy_cache(f, live[next[s].parent].cache, pos);
            next[s].cache = f;
        }
        Seq *sw = live; live = next; next = sw;
        nl = nn;
        if (!sample && nf >= nb) break;
    }
    if (!nf) for (int s = 0; s < nl && nf < 16; s++) { fin[nf] = live[s]; fin[nf++].failed = 1; }
    if (!nf) { *ngot = 0; *sum_lp = 0; *failed = 1; return 1; }
    int best = 0;
    double best_score = 0;
    for (int f = 0; f < nf; f++) {                       // the best average, the finished ones first
        double sc = fin[f].sum / (fin[f].n ? fin[f].n : 1) - (fin[f].failed ? 1e9 : 0);
        if (f == 0 || sc > best_score) { best = f; best_score = sc; }
    }
    memcpy(got, fin[best].tok, (u64)fin[best].n * 4);
    *ngot = fin[best].n; *sum_lp = fin[best].sum; *failed = fin[best].failed;
    return 1;
}

// ================================================================ 8. reading the .wav
static float *samples;
static u64 nsamples;
static double wav_seconds;
static const char *to_16k(float *mono, u64 frames, u32 rate);
#ifdef MP3
static void decoding(u64 done, u64 len) { print("\rdecoding the mp3... %d%%", (int)(done * 100 / len)); }
static const char *read_mp3(u8 *w, u64 size) {
    if (!mp3_is(w, size)) return "that isn't a .wav or .mp3 file";
    int ch, rate;
    u64 n = mp3_scan(w, size, &ch, &rate);
    if (!n) return "the .mp3 file is damaged (no sound in it)";
    short *pcm = alloc_big(n * ch * 2 + 16);
    float *mono = alloc_big(n * 4 + 4);
    if (!pcm || !mono) return "not enough memory to decode it";
    n = mp3_decode(w, size, pcm, n, decoding);
    print("\r                         \r");
    free_big(w);
    for (u64 i = 0; i < n; i++)
        mono[i] = ch == 1 ? pcm[i] / 32768.0f : (pcm[i * 2] + pcm[i * 2 + 1]) / 65536.0f;
    free_big(pcm);
    return to_16k(mono, n, (u32)rate);
}
#else
static const char *read_mp3(u8 *w, u64 size) {
    (void)size;
    return w[0] == 'I' || w[0] == 0xff ? "mp3 isn't built in (make fetch gets minimp3 and shine, then make)"
        : "that isn't a .wav file (convert it on a Mac: afconvert -f WAVE -d LEI16@16000 -c 1 in.m4a out.wav)";
}
#endif
static const char *read_wav(const char *name) {
    char path[400];
    full_path(name, path);
    i64 size = file_size_abs(path);
    if (size < 0) return "can't find that file";
    u8 *w = alloc_big((u64)size + 16);
    if (!w) return "not enough memory to read it";
    if (!read_abs(path, w, (u64)size, 0)) return "couldn't read it";
    if (size < 12 || !memeq(w, "RIFF", 4) || !memeq(w + 8, "WAVE", 4)) return read_mp3(w, (u64)size);
    int fmt = 0, ch = 0, bits = 0;
    u32 rate = 0;
    u8 *data = 0;
    u64 dlen = 0;
    for (u8 *p = w + 12; p + 8 <= w + size; ) {
        u32 len; memcpy(&len, p + 4, 4);
        u8 *body = p + 8;
        u64 have = (u64)(w + size - body);
        if (memeq(p, "fmt ", 4) && len >= 16) {
            u16 v; memcpy(&v, body, 2); fmt = v;
            memcpy(&v, body + 2, 2); ch = v;
            memcpy(&rate, body + 4, 4);
            memcpy(&v, body + 14, 2); bits = v;
            if (fmt == 0xfffe && len >= 26) { memcpy(&v, body + 24, 2); fmt = v; }
        } else if (memeq(p, "data", 4)) { data = body; dlen = len < have ? len : have; break; }
        p = body + len + (len & 1);
    }
    if (!data || !ch || !rate) return "the .wav file is damaged (no sound in it)";
    if (!((fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (fmt == 3 && bits == 32)))
        return "that kind of .wav isn't supported (use 16-bit: afconvert -f WAVE -d LEI16@16000 -c 1 in.wav out.wav)";
    int bps = bits / 8;
    u64 frames = dlen / ((u64)bps * ch);
    float *mono = alloc_big(frames * 4 + 4);
    if (!mono) return "not enough memory";
    for (u64 i = 0; i < frames; i++) {
        float s = 0;
        for (int c = 0; c < ch; c++) {
            const u8 *q = data + (i * ch + c) * bps;
            float v;
            if (fmt == 3) memcpy(&v, q, 4);
            else if (bits == 8) v = (q[0] - 128) / 128.0f;
            else if (bits == 16) { i16 x; memcpy(&x, q, 2); v = x / 32768.0f; }
            else if (bits == 24) v = (i32)((u32)q[0] << 8 | (u32)q[1] << 16 | (u32)q[2] << 24) / 2147483648.0f;
            else { i32 x; memcpy(&x, q, 4); v = x / 2147483648.0f; }
            s += v;
        }
        mono[i] = s / ch;
    }
    free_big(w);
    return to_16k(mono, frames, rate);
}
static const char *to_16k(float *mono, u64 frames, u32 rate) {    // into samples, at 16 kHz
    wav_seconds = (double)frames / rate;
    if (rate == RATE) { samples = mono; nsamples = frames; return 0; }
    // Another rate: resample to 16 kHz with a windowed-sinc filter (which also removes the
    // pitches too high for 16 kHz, so they don't fold back down as noise)
    double ratio = (double)rate / RATE, fc = ratio > 1 ? 1 / ratio : 1;
    int half = (int)(16 / fc) + 1, res = 256;
    float *table = alloc_big((u64)(half * res + 2) * 4);
    nsamples = (u64)(frames / ratio);
    samples = alloc_big(nsamples * 4 + 4);
    if (!table || !samples) return "not enough memory";
    for (int i = 0; i <= half * res + 1; i++) {
        double d = (double)i / res, x = 3.14159265358979 * fc * d;
        double s = d == 0 ? 1 : m_sin(x) / x, win = d >= half ? 0 : 0.5 + 0.5 * m_cos(3.14159265358979 * d / half);
        table[i] = (float)(fc * s * win);
    }
    for (u64 j = 0; j < nsamples; j++) {
        double t = j * ratio;
        i64 c = (i64)t;
        float s = 0;
        for (i64 i = c - half + 1; i <= c + half; i++) {
            if (i < 0 || (u64)i >= frames) continue;
            double d = t - i;
            if (d < 0) d = -d;
            int k = (int)(d * res + 0.5);
            if (k <= half * res) s += mono[i] * table[k];
        }
        samples[j] = s;
    }
    free_big(mono); free_big(table);
    return 0;
}

// ================================================================ 9. the transcript
static char *outbuf;
static u64 outlen;
static char outname[400];
static u64 outcap = 64 << 20;              // outbuf's size (whisperd's is smaller)
static void out_str(const char *s, int n) {
    if (outlen + n < outcap) { memcpy(outbuf + outlen, s, n); outlen += n; }
}
static void show(const u8 *b, int n) {      // UTF-8 bytes on the screen
    static u32 cp;
    static int need;
    for (int i = 0; i < n; i++) {
        int c = b[i];
        if (need) { cp = cp << 6 | (c & 63); if (--need == 0) putw(cp < 0x10000 ? (CHAR16)cp : '?'); }
        else if (c < 0x80) putch(c);
        else if ((c & 0xE0) == 0xC0) { cp = c & 31; need = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 15; need = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 7; need = 3; }
    }
}
static void stamp(char *s, double t) {      // 01:02:03.400
    u64 ms = (u64)(t * 1000 + 0.5), h = ms / 3600000, m = ms / 60000 % 60, sec = ms / 1000 % 60;
    s[0] = '0' + h / 10 % 10; s[1] = '0' + h % 10; s[2] = ':';
    s[3] = '0' + m / 10; s[4] = '0' + m % 10; s[5] = ':';
    s[6] = '0' + sec / 10; s[7] = '0' + sec % 10; s[8] = '.';
    s[9] = '0' + ms / 100 % 10; s[10] = '0' + ms / 10 % 10; s[11] = '0' + ms % 10; s[12] = 0;
}
static int status_shown;
static void status_clear(void) { if (status_shown) { print("\r                                                            \r"); status_shown = 0; } }
static void segment(double t0, double t1, const int *tok, int n) {
    u8 text[4096];
    int len = 0;
    for (int i = 0; i < n; i++)
        if (tok[i] < nwords && tok[i] < t_eot && len + word_len[tok[i]] < (int)sizeof text) {
            memcpy(text + len, file + word_at[tok[i]], word_len[tok[i]]);
            len += word_len[tok[i]];
        }
    int skip = 0;
    while (skip < len && text[skip] == ' ') skip++;
    if (skip == len) return;
    if (quiet) { out_str((char *)text + skip, len - skip); out_str(" ", 1); return; }   // just the words
    char a[16], b[16], line[48];
    stamp(a, t0); stamp(b, t1);
    scpy(line, "["); scat(line, a); scat(line, " --> "); scat(line, b); scat(line, "]  ");
    status_clear();
    con_attr(0x08); print("%s", line); con_attr(0x07);
    show(text + skip, len - skip);
    putch('\n');
    out_str(line, slen(line)); out_str((char *)text + skip, len - skip); out_str("\n", 1);
    if (outname[0]) write_file(outname, outbuf, outlen);
}

// ================================================================ 10. the models, and starting
static void model_file(char *out, const char *name) {
    scpy(out, "\\models\\ggml-"); scat(out, name); scat(out, ".bin");
}
static int find_model(char *path, const char *want) {
    static const char *order[] = { "small.en", "base.en", "tiny.en", "medium.en", "large-v3", "small", "base", "tiny", "medium", 0 };
    if (want[0]) {
        if (want[0] == '/' || want[0] == '\\' || (slen(want) > 4 && seq(want + slen(want) - 4, ".bin"))) { full_path(want, path); return file_size_abs(path) > 0; }
        char w[80];
        scpy(w, want);
        model_file(path, w); if (file_size_abs(path) > 0) return 1;
        scat(w, ".en"); model_file(path, w); if (file_size_abs(path) > 0) return 1;
        scpy(w, want); scat(w, "-v3"); model_file(path, w); if (file_size_abs(path) > 0) return 1;
        return 0;
    }
    for (int i = 0; order[i]; i++) { model_file(path, order[i]); if (file_size_abs(path) > 0) return 1; }
    return 0;
}
static void list_models(void) {
    static char names[256][64];
    int n = list_dir_abs("\\models", names, 256), any = 0;
    for (int i = 0; i < n; i++) {
        int l = slen(names[i]);
        if (l < 10 || !memeq(names[i], "ggml-", 5) || !seq(names[i] + l - 4, ".bin")) continue;
        char p[200]; scpy(p, "\\models\\"); scat(p, names[i]);
        names[i][l - 4] = 0;
        print("  %-14s ", names[i] + 5); print_size((u64)file_size_abs(p)); print("\n");
        any = 1;
    }
    if (!any) print("whisper: no models in /models (they're ggml-*.bin files from whisper.cpp)\n");
}
static void progress(u64 done) { (void)done; static int dots; if (++dots % 8 == 0) putch('.'); }

// -gpu: the weight matrices into video memory (the encoder's first: it does the most work), or
// just marked (-gpu-cpu); then one real layer's matmul on both, compared, so a GPU that gets it
// wrong can't spoil the text
static Mat *all_mats[600];
static int nmats;
static void add_mat(Mat *m) { if (nmats < 600) all_mats[nmats++] = m; }
static int gpu_setup(void) {
    nmats = 0;                              // (not the convolutions: as whisper.cpp, they stay on the CPU)
    for (int l = 0; l < hp.audio_layer; l++) {
        Layer *L = &enc[l];
        add_mat(&L->q.w); add_mat(&L->k.w); add_mat(&L->v.w); add_mat(&L->o.w); add_mat(&L->m0.w); add_mat(&L->m2.w);
    }
    for (int l = 0; l < hp.text_layer; l++) {
        Layer *L = &dec[l];
        add_mat(&L->q.w); add_mat(&L->k.w); add_mat(&L->v.w); add_mat(&L->o.w); add_mat(&L->m0.w); add_mat(&L->m2.w);
        add_mat(&L->cq.w); add_mat(&L->ck.w); add_mat(&L->cv.w); add_mat(&L->co.w);
    }
    add_mat(&tok_emb);
    u64 weights = 0;
    for (int i = 0; i < nmats; i++) weights += wbytes(all_mats[i]);
    // the biggest inputs and outputs: the encoder's MLP, the decoder's, the vocabulary (1 row)
    int A = hp.audio_ctx, E = hp.audio_state, D = hp.text_state, C = hp.text_ctx;
    u64 x = (u64)A * kp32(4 * E), y = (u64)A * mpad(4 * E);
    if ((u64)C * kp32(4 * D) > x) x = (u64)C * kp32(4 * D);
    if ((u64)C * mpad(4 * D) > y) y = (u64)C * mpad(4 * D);
    if ((u64)mpad(hp.vocab) > y) y = (u64)mpad(hp.vocab);
    x *= 4; y *= 4;
    int on = 0;
    if (gpu_mode == 2) {
        x_cpu = alloc_big(x);
        if (!x_cpu) return 0;
        for (int i = 0; i < nmats; i++) all_mats[i]->gpu = 1;
        on = nmats;
    }
#ifdef WHISPER_GPU
    else {
        if (!gpu_start_hw(weights, x, y)) return 0;
        print("putting the model in the GPU's memory (%u MB)...", weights >> 20);
        for (int i = 0; i < nmats; i++) {
            if (!gpu_upload(all_mats[i])) {
                if (v_used + wbytes(all_mats[i]) <= v_cap) { print("\nwhisper: couldn't copy the model to the GPU\n"); return 0; }
                continue;                   // (didn't fit: this one stays on the CPU)
            }
            on++;
        }
        print("\r                                                            \r");
        if (on < nmats) print("whisper: %u MB of the model fit in the GPU's memory; the rest runs on the CPU\n", v_used >> 20);
    }
#else
    else { print("whisper: this TryonOS was built without the NVIDIA driver (make NVIDIA=1)\n"); return 0; }
#endif
    // The check: encoder layer 0's first MLP matmul, 70 rows (two blocks of 64, one part used)
    Mat *m = &enc[0].m0.w;
    if (!m->gpu) return 0;
    int n = 70;
    float *xs = alloc_big((u64)n * m->cols * 4), *want = alloc_big((u64)n * m->rows * 4), *got = alloc_big((u64)n * m->rows * 4);
    if (!xs || !want || !got) return 0;
    for (u64 i = 0; i < (u64)n * m->cols; i++) xs[i] = (float)(rnd() * 2 - 1);
    int mode = gpu_mode;
    gpu_mode = 0; matmul(want, m, 0, xs, n);
    gpu_mode = mode;
    if (!gpu_matmul(got, m, 0, xs, n)) return 0;
    float bg = 0, diff = 0;
    for (u64 i = 0; i < (u64)n * m->rows; i++) {
        float a = want[i] < 0 ? -want[i] : want[i], d = want[i] - got[i];
        if (d < 0) d = -d;
        if (!(d == d)) d = 1e30f;                                 // (NaN: certainly wrong)
        if (a > bg) bg = a;
        if (d > diff) diff = d;
    }
    int per_10k = bg > 0 ? (int)(diff / bg * 10000) : 10000;
    free_big(xs); free_big(want); free_big(got);
    con_attr(0x08);
    print("GPU check: its answers are within %d.%02d%% of the CPU's", per_10k / 100, per_10k % 100);
    if (per_10k > 100) { con_attr(0x0c); print(": wrong; using the CPU instead\n"); con_attr(0x07); return 0; }
    print("\n");
    con_attr(0x07);
    return 1;
}

static void *big(u64 bytes, int *ok) { void *p = alloc_big(bytes ? bytes : 4); if (!p) *ok = 0; return p; }

// The working memory, once the model is read (the sizes come from it). 1 if it all fit.
static int work_alloc(void) {
    int ok = 1, E = hp.audio_state, D = hp.text_state, A = hp.audio_ctx, C = hp.text_ctx;
    u64 im = (u64)2 * A * hp.mels * 3;
    e_im = big(im * 4, &ok); e_c1 = big((u64)2 * A * E * 4, &ok);
    e_x = big((u64)A * E * 4, &ok); e_h = big((u64)A * E * 4, &ok);
    e_q = big((u64)A * E * 4, &ok); e_k = big((u64)A * E * 4, &ok); e_v = big((u64)A * E * 4, &ok);
    e_a = big((u64)A * E * 4, &ok); e_m = big((u64)A * 4 * E * 4, &ok);
    cross_k = big(sizeof(float *) * hp.text_layer, &ok); cross_v = big(sizeof(float *) * hp.text_layer, &ok);
    for (int l = 0; ok && l < hp.text_layer; l++) { cross_k[l] = big((u64)A * D * 4, &ok); cross_v[l] = big((u64)A * D * 4, &ok); }
    d_x = big((u64)C * D * 4, &ok); d_h = big((u64)C * D * 4, &ok); d_q = big((u64)C * D * 4, &ok);
    d_a = big((u64)C * D * 4, &ok); d_m = big((u64)C * 4 * D * 4, &ok); d_last = big((u64)MAXB * D * 4, &ok);
    kc = big((u64)hp.text_layer * C * D * 4, &ok); vc = big((u64)hp.text_layer * C * D * 4, &ok);
    kcs[0] = kc; vcs[0] = vc;               // (beam search: a cache for each version)
    for (int b = 1; ok && b < beam_size; b++) { kcs[b] = big((u64)hp.text_layer * C * D * 4, &ok); vcs[b] = big((u64)hp.text_layer * C * D * 4, &ok); }
    lgs = big((u64)MAXB * hp.vocab * 4, &ok);
    logits = big((u64)hp.vocab * 4, &ok); logits_sot = big((u64)hp.vocab * 4, &ok);
    int heads = hp.audio_head > hp.text_head ? hp.audio_head : hp.text_head;
    scratch = big((u64)heads * ((A + QB - 1) / QB) * (A + C + 16) * 4, &ok);
    outbuf = big(64 << 20, &ok); emu_x = big((u64)A * 4 * E * 4, &ok);
    return ok;
}

// ================================================================ 11. the whole sound, window by window
// (make_mel first.) The text goes to the screen and outbuf; quiet: just the words, to outbuf.
// Returns 1 if it was stopped (Esc); *done: how far it got, in 10 ms steps.
static int transcribe(int lang_tok, int translate, int debug, int *done) {
    static int prompt[512], got[512], past[512];
    int npast = 0, seek = 0, stopped = 0, C = hp.text_ctx;
    while (seek + 100 < n_len_org && !stopped) {
        {
            char t[16]; stamp(t, seek / 100.0);
            t[8] = 0;
            status_clear();
            if (!quiet) { con_attr(0x08); print("  listening at %s (%d%%)...", t, (int)((u64)seek * 100 / n_len_org)); con_attr(0x07); status_shown = 1; }
        }
        encode(seek);
        if (multilingual && lang_tok < 0) {         // which language: the likeliest language token
            int s = t_sot;
            decode(&s, 1, 0, -1);
            int best = t_sot + 1;
            for (int i = 0; i < nlangs; i++) if (logits[t_sot + 1 + i] > logits[best]) best = t_sot + 1 + i;
            lang_tok = best;
            status_clear();
            if (!quiet) { con_attr(0x08); print("(language: %s)\n", langs[lang_tok - t_sot - 1]); con_attr(0x07); }
        }
        static const double temps[] = { 0, 0.2, 0.4, 0.6, 0.8, 1.0 };
        int ngot = 0, result = 0, delta = WINDOW, silent = 0;
        for (int ti = 0; ti < 6 && !stopped; ti++) {
            int np = 0;
            if (npast && temps[ti] <= 0.5) {
                int take = npast < C / 2 - 1 ? npast : C / 2 - 1;
                prompt[np++] = t_prev;
                for (int i = npast - take; i < npast; i++) prompt[np++] = past[i];
            }
            int sot_at = np;
            prompt[np++] = t_sot;
            if (multilingual) { prompt[np++] = lang_tok; prompt[np++] = translate ? t_translate : t_transcribe; }
            decode(prompt, np, 0, sot_at);
            double nosp = 0;
            {
                float big_ = NEG_INF; double s = 0;
                for (int i = 0; i < hp.vocab; i++) if (logits_sot[i] > big_) big_ = logits_sot[i];
                for (int i = 0; i < hp.vocab; i++) s += fast_exp(logits_sot[i] - big_);
                nosp = fast_exp(logits_sot[t_nosp] - big_) / s;
            }
            int failed = 0;
            double sum_lp = 0;
            ngot = 0; result = 0; delta = WINDOW;
            if (beam_size > 1) {
                if (!search(temps[ti], np, seek, got, &ngot, &sum_lp, &failed)) { stopped = 1; break; }
                settle(got, ngot, &result, &delta);
            } else {                                // -greedy: the likeliest token, each step
                int pos = np, has_ts = 0, max = C / 2 - 4;
                for (int i = 0; i < max; i++) {
                    int k = quiet ? -1 : pollkey();   // (whisperd: keys are the shell's)
                    if (k == K_ESC || k == 'q' || k == CTRL('c')) { stopped = 1; break; }
                    double lp;
                    int t = pick(logits, got, ngot, temps[ti], 0, &lp);
                    got[ngot++] = t;
                    sum_lp += lp;
                    if (t >= t_beg) { has_ts = 1; delta = 2 * (t - t_beg); result = ngot; }
                    if (t == t_eot || (has_ts && seek + delta + 10 >= n_len_org) || i == max - 1 || pos + 1 >= C) {
                        if (t == t_eot) ngot--;
                        if (i == max - 1 || pos + 1 >= C) failed = 1;
                        // text after the last time stamp with no sentence closed at all: keep it,
                        // as one sentence to the end of the window
                        int closed = 0;
                        for (int j = 1; j < result; j++) if (got[j] >= t_beg && got[j - 1] < t_beg) closed = 1;
                        if (!closed && ngot > result) { result = ngot; delta = WINDOW; }
                        break;
                    }
                    decode(&t, 1, pos++, -1);
                }
            }
            if (stopped) break;
            if (result > 32) {                       // the same few tokens again and again?
                int counts_tok[32], counts_n[32], nc = 0;
                for (int j = result - 32; j < result; j++) {
                    int f = 0;
                    for (int c = 0; c < nc; c++) if (counts_tok[c] == got[j]) { counts_n[c]++; f = 1; break; }
                    if (!f) { counts_tok[nc] = got[j]; counts_n[nc++] = 1; }
                }
                double ent = 0;
                for (int c = 0; c < nc; c++) { double p = counts_n[c] / 32.0; ent -= p * m_log(p); }
                if (ent < 2.4) failed = 1;
            }
            double avg = result ? sum_lp / result : 0;
            if (debug) {
                status_clear();
                print("\n[seek %d temp %d%% nosp %d%% avg %d%% failed %d result %d delta %d]", seek, (int)(temps[ti] * 100),
                      (int)(nosp * 100), (int)(avg * 100), failed, result, delta);
                for (int j = 0; j < ngot; j++) {
                    if (got[j] >= t_beg) print(" <%d>", got[j] - t_beg);
                    else if (got[j] < nwords) { putch(' '); show(file + word_at[got[j]], word_len[got[j]]); putch('|'); }
                }
                print("\n");
            }
            if (nosp > 0.6 && avg < -1) { silent = 1; break; }      // nobody speaking here
            if (!failed && avg >= -1) break;
        }
        if (stopped) break;
        if (silent) { seek += WINDOW; continue; }
        // The sentences: text between pairs of time stamps
        int open = 0, from = -1;
        for (int j = 0; j < result; j++) {
            if (got[j] >= t_beg) {
                if (from >= 0 && j > from) segment((seek + 2 * open) / 100.0, (seek + 2 * (got[j] - t_beg)) / 100.0, got + from, j - from);
                open = got[j] - t_beg; from = -1;
            } else if (from < 0) from = j;
        }
        if (from >= 0) segment((seek + 2 * open) / 100.0, (seek + (delta < WINDOW ? delta : WINDOW)) / 100.0, got + from, result - from);
        for (int j = 0; j < result; j++) {          // the text so far, for the next window's prompt
            if (npast == (int)(sizeof past / sizeof *past)) { for (int i = 0; i < npast - 1; i++) past[i] = past[i + 1]; npast--; }
            past[npast++] = got[j];
        }
        seek += delta > 0 ? delta : WINDOW;
    }
    *done = seek;
    return stopped;
}

#ifndef WHISPER_DAEMON
EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[400], *w[16], want[80] = "", lang[8] = "", wav[200] = "";
    int translate = 0, gpu = 0, debug = 0;
    scpy(a, args);
    int nw = split(a, w, 16);
    outname[0] = 0;
    for (int i = 0; i < nw; i++) {
        if (seq(w[i], "-list")) { list_models(); return 0; }
        else if (seq(w[i], "-m") && i + 1 < nw) { if (slen(w[++i]) < 70) scpy(want, w[i]); }
        else if (seq(w[i], "-l") && i + 1 < nw) { if (slen(w[++i]) < 8) scpy(lang, w[i]); }
        else if (seq(w[i], "-o") && i + 1 < nw) { if (slen(w[++i]) < 390) scpy(outname, w[i]); }
        else if (seq(w[i], "-translate")) translate = 1;
        else if (seq(w[i], "-gpu")) gpu = 1;
        else if (seq(w[i], "-gpu-cpu")) gpu = 2;
        else if (seq(w[i], "-debug")) debug = 1;
        else if (seq(w[i], "-f16")) emu16 = 1;
        else if (seq(w[i], "-greedy")) beam_size = 1;
        else if (seq(w[i], "-beam") && i + 1 < nw) { int b = 0; for (const char *c = w[++i]; *c >= '0' && *c <= '9'; c++) b = b * 10 + *c - '0'; beam_size = b < 1 ? 1 : b > MAXB ? MAXB : b; }
        else if (w[i][0] == '-') { print("whisper: I don't know %s\n", w[i]); return 1; }
        else if (slen(w[i]) < 190) scpy(wav, w[i]);
    }
    if (!wav[0]) {
        print("usage: whisper [-m model] [-l lang] [-translate] [-o out.txt] [-gpu] file.wav (or .mp3)\n");
        print("models (whisper -list): tiny.en base.en small.en medium.en large-v3\n");
        return 1;
    }
    if (!outname[0]) {                      // talk.wav -> talk.txt
        scpy(outname, wav);
        int l = slen(outname);
        if (l > 4 && outname[l - 4] == '.') outname[l - 4] = 0;
        scat(outname, ".txt");
    }
    const char *err = read_wav(wav);
    if (err) { print("whisper: %s: %s\n", wav, err); return 1; }

    char path[400];
    if (!find_model(path, want)) {
        print("whisper: no model %s in /models; these are there:\n", want[0] ? want : "");
        list_models();
        return 1;
    }
    i64 size = file_size_abs(path);
    file = alloc_big((u64)size);
    if (!file) { print("whisper: not enough memory for %s\n", path); return 1; }
    print("loading %s ", path);
    if (!read_abs(path, file, (u64)size, progress)) { print("\nwhisper: couldn't read %s\n", path); return 1; }
    print("\r                                                                      \r");
    file_end = file + size;
    init_f16();
    if ((err = parse())) { print("whisper: %s: %s\n", path, err); return 1; }
    if (!find_weights()) { print("whisper: the model has no %s\n", missing); return 1; }
    tokens_init();
    int lang_tok = -1;
    if (lang[0]) {
        int li = lang_index(lang);
        if (li < 0) { print("whisper: I don't know the language %s (try en, es, fr, de, ...)\n", lang); return 1; }
        if (!multilingual && li != 0) { print("whisper: this model only knows English: use large-v3 for %s\n", lang); return 1; }
        lang_tok = t_sot + 1 + li;
    }
    if (translate && !multilingual) { print("whisper: translating needs a multilingual model (large-v3)\n"); return 1; }

#ifdef __x86_64__
    if (enable_avx2()) { u32 r[4]; cpuid(1, r); fast = r[2] >> 29 & 1; }
#endif
    cores = cores_start();

    int ok = work_alloc();
    if (!ok) { cores_stop(); print("whisper: not enough memory\n"); return 1; }
    if (gpu) { gpu_mode = gpu; if (!gpu_setup()) gpu_mode = 0; }
    if (gpu_mode) emu16 = 1;                // (round the rest as whisper.cpp does too, as the GPU does its part)

    if (!make_mel(samples, nsamples)) { cores_stop(); print("whisper: not enough memory for the sound\n"); return 1; }
    {
        char t[16]; stamp(t, wav_seconds);
        const char *name = path; for (const char *p = path; *p; p++) if (*p == '\\') name = p + 1;
        con_attr(0x08);
        print("%s, %s of sound, %s%d CPU cores%s; Esc stops. Saving to %s\n", name, t,
              gpu_mode == 1 ? "the NVIDIA GPU and " : gpu_mode == 2 ? "the GPU's rounding on " : "", cores, fast ? " (AVX2)" : "", outname);
        con_attr(0x07);
    }

    u64 t_start = time_us();
    int seek, stopped = transcribe(lang_tok, translate, debug, &seek);
    cores_stop();
    status_clear();
    double secs = (time_us() - t_start) / 1e6;
    con_attr(0x08);
    if (stopped) print("stopped. ");
    print("%d s for %d s of sound", (int)secs, (int)(seek / 100.0 < wav_seconds ? seek / 100.0 : wav_seconds));
    if (gpu_mode) print(" (%d s of it in the GPU's matmuls)", (int)gpu_secs);
    print(". The text is in %s\n", outname);
    con_attr(0x07);
    if (outlen) write_file(outname, outbuf, outlen);
    return 0;
}
#endif
