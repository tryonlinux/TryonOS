// ZIM files (see zim.h). Reads straight from the file a piece at a time: the directory is
// searched in place (it's sorted), and only the cluster an article is in is read and unpacked.
#include "zim.h"
#ifdef ZSTD
#include "../../third_party/zstd/zstd_decompress.h"
#endif

struct Zim {
    FILE *f;
    u32 nentries, nclusters, main;
    u64 url_ptr, title_ptr, cluster_ptr, mime_pos, checksum, size;
    u16 major;
    char mimes[48][64];
    int nmimes;
    u32 *titles, ntitles;                       // article entries in title order
    int cached;                                 // the unpacked cluster in cache, or -1
    u8 *cache, *blob;                           // cache: that cluster; blob: one blob read on its own
    u64 cache_len;
    int cache_ext;                              // its offsets are 8 bytes (else 4)
};
static const char *why = "";
const char *zim_error(void) { return why; }

static u64 le(const u8 *p, int n) { u64 v = 0; while (n--) v = v << 8 | p[n]; return v; }
static int rd(Zim *z, u64 pos, void *buf, u64 n) {      // n bytes at pos (fewer at the file's end: 0)
    if (((EFI_STATUS (*)(FILE *, u64))z->f->SetPosition)(z->f, pos) & (1ULL << 63)) return 0;
    u64 done = 0;
    while (done < n) {
        UINTN k = (UINTN)(n - done);
        if (k > (32u << 20)) k = 32u << 20;
        if (ERR(z->f->Read(z->f, &k, (u8 *)buf + done)) || !k) return 0;
        done += k;
    }
    return 1;
}
static int rd_some(Zim *z, u64 pos, void *buf, u64 n) { // as much as is there, up to n: how many
    if (pos >= z->size) return 0;
    if (pos + n > z->size) n = z->size - pos;
    return rd(z, pos, buf, n) ? (int)n : 0;
}

Zim *zim_open(const char *path) {
    Zim *z = malloc(sizeof *z);
    if (!z) { why = "out of memory"; return 0; }
    memset(z, 0, sizeof *z);
    z->cached = -1;
    z->f = fopen_(path, MODE_READ, 0);
    if (!z->f) { why = "can't open it"; free(z); return 0; }
    FILE_INFO *fi = finfo(z->f);
    z->size = fi ? fi->FileSize : 0;
    u8 h[80];
    if (!rd(z, 0, h, 80) || le(h, 4) != 0x044D495A) { why = "not a ZIM file"; zim_close(z); return 0; }
    z->major = (u16)le(h + 4, 2);
    z->nentries = (u32)le(h + 24, 4); z->nclusters = (u32)le(h + 28, 4);
    z->url_ptr = le(h + 32, 8); z->title_ptr = le(h + 40, 8); z->cluster_ptr = le(h + 48, 8);
    z->mime_pos = le(h + 56, 8); z->main = (u32)le(h + 64, 4); z->checksum = le(h + 72, 8);
    if (z->major < 5 || z->major > 6) { why = "a ZIM version this doesn't know"; zim_close(z); return 0; }
    u8 m[2048];
    int n = rd_some(z, z->mime_pos, m, sizeof m), i = 0;
    while (i < n && m[i] && z->nmimes < 48) {   // the MIME types: strings, then an empty one
        int k = 0;
        while (i < n && m[i] && k < 63) z->mimes[z->nmimes][k++] = (char)m[i++];
        z->mimes[z->nmimes++][k] = 0;
        while (i < n && m[i]) i++;
        i++;
    }
    // the articles in title order: the listing (6.x), or the header's title list (5.x)
    int li = zim_find(z, 'X', "listing/titleOrdered/v1");
    u32 len;
    const u8 *p = li >= 0 ? zim_get(z, li, &len, 0) : 0;
    if (p && len >= 4 && (z->titles = malloc(len))) {
        memcpy(z->titles, p, len);
        z->ntitles = len / 4;
    } else if (z->title_ptr != ~0ULL && (z->titles = malloc((UINTN)z->nentries * 4))) {
        if (rd(z, z->title_ptr, z->titles, (u64)z->nentries * 4)) z->ntitles = z->nentries;
    }
    return z;
}
void zim_close(Zim *z) {
    if (!z) return;
    if (z->f) z->f->Close(z->f);
    if (z->cache) free(z->cache);
    if (z->blob) free(z->blob);
    if (z->titles) free(z->titles);
    free(z);
}
u32 zim_entries(Zim *z) { return z->nentries; }

static void zcopy(char *to, const u8 *s, int n, int max) {
    int k = 0;
    while (k < n && k < max - 1 && s[k]) { to[k] = (char)s[k]; k++; }
    to[k] = 0;
}
int zim_entry(Zim *z, u32 i, ZimEntry *e) {
    u8 p[8], d[640];
    if (i >= z->nentries || !rd(z, z->url_ptr + (u64)i * 8, p, 8)) return 0;
    int n = rd_some(z, le(p, 8), d, sizeof d - 1);
    if (n < 12) return 0;
    d[n] = 0;
    u16 mime = (u16)le(d, 2);
    e->index = i; e->ns = (char)d[3];
    int at;
    if (mime == 0xffff) { e->redirect = (int)le(d + 8, 4); e->cluster = e->blob = 0; e->mime[0] = 0; at = 12; }
    else {
        e->redirect = -1; e->cluster = (u32)le(d + 8, 4); e->blob = (u32)le(d + 12, 4); at = 16;
        zcopy(e->mime, (const u8 *)(mime < z->nmimes ? z->mimes[mime] : ""), 64, 64);
    }
    at += d[2];                                 // (parameter bytes, unused)
    if (at >= n) return 0;
    zcopy(e->path, d + at, n - at, sizeof e->path);
    while (at < n && d[at]) at++;
    at++;
    if (at < n && d[at]) zcopy(e->title, d + at, n - at, sizeof e->title);
    else scpy(e->title, e->path);
    return 1;
}
static int cmp(char ans, const char *a, char bns, const char *b) {
    if (ans != bns) return (u8)ans - (u8)bns;
    while (*a && *a == *b) a++, b++;
    return (u8)*a - (u8)*b;
}
int zim_find(Zim *z, char ns, const char *path) {
    static ZimEntry e;
    u32 lo = 0, hi = z->nentries;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        if (!zim_entry(z, mid, &e)) return -1;
        int c = cmp(e.ns, e.path, ns, path);
        if (!c) return (int)mid;
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return -1;
}
int zim_resolve(Zim *z, int i) {
    static ZimEntry e;
    for (int hops = 0; hops < 16 && i >= 0; hops++) {
        if (!zim_entry(z, (u32)i, &e)) return -1;
        if (e.redirect < 0) return i;
        i = e.redirect;
    }
    return -1;
}
int zim_main_page(Zim *z) { return z->main == 0xffffffff ? -1 : zim_resolve(z, (int)z->main); }

// zstd: its decoder ends with exit() on bad data, which src/wiki/zstd.c turns into zstd_fail.
// setjmp/longjmp for the UEFI (Microsoft x64) calling convention, as in basic.c.
#ifdef ZSTD
__attribute__((returns_twice)) int z_setjmp(u64 *buf);
__attribute__((noreturn)) void z_longjmp(u64 *buf, int v);
__asm__(
    ".intel_syntax noprefix\n"
    ".globl z_setjmp\n"
    "z_setjmp:\n"
    "  mov [rcx], rbx\n  mov [rcx+8], rbp\n  mov [rcx+16], rdi\n  mov [rcx+24], rsi\n"
    "  mov [rcx+32], r12\n  mov [rcx+40], r13\n  mov [rcx+48], r14\n  mov [rcx+56], r15\n"
    "  lea rdx, [rsp+8]\n  mov [rcx+64], rdx\n  mov rdx, [rsp]\n  mov [rcx+72], rdx\n"
    "  movdqu [rcx+80], xmm6\n  movdqu [rcx+96], xmm7\n  movdqu [rcx+112], xmm8\n"
    "  movdqu [rcx+128], xmm9\n  movdqu [rcx+144], xmm10\n  movdqu [rcx+160], xmm11\n"
    "  movdqu [rcx+176], xmm12\n  movdqu [rcx+192], xmm13\n  movdqu [rcx+208], xmm14\n"
    "  movdqu [rcx+224], xmm15\n"
    "  xor eax, eax\n  ret\n"
    ".globl z_longjmp\n"
    "z_longjmp:\n"
    "  mov rbx, [rcx]\n  mov rbp, [rcx+8]\n  mov rdi, [rcx+16]\n  mov rsi, [rcx+24]\n"
    "  mov r12, [rcx+32]\n  mov r13, [rcx+40]\n  mov r14, [rcx+48]\n  mov r15, [rcx+56]\n"
    "  movdqu xmm6, [rcx+80]\n  movdqu xmm7, [rcx+96]\n  movdqu xmm8, [rcx+112]\n"
    "  movdqu xmm9, [rcx+128]\n  movdqu xmm10, [rcx+144]\n  movdqu xmm11, [rcx+160]\n"
    "  movdqu xmm12, [rcx+176]\n  movdqu xmm13, [rcx+192]\n  movdqu xmm14, [rcx+208]\n"
    "  movdqu xmm15, [rcx+224]\n"
    "  mov eax, edx\n  mov rsp, [rcx+64]\n  jmp qword ptr [rcx+72]\n"
    ".att_syntax\n");
static u64 jb[30];
__attribute__((noreturn)) void zstd_fail(void) { z_longjmp(jb, 1); }
#endif
static u8 *unzstd(const u8 *src, u64 n, u64 *out_len) {
#ifndef ZSTD
    (void)src; (void)n; (void)out_len;
    why = "zstd isn't built in (make fetch gets it)";
    return 0;
#else
    size_t want = ZSTD_get_decompressed_size(src, (size_t)n);
    volatile u64 cap = want != (size_t)-1 && want ? want : n * 8 > (8u << 20) ? n * 8 : (8u << 20);
    for (int tries = 0; tries < 5; tries++) {
        u8 *volatile buf = malloc((UINTN)cap);
        if (!buf) return 0;
        if (!z_setjmp(jb)) {
            *out_len = ZSTD_decompress(buf, (size_t)cap, src, (size_t)n);
            return buf;
        }
        free(buf);                              // bad data, or (the size unknown) too little room
        if (want != (size_t)-1 && want) return 0;
        cap *= 2;
    }
    return 0;
#endif
}
const u8 *zim_get(Zim *z, int i, u32 *len, ZimEntry *out) {
    static ZimEntry e0;
    ZimEntry *e = out ? out : &e0;
    i = zim_resolve(z, i);
    if (i < 0 || !zim_entry(z, (u32)i, e)) { why = "no such entry"; return 0; }
    if (e->cluster >= z->nclusters) { why = "a damaged entry"; return 0; }
    u8 p[16];
    if (!rd(z, z->cluster_ptr + (u64)e->cluster * 8, p, e->cluster + 1 < z->nclusters ? 16 : 8)) { why = "can't read"; return 0; }
    u64 start = le(p, 8), end = e->cluster + 1 < z->nclusters ? le(p + 8, 8) : z->checksum;
    u8 kind;
    if (end <= start || !rd(z, start, &kind, 1)) { why = "a damaged cluster"; return 0; }
    int comp = kind & 15, ext = kind & 16, w = ext ? 8 : 4;
    if (comp <= 1) {                            // stored as is: read just this blob
        u8 o[16];
        if (!rd(z, start + 1 + (u64)e->blob * w, o, 2 * w)) { why = "can't read"; return 0; }
        u64 a = le(o, w), b = le(o + w, w);
        if (b < a || b - a > (256u << 20)) { why = "a damaged blob"; return 0; }
        if (z->blob) free(z->blob);
        z->blob = malloc((UINTN)(b - a) + 1);
        if (!z->blob) { why = "out of memory"; return 0; }
        if (!rd(z, start + 1 + a, z->blob, b - a)) { why = "can't read"; return 0; }
        z->blob[b - a] = 0;
        *len = (u32)(b - a);
        return z->blob;
    }
    if (comp != 5) { why = comp == 4 ? "this ZIM uses xz (older Kiwix files): get a newer one" : "an unknown compression"; return 0; }
    if (z->cached != (int)e->cluster) {
        u64 n = end - start - 1;
        u8 *src = malloc((UINTN)n);
        if (!src) { why = "out of memory"; return 0; }
        if (!rd(z, start + 1, src, n)) { free(src); why = "can't read"; return 0; }
        if (z->cache) free(z->cache);
        z->cache = unzstd(src, n, &z->cache_len);
        free(src);
        z->cached = z->cache ? (int)e->cluster : -1;
        z->cache_ext = ext;
        if (!z->cache) { why = "can't unpack it"; return 0; }
    }
    u64 off = (u64)e->blob * w;
    if (off + 2 * w > z->cache_len) { why = "a damaged blob"; return 0; }
    u64 a = le(z->cache + off, w), b = le(z->cache + off + w, w);
    if (b < a || b > z->cache_len) { why = "a damaged blob"; return 0; }
    *len = (u32)(b - a);
    return z->cache + a;
}
int zim_meta(Zim *z, const char *name, char *out, int max) {
    int i = zim_find(z, 'M', name);
    u32 n;
    const u8 *p = i >= 0 ? zim_get(z, i, &n, 0) : 0;
    if (!p) return 0;
    if (n > (u32)max - 1) n = (u32)max - 1;
    memcpy(out, p, n); out[n] = 0;
    return 1;
}
u32 zim_titles(Zim *z) { return z->ntitles; }
int zim_title_entry(Zim *z, u32 k) { return k < z->ntitles ? (int)z->titles[k] : -1; }
u32 zim_title_find(Zim *z, const char *prefix) {
    static ZimEntry e;
    u32 lo = 0, hi = z->ntitles;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        if (!zim_entry(z, z->titles[mid], &e)) return hi;
        const char *a = e.title, *b = prefix;
        while (*a && *a == *b) a++, b++;
        if ((u8)*a < (u8)*b) lo = mid + 1; else hi = mid;
    }
    return lo;
}
