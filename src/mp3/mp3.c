// mp3 for TryonOS programs: see mp3.h. Built with src/mp3/libc's headers (it doesn't use lib.h,
// so it can't clash with the libraries); lib.c, linked in too, gives malloc, free and memcpy.
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3            // not mp1/mp2
#define MINIMP3_NO_SIMD             // plain C: no SSE intrinsics headers
#include "minimp3.h"
#include "shine.h"
#include "kernels.h"
#include "mp3.h"

// ---- what the libraries need that lib.c doesn't have
// Their memory: lib.c's malloc with the size kept in front (16 bytes, so blocks stay aligned)
#undef malloc
#undef calloc
#undef realloc
#undef free
void *malloc(size_t n);
void free(void *p);
void *mp3_malloc(size_t n) {
    size_t *p = malloc(n + 16);
    if (!p) return 0;
    p[0] = n;
    return (char *)p + 16;
}
void mp3_free(void *p) { if (p) free((char *)p - 16); }
void *mp3_calloc(size_t n, size_t size) {
    void *p = mp3_malloc(n * size);
    if (p) memset(p, 0, n * size);
    return p;
}
void *mp3_realloc(void *p, size_t n) {
    if (!p) return mp3_malloc(n);
    size_t had = *(size_t *)((char *)p - 16);
    void *q = mp3_malloc(n);
    if (!q) return 0;
    memcpy(q, p, had < n ? had : n);
    mp3_free(p);
    return q;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (unsigned char)*a - (unsigned char)*b; }
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
// shine's AVX2 code asks the CPU through the compiler's runtime, which TryonOS programs don't
// link: its plain C code instead (kernels_x86.c isn't built).
const shine_kernels_t *shine_kernels_avx2(void) { return NULL; }

// ---- decoding
static unsigned long long skip_id3(const unsigned char *d, unsigned long long len) {
    if (len < 10 || d[0] != 'I' || d[1] != 'D' || d[2] != '3') return 0;
    unsigned long long n = 10 + ((unsigned long long)(d[6] & 127) << 21 | (d[7] & 127) << 14 | (d[8] & 127) << 7 | (d[9] & 127));
    if (d[5] & 0x10) n += 10;                   // a footer too
    return n < len ? n : len;
}
// The Xing/Info frame encoders put first (no sound: what's in the file): skipped, and from its
// LAME part the encoder's delay and padding, so the sound is the length it was.
static unsigned long long start(const unsigned char *d, unsigned long long len, unsigned long long *delay, unsigned long long *padding) {
    unsigned long long at = skip_id3(d, len);
    *delay = *padding = 0;
    if (at + 4 > len) return at;
    const unsigned char *h = d + at;
    if (h[0] != 0xff || (h[1] & 0xe0) != 0xe0) return at;
    int fb = hdr_frame_bytes(h, 0) + hdr_padding(h);
    int side = h[1] & 8 ? (h[3] >> 6 == 3 ? 17 : 32) : (h[3] >> 6 == 3 ? 9 : 17);
    const unsigned char *t = h + 4 + side;
    if (fb <= 0 || at + (unsigned long long)fb > len || 4 + side + 8 > fb) return at;
    if (memcmp(t, "Xing", 4) && memcmp(t, "Info", 4)) return at;
    int flags = t[7], o = 8;
    if (flags & 1) o += 4;
    if (flags & 2) o += 4;
    if (flags & 4) o += 100;
    if (flags & 8) o += 4;
    if (4 + side + o + 24 <= fb && t[o]) {   // the LAME part: delay and padding, 12 bits each
        unsigned long long dl = (unsigned long long)(t[o + 21] << 4 | t[o + 22] >> 4), pd = (unsigned long long)((t[o + 22] & 15) << 8 | t[o + 23]);
        *delay = dl + 529;                   // (529: the decoder's own delay)
        *padding = pd > 529 ? pd - 529 : 0;
    }
    return at + (unsigned long long)fb;
}
int mp3_is(const unsigned char *d, unsigned long long len) {
    if (len >= 3 && d[0] == 'I' && d[1] == 'D' && d[2] == '3') return 1;
    return len >= 4 && d[0] == 0xff && (d[1] & 0xe0) == 0xe0 && (d[1] & 6) == 2;   // a Layer III frame
}

static mp3dec_t dec;
static mp3dec_frame_info_t info;
// One frame from *at; pcm 0: only its header. The samples per channel it had; 0 at the end.
static int frame(const unsigned char *d, unsigned long long len, unsigned long long *at, short *pcm) {
    for (;;) {
        if (*at >= len) return 0;
        unsigned long long left = len - *at;
        int n = mp3dec_decode_frame(&dec, d + *at, left > 0x7fffffff ? 0x7fffffff : (int)left, pcm, &info);
        if (!info.frame_bytes) return 0;        // nothing more that's mp3
        *at += (unsigned long long)info.frame_bytes;
        if (n) return n;                        // (0 samples with bytes: skipped junk, or a frame
    }                                           // the decoder needed to get going)
}
unsigned long long mp3_scan(const unsigned char *d, unsigned long long len, int *channels, int *rate) {
    unsigned long long delay, padding, at = start(d, len, &delay, &padding), frames = 0;
    int n;
    mp3dec_init(&dec);
    *channels = 0; *rate = 0;
    while ((n = frame(d, len, &at, 0)) > 0) {
        if (!*channels) { *channels = info.channels; *rate = info.hz; }
        frames += (unsigned long long)n;
    }
    return frames > delay + padding ? frames - delay - padding : frames;
}
unsigned long long mp3_decode(const unsigned char *d, unsigned long long len, short *out, unsigned long long max,
                              void (*progress)(unsigned long long, unsigned long long)) {
    static short pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    unsigned long long skip, padding, at = start(d, len, &skip, &padding), frames = 0, shown = 0;
    int n, ch = 0;
    mp3dec_init(&dec);
    while (frames < max && (n = frame(d, len, &at, pcm)) > 0) {
        if (!ch) ch = info.channels;
        unsigned long long from = skip < (unsigned long long)n ? skip : (unsigned long long)n, k = (unsigned long long)n - from;
        skip -= from;                         // (the encoder's delay, at the start)
        if (k > max - frames) k = max - frames;
        const short *p = pcm + from * info.channels;
        if (info.channels == ch) memcpy(out + frames * ch, p, k * ch * 2);
        else for (unsigned long long i = 0; i < k; i++)   // (a stream that changes channels midway)
            for (int c = 0; c < ch; c++) out[(frames + i) * ch + c] = p[i * info.channels + (c < info.channels ? c : 0)];
        frames += k;
        if (progress && at - shown > (1 << 20)) { shown = at; progress(at, len); }
    }
    return frames;
}

// ---- encoding
unsigned long long mp3_room(unsigned long long frames, int rate, int kbps) {
    if (rate <= 0) return 0;
    return frames * (unsigned long long)kbps * 1000 / 8 / (unsigned long long)rate + 64 * 1024;
}
int mp3_kbps(int channels, int rate) { return channels == 1 && rate <= 16000 ? 64 : channels == 2 ? 128 : 96; }

unsigned long long mp3_encode(const short *pcm, unsigned long long frames, int channels, int rate, int kbps,
                              unsigned char *out, unsigned long long room) {
    shine_config_t c;
    shine_set_config_mpeg_defaults(&c.mpeg);
    c.wave.channels = channels;
    c.wave.samplerate = rate;
    c.mpeg.mode = channels == 1 ? SHINE_MONO : SHINE_JOINT_STEREO;
    c.mpeg.bitrate = kbps;
    if ((channels != 1 && channels != 2) || shine_check_config(rate, kbps) < 0) return 0;
    shine_t s = shine_initialise(&c);
    if (!s) return 0;
    int per = shine_samples_per_pass(s), written;
    unsigned long long n = 0;
    // an Info frame first, written again at the end with the whole length: players then know
    // the encoder's delay and padding, and play exactly the sound that went in
    unsigned char *b = shine_info_frame(s, 0, (long)frames, &written);
    int info_bytes = written;
    if (written < 0 || (unsigned long long)written > room) { shine_close(s); return 0; }
    memcpy(out, b, (size_t)written);
    n = (unsigned long long)written;
    static short last[SHINE_MAX_SAMPLES * 2];
    for (unsigned long long at = 0; at < frames; at += (unsigned long long)per) {
        const short *p = pcm + at * channels;
        if (frames - at < (unsigned long long)per) {    // the last piece: filled out with silence
            memset(last, 0, sizeof last);
            memcpy(last, p, (frames - at) * channels * 2);
            p = last;
        }
        b = shine_encode_buffer_interleaved(s, p, &written);
        if (written < 0 || n + (unsigned long long)written > room) { shine_close(s); return 0; }
        memcpy(out + n, b, (size_t)written);
        n += (unsigned long long)written;
    }
    b = shine_flush(s, &written);
    if (written < 0 || n + (unsigned long long)written > room) { shine_close(s); return 0; }
    memcpy(out + n, b, (size_t)written);
    n += (unsigned long long)written;
    b = shine_info_frame(s, 0, (long)frames, &written);
    if (written == info_bytes) memcpy(out, b, (size_t)written);
    shine_close(s);
    return n;
}
