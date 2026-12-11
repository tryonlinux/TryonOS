// Pocket TTS's three heavy kernels (linear layers, conv1d, transposed conv1d) made fast for
// TryonOS: spread over every core with parallel(), and in AVX2 when the CPU has it (plain C
// otherwise). ptts_kernels.c calls these (TRYONOS_VOICE); the sums are the upstream loops',
// in the same order. voice_fast_begin/end bracket a stretch of speaking (they start and stop
// the other cores, which then can't be used by anything else).
int enable_avx2(void);
int cores_start(void);
void cores_stop(void);
void parallel(void (*fn)(int i, void *arg), int n, void *arg);
#include <stddef.h>
#ifdef __x86_64__
#include <immintrin.h>
#endif

enum { LIN_OB = 32, LIN_TB = 8, CONV_TB = 2048 };
typedef struct { float *y; const float *x, *w, *b; int n, in, out, oblocks; } Lin;
typedef struct { float *y; const float *x, *w, *b; int T, k, stride, opg, ipg, out_len, tblocks; } Conv;
static int avx;

#define INL static inline __attribute__((always_inline))
INL float dot_c(const float *a, const float *b, int n) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    int i = 0;
    for (; i + 4 <= n; i += 4) { s0 += a[i] * b[i]; s1 += a[i + 1] * b[i + 1]; s2 += a[i + 2] * b[i + 2]; s3 += a[i + 3] * b[i + 3]; }
    float s = (s0 + s1) + (s2 + s3);
    for (; i < n; i++) s += a[i] * b[i];
    return s;
}
#define ATTR
#define DOT dot_c
#define NAME(x) x##_c
#include "fast_body.h"
#undef ATTR
#undef DOT
#undef NAME

#ifdef __x86_64__
#define AVX2 __attribute__((target("avx2,fma")))
AVX2 INL float dot_avx(const float *a, const float *b, int n) {
    __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps();
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
        s1 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8), s1);
    }
    for (; i + 8 <= n; i += 8) s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
    s0 = _mm256_add_ps(s0, s1);
    __m128 h = _mm_add_ps(_mm256_castps256_ps128(s0), _mm256_extractf128_ps(s0, 1));
    h = _mm_hadd_ps(h, h); h = _mm_hadd_ps(h, h);
    float s = _mm_cvtss_f32(h);
    for (; i < n; i++) s += a[i] * b[i];
    return s;
}
#define ATTR AVX2
#define DOT dot_avx
#define NAME(x) x##_avx
#include "fast_body.h"
#undef ATTR
#undef DOT
#undef NAME
#define PICK(x) (avx ? x##_avx : x##_c)
#else
#define PICK(x) x##_c
#endif

int voice_fast_begin(void) {
    static int tried;
    if (!tried) { tried = 1; avx = enable_avx2(); }
    return cores_start();
}
void voice_fast_end(void) { cores_stop(); }

int voice_linear(float *y, const float *x, const float *w, const float *b, int n, int in, int out) {
    Lin a = { y, x, w, b, n, in, out, (out + LIN_OB - 1) / LIN_OB };
    parallel(PICK(lin), a.oblocks * ((n + LIN_TB - 1) / LIN_TB), &a);
    return 1;
}
int voice_conv1d(float *y, const float *x, const float *w, const float *b, int in_ch, int out_ch, int T, int k, int stride, int groups) {
    int out_len = T / stride;
    if (out_len <= 0) return 1;
    Conv a = { y, x, w, b, T, k, stride, out_ch / groups, in_ch / groups, out_len, (out_len + CONV_TB - 1) / CONV_TB };
    parallel(PICK(c1), out_ch * a.tblocks, &a);
    return 1;
}
int voice_convtr1d(float *y, const float *x, const float *w, const float *b, int in_ch, int out_ch, int T, int k, int stride, int groups) {
    int out_len = (T - 1) * stride + k - (k - stride);
    if (out_len <= 0) return 1;
    Conv a = { y, x, w, b, T, k, stride, out_ch / groups, in_ch / groups, out_len, (out_len + CONV_TB - 1) / CONV_TB };
    parallel(PICK(ct), out_ch * a.tblocks, &a);
    return 1;
}
