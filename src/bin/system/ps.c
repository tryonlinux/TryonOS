// ps: what's running in each pane of the terminals (src/tasks.c), and the services loaded in
// the background (voiced, micd ...), and ending them. ps -w keeps the list up to date, like
// top: pick one with the arrows, k ends a program or stops a service, Enter goes to a pane.
#include "../../lib.h"

ABOUT("[-w]", "what runs in each pane, and the services; -w keeps it up to date and ends things (k)")

static PROC_INFO p[TERM_PANES];
static int np;
static SERVICE_INFO *sv[SERVICES];
static int ns;

static const char *doing(const PROC_INFO *x) {
    return x->killing ? "ending" : x->stopped ? "stopped" : x->state == T_PROMPT ? "prompt" : x->state == T_WAITING ? "waiting" : "working";
}
static int doing_attr(const PROC_INFO *x) {
    return x->killing ? 0x0c : x->stopped ? 0x0d : x->state == T_BUSY ? 0x0e : x->state == T_WAITING ? 0x0b : 0x08;
}
static void fill(int picked, int n, int room) { if (picked) for (int i = n; i < room; i++) putch(' '); }
static void row(const PROC_INFO *x, int picked, int cols) {
    char line[200];
    int n = 0;
    // ID TERM CPU TIME STATE COMMAND
    con_attr(picked ? 0x30 : x->me ? 0x0b : 0x07);
    if (x->term < 0) print(" %3d   %3s  ", x->pane + 1, "-");   // (a job: no pane)
    else print(" %3d  %4d  ", x->pane + 1, x->term + 1);
    con_attr(picked ? 0x30 : x->cpu >= 50 ? 0x0e : 0x07);
    print("%3d%%  ", x->cpu);
    con_attr(picked ? 0x30 : 0x07);
    u64 s = x->cpu_ms / 1000;
    print("%3u:%u%u  ", s / 60, s % 60 / 10, s % 10);
    con_attr(picked ? 0x30 : doing_attr(x));
    print("%-8s", doing(x));
    con_attr(picked ? 0x30 : 0x0f);
    const char *c = x->cmd[0] ? x->cmd : "(shell)";
    int room = cols - 36;
    for (; c[n] && n < room && n < (int)sizeof line - 1; n++) line[n] = c[n];
    line[n] = 0;
    print("%s", line);
    if (x->secs && room - n > 12) { con_attr(picked ? 0x30 : 0x08); print("  %us", x->secs); n += 4; }
    fill(picked, n, room);
    con_attr(0x07);
    print("\n");
}
static void header(void) {
    con_attr(0x08);
    print("  ID  TERM   CPU   TIME  STATE   COMMAND\n");
    con_attr(0x07);
}

// The services: NAME STATE MEMORY UP (how long it has been loaded) and what it has loaded
static int services_now(void) {
    SERVICE_INFO *l = services();
    ns = 0;
    for (int i = 0; l && i < SERVICES; i++) if (l[i].name[0]) sv[ns++] = &l[i];
    return ns;
}
static void svc_row(const SERVICE_INFO *s, int picked, int cols) {
    int pct = 0, st = s->state ? s->state(&pct) : 1;
    char state[16];
    if (st > 0) scpy(state, "ready");
    else if (st < 0) scpy(state, "failed");
    else { scpy(state, "loading "); int k = slen(state); if (pct >= 10) state[k++] = (char)('0' + pct / 10); state[k++] = (char)('0' + pct % 10); state[k++] = '%'; state[k] = 0; }
    u64 mb = s->mem ? s->mem() >> 20 : 0, up = service_up(s);
    con_attr(picked ? 0x30 : 0x0f);
    print(" %-10s", s->name);
    con_attr(picked ? 0x30 : st > 0 ? 0x0a : st < 0 ? 0x0c : 0x0e);
    print("%-12s", state);
    con_attr(picked ? 0x30 : 0x07);
    print("%6u MB  %3u:%u%u:%u%u  ", mb, up / 3600, up % 3600 / 600, up % 600 / 60, up % 60 / 10, up % 10);
    con_attr(picked ? 0x30 : 0x08);
    int room = cols - 46, n = 0;
    for (; s->what[n] && n < room; n++) putch(s->what[n]);
    fill(picked, n, room);
    con_attr(0x07);
    print("\n");
}
static void svc_header(void) {
    con_attr(0x08);
    print(" SERVICE   STATE        MEMORY       UP  LOADED\n");
    con_attr(0x07);
}
static void turns(TASK_SERVICE *ts) {
    con_attr(0x08);
    print(" Turns taken from busy programs: %s\n", ts->preempt ? ts->preempt : "off");
    con_attr(0x07);
}

static int list(TASK_SERVICE *ts) {
    np = ts->procs(p);
    int cols, rows;
    con_size(&cols, &rows);
    header();
    for (int i = 0; i < np; i++) row(&p[i], 0, cols);
    if (services_now()) {
        print("\n");
        svc_header();
        for (int i = 0; i < ns; i++) svc_row(sv[i], 0, cols);
    }
    print("\n");
    turns(ts);
    return 0;
}

// The live list: once a second, or at a key. The panes, then the services, to pick from.
static void watch(TASK_SERVICE *ts) {
    int pick = 0, asking = 0;
    char note[120] = "";
    con_resizes(1);
    con_cursor(0);
    for (;;) {
        np = ts->procs(p);
        services_now();
        if (pick >= np + ns) pick = np + ns - 1;
        if (pick < 0) pick = 0;
        int cols, rows;
        con_size(&cols, &rows);
        con_clear();
        con_attr(0x0b); print(" ps"); con_attr(0x08);
        print("   arrows pick, k ends a program or stops a service, Enter goes to a pane, q quits\n\n");
        header();
        for (int i = 0; i < np && i < rows - 6; i++) row(&p[i], i == pick, cols);
        if (ns) {
            print("\n");
            svc_header();
            for (int i = 0; i < ns; i++) svc_row(sv[i], np + i == pick, cols);
        }
        print("\n");
        turns(ts);
        int on_svc = pick >= np;
        if (asking && on_svc) { con_attr(0x0e); print(" Stop %s, freeing its memory? (y/n)", sv[pick - np]->name); }
        else if (asking) { con_attr(0x0e); print(" End %s in pane %d? (y/n)", p[pick].cmd[0] ? p[pick].cmd : "the shell", p[pick].pane + 1); }
        else if (note[0]) { con_attr(0x08); print(" %s", note); }
        con_attr(0x07);
        flush();
        int c = getkey_ms(1000);
        if (c < 0 || c == K_RESIZE) continue;
        note[0] = 0;
        if (asking) {
            asking = 0;
            if (c != 'y' && c != 'Y') continue;
            if (on_svc) {
                char name[16];
                scpy(name, sv[pick - np]->name);
                service_stop(name);
                scpy(note, name); scat(note, " stopped (service start ");
                scat(note, name); scat(note, " loads it again)");
            } else if (ts->kill(p[pick].pane)) {
                scpy(note, "asked it to end: it does at once, or when it next waits if it's in a driver");
                if (p[pick].me) return;         // (that's ps itself)
            } else scpy(note, "that one can't end (terminal 1's first shell)");
            continue;
        }
        if (c == 'q' || c == K_ESC || c == 27 || c == CTRL('c')) break;
        if (c == K_UP && pick > 0) pick--;
        if (c == K_DOWN && pick < np + ns - 1) pick++;
        if ((c == 'k' || c == K_DEL) && np + ns) asking = 1;
        if ((c == '\r' || c == '\n') && pick < np) ts->pane(0x100 + p[pick].pane);   // (its terminal, that pane in use)
    }
    con_clear();
    con_cursor(1);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    TASK_SERVICE *ts = tasks();
    if (!ts) { print("ps: nothing else runs here (the shell's own console didn't start)\n"); return 1; }
    const char *a = args;
    while (*a == ' ') a++;
    if (seq(a, "-w")) { watch(ts); return 0; }
    if (*a) { print("usage: ps [-w]\n"); return 1; }
    return list(ts);
}
