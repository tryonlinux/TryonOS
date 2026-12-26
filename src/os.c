// TryonOS: a tiny OS that boots from a USB stick on any UEFI x86_64 PC.
// The shell itself only knows `cd`, `help` and jobs (&, jobs, fg, bg). Every other command is a program in
// /bin on the stick or a folder in it (ls.efi, apps/basic.efi, games/snake.efi ...). Your files live in /home, manual
// pages in /man. /EFI, which makes the stick boot, is protected.
#include "lib.h"
#include "voice/voice.h"                     // (the say voice's service: the status bar shows it)
#ifdef HDA
#include "drivers/sound/hda/hda.c"          // real sound hardware: the sound service (HDA=1)
#endif
// The status bar's row at the top (con.c; filled in by status_bar below)
int con_bar(int on);
int con_bar_cols(void);
void con_bar_set(const CHAR16 *ch, const u8 *at, int n);

// ---------------------------------------------------------------- built-in commands
static void cmd_cd(const char *a) {
    if (!*a || seq(a, "~")) { scpy(cwd, "\\home"); return; }
    if (!valid_path(a) || kind(a) != 2) { print("no such directory: %s\n", a); return; }
    char p[400];
    full_path(a, p);
    scpy(cwd, p);
}

// `help` lists the programs in /bin and its folders, in groups. Each program carries its own one-line description (see ABOUT in
// lib.h), so the shell needs to know nothing about the programs in advance.
static void about_of(const char *path, char *usage, char *text) {   // path: /bin/games/snake.efi
    usage[0] = text[0] = 0;
    CHAR16 w[120];
    int i = 0;
    for (; path[i] && i < 119; i++) w[i] = (u8)(path[i] == '/' ? '\\' : path[i]);
    w[i] = 0;
    FILE *f;
    if (ERR(vol->Open(vol, &f, w, MODE_READ, 0))) return;
    FILE_INFO *fi = finfo(f);
    UINTN n = fi ? fi->FileSize : 0;
    char *buf = n ? malloc(n + 1) : 0;
    if (buf && !ERR(f->Read(f, &n, buf))) {
        static const char key[] = "TRYONOS-ABOUT:";
        for (UINTN j = 0; j + sizeof key < n; j++) {
            if (buf[j] != 'T' || !memeq(buf + j, key, sizeof key - 1)) continue;
            char *q = buf + j + sizeof key - 1;
            int k = 0;
            while (q < buf + n && *q && *q != '\t' && k < 79) usage[k++] = *q++;
            usage[k] = 0;
            if (q < buf + n && *q == '\t') q++;
            k = 0;
            while (q < buf + n && *q && k < 70) text[k++] = *q++;
            text[k] = 0;
            break;
        }
    }
    free(buf);
    f->Close(f);
}

// The list goes into a buffer, then out through the pager, a screenful at a time.
static char help_text[24000];
static void say(const char *s) { int n = slen(help_text); if (n + slen(s) < (int)sizeof help_text - 1) scpy(help_text + n, s); }

// One group: the programs in /bin/<folder> (folder "": /bin itself), with what each does.
static void group(const char *folder, const char *title) {
    static char names[128][64];
    char dir[80] = "/bin";
    if (folder[0]) { scat(dir, "/"); scat(dir, folder); }
    int n = list_dir_abs(dir, names, 128), count = 0;
    for (int i = 0; i < n; i++) {
        int len = slen(names[i]);
        for (char *c = names[i]; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
        if (len > 4 && sieq(names[i] + len - 4, ".efi")) scpy(names[count++], names[i]);
    }
    if (!count) return;
    for (int i = 1; i < count; i++)                 // sort by name
        for (int j = i; j > 0 && scmp(names[j - 1], names[j]) > 0; j--) {
            char t[64]; scpy(t, names[j]); scpy(names[j], names[j - 1]); scpy(names[j - 1], t);
        }
    say(title); say(":\n");
    for (int i = 0; i < count; i++) {
        char usage[80], text[72], cmd[100], path[160];
        scpy(path, dir); scat(path, "/"); scat(path, names[i]);
        about_of(path, usage, text);
        names[i][slen(names[i]) - 4] = 0;
        scpy(cmd, names[i]);
        if (usage[0]) { scat(cmd, " "); scat(cmd, usage); }
        char line[300] = "  ";
        scat(line, cmd);
        for (int k = slen(cmd); k < 20; k++) scat(line, " ");   // the descriptions line up
        scat(line, " "); scat(line, text);
        int first = 1;                              // its other names
        for (int a = 0; program_aliases[a][0]; a++)
            if (seq(program_aliases[a][1], names[i])) { scat(line, first ? " (also " : ", "); scat(line, program_aliases[a][0]); first = 0; }
        if (!first) scat(line, ")");
        int cols, rows;                             // one screen line each
        con_size(&cols, &rows);
        if (slen(line) > cols - 1 && cols > 4) { line[cols - 4] = 0; scat(line, "..."); }
        say(line); say("\n");
    }
}

static void help(void) {
    help_text[0] = 0;
    say("Built into the shell:\n"
        "  cd <dir>             change directory  (cd .. up, cd / top, cd home)\n"
        "  help [command]       this list, or a command's manual (also: man)\n"
        "  a | b                pipe: a's output goes into b (help | grep game | more)\n"
        "  a > file, a >> file  save a's output in a file, or add it to the end\n"
        "  a &, jobs, fg, bg    run a without a pane; Ctrl+Z stops a program (help jobs)\n");
    group("", "Commands");
    group("apps", "Apps");
    group("system", "System");
    group("games", "Games");
    group("tcc", "Programming");
    static char dirs[32][64];                       // any other folders someone added to /bin
    int n = list_dir_abs("/bin", dirs, 32);
    for (int i = 0; i < n; i++) {
        int dot = 0;
        for (char *c = dirs[i]; *c; c++) dot |= *c == '.';
        if (!dot && !sieq(dirs[i], "apps") && !sieq(dirs[i], "system") && !sieq(dirs[i], "games") && !sieq(dirs[i], "tcc")) group(dirs[i], dirs[i]);
    }
    say("Programs are in /bin and its folders: add more by copying .EFI files there.\n"
        "Type help <command> for more about one of them.\n");
    page(help_text, (UINTN)slen(help_text));
}

// `help <command>` (or `man <command>`): shows /man/<command>.txt one screen at a time.
static char *read_whole(const char *path, UINTN *len) {    // a whole file, by its path from the top of the stick
    CHAR16 w[200];
    int i = 0;
    for (; path[i] && i < 199; i++) w[i] = (u8)path[i];
    w[i] = 0;
    FILE *f;
    if (ERR(vol->Open(vol, &f, w, MODE_READ, 0))) return 0;
    FILE_INFO *fi = finfo(f);
    if (!fi || (fi->Attribute & ATTR_DIR)) { f->Close(f); return 0; }
    UINTN n = fi->FileSize;
    char *buf = malloc(n + 1);
    if (buf && ERR(f->Read(f, &n, buf))) { free(buf); buf = 0; }
    f->Close(f);
    if (buf) { buf[n] = 0; *len = n; }
    return buf;
}


static void man(const char *name) {
    if (!valid_name(name)) { print("help: bad name: %s\n", name); return; }
    name = real_name(name);                         // help rm: del's page
    char path[160];
    UINTN n;
    scpy(path, "\\man\\"); scat(path, name); scat(path, ".txt");
    char *t = read_whole(path, &n);
    if (t) { page(t, n); free(t); return; }
    if (!find_program(name, path)) { print("help: no such command: %s\n", name); return; }
    char usage[80], text[72];
    about_of(path, usage, text);
    print("No manual page for %s (it would be /man/%s.txt).\n", name, name);
    if (text[0]) print("  %s %s    %s\n", name, usage, text);
}

// ---------------------------------------------------------------- running programs
// A program is /bin/<name>.efi or /bin/<folder>/<name>.efi on the USB stick (lib.c's
// find_program). It gets "<cwd>|<arguments>"
// as its load options and returns to the shell when it exits.

// ---------------------------------------------------------------- line input: history and Tab completion
// tryonos:~>  where ~ is /home, as on Linux (/home/games shows as ~/games). On a laptop whose
// battery TryonOS can read, the charge comes first: green plugged in, yellow under 30%, red
// under 10% (help battery).
static void prompt(void) {
    BATTERY b;
    if (!con_bar_cols() && battery(&b, 0)) {       // (the status bar shows it, when it's there)
        con_attr(b.ac || b.charging ? 0x0a : b.percent < 10 || b.critical ? 0x0c : b.percent < 30 ? 0x0e : 0x07);
        print("%d%% ", b.percent);
        con_attr(0x07);
    }
    print("tryonos:");
    const char *p = cwd;
    if (memeq(p, "\\home", 5) && (p[5] == 0 || p[5] == '\\')) { putch('~'); p += 5; }
    else if (!p[0] || !p[1]) { putch('/'); p = ""; }
    for (; *p; p++) putch(*p == '\\' ? '/' : *p);
    print("> ");
}

#define NHIST 32
static char hist[NHIST][300];
static int nhist;

static const char *builtins[] = {"help", "man", "cd", "jobs", "fg", "bg"};
#define NCAND 256
static char cand[NCAND][100];
static u8 cand_dir[NCAND];
static int ncand;

static int starts_with_nocase(const char *pre, const char *s) {
    while (*pre) if (upper(*pre++) != upper(*s++)) return 0;
    return 1;
}
static void add_cand(const char *name, int dir, const char *pre) {
    if (ncand == NCAND || !starts_with_nocase(pre, name)) return;
    for (int i = 0; i < ncand; i++) if (sieq(cand[i], name)) return;
    scpy(cand[ncand], name);
    cand_dir[ncand++] = (u8)dir;
}
// Adds the names in directory d (closing it). Programs: only *.efi, without the extension.
static void add_dir_cands(FILE *d, const char *pre, int programs) {
    static union { FILE_INFO fi; u8 raw[1024]; } e;
    for (;;) {
        UINTN n = sizeof e;
        if (ERR(d->Read(d, &n, &e)) || n == 0) break;
        CHAR16 *nm = e.fi.Name;
        if (nm[0] == '.') continue;                         // ., .., and macOS ._ files
        char name[100];
        int len = 0;
        for (; nm[len] && len < 99; len++) name[len] = nm[len] < 127 ? (char)nm[len] : '?';
        name[len] = 0;
        int dir = (e.fi.Attribute & ATTR_DIR) != 0;
        if (programs) {
            if (dir || len < 5 || !sieq(name + len - 4, ".efi")) continue;
            name[len - 4] = 0;
            for (char *c = name; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
        }
        add_cand(name, dir, pre);
    }
    d->Close(d);
}

static void show(const char *s, int n) { for (int i = 0; i < n; i++) putch(s[i]); }
static void erase(int n) { for (int i = 0; i < n; i++) puts_("\b \b"); }

// Tab: completes the word before the cursor. A second Tab lists the choices.
static void complete(char *b, int *n, int max, int again) {
    int ws = *n;
    while (ws > 0 && b[ws - 1] != ' ') ws--;
    int first = 1;
    for (int i = 0; i < ws; i++) if (b[i] != ' ') first = 0;
    char pre[100];
    int plen = *n - ws < 99 ? *n - ws : 99;
    memcpy(pre, b + ws, plen); pre[plen] = 0;

    ncand = 0;
    if (first) {
        for (int i = 0; i < (int)(sizeof builtins / sizeof *builtins); i++) add_cand(builtins[i], 0, pre);
        static char dirs[32][64];                   // programs in /bin and its folders, and aliases
        int nd = list_dir_abs("/bin", dirs, 32);
        for (int i = -1; i < nd; i++) {
            CHAR16 w[80] = L"\\bin";
            if (i >= 0) {
                int dot = 0;
                for (char *c = dirs[i]; *c; c++) dot |= *c == '.';
                if (dot) continue;
                int k = 4;
                w[k++] = '\\';
                for (char *c = dirs[i]; *c && k < 78; c++) w[k++] = (u8)*c;
                w[k] = 0;
            }
            FILE *d;
            if (!ERR(vol->Open(vol, &d, w, MODE_READ, 0))) add_dir_cands(d, pre, 1);
        }
        for (int i = 0; program_aliases[i][0]; i++) add_cand(program_aliases[i][0], 0, pre);
    } else {
        FILE *d = fopen_("", MODE_READ, 0);
        if (d) add_dir_cands(d, pre, 0);
    }
    if (!ncand) return;

    int common = slen(cand[0]);                             // how far all the choices agree
    for (int i = 1; i < ncand; i++) {
        int j = 0;
        while (j < common && cand[i][j] && upper(cand[i][j]) == upper(cand[0][j])) j++;
        common = j;
    }
    if (ncand == 1 || common > plen) {
        // Replace the typed word with the choice, so its capitals match the real name.
        char add[110];
        memcpy(add, cand[0], common); add[common] = 0;
        if (ncand == 1) scat(add, cand_dir[0] ? "/" : " ");
        int alen = slen(add);
        if (ws + alen >= max) return;
        erase(plen);
        memcpy(b + ws, add, alen);
        *n = ws + alen;
        show(add, alen);
    } else if (again) {
        putch('\n');
        int w = 0;
        for (int i = 0; i < ncand; i++) {
            int len = slen(cand[i]) + (cand_dir[i] ? 1 : 0);
            if (w + len + 2 > 78) { putch('\n'); w = 0; }
            print("%s%s  ", cand[i], cand_dir[i] ? "/" : "");
            w += len + 2;
        }
        putch('\n');
        prompt();
        show(b, *n);
    }
}

// ---------------------------------------------------------------- "hey paddy"
// With wake on, micd (the built-in mics) notices stretches of speech; while the shell waits for a
// key it takes them, asks whisperd (whisper, kept loaded) what was said, and if it starts with
// "hey paddy" shows the rest. "hey paddy" then a pause: the next thing said is it. wake show:
// everything heard is shown, in grey, to see what whisper makes of it.
static MIC_SERVICE *mic_listening(void) {
    MIC_SERVICE *m = config_table(&MIC_SERVICE_ID);
    return m && m->magic == MIC_SERVICE_MAGIC && m->state() >= 0 && m->wake(-1) ? m : 0;
}
// The words in a piece of speech, by whisperd, or by running whisper if whisperd isn't ready
static void wake_setting(const char *key, const char *dflt, char *out, int max);
static int words_in(MIC_SERVICE *m, u64 from, u64 to, char *out, int max) {
    u32 n = (u32)(to - from);
    i16 *s = malloc((UINTN)n * 2 + 2);
    out[0] = 0;
    if (!s) return 0;
    n = m->get(from, s, n);
    WHISPER_SERVICE *ws = config_table(&WHISPER_SERVICE_ID);
    if (ws && ws->magic == WHISPER_SERVICE_MAGIC && ws->state(0) > 0) ws->text(s, n, out, max);
    else {
        UINTN len = 44 + (UINTN)n * 2;
        u8 *wav = malloc(len);
        if (wav) {
            u32 h[11] = { 0x46464952, (u32)len - 8, 0x45564157, 0x20746d66, 16, 1 | 1u << 16, MIC_RATE, MIC_RATE * 2, 2 | 16u << 16, 0x61746164, n * 2 };
            memcpy(wav, h, 44); memcpy(wav + 44, s, (UINTN)n * 2);
            static char junk[4096];
            char wa[120] = "-m ";
            wake_setting("whisper", "tiny.en", wa + 3, 40);
            scat(wa, " -o /home/.heard.txt /home/.heard.wav");
            if (write_file("/home/.heard.wav", wav, len) && run_piped("whisper", wa, 0, 0, junk, sizeof junk)) {
                UINTN tl;
                char *t = read_file("/home/.heard.txt", &tl);
                if (t) {                                     // "[00:00:00.000 --> 00:00:02.000]  words"
                    int o = 0;
                    for (UINTN i = 0; i < tl && o < max - 1; i++) {
                        if (t[i] == '[') { while (i < tl && t[i] != ']') i++; continue; }
                        if (t[i] == '\n') t[i] = ' ';
                        if (t[i] != ' ' || (o && out[o - 1] != ' ')) out[o++] = t[i];
                    }
                    while (o && out[o - 1] == ' ') o--;
                    out[o] = 0;
                    free(t);
                }
            }
            free(wav);
        }
    }
    free(s);
    return out[0] != 0;
}
// Is this to start with TryonOS? /home/.startup says on, off or auto; dflt: 0 off, 1 on, 2 auto.
// auto: when hey paddy is listening (wake on).
static int startup(const char *key, int dflt) {
    char v[16];
    int s = dflt;
    if (conf_get("/home/.startup", key, v, sizeof v)) s = seq(v, "on") ? 1 : seq(v, "off") ? 0 : 2;
    if (s < 2) return s;
    UINTN wl;
    char *f = read_file("/home/.wake", &wl);
    int on = f && wl >= 2 && (memeq(f, "on", 2) || (wl >= 4 && memeq(f, "show", 4)));
    free(f);
    return on;
}
// Where "hey paddy" ends in t (as whisper might spell it, in its first few words), or -1
static int after_wake(const char *t) {
    static const char *hey[] = { "hey", "hay", "hi", "a", "eh", "ey", "he", "okay", "ok", 0 };
    static const char *paddy[] = { "paddy", "patty", "paddie", "paddi", "patti", "pattie", "pady", "paddys",
                                   "paddies", "peddy", "pandy", "buddy", "baddie", "padi", "pati", 0 };
    char prev[16] = "";
    int words = 0;
    for (int i = 0; t[i] && words < 6;) {
        while (t[i] && !((t[i] | 32) >= 'a' && (t[i] | 32) <= 'z')) i++;
        char w[16]; int k = 0;
        while (((t[i] | 32) >= 'a' && (t[i] | 32) <= 'z') || t[i] == '\'') { if (k < 15 && t[i] != '\'') w[k++] = (char)(t[i] | 32); i++; }
        w[k] = 0;
        if (!k) break;
        words++;
        int is_p = 0, was_h = 0;
        for (int j = 0; paddy[j]; j++) if (seq(w, paddy[j])) is_p = 1;
        for (int j = 0; hey[j]; j++) if (seq(prev, hey[j])) was_h = 1;
        if (is_p && (was_h || words == 1)) {
            while (t[i] == ',' || t[i] == '.' || t[i] == '!' || t[i] == '?' || t[i] == ' ' || t[i] == '-') i++;
            return i;
        }
        scpy(prev, w);
    }
    return -1;
}
// A setting from /home/.wake: "ai gpuchat 0.6b", "reply say" (lines after the first, on/off/show)
// (/home/.wake is read again after every command: wake may have changed it)
static char wake_file[512];
static int wake_len = -1;
static void wake_setting(const char *key, const char *dflt, char *out, int max) {
    if (wake_len < 0) {
        UINTN n;
        char *t = read_file("/home/.wake", &n);
        wake_len = t ? (int)(n < sizeof wake_file ? n : sizeof wake_file) : 0;
        if (t) { memcpy(wake_file, t, (UINTN)wake_len); free(t); }
    }
    UINTN len = (UINTN)wake_len;
    const char *f = wake_file;
    scpy(out, dflt);
    int kl = slen(key);
    for (UINTN i = 0; f && i < len;) {
        UINTN e = i;
        while (e < len && f[e] != '\n' && f[e] != '\r') e++;
        if (e - i > (UINTN)kl && memeq(f + i, key, (UINTN)kl) && f[i + kl] == ' ') {
            int o = 0;
            for (UINTN j = i + kl + 1; j < e && o < max - 1; j++) out[o++] = f[j];
            out[o] = 0;
        }
        i = e + 1;
    }
}
// What was said after "hey paddy", to the AI (gpuchat 4b unless wake ai says otherwise); its
// reply is shown, and spoken unless wake reply print. The model is kept loaded by gpuchatd (or
// chatd): if it's ready, it answers at once; if not, gpuchat (or chat) runs and loads it first.
// What answers (wake ai): "gpuchat 4b" unless it says otherwise; a model left out is gpuchat's 4b
// or chat's 0.6b
static void wake_ai(char *prog, char *model) {
    char ai[80];
    wake_setting("ai", "gpuchat 4b", ai, sizeof ai);
    int i = 0;
    while (ai[i] && ai[i] != ' ' && i < 39) { prog[i] = ai[i]; i++; }
    prog[i] = 0;
    while (ai[i] == ' ') i++;
    scpy(model, ai[i] ? ai + i : seq(prog, "gpuchat") ? "4b" : "0.6b");
}
// Its model kept loaded: by gpuchatd (gpuchat) or chatd (chat), if that's running with this model
static CHAT_SERVICE *kept_chat(void) {
    char prog[40], model[64];
    wake_ai(prog, model);
    CHAT_SERVICE *cs = seq(prog, "gpuchat") ? config_table(&GPUCHAT_SERVICE_ID) : seq(prog, "chat") ? config_table(&CHAT_SERVICE_ID) : 0;
    return cs && cs->magic == CHAT_SERVICE_MAGIC && seq(cs->model(), model) ? cs : 0;
}

// ---------------------------------------------------------------- the status bar
// A row at the top of the screen while the shell waits (con.c's con_bar; programs get the
// whole screen): CPU and memory (and the GPU's video memory, if it was started) on the left,
// the time in the middle, then the services that are running, the volume and the battery.
// The NVIDIA driver's note (GPU_STATE in src/drivers/gpu/nvidia/compute.c): its first fields
typedef struct { u64 magic, bar0; u32 boot0, arena_used, put, token; struct { u8 *p; u64 dev; } mem[6];
                 u64 sem_seq, vram_next, vram_limit, vram_va, vram_start; } GPU_NOTE;
static EFI_GUID GPU_NOTE_ID = { 0x3d6f1e27, 0x8a4c, 0x4b19, { 0xa2, 0x5e, 0x6c, 0x91, 0x0f, 0x47, 0xd8, 0x3b } };
enum { BAR_BG = 0x80, BAR_MAX = 400 };
typedef struct { CHAR16 ch[BAR_MAX]; u8 at[BAR_MAX]; int n; } BAR_PART;
static void bar_add(BAR_PART *p, int attr, const char *s) {
    for (; *s && p->n < BAR_MAX; s++) { p->ch[p->n] = (u8)*s; p->at[p->n++] = (u8)(BAR_BG | attr); }
}
static void bar_icon(BAR_PART *p, int attr, CHAR16 c) {
    if (p->n < BAR_MAX) { p->ch[p->n] = c; p->at[p->n++] = (u8)(BAR_BG | attr); }
}
static void bar_num(BAR_PART *p, int attr, int v, const char *after) {   // v, then after
    char s[24]; int k = 0, n = v < 0 ? -v : v;
    do s[k++] = (char)('0' + n % 10); while (n /= 10);
    if (v < 0) s[k++] = '-';
    char t[24]; for (int i = 0; i < k; i++) t[i] = s[k - 1 - i];
    t[k] = 0;
    bar_add(p, attr, t); bar_add(p, attr, after);
}
static void bar_tenths(BAR_PART *p, int attr, u64 v10, const char *after) {   // 12.3 from 123
    bar_num(p, attr, (int)(v10 / 10), "");
    if (v10 < 100) { char d[3] = { '.', (char)('0' + v10 % 10), 0 }; bar_add(p, attr, d); }
    bar_add(p, attr, after);
}
static int busy_attr(int pct) { return pct >= 90 ? 0x0c : pct >= 70 ? 0x0e : 0x0f; }
// A service's icon, coloured by its state(): green ready, yellow loading, red failed
static void bar_service(BAR_PART *p, CHAR16 icon, int s) {
    bar_icon(p, s > 0 ? 0x0a : s == 0 ? 0x0e : 0x0c, icon);
    bar_add(p, 0x07, " ");
}
static BAR_PART all;
static void bar_make(int cols) {                // into all
    TASK_SERVICE *ts = tasks();
    if (cols > BAR_MAX) cols = BAR_MAX;
    static BAR_PART left, mid, right;
    left.n = mid.n = right.n = 0;
    // The terminals, when there's more than one: this one in cyan, the others by what they're
    // doing: grey at the prompt, yellow working, cyan text waiting for a key, green finished
    // something while you were elsewhere
    TERM_INFO ti[TERMS];
    int live = 0;
    if (ts) { ts->list(ti); for (int i = 0; i < TERMS; i++) live += ti[i].state != 0; }
    if (live > 1) {
        for (int i = 0; i < TERMS; i++) {
            if (!ti[i].state) continue;
            int a = ti[i].shown ? 0x30 : BAR_BG | (ti[i].done ? 0x0a : ti[i].state == T_BUSY ? 0x0e : ti[i].state == T_WAITING ? 0x0b : 0x07);
            char s[4] = { ' ', (char)('1' + i), ' ', 0 };
            for (int k = 0; k < 3; k++) { left.ch[left.n] = (u8)s[k]; left.at[left.n++] = (u8)a; }
        }
    }
    // CPU and memory (only what fits: the left side gives way to the rest)
    int busy, celsius;
    bar_add(&left, 0x07, " ");
    if (cpu_stats(&busy, &celsius) && (busy >= 0 || celsius >= 0)) {
        bar_add(&left, 0x07, "CPU ");
        if (busy >= 0) bar_num(&left, busy_attr(busy), busy, "% ");
        if (celsius >= 0) { bar_num(&left, celsius >= 90 ? 0x0c : celsius >= 75 ? 0x0e : 0x0f, celsius, ""); bar_icon(&left, 0x0f, 0xb0); bar_add(&left, 0x0f, "C "); }
        bar_add(&left, 0x07, " ");
    }
    u64 total, avail, largest;
    memory_info(&total, &avail, &largest);
    if (total) {
        int pct = (int)((total - avail) * 100 / total);
        bar_add(&left, 0x07, "MEM ");
        bar_num(&left, busy_attr(pct), pct, "% ");
        bar_tenths(&left, 0x07, ((total - avail) * 10 + (1 << 29)) >> 30, "/");
        bar_num(&left, 0x07, (int)((total + (1 << 29)) >> 30), "G  ");
    }
    GPU_NOTE *g = config_table(&GPU_NOTE_ID);
    if (g && g->magic == 0x6574617473757067ull && g->vram_next >= g->vram_start) {
        bar_add(&left, 0x07, "GPU ");
        bar_tenths(&left, 0x0f, ((g->vram_next - g->vram_start) * 10 + (1 << 29)) >> 30, "G  ");
    }
    // The time
    EFI_TIME t;
    if (get_time(&t)) {
        static const char *day[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
        static const char *mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
        static const int k[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
        int y = t.Year - (t.Month < 3);
        bar_add(&mid, 0x07, day[(y + y / 4 - y / 100 + y / 400 + k[t.Month - 1] + t.Day) % 7]);
        bar_add(&mid, 0x07, " "); bar_add(&mid, 0x07, mon[t.Month - 1]); bar_add(&mid, 0x07, " ");
        bar_num(&mid, 0x07, t.Day, "   ");
        bar_num(&mid, 0x0f, t.Hour % 12 ? t.Hour % 12 : 12, ":");
        bar_num(&mid, 0x0f, t.Minute / 10, ""); bar_num(&mid, 0x0f, t.Minute % 10, t.Hour < 12 ? " AM" : " PM");
    }
    // The services running (config's "What's running"), the volume, the battery
    int pct;
    VOICE_SERVICE *v = config_table(&VOICE_SERVICE_ID);
    if (v && v->magic == VOICE_SERVICE_MAGIC) { int s = v->state(&pct); bar_service(&right, 0xe010, s > 0 ? 1 : s); }
#ifdef HDA
    MIC_SERVICE *m = config_table(&MIC_SERVICE_ID);
    if (m && m->magic == MIC_SERVICE_MAGIC) {
        bar_service(&right, 0xe011, m->state());
        if (m->state() > 0 && m->wake(-1)) bar_service(&right, 0xe012, 1);   // hey paddy listening
    }
    WHISPER_SERVICE *ws = config_table(&WHISPER_SERVICE_ID);
    if (ws && ws->magic == WHISPER_SERVICE_MAGIC) { int s = ws->state(&pct); bar_service(&right, 0xe013, s > 0 ? 1 : s); }
    CHAT_SERVICE *cs[2] = { config_table(&GPUCHAT_SERVICE_ID), config_table(&CHAT_SERVICE_ID) };
    for (int i = 0; i < 2; i++)
        if (cs[i] && cs[i]->magic == CHAT_SERVICE_MAGIC) { int s = cs[i]->state(&pct); bar_service(&right, 0xe014, s > 0 ? 1 : s); }
#endif
    if (right.n) bar_add(&right, 0x07, " ");
    int vol = sound_volume(-1);
    if (vol >= 0) { bar_add(&right, 0x07, "VOL "); bar_num(&right, vol ? 0x0f : 0x08, vol, "   "); }
    BATTERY b;
    if (battery(&b, 0)) {
        int a = b.ac || b.charging ? 0x0a : b.percent < 10 || b.critical ? 0x0c : b.percent < 30 ? 0x0e : 0x0f;
        bar_icon(&right, a, (CHAR16)(0xe020 + (b.percent * 8 + 50) / 100));
        bar_num(&right, a, b.percent, b.charging ? "%+" : "%");
        bar_add(&right, 0x07, " ");
    }
    // Put together: the time centred, the rest at the sides, the left cut short if it must be
    all.n = cols;
    for (int i = 0; i < cols; i++) { all.ch[i] = ' '; all.at[i] = BAR_BG | 0x07; }
    int m0 = (cols - mid.n) / 2, r0 = cols - right.n;
    if (r0 < m0 + mid.n + 1) { m0 = 0; mid.n = 0; r0 = cols - right.n; }   // too narrow for the time
    if (r0 < 0) r0 = 0;
    for (int i = 0; i < mid.n; i++) { all.ch[m0 + i] = mid.ch[i]; all.at[m0 + i] = mid.at[i]; }
    for (int i = 0; i < right.n && r0 + i < cols; i++) { all.ch[r0 + i] = right.ch[i]; all.at[r0 + i] = right.at[i]; }
    int lmax = (mid.n ? m0 : r0) - 1;
    for (int i = 0; i < left.n && i < lmax; i++) { all.ch[i] = left.ch[i]; all.at[i] = left.at[i]; }
}
static void status_bar(void) {                  // this terminal's, when it's on the screen
    int cols = con_bar_cols();
    TASK_SERVICE *ts = tasks();
    if (!cols || (ts && !ts->shown())) return;
    bar_make(cols);
    con_bar_set(all.ch, all.at, all.n);
}
// A split terminal's (src/tasks.c calls it, once a second): along the top, over its panes
void con_grid(int *cols, int *rows);
void con_strip(int x, int y, int n, const CHAR16 *ch, const u8 *at);
static void split_bar(void) {
    int cols, rows;
    con_grid(&cols, &rows);
    if (!cols) return;
    bar_make(cols);
    con_strip(0, 0, all.n, all.ch, all.at);
}

static void ask_ai(MIC_SERVICE *m, const char *said) {
    char how[16], prog[40], model[64], a[1200];
    wake_setting("reply", "say", how, sizeof how);
    if (seq(how, "off")) return;
    wake_ai(prog, model);
    CHAT_SERVICE *cs = kept_chat();
    if (cs && cs->state(0) > 0) {                            // (state 2: ask puts it on the GPU first)
        static char reply[4096];
        cs->ask(said, reply, sizeof reply, seq(how, "say"));     // shown, and spoken, as it's written
        m->wake(0); m->wake(1);                              // forget what the mics heard meanwhile (the reply, too)
        return;
    }
    scpy(a, model);
    scat(a, " -paddy");                                      // chat's voice-assistant instructions
    if (seq(how, "say")) scat(a, " -say");
    scat(a, " -p ");
    int l = slen(a);
    for (int j = 0; said[j] && l < (int)sizeof a - 1; j++) a[l++] = said[j];
    a[l] = 0;
    if (!run_program(prog, a, 0, 0)) { con_attr(0x08); print("(couldn't run %s: wake ai sets what answers)\n", prog); con_attr(0x07); }
    m->wake(0); m->wake(1);                                  // forget what the mics heard meanwhile (the reply, too)
}
static int hey_paddy(MIC_SERVICE *m, u64 from, u64 to) {   // 1 if it showed anything
    static char t[1024];
    if (!words_in(m, from, to, t, sizeof t)) return 0;
    UINTN wl;
    char *mode = read_file("/home/.wake", &wl);
    int show_all = mode && wl >= 4 && memeq(mode, "show", 4);
    free(mode);
    int at = after_wake(t);
    if (show_all) { putch('\n'); con_attr(0x08); print("(heard: %s)\n", t); con_attr(0x07); }
    if (at < 0) return show_all;
    if (!show_all) putch('\n');
    const char *said = t + at;
    if (!*said) {                                            // "hey paddy" ... then the rest
        con_attr(0x0b); print("hey paddy: "); con_attr(0x08); print("listening ...\n"); con_attr(0x07);
        u64 t0 = time_us();
        int got = 0;
        while (!got && time_us() - t0 < 8000000) {
            if (pollkey() >= 0) break;
            if (m->heard(&from, &to)) got = words_in(m, from, to, t, sizeof t);
            else BS->Stall(10000);
        }
        if (!got) { con_attr(0x08); print("(nothing more heard)\n"); con_attr(0x07); return 1; }
        said = t;
    }
    con_attr(0x0b); print("hey paddy: "); con_attr(0x0f); print("%s\n", said); con_attr(0x07);
    ask_ai(m, said);
    return 1;
}
// The next key; meanwhile, with wake on, whatever "hey paddy" was said to
static int shell_key(const char *b, int n, int pane) {
    static u64 last_key, bar_at[TERM_PANES];    // (each pane's own bar, refreshed once a second)
    u64 *last_bar = &bar_at[pane];
    for (;;) {
        if (tasks() && tasks()->killed()) return -2;   // this pane, closed with ps or kill
        if (time_us() - *last_bar >= 1000000) { status_bar(); *last_bar = time_us(); }   // once a second
        MIC_SERVICE *m = tasks() && !tasks()->shown() ? 0 : mic_listening();   // (the terminal on the screen listens)
        if (!m) {
            int c = getkey_ms(1000 - (int)((time_us() - *last_bar) / 1000 % 1000));
            if (c >= 0) return c;
            continue;
        }
        int c = pollkey();
        if (c >= 0) { last_key = time_us(); return c; }
        CHAT_SERVICE *cs = kept_chat();
        if (!n && time_us() - last_key > 2000000 && cs && cs->state(0) == 2) {
            // the model read: on the GPU with it, quietly, while nobody's typing (a few seconds)
            int col = con_col();
            cs->prepare();
            if (con_col() != col) { prompt(); show(b, n); }  // it said something (it didn't start)
            continue;
        }
        u64 from, to;
        if (m->heard(&from, &to)) {
            if (hey_paddy(m, from, to)) { prompt(); show(b, n); }   // something was shown: the prompt again
        } else BS->Stall(10000);
    }
}

// The shell's line editor: Up/Down go through earlier commands, Tab completes.
static int shell_readline(char *b, int max, int pane) {
    int n = 0, h = nhist, last_tab = 0;
    static char draft[300];               // what you were typing before pressing Up
    for (;;) {
        int c = shell_key(b, n, pane);
        if (c == -2) return -2;               // (killed: ps, kill)
        int tab = c == '\t';
        if (c == '\r' || c == '\n') {
            putch('\n');
            b[n] = 0;
            int blank = 1;
            for (int i = 0; i < n; i++) if (b[i] != ' ') blank = 0;
            if (!blank && (nhist == 0 || !seq(hist[nhist - 1], b))) {
                if (nhist == NHIST) { memmove(hist[0], hist[1], sizeof hist - sizeof hist[0]); nhist--; }
                scpy(hist[nhist++], b);
            }
            return n;
        }
        if (c == '\b' || c == 127) { if (n) { n--; erase(1); } }
        else if (c == CTRL('c')) { puts_("^C\n"); b[0] = 0; return -1; }
        else if (c == K_UP || c == K_DOWN) {
            if (c == K_UP && h == 0) continue;
            if (c == K_DOWN && h == nhist) continue;
            if (h == nhist) { memcpy(draft, b, n); draft[n] = 0; }
            h += c == K_UP ? -1 : 1;
            const char *s = h == nhist ? draft : hist[h];
            erase(n);
            n = slen(s) < max - 1 ? slen(s) : max - 1;
            memcpy(b, s, n);
            show(b, n);
        }
        else if (tab) complete(b, &n, max, last_tab);
        else if (c >= 32 && c <= 126 && n < max - 1) { b[n++] = (char)c; putch(c); }
        last_tab = tab;
    }
}

// ---------------------------------------------------------------- command lines
// Splits "grep  -i milk notes/ " into the command and its arguments, tidied.
static void split_command(char *s, char **cmd, char **arg) {
    while (*s == ' ') s++;
    *cmd = s;
    while (*s && *s != ' ') s++;
    if (*s) *s++ = 0;
    while (*s == ' ') s++;
    *arg = s;
    int e = slen(s);
    while (e > 0 && s[e - 1] == ' ') s[--e] = 0;
    if (e > 1 && s[e - 1] == '/') s[--e] = 0;      // "notes/" from Tab completion
}

// One command: built in, or a program. in: text piped into it (or 0); out: where what it
// prints goes instead of the screen (or 0). Returns 0 if there's no such command.
static int run_one(char *cmd, char *arg, const char *in, UINTN in_len, char *out, int max) {
    if (seq(cmd, "help") || seq(cmd, "man")) {
        if (out) capture_begin(out, max, 1);
        if (*arg) man(arg); else help();
        if (out) capture_end();
        return 1;
    }
    if (seq(cmd, "cd")) { cmd_cd(arg); return 1; }
    return run_piped(cmd, arg, in, in_len, out, max);
}

// A whole line: commands joined by | (each one's output is the next one's input), and at the
// end maybe > file (save the output in it) or >> file (add it to the end). Text in "quotes"
// or 'quotes' (an apostrophe between letters, as in don't, isn't one unless another closes it
// in the same word, as in -F'a') may hold | and >.
enum { PIPE_MAX = 4 << 20, STAGES = 8 };
static int is_letter(char c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }
static void run_line(char *line) {
    wake_len = -1;                          // (wake may change /home/.wake)
    char *stage[STAGES], *to = 0;
    int n = 1, append = 0;
    char quoted = 0;
    stage[0] = line;
    for (char *p = line; *p; p++) {
        if (quoted) {
            if (quoted == '"' && *p == '\\' && p[1]) p++;     // \" inside "..."
            else if (*p == quoted) quoted = 0;
            continue;
        }
        int apostrophe = *p == '\'' && p > line && is_letter(p[-1]) && is_letter(p[1]);
        if (apostrophe) {                   // unless it closes in this word: -F'a'
            const char *c = p + 1;
            while (*c && *c != ' ' && *c != '\'') c++;
            if (*c == '\'') apostrophe = 0;
        }
        if (*p == '"' || (*p == '\'' && !apostrophe)) { quoted = *p; continue; }
        if (*p == '|') {
            if (n == STAGES) { print("too many |s (at most %d commands)\n", STAGES); return; }
            *p = 0; stage[n++] = p + 1;
        } else if (*p == '>') {
            append = p[1] == '>';
            *p = 0; to = p + 1 + append;
            break;
        }
    }
    char *cmd, *arg;
    if (n == 1 && !to) {                    // the usual case: one command, to the screen
        split_command(line, &cmd, &arg);
        if (*cmd && !run_one(cmd, arg, 0, 0, 0, 0)) print("unknown command: %s  (type 'help')\n", cmd);
        return;
    }
    char name[300];
    if (to) {                               // check where it goes before running anything
        while (*to == ' ') to++;
        int e = slen(to);
        while (e > 0 && to[e - 1] == ' ') to[--e] = 0;
        if (!*to) { print("> needs a file name: help > commands.txt\n"); return; }
        if (!valid_path(to) || is_protected(to)) { print("can't write to %s\n", to); return; }
        scpy(name, to);
    }
    char *buf[2] = { malloc(PIPE_MAX), malloc(PIPE_MAX) };
    if (!buf[0] || !buf[1]) { print("not enough memory for a pipe\n"); free(buf[0]); free(buf[1]); return; }
    const char *in = 0;
    UINTN in_len = 0;
    int ok = 1;
    for (int i = 0; i < n && ok; i++) {
        char *out = i == n - 1 && !to ? 0 : buf[i & 1];   // the last one prints, unless saved
        split_command(stage[i], &cmd, &arg);
        if (!*cmd) { print("a | with no command %s it\n", i ? "after" : "before"); ok = 0; break; }
        if (!run_one(cmd, arg, in, in_len, out, PIPE_MAX)) { print("unknown command: %s  (type 'help')\n", cmd); ok = 0; break; }
        if (out) { in = out; in_len = (UINTN)slen(out); }
    }
    if (ok && to) {
        UINTN old_len = 0;
        char *old = append ? read_file(name, &old_len) : 0;
        char *all = old ? malloc(old_len + in_len + 1) : 0;
        int saved;
        if (all) {                          // >>: what was there, then the new
            memcpy(all, old, old_len);
            memcpy(all + old_len, in, in_len);
            saved = write_file(name, all, old_len + in_len);
        } else saved = write_file(name, in, in_len);
        if (!saved) print("can't write to %s\n", name);
        free(old); free(all);
    }
    free(buf[0]); free(buf[1]);
}

// ---------------------------------------------------------------- shell
int con_fast_start(void);
int con_logo(void);
static void centred(const char *s, int attr) {
    int cols, rows;
    con_size(&cols, &rows);
    for (int i = (cols - slen(s)) / 2; i > 0; i--) putch(' ');
    con_attr(attr); print("%s\n", s); con_attr(0x07);
}
// A terminal's shell: terminal 1's runs for ever; the others (src/tasks.c starts them, on
// Alt+F2..F6) end with exit.
int tasks_start(void (*sh)(int n), void (*status_bar)(void));
// Jobs (help jobs): cmd & runs cmd without a pane; Ctrl+Z (src/tasks.c) makes the program in
// the pane one, stopped; jobs lists them, fg puts one back in this pane, bg lets one go on.
static int job_number(const char *a) {
    if (*a == '%') a++;
    int v = 0;
    while (*a >= '0' && *a <= '9') v = v * 10 + (*a++ - '0');
    return *a ? -1 : v;
}
static int job_builtin(TASK_SERVICE *ts, const char *w) {   // 1 if w was jobs, fg or bg
    char cmd[8];
    int k = 0;
    while (w[k] && w[k] != ' ' && k < 7) { cmd[k] = w[k]; k++; }
    cmd[k] = 0;
    if (w[k] && w[k] != ' ') return 0;
    if (!seq(cmd, "jobs") && !seq(cmd, "fg") && !seq(cmd, "bg")) return 0;
    const char *a = w + k;
    while (*a == ' ') a++;
    if (seq(cmd, "jobs")) {
        PROC_INFO p[TERM_PANES];
        int got = ts->procs(p), any = 0;
        for (int i = 0; i < got; i++) {
            if (!p[i].job) continue;
            any = 1;
            print("[%d] %-8s %s\n", p[i].job, p[i].stopped ? "stopped" : p[i].state == T_PROMPT ? "ending" : "running",
                  p[i].cmd[0] ? p[i].cmd : "");
        }
        if (!any) print("no jobs  (cmd & starts one; Ctrl+Z stops the program in a pane and makes it one)\n");
        return 1;
    }
    int j = job_number(a);
    if (j < 0) { print("%s: which job? (a number, as jobs shows)\n", cmd); return 1; }
    if (seq(cmd, "bg")) {
        int got = ts->job('b', j, 0);
        if (!got) print(j ? "bg: no job %d\n" : "bg: no jobs\n", j);
        else print("[%d] goes on, unseen  (fg %d: here)\n", got, got);
        return 1;
    }
    con_bar(0);
    int got = ts->job('f', j, 0);
    con_bar(1);
    if (got < 0) print("fg: this shell has no pane to give it\n");
    else if (!got) print(j ? "fg: no job %d\n" : "fg: no jobs\n", j);
    return 1;
}
static void shell_loop(int n) {                 // n: its pane (0: terminal 1's first)
    TASK_SERVICE *jt = tasks();
    const char *once = jt ? jt->once() : 0;
    if (once) {                                 // cmd &: that, then this shell ends
        char line[300];
        int k = 0;
        for (; once[k] && k < (int)sizeof line - 1; k++) line[k] = once[k];
        line[k] = 0;
        jt->doing(line);
        con_bar(0);
        run_line(line);
        jt->doing("");
        return;
    }
    const char *said = jt ? jt->note() : 0;     // (a shell for a pane whose program Ctrl+Z stopped)
    if (said) { con_bar(1); con_clear(); con_attr(0x0e); print("%s\n", said); con_attr(0x07); }
    else if (n) {
        TERM_INFO ti[TERMS];
        int k = tasks()->list(ti);
        con_bar(1);
        con_attr(0x0b); print("TryonOS terminal %d", k + 1);
        if (ti[k].panes > 1) print(", a new pane");
        con_attr(0x08);
        if (ti[k].panes > 1) print("  (Ctrl+B arrows: panes; z: zoom; exit closes it)\n\n");
        else print("  (Alt+F1..F6 or Ctrl+B 1..6: terminals; Ctrl+B %% or \": split it; exit ends it)\n\n");
        con_attr(0x07);
    }
    char line[300];
    for (;;) {
        if (jt && (said = jt->note()) != 0) { con_attr(0x0e); print("%s\n", said); con_attr(0x07); }
        prompt();
        int got = shell_readline(line, sizeof line, n);
        if (got == -2 && n) { print("\n"); return; }   // (killed at the prompt: the pane closes)
        if (got < 0) continue;
        const char *w = line;
        while (*w == ' ') w++;
        if (memeq(w, "exit", 4) && (!w[4] || w[4] == ' ')) {
            if (n) return;
            print("exit: terminal 1 stays (Alt+F2..F6 open the others, and exit ends those)\n");
            continue;
        }
        TASK_SERVICE *ts = tasks();
        if (ts && job_builtin(ts, w)) continue;
        int e = slen(line);
        while (e > 0 && line[e - 1] == ' ') e--;
        if (ts && e > 1 && line[e - 1] == '&' && line[e - 2] == ' ') {   // cmd &: a job of its own
            line[e - 1] = 0;
            int j = ts->job('&', 0, w);
            if (j) print("[%d] started  (jobs: how it's going; fg %d: here)\n", j, j);
            else print("no room for another job (%d panes and jobs at most)\n", TERM_PANES);
            continue;
        }
        if (ts) ts->doing(w);               // (for the status bar's terminals, and term)
        con_bar(0);                         // programs get the whole screen
        run_line(line);
        con_bar(1);
        if (ts) ts->doing("");
        if (ts && ts->job('e', 0, 0)) return;   // (a job, or one fg put in a pane: done)
        status_bar();
    }
}
EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!lib_init(image, st)) {
        st->ConOut->OutputString(st->ConOut, (CHAR16 *)L"TryonOS: cannot open the boot drive's file system.\r\n");
        for (;;) getkey();
    }
    files_share();                          // one exFAT for every program (lib.c)
    if (con_fast_start())                   // our own console: much faster than the firmware's (con.c)
        tasks_start(shell_loop, split_bar); // and with it, terminals (src/tasks.c)
    gfx_apply_shell_mode();                 // the screen size chosen with screen size, if any
    con_bar(1);                             // the status bar (status_bar fills it in)
    con_attr(0x07);
    con_clear();
    con_cursor(1);
    if (!con_logo()) centred("TryonOS", 0x0b);   // the logo (con.c), or the name in text
    centred("Built from the metal up.", 0x07);
    print("\n");

    FILE *home;
    if (ERR(vol->Open(vol, &home, (CHAR16 *)L"\\home", MODE_READ | MODE_WRITE | MODE_CREATE, ATTR_DIR))) {
        print("TryonOS: cannot create /home on the boot drive (write-protected?).\n");
        for (;;) getkey();
    }
    home->Close(home);
    scpy(cwd, "\\home");                  // start in /home, like logging in on Linux
#ifdef HDA
    sound_service_install();                // real sound for every program (src/drivers/sound/hda)
#endif

    con_attr(0x08);
    print("TryonOS v" TRYONOS_VERSION ", Copyright (c) 2026 Jordan Tryon (MIT license)\n"
          "With llm.asm by Alexey Fateev (MIT), TinyCC by Fabrice Bellard (LGPL),\n"
          "Whisper by OpenAI and whisper.cpp by Georgi Gerganov (MIT): help credits\n");
    con_attr(0x07);
    // What starts with TryonOS: /home/.startup (config's Startup), each "on", "off" or "auto"
    // (auto, the default: when hey paddy is on; turbo: off). So with hey paddy off (its default)
    // nothing starts. Each of these returns at once and loads in the background.
    {
        static char junk[2048];
        if (startup("turbo", 0)) run_piped("turbo", "", 0, 0, junk, sizeof junk);   // the CPU at full speed
#ifdef HDA
        if (startup("mics", 2)) run_program("micd", "-boot", 0, 0);   // the built-in mics (src/bin/system/micd.c)
        char prog[40], model[64], a[100];
        if (startup("whisper", 2)) {                // whisper, for hey paddy (src/bin/system/whisperd.c)
            wake_setting("whisper", "tiny.en", model, sizeof model);
            scpy(a, "-boot -m "); scat(a, model);
            run_program("whisperd", a, 0, 0);
        }
        if (startup("ai", 2)) {                     // the AI's model, kept ready
            wake_ai(prog, model);
            scpy(a, "-boot -m "); scat(a, model);
            if (seq(prog, "gpuchat")) run_program("gpuchatd", a, 0, 0);   // (src/bin/system/gpuchatd.c)
            else if (seq(prog, "chat")) run_program("chatd", a, 0, 0);    // (src/bin/system/chatd.c)
        }
#endif
        if (startup("voice", 2)) run_program("voiced", "-boot", 0, 0);   // the say voice (src/bin/system/voiced.c)
    }
    print("Type 'help' to see what you can do.\n\n");
    shell_loop(0);
    if (tasks()) tasks()->job('q', 0, 0);   // (Ctrl+Z made it a job, now done: its task ends, the rest go on)
    return 0;
}
