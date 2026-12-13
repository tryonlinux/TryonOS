// wiki: Wikipedia (or any Kiwix .zim file) offline. The articles are HTML; this lays them out as
// text on the console, with links to follow and pictures to look at full screen.
// The files come from download.kiwix.org and go in /data/wikipedia (src/wiki/zim.c reads them).
#include "../../lib.h"
#include "../../wiki/zim.h"
#ifdef PICTURES
#include "../../image/image.h"
#endif

ABOUT("[file.zim] [title]", "read Wikipedia offline: Kiwix .zim files in /data/wikipedia (s search, Tab links, Enter follow, Backspace back)")

enum {
    A_TEXT = 0x07, A_BOLD = 0x0f, A_LINK = 0x0b, A_H1 = 0x0f, A_H2 = 0x0e, A_H3 = 0x0a, A_DIM = 0x08,
    A_PIC = 0x0d, A_MATH = 0x06, A_SEL = 0x30, A_BAR = 0x70, A_HIT = 0x60,
};
static Zim *z;
static char zim_path[300], zim_title[100];
static int cols, rows, W, margin;               // the screen; the text's width and left margin
static char msg[160];                           // a note for the bottom line

// ---------------------------------------------------------------- growing arrays
static int grow(void **p, u32 *cap, u32 need, u32 size) {
    if (need <= *cap) return 1;
    u32 n = *cap ? *cap * 2 : 1024;
    while (n < need) n *= 2;
    void *q = malloc((UINTN)n * size);
    if (!q) return 0;
    if (*p) { memcpy(q, *p, (UINTN)*cap * size); free(*p); }
    *p = q; *cap = n;
    return 1;
}

// ---------------------------------------------------------------- the laid-out article
typedef struct { u16 ch; u8 attr; u8 pad; u32 link; } Cell;     // link: 0, or a link's index + 1
typedef struct { u32 at; u16 len, indent; int pic; u16 part; } Line;   // pic: a picture's part-th row, or -1
enum { K_ARTICLE, K_PICTURE };
typedef struct { u8 kind; u32 to; int line; } Link;              // to: a pool string, or a picture
typedef struct { u32 src, caption; int w, h; u32 *px; u8 tried; } Pic;   // pool strings; its size and pixels on the page
typedef struct { int line, level; char text[80]; } Head;

static Cell *cells, *pc;                        // all lines' cells; the paragraph being built
static u32 ncells, cap_cells, npc, cap_pc;
static Line *lines; static u32 nlines, cap_lines;
static Link *links; static u32 nlinks, cap_links;
static char *pool; static u32 npool, cap_pool;
static Pic *pics; static u32 npics, cap_pics;
static Head heads[300]; static int nheads;
static char title[200];                         // the article's
static int cur = -1, top, sel = -1;             // its entry; the first line shown; the chosen link

static u32 add_str(const char *s) {
    u32 n = (u32)slen(s) + 1;
    if (!grow((void **)&pool, &cap_pool, npool + n, 1)) return 0;
    memcpy(pool + npool, s, n);
    npool += n;
    return npool - n;
}
static void add_line(const Cell *c, u32 n, int indent) {
    if (n > 60000) n = 60000;
    if (!grow((void **)&lines, &cap_lines, nlines + 1, sizeof(Line))) return;
    if (!grow((void **)&cells, &cap_cells, ncells + n, sizeof(Cell))) return;
    memcpy(cells + ncells, c, (UINTN)n * sizeof(Cell));
    for (u32 i = 0; i < n; i++)
        if (c[i].link && links[c[i].link - 1].line < 0) links[c[i].link - 1].line = (int)nlines;
    lines[nlines].at = ncells; lines[nlines].len = (u16)n; lines[nlines].indent = (u16)indent; lines[nlines].pic = -1; lines[nlines].part = 0;
    ncells += n; nlines++;
}
static int last_blank(void) { return !nlines || (!lines[nlines - 1].len && lines[nlines - 1].pic < 0); }

// The paragraph being built, wrapped into lines when it ends
static int indent, hang;                        // the first line's indent; the others'
static int space;                               // a space is due before the next letter
static int keep, keep_pic;                      // only a list bullet (or a picture's label) so far: no break yet
static void end_para(void) {
    if (keep) return;
    if (keep_pic) { keep_pic = 0; return; }
    u32 i = 0;
    int first = 1;
    while (i < npc) {
        int in = first ? indent : hang, w = W - in;
        if (w < 12) w = 12;
        u32 end = i + (u32)w;
        if (end >= npc) end = npc;
        else {
            u32 b = end;
            while (b > i && pc[b].ch != ' ') b--;
            if (b > i) end = b;
        }
        add_line(pc + i, end - i, in);
        i = end;
        while (i < npc && pc[i].ch == ' ') i++;
        first = 0;
    }
    npc = 0; space = 0;
    indent = hang;
}
static void gap(void) { if (keep) return; if (keep_pic) { keep_pic = 0; return; } end_para(); if (!last_blank()) add_line(0, 0, 0); }
static void put(u16 ch, int attr, u32 link) {
    if (ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r') { if (npc) space = 1; return; }
    if (!grow((void **)&pc, &cap_pc, npc + 2, sizeof(Cell))) return;
    if (space) {
        u32 l = npc && pc[npc - 1].link == link ? link : 0;      // a link's own spaces are lit with it
        pc[npc++] = (Cell){ ' ', (u8)(l ? attr : A_TEXT), 0, l };
        space = 0;
    }
    pc[npc++] = (Cell){ ch, (u8)attr, 0, link };
    keep = keep_pic = 0;
}
static void put_s(const char *s, int attr, u32 link) { while (*s) put((u8)*s++, attr, link); }
static void rule(u16 ch, int attr) {             // a line across, under a heading
    static Cell c[400];
    int n = W < 400 ? W : 400;
    for (int i = 0; i < n; i++) c[i] = (Cell){ ch, (u8)attr, 0, 0 };
    add_line(c, (u32)n, 0);
}
static u32 new_link(int kind, u32 to) {
    if (!grow((void **)&links, &cap_links, nlinks + 1, sizeof(Link))) return 0;
    links[nlinks] = (Link){ (u8)kind, to, -1 };
    return ++nlinks;
}

// ---------------------------------------------------------------- text: UTF-8 and entities
static const char latin_a[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
// What the console can draw for a character: itself, or the nearest plain one (0: nothing)
static int plain(u32 c, char *out3) {
    out3[1] = out3[2] = 0;
    if (c == 0x2013 || c == 0x2014 || c == 0x2212 || c == 0x2010 || c == 0x2011) { out3[0] = '-'; return 1; }
    if (c == 0x2018 || c == 0x2019 || c == 0x2032 || c == 0x02bc) { out3[0] = '\''; return 1; }
    if (c == 0x201c || c == 0x201d || c == 0x2033 || c == 0x201e) { out3[0] = '"'; return 1; }
    if (c == 0x2026) { out3[0] = out3[1] = out3[2] = '.'; return 3; }
    if (c == 0xa0 || (c >= 0x2002 && c <= 0x200a) || c == 0x202f) { out3[0] = ' '; return 1; }
    if (c == 0xad || (c >= 0x200b && c <= 0x200f) || c == 0x2060 || c == 0xfeff) return 0;
    if (c == 0x2022 || c == 0x2027 || c == 0x2219) { out3[0] = '*'; return 1; }
    if (c == 0x2192) { out3[0] = '-'; out3[1] = '>'; return 2; }
    if (c >= 0x100 && c < 0x180) { out3[0] = latin_a[c - 0x100]; return 1; }
    if (c >= 0xc0 && c <= 0xff) {               // accented letters (fonts often lack them): plain
        static const char l1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
        out3[0] = l1[c - 0xc0];
        return 1;
    }
    if (c >= 0x1e00 && c < 0x1f00) {            // Latin Extended Additional (ḥ, ṣ ...): its letter
        static const char ea[] = "AaBbBbBbCcDdDdDdDdDdEeEeEeEeEeFfGgHhHhHhHhHhIiIiKkKkKkLlLlLlLlMmMmMmNnNnNnNnOoOoOoOoPpPpRrRrRrRrSsSsSsSsSsTtTtTtTtUuUuUuUuUuVvVvWwWwWwWwWwXxXxYyZzZzZzhtwyas????AaAaAaAaAaAaAaAaAaAaAaAaEeEeEeEeEeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy??????";
        char ch = ea[c - 0x1e00];
        if (ch == '?') return -1;
        out3[0] = ch;
        return 1;
    }
    if (c == 0x02be || c == 0x02bf || c == 0x02bb) { out3[0] = '\''; return 1; }   // ʾ ʿ ʻ
    return -1;                                  // something else: try the font
}
static int ascii_on;                // also copying text into cap (a picture's caption)
static char cap[300]; static int ncap;
static void put_cp(u32 c, int attr, u32 link) {
    char p[3];
    int n = plain(c, p);
    if (n < 0) {
        put((u16)(c < 0x10000 ? c : '?'), attr, link);
        if (ascii_on && ncap < 298) cap[ncap++] = c < 0x80 ? (char)c : c >= 0xc0 && c < 0x100 ? '?' : '?';
        return;
    }
    for (int i = 0; i < n; i++) {
        put((u8)p[i], attr, link);
        if (ascii_on && ncap < 298) cap[ncap++] = p[i];
    }
}
static u32 utf8(const u8 **s, const u8 *end) {
    const u8 *p = *s;
    u32 c = *p++;
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (c >= 0x80) c &= 0x3f >> more;
    while (more-- && p < end && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
    *s = p;
    return c;
}
static u32 entity(const u8 **s, const u8 *end) {   // at '&': the character, or '&' itself
    const u8 *p = *s + 1;
    char name[12]; int n = 0;
    if (p < end && *p == '#') {
        p++;
        u32 v = 0;
        int hex = p < end && (*p == 'x' || *p == 'X');
        if (hex) p++;
        while (p < end && n < 8) {
            int d = *p >= '0' && *p <= '9' ? *p - '0' : hex && (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1;
            if (d < 0) break;
            v = v * (hex ? 16 : 10) + (u32)d; p++; n++;
        }
        if (n && p < end && *p == ';') { *s = p + 1; return v; }
        (*s)++;
        return '&';
    }
    while (p < end && n < 11 && ((*p | 32) >= 'a' && (*p | 32) <= 'z')) name[n++] = (char)*p++;
    name[n] = 0;
    static const struct { const char *n; u32 c; } ent[] = {
        { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", ' ' },
        { "ndash", 0x2013 }, { "mdash", 0x2014 }, { "minus", 0x2212 }, { "hellip", 0x2026 },
        { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "ldquo", 0x201c }, { "rdquo", 0x201d },
        { "times", 0xd7 }, { "middot", 0xb7 }, { "deg", 0xb0 }, { "copy", 0xa9 }, { "reg", 0xae },
        { "shy", 0xad }, { "thinsp", 0x2009 }, { "zwj", 0x200d }, { "zwnj", 0x200c },
    };
    if (p < end && *p == ';')
        for (UINTN i = 0; i < sizeof ent / sizeof *ent; i++)
            if (seq(name, ent[i].n)) { *s = p + 1; return ent[i].c; }
    (*s)++;
    return '&';
}

// ---------------------------------------------------------------- paths
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
// href (relative to the article at "N/path") as "N/path": "./_assets_/x%2C.jpg" -> "C/_assets_/x,.jpg"
static void resolve(const char *base, const char *href, char *out, int max) {
    char t[600];
    int n = 0;
    for (const char *p = base; *p && n < 300; p++) t[n++] = *p;
    while (n && t[n - 1] != '/') n--;                       // the folder base is in
    for (const char *p = href; *p && *p != '#' && *p != '?' && n < 598; p++) {
        if (*p == '%' && hexv(p[1]) >= 0 && hexv(p[2]) >= 0) { t[n++] = (char)(hexv(p[1]) * 16 + hexv(p[2])); p += 2; }
        else t[n++] = *p;
    }
    t[n] = 0;
    // folders: "./" and "../" away
    int o = 0;
    for (int i = 0; t[i] && o < max - 1; ) {
        if (t[i] == '.' && t[i + 1] == '/' && (i == 0 || t[i - 1] == '/')) { i += 2; continue; }
        if (t[i] == '.' && t[i + 1] == '.' && t[i + 2] == '/' && (i == 0 || t[i - 1] == '/')) {
            if (o) { o--; while (o && out[o - 1] != '/') o--; }
            i += 3;
            continue;
        }
        out[o++] = t[i++];
    }
    out[o] = 0;
}
static void entry_path(const ZimEntry *e, char *out) {   // "C/Ray_Charles"
    out[0] = e->ns; out[1] = '/';
    scpy(out + 2, e->path);
}

// ---------------------------------------------------------------- HTML
typedef struct { char name[12]; u8 attr, block, was_th; u32 link; } Open;
static Open st[400];
static int nst, skipping;                       // skipping: the element (depth) being left out
static int lists[16], nlists;                   // open lists: their item count (-1: bullets)
static int in_fig = -1, in_caption, in_table, row_cells, last_th;
static char base_path[320];
typedef struct { char cls[300], href[600], src[600], alt[300], style[200], rel[40]; int width, height; } Attrs;

static int word_in(const char *list, const char *w, int prefix) {     // w is one of list's words
    int n = slen(w);
    for (const char *p = list; *p; ) {
        while (*p == ' ') p++;
        const char *q = p;
        while (*q && *q != ' ') q++;
        if ((q - p == n || (prefix && q - p > n)) && memeq(p, w, (UINTN)n)) return 1;
        p = q;
    }
    return 0;
}
static int has(const char *s, const char *w) {
    int n = slen(w);
    for (; *s; s++) if (memeq(s, w, (UINTN)n)) return 1;
    return 0;
}
static int is_void(const char *t) {
    static const char *v[] = { "img", "br", "hr", "meta", "link", "input", "wbr", "source", "col", "area", "base", "track", "embed", "param" };
    for (UINTN i = 0; i < sizeof v / sizeof *v; i++) if (seq(t, v[i])) return 1;
    return 0;
}
static int leave_out(const char *t, const Attrs *a) {
    static const char *tags[] = { "head", "script", "style", "noscript", "template", "button", "select", "nav", "footer", "math", "audio", "video" };
    for (UINTN i = 0; i < sizeof tags / sizeof *tags; i++) if (seq(t, tags[i])) return 1;
    static const char *cls[] = { "mw-editsection", "reference", "mw-ref", "mw-cite-backlink", "metadata", "ambox",
        "noprint", "mw-jump-link", "sistersitebox", "printfooter", "catlinks", "authority-control", "Z3988",
        "mwe-math-mathml-inline", "mwe-math-mathml-display", "mw-empty-elt", "shortdescription", "sidebar",
        "vertical-navbox", "mw-kartographer-maplink", "navigation-not-searchable", "portalbox" };
    for (UINTN i = 0; i < sizeof cls / sizeof *cls; i++) if (word_in(a->cls, cls[i], 0)) return 1;
    if (word_in(a->cls, "navbox", 1)) return 1;
    if (has(a->style, "display:none") || has(a->style, "display: none")) return 1;
    return 0;
}
static int heading(const char *t) { return t[0] == 'h' && t[1] >= '1' && t[1] <= '6' && !t[2] ? t[1] - '0' : 0; }

// ---------------------------------------------------------------- pictures in the page
// With TryonOS's console (con_cell) pictures are drawn among the text, on rows kept for them;
// otherwise they're [Picture n] links to look at full screen.
static int cw, chh, inline_pics;                // a character cell's pixels; pictures in the page?
// src (w x h, 0xAARRGGBB) smoothly into dst (dw x dh, 0xRRGGBB, dstride a row); see-through on white
static void num(char *s, u64 v);
static void scale(const unsigned *src, int w, int h, u32 *dst, int dw, int dh, int dstride) {
    double s = (double)dw / w, t = (double)dh / h;
    for (int y = 0; y < dh; y++) {
        double fy = (y + 0.5) / t - 0.5;
        if (fy < 0) fy = 0;
        int y1 = (int)fy, y2 = y1 + 1 < h ? y1 + 1 : y1, wy = (int)((fy - y1) * 256);
        if (y1 >= h) y1 = y2 = h - 1;
        u32 *o = dst + (u64)y * dstride;
        for (int x = 0; x < dw; x++) {
            double fx = (x + 0.5) / s - 0.5;
            if (fx < 0) fx = 0;
            int x1 = (int)fx, x2 = x1 + 1 < w ? x1 + 1 : x1, wx = (int)((fx - x1) * 256);
            if (x1 >= w) x1 = x2 = w - 1;
            u32 a = src[(u64)y1 * w + x1], b = src[(u64)y1 * w + x2], c = src[(u64)y2 * w + x1], e = src[(u64)y2 * w + x2];
            u32 r = 0;
            for (int sh = 0; sh < 32; sh += 8) {
                int top_ = (int)(a >> sh & 255) * (256 - wx) + (int)(b >> sh & 255) * wx;
                int bot = (int)(c >> sh & 255) * (256 - wx) + (int)(e >> sh & 255) * wx;
                r |= (u32)((top_ * (256 - wy) + bot * wy) >> 16) << sh;
            }
            u32 al = r >> 24;
            if (al < 255) {
                u32 m = 0;
                for (int sh = 0; sh < 24; sh += 8) m |= ((((r >> sh) & 255) * al + 255 * (255 - al)) / 255) << sh;
                r = m;
            }
            o[x] = r & 0xffffff;
        }
    }
}
// Reads picture pi; the pixels (image_free them) and their size, or 0
static unsigned *read_pic(int pi, int *w, int *h) {
#ifdef PICTURES
    const char *path = pool + pics[pi].src;
    int i = path[0] && path[1] == '/' ? zim_find(z, path[0], path + 2) : -1;
    u32 len;
    const u8 *d = i >= 0 ? zim_get(z, i, &len, 0) : 0;
    int frames, *delays = 0;
    unsigned *px = d ? image_read(d, len, w, h, &frames, &delays) : 0;
    if (delays) image_free(delays);
    return px;
#else
    (void)pi; (void)w; (void)h;
    return 0;
#endif
}
// Its size on the page: what the article asks for (bigger on big-lettered screens), within the text
static void fit(int *w, int *h, int indent_) {
    double s = chh > 16 ? chh / 16.0 : 1;
    double fw = *w * s, fh = *h * s;
    double mw = (double)(W - indent_) * cw, mh = (rows - 2) * chh * 0.6;
    if (fw > mw) { fh *= mw / fw; fw = mw; }
    if (fh > mh) { fw *= mh / fh; fh = mh; }
    *w = fw < 1 ? 1 : (int)fw; *h = fh < 1 ? 1 : (int)fh;
}
static void load_pic(int pi) {                  // its pixels at its page size
    Pic *p = &pics[pi];
    if (p->tried) return;
    p->tried = 1;
    int w, h;
    unsigned *px = read_pic(pi, &w, &h);
    if (!px) return;
    if (!p->w) {                                // no size in the page: a thumbnail's, at most
        p->w = w; p->h = h;
        if (p->w > 220) { p->h = p->h * 220 / p->w; p->w = 220; }
        if (p->h > 220) { p->w = p->w * 220 / p->h; p->h = 220; }
        if (p->w < 1) p->w = 1;
        if (p->h < 1) p->h = 1;
        fit(&p->w, &p->h, 0);
    }
    p->px = malloc((UINTN)p->w * p->h * 4);
    if (p->px) scale(px, w, h, p->px, p->w, p->h, p->w);
#ifdef PICTURES
    image_free(px);
#endif
}
static void forget_pics(void) {
    for (u32 i = 0; i < npics; i++) if (pics[i].px) free(pics[i].px);
}

static void add_picture(const Attrs *a) {
    if (a->width && a->width < 48) return;                         // an icon: a flag, an arrow ...
    char path[600];
    resolve(base_path, a->src, path, sizeof path);
    if (!grow((void **)&pics, &cap_pics, npics + 1, sizeof(Pic))) return;
    pics[npics] = (Pic){ add_str(path), add_str(a->alt), 0, 0, 0, 0 };
    int pi = (int)npics;
    u32 l = new_link(K_PICTURE, npics);
    npics++;
    char s[40] = "[Picture ";
    int n = slen(s); u32 v = npics; char d[12]; int k = 0;
    do d[k++] = (char)('0' + v % 10); while ((v /= 10));
    while (k) s[n++] = d[--k];
    s[n++] = ']'; s[n] = 0;
    if (inline_pics) {
        keep = keep_pic = 0;
        if (in_fig < 0) end_para(); else gap();
        int in = indent, w = a->width, h = a->height;
        if (w > 0 && h > 0) { pics[pi].w = w; pics[pi].h = h; fit(&pics[pi].w, &pics[pi].h, in); }
        else {                                  // no size given: read it to see
            load_pic(pi);
        }
        if (pics[pi].w) {
            int nr = (pics[pi].h + chh - 1) / chh;
            for (int r = 0; r < nr; r++) {
                add_line(0, 0, in);
                lines[nlines - 1].pic = pi; lines[nlines - 1].part = (u16)r;
            }
        }
        put_s(pics[pi].w ? "Picture " : s, A_PIC, l);   // then its caption, on the same line
        if (pics[pi].w) { char m[12] = ""; num(m, npics); put_s(m, A_PIC, l); put(':', A_PIC, l); }
        space = 1;
        keep_pic = 1;
        if (in_fig != -1) in_fig = pi;
        return;
    }
    if (in_fig < 0) { put_s(s, A_PIC, l); space = 1; }
    else { gap(); put_s(s, A_PIC, l); end_para(); in_fig = (int)npics - 1; }
}
static void math(const char *alt) {             // a formula's picture: its TeX, made plainer
    const char *s = alt;
    if (memeq(s, "{\\displaystyle", 14)) s += 14;
    int n = slen(s);
    if (n && s[n - 1] == '}' && s != alt) n--;
    put(' ', A_MATH, 0);
    for (int i = 0; i < n; i++) put((u8)s[i] == ' ' ? ' ' : (u8)s[i], A_MATH, 0);
    space = 1;
}

static void start_tag(const char *t, const Attrs *a, int self_close) {
    int voidt = is_void(t) || self_close;
    if (skipping) { if (!voidt && nst < 400) { scpy(st[nst].name, t); nst++; } return; }
    int attr = nst ? st[nst - 1].attr : A_TEXT;
    u32 link = nst ? st[nst - 1].link : 0;
    if (leave_out(t, a)) {
        if (!voidt && nst < 400) { scpy(st[nst].name, t); st[nst].attr = (u8)attr; st[nst].link = link; nst++; skipping = nst; }
        return;
    }
    int h = heading(t), block = 0;
    if (seq(t, "img")) {
        if (word_in(a->cls, "mwe-math-fallback-image-inline", 0) || word_in(a->cls, "mwe-math-fallback-image-display", 0)) math(a->alt);
        else add_picture(a);
        return;
    }
    if (seq(t, "br")) { end_para(); return; }
    if (seq(t, "hr")) { gap(); rule(0x2500, A_DIM); return; }
    if (voidt) return;
    if (h) { gap(); attr = h == 1 ? A_H1 : h == 2 ? A_H2 : h == 3 ? A_H3 : A_BOLD; link = 0; indent = hang = 0; block = 1; }
    else if (seq(t, "p")) { gap(); block = 1; }
    else if (seq(t, "ul") || seq(t, "ol")) {
        keep = 0;
        if (!nlists) gap(); else end_para();
        if (nlists < 16) lists[nlists] = seq(t, "ol") ? 0 : -1;
        nlists++;
        block = 1;
    } else if (seq(t, "li")) {
        keep = 0;
        end_para();
        int d = nlists ? nlists - 1 : 0, l = d < 16 && nlists ? lists[d] : -1;
        indent = 2 + 3 * d;
        hang = indent + 2;
        if (l >= 0 && d < 16) {
            lists[d]++;
            char s[12]; int k = 0, v = lists[d]; char r[8]; int m = 0;
            do r[m++] = (char)('0' + v % 10); while ((v /= 10));
            while (m) s[k++] = r[--m];
            s[k++] = '.'; s[k] = 0;
            put_s(s, A_DIM, 0); hang = indent + k + 1;
        } else put('*', A_DIM, 0);
        space = 1;
        keep = 1;
        block = 1;
    } else if (seq(t, "dd") || seq(t, "blockquote")) { end_para(); indent = hang = hang + 4; block = 1; }
    else if (seq(t, "dt")) { end_para(); attr = A_BOLD; block = 1; }
    else if (seq(t, "table")) { gap(); in_table++; block = 1; }
    else if (seq(t, "caption")) { end_para(); attr = A_BOLD; block = 1; }
    else if (seq(t, "tr")) { end_para(); row_cells = 0; last_th = 0; block = 1; }
    else if (seq(t, "td") || seq(t, "th")) {
        if (row_cells) { if (last_th && seq(t, "td")) put_s(":", A_DIM, 0); else { space = 1; put_s("|", A_DIM, 0); } space = 1; }
        row_cells++;
        last_th = seq(t, "th");
        if (last_th) attr = A_BOLD;
    } else if (seq(t, "figure")) { gap(); in_fig = -2; block = 1; }
    else if (seq(t, "figcaption")) {
        end_para();
        attr = link ? A_LINK : A_DIM; indent = hang = 2;
        in_caption = 1; ascii_on = 1; ncap = 0;
        block = 1;
    } else if (seq(t, "div") || seq(t, "section") || seq(t, "center") || seq(t, "main") || seq(t, "article") || seq(t, "header")
               || seq(t, "details") || seq(t, "summary") || seq(t, "dl") || seq(t, "pre")) {
        end_para(); block = 1;
        if (word_in(a->cls, "hatnote", 0)) attr = A_DIM;
    } else if (seq(t, "a")) {
        const char *hr = a->href;
        if (hr[0] && hr[0] != '#' && !memeq(hr, "http:", 5) && !memeq(hr, "https:", 6) && !memeq(hr, "//", 2)
            && !memeq(hr, "mailto:", 7) && !memeq(hr, "geo:", 4)) {
            char path[600];
            resolve(base_path, hr, path, sizeof path);
            link = new_link(K_ARTICLE, add_str(path));
            attr = A_LINK;
        }
    } else if (seq(t, "b") || seq(t, "strong")) { if (attr == A_TEXT) attr = A_BOLD; }
    (void)block;
    if (nst < 400) {
        Open *o = &st[nst++];
        scpy(o->name, t); o->attr = (u8)attr; o->link = link; o->block = (u8)block;
    }
}
static void end_tag(const char *t) {
    int j = nst - 1;
    while (j >= 0 && !seq(st[j].name, t)) j--;
    if (j < 0) return;                          // never opened: ignore it
    if (skipping) { nst = j; if (nst < skipping) skipping = 0; return; }
    nst = j;
    int h = heading(t);
    if (h) {
        u32 from = npc;
        char s[80]; int n = 0;
        for (u32 i = 0; i < from && n < 79; i++) s[n++] = pc[i].ch < 0x80 ? (char)pc[i].ch : '?';
        s[n] = 0;
        end_para();
        if (h <= 3 && nheads < 300 && n) {
            heads[nheads].line = (int)nlines - 1;
            heads[nheads].level = h;
            scpy(heads[nheads].text, s);
            nheads++;
        }
        if (h <= 2) rule(0x2500, h == 1 ? A_DIM : A_DIM);
        return;
    }
    if (seq(t, "p") || seq(t, "table") || seq(t, "figure") || seq(t, "blockquote")) {
        if (seq(t, "figure")) keep_pic = 0;
        gap();
        if (seq(t, "table") && in_table) in_table--;
        if (seq(t, "figure")) in_fig = -1;
    } else if (seq(t, "ul") || seq(t, "ol")) {
        end_para();
        if (nlists) nlists--;
        if (!nlists) { indent = hang = 0; gap(); }
        else { indent = hang = 2 + 3 * (nlists - 1) + 2; }
    } else if (seq(t, "li") || seq(t, "dt") || seq(t, "tr") || seq(t, "caption") || seq(t, "div") || seq(t, "section")
               || seq(t, "dl") || seq(t, "details") || seq(t, "summary") || seq(t, "pre")) { if (seq(t, "li")) keep = 0; end_para(); }
    else if (seq(t, "dd")) { end_para(); hang = hang >= 4 ? hang - 4 : 0; indent = hang; }
    else if (seq(t, "figcaption")) {
        end_para();
        indent = hang = 0;
        if (in_caption && in_fig >= 0 && (u32)in_fig < npics) { cap[ncap] = 0; pics[in_fig].caption = add_str(cap); }
        in_caption = 0; ascii_on = 0;
    }
}

// Reads one tag at p ('<'): its name (lower case) and the attributes wanted. Returns past its '>'.
static const u8 *tag(const u8 *p, const u8 *end, char *name, int *closing, int *self_close, Attrs *a) {
    p++;
    *closing = p < end && *p == '/';
    if (*closing) p++;
    int n = 0;
    while (p < end && *p != '>' && *p != ' ' && *p != '/' && *p != '\n' && *p != '\t' && *p != '\r') {
        if (n < 11) name[n++] = (char)(*p >= 'A' && *p <= 'Z' ? *p + 32 : *p);
        p++;
    }
    name[n] = 0;
    a->cls[0] = a->href[0] = a->src[0] = a->alt[0] = a->style[0] = a->rel[0] = 0; a->width = a->height = 0;
    *self_close = 0;
    while (p < end && *p != '>') {
        if (*p == '/' ) { *self_close = 1; p++; continue; }
        if (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r') { p++; continue; }
        char an[16]; int k = 0;
        while (p < end && *p != '=' && *p != '>' && *p != ' ' && *p != '/' && *p != '\n') { if (k < 15) an[k++] = (char)(*p | 32); p++; }
        an[k] = 0;
        *self_close = 0;
        if (p >= end || *p != '=') continue;
        p++;
        u8 q = p < end && (*p == '"' || *p == '\'') ? *p++ : 0;
        char *to = 0; int max = 0;
        if (seq(an, "class")) to = a->cls, max = sizeof a->cls;
        else if (seq(an, "href")) to = a->href, max = sizeof a->href;
        else if (seq(an, "src")) to = a->src, max = sizeof a->src;
        else if (seq(an, "alt")) to = a->alt, max = sizeof a->alt;
        else if (seq(an, "style")) to = a->style, max = sizeof a->style;
        else if (seq(an, "rel")) to = a->rel, max = sizeof a->rel;
        int v = 0, num = seq(an, "width") ? 1 : seq(an, "height") ? 2 : 0;
        while (p < end && (q ? *p != q : *p != ' ' && *p != '>')) {
            if (to && v < max - 1) to[v++] = (char)*p;
            if (num && *p >= '0' && *p <= '9') { int *n_ = num == 1 ? &a->width : &a->height; *n_ = *n_ * 10 + (*p - '0'); }
            p++;
        }
        if (to) {                                   // the value's entities: &amp; in links mostly
            to[v] = 0;
            int o = 0;
            for (int i = 0; to[i]; i++) {
                if (to[i] == '&' && memeq(to + i, "&amp;", 5)) { to[o++] = '&'; i += 4; }
                else if (to[i] == '&' && memeq(to + i, "&quot;", 6)) { to[o++] = '"'; i += 5; }
                else to[o++] = to[i];
            }
            to[o] = 0;
        }
        if (q && p < end) p++;
    }
    return p < end ? p + 1 : end;
}
static const u8 *skip_to(const u8 *p, const u8 *end, const char *s) {  // past s (case as given)
    int n = slen(s);
    for (; p + n <= end; p++) if (memeq(p, s, (UINTN)n)) return p + n;
    return end;
}

static void layout(const u8 *h, u32 len) {
    forget_pics();
    ncells = nlines = nlinks = npool = npics = npc = 0; nheads = 0;
    nst = skipping = nlists = 0; in_fig = -1; in_caption = in_table = 0; ascii_on = 0;
    indent = hang = space = keep = 0;
    add_str("");                                // pool offset 0: ""
    const u8 *p = h, *end = h + len;
    static Attrs a;
    // the <title>
    const u8 *t = skip_to(p, end, "<title>");
    if (t < end) {
        int n = 0;
        while (t < end && *t != '<' && n < 199) title[n++] = (char)*t++;
        title[n] = 0;
    }
    while (p < end) {
        if (*p == '<') {
            if (p + 4 <= end && memeq(p, "<!--", 4)) { p = skip_to(p, end, "-->"); continue; }
            if (p + 1 < end && (p[1] == '!' || p[1] == '?')) { p = skip_to(p, end, ">"); continue; }
            char name[12]; int closing, self_close;
            const u8 *q = tag(p, end, name, &closing, &self_close, &a);
            if (!name[0]) { put('<', nst ? st[nst - 1].attr : A_TEXT, 0); p++; continue; }
            p = q;
            if (closing) end_tag(name);
            else {
                if (seq(name, "script")) { p = skip_to(p, end, "</script"); p = skip_to(p, end, ">"); continue; }
                if (seq(name, "style")) { p = skip_to(p, end, "</style"); p = skip_to(p, end, ">"); continue; }
                start_tag(name, &a, self_close);
            }
            continue;
        }
        u32 c;
        if (*p == '&') c = entity(&p, end);
        else if (*p >= 0x80) c = utf8(&p, end);
        else c = *p++;
        if (skipping) continue;
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        put_cp(c, nst ? st[nst - 1].attr : A_TEXT, nst ? st[nst - 1].link : 0);
    }
    end_para();
    while (nlines && !lines[nlines - 1].len && lines[nlines - 1].pic < 0) nlines--;
}

// ---------------------------------------------------------------- the screen
static int col_;
static void out_attr(int attr) { con_attr(attr); }
static void outc(u16 ch) { if (col_ < cols - 1) { if (ch < 0x80) putch(ch); else putw(ch); col_++; } }
static void outs(const char *s, int attr) { out_attr(attr); while (*s && col_ < cols - 1) outc((u8)*s++); }
static void pad(int attr, int upto) { out_attr(attr); while (col_ < upto && col_ < cols - 1) outc(' '); }
static void row(int r) { con_goto(0, r); col_ = 0; }
static void cls(void) { con_attr(A_TEXT); con_clear(); }
static void bar(int r, const char *left, const char *right) {
    row(r);
    outs(" ", A_BAR);
    outs(left, A_BAR);
    pad(A_BAR, cols - 2 - slen(right));
    outs(right, A_BAR);
    pad(A_BAR, cols - 1);
}
static int body_rows(void) { return rows - 2; }
static int max_top(void) { int m = (int)nlines - body_rows(); return m > 0 ? m : 0; }
static char find_s[80]; static int find_line = -1;
static void num(char *s, u64 v) {
    char d[24]; int n = 0;
    do d[n++] = (char)('0' + v % 10); while ((v /= 10) && n < 23);
    int l = slen(s);
    while (n) s[l++] = d[--n];
    s[l] = 0;
}
static void link_name(u32 l, char *out, int max) {         // what a link goes to, for the bottom line
    Link *k = &links[l];
    if (k->kind == K_PICTURE) {
        scpy(out, "picture ");
        num(out, k->to + 1);
        const char *c = pool + pics[k->to].caption;
        if (*c) { scat(out, ": "); int n = slen(out); for (; *c && n < max - 1; c++) out[n++] = *c; out[n] = 0; }
        return;
    }
    const char *p = pool + k->to;
    if (p[0] && p[1] == '/') p += 2;
    int n = 0;
    for (; *p && n < max - 1; p++) out[n++] = *p == '_' ? ' ' : *p;
    out[n] = 0;
}
static void draw(void) {
    char right[40] = "";
    if (nlines > (u32)body_rows()) {
        int pc_ = max_top() ? top * 100 / max_top() : 100;
        num(right, (u64)pc_); scat(right, "%");
    }
    char left[300];
    scpy(left, zim_title); scat(left, ": "); scat(left, title);
    if (slen(left) > cols - 10) left[cols - 10 > 0 ? cols - 10 : 0] = 0;
    if (inline_pics) con_hold(1);               // text, then pictures over it: shown together
    bar(0, left, right);
    for (int r = 0; r < body_rows(); r++) {
        row(r + 1);
        int li = top + r;
        pad(A_TEXT, margin);
        if (li < (int)nlines) {
            Line *L = &lines[li];
            pad(A_TEXT, margin + L->indent);
            int last = -1;
            for (u32 i = 0; i < L->len; i++) {
                Cell *c = &cells[L->at + i];
                int at = c->attr;
                if (sel >= 0 && c->link == (u32)sel + 1) at = A_SEL;
                if (at != last) { out_attr(at); last = at; }
                outc(c->ch);
            }
        }
        pad(A_TEXT, cols - 1);
    }
    // the pictures on the screen: each from its first row showing
    for (int r = 0; inline_pics && r < body_rows(); r++) {
        int li = top + r;
        if (li >= (int)nlines || lines[li].pic < 0) continue;
        if (r > 0 && li > 0 && lines[li - 1].pic == lines[li].pic) continue;
        Pic *p = &pics[lines[li].pic];
        load_pic(lines[li].pic);
        if (!p->px) continue;
        int skip = lines[li].part * chh, h = p->h - skip, room = (body_rows() - r) * chh;
        if (h > room) h = room;
        if (h > 0) con_pixels((margin + lines[li].indent) * cw, (r + 1) * chh, p->px + (u64)skip * p->w, p->w, h, p->w);
    }
    char foot[300];
    if (msg[0]) scpy(foot, msg);
    else if (sel >= 0 && (u32)sel < nlinks) { scpy(foot, "Enter: "); link_name((u32)sel, foot + 7, 290); }
    else scpy(foot, "s search  Tab links  Enter open  Bksp back  t contents  p pictures  r random  / find  q quit");
    if (slen(foot) > cols - 3) foot[cols - 3 > 0 ? cols - 3 : 0] = 0;
    bar(rows - 1, foot, "");
    msg[0] = 0;
    if (inline_pics) con_hold(0);
}

// ---------------------------------------------------------------- articles and history
typedef struct { int entry, top, sel; } Was;
static Was hist[100]; static int nhist;
static void show_picture(int pi);
static int open_entry(int i, int remember) {
    ZimEntry e;
    u32 len;
    int j = zim_resolve(z, i);
    if (j < 0) { scpy(msg, "it isn't in this file"); return 0; }
    if (!zim_entry(z, (u32)j, &e)) { scpy(msg, "can't read it"); return 0; }
    if (memeq(e.mime, "image/", 6)) {           // a picture on its own: as one of the article's
        scpy(msg, "that's a picture");
        return 0;
    }
    if (!memeq(e.mime, "text/html", 9)) { scpy(msg, "can't show "); scat(msg, e.mime); return 0; }
    const u8 *h = zim_get(z, j, &len, &e);
    if (!h) { scpy(msg, "can't read it: "); scat(msg, zim_error()); return 0; }
    if (remember && cur >= 0) {
        if (nhist == 100) { memmove(hist, hist + 1, sizeof hist - sizeof *hist); nhist--; }
        hist[nhist++] = (Was){ cur, top, sel };
    }
    entry_path(&e, base_path);
    scpy(title, e.title);
    for (char *t = title; *t; t++) if (*t == '_') *t = ' ';
    // its own copy: reading its pictures (to see their size) reuses zim_get's buffer
    static u8 *html; static u32 html_cap;
    if (!grow((void **)&html, &html_cap, len + 1, 1)) { scpy(msg, "out of memory"); return 0; }
    memcpy(html, h, len);
    layout(html, len);
    cur = j; top = 0; sel = -1; find_line = -1;
    return 1;
}
static void back(void) {
    if (!nhist) { scpy(msg, "nothing to go back to"); return; }
    Was w = hist[--nhist];
    if (open_entry(w.entry, 0)) { top = w.top; sel = w.sel; if (top > max_top()) top = max_top(); }
}
static void follow(u32 l) {
    Link *k = &links[l];
    if (k->kind == K_PICTURE) { show_picture((int)k->to); return; }
    const char *p = pool + k->to;
    int i = p[0] && p[1] == '/' ? zim_find(z, p[0], p + 2) : -1;
    if (i < 0) { scpy(msg, "not in this file: "); int n = slen(msg); link_name(l, msg + n, 150 - n); return; }
    open_entry(i, 1);
}

// ---------------------------------------------------------------- pictures (full screen)
#ifdef PICTURES
static u32 *scr; static int SW, SH;
static void gtext(int x, int y, int sc, u32 color, const char *s) {   // gfx_glyph's 5x7 letters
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
// The caption, wrapped onto lines of the 5x7 font at the bottom: returns the strip's height
static int caption(const char *s, int sc, int draw_it) {
    int per = (SW - 8 * sc) / (6 * sc), lines_ = 0, y0 = 0, lh = 9 * sc;
    if (per < 10) per = 10;
    const char *p = s;
    int n = slen(s);
    int count = 0;
    for (int pass = 0; pass < 2; pass++) {
        p = s; count = 0;
        if (pass) {
            y0 = SH - (lines_ * lh + 2 * sc);
            if (draw_it) for (int y = y0 < 0 ? 0 : y0; y < SH; y++) for (int x = 0; x < SW; x++) scr[y * SW + x] = 0x101010;
        }
        while (p < s + n) {
            int k = (int)(s + n - p);
            if (k > per) { k = per; while (k > 0 && p[k] != ' ') k--; if (!k) k = per; }
            if (pass && draw_it) {
                char t[400]; int m = k < 399 ? k : 399;
                memcpy(t, p, (UINTN)m); t[m] = 0;
                gtext(4 * sc, y0 + sc + count * lh, sc, 0xe0e0e0, t);
            }
            count++;
            p += k;
            while (*p == ' ') p++;
        }
        lines_ = count;
    }
    return lines_ ? lines_ * lh + 2 * sc : 0;
}
static int draw_picture(int pi) {
    for (int k = 0; k < SW * SH; k++) scr[k] = 0;
    char head[80] = "picture ";
    num(head, (u64)pi + 1); scat(head, " of "); num(head, npics);
    scat(head, "   left/right: others   esc: back");
    int sc = SH >= 1000 ? 3 : 2;
    const char *path = pool + pics[pi].src;
    int i = path[0] && path[1] == '/' ? zim_find(z, path[0], path + 2) : -1;
    u32 len;
    const u8 *d = i >= 0 ? zim_get(z, i, &len, 0) : 0;
    int w, h, frames, *delays;
    unsigned *px = d ? image_read(d, len, &w, &h, &frames, &delays) : 0;
    char capt[400];
    scpy(capt, pool + pics[pi].caption);
    int ch = caption(capt, sc, 0), top_h = 9 * sc + 2 * sc;
    if (!px) {
        gtext(4 * sc, SH / 2, sc, 0xff8080, d ? image_why() : "this picture isn't in the file");
    } else {
        int aw = SW, ah = SH - ch - top_h;
        double s = (double)aw / w;
        if ((double)ah / h < s) s = (double)ah / h;
        if (s > 4) s = 4;
        int dw = (int)(w * s), dh = (int)(h * s), x0 = (SW - dw) / 2, y0 = top_h + (ah - dh) / 2;
        for (int y = 0; y < dh; y++) {
            double fy = (y + 0.5) / s - 0.5;
            int y1 = (int)fy; if (fy < 0) { fy = 0; y1 = 0; }
            int y2 = y1 + 1 < h ? y1 + 1 : y1;
            int wy = (int)((fy - y1) * 256);
            u32 *o = scr + (u64)(y0 + y) * SW + x0;
            for (int x = 0; x < dw; x++) {
                double fx = (x + 0.5) / s - 0.5;
                int x1 = (int)fx; if (fx < 0) { fx = 0; x1 = 0; }
                int x2 = x1 + 1 < w ? x1 + 1 : x1;
                int wx = (int)((fx - x1) * 256);
                u32 a = px[(u64)y1 * w + x1], b = px[(u64)y1 * w + x2], c = px[(u64)y2 * w + x1], e = px[(u64)y2 * w + x2];
                u32 r = 0;
                for (int sh = 0; sh < 24; sh += 8) {
                    int top_ = (int)(a >> sh & 255) * (256 - wx) + (int)(b >> sh & 255) * wx;
                    int bot = (int)(c >> sh & 255) * (256 - wx) + (int)(e >> sh & 255) * wx;
                    int v = (top_ * (256 - wy) + bot * wy) >> 16;
                    // see-through pixels go on white, as on a web page
                    r |= (u32)v << sh;
                }
                u32 al = ((a >> 24) + (b >> 24) + (c >> 24) + (e >> 24)) / 4;
                if (al < 255) {
                    u32 m = 0;
                    for (int sh = 0; sh < 24; sh += 8) m |= ((((r >> sh) & 255) * al + 255 * (255 - al)) / 255) << sh;
                    r = m;
                }
                o[x] = r;
            }
        }
        image_free(px);
        if (delays) image_free(delays);
    }
    gtext(4 * sc, sc, sc, 0xa0a0a0, head);
    caption(capt, sc, 1);
    gfx_show();
    return 1;
}
static void show_picture(int pi) {
    if (pi < 0 || (u32)pi >= npics) return;
    gfx_setting = "native";
    gfx_sharp = 1;
    scr = gfx_start(&SW, &SH);
    if (!scr) { scpy(msg, "no graphics screen here"); return; }
    for (;;) {
        draw_picture(pi);
        int k = getkey();
        if (k == K_RIGHT || k == ' ' || k == K_DOWN || k == K_PGDN) { if ((u32)pi + 1 < npics) pi++; }
        else if (k == K_LEFT || k == K_UP || k == K_PGUP) { if (pi > 0) pi--; }
        else break;
    }
    gfx_end();
    cls();
    con_cursor(0);
    // the article stays where it was, with this picture's link chosen
    for (u32 l = 0; l < nlinks; l++) if (links[l].kind == K_PICTURE && links[l].to == (u32)pi) { sel = (int)l; break; }
}
#else
static void show_picture(int pi) { (void)pi; scpy(msg, "pictures aren't built in (make fetch gets stb_image)"); }
#endif

// ---------------------------------------------------------------- lists: search, contents, files
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int starts(const char *s, const char *p) { while (*p) if (*s++ != *p++) return 0; return 1; }
static int cmp_nocase(const char *a, const char *b) {
    while (*a && lower(*a) == lower(*b)) a++, b++;
    return lower((u8)*a) - lower((u8)*b);
}
typedef struct { int entry; char title[120]; } Hit;
static Hit hits[200]; static int nhits;
static void add_hits(const char *v, int max) {
    static ZimEntry e;
    if (!v[0]) return;
    for (u32 k = zim_title_find(z, v); k < zim_titles(z) && nhits < max; k++) {
        int i = zim_title_entry(z, k);
        if (i < 0 || !zim_entry(z, (u32)i, &e) || !starts(e.title, v)) break;
        int dup = 0;
        for (int j = 0; j < nhits; j++) if (hits[j].entry == i) dup = 1;
        if (dup) continue;
        hits[nhits].entry = i;
        int n = 0;
        for (const char *t = e.title; *t && n < 119; t++) hits[nhits].title[n++] = *t == '_' ? ' ' : *t;
        hits[nhits].title[n] = 0;
        nhits++;
    }
}
static void find_hits(const char *q, int max) {
    nhits = 0;
    char v[100];
    scpy(v, q);
    add_hits(v, max);                                           // as typed
    v[0] = (char)upper(v[0]); add_hits(v, max);                 // "ray charles" -> "Ray charles"
    for (int i = 1; v[i]; i++) if (v[i - 1] == ' ' || v[i - 1] == '(' || v[i - 1] == '-') v[i] = (char)upper(v[i]);
    add_hits(v, max);                                           // -> "Ray Charles"
    for (int i = 1; i < nhits; i++)                             // alphabetical, ignoring case; exact first
        for (int j = i; j > 0; j--) {
            int ea = sieq(hits[j - 1].title, q), eb = sieq(hits[j].title, q);
            if (ea || (!eb && cmp_nocase(hits[j - 1].title, hits[j].title) <= 0)) break;
            Hit t = hits[j]; hits[j] = hits[j - 1]; hits[j - 1] = t;
        }
}
// The search screen: titles as you type. Returns an entry, or -1.
static int search(const char *start) {
    char q[90];
    scpy(q, start ? start : "");
    int at = 0, dirty = 1;
    cls();
    for (;;) {
        int n = rows - 3;
        if (n > 200) n = 200;
        if (dirty) { find_hits(q, n); dirty = 0; if (at >= nhits) at = nhits ? nhits - 1 : 0; }
        char left[160] = "Search ";
        scat(left, zim_title); scat(left, ": "); scat(left, q); scat(left, "_");
        bar(0, left, "");
        for (int r = 0; r < rows - 2; r++) {
            row(r + 1);
            pad(A_TEXT, 2);
            if (r < nhits) outs(hits[r].title, r == at ? A_SEL : A_TEXT);
            else if (r == 0 && !q[0]) outs("Type the start of a title.", A_DIM);
            else if (r == 0) outs("No titles start like that.", A_DIM);
            pad(A_TEXT, cols - 1);
        }
        bar(rows - 1, "Enter: open   Up/Down: choose   Esc: back", "");
        int k = getkey();
        for (;;) {                                              // typing fast: take all the keys first
            if (k == K_ESC) return -1;
            if (k == '\r' || k == '\n') {
                if (nhits) return hits[at].entry;
                break;
            }
            if (k == K_UP) { if (at > 0) at--; }
            else if (k == K_DOWN) { if (at + 1 < nhits) at++; }
            else if (k == K_PGDN) { at += rows / 2; if (at >= nhits) at = nhits ? nhits - 1 : 0; }
            else if (k == K_PGUP) { at -= rows / 2; if (at < 0) at = 0; }
            else if (k == '\b' || k == 127) { int l = slen(q); if (l) { q[l - 1] = 0; dirty = 1; at = 0; } }
            else if (k == CTRL('u')) { q[0] = 0; dirty = 1; at = 0; }
            else if (k >= 32 && k < 127) { int l = slen(q); if (l < 88) { q[l] = (char)k; q[l + 1] = 0; dirty = 1; at = 0; } }
            int k2 = pollkey();
            if (k2 < 0) break;
            k = k2;
        }
    }
}
// A list to choose from; returns the one chosen, or -1
static int pick(const char *heading, const char **items, int n, int at) {
    int first = 0;
    cls();
    for (;;) {
        int h = rows - 2;
        if (at < first) first = at;
        if (at >= first + h) first = at - h + 1;
        bar(0, heading, "");
        for (int r = 0; r < h; r++) {
            row(r + 1);
            pad(A_TEXT, 2);
            if (first + r < n) outs(items[first + r], first + r == at ? A_SEL : A_TEXT);
            pad(A_TEXT, cols - 1);
        }
        bar(rows - 1, "Enter: go there   Up/Down: choose   Esc: back", "");
        int k = getkey();
        if (k == K_ESC || k == 'q') return -1;
        if (k == '\r' || k == '\n') return n ? at : -1;
        if (k == K_UP && at > 0) at--;
        if (k == K_DOWN && at + 1 < n) at++;
        if (k == K_PGUP) { at -= h; if (at < 0) at = 0; }
        if (k == K_PGDN) { at += h; if (at >= n) at = n - 1; }
        if (k == K_HOME) at = 0;
        if (k == K_END) at = n - 1;
    }
}
static void contents(void) {
    if (!nheads) { scpy(msg, "this article has no sections"); return; }
    static char text[300][90];
    static const char *items[300];
    int at = 0;
    for (int i = 0; i < nheads; i++) {
        int d = heads[i].level <= 2 ? 0 : 3;
        memset(text[i], ' ', (UINTN)d);
        scpy(text[i] + d, heads[i].text);
        items[i] = text[i];
        if (heads[i].line <= top + 1) at = i;
    }
    int c = pick("Contents", items, nheads, at);
    cls();
    if (c >= 0) { top = heads[c].line > 0 ? heads[c].line - 1 : 0; if (top > max_top()) top = max_top(); sel = -1; }
}

// ---------------------------------------------------------------- finding words in the article
static int read_line(const char *prompt, char *buf, int max) {
    int n = slen(buf);
    for (;;) {
        char s[200];
        scpy(s, prompt); scat(s, buf); scat(s, "_");
        bar(rows - 1, s, "");
        int k = getkey();
        if (k == K_ESC) return 0;
        if (k == '\r' || k == '\n') return 1;
        if ((k == '\b' || k == 127) && n) buf[--n] = 0;
        else if (k >= 32 && k < 127 && n < max - 1) { buf[n++] = (char)k; buf[n] = 0; }
    }
}
static int line_has(int li, const char *w) {
    Line *L = &lines[li];
    int n = slen(w);
    for (int i = 0; i + n <= L->len; i++) {
        int j = 0;
        while (j < n && cells[L->at + i + j].ch < 0x80 && lower(cells[L->at + i + j].ch) == lower(w[j])) j++;
        if (j == n) return 1;
    }
    return 0;
}
static void find_next(void) {
    if (!find_s[0] || !nlines) return;
    int from = find_line >= 0 ? find_line : top - 1;
    for (int k = 1; k <= (int)nlines; k++) {
        int li = (from + k) % (int)nlines;
        if (line_has(li, find_s)) {
            find_line = li;
            top = li - 2 < 0 ? 0 : li - 2;
            if (top > max_top()) top = max_top();
            scpy(msg, "found \""); scat(msg, find_s); scat(msg, "\" (n: next)");
            if (li <= from) scat(msg, ", from the top again");
            return;
        }
    }
    scpy(msg, "\""); scat(msg, find_s); scat(msg, "\" isn't in this article");
}

// ---------------------------------------------------------------- choosing links
static int link_visible(int l) { return links[l].line >= top && links[l].line < top + body_rows(); }
static void next_link(int d) {
    if (!nlinks) return;
    int l = sel;
    if (l < 0 || !link_visible(l)) {                       // from the screen's first (or last) one
        l = -1;
        for (u32 i = 0; i < nlinks; i++)
            if (links[i].line >= 0 && link_visible((int)i)) { l = (int)i; if (d > 0) break; }
        if (l >= 0) { sel = l; return; }
        l = d > 0 ? -1 : (int)nlinks;
        if (d > 0) { for (u32 i = 0; i < nlinks; i++) if (links[i].line >= top) { l = (int)i; break; } }
        else { for (int i = (int)nlinks - 1; i >= 0; i--) if (links[i].line >= 0 && links[i].line < top) { l = i; break; } }
        if (l < 0 || l >= (int)nlinks) return;
        sel = l;
    } else {
        do l += d; while (l >= 0 && l < (int)nlinks && links[l].line < 0);
        if (l < 0 || l >= (int)nlinks) return;
        sel = l;
    }
    if (!link_visible(sel)) {
        int ln = links[sel].line;
        top = d > 0 ? ln - body_rows() + 3 : ln - 2;
        if (top < 0) top = 0;
        if (top > max_top()) top = max_top();
    }
}

// ---------------------------------------------------------------- random articles
static u64 rng;
static int random_article(void) {
    static ZimEntry e;
    if (!rng) rng = time_us() | 1;
    for (int tries = 0; tries < 50 && zim_titles(z); tries++) {
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        int i = zim_resolve(z, zim_title_entry(z, (u32)(rng % zim_titles(z))));
        if (i < 0 || !zim_entry(z, (u32)i, &e) || !memeq(e.mime, "text/html", 9)) continue;
        static const char *not_articles[] = { "Category:", "Portal:", "Template:", "Wikipedia:", "Help:", "File:", "Module:", "Draft:" };
        int skip = 0;
        for (UINTN n = 0; n < sizeof not_articles / sizeof *not_articles; n++) if (starts(e.title, not_articles[n])) skip = 1;
        if (!skip) return i;
    }
    return -1;
}

// ---------------------------------------------------------------- files
static int ends_zim(const char *s) { int n = slen(s); return n > 4 && sieq(s + n - 4, ".zim"); }
typedef struct { char path[300]; char label[160]; i64 size; } ZimFile;
static ZimFile files[32]; static int nfiles;
static void size_text(char *s, i64 b) {
    if (b >= (1LL << 30)) { num(s, (u64)(b * 10 >> 30) / 10); scat(s, "."); num(s, (u64)(b * 10 >> 30) % 10); scat(s, " GB"); }
    else { num(s, (u64)(b >> 20)); scat(s, " MB"); }
}
static void find_files(void) {
    static const char *dirs[] = { "/data/wikipedia", "/home/wikipedia", "/wikipedia", "/data", "/home" };
    static char names[200][64];
    for (UINTN d = 0; d < sizeof dirs / sizeof *dirs; d++) {
        int n = list_dir_abs(dirs[d], names, 200);
        for (int i = 0; i < n && nfiles < 32; i++) {
            if (!ends_zim(names[i])) continue;
            ZimFile *f = &files[nfiles];
            scpy(f->path, dirs[d]); scat(f->path, "/"); scat(f->path, names[i]);
            int dup = 0;
            for (int j = 0; j < nfiles; j++) if (sieq(files[j].path, f->path)) dup = 1;
            if (dup) continue;
            f->size = file_size_abs(f->path);
            nfiles++;
        }
    }
    for (int i = 1; i < nfiles; i++)                            // the biggest first
        for (int j = i; j > 0 && files[j - 1].size < files[j].size; j--) { ZimFile t = files[j]; files[j] = files[j - 1]; files[j - 1] = t; }
}
static int use_file(const char *path) {
    Zim *n = zim_open(path);
    if (!n) { scpy(msg, "can't read "); scat(msg, path); scat(msg, ": "); scat(msg, zim_error()); return 0; }
    if (z) zim_close(z);
    z = n;
    scpy(zim_path, path);
    if (!zim_meta(z, "Title", zim_title, sizeof zim_title)) {
        const char *s = path;
        for (const char *p = path; *p; p++) if (*p == '/') s = p + 1;
        scpy(zim_title, s);
    }
    cur = -1; nhist = 0; nlines = 0; title[0] = 0;
    return 1;
}
static int choose_file(void) {
    static const char *items[32];
    int at = 0;
    for (int i = 0; i < nfiles; i++) {
        ZimFile *f = &files[i];
        if (!f->label[0]) {
            Zim *t = zim_open(f->path);
            char name[100] = "";
            if (!t || !zim_meta(t, "Title", name, sizeof name)) {
                const char *s = f->path;
                for (const char *p = f->path; *p; p++) if (*p == '/') s = p + 1;
                scpy(name, s);
            }
            if (t) zim_close(t);
            scpy(f->label, name); scat(f->label, "  (");
            size_text(f->label, f->size); scat(f->label, ")");
        }
        items[i] = f->label;
        if (sieq(f->path, zim_path)) at = i;
    }
    int c = pick("Which one?", items, nfiles, at);
    cls();
    return c >= 0 && use_file(files[c].path);
}
static void home(void) {
    int m = zim_main_page(z);
    if (m < 0 || !open_entry(m, cur >= 0)) {
        int s = search(0);
        cls();
        if (s >= 0) open_entry(s, cur >= 0);
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st_) {
    if (!prog_init(image, st_)) return 1;
    con_size(&cols, &rows);
#ifdef PICTURES
    inline_pics = con_cell(&cw, &chh) && cw > 0 && chh > 0;
#endif
    int can_inline = inline_pics;
    margin = cols > 104 ? (cols - 100) / 2 : 1;
    W = cols - 2 * margin - 1;
    char *words[20];
    char a[400];
    scpy(a, args);
    int nw = split(a, words, 20);
    char query[200] = "", file[300] = "";
    for (int i = 0; i < nw; i++) {
        if (ends_zim(words[i])) scpy(file, words[i]);
        else { if (query[0]) scat(query, " "); scat(query, words[i]); }
    }
    find_files();
    if (file[0]) {
        if (file[0] != '/' && file_size_abs(file) < 0) {         // a name: in /data/wikipedia?
            for (int i = 0; i < nfiles; i++) {
                const char *s = files[i].path;
                for (const char *p = s; *p; p++) if (*p == '/') s = p + 1;
                if (sieq(s, file)) { scpy(file, files[i].path); break; }
            }
        }
        if (!use_file(file)) { print("wiki: %s\n", msg); return 1; }
    } else if (!nfiles) {
        print("wiki: no .zim files in /data/wikipedia.\n"
              "Get one on another computer from download.kiwix.org/zim/wikipedia (wikipedia_en_top_maxi\n"
              "is the most-read articles, with pictures) and copy it into /data/wikipedia on the stick.\n");
        return 1;
    }
    con_cursor(0);
    cls();
    if (!z) {
        if (nfiles == 1) { if (!use_file(files[0].path)) { cls(); print("wiki: %s\n", msg); return 1; } }
        else if (!choose_file()) { cls(); con_cursor(1); return 0; }
    }
    if (query[0]) {
        char path[220];
        scpy(path, query);
        for (char *p = path; *p; p++) if (*p == ' ') *p = '_';
        path[0] = (char)upper(path[0]);
        int i = zim_find(z, 'C', path);
        if (i < 0) i = zim_find(z, 'A', path);
        if (i < 0) { i = search(query); cls(); }
        if (i < 0 || !open_entry(i, 0)) home();
    } else home();
    for (;;) {
        if (top > max_top()) top = max_top();
        if (top < 0) top = 0;
        draw();
        int k = getkey(), page = body_rows() - 2;
        if (k == 'q' || k == K_ESC) break;
        else if (k == K_DOWN || k == 'j') top++;
        else if (k == K_UP || k == 'k') top--;
        else if (k == K_PGDN || k == ' ') top += page;
        else if (k == K_PGUP) top -= page;
        else if (k == K_HOME) top = 0;
        else if (k == K_END) top = max_top();
        else if (k == '\t' || k == K_RIGHT) next_link(1);
        else if (k == K_LEFT) next_link(-1);
        else if (k == '\r' || k == '\n') { if (sel >= 0 && (u32)sel < nlinks) follow((u32)sel); else next_link(1); }
        else if (k == '\b' || k == 127) back();
        else if (k == 's') { int i = search(0); cls(); if (i >= 0) open_entry(i, 1); }
        else if (k == 'r') { int i = random_article(); if (i >= 0) open_entry(i, 1); else scpy(msg, "no articles?"); }
        else if (k == 'm') home();
        else if (k == 't') contents();
        else if (k == 'p') {
            if (!npics) scpy(msg, "no pictures in this article");
            else show_picture(sel >= 0 && links[sel].kind == K_PICTURE ? (int)links[sel].to : 0);
        }
        else if (k == '/') { if (read_line("find: ", find_s, 60)) { find_line = -1; find_next(); } }
        else if (k == 'n') find_next();
        else if (k == 'i') {                    // pictures in the page, or as [Picture n] links
            if (!can_inline) scpy(msg, "pictures can't go in the page here");
            else if (cur >= 0) {
                int at = top;
                inline_pics = !inline_pics;
                if (open_entry(cur, 0)) top = at;
                scpy(msg, inline_pics ? "pictures in the page" : "pictures as links (p or Enter shows them)");
            }
        }
        else if (k == 'f') { if (nfiles > 1 && choose_file()) home(); else if (nfiles <= 1) scpy(msg, "there's only this one file"); }
        if (top > max_top()) top = max_top();
        if (top < 0) top = 0;
        if (sel >= 0 && k != '\t' && k != K_RIGHT && k != K_LEFT && k != '\r' && k != '\n' && !link_visible(sel) && k != 'p') sel = -1;
    }
    if (z) zim_close(z);
    con_attr(0x07);
    cls();
    con_cursor(1);
    return 0;
}
