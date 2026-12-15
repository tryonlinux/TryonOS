// bible: read the Bible. Each translation is a plain file in /bible (kjv.txt, asv.txt,
// drc.txt): a line "#Genesis" starts a book, then "1:1 In the beginning ..." one verse a line.
// Any other file there in the same form shows up as one more translation.
//
//   bible                    opens where you left off
//   bible john 3:16          opens at a verse (bible asv ps 23: in the ASV)
//   bible love one another   finds the verses with those words
//
// The menu down the left side stays on screen: BIBLE (the translation), BESIDE (a second one
// shown side by side, or off), BOOK, CH (chapter) and VS (verse).
//   left / right   move between the lists, and into the text
//   up / down      choose (the text follows at once); in the text, scroll
//   typing         jumps: "jo" in BOOK, "23" in CH or VS
//   Enter          read: into the text        PgUp / PgDn / Space   scroll the text
//   n / p          next / previous chapter    g  go to (john 3:16)   f  find words
//   r / R          read aloud: the chapter / on into the next ones (Space or Esc stops it)
//   q              quit (it remembers where you were)
#include "../../lib.h"
#include "../../readaloud.h"

ABOUT("[kjv|asv|drc] [book chapter:verse | words to find]", "read the Bible: KJV, ASV, Douay-Rheims")

enum { MAXT = 8, MAXV = 40000, MAXC = 1500, MAXB = 90, MAXROWS = 3000, MAXHITS = 6000 };
enum { L_BIBLE, L_SIDE, L_BOOK, L_CHAP, L_VERSE, L_TEXT };       // what the arrow keys move

typedef struct {
    char name[12];                          // "kjv", from the file name
    char *text;                             // the whole file; each line ends with a 0
    int nv, nc, nb;                         // verses, chapters, books
    char **verse;                           // each verse's text
    short *vnum;                            // each verse's number
    short *vch;                             // which chapter (of the whole Bible) it is in
    int ch_first[MAXC + 1];                 // each chapter's first verse
    short ch_num[MAXC], ch_book[MAXC];      // its number, and its book
    int book_first[MAXB + 1];               // each book's first chapter
    char bname[MAXB][28];
} Bible;

static Bible *bib[MAXT];
static int nbib, cur, side = -1;            // the translations; the one read; the one beside it
static int chap, top, mark = -1;            // the chapter shown, its top row, a verse lit up
static int focus = L_BOOK;
static int cols, rows;
static char msg[100];                       // a note for the bottom line

// Where things go across the screen (worked out in layout()).
static int x_bible, x_side, x_book, x_chap, x_verse, menu_w, w_book;
static int xa, xb, colw;                    // the text's column(s), and how wide each is

static const char *full_name(const char *n) {
    if (sieq(n, "kjv")) return "King James Version (1769)";
    if (sieq(n, "asv")) return "American Standard Version (1901)";
    if (sieq(n, "drc")) return "Douay-Rheims, Challoner revision (1752)";
    return "";
}
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static char *itoa_(char *b, int v) {
    char t[12]; int n = 0, k = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) b[k++] = t[--n];
    b[k] = 0;
    return b;
}
static void upper_copy(char *d, const char *s) { while ((*d++ = (char)upper(*s++))); }

// ---------------------------------------------------------------- loading
static void free_bible(Bible *B) {
    if (!B) return;
    free(B->text); free(B->verse); free(B->vnum); free(B->vch); free(B);
}

// Reads /bible/<name>.txt and finds its books, chapters and verses. 0 if it can't.
static Bible *load(const char *name) {
    char path[40] = "/bible/";
    scat(path, name); scat(path, ".txt");
    Bible *B = malloc(sizeof(Bible));
    if (!B) return 0;
    memset(B, 0, sizeof(Bible));
    scpy(B->name, name);
    UINTN len;
    B->text = read_file(path, &len);
    B->verse = malloc(MAXV * sizeof(char *));
    B->vnum = malloc(MAXV * sizeof(short));
    B->vch = malloc(MAXV * sizeof(short));
    if (!B->text || !B->verse || !B->vnum || !B->vch) { free_bible(B); return 0; }
    char *p = B->text, *end = B->text + len;
    int last_ch = -1;
    while (p < end) {
        char *line = p;
        while (p < end && *p != '\n') p++;
        if (p > line && p[-1] == '\r') p[-1] = 0;
        if (p < end) *p++ = 0;
        if (line[0] == '#') {               // a new book
            if (B->nb >= MAXB) break;
            int k = 0;
            for (char *s = line + 1; *s && k < 27; s++) B->bname[B->nb][k++] = *s;
            B->bname[B->nb][k] = 0;
            B->book_first[B->nb++] = B->nc;
            last_ch = -1;
            continue;
        }
        if (line[0] < '0' || line[0] > '9' || !B->nb) continue;
        int c = 0, v = 0;
        char *s = line;
        while (*s >= '0' && *s <= '9') c = c * 10 + *s++ - '0';
        if (*s++ != ':') continue;
        while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0';
        while (*s == ' ') s++;
        if (c != last_ch) {                 // a new chapter
            if (B->nc >= MAXC) break;
            B->ch_first[B->nc] = B->nv;
            B->ch_num[B->nc] = (short)c;
            B->ch_book[B->nc] = (short)(B->nb - 1);
            B->nc++;
            last_ch = c;
        }
        if (B->nv >= MAXV) break;
        B->verse[B->nv] = s;
        B->vnum[B->nv] = (short)v;
        B->vch[B->nv] = (short)(B->nc - 1);
        B->nv++;
    }
    B->ch_first[B->nc] = B->nv;
    B->book_first[B->nb] = B->nc;
    if (!B->nv) { free_bible(B); return 0; }
    return B;
}

// Translation t, read from its file the first time it's wanted. 0 if it can't be read.
static Bible *get(int t) {
    if (t < 0 || !bib[t]) return 0;
    if (!bib[t]->text) {                    // only its name so far
        if (rows) {
            con_goto(0, rows - 1);
            con_attr(0x0e);
            char u[12]; upper_copy(u, bib[t]->name);
            print(" Opening the %s...", u);
            flush();
        }
        Bible *B = load(bib[t]->name);
        if (!B) return 0;
        free(bib[t]);
        bib[t] = B;
    }
    return bib[t];
}

// The translations: the .txt files in /bible; KJV, ASV and DRC first, the rest after.
static void find_translations(void) {
    static char names[32][64];
    static const char *known[] = { "kjv", "asv", "drc", 0 };
    int n = list_dir_abs("/bible", names, 32);
    for (int pass = 0; pass < 4; pass++)    // pass 0..2: kjv, asv, drc; pass 3: any other
        for (int i = 0; i < n && nbib < MAXT; i++) {
            int l = slen(names[i]);
            if (l < 5 || l - 4 > 10 || !sieq(names[i] + l - 4, ".txt")) continue;
            char name[12];
            for (int k = 0; k < l - 4; k++) name[k] = (char)lower(names[i][k]);
            name[l - 4] = 0;
            int which = 3;
            for (int k = 0; known[k]; k++) if (seq(name, known[k])) which = k;
            if (which != pass) continue;
            Bible *B = malloc(sizeof(Bible));
            if (!B) return;
            memset(B, 0, sizeof(Bible));
            scpy(B->name, name);
            bib[nbib++] = B;
        }
}

// ---------------------------------------------------------------- references
static const char *alias[][2] = {
    { "jn", "john" }, { "jhn", "john" }, { "mt", "matthew" }, { "mk", "mark" }, { "mrk", "mark" },
    { "lk", "luke" }, { "jas", "james" }, { "jdg", "judges" }, { "ezk", "ezekiel" },
    { "sos", "songofsolomon" }, { "songofsongs", "songofsolomon" }, { "canticles", "songofsolomon" },
    { "ecclesiasticus", "sirach" }, { "apocalypse", "revelation" }, { "psalm", "psalms" },
    { "phm", "philemon" }, { "php", "philippians" },
};

// The book whose name starts with what was typed (spaces don't matter, "1 john" = "i john").
static int find_book(Bible *B, const char *typed) {
    char t[40];
    int n = 0;
    const char *s = typed;
    while (*s == ' ') s++;
    static const char *roman[] = { "", "i", "ii", "iii" };
    if (*s >= '1' && *s <= '3') { scpy(t, roman[*s - '0']); n = slen(t); s++; }
    for (; *s && n < 39; s++) if (*s != ' ' && *s != '.') t[n++] = (char)lower(*s);
    t[n] = 0;
    if (!n) return -1;
    for (unsigned a = 0; a < sizeof alias / sizeof alias[0]; a++)
        if (seq(t, alias[a][0])) { scpy(t, alias[a][1]); n = slen(t); }
    for (int b = 0; b < B->nb; b++) {
        char name[40];
        int k = 0;
        for (const char *p = B->bname[b]; *p && k < 39; p++) if (*p != ' ') name[k++] = (char)lower(*p);
        name[k] = 0;
        if (k >= n && memeq(name, t, (UINTN)n)) return b;
    }
    return -1;
}

// "john 3:16", "gen 1", "1 cor 13", "ps23": the verse to show (*exact = 1 if a verse was
// named). -1 if it isn't a reference.
static int parse_ref(Bible *B, const char *in, int *exact) {
    char s[80];
    int n = 0;
    for (; *in && n < 79; in++) s[n++] = (char)lower(*in);
    while (n && s[n - 1] == ' ') n--;
    s[n] = 0;
    int e = n;                              // the numbers at the end: "3:16"
    while (e > 0 && ((s[e - 1] >= '0' && s[e - 1] <= '9') || s[e - 1] == ':' || s[e - 1] == '.')) e--;
    int c = 1, v = 0;
    if (e < n && e > 0) {
        const char *p = s + e;
        c = 0;
        while (*p >= '0' && *p <= '9') c = c * 10 + *p++ - '0';
        if (*p == ':' || *p == '.') { p++; while (*p >= '0' && *p <= '9') v = v * 10 + *p++ - '0'; }
        s[e] = 0;
    }
    int letters = 0;
    for (char *p = s; *p; p++) if (*p >= 'a' && *p <= 'z') letters++;
    if (!letters) return -1;
    int b = find_book(B, s);
    if (b < 0) return -1;
    int ch = B->book_first[b];
    while (ch + 1 < B->book_first[b + 1] && B->ch_num[ch] < c) ch++;
    int vi = B->ch_first[ch];
    if (v) while (vi + 1 < B->ch_first[ch + 1] && B->vnum[vi] < v) vi++;
    *exact = v > 0;
    return vi;
}

static void ref_text(Bible *B, int v, char *out) {
    char n[12];
    int c = B->vch[v];
    scpy(out, B->bname[B->ch_book[c]]); scat(out, " ");
    scat(out, itoa_(n, B->ch_num[c])); scat(out, ":"); scat(out, itoa_(n, B->vnum[v]));
}

// The Douay-Rheims numbers the Psalms as the Greek and Latin Bibles do: mostly one less than
// the Hebrew numbering the KJV and ASV use (its Psalm 22 is their Psalm 23), with 9 and 10
// joined, 114 and 115 joined, 116 and 147 each split in two.
static int latin_psalms(Bible *B) { return sieq(B->name, "drc"); }
static int to_hebrew(int g) {
    if (g <= 9) return g;
    if (g <= 112) return g + 1;
    if (g == 113) return 114;
    if (g <= 115) return 116;
    if (g <= 145) return g + 1;
    if (g <= 147) return 147;
    return g;
}
static int to_latin(int h) {
    if (h <= 8) return h;
    if (h <= 10) return 9;
    if (h <= 113) return h - 1;
    if (h <= 115) return 113;
    if (h == 116) return 114;
    if (h <= 146) return h - 1;
    if (h == 147) return 146;
    return h;
}

// The same chapter (by book name and number) in another translation, or -1.
static int same_chapter(Bible *from, int c, Bible *to) {
    const char *book = from->bname[from->ch_book[c]];
    int want = from->ch_num[c];
    if (sieq(book, "Psalms") && latin_psalms(from) != latin_psalms(to))
        want = latin_psalms(from) ? to_hebrew(want) : to_latin(want);
    for (int b = 0; b < to->nb; b++)
        if (sieq(to->bname[b], book))
            for (int k = to->book_first[b]; k < to->book_first[b + 1]; k++)
                if (to->ch_num[k] == want) return k;
    return -1;
}
// The same verse in another translation (the nearest one, if the numbering differs), or -1.
static int same_verse(Bible *from, int v, Bible *to) {
    int c = same_chapter(from, from->vch[v], to);
    if (c < 0) {                            // no such chapter: the book's last, if it has the book
        const char *book = from->bname[from->ch_book[from->vch[v]]];
        for (int b = 0; b < to->nb; b++) if (sieq(to->bname[b], book)) return to->ch_first[to->book_first[b + 1] - 1];
        return -1;
    }
    int w = to->ch_first[c];
    while (w + 1 < to->ch_first[c + 1] && to->vnum[w] < from->vnum[v]) w++;
    return w;
}

// ---------------------------------------------------------------- writing to the screen
// Text goes out a row at a time, padded with spaces to the screen's width less one (writing
// the last column of the last row would scroll the screen). col_ is where the next goes.
static int col_;
static void out(int attr, const char *s, int n) {
    char buf[200];
    con_attr(attr);
    while (n > 0 && col_ < cols - 1) {
        int k = n < 199 ? n : 199;
        if (k > cols - 1 - col_) k = cols - 1 - col_;
        memcpy(buf, s, (UINTN)k);
        buf[k] = 0;
        puts_(buf);
        s += k; n -= k; col_ += k;
    }
}
static void spaces(int attr, int upto) {
    static const char sp[] = "                                                                                ";
    while (col_ < upto && col_ < cols - 1) { int k = upto - col_; if (k > 80) k = 80; out(attr, sp, k); }
}
static void row(int r) { con_goto(0, r); col_ = 0; }
static void end_row(int attr) { spaces(attr, cols - 1); }
static void bar(int r, int attr, const char *left, const char *right) {
    row(r);
    out(attr, " ", 1);
    out(attr, left, slen(left));
    spaces(attr, cols - 2 - slen(right));
    out(attr, right, slen(right));
    end_row(attr);
}
// A menu entry: w wide at x, lit across its whole width when chosen.
static void cell(int x, int w, const char *s, int attr) {
    spaces(0x07, x);
    int n = slen(s);
    if (n > w - 1) n = w - 1;
    out(attr, " ", 1);
    out(attr, s, n);
    spaces(attr, x + w);
}

// ---------------------------------------------------------------- the chapter, laid out
// Each row of text holds a piece of a verse from the translation being read (a), and when one
// is beside it, a piece of the verse with the same number from that one (b). A verse's rows
// are as many as the longer of the two needs, so the two stay side by side.
enum { R_BLANK, R_HEAD, R_TEXT };
typedef struct { int kind, va, vb; const char *sa, *sb; short la, lb, fa, fb; } Row;
static Row rws[MAXROWS];
static int nrws;
static const char *side_note;               // "(not in the KJV)", when the other has no such chapter
static int side_chap = -1;                  // the chapter shown beside (Psalms can differ in number)

static int numw(Bible *B, int v) { char n[12]; return slen(itoa_(n, B->vnum[v])) + 1; }

// Breaks text into pieces no wider than w, at spaces. Returns how many.
static int wrap(const char *p, int w, const char **at, short *len, int max) {
    int n = 0;
    if (w < 8) w = 8;
    do {
        int k = 0, brk = -1;
        while (p[k] && k < w) { if (p[k] == ' ') brk = k; k++; }
        if (p[k] && brk > 0) k = brk;
        if (n < max) { at[n] = p; len[n] = (short)k; n++; }
        p += k;
        while (*p == ' ') p++;
    } while (*p);
    return n;
}

static void layout(void) {
    con_size(&cols, &rows);
    // The menu: five lists side by side, then a line, then the text.
    w_book = cols >= 90 ? 17 : 13;
    x_bible = 0; x_side = x_bible + 6; x_book = x_side + 7; x_chap = x_book + w_book; x_verse = x_chap + 5;
    menu_w = x_verse + 5;
    int area_x = menu_w + 2, area_w = cols - 2 - area_x;
    Bible *A = bib[cur], *S = side >= 0 ? get(side) : 0;
    if (S) { colw = (area_w - 3) / 2; xa = area_x; xb = area_x + colw + 3; }
    else { colw = area_w > 96 ? 96 : area_w; xa = area_x + (area_w - colw) / 2; xb = 0; }

    nrws = 0;
    rws[nrws++] = (Row){ R_HEAD, -1, -1, 0, 0, 0, 0, 0, 0 };
    rws[nrws++] = (Row){ R_BLANK, -1, -1, 0, 0, 0, 0, 0, 0 };
    int ia = A->ch_first[chap], ea = A->ch_first[chap + 1], ib = 0, eb = 0;
    side_note = 0;
    side_chap = -1;
    if (S) {
        int c = side_chap = same_chapter(A, chap, S);
        if (c >= 0) { ib = S->ch_first[c]; eb = S->ch_first[c + 1]; }
        else side_note = "(not in this translation)";
    }
    // Verse by verse, by number, so a verse one translation has and the other doesn't (Daniel 3
    // in the DRC has 100) still gets its place.
    while (ia < ea || ib < eb) {
        int na = ia < ea ? A->vnum[ia] : 1 << 30, nb = ib < eb ? S->vnum[ib] : 1 << 30;
        int va = -1, vb = -1;
        if (na <= nb) va = ia++;
        if (nb <= na) vb = ib++;
        const char *pa[60], *pb[60];
        short la[60], lb[60];
        int ka = va >= 0 ? wrap(A->verse[va], colw - numw(A, va), pa, la, 60) : 0;
        int kb = vb >= 0 ? wrap(S->verse[vb], colw - numw(S, vb), pb, lb, 60) : 0;
        for (int i = 0; i < ka || i < kb; i++) {
            if (nrws >= MAXROWS) return;
            rws[nrws++] = (Row){ R_TEXT, va, vb, i < ka ? pa[i] : 0, i < kb ? pb[i] : 0,
                                 i < ka ? la[i] : 0, i < kb ? lb[i] : 0, i == 0 && ka, i == 0 && kb };
        }
        if (nrws < MAXROWS) rws[nrws++] = (Row){ R_BLANK, -1, -1, 0, 0, 0, 0, 0, 0 };   // a little air
    }
}
static int text_rows(void) { return rows - 2; }
static int max_top(void) { int m = nrws - text_rows(); return m > 0 ? m : 0; }
static int top_verse(void) {                // the first verse on the screen
    for (int i = top; i < nrws; i++) if (rws[i].va >= 0) return rws[i].va;
    return bib[cur]->ch_first[chap];
}
static int chosen_verse(void) {             // what VS shows
    Bible *B = bib[cur];
    return mark >= 0 && B->vch[mark] == chap ? mark : top_verse();
}

// ---------------------------------------------------------------- drawing
// Which entry of each list is chosen, how many there are, and the first one on the screen.
static int list_len(int l) {
    Bible *B = bib[cur];
    int b = B->ch_book[chap];
    switch (l) {
    case L_BIBLE: return nbib;
    case L_SIDE: return nbib + 1;
    case L_BOOK: return B->nb;
    case L_CHAP: return B->book_first[b + 1] - B->book_first[b];
    default: return B->ch_first[chap + 1] - B->ch_first[chap];
    }
}
static int list_sel(int l) {
    Bible *B = bib[cur];
    switch (l) {
    case L_BIBLE: return cur;
    case L_SIDE: return side + 1;
    case L_BOOK: return B->ch_book[chap];
    case L_CHAP: return chap - B->book_first[B->ch_book[chap]];
    default: return chosen_verse() - B->ch_first[chap];
    }
}
static int list_first(int l) {              // keeps the chosen one near the middle
    int h = rows - 3, n = list_len(l), f = list_sel(l) - h / 2;
    if (f > n - h) f = n - h;
    return f < 0 ? 0 : f;
}
static void list_text(int l, int i, char *s) {
    Bible *B = bib[cur];
    switch (l) {
    case L_BIBLE: upper_copy(s, bib[i]->name); break;
    case L_SIDE: if (i == 0) scpy(s, "off"); else upper_copy(s, bib[i - 1]->name); break;
    case L_BOOK: scpy(s, B->bname[i]);
        if (slen(s) > 14 && seq(s + slen(s) - 8, " of John")) s[slen(s) - 8] = 0;   // "Revelation"
        break;
    case L_CHAP: itoa_(s, B->ch_num[B->book_first[B->ch_book[chap]] + i]); break;
    default: itoa_(s, B->vnum[B->ch_first[chap] + i]); break;
    }
}

// Part of a verse in one column: its number on its first row, then the text.
static void draw_piece(Bible *B, int v, const char *s, int len, int first, int x, int lit) {
    if (v < 0 || !s) return;
    spaces(0x07, x);
    char n[12];
    if (first) { itoa_(n, B->vnum[v]); out(lit ? 0x1e : 0x0e, n, slen(n)); out(lit ? 0x1f : 0x07, " ", 1); }
    else spaces(lit ? 0x1f : 0x07, x + numw(B, v));
    out(lit ? 0x1f : 0x0f, s, len);
}

static void draw(void) {
    Bible *A = bib[cur], *S = side >= 0 ? bib[side] : 0;
    char left[100], right[100], n[12];
    int v = chosen_verse();
    upper_copy(left, A->name); scat(left, "   "); ref_text(A, v, left + slen(left));
    scpy(right, full_name(A->name));
    if (S) { scpy(right, "beside it: "); char u[12]; upper_copy(u, S->name); scat(right, u); }
    bar(0, 0x1f, left, right);
    static const char *head[] = { "BIBLE", "BESIDE", "BOOK", "CH", "VS" };
    static int *x[] = { &x_bible, &x_side, &x_book, &x_chap, &x_verse };
    int first[5];
    for (int l = 0; l < 5; l++) first[l] = list_first(l);
    for (int r = 1; r < rows - 1; r++) {
        row(r);
        // The menu.
        for (int l = 0; l < 5; l++) {
            int w = (l < 4 ? *x[l + 1] : menu_w) - *x[l];
            if (r == 1) { cell(*x[l], w, head[l], focus == l ? 0x0e : 0x0b); continue; }
            int i = first[l] + r - 2;
            if (i >= list_len(l)) continue;
            char s[40];
            list_text(l, i, s);
            int sel = i == list_sel(l);
            cell(*x[l], w, s, sel ? (focus == l ? 0x1f : 0x70) : 0x07);
        }
        spaces(0x07, menu_w);
        con_attr(0x08); putw(0x2502); col_++;   // a line between the menu and the text
        // The text.
        int i = top + r - 1;
        if (i < nrws) {
            Row *w = &rws[i];
            if (w->kind == R_HEAD) {
                char h[80];
                scpy(h, A->bname[A->ch_book[chap]]); scat(h, " "); scat(h, itoa_(n, A->ch_num[chap]));
                if (S) {
                    char u[12];
                    upper_copy(u, A->name); scat(u, "  ");
                    spaces(0x07, xa); out(0x0e, u, slen(u)); out(0x0b, h, slen(h));
                    upper_copy(u, S->name); scat(u, "  ");
                    spaces(0x07, xb); out(0x0e, u, slen(u));
                    if (side_chap >= 0) {
                        scpy(h, S->bname[S->ch_book[side_chap]]); scat(h, " "); scat(h, itoa_(n, S->ch_num[side_chap]));
                        out(0x0b, h, slen(h));
                    }
                } else { spaces(0x07, xa + (colw - slen(h)) / 2); out(0x0b, h, slen(h)); }
            } else if (w->kind == R_TEXT) {
                int lit = w->va >= 0 && w->va == mark;
                draw_piece(A, w->va, w->sa, w->la, w->fa, xa, lit);
                if (S) draw_piece(S, w->vb, w->sb, w->lb, w->fb, xb, lit);
            } else if (i == 1 && S && side_note) { spaces(0x07, xb); out(0x08, side_note, slen(side_note)); }
        }
        end_row(0x07);
    }
    if (msg[0]) bar(rows - 1, 0x0e, msg, "");
    else if (focus == L_TEXT)
        bar(rows - 1, 0x70, "up down PgUp PgDn: scroll   <-: menu   n p: chapter   g: go to   f or /: find   r R: read aloud   q: quit", "");
    else bar(rows - 1, 0x70, "<- ->: lists   up down: choose   type a name or number to jump   Enter: read   /: find   R: read aloud   q: quit", "");
    flush();
}

// ---------------------------------------------------------------- moving
static void go_chapter(int c, int at_end) {
    chap = c;
    layout();
    top = at_end ? max_top() : 0;
}
// Shows verse v near the top, lit up if light.
static void go_verse(int v, int light) {
    Bible *B = bib[cur];
    go_chapter(B->vch[v], 0);
    mark = light ? v : -1;
    if (v != B->ch_first[chap])
        for (int i = 0; i < nrws; i++) if (rws[i].va == v && (rws[i].fa || rws[i].fb)) { top = i - 1; break; }
    if (top < 0) top = 0;
    if (top > max_top()) top = max_top();
}

// Reads translation t instead, at the same verse if it has it.
static void use(int t) {
    Bible *from = bib[cur], *to = get(t);
    if (!to) { scpy(msg, "Can't read that translation's file."); return; }
    int v = same_verse(from, chosen_verse(), to), lit = mark >= 0;
    if (side == t) side = cur;              // swap them
    cur = t;
    if (v < 0) {
        char u[12];
        scpy(msg, from->bname[from->ch_book[chap]]); scat(msg, " isn't in the ");
        upper_copy(u, to->name); scat(msg, u);
        mark = -1;
        go_chapter(0, 0);
        return;
    }
    go_verse(v, lit);
}
static void use_side(int t) {
    if (t >= 0 && !get(t)) { scpy(msg, "Can't read that translation's file."); return; }
    int v = chosen_verse(), lit = mark >= 0;
    side = t;
    go_verse(v, lit);
}

// Up or down (d = -1 or 1, or more for PgUp/PgDn) in list l.
static void step(int l, int d) {
    Bible *B = bib[cur];
    int n = list_len(l), i = list_sel(l) + d;
    if (i < 0) i = 0;
    if (i >= n) i = n - 1;
    if (l == L_BIBLE && i != cur) use(i);
    if (l == L_SIDE) {
        int t = i - 1;
        if (t == cur) t += d > 0 ? 1 : -1;  // beside itself would just show it twice
        if (t >= nbib) return;
        if (t != side) use_side(t < -1 ? -1 : t);
    }
    if (l == L_BOOK) { mark = -1; go_chapter(B->book_first[i], 0); }
    if (l == L_CHAP) { mark = -1; go_chapter(B->book_first[B->ch_book[chap]] + i, 0); }
    if (l == L_VERSE) go_verse(B->ch_first[chap] + i, 1);
}

// Typing in BOOK finds a book by its first letters; in CH or VS, a number.
static char typed[20];
static u64 typed_at;
static void type_key(int k) {
    Bible *B = bib[cur];
    if (time_us() - typed_at > 1500000) typed[0] = 0;    // a pause starts over
    typed_at = time_us();
    int n = slen(typed);
    if (n < 18) { typed[n] = (char)k; typed[n + 1] = 0; }
    if (focus == L_BOOK) {
        int b = find_book(B, typed);
        if (b >= 0) { mark = -1; go_chapter(B->book_first[b], 0); }
        return;
    }
    int want = 0;
    for (char *p = typed; *p; p++) { if (*p < '0' || *p > '9') { typed[0] = 0; return; } want = want * 10 + *p - '0'; }
    if (focus == L_CHAP) {
        int b = B->ch_book[chap];
        for (int c = B->book_first[b]; c < B->book_first[b + 1]; c++)
            if (B->ch_num[c] == want) { mark = -1; go_chapter(c, 0); }
    } else
        for (int v = B->ch_first[chap]; v < B->ch_first[chap + 1]; v++)
            if (B->vnum[v] == want) go_verse(v, 1);
}

// A question on the bottom line. 0 if it was cancelled or left empty.
static int ask(const char *q, char *buf, int max) {
    row(rows - 1);
    out(0x0e, q, slen(q));
    end_row(0x07);
    con_goto(slen(q), rows - 1);
    con_attr(0x0f);
    con_cursor(1);
    flush();
    int n = readline(buf, max);
    con_cursor(0);
    con_attr(0x07);
    return n > 0;
}

// ---------------------------------------------------------------- finding words
static int hits[MAXHITS], nhits;

static int has(const char *s, const char *w, int n) {
    for (; *s; s++) {
        int k = 0;
        while (k < n && lower(s[k]) == w[k]) k++;
        if (k == n) return 1;
    }
    return 0;
}
// Every verse that has all the words, in any order ("love" also finds "loved").
static void find(const char *q) {
    Bible *B = bib[cur];
    char words[80], *w[10];
    int k = 0;
    for (; *q && k < 79; q++) words[k++] = (char)lower(*q);
    words[k] = 0;
    int nw = split(words, w, 10), len[10];
    for (int i = 0; i < nw; i++) len[i] = slen(w[i]);
    nhits = 0;
    if (!nw) return;
    for (int v = 0; v < B->nv && nhits < MAXHITS; v++) {
        int all = 1;
        for (int i = 0; i < nw && all; i++) all = has(B->verse[v], w[i], len[i]);
        if (all) hits[nhits++] = v;
    }
}

// The verses found, one a line: up/down to choose, Enter to read it. The verse, or -1.
static int choose_hit(const char *q) {
    Bible *B = bib[cur];
    int sel = 0, first = 0;
    for (;;) {
        int h = text_rows();
        if (sel < first) first = sel;
        if (sel >= first + h) first = sel - h + 1;
        char left[120], right[40], n[12];
        upper_copy(left, B->name); scat(left, "   finding: "); scat(left, q);
        scpy(right, itoa_(n, nhits)); scat(right, nhits == MAXHITS ? "+ verses" : nhits == 1 ? " verse" : " verses");
        bar(0, 0x1f, left, right);
        for (int r = 0; r < h; r++) {
            int i = first + r;
            row(r + 1);
            if (i < nhits) {
                char ref[60];
                ref_text(B, hits[i], ref);
                int a = i == sel ? 0x1f : 0x07;
                out(a, " ", 1);
                out(i == sel ? 0x1e : 0x0e, ref, slen(ref));
                spaces(a, 24);
                out(i == sel ? 0x1f : 0x0f, B->verse[hits[i]], slen(B->verse[hits[i]]));
                end_row(a);
            } else end_row(0x07);
        }
        bar(rows - 1, 0x70, nhits ? "up down: choose   Enter: read it   q: back" : "No verse has all those words.   q: back", "");
        flush();
        int k = getkey();
        if (k == K_UP && sel > 0) sel--;
        if (k == K_DOWN && sel + 1 < nhits) sel++;
        if (k == K_PGUP) { sel -= h; if (sel < 0) sel = 0; }
        if ((k == K_PGDN || k == ' ') && nhits) { sel += h; if (sel >= nhits) sel = nhits - 1; }
        if (k == K_HOME) sel = 0;
        if (k == K_END && nhits) sel = nhits - 1;
        if ((k == '\r' || k == '\n') && nhits) return hits[sel];
        if (k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c')) return -1;
    }
}
static void search(const char *q) {
    find(q);
    int v = choose_hit(q);
    if (v >= 0) { go_verse(v, 1); focus = L_TEXT; }
    else layout();
}

// ---------------------------------------------------------------- reading aloud
// r reads the chapter aloud from the chosen verse; R keeps on into the next chapters. The verse
// being heard is lit and kept on the screen; Space or Esc stops it (src/readaloud.c).
// Verse v lit, and on the screen (near the top, when it has to move).
static void follow(int v) {
    Bible *B = bib[cur];
    if (B->vch[v] != chap) { go_verse(v, 1); return; }
    mark = v;
    int first = -1, last = -1;
    for (int i = 0; i < nrws; i++) if (rws[i].va == v) { if (first < 0) first = i; last = i; }
    if (first < 0 || (first >= top && last < top + text_rows())) return;
    top = first - 1;
    if (top > max_top()) top = max_top();
    if (top < 0) top = 0;
}
// What's said for verse v: the verse, after "John, chapter 3." when it starts a chapter.
static void spoken(Bible *B, int v, char *t, int max) {
    int c = B->vch[v];
    char n[12];
    t[0] = 0;
    if (v == B->ch_first[c]) {
        const char *b = B->bname[B->ch_book[c]];
        if (memeq(b, "III ", 4)) { scpy(t, "Third "); b += 4; }      // "I John" isn't "eye John"
        else if (memeq(b, "II ", 3)) { scpy(t, "Second "); b += 3; }
        else if (memeq(b, "I ", 2)) { scpy(t, "First "); b += 2; }
        if (sieq(b, "Psalms")) scat(t, "Psalm ");
        else { scat(t, b); scat(t, ", chapter "); }
        scat(t, itoa_(n, B->ch_num[c])); scat(t, ". ");
    }
    int k = slen(t);
    for (const char *s = B->verse[v]; *s && k < max - 1; s++)
        if (*s != '[' && *s != ']') t[k++] = *s;        // (verses some manuscripts add, in brackets)
    t[k] = 0;
}
static int read_end;                       // the verse after the last one to read
static int verse_piece(int v, char *t, int max) {
    if (v >= read_end) return -1;
    spoken(bib[cur], v, t, max);
    return v + 1;
}
static void verse_heard(int v) { follow(v); draw(); }
static void bottom_note(const char *s) { scpy(msg, s); layout(); draw(); }   // (layout: in case starting voiced wrote on the screen)
static void read_verses(int on) {           // on: into the next chapters too
    Bible *B = bib[cur];
    int start = chosen_verse();
    read_end = on ? B->nv : B->ch_first[B->vch[start] + 1];
    static const READER reader = { verse_piece, verse_heard, bottom_note };
    const char *why;
    if (!read_aloud(start, &reader, &why)) { scpy(msg, why); return; }
    msg[0] = 0;
}

// ---------------------------------------------------------------- where you were
// /home/.bible: the translation, book, chapter, verse, and the one beside it (or -).
static void save_place(void) {
    Bible *B = bib[cur];
    int v = chosen_verse(), c = B->vch[v];
    char t[100], n[12];
    scpy(t, B->name); scat(t, "\n"); scat(t, B->bname[B->ch_book[c]]); scat(t, "\n");
    scat(t, itoa_(n, B->ch_num[c])); scat(t, "\n"); scat(t, itoa_(n, B->vnum[v])); scat(t, "\n");
    scat(t, side >= 0 ? bib[side]->name : "-"); scat(t, "\n");
    write_file("/home/.bible", t, (UINTN)slen(t));
}
static int load_place(void) {
    UINTN n;
    char *t = read_file("/home/.bible", &n), *part[5];
    if (!t) return 0;
    int k = 0, ok = 0;
    char *p = t;
    while (k < 5 && *p) { part[k++] = p; while (*p && *p != '\n') p++; if (*p) *p++ = 0; }
    if (k >= 4)
        for (int i = 0; i < nbib; i++)
            if (sieq(bib[i]->name, part[0]) && get(i)) {
                cur = i;
                if (k == 5) for (int j = 0; j < nbib; j++) if (j != i && sieq(bib[j]->name, part[4]) && get(j)) side = j;
                char ref[80];
                scpy(ref, part[1]); scat(ref, " "); scat(ref, part[2]); scat(ref, ":"); scat(ref, part[3]);
                int exact, v = parse_ref(bib[i], ref, &exact);
                if (v >= 0) { go_verse(v, 0); ok = 1; }
            }
    free(t);
    return ok;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    find_translations();
    if (!nbib) { print("bible: no Bibles in /bible (they are files like /bible/kjv.txt)\n"); return 1; }
    con_size(&cols, &rows);
    con_cursor(0);
    con_attr(0x07);
    con_clear();
    // A translation's name first chooses it: "bible asv john 3".
    char *w[20], a[400];
    scpy(a, args);
    int nw = split(a, w, 20), first = 0, want = -1;
    if (nw) for (int i = 0; i < nbib; i++) if (sieq(w[0], bib[i]->name)) { want = i; first = 1; }
    char rest[300] = "";
    for (int i = first; i < nw; i++) { if (rest[0]) scat(rest, " "); if (slen(rest) + slen(w[i]) < 290) scat(rest, w[i]); }
    if (want >= 0 || rest[0] || !load_place()) {
        cur = want >= 0 ? want : 0;
        if (!get(cur)) { con_clear(); con_cursor(1); print("bible: can't read /bible/%s.txt\n", bib[cur]->name); return 1; }
        go_chapter(0, 0);
        if (rest[0]) {
            int exact, v = parse_ref(bib[cur], rest, &exact);
            if (v >= 0) go_verse(v, exact);
            else search(rest);
        }
    }
    for (;;) {
        draw();
        int k = getkey();
        msg[0] = 0;
        Bible *B = bib[cur];
        if (k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c')) break;
        if (k == K_LEFT) { if (focus > 0) focus--; typed[0] = 0; }
        else if (k == K_RIGHT || k == '\t') { if (focus < L_TEXT) focus++; else if (k == '\t') focus = 0; typed[0] = 0; }
        else if (k == '\r' || k == '\n') focus = L_TEXT;
        else if (k == 'R') read_verses(1);  // (in BOOK, a small r is typing)
        else if (k == 'r' && focus != L_BOOK) read_verses(0);
        else if (focus < L_TEXT && (k == K_UP || k == K_DOWN)) step(focus, k == K_UP ? -1 : 1);
        else if (focus < L_TEXT && focus >= L_BOOK && (k == K_PGUP || k == K_PGDN)) step(focus, k == K_PGUP ? -10 : 10);
        else if (focus < L_TEXT && (k == K_HOME || k == K_END)) step(focus, k == K_HOME ? -9999 : 9999);
        else if (k == K_DOWN) { if (top < max_top()) top++; else if (chap + 1 < B->nc) go_chapter(chap + 1, 0); }
        else if (k == K_UP) { if (top > 0) top--; else if (chap > 0) go_chapter(chap - 1, 1); }
        else if (k == K_PGDN || k == ' ') {
            if (top < max_top()) { top += text_rows() - 2; if (top > max_top()) top = max_top(); }
            else if (chap + 1 < B->nc) { mark = -1; go_chapter(chap + 1, 0); }
        }
        else if (k == K_PGUP) {
            if (top > 0) { top -= text_rows() - 2; if (top < 0) top = 0; }
            else if (chap > 0) { mark = -1; go_chapter(chap - 1, 1); }
        }
        else if (k == K_HOME) top = 0;
        else if (k == K_END) top = max_top();
        else if (focus >= L_BOOK && focus <= L_VERSE &&
                 ((k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z') || (k >= '0' && k <= '9') || (k == ' ' && typed[0])))
            type_key(k);
        else if (k == 'n' || k == 'N') { if (chap + 1 < B->nc) { mark = -1; go_chapter(chap + 1, 0); } }
        else if (k == 'p' || k == 'P') { if (chap > 0) { mark = -1; go_chapter(chap - 1, 0); } }
        else if (k == 'g' || k == 'G') {
            char buf[60];
            if (ask(" Go to (like john 3:16, gen 1, 1 cor 13): ", buf, 59)) {
                int exact, v = parse_ref(B, buf, &exact);
                if (v >= 0) go_verse(v, exact);
                else { char u[12]; upper_copy(u, B->name); scpy(msg, "No book called that in the "); scat(msg, u); }
            }
        }
        else if (k == 'f' || k == 'F' || k == '/') {
            char buf[60];
            if (ask(" Find verses with the words: ", buf, 59)) search(buf);
        }
        else layout();                      // any other key: redraw (the screen may have changed)
    }
    save_place();
    con_attr(0x07);
    con_clear();
    con_cursor(1);
    for (int t = 0; t < nbib; t++) free_bible(bib[t]);
    return 0;
}
