// diary: an encrypted journal. Notebooks of entries (a title, the text, tags, when, where,
// mood, weather), browsed by notebook, tag or date (a calendar, "on this day"), and searched.
//
// Everything is kept in one file, /home/diary.vault, encrypted: even the notebooks' names and
// how many entries there are. The text never reaches the stick unencrypted: entries are
// written in diary's own editor, and the file is only ever written encrypted.
//
// The vault (all numbers little-endian):
//     0  "TDIARY\0\1"           8 bytes
//     8  format version (1)
//    12  Argon2id memory (KiB), passes, lanes (1)    how hard the passphrase is to guess
//    24  salt                   32 bytes, random, new with each passphrase
//    56  AES-CTR start block    16 bytes, random, new with each save
//    72  ChaCha20 nonce         12 bytes, random, new with each save
//    84  0                      4 bytes
//    88  length of the encrypted part (n)            8 bytes
//    96  the encrypted part     n bytes: the diary as JSON, AES-256-CTR then ChaCha20
//  96+n  HMAC-SHA-512 of everything before it        64 bytes
// The keys come from the passphrase and the salt by Argon2id (128 bytes: AES, ChaCha20,
// HMAC). Two ciphers with separate keys: if one is ever broken, the other still holds. The
// HMAC is checked before anything is decrypted, so a wrong passphrase or any change to the
// file is caught. Each save gets fresh random starting points for both ciphers (never
// reused with the same keys); the salt, and so the keys, stay until the passphrase changes,
// so saving doesn't take Argon2id's second each time. tools/diary.py reads it on a Mac or PC.
//
// Locks: after 5 minutes without a key, diary saves, wipes everything from memory and ends
// (UEFI doesn't clear memory, so the text, the keys and the passphrase are zeroed first).
#include "../../lib.h"
#include "../../crypto.h"
#include "../../spell.h"

ABOUT("", "an encrypted diary: notebooks, tags, a calendar, search")

#ifdef DIARY_TEST           // make -B build/bin/diary.efi TEST=-DDIARY_TEST: light settings, for QEMU
enum { MEM_KIB = 1024, MIN_PASSES = 1 };
#else
enum { MEM_KIB = 65536, MIN_PASSES = 3 };
#endif
enum { LOCK_MS = 5 * 60 * 1000 };
static const char *VAULT = "/home/diary.vault", *VAULT_NEW = "/home/diary.vault.new", *VAULT_OLD = "/home/diary.vault.old";

static int cols, rows;

// ================================================================ strings that get wiped
static char *sdup(const char *s) {
    int n = slen(s);
    char *d = malloc(n + 1);
    if (d) memcpy(d, s, n + 1);
    return d;
}
static void sfree(char *s) { if (s) { wipe(s, slen(s)); free(s); } }
static void sset(char **p, const char *s) { sfree(*p); *p = sdup(s); }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int contains(const char *hay, const char *needle) {     // ignoring case
    if (!needle[0]) return 1;
    for (; *hay; hay++) {
        int i = 0;
        while (needle[i] && lower((u8)hay[i]) == lower((u8)needle[i])) i++;
        if (!needle[i]) return 1;
    }
    return 0;
}

// A growing buffer that wipes what it leaves behind.
typedef struct { char *p; int len, cap; } BUF;
static void bput(BUF *b, const char *s, int n) {
    if (b->len + n + 1 > b->cap) {
        int cap = (b->len + n + 1) * 2;
        char *q = malloc(cap);
        if (!q) return;
        if (b->p) { memcpy(q, b->p, b->len); wipe(b->p, b->cap); free(b->p); }
        b->p = q; b->cap = cap;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}
static void bputs(BUF *b, const char *s) { bput(b, s, slen(s)); }
static void bfree(BUF *b) { if (b->p) { wipe(b->p, b->cap); free(b->p); } b->p = 0; b->len = b->cap = 0; }

// ================================================================ the diary in memory
typedef struct {
    char created[17], edited[17];               // "2026-12-09 21:40"
    char *notebook, *title, *tags, *location, *mood, *weather, *text;   // tags: "a, b, c"
} ENTRY;
static ENTRY *entries;
static int nentries, entries_cap;
enum { MAX_LIST = 64 };
static char *notebooks[MAX_LIST], *places[8];  // notebooks (even empty ones); recent locations
static int nnotebooks, nplaces;
enum { MAX_WORDS = 256 };
static char *my_words[MAX_WORDS];              // words added to the spelling dictionary (kept in the vault)
static int nmy_words;

static ENTRY *new_entry(void) {
    if (nentries == entries_cap) {
        int cap = entries_cap ? entries_cap * 2 : 64;
        ENTRY *e = malloc(cap * sizeof *e);
        if (!e) return 0;
        if (entries) { memcpy(e, entries, nentries * sizeof *e); wipe(entries, entries_cap * sizeof *e); free(entries); }
        entries = e; entries_cap = cap;
    }
    ENTRY *e = &entries[nentries++];
    memset(e, 0, sizeof *e);
    return e;
}
static void free_entry(ENTRY *e) {
    sfree(e->notebook); sfree(e->title); sfree(e->tags); sfree(e->location);
    sfree(e->mood); sfree(e->weather); sfree(e->text);
    wipe(e, sizeof *e);
}
static void forget_everything(void) {          // wipe the diary from memory
    for (int i = 0; i < nentries; i++) free_entry(&entries[i]);
    if (entries) { wipe(entries, entries_cap * sizeof *entries); free(entries); }
    entries = 0; nentries = entries_cap = 0;
    for (int i = 0; i < nnotebooks; i++) sfree(notebooks[i]);
    for (int i = 0; i < nplaces; i++) sfree(places[i]);
    for (int i = 0; i < nmy_words; i++) sfree(my_words[i]);
    nnotebooks = nplaces = nmy_words = 0;
    spell_forget();
}
static int notebook_index(const char *name) {
    for (int i = 0; i < nnotebooks; i++) if (sieq(notebooks[i], name)) return i;
    return -1;
}
static void add_notebook(const char *name) {
    if (name[0] && notebook_index(name) < 0 && nnotebooks < MAX_LIST) notebooks[nnotebooks++] = sdup(name);
}
static void remember_place(const char *p) {     // most recent first, 8 at most
    if (!p[0]) return;
    int i = 0;
    while (i < nplaces && !sieq(places[i], p)) i++;
    char *keep = i < nplaces ? places[i] : (nplaces == 8 ? (sfree(places[7]), (char *)0) : 0);
    if (i == nplaces && nplaces < 8) nplaces++;
    if (i >= nplaces) i = nplaces - 1;
    for (; i > 0; i--) places[i] = places[i - 1];
    places[0] = keep ? keep : sdup(p);
}

// ================================================================ time
static EFI_TIME now_time(void) { EFI_TIME t; memset(&t, 0, sizeof t); ST->RuntimeServices->GetTime(&t, 0); return t; }
static void two(char *p, int v) { p[0] = (char)('0' + v / 10 % 10); p[1] = (char)('0' + v % 10); }
static void stamp(char out[17]) {               // now, as "2026-12-09 21:40"
    EFI_TIME t = now_time();
    two(out, t.Year / 100); two(out + 2, t.Year % 100); out[4] = '-'; two(out + 5, t.Month); out[7] = '-';
    two(out + 8, t.Day); out[10] = ' '; two(out + 11, t.Hour); out[13] = ':'; two(out + 14, t.Minute); out[16] = 0;
}
static int num(const char *p, int n) { int v = 0; while (n--) v = v * 10 + (*p++ - '0'); return v; }
static int weekday(int y, int m, int d) {       // 0 = Sunday (Sakamoto)
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}
static int month_days(int y, int m) {
    static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : d[m - 1];
}
static const char *DAYS[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static const char *MONTHS[] = { "January", "February", "March", "April", "May", "June", "July",
                                "August", "September", "October", "November", "December" };
static void nice_date(const char *s, char *out) {   // "Wed  9 Dec 2026 21:40"
    int y = num(s, 4), m = num(s + 5, 2), d = num(s + 8, 2);
    if (m < 1 || m > 12) { scpy(out, s); return; }
    scpy(out, DAYS[weekday(y, m, d)]); scat(out, d < 10 ? "  " : " ");
    int n = slen(out);
    if (d >= 10) out[n++] = (char)('0' + d / 10);
    out[n++] = (char)('0' + d % 10); out[n] = 0;
    scat(out, " "); n = slen(out); memcpy(out + n, MONTHS[m - 1], 3); out[n + 3] = 0;
    scat(out, " "); n = slen(out); memcpy(out + n, s, 4); out[n + 4] = ' '; memcpy(out + n + 5, s + 11, 5); out[n + 10] = 0;
}

// ================================================================ randomness
// Salts and starting points must never repeat. RDRAND (the CPU's random numbers) when there
// is one, always mixed with the time stamp counter, keystroke timing and the clock, through
// SHA-512: on CPUs without RDRAND (old ones) the timings alone are still unpredictable.
static u8 pool[64];
static u64 tsc(void) { u32 lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return (u64)hi << 32 | lo; }
static void stir(const void *p, int n) {
    SHA512 c; sha512_init(&c); sha512_update(&c, pool, 64); sha512_update(&c, p, n);
    u64 t = tsc(); sha512_update(&c, &t, 8); sha512_final(&c, pool);
}
static int has_rdrand(void) {
    u32 r[4]; cpuid(1, r);
    return r[2] >> 30 & 1;
}
static void random_bytes(u8 *out, int n) {
    static int seeded;
    if (!seeded) {                              // the clock, and timing jitter
        EFI_TIME t = now_time(); stir(&t, sizeof t);
        for (int i = 0; i < 64; i++) { u64 a = tsc(); BS->Stall(7); u64 d = tsc() - a; stir(&d, 8); }
        seeded = 1;
    }
    for (int done = 0; done < n; done += 64) {
        u64 r[8] = { 0 };
        if (has_rdrand())
            for (int i = 0; i < 8; i++)
                for (int tries = 0; tries < 10; tries++) {
                    u8 ok;
                    __asm__ volatile("rdrand %0; setc %1" : "=r"(r[i]), "=qm"(ok));
                    if (ok) break;
                }
        stir(r, sizeof r);
        u8 o[64];
        SHA512 c; sha512_init(&c); sha512_update(&c, "out", 3); sha512_update(&c, pool, 64); sha512_final(&c, o);
        memcpy(out + done, o, n - done < 64 ? n - done : 64);
        wipe(o, 64); wipe(r, sizeof r);
        stir("next", 4);
    }
}

// ================================================================ keys and the screen
static u64 last_key_ms;
static void auto_lock(void);
static u64 now_ms(void) { return time_us() / 1000; }
// Waits for a key; after LOCK_MS without one, locks (saves and ends).
static int key(void) {
    for (;;) {
        int k = pollkey();
        if (k >= 0) { u64 t = tsc(); stir(&t, 8); last_key_ms = now_ms(); return k; }
        if (now_ms() - last_key_ms > LOCK_MS) auto_lock();
        BS->Stall(5000);
    }
}
// Prints UTF-8 text, at most width characters (width < 0: all of it).
static int show(const char *s, int n, int width) {
    int shown = 0;
    for (int i = 0; i < n && (width < 0 || shown < width); ) {
        u8 c = (u8)s[i];
        u32 cp = c;
        int k = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 1;
        if (k > 1) { cp = c & (0x7f >> k); for (int j = 1; j < k && i + j < n; j++) cp = cp << 6 | (s[i + j] & 63); }
        i += k;
        if (cp == '\t') cp = ' ';
        if (cp < 32) continue;
        putw(cp < 0x10000 ? (CHAR16)cp : '?');
        shown++;
    }
    return shown;
}
static int chars(const char *s, int n) { int c = 0; for (int i = 0; i < n; i++) c += ((u8)s[i] & 0xc0) != 0x80; return c; }
static void pad(int n) { while (n-- > 0) putch(' '); }
static void bar(int row, const char *left, const char *right) {     // an inverse line
    con_goto(0, row); con_attr(0x70);
    int l = show(left, slen(left), cols), r = right ? chars(right, slen(right)) : 0;
    if (l + r + 1 < cols) { pad(cols - l - r); show(right, slen(right), -1); }
    else pad(cols - l);
    con_attr(0x07);
}
static void footer(const char *keys) {
    con_goto(0, rows - 1); con_attr(0x08);
    show(keys, slen(keys), cols - 1);
    con_attr(0x07);
}
static void message(const char *m) {           // in the footer, until a key
    con_goto(0, rows - 1); con_attr(0x0e); pad(cols - 1); con_goto(0, rows - 1);
    show(m, slen(m), cols - 1);
    con_attr(0x07);
    key();
}
static int confirm(const char *q) {            // y/n in the footer
    con_goto(0, rows - 1); con_attr(0x0e); pad(cols - 1); con_goto(0, rows - 1);
    show(q, slen(q), cols - 8); print(" (y/n) ");
    con_attr(0x07);
    for (;;) { int k = key() | 32; if (k == 'y') return 1; if (k == 'n' || k == (K_ESC | 32)) return 0; }
}

// One line of input at (col, row), starting with text, at most max bytes. hidden: nothing is
// shown (passphrases). Returns 0 if Esc.
static int input(int col, int row, char *buf, int max, int hidden) {
    int n = slen(buf);
    con_cursor(1);
    for (;;) {
        con_goto(col, row);
        int w = cols - col - 1;
        if (!hidden) {
            int c = chars(buf, n), skip = c > w ? c - w : 0, i = 0;
            while (skip > 0) { i++; while (i < n && ((u8)buf[i] & 0xc0) == 0x80) i++; skip--; }
            int s = show(buf + i, n - i, w);
            pad(w - s);
            con_goto(col + s, row);
        }
        int k = key();
        if (k == '\r' || k == '\n') { con_cursor(0); return 1; }
        if (k == K_ESC) { con_cursor(0); return 0; }
        if (k == 8) { if (n) { n--; while (n && ((u8)buf[n] & 0xc0) == 0x80) n--; buf[n] = 0; } continue; }
        if (k == CTRL('u')) { wipe(buf, n); n = 0; continue; }
        if (k < 32 || k >= 0x100 + 0) { if (k < 0x80 || k >= 0x100) continue; }
        u8 e[3]; int len;                       // the character as UTF-8
        if (k < 0x80) { e[0] = (u8)k; len = 1; }
        else if (k < 0x800) { e[0] = (u8)(0xc0 | k >> 6); e[1] = (u8)(0x80 | (k & 63)); len = 2; }
        else { e[0] = (u8)(0xe0 | k >> 12); e[1] = (u8)(0x80 | (k >> 6 & 63)); e[2] = (u8)(0x80 | (k & 63)); len = 3; }
        if (n + len < max) { memcpy(buf + n, e, len); n += len; buf[n] = 0; }
    }
}
// Asks a question on a cleared line; the answer replaces buf. 0 if Esc.
static int ask(int row, const char *q, char *buf, int max) {
    con_goto(0, row); pad(cols - 1); con_goto(0, row);
    con_attr(0x0f); show(q, slen(q), -1); con_attr(0x07); putch(' ');
    return input(chars(q, slen(q)) + 1, row, buf, max, 0);
}

// ================================================================ JSON
static void json_str(BUF *b, const char *s) {
    bputs(b, "\"");
    for (; *s; s++) {
        u8 c = (u8)*s;
        if (c == '"') bputs(b, "\\\"");
        else if (c == '\\') bputs(b, "\\\\");
        else if (c == '\n') bputs(b, "\\n");
        else if (c == '\t') bputs(b, "\\t");
        else if (c < 32) { char u[7] = "\\u00"; u[4] = "0123456789abcdef"[c >> 4]; u[5] = "0123456789abcdef"[c & 15]; u[6] = 0; bputs(b, u); }
        else bput(b, (const char *)&c, 1);
    }
    bputs(b, "\"");
}
static void json_field(BUF *b, const char *name, const char *v, int last) {
    bputs(b, "\""); bputs(b, name); bputs(b, "\": "); json_str(b, v ? v : ""); bputs(b, last ? "" : ", ");
}
static void to_json(BUF *b) {
    bputs(b, "{\"format\": \"TryonOS diary 1\",\n \"notebooks\": [");
    for (int i = 0; i < nnotebooks; i++) { if (i) bputs(b, ", "); json_str(b, notebooks[i]); }
    bputs(b, "],\n \"locations\": [");
    for (int i = 0; i < nplaces; i++) { if (i) bputs(b, ", "); json_str(b, places[i]); }
    bputs(b, "],\n \"words\": [");
    for (int i = 0; i < nmy_words; i++) { if (i) bputs(b, ", "); json_str(b, my_words[i]); }
    bputs(b, "],\n \"entries\": [");
    for (int i = 0; i < nentries; i++) {
        ENTRY *e = &entries[i];
        bputs(b, i ? ",\n  {" : "\n  {");
        json_field(b, "created", e->created, 0); json_field(b, "edited", e->edited, 0);
        json_field(b, "notebook", e->notebook, 0); json_field(b, "title", e->title, 0);
        bputs(b, "\"tags\": [");
        const char *t = e->tags ? e->tags : "";
        int first = 1;
        while (*t) {                            // "a, b" -> ["a", "b"]
            while (*t == ' ' || *t == ',') t++;
            const char *s = t;
            while (*t && *t != ',') t++;
            const char *end = t;
            while (end > s && end[-1] == ' ') end--;
            if (end > s) {
                char tag[100]; int n = (int)(end - s) < 99 ? (int)(end - s) : 99;
                memcpy(tag, s, n); tag[n] = 0;
                if (!first) bputs(b, ", ");
                json_str(b, tag); first = 0;
                wipe(tag, sizeof tag);
            }
        }
        bputs(b, "], ");
        json_field(b, "location", e->location, 0); json_field(b, "mood", e->mood, 0);
        json_field(b, "weather", e->weather, 0); json_field(b, "text", e->text, 1);
        bputs(b, "}");
    }
    bputs(b, "\n ]}\n");
}

static const char *jp;                          // reading: where we are
static int jbad;
static void jws(void) { while (*jp == ' ' || *jp == '\n' || *jp == '\r' || *jp == '\t') jp++; }
static int jis(char c) { jws(); if (*jp == c) { jp++; return 1; } return 0; }
static char *jstring(void) {                    // a string, as a new UTF-8 string
    jws();
    if (*jp != '"') { jbad = 1; return sdup(""); }
    jp++;
    BUF b = { 0 };
    bputs(&b, "");
    while (*jp && *jp != '"') {
        u32 c = (u8)*jp++;
        if (c == '\\') {
            c = (u8)*jp++;
            if (c == 'n') c = '\n'; else if (c == 't') c = '\t'; else if (c == 'r') c = '\r';
            else if (c == 'b') c = 8; else if (c == 'f') c = 12;
            else if (c == 'u') {
                c = 0;
                for (int i = 0; i < 4 && *jp; i++, jp++) c = c * 16 + (u32)(*jp <= '9' ? *jp - '0' : (*jp | 32) - 'a' + 10);
                u8 e[3]; int n;
                if (c < 0x80) { e[0] = (u8)c; n = 1; }
                else if (c < 0x800) { e[0] = (u8)(0xc0 | c >> 6); e[1] = (u8)(0x80 | (c & 63)); n = 2; }
                else { e[0] = (u8)(0xe0 | c >> 12); e[1] = (u8)(0x80 | (c >> 6 & 63)); e[2] = (u8)(0x80 | (c & 63)); n = 3; }
                bput(&b, (const char *)e, n);
                continue;
            }
        }
        char ch = (char)c;
        bput(&b, &ch, 1);
    }
    if (*jp == '"') jp++; else jbad = 1;
    char *s = sdup(b.p ? b.p : "");
    bfree(&b);
    return s;
}
static void jskip(void) {                       // any value
    jws();
    if (*jp == '"') { sfree(jstring()); return; }
    if (*jp == '{' || *jp == '[') {
        char open = *jp, close = open == '{' ? '}' : ']';
        jp++;
        if (jis(close)) return;
        do { if (open == '{') { sfree(jstring()); if (!jis(':')) { jbad = 1; return; } } jskip(); } while (!jbad && jis(','));
        if (!jis(close)) jbad = 1;
        return;
    }
    while (*jp && *jp != ',' && *jp != '}' && *jp != ']') jp++;
}
static void jlist(char **list, int *n, int max) {   // ["a", "b"]
    if (!jis('[')) { jbad = 1; return; }
    if (jis(']')) return;
    do {
        char *s = jstring();
        if (*n < max) list[(*n)++] = s; else sfree(s);
    } while (!jbad && jis(','));
    if (!jis(']')) jbad = 1;
}
static int from_json(const char *text) {
    jp = text; jbad = 0;
    if (!jis('{')) return 0;
    if (jis('}')) return 1;
    do {
        char *k = jstring();
        if (!jis(':')) { jbad = 1; sfree(k); break; }
        if (seq(k, "notebooks")) jlist(notebooks, &nnotebooks, MAX_LIST);
        else if (seq(k, "locations")) jlist(places, &nplaces, 8);
        else if (seq(k, "words")) jlist(my_words, &nmy_words, MAX_WORDS);
        else if (seq(k, "entries")) {
            if (!jis('[')) jbad = 1;
            else if (!jis(']')) {
                do {
                    ENTRY *e = new_entry();
                    if (!e || !jis('{')) { jbad = 1; break; }
                    if (!jis('}')) {
                        do {
                            char *f = jstring();
                            if (!jis(':')) { jbad = 1; sfree(f); break; }
                            if (seq(f, "tags")) {
                                char *list[64]; int n = 0;
                                jlist(list, &n, 64);
                                BUF b = { 0 }; bputs(&b, "");
                                for (int i = 0; i < n; i++) { if (i) bputs(&b, ", "); bputs(&b, list[i]); sfree(list[i]); }
                                e->tags = sdup(b.p); bfree(&b);
                            } else if (seq(f, "created") || seq(f, "edited")) {
                                char *v = jstring();
                                char *to = seq(f, "created") ? e->created : e->edited;
                                int n = slen(v) < 16 ? slen(v) : 16;
                                memcpy(to, v, n); to[n] = 0;
                                sfree(v);
                            } else {
                                char **to = seq(f, "notebook") ? &e->notebook : seq(f, "title") ? &e->title :
                                            seq(f, "location") ? &e->location : seq(f, "mood") ? &e->mood :
                                            seq(f, "weather") ? &e->weather : seq(f, "text") ? &e->text : 0;
                                if (to) { sfree(*to); *to = jstring(); } else jskip();
                            }
                            sfree(f);
                        } while (!jbad && jis(','));
                        if (!jis('}')) jbad = 1;
                    }
                    if (!e->notebook) e->notebook = sdup("Journal");
                    const char **fields[] = { (const char **)&e->title, (const char **)&e->tags, (const char **)&e->location,
                                              (const char **)&e->mood, (const char **)&e->weather, (const char **)&e->text };
                    for (int i = 0; i < 6; i++) if (!*fields[i]) *fields[i] = sdup("");
                    add_notebook(e->notebook);
                } while (!jbad && jis(','));
                if (!jis(']')) jbad = 1;
            }
        } else jskip();
        sfree(k);
    } while (!jbad && jis(','));
    if (!jis('}')) jbad = 1;
    return !jbad;
}

// ================================================================ the vault
enum { HEAD = 96, MAC = 64 };
static u8 keys[128];                            // AES, ChaCha20, HMAC: while it's open
static u8 salt[32];
static u32 mem_kib = MEM_KIB, passes = MIN_PASSES;

static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static u32 get32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

// The passphrase into the three keys. 0 if there isn't the memory.
static int derive(const char *pass, u32 m, u32 t, const u8 *s) {
    void *work = alloc_big((u64)m * 1024);
    if (!work) return 0;
    argon2id(pass, slen(pass), s, 32, 0, 0, 0, 0, m, t, 1, work, keys, 128);
    free_big(work);                             // (argon2id wiped it)
    return 1;
}
// How many passes take about a second here (at least MIN_PASSES).
static u32 calibrate(u32 m) {
    void *work = alloc_big((u64)m * 1024);
    if (!work) return MIN_PASSES;
    u8 out[32];
    u64 t0 = time_us();
    argon2id("x", 1, "calibrating, calibrating", 24, 0, 0, 0, 0, m, 1, 1, work, out, 32);
    u64 per = time_us() - t0;
    free_big(work);
    u32 t = per ? (u32)(1000000 / per) : 10;
    return t < MIN_PASSES ? MIN_PASSES : t > 20 ? 20 : t;
}
static int rename_file(const char *from, const char *to) {
    FILE *f = fopen_(from, MODE_READ | MODE_WRITE, 0);
    FILE_INFO *i = f ? finfo(f) : 0;
    if (!i) { if (f) f->Close(f); return 0; }
    char full[400];
    full_path(to, full);
    int n = 0;
    for (; full[n] && n < 255; n++) i->Name[n] = (u8)full[n];
    i->Name[n] = 0;
    i->Size = 80 + (n + 1) * 2;
    EFI_STATUS s = f->SetInfo(f, &(EFI_GUID){ 0x09576e92, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } }, i->Size, i);
    f->Close(f);
    return !ERR(s);
}
static void delete_file(const char *name) {
    FILE *f = fopen_(name, MODE_READ | MODE_WRITE, 0);
    if (f) f->Delete(f);
}

// Encrypts the diary and saves it: a new file first, then swapped in, so a crash part way
// through leaves the old one (or the new one) whole. 1 if saved.
static int save(void) {
    BUF b = { 0 };
    to_json(&b);
    if (!b.p) return 0;
    u64 n = (u64)b.len, total = HEAD + n + MAC;
    u8 *v = alloc_big(total);
    if (!v) { bfree(&b); return 0; }
    memset(v, 0, HEAD);
    memcpy(v, "TDIARY\0\1", 8);
    put32(v + 8, 1); put32(v + 12, mem_kib); put32(v + 16, passes); put32(v + 20, 1);
    memcpy(v + 24, salt, 32);
    random_bytes(v + 56, 28);                   // AES start block and ChaCha20 nonce: fresh
    put32(v + 88, (u32)n); put32(v + 92, (u32)(n >> 32));
    memcpy(v + HEAD, b.p, n);
    bfree(&b);
    aes256_ctr(keys, v + 56, v + HEAD, n);
    chacha20(keys + 32, v + 72, 0, v + HEAD, n);
    HMAC512 h; hmac512_init(&h, keys + 64, 64); hmac512_update(&h, v, HEAD + n); hmac512_final(&h, v + HEAD + n);
    int ok = write_file(VAULT_NEW, v, total);
    free_big(v);
    if (!ok) return 0;
    delete_file(VAULT_OLD);
    if (kind(VAULT) && !rename_file(VAULT, VAULT_OLD)) return 0;
    if (!rename_file(VAULT_NEW, VAULT)) return 0;
    delete_file(VAULT_OLD);
    return 1;
}

// Opens the vault with a passphrase. 1 if open; 0: wrong passphrase or changed file (why
// says which); -1: no memory.
static int open_vault(const u8 *v, UINTN len, const char *pass, const char **why) {
    *why = "this isn't a diary file";
    if (len < HEAD + MAC || !memeq(v, "TDIARY\0\1", 8) || get32(v + 8) != 1) return 0;
    u32 m = get32(v + 12), t = get32(v + 16);
    u64 n = get32(v + 88) | (u64)get32(v + 92) << 32;
    if (get32(v + 20) != 1 || m < 8 || m > (4u << 20) || t < 1 || t > 100 || n != len - HEAD - MAC) { *why = "the diary file is damaged"; return 0; }
    if (!derive(pass, m, t, v + 24)) { *why = "not enough memory to open it"; return -1; }
    u8 mac[64];
    HMAC512 h; hmac512_init(&h, keys + 64, 64); hmac512_update(&h, v, HEAD + n); hmac512_final(&h, mac);
    if (!same_bytes(mac, v + HEAD + n, 64)) {
        wipe(keys, sizeof keys);
        *why = "wrong passphrase (or the file was changed)";
        return 0;
    }
    char *text = alloc_big(n + 1);
    if (!text) { wipe(keys, sizeof keys); *why = "not enough memory"; return -1; }
    memcpy(text, v + HEAD, n);
    chacha20(keys + 32, v + 72, 0, (u8 *)text, n);
    aes256_ctr(keys, v + 56, (u8 *)text, n);
    text[n] = 0;
    int ok = from_json(text);
    wipe(text, n); free_big(text);
    if (!ok) { forget_everything(); wipe(keys, sizeof keys); *why = "the diary inside is damaged"; return 0; }
    memcpy(salt, v + 24, 32);
    mem_kib = m; passes = t;
    return 1;
}

static void leave(int code);
static void auto_lock(void);

// ================================================================ the editor
// The entry's text, written in place: word-wrapped to the screen, arrows, Home/End,
// PgUp/PgDn, Backspace/Delete. Esc: done. Ctrl+X: throw the changes away.
static BUF ed;                                  // the text being edited (wiped afterwards)
static int editing;                             // (auto_lock saves it)
static ENTRY *ed_entry;
static int lay[20000], nlay;                     // where each screen line starts

static int next_char(const char *s, int i, int n) { i++; while (i < n && ((u8)s[i] & 0xc0) == 0x80) i++; return i; }
static int prev_char(const char *s, int i) { i--; while (i > 0 && ((u8)s[i] & 0xc0) == 0x80) i--; return i; }
// Splits text into screen lines of width w (at spaces when it can).
static void layout(const char *s, int n, int w) {
    nlay = 0;
    int i = 0;
    for (;;) {
        if (nlay < 20000) lay[nlay++] = i;
        int j = i, c = 0;
        while (j < n && s[j] != '\n' && c < w) { j = next_char(s, j, n); c++; }
        if (j >= n) break;
        if (s[j] == '\n') { i = j + 1; continue; }
        int k = j;                               // too long: back to the last space
        while (k > i && s[k - 1] != ' ') k--;
        i = k > i ? k : j;
    }
    lay[nlay] = n + 1;
}
static int line_of(int at) { int l = 0; while (l + 1 < nlay && lay[l + 1] <= at) l++; return l; }

// What the screen shows, a cell at a time, so typing only rewrites the lines that changed (no
// clearing, no flashing). It holds the diary's text: wiped when the writing ends.
enum { SH_ROWS = 160, SH_COLS = 400 };
static CHAR16 sh_ch[SH_ROWS][SH_COLS];
static u8 sh_at[SH_ROWS][SH_COLS];
static int sh_valid, live_spell;               // live_spell: the dictionary is loaded, words are checked as you type
static void sh_forget(void) { wipe(sh_ch, sizeof sh_ch); wipe(sh_at, sizeof sh_at); sh_valid = 0; }
static void sh_row(int row, const CHAR16 *ch, const u8 *at) {
    int w = cols - 1 < SH_COLS ? cols - 1 : SH_COLS;
    if (row < 0 || row >= SH_ROWS) return;
    if (memeq(sh_ch[row], ch, w * sizeof(CHAR16)) && memeq(sh_at[row], at, w)) return;
    memcpy(sh_ch[row], ch, w * sizeof(CHAR16)); memcpy(sh_at[row], at, w);
    con_goto(0, row);
    int a = -1;
    for (int i = 0; i < w; i++) { if (at[i] != a) con_attr(a = at[i]); putw(ch[i]); }
    con_attr(0x07);
}
static void sh_dirty(int row) { if (row >= 0 && row < SH_ROWS) sh_at[row][0] = 0xff; }
// The text, scrolled so cur shows; misspelt words in red (not the one being typed at cur), and
// [ha, hb) white on red (the word the F7 check is on).
static void ed_draw(const char *heading, int cur, int *top, int ha, int hb) {
    int w = cols - 2, h = rows - 3, cw = cols - 1 < SH_COLS ? cols - 1 : SH_COLS;
    layout(ed.p, ed.len, w);
    int cl = line_of(cur);
    if (cl < *top) *top = cl;
    if (cl >= *top + h) *top = cl - h + 1;
    if (!sh_valid) {
        con_attr(0x07); con_clear();
        bar(0, heading, 0);
        for (int r = 1; r < rows - 1; r++) sh_dirty(r);
        sh_valid = 1;
    }
    static CHAR16 ch[SH_COLS];
    static u8 at[SH_COLS], bad[SH_COLS * 4];
    for (int r = 0; r < h + 1; r++) {              // the text's rows, and the empty one under them
        for (int i = 0; i < cw; i++) { ch[i] = ' '; at[i] = 0x07; }
        if (r < h && *top + r < nlay) {
            int a = lay[*top + r], b = *top + r + 1 < nlay ? lay[*top + r + 1] : ed.len;
            while (b > a && (ed.p[b - 1] == '\n')) b--;
            if (b - a > (int)sizeof bad) b = a + (int)sizeof bad;
            memset(bad, 0, b - a);
            int x, y, i = 0;
            while (live_spell && spell_next_bad(ed.p + a, b - a, i, &x, &y)) {
                if (!(a + x <= cur && cur <= a + y)) for (int k = x; k < y; k++) bad[k] = 1;
                i = y;
            }
            int c = 1;
            for (int j = a; j < b && c < cw; ) {         // UTF-8 to cells
                u8 u = (u8)ed.p[j];
                u32 cp = u;
                int k = u < 0x80 ? 1 : (u & 0xe0) == 0xc0 ? 2 : (u & 0xf0) == 0xe0 ? 3 : (u & 0xf8) == 0xf0 ? 4 : 1;
                if (k > 1) { cp = u & (0x7f >> k); for (int q = 1; q < k && j + q < b; q++) cp = cp << 6 | (ed.p[j + q] & 63); }
                if (cp == '\t') cp = ' ';
                if (cp >= 32) {
                    ch[c] = cp < 0x10000 ? (CHAR16)cp : '?';
                    at[c] = j >= ha && j < hb ? 0x4f : bad[j - a] ? 0x0c : 0x07;
                    c++;
                }
                j += k;
            }
        }
        sh_row(r + 1, ch, at);
    }
}
static void ed_replace(int a, int b, const char *s) {   // ed[a, b) becomes s
    int n = slen(s), d = n - (b - a);
    if (d > 0) { bput(&ed, s, d); ed.len -= d; }        // room at the end first
    memmove(ed.p + a + n, ed.p + b, ed.len - b + 1);
    memcpy(ed.p + a, s, n);
    ed.len += d;
}
// F7: every misspelt word in the text, one at a time. Words added go in the diary itself
// (encrypted), not /home/.words.
static int spell_text(const char *heading, int *cur, int *top) {
    if (!spell_load("/home/.words")) { message("No spelling dictionary: /dict/words.txt is missing (make fetch, then make usb)."); return 0; }
    for (int i = 0; i < nmy_words; i++) spell_accept(my_words[i], slen(my_words[i]));
    int i = 0, a, b, changed = 0, seen = 0, stop = 0;
    while (!stop && spell_next_bad(ed.p, ed.len, i, &a, &b)) {
        char word[40], sug[9][40];
        memcpy(word, ed.p + a, b - a); word[b - a] = 0;
        int n = spell_suggest(word, b - a, sug, 9);
        seen++;
        ed_draw(heading, a, top, a, b);
        sh_dirty(rows - 2);
        con_goto(0, rows - 2); con_attr(0x0f); pad(cols - 1); con_goto(1, rows - 2);
        con_attr(0x0c); show(word, b - a, -1); con_attr(0x07); print(":");
        int used = 2 + (b - a);
        if (!n) print("  (no suggestions)");
        for (int k = 0; k < n; k++) {
            int l = slen(sug[k]) + 5;
            if (used + l >= cols - 1) { n = k; break; }
            con_attr(0x0e); print("  %d ", k + 1); con_attr(0x0f); show(sug[k], slen(sug[k]), -1);
            used += l;
        }
        con_attr(0x07);
        footer("  1-9: change   a: add to the diary's words   i: skip   I: skip all   c: type it   Esc: stop");
        int k = key();
        sh_dirty(rows - 2); sh_dirty(rows - 1);
        if ((k >= '1' && k < '1' + n) || ((k == '\r' || k == '\n') && n)) {
            const char *s = sug[k >= '1' && k <= '9' ? k - '1' : 0];
            ed_replace(a, b, s); i = a + slen(s); changed++;
        } else if ((k | 32) == 'c') {
            char t[100] = "";
            if (ask(rows - 2, "Change to:", t, sizeof t) && t[0]) { ed_replace(a, b, t); i = a + slen(t); changed++; }
            else i = a;
            wipe(t, sizeof t);
        } else if (k == 'a') {
            if (nmy_words < MAX_WORDS) my_words[nmy_words++] = sdup(word);
            spell_accept(word, b - a); i = b;
        } else if (k == 'I') { spell_accept(word, b - a); i = b; }
        else if (k == 'i' || k == ' ') i = b;
        else if (k == K_ESC || k == 'q') { stop = 1; *cur = a; }
        else i = a;                                  // another key: ask again
        wipe(word, sizeof word); wipe(sug, sizeof sug);
    }
    char m[80];
    if (stop) scpy(m, "Spelling: stopped");
    else if (!seen) scpy(m, "Spelling: no mistakes found.");
    else scpy(m, "Spelling: done.");
    if (changed) { char nb[12]; int q = 0, v = changed; do { nb[q++] = (char)('0' + v % 10); v /= 10; } while (v);
        scat(m, "  Changed: "); int l = slen(m); while (q) m[l++] = nb[--q]; m[l] = 0; }
    if (*cur > ed.len) *cur = ed.len;
    ed_draw(heading, *cur, top, -1, -1);
    message(m);
    sh_dirty(rows - 1);
    return changed;
}
static void edit_text(ENTRY *e, const char *heading) {
    bfree(&ed);
    bputs(&ed, e->text ? e->text : "");
    editing = 1; ed_entry = e;
    int cur = ed.len, top = 0, want_col = -1, h = rows - 3;
    char last_foot[120] = "";
    sh_valid = 0;
    if (!live_spell && spell_load("/home/.words")) live_spell = 1;
    for (int i = 0; live_spell && i < nmy_words; i++) spell_accept(my_words[i], slen(my_words[i]));
    for (;;) {
        ed_draw(heading, cur, &top, -1, -1);
        int cl = line_of(cur);
        int words = 0;
        for (int i = 0; i < ed.len; i++) words += ed.p[i] != ' ' && ed.p[i] != '\n' && (i == 0 || ed.p[i - 1] == ' ' || ed.p[i - 1] == '\n');
        char st[120] = "  Esc: done   F7: spelling   Ctrl+X: throw away changes   ";
        char nb[12]; int k = 0, v = words;
        do { nb[k++] = (char)('0' + v % 10); v /= 10; } while (v);
        int sl = slen(st); while (k) st[sl++] = nb[--k]; st[sl] = 0;
        scat(st, words == 1 ? " word" : " words");
        if (!seq(st, last_foot) || sh_at[rows - 1][0] == 0xff) {
            con_goto(0, rows - 1); con_attr(0x07); pad(cols - 1);
            footer(st); scpy(last_foot, st); sh_at[rows - 1][0] = 0;
        }
        con_goto(1 + chars(ed.p + lay[cl], cur - lay[cl]), cl - top + 1);
        con_cursor(1);
        int key_ = key();
        con_cursor(0);
        int col = chars(ed.p + lay[cl], cur - lay[cl]);
        if (key_ != K_UP && key_ != K_DOWN && key_ != K_PGUP && key_ != K_PGDN) want_col = -1;
        if (key_ == K_ESC) break;
        if (key_ == K_F7) { spell_text(heading, &cur, &top); continue; }
        if (key_ == CTRL('x')) {
            if (confirm("Throw away the changes to this text?")) { bfree(&ed); editing = 0; sh_forget(); return; }
            sh_dirty(rows - 1);
            continue;
        }
        if (key_ == K_LEFT) { if (cur > 0) cur = prev_char(ed.p, cur); }
        else if (key_ == K_RIGHT) { if (cur < ed.len) cur = next_char(ed.p, cur, ed.len); }
        else if (key_ == K_HOME) cur = lay[cl];
        else if (key_ == K_END) { int b = cl + 1 < nlay ? lay[cl + 1] : ed.len; if (b > lay[cl] && b <= ed.len && (ed.p[b - 1] == '\n' || cl + 1 < nlay)) b = prev_char(ed.p, b); cur = b < lay[cl] ? lay[cl] : b; if (cl + 1 >= nlay) cur = ed.len; }
        else if (key_ == K_UP || key_ == K_DOWN || key_ == K_PGUP || key_ == K_PGDN) {
            if (want_col < 0) want_col = col;
            int target = cl + (key_ == K_UP ? -1 : key_ == K_DOWN ? 1 : key_ == K_PGUP ? -h : h);
            if (target < 0) target = 0;
            if (target >= nlay) target = nlay - 1;
            int a = lay[target], end = target + 1 < nlay ? lay[target + 1] : ed.len + 1, c = 0;
            cur = a;
            while (c < want_col && cur < ed.len && cur + 1 < end && ed.p[cur] != '\n') { cur = next_char(ed.p, cur, ed.len); c++; }
        } else if (key_ == 8) {
            if (cur > 0) {
                int p = prev_char(ed.p, cur);
                memmove(ed.p + p, ed.p + cur, ed.len - cur + 1);
                ed.len -= cur - p; cur = p;
            }
        } else if (key_ == K_DEL) {
            if (cur < ed.len) {
                int nx = next_char(ed.p, cur, ed.len);
                memmove(ed.p + cur, ed.p + nx, ed.len - nx + 1);
                ed.len -= nx - cur;
            }
        } else if (key_ == '\r' || key_ == '\n' || key_ == '\t' || (key_ >= 32 && key_ < 0x100 + 0 && key_ != 0x7f) || (key_ > 0x7f && key_ < 0x100)) {
            u8 e8[4]; int len;
            if (key_ == '\r') { e8[0] = '\n'; len = 1; }
            else if (key_ == '\t') { memcpy(e8, "    ", 4); len = 4; }
            else if (key_ < 0x80) { e8[0] = (u8)key_; len = 1; }
            else { e8[0] = (u8)(0xc0 | key_ >> 6); e8[1] = (u8)(0x80 | (key_ & 63)); len = 2; }
            bput(&ed, (const char *)e8, len);  // room at the end, then move the rest up
            ed.len -= len;
            memmove(ed.p + cur + len, ed.p + cur, ed.len - cur);
            memcpy(ed.p + cur, e8, len);
            ed.len += len; ed.p[ed.len] = 0;
            cur += len;
        } else if (key_ >= 0x800 && key_ < 0x10000 && key_ != K_ESC && (key_ < 0x100 || key_ > 0x200)) {
            u8 e8[3] = { (u8)(0xe0 | key_ >> 12), (u8)(0x80 | (key_ >> 6 & 63)), (u8)(0x80 | (key_ & 63)) };
            bput(&ed, (const char *)e8, 3);
            ed.len -= 3;
            memmove(ed.p + cur + 3, ed.p + cur, ed.len - cur);
            memcpy(ed.p + cur, e8, 3);
            ed.len += 3; ed.p[ed.len] = 0;
            cur += 3;
        }
    }
    sh_forget();
    sset(&e->text, ed.p);
    bfree(&ed);
    editing = 0;
}

// ================================================================ ending: save, wipe, leave
static char passphrase[200];
static LIB_JMP leave_to;                        // efi_main, where leave goes back to
static void leave(int code) {
    forget_everything();
    bfree(&ed);
    wipe(keys, sizeof keys); wipe(passphrase, sizeof passphrase); wipe(pool, sizeof pool);
    wipe(lay, sizeof lay);
    sh_forget();
    con_attr(0x07); con_clear();                 // the screen held the text too
    if (code == 2) print("diary: locked after 5 minutes without a key (saved). Type diary to open it again.\n");
    flush();
    lib_longjmp(leave_to, 1);                   // (efi_main returns: see there)
}
static void auto_lock(void) {
    if (editing && ed_entry && ed.p) sset(&ed_entry->text, ed.p);   // keep what was being written
    if (nentries || nnotebooks) save();
    leave(2);
}

// ================================================================ views
enum { ALL, NOTEBOOK, TAG, SEARCH, DAY, THIS_DAY };
static int filter = ALL;
static char fval[120];                          // the notebook, tag, search text or day
static int shown[100000], nshown;               // entries in the list, newest first

static int has_tag(const ENTRY *e, const char *tag) {
    const char *t = e->tags;
    int n = slen(tag);
    while (t && *t) {
        while (*t == ' ' || *t == ',') t++;
        const char *s = t;
        while (*t && *t != ',') t++;
        const char *end = t;
        while (end > s && end[-1] == ' ') end--;
        if (end - s == n) { int i = 0; while (i < n && lower((u8)s[i]) == lower((u8)tag[i])) i++; if (i == n) return 1; }
    }
    return 0;
}
static int wanted(const ENTRY *e) {
    switch (filter) {
    case NOTEBOOK: return sieq(e->notebook, fval);
    case TAG: return has_tag(e, fval);
    case SEARCH: return contains(e->title, fval) || contains(e->text, fval) || contains(e->tags, fval) ||
                        contains(e->location, fval) || contains(e->mood, fval) || contains(e->weather, fval);
    case DAY: return memeq(e->created, fval, 10);
    case THIS_DAY: return memeq(e->created + 5, fval + 5, 5);
    }
    return 1;
}
static void make_list(void) {
    nshown = 0;
    for (int i = 0; i < nentries; i++) if (wanted(&entries[i]) && nshown < 100000) shown[nshown++] = i;
    for (int i = 1; i < nshown; i++)            // newest first
        for (int j = i; j > 0 && scmp(entries[shown[j]].created, entries[shown[j - 1]].created) > 0; j--) {
            int t = shown[j]; shown[j] = shown[j - 1]; shown[j - 1] = t;
        }
}
static void view_title(char *out) {
    switch (filter) {
    case ALL: scpy(out, "diary: every notebook"); break;
    case NOTEBOOK: scpy(out, "diary: "); scat(out, fval); break;
    case TAG: scpy(out, "diary: tagged "); scat(out, fval); break;
    case SEARCH: scpy(out, "diary: entries with \""); scat(out, fval); scat(out, "\""); break;
    case DAY: { char d[40]; nice_date(fval, d); d[15] = 0; scpy(out, "diary: "); scat(out, d); break; }
    case THIS_DAY: scpy(out, "diary: on this day, in other years"); break;
    }
}

// Shows an entry; e: edit it, d: delete it. Returns 1 if it was deleted.
static void edit_entry(ENTRY *e, int fresh);
static int read_entry(int idx) {
    int top = 0;
    for (;;) {
        ENTRY *e = &entries[idx];
        con_clear();
        char d[40]; nice_date(e->created, d);
        bar(0, e->title[0] ? e->title : "(no title)", d);
        int r = 1;
        con_goto(1, r++); con_attr(0x08);
        print("%s", e->notebook);
        if (e->tags[0]) { print("   tags: "); show(e->tags, slen(e->tags), cols - 30); }
        con_goto(1, r++);
        if (e->location[0]) { print("at "); show(e->location, slen(e->location), 30); print("   "); }
        if (e->mood[0]) { print("mood: "); show(e->mood, slen(e->mood), 20); print("   "); }
        if (e->weather[0]) { print("weather: "); show(e->weather, slen(e->weather), 20); }
        if (!memeq(e->edited, e->created, 16) && e->edited[0]) { char x[40]; nice_date(e->edited, x); print("   (changed %s)", x); }
        con_attr(0x07);
        r++;
        int w = cols - 2, h = rows - r - 1;
        layout(e->text, slen(e->text), w);
        if (top > nlay - h) top = nlay - h;
        if (top < 0) top = 0;
        for (int i = 0; i < h && top + i < nlay; i++) {
            int a = lay[top + i], b = top + i + 1 < nlay ? lay[top + i + 1] : slen(e->text);
            while (b > a && e->text[b - 1] == '\n') b--;
            con_goto(1, r + i);
            show(e->text + a, b - a, w);
        }
        footer(nlay > h ? "  e edit   d delete   arrows, PgUp/PgDn: scroll   Esc: back"
                        : "  e edit   d delete   Esc: back");
        int k = key();
        if (k == K_ESC || k == 'q') return 0;
        if (k == K_DOWN) top++;
        else if (k == K_UP) top--;
        else if (k == K_PGDN || k == ' ') top += h - 1;
        else if (k == K_PGUP) top -= h - 1;
        else if (k == 'e' || k == '\r') edit_entry(e, 0);
        else if (k == 'd' && confirm("Delete this entry? It can't be undone.")) {
            free_entry(e);
            entries[idx] = entries[--nentries];
            if (!save()) message("Couldn't save the diary! Press a key.");
            return 1;
        }
    }
}

// The entry's details, then its text in the editor. fresh: a new entry (Esc at the title
// drops it).
static void edit_entry(ENTRY *e, int fresh) {
    char buf[200];
    con_clear();
    bar(0, fresh ? "New entry" : "Change entry", "Enter: next   Esc: done");
    int r = 2;
    con_goto(0, r + 12); con_attr(0x08);
    print("Tags: words separated by commas (family, work). Location: type one, or a number from the list.");
    con_attr(0x07);
    scpy(buf, e->title);
    if (!ask(r, "Title:", buf, sizeof buf)) { if (fresh) return; goto text; }
    sset(&e->title, buf);
    scpy(buf, e->notebook);
    ask(r + 1, "Notebook:", buf, sizeof buf);
    if (!buf[0]) scpy(buf, "Journal");
    sset(&e->notebook, buf);
    add_notebook(buf);
    scpy(buf, e->tags);
    ask(r + 2, "Tags:", buf, sizeof buf);
    sset(&e->tags, buf);
    if (nplaces) {
        con_goto(0, r + 4); con_attr(0x08);
        for (int i = 0; i < nplaces; i++) { print(" %d ", i + 1); show(places[i], slen(places[i]), 24); print("  "); }
        con_attr(0x07);
    }
    scpy(buf, e->location);
    ask(r + 3, "Location:", buf, sizeof buf);
    if (buf[0] >= '1' && buf[0] <= '8' && !buf[1] && buf[0] - '1' < nplaces) scpy(buf, places[buf[0] - '1']);
    sset(&e->location, buf);
    remember_place(buf);
    scpy(buf, e->mood);
    ask(r + 6, "Mood:", buf, sizeof buf);
    sset(&e->mood, buf);
    scpy(buf, e->weather);
    ask(r + 7, "Weather:", buf, sizeof buf);
    sset(&e->weather, buf);
text:
    wipe(buf, sizeof buf);
    {
        char h[200] = "Writing: ";
        scat(h, e->title[0] ? e->title : "(no title)");
        edit_text(e, h);
    }
    stamp(e->edited);
    if (!save()) message("Couldn't save the diary! Press a key.");
}

static void new_entry_here(void) {
    ENTRY *e = new_entry();
    if (!e) return;
    stamp(e->created); memcpy(e->edited, e->created, 17);
    e->notebook = sdup(filter == NOTEBOOK ? fval : nnotebooks ? notebooks[0] : "Journal");
    e->title = sdup(""); e->tags = sdup(filter == TAG ? fval : ""); e->location = sdup(nplaces ? places[0] : "");
    e->mood = sdup(""); e->weather = sdup(""); e->text = sdup("");
    int idx = nentries - 1;
    edit_entry(e, 1);
    if (!entries[idx].title[0] && !entries[idx].text[0]) {     // nothing written: drop it
        free_entry(&entries[idx]);
        nentries--;
    }
}

// Picks from a list of names (with counts): returns its index, or -1.
static int pick(const char *heading, char **names, const int *counts, int n, const char *extra_keys, int *extra) {
    int sel = 0, top = 0, h = rows - 3;
    *extra = 0;
    for (;;) {
        con_clear();
        bar(0, heading, 0);
        if (sel < top) top = sel;
        if (sel >= top + h) top = sel - h + 1;
        for (int i = 0; i < h && top + i < n; i++) {
            con_goto(2, i + 2);
            if (top + i == sel) con_attr(0x70);
            int s = show(names[top + i], slen(names[top + i]), cols - 20);
            pad(cols / 2 - s);
            if (counts) print(" %d", counts[top + i]);
            con_attr(0x07);
        }
        if (!n) { con_goto(2, 2); print("(none yet)"); }
        footer(extra_keys);
        int k = key();
        if (k == K_ESC || k == 'q') return -1;
        if (k == K_UP && sel > 0) sel--;
        if (k == K_DOWN && sel + 1 < n) sel++;
        if (k == '\r' && n) return sel;
        if (k >= 'a' && k <= 'z' && k != 'q') { *extra = k; return sel; }
    }
}

static void notebooks_view(void) {
    for (;;) {
        static char *names[MAX_LIST + 1];
        static int counts[MAX_LIST + 1];
        names[0] = "(every notebook)"; counts[0] = nentries;
        for (int i = 0; i < nnotebooks; i++) {
            names[i + 1] = notebooks[i]; counts[i + 1] = 0;
            for (int j = 0; j < nentries; j++) counts[i + 1] += sieq(entries[j].notebook, notebooks[i]);
        }
        int extra;
        int s = pick("Notebooks", names, counts, nnotebooks + 1, "  Enter: open   a: add   r: rename   x: remove an empty one   Esc: back", &extra);
        if (s < 0) return;
        char buf[100] = "";
        if (extra == 'a') {
            if (ask(rows - 1, "New notebook's name:", buf, sizeof buf) && buf[0]) { add_notebook(buf); save(); }
        } else if (extra == 'r' && s > 0) {
            scpy(buf, notebooks[s - 1]);
            if (ask(rows - 1, "New name:", buf, sizeof buf) && buf[0] && notebook_index(buf) < 0) {
                for (int j = 0; j < nentries; j++) if (sieq(entries[j].notebook, notebooks[s - 1])) sset(&entries[j].notebook, buf);
                if (filter == NOTEBOOK && sieq(fval, notebooks[s - 1])) scpy(fval, buf);
                sset(&notebooks[s - 1], buf);
                save();
            }
        } else if (extra == 'x' && s > 0) {
            if (counts[s]) message("Only an empty notebook can be removed (move or delete its entries first).");
            else { sfree(notebooks[s - 1]); notebooks[s - 1] = notebooks[--nnotebooks]; save(); }
        } else if (!extra) {
            if (s == 0) filter = ALL; else { filter = NOTEBOOK; scpy(fval, notebooks[s - 1]); }
            return;
        }
    }
}

static void tags_view(void) {
    static char *names[500];
    static int counts[500];
    int n = 0;
    for (int i = 0; i < nentries; i++) {
        const char *t = entries[i].tags;
        while (*t) {
            while (*t == ' ' || *t == ',') t++;
            const char *s = t;
            while (*t && *t != ',') t++;
            const char *end = t;
            while (end > s && end[-1] == ' ') end--;
            if (end == s) continue;
            char tag[100]; int l = (int)(end - s) < 99 ? (int)(end - s) : 99;
            memcpy(tag, s, l); tag[l] = 0;
            int j = 0;
            while (j < n && !sieq(names[j], tag)) j++;
            if (j == n && n < 500) { names[n] = sdup(tag); counts[n++] = 0; }
            if (j < n) counts[j]++;
            wipe(tag, sizeof tag);
        }
    }
    for (int i = 1; i < n; i++)                 // most used first
        for (int j = i; j > 0 && counts[j] > counts[j - 1]; j--) {
            char *t = names[j]; names[j] = names[j - 1]; names[j - 1] = t;
            int c = counts[j]; counts[j] = counts[j - 1]; counts[j - 1] = c;
        }
    int extra;
    int s = pick("Tags", names, counts, n, "  Enter: entries with this tag   Esc: back", &extra);
    if (s >= 0 && !extra) { filter = TAG; scpy(fval, names[s]); }
    for (int i = 0; i < n; i++) sfree(names[i]);
}

static void calendar_view(void) {
    EFI_TIME t = now_time();
    int y = t.Year, m = t.Month, d = t.Day;
    for (;;) {
        con_clear();
        char head[60];
        scpy(head, "Calendar: ");
        scat(head, MONTHS[m - 1]);
        char yy[8] = { (char)('0' + y / 1000), (char)('0' + y / 100 % 10), (char)('0' + y / 10 % 10), (char)('0' + y % 10), 0 };
        scat(head, " "); scat(head, yy);
        bar(0, head, 0);
        int x0 = (cols - 7 * 6) / 2, y0 = 3;
        for (int i = 0; i < 7; i++) { con_goto(x0 + i * 6, y0); con_attr(0x08); print("%s", DAYS[i]); }
        con_attr(0x07);
        int first = weekday(y, m, 1), nd = month_days(y, m);
        int month_count = 0;
        for (int day = 1; day <= nd; day++) {
            char key_[11];
            two(key_, y / 100); two(key_ + 2, y % 100); key_[4] = '-'; two(key_ + 5, m); key_[7] = '-'; two(key_ + 8, day); key_[10] = 0;
            int count = 0;
            for (int j = 0; j < nentries; j++) count += memeq(entries[j].created, key_, 10);
            month_count += count;
            int cell = first + day - 1;
            con_goto(x0 + cell % 7 * 6, y0 + 2 + cell / 7 * 2);
            con_attr(day == d ? 0x70 : count ? 0x0e : 0x07);
            print(day < 10 ? " %d" : "%d", day);
            if (count) print(count > 9 ? "+" : "*");
            con_attr(0x07);
        }
        con_goto(x0, y0 + 15); con_attr(0x08);
        print("* = written that day. %d entr%s this month.", month_count, month_count == 1 ? "y" : "ies");
        con_attr(0x07);
        footer("  arrows: day   PgUp/PgDn: month   Enter: that day's entries   t: today   Esc: back");
        int k = key();
        if (k == K_ESC || k == 'q') return;
        if (k == K_LEFT) d--;
        if (k == K_RIGHT) d++;
        if (k == K_UP) d -= 7;
        if (k == K_DOWN) d += 7;
        if (k == K_PGUP) { if (--m < 1) { m = 12; y--; } }
        if (k == K_PGDN) { if (++m > 12) { m = 1; y++; } }
        if (k == 't') { y = t.Year; m = t.Month; d = t.Day; }
        while (d < 1) { if (--m < 1) { m = 12; y--; } d += month_days(y, m); }
        while (d > month_days(y, m)) { d -= month_days(y, m); if (++m > 12) { m = 1; y++; } }
        if (k == '\r') {
            filter = DAY;
            two(fval, y / 100); two(fval + 2, y % 100); fval[4] = '-'; two(fval + 5, m); fval[7] = '-'; two(fval + 8, d); fval[10] = 0;
            return;
        }
    }
}

// ================================================================ the passphrase
// Words for suggesting a passphrase: 256 short, common, easy to type ones, so 7 of them
// chosen at random are 56 bits (with Argon2id's second per guess, out of reach of guessing).
static const char *WORDS[256] = {
    "acid", "acorn", "actor", "adult", "agent", "alarm", "album", "alley", "amber", "angle", "ankle", "apple",
    "apron", "arena", "arrow", "atlas", "attic", "aunt", "award", "bacon", "badge", "bagel", "baker", "banjo",
    "barn", "basin", "beach", "beard", "bell", "belt", "bench", "berry", "bike", "bird", "blade", "blank",
    "blaze", "blimp", "board", "boat", "bonus", "boot", "brain", "bread", "brick", "brook", "brush", "bucket",
    "cabin", "cable", "cake", "camel", "candy", "canoe", "cargo", "carrot", "castle", "cedar", "chair", "chalk",
    "cheek", "chess", "chief", "chimney", "cider", "cliff", "cloak", "cloud", "clown", "coach", "coast", "cobra",
    "comet", "coral", "couch", "crane", "crate", "crown", "cube", "dairy", "daisy", "dance", "delta", "denim",
    "desk", "diary", "dingo", "dolphin", "donkey", "dough", "dove", "dragon", "drum", "duck", "eagle", "easel",
    "elbow", "ember", "empire", "engine", "fable", "fairy", "falcon", "feast", "fence", "ferry", "fiddle", "field",
    "flame", "flask", "flute", "forest", "fossil", "fox", "frost", "fudge", "gadget", "garden", "garlic", "gecko",
    "ghost", "giant", "ginger", "glove", "goat", "grape", "gravy", "guitar", "hammer", "harbor", "harp", "hazel",
    "hedge", "helmet", "heron", "hippo", "honey", "hook", "horse", "hotel", "igloo", "index", "iris", "island",
    "ivory", "jacket", "jaguar", "jelly", "jewel", "joker", "judge", "juice", "jungle", "kayak", "kettle", "kiosk",
    "kite", "koala", "label", "ladder", "lamp", "lantern", "laser", "lemon", "lily", "lizard", "llama", "lobster",
    "locket", "lotus", "lunar", "magnet", "mango", "maple", "marble", "meadow", "melon", "mirror", "mitten", "monkey",
    "moose", "motor", "muffin", "nectar", "needle", "noodle", "nugget", "oasis", "ocean", "olive", "onion", "orbit",
    "otter", "owl", "oyster", "paddle", "panda", "parrot", "pasta", "peach", "pebble", "pencil", "pepper", "piano",
    "pickle", "pigeon", "pilot", "pirate", "planet", "plum", "pony", "potato", "pretzel", "puzzle", "quilt", "rabbit",
    "radar", "radio", "raven", "ribbon", "river", "robin", "rocket", "saddle", "salmon", "sandal", "scarf", "shovel",
    "silver", "sketch", "sleigh", "spider", "spoon", "squid", "stable", "statue", "sugar", "summit", "swan", "table",
    "tiger", "tomato", "tulip", "tunnel", "turtle", "velvet", "violin", "wagon", "walnut", "whale", "willow", "zebra",
    "acrobat", "bamboo", "cactus", "walrus" };

static void suggest(char *out) {
    u8 r[7];
    random_bytes(r, 7);
    out[0] = 0;
    for (int i = 0; i < 7; i++) { if (i) scat(out, " "); scat(out, WORDS[r[i]]); }
    wipe(r, sizeof r);
}

// Asks for a new passphrase (twice). 1 if one was set (in passphrase).
static int new_passphrase(int row) {
    char a[200], b[200], s[120];
    suggest(s);
    con_goto(0, row); con_attr(0x07);
    print("Choose a passphrase. Nobody can open the diary without it, and it can't be recovered if\n");
    print("it's forgotten: write it down and keep it somewhere safe. Several random words are best,\n");
    print("for example (chosen at random just now, for you):\n\n");
    con_attr(0x0e); print("    %s\n\n", s); con_attr(0x07);
    print("It isn't shown as you type. Esc: stop.\n");
    for (;;) {
        a[0] = b[0] = 0;
        con_goto(0, row + 8); pad(cols - 1); con_goto(0, row + 8); con_attr(0x0f); print("Passphrase:        "); con_attr(0x07);
        if (!input(20, row + 8, a, sizeof a, 1)) { wipe(s, sizeof s); return 0; }
        con_goto(0, row + 9); pad(cols - 1); con_goto(0, row + 9); con_attr(0x0f); print("Again, to check:   "); con_attr(0x07);
        if (!input(20, row + 9, b, sizeof b, 1)) { wipe(s, sizeof s); wipe(a, sizeof a); return 0; }
        con_goto(0, row + 11); pad(cols - 1); con_goto(0, row + 11);
        if (!seq(a, b)) { con_attr(0x0c); print("They're different: try again."); con_attr(0x07); continue; }
        if (slen(a) < 12) { con_attr(0x0c); print("Use at least 12 characters (a few words)."); con_attr(0x07); continue; }
        scpy(passphrase, a);
        wipe(a, sizeof a); wipe(b, sizeof b); wipe(s, sizeof s);
        return 1;
    }
}

// Picks settings for this computer, makes a fresh salt and the keys.
static int set_keys(int row) {
    con_goto(0, row); con_attr(0x08); print("Making the keys (about a second)..."); con_attr(0x07);
    u64 total, avail, largest;
    memory_info(&total, &avail, &largest);
    mem_kib = largest > (512ull << 20) ? MEM_KIB : MEM_KIB / 4;    // small computers: 16 MB
    passes = calibrate(mem_kib);
    random_bytes(salt, 32);
    return derive(passphrase, mem_kib, passes, salt);
}

static void change_passphrase(void) {
    con_clear();
    bar(0, "Change the passphrase", 0);
    if (!new_passphrase(2)) return;
    if (!set_keys(14) || !save()) message("Couldn't save with the new passphrase: the old one still works. Press a key.");
    else message("Saved with the new passphrase. Press a key.");
    wipe(passphrase, sizeof passphrase);
}

// ================================================================ start
static void main_view(void) {
    int sel = 0, top = 0;
    for (;;) {
        make_list();
        if (sel >= nshown) sel = nshown - 1;
        if (sel < 0) sel = 0;
        int h = rows - 3;
        if (sel < top) top = sel;
        if (sel >= top + h) top = sel - h + 1;
        con_clear();
        char title[200], count[40];
        view_title(title);
        scpy(count, ""); { char n[12]; int k = 0, v = nshown; do { n[k++] = (char)('0' + v % 10); v /= 10; } while (v);
            int l = 0; while (k) count[l++] = n[--k]; count[l] = 0; }
        scat(count, nshown == 1 ? " entry " : " entries ");
        bar(0, title, count);
        for (int i = 0; i < h && top + i < nshown; i++) {
            ENTRY *e = &entries[shown[top + i]];
            con_goto(0, i + 1);
            int me = top + i == sel;
            con_attr(me ? 0x70 : 0x07);
            char d[40]; nice_date(e->created, d);
            print(" %s  ", d);
            int used = slen(d) + 3;
            if (!me) con_attr(0x0f);
            used += show(e->title[0] ? e->title : "(no title)", slen(e->title[0] ? e->title : "(no title)"), cols - used - 20);
            if (!me) con_attr(0x08);
            if (filter != NOTEBOOK && used + 4 < cols) { print("  "); used += 2 + show(e->notebook, slen(e->notebook), cols - used - 3); }
            if (e->tags[0] && used + 4 < cols) { print("  #"); used += 3 + show(e->tags, slen(e->tags), cols - used - 4); }
            if (me) pad(cols - used - 1);
            con_attr(0x07);
        }
        if (!nshown) {
            con_goto(2, 2);
            print(filter == ALL ? "No entries yet: press n to write the first one." : "No entries here.");
        }
        footer("  n new  Enter read  / search  b notebooks  t tags  c calendar  o on this day  a all  p passphrase  q quit");
        int k = key();
        if (k == 'q' || k == K_ESC) {
            if (filter != ALL && k == K_ESC) { filter = ALL; continue; }
            return;
        }
        if (k == K_UP && sel > 0) sel--;
        if (k == K_DOWN && sel + 1 < nshown) sel++;
        if (k == K_PGUP) sel -= h;
        if (k == K_PGDN) sel += h;
        if (k == K_HOME) sel = 0;
        if (k == K_END) sel = nshown - 1;
        if (k == 'n') { new_entry_here(); sel = 0; }
        if (k == '\r' && nshown) read_entry(shown[sel]);
        if (k == 'b') { notebooks_view(); sel = 0; }
        if (k == 't') { tags_view(); sel = 0; }
        if (k == 'c') { calendar_view(); sel = 0; }
        if (k == 'a') { filter = ALL; sel = 0; }
        if (k == 'o') { filter = THIS_DAY; stamp(fval); sel = 0; }
        if (k == 'p') change_passphrase();
        if (k == '/') {
            char buf[100] = "";
            if (ask(rows - 1, "Search for:", buf, sizeof buf) && buf[0]) { filter = SEARCH; scpy(fval, buf); sel = 0; }
            wipe(buf, sizeof buf);
        }
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (lib_setjmp(leave_to)) return 0;         // leave (everything wiped) comes back here
    con_size(&cols, &rows);
    last_key_ms = now_ms();
    con_attr(0x07); con_clear(); con_cursor(0);
    const char *path = kind(VAULT) ? VAULT : kind(VAULT_NEW) ? VAULT_NEW : kind(VAULT_OLD) ? VAULT_OLD : 0;
    if (!path) {                                // the first time: make one
        bar(0, "diary: a new diary", 0);
        con_goto(0, 2);
        print("This makes an encrypted diary in /home/diary.vault.\n");
        if (!new_passphrase(4)) { leave(0); return 0; }
        if (!set_keys(16)) { print("\nNot enough memory.\n"); leave(0); return 1; }
        add_notebook("Journal");
        if (!save()) { con_goto(0, 18); print("Couldn't save /home/diary.vault (is the stick write-protected?)\n"); key(); leave(0); return 1; }
        wipe(passphrase, sizeof passphrase);
    } else {
        UINTN len = 0;
        u8 *v = (u8 *)read_file(path, &len);
        if (!v) { print("diary: can't read %s\n", path); return 1; }
        bar(0, "diary", 0);
        for (int tries = 0; ; tries++) {
            con_goto(0, 2); pad(cols - 1);
            con_goto(0, 2); con_attr(0x0f); print("Passphrase: "); con_attr(0x07);
            passphrase[0] = 0;
            if (!input(12, 2, passphrase, sizeof passphrase, 1)) { free(v); leave(0); return 0; }
            con_goto(0, 4); pad(cols - 1); con_goto(0, 4); con_attr(0x08); print("Opening..."); con_attr(0x07);
            const char *why;
            int r = open_vault(v, len, passphrase, &why);
            wipe(passphrase, sizeof passphrase);
            if (r > 0) break;
            con_goto(0, 4); pad(cols - 1); con_goto(0, 4); con_attr(0x0c); print("%s", why); con_attr(0x07);
            if (r < 0 || tries == 4) { print("\n"); key(); free(v); leave(0); return 1; }
        }
        free(v);
        if (path != VAULT) save();              // a save was cut short last time: finish it
    }
    main_view();
    if (!save()) { con_clear(); print("diary: couldn't save! Press a key to leave anyway (Esc: stay).\n"); if (key() == K_ESC) main_view(); }
    leave(0);
    return 0;
}
