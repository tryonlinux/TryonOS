// view: look at pictures: photos, drawings, screenshots. JPEG, PNG, GIF (animated too), BMP, TGA,
// PSD, PNM (read by stb_image: src/image).
//
//   view                 the pictures in this folder
//   view photos          the pictures in a folder (by name: "2.jpg" before "10.jpg")
//   view cat.jpg         that picture, then the others in its folder
//   view -slideshow photos   one after another, every 5 seconds (-slideshow 10: every 10)
//
//   right, Space, n, PgDn   the next picture        left, Backspace, b, PgUp   back one
//   Home / End              the first / last         z or 1    actual size / fit the screen
//   + / -                   zoom in / out (arrows move around a big one; Enter fits it again)
//   r                       turn it a quarter (clockwise)    i    the name, size and number
//   s                       slideshow on / off       q, Esc    back to the shell
//
// Pictures fit the screen: big ones are shrunk smoothly (each screen pixel averages the picture's
// pixels under it), small ones grow by whole steps, so pixel art and drawings stay sharp. Phone
// photos are turned the way they were taken (their EXIF tag). See-through parts show a checkerboard.
#include "../../lib.h"
#ifdef PICTURES
#include "../../image/image.h"
#endif

ABOUT("[-slideshow [seconds]] [picture|folder ...]", "look at pictures: JPEG, PNG, WebP, GIF, BMP (arrows: next/back, z zoom, q quit)")

#define MAXP 8000
#define PATHN 260
typedef struct { CHAR16 path[PATHN]; } PIC;
static PIC *pics;
static int np, cur;

// ---------------------------------------------------------------- names and folders (UTF-16)
static int wlen(const CHAR16 *s) { int n = 0; while (s[n]) n++; return n; }
static int wlower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c >= 0xc0 && c <= 0xde && c != 0xd7 ? c + 32 : c; }
static int wends(const CHAR16 *s, const char *ext) {
    int n = wlen(s), e = slen(ext);
    if (n < e) return 0;
    for (int i = 0; i < e; i++) if (wlower(s[n - e + i]) != ext[i]) return 0;
    return 1;
}
static int picture(const CHAR16 *s) {
    static const char *ext[] = { ".jpg", ".jpeg", ".jfif", ".png", ".gif", ".bmp", ".tga", ".psd", ".ppm", ".pgm", ".pnm", ".pic", ".webp", 0 };
    for (int i = 0; ext[i]; i++) if (wends(s, ext[i])) return 1;
    return 0;
}
static char fold(u32 c) {                               // a letter for the screen (plain ASCII)
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    if (c >= 0x300 && c < 0x370) return 0;
    if (c < 32) return ' ';
    if (c < 127) return (char)c;
    if (c >= 0xc0 && c <= 0xff) return latin[c - 0xc0];
    if (c == 0x2018 || c == 0x2019) return '\'';
    if (c == 0x201c || c == 0x201d) return '"';
    if (c == 0x2013 || c == 0x2014) return '-';
    return '?';
}
static FILE *open16(const CHAR16 *p) {
    FILE *f;
    return ERR(vol->Open(vol, &f, (CHAR16 *)p, MODE_READ, 0)) ? 0 : f;
}
static void join(CHAR16 *dst, const CHAR16 *dir, const CHAR16 *name) {
    int n = 0;
    for (; dir[n] && n < PATHN - 2; n++) dst[n] = dir[n];
    if (!n || dst[n - 1] != '\\') dst[n++] = '\\';
    for (int i = 0; name[i] && n < PATHN - 1; i++) dst[n++] = name[i];
    dst[n] = 0;
}
static int natural(const CHAR16 *a, const CHAR16 *b) {  // "2" before "10"; letters without case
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
static void add_pic(const CHAR16 *p) {
    if (np >= MAXP) return;
    memcpy(pics[np].path, p, (UINTN)(wlen(p) + 1) * 2);
    np++;
}
// the pictures in folder p, by name (only this folder: a photo folder's folders are other albums)
static void add_folder(FILE *f, const CHAR16 *p) {
    static union { FILE_INFO fi; u8 raw[1024]; } b;
    CHAR16 full[PATHN];
    int first = np;
    while (np < MAXP) {
        UINTN k = sizeof b;
        if (ERR(f->Read(f, &k, &b)) || !k) break;
        if (b.fi.Name[0] == '.' || (b.fi.Attribute & 0x10) || !picture(b.fi.Name)) continue;
        join(full, p, b.fi.Name);
        add_pic(full);
    }
    f->Close(f);
    for (int i = first + 1; i < np; i++)
        for (int j = i; j > first && natural(pics[j - 1].path, pics[j].path) > 0; j--) {
            PIC t = pics[j]; pics[j] = pics[j - 1]; pics[j - 1] = t;
        }
}

// ---------------------------------------------------------------- the screen
static u32 *scr;
static int SW, SH;
static void text(int x, int y, int sc, u32 color, const char *s) {   // gfx_glyph's 5x7 letters
    for (; *s; s++, x += 6 * sc) {
        const u8 *g = gfx_glyph((u8)*s);
        if (!g) continue;
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (g[r] & (16 >> c))
                    for (int yy = 0; yy < sc; yy++)
                        for (int xx = 0; xx < sc; xx++) {
                            int px = x + c * sc + xx, py = y + r * sc + yy;
                            if (px >= 0 && py >= 0 && px < SW && py < SH) scr[py * SW + px] = color;
                        }
    }
}
static void bar(const char *s, int top) {               // a line of text on a dark strip
    int sc = SH >= 1000 ? 3 : 2, h = 7 * sc + 2 * sc * 2, y0 = top ? 0 : SH - h;
    for (int y = y0; y < y0 + h; y++)
        for (int x = 0; x < SW; x++) { u32 p = scr[y * SW + x]; scr[y * SW + x] = (p >> 2 & 0x3f3f3f); }
    text(4 * sc, y0 + 2 * sc, sc, 0xffffff, s);
}
static void num(char *s, u64 v) {
    char d[24]; int n = 0;
    do d[n++] = (char)('0' + v % 10); while ((v /= 10) && n < 23);
    int l = slen(s);
    while (n) s[l++] = d[--n];
    s[l] = 0;
}

// ---------------------------------------------------------------- the picture
static u32 *img;                    // all its frames, 0xAARRGGBB
static int iw, ih, frames, frame, *delays;
static double zoom;                 // screen pixels per picture pixel; 0: fit the screen
static double cx, cy;               // the picture's point at the screen's middle
static const char *why;

static void name_of(int i, char *out, int max) {
    const CHAR16 *p = pics[i].path, *n = p;
    for (; *p; p++) if (*p == '\\') n = p + 1;
    int o = 0;
    for (; *n && o < max - 1; n++) { char c = fold(*n); if (c) out[o++] = c; }
    out[o] = 0;
}
static void unload(void) {
#ifdef PICTURES
    if (img) image_free(img);
    if (delays) image_free(delays);
#endif
    img = 0; delays = 0; frames = 0;
}
static void load(int i) {
    unload();
    why = 0;
    frame = 0;
    char name[200], s[260] = "loading ";
    name_of(i, name, sizeof name);
    scat(s, name); scat(s, "...");
    for (int k = 0; k < SW * SH; k++) scr[k] = 0;
    bar(s, 0);
    gfx_show();
    FILE *f = open16(pics[i].path);
    if (!f) { why = "can't open it"; return; }
    FILE_INFO *fi = finfo(f);
    u64 size = fi ? fi->FileSize : 0, done = 0;
    u8 *d = alloc_big(size + 16);
    if (!d) { f->Close(f); why = "not enough memory to read it"; return; }
    while (done < size) {
        UINTN k = size - done > (8 << 20) ? 8 << 20 : size - done;
        if (ERR(f->Read(f, &k, d + done)) || !k) break;
        done += k;
    }
    f->Close(f);
    if (done < size) { free_big(d); why = "couldn't read it"; return; }
#ifdef PICTURES
    img = image_read(d, size, &iw, &ih, &frames, &delays);
    if (!img) why = image_why();
#else
    why = "pictures aren't built in (make fetch gets stb_image, then make)";
#endif
    free_big(d);
    zoom = 0;
    cx = iw / 2.0; cy = ih / 2.0;
}
static void turn(void) {                                // a quarter turn clockwise, every frame
    u32 *t = alloc_big((u64)iw * ih * 4 * frames);
    if (!t) return;
    for (int f = 0; f < frames; f++) {
        u32 *s = img + (u64)iw * ih * f, *o = t + (u64)iw * ih * f;
        for (int y = 0; y < ih; y++)
            for (int x = 0; x < iw; x++) o[(u64)x * ih + (ih - 1 - y)] = s[(u64)y * iw + x];
    }
    memcpy(img, t, (u64)iw * ih * 4 * frames);
    free_big(t);
    int w = iw; iw = ih; ih = w;
    double c = cx; cx = ih - cy; cy = c;
    (void)cx;
}
static double fit(void) {                               // the zoom that fits the screen
    double s = (double)SW / iw, t = (double)SH / ih;
    if (t < s) s = t;
    if (s >= 1) s = (double)(int)s;                     // small ones: whole steps (sharp)
    return s;
}
static void keep_in(double z) {                         // no panning past the edges
    double hw = SW / z / 2, hh = SH / z / 2;
    if (iw <= 2 * hw) cx = iw / 2.0; else { if (cx < hw) cx = hw; if (cx > iw - hw) cx = iw - hw; }
    if (ih <= 2 * hh) cy = ih / 2.0; else { if (cy < hh) cy = hh; if (cy > ih - hh) cy = ih - hh; }
}
static int *x0s, *x1s;
static void draw(int info, int show_frame) {
    for (int k = 0; k < SW * SH; k++) scr[k] = 0;
    if (!img) {
        char s[300] = "", name[200];
        name_of(cur, name, sizeof name);
        scat(s, name); scat(s, ": "); scat(s, why ? why : "?");
        bar(s, 0);
        gfx_show();
        return;
    }
    double z = zoom > 0 ? zoom : fit();
    keep_in(z);
    const u32 *src = img + (u64)iw * ih * show_frame;
    // the screen's columns and rows, as runs of the picture's [x0, x1) and [y0, y1)
    double left = cx - SW / z / 2, top = cy - SH / z / 2;
    int dx0 = 0, dx1 = SW, dy0 = 0;
    if (left < 0) { dx0 = (int)(-left * z + 0.5); left = 0; }
    if (top < 0) { dy0 = (int)(-top * z + 0.5); top = 0; }
    for (int x = dx0; x < SW; x++) {
        double a = left + (x - dx0) / z, b = left + (x - dx0 + 1) / z;
        int i0 = (int)a, i1 = (int)b;
        if (i0 >= iw) { dx1 = x; break; }
        if (i1 <= i0) i1 = i0 + 1;
        if (i1 > iw) i1 = iw;
        x0s[x] = i0; x1s[x] = i1;
    }
    for (int y = dy0; y < SH; y++) {
        double a = top + (y - dy0) / z, b = top + (y - dy0 + 1) / z;
        int j0 = (int)a, j1 = (int)b;
        if (j0 >= ih) break;
        if (j1 <= j0) j1 = j0 + 1;
        if (j1 > ih) j1 = ih;
        u32 *row = scr + (u64)y * SW;
        for (int x = dx0; x < dx1; x++) {
            u32 r = 0, g = 0, bl = 0, al = 0, n = 0;
            for (int j = j0; j < j1; j++) {
                const u32 *p = src + (u64)j * iw;
                for (int i = x0s[x]; i < x1s[x]; i++) {
                    u32 c = p[i], a8 = c >> 24;
                    r += (c >> 16 & 255) * a8; g += (c >> 8 & 255) * a8; bl += (c & 255) * a8; al += a8; n++;
                }
            }
            u32 chk = ((x >> 4) + (y >> 4)) & 1 ? 0x505050 : 0x383838, A = al / n;
            u32 cr = al ? r / al : 0, cg = al ? g / al : 0, cb = al ? bl / al : 0;
            cr = (cr * A + (chk >> 16 & 255) * (255 - A)) / 255;
            cg = (cg * A + (chk >> 8 & 255) * (255 - A)) / 255;
            cb = (cb * A + (chk & 255) * (255 - A)) / 255;
            row[x] = cr << 16 | cg << 8 | cb;
        }
    }
    if (info) {
        char s[400] = "", name[200];
        name_of(cur, name, sizeof name);
        scat(s, name); scat(s, "   ");
        num(s, (u64)iw); scat(s, "x"); num(s, (u64)ih);
        if (frames > 1) { scat(s, ", "); num(s, (u64)frames); scat(s, " frames"); }
        scat(s, "   "); num(s, (u64)(z * 100 + 0.5)); scat(s, "%   ");
        num(s, (u64)cur + 1); scat(s, " of "); num(s, (u64)np);
        bar(s, 0);
        bar("arrows next/back   z actual size   + - zoom   r turn   i info   s slideshow   q quit", 1);
    }
    gfx_show();
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[1000], *w[40];
    scpy(a, args);
    int n = split(a, w, 40), items = 0, slide = 0;
    for (int i = 0; i < n; i++) {
        if (seq(w[i], "-slideshow") || seq(w[i], "-s")) {
            slide = 5;
            if (i + 1 < n && w[i + 1][0] >= '0' && w[i + 1][0] <= '9') { slide = 0; for (char *c = w[++i]; *c >= '0' && *c <= '9'; c++) slide = slide * 10 + *c - '0'; }
            if (slide < 1) slide = 1;
        } else w[items++] = w[i];
    }
    pics = alloc_big(sizeof(PIC) * MAXP);
    if (!pics) { print("view: not enough memory\n"); return 1; }
    static char dot[] = ".";
    if (!items) { w[0] = dot; items = 1; }
    for (int i = 0; i < items; i++) {
        char p[400];
        CHAR16 wp[PATHN];
        full_path(w[i], p);
        int k = 0;
        for (; p[k] && k < PATHN - 1; k++) wp[k] = (u8)p[k];
        wp[k] = 0;
        if (!k) { wp[0] = '\\'; wp[1] = 0; }
        FILE *f = open16(wp);
        if (!f) { print("view: can't find %s\n", w[i]); continue; }
        FILE_INFO *fi = finfo(f);
        if (fi && fi->Attribute & 0x10) { add_folder(f, wp); continue; }
        f->Close(f);
        if (items == 1) {                               // one picture: its folder, starting there
            CHAR16 dir[PATHN];
            memcpy(dir, wp, sizeof dir);
            int l = wlen(dir);
            while (l > 0 && dir[l - 1] != '\\') l--;
            dir[l > 1 ? l - 1 : 1] = 0;
            FILE *d = open16(dir);
            if (d) add_folder(d, dir);
            for (int j = 0; j < np; j++) if (!natural(pics[j].path, wp) && wlen(pics[j].path) == k) cur = j;
            if (!np || natural(pics[cur].path, wp)) { np = 0; add_pic(wp); cur = 0; }
        } else add_pic(wp);
    }
    if (!np) { print("view: no pictures there (.jpg .png .gif .bmp ...)\n"); return 1; }
#ifndef PICTURES
    print("view: pictures aren't built in (make fetch gets stb_image, then make)\n");
    return 1;
#endif
    gfx_setting = "native";                             // the screen as it is, a pixel for a pixel
    gfx_sharp = 1;
    scr = gfx_start(&SW, &SH);
    if (!scr) { print("view: no graphics screen here\n"); return 1; }
    x0s = alloc_big((u64)SW * 8); x1s = alloc_big((u64)SW * 8);
    int info = 0, dirty = 1;
    u64 shown_at = time_us(), frame_at = time_us();
    load(cur);
    for (;;) {
        int k = pollkey();
        u64 now = time_us();
        int go = 0;
        double z = img ? (zoom > 0 ? zoom : fit()) : 1;
        int big = img && (iw * z > SW + 1 || ih * z > SH + 1);   // panning: the arrows move around
        if (k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c')) break;
        else if (k == ' ' || k == 'n' || k == 'N' || k == K_PGDN || (k == K_RIGHT && !big)) go = 1;
        else if (k == '\b' || k == 127 || k == 'b' || k == 'B' || k == K_PGUP || (k == K_LEFT && !big)) go = -1;
        else if (k == K_HOME) { if (cur) { cur = 0; load(cur); dirty = 1; } }
        else if (k == K_END) { if (cur != np - 1) { cur = np - 1; load(cur); dirty = 1; } }
        else if (k == 'i' || k == 'I') { info = !info; dirty = 1; }
        else if (k == 's' || k == 'S') { slide = slide ? 0 : 5; shown_at = now; }
        else if (img && (k == 'r' || k == 'R')) { turn(); dirty = 1; }
        else if (img && (k == 'z' || k == 'Z' || k == '1')) { zoom = zoom > 0 && zoom == 1 ? 0 : 1; dirty = 1; }
        else if (img && (k == '\r' || k == '\n' || k == 'f' || k == 'F')) { zoom = 0; dirty = 1; }
        else if (img && (k == '+' || k == '=')) { zoom = z * 1.5; if (zoom > 64) zoom = 64; dirty = 1; }
        else if (img && k == '-') { double f = fit(); zoom = z / 1.5; if (zoom <= f) zoom = 0; dirty = 1; }
        else if (big && (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN)) {
            double step = (SW < SH ? SW : SH) / 4.0 / z;
            if (k == K_LEFT) cx -= step;
            if (k == K_RIGHT) cx += step;
            if (k == K_UP) cy -= step;
            if (k == K_DOWN) cy += step;
            dirty = 1;
        }
        if (slide && !go && now - shown_at > (u64)slide * 1000000) go = 1;
        if (go) {
            int was = cur;
            cur = (cur + go + np) % np;
            if (cur != was || !img) { load(cur); }
            dirty = 1;
            shown_at = now;
        }
        if (img && frames > 1) {                        // an animated GIF
            int d = delays && delays[frame] > 0 ? delays[frame] : 100;
            if (d < 20) d = 100;                       // (browsers do the same with 0-10 ms frames)
            if (now - frame_at > (u64)d * 1000) { frame = (frame + 1) % frames; frame_at = now; dirty = 1; }
        }
        if (dirty) { draw(info, frame); dirty = 0; }
        sleep_ms(10);
    }
    unload();
    gfx_end();
    return 0;
}
