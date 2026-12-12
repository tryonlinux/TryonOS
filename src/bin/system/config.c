// config: TryonOS's settings, in menus. Up and Down choose, Left and Right (or Enter) change a
// setting, Enter opens a menu, Esc goes back. A change is made at once, by the same command you
// could type (wake, volume, say, screen), so it's kept exactly as if you had typed it; what
// starts with TryonOS is kept in /home/.startup, which the shell reads when it starts.
//   Startup       what starts with TryonOS and loads in the background
//   Hey Paddy     the voice assistant: listening, what answers, how
//   Sound         volume, the say voice
//   Screen        the shell's size, the games' size, fast drawing
//   Running now   what's loaded right now, and the memory left
#include "../../lib.h"
#include "../../voice/settings.h"
#include "../../voice/voice.h"
ABOUT("", "TryonOS's settings, in menus: startup, hey paddy, sound, screen")

#define STARTUP "/home/.startup"

// ---------------------------------------------------------------- a menu
enum { MENU, CHOICE, ACTION, INFO };
typedef struct {
    int kind;
    char label[40], help[200];
    char opt[24][28];                           // CHOICE: what it can be, as shown
    int nopt, cur;
    void (*apply)(int item);                    // CHOICE: cur changed; ACTION: Enter
    int (*open)(void);                          // MENU: builds the menu it opens (returns how many items)
    int live;                                   // MENU: what it opens keeps itself up to date
    char info[80];                              // INFO: the text on the right
} Item;
static Item items[24];
static int nitems;
static char title[60], said[160];               // said: what the last change did
static int said_bad;

static Item *add(int kind, const char *label, const char *help) {
    Item *it = &items[nitems++];
    memset(it, 0, sizeof *it);
    it->kind = kind;
    scpy(it->label, label);
    scpy(it->help, help);
    return it;
}
static void opt(Item *it, const char *name) { if (it->nopt < 24) scpy(it->opt[it->nopt++], name); }
static void pick(Item *it, const char *name) { for (int i = 0; i < it->nopt; i++) if (seq(it->opt[i], name)) it->cur = i; }
static void say_done(const char *s, int bad) { scpy(said, s); said_bad = bad; }

// A command, as if typed, with what it prints kept off the screen
static char out[4096];
static int run_quiet(const char *prog, const char *a) { return run_piped(prog, a, 0, 0, out, sizeof out); }

// ---------------------------------------------------------------- drawing
static int cols, rows;
static void at(int c, int r) { con_goto(c, r); }
static void text_fit(const char *s, int width) { for (int i = 0; s[i] && i < width; i++) putch(s[i]); }
static void pad(int attr) { con_attr(attr); for (int c = con_col(); c < cols - 1; c++) putch(' '); }   // the rest of the line
// Every line is written over in place, all the way across (no clearing the screen first: that
// flickers)
static void draw(int sel) {
    con_size(&cols, &rows);
    int top = 2, width = cols - 4, r = 0;
    at(0, r++); con_attr(0x1f);                  // the title bar
    print(" TryonOS config");
    con_attr(0x1b); print("  %s", title);
    pad(0x1b);
    at(0, r++); pad(0x07);
    for (int i = 0; i < nitems; i++, r++) {
        Item *it = &items[i];
        at(0, top + i);
        con_attr(0x07); print("  ");
        int me = i == sel;
        con_attr(me ? 0x30 : it->kind == INFO ? 0x08 : 0x07);
        print(" %-26s ", it->label);
        if (it->kind == INFO) { con_attr(0x07); text_fit(it->info, width - 28); }
        else if (it->kind == CHOICE) { con_attr(me ? 0x3f : 0x0e); print(me ? "< %s >" : "  %s  ", it->opt[it->cur]); }
        else if (it->kind == MENU) { con_attr(me ? 0x30 : 0x08); print(" >"); }
        else { con_attr(me ? 0x30 : 0x08); print(" (Enter)"); }
        if (me && it->kind != INFO) { con_attr(0x30); putch(' '); }
        pad(0x07);
    }
    at(0, r++); pad(0x07);
    const char *h = sel >= 0 && sel < nitems ? items[sel].help : "";   // what the chosen one is, wrapped
    while (r < rows - 3) {
        at(0, r++);
        con_attr(0x08); print("  ");
        int n = slen(h);
        if (n > width) { n = width; while (n > 0 && h[n] != ' ') n--; if (!n) n = width; }
        for (int i = 0; i < n; i++) putch(h[i]);
        h += n;
        while (*h == ' ') h++;
        pad(0x07);
    }
    at(0, rows - 3); con_attr(0x07); print("  ");
    con_attr(said_bad ? 0x0c : 0x0a); text_fit(said, width);
    pad(0x07);
    at(0, rows - 2); pad(0x07);
    at(0, rows - 1); con_attr(0x70);
    print(" Up/Down choose   Left/Right change   Enter open   Esc back");
    pad(0x70);
    con_attr(0x07);
}

// Runs a menu until Esc: build makes its items (again after every change, to show what's so)
static u32 shown_sum;
static void run_menu(const char *name, int (*build)(void), int live) {
    char keep[60];
    scpy(keep, title);
    int sel = 0;
    for (;;) {
        nitems = 0;
        build();
        scpy(title, name);
        while (sel < nitems && items[sel].kind == INFO) sel++;
        if (sel >= nitems) {                    // back to the last one that isn't just text, if any
            sel = nitems - 1;
            while (sel >= 0 && items[sel].kind == INFO) sel--;
        }
        u32 sum = (u32)sel;                     // (Running now: drawn again only when it changed)
        for (int i = 0; i < nitems; i++) for (const char *c = items[i].info; *c; c++) sum = sum * 31 + (u8)*c;
        if (!live || sum != shown_sum) draw(sel);
        shown_sum = sum;
        int k;
        if (live) {                             // Running now: looked at again every half second
            u64 t0 = time_us();
            while ((k = pollkey()) < 0 && time_us() - t0 < 500000) BS->Stall(10000);
            if (k < 0) continue;
            shown_sum = 0;                      // (after a key: drawn again)
        } else k = getkey();
        if (k == K_ESC || k == 'q' || (k == K_LEFT && (sel < 0 || items[sel].kind != CHOICE))) break;
        if (sel < 0) continue;
        Item *it = &items[sel];
        if (k == K_UP || k == K_DOWN) {
            int d = k == K_UP ? -1 : 1, s = sel;
            do s += d; while (s >= 0 && s < nitems && items[s].kind == INFO);
            if (s >= 0 && s < nitems) sel = s;
            continue;
        }
        if (it->kind == CHOICE && (k == K_LEFT || k == K_RIGHT || k == '\r' || k == '\n' || k == ' ') && it->nopt > 1) {
            it->cur = (it->cur + (k == K_LEFT ? it->nopt - 1 : 1)) % it->nopt;
            said[0] = 0;
            draw(sel);                          // (the new value at once: applying it can take a moment)
            it->apply(sel);
        } else if (it->kind == MENU && (k == K_RIGHT || k == '\r' || k == '\n')) {
            said[0] = 0;
            int (*open)(void) = it->open, live = it->live;
            char sub[40];
            scpy(sub, it->label);
            run_menu(sub, open, live);
            said[0] = 0;
        } else if (it->kind == ACTION && (k == '\r' || k == '\n')) {
            said[0] = 0;
            it->apply(sel);
        }
    }
    scpy(title, keep);
}

// ---------------------------------------------------------------- Startup
static const char *const start_keys[] = { "mics", "voice", "whisper", "ai", "turbo" };
static const int start_dflt[] = { 2, 2, 2, 2, 0 };          // 0 off, 1 on, 2 with hey paddy
static int start_item[5];
static void startup_apply(int i) {
    for (int k = 0; k < 5; k++) if (start_item[k] == i) {
        const char *v = items[i].opt[items[i].cur];
        conf_set(STARTUP, start_keys[k], seq(v, "with hey paddy") ? "auto" : v);
        say_done("Saved: it's used when TryonOS next starts (or Start them now)", 0);
    }
}
static int wake_on(void) {
    UINTN n;
    char *f = read_file("/home/.wake", &n);
    int on = f && n >= 2 && (memeq(f, "on", 2) || (n >= 4 && memeq(f, "show", 4)));
    free(f);
    return on;
}
static int starts(int k) {                      // would it start now?
    char v[16];
    int s = start_dflt[k];
    if (conf_get(STARTUP, start_keys[k], v, sizeof v)) s = seq(v, "on") ? 1 : seq(v, "off") ? 0 : 2;
    return s == 2 ? wake_on() : s;
}
static void wake_get(const char *key, const char *dflt, char *out, int max) {
    if (!conf_get("/home/.wake", key, out, max)) scpy(out, dflt);
}
static void start_now(int i) {
    (void)i;
    char a[100], m[40], ai[80];
    int n = 0;
    if (starts(4)) { run_quiet("turbo", ""); n++; }
#ifdef HDA
    if (starts(0)) { run_program("micd", "-boot", 0, 0); n++; }
    if (starts(2)) { wake_get("whisper", "tiny.en", m, sizeof m); scpy(a, "-boot -m "); scat(a, m); run_program("whisperd", a, 0, 0); n++; }
    if (starts(3)) {
        wake_get("ai", "gpuchat 4b", ai, sizeof ai);
        int gpu = memeq(ai, "gpuchat", 7), cpu = memeq(ai, "chat", 4) && (!ai[4] || ai[4] == ' ');
        const char *model = gpu ? (ai[7] ? ai + 8 : "4b") : (ai[4] ? ai + 5 : "0.6b");
        scpy(a, "-boot -m "); scat(a, model);
        if (gpu) { run_program("gpuchatd", a, 0, 0); n++; }
        else if (cpu) { run_program("chatd", a, 0, 0); n++; }
    }
#endif
    if (starts(1)) { run_program("voiced", "-boot", 0, 0); n++; }
    say_done(n ? "Started what wasn't running yet (Running now shows them). Turning one off takes effect at the next start."
               : "Nothing is set to start.", 0);
}
static int build_startup(void) {
    static const char *const label[] = { "Microphones", "The say voice", "Speech to text", "The AI, kept ready", "Full CPU speed" };
    static const char *const help[] = {
        "micd: keeps the built-in microphones recording (the last 30 seconds, in memory), so rec starts at once and hey paddy can listen. With hey paddy: only when hey paddy is listening. ThinkPad build.",
        "voiced: keeps the say voice loaded, so say, chat and hey paddy speak at once. With hey paddy: only when hey paddy is listening (say still works without it, loading the voice each time).",
        "whisperd: keeps whisper loaded, so what you say to hey paddy is written down quickly. With hey paddy: only when hey paddy is listening.",
        "gpuchatd (or chatd): keeps the AI that answers hey paddy ready, on the NVIDIA GPU (or the CPU). Hey Paddy's menu says which. With hey paddy: only when hey paddy is listening.",
        "turbo: asks the CPU for its full speed when TryonOS starts (it may stay slow otherwise). Faster loading and AI; the fan may run more.",
    };
    for (int k = 0; k < 5; k++) {
#ifndef HDA
        if (k == 0 || k == 2 || k == 3) continue;
#endif
        Item *it = add(CHOICE, label[k], help[k]);
        if (k < 4) opt(it, "with hey paddy");      // (all but turbo: hey paddy uses them)
        opt(it, "on"); opt(it, "off");
        char v[16];
        int s = start_dflt[k];
        if (conf_get(STARTUP, start_keys[k], v, sizeof v)) s = seq(v, "on") ? 1 : seq(v, "off") ? 0 : 2;
        pick(it, s == 2 ? "with hey paddy" : s ? "on" : "off");
        it->apply = startup_apply;
        start_item[k] = nitems - 1;
    }
    Item *it = add(ACTION, "Start them now", "Starts the ones that are on (and not yet running) now, instead of at the next start. They load in the background.");
    it->apply = start_now;
    return nitems;
}

// ---------------------------------------------------------------- Hey Paddy
static int has_model(const char *want) {        // a file in /models with want in its name
    static char names[128][64];
    int n = list_dir_abs("/models", names, 128);
    for (int i = 0; i < n; i++) {
        char low[64];
        int j = 0;
        for (; names[i][j]; j++) low[j] = (char)(names[i][j] | 32);
        low[j] = 0;
        for (int k = 0; low[k]; k++) if (memeq(low + k, want, (u64)slen(want))) return 1;
    }
    return 0;
}
static void paddy_apply(int i) {
    Item *it = &items[i];
    const char *v = it->opt[it->cur];
    char a[100];
    if (seq(it->label, "Listening")) scpy(a, seq(v, "on, show all heard") ? "show" : v);
    else if (seq(it->label, "Answered by")) { scpy(a, "ai "); scat(a, v); }
    else if (seq(it->label, "The answer")) { scpy(a, "reply "); scat(a, seq(v, "spoken and shown") ? "say" : seq(v, "shown") ? "print" : "off"); }
    else { scpy(a, "whisper "); scat(a, v); }
    if (run_quiet("wake", a)) say_done(seq(it->label, "Listening") || seq(it->label, "Answered by") ? "Saved (and started what it needs)" : "Saved", 0);
    else say_done("wake didn't run", 1);
}
static int build_paddy(void) {
    char v[80];
    UINTN n;
    char *f = read_file("/home/.wake", &n);
    Item *it = add(CHOICE, "Listening", "Listen for \"hey paddy\" at the shell prompt (the built-in microphones). Show all heard: also shows, in grey, everything whisper heard, to see why it missed.");
    opt(it, "off"); opt(it, "on"); opt(it, "on, show all heard");
    if (f && n >= 4 && memeq(f, "show", 4)) it->cur = 2; else if (f && n >= 2 && memeq(f, "on", 2)) it->cur = 1;
    free(f);
    it->apply = paddy_apply;

    it = add(CHOICE, "Answered by", "What answers what you said: gpuchat runs the AI on the NVIDIA GPU (quick; it needs the laptop started from fully off), chat on the CPU. 4b knows much more than 0.6b.");
    if (file_size_abs("/bin/apps/gpuchat.efi") > 0) { if (has_model("4b")) opt(it, "gpuchat 4b"); if (has_model("0.6b")) opt(it, "gpuchat 0.6b"); }
    if (has_model("0.6b")) opt(it, "chat 0.6b");
    if (has_model("4b")) opt(it, "chat 4b");
    wake_get("ai", "gpuchat 4b", v, sizeof v);
    if (!it->nopt) opt(it, v);
    pick(it, v);
    it->apply = paddy_apply;

    it = add(CHOICE, "The answer", "Spoken and shown: each sentence is spoken as soon as it's written. Off: what you said is only shown, nothing answers it.");
    opt(it, "spoken and shown"); opt(it, "shown"); opt(it, "off");
    wake_get("reply", "say", v, sizeof v);
    it->cur = seq(v, "print") ? 1 : seq(v, "off") ? 2 : 0;
    it->apply = paddy_apply;

    it = add(CHOICE, "Speech to text", "The whisper model that writes down what you say. tiny.en is the quickest; base.en hears better but is slower. Used from the next start (whisperd keeps the one it has).");
    static const char *const wm[] = { "tiny.en", "base.en", "small.en" };
    for (int i = 0; i < 3; i++) { char p[80] = "/models/ggml-"; scat(p, wm[i]); scat(p, ".bin"); if (file_size_abs(p) > 0) opt(it, wm[i]); }
    wake_get("whisper", "tiny.en", v, sizeof v);
    if (!it->nopt) opt(it, v);
    pick(it, v);
    it->apply = paddy_apply;

    it = add(INFO, "Paddy's instructions", "");
    scpy(it->info, file_size_abs("/home/.paddy.txt") > 0 ? "/home/.paddy.txt (yours)" : "built in (put your own in /home/.paddy.txt)");
    return nitems;
}

// ---------------------------------------------------------------- Sound
static void sound_apply(int i) {
    Item *it = &items[i];
    char a[60];
    if (seq(it->label, "Volume")) { scpy(a, it->opt[it->cur]); run_quiet("volume", a); say_done("Saved", 0); }
    else { scpy(a, "-default "); scat(a, it->opt[it->cur]); say_done(run_quiet("say", a) ? "Saved: say, chat and hey paddy use it" : "say didn't run", 0); }
}
static void hear_it(int i) {
    (void)i;
    char v[32];
    voice_default(v);
    char a[80] = "Hello! I'm ";
    scat(a, v); scat(a, ", and this is how I sound.");
    say_done(run_quiet("say", a) ? "" : "say didn't run (it needs the voice model and HD Audio)", 1);
}
static int build_sound(void) {
    Item *it = add(CHOICE, "Volume", "How loud sound is, from 0 (silent) to 10. A short blip plays at the new volume.");
    for (int v = 0; v <= 10; v++) opt(it, v < 10 ? (char[]){ (char)('0' + v), 0 } : "10");
    int now = sound_volume(-1);
    if (now >= 0 && now <= 10) it->cur = now;
    it->apply = sound_apply;
    it = add(CHOICE, "The say voice", "The voice say, chat and hey paddy speak with (Pocket TTS).");
    for (unsigned i = 0; i < sizeof voice_names / sizeof *voice_names; i++) if (voice_installed(voice_names[i])) opt(it, voice_names[i]);
    if (!it->nopt) {                            // no voices on this stick: nothing to choose
        it->kind = INFO;
        scpy(it->info, "none on this stick (on the Mac: make fetch, then make usb)");
        return nitems;
    }
    char v[32];
    voice_default(v);
    pick(it, v);
    it->apply = sound_apply;
    it = add(ACTION, "Hear it", "Says a sentence in the voice chosen above.");
    it->apply = hear_it;
    return nitems;
}

// ---------------------------------------------------------------- Screen
static void screen_apply(int i) {
    Item *it = &items[i];
    const char *v = it->opt[it->cur];
    char a[60];
    if (seq(it->label, "The shell's size")) { scpy(a, "size "); scat(a, seq(v, "the firmware's") ? "auto" : v); }
    else if (seq(it->label, "Games use")) { scpy(a, "game "); scat(a, seq(v, "smaller, on big screens") ? "auto" : seq(v, "the screen as it is") ? "native" : v); }
    else { scpy(a, "fast "); scat(a, v); }
    say_done(run_quiet("screen", a) ? "Saved" : "screen didn't run", 0);
}
static int build_screen(void) {
    char sizes[24][16];
    int ns = 0, w, h;
    for (int m = 0; gfx_mode_info(m, &w, &h) && ns < 20; m++) {
        char s[16] = "", n[8];
        int k = 0, x = w;
        do n[k++] = (char)('0' + x % 10); while (x /= 10);
        int o = 0; while (k) s[o++] = n[--k];
        s[o++] = 'x'; x = h;
        do n[k++] = (char)('0' + x % 10); while (x /= 10);
        while (k) s[o++] = n[--k];
        s[o] = 0;
        int dup = 0;
        for (int j = 0; j < ns; j++) if (seq(sizes[j], s)) dup = 1;
        if (!dup) scpy(sizes[ns++], s);
    }
    char v[24];
    Item *it = add(CHOICE, "The shell's size", "The screen mode the shell (and chat, and the rest) uses: it switches now and at every start. Bigger is sharper, smaller is bigger text.");
    opt(it, "the firmware's");
    for (int j = 0; j < ns; j++) opt(it, sizes[j]);
    if (conf_get("/home/.screen", "shell", v, sizeof v)) pick(it, v);
    it->apply = screen_apply;
    it = add(CHOICE, "Games use", "Smaller, on big screens: games switch to a smaller mode of the same shape (quicker to draw on a 4K screen) and back when they end.");
    opt(it, "smaller, on big screens"); opt(it, "the screen as it is");
    for (int j = 0; j < ns; j++) opt(it, sizes[j]);
    if (conf_get("/home/.screen", "game", v, sizeof v)) pick(it, seq(v, "native") ? "the screen as it is" : v);
    it->apply = screen_apply;
    it = add(CHOICE, "Fast drawing", "Marks the screen's memory write-combining: often ten times quicker to draw. Turn it off if the picture ever looks wrong.");
    opt(it, "on"); opt(it, "off");
    if (conf_get("/home/.screen", "fast", v, sizeof v) && seq(v, "off")) it->cur = 1;
    it->apply = screen_apply;
    return nitems;
}

// ---------------------------------------------------------------- Running now
static void state_text(char *o, int s, int pct, const char *ready, const char *what) {
    char n[8];
    int k = 0;
    if (s == 1) { scpy(o, ready); return; }
    if (s < 0) { scpy(o, "didn't load"); return; }
    if (s == 2) { scpy(o, what); return; }
    scpy(o, "loading ");
    do n[k++] = (char)('0' + pct % 10); while (pct /= 10);
    int l = slen(o);
    while (k) o[l++] = n[--k];
    o[l++] = '%'; o[l] = 0;
}
// The note the NVIDIA driver leaves while the GPU runs (src/drivers/gpu/nvidia/compute.c,
// GPU_STATE): it starts once per power-on and keeps running until the laptop is turned off.
static EFI_GUID GPU_STATE_ID = { 0x3d6f1e27, 0x8a4c, 0x4b19, { 0xa2, 0x5e, 0x6c, 0x91, 0x0f, 0x47, 0xd8, 0x3b } };
#define GPU_STATE_MAGIC 0x6574617473757067ull
static int build_running(void) {
    Item *it;
    int pct;
#ifdef HDA
    MIC_SERVICE *m = config_table(&MIC_SERVICE_ID);
    it = add(INFO, "Microphones", "");
    if (!m || m->magic != MIC_SERVICE_MAGIC) scpy(it->info, "not started");
    else if (m->state() > 0) { scpy(it->info, "on"); }
    else if (m->state() == 0) scpy(it->info, "starting");
    else { scpy(it->info, "none: "); scat(it->info, m->why()); }
    it = add(INFO, "Hey paddy", "");
    scpy(it->info, m && m->magic == MIC_SERVICE_MAGIC && m->wake(-1) ? "listening" : "not listening");
    WHISPER_SERVICE *ws = config_table(&WHISPER_SERVICE_ID);
    it = add(INFO, "Speech to text", "");
    if (!ws || ws->magic != WHISPER_SERVICE_MAGIC) scpy(it->info, "not started");
    else { int s = ws->state(&pct); state_text(it->info, s, pct, "whisper is loaded", ""); }
    CHAT_SERVICE *g = config_table(&GPUCHAT_SERVICE_ID), *c = config_table(&CHAT_SERVICE_ID);
    if (file_size_abs("/bin/apps/gpuchat.efi") > 0) {         // (the NVIDIA build)
        u64 *gs = config_table(&GPU_STATE_ID);
        int on = g && g->magic == CHAT_SERVICE_MAGIC && g->on_gpu && g->on_gpu();
        it = add(INFO, "The NVIDIA GPU", "");
        if (gs && *gs == GPU_STATE_MAGIC) { scpy(it->info, "running"); if (on) { scat(it->info, ", with "); scat(it->info, g->model()); scat(it->info, " on it"); } }
        else scpy(it->info, "not started (gpuchat or hey paddy start it; once per power-on)");
        it = add(INFO, "The AI, for the GPU", "");
        if (!g || g->magic != CHAT_SERVICE_MAGIC) scpy(it->info, "not started");
        else {
            int s = g->state(&pct);
            char r[80];
            scpy(r, g->model());
            scat(r, on ? " is ready, on the GPU" : " is ready, on the CPU (the GPU didn't start)");
            state_text(it->info, s, pct, r, "read; it goes on the GPU when the shell is waiting");
        }
    }
    it = add(INFO, "The AI, on the CPU", "");
    if (!c || c->magic != CHAT_SERVICE_MAGIC) scpy(it->info, "not started");
    else { int s = c->state(&pct); char r[60]; scpy(r, c->model()); scat(r, " is loaded"); state_text(it->info, s, pct, r, ""); }
#endif
    VOICE_SERVICE *v = config_table(&VOICE_SERVICE_ID);
    it = add(INFO, "The say voice", "");
    if (!v || v->magic != VOICE_SERVICE_MAGIC) scpy(it->info, "not started");
    else { int s = v->state(&pct); state_text(it->info, s, pct, "loaded", ""); }
    u64 total, free_, largest;
    memory_info(&total, &free_, &largest);
    it = add(INFO, "Memory", "");
    char n[24];
    int k = 0;
    u64 mb = free_ >> 20, tm = total >> 20;
    do n[k++] = (char)('0' + mb % 10); while (mb /= 10);
    int l = 0;
    while (k) it->info[l++] = n[--k];
    it->info[l] = 0;
    scat(it->info, " MB free of ");
    l = slen(it->info);
    do n[k++] = (char)('0' + tm % 10); while (tm /= 10);
    while (k) it->info[l++] = n[--k];
    it->info[l] = 0;
    scat(it->info, " MB");
    return nitems;
}

// ---------------------------------------------------------------- the main menu
static int build_main(void) {
    Item *it = add(MENU, "Startup", "What starts with TryonOS and loads in the background, so it's ready when you want it.");
    it->open = build_startup;
#ifdef HDA
    it = add(MENU, "Hey Paddy", "The voice assistant: say \"hey paddy\" and what you want at the shell prompt.");
    it->open = build_paddy;
#endif
    it = add(MENU, "Sound", "How loud, and the voice say speaks with.");
    it->open = build_sound;
    it = add(MENU, "Screen", "The shell's screen size, the games' size, and fast drawing.");
    it->open = build_screen;
    it = add(MENU, "Running now", "What is loaded right now, how far along, and the memory left. It keeps itself up to date.");
    it->open = build_running;
    it->live = 1;
    it = add(INFO, "", "");
    it = add(INFO, "TryonOS", "");
    scpy(it->info, "v" TRYONOS_VERSION);
    return nitems;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    con_cursor(0);
    con_clear();                                // (once: after this every line is written over)
    title[0] = 0;
    run_menu("", build_main, 0);
    con_attr(0x07);
    con_clear();
    con_cursor(1);
    return 0;
}
