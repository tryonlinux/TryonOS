// Terminals: six of them, each with its own shell, switched with Alt+F1..F6 (or Ctrl+B then
// 1..6, like tmux). The programs in them all keep going: they take turns on the main core.
//
// The turns are cooperative. A terminal runs until its program waits (for a key, or sleeps),
// or until it calls time_us, prints or reads a key after `due` was set: a timer sets it every
// 20 ms while there's more than one terminal. lib.c does all that (TASK_SERVICE in lib.h);
// programs don't know about it. A turn passes only at TPL_APPLICATION, in a program (never
// inside a driver such as voiced, nor in the shell's console or sound code, where the next
// terminal could find things half done).
//
// Each terminal has a stack of its own; switching saves the registers the Microsoft x64
// convention keeps (rbx rbp rdi rsi r12-r15, xmm6-15, and the x87/SSE control words) on one
// stack and takes them off the other. Each also has its own screen (con.c's con_vt), its keys,
// its current folder (lib.c's cwd, which the shell uses) and its run (alloc_big's owner).
#include "lib.h"

void con_vt(int n);
void con_vt_show(int n);

enum { STACK = 1 << 20, KEYQ = 64 };
enum { S_NONE, S_READY, S_WAIT, S_DEAD };
typedef struct {
    int sched;                                  // S_*
    void *sp;                                   // its stack pointer, while another one runs
    u64 stack;                                  // its stack (STACK bytes); 0 for terminal 1's (the firmware's)
    u64 until;                                  // S_WAIT: time_us() to stop waiting (0: none)
    int for_keys;                               // S_WAIT: a key typed into it ends the wait
    int keys[KEYQ], kh, kt;                     // typed into it, not read yet
    char cwd[400];                              // the shell's current folder in it
    void *out;                                  // ConOut->OutputString in it (lib.c's capture changes it)
    u32 run;                                    // its program's run (lib.c's alloc_big)
    void (*redraw)(void);                       // its program's picture, to put back (lib.c's gfx)
    char what[24];                              // the command it's running
    int done;                                   // a command ended while it wasn't on the screen
} TASK;
static TASK t[TERMS];
static int cur, shown, last;                    // running now; on the screen; on the screen before
static volatile int due;
static int in_sched;                            // switching (a turn asked for now is ignored)
static void *plain_out;                         // the console's own OutputString (no capture)
static void (*shell)(int n);                    // a terminal's shell (src/os.c)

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
    a->out = (void *)ST->ConOut->OutputString;
    scpy(a->cwd, cwd);
    con_vt(n);
    ST->ConOut->OutputString = b->out;
    scpy(cwd, b->cwd);
    cur = n;
    task_switch(&a->sp, b->sp);
}

// A terminal that ended (its shell's exit): another one goes on the screen; it never runs again
static int pick(void);
static void show_term(int n);
static void ended(void) {
    TASK *x = &t[cur];
    x->sched = S_DEAD;
    x->what[0] = 0;
    x->kh = x->kt = 0;
    if (shown == cur) show_term(last != cur && t[last].sched != S_DEAD && t[last].sched != S_NONE ? last : 0);
    for (;;) {
        int n = pick();
        if (n >= 0) go(n);
        else { UINTN i; EFI_EVENT e; BS->CreateEvent(0x80000000, 0, 0, 0, &e);   // (terminal 1 never ends)
               ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(e, 1, 100000); BS->WaitForEvent(1, &e, &i); BS->CloseEvent(e); }
    }
}
static void begin(void) {                       // where a new terminal's stack starts
    in_sched = 0;
    shell(cur);
    in_sched = 1;
    ended();
}
static int start(int n) {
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
    x->redraw = 0;
    x->what[0] = 0;
    x->done = 0;
    return 1;
}

// ---------------------------------------------------------------- the keys
static int prefix;                              // Ctrl+B was pressed: the next key is for us
static void next_term(int step) {               // the next terminal that's running, either way
    for (int k = 1; k < TERMS; k++) {
        int n = (shown + step * k + TERMS * 2) % TERMS;
        if (t[n].sched != S_NONE && t[n].sched != S_DEAD) { show_term(n); return; }
    }
}
static void typed(int c, u32 shift) {
    int alt = (shift & 0x30) != 0;
    if (alt && c >= 0x10b && c <= 0x110) { show_term(c - 0x10b); return; }    // Alt+F1..F6
    if (alt && (c == 0x103 || c == 0x104)) { next_term(c == 0x103 ? 1 : -1); return; }   // Alt+Right/Left
    if (prefix) {
        prefix = 0;
        if (c >= '1' && c <= '6') { show_term(c - '1'); return; }
        if (c == 'n' || c == 'p') { next_term(c == 'n' ? 1 : -1); return; }
        if (c == 'l') { show_term(last); return; }
        if (c == 'c') {                         // a new one: the first that isn't running
            for (int n = 0; n < TERMS; n++) if (t[n].sched == S_NONE || t[n].sched == S_DEAD) { show_term(n); return; }
            return;
        }
        if (c != CTRL('b')) return;             // (Ctrl+B twice: a Ctrl+B for the program)
    } else if (c == CTRL('b')) { prefix = 1; return; }
    TASK *x = &t[shown];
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
    if (x->sched == S_READY) return 1;
    if (x->sched != S_WAIT) return 0;
    if (x->for_keys && i == shown && x->kh != x->kt) return 1;
    return x->until && time_us() >= x->until;
}
static int pick(void) {                         // the next terminal after this one that's ready
    for (int k = 1; k < TERMS; k++) {
        int n = (cur + k) % TERMS;
        if (ready(n)) return n;
    }
    return -1;
}
static void svc_yield(void) {
    if (in_sched) return;
    in_sched = 1;
    due = 0;
    poll_keys();
    int n = pick();
    if (n >= 0) go(n);
    in_sched = 0;
}
// Nothing is ready: rest until a key is typed, or the soonest wait is over (at most 50 ms).
static void idle(void) {
    static EFI_EVENT timer;
    if (!timer && ERR(BS->CreateEvent(0x80000000, 0, 0, 0, &timer))) timer = 0;
    u64 now = time_us(), soon = now + 50000;
    for (int i = 0; i < TERMS; i++)
        if (t[i].sched == S_WAIT && t[i].until && t[i].until < soon) soon = t[i].until;
    if (soon <= now) return;
    TEXT_IN_EX *kx = 0;
    static EFI_GUID kx_id = {0xdd9e7534, 0x7762, 0x4698, {0x8c, 0x14, 0xf5, 0x85, 0x17, 0xa6, 0x25, 0xaa}};
    BS->HandleProtocol(ST->ConsoleInHandle, &kx_id, (void **)&kx);
    if (!timer) { BS->Stall(1000); return; }
    ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(timer, 1, (soon - now) * 10);
    EFI_EVENT ev[2] = { kx ? kx->WaitForKeyEx : ST->ConIn->WaitForKey, timer };
    UINTN idx;
    BS->WaitForEvent(2, ev, &idx);
}
static void svc_wait(u64 us, int keys) {
    if (in_sched) { BS->Stall(1000); return; }
    in_sched = 1;
    TASK *x = &t[cur];
    x->sched = S_WAIT; x->for_keys = keys; x->until = us ? time_us() + us : 0;
    for (;;) {
        poll_keys();
        if (ready(cur)) break;
        int n = pick();
        if (n >= 0) go(n);                      // (back here later: look again)
        else idle();
    }
    t[cur].sched = S_READY;
    in_sched = 0;
}
static void tick(void *event, void *context) {
    (void)event; (void)context;
    int live = 0;
    for (int i = 0; i < TERMS; i++) live += t[i].sched == S_READY || t[i].sched == S_WAIT;
    if (live > 1) due = 1;
}

// ---------------------------------------------------------------- the rest of the service
static void show_term(int n) {
    if (n < 0 || n >= TERMS) return;
    if ((t[n].sched == S_NONE || t[n].sched == S_DEAD) && !start(n)) return;
    if (n == shown) return;
    last = shown;
    shown = n;
    con_vt_show(n);
    if (t[n].redraw) t[n].redraw();             // a picture (gfx): its program draws it again
    t[n].done = 0;
    due = 1;
}
static int svc_key(void) {
    if (!in_sched) poll_keys();
    TASK *x = &t[cur];
    if (cur != shown || x->kh == x->kt) return -1;
    int c = x->keys[x->kh];
    x->kh = (x->kh + 1) % KEYQ;
    return c;
}
static int svc_shown(void) { return cur == shown; }
static u32 *svc_run_id(void) { return &t[cur].run; }
static void svc_gfx(void (*redraw)(void)) { t[cur].redraw = redraw; }
static int svc_list(TERM_INFO *out) {
    for (int i = 0; i < TERMS; i++) {
        TASK *x = &t[i];
        TERM_INFO *o = &out[i];
        int live = x->sched == S_READY || x->sched == S_WAIT;
        o->state = !live ? 0 : !x->what[0] ? T_PROMPT : x->sched == S_WAIT && x->for_keys ? T_WAITING : T_BUSY;
        o->done = x->done;
        o->shown = i == shown;
        scpy(o->what, x->what);
    }
    return cur;
}
static int svc_show(int n) {
    if (n < 0 || n >= TERMS) return 0;
    show_term(n);
    return shown == n;
}
static void svc_doing(const char *what) {
    TASK *x = &t[cur];
    int k = 0;
    for (; what[k] && what[k] != ' ' && k < (int)sizeof x->what - 1; k++) x->what[k] = what[k];
    x->what[k] = 0;
    if (!k && cur != shown) x->done = 1;
}
static TASK_SERVICE service = { TASK_SERVICE_MAGIC, &due, svc_yield, svc_key, svc_wait, svc_shown,
                                svc_run_id, svc_gfx, svc_list, svc_show, svc_doing };

// Called once by the shell, as terminal 1, after its console (con.c) is up. sh is what runs in
// a new terminal. 0 if there's no console of our own (no terminals then).
int tasks_start(void (*sh)(int n)) {
    shell = sh;
    plain_out = (void *)ST->ConOut->OutputString;
    t[0].sched = S_READY;
    scpy(t[0].cwd, "\\home");
    t[0].out = plain_out;
    static EFI_GUID id = TASK_SERVICE_GUID;
    if (ERR(BS->InstallConfigurationTable(&id, &service))) return 0;
    tasks_found(&service);
    EFI_EVENT ev;                               // turns: every 20 ms (in 100 ns units)
    if (!ERR(BS->CreateEvent(0x80000200, 16, (void *)tick, 0, &ev)))
        ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(ev, 1, 200000);
    return 1;
}
