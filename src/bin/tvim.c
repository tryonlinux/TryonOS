// tvim: a vi-style editor for TryonOS, written from scratch (no code from vi, Vim or Neovim).
//
// Normal, insert, replace and visual (char, line, block) modes; counts; motions (hjkl w b e W B
// E 0 ^ $ gg G f t F T ; , % { } H M L n N * #, marks); operators (d c y > < g~ gu gU) with
// motions and text objects (iw aw iW aW i" a" i' a' i( a( i{ a{ i[ a[ i< a< ip ap); x X s S C
// D Y p P J gJ r R ~ o O a A i I; undo and redo; . repeat; registers "a-"z ("A-"Z append);
// macros q/@; search / ? with a small regex (. * \+ \? [] ^ $ \< \> \d \w \s); : commands with
// ranges (:w :q :wq :x :e :r :s :d :y :> :< :g :v :set :noh :!prog :run :N); colours for C
// and BASIC. One file, one window: no splits, buffers, vimscript or plugins. Dictation: F4, or
// Ctrl+G in insert mode, or :dictate: say it and it's typed in (src/dictate.c).
#include "../lib.h"
#include "../dictate.h"
#include "../spell.h"
#include "../readaloud.h"

ABOUT("[file]", "a vi-style editor: modes, operators, counts, undo, registers, macros, search, :s")

enum { MAXW = 400, MAXH = 200, NUNDO = 200, KEYS = 8192 };
#define ESC K_ESC

typedef struct { char *s; int n, cap; } Line;
typedef struct { int r, c; } Pos;

static Line *L;                             // the text, one line each (no '\n' stored)
static int nl, lcap;
static int cy, cx, want;                    // the cursor; want: the column j/k aim for
static int top, left;                       // the first row and column on screen
static int W, H;
static char fname[300], msg[400];
static int msg_err, quit_now, mode = 'n';   // n i R v V ^V(22) : /
static Pos vstart;                          // where visual mode started

// LazyVim's settings: numbers, ignorecase + smartcase, 2-wide indents of spaces, list (tabs and
// trailing spaces shown)
static int o_nu = 1, o_ic = 1, o_scs = 1, o_ts = 2, o_et = 1, o_ai = 1, o_hls = 1, o_syn = 1, o_list = 1;
static int lang;                            // 0 plain, 1 C, 2 BASIC, 3 Lua
static int nohl;                            // :noh: search matches not lit until the next search

// ================================================================ small things
static int is_digit(int c) { return c >= '0' && c <= '9'; }
static int is_space(int c) { return c == ' ' || c == '\t'; }
static int is_word(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '_'; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int mini(int a, int b) { return a < b ? a : b; }
static int maxi(int a, int b) { return a > b ? a : b; }

static void put_int(char **o, long v) {
    char r[24]; int k = 0;
    if (v < 0) { *(*o)++ = '-'; v = -v; }
    do { r[k++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (k) *(*o)++ = r[--k];
}
// sf(buf, "%s has %d lines", name, n)
static char *sf(char *out, const char *f, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, f);
    char *o = out;
    for (; *f; f++) {
        if (*f != '%') { *o++ = *f; continue; }
        f++;
        if (*f == 'd') put_int(&o, __builtin_va_arg(ap, int));
        else if (*f == 's') { const char *s = __builtin_va_arg(ap, const char *); while (*s) *o++ = *s++; }
        else if (*f == 'c') *o++ = (char)__builtin_va_arg(ap, int);
        else *o++ = *f;
    }
    *o = 0;
    __builtin_va_end(ap);
    return out;
}
static u64 msg_t;                                           // when the notice was set (they go after 3 s)
static void say(const char *s) { scpy(msg, s); msg_err = 0; msg_t = time_us(); }
static void err(const char *s) { scpy(msg, s); msg_err = 1; msg_t = time_us(); }

// ================================================================ lines
static void lreserve(Line *l, int n) {
    if (n + 1 <= l->cap) return;
    int c = l->cap ? l->cap : 16;
    while (c < n + 1) c *= 2;
    char *p = malloc((UINTN)c);
    if (l->n) memcpy(p, l->s, (UINTN)l->n);
    if (l->s) free(l->s);
    l->s = p; l->cap = c;
}
static void lappend(Line *l, const char *s, int n) { if (n <= 0) return; lreserve(l, l->n + n); memcpy(l->s + l->n, s, (UINTN)n); l->n += n; }
static void lines_open(int at, int k) {                     // k empty lines before line `at`
    if (nl + k > lcap) {
        int c = lcap ? lcap : 256;
        while (c < nl + k) c *= 2;
        Line *p = malloc((UINTN)c * sizeof(Line));
        if (nl) memcpy(p, L, (UINTN)nl * sizeof(Line));
        if (L) free(L);
        L = p; lcap = c;
    }
    memmove(&L[at + k], &L[at], (UINTN)(nl - at) * sizeof(Line));
    for (int i = 0; i < k; i++) L[at + i] = (Line){ 0, 0, 0 };
    nl += k;
}
static void lines_close(int a, int b) {                     // removes lines [a, b)
    for (int i = a; i < b; i++) if (L[i].s) free(L[i].s);
    memmove(&L[a], &L[b], (UINTN)(nl - b) * sizeof(Line));
    nl -= b - a;
    if (!nl) lines_open(0, 1);
}
static int len(int r) { return L[r].n; }
static int ch(int r, int c) { return c < L[r].n ? (u8)L[r].s[c] : '\n'; }

// The whole text, lines joined with '\n' (malloc'd).
static char *join_lines(int a, int b, int trailing, int *n) {
    int t = 0;
    for (int r = a; r <= b; r++) t += L[r].n + 1;
    char *s = malloc((UINTN)t + 1), *o = s;
    for (int r = a; r <= b; r++) {
        memcpy(o, L[r].s, (UINTN)L[r].n); o += L[r].n;
        if (r < b || trailing) *o++ = '\n';
    }
    *n = (int)(o - s);
    return s;
}
static void buffer_from(const char *s, int n) {             // n '\n's make n + 1 lines
    for (int i = 0; i < nl; i++) if (L[i].s) free(L[i].s);
    nl = 0;
    int lines = 1;
    for (int i = 0; i < n; i++) if (s[i] == '\n') lines++;
    lines_open(0, lines);
    int r = 0, a = 0;
    for (int i = 0; i <= n; i++)
        if (i == n || s[i] == '\n') { int e = i; if (e > a && s[e - 1] == '\r') e--; lappend(&L[r++], s + a, e - a); a = i + 1; }
}

// ================================================================ undo
typedef struct { char *s; int n, cy, cx; } Snap;
static Snap und[NUNDO], red[NUNDO];
static int nund, nred, snapped, clean_at, changes;
static int dirty(void) { return nund != clean_at; }
static void snap_take(Snap *s) { s->s = join_lines(0, nl - 1, 0, &s->n); s->cy = cy; s->cx = cx; }
static void will_change(void) {
    changes++;
    if (snapped) return;
    snapped = 1;
    for (int i = 0; i < nred; i++) free(red[i].s);
    nred = 0;
    if (clean_at > nund) clean_at = -1;
    if (nund == NUNDO) {
        free(und[0].s);
        memmove(und, und + 1, sizeof(Snap) * (NUNDO - 1));
        nund--;
        clean_at = clean_at > 0 ? clean_at - 1 : -1;
    }
    snap_take(&und[nund++]);
}
static void clamp(int ins);
static void undo_redo(int redo) {
    Snap *from = redo ? red : und, *to = redo ? und : red;
    int *nf = redo ? &nred : &nund, *nt = redo ? &nund : &nred;
    if (!*nf) { say(redo ? "Already at newest change" : "Already at oldest change"); return; }
    if (*nt == NUNDO) { free(to[0].s); memmove(to, to + 1, sizeof(Snap) * (NUNDO - 1)); (*nt)--; }
    Snap now;
    snap_take(&now);
    Snap *s = &from[--*nf];
    buffer_from(s->s, s->n);
    cy = s->cy; cx = s->cx;
    free(s->s);
    if (redo) { now.cy = cy; now.cx = cx; }
    to[(*nt)++] = now;
    clamp(0);
    say(redo ? "Redone" : "Undone");
}

// ================================================================ the cursor
static int vcol(int r, int c) {                             // the screen column of byte c (tabs)
    int v = 0;
    for (int i = 0; i < c && i < L[r].n; i++) v += L[r].s[i] == '\t' ? o_ts - v % o_ts : 1;
    return v;
}
static int col_at(int r, int v, int ins) {                  // the byte at screen column v
    int x = 0, i = 0, n = L[r].n;
    while (i < n) {
        int w = L[r].s[i] == '\t' ? o_ts - x % o_ts : 1;
        if (x + w > v) break;
        x += w; i++;
    }
    if (!ins && i >= n && n) i = n - 1;
    return i;
}
static void clamp(int ins) {
    if (cy >= nl) cy = nl - 1;
    if (cy < 0) cy = 0;
    int mx = ins ? len(cy) : (len(cy) ? len(cy) - 1 : 0);
    if (cx > mx) cx = mx;
    if (cx < 0) cx = 0;
}
static int first_nb(int r) {
    int i = 0;
    while (i < L[r].n && is_space(L[r].s[i])) i++;
    if (i >= L[r].n) i = L[r].n ? L[r].n - 1 : 0;
    return i;
}
static int indent_len(int r) { int i = 0; while (i < L[r].n && is_space(L[r].s[i])) i++; return i; }
static int pos_lt(Pos a, Pos b) { return a.r < b.r || (a.r == b.r && a.c < b.c); }
static void set_want(void) { want = vcol(cy, cx); }

// ================================================================ editing
static Pos ins_text(Pos at, const char *s, int n) {         // returns where the inserted text ends
    will_change();
    int tn = L[at.r].n - at.c;
    char *tail = 0;
    if (tn > 0) { tail = malloc((UINTN)tn); memcpy(tail, L[at.r].s + at.c, (UINTN)tn); }
    L[at.r].n = at.c;
    int r = at.r, i = 0;
    while (i < n) {
        int j = i;
        while (j < n && s[j] != '\n') j++;
        lappend(&L[r], s + i, j - i);
        if (j < n) { lines_open(r + 1, 1); r++; i = j + 1; } else i = j;
    }
    Pos e = { r, L[r].n };
    if (tail) { lappend(&L[r], tail, tn); free(tail); }
    return e;
}
static char *get_text(Pos a, Pos b, int *n) {               // [a, b)
    if (a.r == b.r) {
        *n = b.c - a.c;
        char *s = malloc((UINTN)*n + 1);
        memcpy(s, L[a.r].s + a.c, (UINTN)*n);
        return s;
    }
    int t = L[a.r].n - a.c + 1;
    for (int r = a.r + 1; r < b.r; r++) t += L[r].n + 1;
    t += b.c;
    char *s = malloc((UINTN)t + 1), *o = s;
    memcpy(o, L[a.r].s + a.c, (UINTN)(L[a.r].n - a.c)); o += L[a.r].n - a.c; *o++ = '\n';
    for (int r = a.r + 1; r < b.r; r++) { memcpy(o, L[r].s, (UINTN)L[r].n); o += L[r].n; *o++ = '\n'; }
    memcpy(o, L[b.r].s, (UINTN)b.c); o += b.c;
    *n = (int)(o - s);
    return s;
}
static void del_text(Pos a, Pos b) {
    if (!pos_lt(a, b)) return;
    will_change();
    if (a.r == b.r) {
        Line *l = &L[a.r];
        memmove(l->s + a.c, l->s + b.c, (UINTN)(l->n - b.c));
        l->n -= b.c - a.c;
        return;
    }
    L[a.r].n = a.c;
    lappend(&L[a.r], L[b.r].s + b.c, L[b.r].n - b.c);
    lines_close(a.r + 1, b.r + 1);
}
static void del_lines(int a, int b) { will_change(); lines_close(a, b + 1); }

// ================================================================ registers
typedef struct { char *s; int n, type; } Reg;              // type 0 characters, 1 lines, 2 a block
static Reg R[28];                                           // 0 unnamed, 1-26 a-z, 27 "0 (the last yank)
static int ridx(int c) {
    if (c >= 'a' && c <= 'z') return c - 'a' + 1;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 1;
    if (c == '0') return 27;
    return 0;
}
static void reg_put(int i, const char *s, int n, int type, int append) {
    Reg *g = &R[i];
    if (append && g->s) {
        int lw = g->type == 1 || type == 1, extra = lw && g->type != 1;
        char *p = malloc((UINTN)(g->n + n + 2));
        memcpy(p, g->s, (UINTN)g->n);
        int m = g->n;
        if (extra) p[m++] = '\n';
        memcpy(p + m, s, (UINTN)n); m += n;
        if (lw && (m == 0 || p[m - 1] != '\n')) p[m++] = '\n';
        free(g->s);
        g->s = p; g->n = m; g->type = lw ? 1 : g->type;
        return;
    }
    if (g->s) free(g->s);
    g->s = malloc((UINTN)n + 1);
    memcpy(g->s, s, (UINTN)n);
    g->n = n; g->type = type;
}
static void reg_store(int name, const char *s, int n, int type, int yank) {
    int i = ridx(name);
    reg_put(i, s, n, type, name >= 'A' && name <= 'Z');
    if (i) reg_put(0, R[i].s, R[i].n, R[i].type, 0);
    else if (yank) reg_put(27, s, n, type, 0);
}

// ================================================================ keys: typed, replayed (. and @), recorded (q)
static int queue[KEYS], qn;                                 // keys to replay, next first
static int dotk[KEYS], dotn, cmdk[KEYS], cmdn;
static int *mac[27], macn[27], recording, last_mac;
static int recbuf[KEYS], recn;
static int in_norm;                                         // running :normal: out of keys means Esc
static void render(void);
static void push_keys(const int *k, int n) {                // in front of whatever's queued
    if (qn + n > KEYS) return;
    memmove(queue + n, queue, sizeof(int) * (UINTN)qn);
    memcpy(queue, k, sizeof(int) * (UINTN)n);
    qn += n;
}
// Waits up to ms (-1: for ever) for a key; meanwhile notices fade and the clock moves on.
static void redraw_all(void);
static void render(void);
static int read_key(int ms) {
    u64 t0 = time_us(), last_check = 0;
    int minute = -1;
    for (;;) {
        int k = pollkey();
        if (k == K_RESIZE) { redraw_all(); render(); continue; }   // (its pane changed size: src/tasks.c)
        if (k >= 0) return k;
        u64 now = time_us();
        if (ms >= 0 && now - t0 >= (u64)ms * 1000) return -1;
        int again = 0;
        if (msg[0] && now - msg_t > 3000000) { msg[0] = 0; again = 1; }
        if (now - last_check > 1000000) {
            EFI_TIME t;
            last_check = now;
            if (get_time(&t)) { if (minute >= 0 && t.Minute != minute) again = 1; minute = t.Minute; }
        }
        if (again) render();
        sleep_ms(10);
    }
}
static int next_key_ms(int ms) {                            // -1 if nothing came in time
    int k;
    if (qn) { k = queue[0]; memmove(queue, queue + 1, sizeof(int) * (UINTN)--qn); }
    else if (in_norm) k = ESC;
    else {
        render();
        k = read_key(ms);
        if (k < 0) return -1;
        if (k == 27 || k == CTRL('[')) k = ESC;
        if (k == 127) k = '\b';
        if (recording && recn < KEYS) recbuf[recn++] = k;
    }
    if (cmdn < KEYS) cmdk[cmdn++] = k;
    return k;
}
static int next_key(void) { return next_key_ms(-1); }

// ================================================================ a small regex
// . any character, [abc] [^a-z] sets, \d \w \s \D \W \S classes, \< \> word edges, ^ and $
// at the ends, and * \+ \? \= after any of those (as many as fit, fewest that work).
static int re_ic;
static int atom_len(const char *re) {
    if (re[0] == '\\' && re[1]) return 2;
    if (re[0] == '[') {
        int j = 1;
        if (re[j] == '^') j++;
        if (re[j] == ']') j++;
        while (re[j] && re[j] != ']') { if (re[j] == '\\' && re[j + 1]) j++; j++; }
        return re[j] ? j + 1 : j;
    }
    return 1;
}
static int eq(int a, int b) { return re_ic ? lower(a) == lower(b) : a == b; }
static int atom_ok(const char *re, int alen, int c) {
    if (re[0] == '.' && alen == 1) return 1;
    if (re[0] == '\\') {
        switch (re[1]) {
        case 'd': return is_digit(c);
        case 'D': return !is_digit(c);
        case 'w': return is_word(c);
        case 'W': return !is_word(c);
        case 's': return is_space(c);
        case 'S': return !is_space(c);
        case 't': return c == '\t';
        default: return eq(c, re[1]);
        }
    }
    if (re[0] == '[') {
        int j = 1, neg = 0, hit = 0;
        if (re[j] == '^') { neg = 1; j++; }
        int first = 1;
        while (j < alen - 1 && (first || re[j] != ']')) {
            first = 0;
            int a = re[j];
            if (a == '\\' && j + 1 < alen - 1) { a = re[++j]; if (a == 't') a = '\t'; }
            if (re[j + 1] == '-' && j + 2 < alen - 1 && re[j + 2] != ']') {
                int b = re[j + 2];
                if (c >= a && c <= b) hit = 1;
                if (re_ic && ((lower(c) >= a && lower(c) <= b) || (up(c) >= a && up(c) <= b))) hit = 1;
                j += 3;
            } else { if (eq(c, a)) hit = 1; j++; }
        }
        return hit != neg;
    }
    return eq(c, re[0]);
}
static int quant(const char *re, int *kind) {               // the quantifier after an atom: its length
    if (re[0] == '*') { *kind = '*'; return 1; }
    if (re[0] == '\\' && re[1] == '+') { *kind = '+'; return 2; }
    if (re[0] == '\\' && (re[1] == '?' || re[1] == '=')) { *kind = '?'; return 2; }
    *kind = 0;
    return 0;
}
static int match_here(const char *re, const char *s, int i, int n) {      // where the match ends, or -1
    if (!*re) return i;
    if (re[0] == '$' && !re[1]) return i == n ? i : -1;
    if (re[0] == '\\' && re[1] == '<') return (i < n && is_word(s[i]) && (i == 0 || !is_word(s[i - 1]))) ? match_here(re + 2, s, i, n) : -1;
    if (re[0] == '\\' && re[1] == '>') return (i > 0 && is_word(s[i - 1]) && (i == n || !is_word(s[i]))) ? match_here(re + 2, s, i, n) : -1;
    int alen = atom_len(re), kind, ql = quant(re + alen, &kind);
    if (kind) {
        int most = 0;
        while (i + most < n && atom_ok(re, alen, (u8)s[i + most]) && (kind != '?' || most < 1)) most++;
        for (int k = most; k >= (kind == '+'); k--) {
            int r = match_here(re + alen + ql, s, i + k, n);
            if (r >= 0) return r;
        }
        return -1;
    }
    if (i < n && atom_ok(re, alen, (u8)s[i])) return match_here(re + alen, s, i + 1, n);
    return -1;
}
// The first match in s[from..n): its start (and *end), or -1.
static int re_find(const char *re, const char *s, int n, int from, int *end) {
    if (re[0] == '^') {
        if (from > 0) return -1;
        int e = match_here(re + 1, s, 0, n);
        if (e >= 0) { *end = e; return 0; }
        return -1;
    }
    for (int i = from; i <= n; i++) {
        int e = match_here(re, s, i, n);
        if (e >= 0) { *end = e; return i; }
    }
    return -1;
}
static void set_case(const char *pat) {
    re_ic = o_ic;
    if (o_ic && o_scs) for (const char *p = pat; *p; p++) if (*p >= 'A' && *p <= 'Z' && (p == pat || p[-1] != '\\')) re_ic = 0;
}

// ================================================================ search
static char last_pat[200];
static int last_dir = 1;
static int search(const char *pat, int dir, Pos from, Pos *at, int quiet) {
    if (!pat[0]) { err("E35: No previous regular expression"); return 0; }
    set_case(pat);
    int end;
    for (int k = 0; k <= nl; k++) {
        int r = dir > 0 ? (from.r + k) % nl : ((from.r - k) % nl + nl) % nl;
        const char *s = L[r].s ? L[r].s : "";
        if (dir > 0) {
            int start = k == 0 ? from.c + 1 : 0;
            if (k == nl) start = 0;
            if (start > L[r].n) continue;
            int m = re_find(pat, s, L[r].n, start, &end);
            if (k == nl && m > from.c) m = -1;
            if (m >= 0) {
                if (!quiet && r < from.r) say("search hit BOTTOM, continuing at TOP");
                at->r = r; at->c = m;
                return 1;
            }
        } else {
            int best = -1, limit = k == 0 ? from.c : L[r].n + 1;
            for (int m = re_find(pat, s, L[r].n, 0, &end); m >= 0 && m < limit; m = re_find(pat, s, L[r].n, m + 1, &end)) best = m;
            if (best >= 0) {
                if (!quiet && r > from.r) say("search hit TOP, continuing at BOTTOM");
                at->r = r; at->c = best;
                return 1;
            }
        }
    }
    if (!quiet) { char t[260]; err(sf(t, "E486: Pattern not found: %s", pat)); }
    return 0;
}

// ================================================================ marks and jumps
static int mark_set[28];
static Pos marks[28];                                        // a-z, then ' (the last jump), then < and >
static Pos vis_a, vis_b; static int vis_set;
static void jumped_from(Pos p) { marks[26] = p; mark_set[26] = 1; }

// ================================================================ motions
static int word_cls(int c, int big) { if (c == '\n' || is_space(c)) return 0; if (big) return 1; return is_word(c) ? 1 : 2; }
static int adv(Pos *p) { if (p->c < len(p->r)) { p->c++; return 1; } if (p->r + 1 < nl) { p->r++; p->c = 0; return 1; } return 0; }
static int back(Pos *p) { if (p->c > 0) { p->c--; return 1; } if (p->r > 0) { p->r--; p->c = len(p->r); return 1; } return 0; }
static int find_last_cmd, find_last_ch;                      // for ; and ,

static int find_char(int cmd, int c, int count, Pos *p) {   // f t F T on the cursor's line
    int x = p->c, n = len(p->r);
    const char *s = L[p->r].s;
    for (int k = 0; k < count; k++) {
        int y = x;
        if (cmd == 'f' || cmd == 't') {
            y++;
            if (cmd == 't' && k == 0 && y < n && s[y] == c) y++;
            while (y < n && s[y] != c) y++;
            if (y >= n) return 0;
        } else {
            y--;
            if (cmd == 'T' && k == 0 && y >= 0 && s[y] == c) y--;
            while (y >= 0 && s[y] != c) y--;
            if (y < 0) return 0;
        }
        x = y;
    }
    if (cmd == 't') x--;
    if (cmd == 'T') x++;
    p->c = x;
    return 1;
}
static int match_bracket(Pos *p) {                          // % : from the first bracket on or after the cursor
    static const char *pairs = "(){}[]";
    int c = p->c, n = len(p->r);
    while (c < n) { const char *q = pairs; while (*q && *q != L[p->r].s[c]) q++; if (*q) break; c++; }
    if (c >= n) return 0;
    int b = L[p->r].s[c], i = 0;
    while (pairs[i] != b) i++;
    int open = pairs[i & ~1], close = pairs[i | 1], dir = (i & 1) ? -1 : 1, depth = 0;
    Pos q = { p->r, c };
    for (;;) {
        int x = ch(q.r, q.c);
        if (x == open) depth += dir;
        if (x == close) depth -= dir;
        if (depth == 0) { *p = q; return 1; }
        if (dir > 0 ? !adv(&q) : !back(&q)) return 0;
    }
}
static int blank_line(int r) { return indent_len(r) == len(r); }

// Moves *p by motion k (reading more keys if it needs them). lw: the motion is linewise;
// incl: it includes its last character. Returns 0 if k isn't a motion or it can't move.
static int motion(int k, int count, int has_count, Pos *p, int *lw, int *incl) {
    Pos q = { cy, cx };
    *lw = 0; *incl = 0;
    int text_rows = H - 1;
    switch (k) {
    case 'h': case K_LEFT: case '\b':
        if (q.c == 0) return 0;
        q.c = maxi(0, q.c - count); break;
    case 'l': case K_RIGHT: case ' ':
        if (q.c >= len(q.r) - 1 && len(q.r) <= q.c + 1 && 0) return 0;
        q.c = mini(len(q.r), q.c + count); break;
    case 'j': case K_DOWN: case CTRL('n'):
        if (q.r + 1 >= nl) return 0;
        q.r = mini(nl - 1, q.r + count); q.c = col_at(q.r, want, 0); *lw = 1; break;
    case 'k': case K_UP: case CTRL('p'):
        if (q.r == 0) return 0;
        q.r = maxi(0, q.r - count); q.c = col_at(q.r, want, 0); *lw = 1; break;
    case '+': case '\r': case '\n':
        if (q.r + 1 >= nl) return 0;
        q.r = mini(nl - 1, q.r + count); q.c = first_nb(q.r); *lw = 1; break;
    case '-':
        if (q.r == 0) return 0;
        q.r = maxi(0, q.r - count); q.c = first_nb(q.r); *lw = 1; break;
    case '0': case K_HOME: q.c = 0; break;
    case '^': q.c = first_nb(q.r); break;
    case '$': case K_END:
        q.r = mini(nl - 1, q.r + count - 1); q.c = len(q.r) ? len(q.r) - 1 : 0; *incl = 1; want = 1 << 30; break;
    case '|': q.c = col_at(q.r, count - 1, 0); break;
    case 'G':
        jumped_from(q);
        q.r = has_count ? mini(nl, count) - 1 : nl - 1; q.c = first_nb(q.r); *lw = 1; break;
    case 'g': {
        int k2 = next_key();
        if (k2 == 'g') { jumped_from(q); q.r = has_count ? mini(nl, count) - 1 : 0; q.c = first_nb(q.r); *lw = 1; break; }
        if (k2 == '_') { q.r = mini(nl - 1, q.r + count - 1); q.c = len(q.r); while (q.c > 0 && is_space(L[q.r].s[q.c - 1])) q.c--; if (q.c) q.c--; *incl = 1; break; }
        if (k2 == 'e' || k2 == 'E') {                          // the end of the previous word
            for (int n = 0; n < count; n++) {
                int big = k2 == 'E', c0 = word_cls(ch(q.r, q.c), big);
                while (word_cls(ch(q.r, q.c), big) == c0 && c0 && back(&q)) {}
                while (!word_cls(ch(q.r, q.c), big) && back(&q)) {}
            }
            *incl = 1; break;
        }
        return 0;
    }
    case 'w': case 'W': {
        int big = k == 'W';
        for (int n = 0; n < count; n++) {
            int c0 = word_cls(ch(q.r, q.c), big), r0 = q.r;
            if (c0) while (q.c < len(q.r) && word_cls(ch(q.r, q.c), big) == c0) q.c++;
            for (;;) {
                int c = ch(q.r, q.c);
                if (c == '\n') { if (q.r + 1 >= nl) break; q.r++; q.c = 0; if (!len(q.r)) break; continue; }
                if (is_space(c)) { q.c++; continue; }
                break;
            }
            if (q.r == nl - 1 && q.c >= len(q.r) && n == count - 1 && r0 == q.r) { q.c = len(q.r); }
        }
        break;
    }
    case 'e': case 'E': {
        int big = k == 'E';
        for (int n = 0; n < count; n++) {
            if (!adv(&q)) break;
            while (!word_cls(ch(q.r, q.c), big)) if (!adv(&q)) break;
            int c0 = word_cls(ch(q.r, q.c), big);
            while (q.c + 1 < len(q.r) && word_cls(ch(q.r, q.c + 1), big) == c0) q.c++;
        }
        *incl = 1; break;
    }
    case 'b': case 'B': {
        int big = k == 'B';
        for (int n = 0; n < count; n++) {
            if (!back(&q)) break;
            while (!word_cls(ch(q.r, q.c), big)) { if (q.c == 0 && !len(q.r)) break; if (!back(&q)) break; }
            int c0 = word_cls(ch(q.r, q.c), big);
            while (q.c > 0 && word_cls(ch(q.r, q.c - 1), big) == c0) q.c--;
        }
        break;
    }
    case 'f': case 't': case 'F': case 'T': {
        int c = next_key();
        if (c == ESC) return 0;
        find_last_cmd = k; find_last_ch = c;
        if (!find_char(k, c, count, &q)) return 0;
        *incl = k == 'f' || k == 't';
        break;
    }
    case ';': case ',': {
        if (!find_last_cmd) return 0;
        int cmd = find_last_cmd;
        if (k == ',') cmd = cmd == 'f' ? 'F' : cmd == 'F' ? 'f' : cmd == 't' ? 'T' : 't';
        if (!find_char(cmd, find_last_ch, count, &q)) return 0;
        *incl = cmd == 'f' || cmd == 't';
        break;
    }
    case '%':
        if (has_count) { jumped_from(q); q.r = mini(nl - 1, (count * nl + 99) / 100 - 1); q.c = first_nb(q.r); *lw = 1; break; }
        jumped_from(q);
        if (!match_bracket(&q)) return 0;
        *incl = 1; break;
    case '}': case '{': {
        int d = k == '}' ? 1 : -1;
        for (int n = 0; n < count; n++) {
            int r = q.r;
            while (r + d >= 0 && r + d < nl && blank_line(r)) r += d;
            while (r + d >= 0 && r + d < nl && !blank_line(r)) r += d;
            q.r = r;
        }
        q.c = (d > 0 && !blank_line(q.r)) ? len(q.r) : 0;
        break;
    }
    case 'H': q.r = mini(nl - 1, top + count - 1); q.c = first_nb(q.r); *lw = 1; break;
    case 'M': q.r = mini(nl - 1, top + (mini(nl - top, text_rows) - 1) / 2); q.c = first_nb(q.r); *lw = 1; break;
    case 'L': q.r = maxi(top, mini(nl - 1, top + text_rows - count)); q.c = first_nb(q.r); *lw = 1; break;
    case 'n': case 'N': {
        int d = k == 'n' ? last_dir : -last_dir;
        jumped_from(q);
        nohl = 0;
        for (int n = 0; n < count; n++) if (!search(last_pat, d, q, &q, 0)) return 0;
        break;
    }
    case '*': case '#': {
        int c = q.c, n = len(q.r);
        while (c < n && !is_word(L[q.r].s[c])) c++;
        if (c >= n) { err("E348: No string under cursor"); return 0; }
        int a = c; while (a > 0 && is_word(L[q.r].s[a - 1])) a--;
        int b = c; while (b < n && is_word(L[q.r].s[b])) b++;
        char t[200];
        int m = mini(b - a, 150);
        scpy(t, "\\<"); memcpy(t + 2, L[q.r].s + a, (UINTN)m); t[2 + m] = 0; scat(t, "\\>");
        scpy(last_pat, t);
        last_dir = k == '*' ? 1 : -1;
        nohl = 0;
        jumped_from(q);
        q.c = a;
        for (int i = 0; i < count; i++) if (!search(last_pat, last_dir, q, &q, 0)) return 0;
        break;
    }
    case '\'': case '`': {
        int m = next_key(), i = m >= 'a' && m <= 'z' ? m - 'a' : (m == '\'' || m == '`') ? 26 : m == '<' ? -2 : m == '>' ? -3 : -1;
        Pos t;
        if (i == -2 || i == -3) { if (!vis_set) return 0; t = i == -2 ? vis_a : vis_b; }
        else if (i < 0 || !mark_set[i]) { err("E20: Mark not set"); return 0; }
        else t = marks[i];
        jumped_from(q);
        q = t;
        if (q.r >= nl) q.r = nl - 1;
        if (k == '\'') { q.c = first_nb(q.r); *lw = 1; }
        break;
    }
    default: return 0;
    }
    *p = q;
    return 1;
}

// ================================================================ text objects
static int find_quote(int qch, int inner, Pos *a, Pos *b) {
    const char *s = L[cy].s;
    int n = len(cy), c = cx, qs[200], m = 0;
    for (int i = 0; i < n && m < 200; i++) if (s[i] == qch && (i == 0 || s[i - 1] != '\\')) qs[m++] = i;
    for (int i = 0; i + 1 < m; i += 2)
        if ((c >= qs[i] && c <= qs[i + 1]) || c < qs[i]) {
            int x = qs[i], y = qs[i + 1];
            if (inner) { a->c = x + 1; b->c = y; }
            else { a->c = x; b->c = y + 1; while (b->c < n && is_space(s[b->c])) b->c++; }
            a->r = b->r = cy;
            return 1;
        }
    return 0;
}
static int find_block(int open, int close, int inner, int count, Pos *a, Pos *b) {
    Pos q = { cy, cx };
    if (ch(q.r, q.c) == close) back(&q);                    // on the closing bracket: still inside
    for (int n = 0; n < count; n++) {
        int depth = 0;
        for (;;) {
            int x = ch(q.r, q.c);
            if (x == close && !(n == 0 && q.r == cy && q.c == cx)) depth++;
            if (x == open) { if (depth == 0) break; depth--; }
            if (!back(&q)) return 0;
        }
        if (n + 1 < count && !back(&q)) return 0;
    }
    Pos o = q, e = q;
    int depth = 0;
    for (;;) {
        if (!adv(&e)) return 0;
        int x = ch(e.r, e.c);
        if (x == open) depth++;
        if (x == close) { if (depth == 0) break; depth--; }
    }
    if (inner) {
        adv(&o);
        if (ch(o.r, o.c) == '\n' && o.r < e.r) { o.r++; o.c = 0; }       // a block on its own lines
        if (e.c == indent_len(e.r) && e.r > o.r) { e.r--; e.c = len(e.r); }
        *a = o; *b = e;
    } else { *a = o; *b = e; b->c++; }
    return 1;
}
// i/a + w W " ' ` ( ) b { } B [ ] < > p: the range [a, b) (lw for paragraphs).
static int textobj(int ia, int k, int count, Pos *a, Pos *b, int *lw) {
    int inner = ia == 'i';
    *lw = 0;
    a->r = b->r = cy;
    switch (k) {
    case 'w': case 'W': {
        int big = k == 'W', n = len(cy), x = cx, y;
        const char *s = L[cy].s;
        if (!n) { a->c = b->c = 0; return 1; }
        for (int i = 0; i < count; i++) {
            int c0 = is_space(s[x]) ? 0 : word_cls(s[x], big);
            int st = x; while (st > 0 && (is_space(s[st - 1]) ? 0 : word_cls(s[st - 1], big)) == c0 && (c0 || is_space(s[st - 1]))) st--;
            y = x; while (y < n && (is_space(s[y]) ? 0 : word_cls(s[y], big)) == c0 && (c0 || is_space(s[y]))) y++;
            if (i == 0) a->c = st;
            if (!inner && c0) {
                int z = y; while (z < n && is_space(s[z])) z++;
                if (z > y) y = z;
                else { while (a->c > 0 && is_space(s[a->c - 1])) a->c--; }
            }
            x = y < n ? y : n - 1;
            b->c = y;
            if (y >= n) break;
        }
        return 1;
    }
    case '"': case '\'': case '`': return find_quote(k, inner, a, b);
    case '(': case ')': case 'b': return find_block('(', ')', inner, count, a, b);
    case '{': case '}': case 'B': return find_block('{', '}', inner, count, a, b);
    case '[': case ']': return find_block('[', ']', inner, count, a, b);
    case '<': case '>': return find_block('<', '>', inner, count, a, b);
    case 'p': {
        int r1 = cy, r2 = cy, bl = blank_line(cy);
        while (r1 > 0 && blank_line(r1 - 1) == bl) r1--;
        while (r2 + 1 < nl && blank_line(r2 + 1) == bl) r2++;
        for (int i = 1; i < count && r2 + 1 < nl; i++) { int b2 = blank_line(r2 + 1); while (r2 + 1 < nl && blank_line(r2 + 1) == b2) r2++; }
        if (!inner) while (r2 + 1 < nl && blank_line(r2 + 1)) r2++;
        a->r = r1; a->c = 0; b->r = r2; b->c = 0; *lw = 1;
        return 1;
    }
    }
    return 0;
}

// ================================================================ insert mode
static char itext[4096];                                    // what was typed, for counts and block inserts
static int itn, itext_clean;
static void it_add(const char *s, int n) { if (itn + n < (int)sizeof itext) { memcpy(itext + itn, s, (UINTN)n); itn += n; } else itext_clean = 0; }
static void put_text_here(const char *s, int n) { Pos e = ins_text((Pos){ cy, cx }, s, n); cy = e.r; cx = e.c; }
static void do_ex(const char *line);

// Word completion as you type (blink.cmp's buffer words): words anywhere in the file with the
// typed letters in order, best first; the chosen one's rest shows after the cursor.
static char cmp_w[10][64], cmp_pre[64];
static int cmp_n, cmp_sel, cmp_col;
enum { NO_MATCH = -100000 };
static int fuzzy(const char *w, const char *pre, u8 *hit) {     // pre's letters in order in w: a score, or -1
    int score = 0, last = -1, i = 0, n = slen(w);
    for (const char *p = pre; *p; p++) {
        while (i < n && lower(w[i]) != lower(*p)) i++;
        if (i >= n) return NO_MATCH;
        if (hit) hit[i] = 1;
        score += last < 0 ? (i == 0 ? 30 : 0) : (i == last + 1 ? 10 : -2 * (i - last));
        last = i++;
    }
    return score - n;
}

static void cmp_update(void) {
    cmp_n = 0; cmp_sel = 0;
    int a = cx;
    while (a > 0 && is_word(L[cy].s[a - 1])) a--;
    int pl = cx - a;
    if (pl < 1 || pl > 60) return;
    memcpy(cmp_pre, L[cy].s + a, (UINTN)pl); cmp_pre[pl] = 0;
    cmp_col = a;
    int score[10];
    for (int r = 0; r < nl; r++) {
        const char *s = L[r].s;
        int n = len(r);
        for (int i = 0; i < n;) {
            if (!is_word(s[i])) { i++; continue; }
            int j = i;
            while (j < n && is_word(s[j])) j++;
            int wl = j - i;
            if ((r == cy && i == a) || wl < 2 || wl > 63 || (wl == pl && memeq(s + i, cmp_pre, (UINTN)pl))) { i = j; continue; }
            char w[64];
            memcpy(w, s + i, (UINTN)wl); w[wl] = 0;
            i = j;
            int sc = fuzzy(w, cmp_pre, 0), dup = 0;
            if (sc == NO_MATCH) continue;
            for (int k = 0; k < cmp_n; k++) if (seq(cmp_w[k], w)) dup = 1;
            if (dup) continue;
            int at_ = cmp_n < 10 ? cmp_n : 10;
            while (at_ > 0 && score[at_ - 1] < sc) at_--;
            if (at_ >= 10) continue;
            int last = cmp_n < 10 ? cmp_n : 9;
            for (int k = last; k > at_; k--) { scpy(cmp_w[k], cmp_w[k - 1]); score[k] = score[k - 1]; }
            scpy(cmp_w[at_], w); score[at_] = sc;
            if (cmp_n < 10) cmp_n++;
        }
    }
}
static void cmp_accept(void) {
    const char *w = cmp_w[cmp_sel];
    del_text((Pos){ cy, cmp_col }, (Pos){ cy, cx });
    cx = cmp_col;
    put_text_here(w, slen(w));
    itext_clean = 0;
    cmp_n = 0;
}

// Dictation: what's said goes in at the cursor (insert mode), or after it (normal mode, like a)
static void dictate_status(const char *s) { if (s[0]) say(s); else msg[0] = 0; render(); }
static void dictate_restore(void);                          // (after run_outside)
static void dictate_in(int insert) {
    char t[2048], b[2050];
    int n = dictate(t, sizeof t, dictate_status, dictate_restore), k = 0;
    if (n < 0) { err(t); return; }
    msg[0] = 0;
    if (!n) return;
    if (!insert && len(cy)) cx++;
    if (cx > 0 && !is_space(L[cy].s[cx - 1])) b[k++] = ' ';
    memcpy(b + k, t, (UINTN)n); k += n;
    put_text_here(b, k);
    if (insert) it_add(b, k);
    else if (cx > 0) cx--;
}
// Reading aloud from the cursor (F6, :say, Space r; src/readaloud.c): the cursor goes to each
// sentence as it's heard, and stays where it stopped. A place is counted across the lines,
// each with its '\n'; ch_at walks there from the line it was last on.
static int rd_r, rd_off;                                    // that line, and where it starts
static int ch_at(int i) {
    if (i < 0) return -1;
    if (i < rd_off) rd_r = rd_off = 0;
    while (rd_r < nl && i > rd_off + len(rd_r)) { rd_off += len(rd_r) + 1; rd_r++; }
    if (rd_r >= nl || (rd_r == nl - 1 && i == rd_off + len(rd_r))) return -1;   // (no '\n' after the last)
    return ch(rd_r, i - rd_off);
}
static int sentence_piece(int at, char *t, int max) { return read_sentence(ch_at, at, t, max); }
static void sentence_heard(int at) {
    ch_at(at);
    if (rd_r >= nl) { cy = nl - 1; cx = len(cy); } else { cy = rd_r; cx = at - rd_off; }
    clamp(0); set_want();
    render();
}
static void read_note(const char *s) { if (s[0]) say(s); else msg[0] = 0; render(); }
static void read_here(void) {
    static const READER reader = { sentence_piece, sentence_heard, read_note };
    int at = cx;
    for (int r = 0; r < cy; r++) at += len(r) + 1;
    rd_r = rd_off = 0;
    const char *why;
    if (!read_aloud(at, &reader, &why)) { err(why); return; }
    msg[0] = 0;
}
static void insert_mode(int count, int replace) {
    mode = replace ? 'R' : 'i';
    itn = 0; itext_clean = 1;
    char over[4096]; int on = 0;                             // replace mode: what each typed key covered (-1: nothing)
    int start_c = cx, start_r = cy, last = 0;
    cmp_n = 0;
    for (;;) {
        clamp(1);
        if (last) { if (is_word(last) || last == '\b') cmp_update(); else cmp_n = 0; }
        int k = next_key();
        last = k;
        if (cmp_n) {                                        // the menu: Ctrl+N/P or arrows choose, Enter takes
            if (k == CTRL('n') || k == K_DOWN) { cmp_sel = (cmp_sel + 1) % cmp_n; last = 0; continue; }
            if (k == CTRL('p') || k == K_UP) { cmp_sel = (cmp_sel + cmp_n - 1) % cmp_n; last = 0; continue; }
            if (k == CTRL('e')) { cmp_n = 0; last = 0; continue; }
            if (k == '\r' || k == '\n' || k == CTRL('y')) { cmp_accept(); last = 0; continue; }
        }
        if (k == ESC) break;
        if (k == CTRL('s')) { cmp_n = 0; do_ex("w"); continue; }
        if (k == CTRL('g') || k == K_F4) { cmp_n = 0; dictate_in(1); itext_clean = 0; continue; }
        if (k == K_INS) { mode = mode == 'i' ? 'R' : 'i'; continue; }
        if (k == '\r' || k == '\n') {
            char t[300]; int n = 0;
            t[n++] = '\n';
            if (o_ai) { int in = mini(indent_len(cy), mini(cx, 290)); memcpy(t + n, L[cy].s, (UINTN)in); n += in; }
            if (mode == 'R') { put_text_here(t, n); }
            else put_text_here(t, n);
            it_add("\n", 1);
            continue;
        }
        if (k == '\b') {
            if (mode == 'R') {
                if (on > 0 && cx > 0) { cx--; int o = over[--on]; if (o < 0) del_text((Pos){ cy, cx }, (Pos){ cy, cx + 1 }); else { will_change(); L[cy].s[cx] = (char)o; } }
                else if (cx > 0) cx--;
                continue;
            }
            if (cx > 0) {
                int n = 1;
                if (o_et && cx <= indent_len(cy) && cx % o_ts == 0 && cx >= o_ts) {
                    n = 0; while (n < o_ts && L[cy].s[cx - 1 - n] == ' ') n++;
                    if (!n) n = 1;
                }
                del_text((Pos){ cy, cx - n }, (Pos){ cy, cx }); cx -= n;
            } else if (cy > 0) { int c = len(cy - 1); del_text((Pos){ cy - 1, c }, (Pos){ cy, 0 }); cy--; cx = c; }
            itext_clean = 0;
            continue;
        }
        if (k == K_DEL) { if (cx < len(cy)) del_text((Pos){ cy, cx }, (Pos){ cy, cx + 1 }); else if (cy + 1 < nl) del_text((Pos){ cy, cx }, (Pos){ cy + 1, 0 }); itext_clean = 0; continue; }
        if (k == '\t') {
            if (o_et) { char sp[16]; int n = o_ts - vcol(cy, cx) % o_ts; memset(sp, ' ', (UINTN)n); put_text_here(sp, n); it_add(sp, n); }
            else { put_text_here("\t", 1); it_add("\t", 1); }
            continue;
        }
        if (k == CTRL('w')) {
            int c = cx;
            while (c > 0 && is_space(L[cy].s[c - 1])) c--;
            if (c > 0 && is_word(L[cy].s[c - 1])) while (c > 0 && is_word(L[cy].s[c - 1])) c--;
            else if (c > 0) while (c > 0 && !is_word(L[cy].s[c - 1]) && !is_space(L[cy].s[c - 1])) c--;
            del_text((Pos){ cy, c }, (Pos){ cy, cx }); cx = c; itext_clean = 0;
            continue;
        }
        if (k == CTRL('u')) { int c = indent_len(cy) < cx ? indent_len(cy) : 0; del_text((Pos){ cy, c }, (Pos){ cy, cx }); cx = c; itext_clean = 0; continue; }
        if (k == CTRL('r')) {
            int g = next_key(); Reg *r = &R[ridx(g)];
            if (r->s) { put_text_here(r->s, r->n); it_add(r->s, r->n); }
            continue;
        }
        if (k == CTRL('t') || k == CTRL('d')) {                // more or less indent
            int in = indent_len(cy), want_in = k == CTRL('t') ? (vcol(cy, in) / o_ts + 1) * o_ts : maxi(0, (vcol(cy, in) - 1) / o_ts * o_ts);
            char sp[256]; int n = 0;
            if (o_et) { n = mini(want_in, 255); memset(sp, ' ', (UINTN)n); }
            else { while (n < want_in / o_ts) sp[n++] = '\t'; }
            del_text((Pos){ cy, 0 }, (Pos){ cy, in });
            ins_text((Pos){ cy, 0 }, sp, n);
            cx = maxi(0, cx - in + n); itext_clean = 0;
            continue;
        }
        if (k == K_LEFT) { if (cx > 0) cx--; itext_clean = 0; continue; }
        if (k == K_RIGHT) { if (cx < len(cy)) cx++; itext_clean = 0; continue; }
        if (k == K_UP) { if (cy > 0) { cy--; cx = col_at(cy, vcol(cy + 1, cx), 1); } itext_clean = 0; continue; }
        if (k == K_DOWN) { if (cy + 1 < nl) { cy++; cx = col_at(cy, vcol(cy - 1, cx), 1); } itext_clean = 0; continue; }
        if (k == K_HOME) { cx = 0; continue; }
        if (k == K_END) { cx = len(cy); continue; }
        if (k == K_PGUP) { cy = maxi(0, cy - (H - 3)); itext_clean = 0; continue; }
        if (k == K_PGDN) { cy = mini(nl - 1, cy + (H - 3)); itext_clean = 0; continue; }
        if (k >= 32 && k < 127) {
            char c = (char)k;
            if (mode == 'R' && cx < len(cy)) { will_change(); if (on < 4096) over[on++] = L[cy].s[cx]; L[cy].s[cx] = c; cx++; }
            else { if (mode == 'R' && on < 4096) over[on++] = -1; put_text_here(&c, 1); }
            it_add(&c, 1);
            // a closing brace on an otherwise blank line steps back one indent
            if (k == '}' && o_ai && mode == 'i' && cx - 1 == indent_len(cy) && cx > 1) {
                int in = indent_len(cy), to = maxi(0, in - (o_et ? o_ts : 1));
                del_text((Pos){ cy, to }, (Pos){ cy, in }); cx -= in - to;
            }
        }
    }
    if (count > 1 && itext_clean && itn)
        for (int i = 1; i < count; i++) put_text_here(itext, itn);
    (void)start_c; (void)start_r;
    cmp_n = 0;
    if (cx > 0) cx--;
    mode = 'n';
    clamp(0);
    set_want();
}

// ================================================================ operators
static void case_range(int op, int r, int c1, int c2) {     // ~ u U on [c1, c2) of line r
    will_change();
    for (int c = c1; c < c2 && c < len(r); c++) {
        int x = (u8)L[r].s[c];
        L[r].s[c] = (char)(op == 'u' ? lower(x) : op == 'U' ? up(x) : (x >= 'a' && x <= 'z') ? up(x) : lower(x));
    }
}
static void shift_lines(int r1, int r2, int dir, int times) {
    for (int r = r1; r <= r2; r++) {
        if (!len(r)) continue;
        int in = indent_len(r), v = vcol(r, in);
        int to = dir > 0 ? (v / o_ts + times) * o_ts : maxi(0, ((v + o_ts - 1) / o_ts - times) * o_ts);
        char sp[512]; int n = 0;
        if (o_et) { n = mini(to, 511); memset(sp, ' ', (UINTN)n); }
        else { while (n < to / o_ts && n < 511) sp[n++] = '\t'; while ((n - to / o_ts) < to % o_ts && n < 511) sp[n++] = ' '; }
        del_text((Pos){ r, 0 }, (Pos){ r, in });
        ins_text((Pos){ r, 0 }, sp, n);
    }
}
static void join_lines_cmd(int r, int count, int spaces) {
    int times = maxi(1, count - 1);
    for (int i = 0; i < times && r + 1 < nl; i++) {
        int c = len(r), in = indent_len(r + 1);
        Pos a = { r, c }, b = { r + 1, in };
        while (spaces && a.c > 0 && is_space(L[r].s[a.c - 1])) a.c--;
        int need = spaces && a.c > 0 && in < len(r + 1) && L[r + 1].s[in] != ')';
        del_text(a, b);
        if (need) ins_text(a, " ", 1);
        cx = a.c;
    }
}
// gc / gcc: comment lines out (// for C, ' for BASIC, # otherwise), or back in if they all are.
static void comment_lines(int r1, int r2) {
    const char *mk = lang == 1 ? "// " : lang == 2 ? "' " : lang == 3 ? "-- " : "# ";
    int ml = slen(mk), all = 1, least = 1 << 30;
    for (int r = r1; r <= r2; r++) {
        if (blank_line(r)) continue;
        int in = indent_len(r);
        least = mini(least, in);
        if (len(r) - in < ml - 1 || !memeq(L[r].s + in, mk, (UINTN)(ml - 1))) all = 0;
    }
    if (least == 1 << 30) return;
    for (int r = r1; r <= r2; r++) {
        if (blank_line(r)) continue;
        if (all) {
            int in = indent_len(r), n = ml - 1;
            if (in + n < len(r) && L[r].s[in + n] == ' ') n++;
            del_text((Pos){ r, in }, (Pos){ r, in + n });
        } else ins_text((Pos){ r, least }, mk, ml);
    }
}
static void apply_op(int op, Pos a, Pos b, int lw, int reg) {
    if (op == '#') {
        int r2 = b.r;
        if (!lw && b.c == 0 && b.r > a.r) r2--;
        comment_lines(a.r, mini(r2, nl - 1));
        cy = a.r; cx = first_nb(cy);
        return;
    }
    if (lw) {
        int r1 = a.r, r2 = b.r, n;
        if (r2 >= nl) r2 = nl - 1;
        char *t = join_lines(r1, r2, 1, &n);
        switch (op) {
        case 'y': reg_store(reg, t, n, 1, 1); cy = r1; if (r2 > r1) { char m[80]; say(sf(m, "%d lines yanked", r2 - r1 + 1)); } break;
        case 'd':
            reg_store(reg, t, n, 1, 0);
            del_lines(r1, r2);
            cy = mini(r1, nl - 1); cx = first_nb(cy);
            if (r2 - r1 >= 2) { char m[80]; say(sf(m, "%d fewer lines", r2 - r1 + 1)); }
            break;
        case 'c': {
            reg_store(reg, t, n, 1, 0);
            int in = o_ai ? indent_len(r1) : 0;
            char ind[300]; int il = mini(in, 299);
            memcpy(ind, L[r1].s, (UINTN)il);
            if (r2 > r1) del_lines(r1 + 1, r2);
            del_text((Pos){ r1, 0 }, (Pos){ r1, len(r1) });
            ins_text((Pos){ r1, 0 }, ind, il);
            cy = r1; cx = il;
            insert_mode(1, 0);
            break;
        }
        case '>': case '<': shift_lines(r1, r2, op == '>' ? 1 : -1, 1); cy = r1; cx = first_nb(cy); break;
        default: for (int r = r1; r <= r2; r++) case_range(op, r, 0, len(r)); cy = r1; cx = first_nb(cy); break;
        }
        free(t);
        return;
    }
    if (b.c > len(b.r)) b.c = len(b.r);
    int n;
    char *t = get_text(a, b, &n);
    switch (op) {
    case 'y': reg_store(reg, t, n, 0, 1); cy = a.r; cx = a.c; break;
    case 'd': reg_store(reg, t, n, 0, 0); del_text(a, b); cy = a.r; cx = a.c; break;
    case 'c': reg_store(reg, t, n, 0, 0); del_text(a, b); cy = a.r; cx = a.c; insert_mode(1, 0); break;
    case '>': case '<': shift_lines(a.r, b.r, op == '>' ? 1 : -1, 1); cy = a.r; cx = first_nb(cy); break;
    default:
        for (int r = a.r; r <= b.r; r++) case_range(op, r, r == a.r ? a.c : 0, r == b.r ? b.c : len(r));
        cy = a.r; cx = a.c; break;
    }
    free(t);
}

// d c y > < (and g~ gu gU): reads the motion or text object, then does it.
static void op_pending(int op, int key, int count, int has_count, int reg) {
    int c2 = 0, k = next_key();
    while (is_digit(k) && (k != '0' || c2)) { c2 = c2 * 10 + k - '0'; k = next_key(); }
    int total = count * (c2 ? c2 : 1), has = has_count || c2;
    Pos a = { cy, cx }, b;
    int lw = 0, incl = 0;
    if (k == key || (op == '~' && k == '~') || (key == 'g' && (k == 'u' || k == 'U') && k == op)) {
        lw = 1; b.r = mini(nl - 1, cy + total - 1); b.c = 0;
    } else if (k == 'i' || k == 'a') {
        int k2 = next_key();
        if (!textobj(k, k2, total, &a, &b, &lw)) return;
    } else {
        if (op == 'c' && (k == 'w' || k == 'W') && !is_space(ch(cy, cx)) && len(cy)) k = k == 'w' ? 'e' : 'E';
        if (k == ESC) return;
        if (!motion(k, total, has, &b, &lw, &incl)) return;
        if (pos_lt(b, a)) { Pos t = a; a = b; b = t; }
        if (lw) { a.c = 0; b.c = 0; }
        else {
            if (incl) b.c++;
            if ((k == 'w' || k == 'W') && b.r > a.r && b.c <= indent_len(b.r)) { b.r--; b.c = len(b.r); }
        }
    }
    if (!lw && pos_lt(b, a)) { Pos t = a; a = b; b = t; }
    apply_op(op, a, b, lw, reg);
    clamp(0);
    set_want();
}

// ================================================================ putting
static void put_reg(int reg, int after, int count) {
    Reg *g = &R[ridx(reg)];
    if (!g->s) { err("E353: Nothing in register"); return; }
    if (g->type == 1) {
        int n = g->n * count;
        char *s = malloc((UINTN)n + 2);
        for (int i = 0; i < count; i++) memcpy(s + i * g->n, g->s, (UINTN)g->n);
        if (!n || s[n - 1] != '\n') s[n++] = '\n';
        int row = after ? cy + 1 : cy;
        if (row >= nl) {                                    // after the last line
            char *t = malloc((UINTN)n + 1);
            t[0] = '\n'; memcpy(t + 1, s, (UINTN)n - 1);
            ins_text((Pos){ nl - 1, len(nl - 1) }, t, n);
            free(t);
        } else ins_text((Pos){ row, 0 }, s, n);
        free(s);
        cy = row; cx = first_nb(cy);
        return;
    }
    if (g->type == 2) {                                     // a block: one piece per line
        int col = after && len(cy) ? cx + 1 : cx, v = vcol(cy, col), r = cy, i = 0;
        while (i <= g->n) {
            int j = i; while (j < g->n && g->s[j] != '\n') j++;
            if (r >= nl) ins_text((Pos){ nl - 1, len(nl - 1) }, "\n", 1);
            int c = col_at(r, v, 1);
            if (vcol(r, c) < v) { char sp[400]; int pad = mini(v - vcol(r, len(r)), 399); memset(sp, ' ', (UINTN)pad); ins_text((Pos){ r, len(r) }, sp, pad); c = len(r); }
            for (int k = 0; k < count; k++) ins_text((Pos){ r, c }, g->s + i, j - i);
            r++; i = j + 1;
        }
        cx = col;
        return;
    }
    Pos at = { cy, after && len(cy) ? cx + 1 : cx }, e = at;
    for (int i = 0; i < count; i++) e = ins_text(e, g->s, g->n);
    int multi = 0;
    for (int i = 0; i < g->n; i++) if (g->s[i] == '\n') multi = 1;
    if (multi) { cy = at.r; cx = at.c; } else { cy = e.r; cx = e.c - 1; }
    clamp(0);
}

// ================================================================ the screen
// The look of LazyVim (Neovim with its defaults): tokyonight's "moon" colours, put into the
// console's 16 (con_palette), line numbers (relative ones with :set rnu), the cursor's line lit, indent guides,
// a lualine status line at the bottom, the : line in a box, notices in the corner, word
// completion while typing, which-key after Space, and a start screen.
enum { BG, BG_DARK, BG_HL, VISUAL, GUTTER, SEARCH, COMMENT, FG, BLUE, CYAN, GREEN, MAGENTA, ORANGE, YELLOW, RED, BLUE1 };
static const u32 theme[16] = { 0x222436, 0x1e2030, 0x2f334d, 0x2d3f76, 0x3b4261, 0x3e68d7, 0x636da6, 0xc8d3f5,
                               0x82aaff, 0x86e1fc, 0xc3e88d, 0xc099ff, 0xff966c, 0xffc777, 0xff757f, 0x65bcff };
static const u8 plain[16] = { 0, 0, 0, 1, 8, 3, 8, 7, 9, 11, 10, 13, 6, 14, 12, 9 };    // without them: the standard 16
static int themed;
static u8 at(int fg, int bg) { return themed ? (u8)(fg | bg << 4) : (u8)(plain[fg] | (plain[bg] & 7) << 4); }

static int o_rnu = 0, o_cul = 1, o_ig = 1;                 // relative numbers off: plain ones are clearer
static int dash;                                            // the start screen is showing

static CHAR16 scr[MAXH][MAXW], shown[MAXH][MAXW];
static u8 sfg[MAXH][MAXW], sbg[MAXH][MAXW], shown_a[MAXH][MAXW];
static int WW;                                              // the columns used: never the last one
static int cur_r, cur_c, cur_hw;                            // where the cursor goes; hw: the console's own
static void put(int r, int c, CHAR16 ch, int fg, int bg) { if (r >= 0 && r < H && c >= 0 && c < WW) { scr[r][c] = ch; sfg[r][c] = (u8)fg; sbg[r][c] = (u8)bg; } }
static int text(int r, int c, const char *s, int fg, int bg) { for (; *s; s++) put(r, c++, (u8)*s, fg, bg); return c; }
static int textn(int r, int c, const char *s, int n, int fg, int bg) { for (int i = 0; i < n && s[i]; i++) put(r, c++, (u8)s[i], fg, bg); return c; }
static void fill(int r, int c0, int c1, int fg, int bg) { for (int c = c0; c < c1; c++) put(r, c, ' ', fg, bg); }
static void paint_bg(int r, int c, int bg) { if (r >= 0 && r < H && c >= 0 && c < WW) sbg[r][c] = (u8)bg; }
// A floating window: a rounded border in colour bc, its title on the top edge.
static void box(int r, int c, int h, int w, int bc, const char *title, int tc) {
    for (int y = 0; y < h; y++) fill(r + y, c, c + w, FG, BG_DARK);
    for (int x = 1; x < w - 1; x++) { put(r, c + x, 0x2500, bc, BG_DARK); put(r + h - 1, c + x, 0x2500, bc, BG_DARK); }
    for (int y = 1; y < h - 1; y++) { put(r + y, c, 0x2502, bc, BG_DARK); put(r + y, c + w - 1, 0x2502, bc, BG_DARK); }
    put(r, c, 0x256d, bc, BG_DARK); put(r, c + w - 1, 0x256e, bc, BG_DARK);
    put(r + h - 1, c, 0x2570, bc, BG_DARK); put(r + h - 1, c + w - 1, 0x256f, bc, BG_DARK);
    if (title && *title) { int tl = slen(title); text(r, c + (w - tl) / 2, title, tc, BG_DARK); }
}
static void redraw_all(void) {
    for (int r = 0; r < MAXH; r++) for (int c = 0; c < MAXW; c++) shown[r][c] = 0xffff;
    con_attr(at(FG, BG)); con_clear();
}
static void draw_row(int r) {
    u8 as[MAXW];
    for (int i = 0; i < WW; i++) as[i] = at(sfg[r][i], sbg[r][i]);
    int same = 1;
    for (int i = 0; i < WW; i++) if (shown[r][i] != scr[r][i] || shown_a[r][i] != as[i]) { same = 0; break; }
    if (same) return;
    memcpy(shown[r], scr[r], sizeof(CHAR16) * (UINTN)WW);
    memcpy(shown_a[r], as, (UINTN)WW);
    for (int i = 0; i < WW;) {
        CHAR16 run[MAXW + 1];
        int j = i, n = 0;
        while (j < WW && as[j] == as[i]) run[n++] = scr[r][j++];
        run[n] = 0;
        con_attr(as[i]);
        con_goto(i, r);
        ST->ConOut->OutputString(ST->ConOut, run);
        i = j;
    }
}

// ---------------------------------------------------------------- colours for C, BASIC and Lua (tokyonight's)
static const char *const c_keys[] = { "if", "else", "while", "for", "do", "switch", "case", "default", "break", "continue",
    "return", "goto", "sizeof", "typedef", "struct", "union", "enum", "static", "const", "extern", "volatile",
    "register", "inline", "auto", 0 };
static const char *const c_types[] = { "int", "char", "void", "short", "long", "float", "double", "unsigned", "signed",
    "u8", "u16", "u32", "u64", "i8", "i16", "i32", "i64", "UINTN", "CHAR16", "EFI_STATUS", "EFI_HANDLE", "size_t", "FILE", "bool", 0 };
static const char *const c_consts[] = { "NULL", "true", "false", 0 };
static const char *const b_keys[] = { "PRINT", "INPUT", "IF", "THEN", "ELSE", "GOTO", "GOSUB", "RETURN", "FOR", "TO", "STEP",
    "NEXT", "DIM", "LET", "END", "STOP", "DATA", "READ", "RESTORE", "ON", "AND", "OR", "NOT", "CLS", "LOCATE", "COLOR",
    "WHILE", "WEND", "DEF", "FN", "RANDOMIZE", "POKE", "PEEK", "GET", "SCREEN", "LINE", "CIRCLE", "PSET", "SOUND", "BEEP",
    "OPEN", "CLOSE", "USING", "PAINT", "DRAW", "RESUME", "ERROR", "WRITE", 0 };
static const char *const lua_keys[] = { "and", "break", "do", "else", "elseif", "end", "for", "function", "goto", "if", "in",
    "local", "not", "or", "repeat", "return", "then", "until", "while", 0 };
static const char *const lua_consts[] = { "nil", "true", "false", 0 };
static const char *const lua_libs[] = { "print", "pairs", "ipairs", "next", "type", "tostring", "tonumber", "require",
    "error", "assert", "pcall", "xpcall", "select", "rawget", "rawset", "rawequal", "rawlen", "setmetatable",
    "getmetatable", "load", "loadfile", "dofile", "collectgarbage", "string", "table", "math", "io", "os", "utf8",
    "coroutine", "debug", "package", "self", "_G", "_ENV", 0 };
static int in_list(const char *const *ws, const char *s, int n, int ci) {
    for (int i = 0; ws[i]; i++) {
        if (slen(ws[i]) != n) continue;
        int ok = 1;
        for (int k = 0; k < n && ok; k++) ok = ci ? up((u8)s[k]) == ws[i][k] : s[k] == ws[i][k];
        if (ok) return 1;
    }
    return 0;
}
// Lua's long brackets: [[ ]], [==[ ]==]. The opener's level (number of =), or -1.
static int lua_open(const char *s, int i, int n, int *w) {
    if (s[i] != '[') return -1;
    int j = i + 1;
    while (j < n && s[j] == '=') j++;
    if (j >= n || s[j] != '[') return -1;
    *w = j + 1 - i;
    return j - i - 1;
}
static int lua_close(const char *s, int i, int n, int level) {      // the closer's width at i, or 0
    if (s[i] != ']') return 0;
    int j = i + 1, k = 0;
    while (j < n && s[j] == '=' && k < level) { j++; k++; }
    return k == level && j < n && s[j] == ']' ? j + 1 - i : 0;
}
// One line of Lua: colours into a (when a isn't 0). *st carries a long comment or string on to
// the next line: 0 none, else (level + 1) * 2, plus 1 for a string.
static void lua_line(const char *s, int n, u8 *a, int *st);
static int is_op_char(int c) { for (const char *p = "+-*/%=<>!&|^~?:"; *p; p++) if (*p == c) return 1; return 0; }
// The colour of each of line r's bytes into a[]; *cmt carries "inside a /* comment" on.
static void colour_line(int r, u8 *a, int *cmt) {
    const char *s = L[r].s;
    int n = len(r), i = 0;
    for (int k = 0; k < n; k++) a[k] = FG;
    if (!o_syn || !lang) return;
    if (lang == 3) { lua_line(s, n, a, cmt); return; }
    if (lang == 1) {
        int first = indent_len(r);
        if (!*cmt && first < n && s[first] == '#') {        // #include, #define ...: the word cyan, <file> green
            i = first + 1;
            while (i < n && is_space(s[i])) i++;
            while (i < n && is_word(s[i])) i++;
            for (int k = first; k < i; k++) a[k] = CYAN;
            while (i < n && is_space(s[i])) i++;
            if (i < n && s[i] == '<') { while (i < n && s[i] != '>') a[i++] = GREEN; if (i < n) a[i++] = GREEN; }
        }
        while (i < n) {
            if (*cmt) {
                a[i] = COMMENT;
                if (s[i] == '*' && i + 1 < n && s[i + 1] == '/') { a[i + 1] = COMMENT; i += 2; *cmt = 0; } else i++;
                continue;
            }
            int c = (u8)s[i];
            if (c == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n) a[i++] = COMMENT; break; }
            if (c == '/' && i + 1 < n && s[i + 1] == '*') { a[i] = a[i + 1] = COMMENT; i += 2; *cmt = 1; continue; }
            if (c == '"' || c == '\'') {
                a[i++] = GREEN;
                while (i < n && s[i] != c) {
                    if (s[i] == '\\' && i + 1 < n) { a[i++] = MAGENTA; a[i++] = MAGENTA; continue; }   // \n \t ...
                    a[i++] = GREEN;
                }
                if (i < n) a[i++] = GREEN;
                continue;
            }
            if (is_digit(c) && (i == 0 || !is_word(s[i - 1]))) { while (i < n && (is_word(s[i]) || s[i] == '.')) a[i++] = ORANGE; continue; }
            if (is_word(c)) {
                int j = i, caps = 1, letters = 0;
                while (j < n && is_word(s[j])) { if (s[j] >= 'a' && s[j] <= 'z') caps = 0; if (!is_digit(s[j]) && s[j] != '_') letters++; j++; }
                int k = j;
                while (k < n && is_space(s[k])) k++;
                u8 col = in_list(c_keys, s + i, j - i, 0) ? MAGENTA : in_list(c_types, s + i, j - i, 0) ? BLUE1 :
                         in_list(c_consts, s + i, j - i, 0) ? ORANGE : (k < n && s[k] == '(') ? BLUE :
                         (caps && letters && j - i > 1) ? ORANGE : FG;
                while (i < j) a[i++] = col;
                continue;
            }
            if (is_op_char(c)) { a[i++] = CYAN; continue; }
            i++;
        }
        return;
    }
    // BASIC: line numbers, REM and ' comments, strings, keywords
    while (i < n && is_space(s[i])) i++;
    if (i < n && is_digit(s[i])) while (i < n && is_digit(s[i])) a[i++] = ORANGE;
    while (i < n) {
        int c = (u8)s[i];
        if (c == '\'' || (up(c) == 'R' && i + 2 < n && up(s[i + 1]) == 'E' && up(s[i + 2]) == 'M' && (i + 3 >= n || !is_word(s[i + 3])))) { while (i < n) a[i++] = COMMENT; break; }
        if (c == '"') { a[i++] = GREEN; while (i < n && s[i] != '"') a[i++] = GREEN; if (i < n) a[i++] = GREEN; continue; }
        if (is_digit(c)) { while (i < n && (is_digit(s[i]) || s[i] == '.')) a[i++] = ORANGE; continue; }
        if (is_word(c)) {
            int j = i;
            while (j < n && (is_word(s[j]) || s[j] == '$')) j++;
            u8 col = in_list(b_keys, s + i, j - i, 1) ? MAGENTA : FG;
            while (i < j) a[i++] = col;
            continue;
        }
        if (is_op_char(c)) { a[i++] = CYAN; continue; }
        i++;
    }
}
static void lua_line(const char *s, int n, u8 *a, int *st) {
    int i = 0;
#define PAINT(k, c) do { if (a) a[k] = (c); } while (0)
    while (i < n) {
        if (*st) {                                          // inside --[[ ]] or [[ ]]
            int level = *st / 2 - 1, str = *st & 1, w = lua_close(s, i, n, level);
            u8 col = str ? GREEN : COMMENT;
            if (w) { for (int k = 0; k < w; k++) PAINT(i + k, col); i += w; *st = 0; }
            else PAINT(i++, col);
            continue;
        }
        int c = (u8)s[i], w, level;
        if (c == '-' && i + 1 < n && s[i + 1] == '-') {        // -- comment, or --[[ long comment
            PAINT(i, COMMENT); PAINT(i + 1, COMMENT); i += 2;
            if (i < n && (level = lua_open(s, i, n, &w)) >= 0) { for (int k = 0; k < w; k++) PAINT(i + k, COMMENT); i += w; *st = (level + 1) * 2; continue; }
            while (i < n) PAINT(i++, COMMENT);
            break;
        }
        if ((level = lua_open(s, i, n, &w)) >= 0) {            // [[ long string
            for (int k = 0; k < w; k++) PAINT(i + k, GREEN);
            i += w; *st = (level + 1) * 2 + 1;
            continue;
        }
        if (!a) {                                               // only the state matters: skip strings
            if (c == '"' || c == '\'') { i++; while (i < n && s[i] != c) { if (s[i] == '\\') i++; i++; } }
            i++;
            continue;
        }
        if (c == '"' || c == '\'') {
            a[i++] = GREEN;
            while (i < n && s[i] != c) {
                if (s[i] == '\\' && i + 1 < n) { a[i++] = MAGENTA; a[i++] = MAGENTA; continue; }
                a[i++] = GREEN;
            }
            if (i < n) a[i++] = GREEN;
            continue;
        }
        if (is_digit(c) && (i == 0 || !is_word(s[i - 1]))) { while (i < n && (is_word(s[i]) || s[i] == '.')) a[i++] = ORANGE; continue; }
        if (is_word(c)) {
            int j = i;
            while (j < n && is_word(s[j])) j++;
            int k = j;
            while (k < n && is_space(s[k])) k++;
            u8 col = in_list(lua_keys, s + i, j - i, 0) ? MAGENTA : in_list(lua_consts, s + i, j - i, 0) ? ORANGE :
                     in_list(lua_libs, s + i, j - i, 0) ? BLUE1 : (k < n && (s[k] == '(' || s[k] == '"' || s[k] == '{')) ? BLUE : FG;
            while (i < j) a[i++] = col;
            continue;
        }
        if (is_op_char(c) || c == '#') { a[i++] = CYAN; continue; }
        i++;
    }
#undef PAINT
}
static int comment_state_before(int row) {                  // is line `row` inside a /* comment (or Lua's --[[ ]])?
    if ((lang != 1 && lang != 3) || !o_syn) return 0;
    int cmt = 0;
    if (lang == 3) { for (int r = 0; r < row; r++) lua_line(L[r].s, len(r), 0, &cmt); return cmt; }
    for (int r = 0; r < row; r++) {
        const char *s = L[r].s;
        int n = len(r);
        for (int i = 0; i < n; i++) {
            if (cmt) { if (s[i] == '*' && i + 1 < n && s[i + 1] == '/') { cmt = 0; i++; } continue; }
            if (s[i] == '/' && i + 1 < n && s[i + 1] == '/') break;
            if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') { cmt = 1; i++; continue; }
            if (s[i] == '"' || s[i] == '\'') { int q = s[i++]; while (i < n && s[i] != q) { if (s[i] == '\\') i++; i++; } }
        }
    }
    return cmt;
}

// ---------------------------------------------------------------- what's floating over the text
static char cmdline[400];                                   // what's being typed after : / ?
static int cmdline_on, cl_prompt;
static char inc_pat[200];                                   // the search being typed (lit up as it's typed)
// which-key: the keys typed after Space so far (wk_on: its window is showing)
typedef struct { const char *keys, *desc; int act; } Map;
static const Map leader_map[] = {
    { "f", "+file/find", 0 }, { "ff", "Find Files", 1 }, { "fn", "New File", 2 }, { "fr", "Recent", 3 }, { "fc", "Config File", 4 },
    { "q", "+quit", 0 }, { "qq", "Quit All", 5 },
    { "u", "+ui", 0 }, { "ul", "Toggle Line Numbers", 6 }, { "uL", "Toggle Relative Number", 7 }, { "ug", "Toggle Indent Guides", 8 },
    { "uc", "Toggle Cursor Line", 9 }, { "ur", "Redraw / Clear hlsearch", 10 },
    { "us", "Toggle Spelling", 15 }, { "uS", "Check Spelling (whole file)", 16 },
    { "b", "+buffer", 0 }, { "bd", "Delete Buffer", 11 },
    { "s", "+search", 0 }, { "sh", "Help Pages", 12 }, { "sr", "Search and Replace", 13 },
    { "w", "Save File", 14 },
    { "r", "Read Aloud (from the cursor)", 17 },
    { 0, 0, 0 } };
static char wk_pre[8];
static int wk_on;
// a picker (Recent): its title, the items, what's typed to narrow them, which is chosen
static int pk_on, pk_sel;
static char (*pk_items)[300];
static char pk_title[40], pk_filter[100];
static int pk_show[64], pk_shown;

static int in_visual(int r, int c) {
    if (mode != 'v' && mode != 'V' && mode != CTRL('v')) return 0;
    Pos a = vstart, b = { cy, cx };
    if (pos_lt(b, a)) { Pos t = a; a = b; b = t; }
    if (r < a.r || r > b.r) return 0;
    if (mode == 'V') return 1;
    if (mode == CTRL('v')) {
        int v1 = vcol(vstart.r, vstart.c), v2 = vcol(cy, cx), v = vcol(r, c);
        if (v1 > v2) { int t = v1; v1 = v2; v2 = t; }
        return v >= v1 && v <= v2;
    }
    if (r == a.r && c < a.c) return 0;
    if (r == b.r && c > b.c) return 0;
    return 1;
}
static int digits(int v) { int d = 1; while (v >= 10) { v /= 10; d++; } return d; }
static int line_indent(int r) { return blank_line(r) ? -1 : vcol(r, indent_len(r)); }
static int guide_indent(int r) {                            // a blank line takes the smaller of its neighbours'
    int v = line_indent(r);
    if (v >= 0) return v;
    int a = -1, b = -1;
    for (int k = r - 1; k >= 0 && k > r - 200; k--) if ((a = line_indent(k)) >= 0) break;
    for (int k = r + 1; k < nl && k < r + 200; k++) if ((b = line_indent(k)) >= 0) break;
    if (a < 0 || b < 0) return 0;
    return mini(a, b);
}
// ---------------------------------------------------------------- spelling (src/spell.c)
static int o_spell;                                         // :set spell: misspelt words in red
static int sp_on, sp_r = -1, sp_a, sp_b, sp_n;              // the whole-file check: the word, what it might be
static char sp_word[40], sp_sug[9][40];
static int spell_ready(void) {
    if (spell_load("/home/.words")) return 1;
    err("No spelling dictionary: /dict/words.txt is missing (make fetch, then make usb)");
    return 0;
}
static int spell_here(const u8 *col, int a) {       // in a program, only comments and strings are checked
    return !lang || !o_syn || col[a] == COMMENT || col[a] == GREEN;
}
static void mark_bad(int r, const u8 *col, u8 *bad) {      // bad[i]: byte i of line r is in a misspelt word
    int n = len(r), a, b, i = 0;
    memset(bad, 0, (UINTN)n);
    while (spell_next_bad(L[r].s, n, i, &a, &b)) {
        if (spell_here(col, a)) for (int k = a; k < b; k++) bad[k] = 1;
        i = b;
    }
}
// Line r's misspelt words, [a, b) each, at most max; *cmt as colour_line's.
static int line_bad(int r, int *cmt, int (*ws)[2], int max) {
    static u8 col[16384];
    int n = len(r), k = 0, a, b, i = 0;
    if (n > (int)sizeof col) return 0;
    colour_line(r, col, cmt);
    while (n && k < max && spell_next_bad(L[r].s, n, i, &a, &b)) {
        if (spell_here(col, a)) { ws[k][0] = a; ws[k][1] = b; k++; }
        i = b;
    }
    return k;
}
static void check_file(void);
static void draw_text(void) {
    if (o_spell && !spell_ready()) o_spell = 0;
    int rows = H - 1;
    int numw = (o_nu || o_rnu) ? maxi(3, digits(nl)) + 1 : 0, gut = 2 + numw, tw = WW - gut;
    if (tw < 4) tw = 4;
    int ins = mode == 'i' || mode == 'R';
    clamp(ins);
    int so = mini(4, (rows - 1) / 2);                       // scrolloff 4, sidescrolloff 8
    if (cy < top + so) top = maxi(0, cy - so);
    if (cy > top + rows - 1 - so) top = cy - rows + 1 + so;
    if (top > maxi(0, nl - rows) && cy < nl - so) top = maxi(maxi(0, nl - rows), cy - rows + 1);
    if (top > cy) top = cy;
    int vx = vcol(cy, cx), sso = mini(8, tw / 3);
    if (vx < left + sso) left = maxi(0, vx - sso);
    if (vx >= left + tw - sso) left = vx - tw + sso + 1;

    // the indent guides' scope: the block the cursor is in
    int sw = o_ts, sc_ind = guide_indent(cy), sc_col = sc_ind - sw, sc_a = cy, sc_b = cy;
    if (sc_col >= 0) {
        while (sc_a > 0 && (blank_line(sc_a - 1) || line_indent(sc_a - 1) >= sc_ind)) sc_a--;
        while (sc_b + 1 < nl && (blank_line(sc_b + 1) || line_indent(sc_b + 1) >= sc_ind)) sc_b++;
    }
    const char *pat = cmdline_on && (cl_prompt == '/' || cl_prompt == '?') ? inc_pat : (o_hls && !nohl) ? last_pat : "";
    if (pat[0]) set_case(pat);
    // the completion's ghost text: the rest of the chosen word, after the cursor
    const char *ghost = 0;
    if (ins && cmp_n) {
        int pl = slen(cmp_pre);
        if (memeq(cmp_w[cmp_sel], cmp_pre, (UINTN)pl)) ghost = cmp_w[cmp_sel] + pl;
    }
    static u8 col[16384];
    int cmt = comment_state_before(top);
    for (int sr = 0; sr < rows; sr++) {
        int r = top + sr;
        if (r >= nl) continue;                              // past the end: blank (no ~)
        int lbg = o_cul && r == cy ? BG_HL : BG, n = len(r);
        fill(sr, gut, WW, FG, lbg);
        if (numw) {                                         // relative numbers; the cursor's line its own, orange
            char t[16];
            int me = r == cy;
            sf(t, "%d", (o_rnu && !me) ? (r > cy ? r - cy : cy - r) : r + 1);
            if (me && o_rnu) text(sr, 2, t, ORANGE, BG);
            else text(sr, 2 + numw - 1 - slen(t), t, me ? ORANGE : GUTTER, BG);
        }
        int have = n <= (int)sizeof col;
        if (have) colour_line(r, col, &cmt);
        static u8 bad[16384];
        int spl = have && o_spell && n;
        if (spl) mark_bad(r, col, bad);
        static u8 found[16384];
        int cur_m = -1, cur_e = -1;
        if (have && pat[0]) {
            memset(found, 0, (UINTN)n);
            int end;
            for (int m = re_find(pat, L[r].s ? L[r].s : "", n, 0, &end); m >= 0; m = re_find(pat, L[r].s, n, end > m ? end : m + 1, &end)) {
                for (int k = m; k < end && k < n; k++) found[k] = 1;
                if (r == cy && m <= cx && (cx < end || m == cx)) { cur_m = m; cur_e = end; }
                if (end >= n) break;
            }
        }
        int last_text = n;                                  // trailing spaces show as -
        while (last_text > 0 && L[r].s[last_text - 1] == ' ') last_text--;
        int v = 0, shift = 0;
        for (int i = 0; i <= n; i++) {
            if (ghost && r == cy && i == cx) {
                for (const char *g = ghost; *g; g++, shift++) { int sc = v + shift - left; if (sc >= 0 && sc < tw) put(sr, gut + sc, (u8)*g, GUTTER, lbg); }
            }
            if (i == n) break;
            int c = (u8)L[r].s[i], w = c == '\t' ? o_ts - v % o_ts : 1;
            int fg = have ? col[i] : FG, bg = lbg;
            if (spl && bad[i]) fg = RED;
            if (have && pat[0] && found[i]) { int cur = i >= cur_m && i < cur_e; fg = cur ? BG_DARK : FG; bg = cur ? ORANGE : SEARCH; }
            if (in_visual(r, i)) bg = VISUAL;
            if (sp_on && r == sp_r && i >= sp_a && i < sp_b) { fg = BG_DARK; bg = RED; }
            for (int k = 0; k < w; k++, v++) {
                int sc = v + shift - left;
                if (sc < 0 || sc >= tw) continue;
                CHAR16 g = (CHAR16)c;
                int f = fg;
                if (c == '\t') { g = (CHAR16)(o_list && k == 0 ? '>' : ' '); f = GUTTER; }
                else if (c == ' ' && i >= last_text && o_list) { g = '-'; f = GUTTER; }
                else if (c < 32 || c >= 127) g = '?';
                put(sr, gut + sc, g, f, bg);
            }
        }
        if (in_visual(r, n) && mode != CTRL('v')) { int sc = v + shift - left; if (sc >= 0 && sc < tw) paint_bg(sr, gut + sc, VISUAL); }
        if (o_ig && sw > 0) {                               // indent guides, the scope's a little brighter
            int ind = guide_indent(r);
            for (int g = 0; g < ind; g += sw) {
                int sc = g - left;
                if (sc < 0 || sc >= tw || scr[sr][gut + sc] != ' ') continue;
                int in_scope = g == sc_col && r >= sc_a && r <= sc_b;
                put(sr, gut + sc, 0x2502, in_scope ? COMMENT : GUTTER, sbg[sr][gut + sc]);
            }
        }
    }
    // where the cursor goes: a block in normal and visual modes, the console's own in insert
    cur_r = cy - top; cur_c = gut + vx - left;
    cur_hw = ins;
    if (!ins && cur_r >= 0 && cur_r < rows && cur_c < WW) {
        if (cur_c >= gut) { sfg[cur_r][cur_c] = BG; sbg[cur_r][cur_c] = FG; }
    }
    // the completion menu, under the word (or over it, near the bottom)
    if (ins && cmp_n) {
        int lw = 0;
        for (int i = 0; i < cmp_n; i++) lw = maxi(lw, slen(cmp_w[i]));
        int w = maxi(15, lw + 7), c0 = gut + vcol(cy, cmp_col) - left - 5;
        if (c0 < 0) c0 = 0;
        if (c0 + w > WW) c0 = maxi(0, WW - w);
        int r0 = cur_r + 1;
        if (r0 + cmp_n > rows) r0 = cur_r - cmp_n;
        for (int i = 0; i < cmp_n; i++) {
            int r = r0 + i, bg = i == cmp_sel ? GUTTER : BG_DARK;
            fill(r, c0, c0 + w, FG, bg);
            text(r, c0 + 1, "abc", COMMENT, bg);
            u8 hit[64] = { 0 };
            fuzzy(cmp_w[i], cmp_pre, hit);
            for (int k = 0; cmp_w[i][k]; k++) put(r, c0 + 5 + k, (u8)cmp_w[i][k], hit[k] ? BLUE1 : FG, bg);
        }
    }
}

// The start screen (snacks.nvim's dashboard, with tvim's own name).
static const CHAR16 *const logo[] = {
    u"████████╗██╗   ██╗██╗███╗   ███╗",
    u"╚══██╔══╝██║   ██║██║████╗ ████║",
    u"   ██║   ██║   ██║██║██╔████╔██║",
    u"   ██║   ╚██╗ ██╔╝██║██║╚██╔╝██║",
    u"   ██║    ╚████╔╝ ██║██║ ╚═╝ ██║",
    u"   ╚═╝     ╚═══╝  ╚═╝╚═╝     ╚═╝" };
static const struct { char key; const char *desc; } dash_items[] = {
    { 'f', "Find File" }, { 'n', "New File" }, { 'r', "Recent Files" }, { 'c', "Config" }, { 'h', "Help" }, { 'q', "Quit" } };
static u64 started_us;
static int start_ms;
static void draw_dash(void) {
    int ni = (int)(sizeof dash_items / sizeof *dash_items), h = 6 + 2 + ni * 2 + 1 + 1;
    int r = maxi(0, (H - 1 - h) / 2), lw = 0;
    while (logo[0][lw]) lw++;
    int lc = maxi(0, (WW - lw) / 2);
    for (int y = 0; y < 6; y++) for (int x = 0; logo[y][x]; x++) put(r + y, lc + x, logo[y][x], logo[y][x] == 0x2588 ? BLUE : SEARCH, BG);
    r += 8;
    int w = 46, c = maxi(0, (WW - w) / 2);
    for (int i = 0; i < ni; i++, r += 2) {
        text(r, c, dash_items[i].desc, CYAN, BG);
        put(r, c + w - 1, (u8)dash_items[i].key, ORANGE, BG);
    }
    char t[80];
    sf(t, "tvim started in %d ms", start_ms);
    text(r, maxi(0, (WW - slen(t)) / 2), t, BLUE1, BG);
    cur_hw = 0; cur_r = -1;
}

// lualine: the mode, the file; on the right what's being typed, the place, the time.
static void draw_status(void) {
    int r = H - 1;
    fill(r, 0, WW, FG, BG_DARK);
    int m = mode;
    const char *name = "NORMAL";
    int mc = BLUE;
    if (cmdline_on && cl_prompt == ':') { name = "COMMAND"; mc = YELLOW; }
    else if (m == 'i') { name = "INSERT"; mc = GREEN; }
    else if (m == 'R') { name = "REPLACE"; mc = RED; }
    else if (m == 'v') { name = "VISUAL"; mc = MAGENTA; }
    else if (m == 'V') { name = "V-LINE"; mc = MAGENTA; }
    else if (m == CTRL('v')) { name = "V-BLOCK"; mc = MAGENTA; }
    char t[400];
    int c = text(r, 0, sf(t, " %s ", name), BG_DARK, mc);
    put(r, c++, 0xe0b0, mc, BG_DARK);
    if (!dash) {                                            // the file: folders dim, its name bright
        c++;
        const char *f = fname[0] ? fname : "[No Name]";
        int slash = -1;
        for (int i = 0; f[i]; i++) if (f[i] == '/') slash = i;
        if (slash >= 0) c = textn(r, c, f, slash + 1, COMMENT, BG_DARK);
        c = text(r, c, f + slash + 1, dirty() ? ORANGE : FG, BG_DARK);
        if (dirty()) c = text(r, c, " [+]", ORANGE, BG_DARK);
    }
    // the right side, built from the right edge
    EFI_TIME tm;
    char clock[16] = "";
    if (get_time(&tm)) { clock[0] = (char)('0' + tm.Hour / 10); clock[1] = (char)('0' + tm.Hour % 10); clock[2] = ':';
                         clock[3] = (char)('0' + tm.Minute / 10); clock[4] = (char)('0' + tm.Minute % 10); clock[5] = 0; }
    int e = WW;
    if (clock[0]) { sf(t, " %s ", clock); e -= slen(t); text(r, e, t, BG_DARK, mc); put(r, --e, 0xe0b2, mc, dash ? BG_DARK : GUTTER); }
    if (!dash) {
        char prog[8], loc[24];
        int ln = cy + 1;
        if (ln == 1) scpy(prog, nl == 1 ? "All" : "Top"); else if (ln == nl) scpy(prog, "Bot"); else sf(prog, "%d%%", ln * 100 / nl);
        int vc = vcol(cy, cx) + 1;
        sf(loc, "%d:%d", ln, vc);
        while (slen(loc) < 3 + 1 + digits(vc)) { memmove(loc + 1, loc, (UINTN)slen(loc) + 1); loc[0] = ' '; }   // %3l
        if (digits(vc) < 2) scat(loc, " ");                                                                   // :%-2v
        sf(t, " %s %s ", prog, loc);
        e -= slen(t); text(r, e, t, mc, GUTTER);
        put(r, --e, 0xe0b2, GUTTER, BG_DARK);
    }
    e--;
    // noice's bits: recording a macro, the keys of a command being typed (or the selection's size)
    if (recording) { sf(t, "recording @%c", recording); e -= slen(t); text(r, e, t, ORANGE, BG_DARK); e -= 1; }
    t[0] = 0;
    if (mode == 'v' || mode == 'V' || mode == CTRL('v')) {
        int lines = cy > vstart.r ? cy - vstart.r + 1 : vstart.r - cy + 1;
        int cols = (vcol(cy, cx) > vcol(vstart.r, vstart.c) ? vcol(cy, cx) - vcol(vstart.r, vstart.c) : vcol(vstart.r, vstart.c) - vcol(cy, cx)) + 1;
        if (mode == CTRL('v')) sf(t, "%dx%d", lines, cols); else if (mode == 'V' || lines > 1) sf(t, "%d", lines); else sf(t, "%d", cols);
    } else if (mode == 'n' && cmdn > 0 && !cmdline_on && !dash && !pk_on) {
        int k = 0;
        for (int i = maxi(0, cmdn - 10); i < cmdn; i++) { int ch = cmdk[i]; if (ch >= 32 && ch < 127) t[k++] = (char)ch; else if (ch < 32) { t[k++] = '^'; t[k++] = (char)(ch + 64); } }
        t[k] = 0;
    }
    if (t[0]) { e -= slen(t); text(r, e, t, MAGENTA, BG_DARK); }
    (void)c;
}

static void draw_overlays(void) {
    // notices: short ones bottom right, errors and long ones in a box top right (snacks/noice)
    if (msg[0] && !cmdline_on) {
        int ml = slen(msg);
        if (!msg_err && ml <= 60) {
            fill(H - 2, WW - ml - 3, WW - 1, FG, BG_DARK);
            text(H - 2, WW - ml - 2, msg, FG, BG_DARK);
        } else {
            int w = mini(maxi(ml + 4, 30), mini(70, WW - 2)), iw = w - 4, lines = (ml + iw - 1) / iw;
            if (lines > H - 6) lines = H - 6;
            int c = WW - w - 1, bc = msg_err ? RED : BLUE1;
            box(1, c, lines + 2, w, bc, msg_err ? " Error " : " Info ", bc);
            for (int i = 0; i < lines; i++) textn(2 + i, c + 2, msg + i * iw, iw, FG, BG_DARK);
        }
    }
    // which-key: what can follow the keys typed after Space
    if (wk_on) {
        int pl = slen(wk_pre), n = 0, lw = 0;
        for (const Map *m = leader_map; m->keys; m++)
            if (slen(m->keys) == pl + 1 && memeq(m->keys, wk_pre, (UINTN)pl)) { n++; lw = maxi(lw, slen(m->desc)); }
        int w = lw + 10, h = n + 2, r = H - 1 - h, c = WW - w - 1;
        char title[16];
        sf(title, " %s ", pl ? wk_pre : "Space");
        box(r, c, h, w, BLUE1, title, BLUE1);
        int i = 0;
        for (const Map *m = leader_map; m->keys; m++)
            if (slen(m->keys) == pl + 1 && memeq(m->keys, wk_pre, (UINTN)pl)) {
                put(r + 1 + i, c + 2, (u8)m->keys[pl], CYAN, BG_DARK);
                put(r + 1 + i, c + 4, 0x2192, COMMENT, BG_DARK);
                text(r + 1 + i, c + 6, m->desc, m->act ? MAGENTA : BLUE, BG_DARK);
                i++;
            }
    }
    // a picker: the typed filter on top, the matches under it
    if (pk_on) {
        int w = mini(80, WW - 4), h = mini(pk_shown + 4, H - 4);
        if (h < 6) h = 6;
        int r = maxi(1, (H - 1 - h) / 3), c = (WW - w) / 2;
        box(r, c, h, w, BLUE1, pk_title, BLUE1);
        put(r + 1, c + 2, '>', BLUE1, BG_DARK);
        text(r + 1, c + 4, pk_filter, FG, BG_DARK);
        for (int x = 1; x < w - 1; x++) put(r + 2, c + x, 0x2500, BLUE1, BG_DARK);
        put(r + 2, c, 0x251c, BLUE1, BG_DARK); put(r + 2, c + w - 1, 0x2524, BLUE1, BG_DARK);
        for (int i = 0; i < pk_shown && i < h - 4; i++) {
            const char *f = pk_items[pk_show[i]];
            int bg = i == pk_sel ? BG_HL : BG_DARK, slash = -1, rr = r + 3 + i;
            fill(rr, c + 1, c + w - 1, FG, bg);
            for (int k = 0; f[k]; k++) if (f[k] == '/') slash = k;
            int x = c + 2;
            if (slash >= 0) x = textn(rr, x, f, mini(slash + 1, w - 4), COMMENT, bg);
            textn(rr, x, f + slash + 1, maxi(0, c + w - 2 - x), FG, bg);
        }
        if (!pk_shown) text(r + 3, c + 2, "No results", COMMENT, BG_DARK);
        cur_hw = 1; cur_r = r + 1; cur_c = c + 4 + slen(pk_filter);
    }
    // the whole-file spelling check: the word, what it might be, the keys (away from the word)
    if (sp_on) {
        int w = mini(64, WW - 2), h = 6 + (sp_n ? (sp_n + 2) / 3 : 1), cw = (w - 4) / 3;
        int r = sp_r - top < (H - 1) / 2 ? H - 2 - h : 1, c = (WW - w) / 2;
        box(r, c, h, w, BLUE1, " Spelling ", BLUE1);
        int x = textn(r + 1, c + 2, "Not in the dictionary: ", w - 4, COMMENT, BG_DARK);
        textn(r + 1, x, sp_word, c + w - 2 - x, RED, BG_DARK);
        if (!sp_n) text(r + 3, c + 2, "(no suggestions)", COMMENT, BG_DARK);
        for (int i = 0; i < sp_n; i++) {
            int rr = r + 3 + i / 3, cc = c + 2 + (i % 3) * cw;
            put(rr, cc, (CHAR16)('1' + i), ORANGE, BG_DARK);
            textn(rr, cc + 2, sp_sug[i], cw - 3, FG, BG_DARK);
        }
        textn(r + h - 2, c + 2, "1-9 change  a add  i skip  I skip all  c type  Esc stop", w - 4, COMMENT, BG_DARK);
    }
    // the : line: a box near the top (noice), with what's typed; / and ? stay at the bottom
    if (cmdline_on) {
        int bl = slen(cmdline + 1);
        if (cl_prompt == ':') {
            int w = mini(60, WW - 4), r = mini(5, maxi(1, H / 5)), c = (WW - w) / 2, iw = w - 6, off = bl > iw ? bl - iw : 0;
            box(r, c, 3, w, BLUE1, " Cmdline ", BLUE1);
            put(r + 1, c + 2, '>', BLUE1, BG_DARK);
            text(r + 1, c + 4, cmdline + 1 + off, FG, BG_DARK);
            cur_hw = 1; cur_r = r + 1; cur_c = c + 4 + bl - off;
        } else {
            int off = bl > WW - 3 ? bl - (WW - 3) : 0;
            fill(H - 1, 0, WW, FG, BG);
            put(H - 1, 0, (u8)cl_prompt, YELLOW, BG);
            text(H - 1, 1, cmdline + 1 + off, FG, BG);
            cur_hw = 1; cur_r = H - 1; cur_c = 1 + bl - off;
        }
    }
}

static void render(void) {
    con_size(&W, &H);
    if (W > MAXW) W = MAXW;
    if (H > MAXH) H = MAXH;
    WW = W - 1;
    for (int r = 0; r < H; r++) fill(r, 0, WW, FG, BG);
    if (dash) draw_dash(); else draw_text();
    draw_status();
    draw_overlays();
    for (int r = 0; r < H; r++) draw_row(r);
    con_attr(at(FG, BG));
    if (cur_hw && cur_r >= 0) { con_goto(mini(cur_c, WW - 1), cur_r); con_cursor(1); }
    else con_cursor(0);
}

// ================================================================ the command line
static char hist[2][20][400];
static int nhist[2];
// Reads a line after prompt (':' '/' '?'); returns 0 if Esc.
static int read_line(int prompt, char *out, int max, const char *start) {
    int h = prompt == ':' ? 0 : 1, hp = nhist[h];
    scpy(out, start);
    for (;;) {
        cmdline[0] = (char)prompt; scpy(cmdline + 1, out);
        cmdline_on = 1; cl_prompt = prompt;
        if (prompt != ':') { int m = mini(slen(out), 190); memcpy(inc_pat, out, (UINTN)m); inc_pat[m] = 0; }   // incsearch
        int k = next_key();
        int n = slen(out);
        if (k == ESC) { cmdline_on = 0; return 0; }
        if (k == '\r' || k == '\n') break;
        if (k == '\b') { if (!n) { cmdline_on = 0; return 0; } out[n - 1] = 0; continue; }
        if (k == CTRL('u')) { out[0] = 0; continue; }
        if (k == CTRL('w')) { while (n > 0 && out[n - 1] == ' ') n--; while (n > 0 && out[n - 1] != ' ') n--; out[n] = 0; continue; }
        if (k == K_UP && hp > 0) { scpy(out, hist[h][--hp]); continue; }
        if (k == K_DOWN) { if (hp < nhist[h] - 1) scpy(out, hist[h][++hp]); else { hp = nhist[h]; out[0] = 0; } continue; }
        if (k == CTRL('r')) { int g = next_key(); Reg *r = &R[ridx(g)]; for (int i = 0; r->s && i < r->n && n < max - 1; i++) if (r->s[i] != '\n') out[n++] = r->s[i]; out[n] = 0; continue; }
        if (k >= 32 && k < 127 && n < max - 1) { out[n] = (char)k; out[n + 1] = 0; }
    }
    cmdline_on = 0;
    if (out[0]) {
        if (nhist[h] == 20) { memmove(hist[h][0], hist[h][1], sizeof hist[h][0] * 19); nhist[h]--; }
        scpy(hist[h][nhist[h]++], out);
    }
    return 1;
}

// ================================================================ files
static void set_lang(void) {
    int n = slen(fname);
    lang = (n > 2 && (sieq(fname + n - 2, ".c") || sieq(fname + n - 2, ".h"))) ? 1 : (n > 4 && sieq(fname + n - 4, ".bas")) ? 2 :
           (n > 4 && sieq(fname + n - 4, ".lua")) ? 3 : 0;
}
// Recent files: /home/.tvim-recent, newest first, full paths ("/home/notes.txt").
enum { NRECENT = 30 };
static int recent_read(char (*items)[300]) {
    UINTN n;
    char *d = read_file("/home/.tvim-recent", &n);
    if (!d) return 0;
    int k = 0, a = 0;
    for (int i = 0; i <= (int)n && k < NRECENT; i++)
        if (i == (int)n || d[i] == '\n') {
            int m = mini(i - a, 299);
            if (m > 0) { memcpy(items[k], d + a, (UINTN)m); items[k][m] = 0; if (items[k][m - 1] == '\r') items[k][m - 1] = 0; k++; }
            a = i + 1;
        }
    free(d);
    return k;
}
static void recent_add(const char *name) {
    static char items[NRECENT][300];
    char full[300];
    full_path(name, full);
    for (char *p = full; *p; p++) if (*p == '\\') *p = '/';
    if (!full[0]) return;
    int n = recent_read(items), o = 0;
    char *out = malloc(NRECENT * 301 + 1);
    scpy(out, full); o = slen(full); out[o++] = '\n';
    for (int i = 0, kept = 1; i < n && kept < NRECENT; i++)
        if (!seq(items[i], full)) { scpy(out + o, items[i]); o += slen(items[i]); out[o++] = '\n'; kept++; }
    write_file("/home/.tvim-recent", out, (UINTN)o);
    free(out);
}
static int ts_locked;                                       // :set ts= in .tvimrc: don't guess it per file
static void guess_indent(void) {                            // 4 spaces, 2 spaces or tabs, from the file
    int two = 0, four = 0, tabs = 0;
    for (int r = 0; r < nl; r++) {
        if (blank_line(r)) continue;
        if (L[r].s[0] == '\t') { tabs++; continue; }
        int sp = indent_len(r);
        if (!sp) continue;
        if (sp % 4 == 2) two++; else if (sp % 4 == 0) four++;
    }
    if (tabs > two + four) { o_et = 0; if (!ts_locked) o_ts = 4; return; }
    if (ts_locked) return;
    if (four && !two) o_ts = 4; else if (two) o_ts = 2;
}
static int load(const char *name) {
    int k = kind(name);
    if (k == 2) { char t[400]; err(sf(t, "\"%s\" is a directory", name)); return 0; }
    for (int i = 0; i < nund; i++) free(und[i].s);
    for (int i = 0; i < nred; i++) free(red[i].s);
    nund = nred = clean_at = 0;
    scpy(fname, name);
    set_lang();
    dash = 0;
    cy = cx = top = left = 0;
    char t[400];
    if (k != 1) { buffer_from("", 0); say(sf(t, "\"%s\" [New]", name)); return 1; }
    UINTN n;
    char *d = read_file(name, &n);
    if (!d) { buffer_from("", 0); err(sf(t, "Can't read \"%s\"", name)); return 0; }
    int m = (int)n;
    if (m && d[m - 1] == '\n') m--;
    if (m && d[m - 1] == '\r') m--;
    buffer_from(d, m);
    free(d);
    guess_indent();
    recent_add(name);
    say(sf(t, "\"%s\" %dL, %dB", name, nl, (int)n));
    return 1;
}
static int write_to(const char *name, int r1, int r2) {
    char t[400];
    if (!name[0]) { err("E32: No file name"); return 0; }
    int n;
    char *s = join_lines(r1, r2, 1, &n);
    if (r1 == 0 && r2 == nl - 1 && nl == 1 && !len(0)) n = 0;
    int ok = write_file(name, s, (UINTN)n);
    free(s);
    if (!ok) { err(is_protected(name) ? "Can't write: /EFI and /boot are protected (they make the USB stick boot)" : sf(t, "Can't write \"%s\" (is the stick full or write-protected?)", name)); return 0; }
    say(sf(t, "\"%s\" %dL, %dB written", name, r2 - r1 + 1, n));
    return 1;
}
static void run_outside(const char *prog, const char *args_) {     // runs a program, then back
    con_palette(0);
    con_attr(0x07); con_clear(); con_cursor(1);
    if (!run_program(prog, args_, 0, 0)) print("tvim: no program called %s\n", prog);
    con_attr(0x0b); print("\nPress any key to go back to tvim"); con_attr(0x07);
    flush();
    getkey();
    themed = con_palette(theme);
    redraw_all();
}
static void dictate_restore(void) { themed = con_palette(theme); redraw_all(); }   // after dictation started micd or whisperd

// ================================================================ : commands
static const char *skip_sp(const char *p) { while (*p == ' ') p++; return p; }
// One address: N . $ 'x /pat/ ?pat? with +N -N after it. Returns 0 if there's none here.
static int parse_addr(const char **pp, int *out) {
    const char *p = skip_sp(*pp);
    int r = -1;
    if (is_digit(*p)) { r = 0; while (is_digit(*p)) r = r * 10 + *p++ - '0'; r--; }
    else if (*p == '.') { r = cy; p++; }
    else if (*p == '$') { r = nl - 1; p++; }
    else if (*p == '\'' && p[1]) {
        int m = p[1];
        if (m == '<' && vis_set) r = vis_a.r;
        else if (m == '>' && vis_set) r = vis_b.r;
        else if (m >= 'a' && m <= 'z' && mark_set[m - 'a']) r = marks[m - 'a'].r;
        else { err("E20: Mark not set"); return -1; }
        p += 2;
    } else if (*p == '/' || *p == '?') {
        int d = *p == '/' ? 1 : -1, dl = *p++;
        char pat[200]; int n = 0;
        while (*p && *p != dl && n < 199) { if (*p == '\\' && p[1] == dl) p++; pat[n++] = *p++; }
        pat[n] = 0;
        if (*p == dl) p++;
        if (n) scpy(last_pat, pat);
        Pos at;
        if (!search(last_pat, d, (Pos){ cy, d > 0 ? len(cy) : 0 }, &at, 0)) return -1;
        r = at.r;
    } else if (*p != '+' && *p != '-') return 0;
    if (r < 0) r = cy;
    while (*p == '+' || *p == '-') {
        int s = *p++ == '+' ? 1 : -1, v = 0, any = 0;
        while (is_digit(*p)) { v = v * 10 + *p++ - '0'; any = 1; }
        r += s * (any ? v : 1);
    }
    *out = r;
    *pp = p;
    return 1;
}
static void do_ex(const char *line);
static void normal(void);
static int substitute(int r1, int r2, const char *p, int *lines_changed) {    // s/pat/rep/flags
    char dl = *p++, pat[200], rep[300];
    int n = 0;
    while (*p && *p != dl && n < 199) { if (*p == '\\' && p[1] == dl) p++; else if (*p == '\\' && p[1]) pat[n++] = *p++; pat[n++] = *p++; }
    pat[n] = 0;
    if (*p == dl) p++;
    n = 0;
    while (*p && *p != dl && n < 299) { if (*p == '\\' && p[1] == dl) p++; else if (*p == '\\' && p[1]) rep[n++] = *p++; rep[n++] = *p++; }
    rep[n] = 0;
    if (*p == dl) p++;
    int global = 0, ic = -1;
    for (; *p; p++) { if (*p == 'g') global = 1; if (*p == 'i') ic = 1; if (*p == 'I') ic = 0; }
    if (pat[0]) scpy(last_pat, pat);
    if (!last_pat[0]) { err("E35: No previous regular expression"); return -1; }
    set_case(last_pat);
    if (ic >= 0) re_ic = ic;
    int subs = 0, lines = 0;
    for (int r = r1; r <= r2 && r < nl; r++) {
        int from = 0, any = 0, end, guard = 0;
        for (;;) {
            if (from > len(r) || guard++ > 10000) break;
            int m = re_find(last_pat, L[r].s ? L[r].s : "", len(r), from, &end);
            if (m < 0) break;
            // the replacement: & is the match, \& a real &, \t a tab, \r or \n a new line
            char out[1024]; int o = 0;
            for (int i = 0; rep[i] && o < 1000; i++) {
                if (rep[i] == '&') { for (int k = m; k < end && o < 1000; k++) out[o++] = L[r].s[k]; }
                else if (rep[i] == '\\' && rep[i + 1]) { i++; out[o++] = rep[i] == 't' ? '\t' : (rep[i] == 'r' || rep[i] == 'n') ? '\n' : rep[i]; }
                else out[o++] = rep[i];
            }
            del_text((Pos){ r, m }, (Pos){ r, end });
            Pos e = ins_text((Pos){ r, m }, out, o);
            int nls = e.r - r;
            subs++; any = 1;
            r += nls; r2 += nls;
            from = e.c + (end == m ? 1 : 0);
            cy = r; cx = m;
            if (!global) break;
        }
        lines += any;
    }
    if (!subs) { char t[260]; err(sf(t, "E486: Pattern not found: %s", last_pat)); return 0; }
    *lines_changed = lines;
    return subs;
}
static void do_ex(const char *line) {
    const char *p = skip_sp(line);
    char t[500];
    while (*p == ':') p++;
    int r1 = cy, r2 = cy, ranged = 0;
    if (*p == '%') { r1 = 0; r2 = nl - 1; ranged = 2; p++; }
    else {
        int a;
        int got = parse_addr(&p, &a);
        if (got < 0) return;
        if (got) {
            r1 = r2 = a; ranged = 1;
            p = skip_sp(p);
            if (*p == ',' || *p == ';') {
                p++;
                int b;
                int g2 = parse_addr(&p, &b);
                if (g2 < 0) return;
                if (g2) { r2 = b; ranged = 2; }
            }
        }
    }
    if (r1 > r2) { int x = r1; r1 = r2; r2 = x; }
    if (r1 < 0 || r2 >= nl) { err("E16: Invalid range"); return; }
    p = skip_sp(p);
    char cmd[32]; int n = 0;
    if (*p == '!' || *p == '&' || *p == '<' || *p == '>' || *p == '=') cmd[n++] = *p++;
    else while (((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) && n < 31) cmd[n++] = *p++;
    cmd[n] = 0;
    int bang = 0;
    if (*p == '!' && cmd[0] != '!') { bang = 1; p++; }
    const char *arg = skip_sp(p);

    if (!cmd[0]) { if (ranged) { jumped_from((Pos){ cy, cx }); cy = r2; cx = first_nb(cy); } return; }
#define IS(a, b) (seq(cmd, a) || seq(cmd, b))
    if (IS("w", "write") || IS("wq", "x") || seq(cmd, "xit") || seq(cmd, "exit") || seq(cmd, "wa") || seq(cmd, "up") || seq(cmd, "update")) {
        int all = ranged == 0, quit = cmd[0] == 'x' || seq(cmd, "wq") || seq(cmd, "exit");
        if (!fname[0] && arg[0]) { scpy(fname, arg); set_lang(); }
        const char *to = arg[0] ? arg : fname;
        if ((cmd[0] == 'x' || cmd[0] == 'u' || seq(cmd, "exit")) && !dirty() && !arg[0]) { if (quit) quit_now = 1; return; }
        if (!write_to(to, all ? 0 : r1, all ? nl - 1 : r2)) return;
        if (seq(to, fname) && all) clean_at = nund;
        if (quit) quit_now = 1;
        (void)bang;
        return;
    }
    if (IS("q", "quit") || seq(cmd, "qa") || seq(cmd, "qall") || seq(cmd, "cq")) {
        if (dirty() && !bang && !seq(cmd, "cq")) { err("E37: No write since last change (add ! to override)"); return; }
        quit_now = 1; return;
    }
    if (IS("e", "edit")) {
        if (dirty() && !bang) { err("E37: No write since last change (add ! to override)"); return; }
        if (!arg[0]) { if (!fname[0]) { err("E32: No file name"); return; } scpy(t, fname); load(t); return; }
        if (!valid_path(arg)) { err("Bad file name"); return; }
        load(arg); return;
    }
    if (IS("r", "read")) {
        if (!arg[0]) { err("E32: No file name"); return; }
        UINTN fn;
        char *d = read_file(arg, &fn);
        if (!d) { err(sf(t, "E484: Can't open file %s", arg)); return; }
        int m = (int)fn;
        if (m && d[m - 1] == '\n') m--;
        char *s = malloc((UINTN)m + 2);
        s[0] = '\n'; memcpy(s + 1, d, (UINTN)m);
        ins_text((Pos){ r2, len(r2) }, s, m + 1);
        free(s); free(d);
        cy = r2 + 1; cx = 0;
        return;
    }
    if (seq(cmd, "s") || seq(cmd, "substitute") || cmd[0] == '&') {
        static char last_s[300];
        const char *spec = arg;
        if (cmd[0] == '&' || !*arg) { if (!last_s[0]) { err("E35: No previous substitute"); return; } spec = last_s; }
        else scpy(last_s, arg);
        int lines = 0, subs = substitute(r1, r2, spec, &lines);
        nohl = 0;
        if (subs > 0 && (subs > 1 || lines > 1)) say(sf(t, "%d substitution%s on %d line%s", subs, subs > 1 ? "s" : "", lines, lines > 1 ? "s" : ""));
        clamp(0);
        return;
    }
    if (IS("d", "delete") || IS("y", "yank")) {
        int reg = '"';
        if (*arg && !is_digit(*arg)) reg = *arg++;
        arg = skip_sp(arg);
        if (is_digit(*arg)) { int c = 0; while (is_digit(*arg)) c = c * 10 + *arg++ - '0'; r1 = r2; r2 = mini(nl - 1, r1 + c - 1); }
        apply_op(cmd[0] == 'd' ? 'd' : 'y', (Pos){ r1, 0 }, (Pos){ r2, 0 }, 1, reg);
        clamp(0);
        return;
    }
    if (cmd[0] == '>' || cmd[0] == '<') {
        int times = 1;
        while (*arg == cmd[0]) { times++; arg++; }
        shift_lines(r1, r2, cmd[0] == '>' ? 1 : -1, times);
        cy = r2; cx = first_nb(cy);
        return;
    }
    if (IS("j", "join")) { cy = r1; join_lines_cmd(r1, ranged == 2 ? r2 - r1 + 1 : 2, !bang); return; }
    if (IS("m", "move") || IS("t", "co") || seq(cmd, "copy")) {
        int to, dummy = 0;
        const char *q = arg;
        if (!parse_addr(&q, &to)) { if (*q == '0') to = -1; else { err("E14: Invalid address"); return; } }
        (void)dummy;
        int nb;
        char *s = join_lines(r1, r2, 1, &nb);
        if (cmd[0] == 'm') {
            if (to >= r1 && to < r2) { free(s); err("E134: Cannot move a range of lines into itself"); return; }
            del_lines(r1, r2);
            if (to > r2) to -= r2 - r1 + 1;
        }
        if (to + 1 >= nl) { char *u = malloc((UINTN)nb + 1); u[0] = '\n'; memcpy(u + 1, s, (UINTN)nb - 1); ins_text((Pos){ nl - 1, len(nl - 1) }, u, nb); free(u); }
        else ins_text((Pos){ to + 1, 0 }, s, nb);
        free(s);
        cy = mini(nl - 1, to + 1 + (r2 - r1)); cx = first_nb(cy);
        return;
    }
    if (IS("g", "global") || IS("v", "vglobal")) {                          // :g/pat/cmd (:v: lines without it)
        int inv = cmd[0] == 'v' || bang;
        char dl = *arg++, pat[200];
        int m = 0;
        while (*arg && *arg != dl && m < 199) { if (*arg == '\\' && arg[1] == dl) arg++; pat[m++] = *arg++; }
        pat[m] = 0;
        if (*arg == dl) arg++;
        if (pat[0]) scpy(last_pat, pat);
        char sub[300];
        scpy(sub, *arg ? arg : "p");
        if (ranged == 0) { r1 = 0; r2 = nl - 1; }
        set_case(last_pat);
        // mark the lines first (a lines' text can change as we go), then visit them
        u8 *hit = malloc((UINTN)nl + 1);
        memset(hit, 0, (UINTN)nl + 1);
        int count = 0, end;
        for (int r = r1; r <= r2; r++) { int f = re_find(last_pat, L[r].s ? L[r].s : "", len(r), 0, &end) >= 0; if (f != inv) { hit[r] = 1; count++; } }
        int done = 0;
        if (seq(sub, "d")) {
            for (int r = r2; r >= r1; r--) if (hit[r]) { del_lines(r, r); done++; }
            cy = mini(r1, nl - 1); cx = first_nb(cy);
            say(sf(t, "%d fewer lines", done));
        } else if (seq(sub, "p") || seq(sub, "print")) {
            say(sf(t, "%d matching lines", count));
        } else {
            for (int r = r1, shift = 0; r <= r2; r++)
                if (hit[r] && r + shift >= 0 && r + shift < nl) { cy = r + shift; cx = 0; int before = nl; do_ex(sub); shift += nl - before; }
        }
        free(hit);
        nohl = 0;
        clamp(0);
        return;
    }
    if (seq(cmd, "set") || seq(cmd, "se")) {
        const char *q = arg;
        if (!*q) { say(sf(t, "  ts=%d  %s  %s  %s  %s  %s  %s", o_ts, o_nu ? "number" : "nonumber", o_ic ? "ignorecase" : "noignorecase", o_et ? "expandtab" : "noexpandtab", o_ai ? "autoindent" : "noautoindent", o_hls ? "hlsearch" : "nohlsearch", o_list ? "list" : "nolist")); return; }
        while (*q) {
            char opt[40]; int k = 0;
            while (*q && *q != ' ' && k < 39) opt[k++] = *q++;
            opt[k] = 0;
            q = skip_sp(q);
            int on = 1; const char *o = opt;
            if (o[0] == 'n' && o[1] == 'o') { on = 0; o += 2; }
            int inv = 0;
            if (k && opt[k - 1] == '!') { inv = 1; opt[k - 1] = 0; }
#define FLAG(a, b, var) if (seq(o, a) || seq(o, b)) { var = inv ? !var : on; continue; }
            FLAG("nu", "number", o_nu)
            FLAG("ic", "ignorecase", o_ic)
            FLAG("scs", "smartcase", o_scs)
            FLAG("et", "expandtab", o_et)
            FLAG("ai", "autoindent", o_ai)
            FLAG("hls", "hlsearch", o_hls)
            FLAG("list", "list", o_list)
            FLAG("rnu", "relativenumber", o_rnu)
            FLAG("cul", "cursorline", o_cul)
            FLAG("spell", "spell", o_spell)
            // name=value: ts tabstop sw shiftwidth sts softtabstop all set the one tab width
            char name[40]; int nn = 0;
            const char *d = o;
            while (*d && *d != '=' && nn < 39) name[nn++] = *d++;
            name[nn] = 0;
            if (*d == '=' && on && (seq(name, "ts") || seq(name, "tabstop") || seq(name, "sw") || seq(name, "shiftwidth") ||
                                    seq(name, "sts") || seq(name, "softtabstop"))) {
                int v = 0, any = 0;
                for (d++; is_digit(*d); d++) { v = v * 10 + *d - '0'; any = 1; }
                if (!any || *d || v < 1 || v > 16) { err(sf(t, "E521: Number from 1 to 16 required: %s", opt)); return; }
                o_ts = v; ts_locked = 1;
                continue;
            }
            err(sf(t, "E518: Unknown option: %s", opt));
            return;
        }
        return;
    }
    if (seq(cmd, "syntax") || seq(cmd, "sy")) { o_syn = !seq(arg, "off"); return; }
    if (seq(cmd, "noh") || seq(cmd, "nohlsearch")) { nohl = 1; return; }
    if (seq(cmd, "spellcheck") || seq(cmd, "spellc")) { check_file(); return; }
    if (seq(cmd, "dictate") || seq(cmd, "dic")) { dictate_in(0); return; }
    if (seq(cmd, "say")) { read_here(); return; }
    if (cmd[0] == '!') {
        char prog[64]; int k = 0;
        while (*arg && *arg != ' ' && k < 63) prog[k++] = *arg++;
        prog[k] = 0;
        if (!prog[0]) { err("E471: Argument required"); return; }
        run_outside(prog, skip_sp(arg));
        return;
    }
    if (seq(cmd, "run") || seq(cmd, "make")) {
        int fl = slen(fname);
        int c = fl > 2 && sieq(fname + fl - 2, ".c"), b = fl > 4 && sieq(fname + fl - 4, ".bas"),
            l = fl > 4 && sieq(fname + fl - 4, ".lua");
        if (!c && !b && !l) { err(":run runs .c files (tcc), .bas files (basic) and .lua files (lua)"); return; }
        if (dirty() && !write_to(fname, 0, nl - 1)) return;
        clean_at = nund;
        run_outside(c ? "tcc" : b ? "basic" : "lua", fname);
        return;
    }
    if (IS("h", "help")) { run_outside("more", "/man/tvim.txt"); return; }
    if (cmd[0] == '=') { say(sf(t, "%d", ranged ? r2 + 1 : nl)); return; }
    if (seq(cmd, "f") || seq(cmd, "file")) { if (*arg) { scpy(fname, arg); set_lang(); } say(sf(t, "\"%s\"%s %d lines", fname[0] ? fname : "[No Name]", dirty() ? " [Modified]" : "", nl)); return; }
    if (seq(cmd, "u") || seq(cmd, "undo")) { undo_redo(0); return; }
    if (seq(cmd, "red") || seq(cmd, "redo")) { undo_redo(1); return; }
    if (seq(cmd, "normal") || seq(cmd, "norm")) {
        if (in_norm) { err("E192: :normal inside :normal"); return; }
        int keys[400], k = 0;
        for (const char *q = arg; *q && k < 400; q++) keys[k++] = (u8)*q;
        // run the keys now, on each line of the range (or the cursor's line), each run on its
        // own: keys already queued (a macro, a .) wait until it's done
        static int saved[KEYS];
        int nsaved = qn;
        memcpy(saved, queue, sizeof(int) * (UINTN)qn);
        qn = 0;
        in_norm = 1;
        for (int r = r1; r <= r2 && r < nl; r++) {
            if (ranged) { cy = r; cx = 0; }
            int before = nl;
            push_keys(keys, k);
            while (qn && !quit_now) normal();
            mode = 'n';
            r += nl - before;                               // lines the keys added or deleted
            r2 += nl - before;
        }
        in_norm = 0;
        memcpy(queue, saved, sizeof(int) * (UINTN)nsaved);
        qn = nsaved;
        clamp(0);
        return;
    }
    if (seq(cmd, "marks")) {
        char *o = t; o[0] = 0;
        for (int i = 0; i < 26; i++) if (mark_set[i]) { char m[40]; scat(t, sf(m, " %c:%d", 'a' + i, marks[i].r + 1)); }
        say(t[0] ? t : "No marks set");
        (void)o;
        return;
    }
    if (seq(cmd, "reg") || seq(cmd, "registers") || seq(cmd, "di") || seq(cmd, "display")) {
        t[0] = 0;
        for (int i = 0; i < 28; i++) if (R[i].s) {
            char m[60]; int k = 0;
            m[k++] = ' '; m[k++] = i == 0 ? '"' : i == 27 ? '0' : (char)('a' + i - 1); m[k++] = ':';
            for (int j = 0; j < R[i].n && j < 12; j++) m[k++] = R[i].s[j] == '\n' ? '|' : R[i].s[j];
            m[k] = 0;
            if (slen(t) + k < 480) scat(t, m);
        }
        say(t[0] ? t : "All registers are empty");
        return;
    }
    err(sf(t, "E492: Not an editor command: %s", line));
#undef IS
}

// ================================================================ visual mode
static void visual(int vm) {
    vstart = (Pos){ cy, cx };
    mode = vm;
    for (;;) {
        int count = 0, reg = '"', k = next_key();
        while (k == '"' || (is_digit(k) && (k != '0' || count))) {
            if (k == '"') { reg = next_key(); k = next_key(); continue; }
            count = count * 10 + k - '0'; k = next_key();
        }
        int has = count > 0;
        if (!count) count = 1;
        if (k == ESC || k == CTRL('c') || k == mode) break;
        if (k == 'v' || k == 'V' || k == CTRL('v')) { mode = k; continue; }
        if (k == 'o' || k == 'O') { Pos t = vstart; vstart = (Pos){ cy, cx }; cy = t.r; cx = t.c; set_want(); continue; }
        Pos a = vstart, b = { cy, cx };
        if (pos_lt(b, a)) { Pos t = a; a = b; b = t; }
        if (k == CTRL('s')) { if (fname[0]) do_ex("w"); break; }
        if (k == 'g') {                                     // gc: comment the lines; else a g motion
            int k2 = next_key();
            if (k2 == 'c') { vis_a = a; vis_b = b; vis_set = 1; mode = 'n'; comment_lines(a.r, b.r); cy = a.r; cx = first_nb(cy); break; }
            push_keys(&k2, 1);
        }
        if (k == 'i' || k == 'a') {                         // a text object grows the selection
            int k2 = next_key(), lw;
            Pos ta, tb;
            if (textobj(k, k2, count, &ta, &tb, &lw)) {
                vstart = ta;
                if (lw) { mode = 'V'; cy = tb.r; }
                else { back(&tb); cy = tb.r; cx = tb.c; }
            }
            continue;
        }
        if (k == ':') {
            vis_a = a; vis_b = b; vis_set = 1;
            mode = 'n';
            char line[400];
            if (read_line(':', line, 380, "'<,'>")) do_ex(line);
            return;
        }
        int is_op = 1, op = 0;
        switch (k) {
        case 'd': case 'x': case K_DEL: op = 'd'; break;
        case 'y': op = 'y'; break;
        case 'c': case 's': op = 'c'; break;
        case '>': op = '>'; break;
        case '<': op = '<'; break;
        case '~': op = '~'; break;
        case 'u': op = 'u'; break;
        case 'U': op = 'U'; break;
        case 'J': case 'r': case 'p': case 'P': case 'I': case 'A': case 'D': case 'X': case 'Y': case 'C': case 'S': case 'R': op = k; break;
        default: is_op = 0;
        }
        if (!is_op) {
            Pos q; int lw, incl;
            if (motion(k, count, has, &q, &lw, &incl)) {
                cy = q.r; cx = q.c;
                if (k != 'j' && k != 'k' && k != K_UP && k != K_DOWN && k != '$') set_want();
                clamp(0);
            }
            continue;
        }
        vis_a = a; vis_b = b; vis_set = 1;
        int vm2 = mode;
        mode = 'n';
        if (op == 'D' || op == 'X' || op == 'Y' || op == 'C' || op == 'S' || op == 'R') {        // whole lines
            if (vm2 == CTRL('v') && (op == 'D' || op == 'X' || op == 'C')) {                     // to the end of each line
                int c1 = mini(vcol(vstart.r, vstart.c), vcol(cy, cx));
                for (int r = a.r; r <= b.r; r++) { int c = col_at(r, c1, 1); if (c < len(r)) del_text((Pos){ r, c }, (Pos){ r, len(r) }); }
                cy = a.r; cx = col_at(cy, c1, 0);
                if (op == 'C') { cx = col_at(cy, c1, 1); insert_mode(1, 0); }
                break;
            }
            apply_op(op == 'Y' ? 'y' : (op == 'C' || op == 'S' || op == 'R') ? 'c' : 'd', (Pos){ a.r, 0 }, (Pos){ b.r, 0 }, 1, reg);
            break;
        }
        if (op == 'J') { cy = a.r; join_lines_cmd(a.r, b.r - a.r + 1 < 2 ? 2 : b.r - a.r + 1, 1); break; }
        if (vm2 == CTRL('v')) {                             // block mode
            int v1 = vcol(vstart.r, vstart.c), v2 = vcol(cy, cx);
            if (v1 > v2) { int t = v1; v1 = v2; v2 = t; }
            if (op == 'I' || op == 'A' || op == 'c') {
                int col_v = op == 'A' ? v2 + 1 : v1;
                if (op == 'c') {
                    for (int r = a.r; r <= b.r; r++) { int c1 = col_at(r, v1, 1), c2 = col_at(r, v2 + 1, 1); if (c1 < len(r)) del_text((Pos){ r, c1 }, (Pos){ r, c2 }); }
                }
                cy = a.r;
                cx = col_at(cy, col_v, 1);
                if (op == 'A' && vcol(cy, len(cy)) < col_v) { char sp[400]; int pad = mini(col_v - vcol(cy, len(cy)), 399); memset(sp, ' ', (UINTN)pad); ins_text((Pos){ cy, len(cy) }, sp, pad); cx = len(cy); }
                insert_mode(1, 0);
                int ok = itext_clean;
                for (int i = 0; i < itn; i++) if (itext[i] == '\n') ok = 0;
                if (ok && itn)
                    for (int r = a.r + 1; r <= b.r; r++) {
                        int c = col_at(r, col_v, 1);
                        if (vcol(r, len(r)) < col_v) {
                            if (op == 'I') continue;                // too short to reach the block
                            char sp[400]; int pad = mini(col_v - vcol(r, len(r)), 399); memset(sp, ' ', (UINTN)pad); ins_text((Pos){ r, len(r) }, sp, pad); c = len(r);
                        }
                        ins_text((Pos){ r, c }, itext, itn);
                    }
                cy = a.r; cx = col_at(cy, col_v, 0);
                break;
            }
            if (op == 'r') {
                int c = next_key();
                if (c >= 32 && c < 127) for (int r = a.r; r <= b.r; r++) { will_change(); for (int i = col_at(r, v1, 1); i < len(r) && vcol(r, i) <= v2; i++) L[r].s[i] = (char)c; }
                cy = a.r; cx = col_at(cy, v1, 0);
                break;
            }
            if (op == 'p' || op == 'P') break;
            // y d > < ~ u U on the block
            char *buf = malloc((UINTN)((b.r - a.r + 1) * (v2 - v1 + 2)) + 1);
            int bn = 0;
            for (int r = a.r; r <= b.r; r++) {
                int c1 = col_at(r, v1, 1), c2 = col_at(r, v2 + 1, 1);
                if (c2 > len(r)) c2 = len(r);
                if (c1 > c2) c1 = c2;
                memcpy(buf + bn, L[r].s + c1, (UINTN)(c2 - c1)); bn += c2 - c1;
                if (r < b.r) buf[bn++] = '\n';
                if (op == 'd') del_text((Pos){ r, c1 }, (Pos){ r, c2 });
                else if (op == '~' || op == 'u' || op == 'U') case_range(op, r, c1, c2);
            }
            if (op == 'y' || op == 'd') reg_store(reg, buf, bn, 2, op == 'y');
            if (op == '>' || op == '<') shift_lines(a.r, b.r, op == '>' ? 1 : -1, count);
            free(buf);
            cy = a.r; cx = col_at(cy, v1, 0);
            if (op == 'y') { char t[60]; say(sf(t, "block of %d lines yanked", b.r - a.r + 1)); }
            break;
        }
        int lw = vm2 == 'V';
        Pos e = b;
        if (!lw) { e.c++; if (e.c > len(e.r) && e.r + 1 < nl && b.c >= len(b.r)) { e.r++; e.c = 0; } }
        if (op == 'r') {
            int c = next_key();
            if (c >= 32 && c < 127) for (int r = a.r; r <= b.r; r++) {
                int c1 = lw || r > a.r ? 0 : a.c, c2 = lw || r < b.r ? len(r) : mini(len(r), b.c + 1);
                will_change();
                for (int i = c1; i < c2; i++) L[r].s[i] = (char)c;
            }
            cy = a.r; cx = lw ? 0 : a.c;
            break;
        }
        if (op == 'p' || op == 'P') {                       // paste over the selection
            Reg keep = R[ridx(reg)];
            char *copy = keep.s ? malloc((UINTN)keep.n + 1) : 0;
            if (copy) memcpy(copy, keep.s, (UINTN)keep.n);
            apply_op('d', a, lw ? (Pos){ b.r, 0 } : e, lw, '"');
            if (copy) {                                     // put the old register text in a scratch slot ("z), then back
                Reg save = R[26];
                R[26] = (Reg){ copy, keep.n, keep.type };
                int after = 0;
                if (lw) { if (a.r >= nl) { cy = nl - 1; after = 1; } else cy = a.r; }
                else { cy = a.r; cx = a.c; if (cx >= len(cy) && len(cy)) { cx = len(cy) - 1; after = 1; } }
                put_reg('z', after, count);
                R[26] = save;
                free(copy);
            }
            break;
        }
        if (op == 'I') { cy = a.r; cx = lw ? indent_len(cy) : a.c; insert_mode(1, 0); break; }
        if (op == 'A') { cy = b.r; cx = lw ? len(cy) : mini(len(cy), b.c + 1); insert_mode(1, 0); break; }
        apply_op(op, a, lw ? (Pos){ b.r, 0 } : e, lw, reg);
        if (op == '>' || op == '<') { for (int i = 1; i < count; i++) shift_lines(a.r, b.r, op == '>' ? 1 : -1, 1); }
        if (op == 'y' && lw && b.r > a.r) { char t[60]; say(sf(t, "%d lines yanked", b.r - a.r + 1)); }
        break;
    }
    if (mode != 'i') mode = 'n';
    if (!vis_set || pos_lt((Pos){ 0, 0 }, (Pos){ 0, 0 })) {}
    clamp(0);
    set_want();
}

// ================================================================ Space (which-key), the picker, the start screen
static void new_buffer(void) {
    for (int i = 0; i < nund; i++) free(und[i].s);
    for (int i = 0; i < nred; i++) free(red[i].s);
    nund = nred = clean_at = 0;
    buffer_from("", 0);
    fname[0] = 0; lang = 0;
    cy = cx = top = left = 0;
}
static int may_leave(void) {
    if (dirty()) { err("E37: No write since last change (save with :w, or :e! to throw it away)"); return 0; }
    return 1;
}
// A list to choose from, narrowed by typing (snacks.nvim's picker): 1 and *out if one was chosen.
static int pick(const char *title, char (*items)[300], int n, char *out) {
    pk_items = items; pk_sel = 0; pk_filter[0] = 0;
    sf(pk_title, " %s ", title);
    pk_on = 1;
    int ok = 0;
    for (;;) {
        pk_shown = 0;
        for (int i = 0; i < n && pk_shown < mini(64, H - 8); i++)
            if (!pk_filter[0] || fuzzy(items[i], pk_filter, 0) != NO_MATCH) pk_show[pk_shown++] = i;
        if (pk_sel >= pk_shown) pk_sel = maxi(0, pk_shown - 1);
        int k = next_key(), fl = slen(pk_filter);
        if (k == ESC || k == CTRL('c')) break;
        if (k == '\r' || k == '\n') { if (pk_shown) { scpy(out, items[pk_show[pk_sel]]); ok = 1; } break; }
        if (k == K_DOWN || k == CTRL('n')) { if (pk_sel + 1 < pk_shown) pk_sel++; continue; }
        if (k == K_UP || k == CTRL('p') || k == CTRL('k')) { if (pk_sel > 0) pk_sel--; continue; }
        if (k == '\b') { if (fl) pk_filter[fl - 1] = 0; pk_sel = 0; continue; }
        if (k >= 32 && k < 127 && fl < 90) { pk_filter[fl] = (char)k; pk_filter[fl + 1] = 0; pk_sel = 0; }
    }
    pk_on = 0;
    return ok;
}
static void open_recent(void) {
    static char items[NRECENT][300];
    int n = recent_read(items);
    if (!n) { say("No recent files yet"); return; }
    char f[300];
    if (pick("Recent Files", items, n, f) && may_leave()) load(f);
}
static void find_file(void) { char line[400]; if (read_line(':', line, 380, "e ")) do_ex(line); }
// ---------------------------------------------------------------- spelling: ]s [s, z=, zg, the whole-file check
static int *cmt_before(void) {                              // each line's colour_line state at its start
    static u8 col[16384];
    int *st = malloc(sizeof(int) * (UINTN)(nl + 1)), c = 0;
    if (!st) return 0;
    for (int r = 0; r < nl; r++) { st[r] = c; if (len(r) <= (int)sizeof col) colour_line(r, col, &c); }
    return st;
}
static void spell_jump(int dir, int count) {               // ]s [s: the next (previous) misspelt word
    if (!spell_ready()) return;
    int *st = cmt_before();
    if (!st) return;
    static int ws[512][2];
    int r = cy, c = cx, wrapped = 0, found = 0;
    for (int t = 0; t < count; t++) {
        found = 0;
        for (int step = 0; step <= nl && !found; step++) {
            int row = ((r + dir * step) % nl + nl) % nl, s0 = st[row], k = line_bad(row, &s0, ws, 512);
            for (int j = 0; j < k && !found; j++) {
                int i = dir > 0 ? j : k - 1 - j, a = ws[i][0];
                if (step == 0 && (dir > 0 ? a <= c : a >= c)) continue;
                if (step == nl && (dir > 0 ? a > c : a < c)) continue;
                if (dir > 0 ? (row < r || step == nl) : (row > r || step == nl)) wrapped = 1;
                r = row; c = a; found = 1;
            }
        }
        if (!found) break;
    }
    free(st);
    if (!found) { say("No misspelt words"); return; }
    jumped_from((Pos){ cy, cx });
    cy = r; cx = c; set_want();
    if (wrapped) say(dir > 0 ? "search hit BOTTOM, continuing at TOP" : "search hit TOP, continuing at BOTTOM");
}
static int word_here(int *a, int *b) {                     // the word under the cursor, if it's one to check
    int n = len(cy), i = 0;
    while (n && spell_next_word(L[cy].s, n, i, a, b)) {
        if (cx >= *a && cx < *b) return 1;
        if (*a > cx) break;
        i = *b;
    }
    return 0;
}
static void replace_word(int r, int a, int b, const char *s) {
    del_text((Pos){ r, a }, (Pos){ r, b });
    ins_text((Pos){ r, a }, s, slen(s));
    cy = r; cx = a; set_want();
}
static void spell_fix(void) {                               // z=: a list of what it might be
    if (!spell_ready()) return;
    int a, b;
    if (!word_here(&a, &b)) { err("No word to check under the cursor"); return; }
    char o[16][40], w[40], title[40];
    int n = spell_suggest(L[cy].s + a, b - a, o, 16);
    if (!n) { say("Sorry, no suggestions"); return; }
    static char items[16][300];
    for (int i = 0; i < n; i++) scpy(items[i], o[i]);
    int wl = mini(b - a, 20);
    memcpy(w, L[cy].s + a, (UINTN)wl); w[wl] = 0;
    sf(title, "Change \"%s\" to", w);
    char got[300];
    if (pick(title, items, n, got)) replace_word(cy, a, b, got);
}
static void spell_add(int keep) {                           // zg: into /home/.words; zG: until tvim ends
    if (!spell_ready()) return;
    int a, b;
    if (!word_here(&a, &b)) { err("No word to check under the cursor"); return; }
    char w[40], t[120];
    memcpy(w, L[cy].s + a, (UINTN)(b - a)); w[b - a] = 0;
    if (!keep) { spell_accept(w, b - a); say(sf(t, "Word '%s' accepted until tvim ends", w)); }
    else if (spell_save_word("/home/.words", w, b - a)) say(sf(t, "Word '%s' added to /home/.words", w));
    else err("Couldn't write /home/.words");
}
// :spellcheck (Space u S): every misspelt word from the top, one at a time, in a box
static void check_file(void) {
    if (!spell_ready()) return;
    static int ws[512][2];
    Pos start = { cy, cx };
    int changed = 0, seen = 0, stopped = 0, cmt = 0;
    for (int r = 0; r < nl && !stopped; r++) {
        int from = 0, c0 = cmt;
        for (;;) {
            int c = c0, k = line_bad(r, &c, ws, 512), i = 0;
            while (i < k && ws[i][0] < from) i++;
            if (i == k) { cmt = c; break; }
            int a = ws[i][0], b = ws[i][1];
            sp_r = r; sp_a = a; sp_b = b; cy = r; cx = a;
            memcpy(sp_word, L[r].s + a, (UINTN)(b - a)); sp_word[b - a] = 0;
            sp_n = spell_suggest(sp_word, b - a, sp_sug, 9);
            sp_on = 1; seen++;
            int key = next_key();
            sp_on = 0;
            snapped = 0;                                    // each change its own undo
            if ((key >= '1' && key < '1' + sp_n) || ((key == '\r' || key == '\n') && sp_n)) {
                const char *s = sp_sug[key >= '1' && key <= '9' ? key - '1' : 0];
                replace_word(r, a, b, s); from = a + slen(s); changed++;
            } else if (key == 'c') {
                char t[200];
                if (read_line('=', t, 100, "") && t[0]) { replace_word(r, a, b, t); from = a + slen(t); changed++; }
                else from = a;
            } else if (key == 'a') { spell_save_word("/home/.words", sp_word, b - a); from = b; }
            else if (key == 'I') { spell_accept(sp_word, b - a); from = b; }
            else if (key == 'i' || key == ' ') from = b;
            else if (key == ESC || key == 'q' || key == CTRL('c')) { stopped = 1; break; }
            else from = a;                                  // another key: ask again
        }
    }
    sp_r = -1;
    char t[80];
    if (stopped) { say(sf(t, "Spelling: stopped (%d changed)", changed)); return; }
    cy = start.r; cx = start.c; clamp(0); set_want();
    say(!seen ? "Spelling: no mistakes found" : sf(t, "Spelling: done, %d changed", changed));
}
static void act(int a) {
    char t[80];
    switch (a) {
    case 1: find_file(); break;
    case 2: if (may_leave()) { new_buffer(); dash = 0; insert_mode(1, 0); } break;
    case 3: open_recent(); break;
    case 4: if (may_leave()) load("/home/.tvimrc"); break;
    case 5: do_ex("qa"); break;
    case 6: o_nu = o_rnu = !(o_nu || o_rnu); say(sf(t, "%s Line Numbers", o_nu ? "Enabled" : "Disabled")); break;
    case 7: o_rnu = !o_rnu; if (o_rnu) o_nu = 1; say(sf(t, "%s Relative Number", o_rnu ? "Enabled" : "Disabled")); break;
    case 8: o_ig = !o_ig; say(sf(t, "%s Indent Guides", o_ig ? "Enabled" : "Disabled")); break;
    case 9: o_cul = !o_cul; say(sf(t, "%s Cursor Line", o_cul ? "Enabled" : "Disabled")); break;
    case 10: nohl = 1; redraw_all(); break;
    case 11: if (may_leave()) { new_buffer(); dash = 1; } break;
    case 12: do_ex("help"); break;
    case 13: { char line[400]; if (read_line(':', line, 380, "%s/")) do_ex(line); break; }
    case 14: if (fname[0]) do_ex("w"); else err("E32: No file name (:w name)"); break;
    case 15: o_spell = !o_spell; if (o_spell && !spell_ready()) o_spell = 0; else say(sf(t, "%s Spelling", o_spell ? "Enabled" : "Disabled")); break;
    case 16: check_file(); break;
    case 17: read_here(); break;
    }
}
// Space, then keys from leader_map; after a moment without one, which-key shows what's next.
static void leader(void) {
    wk_pre[0] = 0; wk_on = 0;
    for (;;) {
        int k = wk_on ? next_key() : next_key_ms(400);
        if (k < 0) { wk_on = 1; continue; }
        if (k == ESC || k == CTRL('c')) break;
        int pl = slen(wk_pre);
        if (k == '\b') { if (pl) wk_pre[pl - 1] = 0; else break; continue; }
        if (pl >= 6 || k < 32 || k >= 127) break;
        wk_pre[pl] = (char)k; wk_pre[pl + 1] = 0;
        const Map *hit = 0;
        for (const Map *m = leader_map; m->keys; m++) if (seq(m->keys, wk_pre)) hit = m;
        if (!hit) break;
        if (hit->act) { wk_on = 0; wk_pre[0] = 0; act(hit->act); return; }
    }
    wk_on = 0; wk_pre[0] = 0;
}
static void dash_key(void) {
    int k = next_key();
    switch (k) {
    case 'f': find_file(); break;
    case 'n': act(2); break;
    case 'r': open_recent(); break;
    case 'c': act(4); break;
    case 'h': do_ex("help"); break;
    case 'q': quit_now = 1; break;
    case ' ': leader(); break;
    case ':': { char line[400]; if (read_line(':', line, 380, "")) do_ex(line); break; }
    }
}

// ================================================================ normal mode
static int scroll_amount;
static void normal(void) {
    int count = 0, reg = '"', k = next_key();
    while (k == '"' || (is_digit(k) && (k != '0' || count))) {
        if (k == '"') { reg = next_key(); k = next_key(); continue; }
        count = count * 10 + k - '0';
        k = next_key();
    }
    int has = count > 0;
    if (!count) count = 1;
    int rows = H - 1;
    switch (k) {
    case ESC: nohl = 1; return;                             // LazyVim: Esc also clears the search's colours
    case ' ': leader(); return;                             // Space: the leader key (which-key)
    case CTRL('s'): if (fname[0]) do_ex("w"); else err("E32: No file name (:w name)"); return;
    case K_F4: dictate_in(0); return;
    case K_F6: read_here(); return;
    case ']': case '[': { int k2 = next_key(); if (k2 == 's') spell_jump(k == ']' ? 1 : -1, count); return; }
    case ':': {
        char line[400];
        if (read_line(':', line, 380, has ? (count == 1 ? "." : "") : "")) {
            if (has && count > 1) { char t[420]; sf(t, ".,.+%d%s", count - 1, line); do_ex(t); }
            else do_ex(line);
        }
        return;
    }
    case '/': case '?': {
        char pat[200];
        if (!read_line(k, pat, 190, "")) return;
        if (pat[0]) scpy(last_pat, pat);
        last_dir = k == '/' ? 1 : -1;
        nohl = 0;
        Pos q = { cy, cx };
        jumped_from(q);
        for (int i = 0; i < count; i++) if (!search(last_pat, last_dir, q, &q, 0)) return;
        cy = q.r; cx = q.c; set_want();
        return;
    }
    case 'i': case K_INS: insert_mode(count, 0); return;
    case 'a': if (len(cy)) cx++; insert_mode(count, 0); return;
    case 'I': cx = indent_len(cy); insert_mode(count, 0); return;
    case 'A': cx = len(cy); insert_mode(count, 0); return;
    case 'o': case 'O': {
        int in = o_ai ? indent_len(cy) : 0, n;
        char t[300];
        if (k == 'o') { t[0] = '\n'; n = 1 + mini(in, 290); memcpy(t + 1, L[cy].s, (UINTN)(n - 1)); Pos e = ins_text((Pos){ cy, len(cy) }, t, n); cy = e.r; cx = e.c; }
        else { n = mini(in, 290); memcpy(t, L[cy].s, (UINTN)n); t[n] = '\n'; ins_text((Pos){ cy, 0 }, t, n + 1); cx = n; }
        insert_mode(count, 0);
        return;
    }
    case 'R': insert_mode(count, 1); return;
    case 'v': case 'V': case CTRL('v'): visual(k); return;
    case 'x': case K_DEL: case 'X': {
        if (!len(cy)) return;
        Pos a = { cy, cx }, b = { cy, mini(len(cy), cx + count) };
        if (k == 'X') { if (!cx) return; a.c = maxi(0, cx - count); b.c = cx; }
        apply_op('d', a, b, 0, reg);
        clamp(0); set_want();
        return;
    }
    case 's': { Pos b = { cy, mini(len(cy), cx + count) }; apply_op('c', (Pos){ cy, cx }, b, 0, reg); return; }
    case 'S': apply_op('c', (Pos){ cy, 0 }, (Pos){ mini(nl - 1, cy + count - 1), 0 }, 1, reg); return;
    case 'C': case 'D': {
        int r2 = mini(nl - 1, cy + count - 1);
        apply_op(k == 'C' ? 'c' : 'd', (Pos){ cy, cx }, (Pos){ r2, len(r2) }, 0, reg);
        if (k == 'D') clamp(0);
        return;
    }
    case 'Y': apply_op('y', (Pos){ cy, 0 }, (Pos){ mini(nl - 1, cy + count - 1), 0 }, 1, reg); return;
    case 'd': case 'c': case 'y': case '>': case '<': op_pending(k, k, count, has, reg); return;
    case 'p': case 'P': put_reg(reg, k == 'p', count); set_want(); return;
    case 'J': join_lines_cmd(cy, count < 2 ? 2 : count, 1); return;
    case 'r': {
        int c = next_key();
        if (c == ESC || cx + count > len(cy)) return;
        if (c == '\r' || c == '\n') { del_text((Pos){ cy, cx }, (Pos){ cy, cx + count }); ins_text((Pos){ cy, cx }, "\n", 1); cy++; cx = 0; return; }
        will_change();
        for (int i = 0; i < count; i++) L[cy].s[cx + i] = (char)c;
        cx += count - 1;
        return;
    }
    case '~': {
        if (!len(cy)) return;
        int e = mini(len(cy), cx + count);
        case_range('~', cy, cx, e);
        cx = mini(e, len(cy) - 1); set_want();
        return;
    }
    case 'u': undo_redo(0); return;
    case CTRL('r'): undo_redo(1); return;
    case 'U': undo_redo(0); return;
    case '.': if (dotn) push_keys(dotk, dotn); return;
    case 'q':
        if (recording) { if (recn) recn--; int i = recording - 'a'; if (mac[i]) free(mac[i]); mac[i] = malloc(sizeof(int) * (UINTN)(recn + 1)); memcpy(mac[i], recbuf, sizeof(int) * (UINTN)recn); macn[i] = recn; recording = 0; return; }
        else { int r = next_key(); if (r >= 'a' && r <= 'z') { recording = r; recn = 0; } return; }
    case '@': {
        int r = next_key();
        if (r == '@') r = last_mac;
        if (r == ':') { if (nhist[0]) do_ex(hist[0][nhist[0] - 1]); return; }
        if (r < 'a' || r > 'z' || !mac[r - 'a']) return;
        last_mac = r;
        for (int i = 0; i < count; i++) push_keys(mac[r - 'a'], macn[r - 'a']);
        return;
    }
    case 'm': { int m = next_key(); if (m >= 'a' && m <= 'z') { marks[m - 'a'] = (Pos){ cy, cx }; mark_set[m - 'a'] = 1; } return; }
    case 'Z': {
        int z = next_key();
        if (z == 'Z') { if (dirty()) { if (!write_to(fname, 0, nl - 1)) return; clean_at = nund; } quit_now = 1; }
        if (z == 'Q') quit_now = 1;
        return;
    }
    case 'z': {
        int z = next_key();
        if (z == 'z' || z == '.') top = maxi(0, cy - rows / 2);
        if (z == 't' || z == '\r') top = cy;
        if (z == 'b' || z == '-') top = maxi(0, cy - rows + 1);
        if (z == '=') spell_fix();
        if (z == 'g' || z == 'G') spell_add(z == 'g');
        return;
    }
    case CTRL('d'): case CTRL('u'): {
        if (has) scroll_amount = count;
        int n = scroll_amount ? scroll_amount : rows / 2, d = k == CTRL('d') ? 1 : -1;
        top = maxi(0, mini(nl - 1, top + d * n)); cy = maxi(0, mini(nl - 1, cy + d * n)); cx = first_nb(cy);
        return;
    }
    case CTRL('f'): case K_PGDN: top = maxi(0, mini(nl - 1, top + count * (rows - 2))); cy = maxi(cy, top); if (cy >= nl) cy = nl - 1; cx = first_nb(cy); return;
    case CTRL('b'): case K_PGUP: top = maxi(0, top - count * (rows - 2)); if (cy >= top + rows) cy = top + rows - 1; cx = first_nb(cy); return;
    case CTRL('e'): if (top + 1 < nl) top++; if (cy < top) cy = top; return;
    case CTRL('y'): if (top > 0) top--; if (cy >= top + rows) cy = top + rows - 1; return;
    case CTRL('g'): { char t[400]; say(sf(t, "\"%s\"%s %d lines --%d%%--", fname[0] ? fname : "[No Name]", dirty() ? " [Modified]" : "", nl, nl > 1 ? cy * 100 / (nl - 1) : 100)); return; }
    case CTRL('l'): redraw_all(); return;
    case CTRL('a'): case CTRL('x'): {                       // add to (or take from) the number at or after the cursor
        int c = cx, n = len(cy);
        const char *s = L[cy].s;
        while (c < n && !is_digit(s[c])) c++;
        if (c >= n) return;
        int a = c; while (a > 0 && is_digit(s[a - 1])) a--;
        int neg = a > 0 && s[a - 1] == '-';
        int b = c; long v = 0;
        while (b < n && is_digit(s[b])) v = v * 10 + s[b++] - '0';
        if (neg) { a--; v = -v; }
        v += k == CTRL('a') ? count : -count;
        char t[32], *o = t; put_int(&o, v); *o = 0;
        del_text((Pos){ cy, a }, (Pos){ cy, b });
        ins_text((Pos){ cy, a }, t, slen(t));
        cx = a + slen(t) - 1;
        return;
    }
    case 'g': {
        int k2 = next_key();
        if (k2 == '~' || k2 == 'u' || k2 == 'U') { op_pending(k2, 'g', count, has, reg); return; }
        if (k2 == 'c') { op_pending('#', 'c', count, has, reg); return; }
        if (k2 == 'J') { join_lines_cmd(cy, count < 2 ? 2 : count, 0); return; }
        if (k2 == 'v' && vis_set) { vstart = vis_a; cy = vis_b.r; cx = vis_b.c; clamp(0); visual('v'); return; }
        if (k2 == 'i' && mark_set[27]) { cy = marks[27].r; cx = marks[27].c; insert_mode(1, 0); return; }
        // gg, g_, ge: motions
        int keys2[1] = { k2 };
        push_keys(keys2, 1);
        Pos q; int lw, incl;
        if (motion('g', count, has, &q, &lw, &incl)) { cy = q.r; cx = q.c; clamp(0); set_want(); }
        return;
    }
    }
    Pos q; int lw, incl;
    if (motion(k, count, has, &q, &lw, &incl)) {
        cy = q.r; cx = q.c;
        clamp(0);
        if (k != 'j' && k != 'k' && k != K_UP && k != K_DOWN && k != CTRL('n') && k != CTRL('p') && k != '$' && k != K_END) set_want();
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    con_resizes(1);
    const char *a = args;
    while (*a == ' ') a++;
    if (*a && !valid_path(a)) { print("tvim: bad file name: %s\n", a); return 1; }
    started_us = time_us();
    themed = con_palette(theme);
    buffer_from("", 0);
    // /home/.tvimrc: : commands, one a line ("set nonu", "set ts=4"); " starts a comment
    UINTN rn;
    char *rc = read_file("/home/.tvimrc", &rn);
    if (rc) {
        char line[400];
        for (int i = 0, b = 0; i <= (int)rn; i++)
            if (i == (int)rn || rc[i] == '\n') {
                int m = mini(i - b, 399);
                memcpy(line, rc + b, (UINTN)m); line[m] = 0;
                if (m && line[m - 1] == '\r') line[m - 1] = 0;
                const char *q = skip_sp(line);
                if (*q && *q != '"') do_ex(q);
                b = i + 1;
            }
        free(rc);
    }
    if (*a) load(a); else dash = 1;
    start_ms = (int)((time_us() - started_us) / 1000);
    redraw_all();
    while (!quit_now) {
        if (dash) { cmdn = 0; dash_key(); continue; }
        snapped = 0;
        cmdn = 0;
        int before = changes, from_queue = qn > 0;
        normal();
        // remember a change for . (not undo, and not . itself replaying it)
        if (changes != before && cmdn && !from_queue && cmdk[0] != 'u' && cmdk[0] != CTRL('r') && cmdk[0] != ':' && cmdk[0] != '.' && cmdk[0] != ' ')
            { memcpy(dotk, cmdk, sizeof(int) * (UINTN)cmdn); dotn = cmdn; }
        if (mode == 'i' || mode == 'R') mode = 'n';
        if (changes != before) { marks[27] = (Pos){ cy, cx }; mark_set[27] = 1; }
    }
    con_palette(0);
    con_attr(0x07);
    con_clear();
    con_cursor(1);
    return 0;
}
