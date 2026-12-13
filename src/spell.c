// Spelling for tvim and diary: see spell.h. The words go in a hash table (open addressing) of
// pointers into the loaded word list; suggestions are the dictionary's words within two edits
// (a letter added, removed, changed, or two swapped), nearest first, and two words run together.
#include "lib.h"
#include "spell.h"

enum { TAB = 1 << 18, MAXW = 38 };
static const char **tab;                       // the words; a word with '!' before it isn't suggested
static const char **words;                     // the dictionary's, in order (for suggestions)
static int nwords, loaded;
static char *extra[256];                       // words accepted while running (each after a 0 byte)
static int nextra;

static int lowc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int is_up(int c) { return c >= 'A' && c <= 'Z'; }
static int is_lo(int c) { return c >= 'a' && c <= 'z'; }
static int is_alpha(int c) { return is_up(c) || is_lo(c); }
static u32 hash(const char *w, int n) {
    u32 h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ (u8)w[i]) * 16777619u;
    return h;
}
static int wlen(const char *w) { int n = 0; while (w[n] && w[n] != '\n') n++; return n; }
static void add(const char *w) {
    int n = wlen(w);
    for (u32 h = hash(w, n) & (TAB - 1);; h = (h + 1) & (TAB - 1)) {
        if (!tab[h]) { tab[h] = w; return; }
        if (wlen(tab[h]) == n && memeq(tab[h], w, (UINTN)n)) return;
    }
}
static int has(const char *w, int n) {
    for (u32 h = hash(w, n) & (TAB - 1); tab[h]; h = (h + 1) & (TAB - 1))
        if (wlen(tab[h]) == n && memeq(tab[h], w, (UINTN)n)) return 1;
    return 0;
}
static void add_lines(char *s, int n, int dict) {    // one word a line ('\n' becomes 0)
    int a = 0;
    for (int i = 0; i <= n; i++) {
        if (i < n && s[i] != '\n' && s[i] != '\r') continue;
        if (i < n) s[i] = 0;
        char *w = s + a;
        a = i + 1;
        if (*w == '!') w++;
        if (!*w || wlen(w) > MAXW) continue;
        add(w);
        if (dict && nwords < 200000) words[nwords++] = w;
    }
}

int spell_load(const char *user_words) {
    if (loaded) return 1;
    i64 size = file_size_abs("/dict/words.txt");
    if (size <= 0) return 0;
    char *d = malloc((UINTN)size + 2);
    tab = malloc(sizeof(char *) * TAB);
    words = malloc(sizeof(char *) * 200000);
    if (!d || !tab || !words || !read_abs("/dict/words.txt", d + 1, (u64)size, 0)) {
        if (d) free(d);
        if (tab) free(tab);
        if (words) free(words);
        tab = 0; words = 0;
        return 0;
    }
    d[0] = 0;
    memset(tab, 0, sizeof(char *) * TAB);
    add_lines(d + 1, (int)size, 1);
    if (user_words) {
        UINTN n;
        char *u = read_file(user_words, &n);
        if (u) add_lines(u, (int)n, 0);                // (kept: the table points into it)
    }
    loaded = 1;
    return 1;
}

int spell_next_word(const char *s, int n, int i, int *a, int *b) {
    while (i < n) {
        int c = (u8)s[i];
        if (!(is_alpha(c) || (c >= '0' && c <= '9') || c == '_' || c >= 0x80)) { i++; continue; }
        int j = i, k = i, skip = 0;                  // the run: letters, digits, _, ' and UTF-8
        while (k < n) {
            int d = (u8)s[k];
            if (is_alpha(d)) { k++; continue; }
            if ((d >= '0' && d <= '9') || d == '_' || d >= 0x80) { skip = 1; k++; continue; }
            if (d == '\'' && k + 1 < n && is_alpha((u8)s[k + 1]) && k > j) { k++; continue; }
            break;
        }
        i = k;
        // paths, addresses, file names, calls: x/y  a.b  @name  f(  http:
        int p = j > 0 ? (u8)s[j - 1] : ' ', q = k < n ? (u8)s[k] : ' ', q2 = k + 1 < n ? (u8)s[k + 1] : ' ';
        if (p == '/' || p == '\\' || p == '@' || p == '.' || p == '#' || p == '$' || p == '%' || p == '&' || p == '<' || p == '~' || (p == '-' && j > 1 && s[j - 2] == '-'))
            skip = 1;
        if (q == '/' || q == '@' || q == '(' || (q == '.' && (is_alpha(q2) || q2 == '_')) || (q == ':' && q2 == '/'))
            skip = 1;
        if (skip || k - j < 2 || k - j > MAXW) continue;
        int lo = 0, inner_up = 0;
        for (int t = j; t < k; t++) {
            int d = (u8)s[t];
            if (is_up(d) && t > j) inner_up = 1;
            if (is_lo(d)) lo++;
        }
        if (!lo || inner_up) continue;       // ALL CAPS (mostly acronyms), camelCase
        *a = j; *b = k;
        return 1;
    }
    return 0;
}

int spell_ok(const char *w, int n) {
    if (!loaded || n < 2 || n > MAXW) return 1;
    if (has(w, n)) return 1;
    char l[MAXW + 1];
    for (int i = 0; i < n; i++) l[i] = (char)lowc((u8)w[i]);
    if (is_up((u8)w[0]) && has(l, n)) return 1;     // The (and "Don't" for don't)
    return 0;
}
int spell_next_bad(const char *s, int n, int i, int *a, int *b) {
    while (spell_next_word(s, n, i, a, b)) {
        if (!spell_ok(s + *a, *b - *a)) return 1;
        i = *b;
    }
    return 0;
}

// How far apart two words are, in tenths of an edit, or more than LIMIT. The usual slips cost
// less than other changes: two letters swapped (teh), a letter doubled or not (untill, occured),
// a vowel for a vowel (seperate), a key next to the one meant (wprd).
enum { LIMIT = 20 };
static const char *const kb[3] = { "qwertyuiop", "asdfghjkl", "zxcvbnm" };
static int near_keys(int a, int b) {
    int ra = -1, ca = 0, rb = -1, cb = 0;
    for (int r = 0; r < 3; r++)
        for (int c = 0; kb[r][c]; c++) {
            if (kb[r][c] == a) { ra = r; ca = c * 4 + (r == 1 ? 1 : r == 2 ? 3 : 0); }
            if (kb[r][c] == b) { rb = r; cb = c * 4 + (r == 1 ? 1 : r == 2 ? 3 : 0); }
        }
    if (ra < 0 || rb < 0) return 0;
    int dr = ra - rb, dc = ca - cb;
    if (dr < 0) dr = -dr;
    if (dc < 0) dc = -dc;
    return (dr == 0 && dc == 4) || (dr == 1 && dc <= 3);
}
static int vowel(int c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y'; }
static u8 sub_cost[26][26];
static void costs(void) {
    for (int a = 0; a < 26; a++)
        for (int b = 0; b < 26; b++)
            sub_cost[a][b] = a == b ? 0 : vowel(a + 'a') && vowel(b + 'a') ? 6 : near_keys(a + 'a', b + 'a') ? 7 : 10;
}
static int sub(int a, int b) {
    if (a == b) return 0;
    if (a >= 'a' && a <= 'z' && b >= 'a' && b <= 'z') return sub_cost[a - 'a'][b - 'a'];
    return 10;
}
static int dist(const char *x, int n, const char *yy, int m) {
    char y[MAXW + 1];
    for (int j = 0; j < m; j++) y[j] = (char)lowc((u8)yy[j]);
    int d0[MAXW + 2], d1[MAXW + 2], d2[MAXW + 2], *pp = d0, *p = d1, *c = d2;
    p[0] = 0;
    for (int j = 1; j <= m; j++) p[j] = p[j - 1] + (j > 1 && y[j - 1] == y[j - 2] ? 5 : vowel(y[j - 1]) ? 8 : 10);
    for (int i = 1; i <= n; i++) {
        int del = i > 1 && x[i - 1] == x[i - 2] ? 5 : vowel(x[i - 1]) ? 8 : 10;   // a letter typed that isn't there
        c[0] = p[0] + del;
        int best = c[0];
        for (int j = 1; j <= m; j++) {
            int v = p[j - 1] + sub(x[i - 1], y[j - 1]);
            if (p[j] + del < v) v = p[j] + del;
            int ins = j > 1 && y[j - 1] == y[j - 2] ? 5 : vowel(y[j - 1]) ? 8 : 10;   // one left out
            if (c[j - 1] + ins < v) v = c[j - 1] + ins;
            if (i > 1 && j > 1 && x[i - 1] == y[j - 2] && x[i - 2] == y[j - 1] && pp[j - 2] + 5 < v) v = pp[j - 2] + 5;
            c[j] = v;
            if (v < best) best = v;
        }
        if (best > LIMIT) return LIMIT + 1;
        int *t = pp; pp = p; p = c; c = t;
    }
    return p[m];
}
static int one_ok(const char *w, int n) {      // a whole word on its own (a, I, and the common short ones)
    static const char *const two = "of to in it is be as at so we he by or on do if me my up an go no us am";
    if (n == 1) return lowc((u8)w[0]) == 'a' || w[0] == 'I';
    if (n == 2) {
        for (const char *t = two; *t; t += t[2] ? 3 : 2) if (lowc((u8)w[0]) == t[0] && lowc((u8)w[1]) == t[1]) return 1;
        return 0;
    }
    return spell_ok(w, n);
}
static int same_word(const char *a, const char *b) {
    for (; *a && *b; a++, b++) if (lowc((u8)*a) != lowc((u8)*b)) return 0;
    return *a == *b;
}
int spell_suggest(const char *w, int n, char out[][40], int max) {
    if (!loaded || n < 1 || n > MAXW || max <= 0) return 0;
    if (!sub_cost[0][1]) costs();
    if (max > 16) max = 16;
    char l[MAXW + 1];
    for (int i = 0; i < n; i++) l[i] = (char)lowc((u8)w[i]);
    int cap = is_up((u8)w[0]);
    enum { KEEP = 24 };
    const char *best[KEEP]; int score[KEEP], nb = 0;
    char split[MAXW + 2]; int have_split = 0, split_at = 0;
    for (int k = 1; k < n && !have_split; k++)       // two words run together: alot -> a lot
        if (one_ok(w, k) && one_ok(w + k, n - k)) {
            memcpy(split, w, (UINTN)k); split[k] = ' '; memcpy(split + k + 1, w + k, (UINTN)(n - k)); split[n + 1] = 0;
            have_split = 1;
            split_at = k <= 2 || n - k <= 2 ? 40 : 200;  // a lot, of the: likely; comm net: not very
        }
    for (int i = 0; i < nwords; i++) {
        const char *d = words[i];
        if (d[-1] == '!') continue;
        int m = wlen(d), diff = m > n ? m - n : n - m;
        if (diff > 2) continue;
        int e = dist(l, n, d, m);
        if (e > LIMIT) continue;
        int sc = e * 10 + (lowc((u8)d[0]) != l[0]) * 15 + (is_up((u8)d[0]) && !cap) * 10 + (m <= 2) * 10;
        for (int t = 1; t < m; t++) if (is_up((u8)d[t])) { sc += 20; break; }   // abbreviations (ETH, Hts) last
        if (nb == KEEP && sc >= score[nb - 1]) continue;
        int at = nb < KEEP ? nb++ : KEEP - 1;
        while (at > 0 && score[at - 1] > sc) { best[at] = best[at - 1]; score[at] = score[at - 1]; at--; }
        best[at] = d; score[at] = sc;
    }
    int k = 0;
    for (int i = 0; i < nb && k < max; i++) {
        if (have_split && score[i] > split_at) { scpy(out[k++], split); have_split = 0; if (k >= max) break; }
        int m = wlen(best[i]);
        memcpy(out[k], best[i], (UINTN)m); out[k][m] = 0;
        if (cap && is_lo((u8)out[k][0])) out[k][0] = (char)(out[k][0] - 32);
        int dup = 0;
        for (int j = 0; j < k; j++) if (same_word(out[j], out[k])) dup = 1;
        if (!dup) k++;
    }
    if (have_split && k < max) scpy(out[k++], split);
    return k;
}

void spell_accept(const char *w, int n) {
    if (!loaded || n < 1 || n > MAXW || has(w, n) || nextra >= 256) return;
    char *s = malloc((UINTN)n + 2);
    if (!s) return;
    s[0] = 0; memcpy(s + 1, w, (UINTN)n); s[n + 1] = 0;
    extra[nextra++] = s;
    add(s + 1);
}
int spell_save_word(const char *path, const char *w, int n) {
    spell_accept(w, n);
    UINTN len = 0;
    char *old = read_file(path, &len);
    char *s = malloc(len + (UINTN)n + 2);
    if (!s) { if (old) free(old); return 0; }
    if (old) { memcpy(s, old, len); free(old); }
    if (len && s[len - 1] != '\n') s[len++] = '\n';
    memcpy(s + len, w, (UINTN)n); len += (UINTN)n;
    s[len++] = '\n';
    int ok = write_file(path, s, len);
    free(s);
    return ok;
}
void spell_forget(void) {
    for (int i = 0; i < nextra; i++) { int n = slen(extra[i] + 1); memset(extra[i], 0, (UINTN)n + 2); }
}
