// Terminals: six of them, switched with Alt+F1..F6 (or Ctrl+B then 1..6, like tmux), and each
// can be split into panes (Ctrl+B % side by side, Ctrl+B " one above the other), each pane with
// a shell of its own. The programs in them all keep going: they take turns on the main core.
//
// The turns are cooperative. A pane runs until its program waits (for a key, or sleeps), or
// until it calls time_us, prints or reads a key after `due` was set: a timer sets it every
// 20 ms while there's more than one pane. lib.c does all that (TASK_SERVICE in lib.h);
// programs don't know about it. A turn passes only at TPL_APPLICATION, in a program (never
// inside a driver such as voiced, nor in the shell's console or sound code, where the next
// pane could find things half done).
//
// Each pane is a task with a stack of its own; switching saves the registers the Microsoft x64
// convention keeps (rbx rbp rdi rsi r12-r15, xmm6-15, and the x87/SSE control words) on one
// stack and takes them off the other. Each also has its own screen (con.c's con_vt, numbered
// as the tasks are), its keys, its current folder (lib.c's cwd, which the shell uses) and its
// run (alloc_big's owner).
//
// A terminal's panes are a tree, as in tmux: a split has two halves (side by side, or one
// above the other), each a pane or split again. A split terminal has the status bar along the
// top (the shell's bar function fills it in, once a second), and each pane a title row: what
// it runs and what it's doing, highlighted for the pane in use, which gets the keys. A program
// that draws pictures (gfx) zooms its pane to the whole screen while it does.
#include "lib.h"

void con_vt(int n);
void con_vt_show(u32 vis);
int con_vt_place(int n, int x, int y, int w, int h);
void con_grid(int *cols, int *rows);
void con_strip(int x, int y, int n, const CHAR16 *ch, const u8 *at);
void con_vt_flush(void);

enum { STACK = 1 << 20, KEYQ = 64, TASKS = TERM_PANES, NODES = 2 * TERM_PANES };
enum { MIN_W = 12, MIN_H = 4 };                 // a pane at least this big (cells, its title row too)
enum { S_NONE, S_READY, S_WAIT, S_DEAD };
typedef struct {
    int sched;                                  // S_*
    void *sp;                                   // its stack pointer, while another one runs
    u64 stack;                                  // its stack (STACK bytes); 0 for task 0's (the firmware's)
    u64 until;                                  // S_WAIT: time_us() to stop waiting (0: none)
    int for_keys;                               // S_WAIT: a key typed into it ends the wait
    u64 key_wait;                               // when it last waited for a key (time_us)
    int keys[KEYQ], kh, kt;                     // typed into it, not read yet
    char cwd[400];                              // the shell's current folder in it
    void *out;                                  // ConOut->OutputString in it (lib.c's capture changes it)
    u32 run;                                    // its program's run (lib.c's alloc_big)
    void (*redraw)(void);                       // its program's picture, to put back (lib.c's gfx)
    char what[24];                              // the command it's running
    int done;                                   // a command ended while it wasn't the pane in use
    int term;                                   // the terminal it's a pane of
    int x, y, w, h;                             // its pane, when the terminal is split (cells; the title row too)
    int titled;                                 // what its title row shows (0: to be drawn)
    int kill;                                   // its program is to end (ps, kill); at the prompt, the pane
    int resized;                                // its pane changed size: K_RESIZE is its next key
    char cmd[64];                               // its command line, and when it began
    u64 began;
    u64 cpu_us, cpu_was;                        // the main core's time it has had; at the last count
    int cpu;                                    // its share of the last second (%)
    volatile int hold;                          // lib.c: not to be preempted (files, parallel, keys)
    u64 code_lo, code_hi;                       // its program's code (lib.c); 0: none (the shell)
    void (*on_kill)(int crashed);               // its program's way out (lib.c's end_now)
    int job;                                    // a job (help jobs): its number, and no pane (term -1)
    int stopped;                                // Ctrl+Z: not run until fg or bg
    int back;                                   // fg put it in this task's pane: it goes back there after (-1)
    int parked;                                 // it did fg: waits, without a pane, for its pane back
    int from;                                   // a job: the shell that says when it ends (-1)
    char once[300];                             // cmd &: the command its shell runs, then ends
    char note[120];                             // for its shell to say (a job stopped ...)
} TASK;
static TASK t[TASKS];
// The trees' nodes: a pane (dir 0: task), or a split ('h' side by side, 'v' one above the
// other) into a (left, or above) and b. dir -1: not in use.
typedef struct { int dir, a, b, up, task; } NODE;
static NODE nd[NODES];
typedef struct {
    int root;                                   // its tree (-1: the terminal isn't open)
    int focus;                                  // the pane in use (a task)
    int zoom, gfx_zoom;                         // that pane has the whole screen (because it draws pictures)
    int due;                                    // to be laid out again
} TERM;
static TERM term[TERMS];
static int cur, shown, last;                    // the task running now; the terminal on the screen; the one before
static volatile int due;
static volatile u32 slice_ticks;                // preemption's ticks since this turn began
static int in_sched;                            // switching (a turn asked for now is ignored)
static void *plain_out;                         // the console's own OutputString (no capture)
static void (*shell)(int n);                    // a pane's shell (src/os.c)
static void (*bar)(void);                       // fills in a split terminal's status bar (src/os.c)
static u64 bar_last;
static u64 slice_at, counted_at;                // cur's turn began (for cpu_us); the last second's count

static int alive(int i) { return t[i].sched == S_READY || t[i].sched == S_WAIT; }
static int in_use(void) { return term[shown].focus; }   // the pane the keys go to
static int split_shown(void) { TERM *m = &term[shown]; return m->root >= 0 && nd[m->root].dir > 0 && !m->zoom; }
static int alone(int i) {                       // task i has the screen to itself
    if (t[i].term < 0) return 0;                // (a job: no pane)
    TERM *m = &term[t[i].term];
    return t[i].term == shown && m->root >= 0 && (!nd[m->root].dir || (m->zoom && m->focus == i));
}
static int leaf(int task) {
    for (int i = 0; i < NODES; i++) if (nd[i].dir == 0 && nd[i].task == task) return i;
    return -1;
}
static int new_node(int task) {
    for (int i = 0; i < NODES; i++)
        if (nd[i].dir < 0) { nd[i] = (NODE){ 0, -1, -1, -1, task }; return i; }
    return -1;
}
static int panes(int n, int *out, int k) {      // node n's panes (tasks) in order, after out[0..k)
    if (!nd[n].dir) { out[k++] = nd[n].task; return k; }
    return panes(nd[n].b, out, panes(nd[n].a, out, k));
}
// What a pane shows of itself: T_PROMPT, T_BUSY, T_WAITING (0 not running). A program that
// waited or asked for a key less than half a second ago, and isn't busy otherwise, still
// waits: its title doesn't flicker, and one that looks for keys between naps (tvim) counts.
static int state(int i) {
    TASK *x = &t[i];
    if (!alive(i)) return 0;
    if (!x->what[0]) return T_PROMPT;
    if (x->sched == S_WAIT && x->for_keys) return T_WAITING;
    return time_us() - x->key_wait < 500000 && x->cpu < 30 ? T_WAITING : T_BUSY;
}

// The switch: saves this stack's registers, stores its stack pointer in *save, and carries on
// from `to` (a stack this left before, or a new one made by start below).
void task_switch(void **save, void *to);
__asm__(
    ".text\n"
    ".globl task_switch\n"
    "task_switch:\n"
    "    push %rbx\n    push %rbp\n    push %rdi\n    push %rsi\n"
    "    push %r12\n    push %r13\n    push %r14\n    push %r15\n"
    "    sub $168, %rsp\n"
    "    movdqu %xmm6, 0(%rsp)\n    movdqu %xmm7, 16(%rsp)\n    movdqu %xmm8, 32(%rsp)\n"
    "    movdqu %xmm9, 48(%rsp)\n    movdqu %xmm10, 64(%rsp)\n    movdqu %xmm11, 80(%rsp)\n"
    "    movdqu %xmm12, 96(%rsp)\n    movdqu %xmm13, 112(%rsp)\n    movdqu %xmm14, 128(%rsp)\n"
    "    movdqu %xmm15, 144(%rsp)\n"
    "    stmxcsr 160(%rsp)\n    fnstcw 164(%rsp)\n"
    "    mov %rsp, (%rcx)\n"
    "    mov %rdx, %rsp\n"
    "    ldmxcsr 160(%rsp)\n    fldcw 164(%rsp)\n"
    "    movdqu 0(%rsp), %xmm6\n    movdqu 16(%rsp), %xmm7\n    movdqu 32(%rsp), %xmm8\n"
    "    movdqu 48(%rsp), %xmm9\n    movdqu 64(%rsp), %xmm10\n    movdqu 80(%rsp), %xmm11\n"
    "    movdqu 96(%rsp), %xmm12\n    movdqu 112(%rsp), %xmm13\n    movdqu 128(%rsp), %xmm14\n"
    "    movdqu 144(%rsp), %xmm15\n"
    "    add $168, %rsp\n"
    "    pop %r15\n    pop %r14\n    pop %r13\n    pop %r12\n"
    "    pop %rsi\n    pop %rdi\n    pop %rbp\n    pop %rbx\n"
    "    ret\n");

static void go(int n) {                         // n's turn (this one's stays where it is)
    TASK *a = &t[cur], *b = &t[n];
    u64 now = time_us();
    a->cpu_us += now - slice_at;
    slice_at = now;
    slice_ticks = 0;
    a->out = (void *)ST->ConOut->OutputString;
    scpy(a->cwd, cwd);
    con_vt(n);
    ST->ConOut->OutputString = b->out;
    scpy(cwd, b->cwd);
    cur = n;
    task_switch(&a->sp, b->sp);
}

// ---------------------------------------------------------------- the screen
// A split terminal: its status bar (once a second), the pane titles that changed, the borders
static void status(int now) {
    if (!split_shown() || !bar || (!now && time_us() - bar_last < 1000000)) return;
    bar_last = time_us();
    bar();
}
static void titles(void) {
    if (!split_shown()) return;
    static CHAR16 ch[400];
    static u8 at[400];
    for (int i = 0; i < TASKS; i++) {
        TASK *x = &t[i];
        if (!alive(i) || x->term != shown || x->w < 1) continue;
        int st = state(i), mine = i == in_use(), code = 1 | st << 1 | x->done << 3 | mine << 4;
        for (const char *s = x->what; *s; s++) code = code * 31 + *s;
        if (code == x->titled) continue;
        x->titled = code;
        int w = x->w < 400 ? x->w : 400, n = 0;
        u8 base = mine ? 0x30 : 0x87, hue = mine ? 0x30 : (u8)(0x80 | (x->done ? 0x0a : st == T_BUSY ? 0x0e : st == T_WAITING ? 0x0b : 0x07));
        const char *say = x->done ? "finished" : st == T_BUSY ? "working" : st == T_WAITING ? "waiting for a key" : "";
        ch[n] = ' '; at[n++] = base;
        for (const char *s = x->what[0] ? x->what : "shell"; *s && n < w; s++) { ch[n] = (u8)*s; at[n++] = mine ? 0x30 : 0x8f; }
        for (int k = 0; k < 2 && n < w; k++) { ch[n] = ' '; at[n++] = base; }
        for (const char *s = say; *s && n < w; s++) { ch[n] = (u8)*s; at[n++] = hue; }
        while (n < w) { ch[n] = ' '; at[n++] = base; }
        con_strip(x->x, x->y, w, ch, at);
    }
}
static void borders(int n, int x, int y, int w, int h) {   // the column between panes side by side
    NODE *d = &nd[n];
    if (d->dir == 'h') {
        int w1 = (w - 1) / 2;
        CHAR16 c = ' '; u8 a = 0x80;
        for (int r = 0; r < h; r++) con_strip(x + w1, y + r, 1, &c, &a);
        borders(d->a, x, y, w1, h);
        borders(d->b, x + w1 + 1, y, w - w1 - 1, h);
    } else if (d->dir == 'v') {
        borders(d->a, x, y, w, h / 2);
        borders(d->b, x, y + h / 2, w, h - h / 2);
    }
}
// Node n's panes into that part of the screen (cells); vis gets their screens
static void lay(int n, int x, int y, int w, int h, u32 *vis) {
    NODE *d = &nd[n];
    if (!d->dir) {
        TASK *p = &t[d->task];
        p->x = x; p->y = y; p->w = w; p->h = h; p->titled = 0;
        if (con_vt_place(d->task, x, y + 1, w, h - 1)) p->resized = 1;
        *vis |= 1u << d->task;
    } else if (d->dir == 'h') {
        int w1 = (w - 1) / 2;
        lay(d->a, x, y, w1, h, vis);
        lay(d->b, x + w1 + 1, y, w - w1 - 1, h, vis);
    } else {
        lay(d->a, x, y, w, h / 2, vis);
        lay(d->b, x, y + h / 2, w, h - h / 2, vis);
    }
}
// Terminal k's panes laid out (again); if it's on the screen, all of it drawn again
static void arrange(int k) {
    TERM *m = &term[k];
    m->due = 0;
    if (m->root < 0) return;
    u32 vis = 0;
    int one = -1, gc, gr;
    con_grid(&gc, &gr);
    if (!nd[m->root].dir || m->zoom) {          // one pane has the whole screen, the bar too
        one = m->zoom ? m->focus : nd[m->root].task;
        if (con_vt_place(one, 0, 0, 0, 0)) t[one].resized = 1;
        vis = 1u << one;
    } else lay(m->root, 0, 1, gc, gr - 1, &vis);   // the status bar above them
    if (k != shown) return;
    con_vt_show(vis);
    if (one >= 0 && t[one].redraw) t[one].redraw();   // a picture (gfx): its program draws it again
    if (one < 0) {
        borders(m->root, 0, 1, gc, gr - 1);
        titles();
        status(1);
    }
}
// What the turns do as they go: lay out what changed, titles, the bar
static void tidy(void) {
    u64 now = time_us();
    if (now - counted_at >= 1000000) {          // each pane's share of the last second (ps)
        t[cur].cpu_us += now - slice_at;
        slice_at = now;
        for (int i = 0; i < TASKS; i++) {
            t[i].cpu = (int)((t[i].cpu_us - t[i].cpu_was) * 100 / (now - counted_at));
            t[i].cpu_was = t[i].cpu_us;
        }
        counted_at = now;
    }
    for (int k = 0; k < TERMS; k++) if (term[k].due) arrange(k);
    titles();
    status(0);
}

// ---------------------------------------------------------------- terminals and panes
static void begin(void);
static int free_task(void) {                    // (not the one running: it may be ending, on its stack)
    for (int i = 1; i < TASKS; i++) if ((t[i].sched == S_NONE || t[i].sched == S_DEAD) && i != cur) return i;
    return -1;
}
static int start(int n, int k) {
    TASK *x = &t[n];
    if (!x->stack && ERR(BS->AllocatePages(0, 2, STACK / 4096, &x->stack))) { x->stack = 0; return 0; }
    // The new stack, from the top: room for begin's caller's home space, where task_switch's
    // ret finds begin, the 8 registers it pops (0) and its 168 bytes of xmm and control words.
    u64 *top = (u64 *)((x->stack + STACK - 64) & ~15ull);
    top[0] = (u64)begin;                        // (aligned: begin starts with rsp 8 past 16, as if called)
    u64 *sp = top - 8 - 21;
    memset(sp, 0, (8 + 21) * 8);
    ((u32 *)sp)[40] = 0x1f80;                   // MXCSR at 160: the usual (all exceptions masked)
    ((u16 *)sp)[82] = 0x037f;                   // x87 control word at 164
    x->sp = sp;
    x->sched = S_READY;
    x->kh = x->kt = 0;
    scpy(x->cwd, "\\home");
    x->out = plain_out;
    x->run = 0;
    x->hold = 0; x->code_lo = x->code_hi = 0; x->on_kill = 0;
    x->job = x->stopped = x->parked = 0; x->back = x->from = -1; x->once[0] = x->note[0] = 0;
    x->redraw = 0;
    x->what[0] = 0;
    x->done = 0;
    x->term = k;
    x->w = 0;
    x->titled = 0;
    x->key_wait = 0;
    x->kill = x->resized = 0;
    x->cmd[0] = 0;
    x->cpu_us = x->cpu_was = 0;
    x->cpu = 0;
    return 1;
}
static void show_term(int k);
static int open_term(int k) {                   // a terminal with one pane
    int n = free_task(), l = n < 0 ? -1 : new_node(n);
    if (l < 0) return 0;
    if (!start(n, k)) { nd[l].dir = -1; return 0; }
    TERM *m = &term[k];
    m->root = l; m->focus = n; m->zoom = m->gfx_zoom = 0; m->due = 1;
    return 1;
}
static void close_pane(int i) {                 // its shell ended
    int k = t[i].term, l = leaf(i);
    TERM *m = &term[k];
    if (l < 0) return;
    int up = nd[l].up;
    nd[l].dir = -1;
    if (up < 0) {                               // its last: the terminal is closed
        m->root = -1;
        if (shown == k) show_term(last != k && term[last].root >= 0 ? last : 0);
        return;
    }
    int s = nd[up].a == l ? nd[up].b : nd[up].a;   // the other half takes the split's place
    nd[up].dir = nd[s].dir; nd[up].a = nd[s].a; nd[up].b = nd[s].b; nd[up].task = nd[s].task;
    if (nd[up].dir > 0) nd[nd[up].a].up = nd[nd[up].b].up = up;
    nd[s].dir = -1;
    if (m->focus == i) { int p[TASKS]; panes(up, p, 0); m->focus = p[0]; }   // (the other half's first)
    m->zoom = m->gfx_zoom = 0;
    m->due = 1;
}
static void use_pane(int n) {                   // the keys go to pane n (of the terminal on the screen)
    TERM *m = &term[shown];
    if (n == m->focus) return;
    m->focus = n;
    t[n].done = 0;
    if (m->zoom) { m->zoom = m->gfx_zoom = 0; arrange(shown); }
    due = 1;
}
static int split_pane(int dir) {                // the pane in use, into two: the new one in use
    TERM *m = &term[shown];
    if (m->root < 0) return 0;
    int gc, gr, f = m->focus, l = leaf(f);
    con_grid(&gc, &gr);
    int one = !nd[m->root].dir, w = one ? gc : t[f].w, h = one ? gr - 1 : t[f].h;
    if (l < 0 || (dir == 'h' ? w < 2 * MIN_W + 1 : h < 2 * MIN_H)) return 0;
    int n = free_task(), a = new_node(f), b = a < 0 || n < 0 ? -1 : new_node(n);
    if (b < 0 || !start(n, shown)) {
        if (a >= 0) nd[a].dir = -1;
        if (b >= 0) nd[b].dir = -1;
        return 0;
    }
    m->zoom = m->gfx_zoom = 0;
    nd[l].dir = dir; nd[l].task = -1; nd[l].a = a; nd[l].b = b;
    nd[a].up = nd[b].up = l;
    scpy(t[n].cwd, f == cur ? cwd : t[f].cwd);  // (the new shell starts where that one is)
    m->focus = n;
    arrange(shown);
    due = 1;
    return 1;
}
static void move(int key) {                     // to the pane that way (arrow keys) of the one in use
    if (!split_shown()) return;
    TASK *f = &t[in_use()];
    int best = -1, score = 1 << 30;
    for (int i = 0; i < TASKS; i++) {
        TASK *p = &t[i];
        if (!alive(i) || p->term != shown || i == in_use() || p->w < 1) continue;
        int across = key == K_LEFT || key == K_RIGHT, d, over, off;
        if (key == K_RIGHT) d = p->x - (f->x + f->w);
        else if (key == K_LEFT) d = f->x - (p->x + p->w);
        else if (key == K_DOWN) d = p->y - (f->y + f->h);
        else d = f->y - (p->y + p->h);
        if (across) { over = p->y < f->y + f->h && p->y + p->h > f->y; off = (p->y * 2 + p->h) - (f->y * 2 + f->h); }
        else { over = p->x < f->x + f->w && p->x + p->w > f->x; off = (p->x * 2 + p->w) - (f->x * 2 + f->w); }
        if (d < 0 || !over) continue;
        int s = d * 10000 + (off < 0 ? -off : off);   // the nearest, then the one most across from it
        if (s < score) { score = s; best = i; }
    }
    if (best >= 0) use_pane(best);
}
static int pane_op(int op) {
    if (op >= 0x100 && op < 0x100 + TASKS) {    // that pane, on the screen and in use
        int n = op - 0x100;
        if (!alive(n) || t[n].term < 0) return 0;   // (a job has no pane: fg)
        show_term(t[n].term);
        use_pane(n);
        return 1;
    }
    TERM *m = &term[shown];
    if (op == '%' || op == '"') return split_pane(op == '%' ? 'h' : 'v');
    if (m->root < 0 || !nd[m->root].dir) return 0;
    if (op == 'z') { m->zoom = !m->zoom; m->gfx_zoom = 0; arrange(shown); due = 1; return 1; }
    if (op == 'o') {
        int p[TASKS], n = panes(m->root, p, 0), k = 0;
        while (k < n && p[k] != m->focus) k++;
        use_pane(p[(k + 1) % n]);
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------- jobs
// A job is a task without a pane (term -1): cmd & starts one, Ctrl+Z makes the program in the
// pane in use one (stopped; a new shell takes the pane), bg lets a stopped one go on, and fg
// puts one in the pane of the shell that asked. That shell waits, without a pane (parked),
// until the job ends or is stopped again, and then has its pane back.
static void add_num(char *s, int v) { char b[12]; int n = 0; do b[n++] = (char)('0' + v % 10); while (v /= 10); s += slen(s); while (n) *s++ = b[--n]; *s = 0; }
static int new_job(void) {                      // the lowest number not in use
    for (int j = 1;; j++) {
        int used = 0;
        for (int i = 0; i < TASKS; i++) used |= alive(i) && t[i].job == j;
        if (!used) return j;
    }
}
static void say_stopped(int to, TASK *x) {      // its note: what was stopped, and how to go on
    char *s = t[to].note;
    scpy(s, "["); add_num(s, x->job); scat(s, "] stopped  "); scat(s, x->cmd);
    scat(s, "   (fg "); add_num(s, x->job); scat(s, ": back here; bg "); add_num(s, x->job); scat(s, ": on, unseen)");
}
static void hand_pane(int from, int to) {       // from's pane is to's now; from has none
    TASK *x = &t[from], *y = &t[to];
    int k = x->term, l = leaf(from);
    TERM *m = &term[k];
    nd[l].task = to;
    y->term = k; y->w = 0; y->titled = 0; y->resized = 1;
    if (m->focus == from) m->focus = to;
    x->term = -1; x->w = 0;
    m->zoom = m->gfx_zoom = 0;
    m->due = 1;
    due = 1;
}
static int stop_pane(int i) {                   // Ctrl+Z on pane i: 1 if its program stopped
    TASK *x = &t[i];
    if (x->term < 0 || leaf(i) < 0 || !x->what[0] || x->redraw) return 0;   // (at the prompt, or pictures)
    int n = x->back;
    if (n >= 0) { x->back = -1; t[n].parked = 0; t[n].sched = S_READY; }   // (it was fg'd: that shell's pane again)
    else {
        if ((n = free_task()) < 0 || !start(n, x->term)) return 0;
        scpy(t[n].cwd, i == cur ? cwd : x->cwd);
    }
    hand_pane(i, n);
    x->stopped = 1;
    x->job = new_job();
    x->from = n;
    say_stopped(n, x);
    return 1;
}
static void give_back(int i) {                  // a job that was fg'd ended: its pane goes back
    int n = t[i].back;
    t[i].back = -1;
    hand_pane(i, n);
    t[n].parked = 0;
    t[n].sched = S_READY;
}
static int find_job(int j) {                    // job j (0: the newest)
    int best = -1;
    for (int i = 0; i < TASKS; i++)
        if (alive(i) && t[i].job && (j ? t[i].job == j : best < 0 || t[i].job > t[best].job)) best = i;
    return best;
}
static void poll_keys(void);
static void idle(void);
static int pick(void);
static void ended(void);
static int svc_job(int op, int j, const char *cmd) {
    TASK *me = &t[cur];
    if (op == 'e') return me->term < 0 || me->back >= 0;   // its shell ends after its command
    if (op == 'q') { in_sched = 1; ended(); }   // (terminal 1's first shell, Ctrl+Z'd and then done: as the others end)
    if (op == '&') {                            // a new job: cmd, run once by a shell of its own
        int n = free_task();
        if (n < 0 || !start(n, -1)) return 0;
        scpy(t[n].cwd, cwd);
        int k = 0;
        for (; cmd[k] && k < (int)sizeof t[n].once - 1; k++) t[n].once[k] = cmd[k];
        t[n].once[k] = 0;
        t[n].job = new_job();
        t[n].from = cur;
        due = 1;
        return t[n].job;
    }
    if (op == 'z' || op == 'f') {               // wait, without a pane: for good ('z'), or fg's
        int i = -1;
        if (op == 'f') {
            if ((i = find_job(j)) < 0) return 0;
            if (me->term < 0 || leaf(cur) < 0) return -1;
        }
        int was = in_sched, num = i >= 0 ? t[i].job : 0;
        in_sched = 1;
        if (i >= 0) {
            hand_pane(cur, i);
            t[i].job = 0; t[i].stopped = 0; t[i].back = cur;
        }
        me->job = 0;
        me->parked = 1;
        me->sched = S_WAIT; me->until = 0; me->for_keys = 0;
        while (me->parked) {
            poll_keys();
            tidy();
            int n = pick();
            if (n >= 0) go(n);
            else idle();
        }
        me->sched = S_READY;
        slice_ticks = 0;
        in_sched = was;
        return num;
    }
    int i = find_job(j);
    if (i < 0) return 0;
    if (op == 'b') { t[i].stopped = 0; due = 1; return t[i].job; }
    return 0;
}
static const char *svc_once(void) { return t[cur].once[0] ? t[cur].once : 0; }
static const char *svc_note(void) {             // (once: the caller prints it now)
    static char said[120];
    if (!t[cur].note[0]) return 0;
    scpy(said, t[cur].note);
    t[cur].note[0] = 0;
    return said;
}

// A pane that ended (its shell's exit): it never runs again; another one goes on
static void poll_keys(void);
static void idle(void);
static void ended(void) {
    TASK *x = &t[cur];
    x->sched = S_DEAD;
    x->what[0] = 0;
    x->kh = x->kt = 0;
    x->redraw = 0;
    if (x->back >= 0) give_back(cur);           // (it was fg'd: that shell has its pane again)
    else if (x->term >= 0) close_pane(cur);
    due = 1;
    for (;;) {                                  // (task 0 never ends: something will be ready)
        poll_keys();
        tidy();
        int n = pick();
        if (n >= 0) go(n);
        else idle();
    }
}
static void begin(void) {                       // where a new pane's stack starts
    in_sched = 0;
    shell(cur);
    in_sched = 1;
    ended();
}

// ---------------------------------------------------------------- the keys
static int prefix;                              // Ctrl+B was pressed: the next key is for us
static void show_term(int k) {
    if (k < 0 || k >= TERMS) return;
    if (term[k].root < 0 && !open_term(k)) return;
    if (k == shown) return;
    last = shown;
    shown = k;
    arrange(k);
    t[term[k].focus].done = 0;
    due = 1;
}
static void next_term(int step) {               // the next terminal that's open, either way
    for (int k = 1; k < TERMS; k++) {
        int n = (shown + step * k + TERMS * 2) % TERMS;
        if (term[n].root >= 0) { show_term(n); return; }
    }
}
static void typed(int c, u32 shift) {
    int alt = (shift & 0x30) != 0;
    if (alt && c >= 0x10b && c <= 0x110) { show_term(c - 0x10b); return; }    // Alt+F1..F6
    if (alt && (c == K_RIGHT || c == K_LEFT)) { next_term(c == K_RIGHT ? 1 : -1); return; }   // Alt+Right/Left
    if (prefix) {
        prefix = 0;
        if (c >= '1' && c <= '6') { show_term(c - '1'); return; }
        if (c == 'n' || c == 'p') { next_term(c == 'n' ? 1 : -1); return; }
        if (c == 'l') { show_term(last); return; }
        if (c == 'c') {                         // a new one: the first that isn't open
            for (int n = 0; n < TERMS; n++) if (term[n].root < 0) { show_term(n); return; }
            return;
        }
        if (c >= K_UP && c <= K_LEFT) { move(c); return; }
        if (pane_op(c)) return;                 // % " z o
        if (c != CTRL('b')) return;             // (Ctrl+B twice: a Ctrl+B for the program)
    } else if (c == CTRL('b')) { prefix = 1; return; }
    else if (c == CTRL('z') && stop_pane(in_use())) return;   // (its program stops: a job; a shell has the pane)
    TASK *x = &t[in_use()];
    if ((x->kt + 1) % KEYQ != x->kh) { x->keys[x->kt] = c; x->kt = (x->kt + 1) % KEYQ; }
}
static void poll_keys(void) {
    for (int i = 0; i < 16; i++) {
        u32 shift;
        int c = firmware_key_ex(&shift);
        if (c < 0) return;
        typed(c, shift);
    }
}

// ---------------------------------------------------------------- turns
static int ready(int i) {
    TASK *x = &t[i];
    if (x->sched != S_READY && x->sched != S_WAIT) return 0;
    if (x->kill && !x->parked) return 1;        // (to end: it does at its next turn)
    if (x->stopped || x->parked) return 0;      // (Ctrl+Z; or it did fg)
    if (x->sched == S_READY) return 1;
    if (x->for_keys && (x->resized || (i == in_use() && x->kh != x->kt))) return 1;
    return x->until && time_us() >= x->until;
}
static int pick(void) {                         // the next pane after this one that's ready
    for (int k = 1; k < TASKS; k++) {
        int n = (cur + k) % TASKS;
        if (ready(n)) return n;
    }
    return -1;
}
static void svc_yield(void) {
    if (in_sched) return;
    in_sched = 1;
    due = 0;
    slice_ticks = 0;
    poll_keys();
    tidy();
    int n = pick();
    if (n >= 0) go(n);
    while (!ready(cur)) {                       // (stopped with Ctrl+Z meanwhile: until fg or bg)
        poll_keys();
        tidy();
        if ((n = pick()) >= 0) go(n);
        else idle();
    }
    in_sched = 0;
}
// Nothing is ready: rest until a key is typed, or the soonest wait is over (at most 50 ms).
static void idle(void) {
    static EFI_EVENT timer;
    if (!timer && ERR(BS->CreateEvent(0x80000000, 0, 0, 0, &timer))) timer = 0;
    u64 now = time_us(), soon = now + 50000;
    for (int i = 0; i < TASKS; i++)
        if (t[i].sched == S_WAIT && t[i].until && t[i].until < soon) soon = t[i].until;
    if (soon <= now) return;
    TEXT_IN_EX *kx = 0;
    static EFI_GUID kx_id = {0xdd9e7534, 0x7762, 0x4698, {0x8c, 0x14, 0xf5, 0x85, 0x17, 0xa6, 0x25, 0xaa}};
    BS->HandleProtocol(ST->ConsoleInHandle, &kx_id, (void **)&kx);
    con_vt_flush();                             // (every pane's text out before resting)
    t[cur].cpu_us += now - slice_at;            // (resting isn't anyone's time)
    if (!timer) BS->Stall(1000);
    else {
        ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(timer, 1, (soon - now) * 10);
        EFI_EVENT ev[2] = { kx ? kx->WaitForKeyEx : ST->ConIn->WaitForKey, timer };
        UINTN idx;
        BS->WaitForEvent(2, ev, &idx);
    }
    slice_at = time_us();
}
static void svc_wait(u64 us, int keys) {
    if (in_sched) { BS->Stall(1000); return; }
    in_sched = 1;
    TASK *x = &t[cur];
    x->sched = S_WAIT; x->for_keys = keys; x->until = us ? time_us() + us : 0;
    for (;;) {
        poll_keys();
        tidy();
        if (ready(cur)) break;
        int n = pick();
        if (n >= 0) go(n);                      // (back here later: look again)
        else idle();
    }
    if (t[cur].for_keys) t[cur].key_wait = time_us();
    t[cur].sched = S_READY;
    slice_ticks = 0;
    in_sched = 0;
}
static void tick(void *event, void *context) {
    (void)event; (void)context;
    int live = 0;
    for (int i = 0; i < TASKS; i++) live += alive(i);
    if (live > 1) due = 1;
}

// ---------------------------------------------------------------- preemption
// A program that computes without waiting, printing or reading a key would keep the main
// core, so the local APIC's timer interrupts it every 10 ms. Mostly the handler (pre_tick)
// just returns. But once a turn has gone on 20 ms, and the core was in the program's own code
// (not the shell's, a driver's or the firmware's, and not where lib.c holds it: files,
// parallel, direct keys), it makes the interrupt return into pre_tramp instead, as if the
// program had called it right there. That saves every register the program may be using (the
// AVX ones too), takes a turn as a wait would (keys are looked at, other panes run), and goes
// on where the program was. A killed program ends there.
// It needs the firmware's CPU protocol (to find a vector nothing uses) and an APIC timer the
// firmware doesn't use (OVMF and most PCs time with the PIT or HPET). Without them, turns
// stay as they were.

static u64 apic;                                // the xAPIC's registers (0: x2APIC, as MSRs)
u32 pre_xs_size;                                // the biggest XSAVE area (0: no XSAVE)
u64 pre_old;                                    // chained: the firmware's handler
u64 pre_ret;                                    // where the preempted program was (pre_tramp takes it at once)
static volatile int crash_pending;              // a pane's program crashed: pre_turn ends it
static u64 crash_vec, crash_rip, crash_addr, crash_pass;
static int pre_chained;                         // sharing the firmware's APIC timer interrupt
static u32 pre_every = 2;                       // ticks to a turn (20 ms)
void pre_chain(void);
void pre_isr(void);
void pre_tramp(void);
void pre_turn(void);
void pre_tick(u64 *f);
__asm__(
    ".text\n"
    // The interrupt: the registers C may change, and the SSE ones, kept; pre_tick(frame).
    ".globl pre_isr\n"
    "pre_isr:\n"
    "    push %rax\n    push %rcx\n    push %rdx\n    push %r8\n    push %r9\n    push %r10\n    push %r11\n"
    "    lea 56(%rsp), %rcx\n"
    "    push %rbp\n    mov %rsp, %rbp\n"
    "    and $-16, %rsp\n    sub $544, %rsp\n"
    "    fxsave 32(%rsp)\n"
    "    call pre_tick\n"
    "    fxrstor 32(%rsp)\n"
    "    mov %rbp, %rsp\n    pop %rbp\n"
    "    pop %r11\n    pop %r10\n    pop %r9\n    pop %r8\n    pop %rdx\n    pop %rcx\n    pop %rax\n"
    "    iretq\n"
    // The same on the firmware's own timer interrupt, which its handler then does as before.
    ".globl pre_chain\n"
    "pre_chain:\n"
    "    push %rax\n    push %rcx\n    push %rdx\n    push %r8\n    push %r9\n    push %r10\n    push %r11\n"
    "    lea 56(%rsp), %rcx\n"
    "    push %rbp\n    mov %rsp, %rbp\n"
    "    and $-16, %rsp\n    sub $544, %rsp\n"
    "    fxsave 32(%rsp)\n"
    "    call pre_tick\n"
    "    fxrstor 32(%rsp)\n"
    "    mov %rbp, %rsp\n    pop %rbp\n"
    "    pop %r11\n    pop %r10\n    pop %r9\n    pop %r8\n    pop %rdx\n    pop %rcx\n    pop %rax\n"
    "    jmp *pre_old(%rip)\n"
    // Where a preempted program goes, as if it had called here from pre_ret (Microsoft x64 has
    // no red zone: below its rsp is free). Everything kept, a turn, back.
    ".globl pre_tramp\n"
    "pre_tramp:\n"
    "    push pre_ret(%rip)\n"
    "    pushfq\n    cld\n"
    "    push %rax\n    push %rcx\n    push %rdx\n    push %r8\n    push %r9\n    push %r10\n    push %r11\n"
    "    push %rbp\n    mov %rsp, %rbp\n"
    "    and $-64, %rsp\n"
    "    mov pre_xs_size(%rip), %eax\n"
    "    test %eax, %eax\n    jz 1f\n"
    "    mov %cr4, %rdx\n    bt $18, %rdx\n    jnc 1f\n"     // (XSAVE is on once a program asks for AVX)
    "    sub %rax, %rsp\n"
    "    xor %eax, %eax\n"
    "    mov %rax, 512(%rsp)\n    mov %rax, 520(%rsp)\n    mov %rax, 528(%rsp)\n    mov %rax, 536(%rsp)\n"
    "    mov %rax, 544(%rsp)\n    mov %rax, 552(%rsp)\n    mov %rax, 560(%rsp)\n    mov %rax, 568(%rsp)\n"
    "    mov $-1, %eax\n    mov $-1, %edx\n"
    "    xsave (%rsp)\n"
    "    sub $32, %rsp\n    call pre_turn\n    add $32, %rsp\n"
    "    mov $-1, %eax\n    mov $-1, %edx\n"
    "    xrstor (%rsp)\n"
    "    jmp 2f\n"
    "1:  sub $512, %rsp\n"
    "    fxsave (%rsp)\n"
    "    sub $32, %rsp\n    call pre_turn\n    add $32, %rsp\n"
    "    fxrstor (%rsp)\n"
    "2:  mov %rbp, %rsp\n    pop %rbp\n"
    "    pop %r11\n    pop %r10\n    pop %r9\n    pop %r8\n    pop %rdx\n    pop %rcx\n    pop %rax\n"
    "    popfq\n"
    "    ret\n");
static u64 rdmsr(u32 m) { u32 lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return (u64)hi << 32 | lo; }
static void wrmsr(u32 m, u64 v) { __asm__ volatile("wrmsr" :: "c"(m), "a"((u32)v), "d"((u32)(v >> 32))); }
static u32 apic_rd(u32 r) { return apic ? *(volatile u32 *)(apic + r) : (u32)rdmsr(0x800 + (r >> 4)); }
static void apic_wr(u32 r, u32 v) { if (apic) *(volatile u32 *)(apic + r) = v; else wrmsr(0x800 + (r >> 4), v); }
void pre_tick(u64 *f) {                         // f: where it was (rip, cs, rflags, rsp, ss)
    if (!pre_chained) apic_wr(0xb0, 0);         // (end of interrupt; chained, the firmware's does it)
    TASK *x = &t[cur];
    if (f[0] < 0x10000 && x->code_lo && x->on_kill && !in_sched && !crash_pending) {
        crash_vec = 1; crash_rip = f[0]; crash_pending = 1;   // (page 0 is often there: no fault, so a
        pre_ret = f[0]; f[0] = (u64)pre_tramp;                //  null function pointer runs its zeros)
        return;
    }
    if (++slice_ticks < pre_every || in_sched || x->hold || f[0] < x->code_lo || f[0] >= x->code_hi) return;
    pre_ret = f[0];                             // (not on its stack yet: the interrupt's frame is there)
    f[0] = (u64)pre_tramp;
    slice_ticks = 0;
}
// ---------------------------------------------------------------- crashes
// A program that divides by zero, runs a bad instruction, or uses memory it mustn't (a general
// protection or page fault) would stop the whole PC in the firmware's own handler, which
// prints the registers and hangs. Instead, when the fault is in a pane's program (its code, or
// a jump to address 0 and thereabouts), the pane says so and the program ends as if killed;
// the other panes carry on. The fault's return goes to pre_tramp, as a preemption's does, and
// pre_turn sees crash_pending. Anything else (in the firmware, a driver, the shell) goes to the
// firmware's handler as before.
u64 crash_old[32];                              // the firmware's handlers
static void gate(u64 idt, int v, u64 to);
int crash_check(u64 *f, u64 vec);
#define CRASH_STUB(n, frame, drop) \
    ".globl crash_" #n "\n" \
    "crash_" #n ":\n" \
    "    push %rax\n    push %rcx\n    push %rdx\n    push %r8\n    push %r9\n    push %r10\n    push %r11\n" \
    "    lea " #frame "(%rsp), %rcx\n" \
    "    mov $" #n ", %edx\n" \
    "    push %rbp\n    mov %rsp, %rbp\n" \
    "    and $-16, %rsp\n    sub $544, %rsp\n" \
    "    fxsave 32(%rsp)\n" \
    "    call crash_check\n" \
    "    fxrstor 32(%rsp)\n" \
    "    mov %rbp, %rsp\n    pop %rbp\n" \
    "    test %eax, %eax\n" \
    "    pop %r11\n    pop %r10\n    pop %r9\n    pop %r8\n    pop %rdx\n    pop %rcx\n    pop %rax\n" \
    "    jz 1f\n" \
    drop \
    "    iretq\n" \
    "1:  jmp *crash_old+" #n "*8(%rip)\n"
void crash_0(void); void crash_6(void); void crash_13(void); void crash_14(void);
__asm__(
    ".text\n"
    CRASH_STUB(0, 56, "")                       // divide error (no error code)
    CRASH_STUB(6, 56, "")                       // invalid opcode
    CRASH_STUB(13, 64, "    add $8, %rsp\n")    // general protection (an error code, dropped)
    CRASH_STUB(14, 64, "    add $8, %rsp\n"));  // page fault
int crash_check(u64 *f, u64 vec) {              // f: rip, cs, rflags, rsp, ss. 1: to pre_tramp
    TASK *x = &t[cur];
    if (crash_pass && f[0] == crash_pass) { crash_pass = 0; return 0; }   // (let through: see crashed)
    if (crash_pending || in_sched || !x->code_lo || !x->on_kill) return 0;
    if ((f[0] < x->code_lo || f[0] >= x->code_hi) && f[0] >= 0x10000) return 0;
    u64 cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    crash_vec = vec; crash_rip = f[0]; crash_addr = cr2;
    crash_pending = 1;
    pre_ret = f[0];
    f[0] = (u64)pre_tramp;
    return 1;
}
static void crashed(UINTN tpl) {
    crash_pending = 0;
    TASK *x = &t[cur];
    if (tpl != 4) {                             // (in a timer's code: it can't end from there)
        if (crash_rip >= 0x10000) { crash_pass = crash_rip; return; }   // fault again, for the firmware
        for (;;) __asm__ volatile("cli; hlt");
    }
    static const char *const why[15] = { "divided by zero", "jumped to address 0 (a null function pointer?)", 0, 0, 0, 0, "ran an instruction this CPU doesn't have",
                                         0, 0, 0, 0, 0, 0, "broke a memory rule (general protection fault)", "used memory it may not (page fault)" };
    con_attr(0x0c);
    print("\n%s crashed: it %s", x->what[0] ? x->what : "the program", why[crash_vec]);
    if (crash_vec == 1) {}
    else if (crash_rip < 0x10000) print(", jumping to address 0x%x (a null function pointer?)", crash_rip);
    else print(", at +0x%x in its code", crash_rip - x->code_lo);
    if (crash_vec == 14) print(", at address 0x%x", crash_addr);
    print(".\n");
    con_attr(0x07);
    flush();
    x->on_kill(1);                              // (ends it, as kill does: back to the prompt)
    print("It can't be ended: close this pane (Ctrl+B, then exit in another).\n");
    flush();
    for (;;) svc_wait(0, 0);                    // (never ready again: the other panes go on)
}
static void crash_start(void) {                 // (UEFI firmware only: not the BIOS bridge)
    static EFI_GUID cpu_id = { 0x26baccb1, 0x6f42, 0x11d4, { 0xbc, 0xe7, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 } };
    void *cpu;
    if (ERR(BS->LocateProtocol(&cpu_id, 0, &cpu))) return;
    struct __attribute__((packed)) { u16 limit; u64 base; } idtr;
    __asm__ volatile("sidt %0" : "=m"(idtr));
    static const int vec[4] = { 0, 6, 13, 14 };
    void (*const stub[4])(void) = { crash_0, crash_6, crash_13, crash_14 };
    UINTN old = BS->RaiseTPL(31);
    for (int i = 0; i < 4; i++) {
        u32 *g = (u32 *)(idtr.base + (u64)vec[i] * 16);
        crash_old[vec[i]] = (u64)(g[0] & 0xffff) | (u64)(g[1] & 0xffff0000) | (u64)g[2] << 32;
        u32 ist = g[1] & 7;                     // (the firmware's own stack for it, if it has one)
        gate(idtr.base, vec[i], (u64)stub[i]);
        g[1] |= ist;
    }
    BS->RestoreTPL(old);
}

void pre_turn(void) {
    UINTN tpl = BS->RaiseTPL(31);
    BS->RestoreTPL(tpl);
    if (crash_pending) { crashed(tpl); return; }
    if (tpl != 4 || in_sched) return;           // (a timer's code in the program: not now)
    svc_yield();
    TASK *x = &t[cur];
    if (x->kill && x->on_kill && !x->hold) x->on_kill(0);
}
typedef struct CPU_ARCH {
    void *FlushDataCache, *EnableInterrupt, *DisableInterrupt, *GetInterruptState, *Init;
    EFI_STATUS (*RegisterInterruptHandler)(struct CPU_ARCH *, UINTN vector, void *handler);
} CPU_ARCH;
static void probe(void) {}
static const char *pre_why = "off: not started";
static void gate(u64 idt, int v, u64 to) {      // an interrupt gate to `to`
    u64 cs;
    __asm__ volatile("mov %%cs, %0" : "=r"(cs));
    u32 *g = (u32 *)(idt + (u64)v * 16);
    g[0] = (u32)(to & 0xffff) | (u32)cs << 16;
    g[1] = (u32)(to & 0xffff0000) | 0x8e00;
    g[2] = (u32)(to >> 32);
    g[3] = 0;
}
static void preempt_start(void) {
    static EFI_GUID cpu_id = { 0x26baccb1, 0x6f42, 0x11d4, { 0xbc, 0xe7, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 } };
    CPU_ARCH *cpu;
    u32 r[4];
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(1), "c"(0));
    if (!(r[3] & 1 << 9)) { pre_why = "off: no APIC"; return; }
    if (ERR(BS->LocateProtocol(&cpu_id, 0, (void **)&cpu))) { pre_why = "off: no CPU protocol (the BIOS bridge?)"; return; }
    int xsave = r[2] >> 26 & 1;
    u64 base = rdmsr(0x1b);
    if (!(base & 1 << 11)) { pre_why = "off: the APIC is turned off"; return; }
    apic = base & 1 << 10 ? 0 : base & 0xffffff000ull;
    if (!(apic_rd(0xf0) & 0x100)) { pre_why = "off: the APIC is turned off"; return; }
    if (xsave) {
        __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(0xd), "c"(0));
        pre_xs_size = (r[2] + 63) & ~63u;
    }
    struct __attribute__((packed)) { u16 limit; u64 base; } idtr;
    __asm__ volatile("sidt %0" : "=m"(idtr));
    u32 lvt = apic_rd(0x320);
    if (!(lvt & 0x10000) && apic_rd(0x380)) {   // the firmware times with it: share its interrupt
        int v = lvt & 0xff;
        u32 *g = (u32 *)(idtr.base + (u64)v * 16);
        pre_old = (u64)(g[0] & 0xffff) | (u64)(g[1] & 0xffff0000) | (u64)g[2] << 32;
        pre_chained = 1;
        UINTN old = BS->RaiseTPL(31);
        gate(idtr.base, v, (u64)pre_chain);
        BS->RestoreTPL(old);
        slice_ticks = 0;
        pre_every = 1000;                       // (counting, not taking turns yet)
        BS->Stall(100000);
        u32 per100ms = slice_ticks;
        if (!per100ms) { gate(idtr.base, v, pre_old); pre_why = "off: the firmware's APIC timer doesn't tick"; return; }
        pre_every = per100ms / 5 ? per100ms / 5 : 1;   // 20 ms
        slice_ticks = 0;
        pre_why = "on (sharing the firmware's APIC timer)";
        return;
    }
    int v = 0;                                  // our own: a vector nothing has
    for (int k = 0xef; k >= 0x40 && !v; k--)
        if (!ERR(cpu->RegisterInterruptHandler(cpu, (UINTN)k, (void *)probe))) {
            cpu->RegisterInterruptHandler(cpu, (UINTN)k, 0);
            v = k;
        }
    if (!v) { pre_why = "off: no interrupt vector free"; return; }
    gate(idtr.base, v, (u64)pre_isr);
    apic_wr(0x3e0, 3);                          // count down at the bus clock / 16
    apic_wr(0x320, 0x10000 | (u32)v);           // (masked, once) to see how fast it counts
    apic_wr(0x380, 0xffffffff);
    BS->Stall(10000);
    u32 per10ms = 0xffffffff - apic_rd(0x390);
    apic_wr(0x380, 0);
    if (per10ms < 1000) { pre_why = "off: the APIC timer doesn't count"; return; }
    pre_every = 2;                              // 20 ms
    apic_wr(0x320, 0x20000 | (u32)v);           // every 10 ms from now on
    apic_wr(0x380, per10ms);
    pre_why = "on (the APIC timer)";
}

// ---------------------------------------------------------------- the rest of the service
static int svc_key(void) {
    if (!in_sched) { poll_keys(); if (t[cur].stopped) svc_yield(); }   // (Ctrl+Z: until fg or bg)
    TASK *x = &t[cur];
    if (x->resized) { x->resized = 0; return K_RESIZE; }
    if (cur != in_use() || x->kh == x->kt) { x->key_wait = time_us(); return -1; }   // (none: it's waiting for one)
    int c = x->keys[x->kh];
    x->kh = (x->kh + 1) % KEYQ;
    return c;
}
// The pane in use (and for a picture, alone on the screen)
static int svc_shown(void) { return cur == in_use() && (!t[cur].redraw || alone(cur)); }
static u32 *svc_run_id(void) { return &t[cur].run; }
static void svc_gfx(void (*redraw)(void)) {     // pictures: the pane zooms while there are
    TASK *x = &t[cur];
    x->redraw = redraw;
    if (x->term < 0) return;                    // (a job: no pane to zoom)
    TERM *m = &term[x->term];
    if (m->root < 0 || !nd[m->root].dir) return;
    if (redraw && !(m->zoom && m->focus == cur)) { m->focus = cur; m->zoom = m->gfx_zoom = 1; m->due = 1; due = 1; }
    else if (!redraw && m->gfx_zoom && m->focus == cur) { m->zoom = m->gfx_zoom = 0; m->due = 1; due = 1; }
}
static int svc_list(TERM_INFO *out) {
    for (int k = 0; k < TERMS; k++) {
        TERM *m = &term[k];
        TERM_INFO *o = &out[k];
        memset(o, 0, sizeof *o);
        if (m->root < 0) continue;
        int p[TASKS];
        o->panes = panes(m->root, p, 0);
        for (int i = 0; i < o->panes; i++) o->done |= t[p[i]].done;
        o->state = state(m->focus);
        o->shown = k == shown;
        scpy(o->what, t[m->focus].what);
    }
    return t[cur].term;
}
// (These two draw the screen: turns wait meanwhile, such as one the status bar's code might ask for.)
static int svc_show(int n) {
    if (n < 0 || n >= TERMS) return 0;
    int was = in_sched;
    in_sched = 1;
    show_term(n);
    in_sched = was;
    return shown == n;
}
static int svc_pane(int op) {
    int was = in_sched;
    in_sched = 1;
    int ok = pane_op(op);
    in_sched = was;
    return ok;
}
static void svc_doing(const char *what) {
    TASK *x = &t[cur];
    int k = 0;
    if (!what[0] && x->job && x->cmd[0] && x->from >= 0 && alive(x->from)) {   // a job's ended: its shell says so
        char *s = t[x->from].note;
        scpy(s, "["); add_num(s, x->job); scat(s, "] done  "); scat(s, x->cmd);
    }
    for (; what[k] && what[k] != ' ' && k < (int)sizeof x->what - 1; k++) x->what[k] = what[k];
    x->what[k] = 0;
    for (k = 0; what[k] && k < (int)sizeof x->cmd - 1; k++) x->cmd[k] = what[k];
    x->cmd[k] = 0;
    x->began = time_us();
    if (!k) x->kill = x->stopped = 0;           // (its program ended: killed or not)
    if (!k && cur != in_use()) x->done = 1;
}
static int svc_procs(PROC_INFO *out) {
    int n = 0;
    u64 now = time_us();
    for (int i = 0; i < TASKS; i++) {
        TASK *x = &t[i];
        if (!alive(i)) continue;
        PROC_INFO *o = &out[n++];
        memset(o, 0, sizeof *o);
        o->pane = i; o->term = x->term; o->state = state(i); o->cpu = x->cpu;
        o->cpu_ms = x->cpu_us / 1000;
        o->secs = x->what[0] ? (now - x->began) / 1000000 : 0;
        if (x->what[0]) scpy(o->cmd, x->cmd);
        o->me = i == cur; o->shown = i == in_use(); o->killing = x->kill;
        o->job = x->job; o->stopped = x->stopped;
    }
    return n;
}
static int svc_kill(int p) {
    if (p < 0 || p >= TASKS || !alive(p)) return 0;
    if (p == 0 && !t[p].what[0]) return 0;      // (terminal 1's first shell stays)
    t[p].kill = 1;
    due = 1;
    return 1;
}
static int svc_killed(void) { return t[cur].kill; }
static SERVICE_INFO svcs[SERVICES];             // (lib.c's service_add fills them in)
static volatile int *svc_code(u64 lo, u64 hi, void (*killed)(int)) {
    TASK *x = &t[cur];
    x->code_lo = lo; x->code_hi = hi; x->on_kill = killed;
    return &x->hold;
}
static TASK_SERVICE service = { TASK_SERVICE_MAGIC, &due, svc_yield, svc_key, svc_wait, svc_shown,
                                svc_run_id, svc_gfx, svc_list, svc_show, svc_doing, svc_pane,
                                svc_procs, svc_kill, svc_killed, svcs, svc_code, 0, svc_job, svc_once, svc_note };

// Called once by the shell, as terminal 1's pane, after its console (con.c) is up. sh is what
// runs in a new pane (given its number); status_bar fills in a split terminal's bar (con_strip
// at the top of con_grid). 0 if there's no console of our own (no terminals then).
int tasks_start(void (*sh)(int n), void (*status_bar)(void)) {
    shell = sh;
    bar = status_bar;
    plain_out = (void *)ST->ConOut->OutputString;
    for (int i = 0; i < NODES; i++) nd[i].dir = -1;
    for (int k = 0; k < TERMS; k++) term[k].root = -1;
    term[0].root = new_node(0);
    term[0].focus = 0;
    t[0].sched = S_READY;
    t[0].back = t[0].from = -1;                 // (not made by start: an ordinary shell, not a job)
    scpy(t[0].cwd, "\\home");
    t[0].out = plain_out;
    static EFI_GUID id = TASK_SERVICE_GUID;
    if (ERR(BS->InstallConfigurationTable(&id, &service))) return 0;
    tasks_found(&service);
    EFI_EVENT ev;                               // turns: every 20 ms (in 100 ns units)
    if (!ERR(BS->CreateEvent(0x80000200, 16, (void *)tick, 0, &ev)))
        ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(ev, 1, 200000);
    preempt_start();
    crash_start();
    service.preempt = pre_why;
    return 1;
}
