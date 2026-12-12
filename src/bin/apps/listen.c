// listen: play .wav and .mp3 files (music, a talk, a recording), folders of them, and playlists,
// through the speakers or headphones.
//
//   listen song.mp3              one file
//   listen music                 a folder: every .wav and .mp3 in it (and in its folders), by name
//   listen mix.txt               a playlist (.txt, .m3u, .m3u8, .pls): a file or folder a line,
//                                from the playlist's own folder (or from the top: /home/...)
//   listen -shuffle -loop music  in a random order; round again at the end
//   listen -save mix.txt music   write the tracks as a playlist (to edit), instead of playing
//
//   Space, p    pause / play             left / right   back / ahead 10 s
//   n, b        next / back a track      PgUp / PgDn    back / ahead 1 minute
//   up / down   louder / quieter         s, r           shuffle, repeat (loop) on or off
//   q, Esc      quit
//
// Any .wav: 8, 16, 24 or 32-bit, or 32-bit float; mono or stereo (more channels are mixed down);
// any sample rate (made 48 kHz on the way out). Any .mp3 (decoded first, by minimp3: src/mp3).
// Title, artist and album come from the file's tags (ID3 in an .mp3, INFO in a .wav). Paths are
// kept in UTF-16, so names with any letters open. Needs TryonOS's sound driver (HD Audio, in the
// ThinkPad build): the PC speaker can only beep.
#include "../../lib.h"
#ifdef MP3
#include "../../mp3/mp3.h"
#endif

ABOUT("[-shuffle] [-loop] [-save list.txt] file|folder|playlist ...",
      "play .wav and .mp3 files, folders and playlists (space pause, n/b next/back, q stop)")

// ================================================================ the tracks
#define MAXT 4000
#define PATHN 260
typedef struct { CHAR16 path[PATHN]; char title[72], artist[56], album[56]; u8 tagged, bad; } TRACK;
static TRACK *tr;
static int nt, *order, at, shuffle, loop, missing;

static int wlen(const CHAR16 *s) { int n = 0; while (s[n]) n++; return n; }
static int wlower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c >= 0xc0 && c <= 0xde && c != 0xd7 ? c + 32 : c; }
static int wends(const CHAR16 *s, const char *ext) {
    int n = wlen(s), e = slen(ext);
    if (n < e) return 0;
    for (int i = 0; i < e; i++) if (wlower(s[n - e + i]) != ext[i]) return 0;
    return 1;
}
static int audio(const CHAR16 *s) { return wends(s, ".mp3") || wends(s, ".wav"); }
static int playlist(const CHAR16 *s) { return wends(s, ".txt") || wends(s, ".m3u") || wends(s, ".m3u8") || wends(s, ".pls"); }

// a letter for the screen: plain ASCII (accents dropped; curly quotes and dashes made plain);
// 0 for an accent that's a letter of its own (macOS writes é as e and one)
static char fold(u32 c) {
    if (c >= 0x300 && c < 0x370) return 0;
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    if (c < 32) return ' ';
    if (c < 127) return (char)c;
    if (c >= 0xc0 && c <= 0xff) return latin[c - 0xc0];
    if (c == 0x2018 || c == 0x2019) return '\'';
    if (c == 0x201c || c == 0x201d) return '"';
    if (c == 0x2013 || c == 0x2014 || c == 0x2010) return '-';
    if (c == 0xa0) return ' ';
    return '?';
}
// one UTF-8 letter (a byte that isn't UTF-8 is taken as Latin-1)
static u32 utf8(const u8 *s, int n, int *used) {
    u32 c = s[0];
    int k = c >= 0xf0 && c < 0xf8 ? 4 : c >= 0xe0 ? 3 : c >= 0xc2 && c < 0xe0 ? 2 : 1;
    if (c < 0x80 || k == 1 || k > n) { *used = 1; return c; }
    u32 v = c & (0x3f >> (k - 1));
    for (int i = 1; i < k; i++) {
        if ((s[i] & 0xc0) != 0x80) { *used = 1; return c; }
        v = v << 6 | (s[i] & 0x3f);
    }
    *used = k;
    return v;
}
// tag text into dst (ASCII), from enc: 0 Latin-1, 1 UTF-16 with a BOM, 2 UTF-16BE, 3 UTF-8
static void text(char *dst, int max, const u8 *s, int n, int enc) {
    int o = 0, be = enc == 2;
    if (enc == 1 && n >= 2) { be = s[0] == 0xfe; s += 2; n -= 2; }
    for (int i = 0; i < n && o < max - 1; ) {
        u32 c; int k = 1;
        if (enc == 1 || enc == 2) { if (i + 1 >= n) break; c = be ? (u32)(s[i] << 8 | s[i + 1]) : (u32)(s[i + 1] << 8 | s[i]); k = 2; }
        else if (enc == 3) c = utf8(s + i, n - i, &k);
        else c = s[i];
        if (!c) break;
        i += k;
        if (c >= 0xd800 && c < 0xe000) continue;          // (the halves of letters past U+FFFF)
        char f = fold(c);
        if (!f) continue;
        if (f == ' ' && (!o || dst[o - 1] == ' ')) continue;
        dst[o++] = f;
    }
    while (o && dst[o - 1] == ' ') o--;
    dst[o] = 0;
}

// ---------------------------------------------------------------- tags
static u32 synch(const u8 *p) { return (u32)(p[0] & 127) << 21 | (u32)(p[1] & 127) << 14 | (u32)(p[2] & 127) << 7 | (p[3] & 127); }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 le32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static void id3v2(TRACK *t, const u8 *d, u64 n) {
    if (n < 10 || !memeq(d, "ID3", 3)) return;
    int v = d[3];
    u64 end = 10 + (u64)synch(d + 6), p = 10;
    if (end > n) end = n;
    if (d[5] & 0x40 && n >= 14) p += v == 4 ? synch(d + 10) : 4 + be32(d + 10);   // an extended header
    int hl = v == 2 ? 6 : 10;
    while (p + (u64)hl <= end && d[p]) {
        const u8 *h = d + p;
        u64 fs = v == 2 ? (u64)(h[3] << 16 | h[4] << 8 | h[5]) : v == 4 ? synch(h + 4) : be32(h + 4);
        if (p + (u64)hl + fs > end) break;
        const u8 *b = h + hl;
        int id = v == 2 ? (memeq(h, "TT2", 3) ? 1 : memeq(h, "TP1", 3) ? 2 : memeq(h, "TAL", 3) ? 3 : 0)
                        : (memeq(h, "TIT2", 4) ? 1 : memeq(h, "TPE1", 4) ? 2 : memeq(h, "TALB", 4) ? 3 : 0);
        if (id && fs > 1) {
            if (id == 1) text(t->title, sizeof t->title, b + 1, (int)fs - 1, b[0]);
            if (id == 2) text(t->artist, sizeof t->artist, b + 1, (int)fs - 1, b[0]);
            if (id == 3) text(t->album, sizeof t->album, b + 1, (int)fs - 1, b[0]);
        }
        p += (u64)hl + fs;
    }
}
static void wav_info(TRACK *t, const u8 *d, u64 n) {     // a .wav's LIST INFO chunk
    for (u64 p = 12; p + 8 <= n; ) {
        u32 len = le32(d + p + 4);
        u64 body = p + 8, stop = body + len < n ? body + len : n;
        if (memeq(d + p, "LIST", 4) && body + 4 <= n && memeq(d + body, "INFO", 4))
            for (u64 q = body + 4; q + 8 <= stop; ) {
                u32 sl = le32(d + q + 4);
                u64 s = q + 8, e = s + sl < stop ? s + sl : stop;
                if (memeq(d + q, "INAM", 4)) text(t->title, sizeof t->title, d + s, (int)(e - s), 0);
                if (memeq(d + q, "IART", 4)) text(t->artist, sizeof t->artist, d + s, (int)(e - s), 0);
                if (memeq(d + q, "IPRD", 4)) text(t->album, sizeof t->album, d + s, (int)(e - s), 0);
                q = s + sl + (sl & 1);
            }
        if (memeq(d + p, "data", 4) && body + len > n) break;   // (only part of the file is here)
        p = body + len + (len & 1);
    }
}
static void tags_from(TRACK *t, const u8 *d, u64 n, int whole) {
    if (n >= 12 && memeq(d, "RIFF", 4) && memeq(d + 8, "WAVE", 4)) wav_info(t, d, n);
    else {
        id3v2(t, d, n);
        if (whole && n >= 128 && memeq(d + n - 128, "TAG", 3)) {   // ID3v1, at the end
            const u8 *v1 = d + n - 128;
            if (!t->title[0]) text(t->title, 31, v1 + 3, 30, 0);
            if (!t->artist[0]) text(t->artist, 31, v1 + 33, 30, 0);
            if (!t->album[0]) text(t->album, 31, v1 + 63, 30, 0);
        }
    }
    t->tagged = 1;
}

// ---------------------------------------------------------------- files
static FILE *open16(const CHAR16 *p) {
    FILE *f;
    return ERR(vol->Open(vol, &f, (CHAR16 *)p, MODE_READ, 0)) ? 0 : f;
}
static void join(CHAR16 *dst, const CHAR16 *dir, const CHAR16 *name) {
    int n = 0;
    for (; dir[n] && n < PATHN - 2; n++) dst[n] = dir[n];
    if (!n || dst[n - 1] != '\\') dst[n++] = '\\';
    for (int i = 0; name[i] && n < PATHN - 1; i++) dst[n++] = name[i] == '/' ? '\\' : name[i];
    dst[n] = 0;
}
static void tidy(CHAR16 *p) {                           // \a\.\b\..\c -> \a\c
    CHAR16 out[PATHN];
    int o = 0, i = 0;
    while (p[i]) {
        while (p[i] == '\\') i++;
        int s = i;
        while (p[i] && p[i] != '\\') i++;
        int l = i - s;
        if (!l || (l == 1 && p[s] == '.')) continue;
        if (l == 2 && p[s] == '.' && p[s + 1] == '.') { while (o > 0 && out[--o] != '\\') {} continue; }
        out[o++] = '\\';
        for (int k = s; k < i && o < PATHN - 1; k++) out[o++] = p[k];
    }
    if (!o) out[o++] = '\\';
    out[o] = 0;
    memcpy(p, out, (UINTN)(o + 1) * 2);
}
// 0..9 as numbers: "track 2" before "track 10"; letters without case
static int natural(const CHAR16 *a, const CHAR16 *b) {
    while (*a && *b) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            u64 x = 0, y = 0;
            while (*a >= '0' && *a <= '9') x = x * 10 + *a++ - '0';
            while (*b >= '0' && *b <= '9') y = y * 10 + *b++ - '0';
            if (x != y) return x < y ? -1 : 1;
            continue;
        }
        int c = wlower(*a), d = wlower(*b);
        if (c != d) return c < d ? -1 : 1;
        a++; b++;
    }
    return *a ? 1 : *b ? -1 : 0;
}
static void add_file(const CHAR16 *p) {
    if (nt >= MAXT) return;
    memset(&tr[nt], 0, sizeof tr[nt]);
    memcpy(tr[nt].path, p, (UINTN)(wlen(p) + 1) * 2);
    nt++;
}
static int add(const CHAR16 *p, int depth);
static void add_playlist(const CHAR16 *p, int depth) {
    FILE *f = open16(p);
    if (!f) return;
    FILE_INFO *fi = finfo(f);
    u64 n = fi && fi->FileSize < (1 << 20) ? fi->FileSize : 0;
    u8 *d = malloc(n + 1);
    UINTN k = n;
    if (!d || ERR(f->Read(f, &k, d))) k = 0;
    f->Close(f);
    CHAR16 dir[PATHN], line[PATHN], full[PATHN];
    memcpy(dir, p, (UINTN)(wlen(p) + 1) * 2);
    for (int i = wlen(dir); i > 0; i--) if (dir[i - 1] == '\\') { dir[i > 1 ? i - 1 : 1] = 0; break; }
    for (UINTN i = 0; i < k; ) {
        UINTN e = i;
        while (e < k && d[e] != '\n' && d[e] != '\r') e++;
        UINTN s = i;
        if (e - s >= 3 && d[s] == 0xef && d[s + 1] == 0xbb && d[s + 2] == 0xbf) s += 3;   // a UTF-8 BOM
        while (s < e && (d[s] == ' ' || d[s] == '\t')) s++;
        if (e - s > 4 && (d[s] == 'F' || d[s] == 'f') && memeq(d + s + 1, "ile", 3)) {    // .pls: File1=x
            UINTN q = s;
            while (q < e && d[q] != '=') q++;
            s = q < e ? q + 1 : e;
        }
        int o = 0;
        for (UINTN q = s; q < e && o < PATHN - 1; ) {
            int used;
            u32 c = utf8(d + q, (int)(e - q), &used);
            q += (UINTN)used;
            line[o++] = c == '/' ? '\\' : c < 0x10000 ? (CHAR16)c : '?';
        }
        while (o && line[o - 1] == ' ') o--;
        line[o] = 0;
        i = e;
        while (i < k && (d[i] == '\n' || d[i] == '\r')) i++;
        if (!o || line[0] == '#' || line[0] == '[' || (o > 1 && line[1] == ':')) continue;   // comments, C:\ ...
        if (line[0] == '\\') memcpy(full, line, (UINTN)(o + 1) * 2);
        else join(full, dir, line);
        tidy(full);
        add(full, depth + 1);
    }
    free(d);
}
static void add_folder(FILE *f, const CHAR16 *p, int depth) {
    typedef struct { CHAR16 name[256]; u8 dir; } ENTRY;
    int max = 4000, n = 0;
    ENTRY *e = alloc_big(sizeof(ENTRY) * (UINTN)max);
    static union { FILE_INFO fi; u8 raw[1024]; } b;
    while (e && n < max) {
        UINTN k = sizeof b;
        if (ERR(f->Read(f, &k, &b)) || !k) break;
        if (b.fi.Name[0] == '.') continue;                   // ., .., hidden (macOS's ._ files)
        int dir = (b.fi.Attribute & 0x10) != 0;
        if (!dir && !audio(b.fi.Name)) continue;
        memcpy(e[n].name, b.fi.Name, sizeof e[n].name);
        e[n].name[255] = 0;
        e[n++].dir = (u8)dir;
    }
    f->Close(f);
    for (int i = 1; i < n; i++)                              // by name (insertion: folders are short)
        for (int j = i; j > 0 && natural(e[j - 1].name, e[j].name) > 0; j--) {
            ENTRY t = e[j]; e[j] = e[j - 1]; e[j - 1] = t;
        }
    CHAR16 full[PATHN];
    for (int i = 0; i < n && nt < MAXT; i++) {
        join(full, p, e[i].name);
        if (e[i].dir) { if (depth < 8) { FILE *g = open16(full); if (g) add_folder(g, full, depth + 1); } }
        else add_file(full);
    }
    if (e) free_big(e);
}
static int add(const CHAR16 *p, int depth) {          // 0 if there's nothing there
    if (depth > 8 || nt >= MAXT) return 1;
    FILE *f = open16(p);
    if (!f) { if (depth) missing++; return 0; }          // (in a playlist: counted)
    FILE_INFO *fi = finfo(f);
    if (fi && fi->Attribute & 0x10) { add_folder(f, p, depth); return 1; }
    f->Close(f);
    if (playlist(p)) add_playlist(p, depth);
    else add_file(p);
    return 1;
}

// what a track is called: Artist - Title, or its file's name
static void called(int i, char *out, int max) {
    TRACK *t = &tr[i];
    out[0] = 0;
    if (t->title[0]) {
        if (t->artist[0] && slen(t->artist) + slen(t->title) + 4 < max) { scpy(out, t->artist); scat(out, " - "); }
        int n = slen(out);
        for (int k = 0; t->title[k] && n < max - 1; k++) out[n++] = t->title[k];
        out[n] = 0;
        return;
    }
    const CHAR16 *p = t->path, *name = p;
    for (; *p; p++) if (*p == '\\') name = p + 1;
    int n = 0, l = wlen(name);
    if (l > 4 && name[l - 4] == '.') l -= 4;
    for (int k = 0; k < l && n < max - 1; k++) if (fold(name[k])) out[n++] = fold(name[k]);
    out[n] = 0;
}
static void peek_tags(int i) {                          // from the start of the file (for the list)
    static u8 head[65536];
    TRACK *t = &tr[i];
    if (t->tagged) return;
    t->tagged = 1;
    FILE *f = open16(t->path);
    if (!f) return;
    UINTN k = sizeof head;
    if (!ERR(f->Read(f, &k, head))) tags_from(t, head, k, 0);
    f->Close(f);
}

// ---------------------------------------------------------------- order
static u64 rs;
static u32 rnd(u32 n) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (u32)(rs % n); }
static void reorder(int on) {                           // the one playing stays, first
    int cur = order[at];
    if (on) {
        for (int i = 0; i < nt; i++) order[i] = i;
        order[cur] = 0; order[0] = cur;
        for (int i = nt - 1; i > 1; i--) { int j = 1 + (int)rnd((u32)i); int t = order[i]; order[i] = order[j]; order[j] = t; }
        at = 0;
    } else {
        for (int i = 0; i < nt; i++) order[i] = i;
        at = cur;
    }
}

// ================================================================ one track's sound
static u8 *fbuf, *data;                     // the file; the sound in it
static short *pcm;                          // an .mp3, decoded
static u64 frames;                          // how many frames (one sample per channel)
static int fmt, ch, bits, bps;
static u32 rate;
static int W, H;

static void line(int row, int attr, const char *s) {
    char b[256];
    int i = 0, w = W - 1 < 255 ? W - 1 : 255;
    for (; s[i] && i < w; i++) b[i] = s[i];
    for (; i < w; i++) b[i] = ' ';
    b[i] = 0;
    con_goto(0, row); con_attr(attr); print("%s", b);
}
static void num(char *s, u64 v) {
    char d[24]; int n = 0;
    do d[n++] = (char)('0' + v % 10); while ((v /= 10) && n < 23);
    int l = slen(s);
    while (n) s[l++] = d[--n];
    s[l] = 0;
}
static void clock(char *s, double t) {      // 1:02:03 or 2:03
    u64 x = (u64)t, h = x / 3600, m = x / 60 % 60, sec = x % 60;
    int n = 0;
    if (h) { if (h >= 10) s[n++] = '0' + h / 10 % 10; s[n++] = '0' + h % 10; s[n++] = ':'; s[n++] = '0' + m / 10; }
    else if (m >= 10) s[n++] = '0' + m / 10;
    s[n++] = '0' + m % 10; s[n++] = ':'; s[n++] = '0' + sec / 10; s[n++] = '0' + sec % 10; s[n] = 0;
}

static const char *open_wav(u8 *w, u64 size) {
    u64 dlen = 0;
    data = 0;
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
        return "that kind of .wav isn't supported (16-bit is the usual kind)";
    bps = bits / 8;
    frames = dlen / ((u64)bps * ch);
    return 0;
}
#ifdef MP3
static void decoding(u64 done, u64 len) {
    char s[60] = "decoding the mp3... ";
    num(s, done * 100 / len); scat(s, "%");
    line(5, 0x08, s);
}
static const char *open_mp3(u8 *w, u64 size) {
    if (!mp3_is(w, size)) return "that isn't a .wav or .mp3 file";
    int c, r;
    u64 n = mp3_scan(w, size, &c, &r);
    if (!n) return "the .mp3 file is damaged (no sound in it)";
    pcm = alloc_big(n * (u64)c * 2 + 16);
    if (!pcm) return "not enough memory to decode it";
    frames = mp3_decode(w, size, pcm, n, decoding);
    free_big(fbuf); fbuf = 0;
    data = (u8 *)pcm; fmt = 1; bits = 16; bps = 2; ch = c; rate = (u32)r;
    return 0;
}
#else
static const char *open_mp3(u8 *w, u64 size) {
    (void)size;
    return w[0] == 'I' || w[0] == 0xff ? "mp3 isn't built in (make fetch gets minimp3 and shine, then make)"
                                       : "that isn't a .wav file";
}
#endif
static const char *load(int i) {
    if (fbuf) { free_big(fbuf); fbuf = 0; }
    if (pcm) { free_big(pcm); pcm = 0; }
    frames = 0;
    FILE *f = open16(tr[i].path);
    if (!f) return "can't find that file";
    FILE_INFO *fi = finfo(f);
    u64 size = fi ? fi->FileSize : 0, done = 0;
    fbuf = alloc_big(size + 16);
    if (!fbuf) { f->Close(f); return "not enough memory to read it"; }
    while (done < size) {
        UINTN k = size - done > (8 << 20) ? 8 << 20 : size - done;
        if (ERR(f->Read(f, &k, fbuf + done)) || !k) break;
        done += k;
        if (size > (32 << 20)) { char s[40] = "loading... "; num(s, done * 100 / size); scat(s, "%"); line(5, 0x08, s); }
    }
    f->Close(f);
    if (done < size) return "couldn't read it";
    tr[i].title[0] = tr[i].artist[0] = tr[i].album[0] = 0;
    tags_from(&tr[i], fbuf, size, 1);
    if (size >= 12 && memeq(fbuf, "RIFF", 4) && memeq(fbuf + 8, "WAVE", 4)) return open_wav(fbuf, size);
    return size < 4 ? "that isn't a .wav or .mp3 file" : open_mp3(fbuf, size);
}
static float sample(u64 f, int c) {         // -1 .. 1
    if (f >= frames) return 0;
    const u8 *q = data + (f * ch + c) * bps;
    if (fmt == 3) { float v; memcpy(&v, q, 4); return v; }
    if (bits == 8) return (q[0] - 128) / 128.0f;
    if (bits == 16) { i16 x; memcpy(&x, q, 2); return x / 32768.0f; }
    if (bits == 24) return (i32)((u32)q[0] << 8 | (u32)q[1] << 16 | (u32)q[2] << 24) / 2147483648.0f;
    i32 x; memcpy(&x, q, 4); return x / 2147483648.0f;
}
static void lr(u64 f, float *l, float *r) {
    if (ch == 1) { *l = *r = sample(f, 0); return; }
    *l = sample(f, 0); *r = sample(f, 1);
    if (ch > 2) {                           // more: the rest into both sides
        float m = 0;
        for (int c = 2; c < ch; c++) m += sample(f, c);
        m /= ch - 2;
        *l = (*l + m) / 2; *r = (*r + m) / 2;
    }
}

// ================================================================ the screen
//  0  listen   track 3 of 42   shuffle  repeat
//  2  Title                                   (white)
//  3  Artist - Album                          (grey)
//  5  1:02 / 3:45  [######--------]  volume 5   playing
//  7  the keys
//  9+ the tracks, the one playing lit up
#define LIST_TOP 9
static void draw_top(void) {
    char s[200] = " listen   track ";
    num(s, (u64)at + 1); scat(s, " of "); num(s, (u64)nt);
    if (shuffle) scat(s, "   shuffle");
    if (loop) scat(s, "   repeat");
    line(0, 0x70, s);
}
static void draw_list(void) {
    int rows = H - LIST_TOP;
    if (rows < 1) return;
    int first = at - rows / 3;
    if (first > nt - rows) first = nt - rows;
    if (first < 0) first = 0;
    for (int r = 0; r < rows; r++) {
        int k = first + r;
        if (k >= nt) { line(LIST_TOP + r, 0x07, ""); continue; }
        peek_tags(order[k]);
        char s[200] = "", name[160];
        s[0] = k == at ? '>' : ' '; s[1] = 0;
        int width = 1 + (nt >= 1000 ? 4 : nt >= 100 ? 3 : nt >= 10 ? 2 : 1);
        char nb[12] = ""; num(nb, (u64)k + 1);
        for (int p = slen(nb); p < width; p++) scat(s, " ");
        scat(s, nb); scat(s, "  ");
        called(order[k], name, sizeof name);
        scat(s, name);
        line(LIST_TOP + r, k == at ? 0x0f : tr[order[k]].bad ? 0x08 : 0x07, s);
    }
}
static void draw_track(const char *err) {
    TRACK *t = &tr[order[at]];
    char s[200];
    called(order[at], s, sizeof s);
    if (t->title[0]) { scpy(s, t->title); }
    line(2, 0x0f, s);
    s[0] = 0;
    if (err) scpy(s, err);
    else {
        if (t->title[0] && t->artist[0]) scat(s, t->artist);
        if (t->album[0]) { if (s[0]) scat(s, "  -  "); scat(s, t->album); }
        if (s[0]) scat(s, "    ");
        scat(s, ch == 1 ? "mono, " : ch == 2 ? "stereo, " : "surround, ");
        num(s, rate); scat(s, " Hz");
    }
    line(3, err ? 0x0c : 0x07, s);
}
static void draw_all(const char *err) {
    con_clear();
    draw_top();
    draw_track(err);
    line(5, 0x07, "");
    line(7, 0x08, "space pause  left/right 10 s  PgUp/PgDn 1 min  up/down volume  n/b next/back  s shuffle  r repeat  q quit");
    draw_list();
}

// Plays the loaded track: 1 when it's done (or n), -1 for back, 0 to quit
static int play(void) {
    double step = (double)rate / 48000, pos = 0;   // pos: where we are in the file, in its frames
    double total = (double)frames / rate;
    char t1[16], t2[16];
    clock(t2, total);
    static short buf[4800 * 2];
    int paused = 0, shown = -1, last_vol = -1;
    for (;;) {
        int k = pollkey();
        if (k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c')) return 0;
        double here = pos - sound_stream_waiting() * step;           // what's being heard
        if (here < 0) here = 0;
        if (k == 'n' || k == 'N') { sound_stream_clear(); return 1; }
        if (k == 'b' || k == 'B') {
            sound_stream_clear();
            if (here / rate < 3) return -1;                         // (later in a track: its start)
            pos = here = 0;
        }
        if (k == 's' || k == 'S') { shuffle = !shuffle; reorder(shuffle); draw_top(); draw_list(); }
        if (k == 'r' || k == 'R') { loop = !loop; draw_top(); }
        if (k == ' ' || k == 'p' || k == 'P') { paused = !paused; sound_stream_clear(); pos = here; }
        int jump = k == K_LEFT ? -10 : k == K_RIGHT ? 10 : k == K_PGUP ? -60 : k == K_PGDN ? 60 : 0;
        if (jump) {
            sound_stream_clear();
            pos = here + (double)jump * rate;
            if (pos < 0) pos = 0;
            if (pos > frames) pos = (double)frames;
            here = pos;
        }
        if (k == K_UP || k == '+' || k == '=') sound_volume(sound_volume(-1) + 1);
        if (k == K_DOWN || k == '-') { int v = sound_volume(-1); if (v > 0) sound_volume(v - 1); }
        if (!paused) {                       // keep 0.5 s handed over
            while (sound_stream_waiting() < 24000 && pos < frames) {
                int n = 0;
                for (; n < 4800 && pos < frames; n++) {
                    u64 f = (u64)pos;
                    float fr = (float)(pos - f), l0, r0, l1, r1;
                    lr(f, &l0, &r0); lr(f + 1, &l1, &r1);
                    float l = l0 + (l1 - l0) * fr, r = r0 + (r1 - r0) * fr;
                    buf[n * 2] = (short)(l > 1 ? 32767 : l < -1 ? -32767 : l * 32767);
                    buf[n * 2 + 1] = (short)(r > 1 ? 32767 : r < -1 ? -32767 : r * 32767);
                    pos += step;
                }
                int took = 0;
                while (took < n) { int t = sound_stream(buf + took * 2, n - took); if (t <= 0) break; took += t; }
                if (took < n) { pos -= (n - took) * step; break; }
            }
            if (pos >= frames && sound_stream_waiting() == 0) return 1;  // the end
        }
        int sec = (int)(here / rate), vol = sound_volume(-1);
        if (sec != shown || vol != last_vol || k >= 0) {
            shown = sec; last_vol = vol;
            clock(t1, here / rate);
            char s[200] = "  ";
            scat(s, t1); scat(s, " / "); scat(s, t2); scat(s, "  [");
            int fill = (int)(here / (frames ? frames : 1) * 30);
            for (int i = 0; i < 30; i++) scat(s, i < fill ? "#" : "-");
            scat(s, "]  volume "); num(s, (u64)vol);
            scat(s, paused ? "     paused" : "     playing");
            line(5, 0x07, s);
        }
        sleep_ms(20);
    }
}

// ================================================================ start
static int save_list(const char *name) {
    u8 *out = alloc_big((u64)nt * PATHN * 3 + 64);
    if (!out) return 0;
    UINTN n = 0;
    for (int i = 0; i < nt; i++) {
        for (const CHAR16 *p = tr[order[i]].path; *p; p++) {    // UTF-8, with / between names
            u32 c = *p == '\\' ? '/' : *p;
            if (c < 0x80) out[n++] = (u8)c;
            else if (c < 0x800) { out[n++] = (u8)(0xc0 | c >> 6); out[n++] = (u8)(0x80 | (c & 63)); }
            else { out[n++] = (u8)(0xe0 | c >> 12); out[n++] = (u8)(0x80 | (c >> 6 & 63)); out[n++] = (u8)(0x80 | (c & 63)); }
        }
        out[n++] = '\n';
    }
    int ok = write_file(name, out, n);
    free_big(out);
    return ok;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[1000], *w[40], save[300] = "";
    scpy(a, args);
    int n = split(a, w, 40), items = 0, gone = 0;
#ifdef LISTEN_TEST
    int dump = 0;
#endif
    for (int i = 0; i < n; i++) {
        if (seq(w[i], "-shuffle") || seq(w[i], "-s")) shuffle = 1;
        else if (seq(w[i], "-loop") || seq(w[i], "-l") || seq(w[i], "-repeat")) loop = 1;
#ifdef LISTEN_TEST
        else if (seq(w[i], "-dump")) dump = 1;
#endif
        else if (seq(w[i], "-save") && i + 1 < n && slen(w[i + 1]) < 290) scpy(save, w[++i]);
        else w[items++] = w[i];
    }
    if (!items) {
        print("usage: listen [-shuffle] [-loop] [-save list.txt] file|folder|playlist ...\n");
        print("  .wav and .mp3 files; a folder plays all of them in it, by name; a playlist (.txt, .m3u)\n");
        print("  has a file or folder a line\n");
        return 1;
    }
#ifndef LISTEN_TEST
    if (!save[0] && sound_stream_waiting() < 0) { print("listen: there's no sound driver here (it's in the ThinkPad build: HDA=1)\n"); return 1; }
#endif
    tr = alloc_big(sizeof(TRACK) * MAXT);
    order = alloc_big(sizeof(int) * MAXT);
    if (!tr || !order) { print("listen: not enough memory\n"); return 1; }
    for (int i = 0; i < items; i++) {
        char p[400];
        CHAR16 wp[PATHN];
        full_path(w[i], p);
        int k = 0;
        for (; p[k] && k < PATHN - 1; k++) wp[k] = (u8)p[k];
        wp[k] = 0;
        if (!k) { wp[0] = '\\'; wp[1] = 0; }
        if (!add(wp, 0)) { print("listen: can't find %s\n", w[i]); gone++; }
    }
    if (missing) print("listen: %d file%s in the playlist %s missing\n", missing, missing == 1 ? "" : "s", missing == 1 ? "is" : "are");
    if (!nt) { print("listen: no .wav or .mp3 files there\n"); return 1; }
    if (nt >= MAXT) print("listen: only the first %d tracks\n", MAXT);
    if (gone || missing) sleep_ms(1500);
    EFI_TIME t;
    rs = time_us() * 0x9e3779b97f4a7c15ull + 1;
    if (get_time(&t)) rs ^= ((u64)t.Day * 86400 + t.Hour * 3600 + t.Minute * 60 + t.Second) * 0xff51afd7ed558ccdull;
    for (int i = 0; i < nt; i++) order[i] = i;
    if (shuffle) {
        at = (int)rnd((u32)nt);                          // a random first track too
        reorder(1);
    }
    if (save[0]) {
        if (!save_list(save)) { print("listen: can't write %s\n", save); return 1; }
        print("saved %d tracks to %s (edit it, then: listen %s)\n", nt, save, save);
        return 0;
    }
#ifdef LISTEN_TEST
    // make -B build/bin/apps/listen.efi TEST=-DLISTEN_TEST: each track's tags and sound are listed,
    // and the first one's sound goes into /home/out.wav (with -dump; without it, the screen, silent)
    for (at = 0; dump && at < nt; at++) {
        char name[160];
        const char *err = load(order[at]);
        called(order[at], name, sizeof name);
        print("%d. %s | %s | %s | %s", at + 1, name, tr[order[at]].title, tr[order[at]].artist, tr[order[at]].album);
        if (err) { print(" | %s\n", err); continue; }
        print(" | %d frames, %d ch, %d Hz\n", (int)frames, ch, (int)rate);
        if (at == 0 && fmt == 1 && bits == 16) {
            u64 bytes = frames * ch * 2;
            u8 *o = alloc_big(bytes + 44);
            u32 v[11] = { 0x46464952, 36 + (u32)bytes, 0x45564157, 0x20746d66, 16, 1u | (u32)ch << 16, rate,
                          rate * 2 * (u32)ch, (u32)(2 * ch) | 16u << 16, 0x61746164, (u32)bytes };
            memcpy(o, v, 44); memcpy(o + 44, data, bytes);
            if (!write_file("/home/out.wav", o, bytes + 44)) print("   (couldn't write /home/out.wav)\n");
        }
    }
    if (dump) return 0;
#endif
    con_size(&W, &H);
    if (W > 250) W = 250;
    con_cursor(0);
    int fails = 0;
    for (;;) {
        draw_all(0);
        const char *err = load(order[at]);
        int r;
        if (err) {
            tr[order[at]].bad = 1;
            draw_track(err);
            draw_list();
            if (++fails >= nt) { sleep_ms(1500); break; }
            r = 1;
            for (int i = 0; i < 150; i++) {                  // 1.5 s to read it (q still quits)
                int k = pollkey();
                if (k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c')) { r = 0; break; }
                if (k == 'b' || k == 'B') { r = -1; break; }
                if (k >= 0) break;
                sleep_ms(10);
            }
        } else {
            fails = 0;
            draw_track(0);
            draw_list();
            r = play();
        }
        if (!r) break;
        if (r > 0) {
            if (++at >= nt) { if (!loop) break; at = 0; }
        } else if (at > 0) at--;
        else if (loop) at = nt - 1;
    }
    sound_stream_clear();
    con_attr(0x07);
    con_clear();
    con_cursor(1);
    return 0;
}
