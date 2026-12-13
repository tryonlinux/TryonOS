// Pictures for TryonOS programs: see image.h. Built with src/clib's headers, not lib.h, so the
// libraries' C doesn't clash with TryonOS's.
#include <stdlib.h>
#include <string.h>
#define STBI_ASSERT(x) ((void)0)
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS       // (UEFI programs have no thread-local storage)
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD                // (its SSE2 JPEG code asks the CPU through MSVC's __cpuid)
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STBIW_ASSERT(x) ((void)0)
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include "image.h"

const char *image_why(void) { return stbi_failure_reason(); }
void image_free(void *p) { free(p); }

// A JPEG's EXIF orientation: 1 as it is, 2-8 mirrored and/or turned (0 if there's no tag)
static int orientation(const unsigned char *d, unsigned long long n) {
    if (n < 4 || d[0] != 0xff || d[1] != 0xd8) return 0;
    for (unsigned long long p = 2; p + 4 <= n && d[p] == 0xff; ) {
        int m = d[p + 1];
        unsigned long long len = (unsigned long long)(d[p + 2] << 8 | d[p + 3]);
        if (m == 0xda || m == 0xd9) break;                     // the picture itself: no tag before
        const unsigned char *e = d + p + 4;
        if (m == 0xe1 && len >= 16 && p + 2 + len <= n && !memcmp(e, "Exif\0\0", 6)) {
            const unsigned char *t = e + 6;                    // TIFF: II (little end) or MM
            unsigned long long tl = len - 8;
            int le = t[0] == 'I';
            #define U16(q) (le ? (q)[0] | (q)[1] << 8 : (q)[0] << 8 | (q)[1])
            #define U32(q) (le ? (unsigned)((q)[0] | (q)[1] << 8 | (q)[2] << 16 | (unsigned)(q)[3] << 24) \
                           : (unsigned)((unsigned)(q)[0] << 24 | (q)[1] << 16 | (q)[2] << 8 | (q)[3]))
            unsigned ifd = U32(t + 4);
            if (ifd + 2 > tl) return 0;
            int count = U16(t + ifd);
            for (int i = 0; i < count && ifd + 2 + (unsigned long long)(i + 1) * 12 <= tl; i++) {
                const unsigned char *en = t + ifd + 2 + i * 12;
                if (U16(en) == 0x0112) { int o = U16(en + 8); return o >= 1 && o <= 8 ? o : 0; }
            }
            return 0;
        }
        p += 2 + len;
    }
    return 0;
}

// WebP (Wikipedia's pictures in Kiwix files), with simplewebp when make fetch has it: RGBA bytes
#ifdef WEBP
#define SIMPLEWEBP_DISABLE_STDIO
#define SIMPLEWEBP_IMPLEMENTATION
#include "simplewebp.h"
static unsigned char *webp(const unsigned char *data, unsigned long long len, int *x, int *y) {
    simplewebp *s;
    simplewebp_error e = simplewebp_load_from_memory((void *)data, (size_t)len, 0, &s);
    if (e) { stbi__err(simplewebp_get_error_text(e), 0); return 0; }
    size_t w, h;
    simplewebp_get_dimensions(s, &w, &h);
    unsigned char *px = w && h && w * h < (1u << 28) ? malloc(w * h * 4) : 0;
    if (!px) { simplewebp_unload(s); stbi__err("too big", 0); return 0; }
    e = simplewebp_decode(s, px, 0);
    simplewebp_unload(s);
    if (e) { free(px); stbi__err(simplewebp_get_error_text(e), 0); return 0; }
    *x = (int)w; *y = (int)h;
    return px;
}
#else
static unsigned char *webp(const unsigned char *data, unsigned long long len, int *x, int *y) {
    (void)data; (void)len; (void)x; (void)y;
    stbi__err("WebP isn't built in (make fetch gets simplewebp)", 0);
    return 0;
}
#endif

unsigned *image_read(const unsigned char *data, unsigned long long len, int *w, int *h, int *frames, int **delays) {
    int x, y, comp, z = 1;
    unsigned char *px;
    *frames = 1; *delays = 0;
    if (len > 0x7fffffff) { stbi__err("too big", "the file is over 2 GB"); return 0; }
    if (len >= 6 && !memcmp(data, "GIF", 3)) px = stbi_load_gif_from_memory(data, (int)len, delays, &x, &y, &z, &comp, 4);
    else if (len >= 12 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WEBP", 4)) px = webp(data, len, &x, &y);
    else px = stbi_load_from_memory(data, (int)len, &x, &y, &comp, 4);
    if (!px) return 0;
    unsigned *out = (unsigned *)px;                            // RGBA bytes -> 0xAARRGGBB, in place
    for (unsigned long long i = 0, n = (unsigned long long)x * y * z; i < n; i++) {
        unsigned char *q = px + i * 4;
        out[i] = (unsigned)q[3] << 24 | (unsigned)q[0] << 16 | (unsigned)q[1] << 8 | q[2];
    }
    *frames = z;
    int o = z == 1 ? orientation(data, len) : 0;
    if (o > 1) {                                              // turned the way the camera was held
        int W = x, H = y, ow = o >= 5 ? H : W, oh = o >= 5 ? W : H;
        unsigned *t = malloc((size_t)W * H * 4);
        if (t) {
            for (int yy = 0; yy < oh; yy++)
                for (int xx = 0; xx < ow; xx++) {
                    int sx, sy;
                    switch (o) {
                    case 2: sx = W - 1 - xx; sy = yy; break;
                    case 3: sx = W - 1 - xx; sy = H - 1 - yy; break;
                    case 4: sx = xx; sy = H - 1 - yy; break;
                    case 5: sx = yy; sy = xx; break;
                    case 6: sx = yy; sy = H - 1 - xx; break;
                    case 7: sx = W - 1 - yy; sy = H - 1 - xx; break;
                    default: sx = W - 1 - yy; sy = xx; break;
                    }
                    t[(size_t)yy * ow + xx] = out[(size_t)sy * W + sx];
                }
            free(out);
            out = t; x = ow; y = oh;
        }
    }
    *w = x; *h = y;
    return out;
}

unsigned char *image_png(const unsigned *px, int w, int h, int *len) {
    unsigned char *rgb = malloc((size_t)w * h * 3);
    if (!rgb) return 0;
    for (size_t i = 0, n = (size_t)w * h; i < n; i++) {
        rgb[i * 3] = (unsigned char)(px[i] >> 16);
        rgb[i * 3 + 1] = (unsigned char)(px[i] >> 8);
        rgb[i * 3 + 2] = (unsigned char)px[i];
    }
    unsigned char *png = stbi_write_png_to_mem(rgb, w * 3, w, h, 3, len);
    free(rgb);
    return png;
}
