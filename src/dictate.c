// Dictation for the editors: see dictate.h. The mics are micd's (MIC_SERVICE: the last 30 s,
// 16 kHz mono), the words whisperd's (WHISPER_SERVICE), as for hey paddy in src/os.c.
#include "lib.h"
#include "dictate.h"

static MIC_SERVICE *mics(void) {
    MIC_SERVICE *m = config_table(&MIC_SERVICE_ID);
    return m && m->magic == MIC_SERVICE_MAGIC ? m : 0;
}
static WHISPER_SERVICE *whisperd(void) {
    WHISPER_SERVICE *w = config_table(&WHISPER_SERVICE_ID);
    return w && w->magic == WHISPER_SERVICE_MAGIC ? w : 0;
}

#ifdef DICTATE_TEST
// make -B build/bin/texty.efi TEST=-DDICTATE_TEST (or tvim): the "mics" are /home/dictate.wav
// (16 kHz mono, 16-bit), heard as if said from when dictation starts, then silence
static i16 *tw;
static u32 tn;
static u64 t0;
static int t_state(void) { return 1; }
static const char *t_why(void) { return ""; }
static u64 t_now(void) { return (time_us() - t0) * MIC_RATE / 1000000; }
static u32 t_get(u64 from, i16 *out, u32 n) {
    for (u32 i = 0; i < n; i++) out[i] = from + i < tn ? tw[from + i] : 0;
    return n;
}
static MIC_SERVICE test_mics = { MIC_SERVICE_MAGIC, t_state, t_why, t_now, t_get, 0, 0 };
static MIC_SERVICE *test_mic(void) {
    UINTN len;
    char *f = read_file("/home/dictate.wav", &len);
    if (!f || len < 44) return 0;
    tw = (i16 *)(f + 44); tn = (u32)((len - 44) / 2); t0 = time_us();
    return &test_mics;
}
#endif

static void add_num(char *s, u64 v) {
    char d[24]; int n = 0;
    do d[n++] = (char)('0' + v % 10); while ((v /= 10) && n < 23);
    int l = slen(s);
    while (n) s[l++] = d[--n];
    s[l] = 0;
}

// whisper's words as plain ASCII text on one line: curly quotes, dashes and ... made plain,
// [BLANK_AUDIO] and (music)-style notes left out, spaces tidied
static int tidy(const char *in, char *out, int max) {
    int n = 0, depth = 0;
    for (const u8 *p = (const u8 *)in; *p && n < max - 4; p++) {
        const char *put = 0;
        char one[2] = { 0, 0 };
        if (p[0] == 0xe2 && p[1] == 0x80 && p[2]) {
            u8 c = p[2];
            put = c == 0x98 || c == 0x99 ? "'" : c == 0x9c || c == 0x9d ? "\"" : c == 0x93 || c == 0x94 ? "-" : c == 0xa6 ? "..." : " ";
            p += 2;
        } else if (*p == '[' || *p == '(') { depth++; continue; }
        else if (*p == ']' || *p == ')') { if (depth) depth--; continue; }
        else if (*p == '\n' || *p == '\r' || *p == '\t') put = " ";
        else if (*p >= 0x80) { while ((p[1] & 0xc0) == 0x80) p++; continue; }   // other non-ASCII: dropped
        else { one[0] = (char)*p; put = one; }
        if (depth) continue;
        for (; *put && n < max - 1; put++) {
            if (*put == ' ' && (n == 0 || out[n - 1] == ' ')) continue;
            out[n++] = *put;
        }
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    return n;
}

int dictate(char *out, int max, void (*status)(const char *s), void (*restore)(void)) {
    char st[160];
    out[0] = 0;
    MIC_SERVICE *m = mics();
#ifdef DICTATE_TEST
    if (!m) m = test_mic();
#endif
    if (!m) {
        status("starting the microphones...");
        run_program("micd", "-boot", 0, 0);
        restore();
        m = mics();
    }
    if (!m) { scpy(out, "dictation needs the built-in microphones (micd: the ThinkPad build)"); return -1; }
    for (int i = 0; i < 300 && m->state() == 0; i++) sleep_ms(10);
    if (m->state() < 0) { scpy(out, "no microphones: "); scat(out, m->why()); return -1; }
    WHISPER_SERVICE *w = whisperd();
    if (!w) {                               // whisper, loaded in the background while you talk
        char model[40], a[64] = "-boot -m ";
        if (!conf_get("/home/.wake", "whisper", model, sizeof model)) scpy(model, "base.en");
        scat(a, model);
        run_program("whisperd", a, 0, 0);
        restore();
        w = whisperd();
    }
    if (!w) { scpy(out, "whisper isn't ready (whisperd, and a model in /models: make fetch)"); return -1; }

    // Listen: until a key, or 2 s of quiet after talking, or 28 s (micd keeps 30)
#ifdef DICTATE_TEST
    if (m == &test_mics) t0 = time_us();    // (the test's talking starts now)
#endif
    u64 from = m->now(), seen = from, last_voice = 0;
    float quiet = -1, level = 0;            // the room's level, so talking stands out from it; now's
    int spoke = 0, shown = -1;
    static i16 blk[1600];
    for (;;) {
        int k = pollkey();
        if (k == K_ESC) { status(""); return 0; }
        if (k >= 0) break;
        u64 now = m->now();
        while (now - seen >= 1600) {        // 0.1 s at a time
            m->get(seen, blk, 1600);
            float e = 0;
            for (int i = 0; i < 1600; i++) e += (float)blk[i] * blk[i];
            e /= 1600;
            seen += 1600;
            if (quiet < 0 || e < quiet) quiet = e; else quiet += (e - quiet) * 0.005f;
            if (e > quiet * 8 + 100) { spoke = 1; last_voice = seen; }
            level = e;
        }
        if (spoke && seen - last_voice > 2 * MIC_RATE) break;
        if (now - from > 28 * MIC_RATE) break;
        int bars = 0;
        for (float l = level; l > 30 && bars < 10; l /= 4) bars++;
        int secs = (int)((now - from) / MIC_RATE);
        if (secs * 16 + bars != shown) {
            shown = secs * 16 + bars;
            scpy(st, "listening ");
            add_num(st, (u64)secs);
            scat(st, " s  [");
            for (int i = 0; i < 10; i++) scat(st, i < bars ? "#" : " ");
            scat(st, "]  talk, then any key (it stops by itself after a pause); Esc: never mind");
            status(st);
        }
        sleep_ms(30);
    }
    u32 n = (u32)(m->now() - from);
    if (n > 30 * MIC_RATE) n = 30 * MIC_RATE;
    i16 *s = malloc((UINTN)n * 2 + 2);
    if (!s) { scpy(out, "not enough memory"); return -1; }
    n = m->get(from, s, n);
    int pct = 0, r;
    while ((r = w->state(&pct)) == 0) {     // still loading
        scpy(st, "loading whisper ");
        add_num(st, (u64)pct);
        scat(st, "%... (Esc: never mind)");
        status(st);
        if (pollkey() == K_ESC) { free(s); status(""); return 0; }
        sleep_ms(100);
    }
    if (r < 0) { free(s); scpy(out, "whisper didn't load (is its model in /models?)"); return -1; }
    status("writing it down...");
    static char raw[4096];
    raw[0] = 0;
    int got = w->text(s, n, raw, sizeof raw);
    free(s);
    if (got < 0) { scpy(out, "whisper isn't ready"); return -1; }
    status("");
    return tidy(raw, out, max);
}
